// In-match progression at run time (data: ProgressionData.h, reference: docs/progression.md).
//
// State: the ProgressionStore world resource (present only in games with a rules "progression" block, so other games
// keep their checksums and saves; rollback snapshots copy it like any other resource). It holds the library states
// (PerkState: decks, xp, levels, offers, perk occurrences, its own PCG32 stream; PickupState: xp orbs; SummonState:
// circles, allies, charges) and the table of real units that belong to a deck slot (entity -> player, slot, bearer).
//
// The "progression" system runs right before "death": units at 0 hp are still there, so kills (killer = the last
// attacker's owner) turn into orbs at the victim's position, and allies that died are reported to the summon policy.
// Perk effects are never written into units: GameCore::stat / dealDamage / sysWeapons ask modStat, damage and the
// shot hooks, which evaluate the library pipeline (Set -> Add -> Multiply, slot before player scope) on the fly.
// Choices arrive as kCmdProgression commands (player UI, bot, Lua), validated against the offer revision.
#pragma once
#include <memory>
#include <cstdint>
#include <string>
#include <vector>
#include "ProgressionData.h"
#include "GameData.h"
#include "../core/ECS.h"
#include "../core/Fixed.h"

namespace aiverse { class Simulation; class Hasher; class Archive; struct Command; }

namespace aiverse::game {

class GameCore;
struct Projectile;

// kCmdProgression param = op | index << 8 | revision << 16
enum ProgressionOp : int64_t { kProgChoose = 1, kProgReroll = 2, kProgClose = 3, kProgOpen = 4 };
inline int64_t progressionParam(int64_t op, int index, uint32_t revision) { return op | int64_t(index & 0xFF) << 8 | int64_t(revision) << 16; }
// kEvProgOffer value >> 40
enum class ProgOfferEv : uint8_t { Opened = 0, Rerolled = 1, Closed = 2, Empty = 3 };
// kEvProgOrb value >> 40
enum class ProgOrbEv : uint8_t { Spawned = 0, Collected = 1, Expired = 2, Merged = 3 };

// A unit in the progression (ECS-only E2.3): a component on the hero / ally unit.
struct ProgUnit {
    uint8_t player = 0;
    int8_t slot = 0;              // deck slot (0 = hero)
    uint8_t bearer = 0;           // kProgBearerHero / kProgBearerAlly
    uint32_t shots = 0;           // shots fired (perks with "everyNth" only: hashed / saved then)
};
// Per side (ECS-only E1.5), on the seat entities while progression is active.
struct SideProgression {
    uint8_t magnet = 0;   // one-shot magnet pending
    int64_t kills = 0;
};
struct ProgressionStore {
    lib::mechanics::PerkState perks;
    lib::mechanics::PickupState pickups;
    lib::mechanics::SummonState summons;
    // per side: SideProgression components on the seat entities (ECS-only E1.5)
    std::vector<lib::mechanics::OrbSpawn> orbQueue;   // orbs to drop on the next step (Lua spawn_orb)
};

// Progression as ECS (E3.5): the runtime configuration (rules + their configs converted to ticks + map circles) is
// the ProgressionConfig resource, present only with rules "progression"; the state is ProgressionStore, ProgUnit and
// SideProgression. Functions that touch other GameCore subsystems (spawn, damage, scripts, stats) take GameCore directly.
struct ProgressionConfig {
    std::shared_ptr<const ProgressionRules> rules;                // the rules block (owned by the game's Rules too)
    lib::mechanics::PickupConfig pickup;                          // in ticks
    lib::mechanics::SummonConfig summon;                          // in ticks
    std::vector<lib::mechanics::SummonPointDef> points;           // rules + map circles, sorted by id
    uint32_t allyLifetime = 0;                                    // ticks (0: forever)
};

void setupProgression(Simulation& sim, GameCore& m, const Json& map);   // after the map's units exist (decks, heroes)
const ProgressionConfig* progressionConfig(const World& w);               // null: the game has no progression
const ProgressionRules* progressionRules(const World& w);
ProgressionStore* progressionStore(Simulation& sim);
void tickProgression(Simulation& sim, GameCore& m);                       // the "progression" system (before "death")
void hashProgression(Simulation& sim, Hasher& h);
void ioProgression(Simulation& sim, Archive& a);
bool progressionCommand(Simulation& sim, GameCore& m, const Command& cmd);   // kCmdProgression
// Computer player: the offer choice a bot of `player` sends now (false: nothing to choose)
bool progressionBotCommand(Simulation& sim, GameCore& m, uint8_t player, Command& out);
// Computer player (steering a directly controlled hero): where progression wants the hero now. A banked level with
// offers at circles: the nearest own-team summon circle (or stay while the offer is open there); else the nearest
// collectable xp orb within `orbRange`. false: nothing (objectives / extraction decide).
bool progressionBotGoal(Simulation& sim, GameCore& m, uint8_t player, Vec3& goal, Real& stand, Real orbRange = Real::fromInt(14));

// ---- hooks of the unit pipelines (GameCore): no effect on units outside the table
void progressionModStat(Simulation& sim, const GameCore& m, Entity e, Stat s, Real& value);        // GameCore::stat
Real progressionDamage(Simulation& sim, Entity target, Entity source, Real amount, bool* critical = nullptr);   // incoming multiplier, crits
int16_t progressionHitPayload(Simulation& sim, Entity source);                               // perk on-hit payload (rolls the chance)
void progressionBeforeShot(Simulation& sim, Projectile& p);                                  // bullet variant, splash, on-hit
void progressionAfterShot(Simulation& sim, Projectile& p);                                   // ricochet / fly-through counts
void progressionOnShot(Simulation& sim, Entity firer);                                       // one shot fired (everyNth counters)
int progressionFireCount(Simulation& sim, Entity firer);                                     // bullets per shot (fireCount stat, 1..8)
bool progressionPausesGameplay(Simulation& sim);                                             // pauseOnOffer and an offer is open
const projectile::ProjectileFlight* progressionVariantFlight(const World& w, int weapon);    // Projectile::weapon <= -2
inline int progressionVariantIndex(int weapon) { return weapon <= -2 ? -2 - weapon : -1; }

// ---- queries / actions (Lua, tools, tests)
const lib::mechanics::PlayerProgress* progressionProgress(Simulation& sim, uint8_t player);
Entity progressionHeroOf(Simulation& sim, uint8_t player);
int64_t progressionStatOf(Simulation& sim, Entity e, int64_t stat, int64_t base);            // library pipeline for a unit
bool progressionGrantXp(Simulation& sim, GameCore& m, uint8_t player, int64_t amount, bool pickup);
bool progressionGrantPerk(Simulation& sim, GameCore& m, uint8_t player, int64_t perk, int slot);
bool progressionChoose(Simulation& sim, GameCore& m, uint8_t player, uint32_t revision, int index);   // also the command path
bool progressionReroll(Simulation& sim, GameCore& m, uint8_t player, uint32_t revision);
bool progressionOpen(Simulation& sim, GameCore& m, uint8_t player);
bool progressionClose(Simulation& sim, uint8_t player);
bool progressionAtCircle(Simulation& sim, GameCore& m, uint8_t player);   // the hero stands in a summon circle of its team
Entity progressionSpawnSlot(Simulation& sim, GameCore& m, uint8_t player, int slot, Vec3 at, bool nearHero);   // a deck slot's unit as an ally

} // namespace aiverse::game
