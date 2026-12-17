#include "engine/mechanics/world/RegionLifecycleRuntime.h"
#include "tests/RuntimeAccess.h"
#include "engine/sim/Simulation.h"
#include "tests/AlwaysCheck.h"
#include <array>
#include <cstdint>
#include <iostream>
#include <map>
#include <memory>
#include <string>
#include <vector>

using namespace aiverse;
using namespace aiverse::world;

// This fixture registers its own position codec. A shipping GameModule
// reuses the existing Transform serializer instead of registering duplicates.
namespace aiverse {
inline void io(Archive& a,Transform& value) {
    a(value.pos,value.prevPos,value.yaw);
}
}
namespace fixture {
struct Brain {
    int32_t alert=0;
    std::string task;
    uint32_t tick=0;
};
inline void io(Archive& a,Brain& v) {a(v.alert,v.task,v.tick);}
struct Engine {
    int32_t wear=0;
    std::vector<int32_t> gearHistory;
};
inline void io(Archive& a,Engine& v) {a(v.wear,v.gearHistory);}
}
using fixture::Brain;
using fixture::Engine;

namespace {
constexpr Cell home{0,0,0};
const Vec3 placed{Real::fromInt(10),{},Real::fromInt(5)};

struct Host final {
    std::array<Entity,2> members{};
    bool scheduled=false;
    std::string name()const{return "region-cold-store-fixture";}
    void setup(Simulation& sim,const Json&,const Json&) {
        if (scheduled) {
            RegionDormancyController controller;
            AIVERSE_TEST_CHECK(controller.registerComponent<Brain>("test.region_brain"));
            RegionLifecycleRuntime::install(sim, std::move(controller));
        } else {
            registerRegionEntityLedger(sim);
            registerRegionStableIdentity(sim);
            registerRegionColdState(sim);
            sim.world().setResource<RegionEntityLedger>();
            sim.world().setResource<RegionColdStore>();
        }
        sim.registerPersistentComponent<Transform>("test.region_transform",1);
        sim.registerPersistentComponent<Brain>("test.region_brain",1);
        sim.registerPersistentComponent<Engine>("test.region_engine",1);
        auto& w=sim.world();
        auto& ledger=*w.resource<RegionEntityLedger>();
        for(size_t i=0;i<members.size();++i) {
            members[i]=w.create();
            w.add<Transform>(members[i],Transform{placed,placed,Real{}});
            AIVERSE_TEST_CHECK(RegionEcsBridge::bindNew(
                w,ledger,members[i],100+uint64_t(i),home));
            w.add<Brain>(members[i],Brain{int32_t(20+i),i?"passenger":"driving",0});
            w.add<Engine>(members[i],Engine{int32_t(i),{1,2,3,int32_t(i)}});
        }
    }
    void applyCommand(Simulation&,const Command&) {}
    void hashState(Simulation&,Hasher&) {}
    bool serializeState(Simulation&,Archive&){return true;}
    int result(Simulation&){return 0;}
};
std::unique_ptr<Simulation> makeSim() {
    auto sim=std::make_unique<Simulation>(SimConfig{},std::make_unique<Host>());
    sim->setup(Json::object(),Json::object());
    return sim;
}
std::array<Entity,2> members(Simulation& sim) {
    return sim.module().as<Host>().members;
}
RegionDormancyController controller() {
    RegionDormancyController result;
    AIVERSE_TEST_CHECK(result.registerComponent<Brain>("sample.brain",1));
    AIVERSE_TEST_CHECK(result.registerComponent<Engine>("sample.engine",1));
    AIVERSE_TEST_CHECK(!result.registerComponent<Brain>("sample.brain",1));
    return result;
}
std::string storeBytes(const RegionColdStore& original) {
    RegionColdStore value=original;
    std::string serialized;
    Archive a(&serialized);
    io(a,value);
    AIVERSE_TEST_CHECK(a.ok());
    return serialized;
}
void rejectPartialAndInvalidSave() {
    auto sim=makeSim();
    auto& w=sim->world();
    auto actors=members(*sim);
    auto* ledger=w.resource<RegionEntityLedger>();
    auto* cold=w.resource<RegionColdStore>();
    auto policy=controller();
    std::string error;

    // A group containing an unbound third party must reject the entire
    // operation: actor[0] must remain hot and the store empty.
    auto unbound=w.create();
    w.add<Transform>(unbound,Transform{placed,placed,Real{}});
    const std::array<Entity,2> invalidGroup{actors[0],unbound};
    const auto before=sim->checksum();
    AIVERSE_TEST_CHECK(!policy.parkGroup(w,*ledger,*cold,invalidGroup,home,&error));
    AIVERSE_TEST_CHECK(w.has<Brain>(actors[0]) && w.has<Engine>(actors[0]));
    AIVERSE_TEST_CHECK(!w.has<RegionDormant>(actors[0]) && cold->size()==0);
    AIVERSE_TEST_CHECK(sim->checksum()==before);

    // Native persistence must reject a valid-checksum save that contains
    // mismatched parked records and dormant ECS tags.
    AIVERSE_TEST_CHECK(policy.parkGroup(w,*ledger,*cold,actors,home,&error));
    w.remove<RegionDormant>(actors[0]);
    const auto inconsistent=sim->serialize();
    auto clean=makeSim();
    const auto originalHash=clean->checksum();
    AIVERSE_TEST_CHECK(!clean->deserialize(inconsistent,&error));
    AIVERSE_TEST_CHECK(clean->checksum()==originalHash);
}

void clockedGroup() {
    auto sim=makeSim();
    auto actors=members(*sim);
    std::swap(actors[0],actors[1]);
    auto& world=sim->world();
    auto policy=controller();
    const auto& ledger=*world.resourceConst<RegionEntityLedger>();
    auto& cold=*world.resource<RegionColdStore>();
    RegionDormancyController::ColdAdvancePlan plan;
    bool refuse=true;
    std::vector<uint64_t> calls;
    const auto update=[&](Brain& brain,RegionEntityId id,uint64_t elapsed){
        calls.push_back(id);
        if((refuse && id==101) || elapsed>1000)return false;
        brain.alert+=int32_t(elapsed);
        return true;
    };
    AIVERSE_TEST_CHECK(!plan.addElapsed("sample.brain",static_cast<uint32_t Brain::*>(nullptr),update));
    AIVERSE_TEST_CHECK(plan.addElapsed("sample.brain",&Brain::tick,update));
    AIVERSE_TEST_CHECK(!policy.validateCompletePlan(plan));
    AIVERSE_TEST_CHECK(plan.addPaused<Engine>("sample.engine"));
    AIVERSE_TEST_CHECK(policy.validateCompletePlan(plan));
    auto admit=[](const World&,Cell,std::span<const Entity>){return true;};
    AIVERSE_TEST_CHECK(!policy.parkGroupGuarded(world,ledger,cold,actors,home,1,plan,admit));
    AIVERSE_TEST_CHECK(policy.parkGroupGuarded(world,ledger,cold,actors,home,0,plan,admit));
    const auto before=sim->serialize();
    AIVERSE_TEST_CHECK(!policy.advanceGroup(world,ledger,cold,actors,home,10,plan));
    AIVERSE_TEST_CHECK(calls==std::vector<uint64_t>({100,101}));
    AIVERSE_TEST_CHECK(before==sim->serialize());
    refuse=false;
    calls.clear();
    const std::array duplicate{actors[0],actors[0]};
    AIVERSE_TEST_CHECK(!policy.advanceGroup(world,ledger,cold,duplicate,home,1,plan));
    AIVERSE_TEST_CHECK(!policy.advanceGroup(world,ledger,cold,actors,home,uint64_t(UINT32_MAX)+1,plan));
    AIVERSE_TEST_CHECK(calls.empty() && before==sim->serialize());
    AIVERSE_TEST_CHECK(policy.advanceGroup(world,ledger,cold,actors,home,10,plan));
    const auto parked=sim->serialize();
    AIVERSE_TEST_CHECK(parked!=before);
    calls.clear();
    AIVERSE_TEST_CHECK(policy.advanceGroup(world,ledger,cold,actors,home,10,plan));
    AIVERSE_TEST_CHECK(!policy.advanceGroup(world,ledger,cold,actors,home,9,plan));
    AIVERSE_TEST_CHECK(!policy.advanceAndWakeGroup(world,ledger,cold,actors,home,13,plan,
        [](const World&,Cell,std::span<const Entity>){return false;}));
    AIVERSE_TEST_CHECK(calls.empty() && parked==sim->serialize());
    auto restored=makeSim();
    std::string error;
    AIVERSE_TEST_CHECK(restored->deserialize(parked,&error));
    world.enableCowSnapshots();
    SimSnapshot snap;
    sim->saveState(snap);
    const auto wake=[&](Simulation& source){
        auto& w=source.world();
        AIVERSE_TEST_CHECK(policy.advanceAndWakeGroup(w,*w.resourceConst<RegionEntityLedger>(),
            *w.resource<RegionColdStore>(),actors,home,13,plan,admit));
        for(Entity actor:actors){
            const auto id=w.get<RegionStableIdentity>(actor).id;
            AIVERSE_TEST_CHECK(w.get<Brain>(actor).tick==13);
            AIVERSE_TEST_CHECK(w.get<Brain>(actor).alert==33+int32_t(id-100));
            AIVERSE_TEST_CHECK(w.get<Engine>(actor).wear==int32_t(id-100));
        }
    };
    wake(*sim);
    wake(*restored);
    AIVERSE_TEST_CHECK(sim->checksum()==restored->checksum());
    sim->loadState(snap);
    AIVERSE_TEST_CHECK(sim->serialize()==parked);
    wake(*sim);
    AIVERSE_TEST_CHECK(sim->serialize()==restored->serialize());
}

void regionWideActivation() {
    auto sim=makeSim();
    auto& world=sim->world();
    auto actors=members(*sim);
    auto* ledger=world.resource<RegionEntityLedger>();
    auto* cold=world.resource<RegionColdStore>();
    auto policy=controller();
    std::string error;
    const auto hotHash=sim->checksum();

    // Entire region cold/hot, idempotent and independent of visibility.
    AIVERSE_TEST_CHECK(policy.setRegionActive(world,*ledger,*cold,home,false,&error));
    const auto coldHash=sim->checksum();
    AIVERSE_TEST_CHECK(coldHash!=hotHash && cold->size()==2);
    AIVERSE_TEST_CHECK(world.alive(actors[0]) && world.alive(actors[1]));
    AIVERSE_TEST_CHECK(policy.setRegionActive(world,*ledger,*cold,home,false,&error));
    AIVERSE_TEST_CHECK(sim->checksum()==coldHash);
    AIVERSE_TEST_CHECK(policy.setRegionActive(world,*ledger,*cold,home,true,&error));
    AIVERSE_TEST_CHECK(sim->checksum()==hotHash);
    AIVERSE_TEST_CHECK(policy.setRegionActive(world,*ledger,*cold,home,true,&error));
    AIVERSE_TEST_CHECK(sim->checksum()==hotHash);

    // Each region can independently become cold. Move one active actor to an
    // adjacent region using the same generic ECS ownership bridge.
    const Cell next{1,0,0};
    const std::array<Entity,1> passenger{actors[1]};
    AIVERSE_TEST_CHECK(RegionEcsBridge::transferGroup(world,*ledger,passenger,home,next));
    AIVERSE_TEST_CHECK(policy.setRegionActive(world,*ledger,*cold,home,false,&error));
    AIVERSE_TEST_CHECK(cold->size()==1 && world.has<RegionDormant>(actors[0]));
    AIVERSE_TEST_CHECK(!world.has<RegionDormant>(actors[1]));
    AIVERSE_TEST_CHECK(policy.setRegionActive(world,*ledger,*cold,next,false,&error));
    AIVERSE_TEST_CHECK(cold->size()==2 && world.has<RegionDormant>(actors[1]));

    const auto bothCold=sim->serialize();
    auto mirror=makeSim();
    AIVERSE_TEST_CHECK(mirror->deserialize(bothCold,&error));
    auto& mirrorWorld=mirror->world();
    auto* mirrorLedger=mirrorWorld.resource<RegionEntityLedger>();
    auto* mirrorCold=mirrorWorld.resource<RegionColdStore>();
    AIVERSE_TEST_CHECK(policy.setRegionActive(
        mirrorWorld,*mirrorLedger,*mirrorCold,next,true,&error));
    AIVERSE_TEST_CHECK(mirrorCold->size()==1 &&
                       mirrorWorld.has<Brain>(actors[1]) &&
                       !mirrorWorld.has<Brain>(actors[0]));
    AIVERSE_TEST_CHECK(policy.setRegionActive(
        mirrorWorld,*mirrorLedger,*mirrorCold,home,true,&error));
    AIVERSE_TEST_CHECK(mirrorCold->size()==0);
    AIVERSE_TEST_CHECK(mirrorWorld.has<Engine>(actors[0]) &&
                       mirrorWorld.has<Engine>(actors[1]));
}

void basicRoundtrip() {
    auto sim=makeSim();
    auto& w=sim->world();
    auto actors=members(*sim);
    auto owner=w.resource<RegionEntityLedger>();
    auto cold=w.resource<RegionColdStore>();
    auto policy=controller();
    const auto baseline=sim->checksum();
    const auto original=sim->serialize();
    std::string error;
    AIVERSE_TEST_CHECK(policy.parkGroup(w,*owner,*cold,actors,home,&error));
    AIVERSE_TEST_CHECK(cold->size()==2);
    for(Entity actor:actors) {
        AIVERSE_TEST_CHECK(w.alive(actor));
        AIVERSE_TEST_CHECK(w.has<Transform>(actor));
        AIVERSE_TEST_CHECK(w.has<RegionStableIdentity>(actor));
        AIVERSE_TEST_CHECK(w.has<RegionDormant>(actor));
        AIVERSE_TEST_CHECK(!w.has<Brain>(actor) && !w.has<Engine>(actor));
    }
    const auto afterPark=sim->checksum();
    AIVERSE_TEST_CHECK(afterPark!=baseline);
    AIVERSE_TEST_CHECK(!policy.parkGroup(w,*owner,*cold,actors,home,&error));
    AIVERSE_TEST_CHECK(sim->checksum()==afterPark);
    // Movement of the occupant group is forbidden while its active components
    // are parked, even though the identity and Transform remain allocated.
    AIVERSE_TEST_CHECK(!RegionEcsBridge::transferGroup(w,*owner,actors,home,{1,0,0}));
    AIVERSE_TEST_CHECK(!RegionEcsBridge::retire(w,*owner,actors[0],home));
    std::map<RegionEntityId,Entity> stableIndex;
    AIVERSE_TEST_CHECK(RegionEcsBridge::rebuild(w,*owner,stableIndex));
    AIVERSE_TEST_CHECK(stableIndex.at(100)==actors[0]);
    AIVERSE_TEST_CHECK(stableIndex.at(101)==actors[1]);

    const std::string parked=sim->serialize();
    const std::string coldArchive=storeBytes(*cold);
    RegionColdStore recovered;
    Archive a(coldArchive);
    io(a,recovered);
    AIVERSE_TEST_CHECK(a.ok() && a.remaining()==0);
    AIVERSE_TEST_CHECK(storeBytes(recovered)==coldArchive);
    AIVERSE_TEST_CHECK(recovered.size()==2);
    RegionColdStore unmodified=recovered;
    const auto shortArchive=coldArchive.substr(0,coldArchive.size()-1);
    Archive truncated(shortArchive);
    io(truncated,unmodified);
    AIVERSE_TEST_CHECK(!truncated.ok());
    AIVERSE_TEST_CHECK(storeBytes(unmodified)==coldArchive);

    // Wrong codec version must leave the entire group dormant and unchanged.
    RegionDormancyController wrongVersion;
    AIVERSE_TEST_CHECK(wrongVersion.registerComponent<Brain>("sample.brain",2));
    AIVERSE_TEST_CHECK(wrongVersion.registerComponent<Engine>("sample.engine",1));
    AIVERSE_TEST_CHECK(!wrongVersion.wakeGroup(w,*owner,*cold,actors,home,&error));
    AIVERSE_TEST_CHECK(sim->checksum()==afterPark);

    auto independent=makeSim();
    AIVERSE_TEST_CHECK(independent->deserialize(parked,&error));
    AIVERSE_TEST_CHECK(independent->checksum()==afterPark);
    auto& other=independent->world();
    auto otherActors=members(*independent);
    auto* otherOwner=other.resource<RegionEntityLedger>();
    auto* otherCold=other.resource<RegionColdStore>();
    AIVERSE_TEST_CHECK(otherCold && otherCold->size()==2);
    AIVERSE_TEST_CHECK(policy.wakeGroup(other,*otherOwner,*otherCold,otherActors,home,&error));
    AIVERSE_TEST_CHECK(otherCold->size()==0);
    AIVERSE_TEST_CHECK(independent->checksum()==baseline);
    AIVERSE_TEST_CHECK(independent->serialize()==original);

    AIVERSE_TEST_CHECK(policy.wakeGroup(w,*owner,*cold,actors,home,&error));
    AIVERSE_TEST_CHECK(sim->checksum()==baseline);
    AIVERSE_TEST_CHECK(!policy.wakeGroup(w,*owner,*cold,actors,home,&error));
    AIVERSE_TEST_CHECK(sim->checksum()==baseline);
}
void rollbackAndRetirement() {
    auto sim=makeSim();
    auto& w=sim->world();
    auto actors=members(*sim);
    auto policy=controller();
    auto* owner=w.resource<RegionEntityLedger>();
    auto* cold=w.resource<RegionColdStore>();
    std::string error;
    AIVERSE_TEST_CHECK(policy.parkGroup(w,*owner,*cold,actors,home,&error));
    const auto savedCold=sim->checksum();
    sim->world().enableCowSnapshots();
    SimSnapshot snapshot;
    sim->saveState(snapshot);

    // Must re-acquire writable resources after a COW snapshot.
    owner=w.resource<RegionEntityLedger>();
    cold=w.resource<RegionColdStore>();
    AIVERSE_TEST_CHECK(policy.wakeGroup(w,*owner,*cold,actors,home,&error));
    AIVERSE_TEST_CHECK(sim->checksum()!=savedCold);
    sim->loadState(snapshot);
    AIVERSE_TEST_CHECK(sim->checksum()==savedCold);
    owner=w.resource<RegionEntityLedger>();
    cold=w.resource<RegionColdStore>();
    AIVERSE_TEST_CHECK(cold->size()==2 && w.has<RegionDormant>(actors[0]));
    AIVERSE_TEST_CHECK(policy.retireDormant(w,*owner,*cold,actors[0],home,&error));
    AIVERSE_TEST_CHECK(!w.alive(actors[0]));
    AIVERSE_TEST_CHECK(cold->size()==1);
    AIVERSE_TEST_CHECK(owner->find(100) && !owner->find(100)->live);
    AIVERSE_TEST_CHECK(!policy.retireDormant(w,*owner,*cold,actors[0],home,&error));
    AIVERSE_TEST_CHECK(owner->find(101)->live && w.alive(actors[1]));
    const std::string saved=sim->serialize();
    auto fresh=makeSim();
    AIVERSE_TEST_CHECK(fresh->deserialize(saved,&error));
    AIVERSE_TEST_CHECK(fresh->checksum()==sim->checksum());
    AIVERSE_TEST_CHECK(!fresh->world().alive(actors[0]));
    auto* otherOwner=fresh->world().resource<RegionEntityLedger>();
    auto* otherCold=fresh->world().resource<RegionColdStore>();
    auto survivor=std::array<Entity,1>{actors[1]};
    AIVERSE_TEST_CHECK(policy.wakeGroup(fresh->world(),*otherOwner,*otherCold,
                                        survivor,home,&error));
    AIVERSE_TEST_CHECK(fresh->world().get<Brain>(actors[1]).task=="passenger");
    AIVERSE_TEST_CHECK(fresh->world().get<Engine>(actors[1]).gearHistory.size()==4);
    AIVERSE_TEST_CHECK(!otherOwner->find(100)->live); // no resurrection
}
} // namespace

int main() {
    {
        auto host=std::make_unique<Host>();
        host->scheduled=true;
        Simulation sim(SimConfig{}, std::move(host));
        sim.setup(Json::object(), Json::object());
        aiverse::runtime_test::traceAccess(sim);
        const auto e=members(sim)[0];
        for (bool active : {false,true}) {
            AIVERSE_TEST_CHECK(RegionLifecycleRuntime::request(sim,home,active));
            sim.step();
            aiverse::runtime_test::checkAccess(sim, {"world.regionLifecycle"});
            AIVERSE_TEST_CHECK(sim.world().has<Brain>(e)==active);
            AIVERSE_TEST_CHECK(sim.world().has<Engine>(e));
        }
        AIVERSE_TEST_CHECK(!sim.systemAccess(0).mayWrite(accessId<Engine>()));
    }
    clockedGroup();
    regionWideActivation();
    rejectPartialAndInvalidSave();
    basicRoundtrip();
    rollbackAndRetirement();
    std::cout<<"PASS region_cold_store (real component parking, restore, rollback, retirement)\n";
}
