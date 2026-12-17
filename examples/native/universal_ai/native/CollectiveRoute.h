#pragma once
#include "WaypointModule.h"
#include "engine/game/GameCore.h"
#include <aiverselib/BehaviorLivingWorldEcs.h>
#include <aiverselib/BehaviorData.h>
#include <aiverselib/BehaviorGameOrders.h>
#include <array>
#include <vector>

namespace ai_waypoint_demo {
using namespace aiverse;
using namespace aiverse::lib;
namespace g=aiverse::game;
struct Binding {
    Entity actor{};
    std::uint8_t owner{};
    std::uint32_t definition{};
    std::array<Vec3,2> points{};
    bool learned{};
    std::optional<AiAuthoredLivingProfile> profile{};
};
struct CollectiveRoute {
    Entity group{kNullEntity},observer{kNullEntity};
    world::SimulationLodConfig lod;
    std::vector<Binding> members;
};
inline bool grouped(const CollectiveRoute& route,const Binding& b){
    return route.group!=kNullEntity&&!b.learned;
}
inline const Binding* assignedLane(const Simulation& sim,const CollectiveRoute& route,Entity actor){
    const auto plan=readAiGroupPlan(sim,actor);
    if(!plan||plan->goal!=1||plan->assignments.size()!=route.members.size())return nullptr;
    for(const auto& row:plan->assignments)
        if(row.member==actor.packed()&&row.task&&row.task<=route.members.size())
            return &route.members[static_cast<std::size_t>(row.task-1)];
    return nullptr;
}
inline bool firstArrivalsComplete(const Simulation& sim,const CollectiveRoute& route){
    for(const auto& b:route.members){
        const auto* p=sim.world().tryGetConst<RouteProgress>(b.actor);
        if(!p||p->progress.visited<1)return false;
    }
    return true;
}
inline std::optional<std::uint64_t> observerDistance(const World& w,Entity actor,Entity observer){
    const auto* a=w.tryGetConst<Transform>(actor);
    const auto* b=w.tryGetConst<Transform>(observer);
    if(!a||!b)return {};
    const auto d=[](Real a,Real b){
        const auto x=a.floorInt(),y=b.floorInt();
        return x>=y?std::uint64_t(x)-std::uint64_t(y):std::uint64_t(y)-std::uint64_t(x);
    };
    return std::max(d(a->pos.x,b->pos.x),d(a->pos.z,b->pos.z));
}
inline void prepareCollective(g::GameCore& game,Simulation& sim,const CollectiveRoute& route){
    if(route.group==kNullEntity)return;
    auto& w=sim.world();const World& read=w;
    const auto* plan=read.tryGetConst<AiGroupPlanComponent>(route.group);
    const auto* participant=read.tryGetConst<AiBudgetParticipant>(route.group);
    if(plan&&participant&&participant->sampleTick==sim.tick()&&!plan->plan.active){
        std::vector<AiGroupRole> roles;
        std::vector<AiGroupMember> members;
        for(std::size_t i=0;i<route.members.size();++i)roles.push_back({i+1,100});
        for(std::size_t i=0;i<route.members.size();++i){
            const auto& b=route.members[i];
            const auto* p=read.tryGetConst<AiPersonalityComponent>(b.actor);
            const auto* u=read.tryGetConst<g::Unit>(b.actor);
            const auto* progress=read.tryGetConst<RouteProgress>(b.actor);
            if(!p||!u||!progress||progress->progress.visited||progress->accepted||
                !aiGameOrderActor(game,sim,b.actor,b.owner))return;
            AiGroupMember m;m.id=b.actor.packed();m.leaderEligible=true;
            m.leadership=static_cast<std::int16_t>(p->personality.traits[static_cast<std::size_t>(AiTrait::Discipline)]);
            const auto* state=read.resourceConst<g::GameState>();
            if(!state)return;
            const auto& grid=state->grid;
            for(std::size_t k=0;k<route.members.size();++k){
                const auto& lane=route.members[k];
                if(grid.passableAt(lane.points[0],game.rules().types[u->type].pathLayer)&&
                   grid.passableAt(lane.points[1],game.rules().types[u->type].pathLayer)){
                    m.eligibleRoles|=std::uint32_t{1}<<k;
                    // Project-local distinct preferences prove role affects destination.
                    m.suitability[k]=(k==route.members.size()-1-i)?1000:0;
                }
            }
            members.push_back(m);
        }
        (void)updateAiGroupPlan(sim,route.group,plan->plan.revision,1,1000000,members,roles,50,256,
            [&](Entity id,std::uint64_t goal,auto ms,auto rs,std::uint32_t budget){
                return id==route.group&&goal==1&&ms.size()==route.members.size()&&
                    rs.size()==route.members.size()&&budget==256;
            });
    }
    const bool ready=firstArrivalsComplete(sim,route);
    for(const auto& b:route.members){
        const auto* p=read.tryGetConst<RouteProgress>(b.actor);
        const auto* input=read.tryGetConst<AiPlanningInputComponent>(b.actor);
        if(!p||!input||input->sampleTick!=sim.tick()||p->progress.visited>=2)continue;
        if(!assignedLane(sim,route,b.actor)||(p->progress.visited==1&&!ready)){
            if(auto* out=w.tryGet<AiPlanningInputComponent>(b.actor))out->sampleTick=UINT32_MAX;
            continue;
        }
        AiMotivationGoal first;first.id=1;first.eligible=p->progress.visited==0;
        first.traitWeights[static_cast<std::size_t>(AiTrait::Caution)]=400;
        AiMotivationGoal full;full.id=2;full.eligible=true;
        full.traitWeights[static_cast<std::size_t>(AiTrait::Ambition)]=400;
        full.memoryTopic=1;full.memoryWeight=100;
        const std::array goals{first,full};
        (void)bindAiMotivationToPlanning(sim,b.actor,goals,256,
            [&](std::uint32_t id)->std::optional<AiMotivatedPlanBinding>{
                if(id==1&&p->progress.visited==0)return AiMotivatedPlanBinding{b.definition,{1,0}};
                if(id==2)return AiMotivatedPlanBinding{b.definition,{3,0}};
                return {};
            });
    }
}
} // namespace ai_waypoint_demo
