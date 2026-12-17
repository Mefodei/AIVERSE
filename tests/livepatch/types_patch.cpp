// LivePatch Stage 46: new types on a paused match (target "types"). Payload parsing, appending to the rules,
// and the save-state reopen with appended types: same state hash, the new type spawns, old saves pad.
#include "engine/livepatch/TypesPatch.h"
#include "engine/data/JsonCompose.h"
#include "engine/game/GameCore.h"
#include "engine/sim/Simulation.h"
#include <iostream>
#include <string>

using namespace aiverse;
using namespace aiverse::livepatch;

static int failures = 0;
static void check(bool ok, const char* what) { if (!ok) { ++failures; std::cerr << "FAIL: " << what << '\n'; } }
static std::span<const uint8_t> bytes(const std::string& s) {
    return {reinterpret_cast<const uint8_t*>(s.data()), s.size()};
}

int main() {
    // Parsing.
    const std::string good = R"({"add":{"beacon":{"health":{"max":50},"view":{"shape":"tower","scale":1.5}}},
        "spawn":[{"type":"beacon","owner":1,"x":10,"z":12.5}]})";
    auto c = parseTypesCandidate(bytes(good));
    check(c && c->add.size() == 1 && c->add[0].first == "beacon" && c->spawn.size() == 1 &&
          c->spawn[0].owner == 1 && c->spawn[0].z == 12.5, "payload parsed");
    for (const char* bad : {R"({})", R"({"add":{}})", R"({"add":{"a b":{}}})", R"({"add":{"x":1}})",
                            R"({"add":{"x":{"id":"y"}}})", R"({"add":{"x":{}},"other":1})",
                            R"({"add":{"x":{}},"spawn":[{"type":"x","x":1}]})",
                            R"({"add":{"x":{}},"spawn":[{"type":"x","owner":300,"x":1,"z":1}]})", "not json"})
        check(!parseTypesCandidate(bytes(bad)), bad);
    check(!parseTypesCandidate(bytes(std::string(MaxTypesPayload + 1, ' '))), "size limit");

    // Appending: new ids only, after the existing ones; spawns name a type of the result.
    const Json rules = Json::parse(R"({"types":{"scout":{"health":{"max":10}},"tower":{"structure":true}}})");
    Json out;
    check(appendTypes(rules, *c, out) && out["types"].members().back().first == "beacon" &&
          out["types"].members().front().first == "scout" && rules["types"].size() == 2, "appended last");
    auto dup = *parseTypesCandidate(bytes(R"({"add":{"scout":{}}})"));
    std::string why;
    check(!appendTypes(rules, dup, out, &why) && why.find("already exists") != std::string::npos, "existing id refused");
    auto ghost = *parseTypesCandidate(bytes(R"({"add":{"x":{}},"spawn":[{"type":"nope","owner":0,"x":1,"z":1}]})"));
    check(!appendTypes(rules, ghost, out), "unknown spawn type refused");

    // Reopen with appended types on a real template game.
    const std::string base = std::string(AIVERSE_TEMPLATES_DIR) + "/mushrooms/";
    Json r0, map;
    try { r0 = readComposedJson(base + "rules.json", fileReader()); map = Json::parseFile(base + "maps/duel.json"); }
    catch (const std::exception& ex) { std::cerr << "FAIL: template game not available: " << ex.what() << '\n'; return 1; }
    auto make = [&](const Json& r) {
        auto sim = std::make_unique<Simulation>(SimConfig{91, 20, 0, true}, std::make_unique<game::GameCore>());
        sim->setup(r, map);
        return sim;
    };
    auto a = make(r0);
    for (int i = 0; i < 200; ++i) a->step();
    const auto saved = a->serialize();
    const auto first = r0["types"].members().front();
    Json copy = first.second;
    TypesCandidate add;
    add.add.emplace_back("newbie", copy);
    Json r1;
    check(appendTypes(r0, add, r1), "template append");
    auto b = make(r1);
    std::string err;
    check(b->deserialize(saved, &err), "save of the old rules loads with appended types");
    check(b->tick() == a->tick() && b->stateChecksum() == a->stateChecksum(), "same tick and state hash after reopen");
    auto& core = b->module().as<game::GameCore>();
    const int t = core.rules().findType("newbie");
    check(t == int(core.rules().types.size()) - 1, "new type is last");
    for (const auto& p : game::sideEconomies(b->world()))
        check(p.typeCount.empty() || p.typeCount.size() == core.rules().types.size(), "per-type arrays padded");
    // Spawn the new type as a recorded live edit and keep stepping.
    if (b->liveEditCanSpawn()) {
        LiveEdit e; e.op = LiveEditOp::Spawn; e.component = "newbie"; e.value = {1};
        e.point = Vec3{Real::fromInt(core.state(*b).grid.w / 2), Real{}, Real::fromInt(core.state(*b).grid.h / 2)};
        Entity made = kNullEntity;
        b->applyLiveEdit(e, &made);
        check(made != kNullEntity, "new type spawned");
        for (int i = 0; i < 300; ++i) b->step();
        check(made == kNullEntity || game::sideEconomy(b->world(), 1).typeCountAll.size() == core.rules().types.size(), "counts sized");
    } else check(false, "GameCore spawns live edits");
    // The old match keeps running unchanged next to the extended one (no shared state).
    for (int i = 0; i < 300; ++i) a->step();
    check(a->tick() == 500, "old match unaffected");
    std::cout << "LivePatch types: " << failures << " failure(s)\n";
    return failures ? 1 : 0;
}
