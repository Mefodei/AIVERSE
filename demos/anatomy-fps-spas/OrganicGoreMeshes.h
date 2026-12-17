#pragma once
// Sculpted organic, mechanical, and arachnid gore/damage overlay meshes for Schism.
// All models borrow resident GPU textures from SchismMaterialBank (zero duplicate texture uploads).

#include "OrganicGoreDecals.h"
#include "ProceduralPbrTextureUtil.h"
#include "SchismMaterialBank.h"
#include "engine/render/Model.h"
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace aiverse::demo::anatomy_fps {

struct OrganicGoreMeshSet final {
    // Organic VIVID humanoid assets
    std::array<std::unique_ptr<render::Model>, 3> gibModels;
    std::unique_ptr<render::Model> stumpFleshModel;
    std::unique_ptr<render::Model> stumpBoneModel;
    std::unique_ptr<render::Model> exposedRibsModel;
    std::unique_ptr<render::Model> bloodPoolModel;
    std::unique_ptr<render::Model> bulletHoleModel;
    std::unique_ptr<render::Model> exitWoundModel;
    std::unique_ptr<render::Model> cavityPlugModel;
    std::unique_ptr<render::Model> wallBloodBurstModel;
    std::unique_ptr<render::Model> wallBloodStreakModel;

    // Non-humanoid overlays (Combat Mech & 8-Legged Spider)
    std::unique_ptr<render::Model> mechArmorHoleModel;
    std::unique_ptr<render::Model> mechStumpCapModel;
    std::unique_ptr<render::Model> mechOilSplatModel;
    std::unique_ptr<render::Model> spiderIchorStumpModel;
    std::unique_ptr<render::Model> spiderIchorSplatModel;

    void init(gfx::Device& device, const SchismMaterialBank& bank) {
        using D = OrganicGoreDecals;
        stumpFleshModel = buildStumpFleshModel(device, bank);
        stumpBoneModel = buildStumpBoneModel(device, bank);
        exposedRibsModel = buildExposedRibsModel(device, bank);
        bloodPoolModel = D::buildPlanarDecalModel(device, bank, "gore/blood_pool", SchismMaterialId::BloodPool);
        bulletHoleModel = D::buildCuppedWoundPatch(device, bank, "gore/bullet_hole", SchismMaterialId::BulletHole);
        exitWoundModel = D::buildCuppedWoundPatch(device, bank, "gore/exit_wound", SchismMaterialId::ExitWound);
        cavityPlugModel = D::buildCavityPlugModel(device, bank);
        wallBloodBurstModel = D::buildPlanarDecalModel(device, bank, "gore/wall_blood_burst", SchismMaterialId::WallBloodBurst);
        wallBloodStreakModel = D::buildPlanarDecalModel(device, bank, "gore/wall_blood_streak", SchismMaterialId::WallBloodStreak);
        for (int v = 0; v < 3; ++v) {
            gibModels[static_cast<std::size_t>(v)] = buildGibModel(device, bank, v);
        }

        mechArmorHoleModel = D::buildCuppedWoundPatch(device, bank, "mech/armor_hole", SchismMaterialId::MechArmorHole);
        mechStumpCapModel = D::buildMechStumpCapModel(device, bank);
        mechOilSplatModel = D::buildPlanarDecalModel(device, bank, "mech/oil_splat", SchismMaterialId::MechOilSplat);
        spiderIchorStumpModel = D::buildSpiderIchorStumpModel(device, bank);
        spiderIchorSplatModel = D::buildPlanarDecalModel(device, bank, "spider/ichor_splat", SchismMaterialId::SpiderIchorSplat);
    }

    void shutdown(gfx::Device& device) {
        visitModels(*this, [&](std::unique_ptr<render::Model>& m) {
            if (m) {
                render::releaseModel(device, *m);
                m.reset();
            }
        });
    }

    // Collects all resident gore/overlay/decal models for startup pipeline prewarming
    // (`Renderer3D::warmModelPipelinesChecked`) to eliminate mid-combat first-blood hitches.
    void collectWarmupModels(std::vector<const render::Model*>& out) const {
        visitModels(*this, [&](const std::unique_ptr<render::Model>& m) {
            if (m) out.push_back(m.get());
        });
    }

private:
    static constexpr int kBoneRings = 10;
    static constexpr int kBoneSegs = 14;
    static constexpr int kRibSteps = 10;
    static constexpr int kRibSides = 8;

    template <typename Self, typename Fn>
    static void visitModels(Self& self, Fn&& fn) {
        for (auto& g : self.gibModels) fn(g);
        fn(self.stumpFleshModel);
        fn(self.stumpBoneModel);
        fn(self.exposedRibsModel);
        fn(self.bloodPoolModel);
        fn(self.bulletHoleModel);
        fn(self.exitWoundModel);
        fn(self.cavityPlugModel);
        fn(self.wallBloodBurstModel);
        fn(self.wallBloodStreakModel);
        fn(self.mechArmorHoleModel);
        fn(self.mechStumpCapModel);
        fn(self.mechOilSplatModel);
        fn(self.spiderIchorStumpModel);
        fn(self.spiderIchorSplatModel);
    }

    static void appendStripQuadIndices(std::vector<uint32_t>& indices,
                                       uint32_t firstVertex,
                                       int rows,
                                       int cols) {
        const int stride = cols + 1;
        for (int r = 0; r < rows; ++r) {
            for (int c = 0; c < cols; ++c) {
                const uint32_t a = firstVertex + static_cast<uint32_t>(r * stride + c);
                const uint32_t b = a + static_cast<uint32_t>(stride);
                indices.push_back(a); indices.push_back(b); indices.push_back(a + 1u);
                indices.push_back(a + 1u); indices.push_back(b); indices.push_back(b + 1u);
            }
        }
    }

    static void appendSculptedBlob(render::Model& model,
                                   int materialIndex,
                                   render::float3 center,
                                   render::float3 radii,
                                   uint32_t seed,
                                   int rings = 10,
                                   int segs = 14,
                                   float irregularity = 0.32f,
                                   float flattenBottom = 0.0f) {
        using namespace render;
        using U = ProceduralPbrUtil;
        const auto firstV = static_cast<uint32_t>(model.vertices.size());
        const auto firstI = static_cast<uint32_t>(model.indices.size());

        for (int r = 0; r <= rings; ++r) {
            const float vf = static_cast<float>(r) / static_cast<float>(rings);
            const float phi = vf * U::kPi;
            const float sinP = std::sin(phi);
            const float cosP = std::cos(phi);
            for (int s = 0; s <= segs; ++s) {
                const float uf = static_cast<float>(s) / static_cast<float>(segs);
                const float theta = uf * U::kTwoPi;
                const float3 dir{sinP * std::cos(theta), cosP, sinP * std::sin(theta)};
                const float disp = 1.0f + irregularity * U::organicNoise3(dir, seed);
                float3 local{dir.x * radii.x * disp, dir.y * radii.y * disp, dir.z * radii.z * disp};
                if (flattenBottom > 0.0f && local.y < -radii.y * (1.0f - flattenBottom)) {
                    const float lim = -radii.y * (1.0f - flattenBottom);
                    local.y = lim + (local.y - lim) * 0.25f;
                }
                ModelVertex mv;
                mv.pos = center + local;
                mv.nrm = dir;
                mv.uv = {uf * 2.0f, vf * 2.0f};
                mv.color = 0xffffffffu;
                model.vertices.push_back(mv);
            }
        }
        appendStripQuadIndices(model.indices, firstV, rings, segs);
        OrganicGoreDecals::appendMeshPrimitive(model, materialIndex, firstV, firstI, true);
    }

    static void appendBoneMarrowCap(render::Model& model,
                                    int marrowMatIdx,
                                    render::float3 centerPos,
                                    render::float3 axis,
                                    render::float3 uAxis,
                                    const std::vector<render::float3>& tipRing) {
        using namespace render;
        const auto mFirstV = static_cast<uint32_t>(model.vertices.size());
        const auto mFirstI = static_cast<uint32_t>(model.indices.size());

        ModelVertex centerV;
        centerV.pos = centerPos;
        centerV.nrm = axis;
        centerV.uv = {0.5f, 0.5f};
        centerV.tangent = {uAxis.x, uAxis.y, uAxis.z, 1.0f};
        model.vertices.push_back(centerV);

        for (int s = 0; s <= kBoneSegs; ++s) {
            ModelVertex rv;
            rv.pos = tipRing[static_cast<std::size_t>(s)];
            rv.nrm = axis;
            rv.uv = {static_cast<float>(s) / static_cast<float>(kBoneSegs), 1.0f};
            rv.tangent = {uAxis.x, uAxis.y, uAxis.z, 1.0f};
            model.vertices.push_back(rv);
        }
        for (int s = 0; s < kBoneSegs; ++s) {
            model.indices.push_back(mFirstV);
            model.indices.push_back(mFirstV + 1u + static_cast<uint32_t>(s));
            model.indices.push_back(mFirstV + 2u + static_cast<uint32_t>(s));
        }
        OrganicGoreDecals::appendMeshPrimitive(model, marrowMatIdx, mFirstV, mFirstI, false);
    }

    static void appendSnappedBone(render::Model& model,
                                  int boneMatIdx,
                                  int marrowMatIdx,
                                  render::float3 base,
                                  render::float3 dir,
                                  float lengthMeters,
                                  float radius,
                                  uint32_t seed) {
        using namespace render;
        using U = ProceduralPbrUtil;
        const float3 axis = normalize(dir);
        const float3 ref = std::abs(axis.y) < 0.9f ? float3{0.0f, 1.0f, 0.0f} : float3{1.0f, 0.0f, 0.0f};
        const float3 uAxis = normalize(cross(ref, axis));
        const float3 vAxis = cross(axis, uAxis);

        const auto firstV = static_cast<uint32_t>(model.vertices.size());
        const auto firstI = static_cast<uint32_t>(model.indices.size());
        std::vector<float3> tipRing(static_cast<std::size_t>(kBoneSegs + 1));

        for (int r = 0; r <= kBoneRings; ++r) {
            const float t = static_cast<float>(r) / static_cast<float>(kBoneRings);
            const float profile = 1.24f * std::exp(-t * 5.0f) + 0.78f + 0.14f * t;
            const float bend = std::sin(t * U::kPi) * radius * 0.32f;
            for (int s = 0; s <= kBoneSegs; ++s) {
                const float uf = static_cast<float>(s) / static_cast<float>(kBoneSegs);
                const float ang = uf * U::kTwoPi;
                const float splin = 0.24f * std::sin(ang * 2.0f + static_cast<float>(seed) * 0.7f) +
                                    0.14f * std::cos(ang * 3.0f - static_cast<float>(seed) * 1.1f) +
                                    0.08f * std::sin(ang * 5.0f + static_cast<float>(seed));
                const float zLen = lengthMeters * (t + (t * t * t) * splin);
                const float rad = radius * profile *
                    (1.0f + 0.09f * std::sin(ang * 3.0f + t * 4.0f + static_cast<float>(seed))) *
                    (t > 0.92f ? 0.88f : 1.0f);
                const float3 radial = uAxis * (std::cos(ang) * rad) + vAxis * (std::sin(ang) * rad);
                const float3 p = base + axis * zLen + uAxis * bend + radial;
                ModelVertex mv;
                mv.pos = p; mv.nrm = normalize(radial); mv.uv = {uf, t}; mv.color = 0xffffffffu;
                model.vertices.push_back(mv);
                if (r == kBoneRings) tipRing[static_cast<std::size_t>(s)] = p;
            }
        }
        appendStripQuadIndices(model.indices, firstV, kBoneRings, kBoneSegs);
        OrganicGoreDecals::appendMeshPrimitive(model, boneMatIdx, firstV, firstI, true);
        appendBoneMarrowCap(model, marrowMatIdx, base + axis * (lengthMeters * 0.88f), axis, uAxis, tipRing);
    }

    static void appendCurvedRib(render::Model& model,
                                int boneMatIdx,
                                render::float3 origin,
                                float sideSign,
                                float arcRadius,
                                float spanRad,
                                float thickY,
                                float thickZ) {
        using namespace render;
        using U = ProceduralPbrUtil;
        const auto firstV = static_cast<uint32_t>(model.vertices.size());
        const auto firstI = static_cast<uint32_t>(model.indices.size());
        for (int i = 0; i <= kRibSteps; ++i) {
            const float t = static_cast<float>(i) / static_cast<float>(kRibSteps);
            const float a = t * spanRad;
            const float3 p{
                origin.x + sideSign * std::sin(a) * arcRadius,
                origin.y - t * 0.008f,
                origin.z + (std::cos(a) - 1.0f) * arcRadius * 0.85f};
            const float3 tanDir = normalize({sideSign * std::cos(a) * arcRadius, -0.008f, -std::sin(a) * arcRadius * 0.85f});
            const float3 up{0.0f, 1.0f, 0.0f};
            const float3 out = normalize(cross(tanDir, up) * sideSign);
            const float taper = 1.0f - t * 0.32f;
            for (int s = 0; s <= kRibSides; ++s) {
                const float uf = static_cast<float>(s) / static_cast<float>(kRibSides);
                const float ang = uf * U::kTwoPi;
                const float3 off = up * (std::sin(ang) * thickY * taper) + out * (std::cos(ang) * thickZ * taper);
                ModelVertex mv;
                mv.pos = p + off; mv.nrm = normalize(off); mv.uv = {uf, t}; mv.color = 0xffffffffu;
                model.vertices.push_back(mv);
            }
        }
        appendStripQuadIndices(model.indices, firstV, kRibSteps, kRibSides);
        OrganicGoreDecals::appendMeshPrimitive(model, boneMatIdx, firstV, firstI, true);
    }

    static std::unique_ptr<render::Model> buildStumpFleshModel(gfx::Device& device, const SchismMaterialBank& bank) {
        auto m = std::make_unique<render::Model>();
        m->path = "gore/stump_flesh";
        m->meshes.push_back({"stump_flesh"});
        const int fleshMat = bank.bindMaterial(*m, SchismMaterialId::OrganicFlesh);
        const int capMat = bank.bindMaterial(*m, SchismMaterialId::OrganicCrossSectionCap);
        appendSculptedBlob(*m, fleshMat, {0.0f, -0.18f, 0.0f}, {1.02f, 0.62f, 1.02f}, 11u, 10, 14, 0.28f);
        appendSculptedBlob(*m, fleshMat, {0.42f, -0.26f, 0.28f}, {0.50f, 0.42f, 0.48f}, 27u, 8, 12, 0.34f);
        appendSculptedBlob(*m, fleshMat, {-0.38f, -0.24f, -0.30f}, {0.48f, 0.40f, 0.50f}, 43u, 8, 12, 0.34f);
        OrganicGoreDecals::appendRadialCapDisc(*m, capMat, {0.0f, 0.24f, 0.0f}, 0.96f, 0.14f, 18);
        return ProceduralPbrUtil::finalizeSingleNodeModel(device, std::move(m));
    }

    static std::unique_ptr<render::Model> buildStumpBoneModel(gfx::Device& device, const SchismMaterialBank& bank) {
        auto m = std::make_unique<render::Model>();
        m->path = "gore/stump_bone";
        m->meshes.push_back({"stump_bone"});
        const int boneMat = bank.bindMaterial(*m, SchismMaterialId::OrganicBone);
        const int marrowMat = bank.bindMaterial(*m, SchismMaterialId::OrganicMarrow);
        appendSnappedBone(*m, boneMat, marrowMat, {0.0f, -0.35f, 0.0f}, {0.04f, 1.0f, -0.03f}, 1.12f, 0.46f, 71u);
        return ProceduralPbrUtil::finalizeSingleNodeModel(device, std::move(m));
    }

    // Recessed chest cavity ribcage: ALL vertices sit strictly behind z <= -0.008 (-Z inside body)
    // and strictly upright along +Y so ribs never float outside clothing or tilt diagonally.
    static std::unique_ptr<render::Model> buildExposedRibsModel(gfx::Device& device, const SchismMaterialBank& bank) {
        auto m = std::make_unique<render::Model>();
        m->path = "gore/exposed_ribs";
        m->meshes.push_back({"exposed_ribs"});
        const int fleshMat = bank.bindMaterial(*m, SchismMaterialId::OrganicFlesh);
        const int boneMat = bank.bindMaterial(*m, SchismMaterialId::OrganicBone);
        const int marrowMat = bank.bindMaterial(*m, SchismMaterialId::OrganicMarrow);

        appendSculptedBlob(*m, marrowMat, {0.0f, 0.0f, -0.042f}, {0.088f, 0.082f, 0.026f}, 103u, 8, 12, 0.22f);
        appendSculptedBlob(*m, fleshMat, {-0.056f, 0.034f, -0.026f}, {0.038f, 0.036f, 0.016f}, 119u, 8, 10, 0.30f);
        appendSculptedBlob(*m, fleshMat, {0.056f, -0.028f, -0.026f}, {0.038f, 0.036f, 0.016f}, 137u, 8, 10, 0.30f);

        appendSnappedBone(*m, boneMat, marrowMat, {0.0f, -0.058f, -0.016f}, {0.0f, 1.0f, 0.0f}, 0.118f, 0.011f, 181u);
        constexpr float kRibY[4] = {0.048f, 0.016f, -0.016f, -0.046f};
        constexpr float kSpanL[4] = {0.72f, 0.86f, 0.78f, 0.62f};
        constexpr float kSpanR[4] = {0.68f, 0.82f, 0.84f, 0.58f};
        for (int r = 0; r < 4; ++r) {
            appendCurvedRib(*m, boneMat, {-0.008f, kRibY[r], -0.013f}, -1.0f, 0.086f, kSpanL[r], 0.0068f, 0.0046f);
            appendCurvedRib(*m, boneMat, { 0.008f, kRibY[r] - 0.003f, -0.013f}, 1.0f, 0.086f, kSpanR[r], 0.0068f, 0.0046f);
        }
        return ProceduralPbrUtil::finalizeSingleNodeModel(device, std::move(m));
    }

    static std::unique_ptr<render::Model> buildGibModel(gfx::Device& device, const SchismMaterialBank& bank, int variant) {
        auto m = std::make_unique<render::Model>();
        m->path = "gore/gib_" + std::to_string(variant);
        m->meshes.push_back({"gib_" + std::to_string(variant)});
        const int fleshMat = bank.bindMaterial(*m, SchismMaterialId::OrganicFlesh);
        const int boneMat = bank.bindMaterial(*m, SchismMaterialId::OrganicBone);
        const int marrowMat = bank.bindMaterial(*m, SchismMaterialId::OrganicMarrow);

        if (variant == 0) {
            appendSculptedBlob(*m, fleshMat, {0.0f, 0.0f, 0.0f}, {0.92f, 0.64f, 1.08f}, 211u, 10, 14, 0.36f, 0.25f);
            appendSculptedBlob(*m, marrowMat, {-0.38f, 0.12f, -0.34f}, {0.48f, 0.42f, 0.52f}, 227u, 8, 10, 0.38f);
            appendSnappedBone(*m, boneMat, marrowMat, {0.10f, -0.08f, 0.12f}, {0.45f, 0.35f, 0.82f}, 1.55f, 0.22f, 239u);
        } else if (variant == 1) {
            appendSculptedBlob(*m, fleshMat, {0.0f, 0.02f, 0.0f}, {1.05f, 0.58f, 0.86f}, 307u, 10, 14, 0.38f, 0.25f);
            appendSculptedBlob(*m, fleshMat, {0.46f, -0.06f, 0.30f}, {0.55f, 0.44f, 0.52f}, 317u, 8, 10, 0.40f);
            appendCurvedRib(*m, boneMat, {-0.25f, 0.18f, 0.10f}, 1.0f, 1.10f, 1.05f, 0.11f, 0.08f);
            appendSnappedBone(*m, boneMat, marrowMat, {-0.18f, -0.05f, -0.15f}, {-0.65f, 0.45f, -0.60f}, 1.25f, 0.18f, 331u);
        } else {
            appendSculptedBlob(*m, fleshMat, {0.0f, 0.0f, 0.0f}, {0.88f, 0.68f, 0.96f}, 401u, 10, 14, 0.35f, 0.22f);
            appendSculptedBlob(*m, marrowMat, {0.36f, 0.16f, -0.22f}, {0.50f, 0.46f, 0.48f}, 419u, 8, 10, 0.38f);
            appendSnappedBone(*m, boneMat, marrowMat, {-0.08f, 0.0f, 0.05f}, {-0.25f, 0.85f, 0.45f}, 1.38f, 0.24f, 433u);
        }
        return ProceduralPbrUtil::finalizeSingleNodeModel(device, std::move(m));
    }
};

} // namespace aiverse::demo::anatomy_fps
