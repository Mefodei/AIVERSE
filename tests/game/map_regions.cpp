// E5.1: the only mutable owner is the MapRegion component.
#include "engine/game/GameCore.h"
#include "engine/game/MapZone.h"
#include "engine/core/Archive.h"
#include "tests/AlwaysCheck.h"
#include <cstdio>

using namespace aiverse;
using namespace aiverse::game;

namespace {
std::unique_ptr<Simulation> match(bool painted, bool cow, bool trigger = false, bool area = false) {
    auto rules = Json::parse(R"({
        "resources":{"food":{"start":300}},
        "regions":{"claimCost":{"food":100},"claimCostGrowth":1,"productionPerRegion":0.1},
        "types":{"hall":{"structure":{"footprint":[2,2]}}}
    })");
    std::string land, paint;
    for (int i = 0; i < 8; ++i) {
        land += std::string(i ? "," : "") + "\"........................\"";
        paint += std::string(i ? "," : "") + "\"AAAAAAAABBBBBBBBCCCCCCCC\"";
    }
    auto map = Json::parse(R"({"size":[24,8],"players":[{"name":"A","team":1},{"name":"B","team":2}],
        "entities":[{"type":"hall","owner":1,"pos":[3,3]},{"type":"hall","owner":2,"pos":[21,3]}],
        "terrain":{"rows":[)" + land + "]}}");
    if (painted) map.set("regions", Json::parse(R"({"names":{"B":"Central pass"},"rows":[)" + paint + "]}"));
    if (area || trigger) map.set("areas", Json::parse(R"({"Start area":[1,1,6,6]})"));
    if (trigger) map.set("triggers", Json::parse(R"([{
        "id":"transfer","event":"start","conditions":[{"type":"regions","player":1,">=":1},
        {"type":"count","area":"Start area","player":1,">=":1},
        {"type":"count","area":[19,1,5,6],"player":2,">=":1}],
        "actions":[{"type":"setRegionOwner","name":"Central pass","player":2}]
    }])"));
    auto s = std::make_unique<Simulation>(SimConfig{}, std::make_unique<GameCore>());
    s->setup(rules, map);
    s->world().enableCowSnapshots(cow);
    s->setAccessAudit(true);
    return s;
}

const GameState& state(Simulation& s) { return *s.world().resourceConst<GameState>(); }

void checkRegions(Simulation& sim, uint8_t owner) {
    const auto& gs = state(sim);
    const auto& w = sim.world();
    AIVERSE_TEST_CHECK(gs.regions.size() == 3 && w.countExisting<MapRegion>() == 3);
    AIVERSE_TEST_CHECK(mapPlaced(w).size() == 2);
    for (size_t i = 0; i < gs.regions.size(); ++i) {
        Entity e = gs.regions[i];
        AIVERSE_TEST_CHECK(w.alive(e) && !w.has<Unit>(e) && !w.has<PlayerInfo>(e));
        AIVERSE_TEST_CHECK(mapRegion(w, gs, i).slot == i);
    }
    AIVERSE_TEST_CHECK(mapRegion(w, gs, 0).owner == 1 && mapRegion(w, gs, 2).owner == 2);
    const auto& center = mapRegion(w, gs, 1);
    AIVERSE_TEST_CHECK(center.name == "Central pass" && center.owner == owner);
    AIVERSE_TEST_CHECK(center.center.x == Real::fromInt(12) && center.center.z == Real::fromInt(4));
    AIVERSE_TEST_CHECK(center.adjacent == std::vector<uint16_t>({0, 2}));
    AIVERSE_TEST_CHECK(regionsOwned(w, 1) == 1 + (owner == 1));
    for (const auto& v : sim.accessViolations()) std::fprintf(stderr, "%s %s\n", v.system.c_str(), v.typeName().c_str());
    AIVERSE_TEST_CHECK(sim.accessViolations().empty());
}

// Build the old wire record independently of the reader. A pre-E5 allocator can
// already contain a live gameplay entity at the first new region's setup index.
void migrateLegacy() {
    auto old = match(false, false);
    auto current = match(true, true, false, true);
    auto& oldState = *old->world().resource<GameState>();
    oldState.grid.region = state(*current).grid.region;
    const Entity occupied = old->world().create();
    AIVERSE_TEST_CHECK(occupied == state(*current).regions.front());
    // Mark the end of the variable-length RLE block immediately before the five
    // old region fields. Restore its original shape before loading the fixture.
    const auto original = oldState.visionOcc;
    const int64_t marker = 0x1234abcd5678LL;
    oldState.visionOcc = {marker};
    std::string bytes = old->serialize();
    std::string needle;
    Archive find(&needle);
    uint32_t one = 1;
    auto tag = marker;
    find(one, one, tag);
    needle.append(20, '\0');
    const size_t start = bytes.find(needle);
    AIVERSE_TEST_CHECK(start != std::string::npos && bytes.find(needle, start + 1) == std::string::npos);
    std::string record;
    Archive write(&record);
    uint32_t n = uint32_t(original.size());
    write(n);
    for (auto v : original) write(one, v);
    int count = 3;
    std::vector<uint8_t> owners{1, 2, 2};
    std::vector<std::vector<uint16_t>> links{{1}, {0, 2}, {1}};
    std::vector<std::string> names{"A", "Central pass", "C"};
    std::vector<Vec3> centers;
    for (int x : {4, 12, 20}) centers.push_back({Real::fromInt(x), Real{}, Real::fromInt(4)});
    write(count, owners, links, names, centers);
    bytes.replace(start, needle.size(), record);

    // Pre-E5 header for this fixture (default controllers and no live patches).
    auto& w = current->world();
    w.get<MapRegion>(state(*current).regions[1]).owner = 2;
    Hasher h;
    h.u32(old->tick());
    h.u64(old->rng().state());
    for (const auto& seat : old->players()) { h.u32(seat.slot); h.u32(seat.team); h.u32(seat.alive ? 1 : 0); }
    current->module().hashArchivedState(*current, h, 0);
    current->persistentEcs().hash(w, h);
    uint64_t checksum = h.value();
    bytes.resize(bytes.size() - sizeof(checksum));
    Archive append(&bytes);
    append(checksum);

    auto loaded = match(true, true, false, true);
    std::string error;
    if (!loaded->deserialize(bytes, &error)) throw std::runtime_error(error);
    checkRegions(*loaded, 2);
    AIVERSE_TEST_CHECK(mapZone(loaded->world(), 0).name == "Start area");
    AIVERSE_TEST_CHECK(loaded->world().alive(occupied) && !loaded->world().has<MapRegion>(occupied));
    const auto upgraded = loaded->serialize();
    AIVERSE_TEST_CHECK(!upgraded.empty() && uint8_t(upgraded[4]) == 20);
    AIVERSE_TEST_CHECK(current->deserialize(upgraded, &error));
    checkRegions(*current, 2);
    AIVERSE_TEST_CHECK(state(*loaded).regions == state(*current).regions);
    auto malformed = bytes;
    malformed[malformed.find("Central pass")] = 'X';
    AIVERSE_TEST_CHECK(!loaded->deserialize(malformed) && loaded->serialize() == upgraded);
}

void exerciseZones() {
    auto a = match(true, true, true);
    auto& w = a->world();
    const auto ids = w.resourceConst<MapZoneIndex>()->bySlot;
    AIVERSE_TEST_CHECK(ids.size() == 2 && w.countExisting<MapZone>() == 2);
    AIVERSE_TEST_CHECK(mapZone(w, 0).name == "Start area" && mapZone(w, 1).name.empty());
    AIVERSE_TEST_CHECK(mapZone(w, 0).bounds.contains({Real::fromInt(1), Real{}, Real::fromInt(1)}));
    AIVERSE_TEST_CHECK(!mapZone(w, 0).bounds.contains({Real::fromInt(7), Real{}, Real::fromInt(1)}));
    for (Entity e : ids) AIVERSE_TEST_CHECK(w.alive(e) && !w.has<MapRegion>(e) && !w.has<Unit>(e));
    SimSnapshot snap;
    a->saveState(snap);
    const auto before = a->checksum();
    w.get<MapZone>(ids[1]).bounds.x = Real::fromInt(2);
    AIVERSE_TEST_CHECK(a->checksum() != before && a->serialize().empty());
    a->loadState(snap);
    AIVERSE_TEST_CHECK(a->checksum() == before);
    a->step();
    checkRegions(*a, 2); // both named and inline filters selected their respective halls
    auto bytes = a->serialize();
    auto b = match(true, false, true);
    std::string error;
    if (bytes.empty() || !b->deserialize(bytes, &error)) throw std::runtime_error(error);
    AIVERSE_TEST_CHECK(b->world().resourceConst<MapZoneIndex>()->bySlot == ids);
    const auto marker = bytes.find("Start area");
    AIVERSE_TEST_CHECK(marker != std::string::npos && marker > 8);
    for (auto offset : {marker - 8, marker, marker + 10}) {
        auto bad = bytes;
        bad[offset] ^= 1;
        AIVERSE_TEST_CHECK(!b->deserialize(bad) && b->serialize() == bytes);
    }
    a->step();
    b->step();
    AIVERSE_TEST_CHECK(a->checksum() == b->checksum());
    checkRegions(*b, 2);
    auto plain = match(false, true, false, true);
    bytes = plain->serialize();
    AIVERSE_TEST_CHECK(bytes.size() > 8 && uint8_t(bytes[4]) == 20 && plain->deserialize(bytes));
    AIVERSE_TEST_CHECK(plain->world().countExisting<MapZone>() == 1 && state(*plain).regions.empty());
}

void execute(Simulation& s, const Command& claim) {
    const auto due = s.submit(claim);
    while (s.tick() <= due) s.step();
}

void exercise(bool cow) {
    auto a = match(true, cow);
    auto plain = match(false, cow);
    checkRegions(*a, 0);
    AIVERSE_TEST_CHECK(mapPlaced(a->world()) == mapPlaced(plain->world()));
    auto old = plain->serialize();
    AIVERSE_TEST_CHECK(old.size() > 8 && uint8_t(old[4]) < 19 && plain->deserialize(old));
    AIVERSE_TEST_CHECK(!a->deserialize(old));
    checkRegions(*a, 0);

    SimSnapshot snap;
    a->saveState(snap);
    Command claim;
    claim.type = kCmdClaim;
    claim.player = 1;
    claim.point = {Real::fromInt(12), Real{}, Real::fromInt(4)};
    execute(*a, claim);
    checkRegions(*a, 1);
    const auto ids = state(*a).regions;
    const auto bytes = a->serialize();
    AIVERSE_TEST_CHECK(bytes.size() > 8 && uint8_t(bytes[4]) == 20);
    const auto after = a->checksum();
    a->loadState(snap);
    checkRegions(*a, 0);
    execute(*a, claim);
    AIVERSE_TEST_CHECK(a->checksum() == after);

    auto b = match(true, cow);
    std::string error;
    if (!b->deserialize(bytes, &error)) throw std::runtime_error(error);
    checkRegions(*b, 1);
    AIVERSE_TEST_CHECK(state(*b).regions == ids && b->checksum() == after);
    const size_t name = bytes.find("Central pass");
    AIVERSE_TEST_CHECK(name != std::string::npos && name > 7);
    for (size_t offset : {name, name - 7, name - 5, bytes.size() - 1}) {
        auto corrupt = bytes;
        corrupt[offset] ^= char(0x7f); // authored name, slot, owner, checksum
        AIVERSE_TEST_CHECK(!b->deserialize(corrupt, &error));
        AIVERSE_TEST_CHECK(b->checksum() == after && b->serialize() == bytes);
    }
    claim.player = 2;
    for (auto* s : {a.get(), b.get()}) {
        execute(*s, claim);
        checkRegions(*s, 1);
    }
    AIVERSE_TEST_CHECK(a->checksum() == b->checksum());
    b->world().remove<MapRegion>(ids[1]);
    AIVERSE_TEST_CHECK(b->serialize().empty());
}
} // namespace

int main() {
    exercise(false);
    exercise(true);
    migrateLegacy();
    exerciseZones();
    std::puts("map_regions: named and inline zones, claims, access, snapshots, disk resume, legacy migration, corruption rollback OK");
    return 0;
}
