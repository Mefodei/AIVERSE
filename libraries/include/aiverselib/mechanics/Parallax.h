#pragma once
#include <engine/nav/OffMeshLinks.h>
#include "Carry.h"
#include "engine/core/ECS.h"
#include <utility>

namespace aiverse::lib::mechanics {

// Camera parameters admitted by the simulation owner. Angles in turns,
// position and axial depth in metres. Rendering resolution is irrelevant.
struct ParallaxView {
    Vec3 eye{};
    Real yaw{}, pitch{}, verticalFov = Real::fromRatio(1, 4);
};
struct ParallaxLimits {
    Real minDepth = Real::fromRatio(1, 10), maxDepth = 1000_fx;
    Real minScale = Real::fromRatio(1, 10), maxScale = 10_fx;
};
struct ParallaxPlacement {
    int64_t object = 0;
    Vec3 center{}, half{};
    Real scale{};
};

inline bool valid(const ParallaxView& view) {
    constexpr auto quarter = Real::fromRatio(1, 4);
    return physBounded(view.eye) && view.yaw >= -1_fx && view.yaw <= 1_fx &&
        view.pitch >= -quarter && view.pitch <= quarter &&
        view.verticalFov >= Real::fromRatio(1, 36) && view.verticalFov <= Real::fromRatio(4, 9);
}
inline bool valid(const ParallaxLimits& l) {
    return l.minDepth >= Real::fromRatio(1, 100) && l.minDepth <= l.maxDepth &&
           l.maxDepth <= kPhysCoordLimit && l.minScale > Real{} &&
           l.minScale <= l.maxScale && l.maxScale <= 1000_fx;
}

// GPU-TWIN: exempt — one admitted placement proposal per command.
// SIMD: exempt — scalar validation of one carried object.
// Preserve the apparent height of a camera-facing slice at the prop's centre.
// This is a geometric proposal. Occupancy, sight and rights still require
// checks by the host at the tick of the eventual placement.
[[nodiscard]] inline std::optional<ParallaxPlacement> previewParallax(
        const CarryableDef& prop, const CarryObjectPose& current,
        const ParallaxView& from, const ParallaxView& to, Real depth,
        const ParallaxLimits& limits = {}) {
    if (!valid(prop) || current.id != prop.id || !physBounded(current.position) ||
        !valid(from) || !valid(to) || !valid(limits)) return std::nullopt;
    const auto sourceRay = physForward(from.yaw, from.pitch);
    const auto targetRay = physForward(to.yaw, to.pitch);
    const auto sourceDepth = (current.position - from.eye).dot(sourceRay);
    auto inRange = [&](Real d) { return d >= limits.minDepth && d <= limits.maxDepth; };
    if (!inRange(sourceDepth) || !inRange(depth)) return std::nullopt;
    auto radius = [](Vec3 ray, Vec3 half) {
        return fxAbs(ray.x)*half.x + fxAbs(ray.y)*half.y + fxAbs(ray.z)*half.z;
    };
    if (sourceDepth <= radius(sourceRay, prop.half)) return std::nullopt;
    const auto oldSpan = sourceDepth * fxTanTurns(from.verticalFov / 2_fx);
    const auto newSpan = depth * fxTanTurns(to.verticalFov / 2_fx);
    if (!(oldSpan > Real{} && newSpan > Real{})) return std::nullopt;
    const auto scale = newSpan / oldSpan;
    if (!(scale >= limits.minScale && scale <= limits.maxScale)) return std::nullopt;
    const auto center = to.eye + targetRay * depth;
    const auto half = prop.half * scale;
    if (!physHalf(half) || depth <= radius(targetRay, half) ||
        !physBounded(center - half) || !physBounded(center + half)) return std::nullopt;
    return ParallaxPlacement{prop.id, center, half, scale};
}

enum class ParallaxRefusal { None, InvalidProposal, StaleProp, Occupied, Obscured, Unsupported, OwnershipDenied, StaleSupport, PublishFailed };
struct ParallaxReview {
    ParallaxRefusal reason = ParallaxRefusal::InvalidProposal;
    std::optional<ParallaxPlacement> placement{};
    uint32_t support = 0;
    uint64_t supportGeneration = 0;
};

// GPU-TWIN: exempt — one placement query through the shared spatial owner.
// SIMD: exempt — ordered validation of a single command.
// The proposed volume must be free, both centres visible from their respective
// views, and the centre of the base supported by a walkable surface.
[[nodiscard]] inline ParallaxReview checkParallaxPlacement(
        const world::SpatialWorld& space, uint64_t generation, const CarryableDef& prop,
        const CarryObjectPose& current, const ParallaxView& from, const ParallaxView& to,
        Real depth, const ParallaxLimits& limits = {}, Real supportGap = Real::fromRatio(1, 100)) {
    using R = ParallaxRefusal;
    const auto plan = previewParallax(prop, current, from, to, depth, limits);
    if (!plan || !(supportGap > Real{} && supportGap <= Real::fromRatio(1, 4))) return {};
    if (!generation || !space.isBoxCollider(prop.collider) ||
        space.colliderGeneration(prop.collider) != generation) return {R::StaleProp};
    const auto expected = physBox(current.position, prop.half);
    const auto actual = space.colliders().at(prop.collider).bounds;
    const auto same = [](Vec3 a, Vec3 b) { return a.x == b.x && a.y == b.y && a.z == b.z; };
    if (!same(expected.min, actual.min) || !same(expected.max, actual.max)) return {R::StaleProp};

    const WorldCollision collision(space);
    const uint32_t ignore[]{prop.collider};
    const auto box = physBox(plan->center, plan->half);
    if (!collision.overlapping(box, ignore).empty()) return {R::Occupied};
    if (collision.sweep(from.eye, current.position - from.eye, {}, ignore).hit ||
        collision.sweep(to.eye, plan->center - to.eye, {}, ignore).hit) return {R::Obscured};
    const Vec3 delta{{}, -plan->half.y - supportGap, {}};
    const auto floor = collision.sweep(plan->center, delta, {}, ignore);
    if (!floor.hit || floor.normal.y < Real::fromRatio(7, 10)) return {R::Unsupported};
    return {R::None, plan, floor.id, space.colliderGeneration(floor.id)};
}


enum class ParallaxMass { KeepMass, KeepDensity };
struct ParallaxRequest {
    Entity entity;
    uint64_t generation;
    uint32_t support;
    uint64_t supportGeneration;
    Real depth;
};

// Exclusive host phase. Resolve the player's live views, rights (including
// carry/flight locks) and the dedicated top-surface navigation link locally.
// Only the free object's instance components may change, never asset defaults.
// GPU-TWIN: exempt — confirm one object placement through SpatialWorld.
// SIMD: exempt — serial arbitration of a single collider generation.
template<class Authorize>
[[nodiscard]] ParallaxReview confirmParallaxPlacement(
        World& ecs, world::SpatialWorld& space, const ParallaxRequest& request,
        const ParallaxView& from, const ParallaxView& to, const ParallaxLimits& limits,
        ParallaxMass policy, nav::NavLink& link, Authorize authorize) {
    using R = ParallaxRefusal;
    if (!ecs.alive(request.entity) || !authorize(std::as_const(ecs), request.entity))
        return {R::OwnershipDenied};
    auto* prop = ecs.tryGet<CarryableDef>(request.entity);
    auto* current = ecs.tryGet<CarryObjectPose>(request.entity);
    if (!prop || !current || space.colliderGeneration(prop->collider) != request.generation)
        return {R::StaleProp};
    const auto review = checkParallaxPlacement(space, request.generation, *prop, *current,
                                               from, to, request.depth, limits);
    if (!review.placement) return review;
    if (request.support != review.support || request.supportGeneration != review.supportGeneration)
        return {R::StaleSupport};
    const auto& plan = *review.placement;
    auto staged = *prop;
    staged.half = plan.half;
    if (policy == ParallaxMass::KeepDensity) {
        for (int axis = 0; axis < 3; ++axis) {
            staged.mass = staged.mass * plan.scale;
            if (!valid(staged)) return {};
        }
    } else if (policy != ParallaxMass::KeepMass) return {};
    auto route = link;
    route.from = plan.center + Vec3{-plan.half.x, plan.half.y, {}};
    route.to = plan.center + Vec3{plan.half.x, plan.half.y, {}};
    route.enabled = true;
    if (!nav::valid(route)) return {};
    if (!space.applyBoxBatch({{prop->collider, request.generation, physBox(plan.center, plan.half)}}))
        return {R::PublishFailed};
    *prop = staged;
    current->position = plan.center;
    link = route;
    return review;
}

} // namespace aiverse::lib::mechanics
