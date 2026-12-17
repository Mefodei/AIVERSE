#pragma once
#include "engine/sim/Simulation.h"
#include "engine/mechanics/world/SpatialWorld.h"
#include <cstddef>
#include <deque>
#include <map>
#include <set>
#include "ActorSystems.h"
#include "ActorComponents.h"
#include "engine/mechanics/world/CollisionStream.h"
#include "engine/mechanics/world/VehicleRegionTransfer.h"
#include "engine/mechanics/world/RegionMoveRequests.h"
#include "engine/mechanics/world/RegionDirtyQueue.h"
#include "engine/mechanics/world/SimulationLod.h"
#include "engine/mechanics/world/RegionLifecycleRuntime.h"
#include "engine/mechanics/Melee.h"
#include "engine/mechanics/laststanding/LastStanding.h"
#include "engine/toolkit/Gear.h"
#include "engine/toolkit/BuildingGen.h"
#include "engine/mechanics/VehicleData.h"
#include "engine/mechanics/RaceSessionData.h"
#include "engine/vehicles/VehicleRace.h"
#include <optional>
#include <span>
#include <utility>

#include "../sim/HostSystems.h"
namespace aiverse::actor {
constexpr uint32_t kBuildingColliderBase=0x40000000;
constexpr uint32_t kRotatedColliderBase=0x50000000;   // triangles of map colliders with a "yaw" (12 per box)   // collider ids of map `buildings` (building-gen)
struct WeaponConfig {
    int32_t damage=25,magazine=30,reserve=120;
    uint32_t interval=6,reloadTicks=120;
    Real range=300_fx,spread{},hipSpread{},moveSpread{},recoil{},bulletSpeed{},bulletGravity=10_fx,penetration{};
    Real headMultiplier=2_fx,limbMultiplier=Real::fromRatio(3,4);
    int32_t price=600;
    uint32_t pellets=1,switchTicks=15;
    bool automatic=true;
    std::string nameKey="actor.weapon.rifle";
    projectile::ProjectileFlight flight;
};
// Opt-in close combat (`fps.melee`); timing and hit history use the shared melee-combat library.
struct MeleeConfig {
    bool enabled=false;
    int32_t damage=50;
    uint32_t windup=6,active=4,recovery=12,bufferTicks=8,parryTicks=8,staggerTicks=30;
    Real range=2_fx,radius=Real::fromRatio(3,10),guardTurns=Real::fromRatio(1,8),lockRange=8_fx;
};
struct Config {
    uint32_t tickRate=60,snapshotRate=20,maxPlayers=100,rewindTicks=12,inputTimeout=15;
    Real interestRadius=250_fx,worldLimit=100000_fx;
    MotorConfig motor; WeaponConfig weapon;SystemsConfig systems;MeleeConfig melee;
    std::vector<WeaponConfig> weapons;
    std::string mode="deathmatch"; // deathmatch / elimination / lastStanding (legacy "battleRoyale") / bomb (a map "race" decides the round itself)
    uint32_t respawnTicks=180,roundTicks=7200,zoneStart=1800,zoneDuration=7200;
    Vec3 zoneCenter{};Real zoneRadius=2000_fx,zoneEndRadius=10_fx;
    int32_t zoneDamage=5;
    bool friendlyFire=false;
    // Opt-in rules `lastStanding` (legacy `royale`; last-standing package; a map's own block replaces it): phased zone, air
    // insertion, bombardment, supply drops and standings. `crate` = items of a landed supply drop.
    std::optional<lib::mechanics::LastStandingRules> lastStanding;
    // Opt-in rules `locomotion` (character-locomotion package, the locomotion.* keys of docs/gameplay-settings.md):
    // characters move through the mode machine (dash, wall slide, wall run, grapple, slopes) instead of the plain
    // motor. The motor's speed, jumpSpeed and gravity still apply; absent = the plain motor, unchanged bytes.
    std::optional<lib::mechanics::LocomotionModeConfig> locomotion;
    std::vector<Item> crate;
    // Opt-in `fps.gear` (gear-tiers package): tiered helmets / vests / backpacks as loot type 200 + id.
    lib::systems::GearCatalog gear;
    // Opt-in `fps.vehicleTypes` (vehicle-controllers JSON): map vehicles with a `type` drive with the package's
    // controller and seats (driver, passengers, gunners); vehicles without one keep the arcade car.
    std::optional<lib::mechanics::VehicleDefinitions> vehicleTypes;
    // Opt-in `actor.vehicleCollisions` (true or {"restitution": 0..1}, needs vehicleTypes): typed vehicles collide with
    // each other (shared pair rule vehicleResolvePair, crash damage as against walls). Absent: they pass through each
    // other as before, unchanged bytes.
    std::optional<Real> vehicleCollisions;
    // Opt-in `fps.bots` (bots-combatant settings): map players with "bot": true use the library controller with
    // regional navmeshes, loot / heal / zone goals instead of the reference fallback bot.
    Json bots;
    world::SimulationLodConfig simulationLod;
};
// Last pass of the opt-in region residency selector (rules.regionOwnership.residency).
// Host-local diagnostics, never saved, hashed or rolled back.
struct RegionResidencyDiagnostics {
    uint32_t tick=0,observers=0,dormant=0,dormantCells=0,wakes=0,mixedWakes=0,parkRequests=0,cancelled=0;
};
// Last-standing run (empty when fps.lastStanding is absent). Slot i-1 indexes divers / credit.
struct LastStandingRun {
    bool enabled=false;
    lib::mechanics::SafeZoneState zone;lib::mechanics::BombardmentState bombardment;lib::mechanics::SupplyDropState drops;
    lib::mechanics::InsertionFlight flight;std::vector<lib::mechanics::SkydiverState> divers;lib::mechanics::LastStandingStandings standings;
    std::vector<uint8_t> lastAttacker,lastWeapon;
    std::vector<lib::mechanics::KillFeedEvent> feed;   // the last 6 kill-feed lines for the HUD
    bool operator==(const LastStandingRun&)const=default;
};
// What one client needs to draw the last-standing match (zone ring + timer, carrier, own phase, counts, hazards).
struct LastStandingView {
    bool enabled=false;uint8_t stage=0,phase=0,divePhase=3;uint32_t ticksLeft=0;uint16_t alive=0,teamsIn=0,placement=0,kills=0;
    lib::mechanics::LastStandingCircle circle,target;Vec3 carrier{};bool bombardment=false;lib::mechanics::LastStandingCircle bombArea;std::vector<Vec3> crates;
    std::vector<lib::mechanics::KillFeedEvent> feed;bool finished=false,doorOpen=false,outside=false;int32_t winner=0;uint16_t teams=0;
    bool operator==(const LastStandingView&)const=default;
};
void io(Archive&,LastStandingView&);
// One rewind frame: every character as it was at `tick` (lag-compensated hitscan).
struct HistoryFrame { uint32_t tick=0; std::vector<CharacterSnapshot> characters; };
// World resource with the match-level data. Characters, projectiles, loot and vehicles are entities
// (ActorComponents.h); read them through the ActorHost accessors.
struct State {
    std::deque<HistoryFrame> history;
    uint32_t round=1; int32_t winner=0;
    uint32_t nextObject=1;   // next id of a projectile / loot item / vehicle (ascending id = deterministic order)
    RoundState match;
    LastStandingRun lastStanding;
};
// Portable resource codec: same canonical match fields, no runtime handles.
void io(Archive&,State&);
Config readConfig(const Json& rules);
Command command(uint8_t slot,const Input& input);
bool decodeInput(const Command& command,Input& input);
Vec3 direction(Real yaw,Real pitch);
struct BotHost;   // ActorBots.cpp: bot settings and regional navmeshes (derived from collision, never saved)
// Actor systems (characters, weapons, projectiles, vehicles, lastStanding, race, bots) on world-space maps.
// game::GameCore owns one and runs it when the map is world-space (colliders + spawns).
class ActorHost final {
public:
    // Limits of the dynamic object pools (spawns beyond them are dropped).
    static constexpr size_t kMaxProjectiles=256,kMaxLoot=256,kMaxVehicles=32;
    void setup(Simulation&,const Json&,const Json&);
    void applyCommand(Simulation&,const Command&);
    void hashState(Simulation&,Hasher&);
    bool serializeState(Simulation&,Archive&);
    uint32_t minimumSaveVersion(const Simulation&) const;
    int result(Simulation& sim) { return state(sim).winner; }
    const Config& config() const { return config_; }
    // Runtime-only storage audit and content-specific portable validation.
    static std::vector<uint32_t> portableDerivedResourceTypes();
    bool validatePortableWorld(const World&,uint32_t tick)const;

    const world::SpatialWorld& collision() const { return collision_; }
    const std::shared_ptr<const world::LocomotionMap>& locomotionMap() const { return locomotionMap_; }
    void setContentReader(world::AssetReader);
    bool readyToStep(Simulation&);
    const world::AsyncChunkStream::Status* streamingStatus()const{return streamedCollision_?&streamedCollision_->status():nullptr;}
    // Derived navigation generation for diagnostic/acceptance tests only.
    // No mutable simulation state is affected by rebuilding a navmesh.
    uint64_t navigationRebuilds()const{return navigationRebuilds_;}
    bool streamedContentIntegrityFailed()const{return streamedCollision_&&streamedCollision_->contentIntegrityFailed();}
    uint64_t navigationCollisionRevision()const{return navigationCollisionRevision_;}
    const std::string& navigationReadinessError()const{return navigationReadinessError_;}
    const std::string& collisionAdmissionError()const{return collisionAdmissionError_;}

    // Match-level data (round, winner, nextObject, match, lastStanding, history).
    State& state(Simulation& sim) const { return *sim.world().resource<State>(); }
    const State& state(const Simulation& sim) const { return *sim.world().resourceConst<State>(); }
    // Characters: one entity per player slot (1..characterCount), iterated in slot order.
    size_t characterCount(const Simulation& sim) const;
    Entity characterEntity(const Simulation& sim,uint8_t slot) const;   // kNullEntity for an invalid slot
    CharacterRef character(Simulation& sim,uint8_t slot) const;          // throws std::out_of_range for an invalid slot
    ConstCharacterRef character(const Simulation& sim,uint8_t slot) const;
    CharacterSnapshot snapshot(const Simulation& sim,uint8_t slot) const;
    std::vector<CharacterSnapshot> snapshots(const Simulation& sim) const;
    template<class Fn> void forEachCharacter(Simulation& sim,Fn&& fn) const {
        for(size_t slot=1,n=characterCount(sim);slot<=n;++slot)fn(character(sim,uint8_t(slot)));
    }
    template<class Fn> void forEachCharacter(const Simulation& sim,Fn&& fn) const {
        for(size_t slot=1,n=characterCount(sim);slot<=n;++slot)fn(character(sim,uint8_t(slot)));
    }
    // Per-slot gear (nullptr without `fps.gear`).
    lib::systems::GearLoadout* gear(Simulation& sim,uint8_t slot) const;
    const lib::systems::GearLoadout* gear(const Simulation& sim,uint8_t slot) const;
    // Locomotion mode state of a character (rules `locomotion`); nullptr without it.
    const LocomotionBody* locomotion(const Simulation& sim,uint8_t slot) const;
    // Dynamic objects in ascending id (= creation order). Entities carry Projectile / Loot / Vehicle
    // (+ VehicleDrive on typed vehicles); the value variants return copies for read-only consumers.
    std::vector<Entity> projectileEntities(const Simulation& sim) const;
    std::vector<Entity> lootEntities(const Simulation& sim) const;
    std::vector<Entity> vehicleEntities(const Simulation& sim) const;
    std::vector<Projectile> projectiles(const Simulation& sim) const;
    std::vector<Loot> loot(const Simulation& sim) const;
    std::vector<Vehicle> vehicles(const Simulation& sim) const;
    Entity vehicleEntity(const Simulation& sim,uint32_t id) const;   // kNullEntity when absent
    // Presentation reads (V1 visuals, engine/view/VehicleBodyPresentation.h): the shared vehicle type of a typed
    // vehicle, and the last step telemetry of a vehicle (wheel compressions over kerbs, surfaces, skids). The telemetry
    // is a view cache filled by ActorVehicleSystems::stepped: never saved, hashed or read by the simulation; null before the
    // vehicle's first step or for untyped vehicles.
    const vehicles::VehicleType* vehicleType(int64_t type) const { return drive_.type(type); }
    const lib::mechanics::VehicleTelemetry* vehicleTelemetry(Entity vehicle) const {
        return vehicleTelemetry_.hasEntity(vehicle) ? vehicleTelemetry_.tryGet(vehicle.index) : nullptr;
    }
    // Thin world-space host adapter: resolve integer seat slots to real
    // CharacterIndex ECS entities, then use shared vehicle group validation.
    bool vehicleRegionGroup(const Simulation& sim,Entity vehicle,
                            world::VehicleRegionGroup& out,
                            std::string* error=nullptr) const;
    // Resolves the actual world-space components; no duplicate Transform.
    static world::RegionPositionReader regionPositionReader();
    // Requires opt-in regionOwnership in rules and destination collision/nav
    // readiness, then transfers the complete shared-vehicle occupant group.
    bool transferVehicleRegion(Simulation& sim,Entity vehicle,
                               world::Cell from,world::Cell to,
                               std::string* error=nullptr);
    // Run at a structural ECS tick boundary after actor and vehicle systems.
    // Opt-in only; tracks live spawn/retire/movement in the region ledger.
    void synchronizeRegionOwnership(Simulation& sim);
    void invalidateRegionOwnershipCaches(Simulation& sim);
    // Explicit lifecycle observations from authoritative game/owner systems.
    // Does not replace legacy full-pool scanning until every writer migrates.
    bool reportRegionChange(Simulation& sim,Entity entity,
                            world::RegionDirtyKind kind);
    // Hot owner callback: mark Move only when the canonical position crosses
    // the actor's current stable ledger cell. Avoid per-frame dirty churn.
    bool reportRegionMoveIfCrossed(Simulation& sim,Entity entity);
    // Authoritative host-only staged movement. The destination is requested
    // BEFORE a simulation tick; collision/nav admission runs in readyToStep.
    bool requestRegionMove(Simulation& sim,Entity entity,Vec3 destination,
                           std::string* error=nullptr);
    // Trusted native/script gameplay entry point: stable W1 identity rather
    // than a transient Entity. Callers must authorize the action first.
    bool requestRegionMoveByStableId(Simulation& sim,
                                     world::RegionEntityId stableId,
                                     Vec3 destination,
                                     std::string* error=nullptr);
    // Validate a typed vehicle's seat/controller schema before staging.
    // No mutation; uses the shared VehicleRegionTransfer group.
    bool typedRegionMoveGroup(const Simulation&,Entity,
                              std::vector<Entity>&,std::string* error=nullptr)const;
    // Opt-in region residency (rules.regionOwnership.residency, W1.40):
    // regions without a nearby observer park their loot and resting arcade
    // vehicles through the shared guarded lifecycle and wake before an
    // observer can reach them. 0 = residency off.
    uint32_t residencyRadius()const{return residencyRadius_;}
    uint32_t residencyBudget()const{return residencyBudget_;}
    const RegionResidencyDiagnostics& residencyDiagnostics()const{return residencyDiagnostics_;}
    // Read-only park eligibility shared by the selector and the guarded
    // lifecycle admission: loot, or an arcade vehicle without driver/riders.
    bool residencyParkable(const World&,std::span<const Entity>)const;


    LastStandingView lastStandingView(Simulation&,uint8_t slot) const;
    lib::mechanics::RaceView raceView(Simulation&,uint8_t slot) const;   // racer id = slot
    bool racing() const { return race_!=nullptr; }   // this map has a race (map "race": vehicles::RaceState resource)
private:
    static SystemAccess regionOwnershipAccess();
    // Commit one already pre-admitted typed vehicle pose and all real seats.
    bool placeTypedRegionMove(Simulation&,Entity,Vec3,std::string* error=nullptr);
    void applyRegionMoves(Simulation&);
    void setupResidency(Simulation&,const Json&);
    void stepResidency(Simulation&);
    // Parked regions within `ring` regions of an observer (character or
    // projectile), in Cell order. Read-only; shared by the selector and the
    // pre-tick collision residency request.
    std::set<world::Cell> residencyWakeCells(const Simulation&,uint64_t ring)const;
    static world::Bounds residencyCellBounds(world::Cell);
    bool residencyCollisionReady(world::Cell)const;
    void tick(Simulation&);
    void shoot(Simulation&,CharacterRef);
    void spawnProjectile(Simulation&,Projectile);   // caller checks kMaxProjectiles
    void spawnLoot(Simulation&,Loot);               // caller checks kMaxLoot
    Entity spawnVehicle(Simulation&,Vehicle);
    void clearProjectiles(Simulation&);
    void resetLootAndVehicles(Simulation&);         // round reset: initial loot, initial vehicle values
    void equipInitial(CharacterSnapshot&) const;
    void setupSystems(Simulation&,const Json&);
    void tickOrdinaryProjectiles(Simulation&);
    bool stepOrdinaryProjectile(Simulation&,Projectile&);
    void tickSystems(Simulation&);
    void tickProjectilePrograms(Simulation&);
    bool stepProgrammedProjectile(Simulation&,Projectile&,std::vector<Projectile>&,std::size_t liveCount);
    void actorSystems(Simulation&,CharacterRef,Input&);
    std::vector<HitPose> livePoses(Simulation&) const;
    // rewind = lag-compensated poses, nullptr = the live characters at the time of the call
    bool traceShot(Simulation&,uint8_t,Vec3,Vec3,int32_t,const WeaponConfig&,const std::vector<HitPose>* rewind,Projectile* projectile=nullptr);
    void damage(Simulation&,uint8_t,CharacterRef,int32_t,bool head=false);
    void damageVehicle(Simulation&,uint8_t source,uint32_t vehicleId,int32_t amount);
    void action(Simulation&,CharacterRef,Action,uint32_t);
    void tickMelee(Simulation&,CharacterRef,const Input&);
    void finishRound(Simulation&,int32_t);
    void setupLastStanding(Simulation&,const Json&);
    bool skydive(Simulation&,CharacterRef);
    void tickLastStanding(Simulation&);
    void settleLastStanding(Simulation&);
    void steerLastStandingBot(Simulation&,CharacterRef);
    Real groundBelow(Vec3) const;
    std::vector<Loot> buildMapBuildings(const Json& map);
    void setupVehicles(Simulation&,const Json&);
    // race: the race session's pedals this tick (countdown, race bots: vehicles::VehicleRace::pedals).
    void tickVehicles(Simulation&,vehicles::VehicleFrames frames={});
    lib::mechanics::VehicleInput driverInput(const ConstCharacterRef&,uint32_t now) const;
    void setupRace(Simulation&,const Json& rules,const Json& map);
    void tickRace(Simulation&);
    bool validRace(const vehicles::RaceState&,const std::vector<Entity>& typedVehicles) const;
    bool vehicleInteract(Simulation&,CharacterRef);
    vehicles::VehicleDrive* vehicleDrive(Simulation&,uint32_t vehicle) const;
    friend struct ActorVehicleSystems;
    bool canFireFromVehicle(Simulation&,const CharacterRef&) const;
    void setupBots(Simulation&,const Json&);
    bool rebuildBotNavigation(std::string* error=nullptr);
    bool thinkBot(Simulation&,CharacterRef);
    template<class T> std::vector<Entity> orderedById(const Simulation&) const;
    std::shared_ptr<BotHost> botHost_;
    // The vehicle system (engine/vehicles): fps.vehicleTypes as shared vehicle types (metres, seat lists), and the
    // race adapter (rules "race" + map "race", docs/races.md); derived, never saved.
    vehicles::DriveRules drive_;
    std::shared_ptr<const vehicles::VehicleRace> race_;
    // Road surfaces (vehicleTypes.surfaces names): map "surfaces" zones (metres, x/z) and collider boxes tagged with
    // "surface" (by collider id). Derived from the map, never saved. Empty: every wheel on the default surface.
    std::vector<lib::mechanics::VehicleSurfaceZone> vehicleSurfaceZones_;
    std::map<uint32_t,int64_t> colliderSurfaces_;
    // Last step telemetry per vehicle entity (ActorVehicleSystems::stepped): presentation cache only, see vehicleTelemetry.
    Pool<lib::mechanics::VehicleTelemetry> vehicleTelemetry_;
    uint64_t telemetryRevision_ = 0;
    struct BuildingRegion{world::Bounds bounds;Vec3 door{};std::vector<std::pair<Vec3,Vec3>> stairs,halls;};
    std::vector<BuildingRegion> buildingRegions_;   // generated buildings: footprint (+margin), door, stair flights
    std::vector<world::Bounds> ladders_,sites_;
    std::map<uint32_t,Real> penetrable_;
    std::vector<Vehicle> initialVehicles_;
    std::vector<Loot> initialLoot_;
    lib::mechanics::AttackSet meleeAttacks_;

    Config config_;
    world::SpatialWorld collision_;
    std::shared_ptr<const world::LocomotionMap> locomotionMap_;
    std::vector<Vec3> spawns_;
    std::vector<bool> bots_;
    uint64_t contentHash_=0;
    Json streamManifest_;
    std::unique_ptr<world::CollisionStream> streamedCollision_;
    uint64_t navigationCollisionRevision_=UINT64_MAX;
    uint64_t navigationRebuilds_=0;
    std::string navigationReadinessError_;
    std::string collisionAdmissionError_;
    // Host-local derived admission from the most recent readyToStep.
    // Never saved/hashed; refreshed before every tick and after rollback.
    std::map<uint64_t,Vec3> admittedRegionMoves_;
    // Residency setup (derived from rules, never saved). The controller and
    // plan are the same values installed into RegionLifecycleRuntime.
    std::shared_ptr<const world::RegionDormancyController> residencyController_;
    std::shared_ptr<const world::RegionLifecycleRuntime::GuardedPolicy> residencyPolicy_;
    uint32_t residencyRadius_=0,residencyBudget_=0;
    // Host-local start gate: until the first admitted tick after a content
    // reader is attached (process start or server restart), the prefetch
    // ring is required too, so play starts with it loaded. Never saved.
    bool residencyWarm_=false;
    RegionResidencyDiagnostics residencyDiagnostics_;

};
// The actor systems of a simulation run by game::GameCore (engine/game/GameCore.cpp); throws when the map is not world-space.
ActorHost& host(Simulation&);
const ActorHost& host(const Simulation&);
ActorHost* tryHost(Simulation&);
}
