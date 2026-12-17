#pragma once
// Explicit native Simulation installation. The existing surface and weather
// owners provide read-only data at the fixed-tick barrier; no second climate
// simulation, no automatic map opt-in and no renderer-dependent state.
#include "PhysisPlanetSnowBridge.h"
#include "../physis/PhysisIntegration.h"
#include <functional>
#include <memory>

namespace aiverse::physis {
inline void io(Archive& a,AreaSnowColumn& c) {
    a(c.areaCm2,c.water,c.bulk,c.snowfallCarry,c.meltCarry,c.compactCarry,c.driftCarry,
      c.accepted,c.rejected,c.melted);
}
inline void io(Archive& a,PlanetSnowKey& k){a(k.bodyId,k.face,k.x,k.y);}
inline void io(Archive& a,PlanetSnowCell& c){a(c.key,c.referenceRadius,c.faceSize,c.column);}
inline void io(Archive& a,PlanetSnowpackState& s){a(s.config,s.lastTick,s.totalAreaCm2,s.cellCount);}

using PlanetSnowSurfaceProvider=std::function<std::shared_ptr<const game::Surface>(const World&)>;
using PlanetSnowWeatherProvider=std::function<bool(const World&,const PlanetSnowSite&,
                                                     uint64_t,PlanetSnowWeather&)>;

// Call in GameModule::setup AFTER the canonical surface and PHYSIS weather
// producer are installed. The providers are immutable native configuration,
// not serialized callbacks. A restored session uses the same authored
// sparse set and settings. The weather source must be deterministic and
// complete for every admitted cell and completed tick.
inline void installPlanetSnowpack(Simulation& sim,std::vector<PlanetSnowSeed> seeds,
                                  SnowpackConfig config,PlanetSnowSurfaceProvider surfaceProvider,
                                  PlanetSnowWeatherProvider weatherProvider, SystemAccess providerAccess = {}) {
    if(sim.tick()!=0||!surfaceProvider||!weatherProvider)
        throw std::invalid_argument("PHYSIS planet snowpack requires setup and explicit surface/weather owners");
    config.tickRate=sim.tickRate();
    const auto surface=surfaceProvider(sim.world());
    if(!surface||!initializePlanetSnowpack(sim.world(),*surface,seeds,config))
        throw std::invalid_argument("PHYSIS invalid planet snowpack coverage or topology");
    std::vector<PlanetSnowKey> keys;keys.reserve(seeds.size());
    for(const auto& seed:seeds)keys.push_back(seed.key);
    std::sort(keys.begin(),keys.end(),planetSnowLess);
    sim.registerPersistentComponent<PlanetSnowCell>("physis.planet_snow_cell",1);
    sim.registerPersistentResource<PlanetSnowpackState>("physis.planet_snowpack_state",1);
    sim.addPersistentLoadValidator("physis.planet_snowpack.consistency",
        [config,keys,surfaceProvider](const World& world,std::string& error){
            const auto* state=world.resourceConst<PlanetSnowpackState>();
            const auto s=surfaceProvider(world);
            std::vector<planet_snow_detail::Work> work;
            const auto fail=[&](){error="PHYSIS planetary snowpack coverage, area or config inconsistent";return false;};
            if(!state||!s||state->config!=config||
               !planet_snow_detail::collect(world,*s,*state,work,true)||work.size()!=keys.size())return fail();
            for(size_t i=0;i<keys.size();++i)if(work[i].cell.key!=keys[i])return fail();
            return true;
        });
    sim.addSystem(SystemAccess::named("physis.planet_snowpack")
        .read<Surface>()
        .write<PlanetSnowCell>()
        .readResource<SnowpackState>()
        .writeResource<PlanetSnowpackState>()
        .include(providerAccess),[surfaceProvider,weatherProvider](Simulation& running){
        const auto s=surfaceProvider(running.world());
        // Simulation::step increments its tick AFTER registered systems.
        const uint64_t completed=uint64_t(running.tick())+1;
        if(!s||!advancePlanetSnowpack(running.world(),*s,completed,weatherProvider))
            throw std::logic_error("PHYSIS planet snowpack rejected incomplete or invalid fixed-tick input");
    });
}
} // namespace aiverse::physis
