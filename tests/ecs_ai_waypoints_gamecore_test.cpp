// Real GameCore + NativeModule + native order/movement owner, not a mock host.
#include "examples/native/universal_ai/native/WaypointModule.h"
#include "engine/game/GameCore.h"
#include <aiverselib/BehaviorDiagnostics.h>
#include "tests/AlwaysCheck.h"
#include <iostream>
#include <memory>
#include <string>

using namespace aiverse;
namespace g=aiverse::game;
using ai_waypoint_demo::RouteProgress;
static std::unique_ptr<Simulation> make(const Json& rules,const Json& map,bool cow=false){
    std::vector<g::NativeDefinition> defs{{"ai_waypoints",1,&createAiWaypoints}};
    auto sim=std::make_unique<Simulation>(SimConfig{29,20,0,true},
                                         std::make_unique<g::GameCore>(std::move(defs)));
    sim->setup(rules,map);
    AIVERSE_TEST_CHECK(!sim->world().resourceConst<g::NativeStore>());
    if(cow) sim->world().enableCowSnapshots(true);
    return sim;
}
static Entity actor(const Simulation& sim,std::size_t n){
    return g::mapPlaced(sim.world()).at(n+1);
}
static void checkFinished(const Simulation& sim,bool collective=false){
    const auto& w=sim.world();
    for(std::size_t i=0;i<4;++i){
        const auto e=actor(sim,i);
        const auto* progress=w.tryGetConst<RouteProgress>(e);
        const auto* tr=w.tryGetConst<Transform>(e);
        const auto* input=w.tryGetConst<lib::AiPlanningInputComponent>(e);
        const auto* orders=w.tryGetConst<g::Orders>(e);
        AIVERSE_TEST_CHECK(progress&&progress->progress.visited==2&&progress->accepted>=2);
        AIVERSE_TEST_CHECK(orders&&orders->queue.empty());
        if(i<3)AIVERSE_TEST_CHECK(input&&input->facts==3);
        else AIVERSE_TEST_CHECK(!input&&w.tryGetConst<lib::AiLearnedInputComponent>(e));
        const auto lane=collective&&i<3?2-i:i;
        const Vec3 goal{Real::fromRatio(61,2),Real{},Real::fromRatio(11+12*static_cast<int>(lane),2)};
        if(collective&&i<3){
            const auto plan=lib::readAiGroupPlan(sim,e);
            AIVERSE_TEST_CHECK(plan&&plan->assignments.size()==3&&plan->leader==actor(sim,2).packed());
            AIVERSE_TEST_CHECK(plan->assignments[lane].member==e.packed());
            AIVERSE_TEST_CHECK(w.tryGetConst<lib::AiDecisionLodComponent>(e));
        }
        AIVERSE_TEST_CHECK(tr&&(tr->pos-goal).xz().length()<=Real::fromRatio(3,4));
        const auto diag=lib::inspectAiRuntime(sim,e);
        AIVERSE_TEST_CHECK(diag.getBool("available"));
        const auto* memory=w.tryGetConst<lib::AiMemoryComponent>(e);
        const auto* personality=w.tryGetConst<lib::AiPersonalityComponent>(e);
        AIVERSE_TEST_CHECK(memory&&personality&&memory->memory.revision==progress->accepted&&
            personality->personality.revision==progress->accepted&&
            memory->memory.lastEvent==personality->personality.lastEvent);
        AIVERSE_TEST_CHECK(memory->memory.episodes.size()>=2&&
            diag["episodicMemory"].getBool("valid")&&diag["personality"].getBool("valid"));
        if(i<3)AIVERSE_TEST_CHECK(diag["planningInput"].getStr("facts")=="3");
        else AIVERSE_TEST_CHECK(diag["learnedInput"].getStr("modelHash")=="11890929224804131958");
    }
}
static void checkAtomicEvent(){
    lib::AiMemory memory;lib::AiPersonality personality;
    const lib::AiLivingEvent event{{1,42,0,5,5,1,100,1000,lib::AiEpisodeOrigin::Experienced},
        {1,{0,0,100,0},1000}};
    using R=lib::AiRememberResult;
    AIVERSE_TEST_CHECK(lib::applyAiLivingEvent(memory,personality,0,1,event,5)==R::Invalid);
    AIVERSE_TEST_CHECK(memory.revision==0&&memory.episodes.empty()&&personality.revision==0);
    AIVERSE_TEST_CHECK(lib::applyAiLivingEvent(memory,personality,0,0,event,5)==R::Retained);
    AIVERSE_TEST_CHECK(memory.revision==1&&personality.revision==1&&personality.affect[2]==100);
    AIVERSE_TEST_CHECK(lib::applyAiLivingEvent(memory,personality,1,1,event,6)==R::Invalid);
    auto bad=event;bad.episode.id=2;bad.affect.id=2;bad.affect.impulse[0]=1001;
    AIVERSE_TEST_CHECK(lib::applyAiLivingEvent(memory,personality,1,1,bad,6)==R::Invalid);
    AIVERSE_TEST_CHECK(memory.revision==1&&memory.episodes.size()==1&&personality.revision==1);
}
int main(int argc,char** argv){
    checkAtomicEvent();
    AIVERSE_TEST_CHECK(argc==2);
    const std::string root=argv[1];
    const auto collectiveRules=Json::parseFile(root+"/rules.json");
    auto rules=collectiveRules;
    auto& legacy=rules.member("nativeModules").at(0).member("config");
    legacy.erase("livingWorld");
    legacy.erase("onlineLearning");legacy.erase("decisionAnalysis");
    auto& planning=legacy.member("planning");
    planning.set("tickCredits",Json::number(std::int64_t(160)));
    planning.member("sharedBudget").erase("motivation");planning.member("sharedBudget").erase("group");
    planning.member("sharedBudget").erase("prediction");planning.member("sharedBudget").erase("counterfactual");
    planning.member("sharedBudget").set("learned",Json::number(std::int64_t(32)));
    const auto map=Json::parseFile(root+"/maps/waypoints.json");
    auto sim=make(rules,map,true),peer=make(rules,map);
    for(int i=0;i<60;++i){sim->step();peer->step();AIVERSE_TEST_CHECK(sim->checksum()==peer->checksum());}
    AIVERSE_TEST_CHECK(sim->tick()==60);
    AIVERSE_TEST_CHECK(sim->world().resourceConst<lib::AiSharedBudget>());
    for(std::size_t i=0;i<4;++i){
        const auto* p=static_cast<const World&>(sim->world()).tryGetConst<RouteProgress>(actor(*sim,i));
        AIVERSE_TEST_CHECK(p&&p->accepted>=1);
    }
    SimSnapshot snap;sim->saveState(snap);
    const auto bytes=sim->serialize();const auto before=sim->checksum();
    AIVERSE_TEST_CHECK(!bytes.empty());
    auto loaded=make(rules,map);std::string error;
    AIVERSE_TEST_CHECK(loaded->deserialize(bytes,&error)&&loaded->checksum()==before);
    for(int i=0;i<540;++i){
        sim->step();peer->step();loaded->step();
        AIVERSE_TEST_CHECK(sim->checksum()==peer->checksum()&&sim->checksum()==loaded->checksum());
    }
    checkFinished(*sim);const auto expected=sim->checksum();
    sim->loadState(snap);AIVERSE_TEST_CHECK(sim->checksum()==before);
    for(int i=0;i<540;++i)sim->step();
    AIVERSE_TEST_CHECK(sim->checksum()==expected);checkFinished(*sim);
    // Real collective route: group-matched lanes, personal goal selection,
    // a physical first-arrival barrier and canonical GameCore movement.
    auto living=make(collectiveRules,map,true),livingPeer=make(collectiveRules,map);
    const auto& initial=static_cast<const World&>(living->world());
    const auto* authoredPerson=initial.tryGetConst<lib::AiPersonalityComponent>(actor(*living,0));
    const auto* authoredMemory=initial.tryGetConst<lib::AiMemoryComponent>(actor(*living,0));
    AIVERSE_TEST_CHECK(authoredPerson&&authoredPerson->personality.traits[0]==900&&authoredMemory&&authoredMemory->memory.config.capacity==32);
    auto missing=collectiveRules;
    missing.member("nativeModules").at(0).member("config").member("actors").at(0).set("profile",Json::number(std::int64_t(99)));
    bool missingRefused=false;try{(void)make(missing,map);}catch(const std::exception&){missingRefused=true;}
    AIVERSE_TEST_CHECK(missingRefused);
    bool sawDifferentGoals=false,sawBarrier=false,sawCold=false;
    for(int tick=0;tick<600;++tick){
        living->step();livingPeer->step();
        AIVERSE_TEST_CHECK(living->checksum()==livingPeer->checksum());
        const auto& w=static_cast<const World&>(living->world());
        bool allFirst=true,anyFirst=false;
        for(std::size_t i=0;i<3;++i){
            const auto* p=w.tryGetConst<RouteProgress>(actor(*living,i));
            AIVERSE_TEST_CHECK(p);allFirst&=p->progress.visited>=1;anyFirst|=p->progress.visited>=1;
            const auto* lod=w.tryGetConst<lib::AiDecisionLodComponent>(actor(*living,i));
            if(lod&&lod->cadence.tier==world::SimulationLodTier::Cold)sawCold=true;
        }
        if(anyFirst&&!allFirst){
            sawBarrier=true;
            for(std::size_t i=0;i<3;++i)
                AIVERSE_TEST_CHECK(w.tryGetConst<RouteProgress>(actor(*living,i))->accepted<=1);
        }
        const auto* a=w.tryGetConst<lib::AiPlanningInputComponent>(actor(*living,0));
        const auto* b=w.tryGetConst<lib::AiPlanningInputComponent>(actor(*living,1));
        if(a&&b&&a->goal.yes==1&&b->goal.yes==3)sawDifferentGoals=true;
        if(tick==79){
            const auto bytes=living->serialize();const auto digest=living->checksum();
            AIVERSE_TEST_CHECK(!bytes.empty());
            auto resumed=make(collectiveRules,map);std::string error;
            AIVERSE_TEST_CHECK(resumed->deserialize(bytes,&error)&&resumed->checksum()==digest);
            livingPeer=std::move(resumed);
        }
    }
    AIVERSE_TEST_CHECK(sawDifferentGoals&&sawBarrier&&sawCold);
    checkFinished(*living,true);
    // The scenario must never take ownership of a human-controlled seat.
    auto invalid=map;
    invalid.member("players").at(1).set("controller",Json::string("human"));
    bool refused=false;try{(void)make(rules,invalid);}catch(const std::exception&){refused=true;}
    AIVERSE_TEST_CHECK(refused);
    std::cout<<"PASS actual GameCore waypoint orders, three planners and learned policy, deterministic peers, save and COW replay\n";
}
