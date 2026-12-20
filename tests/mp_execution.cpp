#include "engine/sim/Simulation.h"
#include "tests/AlwaysCheck.h"
#include <iostream>

using namespace aiverse;

namespace {
class Probe final {
public:
    explicit Probe(WorldRole expected) : expected_(expected) {}
    std::string name() const { return "execution-test"; }
    void setup(Simulation& sim, const Json&, const Json&) {
        AIVERSE_TEST_CHECK(sim.role() == expected_);
        AIVERSE_TEST_CHECK(sim.canUseSingleAuthorityPhysics() == ownsWorld(expected_));
    }
    void applyCommand(Simulation&, const Command&) {}
    void hashState(Simulation&, Hasher&) {}
    int result(Simulation&) { return 0; }
private:
    WorldRole expected_;
};
}

static void pendingBeforeAttach() {
    Command input;
    input.player = 1;
    input.type = 1;
    Simulation legacy({}, std::make_unique<Probe>(WorldRole::Offline));
    legacy.submit(input);
    AIVERSE_TEST_CHECK(!legacy.pendingCommands().empty());
    for (auto role : {WorldRole::LockstepPeer, WorldRole::Mirror, WorldRole::ReplicaClient}) {
        bool refused = false;
        try { legacy.bindSession(role, [](Command&&) { return 7u; }); }
        catch (const std::invalid_argument&) { refused = true; }
        AIVERSE_TEST_CHECK(refused && legacy.hasLocalAuthority() && !legacy.hasCommandSink());
    }
    SimSnapshot snapshot;

    SimConfig cfg;
    cfg.role = WorldRole::LockstepPeer;
    Simulation peer(cfg, std::make_unique<Probe>(WorldRole::LockstepPeer));
    peer.setup(Json::object(), Json::object());
    peer.saveState(snapshot);
    snapshot.pending = legacy.pendingCommands();
    peer.loadState(snapshot);
    peer.bindSession(WorldRole::LockstepPeer, [](Command&&) { return 7u; });
    AIVERSE_TEST_CHECK(peer.pendingCommands() == snapshot.pending && peer.readyToStep());
}

int main() {
    pendingBeforeAttach();
    std::optional<uint64_t> initial;
    for (auto role : {WorldRole::Offline, WorldRole::Authority, WorldRole::LockstepPeer,
                      WorldRole::ReplicaClient, WorldRole::Mirror, WorldRole::Replay}) {
        SimConfig cfg;
        cfg.role = role;
        cfg.singleAuthorityPhysics = true;
        Simulation sim(cfg, std::make_unique<Probe>(role));
        sim.setup(Json::object(), Json::object());
        if (!initial) initial = sim.checksum();
        AIVERSE_TEST_CHECK(*initial == sim.checksum());
        Command input;
        input.player = 1;
        input.type = 1;
        if (role == WorldRole::Offline || role == WorldRole::Authority) {
            AIVERSE_TEST_CHECK(sim.hasLocalAuthority() && sim.canUseSingleAuthorityPhysics());
            AIVERSE_TEST_CHECK(sim.submit(input) == cfg.inputDelayTicks);
            AIVERSE_TEST_CHECK(!sim.canAttachSession(WorldRole::LockstepPeer));
            AIVERSE_TEST_CHECK(sim.stepWithInput({}));
            continue;
        }
        AIVERSE_TEST_CHECK(!sim.config().singleAuthorityPhysics && !sim.hasLocalAuthority());
        AIVERSE_TEST_CHECK(sim.submit(input) == 0 && !sim.liveEditsAllowed());
        if (role == WorldRole::Replay) {
            AIVERSE_TEST_CHECK(!sim.canAttachSession(WorldRole::Mirror));
            sim.inject(input);
            sim.step();
            AIVERSE_TEST_CHECK(sim.tick() == 1 && sim.executedCommands().size() == 1);
            continue;
        }
        bool called = false;
        AIVERSE_TEST_CHECK(!sim.stepWithInput([&] { called = true; }) && !called);
        unsigned sent = 0;
        sim.bindSession(role, [&](Command&&) { ++sent; return 7u; });
        AIVERSE_TEST_CHECK(sim.submit(input) == 7 && sent == 1);
        AIVERSE_TEST_CHECK(sim.submit(seatControllerCommand(1, SeatController::Human)) == 0);
        auto forged = input;
        forged.type = kLiveEditCommand;
        AIVERSE_TEST_CHECK(sim.submit(forged) == 0 && sent == 1);
        sim.inject(input);
        SimSnapshot state;
        sim.saveState(state);
        AIVERSE_TEST_CHECK(state.pending.empty());
        AIVERSE_TEST_CHECK(sim.readyToStep() == (role == WorldRole::LockstepPeer));
        sim.setCommandSink({});
        sim.loadState(state);
        AIVERSE_TEST_CHECK(sim.role() == role && !sim.hasLocalAuthority());
        AIVERSE_TEST_CHECK(!sim.readyToStep() && sim.submit(input) == 0 && sent == 1);
        AIVERSE_TEST_CHECK(!sim.canAttachSession(WorldRole::Authority));
        AIVERSE_TEST_CHECK(!sim.liveEditsAllowed());
    }
    std::cout << "PASS six world roles, command routing, restore and detach\n";
}
