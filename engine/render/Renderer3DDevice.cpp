#include "Renderer3D.h"
#include "SunShadowReceiverFeedback.h"
#include "VirtualShadowLocalFeedback.h"
#include "SunShadowCasterPages.h"
#include "VirtualShadowLocalCasterPages.h"
#include "LodDebugPalette.h"
#include "MobileGlslPolicy.h"
#include "RtScene.h"
#include "../gfx/GpuTier.h"
#include "Shaders.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>

namespace aiverse::render {

bool Renderer3D::mobileGlslBackend(const gfx::Device& dev) {
    return detail::mobileGlslBackend(dev);
}

// Virtual shadow maps (sun and local): Metal, Vulkan and WebGPU's desktop tier (W6f).
bool Renderer3D::vsmBackend(const gfx::Device& dev) {
    const gfx::Backend b = dev.info().backend;
    return b == gfx::Backend::Metal || b == gfx::Backend::Vulkan || (b == gfx::Backend::WebGPU && !mobileGlslBackend(dev));
}

ShadowQuality Renderer3D::defaultQualityFor(const gfx::Device& dev, bool mobile) {
    if (const char* q = std::getenv("AIVERSE_SHADOWS")) { // testing override: off|low|medium|high
        std::string v = q;
        return v == "off" ? ShadowQuality::Off : v == "low" ? ShadowQuality::Low : v == "high" ? ShadowQuality::High : ShadowQuality::Medium;
    }
    const std::string& n = dev.info().name;
    if (n.find("llvmpipe") != std::string::npos || n.find("SwiftShader") != std::string::npos) return ShadowQuality::Low;
    if (mobile) {
        if (gfx::isWeakMobileGpu(n)) return ShadowQuality::Low;   // GpuTier.h
        return ShadowQuality::Medium;
    }
    return ShadowQuality::High;
}

bool Renderer3D::init(gfx::Device& dev) {
    checkGpuDevice(dev);
    // Reinitializing the same instance without shutdown would overwrite live
    // GPU handles and the retirement owners borrowed by LightSystem.
    if(dev_)throw std::logic_error("Renderer3D init: already initialized; call shutdown first");
    if(programRetirement_ && programRetirement_->pendingBatches()!=0)
        throw std::logic_error("Renderer3D cannot reinitialize with pending GPU programs");
    if(targetRetirement_ && targetRetirement_->pendingPairs()!=0)
        throw std::logic_error("Renderer3D cannot reinitialize with pending GPU targets");
    programRetirement_=std::make_unique<GpuProgramRetirement>(
        dev,gpuDeviceLease_);
    targetRetirement_=std::make_unique<OffscreenTargetRetirement>(
        dev,gpuDeviceLease_);
    lights.setTargetRetirement(targetRetirement_.get());
    dev_ = &dev;

    // Allocate as a single transaction. An unsuccessful shader, buffer,
    // texture, LightSystem or trace setup must not leave a half-initialized
    // renderer that a host can mistakenly render or initialize again.
    // Rollback requires a real GPU idle barrier, even for async backends.
    bool initialized = false;
    try {
        initialized = [&]() -> bool {
            gfx::ShaderDesc ls; ls.glslVertex = shaders::kLitVS; ls.glslFragment = shaders::kLitFS; ls.msl = shaders::kLitMSL;
            // Explicit read-only water inspection; no scene/material mutation.
            const char* diagnostic=std::getenv("AIVERSE_NEREID_DIAGNOSTIC");
            const int diagnosticMode=diagnostic && std::string(diagnostic)=="depth"?1:
                diagnostic && std::string(diagnostic)=="coefficients"?2:
                diagnostic && std::string(diagnostic)=="basecolor"?3:
                diagnostic && std::string(diagnostic)=="transmission"?4:
                diagnostic && std::string(diagnostic)=="coverage"?5:
                diagnostic && std::string(diagnostic)=="flow"?6:0;
            std::string diagnosticGlsl,diagnosticMsl;
            if(diagnosticMode){
                const auto prefix="#define AIVERSE_NEREID_DIAGNOSTIC "+std::to_string(diagnosticMode)+"\n";
                diagnosticGlsl=prefix+ls.glslFragment;diagnosticMsl=prefix+ls.msl;
                ls.glslFragment=diagnosticGlsl.c_str();ls.msl=diagnosticMsl.c_str();
            }
            ls.uniformSlots = 3; ls.textureSlots = 7; ls.label = "lit"; // 6: immutable NEREID local flow
            litShader_ = dev.createShader(ls);
            gfx::ShaderDesc ss; ss.glslVertex = shaders::kShadowVS; ss.glslFragment = shaders::kShadowFS; ss.msl = shaders::kShadowMSL;
            ss.uniformSlots = 2; ss.label = "shadow";
            shadowShader_ = dev.createShader(ss);
            gfx::ShaderDesc cs; cs.glslVertex = shaders::kColorVS; cs.glslFragment = shaders::kColorFS; cs.msl = shaders::kColorMSL;
            cs.uniformSlots = 2; cs.label = "color";
            colorShader_ = dev.createShader(cs);
            if (!litShader_.valid() || !shadowShader_.valid() || !colorShader_.valid()) return false;

            gfx::PipelineDesc mp;
            mp.shader = litShader_;
            mp.attrs[0] = {0, gfx::VertexFormat::Float3, 0};
            mp.attrs[1] = {1, gfx::VertexFormat::Float3, 12};
            mp.attrs[2] = {2, gfx::VertexFormat::UByte4N, 24};
            mp.attrCount = 3; mp.stride = sizeof(MeshVertex);
            mp.indexType = gfx::IndexType::UInt32;
            litPipe_ = dev.createPipeline(mp);
            mp.blend = gfx::BlendMode::Alpha; mp.depthWrite = false;
            litBlendPipe_ = dev.createPipeline(mp);
            const char* waveLod=std::getenv("AIVERSE_NEREID_WAVE_LOD");
            waveLodDecision_=chooseNereidWaveLodForDevice(
                parseNereidWaveLodMode(waveLod?waveLod:""),
                mobileGlslBackend(dev),diagnosticMode!=0,dev.info().name);
            const char* opticsLod=std::getenv("AIVERSE_NEREID_OPTICS_LOD");
            opticsLodDecision_=chooseNereidOpticsLodForDevice(
                parseNereidWaveLodMode(opticsLod?opticsLod:""),
                mobileGlslBackend(dev),diagnosticMode!=0,dev.info().name);
            gateNereidCombinedLod(waveLodDecision_,opticsLodDecision_,
                                  nereidCombinedLodAccepted(dev.info().name));
            const char* captureMode=std::getenv("AIVERSE_NEREID_CAPTURE_OPT");
            captureDecision_=chooseNereidCaptureForDevice(
                parseNereidWaveLodMode(captureMode?captureMode:""),
                mobileGlslBackend(dev),diagnosticMode!=0,dev.info().name);
            if (mobileGlslBackend(dev) && !diagnosticMode) {
                // Optional sibling of the ordinary transparent mesh pipeline (GLES and Vulkan on mobile GPUs).
                // With deferred GL builds the candidates are not linked here: a blocking link of each one cost
                // the boot frame most of a second on weak phones (#329). resolveNereidMobilePrograms checks them.
                const bool lazyMobile=dev.deferredShaderBuild();
                nereidMobileBaseShader_=ls;nereidMobilePipeDesc_=mp;
                const auto tryMobile=[&](bool waveLod,bool opticsLod) {
                    const std::string fs=std::string("#define AIVERSE_MOBILE_SINGLE_COMPARE 1\n")+
                        (waveLod?"#define AIVERSE_NEREID_WAVE_LOD 1\n":"")+
                        (opticsLod?"#define AIVERSE_NEREID_OPTICS_LOD 1\n":"")+ls.glslFragment;
                    auto desc=ls;
                    desc.glslFragment=fs.c_str();
                    desc.requireLinkedProgram=!lazyMobile;
                    mobileBlendShader_=dev.createShader(desc);
                    if(mobileBlendShader_.valid()){
                        mp.shader=mobileBlendShader_;
                        mobileBlendPipe_=dev.createPipeline(mp);
                    }
                    if(mobileBlendPipe_.valid())return true;
                    // Startup transaction: no draws have used this shader.
                    if(mobileBlendShader_.valid())dev.destroyShader(mobileBlendShader_);
                    mobileBlendShader_={};
                    return false;
                };
                const auto selected=selectNereidMobileLodProgram(
                    waveLodDecision_.requestProgram,opticsLodDecision_.requestProgram,tryMobile);
                mobileWaveLod_=selected.wave;
                mobileOpticsLod_=selected.optics;
                if(waveLodDecision_.requestProgram&&!mobileWaveLod_)
                    std::fprintf(stderr,"[nereid] wave LOD experiment unavailable; using full waves\n");
                if(opticsLodDecision_.requestProgram&&!mobileOpticsLod_)
                    std::fprintf(stderr,"[nereid] optics LOD experiment unavailable; using full optics\n");
                // Exact lite sibling for open-water packets (NereidMobileLite.h), same LOD defines.
                const char* liteMode=std::getenv("AIVERSE_NEREID_MOBILE_LITE");
                mobileLiteRequested_=nereidMobileLiteRequested(parseNereidMobileLiteMode(liteMode?liteMode:""),true,false);
                if(mobileLiteRequested_&&mobileBlendPipe_.valid()){
                    const std::string fs=std::string("#define AIVERSE_MOBILE_SINGLE_COMPARE 1\n#define AIVERSE_NEREID_MOBILE_LITE 1\n")+
                        (mobileWaveLod_?"#define AIVERSE_NEREID_WAVE_LOD 1\n":"")+
                        (mobileOpticsLod_?"#define AIVERSE_NEREID_OPTICS_LOD 1\n":"")+ls.glslFragment;
                    auto desc=ls;
                    desc.glslFragment=fs.c_str();
                    desc.requireLinkedProgram=!lazyMobile;
                    desc.label="NEREID mobile lite";
                    mobileLiteShader_=dev.createShader(desc);
                    if(mobileLiteShader_.valid()){
                        auto litePipe=mp;litePipe.shader=mobileLiteShader_;
                        mobileLitePipe_=dev.createPipeline(litePipe);
                    }
                    if(!mobileLitePipe_.valid()&&mobileLiteShader_.valid()){dev.destroyShader(mobileLiteShader_);mobileLiteShader_={};}
                    std::fprintf(stderr,mobileLitePipe_.valid()?(lazyMobile?"[nereid] mobile lite program queued (wave LOD %d, optics LOD %d)\n":"[nereid] mobile lite program ready (wave LOD %d, optics LOD %d)\n"):
                                 "[nereid] mobile lite program unavailable; using the mobile program\n",int(mobileWaveLod_),int(mobileOpticsLod_));
                }
                nereidMobilePending_=lazyMobile&&mobileBlendPipe_.valid();
                nereidLitePending_=lazyMobile&&mobileLitePipe_.valid();
                const char* atlasMode=std::getenv("AIVERSE_NEREID_RIPPLE_ATLAS");
                rippleAtlasRequested_=atlasMode&&std::strcmp(atlasMode,"1")==0;
#ifndef __EMSCRIPTEN__
                if(rippleAtlasRequested_&&mobileBlendPipe_.valid()&&dev.supports(gfx::PixelFormat::RGBA32F)&&dev.maxFragmentTextureSlots()>=8){
                    const char* selectionMode=std::getenv("AIVERSE_NEREID_RIPPLE_GPU_SELECTION");
                    rippleSchedulerMode_=parseRippleSchedulerMode(selectionMode?selectionMode:"");
                    rippleSchedulerAccepted_=rippleSchedulerAccepted(dev.info().name);
                    const char* feedbackMode=std::getenv("AIVERSE_NEREID_RIPPLE_FEEDBACK");
                    rippleFeedbackEnabled_=feedbackMode&&std::strcmp(feedbackMode,"1")==0;
                    rippleSelectionRequested_=rippleSchedulerRequestsProgram(rippleSchedulerMode_,rippleSchedulerAccepted_);
                    if(rippleSelectionRequested_)rippleSelectionKernel_=createNereidRippleSelection(dev);
                    rippleSelectionShader_=rippleSelectionKernel_.valid();
                    const char* cullMode=std::getenv("AIVERSE_NEREID_RIPPLE_GPU_CULL");
                    rippleGpuCullRequested_=cullMode&&std::strcmp(cullMode,"1")==0;
                    if(rippleGpuCullRequested_&&!rippleSelectionShader_)rippleGpuCullKernel_=createNereidRippleCull(dev);
                    rippleGpuCullShader_=rippleGpuCullKernel_.valid();
                    const std::string vs=std::string("#define AIVERSE_NEREID_RIPPLE_ATLAS 1\n")+ls.glslVertex;
                    const std::string fs=std::string("#define AIVERSE_NEREID_RIPPLE_ATLAS 1\n#define AIVERSE_MOBILE_SINGLE_COMPARE 1\n")+
                        (rippleGpuCullShader_?"#define AIVERSE_NEREID_RIPPLE_GPU_CULL 1\n":"")+
                        (rippleSelectionShader_?"#define AIVERSE_NEREID_RIPPLE_GPU_SELECTION 1\n":"")+
                        (mobileWaveLod_?"#define AIVERSE_NEREID_WAVE_LOD 1\n":"")+
                        (mobileOpticsLod_?"#define AIVERSE_NEREID_OPTICS_LOD 1\n":"")+ls.glslFragment;
                    auto desc=ls;desc.glslVertex=vs.c_str();desc.glslFragment=fs.c_str();
                    desc.textureSlots=rippleSelectionShader_?10:(rippleGpuCullShader_?9:8);desc.requireLinkedProgram=true;desc.label="NEREID ripple atlas";
                    rippleAtlasShader_=dev.createShader(desc);
                    if(rippleAtlasShader_.valid()){
                        auto atlasPipe=mp;atlasPipe.shader=rippleAtlasShader_;
                        rippleAtlasPipe_=dev.createPipeline(atlasPipe);
                    }
                    if(!rippleAtlasPipe_.valid()&&rippleAtlasShader_.valid()){
                        dev.destroyShader(rippleAtlasShader_);rippleAtlasShader_={};
                    }
                }
#endif
            }

            gfx::PipelineDesc sp;
            sp.shader = shadowShader_;
            sp.attrs[0] = {0, gfx::VertexFormat::Float3, 0};
            sp.attrCount = 1; sp.stride = sizeof(MeshVertex);
            sp.indexType = gfx::IndexType::UInt32;
            sp.depthOnly = true;
            sp.cull = gfx::CullMode::Back;   // models are closed meshes; back faces would self-shadow less but cost more
            sp.depthBiasConstant = 2.0f; sp.depthBiasSlope = 2.5f;
            shadowPipe_ = dev.createPipeline(sp);

            gfx::PipelineDesc lp;
            lp.shader = colorShader_;
            lp.attrs[0] = {0, gfx::VertexFormat::Float3, 0};
            lp.attrs[1] = {1, gfx::VertexFormat::UByte4N, 12};
            lp.attrCount = 2; lp.stride = sizeof(ColorVertex);
            lp.indexType = gfx::IndexType::None;
            lp.primitive = gfx::Primitive::Lines;
            lp.cull = gfx::CullMode::None;
            lp.blend = gfx::BlendMode::Alpha;
            lp.depthWrite = false;
            linePipe_ = dev.createPipeline(lp);
            lp.primitive = gfx::Primitive::Triangles;
            // Flat overlay triangles usually lie ON a surface (debug views of
            // clusters, decals of tools): pull them slightly towards the camera
            // so they do not z-fight with that surface.
            lp.depthBiasConstant = -2.0f; lp.depthBiasSlope = -2.0f;
            triPipe_ = dev.createPipeline(lp);

            gfx::BufferDesc vb; vb.usage = gfx::Usage::Dynamic; vb.size = 64 * 1024;
            lineVB_ = dev.createBuffer(vb);
            triVB_ = dev.createBuffer(vb);
            setShadowQuality(quality_);
            initModels();
            if (!lights.init(dev)) return false;
            if (!initTrace()) return false;
            initSelectionOutline();  // optional editor effect: failure must not break the game renderer
            initSkyDome();           // optional lighting.skyDome: without it the flat clear colour stays
            return litPipe_.valid() && litBlendPipe_.valid() &&
                   shadowPipe_.valid() && linePipe_.valid() && triPipe_.valid() &&
                   lineVB_.valid() && triVB_.valid() && white_.valid() &&
                   black_.valid() && flatNormal_.valid() &&
                   (quality_ == ShadowQuality::Off || shadowMap_.valid());
        }();
    } catch (...) {
        // If idle/cleanup is impossible, shutdown throws and preserves the
        // live owner state instead of freeing potentially in-flight handles.
        shutdown();
        throw;
    }
    if(!initialized)shutdown();
    if(initialized)applyRayTracingEnvironment();
    return initialized;
}

void Renderer3D::retireRenderTargets(gfx::TextureHandle color,
                                     gfx::TextureHandle depth) {
    if(!color.valid() && !depth.valid())return;
    if(targetRetirement_) {
        targetRetirement_->retire(color,depth);
        return;
    }
    // The shared target owner exists throughout normal Renderer3D use.
    // The fallback is for exceptional setup/teardown only. Never destroy
    // GPU-visible resources without a real idle proof, even with no lease.
    if(!dev_) {
        ++unleasedTargetOrphans_;
        return;
    }
    try {
        if(!dev_->waitForResourceIdle()) {
            ++unleasedTargetIdleFailures_;
            ++unleasedTargetOrphans_;
            return;
        }
        if(color.valid())dev_->destroyTexture(color);
        if(depth.valid())dev_->destroyTexture(depth);
    }catch(...) {
        ++unleasedTargetOrphans_;
    }
}

void Renderer3D::setShadowQuality(ShadowQuality q) {
    if(!dev_) {quality_=q;return;}
    checkGpuDevice(*dev_);
    int size=q==ShadowQuality::High?highShadowSize_:
             q==ShadowQuality::Medium?1536:1024;
    if(q==ShadowQuality::Off)size=0;
    static const int sizeOverride=[]{const char* e=std::getenv("AIVERSE_SHADOW_SIZE");return e?std::atoi(e):0;}();
    if(size>0 && sizeOverride>=256)size=std::min(sizeOverride,4096);   // testing
    if(size==shadowSize_ && shadowMap_.valid()) {
        quality_=q;return;
    }
    gfx::TextureDesc td;
    td.width=td.height=std::max(size,16);
    td.format=gfx::PixelFormat::Depth;
    td.renderTarget=true;
    td.compare=false;
    td.filter=gfx::Filter::Nearest;
    auto replacement=dev_->createTexture(td);
    if(!replacement.valid())return; // preserve previous valid shadow target
    retireRenderTargets(shadowMap_);
    shadowMap_=replacement;
    shadowSize_=size;
    quality_=q;
}

bool Renderer3D::requestSunShadowDepthReadback(
    gfx::Device::DepthReadFn callback) const {
    return dev_ && quality_ != ShadowQuality::Off &&
           shadowMap_.valid() && shadowSize_ > 0 &&
           dev_->readDepthTextureAsync(shadowMap_, std::move(callback));
}

bool Renderer3D::requestFarSunShadowDepthReadback(
    gfx::Device::DepthReadFn callback) const {
    return dev_&&dev_->gpuHealthy()&&modelSubmissionMainEncoded_&&
        farShadowActive_&&farRenderThisFrame_&&farSampleValid_&&
        quality_!=ShadowQuality::Off&&quality_!=ShadowQuality::Low&&
        farShadowMap_.valid()&&farShadowSize_>0&&
        dev_->readDepthTextureAsync(farShadowMap_,std::move(callback));
}

bool Renderer3D::requestPlanarReflectionColorReadback(
    gfx::Device::ColorReadFn callback) const {
    return dev_ && reflectionPlaneValid_ &&
           lights.requestPlanarReflectionColorReadback(std::move(callback));
}

void Renderer3D::shutdown() {
    strataMetalIcbRequests_.clear();
    macroInspectedTiers_.clear();macroInspectedModel_=nullptr;
    if (!dev_) return;
    checkGpuDevice(*dev_);
    releaseRayTracedReflections();   // RT material tables (deferred buffer destruction)
    rtScene_.reset();   // ray tracing scene: retire BLAS/TLAS before the device idle barrier
    releaseRayTracingDeform();   // RT pose buffers (deferred destruction)
    releaseAutomaticAoCapture();
    // Live renderer shaders and buffers also require a completed GPU frame.
    if(!dev_->waitForResourceIdle())
        throw std::runtime_error("Renderer3D shutdown: GPU idle barrier failed");
    if(localVsmFeedback_){localVsmFeedback_->releaseAfterIdle();localVsmFeedback_.reset();}
    localVsmRegistry_.reset();
    if(localVsmCasterPages_){localVsmCasterPages_->releaseAfterIdle();localVsmCasterPages_.reset();}
    if(sunVsmReceiverFeedback_) {
        sunVsmReceiverFeedback_->releaseAfterIdle();
        sunVsmReceiverFeedback_.reset();
    }
    localVsmFeedbackEpoch_=0;localVsmFeedbackPrepared_=false;localVsmGroundPrepared_=false;localVsmFaceBudget_=16;
    localVsmCasterRequested_=localVsmOnly_=false;localVsmLumaSources_.reset();localVsmLumaGeometryRevision_=0;
    localVsmSurfaceRequested_=false;localVsmSurfaceStats_={};
    if(localVsmCasterPages_)localVsmCasterPages_->begin();
    sunVsmFeedbackEpoch_=0;sunVsmFeedbackPrepared_=false;sunVsmSourceBounds_={};sunVsmAudience_={};sunVsmAudienceChanged_=false;
    sunVsmSecondaryDemand_.reset();
    sunVsmSecondaryFeedback_.reset();sunVsmSecondaryFeedbackBounds_={};
    sunVsmSecondaryFeedbackAudience_={};sunVsmSecondaryFeedbackEpoch_=0;sunVsmSecondaryFeedbackPrepared_=false;
    sunVsmBorrowRequested_=false;sunVsmBorrowed_.reset();sunVsmBorrowOwner_=sunVsmBorrowEpoch_=0;
    sunVsmBorrowChecked_=sunVsmBorrowMatched_=false;
    if(sunVsmCasterPages_){sunVsmCasterPages_->releaseAfterIdle();sunVsmCasterPages_.reset();}
    for(auto& pipe:sunVsmRigidModelPipes_){if(pipe.valid())dev_->destroyPipeline(pipe);pipe={};}
    if(sunVsmTerrainPipe_.valid())dev_->destroyPipeline(sunVsmTerrainPipe_);
    if(sunVsmTerrainShader_.valid())dev_->destroyShader(sunVsmTerrainShader_);
    sunVsmTerrainPipe_={};sunVsmTerrainShader_={};sunVsmTerrainAttempted_=false;
    sunVsmCasterRequested_=sunVsmCasterCollecting_=sunVsmCasterPipesAttempted_=false;sunVsmCasterEpoch_=sunVsmAlphaEpoch_=0;sunVsmSplitRequested_=false;sunVsmPageJobs_=kSunVsmMaxPageJobs;
    for(auto pipe:sunVsmLitPipe_)if(pipe.valid())dev_->destroyPipeline(pipe);
    if(localVsmSurfacePipe_.valid())dev_->destroyPipeline(localVsmSurfacePipe_);
    if(localVsmSurfaceShader_.valid())dev_->destroyShader(localVsmSurfaceShader_);
    localVsmSurfacePipe_={};localVsmSurfaceShader_={};localVsmSurfaceAttempted_=false;
    for(auto shader:sunVsmLitShader_)if(shader.valid())dev_->destroyShader(shader);
    sunVsmLitPipe_={};sunVsmLitShader_={};sunVsmLitAttempted_={};
    sunVsmColourRequested_=sunVsmColourPass_=false;sunVsmLightingStats_={};
    sunVsmFixedTerrainBase_=false;
    if(!macroTileScratch_.shutdown(*dev_))
        throw std::runtime_error("Renderer3D shutdown: MACRO tile scratch completion failed");
    macroReplayViewScheduler_.clear();
    // Successful full-device idle is required when shader cache generations
    // are still pending. Failed completion cannot silently discard them.
    if(programRetirement_ && !programRetirement_->drain())
        throw std::runtime_error(
            "Renderer3D shutdown: pending GPU shader/pipeline completion");
    gpuHiZ_.releaseAfterIdle(*dev_);
    gpuHiZEarly_={};gpuHiZReplay_.clear();gpuHiZRetests_=0;
    gpuModelCommands_.release(*dev_);
    persistentCull_.release(*dev_);
    if (shadowCompareView_.valid()) dev_->destroyTextureView(shadowCompareView_);
    if (shadowCompareSampler_.valid()) dev_->destroySampler(shadowCompareSampler_);
    shadowCompareView_ = {}; shadowCompareSampler_ = {}; shadowCompareViewFor_ = 0;
    if (persistentUpload_) {
        persistentUpload_->release();
        persistentUpload_.reset();
    }
    persistentIds_.clear();
    persistentScene_ = {};
    staticModelCaches_.clear();
    staticRenderPackets_.clear();
    staticModelEligibility_.clear();
    staticMaterialOwners_.clear();
    staticMaterialOwnerBytes_ = 0;
    staticMaterialOwnerSerial_ = 0;
    staticMaterialOwnerEpoch_ = 0;
    staticRenderPacketBytes_ = 0;
    staticModelCacheEpoch_ = 0;
    staticRenderPacketEpoch_ = 0;
    staticEligibilityEpoch_ = 0;
    cpuMdiAdaptive_ = {};
    cpuMdiPages_.clear();
    cpuMdiPageEpoch_ = 0;
    cpuMdiPageStats_ = {};
    staticCrossPreflight_.release();
    for (auto& [id, history] : objectMotionViews_) {
        if (history.target.valid()) dev_->destroyTexture(history.target);
        if (history.depth.valid()) dev_->destroyTexture(history.depth);
        if (history.reactive.valid()) dev_->destroyTexture(history.reactive);
    }
    objectMotionViews_.clear();
    // Renderer shutdown must occur at the existing host's confirmed
    // GPU-idle teardown point. Quarantined textures are not discarded.
    drainObjectMotionAfterGpuIdle();
    motionLastSubmittedFence_ = 0;
    if (objectMotionPipeline_.valid()) dev_->destroyPipeline(objectMotionPipeline_);
    if (objectMotionShader_.valid()) dev_->destroyShader(objectMotionShader_);
    if (objectMotionInstancedPipeline_.valid()) dev_->destroyPipeline(objectMotionInstancedPipeline_);
    if (objectMotionInstancedShader_.valid()) dev_->destroyShader(objectMotionInstancedShader_);
    if (objectMotionDeformedPipeline_.valid()) dev_->destroyPipeline(objectMotionDeformedPipeline_);
    if (objectMotionDeformedShader_.valid()) dev_->destroyShader(objectMotionDeformedShader_);
    if (objectMotionBakedPipeline_.valid()) dev_->destroyPipeline(objectMotionBakedPipeline_);
    if (objectMotionBakedShader_.valid()) dev_->destroyShader(objectMotionBakedShader_);
    if (objectMotionMaskedPipeline_.valid()) dev_->destroyPipeline(objectMotionMaskedPipeline_);
    if (objectMotionMaskedShader_.valid()) dev_->destroyShader(objectMotionMaskedShader_);
    if (objectMotionReactivePipeline_.valid()) dev_->destroyPipeline(objectMotionReactivePipeline_);
    if (objectMotionReactiveMeshPipeline_.valid()) dev_->destroyPipeline(objectMotionReactiveMeshPipeline_);
    if (objectMotionReactiveCutoutPipeline_.valid()) dev_->destroyPipeline(objectMotionReactiveCutoutPipeline_);
    if (objectMotionReactiveCutoutShader_.valid()) dev_->destroyShader(objectMotionReactiveCutoutShader_);
    if (objectMotionReactiveShader_.valid()) dev_->destroyShader(objectMotionReactiveShader_);
    objectMotionPipeline_ = {}; objectMotionShader_ = {};
    objectMotionInstancedPipeline_ = {}; objectMotionInstancedShader_ = {};
    objectMotionDeformedPipeline_ = {}; objectMotionDeformedShader_ = {};
    objectMotionBakedPipeline_ = {}; objectMotionBakedShader_ = {};
    objectMotionMaskedPipeline_ = {}; objectMotionMaskedShader_ = {};
    objectMotionReactivePipeline_ = {}; objectMotionReactiveShader_ = {};
    objectMotionReactiveCutoutPipeline_ = {}; objectMotionReactiveCutoutShader_ = {};
    objectMotionReactiveMeshPipeline_ = {};
    if (objectMotionReactiveSkinPipeline_.valid()) dev_->destroyPipeline(objectMotionReactiveSkinPipeline_);
    if (objectMotionReactiveSkinShader_.valid()) dev_->destroyShader(objectMotionReactiveSkinShader_);
    if (objectMotionReactiveBakedPipeline_.valid()) dev_->destroyPipeline(objectMotionReactiveBakedPipeline_);
    if (objectMotionReactiveBakedShader_.valid()) dev_->destroyShader(objectMotionReactiveBakedShader_);
    objectMotionReactiveSkinPipeline_ = {}; objectMotionReactiveSkinShader_ = {};
    objectMotionReactiveBakedPipeline_ = {}; objectMotionReactiveBakedShader_ = {};
    // Release per-view custom leases after the confirmed idle barrier.
    // Leave unrelated model submission teardown to its existing owner.
    custom_.clear();sunVsmRoadOverlayCount_=sunVsmGroundOverlayCount_=sunVsmGameplayOverlayCount_=0;customOpaque_.clear();customShadow_.clear();customFeedback_.clear();
    customMaterialReceiver_.clear();customSurfaceReceiver_.clear();
    customSpotShadow_.clear();customPlanarMirror_.clear();customAuxiliaryStats_={};
    staticSurfaceFrame_.clear();staticSurfacePost_=nullptr;
    checkedReceiverFrame_.clear();checkedReceiverPost_=nullptr;cancelCheckedModelMacroReceivers();
    motionReactiveDraws_.clear();
    displayDraws_.clear();
    macroOpaqueTilePass_={};
    shutdownModels();
    lights.shutdown();
    lights.setTargetRetirement(nullptr);
    shutdownTrace();
    shutdownPlanarMirrors();
    shutdownReflectionProbes();
    retireRenderTargets(shadowMap_);
    shadowMap_={};
    retireRenderTargets(farShadowMap_);
    farShadowMap_={}; farShadowSize_=0; farShadowActive_=farRenderThisFrame_=farSampleValid_=false;
    if(lineVB_.valid())dev_->destroyBuffer(lineVB_);
    if(triVB_.valid())dev_->destroyBuffer(triVB_);
    lineVB_=triVB_={};
    retireRenderTargets(sceneSelectionMask_);
    sceneSelectionMask_={};
    retireRenderTargets(surfaceGBuffer_);
    surfaceGBuffer_={}; surfaceGBufferW_=surfaceGBufferH_=0; surfaceGBufferStatus_={};
    for (auto& t : specularGBuffer_) { retireRenderTargets(t); t = {}; }
    retireRenderTargets(indirectDiffuseGBuffer_,indirectDiffuseOutput_);retireRenderTargets(aoReplaySurface_);aoReplaySurface_={};resetAoReplay();
    indirectDiffuseGBuffer_=indirectDiffuseOutput_={};indirectDiffuseGBufferPass_=indirectDiffuseGBufferBroken_=false;
    retireRenderTargets(aoMotionIdentity_);aoMotionIdentity_={};aoMotionRasterPass_=aoMotionRasterBroken_=false;
    aoMotionViews_.clear();aoMotionRows_.clear();aoMotionPreviousPoses_.clear();aoMotionNextSurfaceId_=1;
    aoMotionDeformedRasterPass_=aoMotionIdentityFloat32_=false;
    if (sceneSelectionTriangle_.valid()) dev_->destroyBuffer(sceneSelectionTriangle_);
    sceneSelectionTriangle_={};
    if (skyDomeTriangle_.valid()) dev_->destroyBuffer(skyDomeTriangle_);
    if (skyDomePipe_.valid()) dev_->destroyPipeline(skyDomePipe_);
    if (skyDomeShader_.valid()) dev_->destroyShader(skyDomeShader_);
    skyDomeTriangle_={}; skyDomePipe_={}; skyDomeShader_={};
    if (sceneSelectionPrimitiveMaskPipe_.valid())
        dev_->destroyPipeline(sceneSelectionPrimitiveMaskPipe_);
    sceneSelectionPrimitiveMaskPipe_={};
    for (auto p : {sceneSelectionEdgePipe8_, sceneSelectionEdgePipeHdr_})
        if (p.valid()) dev_->destroyPipeline(p);
    sceneSelectionEdgePipe8_=sceneSelectionEdgePipeHdr_={};
    if (sceneSelectionEdgeShader_.valid())
        dev_->destroyShader(sceneSelectionEdgeShader_);
    sceneSelectionEdgeShader_={};
    for(auto p:macroTileMeshPipes_)if(p.valid())dev_->destroyPipeline(p);
    for(auto s:macroTileMeshShaders_)if(s.valid())dev_->destroyShader(s);
    macroTileMeshPipes_={};macroTileMeshShaders_={};macroTileMeshAttempted_=false;
    destroyRippleAtlasPoolAfterIdle();
    for (auto p : {litPipe_, litBlendPipe_, mobileBlendPipe_, mobileLitePipe_, rippleAtlasPipe_, nereidDualReflectionPipe_, shadowPipe_, linePipe_, triPipe_})
        if(p.valid())dev_->destroyPipeline(p);
    for (auto s : {litShader_, mobileBlendShader_, mobileLiteShader_, rippleAtlasShader_, nereidDualReflectionShader_, shadowShader_, colorShader_})
        if(s.valid())dev_->destroyShader(s);
    mobileLitePipe_={};mobileLiteShader_={};mobileLiteRequested_=packLiteRipples_=false;
    litPipe_=litBlendPipe_=mobileBlendPipe_=shadowPipe_=linePipe_=triPipe_={};
    litShader_=mobileBlendShader_=shadowShader_=colorShader_={};
    rippleAtlasShader_={};rippleAtlasPipe_={};rippleAtlasRequested_=false;rippleAtlasStats_={};
    nereidDualReflectionShader_={};nereidDualReflectionPipe_={};nereidDualReflectionAttempted_=nereidDualReflectionPipelineReady_=false;
    nereidTaggedReflectionSeen_=nereidDualReflectionWarm_=false;
    mobileWaveLod_=mobileOpticsLod_=false;
    nereidMobilePending_=nereidLitePending_=false;
    waveLodDecision_={};opticsLodDecision_={};captureDecision_={};captureTransferStats_={};
    shadowSize_=0;
    if(targetRetirement_ && !targetRetirement_->drain())
        throw std::runtime_error(
            "Renderer3D shutdown: pending GPU render target completion");
    targetRetirement_.reset();
    programRetirement_.reset();
    strataDiagnosticViewFrame_=0;
    dev_ = nullptr;
}

Renderer3D::ResidentMemoryStats Renderer3D::residentMemoryStats() const {
    ResidentMemoryStats out;
    if (!dev_) return out;
    std::set<uint32_t> seenTextures, seenBuffers;
    auto bytesOfTexture=[](const gfx::TextureInfo& info) -> uint64_t {
        if (info.width<=0 || info.height<=0) return 0;
        uint64_t bpp=0;
        switch (info.format) {
        case gfx::PixelFormat::RGBA16F: bpp=8; break;
        case gfx::PixelFormat::RGBA32F: bpp=16; break;
        case gfx::PixelFormat::R8: bpp=1; break;
        case gfx::PixelFormat::RGBA8:
        case gfx::PixelFormat::RGBA8_sRGB:
        case gfx::PixelFormat::Depth: bpp=4; break;
        default: break; // block-compressed formats need exact mip metadata
        }
        return uint64_t(info.width)*uint64_t(info.height)*bpp;
    };
    auto addTexture=[&](gfx::TextureHandle h,uint64_t* category) {
        if (!h.valid() || !seenTextures.insert(h.id).second) return;
        ++out.liveTextures;
        gfx::TextureInfo info{};
        if (!dev_->textureInfo(h,info) || info.width<=0 || info.height<=0) {
            ++out.unknownTextures; return;
        }
        const uint64_t bytes=bytesOfTexture(info);
        if (!bytes) { ++out.unknownTextures;return; }
        out.liveTextureKnownBytes+=bytes;
        if (category) *category+=bytes;
    };
    auto addBuffer=[&](gfx::BufferHandle h) {
        if (!h.valid() || !seenBuffers.insert(h.id).second) return;
        ++out.liveBuffers;
        gfx::BufferInfo info{};
        if (!dev_->bufferInfo(h,info) || !info.logicalBytes) {
            ++out.unknownBuffers;return;
        }
        out.liveBufferKnownBytes+=uint64_t(info.logicalBytes);
        if (info.versions>1) ++out.multiVersionBuffers;
    };
    // Renderer-owned scene/render targets (NOT shared by Prisma).
    addTexture(shadowMap_,nullptr);
    addTexture(sceneSelectionMask_,nullptr);
    addTexture(surfaceGBuffer_,nullptr);   // only while a surface G-buffer is requested
    for (const auto& t : specularGBuffer_) addTexture(t,nullptr);   // RT reflections only
    addTexture(indirectDiffuseGBuffer_,nullptr);
    addTexture(indirectDiffuseOutput_,nullptr);addTexture(aoReplaySurface_,nullptr);
    addTexture(aoMotionIdentity_,nullptr);
    addTexture(dummyDepth_,nullptr);
    addTexture(dummyHeight_,nullptr);
    addTexture(white_,nullptr);
    addTexture(black_,nullptr);
    addTexture(flatNormal_,nullptr);
    for (const auto& size : sceneTargets_) {
        addTexture(size.color,&out.sceneCaptureKnownBytes);
        addTexture(size.depth,&out.sceneCaptureKnownBytes);
    }
    // Aliases of sceneTargets_ are intentionally NOT counted again:
    // sceneColor_ and sceneDepth_ reference handles in that cache.
    // Motion targets and reactive masks are private to one view.
    for (const auto& [viewId, view] : objectMotionViews_) {
        (void)viewId;
        addTexture(view.target,&out.objectMotionKnownBytes);
        addTexture(view.depth,&out.objectMotionKnownBytes);
        addTexture(view.reactive,&out.objectMotionKnownBytes);
    }
    addBuffer(lineVB_);
    addBuffer(triVB_);
    addBuffer(sceneSelectionTriangle_);
    addBuffer(skyDomeTriangle_);
    addBuffer(blitVB_);
    addBuffer(indirectCommands_);
    macroTileScratch_.enumerate([&](gfx::TextureHandle h){addTexture(h,nullptr);},
                                [&](gfx::BufferHandle h){addBuffer(h);});
    out.pendingMotionKnownBytes=motionRetirementStats().knownPendingBytes;
    // Add each mutually exclusive owner exactly once. These owners allocate
    // RHI handles directly; they never include external Model/Material
    // textures/buffers and do not borrow Renderer3D's core handles.
    const auto addOwner=[&](const GpuOwnedMemoryStats& owned,
                            uint64_t& category) {
        category=owned.knownBytes();
        out.liveTextureKnownBytes=GpuOwnedMemoryCounter::saturatingAdd(
            out.liveTextureKnownBytes,owned.textureKnownBytes);
        out.liveBufferKnownBytes=GpuOwnedMemoryCounter::saturatingAdd(
            out.liveBufferKnownBytes,owned.bufferKnownBytes);
        out.liveTextures+=owned.textures;
        out.liveBuffers+=owned.buffers;
        out.unknownTextures+=owned.unknownTextures;
        out.unknownBuffers+=owned.unknownBuffers;
        out.multiVersionBuffers+=owned.multiVersionBuffers;
    };
    addOwner(lights.ownedGpuMemoryStats(),out.lightSystemKnownBytes);
    if (persistentUpload_)
        addOwner(persistentUpload_->ownedGpuMemoryStats(),
                 out.persistentUploadKnownBytes);
    addOwner(persistentCull_.ownedGpuMemoryStats(*dev_),
             out.persistentCullKnownBytes);
    uint64_t hiZBytes=0;
    addOwner(gpuHiZ_.memory(*dev_),hiZBytes);
    addOwner(gpuModelCommands_.ownedGpuMemoryStats(*dev_),
             out.gpuAuthoredKnownBytes);
    out.gpuAuthoredKnownBytes=GpuOwnedMemoryCounter::saturatingAdd(out.gpuAuthoredKnownBytes,hiZBytes);
    // Exclusions: external asset Model meshes/textures, geometry upload
    // pools not directly owned by this renderer, transient Metal/GL
    // driver allocations, pipelines/shaders, and PRISMA-owned targets.
    // RHI metadata omits mip/physical alignment: this is a LOWER BOUND.
    return out;
}

float3 Renderer3D::lodDebugColor(float level) { return lodDebugPaletteColor(level); }

// Distinct, stable high-contrast colour for each draw call. Instanced draws
// intentionally consume one ID, not one ID per instance.
float4 Renderer3D::drawCallDebugColor(uint32_t drawId) {
    const float h = std::fmod(float(drawId) * 0.61803398875f, 1.0f) * 6.0f;
    const float x = 0.76f * (1.0f - std::fabs(std::fmod(h, 2.0f) - 1.0f));
    float r = 0, g = 0, b = 0;
    if (h < 1) { r = .76f; g = x; }
    else if (h < 2) { r = x; g = .76f; }
    else if (h < 3) { g = .76f; b = x; }
    else if (h < 4) { g = x; b = .76f; }
    else if (h < 5) { r = x; b = .76f; }
    else { r = .76f; b = x; }
    return {r + .17f, g + .17f, b + .17f, 1.0f};
}

void Renderer3D::cpuSection(const char* name) {
    const auto now = std::chrono::steady_clock::now();
    if (sectionName_) renderSections_.push_back({sectionName_, std::chrono::duration<double, std::milli>(now - sectionStart_).count()});
    sectionName_ = name; sectionStart_ = now;
}
void Renderer3D::section(const char* name) {
    cpuSection(name);
    if (dev_) dev_->setGpuPassLabel(name);
}
void Renderer3D::closeSections() {
    section(nullptr);
    if (dev_) dev_->setGpuPassLabel("frame");
    double total = 0; for (const auto& s : renderSections_) total += s.ms;
    static const double slow = [] { const char* e = std::getenv("AIVERSE_RENDER_SLOW_MS"); const double v = e ? std::atof(e) : 100.0; return v > 0 ? v : 100.0; }();
    if (total < slow) return;
    std::string line;
    char buf[96];
    for (const auto& s : renderSections_) if (s.ms >= 1.0) { std::snprintf(buf, sizeof buf, "%s%s %.1f", line.empty() ? "" : " | ", s.name, s.ms); line += buf; }
#ifdef __EMSCRIPTEN__
    // Emscripten maps stderr to console.error. Frame timings are profiler output.
    std::FILE* timingStream = stdout;
#else
    std::FILE* timingStream = stderr;
#endif
    std::fprintf(timingStream, "[render] slow frame: %.1f ms CPU in render/resolve: %s\n", total, line.c_str());
}

} // namespace aiverse::render
