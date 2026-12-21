#pragma once
#include "engine/mechanics/Polaris.h"
#include "engine/physics/Scene.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <stdexcept>

namespace aiverse::physics {

// Host-owned mapping rebuilt from live handles at the pre-step barrier.
// Use one Scene per gameplay World. Resolve handles again on restore.
struct PolarisBinding {
    Entity owner{};
    BodyHandle body = kNoBody;
    bool reverse = false;
    Real maxAcceleration{}; // magnetic m/s², 0 retains the authored force limit
};
inline lib::mechanics::polaris::Pole effectivePole(lib::mechanics::polaris::Pole pole, bool reverse) {
    using lib::mechanics::polaris::Pole;
    if (!reverse || pole == Pole::Passive) return pole;
    return pole == Pole::North ? Pole::South : Pole::North;
}
struct PolarisPass { uint64_t lastTick{}; bool applied{}; };
struct PolarisReport { size_t candidates{}, activePairs{}, impulses{}; };

inline SystemAccess polarisAccess() {
    return SystemAccess::named("polaris.pre_step").read<lib::mechanics::polaris::Magnet>()
        .writeResource<PolarisPass>().hasOrderedEffects().stage("physics");
}

// GPU-TWIN: exempt — native Scene queries, ECS validation and ordered Box3D commands.
// Pair arithmetic uses the CPU reference with its existing GpuPolaris RHI twin.
// SIMD: exempt — scattered owner lookups and serial native world mutation.
inline std::optional<PolarisReport> applyPolaris(aiverse::World& world, Scene& scene,
                                                uint64_t expectedTick, std::span<const PolarisBinding> bindings) {
    using namespace lib::mechanics::polaris;
    const auto* previous = world.resourceConst<PolarisPass>();
    if (!previous || expectedTick != scene.tick() || (previous->applied && expectedTick <= previous->lastTick)
        || bindings.size() > scene.bodyCount()) return {};

    struct Body { Magnet magnet; b3Vec3 position; bool dynamic; };
    std::map<BodyHandle,Body> bodies;
    std::set<uint64_t> owners;
    const auto finite = [](float x){ return std::isfinite(x) && std::abs(x) <= 100000.f; };
    for (const auto& link : bindings) {
        if (!world.alive(link.owner) || !scene.valid(link.body) || !owners.insert(link.owner.packed()).second) return {};
        const auto* m = world.tryGetConst<Magnet>(link.owner);
        if (!m || !valid(*m)) return {};
        const b3Vec3 pos = scene.position(link.body);
        if (!finite(pos.x) || !finite(pos.y) || !finite(pos.z)) return {};
        if (!(link.maxAcceleration >= 0_fx && link.maxAcceleration <= 10000_fx)) return {};
        Body body{*m,pos,scene.motion(link.body) == Motion::Dynamic};
        body.magnet.pole = effectivePole(m->pole,link.reverse);
        if (body.dynamic && link.maxAcceleration > 0_fx && bindings.size() > 1) {
            // Reserve equal headroom for every possible partner. The shared
            // kernel takes the lower force limit, preserving paired reactions.
            const double mass = b3Body_GetMass(scene.native(link.body));
            if (!std::isfinite(mass) || mass <= 0) return {};
            const double cap = (mass * link.maxAcceleration.toDouble()) / (bindings.size()-1);
            if (cap < 0.001) body.magnet.susceptibility = {};
            else if (cap < m->maxForceN.toDouble()) body.magnet.maxForceN = realFromDouble(cap);
        }
        if (!bodies.emplace(link.body,body).second) return {};
    }

    // Both endpoints must be returned by the existing non-sensor shape query.
    // Requiring mutual visibility also respects a query-disabled endpoint.
    std::map<std::pair<BodyHandle,BodyHandle>,unsigned> hits;
    constexpr size_t maxPairs = 65536;
    for (const auto& [id,body] : bodies) {
        if (body.magnet.susceptibility == 0_fx) continue;
        QueryFilter filter;
        filter.ignore = id;
        for (auto other : scene.overlapSphere(body.position,float(body.magnet.radiusM.toDouble()),filter)) {
            const auto found = bodies.find(other);
            if (found == bodies.end() || (!body.dynamic && !found->second.dynamic)) continue;
            hits[std::minmax(id,other)] |= id < other ? 1u : 2u;
            if (hits.size() > maxPairs) return {};
        }
    }

    // Scene::applyImpulse accepts dynamic endpoints and finite impulses up
    // to 1e7 per axis. The pair limit and minimum tick rate bound ours to 1e5.
    // Complete all validation and allocation before any irreversible call.
    struct Command { BodyHandle id; b3Vec3 impulse; };
    std::vector<Command> commands;
    PolarisReport report;
    for (const auto& [ids,seen] : hits) {
        if (seen != 3u) continue;
        ++report.candidates;
        const auto& a = bodies.at(ids.first);
        const auto& b = bodies.at(ids.second);
        const Vec3 delta{realFromDouble(double(b.position.x)-a.position.x),
                         realFromDouble(double(b.position.y)-a.position.y),
                         realFromDouble(double(b.position.z)-a.position.z)};
        const auto f = force(a.magnet,b.magnet,delta);
        const b3Vec3 j{float(f.x.toDouble()*scene.dt()),float(f.y.toDouble()*scene.dt()),float(f.z.toDouble()*scene.dt())};
        if (j.x == 0 && j.y == 0 && j.z == 0) continue;
        ++report.activePairs;
        if (a.dynamic) commands.push_back({ids.first,j});
        if (b.dynamic) commands.push_back({ids.second,{-j.x,-j.y,-j.z}});
    }
    *world.resource<PolarisPass>() = {expectedTick,true};
    for (const auto& command : commands) {
        if (!scene.applyImpulse(command.id,command.impulse))
            throw std::logic_error("POLARIS native body changed during the pre-step barrier");
    }
    report.impulses = commands.size();
    return report;
}
} // namespace aiverse::physics
