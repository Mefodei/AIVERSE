// Gameplay Lua -> C++ port (owner rule 2026-12-05: gameplay in C++, Lua only for UI). Runs the sample
// projects whose rules became project C++ modules (native/) headless with bots and scripted player commands,
// and prints one outcome line per project and seed:
//   <project> seed <s> tick=<t> result=<r> messages=<n> digest=<16 hex>
// The digest covers the gameplay state (players, stocks, trigger variables, message texts, every unit with
// type / hp / flags / owner / position / buffs / hero level), not the script or native module storage: the Lua
// version kept its state in ScriptStore, the C++ version in typed ECS resources, so Simulation::checksum differs by
// design. Usage:
//   aiverse_lua_port_parity_test <projects root> [--expect FILE]
// <projects root> holds examples/genres/rts/... and demos/... . Run it on a tree of the Lua version (before
// the port) to record the baseline (tests/lua_port/baseline.txt), and on the repository with --expect to
// check that the C++ modules reproduce it. Every project with native modules is also saved, restored into a
// fresh simulation and continued: the checksums must match tick by tick.
#include "engine/data/JsonCompose.h"
#include "engine/game/ComputerPlayer.h"
#include "engine/game/GameCore.h"
#include "engine/game/Script.h"
#include "engine/game/Tiles.h"
#include "engine/sim/Simulation.h"
#include <cstdio>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <set>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

std::unique_ptr<aiverse::game::NativeModule> createActionRpgRules();
std::unique_ptr<aiverse::game::NativeModule> createSurvivorsRules();
std::unique_ptr<aiverse::game::NativeModule> createTowerDefenseRules();
std::unique_ptr<aiverse::game::NativeModule> createMobaRules();
std::unique_ptr<aiverse::game::NativeModule> createIdleRules();
std::unique_ptr<aiverse::game::NativeModule> createCityBuilderRules();
std::unique_ptr<aiverse::game::NativeModule> createColonyRules();
std::unique_ptr<aiverse::game::NativeModule> createSurvivalRules();
std::unique_ptr<aiverse::game::NativeModule> createCourtyardRules();
std::unique_ptr<aiverse::game::NativeModule> createEncounterRules();
std::unique_ptr<aiverse::game::NativeModule> createSelectionRules();

using namespace aiverse;
namespace g = aiverse::game;

namespace {
int failures = 0;
#define EXPECT(cond, what) do { if (!(cond)) { std::printf("FAIL %s: %s\n", name.c_str(), what); ++failures; } } while (0)

std::vector<g::NativeDefinition> definitions() {
    return {{"action_rpg_rules", 1, &createActionRpgRules}, {"survivors_rules", 1, &createSurvivorsRules},
            {"tower_defense_rules", 1, &createTowerDefenseRules}, {"moba_rules", 1, &createMobaRules},
            {"idle_rules", 1, &createIdleRules}, {"city_builder_rules", 1, &createCityBuilderRules},
            {"colony_rules", 1, &createColonyRules}, {"survival_rules", 1, &createSurvivalRules},
            {"courtyard", 1, &createCourtyardRules}, {"encounter", 1, &createEncounterRules},
            {"selection_range", 1, &createSelectionRules}};
}

// A player command at a whole second of the match: a rules command by id (with optional point argument) or a
// built-in command made by `make` (nullopt-like: empty type skips it).
struct Step {
    uint32_t second;
    std::string command;                       // rules "commands" id, or empty for `make`
    Vec3 point{};
    bool hasPoint = false;
    std::function<Command(Simulation&)> make;  // built-in commands
};
struct Project {
    std::string name, dir;
    uint32_t maxSeconds;
    std::vector<Step> steps;
};

Step rulesCommand(uint32_t s, const char* id) { return {s, id, {}, false, {}}; }
Step pointCommand(uint32_t s, const char* id, int x, int z) { return {s, id, Vec3{Real::fromInt(x), Real{}, Real::fromInt(z)}, true, {}}; }

std::vector<Project> projects() {
    std::vector<Project> out;
    const std::vector<Step> hero = {pointCommand(3, "move_hero", 14, 12), pointCommand(20, "move_hero", 18, 12), pointCommand(40, "move_hero", 12, 10)};
    auto genre = [&](const char* n, uint32_t seconds, std::vector<Step> steps) {
        out.push_back({n, std::string("examples/genres/rts/") + n, seconds, std::move(steps)});
    };
    genre("idle", 120, {});
    genre("city-builder", 120, {});
    genre("colony", 120, {});
    genre("survival", 120, {});
    genre("tower-defense", 120, {});
    genre("moba", 120, hero);
    genre("action-rpg", 120, hero);
    std::vector<Step> survivors = hero;
    for (uint32_t s = 10; s <= 110; s += 10) survivors.push_back(rulesCommand(s, s % 20 ? "power" : "speed"));
    genre("survivors", 120, survivors);
    out.push_back({"order-upgrade", "demos/order-upgrade", 45,
                   {rulesCommand(6, "restart_upgrade"), rulesCommand(30, "restart_upgrade")}});
    out.push_back({"selection-targeting", "demos/selection-targeting", 20,
                   {rulesCommand(2, "enable_oaks"), rulesCommand(5, "disable_oaks"), rulesCommand(8, "enable_oaks")}});
    auto possess = [](bool enter) {
        return [enter](Simulation& sim) {
            Command c;
            c.player = 1;
            c.type = g::kCmdPossess;
            if (enter) {
                auto& gc = sim.module().as<g::GameCore>();
                const auto scouts = gc.unitsOf(sim, 1, gc.rules().findType("scout"));
                if (!scouts.empty()) c.units = {scouts[0]};
            }
            return c;
        };
    };
    out.push_back({"campaign-encounter", "demos/campaign-encounter", 30,
                   {{2, "", {}, false, possess(true)}, {15, "", {}, false, possess(false)}}});
    return out;
}

std::string readFile(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(f), {});
}

struct Loaded { Json rules, map; };
Loaded load(const std::string& dir) {
    const Json manifest = Json::parseFile(dir + "/game.json");
    Json map = Json::parseFile(dir + "/" + manifest["maps"][size_t(0)].getStr("file"));
    auto read = [&](const std::string& p, std::string& out) {
        std::ifstream f(dir + "/" + p, std::ios::binary);
        if (!f) return false;
        out.assign(std::istreambuf_iterator<char>(f), {});
        return true;
    };
    std::string err;
    if (!g::applyTilesToMap(map, read, &err)) throw std::runtime_error(err);
    Json rules = readComposedJson(dir + "/" + manifest.getStr("rules", "rules.json"), fileReader());
    if (!g::embedScripts(rules, map, read, &err)) throw std::runtime_error(err);   // the Lua baseline tree
    return {rules, map};
}

std::unique_ptr<Simulation> make(const Loaded& l, uint64_t seed) {
    auto sim = std::make_unique<Simulation>(SimConfig{seed}, std::make_unique<g::GameCore>(definitions()));
    sim->setup(l.rules, l.map);
    return sim;
}

void submitSteps(Simulation& sim, const Project& p) {
    if (sim.tick() % sim.tickRate() != 0) return;
    auto& gc = sim.module().as<g::GameCore>();
    for (const Step& s : p.steps) {
        if (s.second * sim.tickRate() != sim.tick()) continue;
        Command c;
        if (s.make) c = s.make(sim);
        else {
            const int index = gc.scripts() ? gc.scripts()->findCommand(s.command) : -1;
            if (index < 0) continue;
            c.player = 1;
            c.type = g::kCmdScript;
            c.param = index;
            if (s.hasPoint) c.args = {q16(s.point.x), q16(s.point.z)};
        }
        sim.submit(c);
    }
}

// Gameplay state only (see the file comment).
uint64_t digest(Simulation& sim) {
    auto& gc = sim.module().as<g::GameCore>();
    World& w = sim.world();
    const g::GameState& gs = gc.state(sim);
    Hasher h;
    h.u32(sim.tick()); h.i32(sim.result()); h.i32(gs.winnerTeam);
    for (const auto& p : sim.players()) { h.u32(p.slot); h.u32(p.alive ? 1 : 0); }
    for (const auto& p : g::sideEconomies(w)) for (Real s : p.stock) h.fx(s);
    for (const auto& [k, v] : game::triggerState(w).vars) { h.str(k); h.fx(v); }
    for (const auto& m : game::triggerState(w).messages) h.str(m);
    w.each<g::Unit, Owner, Transform>([&](Entity e, g::Unit& u, Owner& o, Transform& t) {
        h.u64(e.packed()); h.u32(u.type); h.fx(u.hp); h.u32(u.flags); h.u32(o.player); h.v3(t.pos);
        if (auto* b = w.tryGet<g::Buffs>(e)) {
            h.u32(uint32_t(b->list.size()));
            for (const auto& x : b->list) { h.u32(uint32_t(x.stat)); h.fx(x.add); h.fx(x.mul); h.u32(x.until); }
        }
        if (auto* hr = w.tryGet<g::Hero>(e)) { h.i32(hr->level); h.fx(hr->xp); }
    });
    return h.value();
}

std::string run(const std::string& root, const Project& p, uint64_t seed) {
    const std::string name = p.name;
    const Loaded l = load(root + "/" + p.dir);
    const bool native = l.rules["nativeModules"].isArray();
    auto sim = make(l, seed);
    // ECS-only E4.1: every module tick runs as its declared system "native.<id>"; the audit reports any write
    // outside the declarations (the GameCore systems' and the modules', see NativeModule::tickAccess).
    sim->setAccessAudit(true);
    auto& gc = sim->module().as<g::GameCore>();
    if (native) {
        EXPECT(!sim->world().resourceConst<g::NativeStore>(), "ported sample still has a legacy store");
        for (const auto& m : l.rules["nativeModules"].items()) EXPECT(gc.native().loaded(m.getStr("id")), "module not loaded");
        EXPECT(!gc.scripts() || !gc.scripts()->hasUserScripts(), "simulation Lua left in a ported project");
    }
    std::vector<g::ComputerPlayer> bots;
    for (const auto& pl : sim->players()) bots.emplace_back(pl.slot, seed);
    const uint32_t maxTicks = p.maxSeconds * sim->tickRate();
    // save / restore check point: mid-match, away from the scripted command ticks
    const uint32_t saveAt = (p.maxSeconds / 2) * sim->tickRate() + sim->tickRate() / 2 + 1;
    std::string saved;
    std::vector<std::string> savedBots;
    std::vector<uint64_t> after;
    int messages = 0;
    while (sim->result() == 0 && sim->tick() < maxTicks) {
        if (sim->tick() == saveAt) { saved = sim->serialize(); for (const auto& bot : bots) savedBots.push_back(bot.saveState(*sim)); }
        submitSteps(*sim, p);
        for (auto& b : bots) b.update(*sim);
        sim->step();
        for (const auto& ev : sim->events()) if (ev.type == g::kEvMessage) ++messages;
        if (!saved.empty()) after.push_back(sim->checksum());
    }
    if (gc.scripts()) EXPECT(gc.scripts()->errorCount() == 0, "script errors");
    std::set<std::string> undeclared;
    for (const auto& v : sim->accessViolations())
        undeclared.insert(v.system + " writes undeclared " + (v.resource ? "resource " : "") + v.typeName());
    for (const auto& u : undeclared) EXPECT(false, u.c_str());
    if (native && !saved.empty()) {
        auto restored = make(l, seed);
        std::string error;
        EXPECT(restored->deserialize(saved, &error), ("restore: " + error).c_str());
        for (size_t i = 0; i < bots.size(); ++i)
            EXPECT(bots[i].loadState(*restored, savedBots[i]), "bot restore");
        for (size_t i = 0; i < after.size() && failures == 0; ++i) {
            submitSteps(*restored, p);
            for (auto& b : bots) b.update(*restored);
            restored->step();
            if (restored->checksum() != after[i]) { EXPECT(false, ("restored desync at tick " + std::to_string(restored->tick())).c_str()); break; }
        }
    }
    char line[256];
    std::snprintf(line, sizeof line, "%s seed %llu tick=%u result=%d messages=%d digest=%016llx", name.c_str(),
                  (unsigned long long)seed, sim->tick(), sim->result(), messages, (unsigned long long)digest(*sim));
    return line;
}
} // namespace

int main(int argc, char** argv) {
    if (argc < 2) { std::printf("usage: %s <projects root> [--expect FILE]\n", argv[0]); return 2; }
    const std::string root = argv[1];
    std::map<std::string, std::string> expected;   // "<project> seed <s>" -> line
    if (argc >= 4 && std::string(argv[2]) == "--expect") {
        std::istringstream in(readFile(argv[3]));
        for (std::string l; std::getline(in, l);) {
            while (!l.empty() && (l.back() == '\r' || l.back() == ' ' || l.back() == '\t')) l.pop_back();   // CRLF checkouts
            if (l.empty() || l[0] == '#') continue;
            const auto cut = l.find(" tick=");
            if (cut != std::string::npos) expected[l.substr(0, cut)] = l;
        }
        if (expected.empty()) { std::printf("FAIL: no baseline lines in %s\n", argv[3]); return 1; }
    }
    {   // a rules command handled in C++ needs its module in nativeModules: a load error, not a silent no-op
        const std::string name = "native-command-validation";
        Loaded l = load(root + "/demos/selection-targeting");
        if (l.rules["nativeModules"].isArray()) {
            l.rules.erase("nativeModules");
            bool threw = false;
            try { make(l, 1); } catch (const std::exception& e) { threw = std::string(e.what()).find("commands.") != std::string::npos; }
            EXPECT(threw, "a native rules command without its module must fail to load");
        }
    }
    int compared = 0;
    for (const Project& p : projects())
        for (uint64_t seed = 1; seed <= 3; ++seed) {
            const std::string name = p.name;
            std::string line;
            try { line = run(root, p, seed); }
            catch (const std::exception& e) { EXPECT(false, e.what()); continue; }
            std::printf("%s\n", line.c_str());
            if (expected.empty()) continue;
            const std::string key = line.substr(0, line.find(" tick="));
            auto it = expected.find(key);
            if (it == expected.end()) { EXPECT(false, "no baseline line"); continue; }
            ++compared;
            if (it->second != line) {
                size_t at = 0;
                while (at < line.size() && at < it->second.size() && line[at] == it->second[at]) ++at;
                std::printf("  baseline: %s\n  first difference at byte %zu (lengths %zu / %zu)\n", it->second.c_str(), at,
                            it->second.size(), line.size());
                EXPECT(false, "outcome differs from the Lua baseline");
            }
        }
    if (failures) { std::printf("FAILED: %d check(s)\n", failures); return 1; }
    std::printf("PASS lua_port_parity: %d outcome(s) compared with the Lua baseline\n", compared);
    return 0;
}
