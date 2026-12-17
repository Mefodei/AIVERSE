// Declared system access (engine/sim/SystemAccess.h): declarations, dependency waves, access audit, determinism.
// c++ -std=c++20 -O2 -pthread -I. tests/ecs_system_access_test.cpp engine/sim/Simulation.cpp ... (CTest ecs_system_access)
#include "engine/sim/Simulation.h"
#include "tests/AlwaysCheck.h"
#include <cstdint>
#include <iostream>
#include <memory>
#include <string>

using namespace aiverse;

namespace {
struct Position { int64_t x = 0; };
struct Velocity { int64_t v = 1; };
struct Health { int64_t hp = 10; };
struct Tally { int64_t moves = 0; };

// mode 0: every system declared correctly; 1: "heal" writes Health without declaring it; 2: mixed with undeclared.
class Toy final {
    int mode_;
public:
    explicit Toy(int mode) : mode_(mode) {}
    std::string name() const { return "system-access-toy"; }
    void setup(Simulation& sim, const Json&, const Json&) {
        World& w = sim.world();
        for (int i = 0; i < 64; ++i) {
            Entity e = w.create();
            w.add<Position>(e, Position{i});
            w.add<Velocity>(e, Velocity{i % 3 + 1});
            w.add<Health>(e);
        }
        w.setResource<Tally>();
        sim.addSystem(SystemAccess::named("move").read<Velocity>().write<Position>().stage("movement"),
                      [](Simulation& s) {
                          World& w = s.world();
                          w.eachExistingConst<Velocity>([&](Entity e, const Velocity& v) {
                              if (auto* p = w.tryGet<Position>(e)) p->x += v.v;
                          });
                      });
        // Reads Position, writes Health: conflicts with "move" (move writes Position).
        auto heal = SystemAccess::named("heal").read<Position>().stage("health");
        if (mode_ != 1) heal.write<Health>();
        sim.addSystem(heal, [](Simulation& s) {
            World& w = s.world();
            w.eachExisting<Health>([&](Entity e, Health& h) {
                const auto* p = static_cast<const World&>(w).tryGetConst<Position>(e);
                if (p && p->x % 2 == 0) ++h.hp;
            });
        });
        if (mode_ == 2) sim.addSystem("legacy.tally", [](Simulation& s) { s.world().resource<Tally>()->moves++; });
        // Writes only a resource: independent of "heal" (no shared component), joins its wave.
        sim.addSystem(SystemAccess::named("tally").read<Velocity>().writeResource<Tally>(), [](Simulation& s) {
            s.world().resource<Tally>()->moves += int64_t(s.world().countExisting<Velocity>());
        });
    }
    void applyCommand(Simulation&, const Command&) {}
    void hashState(Simulation& sim, Hasher& h) {
        World& w = sim.world();
        w.eachExistingConst<Position>([&](Entity e, const Position& p) {
            h.u64(e.packed()); h.i64(p.x);
            if (const auto* hp = static_cast<const World&>(w).tryGetConst<Health>(e)) h.i64(hp->hp);
        });
        h.i64(w.resourceConst<Tally>()->moves);
    }
    int result(Simulation&) { return 0; }
};

uint64_t run(int mode, bool audit, Simulation** keep = nullptr) {
    static std::unique_ptr<Simulation> held;
    auto sim = std::make_unique<Simulation>(SimConfig{7, 20, 2, true}, std::make_unique<Toy>(mode));
    sim->setAccessAudit(audit);
    sim->setup(Json::object(), Json::object());
    for (int i = 0; i < 12; ++i) sim->step();
    const uint64_t sum = sim->checksum();
    if (keep) { held = std::move(sim); *keep = held.get(); }
    return sum;
}
}  // namespace

int main() {
    // A hot swap keeps the original dependency waves and access audit.
    auto deps = SystemAccess::named("a").read<Position>().write<Health, Velocity>().writeResource<Tally>();
    auto same = SystemAccess::named("b").write<Velocity, Health>().read<Health, Position>()
                    .readResource<Tally>().writeResource<Tally>();
    AIVERSE_TEST_CHECK(deps.sameDependencies(same));
    AIVERSE_TEST_CHECK(!deps.sameDependencies(SystemAccess(same).write<Position>()));
    AIVERSE_TEST_CHECK(!deps.sameDependencies(SystemAccess(same).readResource<Velocity>()));
    AIVERSE_TEST_CHECK(!deps.sameDependencies(SystemAccess(same).writeResource<Position>()));
    AIVERSE_TEST_CHECK(!deps.sameDependencies(SystemAccess(same).stage("later")));
    AIVERSE_TEST_CHECK(!deps.sameDependencies(SystemAccess(same).changesStructure()));
    AIVERSE_TEST_CHECK(!deps.sameDependencies(SystemAccess(same).hasOrderedEffects()));
    same.writes.clear();
    AIVERSE_TEST_CHECK(!deps.sameDependencies(same));

    // Declarations are kept and readable.
    Simulation* sim = nullptr;
    run(0, true, &sim);
    AIVERSE_TEST_CHECK(sim->systemCount() == 3 && sim->declaredSystemCount() == 3);
    AIVERSE_TEST_CHECK(sim->systemDeclared(0) && sim->systemAccess(0).stageName == "movement");
    AIVERSE_TEST_CHECK(sim->systemAccess(0).mayWrite(accessId<Position>()) && !sim->systemAccess(0).mayWrite(accessId<Velocity>()));
    AIVERSE_TEST_CHECK(sim->accessViolations().empty());

    // Waves: move | heal + tally (heal reads Position which move writes; tally shares nothing with heal).
    const auto waves = sim->dependencyWaves();
    AIVERSE_TEST_CHECK(waves.size() == 2 && waves[0].size() == 1 && waves[1].size() == 2);

    // The audit catches an undeclared write and names the system and type.
    run(1, true, &sim);
    AIVERSE_TEST_CHECK(!sim->accessViolations().empty());
    const auto& v = sim->accessViolations().front();
    AIVERSE_TEST_CHECK(v.system == "heal" && !v.resource && v.type == accessId<Health>());
    AIVERSE_TEST_CHECK(v.typeName().find("Health") != std::string::npos);

    // An undeclared system is a barrier and is not audited (it is counted as debt by tools/ecs/check_ecs.py).
    run(2, true, &sim);
    AIVERSE_TEST_CHECK(sim->systemCount() == 4 && sim->declaredSystemCount() == 3 && !sim->systemDeclared(2));
    AIVERSE_TEST_CHECK(sim->accessViolations().empty());
    const auto mixed = sim->dependencyWaves();
    AIVERSE_TEST_CHECK(mixed.size() == 4);

    // The audit never changes the simulation: same checksum with and without it, across modes 0 and 1.
    AIVERSE_TEST_CHECK(run(0, true) == run(0, false));
    AIVERSE_TEST_CHECK(run(1, true) == run(1, false));

    // Rollback with the audit on: replay from a snapshot reaches the same state.
    {
        Simulation s(SimConfig{7, 20, 2, true}, std::make_unique<Toy>(0));
        s.setAccessAudit(true);
        s.setup(Json::object(), Json::object());
        for (int i = 0; i < 4; ++i) s.step();
        SimSnapshot snap; s.saveState(snap);
        for (int i = 0; i < 8; ++i) s.step();
        const uint64_t expected = s.checksum();
        s.loadState(snap);
        for (int i = 0; i < 8; ++i) s.step();
        AIVERSE_TEST_CHECK(s.checksum() == expected && s.accessViolations().empty());
    }
    // Access discovery records what every system touched, declared or not (tools/ecs/declare_access.py), and never
    // changes the simulation.
    {
        const uint64_t plain = run(2, false);
        Simulation s(SimConfig{7, 20, 2, true}, std::make_unique<Toy>(2));
        s.setAccessDiscovery(true);
        s.setup(Json::object(), Json::object());
        for (int i = 0; i < 12; ++i) s.step();
        AIVERSE_TEST_CHECK(s.checksum() == plain);
        const auto& found = s.discoveredAccess();
        AIVERSE_TEST_CHECK(found.size() == 4);
        const auto& move = found.at("move");
        AIVERSE_TEST_CHECK(move.declared && move.runs == 12 && !move.structural);
        AIVERSE_TEST_CHECK(SystemAccess::contains(move.reads, accessId<Velocity>()) &&
                           SystemAccess::contains(move.writes, accessId<Position>()) && move.writes.size() == 1);
        const auto& heal = found.at("heal");
        AIVERSE_TEST_CHECK(SystemAccess::contains(heal.writes, accessId<Health>()) &&
                           SystemAccess::contains(heal.reads, accessId<Position>()));
        const auto& legacy = found.at("legacy.tally");
        AIVERSE_TEST_CHECK(!legacy.declared && legacy.writes.empty() &&
                           SystemAccess::contains(legacy.resourceWrites, accessId<Tally>()));
        const auto& tally = found.at("tally");
        AIVERSE_TEST_CHECK(SystemAccess::contains(tally.reads, accessId<Velocity>()));
        // Structure: a system that creates entities is reported as structural.
        s.addSystem("spawn", [](Simulation& sim) { sim.world().add<Health>(sim.world().create()); });
        s.step();
        AIVERSE_TEST_CHECK(s.discoveredAccess().at("spawn").structural &&
                           SystemAccess::contains(s.discoveredAccess().at("spawn").writes, accessId<Health>()));
    }
    std::cout << "PASS declared system access: declarations, waves, audit, checksum parity, rollback, discovery\n";
}
