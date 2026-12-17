// E5.3: scripted map waves retain their identities, route and progress across restores.
#include "engine/game/GameCore.h"
#include "engine/game/MapZone.h"
#include "tests/AlwaysCheck.h"
#include <cstdio>

using namespace aiverse;
using namespace aiverse::game;

namespace {
std::unique_ptr<Simulation> waveMatch(bool waves, bool cow, bool zones = false) {
    auto rules = Json::parse(R"({
        "victory":{"mode":"survive","seconds":120},
        "types":{"hall":{"structure":{"footprint":[2,2]}},"runner":{"move":{"speed":2}}}
    })");
    std::string land;
    for (int i = 0; i < 8; ++i) land += std::string(i ? "," : "") + "\"........................\"";
    auto map = Json::parse(R"({"size":[24,8],"players":[{"name":"A","team":1},{"name":"B","team":2,"waves":true}],
        "entities":[{"type":"hall","owner":1,"pos":[3,3]},{"type":"hall","owner":2,"pos":[21,3]}],
        "terrain":{"rows":[)" + land + "]}}");
    if (zones) {
        map.set("areas", Json::parse(R"({"Gate":[10,2,4,2]})"));
        map.set("regions", Json::parse(R"({"rows":["AAAAAAAAAAAABBBBBBBBBBBB"]})"));
    }
    if (waves) {
        auto list = Json::parse(R"([
            {"time":0,"every":1,"repeats":2,"player":2,"at":[16,4],"spread":0,
             "spawn":[{"type":"runner","count":1}],"route":[[12,3],[6,3]]},
            {"time":3,"player":2,"at":[18,6],"spread":0,"spawn":[{"type":"runner","count":1}]}
        ])");
        if (zones) list.at(0).set("route", Json::parse(R"(["Gate",[6,3]])"));
        map.set("waves", list);
    }
    auto sim = std::make_unique<Simulation>(SimConfig{}, std::make_unique<GameCore>());
    sim->setup(rules, map);
    sim->world().enableCowSnapshots(cow);
    sim->setAccessAudit(true);
    return sim;
}

const GameState& waveState(Simulation& s) { return *s.world().resourceConst<GameState>(); }

void checkWave(Simulation& s, int first, int second) {
    const auto& w = s.world();
    const auto& gs = waveState(s);
    AIVERSE_TEST_CHECK(gs.waves.size() == 2 && w.countExisting<MapWave>() == 2);
    AIVERSE_TEST_CHECK(gs.wavePlayers == std::vector<uint8_t>{2});
    for (Entity e : gs.waves) {
        AIVERSE_TEST_CHECK(w.alive(e) && !w.has<Unit>(e) && !w.has<PlayerInfo>(e));
        AIVERSE_TEST_CHECK(!w.has<MapRegion>(e) && !w.has<MapZone>(e));
    }
    const auto& wd = mapWave(w, gs, 0);
    AIVERSE_TEST_CHECK(wd.player == 2 && wd.done == first && wd.repeats == 2 && wd.every == s.tickRate());
    AIVERSE_TEST_CHECK(wd.route.size() == 2 && wd.route.front().x == Real::fromInt(12));
    AIVERSE_TEST_CHECK(wd.route.front().z == Real::fromInt(3));
    AIVERSE_TEST_CHECK(mapWave(w, gs, 1).done == second);
    for (const auto& v : s.accessViolations()) std::fprintf(stderr, "%s %s\n", v.system.c_str(), v.typeName().c_str());
    AIVERSE_TEST_CHECK(s.accessViolations().empty());
}

void exerciseWaves(bool cow, bool zones) {
    auto live = waveMatch(true, cow, zones);
    auto disk = waveMatch(true, !cow, zones);
    const auto ids = waveState(*live).waves;
    checkWave(*live, 0, 0);
    SimSnapshot snap;
    live->saveState(snap);
    live->step();
    checkWave(*live, 1, 0);
    AIVERSE_TEST_CHECK(live->world().countExisting<Unit>() == 3);
    const auto bytes = live->serialize();
    AIVERSE_TEST_CHECK(bytes.size() > 8 && uint8_t(bytes[4]) == 21);
    const auto checksum = live->checksum();
    live->loadState(snap);
    checkWave(*live, 0, 0);
    live->step();
    AIVERSE_TEST_CHECK(live->checksum() == checksum);
    std::string error;
    if (!disk->deserialize(bytes, &error)) throw std::runtime_error(error);
    checkWave(*disk, 1, 0);
    AIVERSE_TEST_CHECK(waveState(*disk).waves == ids && disk->checksum() == checksum);
    auto corrupt = bytes;
    corrupt.back() ^= 1;
    AIVERSE_TEST_CHECK(!disk->deserialize(corrupt) && disk->serialize() == bytes);
    for (uint32_t t = 1; t <= 4 * live->tickRate(); ++t) {
        live->step();
        disk->step();
        AIVERSE_TEST_CHECK(live->checksum() == disk->checksum());
    }
    checkWave(*live, 3, 1);
    checkWave(*disk, 3, 1);
    AIVERSE_TEST_CHECK(live->world().countExisting<Unit>() == 6);
    auto& w = live->world();
    const auto finished = live->checksum();
    w.get<MapWave>(ids[0]).definition.done = 2;
    AIVERSE_TEST_CHECK(live->checksum() != finished);
    w.get<MapWave>(ids[0]).definition.done = 4;
    AIVERSE_TEST_CHECK(live->serialize().empty());
    w.get<MapWave>(ids[0]).definition.done = 3;
    w.get<MapWave>(ids[1]).slot = 0;
    AIVERSE_TEST_CHECK(live->serialize().empty());
}

// Legacy lists sat directly after wavePlayers. This fixture uses the old allocator
// and checksum, neither of which included the scripted wave definitions.
void migrateWaves() {
    auto old = waveMatch(false, false);
    auto current = waveMatch(true, true);
    auto& oldState = *old->world().resource<GameState>();
    const Entity occupied = old->world().create();
    AIVERSE_TEST_CHECK(occupied == waveState(*current).waves.front());
    std::vector<uint8_t> marker{2, 91, 83, 72, 65, 77, 88, 85};
    oldState.wavePlayers = marker;
    std::string bytes = old->serialize();
    AIVERSE_TEST_CHECK(bytes.size() > 8 && uint8_t(bytes[4]) < 19);
    std::string needle;
    Archive find(&needle);
    uint32_t zero = 0;
    find(marker, zero);
    const auto pos = bytes.find(needle);
    AIVERSE_TEST_CHECK(pos != std::string::npos && bytes.find(needle, pos + 1) == std::string::npos);
    std::string list;
    Archive write(&list);
    std::vector<uint8_t> players{2};
    uint32_t count = 2;
    write(players, count);
    for (size_t i = 0; i < count; ++i) {
        auto wd = mapWave(current->world(), waveState(*current), i);
        wd.done = i == 0 ? 1 : 0;
        write(wd.tick, wd.player, wd.spawn, wd.at, wd.spread, wd.every, wd.growth, wd.repeats, wd.done, wd.route);
    }
    bytes.replace(pos, needle.size(), list);
    std::string error;
    if (!current->deserialize(bytes, &error)) throw std::runtime_error(error);
    checkWave(*current, 1, 0);
    AIVERSE_TEST_CHECK(current->world().alive(occupied) && !current->world().has<MapWave>(occupied));
    auto upgraded = current->serialize();
    AIVERSE_TEST_CHECK(upgraded.size() > 8 && uint8_t(upgraded[4]) == 21);
    auto fresh = waveMatch(true, false);
    AIVERSE_TEST_CHECK(fresh->deserialize(upgraded) && waveState(*fresh).waves == waveState(*current).waves);
    bytes[pos + 5] ^= 1;
    AIVERSE_TEST_CHECK(!current->deserialize(bytes) && current->serialize() == upgraded);
}
} // namespace

int main() {
    for (bool cow : {false, true}) for (bool zones : {false, true}) exerciseWaves(cow, zones);
    migrateWaves();
    std::puts("map_waves: repeated and one-shot spawns, route, COW, deep, legacy and fresh restore, audit OK");
    return 0;
}
