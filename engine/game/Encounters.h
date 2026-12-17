// Boss encounters in the unit simulation: rules "encounters" (docs/encounters.md, docs/game-format.md § Boss encounters).
//
// Glue between the `boss-encounters` library package (libraries/include/aiverselib/mechanics: Telegraphs, StatusEffects,
// BossEncounter, BossSchedule, MobBehaviour) and real units: the library makes the decisions (which attack, which
// phase, when adds come, where a mob goes, who a telegraph strikes on which tick), this file owns the bodies.
//  - attacks: telegraphed ground areas (circle / cone / line / ring, windup -> active -> recovery). Bosses, mobs, unit
//    abilities ("ability": id) and Lua (encounters.cast) start them; hits deal damage through GameCore::dealDamage and
//    apply the game's own rules "statuses" (slow / root / stun / burn are ordinary statuses: mods, flags, tick damage).
//  - bosses: unit types with phases (hp / time), patterns by range band, enrage, add waves. A boss unit of a monster
//    player gets a brain; it walks to its target with ordinary move orders and stands still while an attack winds up.
//  - mobs: wander / hunt / flee / return / swarm pressure per unit type; decisions become ordinary unit orders (attack,
//    attack-move along a shared flow field when far, move), so pathing, crowds and weapons are the engine's.
//  - schedule: encounter windows that spawn a (personal) boss near each participant's hero, rotation, breathers.
// Monster players are the map players with "monsters": true: the computer player leaves them alone (ComputerPlayer.cpp) and
// this file drives their boss / mob units. Telegraph attacks themselves work for every unit.
//
// State: the EncounterStore and EncounterCasts resources, present only in games with the block (rollback snapshots copy it, hashState
// hashes it, Save.cpp saves it), so other games keep their checksums and saves. Integer / Fixed maths only; every loop
// runs in entity order or sorted vectors; randomness via sim.rng() in that order.
#pragma once
#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>
#include "engine/mechanics/BossEncounter.h"
#include "engine/mechanics/BossSchedule.h"
#include "engine/mechanics/MobBehaviour.h"
#include "../core/ECS.h"
#include "../core/Fixed.h"
#include "../data/Json.h"

namespace aiverse { class Simulation; class Hasher; class Archive; }

namespace aiverse::game {

class GameCore;
struct Rules;
namespace lg = aiverse::lib::mechanics;

// What an encounter status looks like (status markers); derived from the rules status: stun / root flags, a speed
// multiplier below 1, positive tick damage.
enum class EncStatusKind : uint8_t { Other = 0, Slow, Root, Stun, Burn };

struct EncStatusHit { int16_t status = -1; Real duration{}; };
// One attack. Library TelegraphDef id = index + 1.
struct EncAttack {
    std::string id;
    std::vector<EncStatusHit> statuses;   // rules statuses applied to every unit struck
    uint16_t damageType = 0xFFFF;         // kDamagePure unless "damageType"
    std::string ability;                  // a unit ability with this id starts the attack ("" none)
    Real reach{};                        // how close a mob must be to start it (maxRange, else the area's extent)
    bool decal = true;                    // "decal": false: the view draws no ground telegraph (the game shows its own)
};
// A boss unit type. Library BossDef id = type + 1 (add-wave units likewise: type + 1).
struct EncBossDef {
    uint16_t type = 0;
    Real engage = Real::fromInt(12), lose = Real::fromInt(24), approach = Real::fromInt(2);
    std::vector<int16_t> immune;          // rules statuses this boss ignores from encounter attacks (sorted)
    bool weaponDamage = true;             // phase / enrage "damage" also scales the boss's weapon hits (Stat::Damage)
};
struct EncMobDef {
    uint16_t type = 0;
    lg::MobBehaviourConfig cfg;
    int16_t attack = -1;                  // telegraphed attack used in melee reach (-1: weapons only)
    uint32_t think = 4;                   // ticks between decisions (staggered by entity)
    Real flowDistance = Real::fromInt(10);   // farther than this: attack-move along a flow field (rules movement.flowField)
    uint64_t preferTags = 0;              // "preferTags": hunt the nearest hostile unit with one of these type tags first
    Real preferRange{};                  //   ... within this distance (0: anywhere); a hostile within bite reach still comes first
};
struct EncounterRules {
    bool enabled = false;
    uint32_t maxWaveRestTicks = 0; // opt-in ordinary-wave pacing, never affects boss windows
    std::vector<EncAttack> attacks;
    lg::TelegraphSet telegraphs;
    std::vector<EncBossDef> bosses;
    lg::BossSet bossSet;
    std::vector<EncMobDef> mobs;
    lg::ScheduleDef schedule;
    Real spawnMin = Real::fromInt(8), spawnMax = Real::fromInt(12);   // scheduled boss: ring around the participant
    std::vector<int16_t> bossOfType, mobOfType;   // per unit type: index into bosses / mobs or -1
    bool speedMods = false;                        // a phase / enrage changes speed (stat hook)
    bool damageMods = false;                       // a phase / enrage changes weapon damage (stat hook)
    uint64_t preferAny = 0;                        // union of the mobs' preferTags (0: no mob prefers anything)
    int findAttack(const std::string& id) const { for (size_t i = 0; i < attacks.size(); ++i) if (attacks[i].id == id) return int(i); return -1; }
};

// ---- state (world resource)
// Per unit (ECS-only E2.2): EncBossState / EncAdd / EncMobState are components on the boss, add and mob units.
struct EncBossState {
    lg::BossState brain;
    uint64_t target = 0;                  // packed (0: none)
    uint8_t participant = 0;              // personal boss of this player (schedule); 0: none
    int64_t window = 0;                   // schedule window id (0: placed by the map / spawned otherwise)
    bool engaged = false, defeated = false;
    int64_t damageMilli = 1000, speedMilli = 1000;   // current phase / enrage multipliers
    Vec3 goal{};                          // last move goal given
};
struct EncAdd { uint64_t boss = 0; uint32_t phase = 0, wave = 0; };   // boss: packed handle
struct EncMobState {
    lg::MobState brain;
    uint64_t priority = 0;                // preferred target (a personal boss's participant hero)
    Vec3 home{}, goal{};
    uint8_t order = 0;                    // 0 none, 1 move, 2 attack-move, 3 attack
    uint32_t readyAt = 0;                 // own telegraph attack cooldown
};
struct EncCast {
    lg::TelegraphInstance t;
    uint64_t caster = 0;
    uint8_t owner = 0;
    uint16_t attack = 0;                  // index into EncounterRules::attacks
    int64_t damageMilli = 1000;
};
// Casts may overlap and outlive their caster. The private World uses the
// standard ECS allocator without consuming gameplay unit or projectile IDs.
struct EncounterCasts {
    World world;
    std::vector<Entity> order;  // ascending TelegraphInstance::id, independent of dense swap-removal
};

// GPU-TWIN: exempt — identity and lifetime bookkeeping only.
inline Entity appendEncounterCast(EncounterCasts& casts, EncCast cast) {
    const Entity id = casts.world.create();
    casts.world.add<EncCast>(id, std::move(cast));
    casts.order.push_back(id);
    return id;
}
inline void retireFinishedCasts(EncounterCasts& casts) {
    std::erase_if(casts.order, [&](Entity id) {
        if (casts.world.get<EncCast>(id).t.live) return false;
        casts.world.destroy(id);
        return true;
    });
}

struct EncounterStore {
    int64_t nextCast = 1;
    lg::ScheduleState schedule;
};

// Encounters as ECS (E3.6): the configuration (parsed rules, monster players of the map, status kinds) is the
// EncounterConfig resource, present only with rules "encounters"; state is EncounterStore and the Enc* components.
struct EncounterConfig {
    EncounterRules rules;
    std::vector<uint8_t> monsters;                      // monster player slots (sorted)
    std::vector<EncStatusKind> statusKinds;             // per rules status
};
// This tick's living units with a preferred tag (ECS order; rebuilt by the system every tick, never saved).
struct EncPreferred { std::vector<Entity> list; };

EncounterRules parseEncounters(const Json& j, const Rules& rules, uint32_t tickRate);   // throws readable errors
// parses rules "encounters"; reads the map's monster players
void setupEncounters(Simulation& sim, GameCore& m, const Json& rulesJson, const Json& map);
const EncounterConfig* encounterConfig(const World& w);   // null: the game has no encounters
EncounterStore* encounterStore(Simulation& sim);
void tickEncounters(Simulation& sim, GameCore& m);        // the "encounters" system (after projectiles, before death)
void hashEncounters(Simulation& sim, Hasher& h);
void ioEncounters(Simulation& sim, Archive& a);
bool encMonsterPlayer(const World& w, uint8_t slot);      // map "monsters": true players and hostile creeps (owner 255)
// a boss / mob unit type of a monster player: its brain decides where it walks, so the creep camp leash
// (World.cpp sysNeutrals: back home beyond 10 cells) and creep wandering leave it alone
bool encDrives(const World& w, uint8_t owner, uint16_t type);
int64_t encTeamKey(Simulation& sim, GameCore& m, uint8_t owner);   // telegraph sides: 0 neutral, 256 creeps, else the team
// stat hooks: phase / enrage speed and weapon damage multipliers of a boss (1 for everything else);
// cheap gates: encounterConfig(w)->rules.speedMods / damageMods
Real encSpeedMul(Simulation& sim, Entity e);
Real encDamageMul(Simulation& sim, Entity e);
// GameCore::castAbility: a unit ability whose id an attack names starts that attack toward `point`
void encOnAbility(Simulation& sim, GameCore& m, Entity caster, int index, Entity target, Vec3 point);
// starts attack `attack` of `caster` toward `aim` (Lua encounters.cast, abilities, bosses, mobs); false when invalid
bool encCast(Simulation& sim, GameCore& m, Entity caster, int attack, Vec3 aim, Entity target, int64_t damageMilli = 1000);
// presentation / Lua
lg::TelegraphView encView(const World& w, const EncCast& c, uint32_t tick);
EncStatusKind encStatusKind(const World& w, int status);
bool encWavesAllowed(Simulation& sim, uint8_t player);   // schedule and pacing gate for ordinary waves (Lua)
// Trusted gameplay owner requests only; revalidate live participant. Rest starts next tick.
bool encRequestWaveRest(Simulation& sim, uint8_t player, uint32_t duration);
bool encWaveChallengeAllowed(Simulation& sim, uint8_t player);

} // namespace aiverse::game
