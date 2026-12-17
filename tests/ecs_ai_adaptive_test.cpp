#include "tests/ecs_library_access_check.h"
#include <aiverselib/BehaviorAdaptiveEcs.h>
#include <aiverselib/BehaviorSocialEcs.h>
#include <aiverselib/mechanics/Diplomacy.h>
#include "tests/AlwaysCheck.h"
#include <iostream>
#include <memory>

using namespace aiverse;
using namespace aiverse::lib;
namespace dip=aiverse::lib::mechanics;
struct AdaptiveWorkerTag {std::uint32_t marker{1};};
struct AdaptiveExplorerTag {std::uint32_t marker{1};};
inline void io(Archive& a,AdaptiveWorkerTag& t){a(t.marker);}
inline void io(Archive& a,AdaptiveExplorerTag& t){a(t.marker);}

// Real owner valuation for two resource-only bilateral offers. Reversing
// perspective here is valid ONLY for resource gifts, not directional treaties.
static AiNegotiationSample quotedOffers() {
    dip::DiplomacyState state;
    state.factions={1,2};
    const dip::DiplomacyConfig config;
    const std::map<std::int64_t,dip::FactionFacts> facts;
    const std::map<std::int64_t,std::int64_t> left{{7,1},{8,10}},right{{7,2},{8,1}};
    AiNegotiationSample sample{{{1,0},{2,0}},{}};
    for (std::uint32_t id=1;id<=2;++id) {
        dip::Deal deal{1,2,{{1,7,id==1?10:1,0},{2,8,2,0}},{},false};
        const auto receiver=dip::dealUtility(state,config,deal,facts,right);
        std::swap(deal.from,deal.to);
        const auto sender=dip::dealUtility(state,config,deal,facts,left);
        sample.offers.push_back({id,{{1,static_cast<std::int32_t>(sender)},
                                     {2,static_cast<std::int32_t>(receiver)}}});
    }
    return sample;
}
template<class Tag>
class Host final {
public:
    Entity agent=kNullEntity,source=kNullEntity,model=kNullEntity;
    std::string name() const {return "shared-ai-adaptive-test";}
    void setup(Simulation& sim,const Json&,const Json&) {
        registerAiAdaptiveComponents(sim);
        registerAiSocialComponents(sim);
        sim.registerPersistentComponent<Tag>("test.adaptive.role",1);
        auto& world=sim.world();
        agent=world.create();source=world.create();model=world.create();
        const auto contact=world.create();
        world.add<Tag>(agent);
        world.add<society::Person>(agent);
        auto known=society::Person{};known.knowledge=1;
        world.add<society::Person>(source,known);
        world.add<society::Contact>(contact,society::Contact{source,agent,1000,true});
        society::install(sim);
        AiDirectorComponent director;
        director.config.interval=1;director.config.cooldown=2;
        world.add<AiDirectorComponent>(agent,director);
        world.add<AiDirectorInputComponent>(agent);
        world.add<AiDirectorIntentComponent>(agent);
        world.add<AiFrozenPolicyComponent>(model,AiFrozenPolicyComponent{
            {1,{{1,{-1,0,0,0,0,0,0,0}},{2,{1,0,0,0,0,0,0,0}}}}});
        world.add<AiLearnedInputComponent>(agent);
        world.add<AiLearnedIntentComponent>(agent);
        world.add<AiSocialQueryComponent>(agent,AiSocialQueryComponent{1,16});
        world.add<AiSocialIntentComponent>(agent);
        world.add<AiNegotiationQueryComponent>(agent,AiNegotiationQueryComponent{1,16});
        world.add<AiNegotiationIntentComponent>(agent);
        addAiDirectorSystem(sim,"ai.adaptive.director");
        addAiLearnedSystem(sim,"ai.adaptive.learned");
        addAiSocialSystem(sim,SystemAccess::named("ai.adaptive.social"),
            [](const World&,Entity,const AiSocialQueryComponent&,std::uint32_t)
                ->std::optional<std::vector<AiSocialOption>> {
                return std::vector<AiSocialOption>{{7,1,1000,500,10,true},
                    {8,2,1000,500,20,true}};
            });
        addAiNegotiationSystem(sim,SystemAccess::named("ai.adaptive.negotiation"),
            [](const World&,Entity,const AiNegotiationQueryComponent&,std::uint32_t)
                ->std::optional<AiNegotiationSample> {return quotedOffers();});
    }
    void applyCommand(Simulation&,const Command&) {}
    void hashState(Simulation&,Hasher&) {}
    bool serializeState(Simulation&,Archive& a) {return a.ok();}
    int result(Simulation&) {return 0;}
};
template<class Tag>
std::uint64_t exercise(bool cow) {
    auto owner=std::make_unique<Host<Tag>>();auto* host=owner.get();
    Simulation sim(SimConfig{73,20,0,true},std::move(owner));
    sim.setup(Json::object(),Json::object());
    if (cow) sim.world().enableCowSnapshots(true);
    auto& w=sim.world();const World& read=w;
    const auto prime=[&](std::int32_t pressure) {
        w.get<AiDirectorInputComponent>(host->agent)={sim.tick(),{900,pressure},true};
        w.get<AiLearnedInputComponent>(host->agent)={host->model,{1000,0,0,0,0,0,0,0},sim.tick(),3,true};
    };
    prime(900);aiverse::test::auditedLibraryStep(sim);
    const auto* d=read.tryGetConst<AiDirectorIntentComponent>(host->agent);
    AIVERSE_TEST_CHECK(d && d->accepted && d->decision.difficulty==525 && d->decision.cue==AiDirectorCue::Rest);
    const auto* learned=read.tryGetConst<AiLearnedIntentComponent>(host->agent);
    AIVERSE_TEST_CHECK(learned && learned->accepted && learned->action==2);
    const auto* social=read.tryGetConst<AiSocialIntentComponent>(host->agent);
    AIVERSE_TEST_CHECK(social && social->accepted && social->action==7);
    const auto* negotiation=read.tryGetConst<AiNegotiationIntentComponent>(host->agent);
    AIVERSE_TEST_CHECK(negotiation && negotiation->choice.valid && negotiation->choice.offer==1);
    SimSnapshot snap;sim.saveState(snap);
    const auto serialized=sim.serialize();
    const auto checksum=sim.checksum();
    AIVERSE_TEST_CHECK(!serialized.empty());
    const auto finish=[&]() {
        aiverse::test::auditedLibraryStep(sim); // stale sample must not issue an action or another cue
        const auto* stale=read.tryGetConst<AiDirectorIntentComponent>(host->agent);
        AIVERSE_TEST_CHECK(stale && !stale->accepted && stale->decision.cue==AiDirectorCue::None);
        const auto* noAction=read.tryGetConst<AiLearnedIntentComponent>(host->agent);
        AIVERSE_TEST_CHECK(noAction && !noAction->accepted && noAction->action==0);
        prime(0);aiverse::test::auditedLibraryStep(sim);
        const auto* fresh=read.tryGetConst<AiDirectorIntentComponent>(host->agent);
        AIVERSE_TEST_CHECK(fresh && fresh->accepted && fresh->decision.difficulty==550 &&
            fresh->decision.cue==AiDirectorCue::Challenge);
        return sim.checksum();
    };
    const auto expected=finish();
    sim.loadState(snap);
    AIVERSE_TEST_CHECK(sim.checksum()==checksum && finish()==expected);
    std::string error;
    AIVERSE_TEST_CHECK(sim.deserialize(serialized,&error));
    AIVERSE_TEST_CHECK(sim.checksum()==checksum && finish()==expected);
    w.destroy(host->model);
    const auto recycled=w.create();
    AIVERSE_TEST_CHECK(recycled.index==host->model.index && recycled.gen!=host->model.gen);
    w.add<AiFrozenPolicyComponent>(recycled,AiFrozenPolicyComponent{{1,{{1,{}}}}});
    prime(500);aiverse::test::auditedLibraryStep(sim);
    const auto* refused=read.tryGetConst<AiLearnedIntentComponent>(host->agent);
    AIVERSE_TEST_CHECK(refused && !refused->accepted && refused->action==0);
    return expected;
}
int main() {
    const auto baseline=exercise<AdaptiveWorkerTag>(false);
    AIVERSE_TEST_CHECK(exercise<AdaptiveExplorerTag>(false)==baseline);
    AIVERSE_TEST_CHECK(exercise<AdaptiveWorkerTag>(true)==baseline);
    AIVERSE_TEST_CHECK(exercise<AdaptiveExplorerTag>(true)==baseline);
    std::cout<<"PASS shared AI adaptive ECS, SOCIETY, diplomacy quotes, save/restore and COW\n";
}
