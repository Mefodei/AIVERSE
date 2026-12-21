#pragma once
#include "engine/mechanics/Resonance.h"
#include "engine/world/FractureEcs.h"
#include "engine/core/Graphs.h"

namespace aiverse::lib::mechanics::resonance {

struct Arrival {
    Entity member{};
    Drive drive{};
    uint32_t hops{};
};

inline auto linkAccess() {
    return SystemAccess::named("resonance.links").read<fracture::Member>().read<fracture::Bond>();
}

// One source pulse after fracture.support. No cached graph or writes to structural state.
// GPU-TWIN: exempt — endpoint validation, existing lib::bfs and event ordering are orchestration.
// SIMD: exempt — parent-dependent propagation with scattered ECS lookups. Each edge has a GpuResonance twin.
inline std::optional<std::vector<Arrival>> propagate(const World& world, Entity source, Drive drive,
                                                     Real retention, uint32_t hopLimit) {
    using namespace fracture;
    if (!valid(drive,Resonator{},{}) || !(retention >= 0_fx && retention <= 1_fx)
        || hopLimit > kMaxMembers || world.countExisting<Member>() > kMaxMembers
        || world.countExisting<Bond>() > kMaxBonds) return {};
    std::map<uint64_t,size_t> indices;
    world.eachExistingConst<Member>([&](Entity e,const Member& m) {
        if (world.alive(e) && !m.broken && !m.detached) indices.emplace(e.packed(),0);
    });
    if (!indices.contains(source.packed())) return {};
    std::vector<Entity> entities;
    for (auto& [id,index] : indices) {
        index = entities.size();
        entities.push_back(Entity::fromPacked(id));
    }
    const size_t n = entities.size(), root = indices.at(source.packed());
    // Parallel intact links do not multiply a pulse. Strongest remaining
    // fraction wins, independently of ECS insertion order.
    std::vector<std::map<size_t,Real>> coupling(n);
    world.eachExistingConst<Bond>([&](Entity e,const Bond& b) {
        if (!world.alive(e) || !validBond(b)) return;
        const auto a = indices.find(b.first.packed()), z = indices.find(b.second.packed());
        if (a == indices.end() || z == indices.end()) return;
        const Real integrity = Real::fromRatio(b.strength-b.damage,b.strength);
        if (integrity <= 0_fx) return;
        auto& current = coupling[a->second][z->second];
        current = fxMax(current,integrity);
        coupling[z->second][a->second] = current;
    });
    Graph graph(n);
    for (size_t i=0; i<n; ++i)
        for (const auto& entry : coupling[i]) graph[i].push_back(entry.first);
    const auto route = lib::bfs(graph,root);
    if (!route) return {};
    std::vector<uint32_t> children(n);
    std::vector<std::vector<size_t>> levels(std::min<size_t>(hopLimit+1,n));
    for (size_t i=0; i<n; ++i) {
        const size_t depth = route->distance[i];
        if (depth >= levels.size()) continue;
        levels[depth].push_back(i);
        if (i != root) ++children[route->parent[i]];
    }

    std::vector<Real> energy(n);
    energy[root] = drive.intensity;
    std::vector<Arrival> out;
    for (const auto& layer : levels) for (const size_t i : layer) {
        if (i != root) {
            const size_t parent = route->parent[i];
            energy[i] = transmit(BasicLink<Real>{energy[parent],retention,coupling[i].at(parent),children[parent]});
        }
        const Real local = energy[i] / Real::fromInt(1+children[i]);
        if (local > 0_fx) out.push_back({entities[i],{drive.frequencyHz,local},uint32_t(route->distance[i])});
    }
    return out;
}
} // namespace aiverse::lib::mechanics::resonance
