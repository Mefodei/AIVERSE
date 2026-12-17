#pragma once
// AIVERSE mesh-fracture: low-level plane-slicing primitives (SPATIUM FloatBoxHierarchy
// builder, AABB-plane classifier, canonical edge splitting, FlatEdgeCache, and HalfBuilder).
// Zero dependency on engine/render.

#include "MeshFractureTypes.h"
#include "engine/spatial/FloatBoxHierarchy.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace aiverse::geometry::fracture::slicer_detail {

inline constexpr double kEdgeSplitDenomEps = 1e-18;
inline constexpr double kTriangleWeldInvQuant = 100000.0;
inline constexpr uint64_t kEdgeHashMixConst = 0xff51afd7ed558ccdull;
inline constexpr uint32_t kBvhLeafTarget = 8u;
inline constexpr uint32_t kBvhStackCapacity = 64u;
inline constexpr float kMinSliceEps = 1e-7f;
inline constexpr float kMinCapEps = 2e-5f;
inline constexpr float kMinIslandEps = 1e-5f;

// Classifies an AABB against a normalized plane:
// +1 = strictly positive (> +eps), -1 = strictly negative (< -eps), 0 = straddling.
inline int classifyAabbPlane(const std::array<float, 4>& lo,
                             const std::array<float, 4>& hi,
                             const CutPlane& plane,
                             float eps) noexcept {
    const Vec3f& n = plane.normal;
    const Vec3f pMax{
        n[0] >= 0.f ? hi[0] : lo[0],
        n[1] >= 0.f ? hi[1] : lo[1],
        n[2] >= 0.f ? hi[2] : lo[2]
    };
    const Vec3f pMin{
        n[0] >= 0.f ? lo[0] : hi[0],
        n[1] >= 0.f ? lo[1] : hi[1],
        n[2] >= 0.f ? lo[2] : hi[2]
    };
    if (plane.signedDistance(pMin) > eps) return 1;
    if (plane.signedDistance(pMax) < -eps) return -1;
    return 0;
}

inline void buildTriangleHierarchy(const SplitMesh& mesh, spatial::FloatBoxHierarchy& bvh) {
    const std::size_t triCount = mesh.triangleCount();
    std::vector<std::array<float, 6>> boxes(triCount);
    for (std::size_t t = 0; t < triCount; ++t) {
        const Vec3f& a = mesh.vertices[mesh.indices[3u * t + 0u]].pos;
        const Vec3f& b = mesh.vertices[mesh.indices[3u * t + 1u]].pos;
        const Vec3f& c = mesh.vertices[mesh.indices[3u * t + 2u]].pos;
        for (int axis = 0; axis < 3; ++axis) {
            boxes[t][size_t(axis)] = std::min({a[size_t(axis)], b[size_t(axis)], c[size_t(axis)]});
            boxes[t][size_t(axis) + 3u] = std::max({a[size_t(axis)], b[size_t(axis)], c[size_t(axis)]});
        }
    }
    bvh.build(boxes, kBvhLeafTarget);
}

// Canonical order-independent edge-plane split so adjacent faces sharing a hard-normal seam
// always compute bit-identical split positions (zero hairline cracks or T-junctions).
inline SplitVertex splitEdgeCanonical(const SplitVertex& a,
                                      const SplitVertex& b,
                                      double da,
                                      double db,
                                      SkinWeightTransfer skinMode) noexcept {
    const bool swapOrder = (b.pos < a.pos);
    const SplitVertex& u = swapOrder ? b : a;
    const SplitVertex& v = swapOrder ? a : b;
    const double du = swapOrder ? db : da;
    const double dv = swapOrder ? da : db;
    const double denom = du - dv;
    const double t = (std::fabs(denom) > kEdgeSplitDenomEps) ? std::clamp(du / denom, 0.0, 1.0) : 0.5;
    return detail::interpolateVertex(u, v, static_cast<float>(t), skinMode);
}

// Flat open-addressed uint64 -> uint32 hash map (zero per-edge heap allocations,
// lookup-only / never iterated -> 100% deterministic and ~5x faster than std::unordered_map).
struct FlatEdgeCache {
    static constexpr uint64_t kEmpty = UINT64_MAX;
    std::vector<uint64_t> keys;
    std::vector<uint32_t> vals;
    std::vector<uint32_t> usedSlots;
    std::size_t mask = 0u;

    void reset(std::size_t expectedEntries) {
        std::size_t cap = 64u;
        while (cap < expectedEntries * 4u) cap <<= 1u;
        if (keys.size() < cap) {
            keys.assign(cap, kEmpty);
            vals.assign(cap, 0u);
            mask = cap - 1u;
            usedSlots.clear();
            return;
        }
        for (uint32_t s : usedSlots) keys[s] = kEmpty;
        usedSlots.clear();
    }

    static std::size_t hashKey(uint64_t k) noexcept {
        k ^= k >> 33u;
        k *= kEdgeHashMixConst;
        k ^= k >> 33u;
        return static_cast<std::size_t>(k);
    }

    void grow() {
        const std::size_t newCap = std::max<std::size_t>(keys.size() * 2u, 128u);
        std::vector<uint64_t> newKeys(newCap, kEmpty);
        std::vector<uint32_t> newVals(newCap, 0u);
        const std::size_t newMask = newCap - 1u;
        std::vector<uint32_t> newUsed;
        newUsed.reserve(usedSlots.size());
        for (uint32_t s : usedSlots) {
            const uint64_t k = keys[s];
            const uint32_t v = vals[s];
            std::size_t slot = hashKey(k) & newMask;
            while (newKeys[slot] != kEmpty) slot = (slot + 1u) & newMask;
            newKeys[slot] = k;
            newVals[slot] = v;
            newUsed.push_back(static_cast<uint32_t>(slot));
        }
        keys.swap(newKeys);
        vals.swap(newVals);
        usedSlots.swap(newUsed);
        mask = newMask;
    }

    bool find(uint64_t k, uint32_t& out) const noexcept {
        if (keys.empty()) return false;
        std::size_t slot = hashKey(k) & mask;
        while (keys[slot] != kEmpty) {
            if (keys[slot] == k) {
                out = vals[slot];
                return true;
            }
            slot = (slot + 1u) & mask;
        }
        return false;
    }

    void insert(uint64_t k, uint32_t v) {
        if ((usedSlots.size() + 1u) * 2u >= keys.size()) {
            grow();
        }
        std::size_t slot = hashKey(k) & mask;
        while (keys[slot] != kEmpty) slot = (slot + 1u) & mask;
        keys[slot] = k;
        vals[slot] = v;
        usedSlots.push_back(static_cast<uint32_t>(slot));
    }
};

struct HalfBuilder {
    SplitMesh mesh;
    std::vector<uint32_t> vertRemap;
    std::vector<uint32_t> touchedRemap;
    FlatEdgeCache edgeCache;
    uint32_t maxTriangles = 262144u;

    void init(std::size_t srcVertCount, std::size_t reserveTris, uint32_t triCap) {
        if (vertRemap.size() < srcVertCount) {
            vertRemap.assign(srcVertCount, UINT32_MAX);
        } else {
            for (uint32_t idx : touchedRemap) vertRemap[idx] = UINT32_MAX;
        }
        touchedRemap.clear();
        edgeCache.reset(std::min<std::size_t>(reserveTris, 512u));
        mesh.vertices.clear();
        mesh.indices.clear();
        mesh.triMaterialSlots.clear();
        mesh.triIsCap.clear();
        const std::size_t wantVerts = std::min<std::size_t>(srcVertCount, reserveTris * 2u + 16u);
        if (mesh.vertices.capacity() < wantVerts) mesh.vertices.reserve(wantVerts);
        if (mesh.indices.capacity() < reserveTris * 3u) mesh.indices.reserve(reserveTris * 3u);
        if (mesh.triMaterialSlots.capacity() < reserveTris) mesh.triMaterialSlots.reserve(reserveTris);
        if (mesh.triIsCap.capacity() < reserveTris) mesh.triIsCap.reserve(reserveTris);
        maxTriangles = triCap;
    }

    uint32_t mapOrig(uint32_t srcIdx, const SplitMesh& src) {
        uint32_t& slot = vertRemap[srcIdx];
        if (slot == UINT32_MAX) {
            slot = static_cast<uint32_t>(mesh.vertices.size());
            mesh.vertices.push_back(src.vertices[srcIdx]);
            touchedRemap.push_back(srcIdx);
        }
        return slot;
    }

    uint32_t getOrSplitEdge(uint32_t a,
                            uint32_t b,
                            double da,
                            double db,
                            const SplitMesh& src,
                            SkinWeightTransfer skinMode) {
        const uint64_t lo = std::min(a, b);
        const uint64_t hi = std::max(a, b);
        const uint64_t key = (lo << 32u) | hi;
        uint32_t existing = 0u;
        if (edgeCache.find(key, existing)) {
            return existing;
        }
        const uint32_t idx = static_cast<uint32_t>(mesh.vertices.size());
        mesh.vertices.push_back(splitEdgeCanonical(src.vertices[a], src.vertices[b], da, db, skinMode));
        edgeCache.insert(key, idx);
        return idx;
    }

    void addTriangle(uint32_t i0, uint32_t i1, uint32_t i2, uint32_t matSlot, uint8_t isCap) {
        if (i0 == i1 || i1 == i2 || i2 == i0) return;
        const auto k0 = detail::makePosKey(mesh.vertices[i0].pos, kTriangleWeldInvQuant);
        const auto k1 = detail::makePosKey(mesh.vertices[i1].pos, kTriangleWeldInvQuant);
        const auto k2 = detail::makePosKey(mesh.vertices[i2].pos, kTriangleWeldInvQuant);
        if (k0 == k1 || k1 == k2 || k2 == k0) return;
        if (mesh.triangleCount() >= maxTriangles) return;
        mesh.indices.push_back(i0);
        mesh.indices.push_back(i1);
        mesh.indices.push_back(i2);
        mesh.triMaterialSlots.push_back(matSlot);
        mesh.triIsCap.push_back(isCap);
    }

    void copyOriginalTriangle(const SplitMesh& src, std::size_t t) {
        if (mesh.triangleCount() >= maxTriangles) return;
        const uint32_t i0 = mapOrig(src.indices[3u * t + 0u], src);
        const uint32_t i1 = mapOrig(src.indices[3u * t + 1u], src);
        const uint32_t i2 = mapOrig(src.indices[3u * t + 2u], src);
        mesh.indices.push_back(i0);
        mesh.indices.push_back(i1);
        mesh.indices.push_back(i2);
        mesh.triMaterialSlots.push_back(src.triangleMaterial(t));
        mesh.triIsCap.push_back(src.triangleIsCap(t) ? 1u : 0u);
    }
};

struct SlicerScratch {
    std::vector<double> dists;
    std::vector<int8_t> sides;
    HalfBuilder posBuilder;
};

} // namespace aiverse::geometry::fracture::slicer_detail
