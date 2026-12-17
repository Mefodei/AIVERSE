// Generic, data-driven unit gameplay module. One implementation for every game built on the engine.
// Implementation is split over several files:
//   GameCore.cpp    setup, commands, queries, hashing
//   Economy.cpp   resources, capacity/power, fields, production, research, construction, garrisons
//   Units.cpp     orders, movement, gathering, building behaviour
//   Combat.cpp    targeting, weapons, projectiles, abilities, buffs, heroes, squads, death
//   World.cpp     vision (with heights), creep, control points, regions, waves, neutrals, victory
#pragma once
#include <algorithm>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include "../sim/CommonComponents.h"
#include "../sim/Simulation.h"
#include "GameData.h"
#include "Components.h"
#include "Stats.h"
#include "GameState.h"
#include "GameQueries.h"
#include <optional>
#include "AIControllers.h"
#include "engine/nav/MapGrid.h"
#include "Colliders.h"
#include "Triggers.h"
#include "Script.h"
#include "Mech.h"
#include "GridFields.h"
#include "Raid.h"
#include "Native.h"
#include "DirectControl.h"
#include "Encounters.h"
#include "Environment.h"
#include "Driving.h"
#include "Commerce.h"
#include "Career.h"
#include "Prompts.h"
#include "Sensors.h"
#include "HostSystems.h"
#include "FieldOps.h"
#include "Routes.h"
#include "Arsenal.h"
#include "Traffic.h"
#include "engine/compute/ComputePolicy.h"
#include <memory>

namespace aiverse::gfx { class Device; }
namespace aiverse::nav { class OrcaGpuBatch; }
namespace aiverse::fluid { class LiquaGpuStepper; }

namespace aiverse::game {

// ---------------------------------------------------------------- module
struct VisionCache;   // Vision.cpp

// Match outcome, frozen at the end of the first tick that has a result (docs/battle-net.md): result() keeps returning
// it and the report blob never changes again, so every client's hosted-battle result report is identical however far
// past the result tick its rollback session predicted. A world resource: rollback snapshots copy it; it is neither
// hashed nor saved (checksums and save layouts of every game stay as they were).
struct MatchOutcome { int result = 0; uint32_t tick = 0; std::vector<uint8_t> blob; };

class Progression;   // Progression.h (rules "progression")
// Authored triggers and areas of the match (read-only after setup): world resource TriggersConfig. GameCore keeps a
// pointer to the same object for its Lua bridge; systems read triggerSet(world).
struct TriggersConfig { std::shared_ptr<const TriggerSet> set; };
const TriggerSet& triggerSet(const World& w);
// Match modes of this match (read-only after setup, Modes.cpp): world resource ModesConfig, read with modesRules(world).
struct ModesConfig { std::shared_ptr<const ModesRules> rules; };
const ModesRules& modesRules(const World& w);
// Map players[i].ai by seat slot (immutable map data): world resource, never hashed or saved (setup rebuilds it).
struct AIPlayersConfig { std::vector<AIPlayerRules> bySlot; };
const AIPlayerRules* aiPlayerRules(const Simulation& sim, uint8_t slot);
// Derived vision cache of the vision system (Vision.cpp): world resource, never hashed or saved.
struct VisionScratch { std::shared_ptr<VisionCache> cache; };
// Working buffers of the GameCore systems: the world resource CoreScratch (derived, never hashed or saved).
struct CoreScratch {
    struct SlotClaim { uint64_t target = 0; int slot = 0; uint64_t claimer = 0; };
    struct DeathSpawn { uint16_t type; uint8_t owner; Vec3 pos; int count; };
    struct AreaDeath { Entity area; Vec3 pos; };
    std::vector<SlotClaim> slotClaims;     // rebuilt every tick from Combat slots (sysOrders)
    std::vector<DeathSpawn> deathSpawns;   // filled and emptied inside sysDeath (infection)
    std::vector<AreaDeath> areaDeaths;     // filled and emptied inside sysDeath (onDeath areas: souls)
    // Derived from Orders on first demand in each orders pass. Detached rows
    // reuse storage without adding components to nodes or changing the archive.
    Pool<uint32_t> gatherCount;
    uint64_t gatherCountTick = UINT64_MAX;
    uint64_t gatherRestoreSerial = 0;

    void noteGatherer(Entity node) {
        if (gatherCount.hasEntity(node)) ++gatherCount.get(node.index);
        else {
            gatherCount.remove(node.index); // previous generation, if any
            gatherCount.emplace(node, 1u);
        }
    }
};
inline CoreScratch& coreScratch(World& w) {
    if (CoreScratch* s = w.resource<CoreScratch>()) return *s;
    return w.setResource<CoreScratch>(CoreScratch{});
}

// Entity spawned for each map "entities" item of the last setup (kNullEntity for static colliders): the world
// resource MapPlacement. Editor tooling (Studio "Keep play changes") and native modules map authored indices to
// entities with it; not part of the simulation state or its checksum (never hashed or saved).
struct MapPlacement { std::vector<Entity> placed; };
inline const std::vector<Entity>& mapPlaced(const World& w) {
    static const std::vector<Entity> kNone;
    const MapPlacement* p = w.resourceConst<MapPlacement>();
    return p ? p->placed : kNone;
}

class GameCore final {
public:
    GameCore();
    explicit GameCore(std::vector<NativeDefinition> nativeDefinitions);
    const std::vector<NativeDefinition>& nativeDefinitions() const { return nativeDefinitions_; }
    ~GameCore();
    // Runtime CPU/GPU choice for the module's compute algorithms (engine/compute/ComputePolicy.h): the host owns the
    // profiler, the policy and a dedicated compute device (never the window's render device). Today the ORCA solve of
    // moveAgents ("nav.orca", bit-exact) and LIQUA substeps ("fluid.liqua_substep", bit-exact in the deterministic
    // mode) can run on the GPU; results are identical on either path, so checksums,
    // replays and rollback do not depend on the choice. Call setCompute({}, nullptr) before the device goes away.
    void setCompute(const compute::ComputeContext& ctx, gfx::Device* device);
    // Asynchronous GPU twins (docs/webgpu.md, W6d). With rules movement.avoidanceTiming "pipelined" each tick's ORCA batch
    // is applied on the next tick, so it can be solved between ticks: `device` is a device with resident compute
    // whose frames the host opens (the window's device, e.g. WebGPU in the web game, where blocking reads do not
    // exist). The host calls submitAsyncCompute(device) once per frame, inside the frame and outside render passes;
    // a result that has not come back by the next tick is solved on the CPU instead (the same velocities in the
    // deterministic mode, within the twin's tolerance in the float mode). Without the rule nothing changes. Call
    // setAsyncCompute(nullptr) before the device goes away.
    void setAsyncCompute(gfx::Device* device);
    void submitAsyncCompute(gfx::Device& device);
    struct AsyncComputeStats { uint64_t batches = 0, submitted = 0, gpuApplied = 0, cpuSolved = 0; };
    const AsyncComputeStats& asyncComputeStats() const { return asyncStats_; }
    const compute::ComputeContext& computeContext() const { return compute_; }
    // Systems that run the whole match when the project's data asks for them (HostSystems.h): actor systems on
    // world-space maps (map "colliders" + "spawns"), voxel worlds (rules "voxelGame"). nullptr on grid maps.
    HostSystems* systems() const { return systems_.get(); }
    static bool worldSpaceMap(const Json& map) { return map["colliders"].isArray() && map["spawns"].isArray(); }
    // The HostSystems the data asks for, or nullptr for the grid systems (HostSystems.cpp).
    static std::shared_ptr<HostSystems> makeHostSystems(const Json& rules, const Json& map);
    bool readyToStep(Simulation& sim) { return systems_ ? systems_->readyToStep(sim) : true; }
    std::string name() const { return "game"; }
    void setup(Simulation& sim, const Json& rules, const Json& map);
    void applyCommand(Simulation& sim, const Command& cmd);
    void hashState(Simulation& sim, Hasher& h);
    void hashArchivedState(Simulation& sim, Hasher& h, uint32_t layout);
    void prepareSnapshot(Simulation& sim) {   // world-space: script_ is null
        if (script_) script_->flush(sim);
        collectAvoidance(sim);   // a pipelined ORCA batch still in flight lands in Mobile::plan now
    }
    bool serializeState(Simulation& sim, Archive& a);   // Save.cpp
    uint32_t minimumSaveVersion(const Simulation& sim) const;
    int result(Simulation& sim);
    // Frozen outcome (null / empty until the match has a result). The blob is what hosted battle clients report
    // (NetClient::setResultReporter): result, tick, per player slot / team / alive / units / structures / team score.
    const MatchOutcome* outcome(Simulation& sim) const;
    std::vector<uint8_t> outcomeBlob(Simulation& sim) const;
    double speedScale(Simulation& sim);   // match modes: time limit speed steps, sudden death preview (Modes.cpp)
    // Shared engine hazards (PHYSIS tornadoes): pure damage to on-map units / buildings (Combat.cpp).
    void environmentDamage(Simulation& sim, Entity target, Real amount, Entity source);
    Real environmentWaterDepth(Simulation& sim, Real x, Real z);
    // ---- match modes (Modes.cpp): the effective modes of this match (rules + matchMode preset + map)
    const ModesRules& modes() const { return *modes_; }
    bool modeZone(Simulation& sim, uint8_t player, ModeRect& out) const;   // battle-royal zone of a player (false: none)
    int64_t matchStat(Simulation& sim, uint8_t player, MatchStat key) const;
    int modeLevel(Simulation& sim, uint8_t player, int16_t res) const;     // level index of a resource with levels (-1)
    Real modesLevelStat(Simulation& sim, uint8_t player, uint16_t type, Stat s, Real& mul) const;

    const Rules& rules() const { return *rules_; }
    // map players[i].ai of slot p (preset / knobs for ComputerPlayer), nullptr when out of range
    const TriggerSet& triggers() const { return *triggers_; }
    ScriptEngine* scripts() const { return script_.get(); }   // the Lua VM (standard library + game scripts)
    const NativeModules& native() const { return native_; }
    NativeModules& native() { return native_; }   // LivePatch Stage 35: offerCode (desktop Debug hot reload)   // native modules of this game (hooks: docs/native-modules.md)
    // The map the simulation was set up from when the map had a "generate" block (nullptr otherwise):
    // presentation reads terrainMaterial / heights / regions from it (agent-terrain-gen).
    const Json* generatedMap() const { return generated_.isObject() ? &generated_ : nullptr; }
    GameState& state(Simulation& sim) { return *sim.world().resource<GameState>(); }
    void initProjectileProgram(Simulation& sim, Projectile& p, Vec3 start) const;

    // Native effects use the authoritative stat pipeline, not presentation
    // estimates. No target-specific armor, bonuses, elevation or hit RNG.
    std::optional<Real> currentWeaponDamage(Simulation& sim, Entity caster, size_t slot = 0) const {
        const World& w = sim.world();
        if (!w.alive(caster)) return std::nullopt;
        const auto* unit = w.tryGetConst<Unit>(caster);
        if (!unit || !w.tryGetConst<Owner>(caster) || unit->type >= rules().types.size())
            return std::nullopt;
        const auto& weapons = rules().types[unit->type].weapons;
        if (slot >= weapons.size()) return std::nullopt;
        return fxMax(Real{}, weapons[slot].damage * stat(sim, caster, Stat::Damage));
    }

    // Called only by the existing kill reward owners after eligibility checks.
    // Report actual stock changes after conversion, caps and goods storage.
    void payUnitBounty(Simulation& sim, Entity victim, uint8_t recipient) {
        auto& world = sim.world();
        if (!recipient || recipient >= sideEconomySlots(world) || !world.alive(victim)) return;
        const auto* unit = world.tryGetConst<Unit>(victim);
        const auto* owner = world.tryGetConst<Owner>(victim);
        const auto* transform = world.tryGetConst<Transform>(victim);
        if (!unit || !owner || !transform || unit->type >= rules().types.size()) return;
        const auto& bounty = rules().types[unit->type].bounty;
        if (bounty.empty()) return;
        const uint16_t type = unit->type, victimOwner = owner->player;
        const Entity killer = unit->lastHitBy;
        const Vec3 pos = transform->pos;
        const auto before = sideEconomy(world, recipient).stock;
        for (const auto& amount : bounty) addResource(sim, recipient, amount.res, amount.value);
        const auto& after = sideEconomy(world, recipient).stock;
        for (size_t res = 0; res < after.size() && res < before.size() && res < UINT16_MAX; ++res) {
            const Real credited = after[res] - before[res];
            if (credited <= Real{}) continue;
            SimEvent event{kEvBounty, recipient, victim, killer, q16(credited), pos};
            event.resource = uint16_t(res); event.subjectType = type;
            event.subjectOwner = victimOwner; event.subjectKey = victim.packed();
            sim.emit(event);
        }
    }

    // ---- queries shared with AI, client and editor
    Entity spawn(Simulation& sim, uint16_t type, uint8_t owner, Vec3 pos, bool underConstruction = false);
    // Full placement check for `player` (terrain, blocking, radius, regions, creep, placeOn...).
    bool canPlace(Simulation& sim, uint8_t player, uint16_t type, Vec3 centre, Entity ignore = kNullEntity, std::string* why = nullptr);
    // Footprint cells of a structure centred near `centre` (grid coordinates). On planets (surface given) the
    // footprint lies inside one face; one that would cross a face seam gets x0 = y0 = -1 (never buildable).
    static void footprintAt(const UnitType& t, Vec3 centre, int& x0, int& y0, const Surface* surface = nullptr);
    static Vec3 snapToFootprint(const UnitType& t, Vec3 p, const Surface* surface = nullptr);
    bool requirementsMet(Simulation& sim, uint8_t player, const std::vector<Requirement>& req) const;
    bool canTrain(Simulation& sim, uint8_t player, uint16_t type) const; // requirements + unique
    bool canAffordBuildStart(Simulation& sim, uint8_t player, uint16_t type, int* missing = nullptr) const;
    bool canAfford(Simulation& sim, uint8_t player, const std::vector<Amount>& cost, Real supply = {}, int* missing = nullptr) const;
    bool isVisible(Simulation& sim, uint8_t player, Vec3 p) const;
    // Tests / tools: run the brute-force reference vision instead of the cached one (results are identical;
    // AIVERSE_VISION=ref does the same, AIVERSE_VISION=check runs both and aborts on a difference).
    void setVisionReference(bool on);
    bool visionReference() const { return visionRef_; }
    bool hostile(Simulation& sim, uint8_t a, uint8_t b) const;
    // Authored routes (map "routes", routesData(w).defs non-empty). Then units are sent only between
    // garrisons with an open route (canSend); routeLength = length of line 0, -1 when there is none.
    bool canSend(Simulation& sim, Entity from, Entity to) const;
    Real routeLength(Simulation& sim, Entity from, Entity to) const;
    Real routeAiLength(Simulation& sim, Entity from, Entity to) const;   // slowdown zones count longer; -1: none
    // Flying sends: a garrison with a `flying` status sends along a straight flying route (made on
    // first use) even without a ground route; rows flyRowSpacing apart (lanes.groups flyAll / flySingle).
    bool sendsFlying(Simulation& sim, Entity from) const;
    // Route length within `range` of tower point `tower` (map towersCoverage), 0 when
    // the map has none; and the AI estimates built on it (TowerModule.GetUnitsDamageForSpline / GetDamageBySpline).
    Real towerCoverage(Simulation& sim, Entity from, Entity to, Entity tower, Real range) const;
    int towerUnitsDamage(Simulation& sim, Entity from, Entity to, Entity tower, Real range, Real firePerSecond, int count, Real rowDistance, Real unitSpeed) const;
    int towerDamageBySpline(Simulation& sim, Entity from, Entity to, Entity tower, Real range, Real firePerSecond, Real waveLength, Real unitSpeed) const;
    // Alpha of a route walker at the route ends: the view fades it.
    Real routeAlpha(Simulation& sim, Entity unit) const;
    // Walkers are ordinary unit entities (LaneWalker + Enter order + GroupTag); they never acquire targets themselves.
    // routeWalkerTargets: living hostile walkers inside the query ellipse / sector, nearest first (ties: entity index),
    // for skills that let walkers shoot. Kill them with dealDamage / hp = 0 as any unit: groups count
    // only spawned units, nothing else to keep consistent. routeWalkerDistances: walked / left along its own line.
    std::vector<Entity> routeWalkerTargets(Simulation& sim, const WalkerQuery& q) const;
    bool routeWalkerDistances(Simulation& sim, Entity unit, Real& walked, Real& left) const;
    // Multiscreen (map "screen", routesData(w).screen): the current screen and whether a point is on it (always true
    // without a screen). Garrisons off the screen do not grow. setScreenCenter clamps to the screen bounds.
    bool onScreen(Simulation& sim, Vec3 p) const;            // map "screen", else the env map scroller screen
    bool screenView(Simulation& sim, Vec3& center, Vec2& size) const;   // current screen (either source); false: none
    Vec3 screenCenter(Simulation& sim) const;
    void setScreenCenter(Simulation& sim, Vec3 c);
    Real stat(Simulation& sim, Entity e, Stat s) const;          // effective stat with techs/levels/buffs
    // stat of a type for a player without an entity (GameCore::stat without per-entity parts), + moraleDelta perUnit levels
    Real typeStatWithMorale(Simulation& sim, uint8_t player, uint16_t type, Stat s, int moraleDelta) const;
    // Snapshot registration at setup. A later registration cannot change an active match.
    const AIControllerKind* aiKind() const { return aiKind_.get(); }
    Real typeStat(Simulation& sim, uint8_t player, uint16_t type, Stat s, Real base) const;
    int membersAlive(Simulation& sim, Entity e) const;
    int levelAt(Simulation& sim, Vec3 p) const;
    // Heightfield terrain (rules terrain.model "heightfield"): ground height under p (0 otherwise), and the
    // height advantage of a over b in cliff levels - whole levels on cliff maps, fractional on heightfields.
    Real groundHeight(Simulation& sim, Vec3 p) const;
    Real heightAdvantage(Simulation& sim, Vec3 a, Vec3 b) const;
    Real slopeSpeed(Simulation& sim, Vec3 p, Vec2 dir) const;   // uphill / downhill speed factor (1 off heightfields)
    // p lifted to `h` above the ground (flat: y = ground height + h; planets: along the local up)
    Vec3 lift(Simulation& sim, Vec3 p, Real h) const;
    // ---- planets: what the view / editor / AI call (all no-ops / flat answers on flat maps)
    const Surface* surface(Simulation& sim) const;                // null on flat maps
    // Authoritative staged World barrier, heightfield planets only. Caller
    // owns soil accounting, actor/root/collider reconciliation and replay.
    bool stagePlanetTerrain(World& staged,const Surface& expected,
        uint64_t expectedRevision,const Surface& candidate) const;
    // After the terrain/soil transaction but before its staged World is
    // published. Re-anchor existing ground units; other owners stay explicit.
    bool reconcilePlanetGroundUnits(World& staged,const Surface& previous,
        const std::vector<uint64_t>& preservePose={}) const;
    int bodyOf(Simulation& sim, Vec3 p) const;                     // 0 on flat maps
    // Body centre in world space at a sim tick (circular orbits, Fixed). View: float(world) at tick + alpha.
    Vec3 bodyWorldPosition(Simulation& sim, int body, uint32_t tick) const;
    // World-space position of an entity at a tick: body centre + body-local position; units in transit are
    // interpolated between the departure and arrival shell points.
    Vec3 worldPosition(Simulation& sim, Entity e, uint32_t tick) const;
    // Visibility of a planet cell (body, face, x, y) for a player: 0 unexplored, 1 explored, 2 visible.
    uint8_t cellVision(Simulation& sim, uint8_t player, int body, int face, int x, int y) const;
    bool canTransit(Simulation& sim, Entity e, int body) const;
    int regionAt(Simulation& sim, Vec3 p) const;
    bool canClaim(Simulation& sim, uint8_t player, int region, std::vector<Amount>* cost = nullptr) const;
    Entity findNearestFieldCell(Simulation& sim, Vec3 p, int res, Vec3& out, int maxRadius = 24) const;
    uint8_t teamOf(Simulation& sim, uint8_t player) const;

    // ---- gameplay actions shared by the Lua bindings (game.*) and project C++ modules (GameplayActions.cpp,
    // docs/native-modules.md "Gameplay actions"). One owner: the Lua functions call these. Deterministic; call
    // them only inside the simulation step (NativeModule tick / command / hooks).
    // Living on-map units, entity index order (game.units{owner = ..., type = ...}); -1 = any owner / type.
    std::vector<Entity> unitsOf(Simulation& sim, int owner, int type) const;
    // game.order: kCmdMove / kCmdAttack / kCmdPatrol / kCmdStop / kCmdHold for units of any owners (one
    // command per owner; neutral units get the order directly). A valid target replaces the point.
    void orderUnits(Simulation& sim, std::vector<Entity> units, uint16_t commandType, Vec3 point, Entity target = kNullEntity);
    void declareVictory(Simulation& sim, uint8_t player);                  // game.victory: the player's team wins
    void setVar(Simulation& sim, const std::string& name, Real value);   // game.set_var: trigger variables (HUD {var:NAME})
    // game.buff: a stat modifier on a living unit; seconds 0 = for the rest of the match. False: no Buffs component.
    bool addBuff(Simulation& sim, Entity unit, Stat stat, Real add, Real mul, Real seconds);
    bool transformUnit(Simulation& sim, Entity unit, uint16_t type);      // game.transform; false: unit <-> structure
    void setUnitOwner(Simulation& sim, Entity unit, uint8_t player);      // game.set_owner (0 = neutral): emits kEvCaptured
    // game.message: kEvMessage to `player` (0 = everyone); seconds < 0 / empty style = MatchMessage defaults.
    void postMessage(Simulation& sim, uint8_t player, const std::string& text, Vec3 at = {},
                     float seconds = -1.f, const std::string& style = {});

    // ---- internals (used across implementation files)
    void issue(Simulation& sim, Entity e, const Order& o, bool queue);
    void moveTo(Simulation& sim, Entity e, Vec3 goal, Real radius);
    // Shared flow field toward a goal area of `radius` world units (falls back to moveTo when no field applies).
    void moveToFlow(Simulation& sim, Entity e, Vec3 goal, Real radius);
    void stopMoving(Simulation& sim, Entity e);
    void dealDamage(Simulation& sim, Entity target, Real dmg, uint16_t dmgType, Entity source, uint8_t sourceOwner, const WeaponDef* wd = nullptr);
    Real contactDistance(Simulation& sim, Entity a, Entity b);
    bool pay(Simulation& sim, uint8_t player, const std::vector<Amount>& cost, Real supply, bool emitFail = true);
    void refund(Simulation& sim, uint8_t player, const std::vector<Amount>& cost, Real fraction);
    // free cell around a structure; with `toward` (a rally point) the free cell of the first ring closest to it
    Vec3 freeSpotNear(Simulation& sim, Entity structure, uint8_t layer, const Vec3* toward = nullptr);
    void recomputeMods(Simulation& sim, uint8_t player);
    void castAbility(Simulation& sim, Entity caster, int index, Entity target, Vec3 point);
    bool canCast(Simulation& sim, Entity caster, int index) const;
    Entity placeStructure(Simulation& sim, uint8_t player, uint16_t type, Vec3 centre, Entity builder, bool complete);
    void addResource(Simulation& sim, uint8_t player, uint16_t res, Real amount);
    // Deterministic spot for an auto-placed structure (nearest valid to the player's key/first structure).
    bool findAutoSpot(Simulation& sim, uint8_t player, uint16_t type, Vec3& out);
    std::vector<Amount> autoBuildCost(Simulation& sim, uint8_t player, uint16_t type) const;
    uint32_t ticksUntilWave(Simulation& sim) const;
    // ---- dungeon / territory
    void setTerritory(Simulation& sim, int cell, uint8_t owner);
    int territoryOf(Simulation& sim, uint8_t player) const;
    std::vector<Amount> techCost(Simulation& sim, uint8_t player, uint16_t tech) const; // grows with levels
    bool canUsePlayerAbility(Simulation& sim, uint8_t player, int index) const;
    int roomCellsOf(Simulation& sim, uint8_t player, int room) const;
    void applyEffects(Simulation& sim, Entity caster, uint8_t owner, uint16_t sourceType, const std::vector<EffectDef>& effects, Entity target, Vec3 point);
    void addHeroXp(Simulation& sim, Entity hero, Real xp, uint8_t player);
    // ---- abilities and effects (Effects.cpp, Skills.cpp)
    void applyPayload(Simulation& sim, int payload, const EffectCtx& ctx);
    const AbilityDef& abilityFor(Simulation& sim, Entity e, int index) const;   // level variant of the unit's ability
    const PlayerAbilityDef& playerAbilityFor(Simulation& sim, uint8_t player, int index) const;
    uint32_t statusFlags(Simulation& sim, Entity e) const;                       // union of active status flags
    bool isStunned(Simulation& sim, Entity e) const;
    void addStatus(Simulation& sim, Entity target, int def, Real duration, const EffectCtx& ctx);
    void addPlayerStatus(Simulation& sim, uint8_t player, int def, Real duration, const EffectCtx& ctx);
    int dispel(Simulation& sim, Entity target, uint64_t tags, uint8_t from);    // removed count
    bool castPlayerAbility(Simulation& sim, uint8_t player, int index, Vec3 point, Entity target);
    // The payload of a player ability applied for `player` at once: no cost, cooldown, charges or cast time
    // (scripted casts of native modules and rules). False for an unknown ability / player.
    bool castPlayerAbilityFree(Simulation& sim, uint8_t player, int index, Vec3 point, Entity target);
    // The map this match was set up from (after generation): native modules read their own map keys in setup().
    const Json& matchMap() const { return matchMap_; }
    Real playerStat(Simulation& sim, uint8_t player, Stat s, Real base) const; // player statuses
    std::vector<Entity> groupMembers(Simulation& sim, uint32_t group) const;
    // Where to aim a skill (autocast, auto skills, AI): fills point / target; false when there is nothing worth it.
    bool smartTarget(Simulation& sim, uint8_t player, int payload, TargetKind kind, SmartRule rule, Vec3& point, Entity& target,
                     Vec3 from = {}, Real range = {});
    // ---- settlers economy
    bool isGood(uint16_t res) const;       // stored in buildings (rules.storage == "buildings")
    bool roadConnected(Simulation& sim, Entity a, Entity b);
    std::vector<Amount> upfrontCost(const std::vector<Amount>& cost) const; // the part paid at once (goods are delivered)
    // lanes between garrison buildings a -> b (main lane first), empty when none
    std::vector<int> lanesBetween(Simulation& sim, Entity a, Entity b) const;
    // one unit of `unit` leaves garrison `from` for `target` (lanes / roads / straight, like sysGarrison releases)
    Entity releaseUnit(Simulation& sim, Entity from, Entity target, uint16_t unit, uint8_t owner, uint32_t group);
    // the first effect filter of a payload (through area / projectile / chain delivery) accepts `e` for `owner`
    bool payloadAccepts(Simulation& sim, int payload, Entity e, uint8_t owner) const;
    // false: game code keeps the side in the match (DefeatGuard on its seat entity, ECS-only E4.2); match modes and
    // rDefeat ask it
    bool defeatAllowed(Simulation& sim, uint8_t slot) const { return !sideIf<DefeatGuard>(sim.world(), slot); }
    // the map the match was set up from; kept only for games with native modules (their setup reads its blocks)
    const Json& mapData() const { return matchMap_; }   // same as matchMap()
    // ---- fidelity mechanics (Originals.cpp)
    std::vector<Amount> trainCost(Simulation& sim, uint8_t player, uint16_t type, Real* timeMult = nullptr) const; // growth, free hero, revive
    bool heroAllowed(Simulation& sim, uint8_t player, uint16_t type) const;   // limit and tiers
    bool skillLearned(Simulation& sim, Entity e, int index) const;
    bool canLearn(Simulation& sim, Entity e, int index) const;
    bool inField(Simulation& sim, uint8_t player, int16_t field, Vec3 centre, const UnitType& t) const;
    Real gatherMultFor(Simulation& sim, uint8_t player, int res) const;
    int gatherersAt(Simulation& sim, Entity node) const;
    bool canCrew(Simulation& sim, Entity unit, Entity vehicle) const;

    // ---- agent-mech mechanics (Mech*.cpp)
    bool mechOn(Simulation& sim) const { return rules_->mech.any || sim.world().resource<GameState>()->mechActive; }
    bool applyMechCommand(Simulation& sim, const Command& cmd);   // true: handled (kCmdStance...; smart click on a transport)
    friend void sysMech(Simulation& sim);                                 // stances, retreat, transports
    void hashMech(Simulation& sim, Hasher& h, Entity e);           // per object, only components that exist
    void mechStatMod(Simulation& sim, Entity e, Stat s, Real& add, Real& mul) const;   // retreat speed, cargo arrows, veterancy
    Real mechDamageTaken(Simulation& sim, Entity e, Entity source) const;   // retreat, cover, armor arcs
    bool mechCanAcquire(Simulation& sim, Entity e) const;          // auto-targeting allowed (passive stance, cargo)
    bool mechMayChase(Simulation& sim, Entity e, Vec3 targetPos);  // defensive stance leash
    bool runBoard(Simulation& sim, Entity e, Order& o);
    bool runUnload(Simulation& sim, Entity e, Order& o);
    void mechOnDeath(Simulation& sim, Entity e);                   // a dying transport drops / kills its passengers
    bool board(Simulation& sim, Entity passenger, Entity carrier); // false: no room / not accepted
    void unloadOne(Simulation& sim, Entity carrier, size_t index);
    bool accepts(Simulation& sim, Entity carrier, Entity passenger) const;
    Entity nearestRetreatPoint(Simulation& sim, uint8_t owner, Vec3 from) const;
    bool detected(Simulation& sim, Entity e, uint8_t viewer) const;      // an allied detector reveals it
    bool canSee(Simulation& sim, Entity e, uint8_t viewer) const;
    // Fog memory (rules fogOfWar.memory, FogMemory.cpp): the player's record of `e`, null when it has none.
    const FogMemoryRecord* rememberedObject(const Simulation& sim, uint8_t player, Entity e) const;
    // `e` is alive, on ground the player sees now and not hidden from it (player 0: always).
    bool targetInSight(Simulation& sim, uint8_t player, Entity e) const;        // not invisible to viewer (statuses + detectors)
    bool mechToggle(Simulation& sim, Entity caster, int ability);        // true: a toggle ability, handled
    void mechOnHit(Simulation& sim, Entity target, Entity source, Real dmg);       // veterancy: who hit last
    void mechOnSpawn(Simulation& sim, Entity e, Entity producer);        // rally waypoints
    bool runFollow(Simulation& sim, Entity e, Order& o);
    bool applyMechCommand2(Simulation& sim, const Command& cmd);    // guard, follow, rally waypoints
    void mechTick(Simulation& sim);                                  // veterans, toggles
    void mechVeteranKill(Simulation& sim, Entity victim);
    // combat / economy models (Combat.cpp)
    // stage 2 (MechWorld.cpp, MechEconomy.cpp, MechGroups.cpp)
    bool applyMechCommand3(Simulation& sim, const Command& cmd);
    void mechTickWorld(Simulation& sim);          // gates, bridges, hazards, cycles, docks
    void mechTickEconomy(Simulation& sim);        // traders, prices, deck setup
    void mechTickGroups(Simulation& sim);         // formation speeds, merges
    bool mechUseAmmo(Simulation& sim, Entity e, size_t weapon);
    bool runRearm(Simulation& sim, Entity e, Order& o);
    bool runTrade(Simulation& sim, Entity e, Order& o);
    bool runPickItem(Simulation& sim, Entity e, Order& o);
    bool runMerge(Simulation& sim, Entity e, Order& o);
    bool mechDeckAllows(Simulation& sim, uint8_t player, int ability, Vec3 point) const;
    bool mechInHand(Simulation& sim, uint8_t player, int ability) const;
    void mechDeckPlayed(Simulation& sim, uint8_t player, int ability);
    void mechDropItems(Simulation& sim, Entity victim);
    void mechBridgeDied(Simulation& sim, Entity e);
    void hashMechGlobal(Simulation& sim, Hasher& h);
    Real marketPrice(Simulation& sim, int res) const;
    void mechSetup(Simulation& sim, const Json& map);   // decks, prices, alliances (after setupMap)
    void registerLiveEdits(Simulation& sim);
    void registerLiveRules(Simulation& sim);   // also the LivePatch live data owners "rules" and "native:<id>"   // LivePatch object-edit writers for built-in components (LiveEdits.cpp)
    void mechTunnelGather(Simulation& sim, Entity tunnel);   // pull the network's passengers into this exit
    bool applyMechEconomyCommand(Simulation& sim, const Command& cmd);   // market, trade, tribute, diplomacy, items
    void campaignAction(Simulation& sim, const TrigAction& a, const std::vector<uint8_t>& players, Entity unit, Vec3 at);
    // stage 3 (MechTactics.cpp, MechSociety.cpp)
    bool mechOnFire(Simulation& sim, Entity e, size_t weapon, Entity target);   // turret aim, ammo, suppression, crews, craters
    void mechTickTactics(Simulation& sim);     // suppression decay, turrets, crush
    void mechTickSociety(Simulation& sim);     // growth, autonomy, rounds
    void mechTacticsDeath(Simulation& sim, Entity e);   // ruins, infection
    bool mechSwitchedOff(Simulation& sim, Entity e) const;   // unpowered / unstaffed structures
    Real mechIncomeMult(Simulation& sim, Entity e) const;
    bool mechPowered(Simulation& sim, uint8_t player, Vec3 at) const;
    Real staffFraction(Simulation& sim, Entity e) const;
    bool applyMechSocietyCommand(Simulation& sim, const Command& cmd);   // bounty, garrison-paid upgrades
    // stage 4 (MechBattle.cpp): morale, rout, fatigue, charge, supply
    void mechTickBattle(Simulation& sim);
    void mechMoraleHit(Simulation& sim, Entity target, Entity source, Real dmg);
    void mechMoraleDeath(Simulation& sim, Entity victim);
    bool mechBattleFire(Simulation& sim, Entity e);      // false while routing; starts a charge
    void mechBattleStat(Simulation& sim, Entity e, Stat s, Real& mul) const;
    bool mechRouting(Simulation& sim, Entity e) const;
    Real moraleMaxOf(uint16_t type) const;
    // logistics (MechLogistics.cpp): belts, producers, crafters
    void mechTickLogistics(Simulation& sim);
    bool applyMechLogisticsCommand(Simulation& sim, const Command& cmd);
    void mechLogisticsSetup(Simulation& sim, const Json& map);
    void hashLogistics(Simulation& sim, Hasher& h);
    // turn-based mode (MechTurns.cpp)
    void mechTickTurns(Simulation& sim);
    bool mechTurnCommand(Simulation& sim, const Command& cmd);   // true: swallowed (not your turn) or handled (end turn)
    bool mechTurnFire(Simulation& sim, Entity e);
    void mechTurnStat(Simulation& sim, Entity e, Stat s, Real& mul) const;
    uint8_t turnPlayer(Simulation& sim) const;
    // free 3D flight (MechSpace.cpp)
    void mechAltitudeCommand(Simulation& sim, const Command& cmd);
    void mechTickAltitude(Simulation& sim);
    Real mechContact3D(Simulation& sim, Entity a, Entity b);
    bool genericSeparation = false;   // tests: compare the BA separation against the generic loop
    // BA: separation of overlapping units with a per-cell grid and flat arrays (exactly the pushes of sysMovement)
    void mechSeparation(Simulation& sim, const std::vector<Real>& weight, const std::vector<uint8_t>& anchored, Real deadZone, size_t,
                        const std::function<void(Entity, Vec3)>& push);
    // BA: a big attack-move group forms a block of rows facing the goal instead of one wide arc (MechBattle.cpp)
    void mechArmyBlock(Simulation& sim, const std::vector<Entity>& sortedByLateral, Vec3 target, Vec3 dir, Vec3 perp, Real spacing,
                       std::vector<std::pair<Entity, Vec3>>& out);
    void mechWaveRoute(Simulation& sim, Entity e, const std::vector<Vec3>& route);

private:
    std::shared_ptr<HostSystems> systems_;   // whole-match systems chosen by data (HostSystems.h)
    std::shared_ptr<const ModesRules> modes_ = std::make_shared<ModesRules>();   // = world resource ModesConfig (Modes.cpp)
    // gameplay time scale (trigger variable "gameplay_scale"): whether this tick runs the gameplay
    // systems; recomputed from the (hashed, saved) variables at the start of every tick
    bool gameplayRun_ = true;
    void gameplayClock(Simulation& sim);
    void modesSetup(Simulation& sim, const Json& rulesJson, const Json& map);
    friend void sysModes(Simulation& sim);
    void hashModes(Simulation& sim, Hasher& h);
    friend bool ioModesState(GameCore& m, Simulation& sim, Archive& a);
    std::shared_ptr<const AIControllerKind> aiKind_;
    void notePointProduced(Simulation& sim, Entity e, int n);   // Hypnosis.cpp: per point produced units (controllers with pointStats)
    bool hypnotisedSend(Simulation& sim, const Command& cmd);   // Hypnosis.cpp: kCmdSend out of a hypnotised garrison
    Json generated_;                 // generated map (see generatedMap())
    void setupMap(Simulation& sim, const Json& map);
    void setupLiquids(Simulation& sim, const Json& map);   // map "liqua" (engine/fluid)
    // ---- planets (Planets.cpp)
    void setupWorld(Simulation& sim, const Json& map);               // world block -> Surface + stacked grid
    Vec3 mapPos(Simulation& sim, const Json& p) const;               // [x, z] / [x, y, z] or {"body", "face", "x", "y"}
    void moveSphere(Simulation& sim);                                // movement + separation on planet surfaces / shells
    bool visionRef_ = false; // per-host test/tool selection only, not simulation state
    void applyTransit(Simulation& sim, const Command& cmd);
    void hashWorld(Simulation& sim, Hasher& h);
    // systems
    friend void sysEconomy(Simulation& sim);
    friend void sysProduction(Simulation& sim);
    friend void sysConstruction(Simulation& sim);
    friend void sysGarrison(Simulation& sim);
    friend void sysOrders(Simulation& sim);
    friend void sysTargeting(Simulation& sim);
    friend void sysMovement(Simulation& sim);
    friend void sysWeapons(Simulation& sim);
    friend void sysProjectiles(Simulation& sim);
    friend void sysAbilities(Simulation& sim);
    friend void sysDeath(Simulation& sim);
    friend void sysDungeon(Simulation& sim);     // Dungeon.cpp: jobs, needs, portals, territory, possession
    void setupDungeon(Simulation& sim, const Json& map);
    void applyDungeonCommand(Simulation& sim, const Command& cmd);
    bool runDig(Simulation& sim, Entity e, Order& o);
    bool runClaimCell(Simulation& sim, Entity e, Order& o);
    bool runNeed(Simulation& sim, Entity e, Order& o);
    bool campaignGuardCanTarget(World& world, Entity guard, Entity target) const;
    Entity stepCampaignFight(Simulation& sim, Entity fighter, uint8_t owner);
    void movePossessed(Simulation& sim);
    void moveAgents(Simulation& sim);     // Avoidance.cpp: path following with ORCA avoidance and yielding
    void recomputeRooms(Simulation& sim);
    void roomEconomy(Simulation& sim);
    void hashDungeon(Simulation& sim, Hasher& h);
    void applyEffect(Simulation& sim, const EffectDef& e, int list, int index, EffectCtx ctx);
    std::vector<Entity> effectTargets(Simulation& sim, const EffectDef& e, const EffectCtx& ctx);
    std::vector<uint8_t> effectPlayers(Simulation& sim, const EffectDef& e, const EffectCtx& ctx);
    bool filterOk(Simulation& sim, const TargetFilter& f, Entity e, uint8_t owner, Entity caster) const;
    void effectGarrison(Simulation& sim, const EffectDef& e, EffectCtx& ctx, const std::vector<Entity>& targets);
    void effectGroup(Simulation& sim, const EffectDef& e, EffectCtx& ctx, const std::vector<Entity>& targets);
    void effectPlayer(Simulation& sim, const EffectDef& e, EffectCtx& ctx);
    friend void sysEffects(Simulation& sim);     // statuses, areas, channels, player skills
    void tickAreas(Simulation& sim);
    void tickStatuses(Simulation& sim);
    void tickPlayerSkills(Simulation& sim);
    void impactProjectile(Simulation& sim, Entity p);
    const ProjectileFlight* projectileFlight(const Projectile& p) const;
    const WeaponDef* projectileWeapon(const Projectile& p) const;   // the weapon a shot came from (also bullet perk variants)
    int liveResult(Simulation& sim);                 // the result the state shows now (result(): frozen once decided)
    void freezeOutcome(Simulation& sim);             // "outcome" system: latches the first result + its report blob
    void bakeProjectileProgram(Projectile& p, const ProjectileFlight& f) const;
    friend void sysProjectilePrograms(Simulation& sim, const std::vector<Entity>& projectiles);
    // skill objects (SkillObjects.cpp): objects spawned from units, goals, magnets, death payloads
    bool spawnSkillObjects(Simulation& sim, const EffectDef& e, int list, int index, const EffectCtx& ctx);
    void spawnArea(Simulation& sim, const EffectDef& e, int list, int index, const EffectCtx& ctx, Vec3 at, Entity source);
    void spawnProjectile(Simulation& sim, const EffectDef& e, int list, int index, const EffectCtx& ctx, Vec3 start, Entity source);
    Entity resolveGoal(Simulation& sim, uint8_t goal, const EffectCtx& ctx, Entity source, Vec3 from);
    bool areaArrival(Simulation& sim, Entity a, Real step);   // goal motion; true when arrived
    void areaFinished(Simulation& sim, Entity a, bool usedUp);
    void effectPull(Simulation& sim, const EffectDef& e, const EffectCtx& ctx, const std::vector<Entity>& targets);
    bool runPull(Simulation& sim, Entity e, Order& o);          // Enter orders of pulled units; true when inside
    void tickSkillObjects(Simulation& sim);
    void noteDeathInAreas(Simulation& sim, Entity dead, Vec3 pos);
    void flushAreaDeaths(Simulation& sim);
    void hashSkillObjects(Simulation& sim, Hasher& h);
    int* budgetCounter(Simulation& sim, const EffectCtx& ctx);
    bool routeFilterOk(Simulation& sim, uint8_t route, Entity unit, const EffectCtx& ctx);
    void onUnitReleased(Simulation& sim, Entity from, Entity unit);   // a garrison sent a unit out (onSpawn, hypnosis)
    bool skillSend(Simulation& sim, Entity from, Entity to, uint8_t player);   // teleport sends; true: handled
    bool hypnoticSend(Simulation& sim, const Command& cmd);           // sends from a structure the player commands
    bool silencedFor(Simulation& sim, uint8_t player, int index) const;
    void endCaptureStatuses(Simulation& sim, Entity s);
    Real levelOfStock(int16_t res, Real stock) const;   // resource levels (morale stars), fractional
    Real stockOfLevel(int16_t res, Real level) const;
    void tickTransfers(Simulation& sim);
    bool everyDue(Simulation& sim, const EffectDef& e, const EffectCtx& ctx);
    void garrisonSend(Simulation& sim, const EffectDef& e, const EffectCtx& ctx, const std::vector<Entity>& targets);
    void payDeathGain(Simulation& sim, Entity unit, uint8_t owner);
    void swapRandom(Simulation& sim, const EffectDef& e, const EffectCtx& ctx, Entity h);
    void closeGroups(Simulation& sim, const std::vector<Entity>& structures);
    void areaOrbit(Simulation& sim, Entity a);
    void staggerCast(Simulation& sim, int list, int index, const EffectCtx& ctx, Entity target, Real delay);
    void staggerCastAt(Simulation& sim, int list, int index, const EffectCtx& ctx, Vec3 at, Real delay);
    void setupSkills(Simulation& sim, const Json& map);
    void hashEffects(Simulation& sim, Hasher& h);
    void enterGarrison(Simulation& sim, Entity unit, Entity structure);   // assault / reinforce with statuses (advanced)
    Real rollAmount(Simulation& sim, const EffectDef& e);
    friend void sysSettlers(Simulation& sim);    // Settlers.cpp: workshops, carriers, storehouse stock, roads
    void applySettlersCommand(Simulation& sim, const Command& cmd);
    bool runHaul(Simulation& sim, Entity e, Order& o);
    void recomputeRoads(Simulation& sim);
    void depositGoods(Simulation& sim, uint8_t player, uint16_t res, Real amount);
    void withdrawGoods(Simulation& sim, uint8_t player, uint16_t res, Real amount);
    void syncStorehouses(Simulation& sim);
    void hashSettlers(Simulation& sim, Hasher& h);
    friend void sysLanes(Simulation& sim);       // Lanes.cpp
    void rebuildLanes(Simulation& sim);
    void rebuildLanesSphere(Simulation& sim, const std::vector<Entity>& nodes);   // planets: same-body pairs, on the surface
    bool runLaneWalk(Simulation& sim, Entity e, Order& o);
    // authored routes / row groups / multiscreen (Routes.cpp)
    void setupRoutes(Simulation& sim, const Json& map, const std::vector<Entity>& placed);
    void rebuildRoutes(Simulation& sim);
    friend void sysRoutes(Simulation& sim);
    friend void sysSendGroups(Simulation& sim);
    bool sendAlongRoute(Simulation& sim, Entity from, Entity to, uint8_t player, int n);
    void tagReleased(Simulation& sim, Entity unit, uint32_t group, Entity from, Entity to);   // Economy.cpp
    void ioRoutes(Archive& a, GameState& gs);
    void hashRoutes(Simulation& sim, Hasher& h);
    std::vector<int> routeLanes(Simulation& sim, Entity from, Entity to, bool flying) const;   // ground lanes of an open route / flying lanes
    std::vector<int> flyingLanes(Simulation& sim, Entity from, Entity to);                   // made on first use
    int routeIndex(Simulation& sim, Entity a, Entity b) const;
    void startRouteWalk(Simulation& sim, Entity unit, int lane);
    bool attackSlot(Simulation& sim, Entity e, Entity target, Real range, Vec3& out); // melee surround
    void moveToVia(Simulation& sim, Entity e, Vec3 goal, Real radius, bool aroundAllies);
    // A unit's path to m.goal (Units.cpp): rules movement.pathRequests "sync" runs findPath now; "async" queues the
    // search (Mobile::pathWait) and servePathWaits runs the waiting searches through the NAV path request scheduler.
    void unitPath(Simulation& sim, Entity e, Mobile& m, const UnitType& t, Vec3 from, int maxNodes, int clearance, bool soft, int8_t priority);
    void servePathWaits(Simulation& sim);

    // fidelity mechanics hooks (Originals.cpp)
    friend void sysOriginals(Simulation& sim);
    void hashOriginals(Simulation& sim, Hasher& h);
    void economyOriginals(Simulation& sim);                         // fields, upkeep per resource, territory income
    Real mitigate(Simulation& sim, Entity target, Real raw, const WeaponDef* wd, uint16_t dmgType);   // the damage pipeline
    void classDamage(Simulation& sim, Entity attacker, size_t weapon, Entity target, Real& dmg, uint16_t& dmgType) const;   // classes model
    void afterHit(Simulation& sim, Entity target, Entity source, const WeaponDef* wd, bool killed);
    void onDeathOriginals(Simulation& sim, Entity e, uint8_t owner, Vec3 pos, bool silent);
    void onHeroSpawn(Simulation& sim, Entity e, uint8_t owner);
    void gainOn(Simulation& sim, uint8_t player, Real ResourceDef::*field, Real count);
    bool crewEnter(Simulation& sim, Entity unit, Entity vehicle);
    void applyLearn(Simulation& sim, Entity e, int index);
    Real playerModsStat(Simulation& sim, uint8_t player, uint16_t type, Stat s, Real& mul) const;
    bool runOrder(Simulation& sim, Entity e, Order& o);
    bool runGather(Simulation& sim, Entity e, Order& o);
    bool runBuild(Simulation& sim, Entity e, Order& o);
    Entity findNearestDropoff(Simulation& sim, uint8_t owner, Vec3 p, int res);
    Entity findNearestResource(Simulation& sim, uint8_t owner, Vec3 p, int res, Real maxDist);
    void grantKill(Simulation& sim, Entity victim, uint8_t killer);

    // rules.json of this match, read-only after setup; the same object is the world resource RulesConfig (gameRules(w)).
    // Setup alone edits it before the first tick; live rules tuning swaps in a new copy (LiveEdits.cpp).
    std::shared_ptr<Rules> rules_ = std::make_shared<Rules>();
    std::shared_ptr<const TriggerSet> triggers_ = std::make_shared<TriggerSet>();   // = world resource TriggersConfig
    void assaultOriginals(Simulation& sim, Entity unit, Entity structure);   // gains for units lost in an assault
    void captureOriginals(Simulation& sim, Entity structure, uint8_t from, uint8_t to);
    void flushDeathSpawns(Simulation& sim);
    struct OrcaGpuDeleter { void operator()(nav::OrcaGpuBatch* p) const; };   // Avoidance.cpp
    compute::ComputeContext compute_{};                // setCompute: host-owned profiler and policy (not sim state)
    gfx::Device* computeDevice_ = nullptr;             // host-owned dedicated compute device
    std::unique_ptr<nav::OrcaGpuBatch, OrcaGpuDeleter> orcaGpu_;   // GPU ORCA buffers on computeDevice_
    gfx::Device* asyncDevice_ = nullptr;               // setAsyncCompute: host's device with resident compute
    std::unique_ptr<nav::OrcaGpuBatch, OrcaGpuDeleter> orcaAsync_;   // asynchronous ORCA batches on asyncDevice_
    struct AvoidanceJob;   // Avoidance.cpp: the pipelined ORCA batch of the last tick (not sim state)
    struct AvoidanceJobDeleter { void operator()(AvoidanceJob* p) const; };
    std::unique_ptr<AvoidanceJob, AvoidanceJobDeleter> avoidanceJob_;
    uint64_t avoidanceJobSeq_ = 0;
    AsyncComputeStats asyncStats_;
    void collectAvoidance(Simulation& sim);   // Avoidance.cpp: the batch's velocities into Mobile::plan
    void setOrcaAvailability();
    struct LiquaGpuDeleter { void operator()(fluid::LiquaGpuStepper* p) const; };   // GameCore.cpp
    std::unique_ptr<fluid::LiquaGpuStepper, LiquaGpuDeleter> liquaGpu_;   // LIQUA substeps on computeDevice_
    void setLiquaCompute();   // setCompute: GPU availability of "fluid.liqua_substep" (GameCore.cpp)
    std::vector<NativeDefinition> nativeDefinitions_;
    NativeModules native_;
    bool nativeFiltering_ = false;   // inside NativeModule::filterCommand's re-entry (never set between commands)
    Json matchMap_;                  // see matchMap()
    std::shared_ptr<const Json> liveRulesBase_;   // rules JSON parsed by setup (LivePatch rules tuning, LiveEdits.cpp)
    std::unique_ptr<ScriptEngine> script_; // Lua VM (Script.h); its persistent state is the ScriptStore resource
    // foundations, traps, group teleports, charge effects (Fidelity.cpp)
    friend void sysFidelity(Simulation& sim);
    void hashFidelity(Simulation& sim, Hasher& h);
    void spawnFidelity(Simulation& sim, Entity e, bool underConstruction);   // slabs pave, weathering, hidden traps
    void builtFidelity(Simulation& sim, Entity e);                           // construction finished
    void deathFidelity(Simulation& sim, Entity e);                           // foundation under a destroyed structure
    void effectFidelity(Simulation& sim, const EffectDef& e, EffectCtx& ctx);
    void takePoint2(Simulation& sim, uint8_t player, int64_t param);
public:
    // pointPair player abilities: kCmdPlayerAbility param = index | packPoint2(second point)
    static int64_t packPoint2(Vec3 p);
    bool pairTarget(Simulation& sim, uint8_t player, int payload, Vec3& from, Vec3& to);   // AI: own group -> enemy base
    Real spotScoreFidelity(Simulation& sim, uint8_t player, uint16_t type, int x0, int y0, Vec2 d, Vec2 away);   // findAutoSpot: slabs, pads, traps (>= 1<<19: skip)
    int bareCells(Simulation& sim, uint8_t player, int x0, int y0, int w, int h) const;
};

// Shared by script queries and systems installed on a GameCore simulation.
inline GameCore& hostOf(Simulation& sim) { return sim.module().as<GameCore>(); }

} // namespace aiverse::game
