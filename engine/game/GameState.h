// The match state of the game simulation (a World resource): players' economies, the map grid and its derived
// caches, vision, regions, waves, triggers, lanes, routes, match modes. Components: Components.h; rules: GameData.h.
#pragma once
#include <algorithm>
#include <cstdint>
#include <memory>
#include <string>
#include <stdexcept>
#include <type_traits>
#include <vector>
#include "../../engine/core/ECS.h"
#include "../../engine/core/Fixed.h"
#include "Colliders.h"
#include "Components.h"
#include "GameData.h"
#include "engine/nav/MapGrid.h"
#include "Mech.h"
#include "ModesData.h"
#include "Routes.h"
#include "Stats.h"
#include "Triggers.h"

namespace aiverse::game {

// ---------------------------------------------------------------- per-player state

struct PlayerEconomy {
    std::vector<Real> stock, cap, income;
    std::vector<Real> capProvided, capUsed;  // Capacity resources
    uint64_t disabledTags = 0;                 // from capacity deficits
    Real productionMult = Real::fromInt(1);
    Real supplyUsed{}, supplyCap{};
    std::vector<int> typeCount;                // completed
    std::vector<int> typeCountAll;             // incl. constructing and queued (unique)
    std::vector<uint8_t> researched, researching;
    std::vector<TypeMods> mods;                // per type
    Real gatherMult = Real::fromInt(1);      // upkeep
    int regions = 0;
    std::string faction;
    std::vector<uint8_t> typeDisabled;         // per type: switched off by triggers
    std::vector<StatusInst> statuses;          // player statuses (silence, freeze regen, passives, wind)
    uint32_t statusFlags = 0;
    // fidelity mechanics (Originals.cpp)
    std::vector<Real> gatherMultRes;          // upkeep per resource (empty: gatherMult for all)
    int heroesMade = 0;                        // heroes trained so far (free first hero)
    struct DeadHero { uint16_t type; int level; Real xp; uint8_t skill[8]; };
    std::vector<DeadHero> deadHeroes;          // revive keeps the level and skills
    std::vector<uint8_t> fieldCells;           // derived: cells covered by own power fields (needsField)
    Vec3 point2{};                             // second point of the last pointPair player ability (Fidelity.cpp)
};

}  // namespace aiverse::game
namespace aiverse {
// Sides by slot: 1..N are the Simulation's player seat entities (PlayerEconomy component); slot 0, the neutral side,
// owns no seat and keeps its economy in the NeutralSide World resource (bySlot[0] is the null entity).
// A derived index written only at setup; it travels with the World. Read economies through sideEconomy()/sideEconomySlots().
struct SideRoster {
    std::vector<Entity> bySlot;
};
struct NeutralSide {
    game::PlayerEconomy economy;
};

inline size_t sideEconomySlots(const World& w) {
    const auto* r = w.resourceConst<SideRoster>();
    return r ? r->bySlot.size() : 0;
}
inline game::PlayerEconomy& sideEconomy(World& w, size_t slot) {
    if (slot == 0) return w.resource<NeutralSide>()->economy;
    return w.get<game::PlayerEconomy>(w.resourceConst<SideRoster>()->bySlot[slot]);
}
inline const game::PlayerEconomy& sideEconomy(const World& w, size_t slot) {
    if (slot == 0) return w.resourceConst<NeutralSide>()->economy;
    return *w.tryGetConst<game::PlayerEconomy>(w.resourceConst<SideRoster>()->bySlot[slot]);
}

// Range over the side economies in slot order (0 = neutral): for (auto& eco : sideEconomies(w)).
template <class WorldT, class EcoT>
class EconomyRange {
public:
    class iterator {
    public:
        iterator(WorldT* w, size_t i) : w_(w), i_(i) {}
        EcoT& operator*() const { return sideEconomy(*w_, i_); }
        iterator& operator++() { ++i_; return *this; }
        bool operator!=(const iterator& o) const { return i_ != o.i_; }
        bool operator==(const iterator& o) const { return i_ == o.i_; }
    private:
        WorldT* w_; size_t i_;
    };
    explicit EconomyRange(WorldT& w) : w_(&w) {}
    iterator begin() const { return iterator(w_, 0); }
    iterator end() const { return iterator(w_, sideEconomySlots(*w_)); }
private:
    WorldT* w_;
};
inline EconomyRange<World, game::PlayerEconomy> sideEconomies(World& w) { return EconomyRange<World, game::PlayerEconomy>(w); }
inline EconomyRange<const World, const game::PlayerEconomy> sideEconomies(const World& w) {
    return EconomyRange<const World, const game::PlayerEconomy>(w);
}


// Per-side data of a match feature (fog, dungeon hand, player abilities, ...): component T on the seat entities
// (slots 1..N), the neutral side's value in the NeutralSideOf<T> resource. A feature is active once assignSides<T>()
// ran (sideCount<T>() == side slots) and inactive after clearSides<T>() (sideCount<T>() == 0), as the former
// per-slot vectors were sized or empty.
template <class T> struct NeutralSideOf { T value{}; };
template <class T> size_t sideCount(const World& w) {
    return w.resourceConst<NeutralSideOf<T>>() ? sideEconomySlots(w) : 0;
}
template <class T> T& sideOf(World& w, size_t slot) {
    if (slot == 0) return w.resource<NeutralSideOf<T>>()->value;
    return w.get<T>(w.resourceConst<SideRoster>()->bySlot[slot]);
}
template <class T> const T& sideOf(const World& w, size_t slot) {
    if (slot == 0) return w.resourceConst<NeutralSideOf<T>>()->value;
    return *w.tryGetConst<T>(w.resourceConst<SideRoster>()->bySlot[slot]);
}
template <class T> void assignSides(World& w, const T& value) {
    w.setResource<NeutralSideOf<T>>(NeutralSideOf<T>{value});
    const auto& bySlot = w.resourceConst<SideRoster>()->bySlot;
    for (size_t slot = 1; slot < bySlot.size(); ++slot) {
        if (auto* c = w.tryGet<T>(bySlot[slot])) *c = value;
        else w.add<T>(bySlot[slot], value);
    }
}
template <class T> void clearSides(World& w) {
    w.eraseResource<NeutralSideOf<T>>();
    if (const auto* r = w.resourceConst<SideRoster>())
        for (size_t slot = 1; slot < r->bySlot.size(); ++slot) w.remove<T>(r->bySlot[slot]);
}
// Slot-ordered copies of one member, for save streams and hashes that keep the former per-slot vector layout.
template <class T, class M> std::vector<M> gatherSides(const World& w, M T::*member) {
    std::vector<M> out;
    for (size_t slot = 0; slot < sideCount<T>(w); ++slot) out.push_back(sideOf<T>(w, slot).*member);
    return out;
}
// Inverse of gatherSides: an empty list deactivates the feature; otherwise it must have one entry per side.
template <class T, class M> bool scatterSides(World& w, std::vector<M>&& values, M T::*member) {
    if (values.empty()) { clearSides<T>(w); return true; }
    if (values.size() != sideEconomySlots(w)) return false;
    assignSides<T>(w, T{});
    for (size_t slot = 0; slot < values.size(); ++slot) sideOf<T>(w, slot).*member = std::move(values[slot]);
    return true;
}

// Entities that have T, in entity index order (ECS-only E2): the order the former "sorted by entity index" store
// vectors kept, for hashes, save streams and passes whose order the simulation depends on.
template <class T> std::vector<Entity> entitiesByIndex(const World& w) {
    std::vector<Entity> out;
    w.eachExistingConst<T>([&](Entity e, const T&) { out.push_back(e); });
    std::sort(out.begin(), out.end(), [](Entity a, Entity b) { return a.index < b.index; });
    return out;
}

// Entities that have T in packed-handle order (generation, then index): the order of the former store vectors
// sorted by packed handle (encounters).
template <class T> std::vector<Entity> entitiesByPacked(const World& w) {
    std::vector<Entity> out;
    w.eachExistingConst<T>([&](Entity e, const T&) { out.push_back(e); });
    std::sort(out.begin(), out.end(), [](Entity a, Entity b) { return a.packed() < b.packed(); });
    return out;
}

// Save stream of the T components in entity index order: count, then (entity, fields) per entity; the layout of the
// former sorted store vectors. Loading replaces every T. fields(T&) reads / writes the members with the archive.
template <class T, class ArchiveT, class Fn> void ioByIndex(ArchiveT& a, World& w, Fn&& fields) {
    if (a.writing()) {
        const auto list = entitiesByIndex<T>(w);
        a.count(list.size());
        for (Entity e : list) { Entity key = e; a(key); fields(w.get<T>(e)); }
        return;
    }
    for (Entity e : entitiesByIndex<T>(w)) w.remove<T>(e);
    const uint32_t n = a.count(0);
    for (uint32_t i = 0; i < n && a.ok(); ++i) {
        Entity e;
        a(e);
        T c{};
        fields(c);
        if (!a.ok() || !w.alive(e) || w.has<T>(e)) { a.fail(); return; }
        w.add<T>(e, std::move(c));
    }
}

// Range over the entities that have T, ascending entity index, as a snapshot taken when the range is made:
// for (TrafficCar& c : byIndex<TrafficCar>(w)). Each step fetches the component again, so the body may add or
// remove T on other entities (an entity that lost T meanwhile is skipped); a reference must not outlive its step.
template <class WorldT, class T>
class ByIndexRange {
public:
    class iterator {
    public:
        iterator(WorldT* w, const std::vector<Entity>* l, size_t i) : w_(w), l_(l), i_(i) { skip(); }
        T& operator*() const { return *w_->template tryGet<std::remove_const_t<T>>((*l_)[i_]); }
        T* operator->() const { return &**this; }
        Entity entity() const { return (*l_)[i_]; }
        iterator& operator++() { ++i_; skip(); return *this; }
        bool operator!=(const iterator& o) const { return i_ != o.i_; }
    private:
        void skip() { while (i_ < l_->size() && !w_->template has<std::remove_const_t<T>>((*l_)[i_])) ++i_; }
        WorldT* w_; const std::vector<Entity>* l_; size_t i_;
    };
    explicit ByIndexRange(WorldT& w) : w_(&w), list_(entitiesByIndex<std::remove_const_t<T>>(w)) {}
    iterator begin() const { return iterator(w_, &list_, 0); }
    iterator end() const { return iterator(w_, &list_, list_.size()); }
private:
    WorldT* w_;
    std::vector<Entity> list_;
};
template <class T> ByIndexRange<World, T> byIndex(World& w) { return ByIndexRange<World, T>(w); }

// Components that carry their own entity in field `e` (records also passed around alone, e.g. traffic cars):
// copy them out in ascending entity index (the layout of the former sorted store vectors) and put a list back,
// replacing every T. scatterByIndex fails on an unsorted list, a dead or repeated entity.
template <class T> std::vector<T> gatherByIndex(const World& w) {
    std::vector<T> out;
    for (Entity e : entitiesByIndex<T>(w)) out.push_back(*w.tryGetConst<T>(e));
    return out;
}
template <class T> bool scatterByIndex(World& w, std::vector<T>&& list) {
    for (size_t i = 0; i < list.size(); ++i)
        if (!w.alive(list[i].e) || (i && list[i - 1].e.index >= list[i].e.index)) return false;
    for (Entity e : entitiesByIndex<T>(w)) w.remove<T>(e);
    for (auto& x : list) { const Entity e = x.e; w.add<T>(e, std::move(x)); }
    return true;
}

// Range over a dense per-side T in slot order, slot 0 (neutral) included: for (auto& x : allSides<T>(w)).
template <class WorldT, class T>
class AllSidesRange {
public:
    class iterator {
    public:
        iterator(WorldT* w, size_t i) : w_(w), i_(i) {}
        T& operator*() const { return sideOf<std::remove_const_t<T>>(*w_, i_); }
        iterator& operator++() { ++i_; return *this; }
        bool operator!=(const iterator& o) const { return i_ != o.i_; }
        bool operator==(const iterator& o) const { return i_ == o.i_; }
    private:
        WorldT* w_; size_t i_;
    };
    explicit AllSidesRange(WorldT& w) : w_(&w) {}
    iterator begin() const { return iterator(w_, 0); }
    iterator end() const { return iterator(w_, sideCount<std::remove_const_t<T>>(*w_)); }
private:
    WorldT* w_;
};
template <class T> AllSidesRange<World, T> allSides(World& w) { return AllSidesRange<World, T>(w); }
template <class T> AllSidesRange<const World, const T> allSides(const World& w) { return AllSidesRange<const World, const T>(w); }

// Sparse per-side data (ECS-only E1.4): T only on the seats it applies to (raid players, held players). sideIf<T>()
// is the seat's T or null (slot 0 and unknown slots: null); sidesWith<T>() ranges over the seats that have T in slot order.
template <class T> T* sideIf(World& w, size_t slot) {
    const auto* r = w.resourceConst<SideRoster>();
    return r && slot > 0 && slot < r->bySlot.size() ? w.tryGet<T>(r->bySlot[slot]) : nullptr;
}
template <class T> const T* sideIf(const World& w, size_t slot) {
    const auto* r = w.resourceConst<SideRoster>();
    return r && slot > 0 && slot < r->bySlot.size() ? w.tryGetConst<T>(r->bySlot[slot]) : nullptr;
}
template <class WorldT, class T>
class SidesWithRange {
public:
    class iterator {
    public:
        iterator(WorldT* w, size_t i, size_t n) : w_(w), i_(i), n_(n) { skip(); }
        T& operator*() const { return *sideIf<std::remove_const_t<T>>(*w_, i_); }
        T* operator->() const { return &**this; }
        iterator& operator++() { ++i_; skip(); return *this; }
        bool operator!=(const iterator& o) const { return i_ != o.i_; }
        bool operator==(const iterator& o) const { return i_ == o.i_; }
    private:
        void skip() {   // has<>(): no change notification for the seats skipped over
            const auto* r = w_->template resourceConst<SideRoster>();
            while (i_ < n_ && !(r && w_->template has<std::remove_const_t<T>>(r->bySlot[i_]))) ++i_;
        }
        WorldT* w_; size_t i_, n_;
    };
    explicit SidesWithRange(WorldT& w) : w_(&w) {}
    iterator begin() const { return iterator(w_, 1, sideEconomySlots(*w_)); }
    iterator end() const { const size_t n = sideEconomySlots(*w_); return iterator(w_, n < 1 ? 1 : n, n); }
    size_t size() const { size_t k = 0; for (auto it = begin(); it != end(); ++it) ++k; return k; }
    bool empty() const { return !(begin() != end()); }
private:
    WorldT* w_;
};
template <class T> SidesWithRange<World, T> sidesWith(World& w) { return SidesWithRange<World, T>(w); }
template <class T> SidesWithRange<const World, const T> sidesWith(const World& w) { return SidesWithRange<const World, const T>(w); }

}  // namespace aiverse

namespace aiverse::game {

using aiverse::SideRoster;
using aiverse::NeutralSide;
using aiverse::sideEconomySlots;
using aiverse::sideEconomy;
using aiverse::sideEconomies;
using aiverse::NeutralSideOf;
using aiverse::sideCount;
using aiverse::sideOf;
using aiverse::assignSides;
using aiverse::clearSides;
using aiverse::gatherSides;
using aiverse::scatterSides;
using aiverse::sideIf;
using aiverse::sidesWith;
using aiverse::allSides;
using aiverse::entitiesByIndex;
using aiverse::entitiesByPacked;
using aiverse::ioByIndex;
using aiverse::byIndex;
using aiverse::gatherByIndex;
using aiverse::scatterByIndex;

struct WaveDef {
    uint32_t tick = 0;
    uint8_t player = 0;
    std::vector<std::pair<uint16_t, int>> spawn;
    Vec3 at{};
    Real spread = Real::fromInt(3);
    uint32_t every = 0;
    Real growth = Real::fromInt(1);
    int repeats = 0;
    int done = 0;
    std::vector<Vec3> route;   // agent-mech: waypoints (map areas / points) the wave walks before its objective
};

// One entity per entry of the map's scripted wave list. Lane spawners are separate.
struct MapWave {
    uint32_t slot = 0;
    WaveDef definition;
};

struct RoomZone { uint16_t type = 0; uint8_t owner = 0; std::vector<int32_t> cells; Vec3 center{}; };
struct PlayerAbilityState {
    uint32_t readyAt = 0; int charges = 0; Real rearm{};
    bool owned = true;                 // in the loadout (or stolen)
    uint8_t level = 1;
    uint32_t stolenUntil = 0;          // > 0: a stolen skill, lost at this tick
    uint32_t pendingAt = 0;            // activation delay: fires at this tick
    Vec3 pendingPoint{}; Entity pendingTarget = kNullEntity;
    uint32_t nextAuto = 0;
    int8_t slot = -1;                  // loadout slot
};

// Who / where an effect payload is applied (see Effects.cpp).
struct EffectCtx {
    Entity caster = kNullEntity;
    uint8_t owner = 0;
    uint16_t sourceType = 0xFFFF;
    Entity target = kNullEntity;
    Vec3 point{}, origin{};
    Real scale = Real::fromInt(1);   // chain / splash falloff
    int depth = 0;
    uint32_t group = 0;
    Entity budgetEnt = kNullEntity;    // the area / status holder whose `budget` counter effects use
    int16_t budgetDef = -1;            // status def (-1: an area)
    Real areaRadius{};                // radius of the area the payload runs in
};

// Fog memory (rules fogOfWar.memory, FogMemory.cpp): what one player last saw of another player's (or a neutral)
// object. Shown and targetable in place of the live object while its ground is out of sight; dropped once the
// player sees that ground again without the object there. Kept per player, sorted by (entity index, generation).
struct FogMemoryRecord {
    Entity entity;              // may be dead: the player does not know yet
    uint16_t type = 0;
    uint8_t owner = 0;
    uint8_t flags = 0;          // kFogMemUnderConstruction
    int32_t cell = -1;          // vision cell of pos
    Vec3 pos{}, facing{};
    Real hp{}, build{};         // Unit::hp, Construction::progress (1 when complete)
    uint32_t tick = 0;          // simulation tick it was last seen
};
inline constexpr uint8_t kFogMemUnderConstruction = 1;

// Per-side match data (ECS-only E1.3): components on the seat entities, see sideOf<T>() / sideCount<T>().
struct SideVision { std::vector<uint8_t> cells; };          // per cell: 0 unexplored, 1 explored, 2 visible
struct SideVisibleCells { std::vector<int32_t> cells; };    // cells at 2 (derived, so fog reset is O(visible))
struct SideFogMemory { std::vector<FogMemoryRecord> records; };   // rules fogOfWar.memory; save version 16
struct SideAutoBuilt { int count = 0; };
struct SideTerritory { int cells = 0; };                    // owned cells (HUD share = cells / territoryTotal)
struct SideRoomCells { std::vector<int> perRoom; };         // [room type] cells owned
struct SideHand { std::vector<Entity> units; };             // units picked up (order = pick order)
struct SidePossessed { Entity unit = kNullEntity; };
struct SideAbilities { std::vector<PlayerAbilityState> list; };   // [ability]
struct SideDeck { std::vector<int> abilities; };            // rules mech.deck: player ability indices, hand = first N
struct SideAllyRequests { std::vector<uint8_t> to; };      // rules mech.diplomacy: [slot] 1 = alliance asked of that side
// PlayerEconomy, the eleven Side* components above and SideCareer, SidePrompt (Career.h, Prompts.h), RaidPlayer (Raid.h),
// SideFogSeen (Environment.h), SideProgression (Progression.h), SideMatch (ModesData.h),
// DirectControlPilot (DirectControl.h): pools a GameCore World has beside its kPools (Save.cpp kSidePoolList).
inline constexpr size_t kSideComponentCount = 19;
// Per-unit components of the game modules (ECS-only E2; Save.cpp kModulePoolList): FieldSelfDestruct,
// FieldStockpile, FieldAttackRun (FieldOps.h), EncBossState, EncAdd, EncMobState (Encounters.h),
// ProgUnit (Progression.h), RaidUse (Raid.h), EnvBlizzard (Environment.h),
// ArsenalCrate (Arsenal.h), TrafficCar, TrafficPerson, TrafficUsedCar (Traffic.h),
// ModePointStats (ModesData.h).
inline constexpr size_t kModuleComponentCount = 14;

// One permanent entity per painted map region. Adjacency uses stable map slots, not allocator indices.
struct MapRegion {
    uint16_t slot = 0;
    uint8_t owner = 0;
    std::string name;
    std::vector<uint16_t> adjacent;
    Vec3 center{};
};

struct GameState {
    MechState mech;                           // agent-mech global state (Mech.h)
    bool mechActive = false;                  // agent-mech: a mech component exists (stance given in any game); derived
    // Per-side economies are PlayerEconomy components on the side entities (SideRoster; ECS-only E1.2).
    MapGrid grid;
    SpatialHash hash;
    StaticColliders colliders;               // map entities of "collider" types (Colliders.h); derived from the map
    bool roadsOnly = false;
    // Per-side vision, fog memory, auto-built counts, territory, rooms, hand, possession and player abilities are
    // Side* components on the seat entities (ECS-only E1.3).
    uint8_t fogMode = 0;                            // FogMode of this match (rules, map override)
    std::vector<int64_t> visionBase, visionOcc;     // line of sight: ground / occluder heights (1/64 units, derived)
    uint64_t visionToken = 0;                       // vision cache that last updated this state (Vision.cpp; not saved / hashed)
    // MapGrid::region indexes this roster in first-painted order. Only the entity owns the region.
    std::vector<Entity> regions;
    // victory
    VictoryRules victory;
    std::vector<Real> tickets;          // per team (index = team id)
    std::vector<uint8_t> wavePlayers;    // slots controlled by scripted waves (excluded from defeat)
    std::vector<Entity> waves;          // MapWave handles in authoring order
    bool fieldsDirty = true;             // presentation: resource fields changed
    // lane battler
    uint32_t nextWaveTick = 0;
    std::vector<Real> score;            // per team
    int winnerTeam = -1;                 // set by timed modes / triggers
    // dungeon / territory
    int territoryTotal = 0;              // claimable cells (ground or diggable)
    bool territoryDirty = true;          // presentation: territory / dig / room layers changed
    bool roomsDirty = true;
    uint32_t nextGroupId = 1;                // ids of groups of units sent together
    uint32_t pathSeq = 0;                    // last asynchronous path request (Mobile::pathWait)
    RouteState routes;                       // authored routes, row groups, multiscreen (Routes.cpp)
    ModesState modes;                        // match modes, timed rules, levels, match stats (Modes.cpp)
};

// Shared immutable geometry keeps World copies cheap. Grid and hash retain read bindings.
struct PlanetSurfaceState {
    std::shared_ptr<const Surface> surface;
    std::shared_ptr<const Surface> authoredSurface;
    uint64_t revision = 0;
};
inline const PlanetSurfaceState& planetSurfaceState(const World& world) {
    static const PlanetSurfaceState flat;
    const auto* state = world.resourceConst<PlanetSurfaceState>();
    return state ? *state : flat;
}

// ECS-only E5: the settler road graph and the lane set are World resources of their own, not GameState fields.
// Setup creates both beside GameState; the save stream and the checksum keep the former GameState layout
// (Save.cpp, GameCore::hashState).
struct SettlerRoads {
    RoadGraph roads;                         // map "roads" between placed entities (settlers economy)
    std::vector<int32_t> roadComp;           // per cell: road network component (-1 none)
    bool roadsDirty = true;
};
struct LaneNetwork {
    std::vector<Lane> lanes;                 // every lane from a to b (offset lanes around the main spline), for the view
    bool lanesDirty = true;
    uint32_t laneSignature = 0;              // garrisons/obstacles the lanes were built for
    std::vector<uint32_t> laneRoundRobin;    // garrison entity index -> next lane slot (kept with its stream layout)
};
// Trigger handler pool, shared script variables and message texts (Triggers.h): a World resource of its own
// (ECS-only E5), created at setup; the save stream keeps its former place inside the GameState block.
inline TriggerState& triggerState(World& w) {
    if (auto* t = w.resource<TriggerState>()) return *t;
    return w.setResource<TriggerState>();
}
inline const TriggerState& triggerState(const World& w) {
    static const TriggerState kNone;
    const auto* t = w.resourceConst<TriggerState>();
    return t ? *t : kNone;
}
// Connected painted dungeon rooms (Dungeon.cpp recomputeRooms; derived from the room cells, saved with the match).
struct DungeonRooms { std::vector<RoomZone> roomZones; };
// Eaters (sandworms) that submerged and come back later (Originals.cpp).
struct ResurfaceQueue {
    struct Entry { uint16_t type; uint8_t owner; uint32_t at; };
    std::vector<Entry> resurface;
};
inline DungeonRooms& dungeonRooms(World& w) {
    if (auto* r = w.resource<DungeonRooms>()) return *r;
    return w.setResource<DungeonRooms>();
}
inline const DungeonRooms& dungeonRooms(const World& w) {
    static const DungeonRooms kNone;
    const auto* r = w.resourceConst<DungeonRooms>();
    return r ? *r : kNone;
}
inline ResurfaceQueue& resurfaceQueue(World& w) {
    if (auto* r = w.resource<ResurfaceQueue>()) return *r;
    return w.setResource<ResurfaceQueue>();
}
inline const ResurfaceQueue& resurfaceQueue(const World& w) {
    static const ResurfaceQueue kNone;
    const auto* r = w.resourceConst<ResurfaceQueue>();
    return r ? *r : kNone;
}
inline SettlerRoads& settlerRoads(World& w) {
    if (auto* r = w.resource<SettlerRoads>()) return *r;
    return w.setResource<SettlerRoads>();
}
inline const SettlerRoads& settlerRoads(const World& w) {
    static const SettlerRoads kNone;
    const auto* r = w.resourceConst<SettlerRoads>();
    return r ? *r : kNone;
}
inline LaneNetwork& laneNetwork(World& w) {
    if (auto* l = w.resource<LaneNetwork>()) return *l;
    return w.setResource<LaneNetwork>();
}
inline const LaneNetwork& laneNetwork(const World& w) {
    static const LaneNetwork kNone;
    const auto* l = w.resourceConst<LaneNetwork>();
    return l ? *l : kNone;
}

inline const MapRegion& mapRegion(const World& w, const GameState& gs, size_t slot) {
    const auto* region = w.tryGetConst<MapRegion>(gs.regions.at(slot));
    if (!region || region->slot != slot) throw std::logic_error("missing map region entity");
    return *region;
}
inline const WaveDef& mapWave(const World& w, const GameState& gs, size_t slot) {
    const auto* wave = w.tryGetConst<MapWave>(gs.waves.at(slot));
    if (!wave || wave->slot != slot) throw std::logic_error("missing map wave entity");
    return wave->definition;
}
inline int regionsOwned(const World& w, int player) {
    int count = 0;
    w.eachExistingConst<MapRegion>([&](Entity, const MapRegion& r) {
        if (r.owner == player) ++count;
    });
    return count;
}

} // namespace aiverse::game
