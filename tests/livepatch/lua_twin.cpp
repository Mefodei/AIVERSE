// LivePatch Stage 39: Lua twin of a native module (engine/game/NativeLua.h, live data target lua:<id>).
// - The twin of the generated pulse module (tests/livepatch/twins/pulse.twin.lua) keeps Simulation::stateChecksum()
//   equal to the C++ module on every tick (the parity a project's CI checks for each module).
// - The edited twin (pulse_v2.twin.lua, the mobile preview form of an edit) equals the rebuilt C++ v2 module.
// - Session semantics: refusals change nothing, loadState rolls back to C++, replay and save state carry the source,
//   "static" returns to C++, runtime errors are counted and deterministic, globals are frozen.
#include "engine/game/GameCore.h"
#include "engine/game/Native.h"
#include "engine/data/JsonCompose.h"
#include "engine/livepatch/LuaTwinParity.h"
#include <filesystem>
#include <fstream>
#include <chrono>
#include <iostream>
#include <memory>
#include <sstream>
#include <string>

std::unique_ptr<aiverse::game::NativeModule> createPulseModule();
std::unique_ptr<aiverse::game::NativeModule> createPulseModuleV2();

using namespace aiverse;

namespace {
int failures = 0;
void check(bool ok, const std::string& what) {
    if (!ok) { std::cerr << "FAIL: " << what << '\n'; ++failures; }
}
std::string readFile(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}
int64_t pulse(Simulation& sim) { return sim.world().resource<game::NativeStore>()->modules.at(0).values.at("pulse"); }
const game::NativeModules& native(Simulation& sim) { return sim.module().as<game::GameCore>().native(); }
}

int main() {
    const std::string base = std::string(AIVERSE_TEMPLATES_DIR) + "/mushrooms/";
    const std::string twins = std::string(AIVERSE_LUA_TWIN_DIR) + "/";
    Json rules, map;
    try {
        rules = readComposedJson(base + "rules.json", fileReader());
        map = Json::parseFile(base + "maps/duel.json");
    } catch (const std::exception& ex) {
        std::cerr << "FAIL: template game not available: " << ex.what() << '\n';
        return 1;
    }
    const std::string twin = readFile(twins + "pulse.twin.lua"), twinV2 = readFile(twins + "pulse_v2.twin.lua");
    check(!twin.empty() && !twinV2.empty(), "twin files readable");
    Json modules = Json::array();
    modules.push(Json::parse(R"({"id":"pulse","config":{"period":7,"amount":1.5,"unit":"mushroom"}})"));
    rules.set("nativeModules", std::move(modules));
    const std::vector<game::NativeDefinition> v1{{"pulse", 1, &createPulseModule}};
    const std::vector<game::NativeDefinition> v2{{"pulse", 1, &createPulseModuleV2}};
    auto make = [&](const std::vector<game::NativeDefinition>& defs) {
        auto sim = std::make_unique<Simulation>(SimConfig{5, 20, 0, true}, std::make_unique<game::GameCore>(defs));
        sim->setup(rules, map);
        return sim;
    };

    // 1. Parity: C++ against its twin, from the first tick.
    auto cpp = make(v1);
    auto lua = make(v1);
    check(lua->liveDataOwner("lua:pulse") != nullptr, "module registers lua:pulse");
    std::string why;
    check(lua->applyLiveData("lua:pulse", twin, &why) == LiveEditResult::Ok, "twin applies: " + why);
    check(native(*lua).luaTwinActive("pulse") && !native(*cpp).luaTwinActive("pulse"), "twin active only where applied");
    check(lua->stateChecksum() == cpp->stateChecksum(), "twin applied: same state hash");
    check(lua->checksum() != cpp->checksum(), "the reload marks the full checksum");
    int firstDivergence = -1;
    for (int t = 0; t < 300; ++t) {
        cpp->step();
        lua->step();
        if (firstDivergence < 0 && lua->stateChecksum() != cpp->stateChecksum()) firstDivergence = t;
    }
    check(firstDivergence < 0, "twin and C++ in state parity for 300 ticks (first divergence " +
                                   std::to_string(firstDivergence) + ")");
    check(pulse(*lua) == pulse(*cpp) && pulse(*cpp) > 0, "pulse counted by both");
    check(native(*lua).luaTwinErrors("pulse") == 0, "no twin runtime errors");

    // 1b. The shared parity runner (aiverse_headless --lua-twin-parity) on the same module, and its divergence report.
    {
        const auto make1 = [&] { return make(v1); };
        const auto r = livepatch::runLuaTwinParity(make1, {{"pulse", twin}}, 300);
        check(r.ok() && r.ticks == 300 && r.twinned == std::vector<std::string>{"pulse"} && r.missing.empty(),
              "runner: twin in parity for 300 ticks " + r.toJson().dump(-1));
        const auto none = livepatch::runLuaTwinParity(make1, {}, 10);
        check(none.ok() && none.missing == std::vector<std::string>{"pulse"}, "runner: module without a twin is listed");
        const auto bad = livepatch::runLuaTwinParity(make1, {{"pulse", twinV2}}, 300);
        check(!bad.ok() && bad.firstDivergence == 1 && !bad.differences.empty() && bad.differences[0].key == "pulse",
              "runner: a twin that differs from C++ reports the first divergence and the key " + bad.toJson().dump(-1));
        const auto refusedRun = livepatch::runLuaTwinParity(make1, {{"pulse", "function tick(s) x = 1.5 end"}}, 10);
        check(!refusedRun.ok() && refusedRun.refused.size() == 1, "runner: refused twin reported");
        const auto erroring = livepatch::runLuaTwinParity(make1, {{"pulse", "function tick(s) error('x') end"}}, 10);
        check(!erroring.ok() && erroring.errors.count("pulse"), "runner: twin runtime errors fail the parity");
        const auto dir = std::filesystem::temp_directory_path() / ("aiverse_lua_twin_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        std::filesystem::create_directories(dir / "native" / "pulse");
        std::ofstream(dir / "native" / "pulse" / "pulse.twin.lua", std::ios::binary) << twin;
        std::ofstream(dir / "native" / "pulse" / "notes.lua") << "-- not a twin";
        const auto found = livepatch::findLuaTwins(dir.string(), {"pulse", "other"});
        std::filesystem::remove_all(dir);
        check(found.size() == 1 && found.count("pulse") && found.at("pulse") == twin, "findLuaTwins: native/**/<id>.twin.lua");
    }

    // 2. The edited twin equals the rebuilt C++ (v2: twice the amount) from the same tick.
    auto rebuilt = make(v2);
    auto preview = make(v1);
    for (int t = 0; t < 40; ++t) { rebuilt->step(); preview->step(); }
    check(preview->applyLiveData("lua:pulse", twinV2, &why) == LiveEditResult::Ok, "edited twin applies: " + why);
    for (int t = 0; t < 200; ++t) { rebuilt->step(); preview->step(); }
    // v2 doubled the pulses since tick 0, the preview only since tick 40: compare the increments instead.
    {
        auto plain = make(v1);
        for (int t = 0; t < 240; ++t) plain->step();
        auto v2run = make(v2);
        auto v1to40 = make(v1);
        for (int t = 0; t < 40; ++t) v1to40->step();
        const int64_t base40 = pulse(*v1to40);
        for (int t = 0; t < 40; ++t) v2run->step();
        const int64_t v2base40 = pulse(*v2run);
        for (int t = 0; t < 200; ++t) v2run->step();
        check(pulse(*preview) - base40 == pulse(*v2run) - v2base40,
              "edited twin adds exactly what the rebuilt C++ adds over the same ticks");
        check(pulse(*preview) != pulse(*plain), "the edit changes behaviour");
    }

    // 3. Refusals leave the state unchanged.
    auto a = make(v1);
    for (int t = 0; t < 20; ++t) a->step();
    const uint64_t h0 = a->checksum();
    const auto refused = [&](const std::string& source, const char* what) {
        std::string reason;
        const bool ok = a->applyLiveData("lua:pulse", source, &reason) == LiveEditResult::Refused && a->checksum() == h0 &&
                        !native(*a).luaTwinActive("pulse");
        check(ok, std::string("refused: ") + what + (reason.empty() ? "" : " (" + reason + ")"));
    };
    refused("function tick(s) s.v.pulse = s.v.pulse * 1.5 end", "float literal");
    refused("function tick(s) s.v.pulse = end", "syntax error");
    refused("function damage(s, t, src, dmg) return true, 0 end", "hook the C++ module does not declare");
    refused("tick = 5", "hook that is not a function");
    refused("local t = game.tick()", "world access at the top level");
    refused("error('boom')", "top-level error");

    // 4. Rollback, replay, save state, static.
    auto b = make(v1);
    for (int t = 0; t < 20; ++t) b->step();
    SimSnapshot snap;
    a->saveState(snap);
    check(a->applyLiveData("lua:pulse", twinV2) == LiveEditResult::Ok, "edited twin applies mid-match");
    for (int t = 0; t < 30; ++t) a->step();
    const int64_t edited = pulse(*a);
    a->loadState(snap);
    check(a->checksum() == h0 && !native(*a).luaTwinActive("pulse"), "loadState returns to the C++ hooks exactly");
    check(a->applyLiveData("lua:pulse", twinV2) == LiveEditResult::Ok, "apply again");
    for (int t = 0; t < 30; ++t) a->step();
    check(pulse(*a) == edited, "same result after rollback and re-apply");
    for (const auto& cmd : a->executedCommands()) if (cmd.type == kLiveEditCommand) b->inject(cmd);
    for (int t = 0; t < 30; ++t) b->step();
    check(b->checksum() == a->checksum() && native(*b).luaTwinActive("pulse"), "replay carries the twin source");
    const std::string saved = a->serialize();
    auto c = make(v1);
    std::string err;
    check(!saved.empty() && c->deserialize(saved, &err) && c->checksum() == a->checksum() &&
              native(*c).luaTwinActive("pulse"),
          "save state with an active twin loads: " + err);
    for (int t = 0; t < 15; ++t) { a->step(); c->step(); }
    check(a->checksum() == c->checksum(), "loaded game continues identically");
    check(a->applyLiveData("lua:pulse", "static") == LiveEditResult::Ok && !native(*a).luaTwinActive("pulse"),
          "static returns to the C++ hooks");

    // 5. Runtime errors: counted, deterministic, the hook does nothing; globals are frozen.
    auto d = make(v1);
    auto e = make(v1);
    const std::string broken = "function tick(s) if game.tick() % 5 == 0 then counter = 1 end s.v.pulse = s.v.pulse + 1 end";
    check(d->applyLiveData("lua:pulse", broken) == LiveEditResult::Ok &&
              e->applyLiveData("lua:pulse", broken) == LiveEditResult::Ok, "twin with a runtime error applies");
    for (int t = 0; t < 20; ++t) { d->step(); e->step(); }
    std::string last;
    const uint64_t errors = native(*d).luaTwinErrors("pulse", &last);
    check(errors == 4 && last.find("keeps no state") != std::string::npos, "frozen global write is a counted error: " + last);
    check(d->checksum() == e->checksum() && pulse(*d) == 16, "errors are deterministic, failing calls change nothing");
    const std::string readOnly = "function tick(s) s.v.pulse = 1.0 end";
    check(d->applyLiveData("lua:pulse", readOnly) == LiveEditResult::Refused, "float literal refused at reload");

    if (failures) { std::cerr << failures << " lua twin check(s) failed\n"; return 1; }
    std::cout << "livepatch_lua_twin: ok\n";
    return 0;
}
