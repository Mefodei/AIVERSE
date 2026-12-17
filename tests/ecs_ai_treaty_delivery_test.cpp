// The fixture is the diplomacy turn owner. It uses the real shared policy
// and registered state, not a second treaty/wallet representation.
#include "tests/ecs_library_access_check.h"
#include <aiverselib/BehaviorDecisionEcs.h>
#include <aiverselib/BehaviorTreaty.h>
#include "tests/AlwaysCheck.h"
#include <array>
#include <iostream>
#include <memory>

using namespace aiverse;
using namespace aiverse::lib;
namespace dip=aiverse::lib::mechanics;
namespace {
const std::array<AiTreatyOffer,2> offers{{{1,1,2,dip::Treaty::TradePact},
    {UINT64_MAX,1,2,dip::Treaty::OpenBorders}}};
const dip::DiplomacyConfig config;
const std::map<std::int64_t,dip::FactionFacts> facts{{1,{1,100,0,0,true}},{2,{2,100,0,0,true}}};
bool authorized(const AiTreatyOffer& offer){
    return offer.from==1&&offer.to==2&&(offer.treaty==dip::Treaty::TradePact||offer.treaty==dip::Treaty::OpenBorders);
}
class Host final {
public:
    std::string name()const{return "ai-treaty-owner-fixture";}
    void setup(Simulation& sim,const Json&,const Json&) {
        registerAiSocialComponents(sim);registerAiDispatchComponent(sim);
        sim.registerPersistentResource<dip::DiplomacyState>("test.diplomacy.owner",1);
        auto& world=sim.world();
        dip::DiplomacyState state;state.factions={1,2};
        AIVERSE_TEST_CHECK(dip::addModifier(state,1,2,{1,200,0,0}));
        world.setResource<dip::DiplomacyState>(std::move(state));
        const auto agent=world.create();
        sim.addSystem("test.diplomacy.observe",[agent](Simulation& current){
            auto& w=current.world();
            const auto* state=static_cast<const World&>(w).resourceConst<dip::DiplomacyState>();
            AIVERSE_TEST_CHECK(state);
            auto& p=w.get<AiBudgetParticipant>(agent);
            p.sampleTick=current.tick();p.revision=std::uint64_t(state->turn)+1;
        });
        AiSharedBudgetConfig budget;budget.tickCredits=4;budget.caps.fill(0);
        budget.caps[static_cast<std::size_t>(AiChannel::Negotiation)]=4;
        installAiSharedBudget(sim,"ai.budget",budget);
        world.add<AiBudgetParticipant>(agent,AiBudgetParticipant{aiChannelBit(AiChannel::Negotiation)});
        world.add<AiDispatchComponent>(agent);
        world.add<AiNegotiationQueryComponent>(agent,AiNegotiationQueryComponent{1,4});
        world.add<AiNegotiationIntentComponent>(agent);
        addAiNegotiationSystem(sim,SystemAccess::named("ai.negotiation").readResource<dip::DiplomacyState>(),
            [](const World& w,Entity,const AiNegotiationQueryComponent& q,std::uint32_t)
                ->std::optional<AiNegotiationSample>{
                const auto* state=w.resourceConst<dip::DiplomacyState>();
                if(!state)return {};
                auto quoted=quoteAiTreaties(*state,config,facts,1,2,0,0,offers,q.budget,authorized);
                if(!quoted)return {};
                return AiNegotiationSample{std::move(quoted->parties),std::move(quoted->offers)};
            });
        sim.addSystem("test.diplomacy.turn",[agent](Simulation& current){
            auto& w=current.world();
            const World& read=w;
            auto* state=w.resource<dip::DiplomacyState>();
            AIVERSE_TEST_CHECK(state);
            const auto turn=current.tick()+1;
            const auto* p=read.tryGetConst<AiBudgetParticipant>(agent);
            AIVERSE_TEST_CHECK(p);
            const auto commit=[&](Entity e,AiChannel channel,std::uint64_t id){
                if(e!=agent||channel!=AiChannel::Negotiation)return false;
                const auto selected=std::find_if(offers.begin(),offers.end(),[&](const auto& offer){return offer.id==id;});
                if(selected==offers.end())return false;
                const auto cmd=prepareAiTreatyCommand(*state,config,facts,*selected,*selected,
                    p->revision,std::uint64_t(state->turn)+1,turn,0,0,authorized);
                if(!cmd)return false;
                const auto receipt=dip::stepDiplomacy(config,*state,turn,
                    std::span<const dip::DiploCommand>(&*cmd,1),facts,{});
                return receipt&&std::any_of(receipt->begin(),receipt->end(),[](const auto& event){
                    return event.kind==dip::DiploEventKind::Accepted&&event.a==1&&event.b==2;
                });
            };
            const auto status=dispatchAiDecision(current,agent,AiChannel::Negotiation,commit);
            if(turn<=2){
                AIVERSE_TEST_CHECK(status==AiDispatchStatus::Accepted);
                AIVERSE_TEST_CHECK(dispatchAiDecision(current,agent,AiChannel::Negotiation,commit)==AiDispatchStatus::Duplicate);
            }else{
                AIVERSE_TEST_CHECK(status==AiDispatchStatus::Stale);
                // No proposal: the owner still advances its existing turn once.
                AIVERSE_TEST_CHECK(dip::stepDiplomacy(config,*state,turn,{},facts,{}).has_value());
            }
            AIVERSE_TEST_CHECK(state->turn==turn);
        });
    }
    void applyCommand(Simulation&,const Command&){}
    void hashState(Simulation&,Hasher&){}
    bool serializeState(Simulation&,Archive& a){return a.ok();}
    int result(Simulation&){return 0;}
};
std::unique_ptr<Simulation> make(bool cow){
    auto sim=std::make_unique<Simulation>(SimConfig{29,20,0,true},std::make_unique<Host>());
    sim->setup(Json::object(),Json::object());
    if(cow)sim->world().enableCowSnapshots(true);
    return sim;
}
void checkTreaties(const Simulation& sim,std::size_t count){
    const auto* state=sim.world().resourceConst<dip::DiplomacyState>();
    AIVERSE_TEST_CHECK(state&&state->pairs.at({1,2}).treaties.size()==count&&state->turn==sim.tick());
}
}
int main(){
    auto sim=make(true),peer=make(false);
    aiverse::test::auditedLibraryStep(*sim);aiverse::test::auditedLibraryStep(*peer);checkTreaties(*sim,1);
    AIVERSE_TEST_CHECK(sim->checksum()==peer->checksum());
    SimSnapshot snap;sim->saveState(snap);
    const auto bytes=sim->serialize();const auto digest=sim->checksum();
    AIVERSE_TEST_CHECK(!bytes.empty());
    auto loaded=make(false);std::string error;
    AIVERSE_TEST_CHECK(loaded->deserialize(bytes,&error)&&loaded->checksum()==digest);
    const auto finish=[](Simulation& s){
        aiverse::test::auditedLibraryStep(s);checkTreaties(s,2);
        aiverse::test::auditedLibraryStep(s);checkTreaties(s,2);
        return s.checksum();
    };
    const auto expected=finish(*sim);
    AIVERSE_TEST_CHECK(finish(*peer)==expected&&finish(*loaded)==expected);
    sim->loadState(snap);AIVERSE_TEST_CHECK(sim->checksum()==digest&&finish(*sim)==expected);
    std::cout<<"PASS shared AI negotiation through real diplomacy turn owner and persistent replay\n";
}
