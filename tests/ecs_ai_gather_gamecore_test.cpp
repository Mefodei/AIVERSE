#include "examples/native/universal_ai_gather/native/GatherModule.h"
#include "engine/game/GameCore.h"
#include "tests/AlwaysCheck.h"
#include <iostream>
using namespace aiverse;
using namespace aiverse::lib;
namespace g=aiverse::game;
using ai_gather_demo::GatherBook;
using ai_gather_demo::GatherProgress;

static std::unique_ptr<Simulation> make(const Json& rules,const Json& map,bool cow){
    std::vector<g::NativeDefinition> defs{{"ai_gather_lab",1,&createAiGatherLab}};
    auto sim=std::make_unique<Simulation>(SimConfig{29,20,0,true},std::make_unique<g::GameCore>(std::move(defs)));
    sim->setup(rules,map);
    AIVERSE_TEST_CHECK(!sim->world().resourceConst<g::NativeStore>());
    if(cow)sim->world().enableCowSnapshots(true);
    return sim;
}
static void check(const Simulation& sim,bool finished){
    const auto& w=sim.world();
    const auto* scope=w.resourceConst<AiInteractionLeaseScope>();
    const auto* book=w.resourceConst<GatherBook>();
    AIVERSE_TEST_CHECK(scope&&book&&scope->leases.size()<=2&&book->book.tickets.size()==scope->leases.size());
    AIVERSE_TEST_CHECK(aiInteractionScopeMatches(book->book,*scope));
    const auto& placed=g::mapPlaced(sim.world());
    std::size_t delivered=0;
    for(std::size_t i=2;i<=4;++i){
        const auto* p=w.tryGetConst<GatherProgress>(placed[i]);
        AIVERSE_TEST_CHECK(p&&p->delivered<=3&&p->delivered<=p->accepted);
        delivered+=p->delivered;
    }
    if(finished){
        AIVERSE_TEST_CHECK(delivered==9&&scope->leases.empty()&&book->book.tickets.empty());
        const auto* state=w.resourceConst<g::GameState>();
        AIVERSE_TEST_CHECK(state&&g::sideEconomy(w,2).stock.at(0)==Real::fromInt(90));
    }
}
int main(int argc,char** argv){
    AIVERSE_TEST_CHECK(argc==2);
    const auto root=std::string(argv[1]);
    auto rules=Json::parseFile(root+"/rules.json");
    const auto map=Json::parseFile(root+"/maps/gather.json");
    // Preserve original three-trip contention/replay fixture scope.
    auto& config=rules.member("nativeModules").at(0).member("config");
    config.erase("community");
    config.member("actors").at(0).set("definition",Json::number(std::int64_t(1)));
    config.member("planning").member("sharedBudget").erase("organization");
    config.member("planning").member("sharedBudget").erase("intelligence");
    config.member("planning").member("sharedBudget").erase("story");
    config.member("planning").member("sharedBudget").erase("dialogue");
    config.member("planning").member("sharedBudget").erase("evolution");
    config.member("planning").member("sharedBudget").erase("creativity");
    config.member("planning").member("sharedBudget").erase("llmBridge");
    config.member("planning").set("tickCredits",Json::number(std::int64_t(128)));
    auto sim=make(rules,map,true),peer=make(rules,map,false);
    for(int i=0;i<80;++i){sim->step();peer->step();check(*sim,false);AIVERSE_TEST_CHECK(sim->checksum()==peer->checksum());}
    SimSnapshot snap;sim->saveState(snap);const auto bytes=sim->serialize();const auto before=sim->checksum();
    AIVERSE_TEST_CHECK(!bytes.empty());
    auto restored=make(rules,map,false);std::string error;
    AIVERSE_TEST_CHECK(restored->deserialize(bytes,&error)&&restored->checksum()==before);
    for(int i=80;i<3000;++i){
        sim->step();peer->step();restored->step();check(*sim,false);
        AIVERSE_TEST_CHECK(sim->checksum()==peer->checksum()&&sim->checksum()==restored->checksum());
    }
    check(*sim,true);const auto digest=sim->checksum();
    sim->loadState(snap);AIVERSE_TEST_CHECK(sim->checksum()==before);
    for(int i=80;i<3000;++i)sim->step();
    check(*sim,true);AIVERSE_TEST_CHECK(sim->checksum()==digest);
    std::cout<<"PASS Gather Lab contention, actual deposits, save/load and COW\n";
}
