// Translucent mesh pass of the main view (water, ghosts): the blend pipeline choice, NEREID range batching,
// the mobile lite route and the sun VSM water receiver. render() schedules it after the opaque models and
// before the transparent models (section main.transparentMeshes); pass order, draw order and state are unchanged.
#include "Renderer3D.h"
#include "Renderer3DDrawUniforms.h"
#include "Renderer3DMainView.h"
#include "NereidRangeBatch.h"
#include "NereidWaterReflectionPolicy.h"
#include <algorithm>
#include <cstdio>
#include <cstdint>

namespace aiverse::render {

void Renderer3D::renderTransparentMeshes(MainViewFrame& frame) {
    const gfx::PassDesc& mainPass=frame.mainPass;
    const int sw=frame.sw, sh=frame.sh;
    const bool forwardSsrShade=frame.forwardSsrShade, gbufferPass=frame.gbufferPass;
    // Non-water translucent meshes use the frame's opaque mesh encoder (receiver routing and fallbacks).
    const auto drawItem=[&](const DrawItem& it,uint32_t mergedIndexCount=0){drawMainMeshItem(frame,it,mergedIndexCount);};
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
}

} // namespace aiverse::render
