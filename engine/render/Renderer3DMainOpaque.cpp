// Main opaque pass of the main view, scheduled by Renderer3D::render() (Renderer3D.cpp): refraction capture
// choice, MACRO inventories, Hi-Z preparation, custom opaque draws, opaque meshes with receiver routing, the
// G-buffer / MRT and graph routes, model draws with the Hi-Z late pass, capture replay and the opaque finalize.
// Moved from render() unchanged; the values the translucent pass reads again live in MainViewFrame.
#include "CompositeMesh.h"
#include "Renderer3D.h"
#include "VirtualShadowSurfaceLights.h"
#include "Renderer3DDrawUniforms.h"
#include "Renderer3DMainView.h"
#include "SunShadowReceiverFeedback.h"
#include "VirtualShadowLocalFeedback.h"
#include "SunShadowCasterPages.h"
#include "VirtualShadowLocalCasterPages.h"
#include "VirtualShadowLightRegistry.h"
#include "LumaWeaveShadowGpuPacket.h"
#include "RtScene.h"
#include "NereidRangeBatch.h"
#include "NereidWaterReflectionPolicy.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <span>
#include <utility>

namespace aiverse::render {

using renderer3d_detail::DrawUniforms;

void Renderer3D::renderMainOpaque(MainViewFrame& frame) {
    const gfx::PassDesc& mainPass=frame.mainPass;
    const int sw=frame.sw, sh=frame.sh;
    const bool legacyVirtualDirectAllowed=frame.legacyVirtualDirectAllowed;
    // NEREID refraction/contact foam needs opaque colour/depth at every
    // shadow tier. Trace quality controls ray marching, not water optics.
    bool capture = modelReflections() && hdrFrame_ && traceActive();
    // Borrow the existing opaque snapshot only when it represents this
    // main HDR view. No new texture owner, no feedback from the main target.
    // Forward SSR/mirrors/RT and local tile replacement can change that
    // snapshot's meaning, so the first slab route explicitly excludes them.
    const bool slabDemand=hdrFrame_&&mainPass.colorTarget.valid()&&mainPass.depthTarget.valid()&&
        mainPass.clearColorEnabled&&mainPass.clearDepthEnabled&&mainPass.clearDepth==1.f&&
        !capture&&!rtReflectionsFrame_&&planarMirrors_.empty()&&!macroOpaqueTilePass_&&
        !drawCallDebug_&&studioDebugMode_==0&&geometryMainView_&&!auxiliaryModelPass_&&
        std::any_of(modelItems_.begin(),modelItems_.end(),[this](const ModelItem& it){return macroSlabCandidate(it);});
    capture|=slabDemand;
    // The full-size opaque capture is also the main scene source. Limit
    // the experiment to matching offscreen targets and water-only demand;
    // never alter SSR, MACRO or a partially loaded main pass.
    gfx::TextureInfo captureDstColor{},captureDstDepth{};
    // Capture transfer is independent of the selected shadow sampler.
    const bool captureOptimization=captureDecision_.requestProgram&&
        dev_->info().backend==gfx::Backend::GLES3&&quality_==ShadowQuality::Low&&
        !capture&&!traceActive()&&!macroOpaqueTilePass_&&!drawCallDebug_&&studioDebugMode_==0&&
        !sceneSelectionOutline_&&mainPass.clearColorEnabled&&mainPass.clearDepthEnabled&&mainPass.clearDepth==1.f&&
        mainPass.colorTarget.valid()&&mainPass.depthTarget.valid()&&
        dev_->textureInfo(mainPass.colorTarget,captureDstColor)&&
        dev_->textureInfo(mainPass.depthTarget,captureDstDepth)&&
        captureDstColor.width==sw&&captureDstColor.height==sh&&
        captureDstDepth.width==sw&&captureDstDepth.height==sh&&
        captureDstColor.sampleCount==1&&captureDstDepth.sampleCount==1&&captureDstDepth.depthReplay&&
        captureDstColor.format==(hdrFrame_?gfx::PixelFormat::RGBA16F:gfx::PixelFormat::RGBA8)&&
        captureDstDepth.format==gfx::PixelFormat::Depth;
    captureTransferStats_.eligible=captureOptimization;
    for (const auto& it : items_) {
        const bool nereidOptics=(it.flags & kDrawWaterSurface) &&
            (it.emissive>0.001f || it.color.x>0.001f || it.color.y>0.001f || it.color.z>0.001f);
        const bool legacySsr=traceActive() && it.specular>=0.85f && !(it.flags & kDrawUnlit);
        if(!(it.color.w<0.99f && (nereidOptics || legacySsr)))continue;
        if(captureOptimization&&!captureDemandDisabled_&&nereidOptics&&!legacySsr&&
           !nereidCaptureRangeDemand(nereidRangeCullingEnabled_,nereidCaptureOnlyDiagnostic_,
               it.waterBounds.valid,nereidRangeVisible(it.waterBounds,it.model,viewProj_,clipDepthZeroToOne()))){
            ++captureTransferStats_.rejectedDemandRanges;continue;
        }
        capture=true;break;
    }
    // Custom draws that refract the opaque scene (requestOpaqueCapture): main view only.
    if(customCaptureDemand_&&geometryMainView_&&!auxiliaryModelPass_&&!probeBakePass_)capture=true;
    customCaptureTaken_=false;
    section("main.opaque");
    // Record only the actual main opaque encoder, not preparation or
    // auxiliary cameras. Opaque extension draws need their own exact replay
    // contract; until then an incomplete source inventory cannot composite.
    const bool tileInventory=macroOpaqueTilePass_&&post_&&hdrFrame_&&mainPass.colorTarget.valid()&&
       post_->macroTileCompositionTarget()==mainPass.colorTarget;
    // First bounded moving-depth route: the whole depth attachment is
    // freshly cleared and can only be owned by one stable rigid node.
    // No guessed screen bounds, mixed scene depth, GPU frontier or replay.
    const bool rigidInventory=macroTemporalTracking_&&!macroOpaqueTilePass_&&!capture&&
        !gpuModelCommandsReady_&&
        !drawCallDebug_&&studioDebugMode_==0&&!sceneSelectionOutline_&&
        mainPass.colorTarget.valid()&&mainPass.depthTarget.valid()&&
        mainPass.clearDepthEnabled&&mainPass.clearDepth==1.f&&
        items_.empty()&&customOpaque_.empty()&&custom_.empty()&&
        tris_.empty()&&lines_.empty()&&planarMirrors_.empty()&&
        !modelItems_.empty()&&modelItems_.size()<=macro::maxRigidTemporalMembers&&
        std::all_of(modelItems_.begin(),modelItems_.end(),[&](const ModelItem& item){
            const auto& first=modelItems_.front();
            return first.motionPersistentId!=0&&first.motionNodeIndex>=0&&
                item.motionPersistentId==first.motionPersistentId&&
                item.motionNodeIndex==first.motionNodeIndex&&item.model==first.model&&
                item.inView&&item.rigid&&!item.gpuIndexed.valid()&&
                item.model&&!item.model->hasPortableImageAlias()&&item.outline.w==0.f&&
                item.mat&&item.mat->alpha==AlphaMode::Opaque&&!item.mat->transparent&&
                item.tint.w>=.99f&&!(item.flags&kDrawTransparent)&&
                macro::sameTemporalTransform(item.world,first.world)&&
                macro::rigidTemporalTransform(item.world);
        });
    const bool receiverInventory=macroTemporalTracking_&&post_->wantsMacroReceiverReplay()&&
        !macroOpaqueTilePass_&&!capture&&!drawCallDebug_&&studioDebugMode_==0&&!sceneSelectionOutline_&&
        mainPass.colorTarget.valid()&&mainPass.depthTarget.valid()&&
        mainPass.clearDepthEnabled&&mainPass.clearDepth==1.f&&
        items_.empty()&&customOpaque_.empty()&&custom_.empty()&&
        tris_.empty()&&lines_.empty()&&planarMirrors_.empty()&&
        macro::temporalReceiverBudget(sw,sh,modelItems_.size());
    bool markupInventory=false;
#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
    // Refuse when arming the shared receipt could change native HiZ/LOD
    // selection or interfere with another opaque replay consumer.
    markupInventory=markupOpaqueRequest_.epoch&&markupOpaqueRequest_.world&&
        markupOpaqueRequest_.width==sw&&markupOpaqueRequest_.height==sh&&
        sw>0&&sh>0&&std::size_t(sw)*sh<=markup::OpaqueMetadataReadback::MaxCapturePixels&&
        hdrFrame_&&mainPass.colorTarget.valid()&&mainPass.depthTarget.valid()&&
        mainPass.clearDepthEnabled&&mainPass.clearDepth==1.f&&
        !tileInventory&&!rigidInventory&&!receiverInventory&&!macroOpaqueTilePass_&&
        !macroTemporalTracking_&&!macroSurfaceRayEnabled_&&!capture&&
        !drawCallDebug_&&studioDebugMode_==0&&
        // Scene's separate selection mask is composited after opaque replay.
        // Authored evidence covers only main opaque depth, never that overlay.
        (!sceneSelectionOutline_||markupOpaqueRequest_.domain==markup::PixelOwnerDomain::AuthoredScene)&&
        !dynamicGiAtlas_.valid()&&!modelEnvironment_.valid()&&!rtReflectionsFrame_&&
        (!gpuModelCommandsReady_||(!gpuHiZEnabled_||!GpuDrawPolicy::current().hiZ))&&
        (!gpuModelCommandsReady_||std::none_of(modelItems_.begin(),modelItems_.end(),
            [](const ModelItem& item){return item.gpuLodFadeWidth>0;}))&&
        (dev_->info().backend==gfx::Backend::Metal||dev_->info().backend==gfx::Backend::Vulkan);
#endif
    if(tileInventory||rigidInventory||receiverInventory||markupInventory){
        macroSelectedCommands_.begin((tileInventory||markupInventory)?macro::maxSelectedOpaqueCommands:
            std::max(macro::maxRigidTemporalMembers,macro::maxTemporalReceiverSources));
        for(const auto& item:customOpaque_)if(!item.selected||!item.bind) {
            macroSelectedCommands_.block(macro::SelectedOpaqueBlocker::CustomOpaque);break;
        }
    }
    // Partition GPU-generated commands only on the ordinary offscreen
    // opaque view. Other consumers retain the original immutable commands.
    gpuHiZReplay_.clear();gpuHiZEarly_={};gpuHiZRetests_=0;
    const auto hiZAttachments=[&] {
        gfx::TextureInfo color{},depth{};
        return dev_->textureInfo(mainPass.colorTarget,color) && dev_->textureInfo(mainPass.depthTarget,depth) &&
            color.sampleCount==1 && depth.sampleCount==1 && depth.depthReplay && depth.format==gfx::PixelFormat::Depth &&
            color.width==sw && color.height==sh && depth.width==sw && depth.height==sh;
    };
    const auto hiZInstances=[&]() -> std::span<const float> {
        if(dev_->info().backend!=gfx::Backend::Metal)return {};
        const uint32_t n=GpuTwoPassOcclusion::packable(gpuModelRecords_.size());
        if(!n)return {};
        // Skip the upload for LOD-only views and unrelated primitives.
        // Final compatibility is checked against the actual sorted order.
        constexpr auto size=GpuOcclusionSpan::batchSize;
        bool possible=false;
        for(size_t i=0;i+size<=gpuModelSlots_.size();++i){
            const auto slot=gpuModelSlots_[i];
            if(slot>=n||slot%size||gpuModelSlots_[i+size-1]!=slot+size-1)continue;
            const auto& first=modelItems_[i];
            if(!first.gpuLodAvailable && first.prim==modelItems_[i+size-1].prim &&
               (first.flags&kDrawStatic)){possible=true;break;}
        }
        if(!possible)return {};
        gpuIcbInstancesScratch_.resize(size_t(n)*36);
        for(uint32_t i=0;i<gpuModelSlots_.size();++i){
            const uint32_t slot=gpuModelSlots_[i];
            if(slot<n&&!modelItems_[i].gpuLodAvailable)
                packModelInstance(modelItems_[i],1,{1,1,1,1},gpuIcbInstancesScratch_.data()+slot*36);
        }
        return gpuIcbInstancesScratch_;
    };
    const bool hiZPrepared=gpuHiZEnabled_&&GpuDrawPolicy::current().hiZ&&gpuModelCommandsReady_&&
        gpuEncodedBatches_.empty()&&!gpuAdaptiveInstancingFallback_&&
        geometryMainView_&&!auxiliaryModelPass_&&
        !capture&&!drawCallDebug_&&!studioDebugMode_&&!sceneSelectionOutline_&&
        !macroSelectedCommands_.active()&&!macroOpaqueTilePass_&&!macroSurfaceRayEnabled_&&
        mainPass.colorTarget.valid()&&mainPass.depthTarget.valid()&&
        mainPass.clearDepthEnabled&&mainPass.clearDepth==1.f&&sw>0&&sh>0&&hiZAttachments()&&
        gpuHiZ_.begin(*dev_,gpuModelCommands_,gpuModelSubmission_,gpuModelRecords_.size(),
                      viewProj_,uint32_t(sw),uint32_t(sh),hiZInstances());
    auto* orderedLod=hiZPrepared ? gpuModelCommands_.lodRuns(gpuModelFrame_,gpuModelSubmission_) : nullptr;
    const auto lodSource=hiZPrepared ? gpuHiZ_.early() : gfx::BufferHandle{};
    if(orderedLod && lodSource.valid())prepareOrderedLod(*orderedLod,lodSource,lodSource,false);
    if(capture) {
        cpuSection("main.captureBegin");
        capture=beginSceneCapture(sw,sh);
        customCaptureTaken_=capture&&customCaptureDemand_&&sceneColor_.valid();
    }
    cpuSection("main.opaqueMeshes");
    if(capture)macroSelectedCommands_.block(macro::SelectedOpaqueBlocker::SceneCapture);
    // Optional source construction outside the colour encoder; actual
    // native pipeline selection is checked in the encoder below.
    gfx::PipelineHandle& virtualLit=frame.virtualLit;
    if(!capture&&sunVsmColourRequested_&&prepareSunVsmColour(mainPass,sw,sh))
        virtualLit=sunVsmLitPipeline();
    // The original light map remains bound for every unsupported receiver.
    // The alternate shader evaluates ALL submitted lights, not a second
    // contribution added to the already accumulated map.
    LocalVsmSurfacePacket& surfaceLights=frame.surfaceLights;
    gfx::PipelineHandle& surfaceLit=frame.surfaceLit;
    if(!capture&&legacyVirtualDirectAllowed&&localVsmSurfaceRequested_&&!localVsmLumaSources_&&localVsmCasterPages_&&post_&&post_->active()&&
       geometryMainView_&&!auxiliaryModelPass_&&!probeBakePass_&&!hwShadowCompare_&&
       !drawCallDebug_&&!studioDebugMode_&&!sceneSelectionOutline_&&!rippleAtlasBinding_&&
       !surfaceGBufferRequested_&&!post_->wantsSurfaceGBuffer()&&!post_->wantsSpecularGBuffer()&&
       !post_->wantsMaterialReceiverPass()&&!post_->wantsSurfaceReceiverPass()&&
       !post_->temporalShadowResolve()&&!post_->temporalColorResolve()&&
       !macroSurfaceRayEnabled_&&!macroSelectedCommands_.active()&&!macroOpaqueTilePass_&&
       !rtReflectionsFrame_&&mainPass.colorTarget.valid()&&mainPass.depthTarget.valid()){
        gfx::TextureInfo colour{},depth{};
        if(dev_->textureInfo(mainPass.colorTarget,colour)&&dev_->textureInfo(mainPass.depthTarget,depth)&&
           colour.sampleCount==1&&depth.sampleCount==1&&depth.format==gfx::PixelFormat::Depth&&
           colour.width==sw&&colour.height==sh&&depth.width==sw&&depth.height==sh&&
           (colour.format==gfx::PixelFormat::RGBA8||colour.format==gfx::PixelFormat::RGBA16F)&&
           lights.buildLocalVsmSurfacePacket(*localVsmCasterPages_,surfaceLights)){
            surfaceLit=sunVsmColourResourcesCurrent()?sunVsmLitPipeline(true):localVsmSurfaceLitPipeline();
            // Model admission depends on the packet, not on mesh shader success.
            if(surfaceLights.valid()){
                localVsmSurfaceStats_.admitted=true;
                localVsmSurfaceStats_.bindingFence=surfaceLights.fence;
                localVsmSurfaceStats_.lights=size_t(surfaceLights.uniforms.info.x);
                localVsmSurfaceStats_.mapLights=size_t(surfaceLights.uniforms.info.y);
            }
        }
    }
    frame.surfaceLitCombined=sunVsmColourPass_;
    if (!capture) dev_->beginPass(mainPass);
    dev_->setViewport({0, 0, sw, sh});
    if (lighting.skyDome) drawSkyDome(sw, sh);   // behind everything drawn next (no depth test or write)
    for(uint32_t source=0;source<customOpaque_.size();++source) {
        auto& item=customOpaque_[source];
        if(!item.selected){if(item.ordinary)item.ordinary(*dev_);continue;}
        CustomOpaqueRecord record;
        if(macroSelectedCommands_.active()) {
            record=[this,source](macro::SelectedOpaqueCommand c){
                c.kind=macro::SelectedOpaqueKind::CustomOpaque;
                c.sourceSlot=source;c.owner=macro::selectedCustomOpaqueOwner(source);
                return macroSelectedCommands_.append(c);
            };
        }
        // A failed selected draw invalidates only the optional replay;
        // it must not be interpreted as a complete opaque inventory.
        if(!item.selected(*dev_,record)||!dev_->gpuHealthy())
            macroSelectedCommands_.block(macro::SelectedOpaqueBlocker::InvalidCommand);
    }
    dev_->setPipeline(litPipe_);
    uploadFrameUniforms(false);
    bindShadowMap(0);
    lights.bind(2, 1, 2);
    bindTraceTextures();
    gfx::PipelineHandle& opaqueMeshPipe=frame.opaqueMeshPipe;
    opaqueMeshPipe=litPipe_;
    auto drawItem = [&](const DrawItem& it,uint32_t mergedIndexCount=0) { drawMainMeshItem(frame,it,mergedIndexCount); };
    for (auto& it : items_) if (it.color.w >= 0.99f) {
        if ((it.flags & detail::kCompositeMainView) && geometryMainView_ &&
            !auxiliaryModelPass_ && !probeBakePass_ && !custom_.empty()) continue;
        drawItem(it);
    }
    if(opaqueMeshPipe!=litPipe_)dev_->setPipeline(litPipe_);
    // The per-phase profile also includes reflection/SSR replay. Snapshot
    // only the *first* main-camera opaque pass so a triangle is not counted
    // twice when the same visible surface is drawn for another target.
    const uint32_t opaqueStart = profile_.triangles[1];
    // Shared surface G-buffer (SurfaceGBuffer.h): only on request, the opaque models move into an
    // MRT pass over the same colour/depth (loaded), then the open pass resumes without clears.
    const gfx::TextureHandle opaqueColor = capture ? sceneColor_ : mainPass.colorTarget;
    const gfx::TextureHandle opaqueDepth = capture ? sceneDepth_ : mainPass.depthTarget;
    // With the forward model SSR the opaque models are drawn twice (capture, then shaded with SSR into the
    // main target): the G-buffer belongs to the second, final pass - the one PRISMA reads. Written into the
    // capture target instead, Metal showed an upside-down copy of the room over the frame (museum hall 6).
    frame.forwardSsrShade = capture && modelReflections() && hdrFrame_ && traceActive();
    const bool forwardSsrShade = frame.forwardSsrShade;
    section("main.gbufferModels");
    frame.gbufferPass = !forwardSsrShade && beginSurfaceGBufferPass(opaqueColor, opaqueDepth, sw, sh);
    const bool gbufferPass = frame.gbufferPass;
    if(gbufferPass||surfaceGBufferStatus_.requested)closeSunVsmColour();
    if(gbufferPass)macroSelectedCommands_.block(macro::SelectedOpaqueBlocker::SurfaceMrt);
    // First temporal graph route: canonical post owner, CPU-selected
    // rigid graphs only. Native MRT has no direct graph receipt yet;
    // preserve the ordinary colour draw and use exact metadata replay.
    const bool graphTemporalView=macroTemporalTracking_&&macroSurfaceRayEnabled_&&macroSurfaceRayTemporal_&&
        post_->acceptsMacroSurfaceRayTemporal()&&!post_->temporalShadowResolve()&&
        !gpuModelCommandsReady_&&!macroOpaqueTilePass_&&
        std::any_of(modelItems_.begin(),modelItems_.end(),[&](const ModelItem& it){
            return it.inView&&it.model&&it.mat&&it.mat->macroSurfaceRay&&!it.gpuIndexed.valid()&&
                (!it.model->hasPortableImageAlias()||(receiverInventory&&macroPortableReceiverCandidate(it)));
        });
    const char* receiverMrt=std::getenv("AIVERSE_MACRO_TEMPORAL_MRT");
    if(receiverMrt&&std::strcmp(receiverMrt,"1")==0&&receiverInventory&&!rigidInventory&&!graphTemporalView&&
       !gbufferPass&&!surfaceGBufferStatus_.requested&&mainPass.clearColorEnabled)
        macroReceiverMrtPass_=&mainPass;
    // First direct graph route: ordinary single-sample HDR colour/depth.
    // The opt-in canonical temporal route is current-only on graph
    // pixels. Other temporal, capture and G-buffer paths stay baked.
    macroSurfaceRayMainPass_=false;
    if(macroSurfaceRayEnabled_&&hdrFrame_&&!capture&&!gbufferPass&&(!macroTemporalTracking_||graphTemporalView)&&
       !macroReceiverMrtPass_&&!surfaceGBufferStatus_.requested&&!sceneSelectionOutline_&&
       !post_->wantsMaterialReceiverPass()&&!post_->wantsSurfaceReceiverPass()&&sw>0&&sh>0&&
       mainPass.colorTarget.valid()&&mainPass.depthTarget.valid()&&
       (dev_->info().backend==gfx::Backend::Metal||dev_->info().backend==gfx::Backend::Vulkan)){
        gfx::TextureInfo c{},d{};
        macroSurfaceRayMainPass_=dev_->textureInfo(mainPass.colorTarget,c)&&dev_->textureInfo(mainPass.depthTarget,d)&&
            c.width==sw&&c.height==sh&&d.width==sw&&d.height==sh&&
            c.format==gfx::PixelFormat::RGBA16F&&d.format==gfx::PixelFormat::Depth;
        // The native pipeline uses sampleCount=1. Where the RHI exposes
        // resource metadata, reject a multisampled target up front as well.
        if(macroSurfaceRayMainPass_){
            for(const auto& r:dev_->textureResources())
                if((r.handle==mainPass.colorTarget||r.handle==mainPass.depthTarget)&&r.sampleCount!=1)
                    macroSurfaceRayMainPass_=false;
        }
        macroSurfaceRayWidth_=uint32_t(sw);macroSurfaceRayHeight_=uint32_t(sh);
    }
    // Independent ray governor: consume the existing completed view
    // query before the first graph bind, whether or not tiles were enabled.
    // Disabled/incompatible views retire their CPU policy state. Never
    // reset an in-progress budget or borrow another view's timing.
    const uint64_t rayCeiling=macroSurfaceRayMainPass_?macroSurfaceRayBudget_.stats.limits.requestedSites:0;
    const auto rayLimits=post_?post_->macroSurfaceRayBudgetLimits(rayCeiling,
        macroSurfaceRayWidth_,macroSurfaceRayHeight_,macroSurfaceRayMainPass_&&macroSurfaceRayAdaptive_):
        macro::fixedSurfaceRayLimits(rayCeiling);
    macroSurfaceRayBudget_.begin(rayCeiling,rayLimits);
    const bool hiZPass=hiZPrepared&&!gbufferPass&&!surfaceGBufferStatus_.requested;
    if(hiZPass){
        gpuHiZEarly_=gpuHiZ_.early();
        if(gpuHiZEarly_.valid())gpuHiZReplay_.reserve(gpuModelRecords_.size());
    }
    {
        // Restrict the borrow to this synchronous ordinary colour pass.
        // Auxiliary capture and Hi-Z replays must not inherit it.
        struct ResetLocalSurface { const LocalVsmSurfacePacket*& packet;
            ~ResetLocalSurface(){packet=nullptr;}
        } resetLocalSurface{localVsmSurfaceModelPacket_};
        if(surfaceLights.valid()&&!gbufferPass&&
           !surfaceGBufferStatus_.requested&&!hiZPass)
            localVsmSurfaceModelPacket_=&surfaceLights;
        const char* prepassEnv=std::getenv("AIVERSE_DEPTH_PREPASS");
        const bool prepass=prepassEnv&&(prepassEnv[0]=='0'||prepassEnv[0]=='1')?prepassEnv[0]=='1':depthPrepassEnabled_;
        if(prepass&&geometryMainView_&&!auxiliaryModelPass_){
            depthPrepass_=true;renderModels(1);depthPrepass_=false;
            currentPipe_={};lastItem_=nullptr;
        }
        renderModels(1);
    }
    gpuHiZEarly_={};
    if(hiZPass){
        dev_->endPass();
        const auto deferred=gpuHiZ_.finish(*dev_,opaqueDepth);
        if(orderedLod && orderedLod->submitted)
            prepareOrderedLod(*orderedLod,deferred,lodSource,true);
        auto resume=mainPass;resume.clearColorEnabled=false;resume.clearDepthEnabled=false;
        dev_->beginPass(resume);dev_->setViewport({0,0,sw,sh});
        uploadFrameUniforms(false);bindShadowMap(0);
        currentPipe_={};lastItem_=nullptr;
        // Re-bind only items whose early submission actually used the
        // partition. The GPU zeroes non-candidates and still-hidden draws.
        const auto original=gpuModelCommands_.output(gpuModelFrame_,gpuModelSubmission_);
        for(size_t i=0;i<gpuHiZReplay_.size();){
            const auto& span=gpuHiZReplay_[i];
            if(span.mask==GpuOcclusionSpan::orderedMask){
                ++i;
                if(drawOrderedLod(*orderedLod,span.slot,true))continue;
                // The late encoder can reject an entire run. Retry only the
                // previously partitioned slots in the exact same order.
                const auto& page=orderedLod->pages[span.slot];
                for(const auto index:std::span(orderedLod->items).subspan(page.begin,page.end-page.begin)){
                    const auto& item=modelItems_[index];
                    const GpuOcclusionSpan retry{index,gpuModelSlots_[index],item.gpuLodPart ? 1u : 3u};
                    GpuOcclusionSpan::Result sent{};
                    if(drawModelBatch(&index,1,1,false)){
                        sent=retry.submit(deferred,original,[&](auto args,size_t offset){
                            return dev_->drawIndexedGpuIndirect(args,offset);
                        });
                        gpuHiZRetests_+=GpuOcclusionSpan::count(sent.partitioned);
                        drawCalls_+=GpuOcclusionSpan::count(sent.issued);
                        profile_.draws[1]+=GpuOcclusionSpan::count(sent.issued);
                        lastItem_=&item;
                    }
                    if(sent.issued!=retry.mask){
                        currentPipe_={};lastItem_=nullptr;
                        drawModelBatch(&index,1,1);
                    }
                }
                continue;
            }
            if (modelItems_[span.item].gpuLodFadeWidth>0) {
                if (const size_t run=submitGpuLodRun({},std::span(gpuHiZReplay_).subspan(i),deferred,original)) {
                    i+=run;
                    continue;
                }
            }
            ++i;
            if(span.mask==GpuOcclusionSpan::batchMask){
                uint32_t items[GpuOcclusionSpan::batchSize];
                for(uint32_t k=0;k<GpuOcclusionSpan::batchSize;++k)items[k]=span.item+k;
                if(drawModelBatch(items,GpuOcclusionSpan::batchSize,1,false,true) &&
                   gpuHiZ_.drawPacked(*dev_,deferred,span.slot)){
                    gpuHiZRetests_+=GpuOcclusionSpan::batchSize;
                    ++drawCalls_;++profile_.draws[1];
                    lastItem_=&modelItems_[span.item];
                }else{
                    currentPipe_={};lastItem_=nullptr;
                    for(const auto item:items)drawModelBatch(&item,1,1);
                }
                continue;
            }
            GpuOcclusionSpan::Result result{};
            if (drawModelBatch(&span.item,1,1,false)) {
                result=span.submit(deferred,original,[&](auto args,size_t offset) {
                    return dev_->drawIndexedGpuIndirect(args,offset);
                });
                gpuHiZRetests_+=GpuOcclusionSpan::count(result.partitioned);
                drawCalls_+=GpuOcclusionSpan::count(result.issued);
                profile_.draws[1]+=GpuOcclusionSpan::count(result.issued);
                lastItem_=&modelItems_[span.item];
            }
            if(result.issued!=span.mask){
                // Even the unpartitioned indirect route failed. An opaque
                // CPU fallback cannot introduce holes or alpha overdraw.
                currentPipe_={};lastItem_=nullptr;
                drawModelBatch(&span.item,1,1);
            }
        }
    }
    closeSunVsmColour();
    macroSurfaceRayMainPass_=false;
    macroReceiverMrtPass_=nullptr;
    const uint32_t opaqueEnd=profile_.triangles[1];
    section("main.afterModels");
    if (gbufferPass) endSurfaceGBufferPass(opaqueColor, opaqueDepth, sw, sh);
    // This is the actual main-camera opaque pass; before this point
    // modelViewProvenance describes staging decisions only.
    modelSubmissionMainEncoded_=true;
    profile_.cameraModelTriangles += uint32_t(opaqueEnd - opaqueStart);
    if (!sceneSelectionOutline_) {
        if(macroSelectedCommands_.active()&&std::any_of(modelItems_.begin(),modelItems_.end(),
                [](const ModelItem& item){return item.inView&&item.outline.w>0.f;}))
            macroSelectedCommands_.block(macro::SelectedOpaqueBlocker::Outline);
        renderModels(3); // legacy game outline; editor uses a depth-tested mask
    }
    if (capture) {
        section("main.captureReplay");
        endSceneCapture(mainPass, sw, sh,captureOptimization&&!captureTransferDisabled_); dev_->setViewport({0, 0, sw, sh});
        // CPU attribution only: the GPU encoder opened by the replay can
        // also contain later draws, so its timeline is not a copy-only timer.
        cpuSection("main.captureRestore");
        macroSlabCaptureReady_=slabDemand&&ssrThisFrame_&&dev_->gpuHealthy()&&
            sceneColor_.valid()&&sceneDepth_.valid()&&sceneColor_!=mainPass.colorTarget&&sceneDepth_!=mainPass.depthTarget;
        // endSceneCapture opens a new encoder. Restore camera and lighting
        // for the transparent draws that follow the fullscreen copy.
        if (!forwardSsrShade) {
            const auto nextSeed=ssrFrameSeed_;
            ssrFrameSeed_=nextSeed-1;
            uploadFrameUniforms(false);
            ssrFrameSeed_=nextSeed;
        }
        // The blit binds scene color at slot 0; model shaders expect the sun depth map there.
        bindShadowMap(0);
        // Read the first opaque pass while shading into a different target (no feedback).
        if (forwardSsrShade) {
            cpuSection("main.captureSsrModels");
            const bool shadedGbuffer = beginSurfaceGBufferPass(mainPass.colorTarget, mainPass.depthTarget, sw, sh);
            uploadFrameUniforms(false); renderModels(1);
            if (shadedGbuffer) endSurfaceGBufferPass(mainPass.colorTarget, mainPass.depthTarget, sw, sh);
        }
    }
    cpuSection("main.opaqueFinalize");
    if(macroSelectedCommands_.active()&&mirrorReady_&&mirrorStats_.active>=0&&
       size_t(mirrorStats_.active)<planarMirrors_.size()&&mirrorPipe_.valid())
        macroSelectedCommands_.block(macro::SelectedOpaqueBlocker::Mirror);
    drawPlanarMirrorSurface();   // opaque: before translucent meshes, so glass in front stays on top
    const bool macroCommandsComplete=macroSelectedCommands_.seal();
#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
    if(markupInventory&&macroCommandsComplete)captureMarkupOpaque(mainPass,sw,sh);
    markupOpaqueRequest_={};
#endif
    finishMacroTemporalOpaque(mainPass, sw, sh, rigidInventory, receiverInventory, macroCommandsComplete);   // Renderer3DOpaqueReplay.cpp
    renderMacroOpaqueTiles(mainPass, sw, sh, macroCommandsComplete);   // Renderer3DOpaqueReplay.cpp
}

// The frame's opaque mesh encoder: receiver pipelines (local VSM surface, sun VSM colour) with fallbacks.
// Used by renderMainOpaque for opaque meshes and again by renderTransparentMeshes for non-water meshes.
void Renderer3D::drawMainMeshItem(MainViewFrame& frame, const DrawItem& it, uint32_t mergedIndexCount) {
    gfx::PipelineHandle& surfaceLit=frame.surfaceLit;
    const bool surfaceLitCombined=frame.surfaceLitCombined;
    LocalVsmSurfacePacket& surfaceLights=frame.surfaceLights;
    gfx::PipelineHandle& virtualLit=frame.virtualLit;
    gfx::PipelineHandle& opaqueMeshPipe=frame.opaqueMeshPipe;
    bool virtualReceiver=false,surfaceReceiver=false;
    // Untagged glossy puddles can also select the water branch in the
    // ordinary lit shader. Keep them on that established path.
    const bool combinedSurface=sunVsmColourPass_;
    if(surfaceLit.valid()&&combinedSurface==surfaceLitCombined&&it.color.w>=.99f&&it.specular<.85f&&
       !(it.flags&(kDrawWaterSurface|kDrawNereidCascade|kDrawUnlit|kDrawNoReceiveShadow))&&
       surfaceLights.fence==dev_->gpuSubmissionFence()){
        if(dev_->setPipelineChecked(surfaceLit)&&(!combinedSurface||bindSunVsmReceiverTextures())){
            dev_->setUniforms(3,&surfaceLights.uniforms,sizeof(surfaceLights.uniforms));
            dev_->setTexture(localVsmSurfaceAtlasSlot(combinedSurface),surfaceLights.atlas);
            dev_->setTexture(localVsmSurfaceTableSlot(combinedSurface),surfaceLights.table);
            dev_->setTexture(localVsmSurfaceSpotSlot(combinedSurface),surfaceLights.spot);
            opaqueMeshPipe=surfaceLit;surfaceReceiver=true;virtualReceiver=combinedSurface;
        }else ++localVsmSurfaceStats_.pipelineFallbacks;
    }
    if(surfaceLit.valid()&&!surfaceReceiver){
        dev_->setPipeline(litPipe_);opaqueMeshPipe=litPipe_;
    }
    // The transparent path later owns its own blend pipeline. Never
    // change it here, and keep water/no-receive/unlit on the legacy PSO.
    if(!surfaceReceiver&&sunVsmColourPass_&&it.color.w>=.99f){
        const bool wants=!(it.flags&(kDrawWaterSurface|kDrawNereidCascade|kDrawUnlit|kDrawNoReceiveShadow));
        if(wants&&virtualLit.valid()&&sunVsmColourResourcesCurrent()){
            if(opaqueMeshPipe==virtualLit||dev_->setPipelineChecked(virtualLit)){
                virtualReceiver=bindSunVsmReceiverTextures();
                if(virtualReceiver)opaqueMeshPipe=virtualLit;
            }
        }
        if(!virtualReceiver){
            if(wants)++sunVsmLightingStats_.pipelineFallbacks;
            // A failed checked bind may have changed native state even
            // though it returned false; always restore the ordinary PSO.
            dev_->setPipeline(litPipe_);opaqueMeshPipe=litPipe_;
        }
    }
    if(!bindMeshDrawState(it))return;
    dev_->setVertexBuffer(it.mesh->vb);
    dev_->setIndexBuffer(it.mesh->ib);
    const uint32_t drawCount=mergedIndexCount?mergedIndexCount:
        (it.waterIndexCount?it.waterIndexCount:it.mesh->indexCount);
    if(surfaceReceiver){
        if(dev_->drawIndexedChecked(drawCount,it.waterFirstIndex,0,1,true)){
            ++localVsmSurfaceStats_.meshDraws;
            if(virtualReceiver)++localVsmSurfaceStats_.combinedMeshDraws;
        }else{
            if(!dev_->gpuHealthy())return;
            ++localVsmSurfaceStats_.pipelineFallbacks;
            if(virtualReceiver)++sunVsmLightingStats_.pipelineFallbacks;
            surfaceReceiver=false;virtualReceiver=false;opaqueMeshPipe=litPipe_;
            if(!dev_->setPipelineChecked(litPipe_))return;
            dev_->drawIndexed(drawCount,it.waterFirstIndex);
        }
    }else if(virtualReceiver){
        if(!dev_->drawIndexedChecked(drawCount,it.waterFirstIndex,0,1,true)){
            // Native checked draw refuses before encoding on a healthy
            // device. Do not retry after device loss.
            if(!dev_->gpuHealthy())return;
            ++sunVsmLightingStats_.pipelineFallbacks;
            virtualReceiver=false;opaqueMeshPipe=litPipe_;
            if(!dev_->setPipelineChecked(litPipe_))return;
            dev_->drawIndexed(drawCount,it.waterFirstIndex);
        }
    }else dev_->drawIndexed(drawCount,it.waterFirstIndex);
    if(sunVsmColourPass_&&it.color.w>=.99f){
        if(virtualReceiver)++sunVsmLightingStats_.meshDraws;
        else ++sunVsmLightingStats_.conventionalMeshDraws;
    }
    if(macroSelectedCommands_.active()&&it.color.w>=.99f){
        macro::SelectedOpaqueCommand cmd;
        cmd.kind=macro::SelectedOpaqueKind::Mesh;
        cmd.sourceSlot=uint32_t(&it-items_.data());
        cmd.owner=macro::selectedOpaqueOwner(true,cmd.sourceSlot);
        cmd.pipeline=litPipe_;cmd.vertex=it.mesh->vb;cmd.index=it.mesh->ib;
        cmd.cpu={drawCount,1,it.waterFirstIndex,0,0};
        macroSelectedCommands_.append(cmd);
    }
    ++drawCalls_;
    // drawItem is only used by the current camera's colour pass.
    profile_.cameraMeshTriangles += uint64_t(drawCount) / 3;
}

} // namespace aiverse::render
