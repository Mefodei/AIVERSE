#pragma once
#include "aiverselib/world/WorldProcessesNativeModule.h"
#include "engine/physis/PhysisProjectConfig.h"
#if defined(AIVERSE_PLANET_FOREST_PHYSICS_HOST)
#include "aiverselib/world/WorldProcessesPlanetPhysicsHost.h"
#endif
#include <stdexcept>

namespace aiverse::examples::planet_processes {
// Example composition only: PHYSIS owns its fields and their persistence;
// the existing native World Processes adapter owns all process registration.
struct PlanetDemoModule final {
    static void setup(Simulation& sim, const Json& config) {
        using Processes = lib::worldprocess::WorldProcessesNativeModule;
        auto& host = Processes::requireHost(sim);
        if (!host.surface(sim) || !physis::installFromMap(sim, host.matchMap()))
            throw std::invalid_argument("Planet demo requires Surface and authored PHYSIS");
        physis::GravitySettings settings;
        settings.baseline = {};
        sim.world().setResource<physis::GravitySettings>(settings);
#if defined(AIVERSE_PLANET_FOREST_PHYSICS_HOST)
        Processes::install(host, sim, config, &lib::worldprocess::installPlanetForestPhysicsAuthority);
#else
        Processes::install(host, sim, config, nullptr);
#endif
    }
};
inline std::unique_ptr<game::NativeModule> create() {
    return game::NativeSystem::installer<PlanetDemoModule>();
}
inline game::NativeDefinition definition() {
    return {"world_processes", 1, &create};
}
}
