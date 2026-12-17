// ECS-only E1: player seats are entities (PlayerInfo component, PlayerRoster resource) in the Simulation's World.
// CTest ecs_player_entities: setup, view, snapshots, saves, live-edit refusal.
#include "engine/sim/Simulation.h"
#include "tests/AlwaysCheck.h"
#include <iostream>
#include <memory>
#include <string>
#include <vector>

using namespace aiverse;

namespace {
struct Marker { int v = 0; };

class Seats final {
public:
    std::string name() const { return "player-entities-toy"; }
    void setup(Simulation& sim, const Json&, const Json&) {
        // Modules see the seats during setup, as entities.
        AIVERSE_TEST_CHECK(sim.players().size() == 3);
        for (const auto& p : sim.players()) AIVERSE_TEST_CHECK(sim.world().has<PlayerInfo>(sim.playerEntity(p.slot)));
        Entity e = sim.world().create();
        sim.world().add<Marker>(e, Marker{7});
        sim.registerLiveEditRemove([](Simulation& s, Entity target) { s.world().destroy(target); return true; });
    }
    void applyCommand(Simulation& sim, const Command& c) {
        if (auto* p = sim.player(c.player)) p->alive = false;   // a seat write is a component write
    }
    void hashState(Simulation&, Hasher&) {}
    int result(Simulation&) { return 0; }
    bool serializeState(Simulation&, Archive&) { return true; }
};

std::unique_ptr<Simulation> make() {
    auto sim = std::make_unique<Simulation>(SimConfig{3, 20, 2, true}, std::make_unique<Seats>());
    Json map = Json::parse(R"({"players":[{"name":"A","team":1},{"name":"B","team":1},{"name":"C","team":2,"controller":"computer"}]})");
    sim->setup(Json::object(), map);
    return sim;
}
}  // namespace

int main() {
    auto sim = make();
    World& w = sim->world();
    const auto* roster = w.resourceConst<PlayerRoster>();
    AIVERSE_TEST_CHECK(roster && roster->bySlot.size() == 3);
    AIVERSE_TEST_CHECK(w.countExisting<PlayerInfo>() == 3);
    for (uint8_t slot = 1; slot <= 3; ++slot) {
        const Entity e = sim->playerEntity(slot);
        AIVERSE_TEST_CHECK(w.alive(e) && w.get<PlayerInfo>(e).slot == slot);
        AIVERSE_TEST_CHECK(sim->player(slot) == w.tryGet<PlayerInfo>(e));
    }
    AIVERSE_TEST_CHECK(!sim->playerEntity(0).valid() && !sim->playerEntity(4).valid() && !sim->player(4));
    AIVERSE_TEST_CHECK(sim->players()[2].controller == SeatController::Computer && sim->players()[2].name == "C");
    AIVERSE_TEST_CHECK(sim->allied(1, 2) && !sim->allied(1, 3));
    const std::vector<PlayerInfo> copy = sim->players();   // copies come out as plain values
    AIVERSE_TEST_CHECK(copy.size() == 3 && copy[1].name == "B");

    // Snapshots carry the seats inside the World.
    SimSnapshot snap;
    sim->saveState(snap);
    AIVERSE_TEST_CHECK(snap.players.empty());
    const uint64_t before = sim->checksum();
    Command kill; kill.tick = sim->tick(); kill.player = 2; kill.type = 1;
    sim->submit(kill);
    for (int i = 0; i < 4; ++i) sim->step();   // past the input delay
    AIVERSE_TEST_CHECK(!sim->player(2)->alive);
    sim->loadState(snap);
    AIVERSE_TEST_CHECK(sim->player(2)->alive && sim->checksum() == before);

    // Saves keep the seat stream; a load writes the archived seats back into the same entities.
    kill.tick = sim->tick();
    sim->submit(kill);
    for (int i = 0; i < 4; ++i) sim->step();
    const std::string saved = sim->serialize();
    AIVERSE_TEST_CHECK(!saved.empty());
    auto restored = make();
    const Entity seat2 = restored->playerEntity(2);
    std::string err;
    AIVERSE_TEST_CHECK(restored->deserialize(saved, &err));
    AIVERSE_TEST_CHECK(restored->playerEntity(2) == seat2 && !restored->player(2)->alive);
    AIVERSE_TEST_CHECK(restored->checksum() == sim->checksum());

    // A seat is not a removable scene entity.
    LiveEdit remove; remove.op = LiveEditOp::Remove; remove.entity = sim->playerEntity(1);
    AIVERSE_TEST_CHECK(sim->applyLiveEdit(remove) == LiveEditResult::Refused && sim->world().alive(sim->playerEntity(1)));
    std::cout << "PASS ecs_player_entities\n";
    return 0;
}
