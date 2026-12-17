// Harness of the aiverse_tests units (tests/tests.cpp + tests/tests_*.cpp).
//
// TEST(name) registers a case in the list of its part; each unit defines AIVERSE_TEST_PART (its
// index) before including this header. Inside a unit, cases register in source order (static
// initialisation of one unit is ordered); main() in tests/tests.cpp runs part 0, 1, ... in turn, so
// the run order is the source order of the former single tests.cpp whatever the link order.
// A new part gets the next index: add it to kTestParts and to aiverse_tests in CMakeLists.txt.
// Shared helpers used by several parts live here (static inline: one copy per unit, no state).
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>
#include "engine/core/ECS.h"
#include "engine/core/Fixed.h"
#include "engine/core/FixedMath.h"
#include "engine/core/Random.h"
#include "engine/data/Json.h"
#include "engine/data/JsonCompose.h"
#include "engine/sim/Replay.h"
#include "engine/sim/Simulation.h"
#include "engine/game/ComputerPlayer.h"
#include "engine/game/GameCore.h"

#ifndef AIVERSE_TEST_PART
#error "define AIVERSE_TEST_PART (the unit's index in the aiverse_tests run order) before including UnitTests.h"
#endif

using namespace aiverse;

extern int g_failed, g_checks;   // tests/tests.cpp
#define CHECK(cond) do { ++g_checks; if (!(cond)) { ++g_failed; std::printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

constexpr int kTestParts = 8;
using TestList = std::vector<std::pair<const char*, std::function<void()>>>;
TestList& testRegistry(int part);   // tests/tests.cpp
struct Reg { Reg(int part, const char* n, std::function<void()> f) { testRegistry(part).push_back({n, std::move(f)}); } };
#define TEST(name) static void name(); static Reg reg_##name(AIVERSE_TEST_PART, #name, name); static void name()

#ifndef AIVERSE_SOURCE_DIR
#define AIVERSE_SOURCE_DIR "."
#endif

static const std::string kSkirmish = std::string(AIVERSE_TEMPLATES_DIR) + "/skirmish";
static const std::string kMushrooms = std::string(AIVERSE_TEMPLATES_DIR) + "/mushrooms";

static inline std::unique_ptr<Simulation> makeSim(const std::string& game, const std::string& map, uint64_t seed) {
    SimConfig cfg; cfg.seed = seed;
    auto sim = std::make_unique<Simulation>(cfg, std::make_unique<game::GameCore>());
    sim->setup(readComposedJson(game + "/rules.json", fileReader()), Json::parseFile(game + "/" + map));   // rules may include files
    return sim;
}
static inline game::GameCore& mod(Simulation& s) { return s.module().as<game::GameCore>(); }
static inline Entity findType(Simulation& sim, const std::string& type, uint8_t owner) {
    int t = mod(sim).rules().findType(type);
    Entity found;
    sim.world().each<game::Unit, Owner>([&](Entity e, game::Unit& u, Owner& o) { if (!found.valid() && u.type == t && o.player == owner) found = e; });
    return found;
}
static inline uint64_t botMatch(const std::string& game, const std::string& map, uint64_t seed, uint32_t ticks,
                         std::vector<Command>* cmds = nullptr, std::vector<uint64_t>* hashes = nullptr, uint32_t* end = nullptr) {
    auto sim = makeSim(game, map, seed);
    std::vector<game::ComputerPlayer> bots;
    for (auto& p : sim->players()) bots.emplace_back(p.slot, seed);
    for (uint32_t t = 0; t < ticks && sim->result() == 0; ++t) {
        for (auto& b : bots) b.update(*sim);
        sim->step();
        if (hashes && sim->tick() % 50 == 0) hashes->push_back(sim->checksum());
    }
    if (cmds) *cmds = sim->executedCommands();
    if (end) *end = sim->tick();
    return sim->checksum();
}
static inline std::unique_ptr<Simulation> makeSimJson(const std::string& rules, const std::string& map, uint64_t seed = 1) {
    SimConfig cfg; cfg.seed = seed;
    auto sim = std::make_unique<Simulation>(cfg, std::make_unique<game::GameCore>());
    sim->setup(Json::parse(rules), Json::parse(map));
    return sim;
}
static inline int countType(Simulation& sim, const std::string& type, uint8_t owner, bool completeOnly = true) {
    int t = mod(sim).rules().findType(type), n = 0;
    sim.world().each<game::Unit, Owner>([&](Entity, game::Unit& u, Owner& o) {
        if (u.type == t && o.player == owner && u.hp > Real{} && (!completeOnly || !(u.flags & game::kUnitUnderConstruction))) ++n;
    });
    return n;
}
static inline void run(Simulation& sim, double seconds) { for (int i = 0; i < int(seconds * sim.tickRate()); ++i) sim.step(); }
static inline Real stockOf(Simulation& sim, uint8_t p, const std::string& res) { return sideEconomy(sim.world(), p).stock[size_t(mod(sim).rules().findResource(res))]; }
static inline std::string flatMap(int w, int h, const std::string& extra, const std::string& players = R"([{"name":"A","team":1},{"name":"B","team":2}])") {
    std::string rows;
    for (int y = 0; y < h; ++y) rows += std::string(y ? "," : "") + "\"" + std::string(size_t(w), '.') + "\"";
    return "{\"size\":[" + std::to_string(w) + "," + std::to_string(h) + "],\"players\":" + players + ",\"terrain\":{\"rows\":[" + rows + "]}" + extra + "}";
}
static const char* const kDungeonRules = R"({
  "resources": {"gold": {"start": 1000}, "food": {"start": 0}, "research": {"start": 0}},
  "diggable": {"D": {"hardness": 2}, "G": {"hardness": 2, "yields": {"gold": 150}}},
  "territory": {"startRadius": 2, "buildOnlyOwned": true},
  "hand": {"max": 4, "slapDamage": 5},
  "possession": {"cost": {"gold": 10}},
  "victory": "keyUnits",
  "rooms": {
    "lair": {"cost": {"gold": 10}, "supply": 1},
    "hatchery": {"cost": {"gold": 10}, "income": {"food": 0.5}},
    "library": {"cost": {"gold": 20}, "work": {"yields": {"research": 1}}}
  },
  "types": {
    "heart": {"structure": {"footprint": [2, 2]}, "health": {"max": 3000}, "key": true, "sight": 12, "produces": ["imp"]},
    "shrine": {"structure": {"footprint": [1, 1]}},
    "imp": {"move": {"speed": 4}, "digs": {"rate": 2}, "claimer": {"time": 0.5}, "health": {"max": 60}, "sight": 6},
    "portal": {"structure": {"footprint": [2, 2]}, "invulnerable": true, "claimedByTerritory": true, "portal": {"interval": 3}},
    "goblin": {"move": {"speed": 3}, "health": {"max": 100}, "weapons": [{"range": 1, "damage": 8}], "cost": {"supply": 1}, "sight": 6,
               "attractedBy": {"rooms": {"lair": 1}},
               "needs": {"hunger": {"interval": 5, "room": "hatchery", "time": 1, "cost": {"food": 1}},
                         "pay": {"interval": 4, "amount": {"gold": 30}}, "works": ["library"],
                         "happiness": {"unpaid": 0.5, "leaveBelow": 0.3, "leaveAfter": 2}}}
  }})";

// 24x12: own pocket on the left (x 1..9), dirt wall with a gold vein at x 10..13, open ground on the right.
static inline std::string dungeonMap(const std::string& entities) {
    std::string rows;
    for (int y = 0; y < 12; ++y) {
        std::string r(24, '.');
        r[0] = r[23] = '#';
        if (y == 0 || y == 11) r = std::string(24, '#');
        else for (int x = 10; x <= 13; ++x) r[size_t(x)] = (x == 10 && y == 6) ? 'G' : 'D';
        rows += std::string(y ? "," : "") + "\"" + r + "\"";
    }
    return R"({"size":[24,12],"players":[{"name":"A","team":1},{"name":"B","team":2}],"terrain":{"rows":[)" + rows + "]},\"entities\":[" +
           R"({"type":"heart","owner":1,"pos":[4,6]},{"type":"heart","owner":2,"pos":[20,6]})" + entities + "]}";
}
static inline Command rectCmd(uint8_t player, uint16_t type, int x, int y, int w, int h, int extra) {
    Command c; c.player = player; c.type = type;
    c.point = {Real::fromInt(x) + Real::fromRatio(1, 2), Real{}, Real::fromInt(y) + Real::fromRatio(1, 2)};
    c.param = game::rectParam(w, h, extra);
    return c;
}
static const char* const kFxRules = R"({
  "victory": "noUnits",
  "statuses": {
    "poison": {"tags": ["debuff", "magic"], "tick": {"damage": 5, "interval": 1}, "stacking": "stack", "maxStacks": 3},
    "regen": {"tags": ["buff"], "tick": {"heal": 10, "interval": 1}},
    "frost": {"tags": ["debuff", "magic"], "mods": [{"stat": "speed", "mul": 0.5}]},
    "rooted": {"tags": ["debuff"], "flags": ["root"]},
    "silenced": {"tags": ["debuff", "magic"], "flags": ["silence"]},
    "disarmed": {"tags": ["debuff"], "flags": ["disarm"]},
    "shielded": {"tags": ["buff"], "shield": 50},
    "stone": {"tags": ["buff"], "flags": ["invulnerable"]},
    "vampiric": {"tags": ["buff"], "mods": [{"stat": "lifesteal", "add": 0.5}]},
    "cloak": {"tags": ["buff"], "flags": ["invisible"]}
  },
  "types": {
    "mage": {"move": {"speed": 2}, "health": {"max": 500}, "energy": {"max": 1000, "start": 1000, "regen": 0},
      "abilities": [
        {"id": "rocket", "target": "unit", "range": 12, "cooldown": 1, "autocast": false, "delivery": {"type": "projectile", "speed": 5, "homing": true}, "effects": [{"type": "damage", "amount": 40}]},
        {"id": "mortar", "target": "point", "range": 12, "cooldown": 1, "autocast": false, "delivery": {"type": "projectile", "speed": 6, "arc": true}, "effects": [{"type": "damage", "amount": 30, "radius": 2, "falloff": 0.5}]},
        {"id": "lance", "target": "point", "range": 12, "cooldown": 1, "autocast": false, "delivery": {"type": "projectile", "speed": 8, "collide": true}, "effects": [{"type": "damage", "amount": 25}]},
        {"id": "strike", "target": "point", "range": 20, "cooldown": 1, "autocast": false, "delivery": {"type": "area", "delay": 2, "radius": 2}, "effects": [{"type": "damage", "amount": 60, "radius": 2}]},
        {"id": "beam", "target": "unit", "range": 12, "cooldown": 1, "autocast": false, "delivery": {"type": "channel", "duration": 3, "interval": 0.5}, "effects": [{"type": "damage", "amount": 10}]},
        {"id": "zap", "target": "unit", "range": 12, "cooldown": 1, "autocast": false, "delivery": {"type": "chain", "jumps": 3, "jumpRadius": 3, "jumpFalloff": 0.5}, "effects": [{"type": "damage", "amount": 80}]},
        {"id": "breath", "target": "point", "range": 8, "cooldown": 1, "autocast": false, "delivery": {"type": "cone", "angle": 60, "length": 6}, "effects": [{"type": "damage", "amount": 20}]},
        {"id": "slowcast", "target": "unit", "range": 12, "cooldown": 1, "autocast": false, "castTime": 1, "backswing": 0.5, "effects": [{"type": "damage", "amount": 50}]}
      ]},
    "dummy": {"move": {"speed": 2}, "health": {"max": 1000}}
  }})";

static inline Real dist2DTest(Vec3 a, Vec3 b) { return (a - b).xz().length(); }
static inline Entity unitAt(Simulation& sim, Real x, Real z) {
    Entity best; Real bd{};
    sim.world().each<game::Unit, Transform>([&](Entity e, game::Unit&, Transform& t) {
        Real d = (t.pos - Vec3{x, Real{}, z}).xz().length();
        if (!best.valid() || d < bd) { best = e; bd = d; }
    });
    return best;
}
static inline Real hpAt(Simulation& sim, int x, int z) { return sim.world().get<game::Unit>(unitAt(sim, Real::fromInt(x), Real::fromInt(z))).hp; }
static inline void castAbility(Simulation& sim, Entity caster, int idx, Entity target, Vec3 point) {
    Command c; c.player = sim.world().get<Owner>(caster).player; c.type = game::kCmdAbility; c.units = {caster}; c.param = idx; c.target = target; c.point = point;
    sim.submit(c);
}
static inline Vec3 P(double x, double z) { return {fromQ16(int64_t(x * 65536)), Real{}, fromQ16(int64_t(z * 65536))}; }
static inline std::unique_ptr<Simulation> fxSim(const char* rules, const std::string& dummies, uint64_t seed = 1) {
    return makeSimJson(rules, flatMap(40, 20, ",\"entities\":[{\"type\":\"mage\",\"owner\":1,\"pos\":[5,10]}" + dummies + "]"), seed);
}
static inline std::string dummy(double x, double z, int owner = 2, const char* type = "dummy") {
    char b[160]; std::snprintf(b, sizeof b, ",{\"type\":\"%s\",\"owner\":%d,\"pos\":[%.2f,%.2f]}", type, owner, x, z); return b;
}
static const char* kFxRules2 = R"({
  "victory": "noUnits",
  "resources": {"gold": {"start": 100}},
  "statuses": {
    "poison": {"tags": ["debuff", "magic"], "tick": {"damage": 5, "interval": 1}, "stacking": "stack", "maxStacks": 3},
    "regen": {"tags": ["buff"], "tick": {"heal": 10, "interval": 1}},
    "frost": {"tags": ["debuff", "magic"], "mods": [{"stat": "speed", "mul": 0.5}]},
    "rooted": {"tags": ["debuff"], "flags": ["root"]},
    "silenced": {"tags": ["debuff", "magic"], "flags": ["silence"]},
    "disarmed": {"tags": ["debuff"], "flags": ["disarm"]},
    "shielded": {"tags": ["buff"], "shield": 50},
    "stone": {"tags": ["buff"], "flags": ["invulnerable"]},
    "vampiric": {"tags": ["buff"], "mods": [{"stat": "lifesteal", "add": 0.5}]},
    "cloak": {"tags": ["buff"], "flags": ["invisible"]},
    "focus": {"tags": ["buff"], "mods": [{"stat": "energyRegen", "mul": 3}]}
  },
  "techs": {"lore": {"cost": {"time": 1}}},
  "playerAbilities": [
    {"id": "poison", "cost": {}, "effects": [{"type": "status", "status": "poison", "duration": 6, "radius": 0.6}]},
    {"id": "regen", "cost": {}, "effects": [{"type": "status", "status": "regen", "duration": 3, "radius": 0.6, "affects": "allies"}]},
    {"id": "frost", "cost": {}, "effects": [{"type": "status", "status": "frost", "duration": 5, "radius": 0.6}]},
    {"id": "root", "cost": {}, "effects": [{"type": "status", "status": "rooted", "duration": 3, "radius": 0.6}]},
    {"id": "silence", "cost": {}, "effects": [{"type": "status", "status": "silenced", "duration": 3, "radius": 0.6}]},
    {"id": "disarm", "cost": {}, "effects": [{"type": "status", "status": "disarmed", "duration": 3, "radius": 0.6}]},
    {"id": "shield", "cost": {}, "effects": [{"type": "status", "status": "shielded", "duration": 10, "radius": 0.6, "affects": "allies"}]},
    {"id": "stone", "cost": {}, "effects": [{"type": "status", "status": "stone", "duration": 3, "radius": 0.6, "affects": "allies"}]},
    {"id": "vamp", "cost": {}, "effects": [{"type": "status", "status": "vampiric", "duration": 10, "radius": 0.6, "affects": "allies"}]},
    {"id": "cloak", "cost": {}, "effects": [{"type": "status", "status": "cloak", "duration": 10, "radius": 0.6, "affects": "allies"}]},
    {"id": "cleanse", "cost": {}, "effects": [{"type": "dispel", "from": "enemies", "radius": 0.6, "affects": "allies"}]},
    {"id": "stomp", "cost": {}, "effects": [{"type": "knockback", "amount": 3, "radius": 3}]},
    {"id": "pull", "cost": {}, "effects": [{"type": "knockback", "amount": -3, "radius": 12}]},
    {"id": "wolves", "cost": {}, "effects": [{"type": "spawn", "unit": "wolf", "count": 2, "limit": 3, "duration": 30}]},
    {"id": "recall", "cost": {}, "effects": [{"type": "teleport", "shape": "map", "affects": "own", "kind": "unit", "ofType": "dummy"}]},
    {"id": "tithe", "cost": {}, "effects": [{"type": "resource", "resource": "gold", "amount": 50, "affects": "self", "shape": "map"}]},
    {"id": "rob", "cost": {}, "effects": [{"type": "resource", "resource": "gold", "amount": -40, "transfer": true, "shape": "map"}]},
    {"id": "burn", "cost": {}, "effects": [{"type": "energyBurn", "amount": 60, "percent": 1, "radius": 0.6}]},
    {"id": "flare", "cost": {}, "effects": [{"type": "reveal", "radius": 4, "duration": 5}]},
    {"id": "focus", "cost": {}, "effects": [{"type": "status", "status": "focus", "duration": 10, "radius": 0.6, "affects": "allies"}]}
  ],
  "types": {
    "dummy": {"move": {"speed": 2}, "health": {"max": 1000}, "energy": {"max": 200, "start": 100, "regen": 1}, "sight": 3},
    "archer": {"move": {"speed": 2}, "health": {"max": 300}, "sight": 8, "weapons": [{"range": 5, "damage": 10, "cooldown": 1,
               "onHit": {"chance": 1, "effects": [{"type": "status", "status": "poison", "duration": 3}]}}]},
    "wolf": {"move": {"speed": 3}, "health": {"max": 100}},
    "hero": {"move": {"speed": 2}, "health": {"max": 500}, "energy": {"max": 500, "start": 500}, "hero": {"levels": [10, 20]}, "unique": false,
             "abilities": [
               {"id": "bolt", "target": "unit", "range": 10, "cooldown": 6, "charges": 2, "autocast": false, "effects": [{"type": "damage", "amount": 10}],
                "levels": [{"effects": [{"amount": 30}]}]},
               {"id": "secret", "target": "unit", "range": 10, "cooldown": 1, "autocast": false, "requires": ["lore"], "effects": [{"type": "damage", "amount": 5}]},
               {"id": "mend", "target": "unit", "range": 8, "cooldown": 1, "smart": "lowestHpAlly", "effects": [{"type": "heal", "amount": 100}]}
             ], "researches": []},
    "school": {"structure": {"footprint": [2, 2]}, "researches": ["lore"]}
  }})";

static inline int paIndex(Simulation& sim, const char* id) { return mod(sim).rules().findPlayerAbility(id); }
static inline void cast(Simulation& sim, uint8_t player, const char* id, Vec3 p, Entity target = kNullEntity) {
    Command c; c.player = player; c.type = game::kCmdPlayerAbility; c.param = paIndex(sim, id); c.point = p; c.target = target;
    sim.submit(c);
}
static inline std::unique_ptr<Simulation> fx2(const std::string& ents, uint64_t seed = 1) {
    return makeSimJson(kFxRules2, flatMap(40, 20, ",\"entities\":[" + ents.substr(1) + "]"), seed);
}
static const char* const kBwRules = R"({
  "victory": "noEntities",
  "lanes": {"left": 1, "right": 1, "spacing": 0.4},
  "resources": {"mana": {"start": 100, "regen": 2, "capped": true, "storage": 200}, "morale": {"start": 50}},
  "statuses": {
    "frozen": {"tags": ["debuff", "magic"], "flags": ["stun"]},
    "plague": {"tags": ["debuff", "magic"], "flags": ["spreads"], "garrisonPerSecond": -1},
    "locked": {"tags": ["debuff"], "flags": ["lock"]},
    "fort": {"tags": ["buff"], "mods": [{"stat": "defense", "mul": 2}]},
    "aegis": {"tags": ["buff"], "flags": ["invulnerable"]},
    "barrier5": {"tags": ["buff"], "shield": 5},
    "revenge": {"tags": ["buff"], "onCaptured": [{"type": "garrisonKill", "percent": 1, "shape": "target", "affects": "any"}]},
    "boom": {"tags": ["buff"], "mods": [{"stat": "productionSpeed", "mul": 3}]},
    "flight": {"tags": ["buff"], "flags": ["flying"]},
    "muted": {"tags": ["debuff"], "flags": ["silence"]},
    "drought": {"tags": ["debuff"], "flags": ["freezeRegen"]},
    "wind": {"tags": ["debuff"], "mods": [{"stat": "speed", "mul": 0.5}]},
    "watch": {"tags": ["buff"], "flags": ["alert"]},
    "aura": {"tags": ["buff"], "tick": {"interval": 0.5, "effects": [{"type": "damage", "amount": 1, "radius": 1.5}]}}
  },
  "loadoutSlots": 30,
  "playerAbilities": [
    {"id": "bomb", "target": "structure", "effects": [{"type": "garrisonKill", "percent": 0.5}]},
    {"id": "landing", "target": "structure", "effects": [{"type": "garrisonAdd", "amount": 10, "affects": "own"}]},
    {"id": "defector", "target": "structure", "effects": [{"type": "garrisonConvert", "percent": 0.4}]},
    {"id": "panic", "target": "structure", "effects": [{"type": "garrisonPanic", "percent": 0.3}]},
    {"id": "possession", "target": "structure", "effects": [{"type": "capture", "duration": 3, "neutral": true}]},
    {"id": "swap", "target": "structure", "effects": [{"type": "swap"}]},
    {"id": "casttower", "target": "structure", "effects": [{"type": "transform", "to": "tower", "duration": 3, "affects": "any"}]},
    {"id": "upgrade", "target": "structure", "effects": [{"type": "level", "delta": 1, "affects": "own"}]},
    {"id": "downgrade", "target": "structure", "effects": [{"type": "level", "delta": -1, "duration": 3}]},
    {"id": "average", "target": "structure", "effects": [{"type": "equalize", "affects": "own"}]},
    {"id": "redirect", "target": "structure", "effects": [{"type": "redirect", "duration": 10, "affects": "own"}]},
    {"id": "lock", "target": "structure", "effects": [{"type": "status", "status": "locked", "duration": 5}]},
    {"id": "fortify", "target": "structure", "effects": [{"type": "status", "status": "fort", "duration": 20, "affects": "own"}]},
    {"id": "aegis", "target": "structure", "effects": [{"type": "status", "status": "aegis", "duration": 20, "affects": "own"}]},
    {"id": "shield5", "target": "structure", "effects": [{"type": "status", "status": "barrier5", "duration": 20, "affects": "own"}]},
    {"id": "plague", "target": "structure", "effects": [{"type": "status", "status": "plague", "duration": 30}]},
    {"id": "revenge", "target": "structure", "effects": [{"type": "status", "status": "revenge", "duration": 30, "affects": "own"}]},
    {"id": "resurrect", "target": "structure", "effects": [{"type": "garrisonAdd", "percent": 1, "ofLost": true, "affects": "own"}]},
    {"id": "boom", "target": "structure", "effects": [{"type": "status", "status": "boom", "duration": 10, "affects": "own"}]},
    {"id": "freeze", "target": "group", "effects": [{"type": "status", "status": "frozen", "duration": 3, "shape": "group"}]},
    {"id": "gohome", "target": "group", "effects": [{"type": "sendBack", "mode": "home", "shape": "group"}]},
    {"id": "throwback", "target": "group", "effects": [{"type": "sendBack", "mode": "throwBack", "amount": 4, "shape": "group"}]},
    {"id": "illusion", "target": "group", "effects": [{"type": "clone", "fake": true, "shape": "group", "affects": "own"}]},
    {"id": "closerows", "target": "group", "effects": [{"type": "formation", "shape": "group", "affects": "own"}]},
    {"id": "hypnosis", "target": "group", "effects": [{"type": "convert", "percent": 0.5, "shape": "group"}]},
    {"id": "flywave", "target": "group", "effects": [{"type": "status", "status": "flight", "duration": 20, "shape": "group", "affects": "own"}]},
    {"id": "killaura", "target": "group", "effects": [{"type": "status", "status": "aura", "duration": 20, "shape": "group", "affects": "own"}]},
    {"id": "barrier", "target": "point", "effects": [{"type": "spawn", "unit": "wall"}]},
    {"id": "mines", "target": "point", "effects": [{"type": "area", "trigger": "contact", "radius": 1, "maxTriggers": 3, "effects": [{"type": "kill", "shape": "target"}]}]},
    {"id": "tornado", "target": "group", "effects": [{"type": "area", "motion": "lane", "speed": 6, "lifetime": 20, "interval": 0.25, "trigger": "periodic", "radius": 1.2,
                                                      "effects": [{"type": "kill", "radius": 1.2}]}]},
    {"id": "shortway", "target": "point", "effects": [{"type": "area", "trigger": "contact", "radius": 1.5, "lifetime": 20, "teleportTo": [12, 0], "affects": "own"}]},
    {"id": "souls", "target": "point", "effects": [{"type": "area", "trigger": "periodic", "radius": 4, "lifetime": 20, "deathSpawn": "skeleton"}]},
    {"id": "silence", "target": "player", "effects": [{"type": "playerStatus", "status": "muted", "duration": 10}]},
    {"id": "drought", "target": "player", "effects": [{"type": "playerStatus", "status": "drought", "duration": 10}]},
    {"id": "wind", "target": "player", "effects": [{"type": "playerStatus", "status": "wind", "duration": 10}]},
    {"id": "watch", "target": "player", "effects": [{"type": "playerStatus", "status": "watch", "duration": 60, "affects": "self"}]},
    {"id": "thief", "target": "player", "effects": [{"type": "resource", "resource": "morale", "amount": -20, "transfer": true}]},
    {"id": "share", "target": "player", "effects": [{"type": "equalizeResource", "resource": "morale", "affects": "any"}]},
    {"id": "sacrifice", "target": "structure", "effects": [{"type": "sacrifice", "percent": 0.5, "gain": {"mana": 2}, "affects": "own"}]},
    {"id": "steal", "target": "player", "effects": [{"type": "stealSkill", "duration": 30}]},
    {"id": "breakmagic", "target": "none", "effects": [{"type": "dispel", "shape": "map", "affects": "any"}]},
    {"id": "slowdown", "target": "player", "effects": [{"type": "cooldown", "amount": 20}]},
    {"id": "nuke", "target": "point", "cost": {"mana": 50}, "cooldown": 30, "initialCooldown": 5, "castTime": 2,
     "effects": [{"type": "garrisonKill", "amount": 5, "radius": 2, "kind": "structure"}],
     "levels": [{"effects": [{"amount": 10}]}, {"effects": [{"amount": 15}]}]},
    {"id": "tide", "target": "structure", "autoEvery": 10, "effects": [{"type": "garrisonAdd", "amount": 2, "affects": "own"}]},
    {"id": "blessed", "passive": true, "status": {"id": "bless", "incomeMult": {"mana": 2}}}
  ],
  "types": {
    "spore": {"move": {"speed": 2.4, "radius": 0.15}, "health": {"max": 1}, "entersGarrison": true},
    "hut": {"structure": {"footprint": [2, 2]}, "invulnerable": true, "level": 1, "upgrades": ["hut2"], "garrison": {"max": 40, "unit": "spore", "interval": 1, "capturable": true}},
    "hut2": {"structure": {"footprint": [2, 2]}, "invulnerable": true, "level": 2, "garrison": {"max": 60, "unit": "spore", "interval": 0.8, "capturable": true}},
    "tower": {"structure": {"footprint": [2, 2]}, "invulnerable": true, "level": 1, "garrison": {"max": 20, "unit": "spore", "capturable": true}, "weapons": [{"range": 4, "damage": 1, "cooldown": 1}]},
    "wall": {"health": {"max": 5}, "move": {"speed": 0, "radius": 0.6}, "blocksLanes": true},
    "skeleton": {"move": {"speed": 2}, "health": {"max": 20}}
  }})";

static inline std::string bwMap(const std::string& extra = "", const std::string& loadA = "", const std::string& loadB = "") {
    std::string players = std::string("[{\"name\":\"A\",\"team\":1") + (loadA.empty() ? "" : ",\"loadout\":" + loadA) + "},{\"name\":\"B\",\"team\":2" +
                          (loadB.empty() ? "" : ",\"loadout\":" + loadB) + "}]";
    return flatMap(40, 16, R"(,"entities":[
      {"type":"hut","owner":1,"pos":[4,8],"garrison":20},{"type":"hut","owner":1,"pos":[10,3],"garrison":5},
      {"type":"hut","owner":2,"pos":[36,8],"garrison":20},{"type":"hut","owner":2,"pos":[30,13],"garrison":10},
      {"type":"hut","owner":0,"pos":[20,8],"garrison":3})" + extra + "]", players);
}
static inline Entity hutAt(Simulation& sim, int x, int z) { return unitAt(sim, Real::fromInt(x), Real::fromInt(z)); }
static inline int garrisonOf(Simulation& sim, Entity e) { return sim.world().get<game::Garrison>(e).count; }
static inline void send(Simulation& sim, uint8_t player, Entity from, Entity to, int pct) {
    Command c; c.player = player; c.type = game::kCmdSend; c.units = {from}; c.target = to; c.param = pct; sim.submit(c);
}
#define GEN_GOLD_NOISE 0xb63f6f508d85105full
// SPATIUM stage 45 path search migration: recorded from the pre-migration searches.
#define NAV_PATH_GOLD_GRID 0x1acedd535831fff0ull
#define NAV_PATH_GOLD_NAV 0xacb06afcfe2de7b4ull
#define NAV_PATH_GOLD_HYBRID 0x068b95aaf7e0c9bcull   // 2026-12-10: "hybrid" runs on the NAV composite planner (was 0xece3d7ce5051b188)
#define NAV_PATH_GOLD_SPHERE 0x0f30e8239d57de01ull
#define NAV_PATH_GOLD_PLANET_GEN 0x0915538c89aedf52ull
#define GEN_GOLD_CLASSIC 0xbca2c83d9c0791c8ull
#define GEN_GOLD_CONTINENTS 0x169af2ca325ff112ull
#define GEN_GOLD_ISLANDS 0x954d027fe4f6f9f7ull
#define GEN_GOLD_HIGHLANDS 0x9e9e30de7fecd4e7ull
#define GEN_GOLD_CANYONS 0x7fcf37e9490ffb17ull
#define GEN_GOLD_LANES 0x6010e5d33a6a8fdbull
#define GEN_GOLD_CAVES 0xd348fb3d9f4d2f55ull
#define GEN_GOLD_METAL 0x5e11afce218433b2ull
#define GEN_GOLD_PLANET_WORLD 0x5a4bc2a514b61323ull
#define GEN_GOLD_PLANET 0x88818babb637e26full
static const std::string kPlanets = std::string(AIVERSE_TEMPLATES_DIR) + "/planets";
static inline Entity spawnAt(Simulation& sim, const std::string& type, uint8_t owner, double x, double z) {
    return mod(sim).spawn(sim, uint16_t(mod(sim).rules().findType(type)), owner, Vec3{Real::fromRatio(int64_t(x * 100), 100), Real{}, Real::fromRatio(int64_t(z * 100), 100)});
}
static inline std::unique_ptr<Simulation> scriptSim(const std::vector<std::pair<std::string, std::string>>& files, uint64_t seed = 1, Json* rulesOut = nullptr) {
    Json rules = Json::parseFile(kSkirmish + "/rules.json");
    Json list = Json::array(), src = Json::object();
    for (auto& [p, t] : files) { list.push(Json::string(p)); src.set(p, Json::string(t)); }
    rules.set("scripts", list);
    rules.set("$scriptSources", src);
    if (rulesOut) *rulesOut = rules;
    SimConfig cfg; cfg.seed = seed;
    auto sim = std::make_unique<Simulation>(cfg, std::make_unique<game::GameCore>());
    sim->setup(rules, Json::parseFile(kSkirmish + "/maps/valley.json"));
    return sim;
}
static inline bool scriptLogHas(Simulation& sim, const std::string& text, bool error = true) {
    auto* se = mod(sim).scripts();
    if (!se) return false;
    for (auto& e : se->log()) if (e.error == error && e.text.find(text) != std::string::npos) return true;
    return false;
}
static inline Real gold(Simulation& sim, uint8_t p) { return sideEconomy(sim.world(), p).stock[size_t(mod(sim).rules().findResource("gold"))]; }
// from tests/tests_modes.inc
namespace modes_t {
inline const char* kTypes = R"("types": {
    "village": {"structure": {"footprint": [2, 2]}, "invulnerable": true, "garrison": {"max": 30, "unit": "shroom", "interval": 100}},
    "tower": {"structure": {"footprint": [2, 2]}, "invulnerable": true, "garrison": {"max": 30, "unit": "shroom", "interval": 100}},
    "shroom": {"move": {"speed": 3}, "entersGarrison": true}})";
inline std::string rules(const std::string& extra) { return std::string("{") + extra + (extra.empty() ? "" : ",") + kTypes + "}"; }
inline std::string rows(int w, int h) {
    std::string s;
    for (int y = 0; y < h; ++y) s += std::string(y ? "," : "") + "\"" + std::string(size_t(w), '.') + "\"";
    return s;
}
// players: list of teams; entities: JSON list body
inline std::string map(const std::vector<int>& teams, const std::string& entities, const std::string& extra = "") {
    std::string pl;
    for (size_t i = 0; i < teams.size(); ++i) pl += std::string(i ? "," : "") + R"({"name":"P)" + std::to_string(i + 1) + R"(","team":)" + std::to_string(teams[i]) + "}";
    return R"({"size":[40,20],"players":[)" + pl + R"(],"terrain":{"rows":[)" + rows(40, 20) + R"(]},"entities":[)" + entities + "]" + extra + "}";
}
inline std::string ent(const char* type, int owner, int x, int z, const char* extra = "") {
    return std::string(R"({"type":")") + type + R"(","owner":)" + std::to_string(owner) + R"(,"pos":[)" + std::to_string(x) + "," + std::to_string(z) + "],\"garrison\":5" + extra + "}";
}
inline Entity at(Simulation& sim, int x, int z) {
    Entity found;
    sim.world().each<game::Unit, Transform>([&](Entity e, game::Unit&, Transform& t) {
        if (dist2DTest(t.pos, Vec3{Real::fromInt(x), Real{}, Real::fromInt(z)}) < Real::fromInt(2)) found = e;
    });
    return found;
}
inline bool alive(Simulation& sim, uint8_t p) { auto* pi = sim.player(p); return pi && pi->alive; }
} // namespace modes_t
