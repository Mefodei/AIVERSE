#pragma once
// Checkpoint archive adapters for the existing Simulation persistent ECS
// registry. Only server/local saves, never the client snapshot wire protocol.
#include "engine/buildings/BuildingCirculationHost.h"
#include "engine/buildings/BuildingCirculationEcsScene.h"
#include "engine/sim/Simulation.h"
namespace aiverse::lib::systems {
inline void io(Archive& a,BuildingLiftCabin& c){
    a(c.sceneId,c.state.featureIndex);
    if(!c.sceneId)a.fail();
}
inline void io(Archive& a,BuildingLiftCheckpoint& c){
    auto& s=c.state;
    a(s.featureIndex,s.phase,s.currentFloor,s.targetFloor,s.platformYmm,
      s.phaseElapsedMs,s.revision,s.passengerCount,c.travelRemainder);
    if(!s.revision||s.phase>BuildingLiftPhase::Offline||
       s.passengerCount>BuildingLiftController::kMaxPassengers||
       c.travelRemainder<0||c.travelRemainder>=1000)a.fail();
}
}
namespace aiverse::building {
inline void io(Archive& a,BuildingCirculationCheckpoint& c){
    a(c.lifts,c.riders);
    if(c.lifts.size()>64||c.riders.size()>512)a.fail();
}
struct BuildingLiftWorldCheckpoints {
    std::map<uint64_t,BuildingCirculationCheckpoint> scenes;
};
inline void io(Archive& a,BuildingLiftWorldCheckpoints& c){
    a(c.scenes);
    if(c.scenes.size()>256||c.scenes.contains(0))a.fail();
}
// Validate the decoded checkpoint against actual ECS entity generations
// before Simulation commits a native persistent load.
inline bool validateBuildingLiftCheckpoints(const World& world,std::string& error){
    const auto* all=world.resourceConst<BuildingLiftWorldCheckpoints>();
    if(!all){error="Missing lift checkpoint resource";return false;}
    std::set<std::pair<uint64_t,uint32_t>> cabins;
    bool unique=true;
    world.eachExistingConst<BuildingLiftCabin>([&](Entity,const BuildingLiftCabin& c){
        if(!cabins.emplace(c.sceneId,c.state.featureIndex).second)unique=false;
    });
    if(!unique){error="Duplicate ECS cabin identity";return false;}
    std::map<uint64_t,std::pair<uint64_t,uint32_t>> bindings;
    for(const auto& [scene,cp]:all->scenes){
        std::map<uint32_t,uint32_t> counts;
        for(const auto& [actor,feature]:cp.riders){
            const auto e=Entity::fromPacked(actor);
            const auto* marker=world.tryGetConst<BuildingLiftPassenger>(e);
            const auto it=cp.lifts.find(feature);
            if(!world.alive(e)||!marker||!marker->attached||marker->sceneId!=scene||
               marker->liftFeature!=feature||it==cp.lifts.end()||
               marker->lastAppliedRevision>it->second.state.revision||
               !bindings.emplace(actor,std::make_pair(scene,feature)).second){
                error="Lift rider checkpoint differs from ECS";return false;
            }
            ++counts[feature];
        }
        for(const auto& [feature,lift]:cp.lifts)
            if(!cabins.erase({scene,feature})||lift.state.featureIndex!=feature||lift.state.passengerCount!=counts[feature]){
                error="Lift passenger count or feature mismatch";return false;
            }
    }
    if(!cabins.empty()){error="Orphaned ECS cabin";return false;}
    bool valid=true;
    world.eachExistingConst<BuildingLiftPassenger>([&](Entity e,const BuildingLiftPassenger& marker){
        if(!marker.attached)return;
        auto it=bindings.find(e.packed());
        if(it==bindings.end()||it->second!=std::make_pair(marker.sceneId,marker.liftFeature))
            valid=false;
    });
    if(!valid)error="Orphaned ECS lift passenger";
    return valid;
}
// Separate opt-in schema: existing generated-only worlds keep their
// original checkpoint layout. The legacy table remains the rider index.
using AuthoredWorldLiftOwner=BuildingCirculationEcsScene<Transform>;
struct BuildingAuthoredLiftWorldCheckpoints {
    std::map<uint64_t,std::string> scenes; // bounded BLCP envelopes
};
inline void io(Archive& ar,BuildingAuthoredLiftWorldCheckpoints& all){
    constexpr size_t limit=64u*1024u*1024u;
    uint32_t count=uint32_t(all.scenes.size());
    ar(count);
    if(!ar.ok()||count>256){ar.fail();return;}
    size_t total=0;
    uint64_t previous=0;
    auto transfer=[&](uint64_t& id,std::string& bytes){
        uint32_t n=uint32_t(bytes.size());
        ar(id,n);
        if(!ar.ok()||!id||id<=previous||!n||n>16u*1024u*1024u+4096||
           n>limit-total||(!ar.writing()&&n>ar.remaining())){ar.fail();return;}
        previous=id;total+=n;
        if(!ar.writing())bytes.resize(n);
        ar.block(bytes.data(),n);
    };
    if(ar.writing()){
        for(auto& [key,bytes]:all.scenes){auto id=key;transfer(id,bytes);if(!ar.ok())return;}
    }else{
        BuildingAuthoredLiftWorldCheckpoints staged;
        for(uint32_t i=0;i<count;++i){
            uint64_t id=0;std::string bytes;
            transfer(id,bytes);if(!ar.ok())return;
            staged.scenes.emplace(id,std::move(bytes));
        }
        all=std::move(staged);
    }
}
inline bool validateBuildingAuthoredLiftCheckpoints(const World& world,std::string& error){
    const auto* all=world.resourceConst<BuildingAuthoredLiftWorldCheckpoints>();
    const auto* legacy=world.resourceConst<BuildingLiftWorldCheckpoints>();
    if(!all||!legacy){error="Missing authored lift checkpoint resource";return false;}
    for(const auto& [id,bytes]:all->scenes){
        AuthoredWorldLiftOwner::BuildingAuthoredLiftCheckpoint cp;
        const auto old=legacy->scenes.find(id);
        if(!AuthoredWorldLiftOwner::decodeAuthoredCheckpoint(bytes,cp)||cp.sceneId!=id||
           old==legacy->scenes.end()||old->second!=cp.circulation){
            error="Authored lift envelope differs from canonical rider index";return false;
        }
        for(const auto& [key,feature]:cp.circulation.riders){
            (void)feature;
            const auto actor=Entity::fromPacked(key);
            const auto* body=world.tryGetConst<Transform>(actor);
            const auto* marker=world.tryGetConst<BuildingLiftPassenger>(actor);
            const auto& p=cp.riderPositions.at(key);
            if(!world.alive(actor)||!body||!marker||marker->lastAppliedRevision!=cp.appliedRevisions.at(key)||
               body->pos.x!=p.x||body->pos.y!=p.y||body->pos.z!=p.z){
                error="Authored lift rider pose differs from ECS";return false;
            }
        }
    }
    return true;
}
inline void registerBuildingAuthoredLiftCheckpointPersistence(Simulation& sim){
    sim.registerPersistentResource<BuildingAuthoredLiftWorldCheckpoints>("building.lift.authored.checkpoints",1);
    sim.world().setResource<BuildingAuthoredLiftWorldCheckpoints>();
    sim.addPersistentLoadValidator("building.lift.authored.checkpoints",validateBuildingAuthoredLiftCheckpoints);
}
inline void registerBuildingLiftCheckpointPersistence(Simulation& sim){
    sim.registerPersistentComponent<BuildingLiftCabin>("building.lift.cabin",1);
    sim.registerPersistentComponent<BuildingLiftPassenger>("building.lift.passenger",1);
    sim.registerPersistentResource<BuildingLiftWorldCheckpoints>("building.lift.checkpoints",1);
    sim.world().setResource<BuildingLiftWorldCheckpoints>();
    sim.addPersistentLoadValidator("building.lift.checkpoints",validateBuildingLiftCheckpoints);
}
}
