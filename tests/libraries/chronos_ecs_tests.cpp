#include "engine/sim/Simulation.h"
#include <aiverselib/mechanics/InteractionPersistence.h>
#include "tests/AlwaysCheck.h"
#include <aiverselib/mechanics/portals-rewind/ChronosEcs.h>
#include <iostream>

using namespace aiverse;
using namespace aiverse::lib::mechanics;

namespace {
struct Actor { uint8_t owner = 1; uint32_t visits = 0; Vec3 location{0_fx, 1_fx, -3_fx}; };
struct Device { Entity holder{}; };
DoorDef gate() {
    DoorDef d;
    d.id = 1; d.kind = DoorKind::Sliding;
    d.openTicks = d.closeTicks = 1;
    d.panelMin = {-1_fx, 0_fx, -1_fx};
    d.panelMax = {1_fx, 3_fx, 1_fx};
    d.slide = {4_fx, 0_fx, 0_fx};
    return d;
}
struct ClearDoorway {
    std::vector<uint32_t> overlapping(const world::Bounds&, std::span<const uint32_t>) const { return {}; }
};
void setGate(Simulation& sim, Entity door, DoorAction action) {
    auto& state = sim.world().get<DoorState>(door);
    DoorCommand operation;
    operation.actor = 1; operation.door = 1; operation.action = action;
    const auto report = stepDoors(InteractionConfig{}, {{1, gate()}}, state, sim.tick(),
                                  std::span<const DoorCommand>(&operation, 1), ClearDoorway{});
    AIVERSE_TEST_CHECK(report.has_value());
}
void io(Archive& a, Actor& actor) { a(actor.owner, actor.visits, actor.location); }
void io(Archive& a, Device& device) { a(device.holder); }
constexpr uint16_t kVisit = 44000, kHold = 44001;
struct Host {
    std::string name() const { return "chronos-test"; }
    void setup(Simulation& sim, const Json&, const Json&) {
        sim.registerPersistentComponent<Actor>("test.actor");
        sim.registerPersistentComponent<Device>("test.device");
        sim.registerPersistentComponent<DoorState>("test.gate");
        const auto actions = SystemAccess::named("use").write<Actor, Device>().read<DoorState>();
        sim.setCommandAccess(chronosCommandAccess().include(actions));
        addChronosPlayback(sim, apply, actions);
        addChronosCleanup(sim, release, SystemAccess::named("release").write<Device>());
    }
    static bool apply(Simulation& sim, const Command& cmd) {
        if (cmd.units.size() != 1 || cmd.tick != sim.tick()) return false;
        auto& world = sim.world();
        auto* actor = world.tryGet<Actor>(cmd.units[0]);
        if (!actor || !cmd.player || actor->owner != cmd.player) return false;
        if (cmd.type == kVisit) {
            const auto* state = world.tryGetConst<DoorState>(cmd.target);
            if (!state || !state->doors.contains(1)) return false;
            const auto currentPanel = doorBounds(gate(), state->doors.at(1));
            const auto arrival = physBox(cmd.point, {1_fx, 1_fx, 1_fx});
            if (physStrictOverlap(currentPanel, arrival)) return false;
            actor->location = cmd.point;
            ++actor->visits;
            return true;
        }
        auto* device = world.tryGet<Device>(cmd.target);
        if (cmd.type == kHold && device && !device->holder.valid()) {
            device->holder = cmd.units[0];
            return true;
        }
        return false;
    }
    static void release(Simulation& sim, Entity actor) {
        sim.world().eachExisting<Device>([&](Entity, Device& device) {
            if (device.holder == actor) device.holder = {};
        });
    }
    void applyCommand(Simulation& sim, const Command& cmd) {
        if (apply(sim, cmd)) (void)captureChronosAction(sim, cmd);
    }
    void hashState(Simulation&, Hasher&) {}
    bool serializeState(Simulation&, Archive& a) { return a.ok(); }
    int result(Simulation&) { return 0; }
};

void setup(Simulation& sim) {
    sim.setup(Json::object(), Json::object());
    sim.setAccessAudit(true);
    sim.world().enableCowSnapshots(true);
}

void issue(Simulation& sim, Entity source, Entity target, uint16_t type) {
    Command c;
    c.type = type;
    c.player = 1;
    c.tick = sim.tick();
    c.units = {source};
    c.target = target;
    c.point = {0_fx, 1_fx, 0_fx};
    sim.submit(c);
    sim.step();
}
}

#include "chronos_vault.inc"

int main() {
    vault::exercise();
    SimConfig cfg;
    cfg.inputDelayTicks = 0;
    Simulation sim(cfg, std::make_unique<Host>());
    setup(sim);
    auto& w = sim.world();
    const auto source = w.create(), door = w.create(), lever = w.create();
    w.add<Actor>(source);
    AIVERSE_TEST_CHECK(addDoor(w.add<DoorState>(door), gate()));
    setGate(sim, door, DoorAction::Open);
    w.add<Device>(lever);
    AIVERSE_TEST_CHECK(beginChronosRecording(sim, source, 1));
    AIVERSE_TEST_CHECK(!beginChronosRecording(sim, source, 1));
    issue(sim, source, door, kVisit);
    issue(sim, source, lever, kHold);
    sim.step();
    issue(sim, source, door, kVisit);
    AIVERSE_TEST_CHECK(w.get<Actor>(source).visits == 2);
    Host::release(sim, source);
    AIVERSE_TEST_CHECK(!spawnChronosDouble(sim, source, 2, 1).valid());
    const auto a = spawnChronosDouble(sim, source, 1, 2);
    const auto b = spawnChronosDouble(sim, source, 1, 2);
    AIVERSE_TEST_CHECK(w.alive(a) && w.alive(b) && a != b);
    w.add<Actor>(a);
    w.add<Actor>(b);
    AIVERSE_TEST_CHECK(!spawnChronosDouble(sim, source, 1, 2).valid());
    AIVERSE_TEST_CHECK(!spawnChronosDouble(sim, a, 1, 2).valid());
    SimSnapshot beforeGate;
    sim.saveState(beforeGate);
    sim.step();
    AIVERSE_TEST_CHECK(w.get<Actor>(a).visits == 1 && w.get<Actor>(b).visits == 1);
    AIVERSE_TEST_CHECK(w.get<Actor>(a).location.z == 0_fx);
    sim.loadState(beforeGate);
    w.get<Actor>(b).owner = 2;
    sim.step();
    AIVERSE_TEST_CHECK(w.get<Actor>(a).visits == 1 && !w.get<Actor>(b).visits);
    sim.loadState(beforeGate);
    setGate(sim, door, DoorAction::Close);
    sim.step();
    AIVERSE_TEST_CHECK(w.get<Actor>(a).visits == 0 && w.get<Actor>(b).visits == 0);
    AIVERSE_TEST_CHECK(w.get<Actor>(a).location.z == -3_fx && w.get<Actor>(b).location.z == -3_fx);
    sim.step();
    AIVERSE_TEST_CHECK(w.get<Device>(lever).holder == a);
    AIVERSE_TEST_CHECK(w.get<ChronosClip>(source).frames.back().type == 0);
    const auto bytes = sim.serialize();
    AIVERSE_TEST_CHECK(!bytes.empty());
    Simulation loaded(cfg, std::make_unique<Host>());
    setup(loaded);
    AIVERSE_TEST_CHECK(loaded.deserialize(bytes));
    AIVERSE_TEST_CHECK(loaded.checksum() == sim.checksum());
    SimSnapshot snap;
    sim.saveState(snap);
    for (auto* run : {&sim, &loaded}) {
        run->step();
        AIVERSE_TEST_CHECK(run->world().get<Device>(lever).holder == a);
        run->step();
        AIVERSE_TEST_CHECK(!run->world().get<Device>(lever).holder.valid());
        AIVERSE_TEST_CHECK(!run->world().alive(a) && !run->world().alive(b));
        AIVERSE_TEST_CHECK(run->accessViolations().empty());
        AIVERSE_TEST_CHECK(run->executedCommands().size() == 3);
    }
    AIVERSE_TEST_CHECK(loaded.checksum() == sim.checksum());
    sim.loadState(snap);
    sim.step();
    sim.step();
    AIVERSE_TEST_CHECK(loaded.checksum() == sim.checksum());
    sim.loadState(snap);
    w.destroy(source);
    sim.step();
    AIVERSE_TEST_CHECK(!w.alive(a) && !w.alive(b) && !w.get<Device>(lever).holder.valid());
    std::cout << "CHRONOS Simulation command routing, door refusal, two doubles, device release and restore passed\n";
}
