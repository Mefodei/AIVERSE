#include "engine/vehicles/VehicleSystems.h"
#include "engine/sim/Simulation.h"
#include "tests/AlwaysCheck.h"
#include <iostream>

namespace {
using namespace aiverse;
namespace v = vehicles;
namespace lm = lib::mechanics;

struct Trace {
    Entity next;
    int hits = 0, steps = 0;
};

struct Road {
    struct Tick { World& world; };
    static bool active(Tick, Entity, const v::VehicleDrive&) { return true; }
    static bool controllable(Tick, Entity, const v::VehicleDrive&) { return true; }
    static bool botPedals(Tick, Entity, const v::VehicleDrive&, lm::VehicleInput&) { return false; }
    static lm::VehicleInput parked(Tick, Entity, const v::VehicleDrive&) { return {}; }
    static bool driverPedals(Tick, Entity, const v::VehicleDrive&, lm::VehicleInput& input) {
        input.throttle = 1_fx;
        return true;
    }
    static lm::VehicleContacts ground(Tick ctx, Entity e, const v::VehicleDrive&) {
        lm::VehicleContacts c;
        c.surface = ctx.world.tryGetConst<Trace>(e)->hits;
        return c;
    }
    static void sweep(Tick ctx, Entity e, v::VehicleDrive&, const lm::VehicleStepResult&, auto& apply) {
        const auto victim = ctx.world.tryGetConst<Trace>(e)->next;
        if (!victim.valid()) return;
        const int before = ctx.world.tryGetConst<Trace>(victim)->hits;
        v::VehicleSweep pass;
        pass.hits.push_back({v::VehicleHit::Crash, victim, 6_fx});
        apply(pass);
        AIVERSE_TEST_CHECK(ctx.world.tryGetConst<Trace>(victim)->hits == before + 1);
    }
    static void stepped(Tick ctx, Entity e, const v::VehicleDrive&, const lm::VehicleStepResult&) {
        ++ctx.world.get<Trace>(e).steps;
    }
    static void placed(Tick, Entity, v::VehicleDrive&) {}
    static void damage(Tick ctx, Entity e, Real amount, Entity by, uint8_t owner) {
        AIVERSE_TEST_CHECK(amount == 4_fx && by.valid() && owner == 1);
        ++ctx.world.get<Trace>(e).hits;
    }
    static void placeOnGrid(Tick, size_t, Entity, v::VehicleDrive&, const lm::RaceGridSlot&) {}
    static bool seat(Tick, size_t, Entity, v::VehicleDrive&) { return false; }
    static lm::VehicleInput pedals(Tick ctx, size_t, Entity e, const v::VehicleDrive& drive) {
        return v::ownPedals<Road>(ctx, e, drive);
    }
    static bool wantsRespawn(Tick, size_t, Entity, const v::VehicleDrive&) { return false; }
    static void respawned(Tick, size_t, Entity, v::VehicleDrive&) {}
    static int32_t raceOver(Tick, int64_t winner) { return int32_t(winner); }
};

struct Match final {
    v::DriveRules rules;
    v::VehicleRace race;
    Entity first, second, driver, retired;
    std::string name() const { return "ecs-vehicles"; }
    void setup(Simulation& sim, const Json&, const Json&) {
        auto& world = sim.world();
        rules.vehicles.emplace_back();
        retired = world.create();
        second = world.create();
        driver = world.create();
        world.destroy(retired);
        first = world.create();
        AIVERSE_TEST_CHECK(first.index == retired.index && first != retired);
        // Insert in reverse order. The first collision must influence the second car's contacts.
        auto& b = v::addVehicle(world, second, rules.vehicles[0], {}, {});
        b.autopilot = true;
        b.pilot.throttle = Real::fromRatio(1, 2);
        auto& a = v::addVehicle(world, first, rules.vehicles[0], {}, {});
        v::seatDriver(world, first, a, driver, 1, 0);
        world.add<Trace>(first, second);
        world.add<Trace>(second);
        world.setResource<v::RaceState>();
        lm::RaceCheckpoint gate;
        gate.gate = {1, {64_fx, 0_fx, 0_fx}, {0_fx, 0_fx, 1_fx}, 4_fx};
        gate.respawn = {60_fx, 1_fx, 0_fx};
        race.course.checkpoints = {gate};
        sim.addSystem(SystemAccess::named("vehicles.test").stage("movement")
            .write<v::VehicleDrive, v::VehicleOccupant, Trace>().writeResource<v::RaceState>()
            .hasOrderedEffects(), [this](Simulation& s) {
            Road::Tick ctx{s.world()};
            if (!race.started(ctx.world)) {
                const Entity cars[] = {second};
                AIVERSE_TEST_CHECK(race.start<Road>(ctx, rules, cars, s.tick()));
            }
            auto frames = race.pedals<Road>(ctx, s.tick());
            AIVERSE_TEST_CHECK(frames.hasEntity(second));
            frames.emplace(retired);  // stale input must not reach the replacement driver
            v::stepVehicles<Road>(ctx, rules, s.tick(), s.dt(), frames, &race);
            AIVERSE_TEST_CHECK(frames.hasEntity(first) && !frames.hasEntity(retired));
            AIVERSE_TEST_CHECK(frames.get(first.index).input.throttle == 1_fx);
            AIVERSE_TEST_CHECK(frames.get(second.index).contacts.surface == ctx.world.get<Trace>(second).hits);
            race.after<Road>(ctx, rules, s.tick());
        });
    }
    void applyCommand(Simulation&, const Command&) {}
    void hashState(Simulation& s, Hasher& h) {
        v::hashVehicles(s.world(), h, false);
        race.hash(s.world(), h);
    }
    int result(Simulation&) { return 0; }
};

uint64_t check(bool cow) {
    auto host = std::make_unique<Match>();
    auto* match = host.get();
    Simulation sim({7, 20, 2, true}, std::move(host));
    sim.setAccessAudit(true);
    sim.setup(Json::object(), Json::object());
    sim.world().enableCowSnapshots(cow);
    AIVERSE_TEST_CHECK(sim.declaredSystemCount() == 1);
    sim.step();
    SimSnapshot snap;
    sim.saveState(snap);
    uint64_t expected = 0;
    for (int pass = 0; pass < 2; ++pass) {
        if (pass) sim.loadState(snap);
        for (int tick = 1; tick < 12; ++tick) sim.step();
        const World& w = sim.world();
        AIVERSE_TEST_CHECK(w.tryGetConst<Trace>(match->second)->hits == 12);
        AIVERSE_TEST_CHECK(w.tryGetConst<Trace>(match->second)->steps == 12);
        AIVERSE_TEST_CHECK(w.tryGetConst<v::VehicleOccupant>(match->driver)->position ==
                           v::driveOf(w, match->first)->controller.position);
        AIVERSE_TEST_CHECK(sim.accessViolations().empty());
        if (!pass) expected = sim.checksum();
        else AIVERSE_TEST_CHECK(sim.checksum() == expected);
    }
    return expected;
}
} // namespace

int main() {
    AIVERSE_TEST_CHECK(check(false) == check(true));
    std::cout << "Vehicle input, contact order, race, access audit and deep/COW restore passed\n";
}
