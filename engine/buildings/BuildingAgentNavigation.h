#pragma once
// ECS route intent + execution for any AI-controlled native entity.
// Uses existing building room/nav route solver, common authoritative
// command queues and the project's collision-checked movement owner.
// No fake movement/teleport, game module, or new pathfinding algorithm.
#include "engine/buildings/BuildingWorldRuntime.h"
#include "engine/sim/Simulation.h"
#include <algorithm>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace aiverse::building {
enum class BuildingAgentPhase:uint8_t {
    Idle,ApproachEntrance,OpenEntrance,Enter,Plan,Walk,Stairs,
    ApproachLift,CallLift,BoardLift,SelectFloor,Riding,ExitLift,FinishExit,
    Arrived,Blocked
};
struct BuildingAgentRoute {
    uint64_t sceneId=0;
    std::string room,goal,entrance,nextRoom;
    BuildingAgentPhase phase=BuildingAgentPhase::Idle;
    std::vector<Vec3> path;
    uint32_t waypoint=0,sequence=0,nextRequestTick=0;
    uint64_t navRevision=0;
    uint32_t feature=0,fromFloor=0,toFloor=0;
    Vec3 approach{},board{},exit{};
    std::string error;
};
inline void io(Archive& a,BuildingAgentRoute& r){
    a(r.sceneId,r.room,r.goal,r.entrance,r.nextRoom,r.phase,r.path,
      r.waypoint,r.sequence,r.nextRequestTick,r.navRevision,r.feature,
      r.fromFloor,r.toFloor,r.approach,r.board,r.exit,r.error);
    if(r.phase>BuildingAgentPhase::Blocked||r.path.size()>4096||r.waypoint>r.path.size()||
       r.room.size()>128||r.goal.size()>128||r.entrance.size()>128||r.nextRoom.size()>128||
       r.error.size()>256||r.fromFloor>=8||r.toFloor>=8)a.fail();
}
enum class BuildingAgentMoveKind:uint8_t { Ground,Stair,LiftThreshold };
enum class BuildingAgentMoveResult:uint8_t { Moving,Reached,Blocked };
struct BuildingAgentMotor {
    // Issue a target to the real ECS movement system or run its bounded
    // swept motor. Reached is checked against actual Transform position.
    std::function<BuildingAgentMoveResult(Simulation&,Entity,Vec3,BuildingAgentMoveKind)> move;
    std::function<void(Simulation&,Entity)> stop;
};

enum class BuildingAuthoredAgentPhase:uint8_t {
    Approach,Wait,Enter,Ride,Exit,FinishExit,WalkGoal,Arrived,Blocked
};
struct BuildingAuthoredAgentRoute {
    uint64_t sceneId=0;
    uint32_t fromFloor=0,toFloor=0;
    Vec3 fromLanding{},cabinEntry{},toLanding{},goal{};
    BuildingAuthoredAgentPhase phase=BuildingAuthoredAgentPhase::Approach;
    std::vector<Vec3> path;
    uint32_t waypoint=0;
    uint64_t navRevision=0,epoch=0;
    world::Bounds crossingFrom{};
    Vec3 crossingTarget{};
    bool crossing=false;
    std::string error;
};
inline void io(Archive& ar,BuildingAuthoredAgentRoute& r){
    ar(r.sceneId,r.fromFloor,r.toFloor,r.fromLanding,r.cabinEntry,r.toLanding,r.goal,
       r.phase,r.path,r.waypoint,r.navRevision,r.epoch,r.crossingFrom.min,r.crossingFrom.max,
       r.crossingTarget,r.crossing,r.error);
    if(!r.sceneId||r.fromFloor>=8||r.toFloor>=8||r.fromFloor==r.toFloor||
       r.phase>BuildingAuthoredAgentPhase::Blocked||r.path.size()>4096||
       r.waypoint>r.path.size()||r.error.size()>256)ar.fail();
}

inline bool assignBuildingAgentGoal(World& ecs,Entity actor,uint64_t sceneId,
        std::string room,std::string goal,std::string entrance={}){
    if(!ecs.alive(actor)||ecs.has<BuildingAuthoredAgentRoute>(actor)||!sceneId||goal.empty()||goal.size()>128||room.size()>128||
       entrance.size()>128||(room.empty()&&entrance.empty()))return false;
    const auto* rider=ecs.tryGetConst<BuildingLiftPassenger>(actor);
    if(rider&&rider->attached)return false; // never cancel/replace in transit
    BuildingAgentRoute next;next.sceneId=sceneId;next.room=std::move(room);
    next.goal=std::move(goal);next.entrance=std::move(entrance);
    if(auto* old=ecs.tryGet<BuildingAgentRoute>(actor)){
        next.sequence=old->sequence;*old=std::move(next);
        old->phase=old->entrance.empty()?BuildingAgentPhase::Plan:BuildingAgentPhase::ApproachEntrance;
    }else{
        next.phase=next.entrance.empty()?BuildingAgentPhase::Plan:BuildingAgentPhase::ApproachEntrance;
        ecs.add<BuildingAgentRoute>(actor,std::move(next));
    }
    return true;
}
inline bool buildingAgentAt(const World& ecs,Entity e,Vec3 target){
    const auto* t=ecs.tryGetConst<Transform>(e);
    if(!t)return false;
    const auto delta=t->pos-target;
    const Real tolerance=Real::fromRatio(1,5);
    return fxAbs(delta.x)<=tolerance&&fxAbs(delta.z)<=tolerance&&
           fxAbs(delta.y)<=Real::fromRatio(3,10);
}

inline void advanceBuildingAgent(Simulation& sim,BuildingWorldRuntime& runtime,
                   Entity e,BuildingAgentRoute& route,const BuildingAgentMotor& motor){
    auto& ecs=sim.world();
    const auto* owner=ecs.tryGetConst<Owner>(e);
    const auto* transform=ecs.tryGetConst<Transform>(e);
    if(!owner||!owner->player||!transform)return;
    const uint8_t player=owner->player;
    const auto blocked=[&](const std::string& reason){
        route.error=reason.substr(0,256);route.phase=BuildingAgentPhase::Blocked;
        motor.stop(sim,e);
    };
    if(route.phase==BuildingAgentPhase::Idle||route.phase==BuildingAgentPhase::Arrived||
       route.phase==BuildingAgentPhase::Blocked)return;
    if(!runtime.ready()||runtime.status(route.sceneId)!=BuildingWorldRuntime::Status::Active){
        motor.stop(sim,e);return;
    }
    const auto move=[&](Vec3 target,BuildingAgentMoveKind kind){
        if(buildingAgentAt(ecs,e,target)){motor.stop(sim,e);return true;}
        const auto result=motor.move(sim,e,target,kind);
        if(result==BuildingAgentMoveResult::Blocked){blocked("Physical actor motor blocked");return false;}
        const bool reached=result==BuildingAgentMoveResult::Reached&&buildingAgentAt(ecs,e,target);
        if(reached)motor.stop(sim,e);
        return reached;
    };
    const auto request=[&](std::optional<Command> command){
        if(!command||sim.tick()<route.nextRequestTick)return;
        if(route.sequence==UINT32_MAX){blocked("AI command sequence exhausted");return;}
        command->seq=++route.sequence;
        route.nextRequestTick=sim.tick()>UINT32_MAX-10?UINT32_MAX:sim.tick()+10;
        (void)runtime.enqueueAgentCommand(std::move(*command));
    };
    const auto liftRequest=[&](uint32_t floor,BuildingLiftCommandKind kind){
        request(runtime.makeLiftCommand(route.sceneId,route.feature,floor,e,player,kind));
    };
    const auto isRider=[&](){
        const auto* p=ecs.tryGetConst<BuildingLiftPassenger>(e);
        return p&&p->attached&&p->sceneId==route.sceneId&&p->liftFeature==route.feature;
    };
    const auto pathTo=[&](Vec3 point){
        route.path.clear();route.waypoint=0;
        const auto* t=ecs.tryGetConst<Transform>(e);
        return t&&runtime.agentPath(route.sceneId,t->pos,point,route.path,route.navRevision)&&
               route.path.size()<=4096&&!route.path.empty();
    };
    const auto follow=[&](BuildingAgentMoveKind kind){
        if(route.waypoint>=route.path.size())return true;
        if(move(route.path[route.waypoint],kind))++route.waypoint;
        return route.waypoint>=route.path.size();
    };
    switch(route.phase){
      case BuildingAgentPhase::ApproachEntrance:{
        BuildingWorldRuntime::AgentEntrance door;
        if(!runtime.agentEntrance(route.sceneId,route.entrance,door)){blocked("Unknown entry socket");break;}
        route.approach=door.outside;route.board=door.inside;route.room=door.room;
        if(move(route.approach,BuildingAgentMoveKind::Ground)){
            motor.stop(sim,e);route.phase=BuildingAgentPhase::OpenEntrance;
        }
        break;
      }
      case BuildingAgentPhase::OpenEntrance:
        motor.stop(sim,e);
        if(runtime.canTraverse(route.sceneId,route.entrance))route.phase=BuildingAgentPhase::Enter;
        else request(runtime.makeCommand(route.sceneId,route.entrance,e,player,true));
        break;
      case BuildingAgentPhase::Enter:
        if(!runtime.canTraverse(route.sceneId,route.entrance)){
            route.phase=BuildingAgentPhase::OpenEntrance;break;
        }
        if(move(route.board,BuildingAgentMoveKind::LiftThreshold))route.phase=BuildingAgentPhase::Plan;
        break;
      case BuildingAgentPhase::Plan:{
        if(route.room==route.goal){motor.stop(sim,e);route.phase=BuildingAgentPhase::Arrived;break;}
        auto plan=runtime.route(route.sceneId,route.room,route.goal);
        if(!plan.reachable||plan.steps.empty()){
            // Door/lift graph may be changing. Keep this goal and retry
            // from the actual current room rather than teleporting.
            motor.stop(sim,e);route.error=plan.error.substr(0,256);break;
        }
        const auto& edge=plan.steps.front();route.nextRoom=edge.toRoom;
        route.error.clear();route.waypoint=0;route.navRevision=plan.navRevision;
        if(edge.action==BuildingRouteAction::RequestLift){
            BuildingWorldRuntime::AgentLiftAccess access;
            if(!runtime.agentLiftAccess(route.sceneId,edge,access)){blocked("Invalid lift route");break;}
            route.feature=access.feature;route.fromFloor=access.fromFloor;route.toFloor=access.toFloor;
            route.approach=access.approach;route.board=access.board;route.exit=access.exit;
            if(!pathTo(route.approach)){blocked("No native path to lift landing");break;}
            route.phase=BuildingAgentPhase::ApproachLift;
        }else if(edge.action==BuildingRouteAction::ClimbStairs){
            if(edge.corridor.size()<2||!edge.from||!pathTo(*edge.from)){
                blocked("No path to stair landing");break;
            }
            if(route.path.size()+edge.corridor.size()>4096){blocked("Stair waypoint budget");break;}
            // Both approach and tread motion use real motor clearance.
            route.path.insert(route.path.end(),edge.corridor.begin(),edge.corridor.end());
            route.phase=BuildingAgentPhase::Stairs;
        }else{
            if(!edge.to||!pathTo(*edge.to)){blocked("No actual corridor to destination room");break;}
            route.phase=BuildingAgentPhase::Walk;
        }
        break;
      }
      case BuildingAgentPhase::Walk:
      case BuildingAgentPhase::ApproachLift:
        if(runtime.agentNavRevision(route.sceneId)!=route.navRevision){
            route.phase=BuildingAgentPhase::Plan;motor.stop(sim,e);break;
        }
        if(follow(BuildingAgentMoveKind::Ground)){
            if(route.phase==BuildingAgentPhase::Walk){route.room=route.nextRoom;route.phase=BuildingAgentPhase::Plan;}
            else{route.phase=BuildingAgentPhase::CallLift;motor.stop(sim,e);}
        }
        break;
      case BuildingAgentPhase::Stairs:
        // Authored tread path remains geometric; the real sweep rechecks
        // each step even when an unrelated lift changes the nav revision.
        if(follow(BuildingAgentMoveKind::Stair)){route.room=route.nextRoom;route.phase=BuildingAgentPhase::Plan;}
        break;
      case BuildingAgentPhase::CallLift:
        motor.stop(sim,e);
        if(runtime.canBoardLift(route.sceneId,route.feature,route.fromFloor))route.phase=BuildingAgentPhase::BoardLift;
        else liftRequest(route.fromFloor,BuildingLiftCommandKind::Call);
        break;
      case BuildingAgentPhase::BoardLift:
        if(isRider()){route.phase=BuildingAgentPhase::SelectFloor;motor.stop(sim,e);break;}
        if(!runtime.canBoardLift(route.sceneId,route.feature,route.fromFloor)){
            route.phase=BuildingAgentPhase::CallLift;break;
        }
        if(move(route.board,BuildingAgentMoveKind::LiftThreshold)){
            motor.stop(sim,e);liftRequest(route.fromFloor,BuildingLiftCommandKind::Board);
        }
        break;
      case BuildingAgentPhase::SelectFloor:
        if(!isRider()){blocked("Lost lift passenger binding");break;}
        motor.stop(sim,e);
        liftRequest(route.toFloor,BuildingLiftCommandKind::SelectFloor);
        route.phase=BuildingAgentPhase::Riding;break;
      case BuildingAgentPhase::Riding:
        motor.stop(sim,e);
        if(!isRider()){blocked("Lost lift passenger binding");break;}
        if(runtime.canBoardLift(route.sceneId,route.feature,route.toFloor))route.phase=BuildingAgentPhase::ExitLift;
        else if(runtime.canBoardLift(route.sceneId,route.feature,route.fromFloor))
            liftRequest(route.toFloor,BuildingLiftCommandKind::SelectFloor);
        break;
      case BuildingAgentPhase::ExitLift:
        if(!runtime.canBoardLift(route.sceneId,route.feature,route.toFloor)){
            motor.stop(sim,e);break;
        }
        if(move(route.exit,BuildingAgentMoveKind::LiftThreshold)){
            motor.stop(sim,e);route.phase=BuildingAgentPhase::FinishExit;
        }
        break;
      case BuildingAgentPhase::FinishExit:
        motor.stop(sim,e);
        if(isRider())liftRequest(route.toFloor,BuildingLiftCommandKind::Exit);
        else{route.room=route.nextRoom;route.phase=BuildingAgentPhase::Plan;}
        break;
      default:break;
    }
}

// Imported lift action adapter for the SAME BuildingAgentMotor. Explicit
// landing and cabin targets are authored by the existing navigation owner.
// No synthetic room graph, new motor, or direct Transform writes.
// Single live collider lease for the current supported-landing exit API.
using BuildingAuthoredExitLease=std::function<std::optional<std::pair<uint32_t,uint64_t>>(Simulation&,Entity)>;

// Explicitly release a completed or safely cancelled intent. A threshold
// crossing or attached rider may never be abandoned by changing its goal.
inline bool clearAuthoredBuildingAgentGoal(World& ecs,BuildingWorldRuntime& rt,Entity actor){
    if(!ecs.alive(actor)||!rt.ready())return false;
    const auto* route=ecs.tryGetConst<BuildingAuthoredAgentRoute>(actor);
    if(!route||route->crossing||rt.authoredActorRiding(route->sceneId,actor))return false;
    if(rt.hasAuthoredTrip(route->sceneId,actor)&&
       !rt.cancelAuthoredTrip(route->sceneId,actor))return false;
    ecs.remove<BuildingAuthoredAgentRoute>(actor);return true;
}
inline bool assignAuthoredBuildingAgentGoal(World& ecs,BuildingWorldRuntime& rt,Entity actor,
        uint64_t scene,uint32_t from,uint32_t to,Vec3 landing,Vec3 cabin,Vec3 exit,Vec3 goal){
    if(!ecs.alive(actor)||ecs.has<BuildingAuthoredAgentRoute>(actor)||
       ecs.has<BuildingAgentRoute>(actor))return false;
    const auto* t=ecs.tryGetConst<Transform>(actor);
    const auto* rider=ecs.tryGetConst<BuildingLiftPassenger>(actor);
    if(!t||(rider&&rider->attached))return false;
    BuildingWorldRuntime::AuthoredTripPlan plan;
    if(!rt.planAuthoredTrip(scene,from,to,t->pos,landing,exit,goal,plan)||
       plan.walkToLanding.empty()||plan.walkToLanding.size()>4096)return false;
    BuildingAuthoredAgentRoute r;
    r.sceneId=scene;r.fromFloor=from;r.toFloor=to;
    r.fromLanding=landing;r.cabinEntry=cabin;r.toLanding=exit;r.goal=goal;
    r.path=std::move(plan.walkToLanding);r.navRevision=plan.navRevision;r.epoch=rt.commandEpoch();
    ecs.add<BuildingAuthoredAgentRoute>(actor,std::move(r));return true;
}
inline void advanceAuthoredBuildingAgent(Simulation& sim,BuildingWorldRuntime& rt,Entity actor,
         BuildingAuthoredAgentRoute& r,const BuildingAgentMotor& motor,
         const BuildingAuthoredExitLease& lease){
    using Phase=BuildingAuthoredAgentPhase;
    using Trip=BuildingWorldRuntime::AuthoredTripPhase;
    auto& ecs=sim.world();
    if(!motor.move||!motor.stop||!lease||!ecs.alive(actor)||r.phase==Phase::Arrived||r.phase==Phase::Blocked)return;
    const auto stop=[&](){motor.stop(sim,actor);};
    const auto blocked=[&](const char* reason){r.phase=Phase::Blocked;r.error=reason;stop();};
    if(!rt.ready()||rt.status(r.sceneId)!=BuildingWorldRuntime::Status::Active){stop();return;}
    const auto riding=[&](){return rt.authoredActorRiding(r.sceneId,actor);};
    const auto position=[&]()->std::optional<Vec3>{
        const auto* t=ecs.tryGetConst<Transform>(actor);
        return t?std::optional<Vec3>(t->pos):std::nullopt;
    };
    const auto at=[&](Vec3 target){
        const auto p=position();const auto eps=Real::fromRatio(5,1000);
        return p&&fxAbs(p->x-target.x)<=eps&&fxAbs(p->y-target.y)<=eps&&fxAbs(p->z-target.z)<=eps;
    };
    const auto move=[&](Vec3 target,BuildingAgentMoveKind kind){
        if(at(target)){stop();return true;}
        if(motor.move(sim,actor,target,kind)==BuildingAgentMoveResult::Blocked){
            // Do not cancel a reservation or drop a rider in a doorway.
            // Motor/owner may resolve the obstruction and retry.
            stop();return false;
        }
        if(at(target)){stop();return true;}
        return false;
    };
    const auto pathTo=[&](Vec3 target){
        const auto p=position();
        std::vector<Vec3> next;uint64_t revision=0;
        if(!p||!rt.agentPath(r.sceneId,*p,target,next,revision)||next.empty()||next.size()>4096)return false;
        r.path=std::move(next);r.waypoint=0;r.navRevision=revision;return true;
    };
    const auto follow=[&](Vec3 target){
        const auto revision=rt.agentNavRevision(r.sceneId);
        if(!revision){stop();return false;}
        if((r.path.empty()||r.navRevision!=revision)&&!pathTo(target)){stop();return false;}
        if(r.waypoint<r.path.size()&&move(r.path[r.waypoint],BuildingAgentMoveKind::Ground))++r.waypoint;
        return !r.path.empty()&&r.waypoint>=r.path.size()&&at(target);
    };
    const auto prepareCrossing=[&](Vec3 target,uint32_t floor,bool boarding){
        const auto p=position();const auto volume=rt.authoredActorBounds(r.sceneId,actor);
        if(!p||!volume)return false;
        target.y=p->y; // horizontal threshold traversal, preserve motor feet offset
        const auto valid=[&](Vec3 candidate){
            const auto d=candidate-*p;
            const world::Bounds to{volume->min+d,volume->max+d};
            return rt.validateAuthoredMotorPassage(r.sceneId,floor,*volume,to,boarding);
        };
        if(!valid(target)){
            // The motor may stop within its arrival tolerance. Preserve
            // the actual tangent coordinate for a straight normal-axis
            // crossing, not a diagonal or a snapped Transform. Larger
            // misalignments still require explicit motor repositioning.
            const auto epsilon=Real::fromRatio(5,1000);
            auto alongZ=target;alongZ.x=p->x;
            auto alongX=target;alongX.z=p->z;
            if(fxAbs(target.x-p->x)<=epsilon&&valid(alongZ))target=alongZ;
            else if(fxAbs(target.z-p->z)<=epsilon&&valid(alongX))target=alongX;
            else return false;
        }
        r.crossingFrom=*volume;r.crossingTarget=target;r.crossing=true;
        return true;
    };
    if(r.epoch!=rt.commandEpoch()){
        // Recovery discarded transient reservations. Do not lose a rider.
        // Partial threshold crossing cannot be safely resumed without a
        // motor-specific recovery decision; retain state and fail closed.
        if(r.crossing){
            // Preserve a reservation if the original source landing is
            // still open. Never issue another call to resolve a crossing.
            if(!riding()&&rt.authoredLandingReady(r.sceneId,r.fromFloor))
                (void)rt.enqueueAuthoredTrip(r.sceneId,actor,r.fromFloor,r.toFloor);
            blocked("Restore interrupted threshold traversal; motor reconciliation required");return;
        }
        r.epoch=rt.commandEpoch();r.path.clear();r.waypoint=0;r.navRevision=0;
        if(riding())r.phase=Phase::Ride;
        else if(r.phase==Phase::WalkGoal)r.phase=Phase::WalkGoal;
        else if(r.phase==Phase::Ride||r.phase==Phase::Exit||r.phase==Phase::FinishExit){
            blocked("Restored rider binding missing");return;
        }else r.phase=Phase::Approach;
    }
    switch(r.phase){
      case Phase::Approach:
        if(follow(r.fromLanding))r.phase=Phase::Wait;
        break;
      case Phase::Wait:{
        stop();
        const auto p=rt.authoredTripPhase(r.sceneId,actor);
        if(p==Trip::Unavailable){
            (void)rt.enqueueAuthoredTrip(r.sceneId,actor,r.fromFloor,r.toFloor);
        }else if(p==Trip::EnterCabin)r.phase=Phase::Enter;
        break;
      }
      case Phase::Enter:
        if(!rt.authoredLandingReady(r.sceneId,r.fromFloor)||
           rt.authoredTripPhase(r.sceneId,actor)!=Trip::EnterCabin){stop();break;}
        if(!r.crossing&&!prepareCrossing(r.cabinEntry,r.fromFloor,true)){stop();break;}
        if(move(r.crossingTarget,BuildingAgentMoveKind::LiftThreshold)&&
           rt.boardAuthoredLift(r.sceneId,actor)){
            r.crossing=false;r.phase=Phase::Ride;
        }
        break;
      case Phase::Ride:
        stop();
        if(!riding()){blocked("Lost authored rider binding");break;}
        if(rt.authoredLandingReady(r.sceneId,r.toFloor))r.phase=Phase::Exit;
        else if(rt.authoredLandingReady(r.sceneId,r.fromFloor))
            (void)rt.requestAuthoredLiftDestination(r.sceneId,actor,r.toFloor);
        break;
      case Phase::Exit:
        if(!riding()||!rt.authoredLandingReady(r.sceneId,r.toFloor)){stop();break;}
        if(!r.crossing&&!prepareCrossing(r.toLanding,r.toFloor,false)){stop();break;}
        if(move(r.crossingTarget,BuildingAgentMoveKind::LiftThreshold))r.phase=Phase::FinishExit;
        break;
      case Phase::FinishExit:{
        stop();
        if(!riding()){blocked("Missing rider before supported exit");break;}
        const auto live=lease(sim,actor);
        if(live&&rt.exitAuthoredLift(r.sceneId,actor,r.toFloor,r.crossingFrom,live->first,live->second)){
            r.crossing=false;r.phase=Phase::WalkGoal;
            r.path.clear();r.waypoint=0;r.navRevision=0;
        }
        break;
      }
      case Phase::WalkGoal:
        if(follow(r.goal)){stop();r.phase=Phase::Arrived;}
        break;
      default:break;
    }
}
inline bool installAuthoredBuildingAgentNavigation(Simulation& sim,
         std::weak_ptr<BuildingWorldRuntime> runtime,BuildingAgentMotor motor,
         BuildingAuthoredExitLease lease,size_t agentsPerTick=256, SystemAccess callbackAccess = {}){
    if(sim.setupComplete()||runtime.expired()||!motor.move||!motor.stop||!lease||
       !agentsPerTick||agentsPerTick>4096)return false;
    sim.registerPersistentComponent<BuildingAuthoredAgentRoute>("building.ai.authored-route",1);
    sim.addSystem(SystemAccess::named("building.ai.authored-routes")
        .write<BuildingAuthoredAgentRoute>().include(BuildingCirculationEcsScene<Transform>::advanceAccess())
        .writeResource<BuildingAuthoredLiftWorldCheckpoints>().changesStructure().include(callbackAccess),[runtime,motor=std::move(motor),lease=std::move(lease),agentsPerTick](Simulation& current){
        auto active=runtime.lock();if(!active)return;
        auto& ecs=current.world();
        std::vector<Entity> actors;
        ecs.eachExistingConst<BuildingAuthoredAgentRoute>([&](Entity e,const BuildingAuthoredAgentRoute& r){
            if(ecs.alive(e)&&r.phase!=BuildingAuthoredAgentPhase::Arrived&&r.phase!=BuildingAuthoredAgentPhase::Blocked)
                actors.push_back(e);
        });
        std::sort(actors.begin(),actors.end(),[](Entity a,Entity b){return a.packed()<b.packed();});
        if(actors.empty())return;
        const auto count=std::min(agentsPerTick,actors.size());
        const auto start=size_t((uint64_t(current.tick())*count)%actors.size());
        for(size_t i=0;i<count;++i){
            const auto actor=actors[(start+i)%actors.size()];
            if(auto* r=ecs.tryGet<BuildingAuthoredAgentRoute>(actor))
                advanceAuthoredBuildingAgent(current,*active,actor,*r,motor,lease);
        }
    });
    return true;
}

// Install once during GameModule::setup, before its existing locomotion
// and physical integration systems. The BuildingWorldRuntime fixed tick
// runs later, after the authoritative motion owner.
inline bool installBuildingAgentNavigation(Simulation& sim,
         std::weak_ptr<BuildingWorldRuntime> runtime,BuildingAgentMotor motor,
         size_t agentsPerTick=256, SystemAccess callbackAccess = {}){
    if(sim.setupComplete()||runtime.expired()||!motor.move||!motor.stop||!agentsPerTick)return false;
    sim.registerPersistentComponent<BuildingAgentRoute>("building.ai.route",1);
    sim.addSystem(SystemAccess::named("building.ai.routes")
        .read<Owner, Transform, BuildingLiftPassenger>().write<BuildingAgentRoute>()
        .hasOrderedEffects().include(callbackAccess),[runtime,motor=std::move(motor),agentsPerTick](Simulation& current){
        auto active=runtime.lock();if(!active)return;
        auto& ecs=current.world();
        std::vector<Entity> actors;
        ecs.eachExistingConst<BuildingAgentRoute>([&](Entity e,const BuildingAgentRoute& route){
            if(ecs.alive(e)&&route.phase!=BuildingAgentPhase::Idle&&
               route.phase!=BuildingAgentPhase::Arrived&&route.phase!=BuildingAgentPhase::Blocked)
                actors.push_back(e);
        });
        std::sort(actors.begin(),actors.end(),[](Entity a,Entity b){return a.packed()<b.packed();});
        if(actors.empty())return;
        const size_t budget=std::min(agentsPerTick,actors.size());
        const size_t start=size_t((uint64_t(current.tick())*budget)%actors.size());
        for(size_t i=0;i<budget;++i){
            const auto actor=actors[(start+i)%actors.size()];
            if(auto* route=ecs.tryGet<BuildingAgentRoute>(actor))
                advanceBuildingAgent(current,*active,actor,*route,motor);
        }
    });
    return true;
}
}
