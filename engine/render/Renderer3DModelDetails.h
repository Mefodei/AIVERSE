#pragma once

// Implementation details shared only by the model passes.
#include "Renderer3D.h"
#include "GpuMaterialState.h"
#include "MaterialSubsurface.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <chrono>

namespace aiverse::render::model_detail {
struct MaterialUniforms { float base[4]; float emissive[4]; float pbr[4]; float misc[4]; float uv0[4]; float uv1[4]; float light[4]; float reveal[4]; float revealAxis[4]; };
// Exact nine-vec4 material U2 pack shared by regular CPU draws and
// per-command Metal ICB, without the actor reveal override (GPU ICB
// excludes kDrawActorReveal). Keep byte parity across both paths.
static_assert(sizeof(MaterialUniforms) == 36u*sizeof(float));
inline MaterialUniforms packGpuPbrMaterialU2(const Material& mt,bool linearEmissive=false,bool linearBaseColor=false,bool bc5Normal=false) {
        MaterialUniforms mu{};
        mu.base[0] = mt.baseColor.x; mu.base[1] = mt.baseColor.y; mu.base[2] = mt.baseColor.z; mu.base[3] = mt.baseColor.w;
        mu.emissive[0] = mt.emissive.x * mt.emissiveStrength; mu.emissive[1] = mt.emissive.y * mt.emissiveStrength; mu.emissive[2] = mt.emissive.z * mt.emissiveStrength;
        mu.emissive[3] = std::isfinite(mt.shadowDiffusion) ? std::clamp(mt.shadowDiffusion, 0.0f, 1.0f) : 0.0f;
        mu.pbr[0] = mt.metallic; mu.pbr[1] = mt.roughness; mu.pbr[2] = mt.normalScale; mu.pbr[3] = mt.occlusionStrength;
        // Negative = coverage fringe: a blended material that draws only the soft coverage below its
        // cutoff (the alpha-tested twin owns the rest; hair cards, vivid::addHumanHairFringes).
        mu.misc[0] = mt.alpha == AlphaMode::Mask ? mt.alphaCutoff :
            (mt.alpha == AlphaMode::Blend && mt.coverageFringe && mt.alphaCutoff > 0.0f ? -std::min(mt.alphaCutoff, 1.0f) : 0.0f);
        mu.misc[1] = float(int(mt.team)); mu.misc[2] = mt.teamStrength; mu.misc[3] = (mt.vertexColors ? 1.0f : 0.0f) + (mt.vertexOcclusion ? 2.0f : 0.0f) + (mt.vertexOcclusion && mt.backOcclusion ? 4.0f : 0.0f) + (linearEmissive?8.0f:0.0f) + (linearBaseColor?16.0f:0.0f)+(bc5Normal?32.0f:0.0f);
        mu.uv0[0] = mt.uvOffset.x; mu.uv0[1] = mt.uvOffset.y; mu.uv0[2] = mt.uvScale.x; mu.uv0[3] = mt.uvScale.y;
        mu.uv1[0] = mt.uvRotation;
        mu.uv1[1] = float(int(mt.shading));  // 0 PBR, 1 Unlit, 2 Skin, 3 Eye, 4 Hair, 5 Cloth (VIVID)
        const bool humanShading = mt.shading != ShadingModel::Pbr && mt.shading != ShadingModel::Unlit;
        mu.uv1[2] = mt.shading == ShadingModel::Pbr ? std::clamp(mt.sssStrength, 0.0f, 1.0f) :
            humanShading ? mt.humanProfile.x : mt.fixedShade.x;
        mu.uv1[3] = mt.shading == ShadingModel::Pbr ? std::clamp(mt.sssScale, 0.0f, 1.0f) :
            humanShading ? mt.humanProfile.y : mt.fixedShade.y;
        mu.light[0] = mt.shading == ShadingModel::Pbr ? mt.sssColor.x : mt.fixedLight.x;
        mu.light[1] = mt.shading == ShadingModel::Pbr ? mt.sssColor.y : mt.fixedLight.y;
        mu.light[2] = mt.shading == ShadingModel::Pbr ? mt.sssColor.z : mt.fixedLight.z;
        // PBR light.w packs two independent features: integer part = thin
        // transmission quantised to 1/255, fraction = SSS max transmitted
        // world depth in [0,1) (0 keeps the artistic backlight).
        mu.light[3] = mt.shading == ShadingModel::Unlit ? mt.fixedLight.w : gpuPackThinSss(mt.thinTransmission, mt.sssThickness);
    return mu;
}
// Regular (non-ICB) draws append the VIVID layered-eye row (MU2.eyeOptics).
// Per-command ICB keeps the nine-row pack; its 256-byte stride leaves the
// tenth row zero (legacy eye shading), and human shading models are kept
// off the experimental ICB path below.
struct ModelMaterialUniforms : MaterialUniforms { float eyeOptics[4]; };
static_assert(sizeof(ModelMaterialUniforms) == 40u*sizeof(float));
inline ModelMaterialUniforms packModelMaterialU2(const Material& mt,bool linearEmissive=false,bool linearBaseColor=false,bool bc5Normal=false) {
    ModelMaterialUniforms mu{};
    static_cast<MaterialUniforms&>(mu)=packGpuPbrMaterialU2(mt,linearEmissive,linearBaseColor,bc5Normal);
    mu.eyeOptics[0]=mt.eyeOptics.x;mu.eyeOptics[1]=mt.eyeOptics.y;
    mu.eyeOptics[2]=mt.eyeOptics.z;mu.eyeOptics[3]=mt.eyeOptics.w;
    return mu;
}
// SUBSURFACE permutation (SubsurfaceShaders.h): the regular rows plus the five block rows of Subsurface.h.
// Only materials with an active block upload them; every other draw keeps the 40-float block above.
struct ModelSubsurfaceUniforms : ModelMaterialUniforms { float sss[5][4]; };
static_assert(sizeof(ModelSubsurfaceUniforms) == 60u*sizeof(float));
inline void packModelSubsurfaceRows(ModelSubsurfaceUniforms& mu, const Material& mt) {
    const Subsurface s = effectiveSubsurface(mt);
    const auto rows = gpuPackSubsurface(s, subsurfaceThicknessSource(mt, s));
    std::memcpy(mu.sss, rows.v, sizeof(mu.sss));
    if (subsurfaceThicknessInOcclusionSlot(mt, s)) mu.pbr[3] = 0;   // tex4 holds thickness, not occlusion
}
inline std::array<gfx::TextureHandle,4> gpuGraphSourceTextures(
    const Model& model, const Material& material,
    gfx::TextureHandle white) {
    std::array<gfx::TextureHandle,4> result{};
    if (!material.shaderGraph) return result;
    const size_t count=std::min(size_t(4),material.shaderGraph->textures.size());
    for(size_t i=0;i<count;++i) {
        result[i]=resolvedGraphSourceTexture(model,material,i,white);
    }
    return result;
}
inline std::array<gfx::TextureHandle,6> gpuPbrSourceTextures(
    const Model& model, const Material& mt, gfx::TextureHandle white,
    gfx::TextureHandle black, gfx::TextureHandle flatNormal) {
    const auto tex=[&](int Material::* slot,gfx::TextureHandle fallback){
        return resolvedMaterialTexture(model,mt,slot,fallback);
    };
    return {tex(&Material::baseTex,white),tex(&Material::mrTex,white),
            tex(&Material::normalTex,flatNormal),tex(&Material::occlusionTex,white),
            tex(&Material::emissiveTex,white),tex(&Material::teamTex,black)};
}

constexpr size_t kJointFloats = size_t(kMaxPaletteJoints) * 12; // 3 rows of vec4 per joint
static_assert(kJointFloats * 4 <= 4096, "joint palette must fit a 4 KB uniform block");

struct ProfileTimer {
    double* value;
    std::chrono::steady_clock::time_point start;
    explicit ProfileTimer(double* v):value(v) { if(value)start=std::chrono::steady_clock::now(); }
    ~ProfileTimer(){if(value)*value+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();}
};

inline bool transparentItem(uint32_t flags) { return (flags & kDrawTransparent) != 0; }

// Shared threshold for both the cheap preflight and actual indirect encoding.
// Tune with AIVERSE_METAL_MDI_MIN_COMMANDS=2..32; never let the two paths disagree.
// The 16-command default avoids Metal CPU-ICB overhead for undersized groups.
// macOS fixed-camera A/B (110 vs 68 calls) showed 8-command batches slower
// on both CPU and GPU; keep the threshold overridable for different devices.
inline size_t indirectCommandThreshold() {
    static const size_t value = [] {
        const size_t fallback = 16u;
        const char* raw = std::getenv("AIVERSE_METAL_MDI_MIN_COMMANDS");
        if (!raw || !*raw) return fallback;
        char* end = nullptr;
        const long parsed = std::strtol(raw, &end, 10);
        return end != raw && *end == '\0' && parsed >= 2 && parsed <= 32
            ? size_t(parsed) : fallback;
    }();
    return value;
}
} // namespace aiverse::render::model_detail
