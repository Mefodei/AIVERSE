#pragma once
// AIVERSE mesh-fracture: engine-agnostic POD data contracts for plane slicing,
// closed-loop cap triangulation, island splitting, and 2D/3D Voronoi fracture.
// Zero dependency on engine/render or any graphics backend.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <utility>
#include <vector>

namespace aiverse::geometry::fracture {

using Vec2f = std::array<float, 2>;
using Vec3f = std::array<float, 3>;
using Vec4f = std::array<float, 4>;

inline constexpr uint8_t kSplitVertexExterior = 0u;
inline constexpr uint8_t kSplitVertexCap = 1u << 0;
inline constexpr uint8_t kSplitVertexSeam = 1u << 1;

enum class FractureStyle : uint8_t {
    None = 0,
    PlaneCut = 1,
    Voronoi3D = 2,
    RadialGlass = 3
};

enum class CapUvMode : uint8_t {
    PlanarLocal = 0,
    PlanarWorld = 1,
    NormalizedBounds = 2
};

enum class SkinWeightTransfer : uint8_t {
    PreserveInterpolated = 0,
    NearestDominantJoint = 1,
    RigidUnweighted = 2
};

// Engine-agnostic vertex matching standard PBR + skinning attributes without pulling engine/render.
struct SplitVertex {
    Vec3f pos{0.f, 0.f, 0.f};
    Vec3f normal{0.f, 1.f, 0.f};
    Vec2f uv{0.f, 0.f};
    Vec4f tangent{1.f, 0.f, 0.f, 1.f};
    uint32_t color = 0xffffffffu; // RGBA8 linear
    std::array<uint8_t, 4> joints{0, 0, 0, 0};
    std::array<uint8_t, 4> weights{0, 0, 0, 0};
    uint8_t flags = kSplitVertexExterior;

    bool hasSkinning() const noexcept {
        return (uint32_t(weights[0]) + uint32_t(weights[1]) +
                uint32_t(weights[2]) + uint32_t(weights[3])) > 0u;
    }
};

struct SplitMesh {
    std::vector<SplitVertex> vertices;
    std::vector<uint32_t> indices;          // triangle list (CCW outward)
    std::vector<uint32_t> triMaterialSlots; // optional; empty means all slot 0
    std::vector<uint8_t> triIsCap;          // optional; 1 = interior cut cap face

    bool empty() const noexcept {
        return vertices.empty() || indices.size() < 3u;
    }

    std::size_t triangleCount() const noexcept {
        return indices.size() / 3u;
    }

    uint32_t triangleMaterial(std::size_t triIdx) const noexcept {
        return triIdx < triMaterialSlots.size() ? triMaterialSlots[triIdx] : 0u;
    }

    bool triangleIsCap(std::size_t triIdx) const noexcept {
        return triIdx < triIsCap.size() && triIsCap[triIdx] != 0u;
    }

    bool valid() const noexcept {
        if ((indices.size() % 3u) != 0u) {
            return false;
        }
        const std::size_t triCount = indices.size() / 3u;
        if (!triMaterialSlots.empty() && triMaterialSlots.size() != triCount) {
            return false;
        }
        if (!triIsCap.empty() && triIsCap.size() != triCount) {
            return false;
        }
        for (const auto& v : vertices) {
            for (float c : v.pos) {
                if (!std::isfinite(c)) return false;
            }
            for (float c : v.normal) {
                if (!std::isfinite(c)) return false;
            }
            for (float c : v.uv) {
                if (!std::isfinite(c)) return false;
            }
            for (float c : v.tangent) {
                if (!std::isfinite(c)) return false;
            }
        }
        for (uint32_t idx : indices) {
            if (idx >= vertices.size()) {
                return false;
            }
        }
        return true;
    }
};

struct CutPlane {
    Vec3f point{0.f, 0.f, 0.f};
    Vec3f normal{0.f, 1.f, 0.f}; // outward toward positive half-space

    bool isValid() const noexcept {
        for (float c : point) {
            if (!std::isfinite(c)) return false;
        }
        float lenSq = 0.f;
        for (float c : normal) {
            if (!std::isfinite(c)) return false;
            lenSq += c * c;
        }
        return lenSq > 1e-12f;
    }

    CutPlane normalized() const noexcept {
        CutPlane out = *this;
        const float len = std::sqrt(normal[0] * normal[0] +
                                    normal[1] * normal[1] +
                                    normal[2] * normal[2]);
        if (len > 1e-12f) {
            const float inv = 1.f / len;
            out.normal = {normal[0] * inv, normal[1] * inv, normal[2] * inv};
        }
        return out;
    }

    float signedDistance(const Vec3f& p) const noexcept {
        return (p[0] - point[0]) * normal[0] +
               (p[1] - point[1]) * normal[1] +
               (p[2] - point[2]) * normal[2];
    }
};

struct CapPolicy {
    bool generateCaps = true;
    uint32_t capMaterialSlot = 1u;
    CapUvMode uvMode = CapUvMode::PlanarLocal;
    float uvScale = 1.0f;
    Vec2f uvOffset{0.f, 0.f};
    uint32_t capVertexColor = 0xffffffffu;
    SkinWeightTransfer skinTransfer = SkinWeightTransfer::PreserveInterpolated;
    bool splitDisconnectedIslands = true;
    float minShardVolume = 1e-7f;
};

struct SplitBudgets {
    uint32_t maxOutputTriangles = 262144u;
    uint32_t maxVoronoiCells = 128u;
    uint32_t maxIslands = 64u;
    uint32_t maxRecursionDepth = 8u;
    float epsilon = 1e-5f;
};

struct ShardObb {
    Vec3f center{0.f, 0.f, 0.f};
    std::array<Vec3f, 3> axes{{
        {1.f, 0.f, 0.f},
        {0.f, 1.f, 0.f},
        {0.f, 0.f, 1.f}
    }};
    Vec3f halfExtents{0.f, 0.f, 0.f};
};

struct ShardConvexHull {
    std::vector<Vec3f> vertices;
    std::vector<std::array<uint32_t, 3>> faces;

    bool valid() const noexcept {
        return vertices.size() >= 4u && faces.size() >= 4u;
    }
};

struct ShardMassProps {
    float signedVolume = 0.f;
    float surfaceArea = 0.f;
    float mass = 0.f;
    Vec3f centroid{0.f, 0.f, 0.f};
    // Symmetric inertia tensor about centroid: [Ixx, Iyy, Izz, Ixy, Ixz, Iyz]
    std::array<float, 6> inertia{0.f, 0.f, 0.f, 0.f, 0.f, 0.f};
    Vec3f aabbMin{0.f, 0.f, 0.f};
    Vec3f aabbMax{0.f, 0.f, 0.f};
    ShardObb obb{};
};

struct ShardOutput {
    uint32_t shardId = 0;
    int32_t cellIndex = -1; // >=0 for Voronoi cell; -1 for plane-cut half
    bool positiveSide = true;
    bool anchored = false;
    SplitMesh mesh;
    ShardMassProps props{};
    ShardConvexHull convexHull{};
    std::vector<uint32_t> neighborShardIds;
};

struct PlaneSplitResult {
    bool didSplit = false;
    std::vector<ShardOutput> positiveShards;
    std::vector<ShardOutput> negativeShards;
    uint32_t capLoopCount = 0;
    uint32_t openBoundaryEdges = 0;
};

struct VoronoiFractureParams {
    FractureStyle style = FractureStyle::Voronoi3D;
    uint32_t cellCount = 12u;
    uint64_t seed = 1ull;
    bool hasImpactFocus = false;
    Vec3f impactPoint{0.f, 0.f, 0.f};
    float impactConcentration = 0.65f; // [0..1]
    float impactRadius = 0.35f;
    uint32_t radialRings = 3u;  // RadialGlass only
    uint32_t radialSpokes = 8u; // RadialGlass only
    float radialJitter = 0.18f;
    int32_t paneThinAxis = -1;  // -1 = auto-detect thinnest AABB axis
    bool computeConvexHulls = true;
    float density = 1000.f;     // kg/m^3
    bool keepBorderAnchored = false;
    float anchorBorderMargin = 0.04f;
    CapPolicy capPolicy{};
    SplitBudgets budgets{};
};

struct VoronoiFractureResult {
    bool succeeded = false;
    std::vector<ShardOutput> shards;
    std::vector<Vec3f> sites;
    std::vector<std::pair<uint32_t, uint32_t>> adjacencyPairs;
};

namespace detail {

inline Vec3f vAdd(const Vec3f& a, const Vec3f& b) noexcept {
    return {a[0] + b[0], a[1] + b[1], a[2] + b[2]};
}
inline Vec3f vSub(const Vec3f& a, const Vec3f& b) noexcept {
    return {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
}
inline Vec3f vScale(const Vec3f& a, float s) noexcept {
    return {a[0] * s, a[1] * s, a[2] * s};
}
inline float vDot(const Vec3f& a, const Vec3f& b) noexcept {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}
inline Vec3f vCross(const Vec3f& a, const Vec3f& b) noexcept {
    return {
        a[1] * b[2] - a[2] * b[1],
        a[2] * b[0] - a[0] * b[2],
        a[0] * b[1] - a[1] * b[0]
    };
}
inline float vLenSq(const Vec3f& a) noexcept {
    return vDot(a, a);
}
inline float vLen(const Vec3f& a) noexcept {
    return std::sqrt(vLenSq(a));
}
inline Vec3f vNormalize(const Vec3f& a, const Vec3f& fallback = {0.f, 1.f, 0.f}) noexcept {
    const float l = vLen(a);
    if (l <= 1e-12f || !std::isfinite(l)) {
        return fallback;
    }
    return vScale(a, 1.f / l);
}

inline void buildOrthonormalBasis(const Vec3f& n, Vec3f& uAxis, Vec3f& vAxis) noexcept {
    const Vec3f up = (std::fabs(n[1]) < 0.9f) ? Vec3f{0.f, 1.f, 0.f} : Vec3f{1.f, 0.f, 0.f};
    uAxis = vNormalize(vCross(up, n), {1.f, 0.f, 0.f});
    vAxis = vNormalize(vCross(n, uAxis), {0.f, 0.f, 1.f});
}

inline uint8_t lerpU8(uint8_t a, uint8_t b, float t) noexcept {
    const float v = std::clamp(float(a) + (float(b) - float(a)) * t, 0.f, 255.f);
    return static_cast<uint8_t>(std::lround(v));
}

inline uint32_t lerpColorRgba8(uint32_t c0, uint32_t c1, float t) noexcept {
    const uint32_t r = lerpU8(uint8_t(c0 & 0xffu), uint8_t(c1 & 0xffu), t);
    const uint32_t g = lerpU8(uint8_t((c0 >> 8) & 0xffu), uint8_t((c1 >> 8) & 0xffu), t);
    const uint32_t b = lerpU8(uint8_t((c0 >> 16) & 0xffu), uint8_t((c1 >> 16) & 0xffu), t);
    const uint32_t a = lerpU8(uint8_t((c0 >> 24) & 0xffu), uint8_t((c1 >> 24) & 0xffu), t);
    return r | (g << 8) | (b << 16) | (a << 24);
}

inline void pickDominantSkinJoint(const SplitVertex& src,
                                  std::array<uint8_t, 4>& outJoints,
                                  std::array<uint8_t, 4>& outWeights) noexcept {
    uint8_t bestJ = 0;
    uint8_t bestW = 0;
    for (int i = 0; i < 4; ++i) {
        if (src.weights[size_t(i)] > bestW) {
            bestW = src.weights[size_t(i)];
            bestJ = src.joints[size_t(i)];
        }
    }
    if (bestW > 0) {
        outJoints[0] = bestJ;
        outWeights[0] = 255u;
    }
}

inline void normalizeTopSkinWeights(std::array<std::pair<uint8_t, float>, 8>& acc,
                                    std::size_t count,
                                    std::array<uint8_t, 4>& outJoints,
                                    std::array<uint8_t, 4>& outWeights) noexcept {
    if (count == 0u) return;
    std::sort(acc.begin(), acc.begin() + static_cast<std::ptrdiff_t>(count),
              [](const auto& lhs, const auto& rhs) {
                  if (lhs.second != rhs.second) return lhs.second > rhs.second;
                  return lhs.first < rhs.first;
              });
    const std::size_t keep = std::min<std::size_t>(count, 4u);
    float sum = 0.f;
    for (std::size_t k = 0; k < keep; ++k) {
        sum += acc[k].second;
    }
    if (sum <= 1e-8f) return;

    int assigned = 0;
    for (std::size_t k = 0; k < keep; ++k) {
        outJoints[k] = acc[k].first;
        const int w = static_cast<int>(std::lround((acc[k].second / sum) * 255.f));
        outWeights[k] = static_cast<uint8_t>(std::clamp(w, 0, 255));
        assigned += outWeights[k];
    }
    const int delta = 255 - assigned;
    outWeights[0] = static_cast<uint8_t>(std::clamp(int(outWeights[0]) + delta, 0, 255));
}

inline void blendSkinWeights(const SplitVertex& a,
                             const SplitVertex& b,
                             float t,
                             SkinWeightTransfer mode,
                             std::array<uint8_t, 4>& outJoints,
                             std::array<uint8_t, 4>& outWeights) noexcept {
    outJoints = {0, 0, 0, 0};
    outWeights = {0, 0, 0, 0};
    if (mode == SkinWeightTransfer::RigidUnweighted || (!a.hasSkinning() && !b.hasSkinning())) {
        return;
    }
    if (mode == SkinWeightTransfer::NearestDominantJoint) {
        pickDominantSkinJoint((t <= 0.5f) ? a : b, outJoints, outWeights);
        return;
    }
    std::array<std::pair<uint8_t, float>, 8> acc{};
    std::size_t count = 0;
    auto addSample = [&](uint8_t j, float w) {
        if (w <= 0.f) return;
        for (std::size_t k = 0; k < count; ++k) {
            if (acc[k].first == j) {
                acc[k].second += w;
                return;
            }
        }
        if (count < 8u) acc[count++] = {j, w};
    };
    const float wa = 1.f - t;
    const float wb = t;
    for (int i = 0; i < 4; ++i) {
        addSample(a.joints[size_t(i)], float(a.weights[size_t(i)]) * wa);
        addSample(b.joints[size_t(i)], float(b.weights[size_t(i)]) * wb);
    }
    normalizeTopSkinWeights(acc, count, outJoints, outWeights);
}

inline SplitVertex interpolateVertex(const SplitVertex& a,
                                     const SplitVertex& b,
                                     float t,
                                     SkinWeightTransfer skinMode = SkinWeightTransfer::PreserveInterpolated) noexcept {
    const float clamped = std::clamp(t, 0.f, 1.f);
    SplitVertex v{};
    for (int i = 0; i < 3; ++i) {
        v.pos[size_t(i)] = a.pos[size_t(i)] + (b.pos[size_t(i)] - a.pos[size_t(i)]) * clamped;
        v.normal[size_t(i)] = a.normal[size_t(i)] + (b.normal[size_t(i)] - a.normal[size_t(i)]) * clamped;
        v.tangent[size_t(i)] = a.tangent[size_t(i)] + (b.tangent[size_t(i)] - a.tangent[size_t(i)]) * clamped;
    }
    v.normal = vNormalize(v.normal, a.normal);
    const Vec3f tanDir = vNormalize({v.tangent[0], v.tangent[1], v.tangent[2]},
                                    {a.tangent[0], a.tangent[1], a.tangent[2]});
    v.tangent = {tanDir[0], tanDir[1], tanDir[2], (clamped <= 0.5f) ? a.tangent[3] : b.tangent[3]};
    v.uv = {
        a.uv[0] + (b.uv[0] - a.uv[0]) * clamped,
        a.uv[1] + (b.uv[1] - a.uv[1]) * clamped
    };
    v.color = lerpColorRgba8(a.color, b.color, clamped);
    blendSkinWeights(a, b, clamped, skinMode, v.joints, v.weights);
    v.flags = kSplitVertexSeam;
    return v;
}

// Self-contained deterministic PCG32 stream (zero engine/core dependency for standalone use).
struct FractureRng {
    uint64_t state = 0x853c49e6748fea9bull;
    uint64_t inc = 0xda3e39cb94b95bdbull;

    explicit FractureRng(uint64_t seed = 1ull, uint64_t seq = 0x9e3779b97f4a7c15ull) noexcept {
        state = 0ull;
        inc = (seq << 1u) | 1ull;
        (void)nextU32();
        state += seed;
        (void)nextU32();
    }

    uint32_t nextU32() noexcept {
        const uint64_t old = state;
        state = old * 6364136223846793005ull + inc;
        const uint32_t xorshifted = static_cast<uint32_t>(((old >> 18u) ^ old) >> 27u);
        const uint32_t rot = static_cast<uint32_t>(old >> 59u);
        return (xorshifted >> rot) | (xorshifted << ((0u - rot) & 31u));
    }

    float nextFloat01() noexcept {
        return static_cast<float>(nextU32() >> 8u) * (1.0f / 16777216.0f);
    }

    float range(float lo, float hi) noexcept {
        return lo + (hi - lo) * nextFloat01();
    }
};

inline uint64_t fnv1aMix(uint64_t h, uint64_t v) noexcept {
    for (int i = 0; i < 8; ++i) {
        h ^= (v >> (i * 8)) & 0xffull;
        h *= 1099511628211ull;
    }
    return h;
}

inline int64_t quantizeMicron(float x) noexcept {
    if (!std::isfinite(x)) return 0;
    return static_cast<int64_t>(std::llround(double(x) * 1000000.0));
}

} // namespace detail

// Deterministic geometry + topology FNV-1a hash (quantized to 1e-6m) for cross-platform golden checks.
inline uint64_t hashSplitMesh(const SplitMesh& mesh) noexcept {
    uint64_t h = 14695981039346656037ull;
    h = detail::fnv1aMix(h, mesh.vertices.size());
    h = detail::fnv1aMix(h, mesh.indices.size());
    for (const auto& v : mesh.vertices) {
        for (float c : v.pos) h = detail::fnv1aMix(h, static_cast<uint64_t>(detail::quantizeMicron(c)));
        for (float c : v.normal) h = detail::fnv1aMix(h, static_cast<uint64_t>(detail::quantizeMicron(c)));
        for (float c : v.uv) h = detail::fnv1aMix(h, static_cast<uint64_t>(detail::quantizeMicron(c)));
        h = detail::fnv1aMix(h, v.color);
        h = detail::fnv1aMix(h, v.flags);
    }
    for (uint32_t idx : mesh.indices) {
        h = detail::fnv1aMix(h, idx);
    }
    for (uint32_t mat : mesh.triMaterialSlots) {
        h = detail::fnv1aMix(h, mat);
    }
    for (uint8_t cap : mesh.triIsCap) {
        h = detail::fnv1aMix(h, cap);
    }
    return h;
}

inline uint64_t hashShards(std::span<const ShardOutput> shards) noexcept {
    uint64_t h = 14695981039346656037ull;
    h = detail::fnv1aMix(h, shards.size());
    for (const auto& s : shards) {
        h = detail::fnv1aMix(h, s.shardId);
        h = detail::fnv1aMix(h, static_cast<uint64_t>(s.cellIndex));
        h = detail::fnv1aMix(h, s.positiveSide ? 1ull : 0ull);
        h = detail::fnv1aMix(h, s.anchored ? 1ull : 0ull);
        h = detail::fnv1aMix(h, hashSplitMesh(s.mesh));
    }
    return h;
}

} // namespace aiverse::geometry::fracture
