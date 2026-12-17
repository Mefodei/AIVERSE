#pragma once
// AIVERSE mesh-fracture: analytical mass/volume/centroid/inertia integration,
// tight OBB fitting, exact integer 3D convex hulls, and optional V-HACD decomposition.
// Reuses SPATIUM OrientedBox.h, ConvexHull3.h, and ConvexDecomposition.h.
// Zero dependency on engine/render.
// GPU-TWIN: exempt — per-shard CPU rigid-body property and collider cooking built over SPATIUM exact integer hulls.

#include "MeshFractureTypes.h"
#include "engine/spatial/ConvexDecomposition.h"
#include "engine/spatial/ConvexHull3.h"
#include "engine/spatial/OrientedBox.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <vector>

namespace aiverse::geometry::fracture {

namespace shard_detail {

inline constexpr double kDefaultShardDensity = 1000.0;
inline constexpr double kMinSolidVolume = 1e-12;
inline constexpr double kFallbackMinExtent = 1e-4;
inline constexpr double kMinHullHalfExtent = 1e-8;
inline constexpr float kMinVoxelExtent = 1e-6f;

struct MassIntegrals {
    double vol6Sum = 0.0;
    double area2Sum = 0.0;
    std::array<double, 3> cmAcc{0.0, 0.0, 0.0};
    double cov[3][3]{{0.0, 0.0, 0.0}, {0.0, 0.0, 0.0}, {0.0, 0.0, 0.0}};
};

inline void computeMeshBounds(const SplitMesh& mesh, Vec3f& mn, Vec3f& mx) noexcept {
    mn = mesh.vertices[0].pos;
    mx = mn;
    for (const auto& v : mesh.vertices) {
        for (int a = 0; a < 3; ++a) {
            mn[size_t(a)] = std::min(mn[size_t(a)], v.pos[size_t(a)]);
            mx[size_t(a)] = std::max(mx[size_t(a)], v.pos[size_t(a)]);
        }
    }
}

inline MassIntegrals integrateMeshTetrahedra(const SplitMesh& mesh, const Vec3f& ref) noexcept {
    MassIntegrals acc{};
    const std::size_t triCount = mesh.triangleCount();
    for (std::size_t t = 0; t < triCount; ++t) {
        const Vec3f& p0 = mesh.vertices[mesh.indices[3u * t + 0u]].pos;
        const Vec3f& p1 = mesh.vertices[mesh.indices[3u * t + 1u]].pos;
        const Vec3f& p2 = mesh.vertices[mesh.indices[3u * t + 2u]].pos;

        const double a[3] = {double(p0[0]) - ref[0], double(p0[1]) - ref[1], double(p0[2]) - ref[2]};
        const double b[3] = {double(p1[0]) - ref[0], double(p1[1]) - ref[1], double(p1[2]) - ref[2]};
        const double c[3] = {double(p2[0]) - ref[0], double(p2[1]) - ref[1], double(p2[2]) - ref[2]};

        const double e1[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
        const double e2[3] = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
        const double cr[3] = {
            e1[1] * e2[2] - e1[2] * e2[1],
            e1[2] * e2[0] - e1[0] * e2[2],
            e1[0] * e2[1] - e1[1] * e2[0]
        };
        acc.area2Sum += std::sqrt(cr[0] * cr[0] + cr[1] * cr[1] + cr[2] * cr[2]);

        const double bx[3] = {
            b[1] * c[2] - b[2] * c[1],
            b[2] * c[0] - b[0] * c[2],
            b[0] * c[1] - b[1] * c[0]
        };
        const double v6 = a[0] * bx[0] + a[1] * bx[1] + a[2] * bx[2];
        acc.vol6Sum += v6;
        for (int i = 0; i < 3; ++i) {
            acc.cmAcc[size_t(i)] += v6 * (a[i] + b[i] + c[i]);
            for (int j = i; j < 3; ++j) {
                acc.cov[i][j] += (v6 / 120.0) * (
                    2.0 * (a[i] * a[j] + b[i] * b[j] + c[i] * c[j]) +
                    a[i] * b[j] + b[i] * a[j] +
                    b[i] * c[j] + c[i] * b[j] +
                    c[i] * a[j] + a[i] * c[j]);
            }
        }
    }
    acc.cov[1][0] = acc.cov[0][1];
    acc.cov[2][0] = acc.cov[0][2];
    acc.cov[2][1] = acc.cov[1][2];
    return acc;
}

inline void assignSolidInertia(const MassIntegrals& acc,
                               double signedVol,
                               const Vec3f& ref,
                               double rho,
                               ShardMassProps& out) noexcept {
    const double inv4Vol6 = 1.0 / (4.0 * acc.vol6Sum);
    const double d[3] = {acc.cmAcc[0] * inv4Vol6, acc.cmAcc[1] * inv4Vol6, acc.cmAcc[2] * inv4Vol6};
    out.centroid = {
        static_cast<float>(double(ref[0]) + d[0]),
        static_cast<float>(double(ref[1]) + d[1]),
        static_cast<float>(double(ref[2]) + d[2])
    };
    out.mass = static_cast<float>(std::fabs(signedVol) * rho);
    const double sign = (signedVol >= 0.0) ? 1.0 : -1.0;

    double ccm[3][3]{};
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) {
            ccm[i][j] = sign * (acc.cov[i][j] - signedVol * d[i] * d[j]);
        }
    }
    out.inertia = {
        static_cast<float>(std::max(0.0, rho * (ccm[1][1] + ccm[2][2]))),
        static_cast<float>(std::max(0.0, rho * (ccm[0][0] + ccm[2][2]))),
        static_cast<float>(std::max(0.0, rho * (ccm[0][0] + ccm[1][1]))),
        static_cast<float>(-rho * ccm[0][1]),
        static_cast<float>(-rho * ccm[0][2]),
        static_cast<float>(-rho * ccm[1][2])
    };
}

inline void assignFallbackBoxInertia(const Vec3f& mn,
                                     const Vec3f& mx,
                                     const Vec3f& ref,
                                     double rho,
                                     ShardMassProps& out) noexcept {
    out.centroid = ref;
    const double sx = std::max(kFallbackMinExtent, double(mx[0] - mn[0]));
    const double sy = std::max(kFallbackMinExtent, double(mx[1] - mn[1]));
    const double sz = std::max(kFallbackMinExtent, double(mx[2] - mn[2]));
    const double m = sx * sy * sz * rho;
    out.mass = static_cast<float>(m);
    out.inertia = {
        static_cast<float>((m / 12.0) * (sy * sy + sz * sz)),
        static_cast<float>((m / 12.0) * (sx * sx + sz * sz)),
        static_cast<float>((m / 12.0) * (sx * sx + sy * sy)),
        0.f, 0.f, 0.f
    };
}

inline void fitShardOrientedBox(const SplitMesh& mesh,
                                const Vec3f& mn,
                                const Vec3f& mx,
                                const Vec3f& ref,
                                bool fitObb,
                                std::span<const Vec3f> obbPointsOverride,
                                ShardObb& outObb) {
    outObb.center = ref;
    outObb.axes = {{{1.f, 0.f, 0.f}, {0.f, 1.f, 0.f}, {0.f, 0.f, 1.f}}};
    outObb.halfExtents = {
        0.5f * (mx[0] - mn[0]),
        0.5f * (mx[1] - mn[1]),
        0.5f * (mx[2] - mn[2])
    };
    if (!fitObb || (obbPointsOverride.size() < 3u && mesh.vertices.size() < 3u)) {
        return;
    }

    spatial::OrientedBox<float> fitted{};
    bool ok = false;
    if (obbPointsOverride.size() >= 3u) {
        ok = spatial::fitOrientedBox<float>(obbPointsOverride, fitted);
    } else {
        std::vector<std::array<float, 3>> pts;
        pts.reserve(mesh.vertices.size());
        for (const auto& v : mesh.vertices) {
            pts.push_back(v.pos);
        }
        ok = spatial::fitOrientedBox<float>(pts, fitted);
    }
    if (ok) {
        outObb.center = fitted.center;
        outObb.axes = fitted.axes;
        outObb.halfExtents = fitted.halfExtents;
    }
}

inline std::vector<spatial::HullPoint> quantizeHullPoints(const SplitMesh& mesh,
                                                          double cx,
                                                          double cy,
                                                          double cz,
                                                          double scale,
                                                          double quantMax) {
    std::vector<spatial::HullPoint> qpts;
    qpts.reserve(mesh.vertices.size());
    const auto q = [&](double val, double center) -> int32_t {
        const double scaled = std::clamp((val - center) * scale, -quantMax, quantMax);
        return static_cast<int32_t>(std::llround(scaled));
    };
    for (const auto& v : mesh.vertices) {
        qpts.push_back({q(v.pos[0], cx), q(v.pos[1], cy), q(v.pos[2], cz)});
    }
    std::sort(qpts.begin(), qpts.end());
    qpts.erase(std::unique(qpts.begin(), qpts.end()), qpts.end());
    return qpts;
}

} // namespace shard_detail

// Computes signed volume, surface area, centroid, analytical inertia tensor, AABB,
// and tight oriented bounding box (via SPATIUM fitOrientedBox) for a shard mesh.
// Optional `obbPointsOverride` lets callers pass exact convex-hull vertices (same OBB, 10-30x faster).
inline ShardMassProps computeShardMassProps(const SplitMesh& mesh,
                                            float density = 1000.f,
                                            bool fitObb = true,
                                            std::span<const Vec3f> obbPointsOverride = {}) {
    ShardMassProps out{};
    if (mesh.empty() || !mesh.valid()) {
        return out;
    }

    Vec3f mn{}, mx{};
    shard_detail::computeMeshBounds(mesh, mn, mx);
    out.aabbMin = mn;
    out.aabbMax = mx;
    const Vec3f ref{0.5f * (mn[0] + mx[0]), 0.5f * (mn[1] + mx[1]), 0.5f * (mn[2] + mx[2])};

    const auto integrals = shard_detail::integrateMeshTetrahedra(mesh, ref);
    out.surfaceArea = static_cast<float>(0.5 * integrals.area2Sum);
    const double signedVol = integrals.vol6Sum / 6.0;
    out.signedVolume = static_cast<float>(signedVol);
    const double rho = (std::isfinite(density) && density > 0.f)
        ? double(density)
        : shard_detail::kDefaultShardDensity;

    if (std::fabs(signedVol) > shard_detail::kMinSolidVolume) {
        shard_detail::assignSolidInertia(integrals, signedVol, ref, rho, out);
    } else {
        shard_detail::assignFallbackBoxInertia(mn, mx, ref, rho, out);
    }

    shard_detail::fitShardOrientedBox(mesh, mn, mx, ref, fitObb, obbPointsOverride, out.obb);
    return out;
}

// Builds an exact deterministic 3D convex hull using SPATIUM quickhull3 (engine/spatial/ConvexHull3.h).
inline ShardConvexHull computeShardConvexHull(const SplitMesh& mesh) {
    ShardConvexHull out{};
    if (mesh.vertices.size() < 4u || !mesh.valid()) {
        return out;
    }

    Vec3f mn{}, mx{};
    shard_detail::computeMeshBounds(mesh, mn, mx);
    const double cx = 0.5 * (double(mn[0]) + double(mx[0]));
    const double cy = 0.5 * (double(mn[1]) + double(mx[1]));
    const double cz = 0.5 * (double(mn[2]) + double(mx[2]));
    const double maxHalf = std::max({
        0.5 * (double(mx[0]) - double(mn[0])),
        0.5 * (double(mx[1]) - double(mn[1])),
        0.5 * (double(mx[2]) - double(mn[2]))
    });
    if (maxHalf <= shard_detail::kMinHullHalfExtent) {
        return out;
    }

    constexpr double kQuantMax = double(spatial::kHullCoordLimit / 2);
    const double scale = kQuantMax / maxHalf;
    const double invScale = maxHalf / kQuantMax;
    const auto qpts = shard_detail::quantizeHullPoints(mesh, cx, cy, cz, scale, kQuantMax);
    if (qpts.size() < 4u) {
        return out;
    }

    const spatial::ConvexHull3 hull = spatial::quickhull3(qpts);
    if (hull.flat || hull.vertices.size() < 4u || hull.faces.size() < 4u) {
        return out;
    }

    std::vector<uint32_t> remap(qpts.size(), UINT32_MAX);
    out.vertices.reserve(hull.vertices.size());
    for (uint32_t vi : hull.vertices) {
        remap[vi] = static_cast<uint32_t>(out.vertices.size());
        out.vertices.push_back({
            static_cast<float>(cx + double(qpts[vi][0]) * invScale),
            static_cast<float>(cy + double(qpts[vi][1]) * invScale),
            static_cast<float>(cz + double(qpts[vi][2]) * invScale)
        });
    }
    out.faces.reserve(hull.faces.size());
    for (const auto& f : hull.faces) {
        out.faces.push_back({remap[f[0]], remap[f[1]], remap[f[2]]});
    }
    return out;
}

// Optional concave convex decomposition via SPATIUM voxelizeSolid + decomposeVoxels.
inline std::vector<ShardConvexHull> computeShardConvexDecomposition(
    const SplitMesh& mesh,
    uint32_t voxelResolution = 16u,
    uint32_t maxHulls = 8u) {
    std::vector<ShardConvexHull> result;
    if (mesh.empty() || !mesh.valid()) {
        return result;
    }
    const uint32_t res = std::clamp(voxelResolution, 4u, 64u);
    Vec3f mn{}, mx{};
    shard_detail::computeMeshBounds(mesh, mn, mx);
    const float maxExtent = std::max({mx[0] - mn[0], mx[1] - mn[1], mx[2] - mn[2]});
    if (maxExtent <= shard_detail::kMinVoxelExtent) {
        return result;
    }

    const float voxelSize = maxExtent / float(res);
    spatial::VoxelGrid grid{};
    grid.voxel = voxelSize;
    grid.origin = {mn[0] - voxelSize * 0.5f, mn[1] - voxelSize * 0.5f, mn[2] - voxelSize * 0.5f};
    grid.nx = std::max(2u, static_cast<uint32_t>(std::ceil((mx[0] - mn[0]) / voxelSize)) + 1u);
    grid.ny = std::max(2u, static_cast<uint32_t>(std::ceil((mx[1] - mn[1]) / voxelSize)) + 1u);
    grid.nz = std::max(2u, static_cast<uint32_t>(std::ceil((mx[2] - mn[2]) / voxelSize)) + 1u);

    std::vector<std::array<float, 3>> positions;
    positions.reserve(mesh.vertices.size());
    for (const auto& v : mesh.vertices) positions.push_back(v.pos);

    const spatial::SnappedMesh snapped = spatial::snapMeshToVoxels(positions, mesh.indices, grid);
    spatial::voxelizeSolid(snapped, grid);

    spatial::ConvexDecompositionParams params{};
    params.maxHulls = std::max(1u, maxHulls);
    const auto parts = spatial::decomposeVoxels(grid, params);
    result.reserve(parts.size());
    for (const auto& p : parts) {
        ShardConvexHull hull{p.vertices, p.faces};
        if (hull.valid()) {
            result.push_back(std::move(hull));
        }
    }
    return result;
}

inline void populateShardProperties(ShardOutput& shard,
                                    float density = 1000.f,
                                    bool computeHull = true,
                                    bool fitObb = true) {
    if (computeHull) {
        shard.convexHull = computeShardConvexHull(shard.mesh);
    }
    const std::span<const Vec3f> hullPts = shard.convexHull.valid()
        ? std::span<const Vec3f>(shard.convexHull.vertices)
        : std::span<const Vec3f>{};
    shard.props = computeShardMassProps(shard.mesh, density, fitObb, hullPts);
}

} // namespace aiverse::geometry::fracture
