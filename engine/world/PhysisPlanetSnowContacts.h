#pragma once
// Explicit body/face-aware contact adapter for the existing planet snow
// volume owner. No planar projection or second Surface/mass registry.
#include "PhysisPlanetSnowIntegration.h"
#include "../physis/PhysisSnowContactIntegration.h"

namespace aiverse::physis {
inline bool planetSnowContactTick(const World& world,uint64_t tick)noexcept{
    const auto* state=world.resourceConst<PlanetSnowpackState>();
    return state&&validSnowpackConfig(state->config)&&state->lastTick==tick&&
           !world.resourceConst<SnowpackState>();
}
inline bool readPlanetSnowContactColumn(const World& world,const game::Surface& surface,
                                       Entity entity,uint64_t tick,SnowContactColumnInput& out){
    if(!planetSnowContactTick(world,tick)||!planet_snow_detail::validSurface(surface))return false;
    const auto* state=world.resourceConst<PlanetSnowpackState>();
    const auto* cell=world.tryGetConst<PlanetSnowCell>(entity);
    int body=-1,global=-1;
    if(!cell||world.has<Surface>(entity)||!planet_snow_detail::resolve(surface,cell->key,body,global)||
       cell->referenceRadius!=surface.bodies[size_t(body)].radius||
       cell->faceSize!=surface.bodies[size_t(body)].faceSize||
       !validAreaSnowColumn(cell->column,state->config))return false;
    const auto& c=cell->column;
    SnowContactColumnInput value;
    value.bulk={c.areaCm2,c.bulk,snowBulkAtDensity(c.water,state->config.packedDensityPermille)};
    value.freshDepthRaw=uint32_t(snowBulkAtDensity(c.accepted,state->config.freshDensityPermille)/c.areaCm2);
    out=value;return true;
}
struct PlanetSnowContactLocation {
    SnowContactSite site{};
    // Local normalized coarse-cell coordinates in Q16; used by the
    // fine relief sampler, not by the planetary mass/terrain owner.
    uint32_t uRaw=0,vRaw=0;
};
// Host supplies the actual contact point in canonical simulation space,
// and its expected body ID. This is a locator, not a collision test.
inline std::optional<PlanetSnowContactLocation> locatePlanetSnowContact(
        const World& world,const game::Surface& surface,const std::string& bodyId,Vec3 point){
    const auto* contacts=world.resourceConst<SnowContactState>();
    const auto* state=world.resourceConst<PlanetSnowpackState>();
    if(!contacts||!state||contacts->topology!=SnowContactTopology::Planet||
       !validSnowContactConfig(contacts->config)||!planet_snow_detail::validSurface(surface)||
       state->cellCount>snowMaxAreaColumns||world.countExisting<PlanetSnowCell>()!=state->cellCount)return {};
    const int body=surface.findBody(bodyId);
    if(body<0)return {};
    const auto anchor=game::Surface::anchor(body);
    const auto limit=Real::fromInt(game::Surface::kBodySpacing/2);
    if(point.x<anchor.x-limit||point.x>=anchor.x+limit||
       point.y< -limit||point.y>limit||point.z< -limit||point.z>limit||
       point==anchor||!game::Surface::onSphere(point)||surface.bodyAt(point)!=body)return {};
    const auto& def=surface.bodies[size_t(body)];
    if(!def.hasSurface()||(def.kind!=game::BodyKind::Planet&&def.kind!=game::BodyKind::Moon))return {};
    int face=-1;Real a{},b{};
    surface.cubeOf(body).faceFromDir(point-anchor,face,a,b);
    const int x=int(std::clamp<int64_t>(a.floorInt(),0,def.faceSize-1));
    const int y=int(std::clamp<int64_t>(b.floorInt(),0,def.faceSize-1));
    PlanetSnowKey key{bodyId,face,x,y};
    int resolvedBody=-1,global=-1;
    if(!planet_snow_detail::resolve(surface,key,resolvedBody,global)||resolvedBody!=body||
       surface.cellAt(point)!=global)return {};
    Entity target=kNullEntity;bool duplicate=false;
    world.eachExistingConst<PlanetSnowCell>([&](Entity e,const PlanetSnowCell& c){
        if(!world.alive(e)||c.key!=key)return;
        if(target.valid())duplicate=true;else target=e;
    });
    SnowContactColumnInput column;
    if(duplicate||!target.valid()||!readPlanetSnowContactColumn(world,surface,target,state->lastTick,column))return {};
    const auto local=[](Real p,int i){return uint32_t(std::clamp<int64_t>(
        q16(p)-int64_t(i)*kQ16One,0,kQ16One));};
    const uint32_t u=local(a,x),v=local(b,y),n=contacts->config.subdivisions;
    return PlanetSnowContactLocation{{target,uint16_t(std::min(n-1,uint32_t(uint64_t(u)*n/kQ16One))),
                                           uint16_t(std::min(n-1,uint32_t(uint64_t(v)*n/kQ16One)))},u,v};
}
inline bool initializePlanetSnowContacts(World& world,const game::Surface& surface,SnowContactConfig config){
    const auto* snow=world.resourceConst<PlanetSnowpackState>();
    if(!snow||!planetSnowContactTick(world,0)||world.resourceConst<SnowContactState>()||
       !validSnowContactConfig(config)||config.tickRate!=snow->config.tickRate)return false;
    std::vector<planet_snow_detail::Work> work;
    if(!planet_snow_detail::collect(world,surface,*snow,work,true))return false;
    const uint64_t bins=uint64_t(config.subdivisions)*config.subdivisions;
    for(const auto& w:work)if(w.cell.column.areaCm2<bins)return false;
    SnowContactState next;next.config=config;next.topology=SnowContactTopology::Planet;
    world.setResource<SnowContactState>(std::move(next));return true;
}
inline bool advancePlanetSnowContacts(World& world,const game::Surface& surface,uint64_t tick){
    const auto* contacts=world.resourceConst<SnowContactState>();
    const auto* snow=world.resourceConst<PlanetSnowpackState>();
    if(!contacts||!snow||contacts->config.tickRate!=snow->config.tickRate||
       !planetSnowContactTick(world,tick)||!planet_snow_detail::validSurface(surface))return false;
    auto plan=planSnowContactTick(world,tick,SnowContactTopology::Planet,
        [&](Entity e,SnowContactColumnInput& value){return readPlanetSnowContactColumn(world,surface,e,tick,value);});
    if(!plan)return false;
    World staged=world;
    staged.setAccessAudit(world.accessAudit());
    for(const auto& change:plan->columns){
        const auto* old=world.tryGetConst<PlanetSnowCell>(change.column);
        if(!old)return false;
        auto next=*old;next.column.bulk=change.bulk;
        if(!validAreaSnowColumn(next.column,snow->config))return false;
        if(next.column.bulk!=old->column.bulk)staged.get<PlanetSnowCell>(change.column)=std::move(next);
    }
    staged.setResource<SnowContactState>(std::move(plan->next));
    world=std::move(staged);return true;
}
inline void installPlanetSnowContacts(Simulation& sim,PlanetSnowSurfaceProvider provider,SnowContactConfig config={}, SystemAccess providerAccess = {}){
    config.tickRate=sim.tickRate();
    const auto surface=provider?provider(sim.world()):nullptr;
    if(sim.tick()!=0||!surface||!initializePlanetSnowContacts(sim.world(),*surface,config))
        throw std::invalid_argument("PHYSIS invalid planet snow contact setup");
    registerSnowContactPersistence(sim,config,SnowContactTopology::Planet,planetSnowContactTick,
        [provider](const World& w,Entity e,uint64_t tick,SnowContactColumnInput& value){
            const auto s=provider(w);return s&&readPlanetSnowContactColumn(w,*s,e,tick,value);
        });
    // Install after weather/snow and real host contact producers.
    sim.addSystem(SystemAccess::named("physis.planet_snow_contacts")
        .read<SnowLoadContact, Surface>()
        .write<PlanetSnowCell>()
        .readResource<PlanetSnowpackState, SnowpackState>()
        .writeResource<SnowContactState>()
        .include(providerAccess),[provider](Simulation& running){
        const auto s=provider(running.world());
        if(!s||!advancePlanetSnowContacts(running.world(),*s,uint64_t(running.tick())+1))
            throw std::logic_error("PHYSIS planet snow contact batch rejected");
    });
}

// Read-only fine residual inside the canonical climate cell. Inset taper
// goes to zero at every parent edge, including spatial::CubeSphere seams. This is
// continuous but does NOT yet propagate a footprint across a seam or alter
// the coarse planet collision mesh. Use in a future fine material/mesh owner.
inline Real samplePlanetSnowTrackRelief(const World& world,const game::Surface& surface,
                                         const std::string& body,Vec3 point){
    const auto location=locatePlanetSnowContact(world,surface,body,point);
    const auto* state=world.resourceConst<SnowContactState>();
    const auto* snow=world.resourceConst<PlanetSnowpackState>();
    if(!location||!state||!snow||state->lastTick!=snow->lastTick)return {};
    const int64_t one=kQ16One,n=state->config.subdivisions;
    const int64_t gu=int64_t(location->uRaw)*n,gv=int64_t(location->vRaw)*n;
    const auto floor=[](int64_t x,int64_t d){return x/d-(x%d<0?1:0);};
    const int64_t x=floor(gu-one/2,one),y=floor(gv-one/2,one);
    const int64_t u=gu-one/2-x*one,v=gv-one/2-y*one;
    const auto at=[&](int64_t i,int64_t j)->int64_t{
        if(i<0||j<0||i>=n||j>=n)return 0;
        return snowTrackDepthRaw(*state,{location->site.column,uint16_t(i),uint16_t(j)});
    };
    const int64_t a=at(x,y)*(one-u)+at(x+1,y)*u;
    const int64_t b=at(x,y+1)*(one-u)+at(x+1,y+1)*u;
    const int64_t depth=(a*(one-v)+b*v+one*one/2)/(one*one);
    const int64_t taper=std::min({one,2*gu,2*gv,2*(n*one-gu),2*(n*one-gv)});
    return fromQ16(depth*taper/one);
}
} // namespace aiverse::physis
