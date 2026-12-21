#pragma once
#include "aiverselib/world/CircuitDevices.h"
#include "engine/physics/PolarisBox3D.h"
#include <array>

namespace aiverse::lib::mechanics::polaris {

// Runtime identity for one controlled pair per Scene, rebuilt with the Scene.
struct Grip {
    Entity arm{}, part{}, joint{};
    physics::BodyHandle armBody{}, partBody{};
};
struct Actuator {
    physics::PolarisBinding arm{}, part{};
    Entity power{}, reverse{};
    Real captureM{}; // zero disables gripping
};
inline auto actuatorAccess() {
    return physics::polarisAccess().read<circuit::Device,circuit::Node>().writeResource<Grip>();
}

// GPU-TWIN: exempt — ordered CIRCUIT admission, impulse and joint dispatch.
// SIMD: exempt — a single actuator with generation-checked owner lookups.
inline std::optional<physics::PolarisReport> stepActuator(World& world, physics::Scene& scene,
                                                         uint32_t confirmed, Actuator input) {
    const auto* grip = world.resourceConst<Grip>();
    if (!grip || confirmed == UINT32_MAX || scene.tick() != confirmed) return {};
    auto signal = [&](Entity e) -> std::optional<bool> {
        const auto* d = world.tryGetConst<circuit::Device>(e);
        if (!d || !d->enabled || !d->valid || d->sampledTick != confirmed) return {};
        const auto* node = world.tryGetConst<circuit::Node>(d->node);
        if (!node || !node->enabled || node->sampledTick != confirmed) return {};
        return d->active;
    };
    const auto reverse = input.reverse.valid() ? signal(input.reverse) : std::optional<bool>(false);
    auto& arm = input.arm;
    auto& part = input.part;
    const auto capture = input.captureM;
    const auto* a = world.tryGetConst<Magnet>(arm.owner);
    const auto* b = world.tryGetConst<Magnet>(part.owner);
    const bool live = signal(input.power).value_or(false) && reverse && a && b && valid(*a) && valid(*b)
        && arm.maxAcceleration >= 0_fx && arm.maxAcceleration <= 10000_fx
        && part.maxAcceleration >= 0_fx && part.maxAcceleration <= 10000_fx
        && arm.owner != part.owner && arm.body != part.body && scene.valid(arm.body) && scene.valid(part.body)
        && scene.motion(part.body) == physics::Motion::Dynamic && capture >= 0_fx && capture <= 10000_fx;
    arm.reverse = reverse.value_or(false);
    part.reverse = false;
    const std::array pair{arm,part};
    auto report = physics::applyPolaris(world,scene,confirmed,std::span(pair).first(live ? 2 : 0));
    if (!report) return {};
    const bool hold = live && report->activePairs && capture > 0_fx
        && physics::effectivePole(a->pole,arm.reverse) != b->pole
        && b3Distance(scene.position(arm.body),scene.position(part.body)) <= capture.toDouble();
    auto next = *grip;
    if (!hold || grip->arm != arm.owner || grip->part != part.owner ||
        grip->armBody != arm.body || grip->partBody != part.body || !scene.ecs().alive(grip->joint)) {
        if (grip->joint.valid()) scene.releaseFixed(grip->joint);
        next = {};
        if (hold) next = {arm.owner,part.owner,scene.attachFixed(arm.body,part.body),arm.body,part.body};
    }
    *world.resource<Grip>() = next;
    return report;
}
} // namespace aiverse::lib::mechanics::polaris
