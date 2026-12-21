#include <aiverselib/mechanics/portals-rewind/Palimpsest.h>
#include "tests/AlwaysCheck.h"
#include <aiverselib/mechanics/PhysicalCommon.h>
#include <iostream>

using namespace aiverse;
using namespace aiverse::lib::mechanics;

namespace {
struct Claim { int64_t debris; bool collected; };

void preflight() {
    using R = PalimpsestRefusal;
    World world;
    const auto bridge = world.create();
    auto& state = world.add<StructureState>(bridge);
    StructurePiece pier, deck;
    pier.id = 1;
    pier.anchored = true;
    pier.box = {{}, {2_fx, 1_fx, 2_fx}};
    deck.id = 2;
    deck.box = {{{}, 1_fx, {}}, {4_fx, 2_fx, 2_fx}};
    AIVERSE_TEST_CHECK(addPiece(state, pier) && addPiece(state, deck));
    auto& history = world.add<PalimpsestHistory>(bridge, PalimpsestHistory{bridge, deck.id, 12});
    AIVERSE_TEST_CHECK(history.record(world, bridge, 0));
    world::SpatialWorld spatial;
    AIVERSE_TEST_CHECK(spatial.add({1, pier.box}));
    const WorldCollision collision(spatial);
    const auto authorize = [](const World& w, Entity entity, const DebrisBody& body) {
        const auto* record = w.tryGetConst<Claim>(entity);
        return record && record->debris == body.id && !record->collected;
    };
    auto check = [&](uint32_t tick = 0) {
        const auto oldHistory = save(history);
        const auto oldStructure = save(state);
        const auto version = spatial.mutationVersion();
        const auto result = checkPalimpsestRestore(world, bridge, tick, deck, {}, collision, authorize);
        AIVERSE_TEST_CHECK(oldHistory == save(history) && oldStructure == save(state));
        AIVERSE_TEST_CHECK(spatial.mutationVersion() == version);
        return result;
    };
    AIVERSE_TEST_CHECK(check().reason == R::AlreadyPresent);
    StructureDamage damage{1, {3_fx, Real::fromRatio(3, 2), 1_fx}, Real::fromRatio(1, 4), 200, {}};
    auto report = stepStructure({}, state, 1, Real::fromRatio(1, 60), std::span(&damage, 1));
    AIVERSE_TEST_CHECK(report && report->spawned.size() == 1 && history.record(world, bridge, 1));
    AIVERSE_TEST_CHECK(check(1).reason == R::MissingHistory);
    AIVERSE_TEST_CHECK(check().reason == R::OwnershipDenied);
    const auto id = report->spawned.front().id;
    auto& claim = world.add<Claim>(bridge, Claim{id, true});
    AIVERSE_TEST_CHECK(check().reason == R::OwnershipDenied);
    claim.collected = false;
    AIVERSE_TEST_CHECK(check().allowed() && check().debris == id);
    AIVERSE_TEST_CHECK(spatial.add({3, {{{}, 1_fx, {}}, {1_fx, 3_fx, 1_fx}}}));
    AIVERSE_TEST_CHECK(check().reason == R::Occupied);
    spatial.remove(3);
    state.pieces.erase(pier.id);
    AIVERSE_TEST_CHECK(check().reason == R::Unsupported);
    state.pieces.emplace(pier.id, pier);
    const auto collapsed = state;
    auto extra = state.debris.at(id);
    extra.id = state.nextDebris++;
    state.debris.emplace(extra.id, extra);
    AIVERSE_TEST_CHECK(check().reason == R::AmbiguousDebris);
    state.debris.clear();
    AIVERSE_TEST_CHECK(check().reason == R::MissingDebris);

    state = collapsed;
    const auto oldHistory = save(history);
    nav::NavLink route{23, {{}, 2_fx, 1_fx}, {4_fx, 2_fx, 1_fx}};
    route.enabled = false;
    PalimpsestRequest request{bridge, 0, deck.id, id, spatial.mutationVersion()};
    deck.health = 7; // template health must lose to the saved sample
    auto restore = [&](uint32_t collider = 2) {
        return confirmPalimpsestRestore<WorldCollision>(world, spatial, request, deck, {},
                                                       collider, route, authorize);
    };
    claim.collected = true;
    AIVERSE_TEST_CHECK(restore().reason == R::OwnershipDenied);
    claim.collected = false;
    state.pieces.erase(pier.id);
    AIVERSE_TEST_CHECK(restore().reason == R::Unsupported);
    state.pieces.emplace(pier.id, pier);
    ++request.debris;
    AIVERSE_TEST_CHECK(restore().reason == R::StaleRequest);
    request.debris = id;
    AIVERSE_TEST_CHECK(restore(1).reason == R::PublishFailed); // collider already reserved
    AIVERSE_TEST_CHECK(!route.enabled && save(state) == save(collapsed));
    AIVERSE_TEST_CHECK(request.spatialVersion == spatial.mutationVersion());
    AIVERSE_TEST_CHECK(spatial.add({3, deck.box}));
    AIVERSE_TEST_CHECK(restore().reason == R::StaleRequest);
    request.spatialVersion = spatial.mutationVersion();
    AIVERSE_TEST_CHECK(restore().reason == R::Occupied);
    spatial.remove(3);
    request.spatialVersion = spatial.mutationVersion();
    AIVERSE_TEST_CHECK(restore().allowed() && route.enabled);
    AIVERSE_TEST_CHECK(state.pieces.at(deck.id).health == 100 && !state.debris.contains(id));
    AIVERSE_TEST_CHECK(spatial.colliderGeneration(2) && !collision.overlapping(deck.box, {}).empty());
    const auto version = spatial.mutationVersion();
    AIVERSE_TEST_CHECK(!restore().allowed() && spatial.mutationVersion() == version);
    AIVERSE_TEST_CHECK(state.lastTick == collapsed.lastTick && save(history) == oldHistory);
    std::cout << "PALIMPSEST exclusive debris, structure, collider and link commit passed\n";
    std::cout << "PALIMPSEST real collapse, claim, occupancy, support and immutable preflight passed\n";
}
} // namespace

int main() {
    preflight();
    World world;
    const auto bridge = world.create(), neighbour = world.create();
    world.add<StructureState>(bridge);
    world.add<StructureState>(neighbour);
    auto& structure = world.get<StructureState>(bridge);
    auto& other = world.get<StructureState>(neighbour);
    auto& history = world.add<PalimpsestHistory>(bridge, PalimpsestHistory{bridge, 7, 4});
    AIVERSE_TEST_CHECK(!history.record(world, bridge, 0));
    StructurePiece deck;
    deck.id = 7;
    deck.box.max = {1_fx, 1_fx, 1_fx};
    deck.anchored = true;
    deck.armor = 2;
    AIVERSE_TEST_CHECK(addPiece(structure, deck) && addPiece(other, deck));
    const auto unchanged = save(other);
    AIVERSE_TEST_CHECK(!unchanged.empty());
    AIVERSE_TEST_CHECK(!history.record(world, neighbour, 8));
    AIVERSE_TEST_CHECK(history.record(world, bridge, 8));
    const auto before = save(history);
    AIVERSE_TEST_CHECK(!before.empty());
    structure.pieces.at(7).health = -1;
    AIVERSE_TEST_CHECK(!history.record(world, bridge, 9));
    structure.pieces.at(7).health = 15;
    AIVERSE_TEST_CHECK(!history.record(world, bridge, 8));
    AIVERSE_TEST_CHECK(!history.record(world, bridge, 7));
    AIVERSE_TEST_CHECK(save(history) == before);
    AIVERSE_TEST_CHECK(history.record(world, bridge, 10));
    structure.pieces.erase(7);
    structure.lastTick = 11;
    AIVERSE_TEST_CHECK(history.record(world, bridge, 11));
    const auto collapsed = save(structure);
    AIVERSE_TEST_CHECK(!history.at(world, bridge, 7, 9));
    AIVERSE_TEST_CHECK(!history.at(world, neighbour, 7, 8));
    AIVERSE_TEST_CHECK(!history.at(world, bridge, 8, 8));
    AIVERSE_TEST_CHECK(!history.at(world, bridge, 7, 12));
    const PalimpsestSample expected{true, 100, 2, true}, damaged{true, 15, 2, true};
    AIVERSE_TEST_CHECK(history.at(world, bridge, 7, 8) == expected);
    AIVERSE_TEST_CHECK(history.at(world, bridge, 7, 11) == PalimpsestSample{});
    AIVERSE_TEST_CHECK(history.at(world, bridge, 7, 10) == damaged);
    AIVERSE_TEST_CHECK(save(structure) == collapsed && save(other) == unchanged);

    PalimpsestHistory loaded;
    const auto bytes = save(history);
    AIVERSE_TEST_CHECK(load(bytes, loaded) && save(loaded) == bytes);
    AIVERSE_TEST_CHECK(loaded.at(world, bridge, 7, 8) == expected);
    AIVERSE_TEST_CHECK(policyHash(history) == policyHash(loaded));
    AIVERSE_TEST_CHECK(!load(bytes.substr(0, bytes.size() - 1), loaded));
    AIVERSE_TEST_CHECK(!load(bytes + "x", loaded) && save(loaded) == bytes);
    auto malformed = palimpsest::encode(expected);
    malformed.front() = 3;
    AIVERSE_TEST_CHECK(!palimpsest::decode(malformed));

    AIVERSE_TEST_CHECK(history.record(world, bridge, 12));
    AIVERSE_TEST_CHECK(!history.at(world, bridge, 7, 8));
    AIVERSE_TEST_CHECK(history.at(world, bridge, 7, 10) == damaged);
    AIVERSE_TEST_CHECK(history.record(world, bridge, UINT32_MAX - 1));
    AIVERSE_TEST_CHECK(history.record(world, bridge, UINT32_MAX));
    AIVERSE_TEST_CHECK(history.at(world, bridge, 7, UINT32_MAX - 1).has_value());
    AIVERSE_TEST_CHECK(!history.record(world, bridge, 0));
    AIVERSE_TEST_CHECK(valid(history));
    world.destroy(bridge);
    const auto next = world.create();
    AIVERSE_TEST_CHECK(next.index == bridge.index && next.gen != bridge.gen);
    world.add<StructureState>(next);
    AIVERSE_TEST_CHECK(addPiece(world.get<StructureState>(next), deck));
    AIVERSE_TEST_CHECK(!loaded.at(world, bridge, 7, 8) && !loaded.at(world, next, 7, 8));
    AIVERSE_TEST_CHECK(!loaded.record(world, next, 12));
    AIVERSE_TEST_CHECK(!world.has<PalimpsestHistory>(next));
    PalimpsestHistory invalid(next, 7, palimpsest::maxTicks + 1);
    AIVERSE_TEST_CHECK(!invalid.record(world, next, 0));
    std::cout << "PALIMPSEST exact structural history, generation, gaps, eviction, persistence passed\n";
}
