#include "engine/buildings/BuildingCirculationEcsScene.h"
#include <iostream>
#include <stdexcept>
using namespace aiverse;
using namespace aiverse::building;
struct TestBody{Vec3 pos{};};
void check(bool v,const char* why){if(!v)throw std::runtime_error(why);}
int main(int argc,char** argv){
    check(argc==2,"fixture");
    auto doc=Json::parseFile(argv[1]);
    BuildingLiftAuthoredCollision::Ids ids;
    uint32_t next=100;
    for(const auto& row:doc["boxes"].items()){
        auto& v=ids[row["id"].str()];
        for(size_t i=0;i<row["boundsMm"].size();++i)v.push_back(next++);
    }
    World ecs;auto actor=ecs.create();ecs.add<TestBody>(actor,TestBody{});
    check(actor.valid()&&actor.packed()==0,"fixture must exercise first live ECS entity");
    check(authoredPassengerRigidGroup(actor)==1&&authoredPassengerRigidGroup(kNullEntity)==0,
          "live entity zero must not alias independent physics group");

    world::SpatialWorld spatial;
    for(uint32_t i=10000;i<20000;++i)
        check(spatial.add({i,{{Real::fromInt(i),20_fx,0_fx},{Real::fromInt(i+1),21_fx,1_fx}}}),"background");
    auto unrelated=spatial.colliderGeneration(10000);
    BuildingCirculationEcsScene<TestBody> owner;
    bool blocked=true;unsigned checks=0;
    auto sensor=[&](uint32_t feature,uint32_t floor){check(feature==17&&floor==0,"probe identity");++checks;return blocked;};
    check(!owner.attachAuthored(ecs,spatial,nullptr,doc,17,ids,7,{}),"sensor required");
    check(owner.attachAuthored(ecs,spatial,nullptr,doc,17,ids,7,sensor),"authored ECS scene");
    check(owner.scene().authoredFrame()&&!owner.board(actor,17)&&!owner.scene().doorsOpenAt(17,0),"no unverified boarding");
    const auto cabin=owner.scene().host().lifts().at(17).entity();
    check(ecs.has<BuildingLiftCabin>(cabin)&&ecs.get<BuildingLiftCabin>(cabin).sceneId==7,"cabin entity");
    auto preview=owner.scene().host().lifts().at(17);
    check(preview.call(1)&&ecs.get<BuildingLiftCabin>(cabin).state.phase==BuildingLiftPhase::Open,"isolated preflight");
    check(!owner.attachLandingDoors(spatial,nullptr,{}),"no generated duplicate");
    check(owner.callAuthored(1)&&owner.advance(spatial,nullptr,100).complete&&checks==1,"obstruction interrupts");
    check(owner.scene().host().lifts().at(17).readyAt(0),"still at lower floor");
    blocked=false;
    check(owner.callAuthored(1),"retry");
    for(int i=0;i<100&&!owner.scene().host().lifts().at(17).readyAt(1);++i)
        check(owner.advance(spatial,nullptr,100).complete,"publish tick");
    check(owner.scene().host().lifts().at(17).readyAt(1)&&owner.scene().authoredFrame()&&spatial.colliderGeneration(10000)==unrelated,"arrived with large world");
    BuildingCirculationCheckpoint saved;
    check(owner.captureCheckpoint(saved),"vacant checkpoint");
    std::vector<uint8_t> frame;
    check(!owner.captureServerSnapshot(1,frame),"no incompatible replica");
    owner.detach(spatial,nullptr);
    check(!ecs.alive(cabin),"cabin retired");
    check(spatial.colliders().size()==10000,"detach preserves unrelated");
    check(owner.attachAuthored(ecs,spatial,nullptr,doc,17,ids,7,sensor,nullptr,&saved),"restore vacant checkpoint");
    check(owner.scene().host().lifts().at(17).readyAt(1),"restore upper");
    auto leaf=ids.at("c-opening-left").front();spatial.remove(leaf);
    check(!owner.advance(spatial,nullptr,100).complete&&!owner.scene().authoredFrame()&&!owner.callAuthored(0),"fault closes publication");
    owner.detach(spatial,nullptr);
    check(spatial.colliders().size()==10000&&ecs.alive(actor),"no unrelated mutation");
    BuildingCirculationEcsScene<TestBody> sweptOwner;
    check(sweptOwner.attachAuthored(ecs,spatial,nullptr,doc,17,ids,8,sensor),"sweep scene");
    const auto bounds=spatial.colliders().at(leaf).bounds;
    check(spatial.add({42,bounds}),"foreign blocker");
    const auto foreign=spatial.colliderGeneration(42);
    std::map<uint32_t,uint64_t> generations;
    for(const auto& [node,colliderIds]:ids)
        for(auto id:colliderIds)generations.emplace(id,spatial.colliderGeneration(id));
    check(sweptOwner.callAuthored(1),"sweep trip");
    check(sweptOwner.advance(spatial,nullptr,100).complete,"closing cancelled before movement");
    check(sweptOwner.scene().host().lifts().at(17).readyAt(0),"reopened at lower floor");
    for(const auto& [id,generation]:generations)
        check(spatial.colliderGeneration(id)==generation,"no rejected collision publication");
    spatial.remove(42);
    check(sweptOwner.callAuthored(1),"retry after blocker removal");
    check(sweptOwner.advance(spatial,nullptr,200).complete,"partial closing");
    const auto& partial=sweptOwner.scene().host().lifts().at(17).snapshot();
    check(partial.phaseElapsedMs==200,"closing progress");
    blocked=true;
    check(sweptOwner.advance(spatial,nullptr,50).complete,"smooth reversal");
    const auto& reversed=sweptOwner.scene().host().lifts().at(17).snapshot();
    check(reversed.phaseElapsedMs==500,"opening fraction preserved");
    check(sweptOwner.advance(spatial,nullptr,150).complete,"finish reopening");
    check(sweptOwner.scene().host().lifts().at(17).readyAt(0),"open after reversal");
    blocked=false;
    const auto lower=sweptOwner.scene().host().lifts().at(17).snapshot().platformYmm;
    check(sweptOwner.callAuthored(1),"cross-phase trip");
    check(sweptOwner.advance(spatial,nullptr,1000).complete,"cross-phase budget");
    check(sweptOwner.scene().host().lifts().at(17).snapshot().platformYmm==lower+490,
          "350ms travel after 650ms closing");
    sweptOwner.detach(spatial,nullptr);
    check(spatial.colliders().size()==10000&&foreign!=0,"cleanup");
    BuildingCirculationEcsScene<TestBody> passengerOwner;
    check(passengerOwner.attachAuthored(ecs,spatial,nullptr,doc,17,ids,9,sensor),"passenger scene");
    check(!passengerOwner.boardAuthored(actor,17),"admission disabled by default");
    bool admit=false,leave=false;
    auto boarding=[&](Entity e,const TestBody&,uint32_t feature,uint32_t floor){
        return admit&&e==actor&&feature==17&&floor==0;
    };
    auto exiting=[&](Entity e,const TestBody&,uint32_t feature,uint32_t floor){
        return leave&&e==actor&&feature==17&&floor==1;
    };
    check(passengerOwner.enableAuthoredPassengers(boarding,exiting),"passenger policy");
    check(!passengerOwner.boardAuthored(actor,17),"denied boarding");
    admit=true;
    check(passengerOwner.boardAuthored(actor,17),"board actor");
    check(!passengerOwner.boardAuthored(actor,17),"no double boarding");
    check(!passengerOwner.canUnload(),"occupied scene cannot unload");
    check(!passengerOwner.captureCheckpoint(saved),"occupied checkpoint not supported");
    using Owner=BuildingCirculationEcsScene<TestBody>;
    Owner::BuildingAuthoredLiftCheckpoint occupied,decoded;
    check(passengerOwner.captureAuthoredCheckpoint(occupied),"content-bound occupied capture");
    std::string encoded,reencoded;
    check(Owner::encodeAuthoredCheckpoint(occupied,encoded),"checkpoint encode");
    check(Owner::decodeAuthoredCheckpoint(encoded,decoded),"checkpoint decode");
    check(decoded.circulation.riders.contains(0)&&decoded.appliedRevisions.contains(0)&&
          decoded.riderPositions.contains(0),"zero-packed actor preserved in all checkpoint tables");
    check(Owner::encodeAuthoredCheckpoint(decoded,reencoded)&&encoded==reencoded,
          "deterministic checkpoint roundtrip");
    check(Owner::validateAuthoredCheckpoint(ecs,doc,9,decoded),"validate decoded rider state");
    check(!Owner::validateAuthoredCheckpoint(ecs,doc,10,decoded),"reject different scene");
    check(!Owner::decodeAuthoredCheckpoint(encoded.substr(0,encoded.size()-1),decoded),
          "reject truncated checkpoint");
    check(!Owner::decodeAuthoredCheckpoint(encoded+"x",decoded),"reject trailing bytes");
    auto corrupt=encoded;corrupt[0]='X';
    check(!Owner::decodeAuthoredCheckpoint(corrupt,decoded),"reject wrong magic");
    check(Owner::encodeAuthoredCheckpoint(decoded,reencoded)&&encoded==reencoded,
          "failed decode preserves destination");

    const auto startY=ecs.get<TestBody>(actor).pos.y;
    const auto startPlatform=passengerOwner.scene().host().lifts().at(17).snapshot().platformYmm;
    check(passengerOwner.requestAuthoredDestination(actor,17,1),"rider destination");
    check(!passengerOwner.exitAuthored(actor,17,0),"no exit during closing");
    for(int i=0;i<100&&!passengerOwner.scene().host().lifts().at(17).readyAt(1);++i)
        check(passengerOwner.advance(spatial,nullptr,1000).complete,"passenger tick");
    const auto& arrived=passengerOwner.scene().host().lifts().at(17);
    check(arrived.readyAt(1),"passenger arrived");
    check(fxAbs(ecs.get<TestBody>(actor).pos.y-startY-
        buildingFixedMm(arrived.snapshot().platformYmm-startPlatform))<=buildingFixedMm(1),
        "actor follows committed platform");
    check(!passengerOwner.exitAuthored(actor,17,1),"denied exit");
    leave=true;
    check(passengerOwner.exitAuthored(actor,17,1),"exit actor");
    check(!ecs.get<BuildingLiftPassenger>(actor).attached&&passengerOwner.canUnload(),"release");
    passengerOwner.detach(spatial,nullptr);
    check(spatial.colliders().size()==10000,"passenger cleanup");
    // Mid-trip restore: compare the same next tick with uninterrupted
    // execution. Rebuild actor collider leases rather than persisting IDs.
    Owner baseline;
    check(baseline.attachAuthored(ecs,spatial,nullptr,doc,17,ids,10,sensor),"restore fixture scene");
    const auto floorBox=spatial.colliders().at(ids.at("c-floor").front()).bounds;
    const auto cx=(floorBox.min.x+floorBox.max.x)/2_fx;
    const auto cz=(floorBox.min.z+floorBox.max.z)/2_fx;
    const auto y=floorBox.max.y+buildingFixedMm(5);
    ecs.get<TestBody>(actor).pos={cx,y,cz};
    const auto r=buildingFixedMm(100),h=buildingFixedMm(300);
    world::Bounds first{{cx-r,y,cz-r},{cx+r,y+h,cz+r}};
    world::Bounds second{{cx-r,y+h/2_fx,cz-r},{cx+r,y+h+h/2_fx,cz+r}};
    check(spatial.add({51,first})&&spatial.add({52,second}),"compound rider boxes");
    std::map<uint32_t,uint64_t> riderLeases{{51,spatial.colliderGeneration(51)},
                                            {52,spatial.colliderGeneration(52)}};
    auto policy=[&](Entity e,const TestBody&,uint32_t feature,uint32_t){return e==actor&&feature==17;};
    auto lookup=[&](Entity e,const TestBody&)->std::optional<std::vector<Owner::AuthoredPhysicsLease>>{
        if(e!=actor)return {};
        std::vector<Owner::AuthoredPhysicsLease> out;
        for(const auto& [id,gen]:riderLeases)out.push_back({id,gen});
        return out;
    };
    auto refresh=[&](uint32_t id,uint64_t gen){riderLeases.at(id)=gen;};
    check(baseline.enableAuthoredPassengers(policy,policy)&&
          baseline.configureAuthoredCompoundPhysicsAdapter(lookup,refresh),"compound rider policy");
    check(baseline.boardAuthored(actor,17)&&baseline.requestAuthoredDestination(actor,17,1),"compound trip");
    WorldAccessAudit audit;
    ecs.setAccessAudit(&audit);
    check(baseline.advance(spatial,nullptr,1000).complete,"mid-trip checkpoint tick");
    ecs.setAccessAudit(nullptr);
    auto access=Owner::advanceAccess();
    for(auto id:audit.components)check(access.mayWrite(id),"declared cabin writes");
    for(auto id:audit.reads)check(access.mayRead(id),"declared cabin reads");
    check(!audit.structural&&audit.resources.empty()&&!audit.components.empty(),"nonstructural lift step");
    Owner::BuildingAuthoredLiftCheckpoint mid,expected,actual;
    check(baseline.captureAuthoredCheckpoint(mid),"capture moving cabin");
    check(mid.circulation.lifts.at(17).state.phase==lib::systems::BuildingLiftPhase::Traveling,"saved in travel");
    const auto live=baseline.scene().host().lifts().at(17).entity();
    check(ecs.get<BuildingLiftCabin>(live).state.passengerCount==1,"live passenger count");
    World snapshot=ecs;
    first=spatial.colliders().at(51).bounds;
    second=spatial.colliders().at(52).bounds;
    check(baseline.advance(spatial,nullptr,137).complete&&baseline.captureAuthoredCheckpoint(expected),
          "uninterrupted next tick");
    const auto expectedFirst=spatial.colliders().at(51).bounds;
    const auto expectedSecond=spatial.colliders().at(52).bounds;
    ecs=std::move(snapshot);
    baseline.detach(spatial,nullptr,false,true);
    const auto midPos=ecs.get<TestBody>(actor).pos;
    spatial.remove(51);spatial.remove(52);
    check(spatial.add({53,first})&&spatial.add({54,second}),"recreated rider shapes");
    riderLeases={{53,spatial.colliderGeneration(53)},{54,spatial.colliderGeneration(54)}};
    auto stage=[&](const world::SpatialWorld& w,const std::map<uint64_t,uint32_t>& riders,
                   int64_t delta,std::vector<world::BoxUpdate>& updates){
        if(riders.size()!=1||!riders.contains(actor.packed()))return false;
        for(const auto& [id,gen]:riderLeases){
            auto box=w.colliders().at(id).bounds;
            box.min.y+=buildingFixedMm(delta);box.max.y+=buildingFixedMm(delta);
            updates.push_back({id,gen,box,authoredPassengerRigidGroup(actor)});
        }
        return true;
    };
    auto committed=[&](const world::SpatialWorld& w,const std::vector<world::BoxUpdate>& updates){
        for(const auto& u:updates)refresh(u.id,w.colliderGeneration(u.id));
    };
    Owner resumed;
    check(Owner::encodeAuthoredCheckpoint(mid,encoded)&&Owner::decodeAuthoredCheckpoint(encoded,decoded),
          "moving checkpoint wire roundtrip");
    check(resumed.restoreAuthoredCheckpoint(ecs,spatial,nullptr,doc,17,ids,10,decoded,
          sensor,policy,policy,stage,committed),"restore occupied cabin");
    check(resumed.scene().host().lifts().at(17).entity()==live&&ecs.countExisting<BuildingLiftCabin>()==1,
          "restored identity without duplicate cabin");
    check(ecs.get<TestBody>(actor).pos.y==midPos.y,"no replay at restore");
    check(resumed.advance(spatial,nullptr,137).complete&&resumed.captureAuthoredCheckpoint(actual),
          "resume next tick");
    check(Owner::encodeAuthoredCheckpoint(expected,encoded)&&
          Owner::encodeAuthoredCheckpoint(actual,reencoded)&&encoded==reencoded,"identical resumed state");
    check(spatial.colliders().at(53).bounds.min.y==expectedFirst.min.y&&
          spatial.colliders().at(54).bounds.max.y==expectedSecond.max.y,"identical compound displacement");
    resumed.detach(spatial,nullptr);
    spatial.remove(53);spatial.remove(54);
    check(spatial.colliders().size()==10000,"restore cleanup");
    Owner stale;
    check(stale.attachAuthored(ecs,spatial,nullptr,doc,17,ids,11,sensor),"stale fixture");
    auto dead=stale.scene().host().lifts().at(17).entity();
    ecs.destroy(dead);
    auto replacement=ecs.create();
    check(!stale.advance(spatial,nullptr,100).complete,"missing cabin blocks movement");
    stale.detach(spatial,nullptr);
    check(ecs.alive(replacement),"detach preserves unrelated generation");
    std::cout<<"PASS authored ECS lift, obstruction, reversal, passenger transport and fault\n";
}
