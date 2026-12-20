// Native host bridge: only issue normal movement orders. GameCore alone
// owns Transform, Mobile route, slope speed, separation and projection.
#pragma once
#include "CrowdSurfaceSlots.h"
#include "SurfaceGravitySupport.h"
#include "engine/game/GameCore.h"

namespace aiverse::lib::worldprocess {
inline bool surfaceCrowdEligible(const game::GameCore& host,const World& read,Entity e){
    const auto* unit=read.tryGetConst<game::Unit>(e);
    if(!unit||unit->hp <= Real{}||unit->type>=host.rules().types.size()||
       (unit->flags&(game::kUnitOffMap|game::kUnitInTransit|game::kUnitPossessed|
                    game::kUnitHold|game::kUnitUnderConstruction|game::kUnitFollower|game::kUnitDisabled))||
       read.has<game::Transit>(e)||!read.has<game::Mobile>(e)||
       !read.has<game::Orders>(e))return false;
    const auto& type=host.rules().types[unit->type];
    return type.speed > Real{}&&!(type.layer&(game::kLayerAir|game::kLayerOrbit));
}
// Run after GameCore movement. Orders are consumed at the next owner tick;
// never overwrite player/AI commands, current paths or combat targets.
// Legacy Agent x/z/speed/radius are not a second position/motion authority.
inline bool advanceGameCoreSurfaceCrowd(game::GameCore& host,Simulation& sim,bool gravitySupport=false){
    const auto* state=sim.world().resourceConst<game::GameState>();
    const auto* surface=state?state->grid.surf.get():nullptr;
    if(!surface)return false;
    auto& world=sim.world();
    const World& read=world;
    const auto& grid=state->grid;
    const auto supported=[&](Vec3 position){
        if(!gravitySupport)return true;
        const auto sample=samplePlanetGravitySupport(read,*surface,position);
        return sample&&sample->supported();
    };
    auto plan=crowd::planSurfaceSlots(read,*surface,sim.tick(),
        [&](Entity e){
            if(!surfaceCrowdEligible(host,read,e))return false;
            if(!gravitySupport)return true;
            const auto* tr=read.tryGetConst<Transform>(e);
            return tr&&supported(tr->pos);
        },
        [&](Entity e,const SurfaceFrame& frame){
            const auto* unit=read.tryGetConst<game::Unit>(e);
            const auto& type=host.rules().types[unit->type];
            return grid.passableAt(frame.origin,type.pathLayer)&&supported(frame.origin);
        });
    if(!plan)return false;
    std::vector<crowd::SurfaceSlotIntent> orders;
    for(const auto& intent:plan->intents){
        const auto* mobile=read.tryGetConst<game::Mobile>(intent.agent);
        const auto* queue=read.tryGetConst<game::Orders>(intent.agent);
        const auto* tr=read.tryGetConst<Transform>(intent.agent);
        const auto* combat=read.tryGetConst<game::Combat>(intent.agent);
        if(!mobile||!queue||!tr||mobile->moving||!queue->queue.empty()||
           (combat&&read.alive(combat->target)))continue;
        // The existing Move order uses a minimum goal radius of 0.7 units
        // for one mover. Match that tolerance to avoid repeat arrival orders.
        if(surface->groundDist(tr->pos,intent.target)<=Real::fromRatio(7,10))continue;
        // Failed or blocked routes can be retried, but do not launch an
        // expensive path request every tick for a still-reserved slot.
        const auto* previous=read.tryGetConst<crowd::Agent>(intent.agent);
        if(previous&&previous->allocated==intent.slot&&
           sim.tick()%16!=intent.agent.packed()%16)continue;
        orders.push_back(intent);
    }
    if(!crowd::commitSurfaceSlots(world,*plan))return false;
    for(const auto& intent:orders){
        game::Order order;
        order.type=game::OrderType::Move;order.point=intent.target;order.param=1;
        host.issue(sim,intent.agent,order,true);
    }
    return true;
}
inline void installGameCoreSurfaceCrowd(Simulation& sim){
    crowd::registerPersistence(sim);
    sim.addSystem(SystemAccess::named("crowd.surface_slots")
        .read<crowd::Slot, crowd::Preference, Transform, game::Unit, game::Mobile, game::Combat, game::Transit>()
        .write<crowd::Agent, game::Orders>()
        .readResource<game::GameState>().stage("crowd.surface"), [](Simulation& current){
        auto* host=current.module().getIf<game::GameCore>();
        if(host)(void)advanceGameCoreSurfaceCrowd(*host,current);
    });
}
// Choose instead of the legacy planetary installer. Existing routes and
// player/AI orders are never canceled here; only CROWD reservations and
// newly issued idle-agent Move orders are gravity-aware.
inline void installGameCoreGravitySurfaceCrowd(Simulation& sim){
    crowd::registerPersistence(sim);
    sim.addSystem(SystemAccess::named("crowd.surface_slots")
        .read<crowd::Slot, crowd::Preference, Transform, game::Unit, game::Mobile, game::Combat, game::Transit, physis::GravityField>()
        .write<crowd::Agent, game::Orders>()
        .readResource<game::GameState, physis::GravitySettings>().stage("crowd.surface"), [](Simulation& current){
        auto* host=current.module().getIf<game::GameCore>();
        if(host)(void)advanceGameCoreSurfaceCrowd(*host,current,true);
    });
}
} // namespace aiverse::lib::worldprocess
