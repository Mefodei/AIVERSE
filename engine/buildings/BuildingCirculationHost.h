#pragma once
// Game-facing owner of building room routes, lift controllers and off-mesh
// links. Navigation still uses the existing nav::Mesh. The scene/physics
// owner consumes lift movement commands and publishes transformed dynamic
// colliders and render instance poses in its normal update phase.
#include "engine/buildings/BuildingNavMeshBridge.h"
#include "engine/buildings/BuildingLiftAuthoredPose.h"
#include "engine/core/ECS.h"
#include <engine/toolkit/BuildingRouteExecutor.h>
#include <engine/toolkit/RuntimeBuildingGenerator.h>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace aiverse::building {
struct BuildingRiderDisplacement {
    uint64_t actorId=0; // existing game/ECS actor identifier, never a new entity
    uint32_t liftFeature=0;
    int64_t fromYmm=0,toYmm=0;
    uint64_t revision=0;
};
struct BuildingCirculationTick {
    std::vector<BuildingLiftEvent> events;
    std::vector<BuildingRiderDisplacement> riderMovements;
    std::vector<BuildingLiftPlatformMotion> platformMovements;
    uint64_t graphRevision=0;
};
struct BuildingCirculationCheckpoint {
    std::map<uint32_t,BuildingLiftCheckpoint> lifts;
    std::map<uint64_t,uint32_t> riders;
    bool operator==(const BuildingCirculationCheckpoint&)const=default;
};
// Derived from validated passenger markers at attach. Store the ordered
// scene index on the lowest feature, so a World rollback also rewinds it.
struct BuildingLiftRiderIndex { std::map<uint64_t,uint32_t> byActor; };
class BuildingCirculationHost {
public:
    bool bindCabins(World& world,uint64_t sceneId,bool restoring){
        if(boundWorld_)return false;
        std::map<uint32_t,Entity> existing;
        bool valid=true;
        world.eachExistingConst<BuildingLiftCabin>([&](Entity e,const BuildingLiftCabin& c){
            if(c.sceneId!=sceneId)return;
            if(!restoring||!lifts_.contains(c.state.featureIndex)||
               !existing.emplace(c.state.featureIndex,e).second)valid=false;
        });
        if(!valid||(!existing.empty()&&existing.size()!=lifts_.size()))return false;
        for(auto& [feature,lift]:lifts_)
            lift.bind(world,existing.empty()?world.create():existing.at(feature),sceneId);
        if(!lifts_.empty()){
            const auto first=lifts_.begin()->second.entity();
            if(auto* index=world.tryGet<BuildingLiftRiderIndex>(first))*index=std::move(stagedIndex_);
            else world.add<BuildingLiftRiderIndex>(first,std::move(stagedIndex_));
            boundWorld_=&world;
        }
        return true;
    }
    bool cabinsValid(const World& world,uint64_t sceneId)const{
        for(const auto& [feature,lift]:lifts_){
            const auto* c=world.tryGetConst<BuildingLiftCabin>(lift.entity());
            if(!c||c->sceneId!=sceneId||c->state.featureIndex!=feature)return false;
        }
        return lifts_.empty()||world.has<BuildingLiftRiderIndex>(lifts_.begin()->second.entity());
    }
    void retireCabins(World& world,uint64_t sceneId){
        for(const auto& [feature,lift]:lifts_){
            const auto* c=world.tryGetConst<BuildingLiftCabin>(lift.entity());
            if(c&&c->sceneId==sceneId&&c->state.featureIndex==feature)world.destroy(lift.entity());
        }
    }
    bool initialize(const RuntimeBuildingResult& generated,
                    Vec3 origin,uint32_t yaw,
                    std::string* error=nullptr){
        auto fail=[&](const std::string& msg){
            if(error)*error=msg;
            return false;
        };
        if(boundWorld_||!generated||!generated.structureGraph||yaw>3)
            return fail("Runtime-generated building has no valid circulation graph");
        BuildingStructureGraph staged=generated.structureGraph;
        std::map<uint32_t,BuildingLiftController> lifts;
        std::set<uint32_t> seen;
        for(const auto& socket:staged.sockets){
            if(socket.kind!=BuildingFeatureKind::Elevator ||
               !seen.insert(socket.featureIndex).second)continue;
            BuildingLiftController controller;
            std::string problem;
            if(!controller.initialize(staged,socket.featureIndex,&problem))
                return fail(problem);
            lifts.emplace(socket.featureIndex,std::move(controller));
        }
        const auto width=generated.building.constructionSize.width;
        const auto depth=generated.building.constructionSize.depth;
        if(!(width>0)||!(depth>0))
            return fail("Building has invalid local geometry dimensions");
        graph_=std::move(staged);
        lifts_=std::move(lifts);
        width_=width;depth_=depth;origin_=origin;yaw_=yaw;
        navLinks_={};
        riders().clear();
        ++graphRevision_;
        if(error)error->clear();
        return true;
    }

    // Single imported lift in the existing circulation authority. No fake
    // room graph or navigation links; the ECS scene keeps boarding disabled
    // until imported landing/passenger geometry is wired.
    bool initializeAuthored(const BuildingLiftAuthoredLayout& layout,uint32_t feature,
                            std::string* error=nullptr){
        if(!lifts_.empty()||!riders().empty()||!graph_.rooms.empty()||!graph_.sockets.empty()){
            if(error)*error="Authored lift requires a fresh circulation host";return false;
        }
        BuildingLiftController lift;
        if(!layout.initialize(lift,error)||lift.snapshot().featureIndex!=feature)return false;
        lifts_.emplace(feature,std::move(lift));navLinks_={};++graphRevision_;
        if(error)error->clear();
        return true;
    }

    // Checkpoint for entity-bound riders, never anonymous passenger counts.
    // A staged copy prevents partial restore of a malformed checkpoint.
    bool captureCheckpoint(BuildingCirculationCheckpoint& out)const{
        BuildingCirculationCheckpoint staged;
        staged.riders=riders();
        std::map<uint32_t,uint32_t> counts;
        for(const auto& [actor,feature]:riders()){
            if(!Entity::fromPacked(actor).valid()||!lifts_.contains(feature))return false;
            ++counts[feature];
        }
        for(const auto& [feature,lift]:lifts_){
            BuildingLiftCheckpoint state;
            if(!lift.captureCheckpoint(state)||state.state.passengerCount!=counts[feature])
                return false;
            staged.lifts.emplace(feature,state);
        }
        out=std::move(staged);return true;
    }
    bool restoreCheckpoint(const BuildingCirculationCheckpoint& saved){
        if(saved.lifts.size()!=lifts_.size()||saved.riders.size()>lifts_.size()*BuildingLiftController::kMaxPassengers)
            return false;
        auto staged=lifts_;
        std::map<uint32_t,uint32_t> counts;
        for(const auto& [actor,feature]:saved.riders){
            if(!Entity::fromPacked(actor).valid()||!staged.contains(feature))return false;
            ++counts[feature];
        }
        for(auto& [feature,lift]:staged){
            const auto it=saved.lifts.find(feature);
            if(it==saved.lifts.end()||it->second.state.passengerCount!=counts[feature]||
               !lift.restoreCheckpoint(it->second))return false;
        }
        for(auto& [feature,lift]:lifts_)lift=staged.at(feature);
        riders()=saved.riders;navLinks_={};
        return true;
    }
    void clear(){
        boundWorld_=nullptr;
        graph_={};lifts_.clear();navLinks_={};riders().clear();
        ++graphRevision_;
    }
    const BuildingStructureGraph& graph()const noexcept{return graph_;}
    const std::map<uint32_t,BuildingLiftController>& lifts()const noexcept{return lifts_;}
    const std::map<uint64_t,uint32_t>& riderBindings()const{return riders();}
    const BuildingNavLinkBatch& navLinks()const noexcept{return navLinks_;}
    uint64_t graphRevision()const noexcept{return graphRevision_;}
    bool rebuildNavigation(const nav::Mesh& mesh,std::string* error=nullptr){
        auto candidate=resolveBuildingOffMeshLinks(
            graph_,mesh,width_,depth_,origin_,yaw_);
        if(!candidate) {
            navLinks_={};
            if(error)*error=candidate.error;
            return false;
        }
        navLinks_=std::move(candidate);
        if(error)error->clear();
        return true;
    }

    // First stage of navigation. Horizontal legs are verified against native
    // nav::Mesh A* corridors. Stairs/lifts are explicit off-mesh actions
    // resolved to real polygons; agent locomotion executes them afterwards.
    BuildingNavRoute route(const nav::Mesh& mesh,
                           const std::string& fromRoom,
                           const std::string& toRoom,
                           BuildingRoutePolicy policy={})const{
        return planBuildingNavRoute(graph_,mesh,navLinks_,fromRoom,toRoom,
                                    policy,&lifts_);
    }
    BuildingRoomRoute routeRooms(const std::string& start,const std::string& goal,
                                BuildingRoutePolicy policy={})const{
        return planBuildingRoomRoute(graph_,start,goal,policy,&lifts_);
    }
    // A caller owns one executor per actor. Route creation is based on the
    // current room graph and live lift availability, not on a fake navmesh
    // vertical portal. The movement system must acknowledge each real
    // staircase/corridor traversal and cabin boarding/disembarking.
    bool createRouteExecutor(BuildingRouteExecutor& executor,
                             const std::string& fromRoom,
                             const std::string& toRoom,
                             BuildingRoutePolicy policy={})const {
        const auto planned=routeRooms(fromRoom,toRoom,policy);
        return executor.begin(planned,graph_,fromRoom);
    }
    BuildingRouteCommand nextAgentCommand(BuildingRouteExecutor& executor){
        return executor.command(graph_);
    }
    bool pumpAgent(BuildingRouteExecutor& executor){
        return executor.pump(graph_,lifts_);
    }
    bool acknowledgeAgentBoarded(BuildingRouteExecutor& executor,
                                 uint32_t liftFeature){
        auto it=lifts_.find(liftFeature);
        return it!=lifts_.end()&&executor.acknowledgeBoarded(it->second);
    }
    bool acknowledgeAgentDisembarked(BuildingRouteExecutor& executor,
                                    uint32_t liftFeature,
                                    const std::string& actualRoom){
        auto it=lifts_.find(liftFeature);
        return it!=lifts_.end()&&
            executor.acknowledgeDisembarked(it->second,actualRoom);
    }
    bool cancelAgentRoute(BuildingRouteExecutor& executor,
                          uint32_t liftFeature=UINT32_MAX){
        auto it=lifts_.find(liftFeature);
        return executor.cancel(it==lifts_.end()?nullptr:&it->second);
    }
    // Portable actor route executor: requires explicit movement ack for
    // stairs and actor-confirmed boarding/disembarking for cabin rides.
    // This host owns the lift controllers; no mutable map leaks into ECS.
    BuildingRouteCommand routeCommand(BuildingRouteExecutor& agent){
        return agent.command(graph_);
    }
    bool advanceRouteExecutor(BuildingRouteExecutor& agent){
        return agent.pump(graph_,lifts_);
    }
    bool acknowledgeRouteBoarding(BuildingRouteExecutor& agent,uint32_t feature){
        auto it=lifts_.find(feature);
        return it!=lifts_.end()&&agent.acknowledgeBoarded(it->second);
    }
    bool acknowledgeRouteExit(BuildingRouteExecutor& agent,uint32_t feature,
                              const std::string& actualRoom){
        auto it=lifts_.find(feature);
        return it!=lifts_.end()&&agent.acknowledgeDisembarked(
            it->second,actualRoom);
    }
    bool cancelRoute(BuildingRouteExecutor& agent,uint32_t feature){
        auto it=lifts_.find(feature);
        return agent.cancel(it==lifts_.end()?nullptr:&it->second);
    }
    // The host retains no actor movement/transform data: only identifiers
    // already owned by the game. Rider deltas are published in the same
    // circulation tick as the cabin platform and must be applied by the
    // existing ECS/physics actor owner after collider publication succeeds.
    bool boardRider(uint64_t actorId,uint32_t feature,uint32_t floor){
        if(!Entity::fromPacked(actorId).valid()||riders().count(actorId))return false;
        auto it=lifts_.find(feature);
        if(it==lifts_.end()||!it->second.board(floor))return false;
        riders()[actorId]=feature;return true;
    }
    bool exitRider(uint64_t actorId,uint32_t feature,uint32_t floor){
        auto it=riders().find(actorId);
        if(it==riders().end()||it->second!=feature)return false;
        auto lift=lifts_.find(feature);
        if(lift==lifts_.end()||!lift->second.disembark(floor))return false;
        riders().erase(it);return true;
    }
    bool isRider(uint64_t actorId,uint32_t feature)const {
        auto it=riders().find(actorId);
        return it!=riders().end()&&it->second==feature;
    }
    // Actor-aware variants prevent two route executors from silently
    // counting one actor twice. Old count-based APIs remain for scripted
    // non-actor cargo/passenger interactions.
    bool acknowledgeAgentBoarded(BuildingRouteExecutor& executor,
                                 uint64_t actorId,uint32_t feature){
        if(!Entity::fromPacked(actorId).valid()||riders().count(actorId))return false;
        auto it=lifts_.find(feature);
        if(it==lifts_.end()||!executor.acknowledgeBoarded(it->second))
            return false;
        riders()[actorId]=feature;
        return true;
    }
    bool acknowledgeAgentDisembarked(BuildingRouteExecutor& executor,
                                    uint64_t actorId,uint32_t feature,
                                    const std::string& actualRoom){
        if(!isRider(actorId,feature))return false;
        auto it=lifts_.find(feature);
        if(it==lifts_.end()||
           !executor.acknowledgeDisembarked(it->second,actualRoom))
            return false;
        riders().erase(actorId);return true;
    }
    bool callLift(uint32_t feature,uint32_t targetFloor){
        auto it=lifts_.find(feature);
        return it!=lifts_.end()&&it->second.call(targetFloor);
    }
    bool boardLift(uint32_t feature,uint32_t floor,uint32_t passengers=1){
        auto it=lifts_.find(feature);
        return it!=lifts_.end()&&it->second.board(floor,passengers);
    }
    bool requestLiftDestination(uint32_t feature,uint32_t targetFloor){
        auto it=lifts_.find(feature);
        return it!=lifts_.end()&&it->second.requestDestination(targetFloor);
    }
    bool disembarkLift(uint32_t feature,uint32_t floor,uint32_t passengers=1){
        auto it=lifts_.find(feature);
        return it!=lifts_.end()&&it->second.disembark(floor,passengers);
    }
    bool interruptLiftDoorClosing(uint32_t feature){
        auto it=lifts_.find(feature);
        return it!=lifts_.end()&&it->second.interruptClosing();
    }
    bool reverseLiftDoorClosing(uint32_t feature){
        auto it=lifts_.find(feature);
        return it!=lifts_.end()&&it->second.reverseClosing();
    }
    bool takeLiftOffline(uint32_t feature,bool offline){
        auto it=lifts_.find(feature);
        if(it==lifts_.end())return false;
        it->second.setOffline(offline);
        return true;
    }
    // Called in the authoritative world owner phase. Do NOT mutate
    // SpatialWorld, navmesh or GPU here; return explicit commands for their
    // owning phases. The originating building's static collision/Model
    // MUST have been generated with includeInitialLiftPlatform=false.
    BuildingCirculationTick advance(uint32_t elapsedMs){
        BuildingCirculationTick out;
        out.graphRevision=graphRevision_;
        for(auto& [feature,controller]:lifts_){
            (void)feature;
            controller.advance(elapsedMs,&out.events);
            if(auto movement=controller.takePlatformMotion()){
                out.platformMovements.push_back(*movement);
                for(const auto& [actorId,riderFeature]:riders())
                    if(riderFeature==feature)
                        out.riderMovements.push_back({
                            actorId,feature,movement->oldYmm,
                            movement->newYmm,movement->revision});
            }
        }
        return out;
    }

    // Replication: authoritative server supplies revisioned state; only
    // newer validated snapshots are accepted. Platform motion is published
    // next tick using the same owner-phase collision command.
    bool applyReplicatedLiftState(const BuildingLiftSnapshot& snapshot){
        auto it=lifts_.find(snapshot.featureIndex);
        return it!=lifts_.end()&&it->second.applyReplicatedSnapshot(snapshot);
    }

private:
    BuildingStructureGraph graph_;
    std::map<uint32_t,BuildingLiftController> lifts_;
    World* boundWorld_=nullptr;
    BuildingLiftRiderIndex stagedIndex_;
    const std::map<uint64_t,uint32_t>& riders()const{
        if(!boundWorld_)return stagedIndex_.byActor;
        const auto* index=boundWorld_->tryGetConst<BuildingLiftRiderIndex>(lifts_.begin()->second.entity());
        if(!index)throw std::logic_error("Stale lift passenger index");
        return index->byActor;
    }
    std::map<uint64_t,uint32_t>& riders(){
        if(!boundWorld_)return stagedIndex_.byActor;
        const auto e=lifts_.begin()->second.entity();
        auto* index=boundWorld_->tryGet<BuildingLiftRiderIndex>(e);
        if(!index)throw std::logic_error("Stale lift passenger index");
        return index->byActor;
    }
    BuildingNavLinkBatch navLinks_;
    Vec3 origin_{};
    float width_=0,depth_=0;
    uint32_t yaw_=0;
    uint64_t graphRevision_=0;
};
} // namespace aiverse::building
