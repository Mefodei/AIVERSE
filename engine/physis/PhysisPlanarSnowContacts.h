#pragma once
#include "Physis.h"
#include "PhysisSnowContactIntegration.h"

namespace aiverse::physis {
inline uint64_t planarSnowContactArea(const State& state)noexcept{
    if(state.settings.cellSizeMeters<=0)return 0;
    const auto cm=uint64_t(state.settings.cellSizeMeters)*100;
    return cm>snowMaxAreaCm2/cm?0:cm*cm;
}
inline bool planarSnowContactTick(const World& world,uint64_t tick)noexcept{
    const auto* climate=world.resourceConst<State>();
    const auto* snow=world.resourceConst<SnowpackState>();
    return climate&&snow&&validSnowpackConfig(snow->config)&&
           climate->tick==tick&&snow->lastTick==tick;
}
inline bool readPlanarSnowContactColumn(const World& world,Entity entity,uint64_t tick,
                                       SnowContactColumnInput& out){
    if(!planarSnowContactTick(world,tick))return false;
    const auto* climate=world.resourceConst<State>();
    const auto* snow=world.resourceConst<SnowpackState>();
    const auto* layer=world.tryGetConst<SnowpackLayer>(entity);
    const auto* soil=world.tryGetConst<Surface>(entity);
    const auto* c=world.tryGetConst<Cell>(entity);
    const auto area=planarSnowContactArea(*climate);
    if(!area||!layer||!soil||!c||layer->lastTick>tick||
       climate->settings.width<=0||climate->settings.height<=0||
       uint64_t(climate->settings.width)*climate->settings.height!=climate->cells.size()||
       !validSnowLayer(soil->snowpack,*layer,snow->config))return false;
    const int64_t x=int64_t(c->x)-climate->settings.originX;
    const int64_t z=int64_t(c->z)-climate->settings.originZ;
    if(x<0||x>=climate->settings.width||z<0||z>=climate->settings.height)return false;
    const auto i=size_t(z)*size_t(climate->settings.width)+size_t(x);
    if(climate->cells[i]!=entity)return false;
    const bool active=cellSimulated(world.resourceConst<ActiveChunks>(),climate->settings.width,i);
    if(active&&layer->lastTick!=tick)return false;
    SnowContactColumnInput value;
    value.bulk={area,uint64_t(q16(layer->depth))*area,
        uint64_t(q16(snowDepthFor(soil->snowpack,snow->config.packedDensityPermille)))*area};
    value.active=active;
    value.freshDepthRaw=active?uint32_t(q16(snowDepthFor(layer->snowfallAccepted,
                                             snow->config.freshDensityPermille))):0;
    out=value;return true;
}

// The actual contact producer owns the ground/snow contact test and the
// normal force. This locator only resolves a real world position to a
// fine PHYSIS cell bin; it does not infer a contact from actor position.
inline std::optional<SnowContactSite> locatePlanarSnowContact(const World& world,Vec3 point){
    const auto* state=world.resourceConst<SnowContactState>();
    const auto* climate=world.resourceConst<State>();
    if(!state||!climate||state->topology!=SnowContactTopology::Plane||
       !validSnowContactConfig(state->config)||!planarSnowContactArea(*climate)||
       climate->settings.width<=0||climate->settings.height<=0||
       uint64_t(climate->settings.width)*climate->settings.height!=climate->cells.size())return {};
    const int64_t step=int64_t(climate->settings.cellSizeMeters)*kQ16One;
    const auto index=[&](Real p){
        int64_t r=q16(p)%step;if(r<0)r+=step;
        return uint16_t(r*state->config.subdivisions/step);
    };
    const auto e=cellAtPosition(world,point);
    if(!world.alive(e)||!world.has<SnowpackLayer>(e))return {};
    return SnowContactSite{e,index(point.x),index(point.z)};
}

inline bool initializePlanarSnowContacts(World& world,SnowContactConfig config){
    const auto* climate=world.resourceConst<State>();
    const auto* snow=world.resourceConst<SnowpackState>();
    if(!climate||!snow||!planarSnowContactTick(world,0)||
       world.resourceConst<SnowContactState>()||!validSnowContactConfig(config)||
       config.tickRate!=snow->config.tickRate||
       planarSnowContactArea(*climate)<uint64_t(config.subdivisions)*config.subdivisions)return false;
    SnowContactState next;next.config=config;
    world.setResource<SnowContactState>(std::move(next));return true;
}
inline bool advancePlanarSnowContacts(World& world,uint64_t tick){
    const auto* state=world.resourceConst<SnowContactState>();
    const auto* snow=world.resourceConst<SnowpackState>();
    if(!state||!snow||state->config.tickRate!=snow->config.tickRate||
       !planarSnowContactTick(world,tick))return false;
    auto plan=planSnowContactTick(world,tick,SnowContactTopology::Plane,
        [&](Entity e,SnowContactColumnInput& input){return readPlanarSnowContactColumn(world,e,tick,input);});
    if(!plan)return false;
    World staged=world;
    staged.setAccessAudit(world.accessAudit());
    for(const auto& change:plan->columns){
        const auto depth=fromQ16(int64_t(change.bulk/change.area+(change.bulk%change.area!=0)));
        const auto* old=world.tryGetConst<SnowpackLayer>(change.column);
        const auto* surface=world.tryGetConst<Surface>(change.column);
        if(!old||!surface)return false;
        auto next=*old;next.depth=depth;
        if(!validSnowLayer(surface->snowpack,next,snow->config))return false;
        if(next.depth!=old->depth)staged.get<SnowpackLayer>(change.column)=next;
    }
    staged.setResource<SnowContactState>(std::move(plan->next));
    world=std::move(staged);return true;
}

// Install after the existing climate producer and the host's contact
// producer, before setup seals persistent schemas. No automatic producer
// or default installation; every active sample is stamped completed tick.
inline void installPlanarSnowContacts(Simulation& sim,SnowContactConfig config={}){
    config.tickRate=sim.tickRate();
    if(sim.tick()!=0||!initializePlanarSnowContacts(sim.world(),config))
        throw std::invalid_argument("PHYSIS invalid planar snow contact setup");
    registerSnowContactPersistence(sim,config,SnowContactTopology::Plane,
                                   planarSnowContactTick,readPlanarSnowContactColumn);
    sim.addSystem(SystemAccess::named("physis.snow_contacts")
        .read<SnowLoadContact, Cell, Surface>()
        .write<SnowpackLayer>()
        .readResource<State, SnowpackState, ActiveChunks>()
        .writeResource<SnowContactState>(),[](Simulation& running){
        if(!advancePlanarSnowContacts(running.world(),uint64_t(running.tick())+1))
            throw std::logic_error("PHYSIS planar snow contact batch rejected");
    });
}
} // namespace aiverse::physis
