#pragma once
// AIVERSE mesh-fracture: topological welded-position connectivity analysis
// and connected-island decomposition (union-find over canonical position keys).
// Zero dependency on engine/render.
// GPU-TWIN: exempt — variable-size CPU topology union-find and island partitioning feeding CPU shard consumers.

#include "MeshFractureTypes.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <utility>
#include <vector>

namespace aiverse::geometry::fracture {

struct MeshTopologyStats {
    uint32_t triangleCount = 0;
    uint32_t uniquePositions = 0;
    uint32_t openBoundaryEdges = 0;
    uint32_t nonManifoldEdges = 0;
    uint32_t degenerateTriangles = 0;
    uint32_t islandCount = 0;

    bool isWatertightManifold() const noexcept {
        return triangleCount >= 4u &&
               openBoundaryEdges == 0u &&
               nonManifoldEdges == 0u &&
               degenerateTriangles == 0u;
    }
};

namespace detail {

using PosKey = std::array<int64_t, 3>;

inline PosKey makePosKey(const Vec3f& p, double invQuantum = 100000.0) noexcept {
    return {
        static_cast<int64_t>(std::llround(double(p[0]) * invQuantum)),
        static_cast<int64_t>(std::llround(double(p[1]) * invQuantum)),
        static_cast<int64_t>(std::llround(double(p[2]) * invQuantum))
    };
}

struct UnionFind {
    std::vector<uint32_t> parent;

    explicit UnionFind(std::size_t n) : parent(n) {
        for (std::size_t i = 0; i < n; ++i) {
            parent[i] = static_cast<uint32_t>(i);
        }
    }

    uint32_t find(uint32_t x) noexcept {
        while (parent[x] != x) {
            parent[x] = parent[parent[x]];
            x = parent[x];
        }
        return x;
    }

    void unite(uint32_t a, uint32_t b) noexcept {
        const uint32_t ra = find(a);
        const uint32_t rb = find(b);
        if (ra == rb) return;
        if (ra < rb) {
            parent[rb] = ra;
        } else {
            parent[ra] = rb;
        }
    }
};

inline std::vector<uint32_t> weldVertexPositions(const SplitMesh& mesh,
                                                 double invQuantum,
                                                 uint32_t& outUniqueCount) {
    const std::size_t n = mesh.vertices.size();
    std::vector<std::pair<PosKey, uint32_t>> entries;
    entries.reserve(n);
    for (std::size_t i = 0; i < n; ++i) {
        entries.emplace_back(makePosKey(mesh.vertices[i].pos, invQuantum), static_cast<uint32_t>(i));
    }
    std::sort(entries.begin(), entries.end());
    std::vector<uint32_t> posIds(n, 0u);
    uint32_t nextId = 0u;
    for (std::size_t i = 0; i < n; ++i) {
        if (i > 0u && entries[i].first != entries[i - 1u].first) {
            ++nextId;
        }
        posIds[entries[i].second] = nextId;
    }
    outUniqueCount = (n == 0u) ? 0u : (nextId + 1u);
    return posIds;
}

inline constexpr float kMinWeldTolerance = 1e-9f;
inline constexpr double kDefaultWeldInvQuant = 100000.0;
inline constexpr float kMinTriangleArea2 = 1e-12f;

inline void tallyBoundaryAndManifoldEdges(
    const std::map<std::pair<uint32_t, uint32_t>, uint32_t>& directedEdges,
    MeshTopologyStats& stats) {
    std::map<std::pair<uint32_t, uint32_t>, std::pair<uint32_t, uint32_t>> edgePairCounts;
    for (const auto& [edge, count] : directedEdges) {
        if (edge.first < edge.second) {
            edgePairCounts[{edge.first, edge.second}].first += count;
        } else {
            edgePairCounts[{edge.second, edge.first}].second += count;
        }
    }
    for (const auto& [pair, counts] : edgePairCounts) {
        (void)pair;
        const uint32_t fwd = counts.first;
        const uint32_t rev = counts.second;
        if (fwd != rev) {
            ++stats.openBoundaryEdges;
        }
        if (fwd > 1u || rev > 1u || (fwd + rev) > 2u) {
            ++stats.nonManifoldEdges;
        }
    }
}

inline SplitMesh extractIslandSubmesh(const SplitMesh& mesh,
                                      const std::vector<std::size_t>& tris,
                                      bool hasMats,
                                      bool hasCaps,
                                      std::vector<uint32_t>& remap,
                                      std::vector<uint32_t>& touched) {
    SplitMesh part;
    part.indices.reserve(tris.size() * 3u);
    if (hasMats) part.triMaterialSlots.reserve(tris.size());
    if (hasCaps) part.triIsCap.reserve(tris.size());
    touched.clear();

    for (std::size_t t : tris) {
        for (std::size_t k = 0; k < 3u; ++k) {
            const uint32_t oldIdx = mesh.indices[3u * t + k];
            uint32_t newIdx = remap[oldIdx];
            if (newIdx == UINT32_MAX) {
                newIdx = static_cast<uint32_t>(part.vertices.size());
                remap[oldIdx] = newIdx;
                touched.push_back(oldIdx);
                part.vertices.push_back(mesh.vertices[oldIdx]);
            }
            part.indices.push_back(newIdx);
        }
        if (hasMats) part.triMaterialSlots.push_back(mesh.triMaterialSlots[t]);
        if (hasCaps) part.triIsCap.push_back(mesh.triIsCap[t]);
    }
    for (uint32_t oldIdx : touched) {
        remap[oldIdx] = UINT32_MAX;
    }
    return part;
}

inline std::vector<std::pair<uint32_t, std::vector<std::size_t>>> groupAndCapIslands(
    const SplitMesh& mesh,
    const std::vector<uint32_t>& posIds,
    UnionFind& uf,
    uint32_t maxIslands) {
    const std::size_t triCount = mesh.triangleCount();
    std::map<uint32_t, std::vector<std::size_t>> rootToTris;
    for (std::size_t t = 0; t < triCount; ++t) {
        rootToTris[uf.find(posIds[mesh.indices[3u * t]])].push_back(t);
    }

    std::vector<std::pair<uint32_t, std::vector<std::size_t>>> groups;
    groups.reserve(rootToTris.size());
    for (auto& kv : rootToTris) {
        groups.emplace_back(kv.first, std::move(kv.second));
    }
    std::sort(groups.begin(), groups.end(), [](const auto& a, const auto& b) {
        if (a.second.size() != b.second.size()) return a.second.size() > b.second.size();
        return a.first < b.first;
    });

    const std::size_t capCount = std::max<std::size_t>(1u, maxIslands);
    if (groups.size() > capCount) {
        auto& tail = groups[capCount - 1u].second;
        for (std::size_t i = capCount; i < groups.size(); ++i) {
            tail.insert(tail.end(), groups[i].second.begin(), groups[i].second.end());
        }
        groups.resize(capCount);
    }
    return groups;
}

} // namespace detail

// Analyzes mesh manifoldness, watertightness, degeneracy, and island count using
// welded 3D positions (so hard-normal/UV seam vertices on closed boxes weld cleanly).
inline MeshTopologyStats analyzeMeshTopology(const SplitMesh& mesh, float weldTolerance = 1e-5f) {
    MeshTopologyStats stats{};
    if (mesh.empty() || !mesh.valid()) {
        return stats;
    }
    const double invQ = (weldTolerance > detail::kMinWeldTolerance)
        ? (1.0 / double(weldTolerance))
        : detail::kDefaultWeldInvQuant;
    const std::size_t triCount = mesh.triangleCount();
    stats.triangleCount = static_cast<uint32_t>(triCount);

    const auto posIds = detail::weldVertexPositions(mesh, invQ, stats.uniquePositions);
    detail::UnionFind uf(stats.uniquePositions);

    std::map<std::pair<uint32_t, uint32_t>, uint32_t> directedEdges;
    for (std::size_t t = 0; t < triCount; ++t) {
        const uint32_t i0 = mesh.indices[3u * t + 0u];
        const uint32_t i1 = mesh.indices[3u * t + 1u];
        const uint32_t i2 = mesh.indices[3u * t + 2u];
        const uint32_t p0 = posIds[i0];
        const uint32_t p1 = posIds[i1];
        const uint32_t p2 = posIds[i2];

        const Vec3f e1 = detail::vSub(mesh.vertices[i1].pos, mesh.vertices[i0].pos);
        const Vec3f e2 = detail::vSub(mesh.vertices[i2].pos, mesh.vertices[i0].pos);
        const float area2 = detail::vLen(detail::vCross(e1, e2));
        if (p0 == p1 || p1 == p2 || p2 == p0 || !std::isfinite(area2) || area2 <= detail::kMinTriangleArea2) {
            ++stats.degenerateTriangles;
            continue;
        }
        uf.unite(p0, p1);
        uf.unite(p1, p2);
        ++directedEdges[{p0, p1}];
        ++directedEdges[{p1, p2}];
        ++directedEdges[{p2, p0}];
    }

    detail::tallyBoundaryAndManifoldEdges(directedEdges, stats);

    std::vector<uint32_t> roots;
    roots.reserve(triCount);
    for (std::size_t t = 0; t < triCount; ++t) {
        roots.push_back(uf.find(posIds[mesh.indices[3u * t]]));
    }
    std::sort(roots.begin(), roots.end());
    roots.erase(std::unique(roots.begin(), roots.end()), roots.end());
    stats.islandCount = static_cast<uint32_t>(roots.size());
    return stats;
}

// Splits a mesh into deterministically ordered connected components (islands).
// Preserves all vertex attributes, material slots, and cap flags identically.
inline std::vector<SplitMesh> splitConnectedIslands(const SplitMesh& mesh,
                                                    uint32_t maxIslands = 64u,
                                                    float weldTolerance = 1e-5f) {
    std::vector<SplitMesh> islands;
    if (mesh.empty() || !mesh.valid()) {
        return islands;
    }

    const double invQ = (weldTolerance > detail::kMinWeldTolerance)
        ? (1.0 / double(weldTolerance))
        : detail::kDefaultWeldInvQuant;
    const std::size_t triCount = mesh.triangleCount();
    uint32_t uniquePos = 0u;
    const auto posIds = detail::weldVertexPositions(mesh, invQ, uniquePos);
    detail::UnionFind uf(uniquePos);

    for (std::size_t t = 0; t < triCount; ++t) {
        const uint32_t p0 = posIds[mesh.indices[3u * t + 0u]];
        const uint32_t p1 = posIds[mesh.indices[3u * t + 1u]];
        const uint32_t p2 = posIds[mesh.indices[3u * t + 2u]];
        uf.unite(p0, p1);
        uf.unite(p1, p2);
    }

    // Fast path: single connected island (zero map allocations or vertex remapping).
    const uint32_t firstRoot = uf.find(posIds[mesh.indices[0]]);
    bool singleIsland = true;
    for (std::size_t t = 1u; t < triCount; ++t) {
        if (uf.find(posIds[mesh.indices[3u * t]]) != firstRoot) {
            singleIsland = false;
            break;
        }
    }
    if (singleIsland) {
        islands.push_back(mesh);
        return islands;
    }

    const auto groups = detail::groupAndCapIslands(mesh, posIds, uf, maxIslands);
    if (groups.size() <= 1u) {
        islands.push_back(mesh);
        return islands;
    }

    const bool hasMats = !mesh.triMaterialSlots.empty();
    const bool hasCaps = !mesh.triIsCap.empty();
    std::vector<uint32_t> remap(mesh.vertices.size(), UINT32_MAX);
    std::vector<uint32_t> touched;

    islands.reserve(groups.size());
    for (const auto& [root, tris] : groups) {
        (void)root;
        SplitMesh part = detail::extractIslandSubmesh(mesh, tris, hasMats, hasCaps, remap, touched);
        if (!part.empty()) {
            islands.push_back(std::move(part));
        }
    }
    return islands;
}

} // namespace aiverse::geometry::fracture
