// Game-independent ECS reactive targets: hinged plates that react to instant hits by where
// they are struck (upper face: knocked down, outer edge: spin on the post, lower face: wobble),
// score by rings, and stand back up after a delay. Plus a station-held tool policy (pick up a
// handheld tool at its stand, put it back, auto-return when the holder leaves the zone) and a
// trigger gate that reuses the shared weapon ammo/reload/cadence components.
//
// Usable by any project (training grounds, carnival games, puzzle switches, tutorial ranges).
// Every value is Fixed and every system runs in the Simulation tick; presentation reads the
// component state (angles) and the per-tick ReactiveRangeSession::events.
//
// Frame: "range space" is any host frame in which targets face -Z (towards the firers) and
// +Y is up. The host converts its rays into this frame; obstruction (walls, backstop) is the
// host's job and enters as RangeStationInputComponent::maximumFraction.
#pragma once
#include "engine/mechanics/Namespace.h"
#include "engine/mechanics/EcsHitscanResolutionSystems.h"
#include "engine/mechanics/EcsTimedMechanics.h"
#include <algorithm>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace aiverse::lib::mechanics {

enum class ReactiveTargetPhase : uint8_t { Ready, Wobble, Spin, Falling, Down, Rising };
enum class ReactiveTargetReaction : uint8_t { None, Wobble, Spin, KnockDown };

struct ReactiveTargetComponent {
    // Shape (range space): bottom centre of the plate on its hinge; the plate is width x height,
    // thickness deep, facing -Z.
    Vec3 base{};
    Real width = Real::fromRatio(1, 2), height = Real::fromRatio(7, 10), thickness = Real::fromRatio(1, 40);
    Real bullHeight = Real::fromRatio(45, 100);   // ring centre above base
    Real ringWidth = Real::fromRatio(5, 100);     // 10 points inside the first ring, -1 per ring, at least 1
    Real knockHeight = Real::fromRatio(55, 100);  // fraction of height: hits above knock the plate down
    Real spinEdge = Real::fromRatio(70, 100);     // fraction of the half width: hits outside spin the plate
    uint32_t resetTicks = 180;                      // time lying down before it rises
    // Reaction tuning (radians, radians per second).
    Real fallAngle = Real::fromRatio(145, 100);   // ~83 degrees backwards
    Real fallImpulse = Real::fromRatio(25, 10), fallGravity = 14_fx;
    Real riseSpeed = Real::fromRatio(16, 10);
    Real wobbleImpulse = Real::fromRatio(18, 10), spinImpulse = 9_fx;
    Real springStiffness = 90_fx, springDamping = 7_fx;
    // State.
    ReactiveTargetPhase phase = ReactiveTargetPhase::Ready;
    Real pitch{}, pitchRate{};   // about the hinge (+X axis): positive falls away from the firers
    Real yaw{}, yawRate{};       // about the post (+Y axis)
    uint32_t phaseTick = 0;
    uint32_t hits = 0;
};

// One accepted (or refused) trigger pull this tick.
struct ReactiveShotEvent {
    uint32_t shotId = 0;
    Entity firer = kNullEntity;
    bool fired = false;            // a round left the weapon
    bool dry = false;              // trigger pulled with an empty magazine
    bool hit = false;              // a reactive target took it
    Entity target = kNullEntity;
    Vec3 point{};                  // range space
    Real localX{}, localY{};      // hit point on the plate: across from its centre, up from its base
    int32_t score = 0;
    ReactiveTargetReaction reaction = ReactiveTargetReaction::None;
};

struct ReactiveRangeSession {
    uint32_t shots = 0, hits = 0, knockdowns = 0;
    int32_t score = 0, lastScore = 0;
    uint32_t nextShotId = 1;
    std::vector<ReactiveShotEvent> events;   // this tick only (cleared at the start of each tick)
};

// Station-held tool (the weapon on its stand): pick up near the stand, put back with the same
// key, automatically returned when the holder leaves the zone. Zone is an XZ rectangle.
struct StationItemComponent {
    Vec3 stand{};
    Real pickupRadius = Real::fromRatio(15, 10);
    Vec2 zoneMin{}, zoneMax{};
    bool held = false;
};
enum class StationItemAction : uint8_t { None, PickedUp, PutBack, AutoReturned };

inline bool insideStationZone(const StationItemComponent& item, Vec3 holder) {
    return holder.x >= item.zoneMin.x && holder.x <= item.zoneMax.x &&
           holder.z >= item.zoneMin.y && holder.z <= item.zoneMax.y;
}
inline StationItemAction stepStationItem(StationItemComponent& item, Vec3 holder, bool usePressed) {
    if (item.held && !insideStationZone(item, holder)) { item.held = false; return StationItemAction::AutoReturned; }
    if (!usePressed) return StationItemAction::None;
    if (item.held) { item.held = false; return StationItemAction::PutBack; }
    const Vec3 d = holder - item.stand;
    const Vec2 flat{d.x, d.z};
    if (insideStationZone(item, holder) && flat.lengthSq() <= item.pickupRadius * item.pickupRadius) {
        item.held = true;
        return StationItemAction::PickedUp;
    }
    return StationItemAction::None;
}
// Shots only while the tool is held inside its zone: the rest of the world stays a walk.
inline bool stationFireAllowed(const StationItemComponent& item, Vec3 holder) {
    return item.held && insideStationZone(item, holder);
}

// Host input for one firer, written before each Simulation::step and consumed by it.
struct RangeStationInputComponent {
    Vec3 holder{};                 // feet position, range space
    Vec3 origin{}, delta{};        // shot ray (muzzle/eye to max distance), range space
    Real maximumFraction = 1_fx;  // host obstruction (wall/backstop hit) along delta
    bool use = false, trigger = false, reload = false;   // one-shot presses
    StationItemAction lastAction = StationItemAction::None;   // written by the system
};

inline int32_t reactiveTargetScore(const ReactiveTargetComponent& t, Real localX, Real localY) {
    if (t.ringWidth <= Real{}) return 1;
    const Real dy = localY - t.bullHeight;
    const Real d = fxSqrt(localX * localX + dy * dy);
    const int64_t ring = (d / t.ringWidth).toInt();
    return int32_t(std::max<int64_t>(1, 10 - ring));
}
inline bool reactiveTargetHittable(const ReactiveTargetComponent& t) {
    return t.phase == ReactiveTargetPhase::Ready || t.phase == ReactiveTargetPhase::Wobble ||
           (t.phase == ReactiveTargetPhase::Spin && fxAbs(t.yaw) < Real::fromRatio(35, 100));
}
// Upright plate box (a spinning plate is only hittable while nearly square to the line).
inline world::Bounds reactiveTargetBounds(const ReactiveTargetComponent& t) {
    const Real hw = t.width / 2, ht = t.thickness / 2;
    return {{t.base.x - hw, t.base.y, t.base.z - ht}, {t.base.x + hw, t.base.y + t.height, t.base.z + ht}};
}

// Applies one hit at plate-local (x across, y up). Returns the reaction.
inline ReactiveTargetReaction applyReactiveHit(ReactiveTargetComponent& t, Real localX, Real localY, uint32_t tick) {
    ++t.hits;
    const Real halfWidth = t.width / 2;
    if (fxAbs(localX) >= halfWidth * t.spinEdge) {
        t.yawRate += localX > Real{} ? -t.spinImpulse : t.spinImpulse;   // struck on the right edge: turns away to the left
        if (t.phase == ReactiveTargetPhase::Ready || t.phase == ReactiveTargetPhase::Wobble) t.phase = ReactiveTargetPhase::Spin;
        t.phaseTick = tick;
        return ReactiveTargetReaction::Spin;
    }
    if (localY >= t.height * t.knockHeight) {
        t.phase = ReactiveTargetPhase::Falling;
        t.pitchRate = fxMax(t.pitchRate, Real{}) + t.fallImpulse;
        t.yaw = Real{}; t.yawRate = Real{};
        t.phaseTick = tick;
        return ReactiveTargetReaction::KnockDown;
    }
    t.pitchRate += t.wobbleImpulse;
    if (t.phase == ReactiveTargetPhase::Ready) t.phase = ReactiveTargetPhase::Wobble;
    t.phaseTick = tick;
    return ReactiveTargetReaction::Wobble;
}

// One fixed tick of target motion.
inline void stepReactiveTarget(ReactiveTargetComponent& t, uint32_t tick, Real dt) {
    const Real settle = Real::fromRatio(1, 100);
    auto spring = [&](Real& angle, Real& rate) {
        rate += (-(angle * t.springStiffness) - rate * t.springDamping) * dt;
        angle += rate * dt;
        return fxAbs(angle) < settle && fxAbs(rate) < settle * 4;
    };
    switch (t.phase) {
    case ReactiveTargetPhase::Ready: break;
    case ReactiveTargetPhase::Wobble: {
        const bool pitchRest = spring(t.pitch, t.pitchRate);
        if (pitchRest) { t.pitch = t.pitchRate = Real{}; t.phase = ReactiveTargetPhase::Ready; }
        break;
    }
    case ReactiveTargetPhase::Spin: {
        const bool yawRest = spring(t.yaw, t.yawRate);
        const bool pitchRest = spring(t.pitch, t.pitchRate);
        if (yawRest && pitchRest) {
            t.yaw = t.yawRate = t.pitch = t.pitchRate = Real{};
            t.phase = ReactiveTargetPhase::Ready;
        }
        break;
    }
    case ReactiveTargetPhase::Falling:
        t.pitchRate += t.fallGravity * dt;
        t.pitch += t.pitchRate * dt;
        if (t.pitch >= t.fallAngle) {
            t.pitch = t.fallAngle; t.pitchRate = Real{};
            t.phase = ReactiveTargetPhase::Down; t.phaseTick = tick;
        }
        break;
    case ReactiveTargetPhase::Down:
        if (tick - t.phaseTick >= t.resetTicks) { t.phase = ReactiveTargetPhase::Rising; t.phaseTick = tick; }
        break;
    case ReactiveTargetPhase::Rising:
        t.pitch -= t.riseSpeed * dt;
        if (t.pitch <= Real{}) {
            t.pitch = t.pitchRate = Real{};
            t.phase = ReactiveTargetPhase::Ready; t.phaseTick = tick;
        }
        break;
    }
}

// Snapshot of hittable targets used as the hitscan candidate range (rebuilt each tick).
struct ReactiveTargetCandidate { Entity entity = kNullEntity; world::Bounds box{}; };
struct ReactiveTargetCandidates { std::vector<ReactiveTargetCandidate> items; };

// Registers, in order: station/trigger gate (reuses WeaponState/WeaponReload accounting),
// shared weapon reload, candidate snapshot, shared hitscan resolution, target motion.
// Firers: RangeStationInputComponent + StationItemComponent + WeaponStateComponent +
// WeaponReloadComponent (+ WeaponParametersComponent::fireInterval for cadence, optional).
inline void addReactiveRangeSystems(Simulation& sim, const std::string& prefix) {
    sim.world().setResource<ReactiveRangeSession>();
    sim.world().setResource<ReactiveTargetCandidates>();
    sim.addSystem(SystemAccess::named(prefix + ".gate")
        .write<RangeStationInputComponent, StationItemComponent, WeaponStateComponent,
               WeaponReloadComponent, HitscanIntentComponent>()
        .read<WeaponParametersComponent>().writeResource<ReactiveRangeSession>()
        .changesStructure().hasOrderedEffects(), [](Simulation& current) {
        World& world = current.world();
        auto* session = world.resource<ReactiveRangeSession>();
        if (!session) return;
        session->events.clear();
        auto* inputs = world.prepareExistingWrite<RangeStationInputComponent>();
        if (!inputs) return;
        const uint32_t tick = current.tick();
        for (size_t i = 0; i < inputs->size(); ++i) {
            const Entity firer = inputs->entityAt(i);
            if (!world.alive(firer)) continue;
            auto& in = inputs->dataAt(i);
            const bool use = in.use, trigger = in.trigger, reload = in.reload;
            in.use = in.trigger = in.reload = false;
            auto* item = world.tryGet<StationItemComponent>(firer);
            auto* weapon = world.tryGet<WeaponStateComponent>(firer);
            auto* magazine = world.tryGet<WeaponReloadComponent>(firer);
            in.lastAction = item ? stepStationItem(*item, in.holder, use) : StationItemAction::None;
            if (!item || !weapon) continue;
            const bool allowed = stationFireAllowed(*item, in.holder);
            if (magazine) stepWeaponReload(*weapon, *magazine, tick, allowed && reload);
            if (!trigger || !allowed) continue;
            const bool reloading = magazine && magazine->finishesAt != 0;
            if (reloading || tick < weapon->nextFireTick) continue;
            ReactiveShotEvent event;
            event.firer = firer;
            if (weapon->ammo <= 0) { event.dry = true; session->events.push_back(event); continue; }
            const auto* params = world.tryGetConst<WeaponParametersComponent>(firer);
            commitAcceptedShot(weapon->ammo, weapon->nextFireTick, tick, params ? params->fireInterval : 1u, &session->shots);
            event.fired = true;
            event.shotId = session->nextShotId++;
            session->events.push_back(event);
            HitscanIntentComponent intent;
            intent.origin = in.origin; intent.delta = in.delta;
            intent.maximumFraction = fxClamp(in.maximumFraction, Real{}, 1_fx);
            intent.shotId = event.shotId; intent.requested = true;
            if (auto* existing = world.tryGet<HitscanIntentComponent>(firer)) *existing = intent;
            else world.add<HitscanIntentComponent>(firer, intent);
        }
    });
    sim.addSystem(SystemAccess::named(prefix + ".candidates")
        .read<ReactiveTargetComponent>().writeResource<ReactiveTargetCandidates>(), [](Simulation& current) {
        World& world = current.world();
        auto* cache = world.resource<ReactiveTargetCandidates>();
        if (!cache) return;
        cache->items.clear();
        world.eachExistingConst<ReactiveTargetComponent>([&](Entity e, const ReactiveTargetComponent& t) {
            if (world.alive(e) && reactiveTargetHittable(t)) cache->items.push_back({e, reactiveTargetBounds(t)});
        });
    });
    addHitscanResolutionSystem(sim, prefix + ".hitscan",
        [](Simulation& current, Entity, const HitscanIntentComponent&) -> const std::vector<ReactiveTargetCandidate>& {
            return current.world().resourceConst<ReactiveTargetCandidates>()->items;
        },
        [](Simulation&, Entity, const ReactiveTargetCandidate&) { return true; },
        [](Simulation&, const ReactiveTargetCandidate& c) { return c.box; },
        [](Simulation&, const ReactiveTargetCandidate& c) { return c.entity; },
        [](Simulation& current, const HitscanResolvedEvent& hit) {
            World& world = current.world();
            auto* target = world.tryGet<ReactiveTargetComponent>(hit.target);
            auto* session = world.resource<ReactiveRangeSession>();
            if (!target || !session) return;
            const Real localX = hit.point.x - target->base.x, localY = hit.point.y - target->base.y;
            const int32_t score = reactiveTargetScore(*target, localX, localY);
            const auto reaction = applyReactiveHit(*target, localX, localY, current.tick());
            ++session->hits;
            session->score += score; session->lastScore = score;
            if (reaction == ReactiveTargetReaction::KnockDown) ++session->knockdowns;
            for (auto& e : session->events)
                if (e.shotId == hit.shotId) {
                    e.hit = true; e.target = hit.target; e.point = hit.point;
                    e.localX = localX; e.localY = localY; e.score = score; e.reaction = reaction;
                }
        }, SystemAccess{}.readResource<ReactiveTargetCandidates>()
            .write<ReactiveTargetComponent>().writeResource<ReactiveRangeSession>());
    sim.addSystem(SystemAccess::named(prefix + ".targets").write<ReactiveTargetComponent>(), [](Simulation& current) {
        World& world = current.world();
        auto* targets = world.prepareExistingWrite<ReactiveTargetComponent>();
        if (!targets) return;
        const Real dt = Real::fromRatio(1, int64_t(std::max<uint32_t>(1, current.config().tickRate)));
        for (size_t i = 0; i < targets->size(); ++i)
            if (world.alive(targets->entityAt(i))) stepReactiveTarget(targets->dataAt(i), current.tick(), dt);
    });
}

// Deterministic spread in [-1, 1] x [-1, 1] for a shot id (no RNG stream is consumed).
inline Vec2 reactiveShotSpread(uint32_t shotId, uint64_t seed) {
    uint64_t x = seed ^ (uint64_t(shotId) * 0x9E3779B97F4A7C15ull);
    x ^= x >> 31; x *= 0xBF58476D1CE4E5B9ull; x ^= x >> 29; x *= 0x94D049BB133111EBull; x ^= x >> 32;
    const auto unit = [](uint32_t v) { return fromQ16(int64_t(v % 131073u) - 65536); };
    return {unit(uint32_t(x)), unit(uint32_t(x >> 32))};
}

} // namespace aiverse::lib::mechanics
