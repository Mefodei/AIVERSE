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
    renderSunShadowMap();   // Renderer3DShadows.cpp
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
    // Main view (Renderer3DMainView.h): the opaque pass and its finalize (Renderer3DMainOpaque.cpp), then the
    // translucent meshes, which reuse the frame's opaque mesh encoder state.
    MainViewFrame frame{mainPass, sw, sh, legacyVirtualDirectAllowed};
    renderMainOpaque(frame);
    // translucent meshes (water, ghosts) before overlays so that overlays (fog of war, markers) stay on top
    cpuSection("main.transparentMeshes");
    renderTransparentMeshes(frame);   // Renderer3DTransparent.cpp
    cpuSection("main.transparentModels");
    const uint32_t blendedStart = profile_.triangles[2];
    renderModels(2);
    macroSlabCaptureReady_=false; // borrow ends with this main colour phase
    profile_.cameraModelTriangles += uint32_t(profile_.triangles[2] - blendedStart);
    renderModels(4);   // transparent objects (kDrawTransparent) write their depth now: later ground layers stay under them
    cpuSection("main.overlays");
    renderOverlays(mainPass, sw, sh, rtPublished);   // Renderer3DOverlays.cpp
}

} // namespace aiverse::render
