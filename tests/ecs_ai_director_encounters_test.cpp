// Actual GameCore encounter owner, shared AI dispatch and native event delivery.
#include "examples/native/universal_ai/native/DirectorDelivery.h"
#include "engine/game/GameCore.h"
#include "tests/AlwaysCheck.h"
#include <iostream>
#include <memory>

using namespace aiverse;
using namespace aiverse::lib;
namespace g=aiverse::game;
namespace {
constexpr std::int64_t restEvent=8101,challengeEvent=8102;
struct DirectorModule {
    static void setup(g::GameCore&,Simulation& sim,g::NativeState&,const Json&) {
        registerAiAdaptiveComponents(sim);
        registerAiDispatchComponent(sim);
        auto& world=sim.world();
        const auto director=world.create();
        sim.addSystem("test.director.observe",[director](Simulation& current){
            auto& w=current.world();
            auto& p=w.get<AiBudgetParticipant>(director);
            p.sampleTick=current.tick();
            p.revision=std::uint64_t(current.tick())+1; // explicit test retry epoch
            w.get<AiDirectorInputComponent>(director)={current.tick(),{500,current.tick()==0?900:0},true};
        });
        AiSharedBudgetConfig budget;budget.tickCredits=1;budget.caps.fill(0);
        budget.caps[static_cast<std::size_t>(AiChannel::Director)]=1;
        installAiSharedBudget(sim,"ai.budget",budget);
        world.add<AiBudgetParticipant>(director,AiBudgetParticipant{aiChannelBit(AiChannel::Director)});
        AiDirectorComponent config;config.config.interval=1;config.config.cooldown=1;
        world.add<AiDirectorComponent>(director,config);
        world.add<AiDirectorInputComponent>(director);
        world.add<AiDirectorIntentComponent>(director);
        world.add<AiDispatchComponent>(director);
        addAiDirectorSystem(sim,"ai.director");
        sim.addSystem("test.director.commit",[director](Simulation& current){
            AIVERSE_TEST_CHECK(g::encounterConfig(current.world())!=nullptr);
            const auto permit=[&](const World&,Entity e,std::uint8_t player,std::uint64_t){
                return e==director&&player==1;
            };
            const auto result=ai_waypoint_demo::dispatchDirectorToEncounter(
                current,director,1,3,restEvent,challengeEvent,permit);
            if(current.tick()==0||current.tick()>=4)
                AIVERSE_TEST_CHECK(result==AiDispatchStatus::Accepted);
            else AIVERSE_TEST_CHECK(result==AiDispatchStatus::Refused);
            AIVERSE_TEST_CHECK(ai_waypoint_demo::dispatchDirectorToEncounter(
                current,director,1,3,restEvent,challengeEvent,permit)==AiDispatchStatus::Duplicate);
        });
    }
};
std::unique_ptr<g::NativeModule> factory(){return g::NativeModule::bind<DirectorModule>();}
std::unique_ptr<Simulation> make(bool cow,bool enabled=true){
    auto rules=Json::parse(R"({"victory":{"mode":"survive","seconds":300},
        "encounters":{"wavePacing":{"maxRestTicks":3}},
        "types":{"unit":{"health":{"max":100},"move":{"speed":2}}}})");
    std::vector<g::NativeDefinition> defs;
    if(enabled){
        rules.set("nativeModules",Json::parse(R"([{"id":"ai_director_fixture"}])"));
        defs.push_back({"ai_director_fixture",1,&factory});
    }else rules.member("encounters").erase("wavePacing");
    auto sim=std::make_unique<Simulation>(SimConfig{29,20,0,true},std::make_unique<g::GameCore>(std::move(defs)));
    sim->setup(rules,Json::parse(R"({"size":[16,16],"players":[{"controller":"human"},{"controller":"human"}],
        "entities":[{"type":"unit","owner":1,"pos":[3,3]},{"type":"unit","owner":2,"pos":[12,12]}]})"));
    if(cow)sim->world().enableCowSnapshots(true);
    return sim;
}
unsigned events(const Simulation& sim,std::int64_t code){
    unsigned count=0;for(const auto& e:sim.events())if(e.type==g::kEvNative&&e.value==code)++count;
    return count;
}
}
int main(){
    auto sim=make(true),peer=make(false),legacy=make(false,false);
    AIVERSE_TEST_CHECK(!g::encRequestWaveRest(*legacy,1,3)&&g::encWavesAllowed(*legacy,1));
    AIVERSE_TEST_CHECK(g::encWavesAllowed(*sim,1)&&!g::encRequestWaveRest(*sim,0,3));
    sim->step();peer->step();
    AIVERSE_TEST_CHECK(sim->checksum()==peer->checksum()&&events(*sim,restEvent)==1);
    AIVERSE_TEST_CHECK(!g::encWavesAllowed(*sim,1)&&g::encWavesAllowed(*sim,2));
    AIVERSE_TEST_CHECK(!g::encWaveChallengeAllowed(*sim,1)&&!g::encRequestWaveRest(*sim,1,3));
    SimSnapshot snap;sim->saveState(snap);
    const auto bytes=sim->serialize();const auto digest=sim->checksum();
    AIVERSE_TEST_CHECK(!bytes.empty());
    auto loaded=make(false);std::string error;
    AIVERSE_TEST_CHECK(loaded->deserialize(bytes,&error)&&loaded->checksum()==digest);
    const auto finish=[](Simulation& s){
        for(int i=1;i<=4;++i){
            s.step();
            AIVERSE_TEST_CHECK(events(s,challengeEvent)==(i==4?1u:0u));
        }
        AIVERSE_TEST_CHECK(g::encWavesAllowed(s,1));
        return s.checksum();
    };
    const auto expected=finish(*sim);
    AIVERSE_TEST_CHECK(finish(*peer)==expected&&finish(*loaded)==expected);
    sim->loadState(snap);
    AIVERSE_TEST_CHECK(sim->checksum()==digest&&finish(*sim)==expected);
    std::cout<<"PASS actual encounter director gate, events, save/load and COW\n";
}
