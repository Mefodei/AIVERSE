// Data-driven triggers (event -> conditions -> actions), the escape hatch for mechanics that the
// fixed type blocks don't cover: campaign scripts, bonuses, custom win conditions, map events.
// Declared in rules.json ("triggers") and in maps ("triggers", "areas"). Deterministic: evaluated
// inside the simulation tick with fixed-point math and the shared RNG, so they replay exactly.
//
//   {"id": "farm-bonus", "once": false, "forEachPlayer": true,
//    "event": {"type": "built", "unit": "farm"},
//    "conditions": [{"type": "count", "unit": "farm", ">=": 5}],
//    "actions": [{"type": "give", "resource": "gold", "amount": 200},
//                {"type": "message", "text": "Урожайный год! +200 золота"}]}
#pragma once
#include <bitset>
#include <cstdint>
#include "../core/ECS.h"
#include <map>
#include <string>
#include <vector>
#include "../core/Fixed.h"
#include "../data/Json.h"
#include "GameData.h"

namespace aiverse::game {

enum class TrigEvent : uint8_t {
    Start, Time, Every, EnterArea, LeaveArea, UnitDied, Built, Trained, Researched, Captured,
    Resource, Variable, Wave, RegionClaimed, PlayerDefeated, Ability, LevelUp,
};

enum class TrigCmp : uint8_t { Ge, Gt, Le, Lt, Eq, Ne };

// Who an action/condition is about.
//   "triggering" (default): the player of the event; "owner": owner of the triggering unit;
//   "all": every player; "enemies"/"allies": relative to the triggering player; or a slot number.
struct TrigPlayer { int8_t slot = -1; uint8_t rel = 0; }; // rel: 0 triggering, 1 all, 2 enemies, 3 allies, 4 fixed slot, 5 neutral-hostile

struct TrigArea { Real x{}, z{}, w{}, h{}; bool contains(Vec3 p) const { return p.x >= x && p.z >= z && p.x < x + w && p.z < z + h; } };

struct TrigFilter {                // unit filter
    uint16_t type = kNoType;
    uint64_t tags = 0;
    bool structures = false, units = false; // both false = anything
    bool matches(const Rules& r, uint16_t t) const;
};

struct TrigCondition {
    enum Kind : uint8_t { Count, Resource, Variable, Researched, Random, Time, Alive, RegionsOwned,
                          Script /* {"type": "script", "fn": ...}: a Lua function's result (Script.h) */ } kind = Count;
    TrigPlayer player;
    TrigFilter filter;
    int area = -1;
    int16_t index = -1;            // resource / tech
    std::string name;              // variable / script function
    TrigCmp cmp = TrigCmp::Ge;
    Real value{};
    bool negate = false;
    Json args;                     // script: the condition's JSON (ctx.args)
};

struct TrigAction {
    enum Kind : uint8_t {
        Spawn, Give, Take, SetOwner, Kill, Remove, Damage, Heal, Buff, Message, SetVariable, AddVariable,
        Research, EnableType, DisableType, Victory, Defeat, EnableTrigger, DisableTrigger, AddScore,
        SetRegionOwner, AttackMove, MoveUnits, SetTickets,
        CastAbility,       // a player ability (map / timer skills): "ability", "at" / "area" (free: "free": true)
        Objective,         // agent-mech campaigns: "id", "text", "op": add | done | fail, "primary"
        Dialog,            // "text", "speaker", "portrait", "voice", "duration"
        Camera,            // "at" / "area", "zoom", "duration", "lock"
        EndMission,        // "result": victory | defeat, "next": mission id
        Script,            // {"type": "script", "fn": "name", ...}: calls a Lua function of the game's scripts
        // economy / tempo actions: stock, player ability cooldowns, production speed, game speed
        SetResource,       // "resource", "amount": the players' stock becomes amount (ActionSetMorale)
        ResetCooldowns,    // the players' player abilities are ready now (ActionAddSkillEnergy resetCoolDown)
        SetProduction,     // "amount": production speed coefficient of the target structures (ActionSetProductionCoefficient)
        TimeScale,         // "amount": game speed (ActionSetTimeScale; match modes speed x this)
    } kind = Message;
    TrigPlayer player;
    TrigFilter filter;
    int area = -1;                 // target area (units inside / spawn position)
    bool triggeringUnit = false;   // target the event's unit
    uint16_t type = kNoType;
    int count = 1;
    int16_t index = -1;            // resource / tech / region
    Real amount{};
    Real duration{};
    StatMod mod;
    Vec3 at{};
    bool hasAt = false;
    bool attackMove = false;
    std::string text, name;        // message / variable / trigger id / script function
    std::string op, speaker, portrait, voice;   // campaigns (objective op, dialog speaker...)
    bool flag = false;             // objective: primary; camera: lock
    Json args;                     // script: the action's JSON (ctx.args)
};

struct TriggerDef {
    std::string id;
    bool once = true;
    bool enabled = true;
    bool forEachPlayer = false;    // conditions/actions evaluated per player as "triggering"
    TrigEvent event = TrigEvent::Start;
    Real seconds{};               // Time / Every
    int area = -1;
    TrigFilter filter;
    TrigPlayer player;             // event filter (whose units/events)
    int16_t index = -1;            // resource / tech
    std::string name;              // variable
    TrigCmp cmp = TrigCmp::Ge;
    Real value{};
    std::vector<TrigCondition> conditions;
    std::vector<TrigAction> actions;
};

struct TriggerSet {
    std::vector<TriggerDef> defs;
    std::vector<std::string> areaNames;
    std::vector<TrigArea> areas;
    int findArea(const std::string& n) const;
    int findTrigger(const std::string& id) const;
};

// Parse rules-level and map-level triggers (map areas are shared). Throws std::runtime_error.
void loadTriggers(const Rules& rules, const Json& rulesJson, const Json& mapJson, TriggerSet& out);

// A Lua event handler is a fixed definition slot, not a scene object. Its
// local pool key never enters the simulation entity allocator or Lua API.
struct TriggerRuntime {
    static constexpr size_t slots = 256;
    uint8_t enabled = 0;
    std::bitset<slots> fired, edge;
    std::vector<uint64_t> inside;   // sorted packed simulation entities, including generations
};

struct TriggerState {
    Pool<TriggerRuntime> handlers;   // rules first, then map, as in TriggerSet::defs
    std::map<std::string, Real> vars;          // global variables (deterministic ordering)
    std::vector<std::string> messages;          // text table for kEvMessage (value = index)
    bool started = false;
};

// GPU-TWIN: exempt — one-time script registration and indexed flag access.
inline void initTriggerHandlers(TriggerState& state, const std::vector<TriggerDef>& defs) {
    if (state.handlers.size() == defs.size()) return;
    state.handlers.clear();
    for (size_t i = 0; i < defs.size(); ++i)
        state.handlers.appendSequential(Entity{uint32_t(i), 1}, TriggerRuntime{}).enabled = defs[i].enabled;
}

} // namespace aiverse::game
