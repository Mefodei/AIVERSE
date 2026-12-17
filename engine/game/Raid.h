// Extraction raids at run time (data: RaidData.h, reference: docs/raid.md).
//
// State: the RaidStore world resource (present only in games with a rules "raid" block, so other games keep
// their checksums and saves; rollback snapshots copy it like any other resource). Carried items stay in the
// raider's ItemBag (rules "items", type "inventory"), ground loot in MechState::groundItems: picking up,
// dropping and dropping everything on death are the existing item mechanics; the raid adds what is secured,
// carried resources, channels, interactables, objectives, the match phases and the receipts.
//
// The "raid" system runs right before "death": raiders at 0 hp are still there, so a death is recorded with its
// killer and "loseOnDeath": "destroy" can empty the bag before the item drop. Everything iterates in ECS order
// or sorted vectors; random loot uses sim.rng() in that order.
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include "GameState.h"
#include "RaidData.h"
#include "../core/ECS.h"
#include "../core/Fixed.h"

namespace aiverse { class Simulation; class Hasher; class Archive; struct Command; }

namespace aiverse::game {

class GameCore;

enum class RaidPhase : uint8_t { Briefing = 0, Running = 1, Over = 2 };
enum class RaidPointPhase : uint8_t { Locked = 0, Sleep = 1, Inbound = 2, Open = 3, Departing = 4 };
enum class RaidStatus : uint8_t { Waiting = 0, InRaid = 1, Extracted = 2, Dead = 3, TimedOut = 4, Abandoned = 5,
                                  Failed = 6 /*a defend objective's units were destroyed (receipt "reason")*/ };
// sub-kinds of kEvRaidChannel / kEvRaidInteract (value >> 16)
enum class RaidChannelEv : uint8_t { Start = 0, Interrupted = 1, Done = 2 };
// raid commands: kCmdRaid param = op | point index << 8 (call: -1 << 8 = the nearest callable point)
enum RaidOp : int64_t { kRaidCall = 1, kRaidAbandon = 2 };

struct RaidPointState {
    uint8_t phase = 0;            // RaidPointPhase
    uint32_t until = 0;           // tick the phase ends (0: until something happens)
    Real fill{};                 // scope "point": shared progress (seconds)
    int used = 0;                 // extractions in this window
    uint8_t caller = 0;           // call points: who called it
    Real x{}, z{};               // current centre (follow points move with the caller's raider)
};
struct RaidChannel { uint8_t player = 0; uint16_t point = 0; Real progress{}; };
struct RaidUse {                  // an interactable that was touched: a component on it (ECS-only E2.3)
    uint8_t user = 0;
    Real progress{};
    int done = 0;                 // completions
    uint32_t readyAt = 0;
};
struct RaidPlayer {
    uint8_t slot = 0, team = 0;
    uint8_t status = 0;           // RaidStatus
    uint32_t endTick = 0;
    int16_t point = -1;           // extracted through
    uint8_t killer = 0;           // dead: owner slot of the last damage source
    int kills = 0;
    bool hadRaider = false;
    std::vector<std::pair<uint16_t, int>> secured, lost;   // item -> count (sorted by item)
    std::vector<Real> carriedRes, securedRes;             // per resource
    std::vector<int> objProgress;                          // per objective
    std::vector<uint8_t> objDone;                          // per objective: 0 open, 1 done, 2 lost (defend: destroyed)
    Real hpSum{};                                         // raiders' hp at the end of the last raid tick (interrupts)
    bool hit = false;                                      // raiders lost hp this tick
    std::string receipt;                                   // filled when the raid is over
};
// RaidPlayer is a component on the seat entity of every raid player (ECS-only E1.4): sidesWith<RaidPlayer>(w)
// ranges over them in slot order, sideIf<RaidPlayer>(w, slot) finds one.
struct RaidStore {
    uint8_t phase = 0;            // RaidPhase
    uint32_t phaseTick = 0;
    uint32_t endTick = 0;         // clock end (0: none)
    int winnerTeam = -1;
    std::vector<RaidPointState> points;
    std::vector<RaidChannel> channels;   // sorted by (player, point)
    uint64_t matchId = 0;                // seed + map identity (receipt operation ids)
};

// Raid as ECS (E3.5): the rules are the RaidRules resource (set at setup even without the "raid" block: the raider
// queries use them), the match state the RaidStore resource and RaidPlayer / RaidUse components.
void setupRaid(Simulation& sim, GameCore& m, const Json& map);   // after mechSetup (items, ground items)
const RaidRules* raidRules(const World& w);                       // null before setup
bool raidActive(const World& w);                                   // rules "raid" enabled
void tickRaid(Simulation& sim, GameCore& m);                       // the "raid" system (before "death")
void hashRaid(Simulation& sim, Hasher& h);
void ioRaid(Simulation& sim, Archive& a);
bool raidCommand(Simulation& sim, GameCore& m, const Command& cmd);   // kCmdRaid
RaidStore* raidStore(Simulation& sim);

// ---- queries (Lua, bot, editor, tools)
bool isRaider(Simulation& sim, GameCore& m, Entity e);
std::vector<Entity> raidersOf(Simulation& sim, GameCore& m, uint8_t player);   // living, ECS order
bool raidCanUsePoint(Simulation& sim, GameCore& m, uint8_t player, int point);   // requirements + team (not the phase)
bool raidObjectiveDone(Simulation& sim, uint8_t player, int objective);
int64_t raidSecuredValue(const World& w, const RaidPlayer& p);
std::string raidReceiptJson(Simulation& sim, GameCore& m, const RaidPlayer& p);   // also valid while running (preview)

// ---- actions (Lua raid.*, tests)
bool raidExtract(Simulation& sim, GameCore& m, uint8_t player, int point);   // force (point -1: none)
bool raidResolve(Simulation& sim, GameCore& m, uint8_t player, RaidStatus st);
void raidProgress(Simulation& sim, uint8_t player, int objective, int amount);
int raidSpawnLoot(Simulation& sim, GameCore& m, int table, Vec3 at, uint8_t player);   // rolls a table onto the ground; returns items placed
bool raidGive(Simulation& sim, GameCore& m, uint8_t player, int item, int count, bool secured);

// Raid bot (headless matches, match_run, raid_run): a player with raiders loots, completes required
// objectives and extracts. Pure function of the state; submits Commands like a human.
void raidBotThink(Simulation& sim, GameCore& m, uint8_t player);

} // namespace aiverse::game
