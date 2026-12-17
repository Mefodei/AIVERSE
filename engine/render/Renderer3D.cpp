#include "CompositeMesh.h"
#include "Renderer3D.h"
#include "VirtualShadowSurfaceLights.h"
#include "Renderer3DDrawUniforms.h"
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

void Renderer3D::render(const gfx::PassDesc& screenPass, PostProcess* post) {
    // The primary roster is sealed against later auxiliary-pass submissions.
    closeSunVsmColour();
    sunVsmCasterCollecting_=false;
    automaticAoCaptureAllowed_=false;
    renderSections_.clear(); sectionName_ = nullptr;
    nereidCaptureControlStats_={};
    if(dev_)checkGpuDevice(*dev_);
    drawCalls_ = 0;
    macroSlabCaptureReady_=false;macroSlabDraws_=0;
    // Explicit experiment only; the default rendering route is unchanged.
    if(!checkedModelMacroPlan_.valid()&&!macroOpaqueTilePass_&&post&&post->active())
        if(const char* enabled=std::getenv("AIVERSE_MACRO_LOCAL_TILES");enabled&&std::strcmp(enabled,"1")==0)
            enableMacroLocalTiles();
    // Synchronize persistent scene staging before any rendering passes.
    // Model shader bindings and GPU culling remain on the legacy path.
    section("scene.prepare");
    if(sunVsmFeedbackEpoch_ && !sunVsmBorrowRequested_&&!sunVsmAudienceChanged_&&sunVsmAudience_.unrestricted()&&
       sunVsmAudience_.layers==visibilityMask_&&geometryMainView_ && (hasShadowBounds_||sunVsmSourceBounds_.set) &&
       quality_==ShadowQuality::High && post && post->active() &&
       dev_->supportsPersistentDepthAtlas()) {
        if(!sunVsmReceiverFeedback_) {
            sunVsmReceiverFeedback_=std::make_shared<SunShadowReceiverFeedback>();
            sunVsmReceiverFeedback_->initialize(*dev_);
        }
        const auto source=sunVsmSourceBounds_.set?sunVsmSourceBounds_:shadowBoundsState();
        sunVsmFeedbackPrepared_=sunVsmReceiverFeedback_->prepare(lighting.sunDir,
            {source.lo,source.hi},cam_.target,sunVsmFeedbackEpoch_,sunVsmAudience_);
    }
    sunVsmSecondaryFeedbackPrepared_=false;
    if(sunVsmSecondaryFeedback_&&sunVsmSecondaryFeedbackEpoch_&&!sunVsmCasterRequested_&&
       !sunVsmFeedbackEpoch_&&geometryMainView_&&!auxiliaryModelPass_&&
       sunVsmSecondaryFeedbackAudience_.layers==visibilityMask_&&
       post&&post->active()&&dev_->gpuHealthy()){
        const auto& b=sunVsmSecondaryFeedbackBounds_;
        sunVsmSecondaryFeedbackPrepared_=sunVsmSecondaryFeedback_->prepare(lighting.sunDir,
            {b.lo,b.hi},cam_.target,sunVsmSecondaryFeedbackEpoch_,sunVsmSecondaryFeedbackAudience_);
    }
    const bool legacyGround=localVsmCasterRequested_&&!localVsmLumaSources_&&!localVsmSurfaceRequested_;
    const bool legacyVirtualDirectAllowed=!post||!post->active()||post->allowsLegacyLocalVsmDirect();
    const bool localOwnerAllowed=localVsmLumaSources_?lights.count()==0:legacyVirtualDirectAllowed;
    if(localOwnerAllowed&&localVsmFeedbackEpoch_&&geometryMainView_&&!auxiliaryModelPass_&&
       (localVsmLumaSources_||lights.quality()==LightQuality::High)&&(legacyGround||(post&&post->active()))&&
       (!localVsmSurfaceRequested_||(lights.count()<=kLocalVsmSurfaceLights&&!lights.staticPointLightsActive()))&&
       dev_->supportsPersistentDepthAtlas()){
        if(!localVsmRegistry_)localVsmRegistry_=std::make_shared<VirtualShadowLightRegistry>();
        const bool registered=localVsmLumaSources_?
            localVsmRegistry_->prepare(*localVsmLumaSources_,cam_.target,localVsmFeedbackEpoch_,localVsmFaceBudget_):
            localVsmRegistry_->prepare(lights.submittedLights(),cam_.target,localVsmFeedbackEpoch_,localVsmFaceBudget_);
        if(registered&&legacyGround)localVsmGroundPrepared_=true;
        else if(registered){
            if(!localVsmFeedback_){
                localVsmFeedback_=std::make_shared<LocalShadowReceiverFeedback>();
                localVsmFeedback_->initialize(*dev_);
            }
            localVsmFeedbackPrepared_=localVsmFeedback_->prepare(localVsmRegistry_->projections());
        }
    }
    syncPersistentModels();
    // GPU command generation must complete encoding before render passes.
    // Metal guarantees command order between compute and render encoders.
    prepareGpuModelDraws();
    // GPU ICB material resources are now grouped by exact VT atlas,
    // page-table and R8 alpha identity. Ineligible mixed/graph/deformed
    // materials still use the ordinary CPU renderer.
    prepareOcclusion();
    // Reflection probes: capture pending ones (own sun shadow per probe, so before the main one),
    // then choose the probes the model shaders see this frame.
    section("probes.bake");
    bakeReflectionProbes(post);
    updateActiveReflectionProbes();
    section("rt.prepare");
    // Opt-in ray tracing scene: BLAS/TLAS builds (+ debug ray query) before any render pass.
    // RT reflections of the post chain switch the scene on and receive TLAS + material tables.
    if(post&&post->active())post->prepareOpaqueAoGeometry(*this);
    const bool rtRequested = prepareRayTracedReflections(post);
    updateRayTracingScene();
    const bool rtPublished = rtRequested && publishRayTracedReflections(post);
    rtReflectionsFrame_ = rtPublished && post->wantsRayTracedReflections();
    // RT reflections replace the model's environment specular in the post composite: the forward
    // model SSR (trace tier) would add a second reflection on the same pixels, so it pauses while
    // the frame has a traced scene (water SSR keeps running).
    // ---- shadow pass
    section("shadow.sun");
    if (quality_ != ShadowQuality::Off && shadowMap_.valid()) {
        gfx::PassDesc sp;
        sp.depthTarget = shadowMap_;
        sp.clearColorEnabled = false;
        sp.clearDepthEnabled = true;
        dev_->beginPass(sp);
        dev_->setViewport({0, 0, shadowSize_, shadowSize_});
        dev_->setPipeline(shadowPipe_);
        uploadFrameUniforms(true);
        for (auto& it : items_) {
            if (it.flags & (kDrawNoCastShadow | kDrawUnlit) || it.color.w < 0.99f) continue;
            DrawUniforms u{};
            std::memcpy(u.model, it.model.m, sizeof u.model);
            dev_->setUniforms(0, &u, sizeof u);
            dev_->setVertexBuffer(it.mesh->vb);
            dev_->setIndexBuffer(it.mesh->ib);
            dev_->drawIndexed(it.mesh->indexCount);
            ++drawCalls_;
        }
        renderModels(0);
        for (auto& fn : customShadow_) fn(*dev_);
        dev_->endPass();
    }
    section("shadow.sunFar");
    renderFarSunShadow();
    if(sunVsmCasterPages_){
        section("shadow.vsmPages");
        renderSunVsmCasterPages();
    }

    if(post&&post->active())post->acceptLocalVsmShadowPacket(*this);
    section("shadow.spot");
    renderSpotShadow();   // High: the main spot light's shadow map (Renderer3DReflect.cpp)
    section("lights.map");
    // Legacy direct light owner only. Luma's maps belong to its own
    // sidecar and must not also attenuate or duplicate legacy sources.
    lights.clearLocalVsmLightMap();
    if(legacyVirtualDirectAllowed&&localVsmCasterPages_&&!localVsmLumaSources_&&!localVsmSurfaceRequested_&&geometryMainView_&&!auxiliaryModelPass_)
        lights.acceptLocalVsmLightMap(*localVsmCasterPages_);
    lights.renderMap();
    section("vt.feedback");


    // Virtual-texture feedback must run between render passes: the main
    // scene pass stays open for UI and must never be interrupted.
    // Skip when an asynchronous readback is outstanding; streaming
    // completion/pumping is owned by the application frame coordinator.
    const bool feedbackProducerConfigured =
        (feedbackMeshPipeline_.valid() && feedbackMeshBinder_) ||
        (feedbackModelPipeline_.valid() && feedbackModelBinder_) ||
        (feedbackMaskedModelPipeline_.valid() && feedbackMaskedModelBinder_) ||
        (feedbackLodModelPipeline_.valid() && feedbackLodModelBinder_) ||
        (feedbackMaskedLodModelPipeline_.valid() && feedbackMaskedLodModelBinder_) ||
        feedbackDeformedModelDraw_ || !customFeedback_.empty();
    if (feedbackScheduler_) {
        // A multi-domain coordinator owns its individual feedback passes,
        // filters model page IDs by domain, and routes readback only to the
        // matching streamer. Never submit the legacy single pass as well.
        feedbackScheduler_(*this);
    } else if (feedbackPass_ && feedbackPass_->ready() &&
               !feedbackPass_->pending() && !feedbackPass_->readyToSubmit() &&
               feedbackProducerConfigured) {
        renderVirtualTextureFeedback(*feedbackPass_,
                                     feedbackMeshPipeline_,
                                     feedbackMeshBinder_);
    }

    // ---- main pass (left open for the caller's UI; with a post hook: the hook's scene target)
    post_ = post && post->active() ? post : nullptr;
    // One recipe for both reflection paths: an authored PRISMA screenSpaceReflections effect also sets
    // the ray of the forward (water/model) SSR; otherwise setScreenReflections() applies.
    ssrFrameDistance_ = ssrDistance_; ssrFrameThickness_ = ssrThickness_; ssrFrameSteps_ = ssrSteps_;
    if (float distance = 0.f, thickness = 0.f; post_) {
        int steps = 0;
        if (post_->screenReflectionRay(distance, thickness, steps)) {
            if (std::isfinite(distance) && distance > 0.f) ssrFrameDistance_ = std::min(distance, 1000.f);
            if (std::isfinite(thickness) && thickness > 0.f) ssrFrameThickness_ = std::min(thickness, 20.f);
            if (steps > 0) ssrFrameSteps_ = std::clamp(steps, 4, 64);
        }
    }
    postOut_ = screenPass;
    const int sw = sceneW_ > 0 ? sceneW_ : dev_->framebufferWidth(), sh = sceneH_ > 0 ? sceneH_ : dev_->framebufferHeight();
    if(post_)post_->requestMacroTileComposition(bool(macroOpaqueTilePass_)&&!drawCallDebug_&&studioDebugMode_==0);
    const gfx::PassDesc mainPass = post_ ? post_->scenePass(screenPass, sw, sh) : screenPass;
    resolvedDepthSource_=post_?mainPass.depthTarget:gfx::TextureHandle{};
    hdrFrame_ = post_ && post_->linearScene();
    gfx::TextureInfo rippleTargetInfo{};
    auto rippleTargetFormat=hdrFrame_?gfx::PixelFormat::RGBA16F:gfx::PixelFormat::RGBA8;
    if(mainPass.colorTarget.valid()&&dev_->textureInfo(mainPass.colorTarget,rippleTargetInfo))
        rippleTargetFormat=rippleTargetInfo.format;
    resolveNereidMobilePrograms(rippleTargetFormat); // deferred mobile water builds: fall back on failure
    prepareRippleAtlas(rippleTargetFormat); // before any main-view encoder opens
    nereidDualReflectionPipelineReady_=prepareNereidDualReflectionPipeline(rippleTargetFormat);
    macroTemporalTracking_=hdrFrame_&&post_->temporalColorResolve();
    // scenePass resets view-local RT data. Republish for the early opaque
    // consumer; the final lighting snapshot is still published at frame end.
    if(rtPublished && post_ && post_->opaqueIndirectDiffuseTargetBudget())
        refreshRayTracedReflectionLights(post_);
    lights.setLinearScene(hdrFrame_);
    section("reflection.water");
    lights.refreshRasterSurfaceMapIfNeeded();
    renderReflection();
    section("reflection.mirror");
    renderPlanarMirrors();   // planar mirrors (Renderer3DMirror.cpp): own pass, before the main pass
    // Exclude shadow, probe and reflection passes from the visible-colour ID range.
    debugMainDrawId_ = 0;
    const bool savedAuxiliary=auxiliaryModelPass_, savedProfiling=profiling_, savedDrawDebug=drawCallDebug_;
    auxiliaryModelPass_=true; profiling_=false; drawCallDebug_=false;
    // Optional material-receiver side pass. Only explicitly enabled post
    // processors can request it. The normal rendering path and all existing
    // PBR shaders are unchanged when the hook is absent. The second material
    // target owns its OWN depth (the main scene depth has not been drawn yet).
    receiverBoxes_.clear();
    if(post_ && hdrFrame_)post_->receiverBounds(receiverBoxes_);
    if(post_ && hdrFrame_ && post_->wantsMaterialReceiverPass()) {
        section("luma.materialReceiver");
        auto receiver=post_->materialReceiverPass(sw,sh);
        if(receiver.colorTarget.valid() && receiver.depthTarget.valid()) {
            dev_->beginPass(receiver);
            dev_->setViewport({0,0,sw,sh});
            lumaMaterialCapture_=true;
            uploadFrameUniforms(false);
            renderModels(1);
            for(auto& fn:customMaterialReceiver_)fn(*dev_);
            lumaMaterialCapture_=false;
            dev_->endPass();
            if(!checkedReceiverFrame_.failed())post_->materialReceiverPublished(receiver.colorTarget,sw,sh);
        }
    }
    // Optional second receiver: physical world normal and roughness. Source
    // PBR material computations are identical to the primary material pass.
    // It is never requested by existing PostProcess implementations.
    if(post_ && hdrFrame_ && post_->wantsSurfaceReceiverPass()) {
        section("luma.surfaceReceiver");
        auto surface=post_->surfaceReceiverPass(sw,sh);
        if(surface.colorTarget.valid() && surface.depthTarget.valid()) {
            dev_->beginPass(surface);
            dev_->setViewport({0,0,sw,sh});
            lumaSurfaceCapture_=true;
            uploadFrameUniforms(false);
            renderModels(1);
            for(auto& fn:customSurfaceReceiver_)fn(*dev_);
            lumaSurfaceCapture_=false;
            dev_->endPass();
            if(!checkedReceiverFrame_.failed())post_->surfaceReceiverPublished(surface.colorTarget,sw,sh);
        }
    }
    receiverBoxes_.clear();
    // Exclude shadow, probe and reflection passes from the visible-colour ID range.
    debugMainDrawId_ = 0;
    auxiliaryModelPass_=savedAuxiliary; profiling_=savedProfiling; drawCallDebug_=savedDrawDebug;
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
    gfx::PipelineHandle virtualLit{};
    if(!capture&&sunVsmColourRequested_&&prepareSunVsmColour(mainPass,sw,sh))
        virtualLit=sunVsmLitPipeline();
    // The original light map remains bound for every unsupported receiver.
    // The alternate shader evaluates ALL submitted lights, not a second
    // contribution added to the already accumulated map.
    LocalVsmSurfacePacket surfaceLights;
    gfx::PipelineHandle surfaceLit{};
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
    const bool surfaceLitCombined=sunVsmColourPass_;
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
    gfx::PipelineHandle opaqueMeshPipe=litPipe_;
    auto drawItem = [&](const DrawItem& it,uint32_t mergedIndexCount=0) {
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
    };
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
    const bool forwardSsrShade = capture && modelReflections() && hdrFrame_ && traceActive();
    section("main.gbufferModels");
    const bool gbufferPass = !forwardSsrShade && beginSurfaceGBufferPass(opaqueColor, opaqueDepth, sw, sh);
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
    if(rigidInventory&&macroCommandsComplete&&!macroPortableReplaySeen_&&!macroTemporalStamp_.uncertain&&!macroTemporalStamp_.surfaceGraphMembers&&
       macroTemporalStamp_.count==modelItems_.size()&&
       macroTemporalStamp_.depthMembers==modelItems_.size()&&
       macroSelectedCommands_.commands().size()==modelItems_.size()){
        std::array<bool,macro::maxRigidTemporalMembers> seen{};
        bool exact=true;
        for(const auto& cmd:macroSelectedCommands_.commands()){
            if(!macro::validSelectedOpaqueCommand(cmd)||cmd.kind==macro::SelectedOpaqueKind::Mesh||
               cmd.gpuSelected()||cmd.instancePalette||cmd.macroMode<2||
               cmd.sourceSlot>=modelItems_.size()||seen[cmd.sourceSlot]||
               !modelItems_[cmd.sourceSlot].macroTemporalDepthEncoded){
                exact=false;break;
            }
            seen[cmd.sourceSlot]=true;
        }
        if(exact){
            macro::RigidTemporalFrame proof{macroTemporalIdentityStamp_,modelItems_.front().world,true};
            if(macro::validRigidTemporalFrame(proof))macroRigidMotion_=proof;
        }
    }
    // A certified exclusive rigid node already has actual-depth motion
    // without an additional raster pass or receiver history. Keep that
    // fast path even when the multi-source option is enabled.
    if(receiverInventory&&macroCommandsComplete&&macroTemporalStamp_.depthMembers&&
       !macroRigidMotion_.certified&&!macroReceiverFrame_.encoded)
        replayMacroTemporalReceivers(*post_,mainPass,sw,sh);
    // The local native replay has independently checked every draw. Even
    // if it fails or is unavailable, never permit whole-view colour/motion
    // fallback for an opted-in portable frontier (including its neighbours).
    if(macroPortableReplaySeen_){
        macroTemporalStamp_.uncertain=true;macroTemporalIdentityStamp_.uncertain=true;
    }
    // Close only the actual final opaque pass. Never touch a swapchain/LDR
    // target, a shadow/SSR capture, or the whole-view SSAA path. The post
    // owner must explicitly publish this same storage-capable scene texture.
    auto macroPass=std::move(macroOpaqueTilePass_);macroOpaqueTilePass_={};
    const uint64_t macroBudget=std::exchange(macroOpaqueTileSampleBudget_,0);
    const uint32_t macroJobs=std::exchange(macroOpaqueTileMaxJobs_,0);
    const auto macroOrder=std::exchange(macroOpaqueTileOrder_,macro::ScreenTileOrder::Scanline);
    const bool automaticMacro=std::exchange(macroLocalTilesRequested_,false);
    macroOpaqueTileSampleFormat_=gfx::PixelFormat::RGBA16F;
    if(macroCommandsComplete&&macroPass&&post_&&hdrFrame_&&!drawCallDebug_&&studioDebugMode_==0&&
       mainPass.colorTarget.valid()&&mainPass.depthTarget.valid()&&
       post_->macroTileCompositionTarget()==mainPass.colorTarget){
        macro::ScreenTilePlan plan;
        const uint64_t fence=dev_->gpuSubmissionFence();
        // The post owner supplies a separate history for each stable view.
        // Begin even for a zero-capacity plan: failed/absent work must not
        // seed the next frame. CPU serial only controls scheduling history.
        auto* history=automaticMacro?post_->macroTileHistory():nullptr;
        if(history)history->begin(dev_->frameSerial(),uint32_t(sw),uint32_t(sh));
        struct FinishMacroHistory {
            macro::ScreenTileHistory* history;
            ~FinishMacroHistory(){if(history)history->finish();}
        } finishMacroHistory{history};
        uint64_t effectiveBudget=macroBudget;
        uint32_t jobs=macroJobs;
        if(automaticMacro){
            const auto limits=history?history->replayGovernor().limits():macro::AdaptiveReplayLimits{};
            macroLocalTileStats_.adaptive=limits;
            const uint32_t stableJobs=macroTileScratch_.availableStableJobs(*dev_);
            const uint32_t submissionJobs=macroTileScratch_.availableStableJobs(*dev_,limits.submissionJobs);
            macroLocalTileStats_.submissionJobLimit=submissionJobs;
            // Record an eligible demand even when the previous camera
            // used all slots. Otherwise late views can never join rotation.
            jobs=std::min({macroJobs,limits.viewJobs,macroTileDemandCollector_.stats().uniqueTiles});
            if(macroBudget<4u||!fence||!dev_->gpuHealthy())jobs=0;
            if(jobs){
                uint64_t cost=0;
                if(dynamicGiAtlas_.valid()||modelEnvironment_.valid()||rtReflectionsFrame_||
                   !macro::selectedOpaqueReplayCost(*dev_,macroSelectedCommands_.commands(),cost)||
                   !std::all_of(macroSelectedCommands_.commands().begin(),macroSelectedCommands_.commands().end(),
                       [this](const auto& c){return c.kind==macro::SelectedOpaqueKind::Mesh?
                           canBindMacroTileMesh(c):canBindMacroTileModel(c);})){
                    macroLocalTileStats_.unsupportedScene=true;jobs=0;
                }else{
                    macroLocalTileStats_.replayDrawsPerPass=cost;
                    const uint32_t limited=macro::limitScreenTileReplayJobs(jobs,cost,macro::maxSelectedOpaqueReplayDraws);
                    macroLocalTileStats_.drawLimitedJobs=jobs-limited;jobs=limited;
                }
            }
            macroLocalTileStats_.fairness=macroReplayViewScheduler_.claim(fence,
                history?history->replayViewIdentity():0u,jobs,stableJobs,submissionJobs);
            jobs=macroLocalTileStats_.fairness.jobs;
            effectiveBudget=std::min(macroBudget,uint64_t(jobs)*macro::screenTileSide*
                macro::screenTileSide*limits.samplesPerPixel);
            macroLocalTileStats_.adaptiveSampleBudget=effectiveBudget;
            macroLocalTileStats_.replayJobLimit=jobs;
        }
        const auto preferences=history?history->preferences():std::span<const macro::ScreenTilePreference>{};
        const auto quality=automaticMacro?macro::ScreenTileQualityPolicy::CoverageFirst:
            macro::ScreenTileQualityPolicy::QualityFirst;
        const bool validPlan=fence&&dev_->gpuHealthy()&&planMacroTiles(effectiveBudget,jobs,plan,macroOrder,preferences,quality)&&
            plan.width==uint32_t(sw)&&plan.height==uint32_t(sh);
        if(automaticMacro&&validPlan){
            macroLocalTileStats_.uniqueDemands=plan.uniqueDemands;
            macroLocalTileStats_.skippedTiles=plan.skippedTiles;
            macroLocalTileStats_.downgradedTiles=plan.downgradedTiles;
            macroLocalTileStats_.plannedSamples=plan.sampleCount;
            for(const auto& tile:plan.tiles)macroLocalTileStats_.plannedPixels+=tile.pixelCount();
        }
        if(validPlan&&!plan.tiles.empty()){
            static std::atomic<uint64_t> nextMacroViewEpoch{1};
            const uint64_t epoch=nextMacroViewEpoch.fetch_add(1,std::memory_order_relaxed);
            if(epoch){
                const MacroOpaqueTileContext context{fence,epoch,mainPass.colorTarget,mainPass.depthTarget,
                    viewProj_,clipDepthZeroToOne(),plan,macroSelectedCommands_.commands(),
                    {mainPass.clearColor[0],mainPass.clearColor[1],mainPass.clearColor[2],mainPass.clearColor[3]},history};
                dev_->endPass();
                {
                    macroTileActiveViewEpoch_=epoch;
                    struct ResetMacroEpoch {
                        uint64_t& value;
                        ~ResetMacroEpoch(){value=0;}
                    } resetMacroEpoch{macroTileActiveViewEpoch_};
                    // Local HDR replay can change the sample pattern without
                    // a corresponding per-pixel identity/velocity attachment.
                    if(macroTemporalTracking_)macroTemporalStamp_.uncertain=true;
                    macroPass(*dev_,context); // producer must close its own encoders
                }
                currentPipe_={};lastItem_=nullptr;
                auto resume=mainPass;
                resume.clearColorEnabled=false;resume.clearDepthEnabled=false;
                dev_->beginPass(resume);dev_->setViewport({0,0,sw,sh});
            }
        }
    }
    // translucent meshes (water, ghosts) before overlays so that overlays (fog of war, markers) stay on top
    cpuSection("main.transparentMeshes");
    // A custom prepass may have changed the mobile route since preparation.
    // Resolve deferred packets before legacy range batching if it did.
    if(rippleSelectionTexture_.valid()&&!mobileSingleCompare()){
        materializeDeferredRipplePackets(false);retireRippleAtlas();
        rippleAtlasStats_.cpuDeferredPackets=0;
        rippleAtlasStats_.gpuSelectionFallback=true;rippleAtlasStats_.fallback=true;
        rippleAtlasStats_.scheduler.gpu=false;
        rippleAtlasStats_.scheduler.reason=RippleSchedulerReason::Unavailable;
    }
    bool any = false;
    gfx::PipelineHandle blendPipe{},boundBlendPipe{};
    const auto prepareBlend=[&] {
        if(any)return;
        rippleAtlasBinding_=rippleAtlasTexture_.valid()&&mobileSingleCompare();
        rippleAtlasStats_.active=rippleAtlasBinding_;
        const bool dual=nereidDualReflectionPipelineReady_&&lights.nereidDualReflectionReady()&&!rippleAtlasBinding_;
        blendPipe=dual?nereidDualReflectionPipe_:(rippleAtlasBinding_?rippleAtlasPipe_:
            (mobileBlendPipe_.valid() && mobileSingleCompare() ? mobileBlendPipe_ : litBlendPipe_));
        boundBlendPipe=blendPipe;
        dev_->setPipeline(blendPipe);
        uploadFrameUniforms(false); bindShadowMap(0); lights.bind(2, 1, 2); bindTraceTextures();
        if(dual)lights.bindNereidSecondaryReflection(7);
        any = true;
    };
    // Same uniform layout, texture slots and blend state: switching between the mobile and lite programs only
    // changes the GL program (UBO bindings and texture units are global state).
    const auto selectBlendPipe=[&](gfx::PipelineHandle pipe) {
        if(pipe.id==boundBlendPipe.id)return;
        dev_->setPipeline(pipe);boundBlendPipe=pipe;
    };
    const bool liteRoute=mobileLitePipe_.valid()&&mobileSingleCompare()&&!drawCallDebug_&&studioDebugMode_==0;
    const bool liteInterior=!lights.interiorVolumes().empty();
    // The refraction capture has finished. Requalify the same primary
    // directional binding for water only; never expose it during replay.
    gfx::PipelineHandle waterVsmPipe{};
    if(!forwardSsrShade&&!gbufferPass&&!macroSlabCaptureReady_&&
       !nereidDualReflectionPipelineReady_&&!rippleAtlasTexture_.valid()&&
       !mobileSingleCompare()&&sunVsmColourRequested_&&
       std::any_of(items_.begin(),items_.end(),[](const DrawItem& it){
           return (it.flags&kDrawWaterSurface)&&it.color.w<.99f&&
               !(it.flags&(kDrawNoReceiveShadow|kDrawUnlit|kDrawNereidCascade));
       })&&prepareSunVsmColour(mainPass,sw,sh)){
        waterVsmPipe=sunVsmLitPipeline(false,true);
    }
    closeSunVsmColour();
    const auto encodeWater=[&](const DrawItem& item,uint32_t count,uint32_t sourceRanges) {
        prepareBlend();
        const auto before=drawCalls_;
        bool encodedVirtual=false;
        if(waterVsmPipe.valid()&&blendPipe==litBlendPipe_&&
           !(item.flags&(kDrawNoReceiveShadow|kDrawUnlit|kDrawNereidCascade))){
            // U1 is extended only for this draw. Preserve the existing
            // optics textures, current range and all per-water parameters.
            sunVsmColourPass_=true;
            const auto seed=ssrFrameSeed_;
            uploadFrameUniforms(false);ssrFrameSeed_=seed;
            const uint32_t drawCount=count?count:(item.waterIndexCount?item.waterIndexCount:item.mesh->indexCount);
            if(sunVsmColourResourcesCurrent()&&dev_->setPipelineChecked(waterVsmPipe)&&
               bindSunVsmReceiverTextures()&&bindMeshDrawState(item)){
                dev_->setVertexBuffer(item.mesh->vb);dev_->setIndexBuffer(item.mesh->ib);
                encodedVirtual=dev_->drawIndexedChecked(drawCount,item.waterFirstIndex,0,1,true);
            }
            closeSunVsmColour();
            if(!dev_->gpuHealthy())return;
            dev_->setPipeline(blendPipe);boundBlendPipe=blendPipe;
            uploadFrameUniforms(false);ssrFrameSeed_=seed;
            if(encodedVirtual){
                ++sunVsmLightingStats_.waterDraws;++drawCalls_;
                profile_.cameraMeshTriangles+=uint64_t(drawCount)/3;
            }else ++sunVsmLightingStats_.pipelineFallbacks;
        }
        bool lite=false;
        if(!encodedVirtual){
        if(liteRoute&&blendPipe.id==mobileBlendPipe_.id){
            NereidMobileLitePacket packet;
            packet.markedWater=(item.flags&kDrawWaterSurface)!=0;
            packet.cascade=(item.flags&kDrawNereidCascade)!=0;
            packet.localFlowTexture=item.waterFlow.available();
            packet.interiorVolumes=liteInterior;
            packet.rapidIntensity=item.waterHydraulics.z;
            packet.currentX=item.waterHydraulics.x;packet.currentZ=item.waterHydraulics.y;
            packet.foamDepth=item.color.y;
            lite=nereidMobileLiteEligible(packet)&&item.color.w<0.99f;
            lite?++mobileLiteDraws_:++mobileLiteFallbackDraws_;
        }
        if(blendPipe.id==mobileBlendPipe_.id)selectBlendPipe(lite?mobileLitePipe_:mobileBlendPipe_);
        packLiteRipples_=lite;
        drawItem(item,count);
        packLiteRipples_=false;
        if(sunVsmColourRequested_&&drawCalls_!=before)++sunVsmLightingStats_.conventionalWaterDraws;
        }
        if(drawCalls_!=before) {
            nereidCaptureControlStats_.drawn+=sourceRanges;
            ++nereidCaptureControlStats_.encodedDraws;
            nereidCaptureControlStats_.encodedTriangles+=uint64_t(
                count?count:(item.waterIndexCount?item.waterIndexCount:item.mesh->indexCount))/3;
        }
    };
    // Only consecutive surviving ranges with exactly the same draw state
    // can share an indexed call. Keep debug draw IDs and all source packets.
    // Per-item GPU masks are not valid for merged geometry ranges.
    const bool batchWater=nereidRangeBatchingEnabled_&&!rippleCullMask_.valid()&&!rippleSelectionTexture_.valid()&&!drawCallDebug_&&studioDebugMode_==0;
    const DrawItem* pending=nullptr;
    uint32_t pendingCount=0,pendingRanges=0;
    const auto flushWater=[&] {
        if(!pending)return;
        encodeWater(*pending,pendingCount,pendingRanges);
        pending=nullptr;pendingCount=pendingRanges=0;
    };
    for (auto& it : items_) {
        if (it.color.w >= 0.99f) {flushWater();continue;}
        const bool water=(it.flags&kDrawWaterSurface)!=0;
        // Per-view decision AFTER packet capture. Reflections, residency and
        // retained secondary camera geometry are not filtered here.
        if (water && nereidRangeCullingEnabled_ &&
            !nereidRangeVisible(it.waterBounds,it.model,viewProj_,clipDepthZeroToOne())) {
            flushWater();
            if(it.waterFlow.validForReplay())++nereidCaptureControlStats_.culled;
            continue;
        }
        if (water && nereidCaptureOnlyDiagnostic_) {
            flushWater();
            if (it.waterFlow.validForReplay()) ++nereidCaptureControlStats_.skipped;
            continue;
        }
        if(!water) {
            flushWater();prepareBlend();selectBlendPipe(blendPipe);drawItem(it);continue;
        }
        const bool candidate=batchWater&&it.waterBounds.valid&&it.waterIndexCount&&
            it.waterFlow.validForReplay();
        if(candidate&&pending&&sameNereidRangeState(*pending,it)&&
           extendNereidIndexRange(pending->waterFirstIndex,pendingCount,
                                 it.waterFirstIndex,it.waterIndexCount,it.mesh->indexCount)) {
            ++pendingRanges;continue;
        }
        flushWater();
        if(candidate) {
            pending=&it;pendingCount=it.waterIndexCount;pendingRanges=1;
        }else encodeWater(it,0,1);
    }
    flushWater();
    if(mobileLitePipe_.valid()&&!mobileLiteReported_&&mobileLiteDraws_+mobileLiteFallbackDraws_>0){
        mobileLiteReported_=true;   // once: which route the first NEREID water frame took
        std::fprintf(stderr,"[nereid] mobile lite route: lite draws %llu, mobile draws %llu\n",
                     static_cast<unsigned long long>(mobileLiteDraws_),static_cast<unsigned long long>(mobileLiteFallbackDraws_));
    }
    retireRippleAtlas(); // slot fence protects immutable payload across views
    cpuSection("main.transparentModels");
    const uint32_t blendedStart = profile_.triangles[2];
    renderModels(2);
    macroSlabCaptureReady_=false; // borrow ends with this main colour phase
    profile_.cameraModelTriangles += uint32_t(profile_.triangles[2] - blendedStart);
    renderModels(4);   // transparent objects (kDrawTransparent) write their depth now: later ground layers stay under them
    cpuSection("main.overlays");
    lights.drawHalos(viewProj_);   // additive glows, depth-tested against the scene
    // custom renderers (sprites) after translucent meshes: they don't write depth, so water drawn
    // later would tint them; overlays (fog of war, markers) still come on top
    for (auto& fn : custom_) fn(*dev_);
    if (!tris_.empty()) {
        dev_->updateBuffer(triVB_, tris_.data(), tris_.size() * sizeof(ColorVertex));
        dev_->setPipeline(triPipe_);
        uploadFrameUniforms(false);
        dev_->setVertexBuffer(triVB_);
        dev_->draw(uint32_t(tris_.size()));
        ++drawCalls_;
        profile_.cameraOverlayTriangles += uint64_t(tris_.size()) / 3;
    }
    if (!lines_.empty()) {
        dev_->updateBuffer(lineVB_, lines_.data(), lines_.size() * sizeof(ColorVertex));
        dev_->setPipeline(linePipe_);
        uploadFrameUniforms(false);
        dev_->setVertexBuffer(lineVB_);
        dev_->draw(uint32_t(lines_.size()));
        ++drawCalls_;
    }
    if (sceneSelectionOutline_) renderSelectionOutline(mainPass, sw, sh);
    // Ray tracing debug view: over the display image (after PRISMA), else over the scene.
    if (rtScene_ && rtDebugView_ != RtDebugView::Off) {
        if (post_) displayDraws_.push_back([this](gfx::Device& d, gfx::TextureHandle, int w, int h) { drawRayTracingDebug(d, w, h); });
        else drawRayTracingDebug(*dev_, sw, sh);
    }
    // RT reflections: the hit lighting is the frame's final raster light data (selected lights, light map
    // rendered this frame, dynamic GI overlay); republish before the post chain resolves.
    if (rtPublished && post_) refreshRayTracedReflectionLights(post_);
}

} // namespace aiverse::render
