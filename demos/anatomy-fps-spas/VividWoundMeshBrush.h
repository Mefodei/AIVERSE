#pragma once
// Per-zone woundable vertex bucketing, nearest-surface-vertex queries, and bind-space
// vertex color/indentation/alpha-cutout deformation for VividWoundDeformer.

#include "VividEnemyTypes.h"
#include "VividWoundOverlayRenderer.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace aiverse::demo::anatomy_fps {

struct VividWoundMeshBrush final {
    static constexpr int64_t kMaxZoneId = 14;
    static constexpr float kBackfaceRejectDot = -0.15f;

    static int64_t mapJointNameToZoneId(const std::string& rawName) {
        std::string s;
        s.reserve(rawName.size());
        for (unsigned char c : rawName) s.push_back(static_cast<char>(std::tolower(c)));
        if (s == "pelvis" || s == "hips" || s == "root") return 1;
        if (s == "spine_01" || s == "spine_02" || s == "spine" || s == "spine1") return 2;
        if (s == "spine_03" || s == "spine_04" || s == "spine_05" || s == "spine2" ||
            s == "chest" || s == "clavicle_l" || s == "clavicle_r") return 3;
        if (s == "head" || s == "neck_01" || s == "neck_02" || s == "neck" || s == "jaw") return 4;
        if (s == "upperarm_l" || s == "leftarm") return 5;
        if (s == "lowerarm_l" || s == "leftforearm") return 6;
        if (s == "hand_l" || s == "lefthand" || s.find("hand_l") != std::string::npos) return 7;
        if (s == "upperarm_r" || s == "rightarm") return 8;
        if (s == "lowerarm_r" || s == "rightforearm") return 9;
        if (s == "hand_r" || s == "righthand" || s.find("hand_r") != std::string::npos) return 10;
        if (s == "thigh_l" || s == "leftupleg") return 11;
        if (s == "calf_l" || s == "foot_l" || s == "leftleg" || s == "leftfoot") return 12;
        if (s == "thigh_r" || s == "rightupleg") return 13;
        if (s == "calf_r" || s == "foot_r" || s == "rightleg" || s == "rightfoot") return 14;
        return 0;
    }

    static std::vector<int64_t> buildJointZoneTable(const render::Model& model) {
        if (model.skins.empty()) return {};
        const auto& skin = model.skins[0];
        std::vector<int64_t> jointToZone(skin.joints.size(), 1);
        for (std::size_t j = 0; j < skin.joints.size(); ++j) {
            int64_t z = 0;
            int cur = skin.joints[j];
            while (z == 0 && cur >= 0 && static_cast<std::size_t>(cur) < model.nodes.size()) {
                z = mapJointNameToZoneId(model.nodes[static_cast<std::size_t>(cur)].name);
                cur = model.nodes[static_cast<std::size_t>(cur)].parent;
            }
            jointToZone[j] = (z >= 1 && z <= kMaxZoneId) ? z : 1;
        }
        return jointToZone;
    }

    static void buildZoneVertexBuckets(const VividModelBundle& bundle,
                                       std::vector<uint32_t>& allWoundableVerts,
                                       std::array<std::vector<uint32_t>, 15>& zoneWoundableVerts) {
        allWoundableVerts.clear();
        for (auto& b : zoneWoundableVerts) b.clear();
        if (!bundle.asset.head) return;

        const std::vector<int64_t> jointToZone = buildJointZoneTable(*bundle.asset.head);
        const std::size_t nVerts = std::min(bundle.baseVertices.size(), bundle.woundableVertexMask.size());
        allWoundableVerts.reserve(nVerts / 2u + 1u);

        for (std::size_t i = 0; i < nVerts; ++i) {
            if (!bundle.woundableVertexMask[i]) continue;
            const auto vi = static_cast<uint32_t>(i);
            allWoundableVerts.push_back(vi);

            const auto& v = bundle.baseVertices[i];
            std::array<bool, 15> added{};
            bool anyAssigned = false;
            for (int k = 0; k < 4; ++k) {
                if (v.weights[k] == 0u) continue;
                const uint32_t jIdx = v.joints[k];
                const int64_t zid = (jIdx < jointToZone.size()) ? jointToZone[jIdx] : 0;
                if (zid >= 1 && zid <= kMaxZoneId && !added[static_cast<std::size_t>(zid)]) {
                    zoneWoundableVerts[static_cast<std::size_t>(zid)].push_back(vi);
                    added[static_cast<std::size_t>(zid)] = true;
                    anyAssigned = true;
                }
            }
            // Share torso-seam vertices across abdomen (2) and chest (3) for continuous cavities.
            if (added[2] && !added[3]) zoneWoundableVerts[3].push_back(vi);
            else if (added[3] && !added[2]) zoneWoundableVerts[2].push_back(vi);
            if (!anyAssigned) zoneWoundableVerts[3].push_back(vi);
        }
    }

    static bool findNearestSurfaceVertex(const VividModelBundle& bundle,
                                         const std::vector<uint32_t>& candidates,
                                         render::float3 queryPos,
                                         render::float3 preferNormal,
                                         float maxRadius,
                                         render::float3& outPos,
                                         render::float3& outNormal) noexcept {
        using namespace render;
        const float maxR2 = maxRadius * maxRadius;
        float bestScore = maxR2;
        int bestIdx = -1;
        for (uint32_t vi : candidates) {
            const auto& v = bundle.baseVertices[vi];
            const float3 d = v.pos - queryPos;
            const float d2 = dot(d, d);
            if (d2 >= maxR2) continue;
            const float score = d2 * (dot(v.nrm, preferNormal) >= 0.0f ? 0.65f : 1.55f);
            if (score < bestScore) {
                bestScore = score;
                bestIdx = static_cast<int>(vi);
            }
        }
        if (bestIdx < 0) return false;
        const auto& best = bundle.baseVertices[static_cast<std::size_t>(bestIdx)];
        outPos = best.pos;
        outNormal = length(best.nrm) > VividWoundOverlayRenderer::kNormalMinLen
            ? normalize(best.nrm)
            : preferNormal;
        return true;
    }

    static uint32_t blendWoundVertexColor(uint32_t existingColor,
                                          float dist,
                                          float stainR,
                                          bool isArmor,
                                          bool carveVertex) noexcept {
        if (carveVertex) {
            return render::rgba(62u, 10u, 10u, 0u);
        }
        uint8_t cr = static_cast<uint8_t>(existingColor & 0xFFu);
        uint8_t cg = static_cast<uint8_t>((existingColor >> 8) & 0xFFu);
        uint8_t cb = static_cast<uint8_t>((existingColor >> 16) & 0xFFu);
        const uint8_t ca = static_cast<uint8_t>((existingColor >> 24) & 0xFFu);

        const float stainT = std::clamp(1.0f - dist / stainR, 0.0f, 1.0f);
        const float s = stainT * stainT;
        const float rMul = 1.0f - s * (1.0f - (isArmor ? 0.36f : 0.62f));
        const float gMul = 1.0f - s * (1.0f - (isArmor ? 0.34f : 0.075f));
        const float bMul = 1.0f - s * (1.0f - (isArmor ? 0.32f : 0.080f));
        cr = static_cast<uint8_t>(std::clamp(static_cast<float>(cr) * rMul, 32.0f, 255.0f));
        cg = static_cast<uint8_t>(std::clamp(static_cast<float>(cg) * gMul, 10.0f, 255.0f));
        cb = static_cast<uint8_t>(std::clamp(static_cast<float>(cb) * bMul, 10.0f, 255.0f));
        return render::rgba(cr, cg, cb, ca);
    }

    static void indentVertexAlongNormal(render::ModelVertex& vertex,
                                        render::float3 basePos,
                                        render::float3 surfNrm,
                                        float dist,
                                        float indentR,
                                        float depthModel) noexcept {
        using namespace render;
        const float indT = std::clamp(1.0f - dist / indentR, 0.0f, 1.0f);
        const float3 targetPos = basePos - surfNrm * (depthModel * indT * indT);
        if (dot(vertex.pos - basePos, surfNrm) > dot(targetPos - basePos, surfNrm)) {
            vertex.pos = targetPos;
        }
    }

    static bool paintAndDeformMesh(const VividModelBundle& bundle,
                                   const std::vector<uint32_t>& candidates,
                                   std::vector<render::ModelVertex>& deformedVertices,
                                   render::float3 center,
                                   render::float3 surfNrm,
                                   float radiusModel,
                                   float depthModel,
                                   bool carveHole,
                                   bool isArmor,
                                   bool& outHasCutoutHoles) {
        using namespace render;
        const float stainR = radiusModel * (carveHole ? 2.75f : 2.40f);
        const float stainR2 = stainR * stainR;
        const float holeR = radiusModel * 0.92f;
        const float indentR = radiusModel * 1.55f;
        bool touched = false;

        for (uint32_t vi : candidates) {
            const float3 basePos = bundle.baseVertices[vi].pos;
            const float3 delta = basePos - center;
            const float d2 = dot(delta, delta);
            if (d2 >= stainR2 || dot(bundle.baseVertices[vi].nrm, surfNrm) < kBackfaceRejectDot) {
                continue;
            }
            const float dist = std::sqrt(d2);
            auto& v = deformedVertices[vi];
            if (dist < indentR) {
                indentVertexAlongNormal(v, basePos, surfNrm, dist, indentR, depthModel);
            }
            const bool carveVertex = carveHole && dist < holeR;
            if (carveVertex) {
                outHasCutoutHoles = true;
            }
            v.color = blendWoundVertexColor(v.color, dist, stainR, isArmor, carveVertex);
            touched = true;
        }
        return touched;
    }
};

} // namespace aiverse::demo::anatomy_fps
