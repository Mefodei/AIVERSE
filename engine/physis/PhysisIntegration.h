// PHYSIS Stage 5: generic Simulation integration, persistent ECS and render-neutral snapshots.
// No dependency on any game module or rendering backend.
#pragma once
#include <memory>
#include "PhysisDisasters.h"
#include "PhysisStreaming.h"
#include "PhysisWind.h"
#include "PhysisGravity.h"
#include "PhysisStorm.h"
#include "PhysisTornado.h"
#include "PhysisTornadoAccess.h"
#include "PhysisForces.h"
#include "PhysisNatureSampling.h"
#include "PhysisNatureStress.h"
#include "PhysisFractureOutbox.h"
#include "PhysisFractureDelivery.h"
#include "../sim/Simulation.h"

namespace aiverse::physis {

// Stable field-wise serialization for Simulation::PersistentEcsRegistry.
inline void io(Archive& a, Cell& v) { a(v.x, v.z, v.elevation); }
inline void io(Archive& a, Atmosphere& v) {
    a(v.temperature, v.humidity, v.pressure, v.wind.x, v.wind.y, v.rain, v.snow);
}
inline void io(Archive& a, Surface& v) { a(v.wetness, v.snowpack, v.ice); }
// Optional schema; the legacy Surface layout and manifest remain unchanged.
inline void io(Archive& a,SnowpackConfig& v) {
    a(v.tickRate,v.snowfallMmPerHour,v.meltMmPerHourPerC,v.compactMmPerHour,
      v.driftMmPerHour,v.freshDensityPermille,v.packedDensityPermille,v.windStartMps,v.windFullMps);
}
inline void io(Archive& a,SnowpackLayer& v) {
    a(v.depth,v.snowfallCarry,v.meltCarry,v.compactCarry,v.driftCarry,
      v.snowfallAccepted,v.snowfallRejected,v.meltedSWE,v.lastTick);
}
inline void io(Archive& a,SnowpackState& v) { a(v.config,v.lastTick); }

inline void registerSnowpackPersistence(Simulation& sim,const SnowpackConfig& expected) {
    sim.registerPersistentComponent<SnowpackLayer>("physis.snowpack_layer",1);
    sim.registerPersistentResource<SnowpackState>("physis.snowpack_state",1);
    sim.addPersistentLoadValidator("physis.snowpack.consistency",
        [expected](const World& world,std::string& error){
            const auto* climate=world.resourceConst<State>();
            const auto* snow=world.resourceConst<SnowpackState>();
            const auto fail=[&](){error="PHYSIS snowpack config, layer or tick inconsistent";return false;};
            if(!climate||!snow||snow->config!=expected||
               !validSnowpackConfig(snow->config)||snow->lastTick!=climate->tick||
               climate->cells.size()>snowpackMaxCells||
               climate->settings.width<=0||climate->settings.height<=0||
               climate->settings.cellSizeMeters<=0||
               uint64_t(climate->settings.width)*uint64_t(climate->settings.height)!=climate->cells.size()||
               int64_t(climate->settings.originX)+climate->settings.width>std::numeric_limits<int32_t>::max()||
               int64_t(climate->settings.originZ)+climate->settings.height>std::numeric_limits<int32_t>::max())
                return fail();
            const auto width=std::size_t(climate->settings.width);
            std::size_t expectedLayers=0;
            for(std::size_t i=0;i<climate->cells.size();++i){
                const auto e=climate->cells[i];
                if(!world.alive(e))continue;
                const auto* coord=world.tryGetConst<Cell>(e);
                const auto* surface=world.tryGetConst<Surface>(e);
                const auto* layer=world.tryGetConst<SnowpackLayer>(e);
                if(!coord||!surface||!layer||layer->lastTick>climate->tick||
                   coord->x!=climate->settings.originX+int32_t(i%width)||
                   coord->z!=climate->settings.originZ+int32_t(i/width)||
                   !validSnowLayer(surface->snowpack,*layer,snow->config))return fail();
                ++expectedLayers;
            }
            std::size_t actualLayers=0;
            world.eachExistingConst<SnowpackLayer>([&](Entity,const SnowpackLayer&){++actualLayers;});
            if(actualLayers!=expectedLayers)return fail();
            return true;
        });
}
inline void io(Archive& a, Settings& v) {
    a(v.originX, v.originZ, v.width, v.height, v.cellSizeMeters, v.seed,
      v.baseTemperature, v.baseHumidity);
}
inline void io(Archive& a, State& v) { a(v.settings, v.tick, v.cells); }
inline void io(Archive& a, ClimateZone& v) {
    a(v.temperatureOffset, v.humidityOffset, v.pressureOffset,
      v.prevailingWind.x, v.prevailingWind.y, v.seasonTemperatureAmplitude,
      v.seasonHumidityAmplitude, v.yearTicks, v.phaseTicks);
}
inline void io(Archive& a, WeatherFront& v) {
    a(v.center.x, v.center.y, v.velocity.x, v.velocity.y,
      v.radiusCells, v.temperatureDelta, v.humidityDelta,
      v.pressureDelta, v.windDelta.x, v.windDelta.y, v.precipitationBoost);
}
inline void io(Archive& a, SurfaceParameters& v) {
    a(v.wettingRate, v.dryingRate, v.snowAccumulationRate, v.meltRate,
      v.freezingRate, v.thawingRate, v.freezingPoint);
}
inline void io(Archive& a, SurfaceMaterial& v) {
    a(v.simulation, v.permeability, v.tractionDry);
}
inline void io(Archive& a, WindZone& v) {
    a(v.center, v.radiusMeters, v.velocity, v.gustAmplitude, v.seed,
      v.startTick, v.durationTicks, v.gustPeriodTicks);
}
inline void io(Archive& a, WindShelter& v) {
    a(v.center, v.radiusMeters, v.attenuation);
}
inline void io(Archive& a, GravitySettings& v) {
    a(v.baseline, v.maxAcceleration);
}
inline void io(Archive& a, GravityField& v) {
    a(v.mode, v.center, v.radiusMeters, v.acceleration, v.radialMagnitude,
      v.priority, v.overrideBaseline, v.enabled);
}
inline void io(Archive& a, StormEvent& v) {
    a(v.kind, v.center, v.driftPerTick, v.eyeRadiusMeters,
      v.outerRadiusMeters, v.heightMeters, v.tangentialWind, v.radialInflow,
      v.updraft, v.precipitationBoost, v.pressureDrop, v.startTick,
      v.durationTicks, v.clockwise, v.enabled);
}
inline void io(Archive& a, ForceReceiver& v) {
    a(v.position, v.velocity, v.massKg, v.dragCoefficient,
      v.areaSqMeters, v.airDensity, v.gravityScale, v.enabled);
}
inline void io(Archive& a, ForceResult& v) {
    a(v.windVelocity, v.gravityAcceleration, v.aerodynamicForce,
      v.gravityForce, v.totalForce);
}
inline void io(Archive& a, ForceOutput& v) {
    a(v.result, v.sampledTick, v.valid);
}
inline void io(Archive& a, HazardCell& v) {
    a(v.fuel, v.fire, v.waterDepth, v.quake);
}
inline void io(Archive& a, DisasterConfig& v) {
    a(v.fireSpreadRate, v.fireGrowthRate, v.fuelConsumptionRate,
      v.rainSuppressionRate, v.wetnessSuppressionRate, v.rainInflowRate,
      v.waterFlowFraction, v.evaporationRate);
}
inline void io(Archive& a, DisasterState& v) {
    a(v.config, v.lastProcessedTick);
}
inline void io(Archive& a, QuakeEvent& v) {
    a(v.centerX, v.centerZ, v.radiusCells, v.magnitude,
      v.startTick, v.durationTicks);
}

inline void registerPersistence(Simulation& simulation, bool disasters = false,
                                bool windZones = false, bool gravityFields = false,
                                bool storms = false, bool forces = false,
                                bool natureContacts = false,
                                bool natureStress = false,
                                bool fractureOutbox = false,
                                bool tornadoes = false) {
    // Must be called during GameModule::setup before the registry is sealed.
    simulation.registerPersistentComponent<Cell>("physis.cell", 1);
    simulation.registerPersistentComponent<Atmosphere>("physis.atmosphere", 1);
    simulation.registerPersistentComponent<Surface>("physis.surface", 1);
    simulation.registerPersistentComponent<ClimateZone>("physis.climate_zone", 1);
    simulation.registerPersistentComponent<WeatherFront>("physis.weather_front", 1);
    simulation.registerPersistentComponent<SurfaceMaterial>("physis.material", 1);
    // Stage 1-5 save registries must remain byte-compatible by default.
    // New components are opt-in: native ECS saves include a strict schema
    // manifest and changing its count invalidates old save files.
    if (windZones) {
        simulation.registerPersistentComponent<WindZone>("physis.wind_zone", 1);
        simulation.registerPersistentComponent<WindShelter>("physis.wind_shelter", 1);
    }
    if (gravityFields) {
        simulation.registerPersistentComponent<GravityField>("physis.gravity_field", 1);
        simulation.registerPersistentResource<GravitySettings>("physis.gravity_settings", 1);
    }
    if (storms || tornadoes)
        simulation.registerPersistentComponent<StormEvent>("physis.storm_event", 1);
    // Tornado tracks, their debris and wind-carried host objects (PhysisTornado.h).
    if (tornadoes) {
        simulation.registerPersistentComponent<TornadoTrack>("physis.tornado_track", 1);
        simulation.registerPersistentComponent<NatureCarriable>("physis.nature_carriable", 1);
        simulation.registerPersistentResource<TornadoDebrisField>("physis.tornado_debris", 1);
        // Fire whirl / water / ground scour (PhysisTornadoNature.h, 2026-11-22).
        simulation.registerPersistentComponent<TornadoNature>("physis.tornado_nature", 1);
        simulation.registerPersistentResource<TornadoEmberField>("physis.tornado_embers", 1);
        simulation.registerPersistentResource<GroundScourField>("physis.ground_scour", 1);
    }
    if (forces) {
        simulation.registerPersistentComponent<ForceReceiver>("physis.force_receiver", 1);
        simulation.registerPersistentComponent<ForceOutput>("physis.force_output", 1);
    }
    // Additional per-entity nature sampling is opt-in. Do not alter
    // existing game persistence manifests when the feature is disabled.
    if (natureContacts) {
        simulation.registerPersistentComponent<NatureProbeComponent>(
            "physis.nature_probe", 1);
        simulation.registerPersistentComponent<NatureContactComponent>(
            "physis.nature_contact", 1);
    }
    if (natureStress) {
        simulation.registerPersistentComponent<NatureStressReceiverComponent>(
            "physis.nature_stress_receiver", 1);
        simulation.registerPersistentComponent<NatureStressOutputComponent>(
            "physis.nature_stress_output", 1);
    }
    // Fracture events are persistent only when native hosts explicitly opt in.
    if (fractureOutbox)
        simulation.registerPersistentComponent<NatureFractureOutboxComponent>(
            "physis.fracture_outbox", 1);
    simulation.registerPersistentResource<State>("physis.state", 1);
    if (disasters) {
        simulation.registerPersistentComponent<HazardCell>("physis.hazard", 1);
        simulation.registerPersistentComponent<QuakeEvent>("physis.quake_event", 1);
        simulation.registerPersistentResource<DisasterState>("physis.disaster_state", 1);
    }
}

struct InstallOptions {
    Settings climate{};
    DisasterConfig disasters{};
    bool enableDisasters = false;
    bool enableStorms = false;
    // Moving tornadoes (PhysisTornado.h): TornadoTrack paths, life ramp, fire,
    // debris, NatureCarriable objects and host damage through
    // GameModule::environmentDamage. Implies enableStorms. Map: "tornadoes".
    bool enableTornadoes = false;
    // Cell edge (metres) of the ground scour field tornadoes write
    // (GroundScourField). Map: "physis.scourCellMeters". 1..64.
    std::int32_t scourCellMeters = 1;
    bool enableForces = false;
    // Publish read-only per-entity weather/gravity/storm snapshots after
    // each climate tick. Defaults off for strict older-save compatibility.
    bool enableNatureContacts = false;
    // Requires enableForces AND enableNatureContacts: derives deterministic
    // structural load/fatigue without calculating a second wind force.
    bool enableNatureStress = false;
    // Optional durable outbox for host-owned falling/collapse reactions.
    // Requires the NatureStress system and must be attached before fracture.
    bool enableFractureOutbox = false;
    // Enable these when a native host uses WindZone/WindShelter or custom
    // GravityField/GravitySettings and needs them in save/replay.
    bool enableWindZones = false;
    bool enableGravityFields = false;
    // Use ExternalAuthority when NEREID or another water simulation owns
    // water volumes; fire and quakes keep running without duplicate flooding.
    FloodMode floodMode = FloodMode::LocalShallow;
    // Grid passes on several threads (PhysisParallel.h), bit-identical to
    // serial. 1 = serial (default), 0 = hardware concurrency, N = N lanes.
    // Not saved and not part of the state hash: hosts may pick any value.
    unsigned workerThreads = 1;
    // Chunk streaming (PhysisStreaming.h): 0 = off (whole grid every tick,
    // save manifest unchanged); N = chunk edge in cells. Anchors listed here
    // are spawned as ActivityAnchor entities; hosts may add/move their own.
    std::int32_t streamingChunkCells = 0;
    std::vector<ActivityAnchor> anchors;
    // Opt-in calibrated snow column model. Native tick rate is bound by
    // install(), not by wall time. No additional schemas when disabled.
    bool enableSnowpack = false;
    SnowpackConfig snowpack{};
    // The game owns Surface.snowpack / Surface.ice (Physis.h SurfaceAuthority, writeSnowIce); PHYSIS keeps
    // the climate and wetness. Map: "physis.snowIce": "external". Excludes the snowpack model.
    bool externalSnowIce = false;
};

inline void install(Simulation& simulation, const InstallOptions& options = {}) {
    // Invalid policy must not partially initialize persistent ECS state.
    auto snowConfig=options.snowpack;
    snowConfig.tickRate=simulation.tickRate();
    if(options.enableSnowpack&&(!validSnowpackConfig(snowConfig)||
       options.climate.width<=0||options.climate.height<=0||
       int64_t(options.climate.width)*options.climate.height>snowpackMaxCells))
        throw std::invalid_argument("invalid PHYSIS snowpack config or grid budget");
    if (options.floodMode != FloodMode::LocalShallow &&
        options.floodMode != FloodMode::ExternalAuthority)
        throw std::invalid_argument("invalid PHYSIS flood authority");
    if (options.externalSnowIce && options.enableSnowpack)
        throw std::invalid_argument("PHYSIS snowIce external excludes the snowpack model");
    if (options.enableNatureStress &&
        (!options.enableForces || !options.enableNatureContacts))
        throw std::invalid_argument(
            "PHYSIS nature stress requires forces and nature contacts");
    if (options.scourCellMeters < 1 || options.scourCellMeters > 64)
        throw std::invalid_argument("PHYSIS scourCellMeters must be 1..64");
    if (options.streamingChunkCells != 0 &&
        (options.streamingChunkCells < 4 || options.streamingChunkCells > 1024))
        throw std::invalid_argument("PHYSIS streaming chunkCells must be 4..1024");
    if (!options.anchors.empty() && options.streamingChunkCells == 0)
        throw std::invalid_argument("PHYSIS anchors require streaming");
    if (options.enableFractureOutbox && !options.enableNatureStress)
        throw std::invalid_argument(
            "PHYSIS fracture outbox requires nature stress");
    // Universal one-line native project integration. Never call in render code.
    // Install during GameModule::setup; SimSnapshot and file saves use the same
    // authoritative World. The host controls the order of systems it registers.
    initialize(simulation.world(), options.climate);
    if(options.enableSnowpack)initializeSnowpack(simulation.world(),snowConfig);
    if(options.externalSnowIce)simulation.world().setResource<SurfaceAuthority>(SurfaceAuthority{true});
    if (options.enableDisasters)
        initializeDisasters(simulation.world(), options.disasters);
    registerPersistence(simulation, options.enableDisasters,
                        options.enableWindZones, options.enableGravityFields,
                        options.enableStorms, options.enableForces,
                        options.enableNatureContacts, options.enableNatureStress,
                        options.enableFractureOutbox, options.enableTornadoes);
    if(options.enableSnowpack)registerSnowpackPersistence(simulation,snowConfig);
    if (options.enableTornadoes) {
        simulation.world().setResource<TornadoDebrisField>(TornadoDebrisField{});
        simulation.world().setResource<TornadoEmberField>(TornadoEmberField{});
        GroundScourField scour;
        scour.cellMeters = options.scourCellMeters;
        simulation.world().setResource<GroundScourField>(std::move(scour));
    }
    if (options.streamingChunkCells != 0) {
        enableStreaming(simulation.world(), options.streamingChunkCells);
        for (const auto& anchor : options.anchors)
            (void)addActivityAnchor(simulation.world(), anchor.position, anchor.radiusMeters);
        simulation.registerPersistentResource<ActiveChunks>("physis.active_chunks", 1);
        simulation.registerPersistentComponent<ActivityAnchor>("physis.activity_anchor", 1);
        // Before the climate pass, so the whole tick sees one mask.
        simulation.addSystem(SystemAccess::named("physis.streaming")
            .read<ActivityAnchor>()
            .readResource<State>()
            .writeResource<ActiveChunks>(), [](Simulation& sim) {
            updateActiveChunks(sim.world());
        });
    }
    std::shared_ptr<WorkerPool> lanes;
    if (options.workerThreads != 1)
        lanes = std::make_shared<WorkerPool>(cellWorkerCount(options.workerThreads));
    auto environmentAccess = SystemAccess::named("physis.environment")
        .read<Cell, ClimateZone, SurfaceMaterial>()
        .write<WeatherFront, Atmosphere, Surface>()
        .readResource<ActiveChunks, SurfaceAuthority>()
        .writeResource<State>();
    // advanceSurface probes for optional snow even in a dry project.
    if (options.enableSnowpack) environmentAccess.write<SnowpackLayer>().writeResource<SnowpackState>();
    else environmentAccess.readResource<SnowpackState>();
    if (options.enableStorms || options.enableTornadoes) environmentAccess.write<StormEvent>();
    if (options.enableDisasters) environmentAccess.read<QuakeEvent>().write<HazardCell>().writeResource<DisasterState>();
    simulation.addSystem(std::move(environmentAccess),
        [hazards=options.enableDisasters,
         storms=options.enableStorms || options.enableTornadoes,
         flood=options.floodMode, lanes](Simulation& sim) {
            ScopedCellExecutor parallel(lanes.get());
            if (storms && hazards) advanceEnvironmentWithStormsAndDisasters(sim.world(), flood);
            else if (storms) advanceEnvironmentWithStorms(sim.world());
            else if (hazards) advanceEnvironmentWithDisasters(sim.world(), flood);
            else advanceEnvironment(sim.world());
        });
    // Tornado life/path/effects after the climate tick moved storm tracks and
    // before forces sample the wind, so every later pass sees one vortex.
    if (options.enableTornadoes) {
        auto tornadoAccess = SystemAccess::named("physis.tornadoes")
            .read<Cell, Atmosphere, WindZone, WindShelter, GravityField>()
            .write<TornadoTrack, StormEvent, TornadoNature, HazardCell, NatureCarriable, Transform>()
            .readResource<State, DisasterState, GravitySettings>()
            .writeResource<GroundScourField, TornadoDebrisField, TornadoEmberField>()
            .hasOrderedEffects();
        if (const auto* host = simulation.world().resourceConst<TornadoHookAccess>())
            tornadoAccess.include(host->access);
        simulation.addSystem(std::move(tornadoAccess), [](Simulation& sim) {
            TornadoHooks hooks;
            hooks.secondsPerTick = Real::fromRatio(1, std::max<std::int64_t>(1, sim.tickRate()));
            hooks.user = &sim;
            hooks.damage = [](void* user, Entity target, Real amount, Entity source) {
                auto& s = *static_cast<Simulation*>(user);
                s.module().environmentDamage(s, target, amount, source);
            };
            hooks.waterDepth = [](void* user, Real x, Real z) {
                auto& s = *static_cast<Simulation*>(user);
                return s.module().environmentWaterDepth(s, x, z);
            };
            (void)advanceTornadoes(sim.world(), hooks);
        });
    }
    // Optional published ECS force output; this does NOT integrate motion.
    if (options.enableForces)
        simulation.addSystem(SystemAccess::named("physis.forces")
            .read<ForceReceiver, Atmosphere, WindZone, WindShelter, StormEvent, GravityField>()
            .write<ForceOutput>()
            .readResource<State, GravitySettings>(), [](Simulation& sim) {
            advanceForces(sim.world());
        });
    // The host creates NatureProbe + NatureContact on interested entities.
    // This runs only after the authoritative PHYSIS climate update and
    // deliberately does not integrate movement or modify water bodies.
    if (options.enableNatureContacts)
        simulation.addSystem(SystemAccess::named("physis.nature_contacts")
            .read<NatureProbeComponent, Cell, Atmosphere, Surface, SurfaceMaterial, HazardCell, WindZone, WindShelter, StormEvent, GravityField>()
            .write<NatureContactComponent>()
            .readResource<State, GravitySettings>(), [](Simulation& sim) {
            advanceNatureContacts(sim.world(), sim.tick());
        });
    // Damage/fracture policy reads force + nature contact snapshots after
    // their barriers; host/Box3D/TerraWeave own the actual consequences.
    if (options.enableNatureStress)
        simulation.addSystem(SystemAccess::named("physis.nature_stress")
            .read<NatureStressReceiverComponent, ForceOutput, ForceReceiver, NatureContactComponent, NatureProbeComponent>()
            .write<NatureStressOutputComponent>()
            .readResource<State>(), [](Simulation& sim) {
            advanceNatureStress(sim.world());
        });
    // Persist pending fracture signals until the authoritative game/physics
    // host has durably staged its own reaction and explicitly acknowledges.
    if (options.enableFractureOutbox)
        simulation.addSystem(SystemAccess::named("physis.fracture_outbox")
            .read<NatureStressOutputComponent>()
            .write<NatureFractureOutboxComponent>()
            .readResource<State>(), [](Simulation& sim) {
            advanceNatureFractureOutbox(sim.world());
        });
}

struct PresentationCell {
    Cell cell{};
    EnvironmentalResponse environment{};
    HazardCell hazards{};
    bool hasHazards = false;
};

// View / editor / audio / physics adapters supply their own sink. No handles
// enter the ECS; presentation reads immutable copies after a committed tick.
template<class Sink>
inline void forEachPresentationCell(const World& world, Sink&& sink) {
    const auto* state = world.resourceConst<State>();
    if (!state) return;
    for (const Entity entity : state->cells) {
        const auto* coord = world.tryGetConst<Cell>(entity);
        if (!coord) continue;
        PresentationCell result;
        result.cell = *coord;
        if (!environmentAt(world, coord->x, coord->z, result.environment)) continue;
        if (const auto* hazard = world.tryGetConst<HazardCell>(entity)) {
            result.hazards = *hazard;
            result.hasHazards = true;
        }
        sink(result);
    }
}

} // namespace aiverse::physis
