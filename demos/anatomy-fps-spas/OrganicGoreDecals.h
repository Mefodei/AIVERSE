#pragma once
// Procedural planar decals, cupped entry/exit/armor patches, concave wound cavity pockets,
// radial cross-section cap discs, and mech/spider stump caps borrowing textures from SchismMaterialBank.

#include "ProceduralPbrTextureUtil.h"
#include "SchismMaterialBank.h"
#include "engine/render/Model.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>

namespace aiverse::demo::anatomy_fps {

struct OrganicGoreDecals final {
    static constexpr int kCuppedPatchGrid = 4;
    static constexpr float kCuppedPatchDepth = 0.22f;
    static constexpr int kCavityRings = 7;
    static constexpr int kCavitySegs = 16;
    static constexpr float kCavityDepthScale = 1.32f;

    static void appendMeshPrimitive(render::Model& model,
                                    int materialIndex,
                                    uint32_t firstVertex,
                                    uint32_t firstIndex,
                                    bool recomputeBasis) {
        const uint32_t vCnt = static_cast<uint32_t>(model.vertices.size()) - firstVertex;
        const uint32_t iCnt = static_cast<uint32_t>(model.indices.size()) - firstIndex;
        if (recomputeBasis) {
            ProceduralPbrUtil::recomputeSmoothNormalsAndTangents(
                model, firstVertex, vCnt, firstIndex, iCnt);
        }
        render::Primitive prim;
        prim.material = materialIndex;
        prim.firstVertex = firstVertex;
        prim.vertexCount = vCnt;
        prim.firstIndex = firstIndex;
        prim.indexCount = iCnt;
        model.meshes[0].primitives.push_back(prim);
    }

    static void appendRadialCapDisc(render::Model& model,
                                    int materialIndex,
                                    render::float3 center,
                                    float radius,
                                    float domeHeight,
                                    int segs = 18) {
        using namespace render;
        using U = ProceduralPbrUtil;
        const auto firstV = static_cast<uint32_t>(model.vertices.size());
        const auto firstI = static_cast<uint32_t>(model.indices.size());

        ModelVertex cv;
        cv.pos = center + float3{0.0f, domeHeight, 0.0f};
        cv.nrm = {0.0f, 1.0f, 0.0f};
        cv.uv = {0.5f, 0.5f};
        cv.tangent = {1.0f, 0.0f, 0.0f, 1.0f};
        cv.color = 0xffffffffu;
        model.vertices.push_back(cv);

        for (int s = 0; s <= segs; ++s) {
            const float ang = (static_cast<float>(s) / static_cast<float>(segs)) * U::kTwoPi;
            const float cs = std::cos(ang);
            const float sn = std::sin(ang);
            const float jitter = 1.0f + 0.08f * std::sin(ang * 3.0f) + 0.05f * std::cos(ang * 5.0f);
            ModelVertex rv;
            rv.pos = center + float3{cs * radius * jitter, 0.0f, sn * radius * jitter};
            rv.nrm = normalize({cs * 0.25f, 1.0f, sn * 0.25f});
            rv.uv = {0.5f + cs * 0.48f, 0.5f + sn * 0.48f};
            rv.tangent = {1.0f, 0.0f, 0.0f, 1.0f};
            rv.color = 0xffffffffu;
            model.vertices.push_back(rv);
        }
        for (int s = 0; s < segs; ++s) {
            model.indices.push_back(firstV);
            model.indices.push_back(firstV + 2u + static_cast<uint32_t>(s));
            model.indices.push_back(firstV + 1u + static_cast<uint32_t>(s));
        }
        appendMeshPrimitive(model, materialIndex, firstV, firstI, true);
    }

    // Planar +Y unit quad compatible with floor blood pools and render::ImpactMarkBuffer::markMatrix.
    static std::unique_ptr<render::Model> buildPlanarDecalModel(gfx::Device& device,
                                                                const SchismMaterialBank& bank,
                                                                const char* path,
                                                                SchismMaterialId matId) {
        using namespace render;
        auto m = std::make_unique<Model>();
        m->path = path;
        m->meshes.push_back({path});
        const int matIdx = bank.bindMaterial(*m, matId);

        const float3 corners[4] = {
            {-1.0f, 0.0f, -1.0f}, {-1.0f, 0.0f, 1.0f},
            { 1.0f, 0.0f,  1.0f}, { 1.0f, 0.0f, -1.0f}};
        const float2 uvs[4] = {{0.0f, 0.0f}, {0.0f, 1.0f}, {1.0f, 1.0f}, {1.0f, 0.0f}};
        for (int i = 0; i < 4; ++i) {
            ModelVertex mv;
            mv.pos = corners[i];
            mv.nrm = {0.0f, 1.0f, 0.0f};
            mv.uv = uvs[i];
            mv.tangent = {1.0f, 0.0f, 0.0f, 1.0f};
            mv.color = 0xffffffffu;
            m->vertices.push_back(mv);
        }
        m->indices = {0, 1, 2, 0, 2, 3};
        appendMeshPrimitive(*m, matIdx, 0u, 0u, false);
        return ProceduralPbrUtil::finalizeSingleNodeModel(device, std::move(m));
    }

    // Cupped XY (+Z outward) bullet/exit/armor hole patch.
    static std::unique_ptr<render::Model> buildCuppedWoundPatch(gfx::Device& device,
                                                                const SchismMaterialBank& bank,
                                                                const char* path,
                                                                SchismMaterialId matId) {
        using namespace render;
        auto m = std::make_unique<Model>();
        m->path = path;
        m->meshes.push_back({path});
        const int matIdx = bank.bindMaterial(*m, matId);

        for (int iy = 0; iy <= kCuppedPatchGrid; ++iy) {
            const float v = static_cast<float>(iy) / static_cast<float>(kCuppedPatchGrid);
            const float py = v * 2.0f - 1.0f;
            for (int ix = 0; ix <= kCuppedPatchGrid; ++ix) {
                const float u = static_cast<float>(ix) / static_cast<float>(kCuppedPatchGrid);
                const float px = u * 2.0f - 1.0f;
                const float r2 = std::min(1.0f, px * px + py * py);
                ModelVertex mv;
                mv.pos = {px, py, -kCuppedPatchDepth * (1.0f - r2)};
                mv.nrm = {0.0f, 0.0f, 1.0f};
                mv.uv = {u, v};
                mv.tangent = {1.0f, 0.0f, 0.0f, 1.0f};
                mv.color = 0xffffffffu;
                m->vertices.push_back(mv);
            }
        }
        const int stride = kCuppedPatchGrid + 1;
        for (int iy = 0; iy < kCuppedPatchGrid; ++iy) {
            for (int ix = 0; ix < kCuppedPatchGrid; ++ix) {
                const auto a = static_cast<uint32_t>(iy * stride + ix);
                const uint32_t b = a + 1u;
                const uint32_t c = a + static_cast<uint32_t>(stride);
                const uint32_t d = c + 1u;
                m->indices.push_back(a); m->indices.push_back(b); m->indices.push_back(d);
                m->indices.push_back(a); m->indices.push_back(d); m->indices.push_back(c);
            }
        }
        appendMeshPrimitive(*m, matIdx, 0u, 0u, true);
        return ProceduralPbrUtil::finalizeSingleNodeModel(device, std::move(m));
    }

    static std::unique_ptr<render::Model> buildCavityPlugModel(gfx::Device& device,
                                                               const SchismMaterialBank& bank) {
        using namespace render;
        using U = ProceduralPbrUtil;
        auto m = std::make_unique<Model>();
        m->path = "gore/cavity_plug";
        m->meshes.push_back({"cavity_plug"});
        const int fleshMat = bank.bindMaterial(*m, SchismMaterialId::OrganicFlesh);
        m->materials[static_cast<std::size_t>(fleshMat)].doubleSided = true;

        for (int r = 0; r <= kCavityRings; ++r) {
            const float t = static_cast<float>(r) / static_cast<float>(kCavityRings);
            const float rad = std::cos(t * (U::kPi * 0.5f));
            const float z = -std::sin(t * (U::kPi * 0.5f)) * kCavityDepthScale;
            for (int s = 0; s <= kCavitySegs; ++s) {
                const float uf = static_cast<float>(s) / static_cast<float>(kCavitySegs);
                const float ang = uf * U::kTwoPi;
                const float bump = 1.0f + 0.14f * std::sin(ang * 3.0f + t * 5.0f) + 0.08f * std::cos(ang * 5.0f);
                const float px = std::cos(ang) * rad * bump;
                const float py = std::sin(ang) * rad * bump;
                ModelVertex mv;
                mv.pos = {px, py, z};
                mv.nrm = normalize({-px, -py, 0.85f});
                mv.uv = {uf * 2.0f, t * 2.0f};
                mv.color = rgba(
                    static_cast<uint8_t>(std::clamp(245.0f - t * 150.0f, 55.0f, 245.0f)),
                    static_cast<uint8_t>(std::clamp(205.0f - t * 155.0f, 25.0f, 205.0f)),
                    static_cast<uint8_t>(std::clamp(205.0f - t * 155.0f, 25.0f, 205.0f)),
                    255u);
                m->vertices.push_back(mv);
            }
        }
        const int stride = kCavitySegs + 1;
        for (int r = 0; r < kCavityRings; ++r) {
            for (int s = 0; s < kCavitySegs; ++s) {
                const auto a = static_cast<uint32_t>(r * stride + s);
                const uint32_t b = a + static_cast<uint32_t>(stride);
                m->indices.push_back(a); m->indices.push_back(a + 1u); m->indices.push_back(b);
                m->indices.push_back(a + 1u); m->indices.push_back(b + 1u); m->indices.push_back(b);
            }
        }
        appendMeshPrimitive(*m, fleshMat, 0u, 0u, true);
        return U::finalizeSingleNodeModel(device, std::move(m));
    }

    static std::unique_ptr<render::Model> buildMechStumpCapModel(gfx::Device& device,
                                                                 const SchismMaterialBank& bank) {
        using U = ProceduralPbrUtil;
        auto m = std::make_unique<render::Model>();
        m->path = "mech/stump_cap";
        m->meshes.push_back({"mech_stump_cap"});
        const int frameMat = bank.bindMaterial(*m, SchismMaterialId::MechFrame);
        const int shearMat = bank.bindMaterial(*m, SchismMaterialId::MechShearedCap);
        U::appendTaperedCylinder(*m, 0, frameMat, {0.0f, -0.40f, 0.0f}, {0.0f, 0.16f, 0.0f}, 0.96f, 0.88f, 12, true);
        appendRadialCapDisc(*m, shearMat, {0.0f, 0.18f, 0.0f}, 0.84f, 0.06f, 14);
        U::appendTaperedCylinder(*m, 0, frameMat, {0.28f, 0.05f, 0.22f}, {0.42f, 0.72f, 0.30f}, 0.14f, 0.11f, 8, true);
        U::appendTaperedCylinder(*m, 0, frameMat, {-0.26f, 0.05f, -0.18f}, {-0.38f, 0.58f, -0.10f}, 0.12f, 0.10f, 8, true);
        return U::finalizeSingleNodeModel(device, std::move(m));
    }

    static std::unique_ptr<render::Model> buildSpiderIchorStumpModel(gfx::Device& device,
                                                                     const SchismMaterialBank& bank) {
        using U = ProceduralPbrUtil;
        auto m = std::make_unique<render::Model>();
        m->path = "spider/ichor_stump";
        m->meshes.push_back({"spider_ichor_stump"});
        const int chitinMat = bank.bindMaterial(*m, SchismMaterialId::SpiderChitin);
        const int ichorMat = bank.bindMaterial(*m, SchismMaterialId::SpiderIchorCap);
        U::appendTaperedCylinder(*m, 0, chitinMat, {0.0f, -0.35f, 0.0f}, {0.0f, 0.14f, 0.0f}, 0.94f, 0.86f, 10, true);
        appendRadialCapDisc(*m, ichorMat, {0.0f, 0.16f, 0.0f}, 0.82f, 0.16f, 14);
        return U::finalizeSingleNodeModel(device, std::move(m));
    }
};

} // namespace aiverse::demo::anatomy_fps
