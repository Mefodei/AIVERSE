#pragma once
// Integrated world-owner sequence for a procedural building with existing
// ECS World + SpatialWorld + nav::Mesh. Template Body is the game's existing
// transform/body component with a Vec3 pos; no game-module branching, no second
// entity registry. This runs only at the authoritative simulation owner.
#include "engine/buildings/BuildingCirculationScene.h"
#include "engine/buildings/BuildingLiftEcsBridge.h"
#include "engine/buildings/BuildingLiftReplication.h"
#include "engine/buildings/BuildingLiftCommandWire.h"
#include "engine/sim/SystemAccess.h"
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <span>
#include <set>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace aiverse::building {
template<BuildingPositionBody Body>
class BuildingCirculationEcsScene {
public:
    BuildingCirculationEcsScene()=default;
    // The door obstruction callback captures this world-owner object.
    BuildingCirculationEcsScene(const BuildingCirculationEcsScene&)=delete;
    BuildingCirculationEcsScene& operator=(const BuildingCirculationEcsScene&)=delete;
    BuildingCirculationEcsScene(BuildingCirculationEcsScene&&)=delete;
    BuildingCirculationEcsScene& operator=(BuildingCirculationEcsScene&&)=delete;
    struct Tick {
        BuildingSceneUpdate world;
        BuildingLiftActorUpdate actors;
        bool complete=true;
        std::string error;
    };
    bool attach(World& ecs,world::SpatialWorld& spatial,nav::Mesh* navmesh,
                const RuntimeBuildingResult& generated,
                const std::map<uint32_t,uint32_t>& platformColliderIds,
                uint64_t sceneId,Vec3 origin,uint32_t yaw,
                std::string* error=nullptr,
                const BuildingCirculationCheckpoint* restored=nullptr){
        if(!sceneId){
            if(error)*error="Scene identity must be nonzero";
            return false;
        }
        if(restored&&!validatePassengers(ecs,sceneId,*restored)){
            if(error)*error="Lift checkpoint disagrees with ECS passengers";
            return false;
        }
        if(!scene_.attach(generated,spatial,navmesh,platformColliderIds,
                          origin,yaw,error,restored))return false;
        if(!scene_.host().bindCabins(ecs,sceneId,restored!=nullptr)){
            scene_.detach(spatial,navmesh);
            if(error)*error="Conflicting ECS cabin identity";
            return false;
        }
        ecs_=&ecs;
        sceneId_=sceneId;
        origin_=origin;yaw_=yaw;
        width_=generated.building.constructionSize.width;
        depth_=generated.building.constructionSize.depth;
        lastPublishComplete_=true;
        commandAuthority_.reset();
        scene_.setDoorObstructionProbe([this](uint32_t feature,uint32_t floor){
            return this->doorwayOccupied(feature,floor);
        });
        return true;
    }
    // Opt-in authored, vacant lift using this same ECS owner and advance()
    // path. The caller supplies authoritative obstruction sensing. Existing
    // procedural boarding/command geometry is deliberately not reused.
    bool attachAuthored(World& ecs,world::SpatialWorld& spatial,nav::Mesh* navmesh,
                        const Json& doc,uint32_t feature,
                        const BuildingLiftAuthoredCollision::Ids& ids,
                        uint64_t sceneId,BuildingCirculationScene::ObstructionProbe probe,
                        std::string* error=nullptr,
                        const BuildingCirculationCheckpoint* restored=nullptr){
        const BuildingCirculationCheckpoint empty{};
        if(ecs_||!sceneId||(restored&&!restored->riders.empty())||
           !validatePassengers(ecs,sceneId,restored?*restored:empty)){
            if(error)*error="Authored lift needs a vacant ECS scene";return false;
        }
        if(!scene_.attachAuthored(spatial,navmesh,doc,feature,ids,std::move(probe),error,restored))return false;
        if(!scene_.host().bindCabins(ecs,sceneId,restored!=nullptr)){
            scene_.detach(spatial,navmesh);
            if(error)*error="Conflicting ECS cabin identity";
            return false;
        }
        ecs_=&ecs;sceneId_=sceneId;lastPublishComplete_=true;
        commandAuthority_.reset();return true;
    }
    bool callAuthored(uint32_t floor){return ecs_&&scene_.callAuthored(floor);}
    using AuthoredAdmission=typename BuildingLiftEcsBridge<Body>::AuthoredAdmission;
    bool enableAuthoredPassengers(AuthoredAdmission board,AuthoredAdmission exit){
        if(!ecs_||!board||!exit||!scene_.enableAuthoredPassengers())return false;
        authoredBoard_=std::move(board);authoredExit_=std::move(exit);return true;
    }
    // Bounds provider belongs to the existing authoritative body/motor
    // owner. It returns world-space bounds in the imported layout frame.
    using AuthoredBodyBounds=std::function<std::optional<world::Bounds>(Entity,const Body&)>;
    bool enableGeometricAuthoredPassengers(AuthoredBodyBounds bounds,
                                          AuthoredAdmission boardPolicy,
                                          AuthoredAdmission exitPolicy,
                                          Real feetTolerance=Real::fromRatio(20,1000)){
        if(!bounds||!boardPolicy||!exitPolicy||
           feetTolerance<Real::fromInt(0)||feetTolerance>Real::fromRatio(100,1000))
            return false;
        return enableAuthoredPassengers(
            [this,bounds=std::move(bounds),policy=std::move(boardPolicy),feetTolerance]
            (Entity actor,const Body& body,uint32_t feature,uint32_t floor){
                const auto volume=bounds(actor,body);
                if(!volume||!scene_.admitsAuthoredPassenger(feature,floor,*volume,feetTolerance))
                    return false;
                // The authoritative host owns the bounded rider inventory.
                // No world-wide ECS scan and no second passenger registry.
                for(const auto& [key,riderFeature]:scene_.host().riderBindings()){
                    if(riderFeature!=feature)continue;
                    const auto rider=Entity::fromPacked(key);
                    if(rider==actor||!ecs_->alive(rider))return false;
                    const auto* otherBody=ecs_->tryGet<Body>(rider);
                    const auto* marker=ecs_->tryGet<BuildingLiftPassenger>(rider);
                    if(!otherBody||!marker||!marker->attached||marker->sceneId!=sceneId_||
                       marker->liftFeature!=feature)return false;
                    const auto other=bounds(rider,*otherBody);
                    if(!other||other->min.x>=other->max.x||
                       other->min.y>=other->max.y||other->min.z>=other->max.z)return false;
                    if(volume->min.x<other->max.x&&volume->max.x>other->min.x&&
                       volume->min.y<other->max.y&&volume->max.y>other->min.y&&
                       volume->min.z<other->max.z&&volume->max.z>other->min.z)return false;
                }
                return policy(actor,body,feature,floor);
            },std::move(exitPolicy));
    }
    // The existing body owner supplies its current collider lease, never
    // an inferred collider id from Entity::packed(). A missing lease fails
    // closed; this adapter is for one registered box per rider.
    struct AuthoredPhysicsLease {uint32_t id=0;uint64_t generation=0;};
    using AuthoredPhysicsLookup=std::function<std::optional<AuthoredPhysicsLease>(Entity,const Body&)>;
    using AuthoredPhysicsRefresh=std::function<void(uint32_t,uint64_t)>;
    using AuthoredCompoundPhysicsLookup=std::function<std::optional<std::vector<AuthoredPhysicsLease>>(Entity,const Body&)>;
    bool configureAuthoredPhysicsAdapter(AuthoredPhysicsLookup lookup,
                                         AuthoredPhysicsRefresh refresh){
        if(!lookup)return false;
        return configureAuthoredCompoundPhysicsAdapter(
            [lookup=std::move(lookup)](Entity actor,const Body& body)
                ->std::optional<std::vector<AuthoredPhysicsLease>>{
                const auto lease=lookup(actor,body);
                if(!lease)return {};
                return std::vector<AuthoredPhysicsLease>{*lease};
            },std::move(refresh));
    }
    // One rigid group per live ECS entity. No separate physics registry.
    // The lookup must return the entire current collider inventory.
    bool configureAuthoredCompoundPhysicsAdapter(AuthoredCompoundPhysicsLookup lookup,
                                                  AuthoredPhysicsRefresh refresh){
        if(!ecs_||!lookup||!refresh)return false;
        return scene_.configureAuthoredPassengerPhysics(
            [this,lookup=std::move(lookup)](const world::SpatialWorld& spatial,
                const std::map<uint64_t,uint32_t>& riders,int64_t delta,
                std::vector<world::BoxUpdate>& updates){
                std::set<uint32_t> seen;
                for(const auto& [key,feature]:riders){
                    const auto actor=Entity::fromPacked(key);
                    if(!ecs_->alive(actor))return false;
                    const auto* body=ecs_->tryGet<Body>(actor);
                    const auto* marker=ecs_->tryGet<BuildingLiftPassenger>(actor);
                    if(!body||!marker||!marker->attached||marker->sceneId!=sceneId_||
                       marker->liftFeature!=feature)return false;
                    const auto leases=lookup(actor,*body);
                    if(!leases||leases->empty()||leases->size()>256)return false;
                    for(const auto& lease:*leases){
                        if(!lease.id||!lease.generation||
                           !seen.insert(lease.id).second||!spatial.isBoxCollider(lease.id)||
                           spatial.colliderGeneration(lease.id)!=lease.generation)return false;
                        auto box=spatial.colliders().at(lease.id).bounds;
                        const auto dy=buildingFixedMm(delta);
                        box.min.y+=dy;box.max.y+=dy;
                        updates.push_back({lease.id,lease.generation,box,authoredPassengerRigidGroup(Entity::fromPacked(key))});
                    }
                }
                return true;
            },
            [refresh=std::move(refresh)](const world::SpatialWorld& spatial,
                const std::vector<world::BoxUpdate>& updates){
                for(const auto& update:updates)
                    refresh(update.id,spatial.colliderGeneration(update.id));
            });
    }
    bool boardAuthored(Entity actor,uint32_t feature){
        if(!ecs_||!authoredBoard_||!scene_.authoredFrame())return false;
        const auto it=scene_.host().lifts().find(feature);
        if(it==scene_.host().lifts().end()||
           !scene_.authoredPassengerLanding(feature,it->second.snapshot().currentFloor))return false;
        return ecsBridge_.boardAuthored(*ecs_,scene_.host(),sceneId_,actor,feature,authoredBoard_);
    }
    bool exitAuthored(Entity actor,uint32_t feature,uint32_t floor){
        return ecs_&&authoredExit_&&scene_.authoredPassengerLanding(feature,floor)&&
            ecsBridge_.exitAuthored(*ecs_,scene_.host(),sceneId_,actor,feature,floor,authoredExit_);
    }
    // The existing motor supplies the actual start/end of its completed
    // straight crossing. The end volume must be obtained from the live body;
    // no teleport or synthetic movement is performed by the lift owner.
    bool exitAuthoredThroughLanding(Entity actor,uint32_t feature,uint32_t floor,
                                    const world::Bounds& from,
                                    const AuthoredBodyBounds& liveBounds){
        if(!ecs_||!liveBounds||!authoredExit_||!ecs_->alive(actor)||
           !scene_.host().isRider(actor.packed(),feature)||
           !scene_.authoredPassengerLanding(feature,floor))return false;
        const auto* body=ecs_->tryGet<Body>(actor);
        if(!body)return false;
        const auto to=liveBounds(actor,*body);
        if(!to||!scene_.admitsAuthoredPassenger(feature,floor,from,Real::fromRatio(20,1000))||
           !scene_.fitsAuthoredLandingPassage(feature,floor,from,*to))return false;
        // The landing policy must still verify floor support, external
        // collision and genuine motor history before releasing the binding.
        return exitAuthored(actor,feature,floor);
    }
    // Native motor owner supplies verified crossing history and its current
    // collider lease. External support is checked before releasing the rider.
    bool exitAuthoredOntoSupportedLanding(Entity actor,uint32_t feature,uint32_t floor,
                                          const world::Bounds& from,
                                          const AuthoredBodyBounds& liveBounds,
                                          uint32_t actorId,uint64_t actorGeneration,
                                          Real tolerance=Real::fromRatio(20,1000)){
        if(!ecs_||!liveBounds||!authoredExit_||!ecs_->alive(actor)||
           !scene_.host().isRider(actor.packed(),feature)||
           !scene_.authoredPassengerLanding(feature,floor))return false;
        const auto* body=ecs_->tryGet<Body>(actor);
        if(!body)return false;
        const auto to=liveBounds(actor,*body);
        if(!to||!scene_.admitsAuthoredPassenger(feature,floor,from,tolerance)||
           !scene_.hasClearAuthoredLanding(feature,floor,from,*to,actorId,actorGeneration,tolerance))
            return false;
        return exitAuthored(actor,feature,floor);
    }
    bool requestAuthoredDestination(Entity actor,uint32_t feature,uint32_t floor){
        return ecs_&&ecs_->alive(actor)&&scene_.host().isRider(actor.packed(),feature)&&
            scene_.requestAuthoredDestination(feature,floor);
    }
    bool attachLandingDoors(world::SpatialWorld& spatial,nav::Mesh* navmesh,
                            const std::map<BuildingLiftDoorKey,BuildingLiftDoorIds>& ids,
                            std::string* error=nullptr){
        return scene_.attachDoors(spatial,navmesh,ids,error);
    }
    void setDoorObstructionProbe(BuildingCirculationScene::ObstructionProbe probe){
        scene_.setDoorObstructionProbe(std::move(probe));
    }
    // Native/authoritative owner-only action. Network clients MUST use
    // handleAuthenticatedCommand with a configured ownership policy.
    bool board(Entity actor,uint32_t feature,std::string* error=nullptr){
        if(!ecs_||!scene_.attached()||scene_.faulted()||
           !scene_.doors().enabled()){
            if(error)*error="Building circulation scene is unavailable";
            return false;
        }
        const auto it=scene_.host().lifts().find(feature);
        if(it==scene_.host().lifts().end()){
            if(error)*error="Unknown lift feature";
            return false;
        }
        const uint32_t floor=it->second.snapshot().currentFloor;
        if(!scene_.doorsOpenAt(feature,floor)){
            if(error)*error="Physical landing doors are closed";
            return false;
        }
        return ecsBridge_.board(*ecs_,scene_.host(),sceneId_,actor,feature,
                                 width_,depth_,origin_,yaw_,error);
    }
    bool exit(Entity actor,uint32_t feature,uint32_t floor){
        if(!ecs_||!scene_.doors().enabled()||
           !scene_.doorsOpenAt(feature,floor))return false;
        // Actor movement/boarding volume validation should have run in
        // the game's motor/interaction owner before invoking exit().
        return ecsBridge_.exit(*ecs_,scene_.host(),sceneId_,actor,feature,floor,
                               width_,depth_,origin_,yaw_);
    }

    // Install only on the authoritative ECS/world owner thread. The
    // callback maps an authenticated existing connection to an ECS Entity;
    // never accept client-supplied Entity ids without the mapping check.
    using OwnsActor=typename BuildingLiftAuthority<Body>::OwnsActor;
    using AtLanding=typename BuildingLiftAuthority<Body>::AtLanding;
    bool configureAuthenticatedCommands(OwnsActor owns,AtLanding landing,
                                        std::string* error=nullptr){
        if(!ecs_||!scene_.attached()||scene_.faulted()||
           scene_.authoredMode()||!owns||!landing){
            if(error)*error="ECS lift command policy requires a live scene and both guards";
            return false;
        }
        commandAuthority_=std::make_unique<BuildingLiftAuthority<Body>>(
            *ecs_,scene_,ecsBridge_,sceneId_,width_,depth_,origin_,yaw_,
            std::move(owns),std::move(landing));
        if(error)error->clear();
        return true;
    }
    // The transport must have authenticated the client before invoking.
    // The server-authority handler checks actor ownership, replay nonce,
    // physical landing/boarding and scene ID; no packet drives state
    // directly and client-authored server snapshots are never accepted.
    BuildingLiftCommandResult handleAuthenticatedCommand(
        uint64_t clientId,const BuildingLiftCommand& cmd){
        if(!commandAuthority_)
            return {false,cmd.sequence,"Lift command authority is not configured"};
        return commandAuthority_->execute(clientId,cmd);
    }
    BuildingLiftCommandResult handleAuthenticatedPacket(
        uint64_t clientId,std::span<const uint8_t> packet){
        BuildingLiftCommand command;
        std::string error;
        if(!decodeBuildingLiftCommand(packet,command,&error))
            return {false,0,std::move(error)};
        return handleAuthenticatedCommand(clientId,command);
    }
    // Administrative owner-only reset after an actor's authenticated
    // lifecycle ends. A recycled Entity generation must never inherit a
    // prior actor's nonce counter or building passenger marker.
    void clearActorCommandSequence(Entity actor){
        if(commandAuthority_&&actor.valid())
            commandAuthority_->clearActor(actor.packed());
    }

    // Authoritative entity-lifecycle gate. Call BEFORE destroying or
    // disconnecting an ECS actor. A rider in transit must remain owned by
    // the simulation until a real landing is open; do not silently subtract
    // its cabin occupancy or leave an invalid packed Entity in host.riders_.
    // Returns false to defer actor retirement (the game may mark it pending).
    bool prepareActorRetirement(Entity actor,std::string* error=nullptr){
        auto fail=[&](const char* why){
            if(error)*error=why;
            return false;
        };
        if(!ecs_||!scene_.attached()||scene_.faulted()||
           !actor.valid()||!ecs_->alive(actor))
            return fail("Actor retirement requires a live authoritative ECS scene");
        const uint64_t key=actor.packed();
        const auto binding=scene_.host().riderBindings().find(key);
        if(binding!=scene_.host().riderBindings().end()){
            const uint32_t feature=binding->second;
            const auto it=scene_.host().lifts().find(feature);
            if(it==scene_.host().lifts().end()||!scene_.doors().enabled()||
               !scene_.doorsOpenAt(feature,it->second.snapshot().currentFloor))
                return fail("Rider is in transit: defer actor retirement until an open landing");
            const auto* marker=ecs_->tryGet<BuildingLiftPassenger>(actor);
            if(!marker||!marker->attached||marker->sceneId!=sceneId_||
               marker->liftFeature!=feature)
                return fail("ECS passenger marker and lift owner are inconsistent");
            if(!ecsBridge_.releaseAtLanding(*ecs_,scene_.host(),actor,feature))
                return fail("Authoritative lift declined rider release");
        }
        // A recycled entity generation must never retain an authenticated
        // command sequence. The existing transport still owns client logout.
        clearActorCommandSequence(actor);
        if(error)error->clear();
        return true;
    }
    // Ordinary streaming/unload must not invalidate live passenger markers.
    // Forced detach() below is reserved for authoritative world destruction
    // after the game has explicitly reconciled every passenger.
    bool canUnload()const noexcept{
        return ecs_&&scene_.attached()&&!scene_.faulted()&&
               scene_.host().riderBindings().empty();
    }
    bool detachIfVacant(world::SpatialWorld& spatial,nav::Mesh* navmesh,
                        std::string* error=nullptr){
        if(!canUnload()){
            if(error)*error="Cannot unload a faulted or occupied building scene";
            return false;
        }
        detach(spatial,navmesh);
        if(error)error->clear();
        return true;
    }
    static SystemAccess advanceAccess(){
        return SystemAccess::named("building.lifts.advance")
            .write<BuildingLiftCabin,BuildingLiftRiderIndex,BuildingLiftPassenger,Body>()
            .hasOrderedEffects().stage("movement");
    }
    Tick advance(world::SpatialWorld& spatial,nav::Mesh* navmesh,
                 uint32_t milliseconds){
        Tick out;
        if(!ecs_){
            out.complete=false;out.error="No ECS World is attached";
            return out;
        }
        if(!scene_.host().cabinsValid(*ecs_,sceneId_)){
            scene_.fault(navmesh);lastPublishComplete_=false;
            out.complete=false;out.world.published=false;
            out.error="Missing ECS lift cabin";return out;
        }
        {
            for(const auto& [key,feature]:scene_.host().riderBindings()){
                const auto actor=Entity::fromPacked(key);
                const auto* marker=ecs_->tryGet<BuildingLiftPassenger>(actor);
                if(!ecs_->alive(actor)||!ecs_->tryGet<Body>(actor)||!marker||
                   !marker->attached||marker->sceneId!=sceneId_||marker->liftFeature!=feature){
                    scene_.fault(navmesh);lastPublishComplete_=false;
                    out.complete=false;out.world.published=false;
                    out.error="Rider ownership invalid before movement";return out;
                }
            }
        }
        out.world=scene_.update(spatial,navmesh,milliseconds);
        // Consume ONLY successfully committed platform/rider pairs.
        out.actors=ecsBridge_.applyPublished(
            *ecs_,scene_.host(),out.world,sceneId_);
        out.complete=out.world.published&&out.actors.complete;
        lastPublishComplete_=out.complete;
        if(!out.complete){
            out.error=!out.world.published?out.world.error:out.actors.error;
            if(out.error.empty())
                out.error="A rider actor was destroyed or moved outside its owner";
            scene_.fault(navmesh);
        }
        return out;
    }
    // Server only: capture after the ECS and collision owner have committed
    // the tick. Transport the encoded bytes through the EXISTING authorized
    // network snapshot channel; never accept this as a client command.
    bool captureServerSnapshot(uint64_t serverTick,
                               std::vector<uint8_t>& out,
                               std::string* error=nullptr)const{
        if(!ecs_||!scene_.attached()||scene_.faulted()||
           scene_.authoredMode()||!lastPublishComplete_||sceneId_==0){
            if(error)*error="Cannot publish lift frame before owner commit";
            return false;
        }
        const auto frame=captureBuildingLiftServerFrame(
            scene_.host(),sceneId_,serverTick);
        return encodeBuildingLiftStateFrame(frame,out,error);
    }

    std::map<uint64_t,uint64_t> captureCommandSequences()const{
        return commandAuthority_?commandAuthority_->acceptedSequences():std::map<uint64_t,uint64_t>{};
    }
    bool restoreCommandSequences(const std::map<uint64_t,uint64_t>& saved){
        return commandAuthority_?commandAuthority_->restoreSequences(saved):saved.empty();
    }
    // Content-bound checkpoint envelope. ECS bodies/markers and their
    // physics shapes must be saved in the same world-owner phase by their
    // existing owners. Transient SpatialWorld generations are not persisted.
    struct BuildingAuthoredLiftCheckpoint {
        uint32_t schema=1;
        uint64_t sceneId=0;
        std::string resourceIdentity;
        BuildingCirculationCheckpoint circulation;
        std::map<uint64_t,uint64_t> appliedRevisions;
        std::map<uint64_t,Vec3> riderPositions;
    };
    // Deterministic little-endian envelope; no transient collider leases or
    // callbacks on disk. Decode into a staged value and require exact EOF.
    static bool encodeAuthoredCheckpoint(const BuildingAuthoredLiftCheckpoint& saved,
                                         std::string& out){
        if(!validAuthoredEnvelope(saved))return false;
        auto staged=saved;
        std::string bytes;
        Archive ar(&bytes);
        archiveAuthoredEnvelope(ar,staged);
        if(!ar.ok())return false;
        out=std::move(bytes);return true;
    }
    static bool decodeAuthoredCheckpoint(const std::string& bytes,
                                         BuildingAuthoredLiftCheckpoint& out){
        if(bytes.size()>kAuthoredResourceLimit+4096)return false;
        BuildingAuthoredLiftCheckpoint staged;
        Archive ar(bytes);
        archiveAuthoredEnvelope(ar,staged);
        if(!ar.ok()||ar.remaining()!=0||!validAuthoredEnvelope(staged))return false;
        out=std::move(staged);return true;
    }
    // Restore only after ECS bodies, markers and physical shapes have been
    // rebuilt by their existing owners. No board calls or replayed deltas.
    bool restoreAuthoredCheckpoint(World& ecs,world::SpatialWorld& spatial,nav::Mesh* navmesh,
                                   const Json& doc,uint32_t feature,
                                   const BuildingLiftAuthoredCollision::Ids& ids,
                                   uint64_t sceneId,const BuildingAuthoredLiftCheckpoint& saved,
                                   BuildingCirculationScene::ObstructionProbe probe,
                                   AuthoredAdmission board,AuthoredAdmission exit,
                                   BuildingCirculationScene::PassengerBoxStage stage,
                                   BuildingCirculationScene::PassengerBoxCommitted committed,
                                   std::string* error=nullptr){
        if(ecs_||!probe||!board||!exit||!stage||!committed||
           !validateAuthoredCheckpoint(ecs,doc,sceneId,saved)){
            if(error)*error="Authored checkpoint or restore owner policy invalid";
            return false;
        }
        if(!scene_.attachAuthored(spatial,navmesh,doc,feature,ids,std::move(probe),
                error,&saved.circulation,std::move(stage),std::move(committed)))return false;
        if(saved.circulation.riders.empty()&&!scene_.enableAuthoredPassengers()){
            scene_.detach(spatial,navmesh);
            if(error)*error="Could not enable restored authored passengers";
            return false;
        }
        if(!scene_.host().bindCabins(ecs,sceneId,true)){
            scene_.detach(spatial,navmesh);
            if(error)*error="Conflicting ECS cabin identity";
            return false;
        }
        ecs_=&ecs;sceneId_=sceneId;
        authoredBoard_=std::move(board);authoredExit_=std::move(exit);
        commandAuthority_.reset();lastPublishComplete_=true;
        if(error)error->clear();
        return true;
    }
    bool captureAuthoredCheckpoint(BuildingAuthoredLiftCheckpoint& out)const{
        if(!ecs_||!scene_.authoredFrame()||!lastPublishComplete_||
           scene_.authoredResourceIdentity().empty())return false;
        BuildingAuthoredLiftCheckpoint staged;
        staged.sceneId=sceneId_;
        staged.resourceIdentity=scene_.authoredResourceIdentity();
        if(!scene_.host().captureCheckpoint(staged.circulation)||
           !validatePassengers(*ecs_,sceneId_,staged.circulation))return false;
        for(const auto& [key,feature]:staged.circulation.riders){
            (void)feature;
            const auto actor=Entity::fromPacked(key);
            const auto* marker=ecs_->tryGet<BuildingLiftPassenger>(actor);
            const auto* body=ecs_->tryGet<Body>(actor);
            if(!marker||!body)return false;
            staged.appliedRevisions.emplace(key,marker->lastAppliedRevision);
            staged.riderPositions.emplace(key,body->pos);
        }
        out=std::move(staged);return true;
    }
    static bool validateAuthoredCheckpoint(World& ecs,const Json& doc,uint64_t sceneId,
                                           const BuildingAuthoredLiftCheckpoint& saved){
        if(saved.schema!=1||!sceneId||saved.sceneId!=sceneId||
           saved.resourceIdentity!=doc.dump(0)||
           saved.appliedRevisions.size()!=saved.circulation.riders.size()||
           saved.riderPositions.size()!=saved.circulation.riders.size()||
           !validatePassengers(ecs,sceneId,saved.circulation))return false;
        for(const auto& [key,feature]:saved.circulation.riders){
            (void)feature;
            const auto actor=Entity::fromPacked(key);
            const auto* marker=ecs.tryGet<BuildingLiftPassenger>(actor);
            const auto* body=ecs.tryGet<Body>(actor);
            const auto rev=saved.appliedRevisions.find(key);
            const auto pos=saved.riderPositions.find(key);
            if(!marker||!body||rev==saved.appliedRevisions.end()||
               pos==saved.riderPositions.end()||rev->second!=marker->lastAppliedRevision||
               pos->second.x!=body->pos.x||pos->second.y!=body->pos.y||
               pos->second.z!=body->pos.z)return false;
        }
        return true;
    }
    bool captureCheckpoint(BuildingCirculationCheckpoint& out)const{
        if(!ecs_||!scene_.attached()||scene_.faulted()||!lastPublishComplete_)
            return false;
        BuildingCirculationCheckpoint staged;
        if(!scene_.host().captureCheckpoint(staged)||
           !validatePassengers(*ecs_,sceneId_,staged))return false;
        if(scene_.authoredMode()&&!staged.riders.empty())return false; // occupied restore not supported yet
        out=std::move(staged);return true;
    }
    bool rebuildNavigation(const nav::Mesh& mesh,std::string* error=nullptr){
        return scene_.rebuildNavigation(mesh,error);
    }
    void detach(world::SpatialWorld& spatial,nav::Mesh* navmesh,
                bool clearPassengers=true,bool preserveCabins=false){
        if(!scene_.usesSpatialWorld(spatial)){scene_.fault(navmesh);return;}
        commandAuthority_.reset(); // drops authenticated callbacks before detaching their world
        // Clear only the caller's old ECS attachment markers. Game owner
        // remains responsible for safe despawn/relocation at unload.
        if(ecs_&&clearPassengers){
            const uint64_t oldScene=sceneId_;
            ecs_->eachExisting<BuildingLiftPassenger>(
                [oldScene](Entity,BuildingLiftPassenger& p){
                    if(p.sceneId==oldScene)p.attached=false;
                });
        }
        if(ecs_&&!preserveCabins)scene_.host().retireCabins(*ecs_,sceneId_);
        scene_.detach(spatial,navmesh);
        authoredBoard_={};authoredExit_={};
        ecs_=nullptr;sceneId_=0;lastPublishComplete_=false;
    }
    BuildingCirculationScene& scene()noexcept{return scene_;}
    const BuildingCirculationScene& scene()const noexcept{return scene_;}
    uint64_t sceneId()const noexcept{return sceneId_;}
private:
    static constexpr size_t kAuthoredResourceLimit=16u*1024u*1024u;
    static bool validAuthoredEnvelope(const BuildingAuthoredLiftCheckpoint& saved){
        using Controller=lib::systems::BuildingLiftController;
        const auto& c=saved.circulation;
        if(saved.schema!=1||!saved.sceneId||saved.resourceIdentity.empty()||
           saved.resourceIdentity.size()>kAuthoredResourceLimit||c.lifts.size()!=1||
           c.riders.size()>Controller::kMaxPassengers||
           saved.appliedRevisions.size()!=c.riders.size()||
           saved.riderPositions.size()!=c.riders.size())return false;
        const auto& [feature,cp]=*c.lifts.begin();
        const auto& state=cp.state;
        if(state.featureIndex!=feature||!state.revision||state.revision==UINT64_MAX||
           state.phase>lib::systems::BuildingLiftPhase::Offline||
           state.currentFloor>=8||state.targetFloor>=8||
           state.platformYmm < -100000000||state.platformYmm>100000000||
           state.passengerCount!=c.riders.size()||cp.travelRemainder<0||
           cp.travelRemainder>=1000)return false;
        const bool timed=state.phase==lib::systems::BuildingLiftPhase::Closing||
                         state.phase==lib::systems::BuildingLiftPhase::Opening;
        if(timed?state.phaseElapsedMs>=Controller::kDoorTimeMs:state.phaseElapsedMs!=0)
            return false;
        for(const auto& [key,lift]:c.riders){
            const auto rev=saved.appliedRevisions.find(key);
            if(!Entity::fromPacked(key).valid()||lift!=feature||
               rev==saved.appliedRevisions.end()||!rev->second||
               rev->second>state.revision||!saved.riderPositions.contains(key))return false;
        }
        return true;
    }
    static void archiveAuthoredEnvelope(Archive& ar,BuildingAuthoredLiftCheckpoint& saved){
        uint32_t magic=0x50434c42u; // BLCP in little-endian byte order
        ar(magic,saved.schema,saved.sceneId);
        if(!ar.ok()||magic!=0x50434c42u||saved.schema!=1){ar.fail();return;}
        uint32_t n=uint32_t(saved.resourceIdentity.size());
        ar(n);
        if(!ar.ok()||!n||n>kAuthoredResourceLimit||
           (!ar.writing()&&n>ar.remaining())){ar.fail();return;}
        if(!ar.writing())saved.resourceIdentity.resize(n);
        ar.block(saved.resourceIdentity.data(),n);
        if(!ar.ok())return;
        auto& c=saved.circulation;
        uint32_t feature=ar.writing()?c.lifts.begin()->first:0;
        lib::systems::BuildingLiftCheckpoint cp{};
        if(ar.writing())cp=c.lifts.begin()->second;
        auto& state=cp.state;
        ar(feature,state.featureIndex,state.phase,state.currentFloor,state.targetFloor,
           state.platformYmm,state.phaseElapsedMs,state.revision,state.passengerCount,
           cp.travelRemainder);
        if(!ar.ok())return;
        if(!ar.writing())c.lifts.emplace(feature,cp);
        uint32_t count=uint32_t(c.riders.size());
        ar(count);
        if(!ar.ok()||count>lib::systems::BuildingLiftController::kMaxPassengers){ar.fail();return;}
        if(ar.writing()){
            for(const auto& [key,lift]:c.riders){
                auto id=key;auto f=lift;auto rev=saved.appliedRevisions.at(key);
                auto pos=saved.riderPositions.at(key);
                ar(id,f,rev,pos);
            }
        }else{
            uint64_t previous=0;
            for(uint32_t i=0;i<count&&ar.ok();++i){
                uint64_t key=0,rev=0;uint32_t lift=0;Vec3 pos{};
                ar(key,lift,rev,pos);
                if(!ar.ok()||!Entity::fromPacked(key).valid()||(i&&key<=previous)){ar.fail();return;}
                previous=key;
                c.riders.emplace(key,lift);saved.appliedRevisions.emplace(key,rev);
                saved.riderPositions.emplace(key,pos);
            }
        }
    }
    static bool validatePassengers(World& ecs,uint64_t sceneId,
                                   const BuildingCirculationCheckpoint& saved){
        std::map<uint64_t,uint32_t> found;
        bool valid=true;
        ecs.eachExisting<BuildingLiftPassenger>([&](Entity e,BuildingLiftPassenger& p){
            if(!p.attached||p.sceneId!=sceneId)return;
            const auto lift=saved.lifts.find(p.liftFeature);
            if(!ecs.alive(e)||!ecs.tryGet<Body>(e)||lift==saved.lifts.end()||
               !p.lastAppliedRevision||p.lastAppliedRevision>lift->second.state.revision||
               !found.emplace(e.packed(),p.liftFeature).second)valid=false;
        });
        return valid&&found==saved.riders;
    }
    bool doorwayOccupied(uint32_t feature,uint32_t floor){
        if(!ecs_||!scene_.attached())return true; // fail closed
        for(const auto& pose:scene_.doors().poses()){
            if(pose.key.feature!=feature||pose.key.floor!=floor)continue;
            const Vec3 lo=buildingLocalToWorld(pose.x0,0,pose.z,
                width_,depth_,origin_,yaw_);
            const Vec3 hi=buildingLocalToWorld(pose.x1,0,pose.z,
                width_,depth_,origin_,yaw_);
            const Real r=buildingFixedMm(420);
            const Real at=origin_.y+buildingFixedMm(pose.yMm);
            bool blocked=false;
            ecs_->eachExisting<Body>([&](Entity,Body& body){
                const auto& pos=body.pos;
                if(pos.x>=fxMin(lo.x,hi.x)-r&&pos.x<=fxMax(lo.x,hi.x)+r&&
                   pos.z>=fxMin(lo.z,hi.z)-r&&pos.z<=fxMax(lo.z,hi.z)+r&&
                   pos.y>=at-buildingFixedMm(250)&&
                   pos.y<=at+buildingFixedMm(2300))
                    blocked=true;
            });
            return blocked;
        }
        return true; // missing door metadata cannot be considered clear
    }
    AuthoredAdmission authoredBoard_,authoredExit_;
    World* ecs_=nullptr;
    BuildingCirculationScene scene_;
    BuildingLiftEcsBridge<Body> ecsBridge_;
    std::unique_ptr<BuildingLiftAuthority<Body>> commandAuthority_;
    uint64_t sceneId_=0;
    bool lastPublishComplete_=false;
    float width_=0,depth_=0;
    uint32_t yaw_=0;
    Vec3 origin_{};
};
} // namespace aiverse::building
