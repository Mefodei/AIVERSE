// Optional native project adapter: automatically hydrates the actual
// GameCore map-spawned ECS entities from Studio-authored World Processes data.
// No engine source change. Other GameModule hosts use hydrateMap() directly.
#pragma once
#include "WorldProcessesMapHydration.h"
#include "ImprintSurfaceTrails.h"
#include "CrowdGameCoreSurface.h"
#include "EvolveSurfaceRegions.h"
#include "GranularSurfaceField.h"
#include "engine/world/MorphPhysisGravity.h"
#include "AetherPhysisStratification.h"
#include "WorldProcessesPlanetBankPipeline.h"
#include "WorldProcessesPlanetForestPipeline.h"
#include "engine/game/GameCore.h"
#include "engine/game/NativeSystem.h"
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <utility>

namespace aiverse::lib::worldprocess {

// Register as a standard project NativeDefinition named "world_processes"
// and enable via rules.json {"nativeModules":[{"id":"world_processes"}]}.
// A regular AIVERSE game, server or editor that compiles the project's
// native modules then gets the same deterministic components from its map.
//
// GameCore::setupMap has already created its `mapPlaced(world)` before native_.load()
// invokes this setup. The Simulation registry is still open at this point.
// This adapter stores no authoritative data outside World and has no game-specific
// checks. It does not install on world-space HostSystems without mapPlaced(world).
// Re-resolve the canonical immutable Surface each tick, including after
// rollback. No second legacy/CROWD trace producer on planetary maps.
inline void installGameCoreSurfaceTrails(Simulation& sim){
    sim.registerPersistentComponent<imprint::Tracker>("imprint.tracker",1);
    sim.registerPersistentComponent<imprint::SurfaceTrailHistory>("imprint.surface_history",1);
    sim.addSystem(SystemAccess::named("imprint.surface_trails")
        .read<imprint::Tracker, Transform, game::Unit, game::Transit>()
        .write<imprint::Cell, imprint::SurfaceTrailHistory>()
        .readResource<game::GameState>()
        .changesStructure().stage("imprint.surface"), [](Simulation& current){
        const auto* state=current.world().resourceConst<game::GameState>();
        if(state)if(const auto* surface=state->grid.surf.get())
            (void)imprint::stampSurfaceMotion(current.world(),*surface,current.tick());
    });
}
inline bool hydrateGameCoreSurfaceArea(Simulation& sim,Entity e,const Json& doc,std::string* error){
    const auto* host=sim.module().getIf<const game::GameCore>();
    const auto* surface=host?host->surface(sim):nullptr;
    const auto* tr=static_cast<const World&>(sim.world()).tryGetConst<Transform>(e);
    if(!surface||!tr||sim.world().has<evolve::SurfaceArea>(e)||!extended::validate("EvolveArea",doc,error))return false;
    evolve::Area local;
    local.centerXcm=doc.has("offsetXcm")?doc["offsetXcm"].integer():0;
    local.centerZcm=doc.has("offsetZcm")?doc["offsetZcm"].integer():0;
    local.halfWidthCm=doc["halfWidthCm"].integer();
    local.halfDepthCm=doc["halfDepthCm"].integer();
    local.enabled=doc["enabled"].boolean();
    if(!evolve::setSurfaceArea(sim.world(),*surface,e,tr->pos,local)){
        if(error)*error="Invalid planetary region origin or bounds";
        return false;
    }
    return true;
}
inline void installGameCoreSurfaceGranular(Simulation& sim){
    granular::registerPersistence(sim);
    sim.addSystem(SystemAccess::named("granular.settle")
        .read<granular::Source, Transform, physis::GravityField>()
        .write<granular::Field>()
        .readResource<game::GameState, physis::GravitySettings>().stage("granular"), [](Simulation& current){
        const auto* state=current.world().resourceConst<game::GameState>();
        if(state)if(const auto* surface=state->grid.surf.get())
            (void)granular::advanceSurfaceFields(current.world(),*surface,current.tick());
    });
}
inline void installGameCoreMorphGravity(Simulation& sim){
    morph::registerPersistence(sim);
    morph::registerGravityPersistence(sim);
    sim.addSystem(SystemAccess::named("morph.constraints")
        .read<morph::Spring, morph::Force, morph::GravityBinding, Transform, WorldTransform, physis::GravityField>()
        .write<morph::Node, morph::Impact>()
        .readResource<game::GameState, physis::GravitySettings>().stage("morph"), [](Simulation& current){
        const auto* state=current.world().resourceConst<game::GameState>();
        if(state)(void)morph::advanceWithPhysisGravity(current.world(),state->grid.surf.get(),current.tick());
    });
}
inline void installGameCoreAetherStratification(Simulation& sim){
    aether::registerPersistence(sim);
    sim.addSystem(SystemAccess::named("aether.transport")
        .read<aether::GasDuct, aether::GasFlux, Transform, physis::Atmosphere, physis::GravityField>()
        .write<aether::GasCell>()
        .readResource<game::GameState, physis::GravitySettings>().stage("aether"), [](Simulation& current){
        const auto* state=current.world().resourceConst<game::GameState>();
        if(state)(void)aether::advanceWithStratification(current.world(),state->grid.surf.get(),current.tick());
    });
}
struct WorldProcessesNativeModule final {
    using PlanetPhysicsInstaller=void(*)(Simulation&,const PlanetForestPipelineConfig&);
    static game::GameCore& requireHost(Simulation& sim) {
        auto* host=sim.module().getIf<game::GameCore>();
        if(!host)throw std::invalid_argument("World Processes installer requires GameCore");
        return *host;
    }
    static void setup(Simulation& sim,const Json& config) {
        install(requireHost(sim),sim,config,nullptr);
    }
    static void install(game::GameCore& host,Simulation& sim,const Json& config,
                        PlanetPhysicsInstaller installPhysics) {
        // Project may enable any of the seven new systems even before
        // adding its first authored component. Unknown/typed flags fail fast.
        auto suite=config;
        suite.erase("planetBanks");
        suite.erase("planetForest");
        suite.erase("planetForestPhysics");
        if(config.has("planetForestPhysics")&&config["planetForestPhysics"].type()!=Json::Type::Bool)
            throw std::invalid_argument("planetForestPhysics requires Boolean");
        const bool physics=config.getBool("planetForestPhysics",false);
        const auto& forestDocument=effectivePlanetForestDocument(config,host.matchMap());
        const bool forestEnabled=!forestDocument.isNull();
        if(physics&&(!forestEnabled||!installPhysics||!sim.config().singleAuthorityPhysics))
            throw std::invalid_argument("planetForestPhysics requires a linked single-authority native host");
        const SuiteFlags flags=suiteFlags(suite);
        if(flags.crowdGravitySupport&&!host.surface(sim))
            throw std::invalid_argument("CROWD gravity support requires planetary Surface");
        const CrowdInstaller crowdInstaller=host.surface(sim)?
            (flags.crowdGravitySupport?&installGameCoreGravitySurfaceCrowd:
                                      &installGameCoreSurfaceCrowd):nullptr;
        (void)authoring::hydrateMap(sim,host.matchMap(),aiverse::game::mapPlaced(sim.world()),flags,
            host.surface(sim)?&installGameCoreSurfaceTrails:nullptr,
            crowdInstaller,
            host.surface(sim)?&evolve::registerSurfaceAreaPersistence:nullptr,
            host.surface(sim)?&hydrateGameCoreSurfaceArea:nullptr,
            host.surface(sim)?&installGameCoreSurfaceGranular:nullptr,
            &installGameCoreMorphGravity,
            &installGameCoreAetherStratification);
        if(config.has("planetBanks")){
            if(forestEnabled&&!config["planetBanks"].getBool("rootFalls"))
                throw std::invalid_argument("planetBanks.rootFalls required with planetForest");
            installPlanetBankPipeline(host,sim,config["planetBanks"]);
        }
        if(forestEnabled){
            const auto forest=installPlanetForestPipeline(host,sim,forestDocument);
            if(physics)installPhysics(sim,forest);
        }
    }
};
inline std::unique_ptr<game::NativeModule> createWorldProcessesNativeModule(){
    return game::NativeSystem::installer<WorldProcessesNativeModule>();
}
inline game::NativeDefinition worldProcessesNativeDefinition(){
    return {"world_processes",1,&createWorldProcessesNativeModule};
}
} // namespace aiverse::lib::worldprocess
