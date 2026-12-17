#pragma once
// Optional native world-owner adapter. Wires the already-existing
// SpatialWorld, nav::Mesh and BuildingCirculationHost without creating a
// second entity store or a new navigation system. The authoritative game
// calls update() during its world-owner phase. Rendering reads the returned
// motion commands and moves a dedicated platform instance (no CPU remesh).
#include "engine/buildings/BuildingCirculationHost.h"
#include "engine/buildings/BuildingLiftColliderOwner.h"
#include "engine/buildings/BuildingLiftDoorOwner.h"
#include "engine/buildings/BuildingLiftAuthoredCollision.h"
#include <memory>
#include <engine/toolkit/RuntimeBuildingGenerator.h>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace aiverse::building {

// SpatialWorld reserves group zero for independent shapes, whereas the
// first live ECS entity is {index=0, generation=0}. Keep actor keys in the
// host/checkpoint unchanged and encode only the transient physics group.
inline constexpr uint64_t authoredPassengerRigidGroup(Entity actor) noexcept {
    return actor.valid()?actor.packed()+uint64_t(1):uint64_t(0);
}

struct BuildingSceneUpdate {
    BuildingCirculationTick tick; // raw authoritative events and attempted moves
    // Only these motions have successfully committed physical collision.
    // Apply them to existing ECS/render owners in their world-owner phase.
    std::vector<BuildingLiftPlatformMotion> publishedPlatforms;
    std::vector<BuildingRiderDisplacement> publishedRiders;
    bool published=true;
    bool navDirty=false;
    std::string error;
};
class BuildingCirculationScene {
public:
    BuildingCirculationHost& host()noexcept{return host_;}
    const BuildingCirculationHost& host()const noexcept{return host_;}
    const BuildingLiftColliderOwner& colliders()const noexcept{return colliders_;}
    const BuildingLiftDoorOwner& doors()const noexcept{return doors_;}
    // World owner callback returns true when the cabin/landing doorway
    // intersects a character, vehicle, cargo or other blocking object.
    // This is an authoritative PHYSIS/ECS sensor, never a client callback.
    using ObstructionProbe=std::function<bool(uint32_t,uint32_t)>;
    void setDoorObstructionProbe(ObstructionProbe probe){
        obstructionProbe_=std::move(probe);
    }

    // All collider IDs come from the calling game's normal ECS/physics owner.
    // Invalid/duplicate IDs are rejected by SpatialWorld::add. Do not
    // silently borrow colliders from another building or owner.
    bool attach(const RuntimeBuildingResult& generated,
                world::SpatialWorld& spatial,nav::Mesh* navmesh,
                const std::map<uint32_t,uint32_t>& colliderIds,
                Vec3 origin,uint32_t yaw,std::string* error=nullptr,
                const BuildingCirculationCheckpoint* restored=nullptr){
        if(attached_){if(error)*error="Scene already attached";return false;}
        BuildingCirculationHost staged;
        std::string problem;
        if(!staged.initialize(generated,origin,yaw,&problem)){
            if(error)*error=problem;return false;
        }
        if(restored&&!staged.restoreCheckpoint(*restored)){
            if(error)*error="Invalid authoritative lift checkpoint";
            return false;
        }
        const auto& lifts=staged.lifts();
        if(colliderIds.size()!=lifts.size()){
            if(error)*error="One unique collider id is required per elevator";
            return false;
        }
        std::set<uint32_t> ids;
        for(const auto& [feature,id]:colliderIds){
            if(!lifts.contains(feature)||!id||!ids.insert(id).second||
               spatial.colliders().contains(id)){
                if(error)*error="Elevator collider ID unavailable";
                return false;
            }
        }
        // Verify ids and complete registration before exposing the scene.
        std::vector<uint32_t> registered;
        const float W=generated.building.constructionSize.width;
        const float D=generated.building.constructionSize.depth;
        for(const auto& [feature,lift]:lifts){
            const auto it=colliderIds.find(feature);
            if(it==colliderIds.end()||it->second==0||
               !colliders_.registerPlatform(spatial,navmesh,feature,it->second,
                   lift.platformPose(),W,D,origin,yaw)){
                for(const auto rollback:registered)
                    (void)colliders_.remove(spatial,navmesh,rollback);
                if(error)*error="Could not register dynamic elevator collider";
                return false;
            }
            registered.push_back(feature);
        }
        host_=std::move(staged);
        width_=W;depth_=D;origin_=origin;yaw_=yaw;
        attached_=true;faulted_=false;
        if(error)error->clear();
        return true;
    }

    // Exclusive imported-geometry mode, initially vacant. The obstruction
    // callback belongs to the existing authoritative owner, not a client.
    // No generated collision, boarding, navigation links or network admission.
    // Rider map keys are raw packed entities; each BoxUpdate rigidGroup
    // must use authoredPassengerRigidGroup(Entity::fromPacked(key)).
    using PassengerBoxStage=std::function<bool(const world::SpatialWorld&,
        const std::map<uint64_t,uint32_t>&,int64_t,std::vector<world::BoxUpdate>&)>;
    using PassengerBoxCommitted=std::function<void(const world::SpatialWorld&,
        const std::vector<world::BoxUpdate>&)>;
    bool attachAuthored(world::SpatialWorld& spatial,nav::Mesh* navmesh,
                        const Json& doc,uint32_t feature,
                        const BuildingLiftAuthoredCollision::Ids& ids,
                        ObstructionProbe probe,std::string* error=nullptr,
                        const BuildingCirculationCheckpoint* restored=nullptr,
                        PassengerBoxStage restoreStage={},PassengerBoxCommitted restoreCommitted={}){
        auto fail=[&](const char* why){if(error)*error=why;return false;};
        if(attached_||!probe)return fail("Authored lift requires an unused scene and obstruction probe");
        auto layout=BuildingLiftAuthoredLayout::read(doc["motion"],feature,error);
        BuildingCirculationHost staged;
        if(!layout||!staged.initializeAuthored(*layout,feature,error))return false;
        const bool occupied=restored&&!restored->riders.empty();
        if((occupied&&(!restoreStage||!restoreCommitted))||
           (restored&&!staged.restoreCheckpoint(*restored)))
            return fail("Invalid authored checkpoint or missing occupied restore physics policy");
        auto resourceIdentity=doc.dump(0);
        auto owner=std::make_unique<BuildingLiftAuthoredCollision>();
        if(!owner->attach(spatial,doc,feature,staged.lifts().at(feature),ids,
                [navmesh](const world::Bounds& b){if(navmesh)markBuildingNavCollisionChanged(*navmesh,b);}))
            return fail("Authored lift collision registration failed");
        if(occupied){
            std::vector<world::BoxUpdate> boxes;
            bool valid=restoreStage(spatial,staged.riderBindings(),0,boxes);
            std::set<uint64_t> groups;
            if(valid)valid=owner->validatePassengerBoxes(boxes);
            if(valid)for(const auto& box:boxes){
                const auto& live=spatial.colliders().at(box.id).bounds;
                if(!box.rigidGroup||!staged.riderBindings().contains(box.rigidGroup-1)||
                   live.min.x!=box.bounds.min.x||live.min.y!=box.bounds.min.y||
                   live.min.z!=box.bounds.min.z||live.max.x!=box.bounds.max.x||
                   live.max.y!=box.bounds.max.y||live.max.z!=box.bounds.max.z){valid=false;break;}
                groups.insert(box.rigidGroup);
            }
            if(!valid||groups.size()!=staged.riderBindings().size()||
               owner->preflight(staged.lifts().at(feature),boxes)!=BuildingLiftAuthoredCollision::MotionCheck::Clear){
                owner->detach([navmesh](const world::Bounds& b){if(navmesh)markBuildingNavCollisionChanged(*navmesh,b);});
                return fail("Restored rider collider inventory or clearance invalid");
            }
        }
        host_=std::move(staged);authored_=std::move(owner);authoredWorld_=&spatial;
        authoredResourceIdentity_=std::move(resourceIdentity);
        authoredPassengers_=occupied;
        passengerBoxStage_=std::move(restoreStage);passengerBoxCommitted_=std::move(restoreCommitted);
        authoredFeature_=feature;obstructionProbe_=std::move(probe);
        attached_=true;faulted_=false;
        if(error)error->clear();
        return true;
    }
    // Exact serialized authored resource identity. Keep it separate from
    // transient collider IDs and generations, which are rebuilt on load.
    const std::string& authoredResourceIdentity()const noexcept{return authoredResourceIdentity_;}
    bool authoredMode()const noexcept{return bool(authored_);}
    std::optional<std::map<uint32_t,world::Bounds>> verifiedAuthoredBounds()const{
        if(!authored_||faulted_)return {};
        return authored_->verifiedBounds();
    }

    bool usesSpatialWorld(const world::SpatialWorld& spatial)const noexcept{
        return !authored_||authoredWorld_==&spatial;
    }
    const BuildingLiftAuthoredFrame* authoredFrame()const noexcept{
        return authored_&&!faulted_&&authored_->published()?&*authored_->published():nullptr;
    }
    // Native owner opt-in; admission and actor collision synchronization
    // are responsibilities of the existing ECS/physics owner.
    // Optional native physics owner integration. Stage must be read-only;
    // committed must not throw and refreshes the owner's collider leases.
    bool configureAuthoredPassengerPhysics(PassengerBoxStage stage,PassengerBoxCommitted committed){
        if(!authored_||faulted_||!host_.riderBindings().empty()||!stage||!committed)return false;
        passengerBoxStage_=std::move(stage);passengerBoxCommitted_=std::move(committed);
        return true;
    }
    // Native admission preflight: the trusted stage callback must accept a
    // prospective rider inventory even before its new ECS marker is set.
    bool validateAuthoredPassengerInventory(const std::map<uint64_t,uint32_t>& proposed)const{
        if(!authored_||faulted_||!authoredWorld_||!passengerBoxStage_||
           proposed.size()>lib::systems::BuildingLiftController::kMaxPassengers)return false;
        const auto& lift=host_.lifts().at(authoredFeature_);
        std::vector<world::BoxUpdate> boxes;
        if(!passengerBoxStage_(*authoredWorld_,proposed,0,boxes)||
           !authored_->validatePassengerBoxes(boxes))return false;
        std::set<uint64_t> groups;
        for(const auto& update:boxes){
            if(!update.rigidGroup)return false;
            const auto group=proposed.find(update.rigidGroup-1);
            if(group==proposed.end()||group->second!=authoredFeature_)return false;
            const auto& b=authoredWorld_->colliders().at(update.id).bounds;
            if(update.bounds.min.x!=b.min.x||update.bounds.min.y!=b.min.y||
               update.bounds.min.z!=b.min.z||update.bounds.max.x!=b.max.x||
               update.bounds.max.y!=b.max.y||update.bounds.max.z!=b.max.z)return false;
            groups.insert(update.rigidGroup);
        }
        return groups.size()==proposed.size()&&
            authored_->preflight(lift,boxes)==BuildingLiftAuthoredCollision::MotionCheck::Clear;
    }
    bool enableAuthoredPassengers(){
        if(!authored_||faulted_||!host_.riderBindings().empty())return false;
        authoredPassengers_=true;return true;
    }
    bool authoredPassengerLanding(uint32_t feature,uint32_t floor)const{
        if(!authoredPassengers_||!authoredFrame()||feature!=authoredFeature_)return false;
        const auto& lift=host_.lifts().at(feature);
        return lift.readyAt(floor);
    }
    bool admitsAuthoredPassenger(uint32_t feature,uint32_t floor,
                                 const world::Bounds& body,Real feetTolerance)const{
        return authoredPassengerLanding(feature,floor)&&
            authored_->admitsPassenger(host_.lifts().at(feature),body,feetTolerance);
    }
    bool fitsAuthoredLandingPassage(uint32_t feature,uint32_t floor,
                                    const world::Bounds& from,const world::Bounds& to)const{
        return authoredPassengerLanding(feature,floor)&&
            authored_->fitsLandingPassage(host_.lifts().at(feature),floor,from,to);
    }
    bool hasClearAuthoredLanding(uint32_t feature,uint32_t floor,
                                 const world::Bounds& from,const world::Bounds& to,
                                 uint32_t actorId,uint64_t actorGeneration,Real tolerance)const{
        return authoredPassengerLanding(feature,floor)&&
            authored_->hasClearSupportedLanding(host_.lifts().at(feature),floor,from,to,
                                               actorId,actorGeneration,tolerance);
    }
    bool requestAuthoredDestination(uint32_t feature,uint32_t floor){
        if(!authoredPassengers_||!authoredFrame()||feature!=authoredFeature_)return false;
        const auto& lift=host_.lifts().at(feature);
        return lift.readyAt(lift.snapshot().currentFloor)&&
            host_.requestLiftDestination(feature,floor);
    }
    bool callAuthored(uint32_t floor){
        if(!authored_||faulted_||!host_.riderBindings().empty())return false;
        const auto& lift=host_.lifts().at(authoredFeature_);
        return lift.snapshot().passengerCount==0&&lift.readyAt(lift.snapshot().currentFloor)&&
            host_.callLift(authoredFeature_,floor);
    }

    // Optional physical landing doors: game supplies collision IDs from its
    // own allocation pool. Open landings contain no door leaf AABBs.
    // The scene remains usable without doors for headless/server prototypes,
    // but runtime boarding must also use physical actor volume validation.
    bool attachDoors(world::SpatialWorld& spatial,nav::Mesh* navmesh,
                     const std::map<BuildingLiftDoorKey,BuildingLiftDoorIds>& ids,
                     std::string* error=nullptr){
        if(!attached_||faulted_||authored_||doors_.enabled()){
            if(error)*error="Scene unavailable or doors already attached";
            return false;
        }
        return doors_.attach(spatial,navmesh,host_.graph(),host_.lifts(),
                             ids,width_,depth_,origin_,yaw_,error);
    }
    bool doorsOpenAt(uint32_t feature,uint32_t floor)const {
        if(!attached_||faulted_||authored_)return false; // imported boarding not admitted
        const auto it=host_.lifts().find(feature);
        return it!=host_.lifts().end()&&it->second.readyAt(floor)&&
               (!doors_.enabled()||doors_.openAt(feature,floor));
    }

    // Authoritative world update: after advancing one bounded tick, publish
    // all dynamic platform collision positions. If any update fails, freeze
    // lift commands (fail closed) rather than claiming a valid navmesh route.
    // The caller must reconcile the source collider and reattach the scene.
    BuildingSceneUpdate update(world::SpatialWorld& spatial,
                               nav::Mesh* navmesh,uint32_t elapsedMs){
        BuildingSceneUpdate result;
        if(!attached_||faulted_||elapsedMs==0||elapsedMs>1000){
            result.published=false;
            result.error=(!attached_?"Circulation scene is not attached":
                faulted_?"Circulation scene needs collision reconciliation":
                "Tick delta must be 1..1000ms");
            return result;
        }
        if(authored_){
            auto fail=[&](const char* why){
                result.published=false;result.error=why;faulted_=true;
                if(navmesh)navmesh->markAllDirty();
                return result;
            };
            if(!usesSpatialWorld(spatial)||!obstructionProbe_||(!authoredPassengers_&&!host_.riderBindings().empty())||
               host_.lifts().size()!=1||!host_.lifts().contains(authoredFeature_))
                return fail("Authored lift owner or occupancy invalid");
            using MotionCheck=BuildingLiftAuthoredCollision::MotionCheck;
            uint32_t remaining=elapsedMs;
            while(remaining){
                const auto& lift=host_.lifts().at(authoredFeature_);
                if(lift.snapshot().passengerCount!=host_.riderBindings().size()||
                   (!authoredPassengers_&&lift.snapshot().passengerCount))
                    return fail("Authored passenger ownership invalid");
                const bool closing=lift.snapshot().phase==BuildingLiftPhase::Closing;
                auto preview=lift;
                bool reopen=closing&&obstructionProbe_(authoredFeature_,lift.snapshot().currentFloor);
                if(reopen)preview.reverseClosing();
                auto budget=[&](const auto& controller){
                    const auto& state=controller.snapshot();
                    if(state.phase==BuildingLiftPhase::Closing||state.phase==BuildingLiftPhase::Opening)
                        return std::min(remaining,lib::systems::BuildingLiftController::kDoorTimeMs-state.phaseElapsedMs);
                    return remaining;
                };
                auto step=budget(preview);
                if(!step)return fail("Invalid authored phase budget");
                preview.advance(step);
                std::vector<world::BoxUpdate> riderBoxes;
                auto stageBoxes=[&](){
                    riderBoxes.clear();
                    const auto delta=preview.snapshot().platformYmm-lift.snapshot().platformYmm;
                    if(!passengerBoxStage_)return true;
                    if(!passengerBoxStage_(spatial,host_.riderBindings(),delta,riderBoxes)||
                       !authored_->validatePassengerBoxes(riderBoxes))return false;
                    std::set<uint64_t> groups;
                    const auto dy=Real::fromRatio(delta,1000);
                    for(const auto& update:riderBoxes){
                        if(!update.rigidGroup||!host_.riderBindings().contains(update.rigidGroup-1))return false;
                        const auto& old=spatial.colliders().at(update.id).bounds;
                        if(update.bounds.min.x!=old.min.x||update.bounds.max.x!=old.max.x||
                           update.bounds.min.z!=old.min.z||update.bounds.max.z!=old.max.z||
                           update.bounds.min.y!=old.min.y+dy||update.bounds.max.y!=old.max.y+dy)
                            return false;
                        groups.insert(update.rigidGroup);
                    }
                    return groups.size()==host_.riderBindings().size();
                };
                if(!stageBoxes())return fail("Authored passenger physics staging failed");
                auto checked=authored_->preflight(preview,riderBoxes);
                if(checked==MotionCheck::Obstructed&&closing&&!reopen){
                    preview=lift;
                    preview.reverseClosing();
                    step=budget(preview);
                    if(!step)return fail("Invalid authored reversal budget");
                    preview.advance(step);
                    if(!stageBoxes())return fail("Authored passenger physics reversal staging failed");
                    checked=authored_->preflight(preview,riderBoxes);
                    reopen=true;
                }
                if(checked!=MotionCheck::Clear)
                    return fail(checked==MotionCheck::Obstructed?
                        "Authored lift swept obstruction":"Authored lift ownership preflight failed");
                if(!authored_->synchronize(preview,
                        [navmesh](const world::Bounds& b){if(navmesh)markBuildingNavCollisionChanged(*navmesh,b);},riderBoxes))
                    return fail("Authored lift collision publication failed");
                if(reopen)host_.reverseLiftDoorClosing(authoredFeature_);
                auto tick=host_.advance(step);
                if(passengerBoxCommitted_&&!riderBoxes.empty())
                    passengerBoxCommitted_(spatial,riderBoxes);
                // Earlier committed substeps remain authoritative if a later
                // substep fails. Never expose the rejected substep's events.
                result.tick.graphRevision=tick.graphRevision;
                result.tick.events.insert(result.tick.events.end(),tick.events.begin(),tick.events.end());
                result.tick.platformMovements.insert(result.tick.platformMovements.end(),
                    tick.platformMovements.begin(),tick.platformMovements.end());
                result.publishedPlatforms.insert(result.publishedPlatforms.end(),
                    tick.platformMovements.begin(),tick.platformMovements.end());
                result.tick.riderMovements.insert(result.tick.riderMovements.end(),
                    tick.riderMovements.begin(),tick.riderMovements.end());
                result.publishedRiders.insert(result.publishedRiders.end(),
                    tick.riderMovements.begin(),tick.riderMovements.end());
                remaining-=step;
            }
            result.navDirty=navmesh&&navmesh->dirty();
            return result;
        }
        // Door closing is fail-closed for gameplay: with physical landing
        // doors enabled the scene MUST have an authoritative obstruction
        // probe. We refuse to advance any lift while no sensor is installed.
        if(doors_.enabled()&&!obstructionProbe_){
            result.published=false;
            result.error="Physical lift door safety probe is required";
            return result;
        }
        if(obstructionProbe_)for(const auto& [feature,lift]:host_.lifts()){
            if(lift.snapshot().phase!=BuildingLiftPhase::Closing)continue;
            if(obstructionProbe_(feature,lift.snapshot().currentFloor))
                host_.interruptLiftDoorClosing(feature);
        }
        result.tick=host_.advance(elapsedMs);
        // Before publishing new cabin/rider poses, commit landing-door
        // transitions to the same SpatialWorld. A door collision failure
        // invalidates navigation and suppresses this tick's actor poses.
        if(doors_.enabled()&&
           !doors_.synchronize(spatial,navmesh,host_.lifts())){
            result.published=false;
            result.error="Could not synchronize lift landing door collision";
            faulted_=true;
            if(navmesh)navmesh->markAllDirty();
            return result;
        }
        for(const auto& motion:result.tick.platformMovements){
            if(!colliders_.applyMovement(spatial,navmesh,motion)){
                result.published=false;
                result.error="Dynamic platform collider update rejected; navigation is invalid";
                faulted_=true;
                host_.takeLiftOffline(motion.featureIndex,true);
                if(navmesh)navmesh->markAllDirty();
                break;
            }
            result.publishedPlatforms.push_back(motion);
            for(const auto& rider:result.tick.riderMovements)
                if(rider.liftFeature==motion.featureIndex &&
                   rider.revision==motion.revision)
                    result.publishedRiders.push_back(rider);
            result.navDirty=navmesh&&navmesh->dirty();
        }
        // On a partial failure, already-published platform/rider pairs remain
        // authoritative. Unpublished movements MUST NOT be applied to actor
        // transforms or rendering. The host stays faulted until reattached.
        return result;
    }

    // Call after the caller has refreshed navmesh from its own authoritative
    // collision-backed nav::Source. No implicit rebuilding on the render
    // thread. A stale nav revision will otherwise reject route queries.
    bool rebuildNavigation(const nav::Mesh& mesh,std::string* error=nullptr){
        if(!attached_||faulted_||authored_||mesh.dirty()){
            if(error)*error="Circulation scene unavailable or navmesh dirty";
            return false;
        }
        return host_.rebuildNavigation(mesh,error);
    }

    // Removes exactly the registered dynamic collider IDs. Static generated
    // building collision, assets and ECS entities remain owned by the game.
    void detach(world::SpatialWorld& spatial,nav::Mesh* navmesh){
        if(!attached_)return;
        if(authored_){
            if(!usesSpatialWorld(spatial)){fault(navmesh);return;}
            if(!authored_->detach([navmesh](const world::Bounds& b){if(navmesh)markBuildingNavCollisionChanged(*navmesh,b);})&&navmesh)
                navmesh->markAllDirty();
            authored_.reset();authoredWorld_=nullptr;authoredFeature_=0;authoredPassengers_=false;authoredResourceIdentity_.clear();
            passengerBoxStage_={};passengerBoxCommitted_={};
            host_.clear();attached_=false;faulted_=false;obstructionProbe_={};
            return;
        }
        doors_.detach(spatial,navmesh);
        std::vector<uint32_t> ids;
        for(const auto& [feature,lift]:host_.lifts()){
            (void)lift;ids.push_back(feature);
        }
        for(const auto feature:ids)
            (void)colliders_.remove(spatial,navmesh,feature);
        host_.clear();
        attached_=false;faulted_=false;
        obstructionProbe_={};
    }
    // An ECS rider/transform publication failure must also stop the
    // navigation owner: the cabin's collision and actor state diverged.
    void fault(nav::Mesh* navmesh){
        faulted_=true;
        if(navmesh)navmesh->markAllDirty();
    }
    bool attached()const noexcept{return attached_;}
    bool faulted()const noexcept{return faulted_;}

private:
    BuildingCirculationHost host_;
    BuildingLiftColliderOwner colliders_;
    BuildingLiftDoorOwner doors_;
    std::unique_ptr<BuildingLiftAuthoredCollision> authored_;
    world::SpatialWorld* authoredWorld_=nullptr;
    uint32_t authoredFeature_=0;
    std::string authoredResourceIdentity_;
    bool authoredPassengers_=false;
    PassengerBoxStage passengerBoxStage_;
    PassengerBoxCommitted passengerBoxCommitted_;
    ObstructionProbe obstructionProbe_;
    Vec3 origin_{};
    float width_=0,depth_=0;
    uint32_t yaw_=0;
    bool attached_=false,faulted_=false;
};
} // namespace aiverse::building
