#pragma once
// AIVERSE mesh-fracture: deterministic 2D radial glass shatter (via SPATIUM Delaunay2)
// and 3D volumetric Voronoi fracture (via SPATIUM DelaunayTetrahedralization + MeshPlaneSlicer).
// Zero dependency on engine/render.
// GPU-TWIN: exempt — sequential PCG32 site/Delaunay construction and CPU mesh shard assembly (single-shot/async prop fracture; per-cell Voronoi clipping tracked as future GPU-twin candidate after stage profiling).

#include "MeshPlaneSlicer.h"
#include "ShardProperties.h"
#include "engine/spatial/Delaunay2.h"
#include "engine/spatial/Tetrahedralization.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <utility>
#include <vector>

namespace aiverse::geometry::fracture {

namespace voronoi_detail {

inline constexpr float kTwoPiF = 6.28318530717958647692f;
inline constexpr float kMinSiteDistSq = 1e-8f;
inline constexpr float kMinBisectorDistSq = 1e-12f;
inline constexpr float kSlabDistanceWeight = 0.15f;
inline constexpr std::size_t kBvhMinTriangles = 2048u;
inline constexpr float kMinContactTol = 1e-3f;
inline constexpr uint64_t kRadialRngStream = 0x243f6a8885a308d3ull;
inline constexpr uint64_t kVolumetricRngStream = 0x9e3779b97f4a7c15ull;

inline void computeMeshAabb(const SplitMesh& mesh, Vec3f& mn, Vec3f& mx) noexcept {
    mn = mesh.vertices[0].pos;
    mx = mn;
    for (const auto& v : mesh.vertices) {
        for (int a = 0; a < 3; ++a) {
            mn[size_t(a)] = std::min(mn[size_t(a)], v.pos[size_t(a)]);
            mx[size_t(a)] = std::max(mx[size_t(a)], v.pos[size_t(a)]);
        }
    }
}

inline int resolveThinAxis(const Vec3f& size, int requestedAxis) noexcept {
    if (requestedAxis >= 0 && requestedAxis <= 2) return requestedAxis;
    int axis = 0;
    if (size[1] < size[size_t(axis)]) axis = 1;
    if (size[2] < size[size_t(axis)]) axis = 2;
    return axis;
}

inline bool aabbsTouch(const Vec3f& aMin, const Vec3f& aMax,
                       const Vec3f& bMin, const Vec3f& bMax,
                       float tol) noexcept {
    return aMin[0] <= bMax[0] + tol && bMin[0] <= aMax[0] + tol &&
           aMin[1] <= bMax[1] + tol && bMin[1] <= aMax[1] + tol &&
           aMin[2] <= bMax[2] + tol && bMin[2] <= aMax[2] + tol;
}

inline bool isBorderShard(const Vec3f& shardMin,
                          const Vec3f& shardMax,
                          const Vec3f& parentMin,
                          const Vec3f& parentMax,
                          int thinAxis,
                          float margin) noexcept {
    for (int a = 0; a < 3; ++a) {
        if (a == thinAxis) continue;
        if (shardMin[size_t(a)] <= parentMin[size_t(a)] + margin ||
            shardMax[size_t(a)] >= parentMax[size_t(a)] - margin) {
            return true;
        }
    }
    return false;
}

inline std::vector<Vec3f> generateRadialGlassSites(const Vec3f& mn,
                                                   const Vec3f& mx,
                                                   int thinAxis,
                                                   const VoronoiFractureParams& params) {
    const int uAxis = (thinAxis + 1) % 3;
    const int vAxis = (thinAxis + 2) % 3;
    const float midN = 0.5f * (mn[size_t(thinAxis)] + mx[size_t(thinAxis)]);
    const float cu = params.hasImpactFocus
        ? std::clamp(params.impactPoint[size_t(uAxis)], mn[size_t(uAxis)], mx[size_t(uAxis)])
        : 0.5f * (mn[size_t(uAxis)] + mx[size_t(uAxis)]);
    const float cv = params.hasImpactFocus
        ? std::clamp(params.impactPoint[size_t(vAxis)], mn[size_t(vAxis)], mx[size_t(vAxis)])
        : 0.5f * (mn[size_t(vAxis)] + mx[size_t(vAxis)]);

    const float spanU = std::max(1e-4f, mx[size_t(uAxis)] - mn[size_t(uAxis)]);
    const float spanV = std::max(1e-4f, mx[size_t(vAxis)] - mn[size_t(vAxis)]);
    const float maxR = std::hypot(spanU, spanV) * 0.62f;
    const uint32_t rings = std::clamp(params.radialRings, 1u, 12u);
    const uint32_t spokes = std::clamp(params.radialSpokes, 3u, 32u);
    const uint32_t maxCells = std::clamp(params.budgets.maxVoronoiCells, 2u, 256u);
    const float jitter = std::clamp(params.radialJitter, 0.f, 0.45f);

    detail::FractureRng rng(params.seed, kRadialRngStream);
    std::vector<Vec3f> sites;
    sites.reserve(std::min<std::size_t>(maxCells, std::size_t(rings) * spokes + 1u));

    auto pushSite = [&](float u, float v) {
        if (sites.size() >= maxCells) return;
        Vec3f s{};
        s[size_t(thinAxis)] = midN;
        s[size_t(uAxis)] = std::clamp(u, mn[size_t(uAxis)] + spanU * 0.01f, mx[size_t(uAxis)] - spanU * 0.01f);
        s[size_t(vAxis)] = std::clamp(v, mn[size_t(vAxis)] + spanV * 0.01f, mx[size_t(vAxis)] - spanV * 0.01f);
        for (const auto& prev : sites) {
            if (detail::vLenSq(detail::vSub(prev, s)) < kMinSiteDistSq) return;
        }
        sites.push_back(s);
    };

    pushSite(cu, cv);
    const float baseAngleOffset = rng.range(0.f, kTwoPiF);
    for (uint32_t r = 1u; r <= rings && sites.size() < maxCells; ++r) {
        const float frac = float(r) / float(rings);
        const float radius = maxR * (0.14f + 0.86f * frac * frac);
        const float ringPhase = baseAngleOffset + ((r & 1u) ? (kTwoPiF / float(spokes * 2u)) : 0.f);
        for (uint32_t s = 0u; s < spokes && sites.size() < maxCells; ++s) {
            const float angStep = kTwoPiF / float(spokes);
            const float ang = ringPhase + float(s) * angStep + rng.range(-jitter, jitter) * angStep;
            const float rr = radius * (1.f + rng.range(-jitter, jitter));
            pushSite(cu + std::cos(ang) * rr, cv + std::sin(ang) * rr);
        }
    }
    return sites;
}

inline std::vector<Vec3f> generateVolumetricSites(const Vec3f& mn,
                                                  const Vec3f& mx,
                                                  const VoronoiFractureParams& params) {
    const uint32_t targetCount = std::clamp(
        params.cellCount, 2u, std::clamp(params.budgets.maxVoronoiCells, 2u, 256u));
    detail::FractureRng rng(params.seed, kVolumetricRngStream);

    const Vec3f size = detail::vSub(mx, mn);
    const Vec3f pad{size[0] * 0.02f, size[1] * 0.02f, size[2] * 0.02f};
    const Vec3f lo = detail::vAdd(mn, pad);
    const Vec3f hi = detail::vSub(mx, pad);
    const float conc = params.hasImpactFocus ? std::clamp(params.impactConcentration, 0.f, 1.f) : 0.f;
    const float rad = std::max(params.impactRadius, 1e-3f);

    std::vector<Vec3f> sites;
    sites.reserve(targetCount);
    uint32_t attempts = targetCount * 8u + 32u;

    while (sites.size() < targetCount && attempts-- > 0u) {
        Vec3f p{};
        if (params.hasImpactFocus && (rng.nextFloat01() < conc)) {
            const float z = rng.range(-1.f, 1.f);
            const float phi = rng.range(0.f, kTwoPiF);
            const float rxy = std::sqrt(std::max(0.f, 1.f - z * z));
            const float dist = rad * (rng.nextFloat01() * rng.nextFloat01());
            p = {
                std::clamp(params.impactPoint[0] + rxy * std::cos(phi) * dist, lo[0], hi[0]),
                std::clamp(params.impactPoint[1] + z * dist, lo[1], hi[1]),
                std::clamp(params.impactPoint[2] + rxy * std::sin(phi) * dist, lo[2], hi[2])
            };
        } else {
            p = {rng.range(lo[0], hi[0]), rng.range(lo[1], hi[1]), rng.range(lo[2], hi[2])};
        }
        bool tooClose = false;
        for (const auto& prev : sites) {
            if (detail::vLenSq(detail::vSub(prev, p)) < kMinSiteDistSq) {
                tooClose = true;
                break;
            }
        }
        if (!tooClose) sites.push_back(p);
    }
    return sites;
}

inline std::vector<std::vector<uint32_t>> buildAllPairsNeighbors(std::size_t n) {
    std::vector<std::vector<uint32_t>> nb(n);
    for (std::size_t i = 0; i < n; ++i) {
        nb[i].reserve(n > 0u ? n - 1u : 0u);
        for (std::size_t j = 0; j < n; ++j) {
            if (i != j) nb[i].push_back(static_cast<uint32_t>(j));
        }
    }
    return nb;
}

inline bool hasQuantizedCollision2D(const std::vector<spatial::DelaunayPoint>& qpts) {
    std::vector<std::pair<int32_t, int32_t>> sorted;
    sorted.reserve(qpts.size());
    for (const auto& p : qpts) sorted.emplace_back(p[0], p[1]);
    std::sort(sorted.begin(), sorted.end());
    for (std::size_t i = 1u; i < sorted.size(); ++i) {
        if (sorted[i] == sorted[i - 1u]) return true;
    }
    return false;
}

inline std::vector<std::vector<uint32_t>> buildNeighbors2D(const std::vector<Vec3f>& sites,
                                                           int uAxis,
                                                           int vAxis,
                                                           const Vec3f& mn,
                                                           const Vec3f& mx) {
    const std::size_t n = sites.size();
    std::vector<std::vector<uint32_t>> nb(n);
    if (n < 2u) return nb;
    if (n == 2u) {
        nb[0].push_back(1u);
        nb[1].push_back(0u);
        return nb;
    }

    const double cu = 0.5 * (double(mn[size_t(uAxis)]) + double(mx[size_t(uAxis)]));
    const double cv = 0.5 * (double(mn[size_t(vAxis)]) + double(mx[size_t(vAxis)]));
    const double half = std::max(0.5 * (double(mx[size_t(uAxis)]) - double(mn[size_t(uAxis)])),
                                 0.5 * (double(mx[size_t(vAxis)]) - double(mn[size_t(vAxis)])));
    if (half <= 1e-8) return buildAllPairsNeighbors(n);

    constexpr double kLimit = double(spatial::kDelaunayCoordLimit / 2);
    const double scale = kLimit / half;
    std::vector<spatial::DelaunayPoint> qpts(n);
    for (std::size_t i = 0; i < n; ++i) {
        qpts[i] = {
            static_cast<int32_t>(std::llround(std::clamp((double(sites[i][size_t(uAxis)]) - cu) * scale, -kLimit, kLimit))),
            static_cast<int32_t>(std::llround(std::clamp((double(sites[i][size_t(vAxis)]) - cv) * scale, -kLimit, kLimit)))
        };
    }
    if (hasQuantizedCollision2D(qpts)) {
        return buildAllPairsNeighbors(n);
    }

    spatial::Delaunay2 del;
    del.build(qpts);
    nb = del.neighbors();
    const bool anyEdge = std::any_of(nb.begin(), nb.end(), [](const auto& l) { return !l.empty(); });
    if (!anyEdge) {
        return buildAllPairsNeighbors(n);
    }
    return nb;
}

inline void appendTetrahedronAdjacency(const spatial::DelaunayTetrahedralization& tet,
                                       std::vector<std::vector<uint32_t>>& nb) {
    const std::size_t n = nb.size();
    for (const auto& t : tet.tetrahedra()) {
        for (int i = 0; i < 4; ++i) {
            for (int j = i + 1; j < 4; ++j) {
                const uint32_t a = t.v[size_t(i)];
                const uint32_t b = t.v[size_t(j)];
                if (a < n && b < n && a != b) {
                    nb[a].push_back(b);
                    nb[b].push_back(a);
                }
            }
        }
    }
    for (auto& list : nb) {
        std::sort(list.begin(), list.end());
        list.erase(std::unique(list.begin(), list.end()), list.end());
    }
}

inline std::vector<std::vector<uint32_t>> buildNeighbors3D(const std::vector<Vec3f>& sites,
                                                           const Vec3f& /*mn*/,
                                                           const Vec3f& /*mx*/) {
    const std::size_t n = sites.size();
    std::vector<std::vector<uint32_t>> nb(n);
    if (n < 2u) return nb;

    if (n >= 4u) {
        spatial::DelaunayTetrahedralization tet;
        if (tet.build(sites) == spatial::DelaunayTetrahedralization::Status::Ok &&
            !tet.tetrahedra().empty()) {
            appendTetrahedronAdjacency(tet, nb);
            return nb;
        }
    }

    // Conservative exact 3D fallback for degenerate/collinear/coplanar site sets (n <= 256):
    // avoids projected 2D collapse dropping required bisector planes.
    return buildAllPairsNeighbors(n);
}

// Builds bisector planes for one Voronoi cell ordered greedily for slab enclosure
// (opposing/orthogonal slabs first so the intermediate mesh shrinks rapidly while staying closed).
inline std::vector<CutPlane> buildOrderedCellPlanes(const std::vector<Vec3f>& sites,
                                                    std::size_t siteIdx,
                                                    const std::vector<uint32_t>& neighborIds,
                                                    bool isRadial,
                                                    int thinAxis) {
    struct BisectorCand {
        CutPlane plane{};
        float distSq = 0.f;
        uint32_t nbIdx = 0u;
        bool picked = false;
    };
    std::vector<BisectorCand> cands;
    cands.reserve(neighborIds.size());
    for (uint32_t j : neighborIds) {
        Vec3f diff = detail::vSub(sites[siteIdx], sites[j]);
        if (isRadial) diff[size_t(thinAxis)] = 0.f;
        const float d2 = detail::vLenSq(diff);
        if (d2 <= kMinBisectorDistSq) continue;
        CutPlane bisector{};
        bisector.point = detail::vScale(detail::vAdd(sites[siteIdx], sites[j]), 0.5f);
        bisector.normal = detail::vScale(diff, 1.f / std::sqrt(d2));
        cands.push_back({bisector, d2, j, false});
    }
    if (cands.empty()) return {};

    std::sort(cands.begin(), cands.end(), [](const BisectorCand& a, const BisectorCand& b) {
        return a.distSq != b.distSq ? a.distSq < b.distSq : a.nbIdx < b.nbIdx;
    });

    std::vector<CutPlane> cellPlanes;
    cellPlanes.reserve(cands.size());
    cellPlanes.push_back(cands[0].plane);
    cands[0].picked = true;
    while (cellPlanes.size() < cands.size()) {
        std::size_t bestIdx = cands.size();
        float bestScore = std::numeric_limits<float>::infinity();
        for (std::size_t c = 0u; c < cands.size(); ++c) {
            if (cands[c].picked) continue;
            float maxAlign = -1.f;
            for (const auto& chosen : cellPlanes) {
                maxAlign = std::max(maxAlign, detail::vDot(cands[c].plane.normal, chosen.normal));
            }
            const float score = maxAlign + kSlabDistanceWeight * std::sqrt(cands[c].distSq);
            if (score < bestScore) {
                bestScore = score;
                bestIdx = c;
            }
        }
        if (bestIdx == cands.size()) break;
        cands[bestIdx].picked = true;
        cellPlanes.push_back(cands[bestIdx].plane);
    }
    return cellPlanes;
}

// Returns false on invalid clip input/plane (clearing outCellMesh so stale geometry is never published).
inline bool clipCellAgainstPlanes(const SplitMesh& input,
                                  const std::vector<CutPlane>& cellPlanes,
                                  const spatial::FloatBoxHierarchy* rootBvhPtr,
                                  const VoronoiFractureParams& params,
                                  slicer_detail::SlicerScratch& scratch,
                                  SplitMesh& outCellMesh) {
    outCellMesh = SplitMesh{};
    bool firstClip = true;
    for (const auto& bisector : cellPlanes) {
        const bool ok = firstClip
            ? clipMeshToPositiveHalfSpaceOut(
                  input, outCellMesh, bisector, params.capPolicy, params.budgets, rootBvhPtr, &scratch, true)
            : clipMeshToPositiveHalfSpace(
                  outCellMesh, bisector, params.capPolicy, params.budgets, nullptr, &scratch, true);
        firstClip = false;
        if (!ok) {
            outCellMesh = SplitMesh{};
            return false;
        }
        if (outCellMesh.empty()) break;
    }
    return true;
}

inline void appendVoronoiCellShards(const SplitMesh& input,
                                    const std::vector<std::vector<uint32_t>>& neighbors,
                                    const Vec3f& parentMin,
                                    const Vec3f& parentMax,
                                    bool isRadial,
                                    int thinAxis,
                                    const VoronoiFractureParams& params,
                                    const spatial::FloatBoxHierarchy* rootBvhPtr,
                                    VoronoiFractureResult& result,
                                    std::vector<std::vector<std::size_t>>& cellToShardIndices) {
    const float eps = std::max(params.budgets.epsilon, slicer_detail::kMinSliceEps);
    const float islandEps = std::max(eps * 2.f, slicer_detail::kMinIslandEps);
    uint32_t nextShardId = 1u;
    slicer_detail::SlicerScratch scratch;

    for (std::size_t i = 0; i < result.sites.size(); ++i) {
        if (neighbors[i].empty()) continue;
        const auto cellPlanes = buildOrderedCellPlanes(result.sites, i, neighbors[i], isRadial, thinAxis);
        if (cellPlanes.empty()) continue;

        SplitMesh cellMesh;
        if (!clipCellAgainstPlanes(input, cellPlanes, rootBvhPtr, params, scratch, cellMesh) ||
            cellMesh.empty()) {
            continue;
        }

        std::vector<SplitMesh> parts;
        if (params.capPolicy.splitDisconnectedIslands) {
            parts = splitConnectedIslands(cellMesh, params.budgets.maxIslands, islandEps);
        } else {
            parts.push_back(std::move(cellMesh));
        }

        for (auto& part : parts) {
            if (part.empty()) continue;
            ShardOutput shard{};
            shard.shardId = nextShardId++;
            shard.cellIndex = static_cast<int32_t>(i);
            shard.positiveSide = true;
            shard.mesh = std::move(part);
            populateShardProperties(shard, params.density, params.computeConvexHulls, true);

            if (params.capPolicy.minShardVolume > 0.f &&
                std::fabs(shard.props.signedVolume) < params.capPolicy.minShardVolume) {
                continue;
            }
            if (params.keepBorderAnchored) {
                shard.anchored = isBorderShard(
                    shard.props.aabbMin, shard.props.aabbMax,
                    parentMin, parentMax, isRadial ? thinAxis : -1, params.anchorBorderMargin);
            }
            cellToShardIndices[i].push_back(result.shards.size());
            result.shards.push_back(std::move(shard));
        }
    }
}

inline std::vector<std::vector<uint32_t>> generateRadialGlassShards(
    const SplitMesh& input,
    const Vec3f& parentMin,
    const Vec3f& parentMax,
    int thinAxis,
    const VoronoiFractureParams& params,
    const spatial::FloatBoxHierarchy* rootBvhPtr,
    VoronoiFractureResult& result,
    std::vector<std::vector<std::size_t>>& cellToShardIndices) {
    result.sites = generateRadialGlassSites(parentMin, parentMax, thinAxis, params);
    if (result.sites.size() < 2u) return {};
    auto neighbors = buildNeighbors2D(
        result.sites, (thinAxis + 1) % 3, (thinAxis + 2) % 3, parentMin, parentMax);
    cellToShardIndices.assign(result.sites.size(), {});
    appendVoronoiCellShards(
        input, neighbors, parentMin, parentMax, true, thinAxis, params, rootBvhPtr,
        result, cellToShardIndices);
    return neighbors;
}

inline std::vector<std::vector<uint32_t>> generateVoronoi3DShards(
    const SplitMesh& input,
    const Vec3f& parentMin,
    const Vec3f& parentMax,
    const VoronoiFractureParams& params,
    const spatial::FloatBoxHierarchy* rootBvhPtr,
    VoronoiFractureResult& result,
    std::vector<std::vector<std::size_t>>& cellToShardIndices) {
    result.sites = generateVolumetricSites(parentMin, parentMax, params);
    if (result.sites.size() < 2u) return {};
    auto neighbors = buildNeighbors3D(result.sites, parentMin, parentMax);
    cellToShardIndices.assign(result.sites.size(), {});
    appendVoronoiCellShards(
        input, neighbors, parentMin, parentMax, false, -1, params, rootBvhPtr,
        result, cellToShardIndices);
    return neighbors;
}

inline void linkTouchingCellShards(const std::vector<std::size_t>& shardsA,
                                   const std::vector<std::size_t>& shardsB,
                                   float contactTol,
                                   VoronoiFractureResult& result) {
    for (std::size_t sa : shardsA) {
        for (std::size_t sb : shardsB) {
            const auto& a = result.shards[sa];
            const auto& b = result.shards[sb];
            if (!aabbsTouch(a.props.aabbMin, a.props.aabbMax,
                            b.props.aabbMin, b.props.aabbMax, contactTol)) {
                continue;
            }
            result.adjacencyPairs.emplace_back(
                std::min(a.shardId, b.shardId), std::max(a.shardId, b.shardId));
            result.shards[sa].neighborShardIds.push_back(b.shardId);
            result.shards[sb].neighborShardIds.push_back(a.shardId);
        }
    }
}

// Populates broad-phase shard adjacency candidates (AABB proximity across Delaunay neighbor cells).
// Callers requiring strict physical face contact should verify coplanar overlap on the shared bisector.
inline void finalizeShardOutputs(const std::vector<std::vector<uint32_t>>& neighbors,
                                 const std::vector<std::vector<std::size_t>>& cellToShardIndices,
                                 float eps,
                                 VoronoiFractureResult& result) {
    const float contactTol = std::max(eps * 8.f, kMinContactTol);
    for (std::size_t i = 0; i < neighbors.size(); ++i) {
        for (uint32_t j : neighbors[i]) {
            if (j <= i) continue;
            linkTouchingCellShards(cellToShardIndices[i], cellToShardIndices[j], contactTol, result);
        }
    }
    std::sort(result.adjacencyPairs.begin(), result.adjacencyPairs.end());
    result.adjacencyPairs.erase(
        std::unique(result.adjacencyPairs.begin(), result.adjacencyPairs.end()),
        result.adjacencyPairs.end());
    for (auto& shard : result.shards) {
        std::sort(shard.neighborShardIds.begin(), shard.neighborShardIds.end());
        shard.neighborShardIds.erase(
            std::unique(shard.neighborShardIds.begin(), shard.neighborShardIds.end()),
            shard.neighborShardIds.end());
    }
    result.succeeded = !result.shards.empty();
}

} // namespace voronoi_detail

// Fractures `input` into Voronoi shards using either 2D radial glass shatter or 3D volumetric
// Voronoi cells. Uses SPATIUM Delaunay2 / DelaunayTetrahedralization for exact dual adjacency,
// MeshPlaneSlicer for watertight clipping + interior caps, and ShardProperties for physics data.
inline VoronoiFractureResult fractureMeshVoronoi(const SplitMesh& input,
                                                 const VoronoiFractureParams& params = {}) {
    VoronoiFractureResult result{};
    if (input.empty() || !input.valid() ||
        !std::isfinite(params.budgets.epsilon) || params.budgets.epsilon < 0.f) {
        return result;
    }

    Vec3f parentMin{}, parentMax{};
    voronoi_detail::computeMeshAabb(input, parentMin, parentMax);
    const int thinAxis = voronoi_detail::resolveThinAxis(
        detail::vSub(parentMax, parentMin), params.paneThinAxis);

    spatial::FloatBoxHierarchy rootBvh;
    const spatial::FloatBoxHierarchy* rootBvhPtr = nullptr;
    if (input.triangleCount() >= voronoi_detail::kBvhMinTriangles) {
        slicer_detail::buildTriangleHierarchy(input, rootBvh);
        rootBvhPtr = &rootBvh;
    }

    std::vector<std::vector<std::size_t>> cellToShardIndices;
    const auto neighbors = (params.style == FractureStyle::RadialGlass)
        ? voronoi_detail::generateRadialGlassShards(
              input, parentMin, parentMax, thinAxis, params, rootBvhPtr, result, cellToShardIndices)
        : voronoi_detail::generateVoronoi3DShards(
              input, parentMin, parentMax, params, rootBvhPtr, result, cellToShardIndices);
    if (neighbors.empty()) {
        return result;
    }

    const float eps = std::max(params.budgets.epsilon, slicer_detail::kMinSliceEps);
    voronoi_detail::finalizeShardOutputs(neighbors, cellToShardIndices, eps, result);
    return result;
}

} // namespace aiverse::geometry::fracture
