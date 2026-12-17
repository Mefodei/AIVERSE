#pragma once
// anatomy-damage: deterministic per-tick SPATIUM broadphase over multi-body
// anatomy AABBs (quantized Q47.16 integer coordinates, exact 128-bit rational slab test).
// Derived cache only — rebuild at each publication barrier; never serialize across COW rollback.
// GPU-TWIN: exempt — CPU-authoritative dynamic BVH with exact 128-bit rational slab predicates (ExactRatio) and ordered CPU results (~0.9-1.1 ms/tick for 256 bodies).

#include "AnatomyGeometry.h"
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable: 4456)
#endif
#include "engine/spatial/Bvh.h"
#ifdef _MSC_VER
#pragma warning(pop)
#endif
#include "engine/spatial/ExactIntegerMetric.h"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <span>
#include <utility>
#include <vector>

namespace aiverse::lib::mechanics {

struct AnatomySpatialBodyEntry {
    uint64_t bodyId = 0;
    const AnatomyProfileDef* profile = nullptr;
    const AnatomyBodyState* state = nullptr;
    CombatPose pose{};
    const std::map<int64_t, AnatomyOrientedBoxBasis>* zoneBoxBases = nullptr;
};

class AnatomySpatialIndex final {
public:
    using Tree = algorithms::Bvh<3, uint64_t>;
    using Bounds = Tree::Bounds;
    using Point = Tree::Point;
    using Entry = Tree::Entry;

    void clear() {
        bvh_.build(std::span<const Entry>{}, kLeafMaxEntries, algorithms::BvhBuildPolicy::Sah);
    }

    std::size_t size() const noexcept { return bvh_.size(); }
    std::size_t nodeCount() const noexcept { return bvh_.nodeCount(); }

    // Computes a conservative world-space inclusive Q47.16 integer AABB for one CombatShape.
    static Bounds computeWorldShapeBounds(
        const CombatShape& worldShape,
        const AnatomyOrientedBoxBasis* boxBasis = nullptr) noexcept {
        if (worldShape.kind == ShapeKind::Sphere) {
            const int64_t r = toQuantizedCoord(worldShape.radius) + kRoundingPad;
            const Point c = toQuantizedPoint(worldShape.a);
            return {{c[0] - r, c[1] - r, c[2] - r}, {c[0] + r, c[1] + r, c[2] + r}};
        }
        if (worldShape.kind == ShapeKind::Capsule) {
            const int64_t r = toQuantizedCoord(worldShape.radius) + kRoundingPad;
            const Point a = toQuantizedPoint(worldShape.a);
            const Point b = toQuantizedPoint(worldShape.b);
            return {
                {std::min(a[0], b[0]) - r, std::min(a[1], b[1]) - r, std::min(a[2], b[2]) - r},
                {std::max(a[0], b[0]) + r, std::max(a[1], b[1]) + r, std::max(a[2], b[2]) + r}
            };
        }

        Vec3 rAxis{1_fx, Fixed{}, Fixed{}};
        Vec3 uAxis{Fixed{}, 1_fx, Fixed{}};
        Vec3 fAxis{Fixed{}, Fixed{}, 1_fx};
        if (boxBasis && boxBasis->enabled && boxBasis->isValid()) {
            rAxis = fxNormalize(boxBasis->right);
            uAxis = fxNormalize(boxBasis->up);
            fAxis = fxNormalize(boxBasis->forward);
        } else if (worldShape.yaw != Fixed{}) {
            rAxis = rotateYaw(rAxis, worldShape.yaw);
            fAxis = rotateYaw(fAxis, worldShape.yaw);
        }

        const int64_t ex = toQuantizedCoord(
            fxAbs(rAxis.x) * worldShape.half.x +
            fxAbs(uAxis.x) * worldShape.half.y +
            fxAbs(fAxis.x) * worldShape.half.z) + kRoundingPad;
        const int64_t ey = toQuantizedCoord(
            fxAbs(rAxis.y) * worldShape.half.x +
            fxAbs(uAxis.y) * worldShape.half.y +
            fxAbs(fAxis.y) * worldShape.half.z) + kRoundingPad;
        const int64_t ez = toQuantizedCoord(
            fxAbs(rAxis.z) * worldShape.half.x +
            fxAbs(uAxis.z) * worldShape.half.y +
            fxAbs(fAxis.z) * worldShape.half.z) + kRoundingPad;
        const Point c = toQuantizedPoint(worldShape.a);
        return {{c[0] - ex, c[1] - ey, c[2] - ez}, {c[0] + ex, c[1] + ey, c[2] + ez}};
    }

    // Computes merged inclusive world AABB across all alive shaped zones of one body.
    static bool computeBodyBounds(const AnatomySpatialBodyEntry& entry, Bounds& outBounds) noexcept {
        if (!entry.profile || !entry.state || !valid(entry.pose)) {
            return false;
        }
        bool any = false;
        Bounds merged{};
        for (const auto& [zoneId, zoneDef] : entry.profile->zones) {
            if (!zoneDef.hasLocalShape) continue;
            const auto stIt = entry.state->zones.find(zoneId);
            if (stIt == entry.state->zones.end() || !stIt->second.isAlive()) continue;

            const CombatShape worldShape = toWorld(zoneDef.localShape, entry.pose);
            const AnatomyOrientedBoxBasis* basisPtr = nullptr;
            AnatomyOrientedBoxBasis worldBasis{};
            if (entry.zoneBoxBases && worldShape.kind == ShapeKind::Box) {
                const auto bIt = entry.zoneBoxBases->find(zoneId);
                if (bIt != entry.zoneBoxBases->end() && bIt->second.enabled) {
                    worldBasis = bIt->second.rotatedYaw(entry.pose.yaw);
                    basisPtr = &worldBasis;
                }
            }
            const Bounds zb = computeWorldShapeBounds(worldShape, basisPtr);
            if (!any) {
                merged = zb;
                any = true;
            } else {
                for (std::size_t a = 0; a < 3; ++a) {
                    merged.min[a] = std::min(merged.min[a], zb.min[a]);
                    merged.max[a] = std::max(merged.max[a], zb.max[a]);
                }
            }
        }
        if (!any) return false;
        outBounds = merged;
        return true;
    }

    // Rebuilds the SPATIUM integer SAH BVH from all valid alive bodies.
    bool rebuild(std::span<const AnatomySpatialBodyEntry> entries,
                 algorithms::BvhBuildPolicy policy = algorithms::BvhBuildPolicy::Sah) {
        std::vector<Entry> bvhEntries;
        bvhEntries.reserve(entries.size());
        for (const auto& item : entries) {
            if (item.bodyId == 0) return false;
            Bounds b{};
            if (computeBodyBounds(item, b)) {
                bvhEntries.push_back({item.bodyId, b});
            }
        }
        std::sort(bvhEntries.begin(), bvhEntries.end(),
                  [](const Entry& a, const Entry& b) { return a.id < b.id; });
        for (std::size_t i = 1; i < bvhEntries.size(); ++i) {
            if (bvhEntries[i - 1].id == bvhEntries[i].id) return false;
        }
        bvh_.build(bvhEntries, kLeafMaxEntries, policy);
        return true;
    }

    // Sparse incremental update for a single moved body already present in the BVH.
    // Returns false if the body is absent or has no alive shaped zones (leaving its prior
    // broadphase leaf intact until the next rebuild(); callers must filter narrow-phase liveness).
    bool refitBody(const AnatomySpatialBodyEntry& entry) {
        if (entry.bodyId == 0 || bvh_.boundsOf(entry.bodyId) == nullptr) {
            return false;
        }
        Bounds b{};
        if (!computeBodyBounds(entry, b)) {
            return false;
        }
        const Entry update{entry.bodyId, b};
        (void)bvh_.refitChanged(std::span<const Entry>(&update, 1));
        return true;
    }

    // Queries sorted unique bodyIds overlapping an inclusive world Q47.16 AABB.
    void queryAabb(Vec3 minPt, Vec3 maxPt, std::vector<uint64_t>& outBodyIds) const {
        outBodyIds.clear();
        if (bvh_.size() == 0) return;
        const Point lo = toQuantizedPoint(minPt);
        const Point hi = toQuantizedPoint(maxPt);
        const Bounds box{
            {std::min(lo[0], hi[0]), std::min(lo[1], hi[1]), std::min(lo[2], hi[2])},
            {std::max(lo[0], hi[0]), std::max(lo[1], hi[1]), std::max(lo[2], hi[2])}
        };
        bvh_.query(box, outBodyIds);
    }

    // Queries sorted unique bodyIds whose AABB overlaps a radial blast sphere's AABB.
    void queryBlastCandidates(Vec3 blastCenter,
                              Fixed radius,
                              std::vector<uint64_t>& outBodyIds) const {
        outBodyIds.clear();
        if (bvh_.size() == 0 || radius <= Fixed{} || !policyBounded(blastCenter)) {
            return;
        }
        const int64_t r = toQuantizedCoord(radius);
        const Point c = toQuantizedPoint(blastCenter);
        bvh_.query({{c[0] - r, c[1] - r, c[2] - r}, {c[0] + r, c[1] + r, c[2] + r}}, outBodyIds);
    }

    // Queries sorted unique bodyIds intersected by Q47.16 segment [rayOrigin, rayEnd]
    // using exact 128-bit rational slab comparisons (spatial::ExactRatio).
    void queryRayCandidates(Vec3 rayOrigin,
                            Vec3 rayEnd,
                            std::vector<uint64_t>& outBodyIds) const {
        outBodyIds.clear();
        if (bvh_.size() == 0 || !policyBounded(rayOrigin) || !policyBounded(rayEnd)) {
            return;
        }
        const Point p0 = toQuantizedPoint(rayOrigin);
        const Point p1 = toQuantizedPoint(rayEnd);
        auto classify = [&](const Bounds& box) noexcept -> algorithms::RegionClass {
            return segmentIntersectsBoundsExact(p0, p1, box)
                ? algorithms::RegionClass::Partial
                : algorithms::RegionClass::Outside;
        };
        bvh_.visitVisible(classify, [&](uint64_t id) { outBodyIds.push_back(id); });
        std::sort(outBodyIds.begin(), outBodyIds.end());
    }

private:
    static constexpr uint32_t kLeafMaxEntries = 4u;
    static constexpr int64_t kRoundingPad = 2; // conservative Q16 rounding pad (~0.00003m)

    static constexpr int64_t toQuantizedCoord(Fixed v) noexcept {
        return static_cast<int64_t>(v.bits());
    }

    static int64_t toQuantizedCoord(FloatReal v) noexcept {
        return static_cast<int64_t>(v.toFixed().bits());
    }

    static Point toQuantizedPoint(Vec3 p) noexcept {
        return {toQuantizedCoord(p.x), toQuantizedCoord(p.y), toQuantizedCoord(p.z)};
    }

    static bool segmentIntersectsBoundsExact(const Point& p0,
                                             const Point& p1,
                                             const Bounds& box) noexcept {
        spatial::ExactRatio tMin{false, 0u, 1u};
        spatial::ExactRatio tMax{false, 1u, 1u};
        for (std::size_t a = 0; a < 3; ++a) {
            if (p0[a] == p1[a]) {
                if (p0[a] < box.min[a] || p0[a] > box.max[a]) return false;
                continue;
            }
            const bool neg = p1[a] < p0[a];
            const uint64_t denom = spatial::exactAbsDiff(p1[a], p0[a]);
            spatial::ExactRatio r0 = spatial::ExactRatio::of(box.min[a], p0[a], neg, denom);
            spatial::ExactRatio r1 = spatial::ExactRatio::of(box.max[a], p0[a], neg, denom);
            if (r1 < r0) std::swap(r0, r1);
            if (tMin < r0) tMin = r0;
            if (r1 < tMax) tMax = r1;
            if (tMax < tMin) return false;
        }
        return true;
    }

    Tree bvh_;
};

} // namespace aiverse::lib::mechanics
