// Player mods: a mod's logic/<module>.twin.lua reaches the simulation through the content overlay (ModSet::read adds
// "modTwin" to nativeModules) and NativeModules::load runs it instead of the module's C++ hooks (docs/mods.md).
// The pulse_v2 twin must play exactly like the rebuilt C++ v2 module; a twin that does not compile leaves C++ running.
#include "engine/data/JsonCompose.h"
#include "engine/game/GameCore.h"
#include "engine/game/Native.h"
#include "engine/mods/Mods.h"
#include "engine/pack/Sha256.h"
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <sstream>

std::unique_ptr<aiverse::game::NativeModule> createPulseModule();
std::unique_ptr<aiverse::game::NativeModule> createPulseModuleV2();

using namespace aiverse;
namespace fs = std::filesystem;

namespace {
int failures = 0;
void check(bool ok, const std::string& what) {
    if (!ok) { std::cerr << "FAIL: " << what << '\n'; ++failures; }
}
std::string readFile(const fs::path& path) {
    std::ifstream f(path, std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}
std::string sha(const std::string& s) { auto d = pack::sha256(s.data(), s.size()); return pack::toHex(d.data(), d.size()); }
void writeLogicMod(const fs::path& dir, const std::string& id, const std::string& twin) {
    fs::create_directories(dir / "logic");
    std::ofstream(dir / "logic/pulse.twin.lua", std::ios::binary) << twin;
    std::ofstream(dir / "mod.json", std::ios::binary)
        << "{\"abi\":\"aiverse-game-mod-1\",\"id\":\"" << id << "\",\"version\":\"1.0.0\",\"game\":\"demo\","
        << "\"permissions\":[\"logic\"],\"files\":{\"logic/pulse.twin.lua\":\"" << sha(twin) << "\"}}";
}
const game::NativeModules& native(Simulation& sim) { return sim.module().as<game::GameCore>().native(); }
}

int main() {
    const std::string base = std::string(AIVERSE_TEMPLATES_DIR) + "/mushrooms/";
    Json rules, map;
    try {
        rules = readComposedJson(base + "rules.json", fileReader());
        map = Json::parseFile(base + "maps/duel.json");
    } catch (const std::exception& ex) {
        std::cerr << "FAIL: template game not available: " << ex.what() << '\n';
        return 1;
    }
    Json modules = Json::array();
    modules.push(Json::parse(R"({"id":"pulse","config":{"period":7,"amount":1.5,"unit":"mushroom"}})"));
    rules.set("nativeModules", std::move(modules));
    const std::string rulesText = rules.dump(-1);
    const std::string twinV2 = readFile(fs::path(AIVERSE_LUA_TWIN_DIR) / "pulse_v2.twin.lua");
    check(!twinV2.empty(), "pulse_v2 twin readable");

    const fs::path root = fs::temp_directory_path() / ("aiverse_mods_logic_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    writeLogicMod(root / "mods/pulse-boost", "pulse-boost", twinV2);
    writeLogicMod(root / "broken/pulse-broken", "pulse-broken", "function tick(s) this is not lua end");
    mods::Policy policy = mods::policyFromGame(Json::parse(R"({"id":"demo","version":"1.0.0","mods":{"enabled":true,"sandbox":["logic"]}})"), "");
    mods::FileReader game = [&](const std::string& rel, std::string& out) { if (rel != "rules.json") return false; out = rulesText; return true; };

    auto modded = [&](const fs::path& folder) {
        const mods::ModSet set = mods::resolve(policy, {folder.string()}, {});
        check(set.activeCount() == 1, "logic mod active in " + folder.filename().string());
        std::string text;
        check(set.read("rules.json", game, text), "overlay provides rules.json");
        return Json::parse(text);
    };
    auto make = [&](const Json& r, std::unique_ptr<game::NativeModule> (*create)()) {
        auto sim = std::make_unique<Simulation>(SimConfig{5, 20, 0, true}, std::make_unique<game::GameCore>(std::vector<game::NativeDefinition>{{"pulse", 1, create}}));
        sim->setup(r, map);
        return sim;
    };

    // 1. The mod's twin (pulse_v2) against the rebuilt C++ v2 module: same state on every tick.
    const Json withMod = modded(root / "mods");
    check(withMod["nativeModules"][size_t(0)].getStr("modTwin") == twinV2, "modTwin injected into nativeModules");
    auto mod = make(withMod, &createPulseModule);
    auto v2 = make(rules, &createPulseModuleV2);
    auto v1 = make(rules, &createPulseModule);
    check(native(*mod).luaTwinActive("pulse"), "the mod's logic runs instead of the C++ hooks");
    int divergence = -1;
    for (int t = 0; t < 300; ++t) {
        mod->step(); v2->step(); v1->step();
        if (divergence < 0 && mod->stateChecksum() != v2->stateChecksum()) divergence = t;
    }
    check(divergence < 0, "mod twin and C++ v2 in state parity for 300 ticks (first divergence " + std::to_string(divergence) + ")");
    check(mod->stateChecksum() != v1->stateChecksum(), "the mod changed the game's logic");

    // 2. A twin that does not compile: skipped, the C++ hooks run (same as the unmodded game).
    auto broken = make(modded(root / "broken"), &createPulseModule);
    auto plain = make(rules, &createPulseModule);
    check(!native(*broken).luaTwinActive("pulse"), "broken mod logic skipped");
    for (int t = 0; t < 100; ++t) { broken->step(); plain->step(); }
    check(broken->stateChecksum() == plain->stateChecksum(), "broken mod logic leaves the C++ module running");

    fs::remove_all(root);
    if (failures) { std::cerr << failures << " failure(s)\n"; return 1; }
    std::cout << "mods_logic: ok\n";
    return 0;
}
