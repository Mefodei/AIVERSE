// Gradient sky dome (Lighting::skyDome, game.json lighting.skyDome): a full-screen triangle drawn first in the main
// pass, behind all geometry, instead of the flat clear colour. Rendering only: no simulation state.
// It is a presentation shader (a per-pixel colour gradient), not a computational algorithm: no GPU-twin row.
#include "Renderer3D.h"
#include "SkyDomeShaders.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace aiverse::render {

bool Renderer3D::initSkyDome() {
    if (!dev_) return false;
    gfx::ShaderDesc shader;
    shader.glslVertex = sky_dome::kVertex;
    shader.glslFragment = sky_dome::kFragment;
    shader.msl = sky_dome::kMetal;
    shader.uniformSlots = 1;
    shader.label = "sky dome";
    skyDomeShader_ = dev_->createShader(shader);
    if (!skyDomeShader_.valid()) return false;
    gfx::PipelineDesc pd;
    pd.shader = skyDomeShader_;
    pd.attrs[0] = {0, gfx::VertexFormat::Float2, 0};
    pd.attrCount = 1;
    pd.stride = 2 * sizeof(float);
    pd.indexType = gfx::IndexType::None;
    pd.cull = gfx::CullMode::None;
    pd.depthTest = false;
    pd.depthWrite = false;
    pd.label = "sky dome";
    skyDomePipe_ = dev_->createPipeline(pd);
    const float triangle[6] = {-1, -1, 3, -1, -1, 3};
    gfx::BufferDesc bd;
    bd.data = triangle;
    bd.size = sizeof triangle;
    bd.label = "sky dome full-screen triangle";
    skyDomeTriangle_ = dev_->createBuffer(bd);
    return skyDomePipe_.valid() && skyDomeTriangle_.valid();
}

void Renderer3D::drawSkyDome(int width, int height) {
    if (!dev_ || !skyDomePipe_.valid() || !skyDomeTriangle_.valid() || width <= 0 || height <= 0) return;
    struct U { float inv[16]; float cam[4], sun[4], horizon[4], zenith[4], glow[4]; } u{};
    std::memcpy(u.inv, invViewProj_.m, sizeof u.inv);
    u.cam[0] = camPos_.x; u.cam[1] = camPos_.y; u.cam[2] = camPos_.z;
    u.cam[3] = 0.5f;   // an interior clip depth on both depth conventions: only the ray direction is used
    const float3 sun = normalize(lighting.sunDir);
    u.sun[0] = sun.x; u.sun[1] = sun.y; u.sun[2] = sun.z; u.sun[3] = lighting.tonemap ? 1.0f : 0.0f;
    u.horizon[0] = lighting.fogColor.x; u.horizon[1] = lighting.fogColor.y; u.horizon[2] = lighting.fogColor.z;
    u.horizon[3] = std::clamp(lighting.zenithHeight, 0.02f, 1.0f);
    u.zenith[0] = lighting.zenithColor.x; u.zenith[1] = lighting.zenithColor.y; u.zenith[2] = lighting.zenithColor.z;
    u.zenith[3] = lighting.sunDisc ? 1.0f : 0.0f;
    u.glow[0] = lighting.sunGlowColor.x; u.glow[1] = lighting.sunGlowColor.y; u.glow[2] = lighting.sunGlowColor.z;
    u.glow[3] = std::isfinite(lighting.sunGlow) ? std::max(lighting.sunGlow, 0.0f) : 0.0f;
    dev_->setPipeline(skyDomePipe_);
    dev_->setVertexBuffer(skyDomeTriangle_);
    dev_->setUniforms(0, &u, sizeof u);
    dev_->draw(3);
    ++drawCalls_;
}

} // namespace aiverse::render
