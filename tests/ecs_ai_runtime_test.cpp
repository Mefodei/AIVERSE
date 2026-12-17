#include <aiverselib/BehaviorEcs.h>
#include <aiverselib/BehaviorData.h>
#include "tests/AlwaysCheck.h"
#include <array>
#include <iostream>
#include <memory>

using namespace aiverse;
using namespace aiverse::lib;
struct RuntimeHost final {
    explicit RuntimeHost(AiAuthoredPlanning authored,bool altered=false):authored_(std::move(authored)) {
        if (altered) ++authored_.definitions.at(0).actions.at(0).cost;
    }
    std::array<Entity,3> agents{};
    std::string name() const {return "shared-ai-mixed-runtime";}
    void setup(Simulation& sim,const Json&,const Json&) {
        registerAiPlanningComponents(sim);
        auto& world=sim.world();
        for (std::uint32_t i=0;i<agents.size();++i) {
            agents[i]=world.create();
            world.add<AiPlanningInputComponent>(agents[i],AiPlanningInputComponent{authored_.definitions.at(i).id,0,{2,0}});
            world.add<AiPlanningIntentComponent>(agents[i]);
            world.add<AiDispatchComponent>(agents[i]);
        }
        sim.addSystem("test.sample",[](Simulation& current){
            auto* p=current.world().prepareExistingWrite<AiPlanningInputComponent>();
            if (!p) return;
            for (std::size_t i=0;i<p->size();++i) p->dataAt(i).sampleTick=current.tick();
        });
        // Exactly one planning visit per tick across all three definitions.
        addAiPlanningSystem(sim,"ai.plan",authored_.definitions,authored_.tickCredits,authored_.desiredPeriod);
        sim.addSystem("test.commit",[](Simulation& current){
            const auto* schedule=current.world().resourceConst<AiPlanningSchedule>();
            AIVERSE_TEST_CHECK(schedule && schedule->lastTick==current.tick());
            const auto actor=Entity::fromPacked(schedule->cursor.last);
            unsigned calls=0;
            const auto commit=[&](Entity e,std::uint32_t action){++calls;return e==actor && action==1;};
            const World& read=current.world();
            std::vector<Entity> others;
            read.eachExistingConst<AiPlanningIntentComponent>([&](Entity e,const auto&){if(e!=actor)others.push_back(e);});
            for(auto e:others) AIVERSE_TEST_CHECK(dispatchAiIntent(current,e,commit)==AiDispatchStatus::Stale);
            AIVERSE_TEST_CHECK(dispatchAiIntent(current,actor,commit)==AiDispatchStatus::Accepted);
            AIVERSE_TEST_CHECK(dispatchAiIntent(current,actor,commit)==AiDispatchStatus::Duplicate);
            AIVERSE_TEST_CHECK(calls==1);
        });
    }
    void applyCommand(Simulation&,const Command&) {}
    void hashState(Simulation&,Hasher&) {}
    bool serializeState(Simulation&,Archive& a) {return a.ok();}
    int result(Simulation&) {return 0;}
private:
    AiAuthoredPlanning authored_;
};
static std::unique_ptr<Simulation> make(const AiAuthoredPlanning& authored,bool altered=false) {
    auto s=std::make_unique<Simulation>(SimConfig{73,20,0,true},std::make_unique<RuntimeHost>(authored,altered));
    s->setup(Json::object(),Json::object());return s;
}
static std::uint64_t exercise(const AiAuthoredPlanning& authored,bool cow) {
    auto s=make(authored);auto& host=s->module().as<RuntimeHost>();
    auto& w=s->world();const World& read=w;
    if (cow) w.enableCowSnapshots(true);
    auto step=[&](std::uint32_t index){
        const auto tick=s->tick();s->step();
        const auto* schedule=read.resourceConst<AiPlanningSchedule>();
        AIVERSE_TEST_CHECK(schedule && schedule->lastTick==tick &&
            schedule->reservedCredits==128 && schedule->cursor.last==host.agents[index].packed());
        const auto* p=read.tryGetConst<AiPlanningIntentComponent>(host.agents[index]);
        AIVERSE_TEST_CHECK(p && p->tick==tick && p->action==1 && p->status==AiPlanStatus::Found);
        const auto* gate=read.tryGetConst<AiDispatchComponent>(host.agents[index]);
        AIVERSE_TEST_CHECK(gate && gate->stamp.consumed && gate->stamp.tick==tick);
    };
    step(0);
    SimSnapshot snap;s->saveState(snap);
    const auto bytes=s->serialize();const auto digest=s->checksum();
    AIVERSE_TEST_CHECK(!bytes.empty());
    const auto finish=[&](){step(1);step(2);return s->checksum();};
    const auto expected=finish();
    s->loadState(snap);AIVERSE_TEST_CHECK(s->checksum()==digest && finish()==expected);
    std::string error;AIVERSE_TEST_CHECK(s->deserialize(bytes,&error));
    AIVERSE_TEST_CHECK(s->checksum()==digest && finish()==expected);
    auto other=make(authored,true);const auto before=other->checksum();
    AIVERSE_TEST_CHECK(!other->deserialize(bytes,&error) && other->checksum()==before);
    return expected;
}
int main(int argc,char** argv){
    AIVERSE_TEST_CHECK(argc==2);
    const auto authored=readAiPlanning(Json::parseFile(argv[1]));
    AIVERSE_TEST_CHECK(authored.definitions.size()==3 && authored.tickCredits==128);
    AIVERSE_TEST_CHECK(exercise(authored,false)==exercise(authored,true));
    std::cout<<"PASS mixed GOAP/HTN/BT runtime, budget, dispatch, COW and definition identity\n";
}
