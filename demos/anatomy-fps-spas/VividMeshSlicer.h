#pragma once
// Skinned VividActors anatomy-zone mesh slicer (14 zones + 3x textured sub-chunks per zone).

#include "VividEnemyTypes.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <string>
#include <vector>

namespace aiverse::demo::anatomy_fps {

inline int64_t mapBoneNameToAnatomyZoneId(const std::string& rawName) {
    std::string s;
    s.reserve(rawName.size());
    for (unsigned char c : rawName) {
        s.push_back(static_cast<char>(std::tolower(c)));
    }
    if (s == "pelvis" || s == "hips" || s == "root") return 1;
    if (s == "spine_01" || s == "spine_02" || s == "spine" || s == "spine1") return 2;
    if (s == "spine_03" || s == "spine_04" || s == "spine_05" || s == "spine2" ||
        s == "chest" || s == "clavicle_l" || s == "clavicle_r" ||
        s == "leftshoulder" || s == "rightshoulder") return 3;
    if (s == "head" || s == "neck_01" || s == "neck_02" || s == "neck" || s == "jaw" ||
        s.rfind("vivideye", 0) == 0 || s.rfind("vividlock", 0) == 0 || s.rfind("facial_", 0) == 0) return 4;
    if (s == "upperarm_l" || s == "leftarm") return 5;
    if (s == "lowerarm_l" || s == "leftforearm") return 6;
    if (s == "hand_l" || s == "lefthand" || s.find("hand_l") != std::string::npos) return 7;
    if (s == "upperarm_r" || s == "rightarm") return 8;
    if (s == "lowerarm_r" || s == "rightforearm") return 9;
    if (s == "hand_r" || s == "righthand" || s.find("hand_r") != std::string::npos) return 10;
    if (s == "thigh_l" || s == "leftupleg") return 11;
    if (s == "calf_l" || s == "foot_l" || s == "leftleg" || s == "leftfoot" || s == "lefttoebase") return 12;
    if (s == "thigh_r" || s == "rightupleg") return 13;
    if (s == "calf_r" || s == "foot_r" || s == "rightleg" || s == "rightfoot" || s == "righttoebase") return 14;
    return 0;
}

namespace vivid_slicer_detail {

inline constexpr int kZoneCount = 14;
inline constexpr int kSubChunkSlots = 3;

struct SkinSliceJob {
    int nodeIdx = -1;
    int meshIdx = -1;
    int skinIdx = -1;
    int parentIdx = -1;
    render::float3 t{};
    render::quat r{};
    render::float3 s{1.0f, 1.0f, 1.0f};
};

struct PrimZoneBuckets {
    render::Primitive basePrim{};
    std::array<std::vector<uint32_t>, kZoneCount + 1> tris{};
};

struct SubChunkCentroidAccum {
    std::array<std::array<render::float3, kSubChunkSlots>, kZoneCount + 1> sum{};
    std::array<std::array<uint32_t, kSubChunkSlots>, kZoneCount + 1> count{};
};

inline int64_t resolveAncestralZoneId(const render::Model& model, int startNode, int64_t fallback) {
    int64_t zone = 0;
    int cur = startNode;
    while (zone == 0 && cur >= 0 && static_cast<std::size_t>(cur) < model.nodes.size()) {
        zone = mapBoneNameToAnatomyZoneId(model.nodes[static_cast<std::size_t>(cur)].name);
        cur = model.nodes[static_cast<std::size_t>(cur)].parent;
    }
    return zone > 0 ? zone : fallback;
}

// Pass 1: Classify model nodes into portrait head, rigid attachment, or skinned slice jobs.
inline std::vector<SkinSliceJob> collectSkinSliceJobs(
    render::Model& model,
    std::map<int64_t, std::vector<int>>& outZoneNodes,
    int& outPortraitNode) {
    std::vector<SkinSliceJob> jobs;
    const std::size_t origNodeCount = model.nodes.size();
    for (std::size_t ni = 0; ni < origNodeCount; ++ni) {
        auto& nd = model.nodes[ni];
        if (nd.mesh < 0 || static_cast<std::size_t>(nd.mesh) >= model.meshes.size()) {
            continue;
        }
        const auto& mesh = model.meshes[static_cast<std::size_t>(nd.mesh)];
        const bool isPortraitHead =
            (mesh.name == "VividHead" || nd.name == "Portrait" || !mesh.morphTargetNames.empty());
        if (isPortraitHead) {
            nd.runtimeMutable = true;
            outZoneNodes[4].push_back(static_cast<int>(ni));
            outPortraitNode = static_cast<int>(ni);
            continue;
        }
        if (nd.skin < 0 || static_cast<std::size_t>(nd.skin) >= model.skins.size()) {
            const int64_t z = resolveAncestralZoneId(model, static_cast<int>(ni), 3);
            nd.runtimeMutable = true;
            outZoneNodes[z].push_back(static_cast<int>(ni));
            continue;
        }
        jobs.push_back({static_cast<int>(ni), nd.mesh, nd.skin, nd.parent, nd.t, nd.r, nd.s});
    }
    return jobs;
}

inline int pickDominantTriangleZone(const render::Model& model,
                                    const render::Primitive& prim,
                                    const std::vector<int64_t>& skinJointZone,
                                    const uint32_t tri[3]) noexcept {
    std::array<float, kZoneCount + 1> zw{};
    for (int tv = 0; tv < 3; ++tv) {
        const auto& v = model.vertices[tri[tv]];
        for (int k = 0; k < 4; ++k) {
            const uint8_t w = v.weights[k];
            if (w == 0u) continue;
            const uint16_t rawJ = v.joints[k];
            const uint16_t sj = prim.jointPalette.empty()
                ? rawJ
                : (rawJ < prim.jointPalette.size() ? prim.jointPalette[rawJ] : 0u);
            const int64_t zid = (sj < skinJointZone.size()) ? skinJointZone[sj] : 1;
            if (zid >= 1 && zid <= kZoneCount) {
                zw[static_cast<std::size_t>(zid)] += static_cast<float>(w);
            }
        }
    }
    int bestZone = 1;
    float bestW = -1.0f;
    for (int z = 1; z <= kZoneCount; ++z) {
        const float w = zw[static_cast<std::size_t>(z)];
        if (w >= bestW && w > 0.0f) {
            bestW = w;
            bestZone = z;
        }
    }
    return bestZone;
}

// Pass 2: Bucket each primitive's triangles by dominant skin joint anatomy zone and compute zone AABBs.
inline std::vector<PrimZoneBuckets> bucketPrimitiveTrianglesByZone(
    const render::Model& model,
    const std::vector<render::Primitive>& origPrims,
    const std::vector<int64_t>& skinJointZone,
    std::array<render::float3, kZoneCount + 1>& zoneMin,
    std::array<render::float3, kZoneCount + 1>& zoneMax) {
    for (int z = 0; z <= kZoneCount; ++z) {
        zoneMin[static_cast<std::size_t>(z)] = {
            std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), std::numeric_limits<float>::max()};
        zoneMax[static_cast<std::size_t>(z)] = {
            std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest()};
    }
    std::vector<PrimZoneBuckets> buckets;
    buckets.reserve(origPrims.size());
    for (const auto& prim : origPrims) {
        if (prim.indexCount < 3u || prim.firstIndex + prim.indexCount > model.indices.size()) {
            continue;
        }
        PrimZoneBuckets pb;
        pb.basePrim = prim;
        for (uint32_t t = 0; t + 2u < prim.indexCount; t += 3u) {
            const uint32_t tri[3] = {
                model.indices[prim.firstIndex + t + 0u],
                model.indices[prim.firstIndex + t + 1u],
                model.indices[prim.firstIndex + t + 2u]
            };
            if (tri[0] >= model.vertices.size() || tri[1] >= model.vertices.size() || tri[2] >= model.vertices.size()) {
                continue;
            }
            const int bestZone = pickDominantTriangleZone(model, prim, skinJointZone, tri);
            auto& dst = pb.tris[static_cast<std::size_t>(bestZone)];
            dst.push_back(tri[0]); dst.push_back(tri[1]); dst.push_back(tri[2]);

            const render::float3 c =
                (model.vertices[tri[0]].pos + model.vertices[tri[1]].pos + model.vertices[tri[2]].pos) * (1.0f / 3.0f);
            auto& zmn = zoneMin[static_cast<std::size_t>(bestZone)];
            auto& zmx = zoneMax[static_cast<std::size_t>(bestZone)];
            zmn.x = std::min(zmn.x, c.x); zmn.y = std::min(zmn.y, c.y); zmn.z = std::min(zmn.z, c.z);
            zmx.x = std::max(zmx.x, c.x); zmx.y = std::max(zmx.y, c.y); zmx.z = std::max(zmx.z, c.z);
        }
        buckets.push_back(std::move(pb));
    }
    return buckets;
}

inline int appendSlicedSkinnedNode(render::Model& model,
                                   const SkinSliceJob& job,
                                   const std::string& name,
                                   std::vector<render::Primitive> primitives) {
    render::MeshDef mesh;
    mesh.name = name;
    mesh.primitives = std::move(primitives);
    mesh.deformable = true;
    const int newMeshIdx = static_cast<int>(model.meshes.size());
    model.meshes.push_back(std::move(mesh));

    render::Node node;
    node.name = name;
    node.parent = job.parentIdx;
    node.t = job.t;
    node.r = job.r;
    node.s = job.s;
    node.mesh = newMeshIdx;
    node.skin = job.skinIdx;
    node.runtimeMutable = true;
    const int newNodeIdx = static_cast<int>(model.nodes.size());
    model.nodes.push_back(std::move(node));
    if (job.parentIdx >= 0 && static_cast<std::size_t>(job.parentIdx) < model.nodes.size()) {
        model.nodes[static_cast<std::size_t>(job.parentIdx)].children.push_back(newNodeIdx);
    }
    return newNodeIdx;
}

inline void splitBucketIntoSubChunks(render::Model& model,
                                     const render::Primitive& basePrim,
                                     const std::vector<uint32_t>& zoneTris,
                                     int z,
                                     const render::float3& mn,
                                     const render::float3& mx,
                                     std::array<std::vector<render::Primitive>, kSubChunkSlots>& outSubPrims,
                                     SubChunkCentroidAccum& accum) {
    const float ex = mx.x - mn.x;
    const float ey = mx.y - mn.y;
    const float ez = mx.z - mn.z;
    const int splitAxis = (ey >= ex && ey >= ez) ? 1 : (ex >= ez ? 0 : 2);
    const float lo = splitAxis == 0 ? mn.x : (splitAxis == 1 ? mn.y : mn.z);
    const float span = std::max(1e-4f, splitAxis == 0 ? ex : (splitAxis == 1 ? ey : ez));

    std::array<std::vector<uint32_t>, kSubChunkSlots> subTris;
    for (std::size_t ti = 0; ti + 2u < zoneTris.size(); ti += 3u) {
        const uint32_t i0 = zoneTris[ti + 0u];
        const uint32_t i1 = zoneTris[ti + 1u];
        const uint32_t i2 = zoneTris[ti + 2u];
        const render::float3 c = (model.vertices[i0].pos + model.vertices[i1].pos + model.vertices[i2].pos) * (1.0f / 3.0f);
        const float coord = splitAxis == 0 ? c.x : (splitAxis == 1 ? c.y : c.z);
        const int slot = std::clamp(static_cast<int>(((coord - lo) / span) * static_cast<float>(kSubChunkSlots)), 0, kSubChunkSlots - 1);
        auto& sb = subTris[static_cast<std::size_t>(slot)];
        sb.push_back(i0); sb.push_back(i1); sb.push_back(i2);
        accum.sum[static_cast<std::size_t>(z)][static_cast<std::size_t>(slot)] += c;
        ++accum.count[static_cast<std::size_t>(z)][static_cast<std::size_t>(slot)];
    }
    for (int sc = 0; sc < kSubChunkSlots; ++sc) {
        const auto& sb = subTris[static_cast<std::size_t>(sc)];
        if (sb.empty()) continue;
        render::Primitive sPrim = basePrim;
        sPrim.firstIndex = static_cast<uint32_t>(model.indices.size());
        sPrim.indexCount = static_cast<uint32_t>(sb.size());
        sPrim.shadowBatched = false;
        model.indices.insert(model.indices.end(), sb.begin(), sb.end());
        outSubPrims[static_cast<std::size_t>(sc)].push_back(std::move(sPrim));
    }
}

// Pass 3: Emit zone & 3x sub-chunk primitives/nodes for a single skinned job.
inline void emitZoneAndSubChunkNodes(
    render::Model& model,
    const SkinSliceJob& job,
    const std::vector<PrimZoneBuckets>& primBuckets,
    const std::array<render::float3, kZoneCount + 1>& zoneMin,
    const std::array<render::float3, kZoneCount + 1>& zoneMax,
    std::map<int64_t, std::vector<int>>& outZoneNodes,
    std::map<int64_t, std::array<std::vector<int>, kSubChunkSlots>>& outSubChunkNodes,
    std::vector<int>& createdSubChunkNodes,
    SubChunkCentroidAccum& accum) {
    std::array<std::vector<render::Primitive>, kZoneCount + 1> zonePrims;
    std::array<std::array<std::vector<render::Primitive>, kSubChunkSlots>, kZoneCount + 1> subChunkPrims;

    for (const auto& pb : primBuckets) {
        for (int z = 1; z <= kZoneCount; ++z) {
            const auto& b = pb.tris[static_cast<std::size_t>(z)];
            if (b.empty()) continue;
            render::Primitive slice = pb.basePrim;
            slice.firstIndex = static_cast<uint32_t>(model.indices.size());
            slice.indexCount = static_cast<uint32_t>(b.size());
            slice.shadowBatched = false;
            model.indices.insert(model.indices.end(), b.begin(), b.end());
            zonePrims[static_cast<std::size_t>(z)].push_back(std::move(slice));

            splitBucketIntoSubChunks(
                model, pb.basePrim, b, z,
                zoneMin[static_cast<std::size_t>(z)], zoneMax[static_cast<std::size_t>(z)],
                subChunkPrims[static_cast<std::size_t>(z)], accum);
        }
    }

    model.nodes[static_cast<std::size_t>(job.nodeIdx)].mesh = -1;
    for (int z = 1; z <= kZoneCount; ++z) {
        if (!zonePrims[static_cast<std::size_t>(z)].empty()) {
            const int nodeIdx = appendSlicedSkinnedNode(
                model, job, "anatomy_zone_" + std::to_string(z), std::move(zonePrims[static_cast<std::size_t>(z)]));
            outZoneNodes[z].push_back(nodeIdx);
        }
        for (int sc = 0; sc < kSubChunkSlots; ++sc) {
            auto& scPrims = subChunkPrims[static_cast<std::size_t>(z)][static_cast<std::size_t>(sc)];
            if (scPrims.empty()) continue;
            const int nodeIdx = appendSlicedSkinnedNode(
                model, job, "anatomy_sub_" + std::to_string(z) + "_" + std::to_string(sc), std::move(scPrims));
            outSubChunkNodes[z][static_cast<std::size_t>(sc)].push_back(nodeIdx);
            createdSubChunkNodes.push_back(nodeIdx);
        }
    }
}

} // namespace vivid_slicer_detail

// Splits skinned body meshes into 14 per-anatomy-zone skinned sub-meshes (`outZoneNodes`)
// AND 3 spatial textured sub-chunks per zone (`outSubChunkNodes`).
inline void sliceSkinnedModelByAnatomyZone(render::Model& model,
                                           std::map<int64_t, std::vector<int>>& outZoneNodes,
                                           std::map<int64_t, std::array<std::vector<int>, 3>>& outSubChunkNodes,
                                           std::map<int64_t, std::array<render::float3, 3>>& outSubChunkBindCenter,
                                           std::vector<uint8_t>& outSubChunkFlags,
                                           int& outPortraitNode) {
    using namespace vivid_slicer_detail;
    outZoneNodes.clear();
    outSubChunkNodes.clear();
    outSubChunkBindCenter.clear();
    outPortraitNode = -1;

    SubChunkCentroidAccum accum{};
    const auto jobs = collectSkinSliceJobs(model, outZoneNodes, outPortraitNode);
    std::vector<int> createdSubChunkNodes;

    for (const auto& job : jobs) {
        const auto& skin = model.skins[static_cast<std::size_t>(job.skinIdx)];
        std::vector<int64_t> skinJointZone(skin.joints.size(), 1);
        for (std::size_t j = 0; j < skin.joints.size(); ++j) {
            skinJointZone[j] = resolveAncestralZoneId(model, skin.joints[j], 1);
        }
        const std::vector<render::Primitive> origPrims =
            model.meshes[static_cast<std::size_t>(job.meshIdx)].primitives;
        std::array<render::float3, kZoneCount + 1> zoneMin{};
        std::array<render::float3, kZoneCount + 1> zoneMax{};
        const auto primBuckets = bucketPrimitiveTrianglesByZone(model, origPrims, skinJointZone, zoneMin, zoneMax);
        emitZoneAndSubChunkNodes(
            model, job, primBuckets, zoneMin, zoneMax,
            outZoneNodes, outSubChunkNodes, createdSubChunkNodes, accum);
    }

    for (int z = 1; z <= kZoneCount; ++z) {
        for (int sc = 0; sc < kSubChunkSlots; ++sc) {
            const uint32_t cnt = accum.count[static_cast<std::size_t>(z)][static_cast<std::size_t>(sc)];
            if (cnt > 0u) {
                outSubChunkBindCenter[z][static_cast<std::size_t>(sc)] =
                    accum.sum[static_cast<std::size_t>(z)][static_cast<std::size_t>(sc)] * (1.0f / static_cast<float>(cnt));
            }
        }
    }

    model.finalize();
    outSubChunkFlags.assign(model.nodes.size(), 0u);
    for (int ni : createdSubChunkNodes) {
        if (ni >= 0 && static_cast<std::size_t>(ni) < outSubChunkFlags.size()) {
            outSubChunkFlags[static_cast<std::size_t>(ni)] = 1u;
        }
    }
}

} // namespace aiverse::demo::anatomy_fps
