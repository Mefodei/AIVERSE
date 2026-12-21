#include <aiverselib/mechanics/Parallax.h>
#include "tests/AlwaysCheck.h"
#include <iostream>
#include <limits>

using namespace aiverse;
using namespace aiverse::lib::mechanics;

namespace {
void spatialReview() {
    using R = ParallaxRefusal;
    world::SpatialWorld space;
    CarryableDef prop;
    prop.id = 7;
    prop.collider = 11;
    prop.half = {1_fx, Real::fromRatio(1, 2), Real::fromRatio(1, 2)};
    CarryObjectPose current{prop.id, {{}, 1_fx, 4_fx}};
    ParallaxView view;
    view.eye.y = 1_fx;
    const auto original = physBox(current.position, prop.half);
    AIVERSE_TEST_CHECK(space.add({prop.collider, original}));
    const auto generation = space.colliderGeneration(prop.collider);
    auto review = [&] {
        const auto version = space.mutationVersion();
        const auto check = checkParallaxPlacement(space, generation, prop, current, view, view, 8_fx);
        AIVERSE_TEST_CHECK(space.mutationVersion() == version);
        AIVERSE_TEST_CHECK(check.placement.has_value() == (check.reason == R::None));
        return check;
    };
    AIVERSE_TEST_CHECK(review().reason == R::Unsupported);
    AIVERSE_TEST_CHECK(space.add({2, {{-5_fx, -1_fx, 6_fx}, {5_fx, {}, 10_fx}}}));
    const auto ok = review();
    AIVERSE_TEST_CHECK(ok.reason == R::None && ok.support == 2 && ok.placement->scale == 2_fx);
    AIVERSE_TEST_CHECK(ok.supportGeneration == space.colliderGeneration(2));
    AIVERSE_TEST_CHECK(space.add({3, {{-1_fx, {}, 5_fx}, {1_fx, 3_fx, 6_fx}}}));
    AIVERSE_TEST_CHECK(review().reason == R::Obscured);
    space.remove(3);
    AIVERSE_TEST_CHECK(space.add({4, {{1_fx, {}, 8_fx}, {3_fx, 2_fx, 9_fx}}}));
    AIVERSE_TEST_CHECK(review().reason == R::Occupied);
    AIVERSE_TEST_CHECK(space.colliderGeneration(prop.collider) == generation);
    space.remove(4);
    current.position.z = 5_fx;
    AIVERSE_TEST_CHECK(review().reason == R::StaleProp);
    current.position.z = 4_fx;
    AIVERSE_TEST_CHECK(review().reason == R::None);
    space.remove(prop.collider);
    AIVERSE_TEST_CHECK(space.add({prop.collider, original}));
    AIVERSE_TEST_CHECK(review().reason == R::StaleProp);

    World ecs;
    const auto entity = ecs.create();
    auto& instance = ecs.add<CarryableDef>(entity, prop);
    auto& pose = ecs.add<CarryObjectPose>(entity, current);
    struct Access { bool free = true; };
    auto& rights = ecs.add<Access>(entity);
    nav::NavLink route{37};
    route.enabled = false;
    ParallaxRequest request{entity, space.colliderGeneration(prop.collider), ok.support,
                            ok.supportGeneration, 8_fx};
    auto apply = [&](int player, ParallaxMass policy = ParallaxMass::KeepDensity) {
        return confirmParallaxPlacement(ecs, space, request, view, view, {}, policy, route,
            [&](const World& w, Entity e) {
                const auto* access = w.tryGetConst<Access>(e);
                return (player == 1 || player == 2) && access && access->free;
            });
    };
    AIVERSE_TEST_CHECK(apply(3).reason == R::OwnershipDenied);
    rights.free = false;
    AIVERSE_TEST_CHECK(apply(1).reason == R::OwnershipDenied);
    rights.free = true;
    const auto floor = space.colliders().at(2).bounds;
    AIVERSE_TEST_CHECK(space.applyBoxBatch({{2, request.supportGeneration, floor}}));
    AIVERSE_TEST_CHECK(apply(1).reason == R::StaleSupport);
    request.supportGeneration = space.colliderGeneration(2);
    instance.mass = kPhysMaxMass;
    AIVERSE_TEST_CHECK(apply(2).reason == R::InvalidProposal);
    AIVERSE_TEST_CHECK(!route.enabled && pose.position == current.position && instance.half == prop.half);
    AIVERSE_TEST_CHECK(space.colliderGeneration(prop.collider) == request.generation);
    instance.mass = prop.mass;
    AIVERSE_TEST_CHECK(apply(2).reason == R::None);
    AIVERSE_TEST_CHECK(instance.mass == prop.mass * 8 && instance.half == ok.placement->half);
    AIVERSE_TEST_CHECK(pose.position == ok.placement->center && route.enabled);
    AIVERSE_TEST_CHECK(route.from.x == -2_fx && route.to.x == 2_fx && route.to.y == 2_fx);
    AIVERSE_TEST_CHECK(space.colliders().at(prop.collider).bounds.min == physBox(pose.position, instance.half).min);
    const auto version = space.mutationVersion();
    AIVERSE_TEST_CHECK(apply(1).reason == R::StaleProp && space.mutationVersion() == version);
    request.generation = space.colliderGeneration(prop.collider);
    // Halve the dimensions about a lower view, keeping the base on the same floor.
    view.eye.y = Real::fromRatio(1, 2);
    request.depth = 4_fx;
    const world::Bounds extended{{-5_fx, -1_fx, 3_fx}, {5_fx, {}, 10_fx}};
    AIVERSE_TEST_CHECK(space.applyBoxBatch({{2, request.supportGeneration, extended}}));
    request.supportGeneration = space.colliderGeneration(2);
    AIVERSE_TEST_CHECK(apply(1, ParallaxMass::KeepMass).reason == R::None);
    AIVERSE_TEST_CHECK(instance.mass == 40_fx && instance.half == prop.half);
    std::cout << "PARALLAX exclusive placement, stale support, mass and navigation passed\n";
    std::cout << "PARALLAX spatial support, visibility, stale generation and occupied bounds passed\n";
}
} // namespace

int main() {
    spatialReview();
    CarryableDef plank;
    plank.id = 7;
    plank.half = {2_fx, Real::fromRatio(1, 8), Real::fromRatio(1, 2)};
    const CarryObjectPose pose{7, {1_fx, 2_fx, 7_fx}};
    ParallaxView from;
    from.eye = {1_fx, 2_fx, 3_fx};
    auto to = from;
    to.yaw = Real::fromRatio(1, 4);
    const auto proposal = previewParallax(plank, pose, from, to, 12_fx);
    AIVERSE_TEST_CHECK(proposal && proposal->object == 7 && proposal->scale == 3_fx);
    AIVERSE_TEST_CHECK(proposal->half.x == 6_fx && proposal->center.x == 13_fx);
    AIVERSE_TEST_CHECK(fxAbs(proposal->center.z - 3_fx) < Real::fromRatio(1, 1000));
    AIVERSE_TEST_CHECK(plank.half.x == 2_fx && pose.position.z == 7_fx);
    const auto again = previewParallax(plank, pose, from, to, 12_fx);
    AIVERSE_TEST_CHECK(again && again->scale.bits() == proposal->scale.bits());
    to.verticalFov = Real::fromRatio(1, 6);
    auto narrow = previewParallax(plank, pose, from, to, 4_fx);
    // tan(30 degrees) / tan(45 degrees), allowing the Q16 turn quantisation.
    AIVERSE_TEST_CHECK(narrow && fxAbs(narrow->scale - Real::fromRatio(57735, 100000)) < Real::fromRatio(1, 1000));
    to = from;
    ParallaxLimits limits{1_fx, 8_fx, Real::fromRatio(1, 4), 2_fx};
    AIVERSE_TEST_CHECK(previewParallax(plank, pose, from, to, 1_fx, limits));
    AIVERSE_TEST_CHECK(previewParallax(plank, pose, from, to, 8_fx, limits));
    AIVERSE_TEST_CHECK(!previewParallax(plank, pose, from, to, 9_fx, limits));
    limits.maxScale = 1_fx;
    AIVERSE_TEST_CHECK(!previewParallax(plank, pose, from, to, 8_fx, limits));
    limits.minScale = 2_fx;
    AIVERSE_TEST_CHECK(!previewParallax(plank, pose, from, to, 4_fx, limits));
    AIVERSE_TEST_CHECK(!previewParallax(plank, {8, pose.position}, from, to, 4_fx));
    AIVERSE_TEST_CHECK(!previewParallax(plank, {7, {}}, from, to, 4_fx));
    AIVERSE_TEST_CHECK(!previewParallax(plank, pose, from, to, 0_fx));
    AIVERSE_TEST_CHECK(!previewParallax(plank, pose, from, to, 1001_fx));
    to.eye.z = kPhysCoordLimit - 4_fx;
    AIVERSE_TEST_CHECK(!previewParallax(plank, pose, from, to, 4_fx));
    to = from;
    to.verticalFov = Real::fromRatio(1, 2);
    AIVERSE_TEST_CHECK(!previewParallax(plank, pose, from, to, 4_fx));
#if AIVERSE_NUMERIC_FLOAT
    to.verticalFov = Real::fromDouble(std::numeric_limits<double>::quiet_NaN());
    AIVERSE_TEST_CHECK(!previewParallax(plank, pose, from, to, 4_fx));
#endif
    plank.half.x = kPhysMaxExtent;
    AIVERSE_TEST_CHECK(!previewParallax(plank, pose, from, from, 8_fx));
    plank.half.z = 4_fx;
    AIVERSE_TEST_CHECK(!previewParallax(plank, pose, from, from, 4_fx));
    std::cout << "PARALLAX scale, turn, depth, bounds, clipping, repeatability passed\n";
}
