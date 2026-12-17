// Generic computer player for the data-driven unit module. Like a human it only reads the state
// and submits Commands, so it never desyncs and replays do not re-run it.
// It adapts to the data: economy-and-army play when the game has workers/producers,
// garrison "send" play when the player owns growing garrisons.
#pragma once
#include "AIControllers.h"
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include "../core/Random.h"
#include "GameCore.h"

namespace aiverse::game {

struct AIConfig {
    uint32_t thinkTicks = 10;     // reaction time
    int workersPerBase = 14;
    int firstAttackArmy = 8;
    int armyGrowth = 4;           // each wave needs this many more units
    int maxAttackArmy = 16;       // ...up to this many (supply caps would otherwise stall the attacks)
    Real aggression = Real::fromInt(1);
    // agent-ai-terrain knobs (rules "ai" block overrides the fields it names, see docs/game-format.md)
    bool terrain = true;          // terrain analysis: high-ground rally / siege spots, routes, watch posts, chokepoint towers
    int climbWeight = 24;         // route cost per level climbed (x10 = one cell)
    int exposureWeight = 12;      // route cost per level of higher ground overlooking a cell
    int towers = 1;               // defensive structures at the chokepoint toward the enemy once raided (0 = none)
    int scouts = 1;               // units holding watch posts on high ground
    uint32_t escalateSeconds = 300; // no enemy structure destroyed for this long: escalate (bigger waves, siege, economy targets)
    int invasionSize = 6;         // planets: orbit units gathered before an invasion of another body
};
// Bot presets (map players[i].ai.preset, aiverselib bots-commander settings): changes only the fields the preset names.
// False for an unknown name (isAIPreset in GameData.h lists the same names).
bool applyAIPreset(AIConfig& c, const std::string& name);
struct AITerrain;

// Host input memory. Only the seat entity owns mutable state. A normal
// SimSnapshot includes it. Peers and replays share the resulting commands.
struct ComputerPlayerState {
    ComputerPlayerState(uint8_t slot, uint64_t seed, const AIConfig& config)
        : rng(seed, slot), cfg(config) {}

    Random rng;
    AIConfig cfg;
    uint32_t next = 0;
    int wave = 0;
    uint32_t lastBuildTick = 0;
    uint32_t lastTechTick = 0;
    bool saveForWorkers = false;
    bool saveForSiege = false;   // recomputed by economy() every think before military() reads it (not saved)
    uint32_t lastDungeonTick = 0;
    uint32_t lastSkillTick = 0;
    int savingFor = -1;          // player skill the bot saves resources for
    uint32_t savingUntil = 0;
    uint32_t lastSettlersTick = 0;
    uint32_t lastMechTick = 0;
    uint32_t turnActed = 0;   // last turn handled by the bot
    // ---- agent-ai-terrain
    bool configured = false;
    int retreatPct = 25, holdSec = 30, crowdFree = 5, crowdCost = 6;
    uint32_t rallyTick = 0, lastSiteTick = 0;
    uint32_t allInTick = 0, spotRetryTick = 0, expandTick = 0, rebalanceTick = 0;
    bool raided = false, enemyDefenceless = false, hadStructure = false;            // enemies came to our base at least once
    std::shared_ptr<const AITerrain> terr;   // immutable once built, shared by snapshots
    std::vector<uint8_t> savedPass;          // walkable mask from a loaded save state (rebuilds terr the same)
    Vec3 home{}, enemyHome{};
    bool hasHome = false, hasEnemy = false;
    int homeCell = -1, enemyCell = -1;
    std::vector<int> mainRoute, altRoute;   // terrain-aware routes home -> enemy (cells)
    uint32_t routeTick = 0;
    int routeEnemyCell = -1;
    Vec3 rally{};
    bool hasRally = false;
    int chokeCell = -1;                      // narrowest route cell on our side
    int watchCell = -1;                      // high-ground post for a scout
    std::vector<Entity> wave_units, scouts;
    std::vector<Vec3> waypoints;
    size_t wp = 0;
    uint32_t wpTick = 0, waveTick = 0, holdUntil = 0, waveMoveTick = 0;
    Vec3 waveCentre{};
    int waveStart = 0, waveEnemyStructs = 0;
    Entity waveTarget;
    int escalation = 0, failedWaves = 0;
    uint32_t lastKillTick = 0, lastEscalateTick = 0, scoutTick = 0;
    int enemyStructsSeen = -1;
    struct StuckBuild { uint64_t entity = 0; uint32_t since = 0; Vec3 point{}; Real progress{}; };
    std::vector<StuckBuild> buildWatch;
    std::vector<std::pair<int, uint32_t>> badSpots;   // (cell, until tick)
    std::vector<std::pair<int, uint32_t>> noSpot;     // (structure type, until tick): found no spot (save state v3)
    // planets
    std::vector<Entity> invaders;
    int invadeBody = -1, invasions = 0;
    uint32_t invadeTick = 0;
    bool enemyOffBody = false;              // no enemy structure shares our body: invasion is the only way
    std::any ctl;                            // rules ai.controller of a registered kind plays the slot (save state v4)
    std::string ctlKind;                    // its kind name (saved with the controller state)
};

// Copying this descriptor copies the initial settings only. A descriptor can
// address the same seat in independent simulations without retaining a World.
class ComputerPlayer {
public:
    ComputerPlayer(uint8_t player, uint64_t seed, AIConfig cfg = {}) : player_(player), seed_(seed), cfg_(cfg) {}
    void update(Simulation& sim) const;
    static constexpr bool builtinAvailable() {
#if defined(AIVERSE_GAME_NO_BUILTIN_COMPUTER_PLAYER)
        return false;
#else
        return true;
#endif
    }
    uint8_t player() const { return player_; }
    // Disk checkpoints pair the simulation bytes with this host-only v4 payload.
    std::string saveState(const Simulation& sim) const;
    bool loadState(Simulation& sim, const std::string& bytes) const;
    void release(Simulation& sim) const;

private:
    uint8_t player_;
    uint64_t seed_;
    AIConfig cfg_;
};

} // namespace aiverse::game
