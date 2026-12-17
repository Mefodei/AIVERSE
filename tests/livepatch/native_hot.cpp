// LivePatch Stage 35: desktop hot reload of a project native module through a shared library. The host links the
// generated module statically (tests/livepatch/generated/PulseModule.cpp, "static"); the library is a second
// generated version (generated/v2: the tick adds twice the amount) built with the C ABI export. Covers: ABI and id
// checks, offerCode, the code:<id> live data target (refusal of unknown versions, swap at the boundary with NativeState
// kept, checksum), loadState rollback to the static code, replay and save-state load with and without the version
// loaded (refusal counted / load refused).
#include "engine/game/GameCore.h"
#include "engine/game/NativeHotReload.h"
#include "engine/data/JsonCompose.h"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>

std::unique_ptr<aiverse::game::NativeModule> createPulseModule();

using namespace aiverse;

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    if (!ok) { std::cerr << "FAIL: " << what << '\n'; ++failures; }
}
int64_t pulse(Simulation& sim) { return sim.world().resource<game::NativeStore>()->modules.at(0).values.at("pulse"); }
game::GameCore& core(Simulation& sim) { return sim.module().as<game::GameCore>(); }
}

int main() {
    if (!game::nativeHotReloadAvailable()) { std::cout << "livepatch_hot: not a desktop platform, skipped\n"; return 0; }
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
    modules.push(Json::parse(R"({"id":"pulse","config":{"period":10,"amount":2}})"));
    rules.set("nativeModules", std::move(modules));
    const std::vector<game::NativeDefinition> defs{{"pulse", 1, &createPulseModule}};
    std::string why;
    const char* oldLibraries[] = {AIVERSE_OLD_ABI_1, AIVERSE_OLD_ABI_2};
    for (unsigned abi = 1; abi <= 2; ++abi) {
        why.clear();
        check(!game::loadNativeCode(oldLibraries[abi - 1], "pulse", &why), "old ABI rejected before factory");
        check(why.find("ABI " + std::to_string(abi)) != std::string::npos &&
              why.find("rebuild") != std::string::npos && why.find("ABI 3") != std::string::npos,
              "old ABI reports its version and how to rebuild");
    }
    check(!game::loadNativeCode(AIVERSE_PULSE_V2_LIB, "other", &why) && !why.empty(), "module id checked");
    auto v2 = game::loadNativeCode(AIVERSE_PULSE_V2_LIB, "pulse", &why);
    check(v2.has_value(), "v2 library loads with a matching ABI");
    if (!v2) { std::cerr << "  " << why << '\n'; return 1; }
    auto make = [&](bool offer) {
        auto sim = std::make_unique<Simulation>(SimConfig{5, 20, 0, true}, std::make_unique<game::GameCore>(defs));
        sim->setup(rules, map);
        if (offer) check(core(*sim).native().offerCode("pulse", v2->sha256, v2->instance), "offer v2");
        return sim;
    };
    auto a = make(true);
    auto b = make(true);
    auto nolib = make(false);
    check(!core(*a).native().offerCode("pulse", v2->sha256, v2->instance), "same version offered once");
    check(!core(*a).native().offerCode("pulse", "xyz", v2->instance), "hash form checked");
    check(a->liveDataOwner("code:pulse") && core(*a).native().activeCode("pulse") == "static", "code target");
    for (int i = 0; i < 15; ++i) { a->step(); b->step(); nolib->step(); }
    const int64_t two = q16(Real::fromInt(2));
    check(pulse(*a) == 2 * two, "static code: ticks 0 and 10");
    const uint64_t h0 = a->checksum();
    check(a->applyLiveData("code:pulse", R"({"code":")" + std::string(64, 'a') + R"("})") == LiveEditResult::Refused &&
          a->checksum() == h0, "unknown version refused");
    SimSnapshot snap;
    a->saveState(snap);
    const std::string swap = R"({"code":")" + v2->sha256 + R"("})";
    check(a->applyLiveData("code:pulse", swap, &why) == LiveEditResult::Ok, "swap at the boundary");
    check(core(*a).native().activeCode("pulse") == v2->sha256 && pulse(*a) == 2 * two, "new code, state kept");
    check(a->checksum() != h0, "swap is part of the checksum");
    a->loadState(snap);
    check(core(*a).native().activeCode("pulse") == "static" && a->checksum() == h0, "loadState restores the static code");
    check(a->applyLiveData("code:pulse", swap) == LiveEditResult::Ok, "swap again");
    for (int i = 0; i < 10; ++i) a->step();   // tick 20: v2 adds 2 * amount
    check(pulse(*a) == 4 * two, "v2 logic runs after the swap");
    for (const auto& cmd : a->executedCommands()) if (cmd.type == kLiveEditCommand) { b->inject(cmd); nolib->inject(cmd); }
    for (int i = 0; i < 10; ++i) { b->step(); nolib->step(); }
    check(b->checksum() == a->checksum() && b->liveDataReplayRefusals() == 0, "replay with the version loaded matches");
    check(nolib->liveDataReplayRefusals() == 1 && nolib->checksum() != a->checksum(),
          "replay without the version counts the refusal");
    const std::string saved = a->serialize();
    auto c = make(true);
    std::string err;
    check(c->deserialize(saved, &err) && c->checksum() == a->checksum() &&
          core(*c).native().activeCode("pulse") == v2->sha256, "save state loads with the version loaded");
    auto d = make(false);
    check(!d->deserialize(saved, &err), "save state refuses without the version");
    check(a->applyLiveData("code:pulse", R"({"code":"static"})") == LiveEditResult::Ok &&
          core(*a).native().activeCode("pulse") == "static", "swap back to the static code");
    // livepatch-web-code: bytes that arrive from the Agent Bridge by hash are staged into the module folder and then
    // go through the same folder offer and ABI checks (web: <id>.<sha16>.wasm in the in-memory file system).
    {
        namespace fs = std::filesystem;
        std::ifstream in(AIVERSE_PULSE_V2_LIB, std::ios::binary);
        const std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        std::error_code ec;
        const fs::path dir = fs::temp_directory_path(ec) / ("aiverse-stage-test-" + v2->sha256.substr(0, 8));
        fs::remove_all(dir, ec);
        check(!game::stageNativeCode(dir.string(), "pulse", std::string(64, 'a'), bytes, &why) &&
              why.find("hash") != std::string::npos, "staging refuses bytes of another hash");
        check(!game::stageNativeCode(dir.string(), "Pulse/..", v2->sha256, bytes, &why), "staging refuses a bad id");
        check(!game::stageNativeCode(dir.string(), "pulse", v2->sha256, "", &why), "staging refuses empty bytes");
        check(game::stageNativeCode(dir.string(), "pulse", v2->sha256, bytes, &why), "staging writes the module");
        auto e = make(false);
        const auto offered = game::offerNativeCodeFolder(core(*e).native(), dir.string(), "pulse", &why);
        check(offered.size() == 1 && offered[0] == v2->sha256, "staged module offered from the folder by its hash");
        check(e->applyLiveData("code:pulse", swap, &why) == LiveEditResult::Ok &&
              core(*e).native().activeCode("pulse") == v2->sha256, "staged module swaps in");
        check(!game::nativeCodeFolder().empty(), "module folder");
        fs::remove_all(dir, ec);
    }
    if (failures) { std::cerr << failures << " hot reload check(s) failed\n"; return 1; }
    std::cout << "livepatch_hot: ok\n";
    return 0;
}
