#pragma once
#include "aiverselib/world/CircuitDevices.h"
#include "engine/destruction/Adapters.h"
#include "engine/world/ResonanceLinks.h"

namespace aiverse::lib::mechanics::resonance {

// On the CIRCUIT switch so deletion of the structural target can still
// release the switch. One receiver drives one dedicated switch.
struct Receiver {
    Entity member{};
    Resonator body{};
    int64_t damage{};
    Real level{};
    uint32_t lastTick = UINT32_MAX;
};
struct Pulse {
    uint32_t tick{};
    Entity source{};
    Drive drive{};
    Real retention = 1_fx;
    uint32_t hopLimit = 1;
};

inline auto receiverAccess() {
    return SystemAccess::named("resonance.receiver").include(linkAccess())
        .read<circuit::Node,destruction::Root,destruction::Chunk,destruction::Destructible>()
        .write<Receiver,circuit::Switch,destruction::DamageInbox>().hasOrderedEffects().stage("circuit.input");
}

// GPU-TWIN: exempt — tick validation and delivery to the ordered owner inboxes.
// SIMD: exempt — single channel dispatch. Propagation and envelope reuse the shared kernels.
inline std::optional<Response> stepReceiver(World& world, Entity channel, uint32_t confirmed, const Pulse& p) {
    const auto* r = world.tryGetConst<Receiver>(channel);
    const auto* sw = world.tryGetConst<circuit::Switch>(channel);
    if (!r || !sw || !sw->enabled || !world.has<circuit::Node>(sw->node) ||
        confirmed == UINT32_MAX || p.tick != confirmed ||
        (r->lastTick != UINT32_MAX && confirmed <= r->lastTick) ||
        !valid(p.drive,r->body,r->level) || !(p.retention >= 0_fx && p.retention <= 1_fx) ||
        p.hopLimit > fracture::kMaxMembers || r->damage < 0 || r->damage > destruction::kMaxHealth) return {};
    const auto attached = [&](Entity e) {
        const auto* member = world.tryGetConst<fracture::Member>(e);
        const auto* chunk = world.tryGetConst<destruction::Chunk>(e);
        return member && !member->broken && !member->detached &&
            (!chunk || (!chunk->dormant && chunk->health > 0 && world.has<destruction::Destructible>(chunk->owner)));
    };
    Drive local;
    const bool live = attached(r->member);
    if (live && attached(p.source) && p.drive.intensity > 0_fx) {
        const auto arrivals = propagate(world,p.source,p.drive,p.retention,p.hopLimit);
        if (!arrivals) return {};
        for (const auto& arrival : *arrivals)
            if (arrival.member == r->member) { local = arrival.drive; break; }
    }
    const auto response = live ? advance(local,r->body,r->level) : Response{};
    const bool high = response.level >= r->body.threshold;
    if (response.crossed && r->damage) {
        const auto root = destruction::root(world);
        if (!world.has<destruction::DamageInbox>(root) || !world.has<destruction::Chunk>(r->member) ||
            !destruction::applyDamage(world,{destruction::allocateDamageKey(world),r->member,r->damage})) return {};
    }
    // No structural changes between switch validation and delivery.
    circuit::setSwitch(world,channel,high);
    auto& next = world.get<Receiver>(channel);
    next.level = response.level;
    next.lastTick = confirmed;
    return response;
}
} // namespace aiverse::lib::mechanics::resonance
