// Save states of the unit module (Simulation::serialize): every component pool in dense order and the dynamic
// part of GameState, field by field (engine/core/Archive.h). Rules, triggers, the planet surface and derived
// pathing caches come from setup on the loading side. Format rule: append fields at the end of a type's list
// and bump kSaveVersion in Simulation.cpp; a component type missing from kPools makes saving fail loudly.
#include "engine/game/MapZone.h"
#include "TriggerArchive.h"
#include "Save.h"
#include "Internal.h"
#include "ComputerPlayer.h"
#include "PlanetSurfaceState.h"
#include "../vehicles/Vehicles.h"
#include <algorithm>

namespace aiverse {
inline void io(Archive& a, Transform& x) { a(x.pos, x.prevPos, x.yaw); }
inline void io(Archive& a, Owner& x) { a(x.player); }
}

namespace aiverse::game {

// gameplay data written by game code (ECS-only E4.2, save version 18)
void io(Archive& a, SpeedModifier& x) { a(x.add, x.mul); }
void io(Archive& a, SendGate& x) { a(x.refuseIncoming, x.refuseOutgoing); }
void io(Archive& a, DamageTaken& x) { a(x.mul); }
void io(Archive& a, DefeatGuard& x) { a(x.on); }
void io(Archive& a, GarrisonGrowthMod& x) { a(x.rate, x.cap); }
void io(Archive& a, UpgradeModifier& x) { a(x.cost, x.time, x.replaceType, x.refuse); }
bool usesGameplayData(const World& w) {
    return w.countExisting<SpeedModifier>() || w.countExisting<SendGate>() || w.countExisting<DamageTaken>() ||
           w.countExisting<DefeatGuard>() || w.countExisting<GarrisonGrowthMod>() || w.countExisting<UpgradeModifier>();
}
void io(Archive& a, Unit& x) { a(x.type, x.hp, x.flags, x.lastAttacker, x.facing, x.energy, x.lastHitBy); }
void io(Archive& a, Order& x) {
    a(x.type, x.target, x.point, x.point2, x.param, x.state, x.timer, x.flow);
    if (a.formatVersion >= 16) a(x.remembered);   // order on a fog-memory target
    else if (!a.writing()) x.remembered = false;
}
void io(Archive& a, Orders& x) { a(x.queue); }
void io(Archive& a, Mobile& x) { a(x.path, x.pathPos, x.goal, x.moving, x.goalRadius, x.stuck, x.roadPath, x.vel, x.yieldHome, x.yieldUntil, x.yielded, x.flow, x.flowRadius, x.flowStuck,
                                      x.flowGoalCell, x.flowArea, x.flowNear, x.flowArrived);
                                  if (a.formatVersion >= 14) a(x.pathWait, x.pathWaitTick, x.pathWaitNodes, x.pathWaitPriority, x.pathWaitSoft, x.pathWaitClear);   // async paths
                                  if (a.formatVersion >= 17) a(x.plan, x.planTick); }   // pipelined avoidance
void io(Archive& a, Combat& x) { a(x.cooldown, x.target, x.acquireTimer, x.autoTarget, x.chargeTarget, x.chargeStart, x.slotTarget, x.slot, x.slotTick, x.slotPos); }
void io(Archive& a, Cargo& x) { a(x.res, x.amount, x.lastNode, x.lastPos, x.field); }
void io(Archive& a, ProdItem& x) { a(x.item, x.progress, x.paid, x.upgrade); }
void io(Archive& a, Production& x) { a(x.queue, x.rally, x.hasRally, x.rallyTarget, x.ready, x.charges, x.chargeTimer); }
void io(Archive& a, Construction& x) { a(x.progress, x.paid, x.builder, x.selfBuild); }
void io(Archive& a, ResourceStock& x) { a(x.res, x.amount, x.infinite); }
void io(Archive& a, Extractor& x) { a(x.nodeType, x.remaining); }
void io(Archive& a, Footprint& x) { a(x.x, x.y, x.w, x.h); }
void io(Archive& a, Garrison& x) { a(x.count, x.growth, x.damageAcc, x.pendingOut, x.lost, x.pendingGroup, x.pendingTarget); }
void io(Archive& a, Projectile& x) {
    a(x.target, x.source, x.aim, x.speed, x.damage, x.splash, x.damageType, x.owner, x.layers, x.effList, x.effIndex, x.onHit,
      x.onHitChance, x.sourceType, x.start, x.travel, x.total, x.scale);
    if (a.formatVersion >= 5) a(x.weapon, x.program);
}
void io(Archive& a, Hero& x) { a(x.level, x.xp, x.points); for (auto& k : x.skill) io(a, k); }   // skills: save version 4
void io(Archive& a, Transit& x) { a(x.from, x.to, x.depart, x.arrive, x.fromWorld, x.toWorld, x.arrival); }
void io(Archive& a, Squad& x) { a(x.reinforceTimer, x.reinforcing); }
void io(Archive& a, Buff& x) { a(x.stat, x.add, x.mul, x.until, x.sourceType); }
void io(Archive& a, Buffs& x) { a(x.list, x.stunUntil); }
void io(Archive& a, AbilityState& x) { a(x.readyAt, x.charges, x.chargeAt, x.init, x.busyUntil); }
void io(Archive& a, StatusInst& x) {
    a(x.def, x.owner, x.source, x.sourceType, x.until, x.nextTick, x.stacks, x.shield, x.acc, x.link, x.revertType, x.revertOwner, x.revertsOwner, x.capturedBy);
    if (a.formatVersion >= 8) a(x.spent, x.group);
}
void io(Archive& a, Statuses& x) { a(x.list, x.flags); }
void io(Archive& a, Area& x) {
    a(x.caster, x.sourceType, x.effList, x.effIndex, x.fireAt, x.nextAt, x.endAt, x.radius, x.triggers, x.touched, x.dir, x.dest, x.lane, x.lanePos,
      x.laneReverse, x.follow, x.scale);
    if (a.formatVersion >= 7) a(x.goal, x.arrived, x.deaths);   // skill objects
    if (a.formatVersion >= 8) a(x.spent);
}
void io(Archive& a, Transfer& x) { a(x.from, x.to, x.owner, x.toGrab, x.collected, x.acc, x.grabLeft, x.grabVel, x.wait, x.fillLeft, x.fillVel); }
void io(Archive& a, Pulled& x) { a(x.target, x.start, x.dist, x.way, x.vel, x.accel, x.minVel, x.maxVel, x.done); }
void io(Archive& a, Channel& x) { a(x.payload, x.target, x.point, x.startPos, x.nextAt, x.endAt, x.ability, x.interval); }
void io(Archive& a, GroupTag& x) { a(x.id, x.from, x.to); }
void io(Archive& a, Capture& x) { a(x.progress, x.team); }
void io(Archive& a, Guard& x) { a(x.home, x.leash, x.returning, x.nextWander); }
void io(Archive& a, Summon& x) { a(x.expire, x.summonerType, x.summoner); }
void io(Archive& a, Needs& x) { a(x.hunger, x.sleep, x.happiness, x.payTimer, x.unhappyTime, x.leaving); }
void io(Archive& a, Possessed& x) { a(x.dir, x.target, x.fire, x.lastTick); }
void io(Archive& a, PortalState& x) { a(x.timer); }
void io(Archive& a, AutoTrainState& x) { a(x.timer); }
void io(Archive& a, ClaimState& x) { a(x.acc); }
void io(Archive& a, Advancer& x) { a(x.unused); }
void io(Archive& a, Inventory& x) { a(x.have, x.incoming, x.reserved); }
void io(Archive& a, Workshop& x) { a(x.progress, x.running); }
void io(Archive& a, Carrier& x) { a(x.from, x.to, x.res, x.amount, x.loaded); }
void io(Archive& a, Lane& x) { a(x.a, x.b, x.offset, x.points); }
void io(Archive& a, LaneWalker& x) { a(x.lane, x.pos, x.reverse); }
// agent-mech
void io(Archive& a, Stance& x) { a(x.mode, x.home, x.homeSet); }
void io(Archive& a, Retreating& x) { a(x.to, x.point); }
void io(Archive& a, Transport& x) { a(x.cargo, x.used, x.unloadAt, x.unloading, x.unloadAtPoint, x.nextUnload); }
void io(Archive& a, Boarded& x) { a(x.carrier, x.fires); }
void io(Archive& a, Veteran& x) { a(x.level, x.xp, x.lastHit); }
void io(Archive& a, RallyPath& x) { a(x.points); }
void io(Archive& a, Shield& x) { a(x.value, x.lastHit); }   // regenerating shields
void io(Archive& a, Eater& x) { a(x.kills); }               // originals (sandworm)
void io(Archive& a, Weathering& x) { a(x.bare); }                 // fidelity (foundations)
void io(Archive& a, TrapState& x) { a(x.charges, x.readyAt); }    // fidelity traps
void io(Archive& a, TeleportBack& x) { a(x.home, x.at, x.caster); }   // fidelity group teleports
void io(Archive& a, Formation& x) { a(x.group, x.shape, x.offset); }
void io(Archive& a, BridgeLaid& x) { a(x.laid, x.cells); }
void io(Archive& a, Ammo& x) { a(x.left, x.init); }
void io(Archive& a, Merging& x) { a(x.partner); }
void io(Archive& a, Trader& x) { a(x.home, x.dest, x.loaded); }
void io(Archive& a, ItemBag& x) { a(x.items, x.charges); }
void io(Archive& a, GroundItem& x) { a(x.pos, x.item, x.charges); }
void io(Archive& a, MechState::Objective& x) { a(x.id, x.text, x.state, x.player, x.primary); }
void io(Archive& a, MechState::Dialog& x) { a(x.speaker, x.portrait, x.voice, x.text, x.duration); }
void io(Archive& a, Bounty& x) { a(x.pos, x.target, x.player, x.res, x.reward); }
void io(Archive& a, RoundUnit& x) { a(x.owner, x.type, x.pos); }
// Decks and alliance requests are SideDeck / SideAllyRequests components (ECS-only E1.5); the stream keeps the former slot-ordered list.
void ioMech(Archive& a, World& w, MechState& x) {
    auto decks = gatherSides(w, &SideDeck::abilities);
    auto allyRequest = gatherSides(w, &SideAllyRequests::to);
    a(x.prices, x.groundItems, decks, allyRequest, x.cyclePhase, x.nextGroup, x.objectives, x.dialogs, x.nextMission, x.missionResult,
      x.cover, x.bounties, x.roundPhase, x.roundIndex, x.phaseEnd, x.roundSnapshot, x.beltRes, x.beltAmt, x.beltProg, x.beltPlan, x.turnPlayer, x.turnIndex, x.turnStart);
    if (!a.writing() && a.ok() && (!scatterSides(w, std::move(decks), &SideDeck::abilities) ||
                                   !scatterSides(w, std::move(allyRequest), &SideAllyRequests::to))) a.fail();
}
void io(Archive& a, Suppression& x) { a(x.value); }
void io(Archive& a, Belt& x) { a(x.dir); }
void io(Archive& a, TurnBudget& x) { a(x.move, x.shots, x.lastPos, x.turn); }
void io(Archive& a, Altitude& x) { a(x.target, x.y); }
void io(Archive& a, Crafter& x) { a(x.in, x.out, x.timer, x.outTimer); }
void io(Archive& a, Morale& x) { a(x.value, x.fatigue, x.run, x.lastPos, x.chargeTick, x.lastCharge, x.lastFire, x.state, x.init, x.outOfSupply); }
void io(Archive& a, Turret& x) { a(x.dir, x.init); }
void io(Archive& a, GrowState& x) { a(x.timer); }
// state
void io(Archive& a, TypeMods& x) { a(x.add, x.mul); }
void io(Archive& a, PlayerEconomy::DeadHero& x) { a(x.type, x.level, x.xp); for (auto& k : x.skill) io(a, k); }
void io(Archive& a, ResurfaceQueue::Entry& x) { a(x.type, x.owner, x.at); }
void io(Archive& a, PlayerEconomy& x) {
    a(x.stock, x.cap, x.income, x.capProvided, x.capUsed, x.disabledTags, x.productionMult, x.supplyUsed, x.supplyCap, x.typeCount, x.typeCountAll,
      x.researched, x.researching, x.mods, x.gatherMult, x.regions, x.faction, x.typeDisabled, x.statuses, x.statusFlags);
    a(x.heroesMade, x.deadHeroes);   // originals heroes (save version 4: were hashed but not saved)
}
void io(Archive& a, MapZone& x) {
    auto& b = x.bounds;
    a(x.slot, x.name, b.x, b.z, b.w, b.h);
}
void io(Archive& a, MapRegion& x) { a(x.slot, x.owner, x.name, x.adjacent, x.center); }
void io(Archive& a, WaveDef& x) { a(x.tick, x.player, x.spawn, x.at, x.spread, x.every, x.growth, x.repeats, x.done, x.route); }
void io(Archive& a, MapWave& x) { a(x.slot, x.definition); }
void io(Archive& a, RoomZone& x) { a(x.type, x.owner, x.cells, x.center); }
void io(Archive& a, PlayerAbilityState& x) {
    a(x.readyAt, x.charges, x.rearm, x.owned, x.level, x.stolenUntil, x.pendingAt, x.pendingPoint, x.pendingTarget, x.nextAuto);
    if (a.formatVersion >= 8) a(x.slot);   // loadout slot
}
void io(Archive& a, VictoryRules& x) { a(x.mode, x.tickets, x.ticketDrain, x.surviveSeconds, x.keyLoses, x.share); }
void io(Archive& a, ScriptData& x) { a(x.blob, x.hash); x.serial = 0; }   // scripting: game.data (serial: VM-side only)
void io(Archive& a, ScriptStats::Entry& x) { a(x.stat, x.base); }   // scripting: game.set_stat_base
void io(Archive& a, ScriptStats& x) { a(x.list); }
void io(Archive& a, ScriptTimer& x) { a(x.tick, x.seq, x.fn, x.arg); }   // scripting (Script.h)
// GPU-TWIN: exempt — archive I/O. SIMD: exempt — ordered, sparse seat records.
// The Lua stream has always stored one flat vector including an unused slot zero.
// Native-only rules first persist it in v19. Older native saves had no deadlines.
static void ioCooldowns(Archive& a, World& w) {
    const auto& seats = w.resourceConst<PlayerRoster>()->bySlot;
    const size_t count = scriptCommands(w).size();
    const size_t size = (seats.size() + 1) * count;
    const auto rows = w.countExisting<ScriptCooldowns>();
    if (a.writing() && rows && (rows != seats.size() || !count)) { a.fail(); return; }
    const auto n = a.count(rows ? size : 0, sizeof(uint32_t));
    if (!a.ok() || (n && n != size)) { a.fail(); return; }
    if (!a.writing()) w.pool<ScriptCooldowns>().clear();
    if (!n) return;
    for (size_t i = 0; i < count; ++i) {
        uint32_t zero = 0;
        a(zero);
        if (zero || !a.ok()) { a.fail(); return; }
    }
    for (Entity seat : seats) {
        if (a.writing()) {
            const auto* row = w.tryGetConst<ScriptCooldowns>(seat);
            if (!row || row->ready.size() != count) { a.fail(); return; }
            for (size_t i = 0; i < count; ++i) {
                uint32_t t = row->ready[i];
                a(t);
            }
        } else {
            auto& row = w.add<ScriptCooldowns>(seat);
            row.ready.resize(count);
            for (auto& t : row.ready) a(t);
            if (!a.ok()) return;
        }
    }
}
static void ioScripts(Archive& a, World& w, ScriptStore& x) {
    const auto handlers = x.disabled.size();
    auto& areas = scriptPart<ScriptAreaMembership>(w, x);
    auto& timers = scriptPart<ScriptTimers>(w, x);
    // Keep the original module stream exactly, including slots for non-area handlers.
    a(x.state, x.started, x.disabled, x.disabledFns, areas.inside, timers.pending, timers.nextSeq);
    ioCooldowns(a, w);
    if (!a.ok() || a.writing()) return;
    if (x.disabled.size() != handlers || areas.inside.size() != handlers ||
        !std::is_sorted(timers.pending.begin(), timers.pending.end(), ScriptTimer::earlier)) a.fail();
    for (const auto& row : areas.inside)
        if (!std::is_sorted(row.begin(), row.end()) || std::adjacent_find(row.begin(), row.end()) != row.end()) a.fail();
}
void io(Archive& a, RoadGraph& x) { a(x.nodes, x.adj); }
void io(Archive& a, SpatialHash& x) { a(x.cell, x.w, x.h, x.buckets, x.used); }

void io(Archive& a, FogMemoryRecord& r) { a(r.entity, r.type, r.owner, r.flags, r.cell, r.pos, r.facing, r.hp, r.build, r.tick); }
namespace {
// Run-length encoding for big per-cell layers (most cells repeat their neighbour).
template <class T> void ioRle(Archive& a, std::vector<T>& v) {
    if (a.writing()) {
        uint32_t n = uint32_t(v.size());
        io(a, n);
        size_t i = 0;
        while (i < v.size()) {
            size_t j = i + 1;
            while (j < v.size() && v[j] == v[i] && j - i < 0x7FFFFFFF) ++j;
            uint32_t run = uint32_t(j - i);
            T val = v[i];
            io(a, run); io(a, val);
            i = j;
        }
        return;
    }
    uint32_t n = 0;
    io(a, n);
    if (n > 64u * 1024 * 1024) { a.fail(); return; }
    v.assign(n, T{});
    size_t i = 0;
    while (i < n && a.ok()) {
        uint32_t run = 0; T val{};
        io(a, run); io(a, val);
        if (run == 0 || i + run > n) { a.fail(); return; }
        std::fill(v.begin() + ptrdiff_t(i), v.begin() + ptrdiff_t(i + run), val);
        i += run;
    }
}
template <class T> void ioRle(Archive& a, std::vector<std::vector<T>>& v) {
    uint32_t n = a.count(v.size());
    if (!a.writing()) v.assign(n, {});
    for (auto& x : v) ioRle(a, x);
}

void ioGrid(Archive& a, MapGrid& g) {
    a(g.w, g.h, g.hf, g.slopeLimit, g.sandLimit, g.buildLimit);
    ioRle(a, g.flags); ioRle(a, g.level); ioRle(a, g.height); ioRle(a, g.corner); ioRle(a, g.slope);
    ioRle(a, g.blocked); ioRle(a, g.creep); ioRle(a, g.fieldRes); ioRle(a, g.fieldAmt); ioRle(a, g.region);
    ioRle(a, g.dig); ioRle(a, g.digHp); ioRle(a, g.digMark); ioRle(a, g.territory); ioRle(a, g.room);
    ioRle(a, g.foundation);   // fidelity: concrete slabs
    ioRle(a, g.wall); a(g.airSolid);   // dungeon walls (territory.fortify), rock-bound fliers (save version 3)
}

// Versions before 20 stored parallel lists. Rebuild the roster only after the old
// allocator is restored: its units can occupy the indices reserved during setup.
void ioLegacyRegions(Archive& a, World& w, GameState& s) {
    int count = 0;
    std::vector<uint8_t> owners;
    std::vector<std::vector<uint16_t>> adjacent;
    std::vector<std::string> names;
    std::vector<Vec3> centers;
    a(count, owners, adjacent, names, centers);
    const size_t n = s.regions.size();
    if (!a.ok() || size_t(count) != n || owners.size() != n || adjacent.size() != n ||
        names.size() != n || centers.size() != n) { a.fail(); return; }
    if (a.writing()) return; // new writers use v20 whenever regions exist
    w.pool<MapRegion>().clear();
    for (size_t i = 0; i < n; ++i) {
        s.regions[i] = w.create();
        w.add<MapRegion>(s.regions[i]) = {uint16_t(i), owners[i], std::move(names[i]), std::move(adjacent[i]), centers[i]};
    }
}

bool regionRoster(const Archive& a, World& w, GameState& s, const std::vector<MapRegion>* authored) {
    auto& pool = w.pool<MapRegion>();
    const size_t count = s.regions.size();
    if (pool.size() != count || count > 256) return false;
    std::vector<Entity> slots(count, kNullEntity);
    for (size_t i = 0; i < count; ++i) {
        Entity e = pool.entityAt(i);
        const auto& r = pool.dataAt(i);
        if (!w.alive(e) || w.has<PlayerInfo>(e) || w.has<Unit>(e) || w.has<Transform>(e) ||
            r.slot >= count || slots[r.slot] != kNullEntity ||
            (r.owner != kHostileNeutral && r.owner >= sideEconomySlots(w))) return false;
        if (authored) {
            const auto& expected = (*authored)[r.slot];
            if (r.name != expected.name || r.adjacent != expected.adjacent ||
                (a.numericMode == kNumericMode && r.center != expected.center)) return false;
        } else if (s.regions[r.slot] != e) return false;
        slots[r.slot] = e;
    }
    if (authored) s.regions = std::move(slots);
    return true;
}

// Trigger layouts are immutable for a match. Only use the authored input here
// and at setup. Do not retain a second mutable runtime rectangle list.
bool zoneRoster(Archive& a, World& w, const TriggerSet& input) {
    auto& pool = w.pool<MapZone>();
    if (!a.writing() && a.formatVersion < 20) {
        pool.clear();
        createMapZones(w, input);
    }
    if (pool.size() != input.areas.size()) return false;
    const auto* index = w.resourceConst<MapZoneIndex>();
    if (!index) return pool.size() == 0;
    if (pool.size() != index->bySlot.size()) return false;
    std::vector<Entity> slots(pool.size(), kNullEntity);
    for (size_t i = 0; i < pool.size(); ++i) {
        const auto e = pool.entityAt(i);
        const auto& zone = pool.dataAt(i);
        const auto slot = zone.slot;
        if (!w.alive(e) || w.has<PlayerInfo>(e) || w.has<Unit>(e) || w.has<Transform>(e) ||
            w.has<MapRegion>(e) || slot >= slots.size() || slots[slot] != kNullEntity ||
            zone.name != input.areaNames[slot]) return false;
        const auto& b = zone.bounds;
        const auto& expected = input.areas[slot];
        if (a.numericMode == kNumericMode && (b.x != expected.x || b.z != expected.z ||
            b.w != expected.w || b.h != expected.h)) return false;
        slots[slot] = e;
    }
    if (a.writing()) return slots == index->bySlot;
    w.setResource<MapZoneIndex>(MapZoneIndex{std::move(slots)});
    return true;
}

bool waveRoster(Archive& a, World& w, GameState& s, const std::vector<WaveDef>& authored) {
    auto& pool = w.pool<MapWave>();
    if (pool.size() != s.waves.size()) return false;
    std::vector<Entity> slots(pool.size(), kNullEntity);
    for (size_t i = 0; i < pool.size(); ++i) {
        const auto e = pool.entityAt(i);
        const auto& row = pool.dataAt(i);
        const auto& wd = row.definition;
        if (!w.alive(e) || w.has<PlayerInfo>(e) || w.has<Unit>(e) || w.has<Transform>(e) ||
            w.has<MapRegion>(e) || w.has<MapZone>(e) || row.slot >= slots.size() ||
            slots[row.slot] != kNullEntity || wd.done < 0 ||
            (wd.repeats >= 0 && wd.done > int64_t(wd.repeats) + 1)) return false;
        if (!a.writing()) {
            const auto& expected = authored.at(row.slot);
            if (wd.player != expected.player || wd.spawn != expected.spawn ||
                wd.repeats != expected.repeats || wd.route.size() != expected.route.size()) return false;
            if (a.numericMode == kNumericMode && (wd.tick != expected.tick || wd.every != expected.every ||
                wd.at != expected.at || wd.spread != expected.spread || wd.growth != expected.growth ||
                wd.route != expected.route)) return false;
        }
        slots[row.slot] = e;
    }
    if (a.writing()) return slots == s.waves;
    s.waves = std::move(slots);
    return true;
}

void ioLegacyWaves(Archive& a, World& w, GameState& s) {
    const auto n = a.count(0);
    if (!a.ok() || n != s.waves.size()) { a.fail(); return; }
    if (a.writing()) return; // the only writer below v21 has no scripted waves
    w.pool<MapWave>().clear();
    for (uint32_t slot = 0; slot < n && a.ok(); ++slot) {
        WaveDef wave;
        a(wave);
        if (!a.ok()) return;
        s.waves[slot] = w.create();
        w.add<MapWave>(s.waves[slot]) = {slot, std::move(wave)};
    }
}

void ioState(Archive& a, World& w, GameState& s) {
    // Side economies live on the side entities (ECS-only E1.2); the stream keeps the former slot-ordered list.
    std::vector<PlayerEconomy> sides;
    if (a.writing()) for (const auto& e : sideEconomies(static_cast<const World&>(w))) sides.push_back(e);
    ioMech(a, w, s.mech);
    a(s.mechActive, sides);
    if (!a.writing()) {
        if (sides.size() != sideEconomySlots(w)) { a.fail(); return; }
        // A save from before seat entities (ECS-only E1) has units at these indices.
        const auto& bySlot = w.resourceConst<SideRoster>()->bySlot;
        for (size_t slot = 1; slot < bySlot.size(); ++slot)
            if (const Entity e = bySlot[slot]; !w.alive(e) || !w.has<PlayerEconomy>(e) || w.has<Transform>(e) || w.has<Unit>(e)) { a.fail(); return; }
        for (size_t i = 0; i < sides.size(); ++i) sideEconomy(w, i) = std::move(sides[i]);
    }
    const int width = s.grid.w, height = s.grid.h;
    const auto tiles = a.writing() ? std::vector<int16_t>{} : s.grid.region;
    ioGrid(a, s.grid);
    if (!a.writing() && (width != s.grid.w || height != s.grid.h || tiles != s.grid.region)) { a.fail(); return; }
    SettlerRoads& roads = settlerRoads(w);   // ECS-only E5: own resources, former GameState stream layout
    LaneNetwork& lanes = laneNetwork(w);
    a(roads.roads, s.hash, s.roadsOnly);
    // Per-side vectors are Side* components (ECS-only E1.3); the stream keeps the former slot-ordered layout.
    auto vision = gatherSides(w, &SideVision::cells);
    auto visibleCells = gatherSides(w, &SideVisibleCells::cells);
    auto autoBuilt = gatherSides(w, &SideAutoBuilt::count);
    auto territoryCells = gatherSides(w, &SideTerritory::cells);
    auto roomCells = gatherSides(w, &SideRoomCells::perRoom);
    auto hand = gatherSides(w, &SideHand::units);
    auto possessed = gatherSides(w, &SidePossessed::unit);
    auto playerAbilities = gatherSides(w, &SideAbilities::list);
    auto fogMemory = gatherSides(w, &SideFogMemory::records);
    ioRle(a, vision);
    a(visibleCells, s.fogMode);
    ioRle(a, s.visionBase); ioRle(a, s.visionOcc);
    if (!a.writing()) s.visionToken = 0;   // a loaded state never matches a vision cache (Vision.cpp)
    if (a.formatVersion < 20) ioLegacyRegions(a, w, s);
    if (!a.ok()) return;
    const auto wavePlayers = s.wavePlayers;
    a(s.victory, s.tickets, s.wavePlayers);
    if (!a.writing() && wavePlayers != s.wavePlayers) { a.fail(); return; }
    if (a.formatVersion < 21) ioLegacyWaves(a, w, s);
    if (!a.ok()) return;
    a(s.fieldsDirty,
      s.nextWaveTick, s.score, autoBuilt, s.winnerTeam, triggerState(w), territoryCells, s.territoryTotal, s.territoryDirty, dungeonRooms(w).roomZones, roomCells,
      s.roomsDirty, hand, possessed, playerAbilities, s.nextGroupId);
    ioRle(a, roads.roadComp);
    a(roads.roadsDirty, lanes.lanes, lanes.lanesDirty, lanes.laneSignature, lanes.laneRoundRobin);
    a(resurfaceQueue(w).resurface);   // save version 4
    if (a.formatVersion >= 14) a(s.pathSeq);   // async path requests
    if (a.formatVersion >= 16) a(fogMemory);   // fog memory (FogMemory.cpp)
    else if (!a.writing()) fogMemory.clear();
    if (!a.writing() && a.ok()) {
        const bool ok = scatterSides(w, std::move(vision), &SideVision::cells) &&
                        scatterSides(w, std::move(visibleCells), &SideVisibleCells::cells) &&
                        scatterSides(w, std::move(autoBuilt), &SideAutoBuilt::count) &&
                        scatterSides(w, std::move(territoryCells), &SideTerritory::cells) &&
                        scatterSides(w, std::move(roomCells), &SideRoomCells::perRoom) &&
                        scatterSides(w, std::move(hand), &SideHand::units) &&
                        scatterSides(w, std::move(possessed), &SidePossessed::unit) &&
                        scatterSides(w, std::move(playerAbilities), &SideAbilities::list) &&
                        scatterSides(w, std::move(fogMemory), &SideFogMemory::records);
        if (!ok) a.fail();
    }
}

template <class T> void ioPool(Archive& a, World& w) {
    Pool<T>& p = w.pool<T>();
    uint32_t n = a.count(p.size(), 8);
    if (a.writing()) {
        for (size_t i = 0; i < p.size(); ++i) { Entity e = p.entityAt(i); io(a, e); io(a, p.dataAt(i)); }
        return;
    }
    p.clear();
    for (uint32_t i = 0; i < n && a.ok(); ++i) {
        Entity e; T v{};
        io(a, e); io(a, v);
        // The allocator is restored before built-in pools. Never admit
        // duplicate rows, stale generations or destroyed entities from disk.
        // Without this check a corrupt file can construct an inconsistent
        // sparse set and break subsequent ECS queries, even before checksum.
        if(!a.ok() || !w.alive(e) || p.has(e.index)) {
            a.fail();
            return;
        }
        p.emplace(e, std::move(v));
    }
}

template <class... T> struct PoolList {
    static constexpr size_t count = sizeof...(T);
    static void run(Archive& a, World& w, size_t n = count) { size_t i = 0; ((i++ < n ? ioPool<T>(a, w) : void()), ...); }
    static void touch(World& w) { ((void)w.pool<T>(), ...); }
};
using kPools = PoolList<Transform, Owner, Unit, Orders, Mobile, Combat, Cargo, Production, Construction, ResourceStock, Extractor, Footprint,
                        Garrison, Projectile, Hero, Transit, Squad, Buffs, AbilityState, Statuses, Area, Channel, GroupTag, Capture, Guard, Summon,
                        Needs, Possessed, PortalState, AutoTrainState, ClaimState, Advancer, Inventory, Workshop, Carrier, LaneWalker,
                        Stance, Retreating, Transport, Boarded, Veteran, RallyPath, Shield, Eater, Formation, BridgeLaid, Ammo, Merging, Trader, ItemBag,
                        Suppression, Turret, GrowState, Morale,
                        Weathering, TrapState, TeleportBack, Belt, Crafter, TurnBudget, Altitude, ScriptData, ScriptStats,
                        Pulled, Transfer, vehicles::VehicleDrive, vehicles::VehicleOccupant,
                        SpeedModifier, SendGate, DamageTaken, DefeatGuard, GarrisonGrowthMod, UpgradeModifier, MapRegion, MapZone, MapWave>;
// save version 7 appended Pulled, 8 Transfer; the vehicle system (engine/vehicles) appended VehicleDrive and
// VehicleOccupant (keep new pools at the end; saves written before them do not load); version 18 the gameplay data
// game code writes (ECS-only E4.2, kGameplayDataPools), written only while one of them is used (DefeatGuard sits on a
// seat entity: the allocator is restored before the pools, so any live entity can carry a pool row)
// Host-only command producers use the v4 bot sidecar. Never write them
// into the shared command replay or the game checksum.
using kInputPools = PoolList<ComputerPlayerState>;
using kScriptPools = PoolList<ScriptTimers, ScriptAreaMembership, ScriptCooldowns>;  // serialized by ioScripts
static_assert(kScriptPools::count == kScriptComponentCount);
// Per-side components saved by ioState, Career, Prompts and Raid (ECS-only E1.2 through E1.4).
using kSidePoolList = PoolList<PlayerEconomy, SideVision, SideVisibleCells, SideFogMemory, SideAutoBuilt, SideTerritory,
                               SideRoomCells, SideHand, SidePossessed, SideAbilities, SideCareer, SidePrompt, RaidPlayer,
                               SideFogSeen, SideDeck, SideAllyRequests, SideProgression, SideMatch,
                               DirectControlPilot>;
constexpr size_t kSidePools = kSidePoolList::count;
static_assert(kSidePools == kSideComponentCount);
// Per-unit components of the game modules (ECS-only E2), saved by the module streams in entity index order.
using kModulePoolList = PoolList<FieldSelfDestruct, FieldStockpile, FieldAttackRun, EncBossState, EncAdd, EncMobState, ProgUnit, RaidUse, EnvBlizzard, ArsenalCrate, TrafficCar, TrafficPerson, TrafficUsedCar, ModePointStats>;
constexpr size_t kModulePools = kModulePoolList::count;
static_assert(kModulePools == kModuleComponentCount);
constexpr size_t kGameplayDataPools = 6;
constexpr size_t kPoolsBefore21 = kPools::count - 1;
constexpr size_t kPoolsBefore20 = kPoolsBefore21 - 2;
constexpr size_t kPoolsBefore18 = kPoolsBefore20 - kGameplayDataPools;
constexpr size_t kPoolsBefore7 = kPoolsBefore18 - 4, kPoolsBefore8 = kPoolsBefore18 - 3;
} // namespace

std::size_t nonSceneSavePoolCount() {
    return Simulation::kCorePools + kInputPools::count + kSidePools + kScriptPools::count + kModulePools;
}

bool GameCore::serializeState(Simulation& sim, Archive& a) {
    if (systems_) return systems_->serializeState(sim, a);
    World& w = sim.world();
    GameState& gs = state(sim);
    if (!a.writing() && a.formatVersion < 5) {
        // A legacy save has no program state. Never silently add flight to existing shots.
        for (const auto& t : rules_->types) for (const auto& wd : t.weapons) if (wd.flight.enabled) { a.fail(); return false; }
        for (const auto& payload : rules_->payloads) for (const auto& e : payload) if (e.delivery.flight.enabled) { a.fail(); return false; }
    }
    if (a.writing()) {
        if (script_) script_->flush(sim);   // include writes made after scripts.flush
        collectAvoidance(sim);              // pipelined ORCA batch in flight: into Mobile::plan (save version 17)
        // every component type the world has must be in kPools (+1: the GameState resource is not a pool)
        kPools::touch(w);   // creates the listed pools that don't exist yet
        (void)w.pool<PlayerInfo>();  // kCorePools counts the seat pool even on maps with no players
        kInputPools::touch(w);
        kSidePoolList::touch(w);
        kScriptPools::touch(w);
        kModulePoolList::touch(w);
    }
    // A disk load into an existing world must discard future input memory.
    // The enclosing transactional load restores the old world on failure.
    if (!a.writing()) w.pool<ComputerPlayerState>().clear();
    const size_t expect = a.formatVersion < 7 ? kPoolsBefore7 : a.formatVersion < 8 ? kPoolsBefore8 :
                          a.formatVersion < 18 ? kPoolsBefore18 : a.formatVersion < 20 ? kPoolsBefore20 :
                          a.formatVersion < 21 ? kPoolsBefore21 : kPools::count;
    uint32_t pools = uint32_t(expect);
    // The high bit versions the module hash independently of the outer save and
    // native ECS formats. Original files omit the weapon cooldown hash stream.
    constexpr uint32_t cadenceHash = 1u << 31;
    if (a.writing()) {
        for (const auto& type : rules_->types)
            for (const auto& weapon : type.weapons)
                if (weapon.preciseCooldown || weapon.hasAttackTiming()) pools |= cadenceHash;
    }
    io(a, pools);
    a.moduleHashVersion = (pools & cadenceHash) ? kHashCadence : 0u;
    if (a.formatVersion >= 20) a.moduleHashVersion |= kHashRegionsAndZones;
    if (a.formatVersion >= 21) a.moduleHashVersion |= kHashWaves;
    pools &= ~cadenceHash;
    // Native C++ extra pools are allowed only when registered for deterministic persistence.
    // Simulation-owned pools (player seats) are saved by the Simulation itself.
    if (a.writing() && w.poolCount() != kPools::count + nonSceneSavePoolCount() + sim.persistentEcs().componentCount()) return false;
    // Setup definitions survive the allocator swap but their entity handles may now be stale.
    std::vector<MapRegion> authored;
    std::vector<WaveDef> authoredWaves;
    if (!a.writing()) {
        auto& waves = w.pool<MapWave>();
        if (waves.size() != gs.waves.size()) return false;
        authoredWaves.resize(waves.size());
        for (size_t i = 0; i < waves.size(); ++i) {
            const auto& row = waves.dataAt(i);
            if (row.slot >= gs.waves.size() || waves.entityAt(i) != gs.waves[row.slot]) return false;
            authoredWaves[row.slot] = row.definition;
        }
        auto& pool = w.pool<MapRegion>();
        if (pool.size() != gs.regions.size() || pool.size() > 256) return false;
        authored.resize(pool.size());
        for (size_t i = 0; i < pool.size(); ++i) {
            const auto& r = pool.dataAt(i);
            if (r.slot >= authored.size() || pool.entityAt(i) != gs.regions[r.slot]) return false;
            authored[r.slot] = r;
        }
    }
    if (!a.writing() && pools != expect) { a.fail(); return false; }
    kPools::run(a, w, expect);
    // Opt-in versioned module extension, following the built-in pool stream.
    // Projects without groups retain the byte-identical legacy Buff encoding.
    if (!rules_->modifierGroups.empty()) {
        uint32_t magic = 0x47525031u, version = 1;
        a(magic, version);
        if (magic != 0x47525031u || version != 1) { a.fail(); return false; }
        uint32_t count = uint32_t(rules_->modifierGroups.size());
        a(count);
        if (count != rules_->modifierGroups.size()) { a.fail(); return false; }
        for (const auto& expected : rules_->modifierGroups) {
            std::string name = a.writing() ? expected : std::string{};
            a(name);
            if (name != expected) { a.fail(); return false; }
        }
        auto& buffs = w.pool<Buffs>();
        for (size_t i = 0; i < buffs.size() && a.ok(); ++i) {
            auto& row = buffs.dataAt(i);
            for (auto& buff : row.list) {
                a(buff.stackingGroup);
                if (buff.stackingGroup > count) { a.fail(); return false; }
            }
        }
    }
    // Opt-in attack timing extension; old rules retain their previous save layout.
    bool timedWeapons = false;
    for (const auto& type : rules_->types)
        for (const auto& weapon : type.weapons) timedWeapons |= weapon.hasAttackTiming();
    if (timedWeapons) {
        uint32_t magic = 0x41545031u, version = 1; // ATP1
        a(magic, version);
        if (magic != 0x41545031u || version != 1) { a.fail(); return false; }
        auto& pool = w.pool<Combat>();
        for (size_t i = 0; i < pool.size() && a.ok(); ++i)
            for (auto& phase : pool.dataAt(i).attackTiming) {
                a(phase.phase, phase.target, phase.remaining);
                if (uint32_t(phase.phase) > uint32_t(lib::mechanics::WeaponAttackPhase::Recovery) ||
                    phase.remaining < Real{} || phase.remaining > Real::fromInt(60) ||
                    (phase.phase == lib::mechanics::WeaponAttackPhase::Idle && (q16(phase.remaining) || phase.target.valid())) ||
                    (phase.phase != lib::mechanics::WeaponAttackPhase::Idle && (!q16(phase.remaining) || !phase.target.valid()))) {
                    a.fail(); return false;
                }
            }
    }
    if (!a.writing()) {
        w.each<Projectile>([&](Entity, Projectile& p) {
            const auto& s = p.program;
            if (!s.enabled) return;
            const auto* f = projectileFlight(p);
            if (!f || !projectile::valid(s,p.speed,*f) || s.cursor > f->modifiers.size() || s.remaining.size() != f->modifiers.size() ||
                p.speed <= Real{} || p.speed > 2000_fx || s.radius < Real{} || s.radius > 4_fx ||
                s.damageScale < Real{} || s.damageScale > 64_fx || s.distanceLeft < Real{} || s.distanceLeft > 4096_fx ||
                s.lifetimeLeft < Real{} || s.lifetimeLeft > 120_fx || s.age < Real{} || s.age > 120_fx) { a.fail(); return; }
            if (f->arc && (p.total < Real{} || p.travel < Real{} || p.travel>128_fx ||
                (p.total > Real{} && (!s.ballistic || s.age>=p.total)) ||
                (p.total == Real{} && p.travel != Real{}))) { a.fail(); return; }
            for (size_t i=0; i<s.remaining.size(); ++i) if (s.remaining[i] > f->modifiers[i].count) a.fail();
        });
    }
    ioState(a, w, gs);
    if (!a.ok() || !regionRoster(a, w, gs, a.writing() ? nullptr : &authored) ||
        !zoneRoster(a, w, *triggers_) || !waveRoster(a, w, gs, authoredWaves)) return false;
    if (!a.writing()) {
        // LivePatch Stage 46: a save written before types were appended to the rules (same types first, new ones
        // after). Pad the per-type player arrays to the rules; a save of the same rules is unchanged.
        const size_t nt = rules_->types.size();
        for (auto& e : sideEconomies(w)) {
            if (!e.typeCount.empty() && e.typeCount.size() < nt) e.typeCount.resize(nt, 0);
            if (!e.typeCountAll.empty() && e.typeCountAll.size() < nt) e.typeCountAll.resize(nt, 0);
            if (!e.typeDisabled.empty() && e.typeDisabled.size() < nt) e.typeDisabled.resize(nt, 0);
            if (!e.mods.empty() && e.mods.size() < nt) {
                TypeMods neutral;
                for (size_t st = 0; st < size_t(Stat::Count); ++st) { neutral.add[st] = Real{}; neutral.mul[st] = Real::fromInt(1); }
                e.mods.resize(nt, neutral);
            }
        }
    }
    // v12 was selected only for edited spherical terrain. From v13, other
    // capabilities can require the same outer version, so tag this payload.
    // Read canonical corners before native consumers or path rebuilding.
    const auto& planet = planetSurfaceState(w);
    bool hasPlanetTerrain=planet.revision!=0;
    if(a.formatVersion>=13)a(hasPlanetTerrain);
    else hasPlanetTerrain=a.formatVersion==12 || a.legacyPlanetV11;
    if(hasPlanetTerrain){
        if(!planet.authoredSurface||!gs.grid.hf){a.fail();return false;}
        uint64_t revision=planet.revision;
        uint64_t recipe=planetSurfaceRecipeHash(*planet.authoredSurface);
        a(revision,recipe);
        if(!a.ok()||!revision||recipe!=planetSurfaceRecipeHash(*planet.authoredSurface)){
            a.fail();return false;
        }
        if(a.writing()){
            if(!planet.surface||!validPlanetSurfaceCorners(*planet.authoredSurface,planet.surface->corners)){
                a.fail();return false;
            }
            auto corners=planet.surface->corners;
            a(corners);
        }else{
            const size_t expected=planet.authoredSurface->corners.size();
            const auto count=a.count(0,sizeof(int16_t));
            if(!a.ok()||count!=expected||gs.grid.w!=planet.authoredSurface->W||
               gs.grid.h!=planet.authoredSurface->H){a.fail();return false;}
            auto next=std::make_shared<Surface>(*planet.authoredSurface);
            for(auto& corner:next->corners)a(corner);
            if(!a.ok()||!validPlanetSurfaceCorners(*planet.authoredSurface,next->corners)){
                a.fail();return false;
            }
            bindPlanetSurface(w,gs,std::move(next),revision);
            gs.grid.invalidateSphereTerrain();
        }
    }else if(!a.writing()&&planet.authoredSurface){
        // Loading an older unedited save into an already edited match.
        const bool changed=planet.revision!=0;
        bindPlanetSurface(w,gs,planet.authoredSurface,0);
        if(changed)gs.grid.invalidateSphereTerrain();
    }
    ioRoutes(a, gs);   // Routes.cpp: only when the map / rules use routes, groups or a screen
    if (!native_.serialize(sim, a)) return false;
    // Lua state of games with their own scripts (the standard library keeps its state in GameState)
    if (auto* ss = w.resource<ScriptStore>(); ss && ss->userScripts) {
        ioScripts(a, w, *ss);
        if (!a.writing()) ss->serial = 0;   // never a VM write stamp: the VM restores `state` from it
    } else if (a.formatVersion >= 19 && a.nativeTimers != Archive::NativeTimers::LegacyAbsent) {
        if (!a.writing() && (a.formatVersion == 20 || a.formatVersion == 21))
            a.nativeTimers = Archive::NativeTimers::Encountered;
        ioCooldowns(a, w);
    } else if (!a.writing() && w.countExisting<ScriptCooldowns>()) {
        w.pool<ScriptCooldowns>().clear();
    }
    if (gridFieldsData(sim.world())) ioGridFields(sim, a);   // grid fields (games with rules / map fields only)
    if (raidActive(sim.world())) ioRaid(sim, a);         // extraction raids (games with rules "raid" only)
    if (directControlRules(sim.world())) ioDirectControl(sim, a);   // directly controlled heroes (games with rules "topDown" only)
    if (progressionConfig(sim.world())) ioProgression(sim, a);   // in-match progression (games with rules "progression" only)
    if (encounterConfig(sim.world())) ioEncounters(sim, a);   // boss encounters (games with rules "encounters" only)
    if (environmentDef(sim.world())) ioEnvironment(sim, a);           // map environment (games with one only)
    if (drivingData(sim.world())) ioDriving(sim, a);   // vehicles (games with rules "driving" only)
    ioCommerce(sim, a);   // premises and accounts (games with rules "commerce" only)
    ioCareers(sim, a);         // career ladders (games with rules "careers" only)
    ioPrompts(sim, a);      // open prompts (games with rules "prompts" only)
    ioFieldOps(sim, a);   // countdowns, stockpiles, wind (games with field operations only)
    if (!ioModesState(*this, sim, a)) return false;           // match modes (games with modes only, Modes.cpp)
    ioArsenal(sim, a);   // weapons, ammo, crates (games with rules "arsenal" only)
    if (trafficData(sim.world())) ioTraffic(sim, a);   // city traffic (games with rules "traffic" only)
    // the frozen match outcome (save version 9). Without it a state loaded into a simulation that had already reached
    // its end kept that result: result() answered early and the computer players stopped (restore desync).
    if (auto* o = w.resource<MatchOutcome>()) {
        if (a.formatVersion >= 9) {
            int32_t r = o->result;
            a(r, o->tick, o->blob);
            o->result = r;
            if (!a.writing() && (r < -1 || r > 255 || (r != 0) != !o->blob.empty())) a.fail();
        } else if (!a.writing()) *o = MatchOutcome{};   // older saves: latched again by the next tick's "outcome" system
    }
    if (!a.writing()) {
        gs.grid.invalidatePathing();   // derived caches (clearance, HPA*) rebuild from the loaded cells
        gs.grid.clearSoft();
        gs.mech.groupSpeed.clear();
        // flow fields are a cache (pure functions of the grid): re-acquire the ones moving units follow, in ECS order,
        // so they keep following them instead of dropping to A* (sysFlowFields drops units whose field is gone)
        w.each<Mobile, Unit>([&](Entity, Mobile& m, Unit& u) {
            if (!m.flow) return;
            const UnitType& t = rules_->types[u.type];
            if (gs.grid.flowAcquire(m.goal, m.flowRadius, t.pathLayer, MapGrid::clearanceFor(t.radius), sim.tick()) < 0) m.flow = false;
        });
        coreScratch(sim.world()).slotClaims.clear();
    }
    return a.ok();
}

} // namespace aiverse::game
