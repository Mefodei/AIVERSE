// Exercise the four native surface registrations against the World planet resource.
#include "tests/AlwaysCheck.h"
#include "engine/game/PlanetSurfaceState.h"
#include "tests/ecs_library_access_check.h"
#include <aiverselib/world/WorldProcessesNativeModule.h>
#include <iostream>

using namespace aiverse;
namespace wp = aiverse::lib::worldprocess;

namespace {
struct SurfaceHost final {
    Entity cell{}, other{};
    std::string name() const { return "ecs-library-surface-access"; }
    void applyCommand(Simulation&, const Command&) {}
    void hashState(Simulation&, Hasher&) {}
    int result(Simulation&) { return 0; }

    void setup(Simulation& sim, const Json&, const Json&) {
        auto& world = sim.world();
        auto surface = std::make_shared<game::Surface>();
        surface->bodies.emplace_back().faceSize = 4;
        surface->build();
        auto& gs = world.setResource<game::GameState>();
        world.setResource<game::PlanetSurfaceState>().authoredSurface = surface;
        game::bindPlanetSurface(world, gs, surface, 0);
        cell = world.create();
        other = world.create();
        world.add<Transform>(cell).pos = surface->cellCenter(0);
        world.add<Transform>(other).pos = surface->cellCenter(1);
        world.add<imprint::Cell>(cell);
        world.add<imprint::Tracker>(cell, imprint::Tracker{cell, cell});
        world.add<granular::Field>(cell);
        world.add<granular::Source>(cell, granular::Source{cell, 0, 0, 5});
        world.add<morph::Node>(cell);
        world.add<morph::GravityBinding>(cell, morph::GravityBinding{cell, 100, 1000, false});
        world.add<aether::GasCell>(cell, aether::GasCell{120});
        world.add<aether::GasCell>(other);
        world.add<aether::GasDuct>(cell, aether::GasDuct{cell, other, 30});
        world.add<physis::Atmosphere>(cell);
        wp::installGameCoreSurfaceTrails(sim);
        wp::installGameCoreSurfaceGranular(sim);
        wp::installGameCoreMorphGravity(sim);
        wp::installGameCoreAetherStratification(sim);
    }
};
}

int main() {
    auto owner = std::make_unique<SurfaceHost>();
    const auto* host = owner.get();
    Simulation sim(SimConfig{73, 20, 0, true}, std::move(owner));
    sim.setup(Json::object(), Json::object());
    AIVERSE_TEST_CHECK(sim.systemCount() == 4 && sim.declaredSystemCount() == 4);
    const auto& world = sim.world();
    AIVERSE_TEST_CHECK(!world.has<imprint::SurfaceTrailHistory>(host->cell));
    const auto tick = sim.tick();
    test::auditedLibraryStep(sim);
    const auto* history = world.tryGetConst<imprint::SurfaceTrailHistory>(host->cell);
    AIVERSE_TEST_CHECK(history && history->initialized && history->processedTick == tick);
    AIVERSE_TEST_CHECK(world.tryGetConst<granular::Field>(host->cell)->mass[0] == 5);
    AIVERSE_TEST_CHECK(world.tryGetConst<morph::Node>(host->cell)->sampledTick == tick);
    AIVERSE_TEST_CHECK(world.tryGetConst<aether::GasCell>(host->other)->smoke > 0);
    test::auditedLibraryStep(sim);
    AIVERSE_TEST_CHECK(world.tryGetConst<imprint::SurfaceTrailHistory>(host->cell)->processedTick == tick + 1);
    std::cout << "PASS planetary library access, surface history, granular, morph and gas transfer\n";
}
