#pragma once
#include <engine/nav/OffMeshLinks.h>
#include <aiverselib/mechanics/PortalsRewind.h>

namespace aiverse::lib::mechanics {

// A point on a linked surface. Local x is right, y is up, z must be zero.
// The portal owner supplies current geometry and the open state on each call.
struct FoldPoint {
    int64_t surface = 0;
    Vec3 local{}, world{};
};

namespace fold {
inline constexpr Real tolerance = Real::fromRatio(1, 1000);

inline bool surface(const Portal& p) {
    constexpr auto smallest = Real::fromRatio(1, 100);
    constexpr auto unitError = Real::fromRatio(1, 4096);
    return p.open && p.speedScale == 1_fx && p.halfWidth >= smallest && p.halfWidth <= 1000_fx &&
           p.halfHeight >= smallest && p.halfHeight <= 1000_fx &&
           policyBounded(p.up, 1_fx) && policyBounded(p.normal, 1_fx) && valid(p) &&
           fxAbs(p.normal.lengthSq() - 1_fx) <= unitError && fxAbs(p.up.lengthSq() - 1_fx) <= unitError &&
           fxAbs(p.normal.dot(p.up)) <= unitError;
}

// Use the portal owner's point mapping and reject a frame when either
// direction disagrees with the rectangular seam by more than one millimetre.
inline bool matches(const Portal& a, const Portal& b, Vec3 pointA, Vec3 pointB) {
    return policyBounded(portalTransformPoint(a, b, pointA) - pointB, tolerance) &&
           policyBounded(portalTransformPoint(b, a, pointB) - pointA, tolerance);
}
inline Vec3 opposite(Vec3 local) { return {-local.x, local.y, {}}; }
inline Vec3 position(const Portal& p, Vec3 local) { return p.center + fromPortalLocal(p, local); }
} // namespace fold

// GPU-TWIN: exempt — validate one requested seam and its four corners.
// SIMD: exempt — early-out checks on a single linked pair.
[[nodiscard]] inline std::optional<FoldPoint> mapFoldPoint(
        const PortalSet& portals, int64_t source, Vec3 local) {
    const auto first = portals.find(source);
    if (first == portals.end()) return std::nullopt;
    const auto& a = first->second;
    if (a.id != source || !fold::surface(a) || local.z != Real{} ||
        !(local.x >= -a.halfWidth && local.x <= a.halfWidth &&
          local.y >= -a.halfHeight && local.y <= a.halfHeight)) return std::nullopt;
    const auto second = portals.find(a.link);
    if (second == portals.end()) return std::nullopt;
    const auto& b = second->second;
    if (b.id != a.link || b.link != a.id || !fold::surface(b) ||
        a.halfWidth != b.halfWidth || a.halfHeight != b.halfHeight ||
        policyBounded(a.center - b.center, fold::tolerance)) return std::nullopt;
    for (auto x : {-a.halfWidth, a.halfWidth}) {
        for (auto y : {-a.halfHeight, a.halfHeight}) {
            const Vec3 left = fold::position(a, {x, y, {}});
            const Vec3 right = fold::position(b, {-x, y, {}});
            if (!policyBounded(left) || !policyBounded(right) ||
                !fold::matches(a, b, left, right)) return std::nullopt;
        }
    }
    const auto here = fold::position(a, local);
    const auto exitLocal = fold::opposite(local);
    const auto there = fold::position(b, exitLocal);
    if (!policyBounded(here) || !policyBounded(there) ||
        !fold::matches(a, b, here, there)) return std::nullopt;
    return FoldPoint{b.id, exitLocal, there};
}

// Keep one budget per travelling object or trace for the entire tick.
// Persist it alongside the owner's motion if a trace spans a save boundary.
struct FoldBudget {
    static constexpr uint8_t limit = 8;
    uint32_t tick = 0;
    uint8_t used = 0;
};
inline void io(Archive& ar, FoldBudget& budget) {
    ar(budget.tick, budget.used);
    if (budget.used > FoldBudget::limit) ar.fail();
}

struct FoldSegment { Vec3 start{}, end{}; };
namespace fold {
struct Transfer {
    FoldSegment remainder;
    Vec3 velocity, facing, up;
};

// GPU-TWIN: exempt — dispatch one crossing selected by the spatial owner.
// SIMD: exempt — serial admission and the existing portal frame operations.
inline std::optional<Transfer> traverse(const PortalSet& set, int64_t seam,
        FoldSegment path, Vec3 velocity, Vec3 facing, Vec3 up, Real radius,
        uint32_t tick, FoldBudget& budget) {
    if (tick < budget.tick || budget.used > FoldBudget::limit ||
        (tick == budget.tick && budget.used == FoldBudget::limit) ||
        !policyBounded(path.start) || !policyBounded(path.end) ||
        !policyBounded(velocity, kPolicyMaxSpeed) || !policyBounded(facing, 1_fx) ||
        !policyBounded(up, 1_fx) || !(radius >= Real{})) return {};
    const auto it = set.find(seam);
    if (it == set.end() || !surface(it->second)) return {};
    const auto& a = it->second;
    const auto hit = portalPlaneHit(a, path.start, path.end);
    if (!hit || radius > a.halfWidth - fxAbs(hit->x) ||
        radius > a.halfHeight - fxAbs(hit->y)) return {};
    const auto exit = mapFoldPoint(set, seam, *hit);
    if (!exit) return {};
    const auto& b = set.at(exit->surface);
    Transfer out{{exit->world, portalTransformPoint(a, b, path.end)},
                 portalTransformDirection(a, b, velocity),
                 portalTransformDirection(a, b, facing),
                 portalTransformDirection(a, b, up)};
    if (!policyBounded(out.remainder.end) || !policyBounded(out.velocity, kPolicyMaxSpeed))
        return {};
    if (facing.lengthSq() > Real{}) {
        out.facing = fxNormalize(out.facing);
        out.up = fxNormalize(out.up - out.facing * out.facing.dot(out.up));
        if (!policyBounded(out.facing, 1_fx) || !policyBounded(out.up, 1_fx) ||
            fxAbs(out.up.lengthSq() - 1_fx) > tolerance ||
            fxAbs(out.facing.lengthSq() - 1_fx) > tolerance) return {};
    }
    // Preserve speed in slightly quantized, non-axial portal frames.
    const auto speed = velocity.length();
    const auto rotated = out.velocity.length();
    if (speed > Real{} && rotated != speed) {
        if (rotated <= Real{}) return {};
        out.velocity = out.velocity * (speed / rotated);
        if (!policyBounded(out.velocity, kPolicyMaxSpeed)) return {};
    }
    budget = {tick, uint8_t(tick == budget.tick ? budget.used + 1 : 1)};
    return out;
}
} // namespace fold

// The caller resolves the nearest seam before each step and queries the
// returned remaining segment again. No additional motion integration here.
[[nodiscard]] inline std::optional<FoldSegment> foldRay(const PortalSet& set,
        int64_t seam, FoldSegment ray, uint32_t tick, FoldBudget& budget) {
    const auto crossing = fold::traverse(set, seam, ray, {}, {}, {}, {}, tick, budget);
    if (!crossing) return {};
    return crossing->remainder;
}

[[nodiscard]] inline std::optional<FoldSegment> foldBody(const PortalSet& set,
        int64_t seam, Vec3 start, PortalBody& body, Vec3& up, Real radius,
        uint32_t tick, FoldBudget& budget) {
    if (body.id <= 0 || !policyBounded(up, 1_fx) || !policyBounded(body.facing, 1_fx) ||
        fxAbs(up.lengthSq() - 1_fx) > fold::tolerance ||
        fxAbs(body.facing.lengthSq() - 1_fx) > fold::tolerance ||
        fxAbs(body.facing.dot(up)) > fold::tolerance) return {};
    const auto crossing = fold::traverse(set, seam, {start, body.position}, body.velocity,
                                         body.facing, up, radius, tick, budget);
    if (!crossing) return {};
    body.position = crossing->remainder.end;
    body.velocity = crossing->velocity;
    body.facing = crossing->facing;
    up = crossing->up;
    return crossing->remainder;
}

[[nodiscard]] inline std::optional<FoldSegment> foldProjectile(const PortalSet& set,
        int64_t seam, Vec3 start, ProjectileState& projectile, const ProjectileConfig& config,
        uint32_t tick, FoldBudget& budget) {
    if (!projectile.alive || !valid(projectile) || projectile.age >= config.lifetime ||
        config.radius > 2_fx) return {};
    const auto crossing = fold::traverse(set, seam, {start, projectile.position},
                                         projectile.velocity, {}, {}, config.radius, tick, budget);
    if (!crossing) return {};
    projectile.position = crossing->remainder.end;
    projectile.velocity = crossing->velocity;
    return crossing->remainder;
}


// Refresh at seam and residency changes, before navigation or visibility queries.
// The host supplies the same authoritative availability predicate as movement.
// A disabled link is opaque. Never keep a second visibility flag.
// GPU-TWIN: exempt — one host link update under exclusive world access.
// SIMD: exempt — one selected seam and a serial residency query.
template<class Resident>
[[nodiscard]] inline bool refreshFoldLink(const PortalSet& set, int64_t seam,
        nav::NavLink& link, const Resident& resident) {
    link.enabled = false;
    const auto mapped = mapFoldPoint(set, seam, {});
    if (!mapped) return false;
    auto candidate = link;
    candidate.from = set.at(seam).center;
    candidate.to = mapped->world;
    candidate.kind = nav::LinkKind::Teleport;
    candidate.bidirectional = true;
    if (!nav::valid(candidate) || !resident(candidate.from) || !resident(candidate.to)) return false;
    candidate.enabled = true;
    link = candidate;
    return true;
}

// Query through the same gate as navigation. Refresh before the visibility
// pass and reject a point if it lies outside the loaded part of the seam.
template<class Resident>
[[nodiscard]] inline std::optional<FoldPoint> visibleFoldPoint(
        const PortalSet& set, int64_t seam, const nav::NavLink& link,
        Vec3 local, const Resident& resident) {
    if (!link.enabled || link.kind != nav::LinkKind::Teleport) return {};
    const auto mapped = mapFoldPoint(set, seam, local);
    if (!mapped || link.from != set.at(seam).center || link.to != set.at(mapped->surface).center ||
        !resident(link.from) || !resident(link.to) ||
        !resident(fold::position(set.at(seam), local)) || !resident(mapped->world)) return {};
    return mapped;
}

struct FoldRequest {
    // The host invalidates this revision on geometry, pairing or residency changes.
    uint64_t revision;
    int64_t seam, body;
    uint32_t tick;
    FoldBudget budget;
    FoldSegment path;
};

// Only the navigation/visibility gate may change on rejection. A missing
// destination, including the remaining displacement, cannot consume a crossing.
template<class Resident>
[[nodiscard]] inline std::optional<FoldSegment> confirmFoldBody(
        const PortalSet& set, int64_t seam, nav::NavLink& link, const Resident& resident,
        uint64_t revision, const FoldRequest& request, uint32_t tick,
        Vec3 start, PortalBody& body, Vec3& up, Real radius, FoldBudget& budget) {
    if (!refreshFoldLink(set, seam, link, resident) || !revision || request.revision != revision ||
        request.seam != seam || request.tick != tick || request.body != body.id ||
        request.budget.tick != budget.tick || request.budget.used != budget.used ||
        !(request.path.start == start) || !(request.path.end == body.position)) return {};
    auto nextBody = body;
    auto nextUp = up;
    auto nextBudget = budget;
    const auto path = foldBody(set, seam, start, nextBody, nextUp, radius, tick, nextBudget);
    if (!path || !resident(path->start) || !resident(path->end)) return {};
    body = nextBody;
    up = nextUp;
    budget = nextBudget;
    return path;
}

} // namespace aiverse::lib::mechanics
