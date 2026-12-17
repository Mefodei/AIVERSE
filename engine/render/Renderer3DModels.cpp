#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif
#include "SurfaceGBuffer.h"
#include "Renderer3D.h"
#include "SunShadowSamplingShaders.h"
#include "VirtualShadowSurfaceShaders.h"
#include "../gfx/GpuTier.h"
#include "SubsurfaceShaders.h"
#include "ModelShaders.h"
#include "MacroCompositeShaders.h"
#include "MacroParticleMixShaders.h"
#include "MacroSedimentSampling.h"
#include "MacroSlabTransmissionShaders.h"
#include "MacroMicroOptics.h"
#include "MacroProjectedDetail.h"
#include "MacroModelReceiverShaders.h"
#include "MacroUploadedRelief.h"
#include "MacroTileModelShaders.h"
#include "MacroSurfaceRayBinding.h"
#include "MacroSurfaceRayModelShaders.h"
#include "ModelVirtualTextureSampling.h"
#include "ModelSamplingPolicy.h"
#include "GpuIcbPolicy.h"
#include "engine/gfx/GpuIcbMacroContract.h"
#include "StaticModelCachePolicy.h"
#include "GiMainCpuBridge.h"
#include "GiMainGpuBridge.h"
#include "GiTextureBudget.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include "Renderer3DModelDetails.h"
#include "Renderer3DModelShadowChecks.h"

namespace aiverse::render {
using namespace model_detail;

namespace {
constexpr uint32_t kKeyDrawCallView = 32768;
constexpr uint32_t kKeyModelEnvironment = 1u << 16;
constexpr uint32_t kKeyReflectionProbes = 1u << 21; // ReflectionProbes.h atlas at the first free texture slot
constexpr uint32_t kKeyOpaqueUnlit = 1u << 22; // shared by shader and pipeline caches
constexpr uint32_t kKeyDynamicGi = 1u << 25; // isolated opt-in model shader variant
constexpr uint32_t kKeyMaterialInstancePalette = 1u << 27; // editor draw-call diagnostic shader permutation
constexpr uint32_t kKeyModelVirtualTexture = 1u << 28;
constexpr uint32_t kKeyModelVirtualAlpha = 1u << 30;
constexpr uint32_t kKeyModelVirtualTrilinear = 1u << 31; // opt-in indexed page-table permutation
constexpr uint32_t kKeySkinned = 1, kKeyNormalMap = 2, kKeyAlphaMask = 4, kKeyShadow = 8, kKeyBaked = 64, kKeyMorph = 128,
                   kKeyInstanced = 256, kKeyOutline = 512, kKeyLightmap = 2048, kKeyProbes = 4096, kKeyLodFade = 8192, kKeyMaterialPalette = 16384;   // GI keys: agent-lightbake
// Model fragment slots 0..6, 9..12 are taken (12: SSR scene depth); up to four graph textures follow.
// Metal has sampler slots 0..15 only, so graph slots from 16 use a constexpr repeat/linear sampler.
constexpr int kGraphTextureSlot = 13;
std::string metalGraphSampler(int slot) {
    return slot < 16 ? ", sampler s"+std::to_string(slot)+" [[sampler("+std::to_string(slot)+")]]" : std::string();
}

std::array<double, 8> cpuMdiStageValues(
    const ModelRenderStats::CpuMdiStageProfile& p) {
    return {p.totalMs, p.selectionMs, p.groupingSortMs, p.candidateScanMs,
            p.commandPackingMs, p.pipelineSetupMs, p.bufferUploadMs,
            p.backendSubmitMs};
}

} // namespace

bool Renderer3D::setDynamicGiOverlay(const GiMainCpuBridge& bridge) {
    dynamicGiAtlas_={};
    if (!dev_ || bridge.atlas().device()!=dev_ ||
        !giFragmentTextureBudgetAllows(16,false,false,false))
        return false;
    const auto atlas=bridge.borrowedAtlas();
    if (!atlas.valid()) return false;
    const auto& config=bridge.config();
    if (!std::isfinite(config.spacing) || config.spacing<=0 ||
        config.nx<1 || config.ny<1 || config.nz<1)
        return false;
    dynamicGiUniforms_={};
    const float base[12]={
        config.origin.x,config.origin.y,config.origin.z,1.0f/config.spacing,
        float(config.nx),float(config.ny),float(config.nz),0.0f,
        0.0f,0.0f,0.0f,1.0f
    };
    std::copy(std::begin(base),std::end(base),dynamicGiUniforms_.begin());
    dynamicGiAtlas_=atlas;
    return true;
}

bool Renderer3D::setDynamicGiOverlay(const GiMainGpuBridge& bridge) {
    dynamicGiAtlas_={};
    if (!dev_ || bridge.device()!=dev_ ||
        !giFragmentTextureBudgetAllows(16,false,false,false))
        return false;
    const auto atlas=bridge.borrowForFrame();
    if (!atlas.valid()) return false;
    const auto& config=bridge.config();
    if (!std::isfinite(config.spacing) || config.spacing<=0 ||
        config.nx<1 || config.ny<1 || config.nz<1)
        return false;
    // U6 layout: three float4 per cascade (GiDynamicShaders.h); the cascade
    // count rides in cascade 0's ring.w.
    dynamicGiUniforms_={};
    const int cascades=std::clamp(bridge.cascadeCount(),1,3);
    for(int k=0;k<cascades;++k) {
        const auto c=bridge.cascade(k);
        float* u=dynamicGiUniforms_.data()+size_t(k)*12;
        u[0]=c.origin.x;u[1]=c.origin.y;u[2]=c.origin.z;u[3]=1.0f/c.spacing;
        u[4]=float(c.nx);u[5]=float(c.ny);u[6]=float(c.nz);u[7]=float(bridge.cascadeProbeOffset(k));
        // Scrolling cascades address their probes through a toroidal ring.
        const auto ring=bridge.cascadeRing(k);
        u[8]=float(ring[0]);u[9]=float(ring[1]);u[10]=float(ring[2]);u[11]=k==0?float(cascades):0.0f;
    }
    dynamicGiAtlas_=atlas;
    return true;
}

void Renderer3D::recordCpuMdiStageSample(
    size_t phase, const ModelRenderStats::CpuMdiStageProfile& before) {
    if (phase >= cpuMdiRolling_.size() || !profiling_) return;
    auto& history = cpuMdiRolling_[phase];
    const auto start = cpuMdiStageValues(before);
    const auto finish = cpuMdiStageValues(modelStats_.mdiCpuStages[phase]);
    auto& target = history.samples[history.next];
    for (size_t i = 0; i < target.size(); ++i)
        target[i] = std::max(0.0, finish[i] - start[i]);
    history.next = (history.next + 1) % history.samples.size();
    history.count = std::min(history.count + 1, history.samples.size());
}

Renderer3D::CpuMdiRollingSummary Renderer3D::cpuMdiRollingSummary(
    size_t phase) const {
    CpuMdiRollingSummary result{};
    if (phase >= cpuMdiRolling_.size()) return result;
    const auto& history = cpuMdiRolling_[phase];
    result.samples = history.count;
    if (!result.samples) return result;
    // Only the read-only UI/query path sorts a fixed stack scratch array.
    // Nothing allocates, sorts or scans the ring while rendering a pass.
    std::array<double, kCpuMdiRollingWindow> sorted{};
    const size_t rank = ((95 * result.samples + 99) / 100) - 1; // nearest-rank P95
    const size_t medianRank = ((50 * result.samples + 99) / 100) - 1; // nearest-rank P50
    for (size_t metric = 0; metric < result.meanMs.size(); ++metric) {
        double sum = 0.0;
        for (size_t i = 0; i < result.samples; ++i) {
            const double value = history.samples[i][metric];
            sum += value;
            sorted[i] = value;
        }
        std::sort(sorted.begin(), sorted.begin() + result.samples);
        result.meanMs[metric] = sum / double(result.samples);
        result.p50Ms[metric] = sorted[medianRank];
        result.p95Ms[metric] = sorted[rank];
    }
    // Variance diagnosis runs on the same explicit summary/UI read as
    // Stage 31's bounded sorting, never in the renderer hot loop. A high
    // P95 only indicates intermittent CPU latency, not a regression.
    result.hasBaseline = result.samples >= kCpuMdiSpikeMinSamples;
    if (result.hasBaseline) {
        for (size_t metric = 0; metric < result.spike.size(); ++metric) {
            const double excess = result.p95Ms[metric] - result.meanMs[metric];
            result.spike[metric] =
                result.p95Ms[metric] >= kCpuMdiSpikeMinP95Ms &&
                excess >= kCpuMdiSpikeMinExcessMs &&
                result.p95Ms[metric] >=
                    result.meanMs[metric] * kCpuMdiSpikeP95ToMeanRatio;
            if (metric > 0 && result.spike[metric]) {
                ++result.highlightedStages;
                if (excess > result.dominantExcessMs) {
                    result.dominantStage = int(metric);
                    result.dominantExcessMs = excess;
                }
            }
            // Independently identify stages that are consistently costly:
            // P50 protects against isolated outliers lifting the mean.
            // Index 0 is a whole-pass total and never attributed as a
            // specific CPU MDI stage. Stage time share is only diagnostic;
            // individual stages can overlap and must not be summed.
            if (metric > 0 && result.meanMs[0] > 0.0) {
                const double share = result.meanMs[metric] / result.meanMs[0];
                result.sustained[metric] =
                    result.p50Ms[metric] >= kCpuMdiSustainedMinMedianMs &&
                    share >= kCpuMdiSustainedMinMeanShare;
                if (result.sustained[metric]) {
                    ++result.sustainedStages;
                    if (result.p50Ms[metric] > result.dominantSustainedP50Ms) {
                        result.dominantSustainedStage = int(metric);
                        result.dominantSustainedP50Ms = result.p50Ms[metric];
                        result.dominantSustainedShare = share;
                    }
                }
            }
        }
    }
    return result;
}

MaterialQuality Renderer3D::defaultMaterialQualityFor(const gfx::Device& dev, bool mobile) {
    if (const char* q = std::getenv("AIVERSE_MATERIALS")) { // testing override: low|medium|high
        std::string v = q;
        return v == "low" ? MaterialQuality::Low : v == "medium" ? MaterialQuality::Medium : MaterialQuality::High;
    }
    const std::string& n = dev.info().name;
    if (mobile) {
        if (gfx::isWeakMobileGpu(n)) return MaterialQuality::Low;   // GpuTier.h
        return MaterialQuality::Medium;
    }
    return MaterialQuality::High;
}

void Renderer3D::initModels() {
    auto tex1x1 = [&](uint32_t rgbaPx, const char* label) {
        gfx::TextureDesc td; td.width = td.height = 1; td.data = &rgbaPx; td.repeat = true; td.label = label;
        return dev_->createTexture(td);
    };
    white_ = tex1x1(0xffffffffu, "white");
    black_ = tex1x1(0xff000000u, "black");
    flatNormal_ = tex1x1(0xffff8080u, "flat normal");
    jointData_.reserve(kJointFloats * 64);
    setInstanceLimit(0);
}

void Renderer3D::shutdownModels() {
    // Invalidate CPU staging tickets before any model GPU handles retire.
    gpuMaterialResources_.reset();
    gpuEncodedBatches_.clear();
    clearCpuMdiRollingHistory();
    clearIndirectLayoutCaches();
    std::vector<gfx::DrawIndexedIndirectCommand>().swap(indirectCommandScratch_);
    if (indirectCommands_.valid()) dev_->destroyBuffer(indirectCommands_);
    indirectCommands_ = {};
    modelError_.clear();
    for (auto& [k, p] : modelPipes_) dev_->destroyPipeline(p);
    for (auto& [k, s] : modelShaders_) if (s.shader.valid()) dev_->destroyShader(s.shader);
    pendingModelPipes_.clear(); pendingColorWarms_.clear(); failedColorWarms_.clear();
    modelPipes_.clear(); modelShaders_.clear();
    macroSurfaceRaySources_.reset();
    for (auto t : {white_, black_, flatNormal_})
        if(t.valid()) dev_->destroyTexture(t);
    white_=black_=flatNormal_={};
}

void Renderer3D::retireModelPrograms() {
    if(!dev_)return;
    checkGpuDevice(*dev_);
    if(!programRetirement_)
        throw std::logic_error("Renderer3D shader retirement owner unavailable");
    // Reserve BEFORE detaching any renderer pipeline/shader handles. An
    // allocation failure leaves the previous material cache usable.
    GpuProgramBatch resources;
    resources.pipelines.reserve(modelPipes_.size());
    resources.shaders.reserve(modelShaders_.size());
    for(const auto& [key,pipeline]:modelPipes_) {
        (void)key;
        if(pipeline.valid())resources.pipelines.push_back(pipeline);
    }
    for(const auto& [key,shader]:modelShaders_) {
        (void)key;
        if(shader.shader.valid())resources.shaders.push_back(shader.shader);
    }
    // Pending native compiler jobs own their own cancellation semantics.
    // They are never mistaken for completed shader handles.
    pendingModelPipes_.clear();
    surfaceGBufferBroken_ = false;   // new shader generation: retry the MRT permutation
    indirectDiffuseGBufferBroken_ = false;
    aoMotionRasterBroken_=false;
    pendingColorWarms_.clear(); // invalidated pipeline handles must not be polled
    failedColorWarms_.clear(); // failures belong to this retired pipeline generation
    modelPipes_.clear();
    modelShaders_.clear();
    macroSurfaceRaySources_.reset();
    programRetirement_->retire(std::move(resources));
}

void Renderer3D::setInstanceLimit(uint32_t limit) {
    const auto maximum=dev_?uint32_t(std::clamp<size_t>(dev_->maxUniformBytes()/144,1,256)):32u;
    const auto next=limit?std::clamp(limit,1u,maximum):maximum;
    if(next==instanceLimit_)return;
    if(dev_)retireModelPrograms();
    instanceLimit_=next;
}
void StaticModelCache::prepare(const Model& source,const mat4& transform) {
    model=&source;world=transform;transforms.clear();primitiveOffsets.clear();
    for(const auto& m:source.bindWorld)transforms.push_back(world*m);
    size_t offset=0;for(const auto& mesh:source.meshes){primitiveOffsets.push_back(offset);offset+=mesh.primitives.size();}
    displaced=std::any_of(source.materials.begin(),source.materials.end(),[](const Material& m){return m.shaderGraph&&m.shaderGraph->outputs.count("vertexOffset");});
    const auto c=(source.boundsMin+source.boundsMax)*.5f,e=(source.boundsMax-source.boundsMin)*.75f+float3{.1f,.1f,.1f};
    min={1e30f,1e30f,1e30f};max={-1e30f,-1e30f,-1e30f};
    for(int i=0;i<8;++i){auto p=world.transformPoint({c.x+(i&1?e.x:-e.x),c.y+(i&2?e.y:-e.y),c.z+(i&4?e.z:-e.z)});min=min3(min,p);max=max3(max,p);}
}
void Renderer3D::setMaterialQuality(MaterialQuality q) {
    if(q==matQuality_)return;
    if(dev_)retireModelPrograms();
    matQuality_=q;
}

// Only ordinary, rigid, single-sided alpha-blended dielectric sheets
// participate. Additive/coverage fringes/depth-after and conflicting PBR
// permutations keep the existing path without borrowing scene textures.
bool Renderer3D::macroSlabCandidate(const ModelItem& it)const {
    if(!dev_||!it.inView||!it.rigid||!it.model||!it.mat||!it.prim||
       it.mat->alpha!=AlphaMode::Blend||it.mat->transparent||it.mat->doubleSided||
       it.mat->coverageFringe||it.mat->shading!=ShadingModel::Pbr||
       it.mat->metallic!=0.f||it.mat->shaderGraph||subsurfaceShaderActive(*it.mat)||
       matQuality_==MaterialQuality::Low||dev_->maxFragmentTextureSlots()<13||
       dynamicGiAtlas_.valid()||modelEnvironment_.valid()||reflectionProbesBound()||
       it.gi||it.joints>=0||it.baked||it.morph>=0||it.vertexOverride.valid()||
       it.displacedVertexSource||it.paletteMaterials||it.materialRole||it.shadowRole||
       it.gpuIndexed.valid()||it.gpuLodAvailable||it.lodThreshold<1.f||it.lodInvert||
       it.tint.w<.99f||it.dissolve>0.f||
       (it.flags&(kDrawTransparent|kDrawFadeDepth|kDrawActorReveal))||
       !macro::transmissionEnabled(it.mat->macro)||it.mat->normalTex<0||
       !resolvedMaterialTexture(*it.model,*it.mat,&Material::normalTex).valid())return false;
    ModelVirtualTextureBinding vt;
    return !resolveModelVirtualTexture(*it.model,*it.mat,vt);
}

bool Renderer3D::localVsmSurfaceModelCurrent()const{
    const auto* p=localVsmSurfaceModelPacket_;
    return p&&p->valid()&&dev_&&dev_->gpuHealthy()&&
        p->fence==dev_->gpuSubmissionFence()&&geometryMainView_&&!auxiliaryModelPass_&&
        !lumaMaterialCapture_&&!lumaSurfaceCapture_&&
        !surfaceGBufferPass_&&!specularGBufferPass_&&!aoReplayExecuting_;
}
bool Renderer3D::bindLocalVsmSurfaceModel(bool combined){
    if(!localVsmSurfaceModelCurrent()||!localVsmSurfaceSlotsFit(dev_->maxFragmentTextureSlots(),combined))return false;
    const auto& p=*localVsmSurfaceModelPacket_;
    dev_->setUniforms(kLocalVsmModelUniformSlot,&p.uniforms,sizeof(p.uniforms));
    dev_->setTexture(localVsmSurfaceAtlasSlot(combined),p.atlas);
    dev_->setTexture(localVsmSurfaceTableSlot(combined),p.table);
    dev_->setTexture(localVsmSurfaceSpotSlot(combined),p.spot);
    return dev_->gpuHealthy();
}

gfx::PipelineHandle Renderer3D::modelPipeline(const ModelItem& it, int phase, bool instanced,
                                              bool gpuInstances, bool instancePalette,
                                              bool allowMacroAppearance, uint8_t* macroApplied, bool allowMacroAnalytic,
                                              uint8_t tilePass,int forcedMacroMode,uint8_t screenDetailMask,bool* slabApplied,
                                              std::shared_ptr<const macro::SurfaceRayShaderSource> surfaceRay,bool checkedMacro,
                                              bool sunVsmReceiver,bool localSurfaceReceiver) {
    if(macroApplied)*macroApplied=0;
    if(slabApplied)*slabApplied=false;
    if(checkedMacro&&(phase!=1||instanced||gpuInstances||instancePalette||tilePass||
       forcedMacroMode<2||forcedMacroMode>4))return {};
    const auto tilePhase=static_cast<macro::TileModelPass>(tilePass);
    const bool tileReplay=tilePass!=0;
    if(tileReplay&&(!macro::validTileModelPass(tilePhase)||phase!=1||
       (instanced&&tilePhase!=macro::TileModelPass::NativeReceiver)||
       (gpuInstances&&tilePhase!=macro::TileModelPass::NativeReceiver)||
       instancePalette||forcedMacroMode<0||forcedMacroMode>4))return {};
    const uint8_t particleSide=phase==1?it.particleSide:0;
    const bool shadow = phase == 0, outline = phase == 3, depthAfter = phase == 4;
    const bool maskPass = outline && selectionMaskPass_;
    const bool skinned = it.joints >= 0, baked = it.baked, morph = it.morph >= 0;
    const bool materialPalette = phase == 1 && (it.paletteMaterials || instancePalette);
    const bool lodFade = it.lodThreshold<1 || it.lodInvert ||
        (phase==1 && it.gpuLodFadeWidth>0);
    // The screen-space selection pass must honour cutout materials; the
    // legacy inflated-hull pass intentionally remains a solid silhouette.
    const bool mask = (!outline || maskPass) && it.mat->alpha == AlphaMode::Mask;
    const bool normalMap = phase != 0 && !outline && it.mat->normalTex >= 0 && matQuality_ != MaterialQuality::Low;
    const bool blend = (outline && !maskPass) || (!outline && !shadow && !depthAfter &&
        (alphaBlended(it.mat->alpha) || it.tint.w < 0.99f || transparentItem(it.flags)));
    const bool twoSided = !outline && it.mat->doubleSided;
    const bool giPhase = phase == 1 || phase == 2;
    const bool surfaceCapture=lumaSurfaceCapture_ && giPhase;
    // Surface G-buffer MRT permutation: only inside Renderer3D's split opaque model pass.
    const uint8_t gbufferMrt=surfaceGBufferPass_ && phase == 1 ? (specularGBufferPass_ ? 2 : aoMotionRasterPass_ ? (aoMotionDeformedRasterPass_?5:4) : indirectDiffuseGBufferPass_ ? 3 : 1) : 0;
    const bool materialCapture=(lumaMaterialCapture_ || surfaceCapture) && giPhase;
    if(!warmingPipelines_ && giPhase) {   // pass variants rendered once are warmed for every later model
        warmVariants_.materialCapture |= lumaMaterialCapture_ && !lumaSurfaceCapture_;
        warmVariants_.surfaceCapture |= lumaSurfaceCapture_;
        warmVariants_.surfaceGBuffer |= gbufferMrt != 0;
        warmVariants_.specularGBuffer |= gbufferMrt == 2;
    }
    const bool lightmap = giPhase && it.gi == 1, probes = giPhase && it.gi == 2;
    // Subsurface block (Subsurface.h): its own permutation, injected into the colour passes only.
    const uint8_t subsurface = giPhase && !materialCapture && subsurfaceShaderActive(*it.mat) ? 1 : 0;
    // tex13 is Shader Graph's first sampler; opt-in GI and graph materials
    // move to tex14+ when GI occupies tex13. GPU-driven ICB uses a separate ABI.
    const bool dynamicGi = giPhase &&
                           dynamicGiAtlas_.valid();
    const uint32_t gpuInstanceShaderBit = gpuInstances ? (1u << 26) : 0u;
    const uint32_t studioShaderBits = (geometryMainView_ && (phase == 1 || phase == 2) && studioDebugMode_ >= 2)
                                    ? uint32_t(studioDebugMode_) << 17 : 0u;
    const auto* candidateGraph=it.mat->shaderGraph&&int(matQuality_)>=it.mat->shaderGraph->minQuality?it.mat->shaderGraph.get():nullptr;
    const bool availableAlphaR8=mask&&resolvedMaterialAlphaCoverage(*it.model,*it.mat).valid();
    const bool allowVirtual=giPhase&&!materialPalette;
    ModelVirtualTextureBinding vtBinding;
    const bool availableVirtual=allowVirtual&&resolveModelVirtualTexture(*it.model,*it.mat,vtBinding);
    const auto sampling=modelSamplingPlan(dev_->maxFragmentTextureSlots(),candidateGraph?candidateGraph->textures.size():0,
        candidateGraph!=nullptr,candidateGraph&&candidateGraph->usesVirtualTexture,availableVirtual,dynamicGi,availableAlphaR8,allowVirtual);
    const auto selectedGraph=sampling.graph?it.mat->shaderGraph:nullptr;
    const auto* graph=selectedGraph.get();
    const bool alphaR8=sampling.alphaR8,vtSampling=sampling.virtualTexture;
    const bool environment=giPhase&&modelEnvironment_.valid();
    // Thin-sheet transmission uses existing U2 rows and tex2/4. It does
    // not consume MACRO's U6 or height tex13. Volume/wrap-only modes and
    // replay still retain their previous conservative admission.
    const bool macroSubsurfaceCompatible=!subsurface||
        effectiveSubsurface(*it.mat).mode==SubsurfaceMode::Thin;
    // Ordinary forward GI + MACRO have disjoint bindings only when the
    // renderer can borrow U7 and tex14 for the atlas. VT, graphs, probes,
    // tile replay and external material capture keep their existing routes.
    // Reflection probes take the first slot after MACRO tex13 and the GI
    // atlas (modelMacroUsedTextureSlots), so they only need one more slot.
    const int probeExtraSlot=reflectionProbesBound()?1:0;
    // Thin-subsurface foliage keeps the previous GI+probe refusal: grass
    // blades at MACRO1/2 under heavy overdraw tripled the museum frame
    // (soil-daylight camera 3: 119 -> ~300 ms GPU) while ground materials
    // cost little. Opaque ground/granular surfaces are admitted.
    const bool thinFoliage=subsurfaceShaderActive(*it.mat)&&
        effectiveSubsurface(*it.mat).mode==SubsurfaceMode::Thin;
    const bool macroGiCompatible=!dynamicGi||
        (dev_->maxFragmentTextureSlots()>=15+probeExtraSlot&&!tileReplay&&
         !(probeExtraSlot&&thinFoliage));
    // Only the engine-owned wind rig is vertex-only with a known identity
    // fragment output. Do not admit arbitrary graph code or debug graphs.
    // MACRO U6/tex13, wind tables tex14/15 and optional GI U7/tex16
    // are disjoint. The existing per-fragment metric checks reject locally
    // stretched/nonorthogonal charts; temporal/tile proof remains rigid-only.
    const bool macroWindCompatible=candidateGraph&&selectedGraph==wind::windRigGraph()&&
        !availableVirtual&&!gbufferMrt&&!tileReplay&&
        dev_->maxFragmentTextureSlots()>=(dynamicGi?17:16)+probeExtraSlot;
    // Initial fused colour route: existing UVs and PBR lighting. It does NOT
    // change source geometry, point coverage or depth. U6 is free only in
    // these permutations; all other paths retain their original material.
    // Diagnostic: first reason an authored MACRO material stays at base in
    // the main pass. Counts only; never changes the route.
    if(allowMacroAppearance&&phase==1&&geometryMainView_&&!auxiliaryModelPass_&&
       it.mat->macro.mode!=macro::MaterialMode::Off){
        const char* why=aoReplayExecuting_?"aoReplay":drawCallDebug_||studioDebugMode_?"debugView":
            !normalMap?"noNormalMap":mask?"alphaMask":blend?"blend":lodFade?"lodFade":
            (gpuInstances&&!macroGpuIcbMaterialEligible(it))?"gpuInstances":it.paletteMaterials?"palette":
            (skinned||baked||morph)?"animated":it.vertexOverride.valid()?"vertexOverride":
            (candidateGraph&&!macroWindCompatible)?"graph":availableVirtual?"virtualTexture":
            !macroGiCompatible?"dynamicGi":environment?"environment":(materialCapture&&!checkedMacro)?"materialCapture":
            !macroSubsurfaceCompatible?"subsurface":it.mat->shading!=ShadingModel::Pbr?"shading":
            (it.mat->alpha!=AlphaMode::Opaque||it.mat->transparent)?"transparent":
            !resolvedMaterialTexture(*it.model,*it.mat,&Material::normalTex).valid()?"normalTexture":nullptr;
        if(why)++macroRefusals_[why];
    }
    const bool macroEligible=allowMacroAppearance && !aoReplayExecuting_ && phase==1 &&
        geometryMainView_&&(!auxiliaryModelPass_||checkedMacro)&&!drawCallDebug_&&studioDebugMode_==0&&
        normalMap&&!mask&&!blend&&!lodFade&&
        (!gpuInstances||macroGpuIcbMaterialEligible(it))&&!it.paletteMaterials&&
        !skinned&&!baked&&!morph&&!it.vertexOverride.valid()&&
        (!candidateGraph||macroWindCompatible)&&!availableVirtual&&macroGiCompatible&&!environment&&(!materialCapture||checkedMacro)&&macroSubsurfaceCompatible&&
        it.mat->shading==ShadingModel::Pbr&&it.mat->alpha==AlphaMode::Opaque&&!it.mat->transparent&&
        resolvedMaterialTexture(*it.model,*it.mat,&Material::normalTex).valid();
    // Initial real point-hit route is one analytical sample per covered
    // fragment on locally metric rigid granular charts. MRT, RT and baked
    // receiver parity are separate acceptance gates. Colour-only fallback
    // can still run there under its original admission policy.
    const bool macroBaseSurface=it.nodeIndex<it.model->nodes.size()&&
        it.model->nodes[it.nodeIndex].mesh==int(it.meshIndex);
    // WebKit can lose the entire context during first draw of the combined
    // height/grain shader. Keep the colour variant and ordinary PBR resources
    // for both streamed and resident models, including pipeline warm-up.
#ifdef __EMSCRIPTEN__
    static const bool webkitColourOnly=EM_ASM_INT({
        return /AppleWebKit/.test(navigator.userAgent) &&
            !/Chrome|Chromium|Edg/.test(navigator.userAgent) ? 1 : 0;
    })!=0;
#else
    constexpr bool webkitColourOnly=false;
#endif
    const bool macroDepthEligible=!webkitColourOnly&&macroEligible&&allowMacroAnalytic&&it.rigid&&macroBaseSurface&&
        !materialPalette&&!gbufferMrt&&!rtReflectionsFrame_&&!lightmap&&!probes&&
        !(it.flags&kDrawActorReveal)&&it.dissolve<=0&&
        (dev_->info().backend==gfx::Backend::Metal||dev_->info().backend==gfx::Backend::Vulkan||
         dev_->info().backend==gfx::Backend::GL33||dev_->info().backend==gfx::Backend::GLES3);
    // Main draws use the screen admission mask; a tile replay validates
    // the recorded native permutation's resources without reselecting it
    // from a cropped/supersampled projection or a single batch member.
    const bool grainAllowed=tileReplay?(forcedMacroMode==2||forcedMacroMode==4):
        bool(screenDetailMask&macro::screenDetailGrains);
    const bool heightAllowed=tileReplay?forcedMacroMode>=3:bool(screenDetailMask&macro::screenDetailHeight);
    const bool colourAllowed=tileReplay?forcedMacroMode==1:bool(screenDetailMask&macro::screenDetailColour);
    const bool macroAnalytic=grainAllowed&&macroDepthEligible&&macro::analyticSurfaceEnabled(it.mat->macro);
    // Height uses spare tex13 only in the non-probe ordinary PBR permutation.
    // The existing Model owns and retires the image; no per-draw upload.
    const bool macroHeight=heightAllowed&&macroDepthEligible&&
        dev_->maxFragmentTextureSlots()>=macro::heightReliefTextureSlots+probeExtraSlot&&
        macro::residentHeightReliefTexture(*dev_,*it.model,*it.mat).valid();
    uint8_t macroAppearance=macroHeight?(macroAnalytic?4:3):macroAnalytic?2:
        (colourAllowed&&macroEligible&&macro::appearanceEnabled(it.mat->macro)?1:0);
    if(macroEligible&&!macroAppearance&&!tileReplay&&geometryMainView_&&!auxiliaryModelPass_)
        ++macroRefusals_[!colourAllowed?"screenDetail":!macro::appearanceEnabled(it.mat->macro)?"appearanceDisabled":"other"];
    if(checkedMacro&&(!macroDepthEligible||macroAppearance!=uint8_t(forcedMacroMode)||
       graph||dynamicGi||it.particleSide||subsurfaceShaderActive(*it.mat)||it.mat->doubleSided||it.mat->coverageFringe))return {};
    if(tileReplay){
        // No conflicting uniform/MRT ABI and no re-evaluation of the
        // main pass's chosen analytical mode. Replay failure is fatal
        // to the scratch tile, never to the ordinary scene.
        if(gbufferMrt||materialCapture||materialPalette||lodFade||blend||
           graph||candidateGraph||availableVirtual||dynamicGi||environment||
           lightmap||probes||subsurface||rtReflectionsFrame_||
           (it.flags&kDrawActorReveal))return {};
        if(forcedMacroMode>=2&&uint8_t(forcedMacroMode)!=macroAppearance)return {};
        if(forcedMacroMode==1&&(!macroEligible||!macro::appearanceEnabled(it.mat->macro)))return {};
        if(tilePhase==macro::TileModelPass::Base&&forcedMacroMode>=2)return {};
        macroAppearance=uint8_t(forcedMacroMode);
    }
    if(surfaceRay&&(materialCapture||checkedMacro||macroAppearance!=3||phase!=1||instancePalette||twoSided||warmingPipelines_||
       particleSide||candidateGraph||dynamicGi||subsurface||
       (gpuInstances&&(!instanced||dev_->info().backend!=gfx::Backend::Metal))||
       (tileReplay&&(instanced||gpuInstances||(tilePhase!=macro::TileModelPass::NativeCentre&&
                                              tilePhase!=macro::TileModelPass::Candidate)))))return {};
    const bool macroSlab=allowMacroAppearance&&phase==2&&!tileReplay&&!instanced&&!gpuInstances&&!instancePalette&&
        macroSlabCaptureReady_&&hdrFrame_&&geometryMainView_&&!auxiliaryModelPass_&&!drawCallDebug_&&studioDebugMode_==0&&
        blend&&normalMap&&!mask&&!materialCapture&&!availableVirtual&&!candidateGraph&&!dynamicGi&&!environment&&!subsurface&&
        macroSlabCandidate(it);
    if(slabApplied)*slabApplied=macroSlab;
    if(macroApplied)*macroApplied=macroAppearance;
    const uint8_t particleOwnerMode=!particleSide||!it.particleTraceEligible?0:
        particleSide==2?particleOwnerMode_:(macroAppearance==2||macroAppearance==4?macroAppearance:0);
    const bool aoPreviousDeformation=gbufferMrt==5&&(skinned||baked||morph)&&!normalMap&&!graph&&!vtSampling&&!dynamicGi&&!environment&&!lightmap&&!probes&&!subsurface&&!materialPalette;
    if(environment&&(candidateGraph||availableVirtual||dynamicGi||lightmap||probes||materialCapture||matQuality_==MaterialQuality::Low||dev_->maxFragmentTextureSlots()<14)){
        modelError_="model HDR environment conflicts with graph/VT/GI or material tier";return {};
    }
    const int virtualAtlasSlot=sampling.atlasSlot,virtualTableSlot=sampling.tableSlot;
    const bool vtTrilinear=vtSampling&&vtBinding.indexedMipTable;
    const bool macroGi=dynamicGi&&macroAppearance!=0;
    const bool macroWind=macroWindCompatible&&macroAppearance!=0;
    const int graphTextureSlot=macroWind?14:sampling.graphSlot,
              dynamicGiTextureSlot=macroGi?(macroWind?16:14):sampling.dynamicGiSlot;
    if(dynamicGi&&dynamicGiTextureSlot>=dev_->maxFragmentTextureSlots()) {
        modelError_="dynamic GI exceeds base PBR fragment texture budget";
        return {};
    }
    const int usedTextureSlots=std::max(modelUsedTextureSlots(sampling,graph?graph->textures.size():0,shadow,dynamicGi,environment),
        modelMacroUsedTextureSlots(macroAppearance,macroGi,macroWind,graph?graph->textures.size():0));
    const int probeSlot=modelReflectionProbeSlot(usedTextureSlots,giPhase,shadow,materialCapture);
    // Only a single plain colour draw can prove that no fragment is discarded.
    // Mixed batches, auxiliary outputs and authored effects keep the general shader.
    // Explicit secondary PSO request; leave the ordinary material/geometry
    // permutation selection untouched. A certified dedicated stream already
    // contains final positions/normals: it must not execute skin/morph twice.
    const bool vsmStream=(sunVsmReceiver||localSurfaceReceiver)&&!instanced&&
        it.sunVsmCertifiedVertexStream&&it.vertexOverride.valid()&&
        modelVertexOverrideGpuReady(*dev_,*it.model,it.vertexOverride,it.vertexOverrideCount);
    // BAKED and canonical WindRig use per-instance U0.anim. The actual
    // batch is checked member-by-member in drawModelBatch before requesting
    // this permutation. Shared U3 skin matrices and U4 morph remain single.
    const bool vsmShaderPose=(sunVsmReceiver||localSurfaceReceiver)&&
        (!instanced||(baked&&!skinned&&!morph))&&
        it.sunVsmCertifiedShaderPose&&(!it.vertexOverride.valid()||
            (vsmStream&&skinned&&!baked&&!morph));
    const bool vsmWind=(sunVsmReceiver||localSurfaceReceiver)&&
        it.sunVsmCertifiedWind&&
        ((selectedGraph==wind::windRigGraph()&&sampling.graphSlot==13)||
         (selectedGraph==terraweave::canopyWindGraph()&&it.mat->shaderGraph==selectedGraph)||
         (!selectedGraph&&!it.mat->shaderGraph))&&
        !dynamicGi&&!availableVirtual&&!environment&&!skinned&&!baked&&!morph&&
        !it.vertexOverride.valid();
    const bool vsmGeometry=(it.rigid&&!it.vertexOverride.valid())||vsmStream||vsmShaderPose||vsmWind;
    const bool vsmMask=mask&&sunVsmAlphaEpoch_&&(vsmStream||vsmShaderPose||vsmWind)&&
        sunVsmEquivalentCutout(*it.mat)&&(!instanced||vsmWind||(vsmShaderPose&&baked&&!morph));
    // Reject unqualified source variants.
    if(sunVsmReceiver&&(phase!=1||!sunVsmColourResourcesCurrent()||gpuInstances||instancePalette||
       tileReplay||checkedMacro||surfaceRay||(mask&&!vsmMask)||blend||lodFade||((skinned||baked||morph)&&!vsmShaderPose)||
       !vsmGeometry||(it.displacedVertexSource&&!vsmWind)||it.gpuIndexed.valid()||
       it.gpuLodAvailable||(it.mat->shaderGraph&&!vsmWind)||materialPalette||materialCapture||gbufferMrt||
       aoReplayExecuting_||it.gi||vtSampling||subsurface||(macroAppearance&&localSurfaceReceiver)||
       macroSlab||particleSide||it.mat->shadowDiffusion>0.f||it.mat->thinTransmission>0.f||
       it.mat->shading!=ShadingModel::Pbr||
       usedTextureSlots>kSunVsmAtlasSlot||probeSlot>=kSunVsmAtlasSlot))return {};
    if(localSurfaceReceiver&&(!localVsmSurfaceSlotsFit(dev_->maxFragmentTextureSlots(),sunVsmReceiver)||phase!=1||!localVsmSurfaceModelCurrent()||
       (instanced&&!vsmWind&&!(vsmShaderPose&&baked&&!morph))||
       gpuInstances||instancePalette||tileReplay||checkedMacro||surfaceRay||
       (mask&&!vsmMask)||blend||lodFade||((skinned||baked||morph)&&!vsmShaderPose)||!vsmGeometry||
       (it.displacedVertexSource&&!vsmWind)||it.gpuIndexed.valid()||it.gpuLodAvailable||(it.mat->shaderGraph&&!vsmWind)||
       materialPalette||materialCapture||gbufferMrt||aoReplayExecuting_||it.gi||lightmap||probes||
       vtSampling||subsurface||macroAppearance||macroSlab||particleSide||
       it.mat->shadowDiffusion>0.f||it.mat->thinTransmission>0.f||it.mat->sssStrength>0.f||
       it.mat->shading!=ShadingModel::Pbr||probeSlot>=kLocalVsmSurfaceAtlasSlot||usedTextureSlots>kLocalVsmSurfaceAtlasSlot))
        return {};
    const bool opaqueUnlit = phase == 1 && !instanced && !gpuInstances && !materialPalette &&
        !blend && !lodFade && !normalMap && !graph && !vtSampling && !materialCapture &&
        !gbufferMrt && !aoReplayExecuting_ && !studioDebugMode_ && !drawCallDebug_ &&
        !particleSide && !macroAppearance && !it.dissolve && !(it.flags & kDrawActorReveal) &&
        it.mat->alpha == AlphaMode::Opaque && it.mat->shading == ShadingModel::Unlit &&
        it.mat->fixedLight.w <= 0.5f;
    const uint32_t shaderKey = (opaqueUnlit ? kKeyOpaqueUnlit : 0u) | (environment ? kKeyModelEnvironment : 0u) | (probeSlot >= 0 ? kKeyReflectionProbes : 0u) | (vtSampling ? kKeyModelVirtualTexture : 0u) |
        (vtTrilinear ? kKeyModelVirtualTrilinear : 0u) |
        (alphaR8 ? kKeyModelVirtualAlpha : 0u) |
        gpuInstanceShaderBit | (materialCapture ? 0u : studioShaderBits) |
        (materialCapture ? (1u<<24) : 0u) | (surfaceCapture ? (1u<<23) : 0u) |
                               (instancePalette ? kKeyMaterialInstancePalette : 0u) | (skinned ? kKeySkinned : 0u) | (normalMap ? kKeyNormalMap : 0u) | (mask ? kKeyAlphaMask : 0u) |
                               (shadow ? kKeyShadow : 0u) | (baked ? kKeyBaked : 0u) | (morph ? kKeyMorph : 0u) |
                               (instanced ? kKeyInstanced : 0u) | (outline ? kKeyOutline : 0u) |
                               ((drawCallDebug_ && geometryMainView_ && (phase == 1 || phase == 2)) ? kKeyDrawCallView : 0u) |
                               (lightmap ? kKeyLightmap : 0u) | (probes ? kKeyProbes : 0u) | (lodFade ? kKeyLodFade : 0u) | (materialPalette ? kKeyMaterialPalette : 0u) | (dynamicGi ? kKeyDynamicGi : 0u);
    const bool fadeDepth = blend && !outline && !alphaBlended(it.mat->alpha) && (it.flags & kDrawFadeDepth) && !transparentItem(it.flags);
    const uint32_t pipeKey = shaderKey | (blend ? 16u : 0u) | (twoSided ? 32u : 0u) |
        (fadeDepth ? 64u : 0u) | (depthAfter ? 1024u : 0u) | (maskPass ? (1u << 29) : 0u);

    const uint8_t gbufferKey=gbufferMrt|uint8_t(aoReplayExecuting_&&phase==1?0x80u:0u)|uint8_t(depthPrepass_&&phase==1?0x40u:0u);
    const auto pattern=it.mat->macro.appearance.pattern;
    const bool sediment=macroAppearance&&(pattern==macro::AppearancePattern::SedimentLight||pattern==macro::AppearancePattern::SedimentDark);
    // A close particle shoulder replays the primary grain owner on the second
    // draw. Compile the two actual shape families as constants so neither
    // lookup carries the other sphere, crystal, fibre and pore intersectors.
    const uint8_t nativeLayout=particleSide&&(macroAppearance==2||macroAppearance==4)
        ?it.mat->macro.grain.layoutVersion:0;
    const uint8_t ownerLayout=particleOwnerMode
        ?(particleSide==2?uint8_t(particleOwner_.surface.appearance.keys[3]):nativeLayout):0;
    const uint16_t particleLayouts=uint16_t(nativeLayout)|(uint16_t(ownerLayout)<<8);
    const bool singleCompare = !shadow && !opaqueUnlit && mobileSingleCompare();
    const bool splitSunVsm=sunVsmReceiver&&sunVsmSplitRequested_;
    const ModelShaderKey skey{shaderKey, selectedGraph, gfx::BlendMode::Opaque, gbufferKey, subsurface, macroAppearance,tilePass,macroSlab,particleSide,particleOwnerMode,sediment,particleLayouts,surfaceRay,singleCompare,sunVsmReceiver,splitSunVsm,localSurfaceReceiver};
    const auto blendMode=particleSide==2?gfx::BlendMode::Alpha:blend ? (outline ? gfx::BlendMode::Alpha :
        alphaBlended(it.mat->alpha) ? materialBlendMode(it.mat->alpha) : gfx::BlendMode::Alpha) : gfx::BlendMode::Opaque;
    const ModelShaderKey pkey{pipeKey, selectedGraph, blendMode, gbufferKey, subsurface, macroAppearance,tilePass,macroSlab,particleSide,particleOwnerMode,sediment,particleLayouts,surfaceRay,singleCompare,sunVsmReceiver,splitSunVsm,localSurfaceReceiver};
    for (auto& [k, p] : modelPipes_) if (k == pkey) {
        if(warmingPipelines_ && !p.valid())warmingFailed_=true;
        if(environment&&!p.valid())modelError_="HDR environment model pipeline unavailable";
        return p;
    }

    // Count failed variants too: no unbounded retry or graph-specialized
    // native PSO growth within the existing fenced program generation.
    if(surfaceRay&&static_cast<size_t>(std::count_if(modelPipes_.begin(),modelPipes_.end(),
       [](const auto& entry){return bool(entry.first.surfaceRay);}))>=macro::maxSurfaceRayNativeVariants)return {};
    for (auto it=pendingModelPipes_.begin();it!=pendingModelPipes_.end();++it) if(it->first==pkey) {
        gfx::PipelineHandle result;
        if (!it->second(result)) { warmingPending_=true; return {}; }
        pendingModelPipes_.erase(it);
        if (!result.valid()) {
            modelError_="model pipeline: "+dev_->lastError();
            if(warmingPipelines_)warmingFailed_=true;
        }
        modelPipes_.push_back({pkey,result}); return result;
    }
    ShaderEntry* entry = nullptr;
    for (auto& [k, s] : modelShaders_) if (k == skey) entry = &s;
    if (!entry) {
        if(std::getenv("AIVERSE_STREAM_TRACE"))std::fprintf(stderr,"[stream-pipeline] shader=%u graph=%d\n",shaderKey,graph?1:0);
        std::string defs;
        defs += "#define AIVERSE_INST " + std::to_string(instanced ? instanceLimit_ : 1) + "\n";
        if (gpuInstances && dev_->info().backend == gfx::Backend::Metal){
            defs += "#define GPU_INSTANCE_BUFFER 1\n";
            if(macroAppearance)defs+=gfx::gpuIcbMacroModeDefine(macroAppearance);
        }
        if (opaqueUnlit) defs += "#define AIVERSE_OPAQUE_UNLIT 1\n";
        if (singleCompare) defs += "#define AIVERSE_MOBILE_SINGLE_COMPARE 1\n";
        if (skinned) defs += "#define SKINNED 1\n";
        if (baked) defs += "#define BAKED 1\n";
        if (morph) defs += "#define MORPH 1\n";
        if(particleSide)defs+="#define MACRO_PARTICLE_SIDE "+std::to_string(particleSide)+"\n";
        if (normalMap) defs += "#define NORMALMAP 1\n";
        if (environment) defs += "#define AIVERSE_MODEL_ENVIRONMENT 1\n";
        if (probeSlot >= 0) defs += reflection_probe::defines(probeSlot);
        if (mask) defs += "#define ALPHAMASK 1\n";
        if (alphaR8) defs += "#define VIRTUAL_ALPHA_MASK 1\n";
        if (vtSampling) defs += "#define AIVERSE_MODEL_VT 1\n";
        // Only fragment-only, opaque Shader Graph permutations can have
        // their direct texture slots remapped into the Metal PBR ICB
        // argument table. Vertex-graph texture arguments stay on CPU draws.
        const bool graphIcbCandidate = graph && !dynamicGi && !shadow && !outline &&
            !depthAfter && !mask && !blend && !lodFade &&
            !skinned && !baked && !morph && !materialPalette &&
            graph->vertexMsl.empty() && graph->vertexGlsl.empty() &&
            !graph->outputs.count("vertexOffset") &&
            !graph->outputs.count("vertexNormal") &&
            graph->textures.size() <= 4 && !vtTrilinear;
        if (graphIcbCandidate) {
            defs += "#define AIVERSE_SG_ICB_GRAPH 1\n";
            defs += "#define AIVERSE_SG_TEXTURE_COUNT " +
                std::to_string(graph->textures.size()) + "\n";
        }
        if (materialPalette) defs += "#define MATERIAL_PALETTE 1\n";
        if (instancePalette) defs += "#define MATERIAL_INSTANCE_PALETTE 1\n";
        if (lodFade) defs += "#define LODFADE 1\n";
        if (outline) defs += "#define OUTLINE 1\n";
        if (maskPass) defs += "#define SELECTION_MASK 1\n";
        if (shaderKey & kKeyDrawCallView) defs += "#define DRAW_CALL_VIEW 1\n";
        if (materialCapture) defs += surfaceCapture ? "#define LUMAWEAVE_SURFACE 1\n" : "#define LUMAWEAVE_MATERIAL 1\n";
        if (studioShaderBits && !materialCapture) defs += "#define STUDIO_DEBUG_VIEW " + std::to_string(studioShaderBits >> 17) + "\n";
        if (lightmap) defs += "#define LIGHTMAP 1\n";
        if (probes) defs += "#define PROBES 1\n";
        if (dynamicGi) {
            defs += "#define DYNAMIC_GI 1\n";
            defs += "#define DYNAMIC_GI_TEXTURE tex"+std::to_string(dynamicGiTextureSlot)+"\n";
            defs += "#define DYNAMIC_GI_SLOT "+std::to_string(dynamicGiTextureSlot)+"\n";
            defs += "#define DYNAMIC_GI_BUFFER "+std::to_string((vtSampling||macroGi)?8:7)+"\n";
            defs += std::string("#define DYNAMIC_GI_UNIFORM U")+((vtSampling||macroGi)?"7":"6")+"\n";
        }
        if (lightmap || probes) defs += "#define AIVERSE_GIQ " + std::to_string(bakedQuality_ == BakedQuality::Low ? 1 : 2) + "\n";
        defs += "#define AIVERSE_Q " + std::to_string(int(matQuality_)) + "\n";
        std::string vs = defs + (shadow ? shaders::kModelShadowVS : shaders::kModelVS);
        std::string fs = defs + (probeSlot >= 0 ? reflection_probe::glslAtlasDeclaration(probeSlot) : std::string()) +
            (shadow ? shaders::kModelShadowFS : shaders::kModelFS);
        // WebGL does not consume MSL. Keep it only for the existing paired
        // source-injection contracts until those are split into backend stages.
#if defined(__EMSCRIPTEN__)
        constexpr bool buildMsl = false;
#else
        constexpr bool buildMsl = true;
#endif
        std::string msl;
        if (buildMsl) msl = defs + (shadow ? shaders::kModelShadowMSL : shaders::kModelMSL);
        if(dynamicGi && (vtSampling||macroGi)) {
            // Resolve names before the Vulkan source binding translator sees them.
            auto rename=[](std::string& text,const std::string& from,const std::string& to) {
                size_t at=0;while((at=text.find(from,at))!=std::string::npos) {
                    text.replace(at,from.size(),to);at+=to.size();
                }
            };
            rename(fs,"uniform U6 {","uniform U7 {");
            rename(fs,"tex13","tex"+std::to_string(dynamicGiTextureSlot));
        }
        // Before the graph: its subsurface outputs assign the variables this injection declares.
        if (subsurface && (!subsurface::injectGlslVertex(vs) || !subsurface::injectGlsl(fs) || (buildMsl && !subsurface::injectMsl(msl)))) {
            modelError_ = "subsurface model shader injection failed";
            ShaderEntry failedEntry;
            failedEntry.failed = true;
            modelShaders_.push_back({skey, failedEntry});
            modelPipes_.push_back({pkey, {}});
            return {};
        }
        if (graph) {
            auto replace = [](std::string& source,const std::string& marker,const std::string& text) {
                const auto at=source.find(marker);if(at!=std::string::npos)source.replace(at,marker.size(),text);
            };
            auto inject = [&](std::string& source,bool metal,bool vertexOnly) {
                const std::string v=metal?"float4":"vec4", v3=metal?"float3":"vec3";
                if(!vertexOnly&&!macroWind) {
                    std::string declarations, args, macros;
                    for(size_t i=0;i<graph->textures.size();++i) {
                        const auto slot=std::to_string(graphTextureSlot+int(i)), index=std::to_string(i);
                        declarations+="uniform sampler2D tex"+slot+";\n";
                        args+=", texture2d<float> tex"+slot+" [[texture("+slot+")]]"+metalGraphSampler(graphTextureSlot+int(i));
                        macros+="#define SG_TEXTURE"+index+"(uv) "+(metal?"tex"+slot+".sample(s"+slot+",uv)":"texture(tex"+slot+",uv)")+"\n";
                        macros+="#define SG_TEXTURE_LOD"+index+"(uv,lod) "+(metal?"tex"+slot+".sample(s"+slot+",uv,level(lod))":"textureLod(tex"+slot+",uv,lod)")+"\n";
                        macros+="#define SG_TEXEL"+index+"(x,y) "+(metal?"tex"+slot+".read(uint2(uint(x),uint(y)))":"texelFetch(tex"+slot+",ivec2(x,y),0)")+"\n";
                    }
                    if(metal) {
                        // The entry point starts a line ("fragment float4 fs_main("): a bare "fragment " also
                        // matches comments, and the parameter list would then be appended to a helper inserted
                        // before the entry (the subsurface block's aiverseSssThrough: Metal compile error).
                        const auto f=source.find("\nfragment ");
                        const auto at=f==std::string::npos?f:source.find(") {",f);
                        // Direct Metal graph parameters are not valid in a
                        // GPU-encoded ICB. Its fragment instead reads the
                        // same resources from IcbPbrTextures [[buffer(8)]].
                        if(at!=std::string::npos)
                            source.insert(at,
                                "#if !defined(AIVERSE_ICB_PBR)\n"+
                                args+"\n#endif\n");
                    } else source=declarations+source;
                    const auto uv=metal?"in.uv":"v_uv", wp=metal?"in.wpos":"v_wpos", np=metal?"in.nrm":"v_nrm";
                    std::string code;
                    if(metal && graphIcbCandidate) {
                        code+="#if defined(AIVERSE_ICB_PBR)\n";
                        for(size_t i=0;i<graph->textures.size();++i) {
                            const auto slot=std::to_string(kGraphTextureSlot+int(i));
                            code+="#define tex"+slot+" icbTextures.tex"+slot+"\n";
                            if(kGraphTextureSlot+int(i)<16)
                                code+="#define s"+slot+" icbTextures.s"+slot+"\n";
                        }
                        code+="#endif\n";
                    }
                    code+="\n#define SG_SAMPLE(uv) "+std::string(metal?"tex1.sample(s1,uv)":"texture(tex1,uv)")+"\n"+macros;
                    if (graph->usesVirtualTexture) {
                        if (vtSampling) {
                            const std::string sampled =
                                modelVirtualSampleExpression(metal,vtTrilinear,
                                    "tex"+std::to_string(virtualAtlasSlot),
                                    "tex"+std::to_string(virtualTableSlot),
                                    "uv",metal ? "tex1.sample(s1,(uv))" :
                                                 "texture(tex1,(uv))");
                            code+="#define SG_SAMPLE_VIRTUAL(uv) "+sampled+"\n";
                        } else
                            code+="#define SG_SAMPLE_VIRTUAL(uv) SG_SAMPLE(uv)\n";
                    }
                    code+=std::string(metal?"float2":"vec2")+" sg_uv="+uv+"; "+v+" sg_input=base;\n";
                    code+=v3+" sg_world="+wp+", sg_object="+(metal?"in.opos":"v_opos")+", sg_normal="+np+", sg_view="+(metal?"f.camPos.xyz":"u_camPos.xyz")+"-"+wp+";\n";
                    code+=v+" sg_color="+(metal?"in.col":"v_col")+"; float sg_time="+(metal?"f.camPos.w":"u_camPos.w")+";\n";
                    // Projected world position gives the same normalized screen coordinates in colour/shadow passes.
                    code+=v+" sg_clip="+(metal?"f.viewProj":"u_viewProj")+"*"+v+"("+wp+",1.0); "+(metal?"float2":"vec2")+" sg_screen=sg_clip.xy/max(abs(sg_clip.w),0.00001)*0.5+0.5;\n";
                    code+=graph::statements(*graph,metal)+"base="+graph->outputs.at("color")+";\n";
                    if (graph->usesVirtualTexture) code+="#undef SG_SAMPLE_VIRTUAL\n";
                    code+="#undef SG_SAMPLE\n";
                    replace(source,"// SG_COLOR",code);
                    std::string surface;
                    for(auto name:{"roughness","metallic","occlusion","emission","normal"}) {
                        auto it=graph->outputs.find(name);if(it==graph->outputs.end())continue;
                        const std::string key=name;
                        if(key=="normal") surface+="n="+it->second+".xyz/max(length("+it->second+".xyz),0.00001);\n";
                        else if(key=="occlusion") surface+="ao=clamp("+it->second+".r,0.0,1.0);\n";
                        else surface+=(key=="roughness"?"rough":key=="emission"?"emis":"metallic")+std::string(" = ")+it->second+(key=="emission"?".rgb;\n":".r;\n");
                    }
                    // Subsurface outputs exist only in the SUBSURFACE permutation (SubsurfaceShaders.h).
                    if(subsurface) {
                        if(auto it=graph->outputs.find("subsurfaceColor");it!=graph->outputs.end())surface+="sss_color=max("+it->second+".rgb,"+v3+"(0.0));\n";
                        if(auto it=graph->outputs.find("thickness");it!=graph->outputs.end())surface+="sss_thickness=clamp("+it->second+".r,0.0,1.0);\n";
                        if(auto it=graph->outputs.find("transmission");it!=graph->outputs.end())surface+="sss_transmission=clamp("+it->second+".r,0.0,1.0);\n";
                    }
                    replace(source,"// SG_SURFACE",surface);
                }
                // Do not inject unused texture arguments into the Metal
                // vertex entry point of a fragment-only graph ICB shader.
                // A GPU-encoded ICB does not bind per-command vertex textures.
                if(vertexOnly || (metal && !graphIcbCandidate)) {
                    const std::string pos=metal?"d.p":"p", normal=metal?"d.n":"n";
                    std::string code="{\n"+std::string(metal?"float2 sg_uv=uvTransform(m,in.uv);":"vec2 sg_uv=uvTransform(a_uv);");
                    code+=v3+" sg_object="+pos+".xyz, sg_world=(I.model*"+pos+").xyz;\n";
                    code+=v3+" sg_c0=I.model[0].xyz,sg_c1=I.model[1].xyz,sg_c2=I.model[2].xyz;\n";
                    code+=v3+" sg_normal="+(metal?"float3x3":"mat3")+"(cross(sg_c1,sg_c2),cross(sg_c2,sg_c0),cross(sg_c0,sg_c1))*"+normal+"*(dot(sg_c0,cross(sg_c1,sg_c2))<0.0?-1.0:1.0);\n";
                    code+=v3+" sg_view="+(metal?"f.camPos.xyz":"u_camPos.xyz")+"-sg_world; "+v+" sg_color="+(metal?"in.col":"a_col")+"; float sg_time="+(metal?"f.camPos.w":"u_camPos.w")+";\n";
                    std::string args,declarations,macros;
                    for(size_t i=0;i<graph->textures.size();++i) {
                        const auto slot=std::to_string(graphTextureSlot+int(i)),index=std::to_string(i);
                        declarations+="uniform sampler2D tex"+slot+";\n";
                        args+=", texture2d<float> tex"+slot+" [[texture("+slot+")]]"+metalGraphSampler(graphTextureSlot+int(i));
                        macros+="#define SG_TEXTURE_LOD"+index+"(uv,lod) "+(metal?"tex"+slot+".sample(s"+slot+",uv,level(lod))":"textureLod(tex"+slot+",uv,lod)")+"\n";
                        // Exact integer texel fetch for vertex data tables (hierarchical
                        // wind rigs, WindRigShader.h): no filtering, wrapping or mips.
                        macros+="#define SG_TEXEL"+index+"(x,y) "+(metal?"tex"+slot+".read(uint2(uint(x),uint(y)))":"texelFetch(tex"+slot+",ivec2(x,y),0)")+"\n";
                    }
                    if(metal)replace(source,"vs_main(VERTEX_ARGS)","vs_main(VERTEX_ARGS"+args+")");else source=declarations+source;
                    code+=macros;
                    code+=metal?graph->vertexMsl:graph->vertexGlsl;
                    if(auto it=graph->outputs.find("vertexOffset");it!=graph->outputs.end())code+=pos+".xyz += "+it->second+".xyz;\n";
                    if(auto it=graph->outputs.find("vertexNormal");it!=graph->outputs.end())code+=normal+" = "+it->second+".xyz;\n";
                    code+="}\n";replace(source,"// SG_VERTEX",code);
                }
            };
            inject(vs,false,true);inject(fs,false,false);
            if (buildMsl) {
                inject(msl,true,false);
                for(int slot=16;slot<graphTextureSlot+int(graph->textures.size());++slot) {
                    const auto at=msl.find("using namespace metal;");
                    if(at!=std::string::npos)msl.insert(at+22,"\nconstexpr sampler s"+std::to_string(slot)+"(coord::normalized, address::repeat, filter::linear, mip_filter::linear);");
                }
            }
        }
        const bool extendedVtSlots = dev_->info().backend == gfx::Backend::Metal &&
                                     dev_->maxFragmentTextureSlots() > 16;
        if (vtSampling && !(buildMsl ?
            injectModelVirtualTextureSampling(fs,msl,virtualAtlasSlot,virtualTableSlot,
                                              extendedVtSlots,vtTrilinear) :
            injectModelVirtualTextureGlsl(fs,virtualAtlasSlot,virtualTableSlot,
                                          extendedVtSlots,vtTrilinear))) {
            modelError_ = "model virtual-texture shader insertion failed";
            return {};
        }
        // Inject before MRT rewriting; the existing surface G-buffer still
        // receives the ordinary PBR normal/roughness and the refined colour.
        const bool displacedReceiver=materialCapture&&macroAppearance>=2;
        if(surfaceRay?!macro::injectSurfaceRayModelShaders(fs,msl,*surfaceRay,buildMsl):
           ((displacedReceiver&&!macro::injectCheckedMacroModelReceiverShaders(fs,msl,macroAppearance,buildMsl))||
           (!displacedReceiver&&((macroAppearance==4&&!macro::injectCompositeReliefShaders(fs,msl,buildMsl))||
           (macroAppearance==3&&!macro::injectHeightReliefShaders(fs,msl,buildMsl))||
           (macroAppearance==2&&!macro::injectAnalyticShaders(fs,msl,buildMsl))||
           (macroAppearance==1&&!macro::injectAppearanceShaders(fs,msl,buildMsl))))||
           (sediment&&!macro::injectSedimentSampling(fs,msl,buildMsl))||
           (macroSlab&&!macro::injectSlabTransmissionShaders(fs,msl,buildMsl)))){
            ShaderEntry failedEntry;failedEntry.failed=true;
            modelShaders_.push_back({skey,failedEntry});
            modelPipes_.push_back({pkey,{}});
            return {};
        }
        // Surface G-buffer: second colour output derived from the final sources (graph/VT included).
        // The request-free path never reaches this, so its sources stay byte-for-byte unchanged.
        const bool certifyDiffuse=!subsurface&&!graph&&!vtSampling&&!lightmap&&!probes;
        if (gbufferMrt && (!gbuffer::injectModelGlsl(fs) || (buildMsl && !gbuffer::injectModelMsl(msl)) ||
                           (gbufferMrt == 2 && (!gbuffer::injectSpecularGlsl(fs) || (buildMsl && !gbuffer::injectSpecularMsl(msl)))) ||
                            (gbufferMrt >= 3 && (!gbuffer::injectIndirectDiffuseGlsl(fs,certifyDiffuse) ||
                                                (buildMsl && !gbuffer::injectIndirectDiffuseMsl(msl,certifyDiffuse)))) ||
                            (gbufferMrt >= 4 && (!gbuffer::injectAoMotionIdentityGlsl(fs)||(buildMsl && !gbuffer::injectAoMotionIdentityMsl(msl)))) ||
                            (gbufferMrt == 5 && (!gbuffer::injectAoMotionFloat32Glsl(vs,fs,aoPreviousDeformation)||(buildMsl && !gbuffer::injectAoMotionFloat32Msl(msl,aoPreviousDeformation)))))) {
            modelError_ = "surface G-buffer model shader injection failed";
            ShaderEntry failedEntry;
            failedEntry.failed = true;
            modelShaders_.push_back({skey, failedEntry});
            modelPipes_.push_back({pkey, {}});
            return {};
        }
        if(tileReplay&&!macro::injectTileModelShaders(vs,fs,msl,tilePhase,macroAppearance,buildMsl)){
            modelError_="MACRO tile model shader injection failed";
            ShaderEntry failedEntry;failedEntry.failed=true;
            modelShaders_.push_back({skey,failedEntry});
            modelPipes_.push_back({pkey,{}});
            return {};
        }
        if(particleSide&&!macro::injectParticleMix(vs,fs,msl,particleSide,macroAppearance,particleOwnerMode,nativeLayout,ownerLayout,buildMsl)){
            modelError_="particle material shader interface mismatch";
            return {};
        }
        if(sunVsmReceiver&&!(localSurfaceReceiver?local_vsm_surface_shader::injectCombined(vs,fs,msl,true,splitSunVsm):
           sun_vsm_sampling_shader::injectReceiverVariant(vs,fs,msl,true,splitSunVsm))){
            ShaderEntry failedEntry;failedEntry.failed=true;
            modelShaders_.push_back({skey,failedEntry});modelPipes_.push_back({pkey,{}});
            return {};
        }
        if(localSurfaceReceiver&&!sunVsmReceiver&&!local_vsm_surface_shader::injectModel(fs,msl)){
            ShaderEntry failedEntry;failedEntry.failed=true;
            modelShaders_.push_back({skey,failedEntry});modelPipes_.push_back({pkey,{}});
            return {};
        }
        gfx::ShaderDesc sd;
        // A separate mesh compilation is safe only for the unmodified rigid
        // permutation. Graphs, displacement and additional vertex bindings stay indexed.
        if (dev_->info().backend==gfx::Backend::Metal && !shadow && (!instanced || !lodFade) &&
            !gpuInstances && !skinned && !baked && !morph &&
            !lightmap && !probes && !materialPalette && !outline && !maskPass &&
            !materialCapture && !gbufferMrt && msl==defs+shaders::kModelMSL) {
            msl += "\n// AIVERSE_RIGID_MESH_ENTRY\n";
        }
        sd.glslVertex = vs.c_str(); sd.glslFragment = fs.c_str(); sd.msl = msl.c_str();
        sd.linearTarget = gbufferMrt||tileReplay||displacedReceiver;   // MRT pipelines declare RGBA16F directly (no backend HDR variant)
        // tex11/tex12: SSR scene colour/depth; graph textures follow at kGraphTextureSlot.
        sd.uniformSlots = aoPreviousDeformation ? 8 : dynamicGi ? ((vtSampling||macroGi) ? 8 : 7) : (vtSampling||environment||macroAppearance||macroSlab) ? 7 : (shadow ? 5 : 6);
        if(tileReplay)sd.uniformSlots=tilePhase==macro::TileModelPass::NativeReceiver?7:8;
        sd.textureSlots = alphaR8 ? 16 : vtSampling ? virtualTableSlot+1 :
            (graph && !graph->textures.empty() ?
            graphTextureSlot+int(graph->textures.size()) : shadow ? 9 : 13);
        sd.textureSlots=std::max(sd.textureSlots,dynamicGi ? dynamicGiTextureSlot+1 : 0);
        if(environment)sd.textureSlots=std::max(sd.textureSlots,14);
        if(macroAppearance>=3)sd.textureSlots=std::max(sd.textureSlots,macro::heightReliefTextureSlots);
        if(particleSide==2&&particleOwnerMode==4)sd.textureSlots=std::max(sd.textureSlots,16);
        if(probeSlot>=0)sd.textureSlots=std::max(sd.textureSlots,probeSlot+1);
        if(sunVsmReceiver){sd.textureSlots=(splitSunVsm?kSunVsmDynamicTableSlot:kSunVsmPageTableSlot)+1;sd.requireLinkedProgram=true;}
        if(localSurfaceReceiver){
            sd.uniformSlots=kLocalVsmModelUniformSlot+1;sd.textureSlots=localVsmSurfaceSpotSlot(sunVsmReceiver)+1;sd.requireLinkedProgram=true;
        }
        sd.label = localSurfaceReceiver?(sunVsmReceiver?"combined VSM PBR model receiver":"local VSM PBR model receiver"):sunVsmReceiver?"sun VSM model receiver":surfaceRay?"MACRO surface ray model":macroSlab?"MACRO dielectric slab":tileReplay?"MACRO tile model":shadow ? "model shadow" : "model"; // U5/tex9: lights, tex10: height field
        ShaderEntry e;
        if (warmingPipelines_ || asyncPipelineCompiles_) e.job=dev_->createShaderAsync(sd);
        else e.shader = dev_->createShader(sd);
        if (!e.job && !e.shader.valid()) {
            e.failed = true;
            if(warmingPipelines_)warmingFailed_=true;
            modelError_ = "model shader (" + defs + "): " + dev_->lastError();
            std::fprintf(stderr, "%s\n", modelError_.c_str());
        }
        modelShaders_.push_back({skey, e});
        entry = &modelShaders_.back().second;
    }
    if (entry->job) {
        if (!entry->job(entry->shader)) { warmingPending_=true; return {}; }
        entry->job={};
        if (!entry->shader.valid()) {
            entry->failed=true;
            if(warmingPipelines_)warmingFailed_=true;
            modelError_="model shader: "+dev_->lastError();
        }
    }
    if(warmingPipelines_ && entry->failed)warmingFailed_=true;
    if(std::getenv("AIVERSE_STREAM_TRACE"))std::fprintf(stderr,"[stream-pipeline-state] key=%u phase=%d\n",pipeKey,phase);
    gfx::PipelineHandle ph;
    if (!entry->failed) {
        gfx::PipelineDesc pd;
        pd.shader = entry->shader;
        pd.attrs[0] = {0, gfx::VertexFormat::Float3, 0};
        pd.attrs[1] = {1, gfx::VertexFormat::Float3, 12};
        pd.attrs[2] = {2, gfx::VertexFormat::Float2, 24};
        pd.attrs[3] = {3, gfx::VertexFormat::Float4, 32};
        pd.attrs[4] = {4, gfx::VertexFormat::UByte4N, 48};
        pd.attrs[5] = {5, gfx::VertexFormat::UByte4, 52};
        pd.attrs[6] = {6, gfx::VertexFormat::UByte4N, 56};
        pd.attrCount = 7;
        pd.stride = sizeof(ModelVertex);
        pd.indexType = gfx::IndexType::UInt32;
        pd.cull = maskPass ? (it.mat->doubleSided ? gfx::CullMode::None : gfx::CullMode::Back) :
                  outline ? gfx::CullMode::Front : twoSided ? gfx::CullMode::None : gfx::CullMode::Back;
        if (maskPass) {
            pd.depthWrite=false;
            // A separately compiled mask VS can round coplanar depth by an
            // ulp. Bias only this read-only replay to avoid internal holes.
            pd.depthBiasConstant=-1.f;pd.depthBiasSlope=-1.f;
        }
        if (shadow) {
            pd.depthOnly = true;
            pd.depthBiasConstant = 2.0f; pd.depthBiasSlope = 2.5f;
        } else if(particleSide==2){
            pd.blend=gfx::BlendMode::Alpha;
            pd.depthWrite=true;
        } else if (blend) {
            pd.blend = blendMode;
            pd.depthWrite = fadeDepth;
        } else if (depthAfter) {
            pd.colorWrite = false;
        }
        if (depthPrepass_ && phase == 1) {
            pd.colorWrite = false;
            pd.depthBiasConstant = 2.0f; pd.depthBiasSlope = 1.0f;
        }
        pd.label = shadow ? "model shadow" : outline ? "model outline" : depthAfter ? "model depth" : "model";
        if (gbufferMrt) {
            pd.colorFormat = gfx::PixelFormat::RGBA16F;
            pd.colorAttachmentCount = (gbufferMrt == 2 || gbufferMrt >= 4) ? 4 : gbufferMrt == 3 ? 3 : 2;
            pd.additionalColorFormats[0] = gfx::PixelFormat::RGBA16F;
            pd.additionalColorFormats[1] = gfx::PixelFormat::RGBA16F;   // specular weight W (RT composite)
            pd.additionalColorFormats[2] = gbufferMrt==5?gfx::PixelFormat::RGBA32F:gfx::PixelFormat::RGBA16F; // specular E or AO guide
            pd.label = gbufferMrt == 2 ? "model + surface + specular G-buffer" : gbufferMrt == 3 ? "model + surface + indirect diffuse" : "model + surface G-buffer";
        }
        if(materialCapture&&macroAppearance>=2)pd.colorFormat=gfx::PixelFormat::RGBA16F;
        if(tileReplay){
            // Native colour + compact receiver use homogeneous FP16.
            // Legacy scratch tile passes retain exact FP32 metadata.
            const bool receiver=tilePhase==macro::TileModelPass::NativeReceiver;
            pd.colorFormat=receiver?gfx::PixelFormat::RGBA16F:gfx::PixelFormat::RGBA32F;
            pd.colorAttachmentCount=tilePhase==macro::TileModelPass::NativeCentre?1:2;
            pd.additionalColorFormats[0]=pd.colorFormat;
            pd.label=receiver?"MACRO native receiver MRT":"MACRO tile model";
        }
        if(surfaceRay)pd.label=tileReplay?"MACRO surface ray tile":"MACRO surface ray main";
        if(aoReplayExecuting_&&phase==1){pd.depthTest=true;pd.depthWrite=false;pd.depthEqualOnly=true;}
        if (warmingPipelines_ || asyncPipelineCompiles_) {
            auto job=dev_->createPipelineAsync(pd);
            if (!job(ph)) { pendingModelPipes_.push_back({pkey,std::move(job)}); warmingPending_=true; return {}; }
        } else ph = dev_->createPipeline(pd);
        if (!ph.valid()) {
            modelError_ = "model pipeline: " + dev_->lastError();
            if(warmingPipelines_)warmingFailed_=true;
        }
    }
    modelPipes_.push_back({pkey, ph});
    return ph;
}

Renderer3D::PipelineWarmStatus
Renderer3D::warmModelPipelinesChecked(const Model& model,const std::vector<Material>* materials) {
    return warmModelPipelinesChecked(model,materials,PipelineWarmForms{});
}
Renderer3D::PipelineWarmStatus
Renderer3D::warmModelPipelinesChecked(
        const Model& model,const std::vector<Material>* materials,const PipelineWarmForms& forms) {
    if(dev_)checkGpuDevice(*dev_);
    warmingPipelines_=true;
    // Shader/pipeline jobs or user-authored graph generation may throw;
    // never let an exception leak the temporary warming mode into the
    // regular frame renderer.
    struct WarmingScope {
        bool& enabled;
        ~WarmingScope(){enabled=false;}
    } scope{warmingPipelines_};
    warmingPending_=warmingFailed_=false;
    auto warm=[&](const ModelItem& item,int phase,bool instanced) {
        const auto pipe=modelPipeline(item,phase,instanced);
        if(!pipe.valid())return;
        // A pending colour variant has no backend ShaderJob to poll.
        // Record its stable handle exactly once; all later owner frames
        // advance it without regenerating the authored scratch Model.
        if(std::find(failedColorWarms_.begin(),failedColorWarms_.end(),
                     pipe)!=failedColorWarms_.end()) {
            warmingFailed_=true;
        }else if(std::find(pendingColorWarms_.begin(),pendingColorWarms_.end(),
                            pipe)!=pendingColorWarms_.end()) {
            warmingPending_=true;
        }else {
            switch(dev_->warmPipelineColorStatus(pipe,gfx::PixelFormat::RGBA16F)) {
            case gfx::Device::PipelineColorWarmStatus::Ready:
                break;
            case gfx::Device::PipelineColorWarmStatus::Pending:
                warmingPending_=true;
                pendingColorWarms_.push_back(pipe);
                break;
            case gfx::Device::PipelineColorWarmStatus::Failed:
                warmingFailed_=true;
                failedColorWarms_.push_back(pipe);
                ++colorWarmFailed_;
                modelError_="model HDR pipeline: "+dev_->lastError();
                break;
            }
        }
    };
    const auto& mats = materials ? *materials : model.materials;
    // Pass contexts (PipelineWarmVariants): the renderer's flags are set as inside that pass, restored after.
    const bool savedMaterial=lumaMaterialCapture_,savedSurface=lumaSurfaceCapture_,savedMrt=surfaceGBufferPass_,savedSpecular=specularGBufferPass_;
    struct Restore { Renderer3D& r; bool m,s,g,sp; ~Restore(){r.lumaMaterialCapture_=m;r.lumaSurfaceCapture_=s;r.surfaceGBufferPass_=g;r.specularGBufferPass_=sp;r.warmProbeVariant_=false;} }
        restore{*this,savedMaterial,savedSurface,savedMrt,savedSpecular};
    struct Context { bool material, surface, mrt, specular, probes; };
    std::vector<Context> contexts;
    const bool probesConfigured = reflectionProbesEnabled_ && !reflectionProbes_.empty() && matQuality_ != MaterialQuality::Low;
    for (bool probes : {false, true}) {
        if (probes && !probesConfigured) continue;
        contexts.push_back({savedMaterial, savedSurface, savedMrt, savedSpecular, probes});
        if (warmVariants_.surfaceGBuffer) contexts.push_back({false, false, true, false, probes});
        if (warmVariants_.specularGBuffer) contexts.push_back({false, false, true, true, probes});
    }
    if (warmVariants_.materialCapture && forms.receiverPasses) contexts.push_back({true, false, false, false, false});
    if (warmVariants_.surfaceCapture && forms.receiverPasses) contexts.push_back({false, true, false, false, false});
    for (const auto& c : contexts) {
    lumaMaterialCapture_=c.material;lumaSurfaceCapture_=c.surface;surfaceGBufferPass_=c.mrt;specularGBufferPass_=c.specular;warmProbeVariant_=c.probes;
    bool lod = false, palette = false;
    for (const auto& mesh : model.meshes) {
        lod |= !mesh.lods.empty();
        palette |= !mesh.materialBatches.empty();
    }
    for (const auto& material : mats) {
        ModelItem item{}; item.model=&model; item.mat=&material; item.tint={1,1,1,1}; item.joints=model.skins.empty()?-1:0; item.morph=-1;
        for (int skin=0; skin<(model.baked.tex.valid()?2:1); ++skin) {
            item.baked=skin!=0; if(item.baked)item.joints=-1;
            for (int fade=0; fade<(lod&&forms.fades?2:1); ++fade) {
                item.lodThreshold=fade?.5f:1.0f;
                for (bool instanced : {false,true}) for(int phase : {0,1}) {
                    if(instanced && !forms.instanced) continue;
                    item.paletteMaterials=nullptr; item.tint.w=1;
                    warm(item,phase,instanced);
                    // Fading passengers/roofs changes blend state, but should not compile during movement.
                    if(phase==1){
                        if(forms.fades){
                            item.tint.w=.5f;warm(item,phase,instanced);
                            item.flags=kDrawFadeDepth;warm(item,phase,instanced);
                            item.tint.w=1;item.flags=0;
                        }
                        if(forms.outline)warm(item,3,instanced);
                        warm(item,4,instanced);
                    }
                    if(phase==1 && palette){item.paletteMaterials=&mats;warm(item,phase,instanced);}
                }
            }
        }
    }
    }   // contexts
    return warmingFailed_ ? PipelineWarmStatus::Failed :
           warmingPending_ ? PipelineWarmStatus::Pending :
                             PipelineWarmStatus::Ready;
}

bool Renderer3D::warmModelPipelines(
        const Model& model,const std::vector<Material>* materials) {
    return warmModelPipelinesChecked(model,materials)==PipelineWarmStatus::Ready;
}

Renderer3D::GpuWarmStats Renderer3D::gpuWarmStats() const noexcept {
    GpuWarmStats out;
    out.pipelineJobs=pendingModelPipes_.size();
    out.colorVariants=pendingColorWarms_.size();
    out.colorPollAttempts=colorWarmPollAttempts_;
    out.colorVariantsReady=colorWarmReady_;
    out.colorVariantsFailed=colorWarmFailed_;
    for(const auto& [key,shader]:modelShaders_) {
        (void)key;
        if(shader.job)++out.shaderJobs;
    }
    return out;
}

bool Renderer3D::hasPendingModelPipelineJobs() const noexcept {
    if(!pendingModelPipes_.empty() || !pendingColorWarms_.empty())
        return true;
    for(const auto& [key,entry]:modelShaders_) {
        (void)key;
        if(entry.job)return true;
    }
    return false;
}

bool Renderer3D::pollPendingModelPipelineJobs() {
    if(!dev_)return false;
    checkGpuDevice(*dev_);
    // Do not allocate or upload a Model, texture, or material merely to
    // advance GPU compiler jobs that have already been submitted.
    for(auto it=pendingColorWarms_.begin();it!=pendingColorWarms_.end();) {
        ++colorWarmPollAttempts_;
        switch(dev_->warmPipelineColorStatus(*it,gfx::PixelFormat::RGBA16F)) {
        case gfx::Device::PipelineColorWarmStatus::Ready:
            ++colorWarmReady_;
            it=pendingColorWarms_.erase(it);
            break;
        case gfx::Device::PipelineColorWarmStatus::Failed:
            failedColorWarms_.push_back(*it);
            ++colorWarmFailed_;
            modelError_="model HDR pipeline: "+dev_->lastError();
            it=pendingColorWarms_.erase(it);
            break;
        case gfx::Device::PipelineColorWarmStatus::Pending:
            ++it;
            break;
        }
    }
    for(auto& [key,entry]:modelShaders_) {
        (void)key;
        if(!entry.job)continue;
        if(!entry.job(entry.shader))continue;
        entry.job={};
        if(!entry.shader.valid()) {
            entry.failed=true;
            modelError_="model shader: "+dev_->lastError();
        }
    }
    // Reserve room for all completed programs before polling a backend job:
    // if vector allocation fails, the job is still in its original slot.
    modelPipes_.reserve(modelPipes_.size()+pendingModelPipes_.size());
    for(auto it=pendingModelPipes_.begin();it!=pendingModelPipes_.end();) {
        gfx::PipelineHandle pipeline{};
        if(!it->second(pipeline)) {++it;continue;}
        if(!pipeline.valid())
            modelError_="model pipeline: "+dev_->lastError();
        modelPipes_.push_back({it->first,pipeline});
        it=pendingModelPipes_.erase(it);
    }
    return hasPendingModelPipelineJobs();
}

} // namespace aiverse::render
