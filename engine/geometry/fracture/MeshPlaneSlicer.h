#pragma once
// AIVERSE mesh-fracture: SPATIUM-accelerated exact half-space triangle mesh slicer
// with canonical edge-split caching (zero T-junctions) and automatic boundary capping.
// Delegates low-level edge caching and half-mesh builders to MeshSliceHelpers.h.
// Zero dependency on engine/render.
// GPU-TWIN: exempt — synchronous CPU mesh output; measured 5120-tri cut is ~0.76 ms and requires exact boundary classification and stable emission order.

#include "MeshCapTriangulator.h"
#include "MeshSliceHelpers.h"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace aiverse::geometry::fracture {

namespace slicer_detail {

inline void emitClippedTriangleHalf(const SplitMesh& src,
                                    const uint32_t vi[3],
                                    const int8_t s[3],
                                    const std::vector<double>& dists,
                                    SkinWeightTransfer skinMode,
                                    uint32_t mat,
                                    uint8_t isCap,
                                    HalfBuilder* out,
                                    int8_t keepSign) {
    if (!out) return;
    std::array<uint32_t, 4> poly{};
    std::size_t count = 0u;
    for (int i = 0; i < 3; ++i) {
        const int j = (i + 1) % 3;
        const uint32_t a = vi[i];
        const uint32_t b = vi[j];
        const int8_t sa = s[i] * keepSign;
        const int8_t sb = s[j] * keepSign;
        if (sa >= 0) {
            poly[count++] = out->mapOrig(a, src);
        }
        if ((sa > 0 && sb < 0) || (sa < 0 && sb > 0)) {
            poly[count++] = out->getOrSplitEdge(a, b, dists[a], dists[b], src, skinMode);
        }
    }
    if (count < 3u) return;
    out->addTriangle(poly[0], poly[1], poly[2], mat, isCap);
    if (count == 4u) {
        out->addTriangle(poly[0], poly[2], poly[3], mat, isCap);
    }
}

// Clips one straddling triangle into whichever half-builders are non-null.
inline void clipTriangleToHalves(const SplitMesh& src,
                                 std::size_t t,
                                 const CutPlane& plane,
                                 const std::vector<double>& dists,
                                 const std::vector<int8_t>& sides,
                                 SkinWeightTransfer skinMode,
                                 HalfBuilder* posOut,
                                 HalfBuilder* negOut) {
    const uint32_t vi[3] = {
        src.indices[3u * t + 0u],
        src.indices[3u * t + 1u],
        src.indices[3u * t + 2u]
    };
    const int8_t s[3] = {sides[vi[0]], sides[vi[1]], sides[vi[2]]};
    const bool hasPos = (s[0] > 0 || s[1] > 0 || s[2] > 0);
    const bool hasNeg = (s[0] < 0 || s[1] < 0 || s[2] < 0);

    if (!hasPos && !hasNeg) {
        const Vec3f e1 = detail::vSub(src.vertices[vi[1]].pos, src.vertices[vi[0]].pos);
        const Vec3f e2 = detail::vSub(src.vertices[vi[2]].pos, src.vertices[vi[0]].pos);
        const bool alignPos = detail::vDot(detail::vCross(e1, e2), plane.normal) >= 0.f;
        HalfBuilder* target = alignPos ? negOut : posOut;
        if (target) target->copyOriginalTriangle(src, t);
        return;
    }
    if (hasPos && !hasNeg) {
        if (posOut) posOut->copyOriginalTriangle(src, t);
        return;
    }
    if (hasNeg && !hasPos) {
        if (negOut) negOut->copyOriginalTriangle(src, t);
        return;
    }

    const uint32_t mat = src.triangleMaterial(t);
    const uint8_t isCap = src.triangleIsCap(t) ? 1u : 0u;
    emitClippedTriangleHalf(src, vi, s, dists, skinMode, mat, isCap, posOut, +1);
    emitClippedTriangleHalf(src, vi, s, dists, skinMode, mat, isCap, negOut, -1);
}

inline void classifyVerticesAgainstPlane(const SplitMesh& input,
                                         const CutPlane& plane,
                                         float eps,
                                         std::vector<double>& dists,
                                         std::vector<int8_t>& sides,
                                         bool& outAnyPos,
                                         bool& outAnyNeg) {
    const std::size_t vCount = input.vertices.size();
    dists.resize(vCount);
    sides.resize(vCount);
    outAnyPos = false;
    outAnyNeg = false;

    const double px = plane.point[0], py = plane.point[1], pz = plane.point[2];
    const double nx = plane.normal[0], ny = plane.normal[1], nz = plane.normal[2];
    const double epsD = double(eps);
    for (std::size_t i = 0; i < vCount; ++i) {
        const auto& p = input.vertices[i].pos;
        const double d = (double(p[0]) - px) * nx + (double(p[1]) - py) * ny + (double(p[2]) - pz) * nz;
        dists[i] = d;
        if (d > epsD) {
            sides[i] = 1;
            outAnyPos = true;
        } else if (d < -epsD) {
            sides[i] = -1;
            outAnyNeg = true;
        } else {
            sides[i] = 0;
        }
    }
}

// Inline-first traversal stack that spills cleanly to heap if a deep/degenerate BVH
// exceeds kBvhStackCapacity, guaranteeing zero silent triangle drops.
struct BvhTraversalStack {
    std::array<uint32_t, kBvhStackCapacity> inlineBuf{};
    uint32_t inlineTop = 0u;
    std::vector<uint32_t> spill;

    bool empty() const noexcept { return inlineTop == 0u && spill.empty(); }

    void push(uint32_t nodeIdx) {
        if (spill.empty() && inlineTop < kBvhStackCapacity) {
            inlineBuf[inlineTop++] = nodeIdx;
        } else {
            spill.push_back(nodeIdx);
        }
    }

    uint32_t pop() noexcept {
        if (!spill.empty()) {
            const uint32_t v = spill.back();
            spill.pop_back();
            return v;
        }
        return inlineBuf[--inlineTop];
    }
};

inline void copyBvhSubtree(const SplitMesh& input,
                           const spatial::FloatBoxHierarchy& bvh,
                           uint32_t nodeIdx,
                           HalfBuilder* dst) {
    if (!dst) return;
    BvhTraversalStack stack;
    stack.push(nodeIdx);
    while (!stack.empty()) {
        const auto& n = bvh.nodes[stack.pop()];
        if (n.info[2] == spatial::FloatBoxHierarchy::kLeaf) {
            const uint32_t first = n.info[0];
            const uint32_t count = n.info[1];
            for (uint32_t k = 0; k < count; ++k) {
                dst->copyOriginalTriangle(input, bvh.order[first + k]);
            }
        } else {
            stack.push(n.info[2]);
            stack.push(n.info[3]);
        }
    }
}

inline void traverseBvhAgainstPlane(const SplitMesh& input,
                                    const spatial::FloatBoxHierarchy& bvh,
                                    const CutPlane& plane,
                                    float eps,
                                    const std::vector<double>& dists,
                                    const std::vector<int8_t>& sides,
                                    SkinWeightTransfer skinMode,
                                    HalfBuilder* posOut,
                                    HalfBuilder* negOut) {
    BvhTraversalStack stack;
    stack.push(0u);
    while (!stack.empty()) {
        const uint32_t ni = stack.pop();
        const auto& node = bvh.nodes[ni];
        const int cls = classifyAabbPlane(node.lo, node.hi, plane, eps);
        if (cls > 0) {
            copyBvhSubtree(input, bvh, ni, posOut);
            continue;
        }
        if (cls < 0) {
            copyBvhSubtree(input, bvh, ni, negOut);
            continue;
        }
        if (node.info[2] == spatial::FloatBoxHierarchy::kLeaf) {
            const uint32_t first = node.info[0];
            const uint32_t count = node.info[1];
            for (uint32_t k = 0; k < count; ++k) {
                clipTriangleToHalves(input, bvh.order[first + k], plane, dists, sides,
                                     skinMode, posOut, negOut);
            }
        } else {
            stack.push(node.info[2]);
            stack.push(node.info[3]);
        }
    }
}

inline void collectSideInternal(const SplitMesh& input,
                                const CutPlane& plane,
                                const spatial::FloatBoxHierarchy* bvh,
                                const CapPolicy& capPolicy,
                                const SplitBudgets& budgets,
                                HalfBuilder* posOut,
                                HalfBuilder* negOut,
                                bool& outAnyPos,
                                bool& outAnyNeg,
                                std::vector<double>* scratchDists = nullptr,
                                std::vector<int8_t>* scratchSides = nullptr) {
    const std::size_t vCount = input.vertices.size();
    const std::size_t triCount = input.triangleCount();
    const float eps = std::max(budgets.epsilon, kMinSliceEps);

    std::vector<double> localDists;
    std::vector<int8_t> localSides;
    auto& dists = scratchDists ? *scratchDists : localDists;
    auto& sides = scratchSides ? *scratchSides : localSides;
    classifyVerticesAgainstPlane(input, plane, eps, dists, sides, outAnyPos, outAnyNeg);

    if (!outAnyPos || !outAnyNeg) {
        if (outAnyPos && posOut) posOut->mesh = input;
        else if (outAnyNeg && negOut) negOut->mesh = input;
        return;
    }

    if (posOut) posOut->init(vCount, triCount / 2u + 32u, budgets.maxOutputTriangles);
    if (negOut) negOut->init(vCount, triCount / 2u + 32u, budgets.maxOutputTriangles);

    if (bvh && !bvh->nodes.empty()) {
        traverseBvhAgainstPlane(
            input, *bvh, plane, eps, dists, sides, capPolicy.skinTransfer, posOut, negOut);
        return;
    }
    for (std::size_t t = 0; t < triCount; ++t) {
        clipTriangleToHalves(input, t, plane, dists, sides, capPolicy.skinTransfer, posOut, negOut);
    }
}

inline void appendSideShards(SplitMesh& sideMesh,
                             bool isPositive,
                             const CapPolicy& capPolicy,
                             const SplitBudgets& budgets,
                             float eps,
                             uint32_t& nextShardId,
                             std::vector<ShardOutput>& dst) {
    if (sideMesh.empty()) return;
    std::vector<SplitMesh> parts;
    if (capPolicy.splitDisconnectedIslands) {
        parts = splitConnectedIslands(sideMesh, budgets.maxIslands, std::max(eps * 2.f, kMinIslandEps));
    } else {
        parts.push_back(std::move(sideMesh));
    }
    for (auto& part : parts) {
        ShardOutput shard{};
        shard.shardId = nextShardId++;
        shard.cellIndex = isPositive ? 0 : 1;
        shard.positiveSide = isPositive;
        shard.mesh = std::move(part);
        dst.push_back(std::move(shard));
    }
}

} // namespace slicer_detail

// Clips `input` into `outMesh` (positive half-space of `rawPlane`) reusing scratch buffers.
// Contract: clears `outMesh` on failure (returning false) so callers never observe stale
// geometry; entirely coplanar input belongs to the negative side and yields empty `outMesh`.
// If supplied, `prebuiltBvh` must match the exact `input` topology and coordinates.
inline bool clipMeshToPositiveHalfSpaceOut(const SplitMesh& input,
                                           SplitMesh& outMesh,
                                           const CutPlane& rawPlane,
                                           const CapPolicy& capPolicy = {},
                                           const SplitBudgets& budgets = {},
                                           const spatial::FloatBoxHierarchy* prebuiltBvh = nullptr,
                                           slicer_detail::SlicerScratch* scratch = nullptr,
                                           bool skipInputValidation = false) {
    outMesh = SplitMesh{};
    if (input.empty() || (!skipInputValidation && !input.valid()) || !rawPlane.isValid() ||
        !std::isfinite(budgets.epsilon) || budgets.epsilon < 0.f) {
        return false;
    }
    const CutPlane plane = rawPlane.normalized();
    const float eps = std::max(budgets.epsilon, slicer_detail::kMinSliceEps);

    if (prebuiltBvh && !prebuiltBvh->nodes.empty()) {
        const int boxCls = slicer_detail::classifyAabbPlane(
            prebuiltBvh->nodes[0].lo, prebuiltBvh->nodes[0].hi, plane, eps);
        if (boxCls > 0) {
            outMesh = input;
            return true;
        }
        if (boxCls < 0) {
            outMesh = SplitMesh{};
            return true;
        }
    }

    slicer_detail::SlicerScratch localScratch;
    auto& sc = scratch ? *scratch : localScratch;
    bool anyPos = false, anyNeg = false;
    slicer_detail::collectSideInternal(
        input, plane, prebuiltBvh, capPolicy, budgets, &sc.posBuilder, nullptr,
        anyPos, anyNeg, &sc.dists, &sc.sides);

    if (!anyPos) {
        outMesh = SplitMesh{};
        return true;
    }
    if (!anyNeg) {
        outMesh = input;
        return true;
    }
    if (capPolicy.generateCaps && !sc.posBuilder.mesh.empty()) {
        const Vec3f posCapNormal = detail::vScale(plane.normal, -1.f);
        (void)capOpenPlaneBoundary(sc.posBuilder.mesh, plane, posCapNormal, capPolicy,
                                   std::max(eps * 2.f, slicer_detail::kMinCapEps));
    }
    outMesh = std::move(sc.posBuilder.mesh);
    return true;
}

// Clips `mesh` in-place to the positive half-space of `plane` (dot(p - point, normal) >= 0)
// and caps the newly exposed planar cross-section. Optimized single-half path for Voronoi cells.
inline bool clipMeshToPositiveHalfSpace(SplitMesh& mesh,
                                        const CutPlane& rawPlane,
                                        const CapPolicy& capPolicy = {},
                                        const SplitBudgets& budgets = {},
                                        const spatial::FloatBoxHierarchy* prebuiltBvh = nullptr,
                                        slicer_detail::SlicerScratch* scratch = nullptr,
                                        bool skipInputValidation = false) {
    if (mesh.empty() || (!skipInputValidation && !mesh.valid()) || !rawPlane.isValid() ||
        !std::isfinite(budgets.epsilon) || budgets.epsilon < 0.f) {
        return false;
    }
    const CutPlane plane = rawPlane.normalized();
    const float eps = std::max(budgets.epsilon, slicer_detail::kMinSliceEps);

    slicer_detail::SlicerScratch localScratch;
    auto& sc = scratch ? *scratch : localScratch;
    bool anyPos = false, anyNeg = false;
    slicer_detail::collectSideInternal(
        mesh, plane, prebuiltBvh, capPolicy, budgets, &sc.posBuilder, nullptr,
        anyPos, anyNeg, &sc.dists, &sc.sides);

    if (!anyPos) {
        mesh = SplitMesh{};
        return true;
    }
    if (!anyNeg) {
        return true;
    }
    if (capPolicy.generateCaps && !sc.posBuilder.mesh.empty()) {
        const Vec3f posCapNormal = detail::vScale(plane.normal, -1.f);
        (void)capOpenPlaneBoundary(sc.posBuilder.mesh, plane, posCapNormal, capPolicy,
                                   std::max(eps * 2.f, slicer_detail::kMinCapEps));
    }
    std::swap(mesh, sc.posBuilder.mesh);
    return true;
}

// Slices `input` into positive (`dot >= 0`) and negative (`dot <= 0`) meshes along `rawPlane`,
// caps exposed cross-sections, and optionally splits disconnected islands.
inline PlaneSplitResult sliceMeshByPlane(const SplitMesh& input,
                                         const CutPlane& rawPlane,
                                         const CapPolicy& capPolicy = {},
                                         const SplitBudgets& budgets = {},
                                         const spatial::FloatBoxHierarchy* prebuiltBvh = nullptr) {
    PlaneSplitResult result{};
    if (input.empty() || !input.valid() || !rawPlane.isValid() ||
        !std::isfinite(budgets.epsilon) || budgets.epsilon < 0.f) {
        return result;
    }

    const CutPlane plane = rawPlane.normalized();
    const float eps = std::max(budgets.epsilon, slicer_detail::kMinSliceEps);

    slicer_detail::HalfBuilder posBuilder;
    slicer_detail::HalfBuilder negBuilder;
    bool anyPos = false, anyNeg = false;
    slicer_detail::collectSideInternal(
        input, plane, prebuiltBvh, capPolicy, budgets, &posBuilder, &negBuilder, anyPos, anyNeg);

    if (!anyPos || !anyNeg) {
        result.didSplit = false;
        ShardOutput intact{};
        intact.shardId = 1u;
        intact.cellIndex = anyPos ? 0 : 1;
        intact.positiveSide = anyPos;
        intact.mesh = input;
        (anyPos ? result.positiveShards : result.negativeShards).push_back(std::move(intact));
        return result;
    }

    result.didSplit = true;
    const float capEps = std::max(eps * 2.f, slicer_detail::kMinCapEps);
    if (capPolicy.generateCaps) {
        if (!posBuilder.mesh.empty()) {
            result.capLoopCount += capOpenPlaneBoundary(
                posBuilder.mesh, plane, detail::vScale(plane.normal, -1.f), capPolicy, capEps).loopCount;
        }
        if (!negBuilder.mesh.empty()) {
            result.capLoopCount += capOpenPlaneBoundary(
                negBuilder.mesh, plane, plane.normal, capPolicy, capEps).loopCount;
        }
    }

    uint32_t nextShardId = 1u;
    slicer_detail::appendSideShards(posBuilder.mesh, true, capPolicy, budgets, eps, nextShardId, result.positiveShards);
    slicer_detail::appendSideShards(negBuilder.mesh, false, capPolicy, budgets, eps, nextShardId, result.negativeShards);
    return result;
}

} // namespace aiverse::geometry::fracture
