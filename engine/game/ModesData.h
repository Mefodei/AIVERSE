// Match modes: rule-level victory modes and their clocks as generic data: rules "modes" (map "modes" overrides,
// rules "matchModes" presets picked by map "matchMode"), rules "timedRules" / "ruleSets", resource "levels",
// rules "matchStats". See docs/game-format.md § Match modes.
// Data structs live in Rules (GameData.h), the per-match state in GameState::modes (GameState.h).
#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "../../engine/core/Fixed.h"
#include "../../engine/core/ECS.h"

namespace aiverse::game {

// a rectangle on the map (cells): [x, x + w) x [z, z + h)
struct ModeRect { Real x{}, z{}, w{}, h{}; };

// one element of a battle-royal zone chain: stays `stay` seconds, then morphs into `next` over `move` seconds
struct ZoneStep { ModeRect rect; Real stay{}, move{}; int next = -1; };

// one time slot of a timed rule: any valid slot enables the rule
struct TimeSlot {
    bool checkTime = false, inverse = false;
    Real from{}, to{};                       // seconds of real match time
    bool iterate = false;
    Real every{}, duration{};                // valid while t % every <= duration (t > 0)
    bool levelBehind = false; int behind = 0; // only when the player's level is exactly `behind` below the best level
    int everyAbilities = 0;                   // > 0: only while the player's ability uses are a positive multiple of it
};
// a player status switched on for every player while its slots say so
struct TimedRule { int16_t status = -1; std::vector<TimeSlot> slots; int16_t levelRes = -1; };

// resource "levels": level i holds from `at`; mods apply to the player's objects; decay drains
struct LevelDef {
    Real at{};
    std::vector<uint64_t> modTags;            // parallel to mods: 0 = every type
    std::vector<uint8_t> modStat;             // Stat
    std::vector<Real> modAdd, modMul;
    Real decayEvery{}, decayAmount{}, decayAfter{};
};
struct ResourceLevels { int16_t res = -1; std::vector<LevelDef> levels; };

enum class DominationRule : uint8_t { Auto, HoldAny, HoldAll };
enum class TimeWin : uint8_t { MaxPoints, Compare };

struct ModesRules {
    bool any = false;            // a "modes" block or a matchModes preset exists: system, state, hash and save run
    bool stats = false;          // match statistics counters (rules "matchStats", on with any mode)
    // which points count: structures with Garrison (true) or every structure that counts for victory
    bool garrisonPoints = true;
    // Domination
    bool domination = false;
    Real domHold = Real::fromRatio(3, 2);
    DominationRule domRule = DominationRule::Auto;
    uint16_t domType = 0xFFFF;   // structure type a domination point becomes when the mode is on (0xFFFF: keep)
    int domGarrison = -1;        // start garrison of domination points (-1: keep)
    // King of the hill
    bool koh = false;
    Real kohScore = Real::fromInt(300), kohTeamScore = Real::fromInt(300), kohRate = Real::fromInt(1);
    Real kohAlarm = Real::fromInt(100);   // event when a side's score drops below this
    uint16_t kohType = 0xFFFF;
    int kohGarrison = -1;
    // Time limit (TimeMod)
    bool timeLimit = false;
    Real timeSeconds = Real::fromInt(120);
    TimeWin timeWin = TimeWin::MaxPoints;
    Real timeCoef = Real::fromInt(1);
    std::vector<std::pair<Real, Real>> timeSpeed;   // (remaining seconds, speed), in order
    // Sudden death
    bool suddenDeath = false;
    Real sdAt{}, sdPreview = Real::fromInt(3), sdPreviewSpeed = Real::fromRatio(1, 2);
    Real sdEnd{};               // > 0: seconds after the preview when the side with most points wins (0: never)
    Real sdCounter{};           // seconds before the start / the end when the counter shows (presentation flag)
    int16_t sdStatus = -1;       // player status every player gets when the preview ends (factor: income / cooldowns)
    std::vector<std::vector<TimedRule>> sdRuleSets;   // one is picked at random at match start (custom configs)
    // Battle-royal zones
    bool zones = false;
    std::vector<ZoneStep> zoneStart, zoneSteps;
    uint16_t zoneNeutralType = 0xFFFF;   // a point outside its owner's zone turns neutral (and into this type)
    Real zoneSdDelay{};                 // sudden death and its rule sets start this much later on zone maps
    bool conquestTeam = false;           // conquest: a team is out only when none of its players has anything left (team games)
    // timed rules
    std::vector<TimedRule> timedRules;
    // resource levels (morale stars)
    std::vector<ResourceLevels> levels;
};

// ---------------------------------------------------------------- state (GameState::modes)
enum MatchStat : uint8_t {
    kMsKills, kMsLost, kMsProduced, kMsCaptured, kMsCapturedNeutral, kMsStructuresLost, kMsUpgrades, kMsAbilities,
    kMsMaxUnits, kMsMaxPoints, kMsPoints, kMsLevelUps, kMsLevelDowns, kMsMaxLevel, kMsModeScore, kMsCount };

struct ModePoint { Entity e; uint8_t kind = 0; /*1 domination, 2 king of the hill*/ uint8_t lastOwner = 0; Real hold{}; };
struct ZoneState { int start = -1, cur = -1; ModeRect rect; bool on = false; };

// Per-side match-mode state (ECS-only E1.6): a component on the seat entities while the rules have match modes, the
// neutral side's in NeutralSideOf<SideMatch> (sideOf / sideCount, GameState.h).
struct SideMatch {
    ZoneState zone;
    std::vector<uint8_t> ruleOn;          // [timed rule]: status applied
    std::vector<int16_t> level;           // [levels entry]: current level index
    std::vector<Real> decayTimer, lastStock;   // [levels entry]
    std::vector<uint32_t> lastGain;       // [levels entry]
    std::vector<int64_t> stats;           // [MatchStat]
    std::vector<int32_t> abilityUses;     // [player ability]
    int8_t outcome = 0;                   // 0 playing, 1 won, 2 lost, 3 draw
};

struct ModesState {
    Real realTime{};             // seconds of real (unscaled) match time: zones, sudden death, timed rules
    Real speed = Real::fromInt(1);   // current game speed (time limit steps x sudden death preview)
    Real timeSpeed = Real::fromInt(1), sdSpeed = Real::fromInt(1);
    Real timeLeft{};             // time limit: seconds left (sim time)
    int timeIndex = -1;
    uint8_t sdPhase = 0;          // 0 before, 1 preview, 2 sudden death, 3 decided
    bool sdCounter = false;
    int sdRuleSet = -1;
    std::vector<ModePoint> points;
    std::vector<Real> kohScore;  // per team
    std::vector<uint8_t> kohAlarmed;
    // per side: SideMatch components on the seat entities (ECS-only E1.6)
    // per garrison: ModePointStats components on the points (ECS-only E2.6)
};

// Counters of a garrison point for controllers that ask for them (aiKind.pointStats): units it produced, kills it
// made since it was last captured. A component on the point.
struct ModePointStats { int64_t produced = 0, kills = 0; };

} // namespace aiverse::game
