#include "engine/game/NativeSystem.h"
#include "WaypointModule.h"
#include "CollectiveRoute.h"
#include "RouteAnalysis.h"
#include "engine/game/GameCore.h"
#include <aiverselib/BehaviorAuthoredEcs.h>
#include <aiverselib/BehaviorGameOrders.h>
#include <aiverselib/BehaviorModelBinding.h>
#include <aiverselib/BehaviorLivingWorldEcs.h>
#include <array>
#include <set>

namespace {
using namespace aiverse;
using namespace aiverse::lib;
namespace g=aiverse::game;
using ai_waypoint_demo::RouteProgress;

using ai_waypoint_demo::Binding;
using ai_waypoint_demo::CollectiveRoute;
using ai_waypoint_demo::assignedLane;
using ai_waypoint_demo::grouped;
using ai_waypoint_demo::firstArrivalsComplete;
using ai_waypoint_demo::observerDistance;
using ai_waypoint_demo::prepareCollective;

bool eligible(g::GameCore& game,Simulation& sim,const Binding& b) {
    return aiGameOrderActor(game,sim,b.actor,b.owner);
}

struct Waypoints {
    static void setup(Simulation& sim, const Json& config) {
        auto& game = sim.module().as<g::GameCore>();
        using namespace ai_data;
        keys(config,"waypoints",{"planning","actors","authorizeCapture","learnedModel","livingWorld","onlineLearning","decisionAnalysis"});
        if (game.systems() || !game.rules().scriptedAI)
            throw std::invalid_argument("Waypoint demo requires the existing order capability and exclusive scripted AI seats");
        auto authored=readAiPlanning(required(config,"waypoints","planning"));
        if (!authored.sharedBudget)
            throw std::invalid_argument("Waypoint demo requires a shared budget");
        if(config.has("authorizeCapture")&&config["authorizeCapture"].type()!=Json::Type::Bool)
            throw std::invalid_argument("authorizeCapture must be boolean");
        const bool capture=config.getBool("authorizeCapture");
        if(bool(authored.capture)!=capture||(capture&&authored.capture->labels!=std::vector<std::uint32_t>{1,2}))
            throw std::invalid_argument("Waypoint capture requires explicit authorization and labels 1,2");
        // Project-owned action vocabulary. Validate all three planners against
        // actual route milestone semantics, not just syntax.
        for (const auto& d:authored.definitions) {
            if (d.actions.size()!=2 || d.actions[0].id!=1 || d.actions[1].id!=2)
                throw std::invalid_argument("Waypoint demo uses actions 1 and 2");
            for (const auto facts:{AiFacts{0},AiFacts{1},AiFacts{3}}) {
                const auto decision=evaluateAiDefinition(d,facts,{3,0},{});
                if (decision.status!=AiPlanStatus::Found || decision.action!=(facts==0?1u:facts==1?2u:0u))
                    throw std::invalid_argument("Waypoint planner must select the next actual milestone");
            }
        }
        const bool hasLearned=config.has("learnedModel");
        if(config.has("onlineLearning")&&config["onlineLearning"].type()!=Json::Type::Bool)
            fail("waypoints.onlineLearning","expected boolean");
        const bool online=config.getBool("onlineLearning");
        if(config.has("decisionAnalysis")&&config["decisionAnalysis"].type()!=Json::Type::Bool)
            fail("waypoints.decisionAnalysis","expected boolean");
        const bool analysis=config.getBool("decisionAnalysis");
        if(analysis&&(authored.sharedBudget->caps[static_cast<std::size_t>(AiChannel::Prediction)]<ai_waypoint_demo::routePredictionCredits||
            authored.sharedBudget->caps[static_cast<std::size_t>(AiChannel::Counterfactual)]<aiReflectionCredits))
            fail("waypoints.decisionAnalysis","prediction >= 128 and counterfactual >= 512 required");
        if(online&&(!hasLearned||authored.sharedBudget->caps[static_cast<std::size_t>(AiChannel::Learned)]<aiOnlineInferenceCredits))
            fail("waypoints.onlineLearning","pinned model and learned cap >= 512 required");
        if(hasLearned){
            keys(config["learnedModel"],"waypoints.learnedModel",{"model","modelHash"});
            if(!config["learnedModel"]["modelHash"].isString()||
               authored.sharedBudget->caps[static_cast<std::size_t>(AiChannel::Learned)]<32)
                fail("waypoints.learnedModel","model hash and shared learned-channel budget required");
        }
        const auto& grid=game.state(sim).grid;
        if (grid.surf) throw std::invalid_argument("Waypoint sample uses planar authored cells");
        std::vector<Binding> bindings;
        std::set<std::uint64_t> seen;
        const auto& rows=array(required(config,"waypoints","actors"),"waypoints.actors",256);
        if (rows.empty()) throw std::invalid_argument("No waypoint actors");
        for (std::size_t i=0;i<rows.size();++i) {
            const auto& row=rows[i];const auto p=at("waypoints.actors",i);
            keys(row,p,{"placedIndex","owner","definition","points","learned","profile"});
            if(row.has("learned")&&row["learned"].type()!=Json::Type::Bool)fail(p,"learned must be boolean");
            const bool learned=row.getBool("learned");
            if(learned&&(!hasLearned||row.has("definition")))fail(p,"learned actor requires pinned model and no planner definition");
            const auto index=field(row,p,"placedIndex",0,65535);
            if (index>=g::mapPlaced(sim.world()).size()) fail(p,"missing placed entity");
            Binding b{g::mapPlaced(sim.world())[index],static_cast<std::uint8_t>(field(row,p,"owner",1,255)),learned?0u:field(row,p,"definition"),{},learned};
            if (!eligible(game,sim,b) || !seen.insert(b.actor.packed()).second ||
                (!learned&&std::none_of(authored.definitions.begin(),authored.definitions.end(),[&](const auto& d){return d.id==b.definition;})))
                fail(p,"ineligible actor or unknown definition");
            const auto& points=array(required(row,p,"points"),p+".points",2);
            if (points.size()!=2) fail(p,"two destination cells required");
            for (std::size_t k=0;k<2;++k) {
                const auto q=at(p+".points",k);
                const auto& xy=array(points[k],q,2);
                if (xy.size()!=2) fail(q,"expected x,z cell");
                const auto x=u32(xy[0],q+".x",0,static_cast<std::uint32_t>(grid.w-1));
                const auto z=u32(xy[1],q+".z",0,static_cast<std::uint32_t>(grid.h-1));
                b.points[k]=grid.cellCenter(static_cast<int>(x),static_cast<int>(z));
                const auto* u=static_cast<const World&>(sim.world()).tryGetConst<g::Unit>(b.actor);
                if (!grid.passableAt(b.points[k],game.rules().types[u->type].pathLayer))
                    fail(q,"destination is blocked");
            }
            if (b.points[0]==b.points[1]) fail(p,"distinct destinations required");
            if(row.has("profile")){
                const auto id=field(row,p,"profile");
                const auto found=std::find_if(authored.livingProfiles.begin(),authored.livingProfiles.end(),
                    [&](const auto& profile){return profile.id==id;});
                if(found==authored.livingProfiles.end())fail(p+".profile","unknown Living World profile");
                b.profile=*found;
            }
            bindings.push_back(b);
        }
        std::sort(bindings.begin(),bindings.end(),[](auto a,auto b){return a.actor.packed()<b.actor.packed();});
        if(hasLearned!=std::any_of(bindings.begin(),bindings.end(),[](const auto& b){return b.learned;}))
            fail("waypoints","pinned model must have an explicit learned actor");
        Entity model=kNullEntity;
        if(hasLearned){
            registerAiAdaptiveComponents(sim);
            constexpr std::array<std::uint32_t,2> actions{1,2};
            model=installPinnedAiModel(sim,"waypoints",required(config["learnedModel"],"waypoints.learnedModel","model"),
                config["learnedModel"].getStr("modelHash"),actions);
        }
        CollectiveRoute collective;
        if(config.has("livingWorld")){
            const auto& authoredWorld=config["livingWorld"];
            keys(authoredWorld,"waypoints.livingWorld",{"observerPlacedIndex","lod"});
            const auto observerIndex=field(authoredWorld,"waypoints.livingWorld","observerPlacedIndex",0,65535);
            if(observerIndex>=g::mapPlaced(sim.world()).size()||seen.contains(g::mapPlaced(sim.world())[observerIndex].packed()))
                fail("waypoints.livingWorld","observer must be a separate placed entity");
            collective.observer=g::mapPlaced(sim.world())[observerIndex];
            if(!static_cast<const World&>(sim.world()).tryGetConst<Transform>(collective.observer))
                fail("waypoints.livingWorld","observer must have a live transform");
            collective.lod=world::readSimulationLod(authoredWorld["lod"]);
            for(const auto& b:bindings)if(!b.learned)collective.members.push_back(b);
            if(collective.members.size()<2||collective.members.size()>aiGroupRoleLimit||
                std::any_of(collective.members.begin(),collective.members.end(),[&](const auto& b){
                    return b.owner!=collective.members.front().owner;
                })||authored.sharedBudget->caps[static_cast<std::size_t>(AiChannel::Motivation)]<256||
                authored.sharedBudget->caps[static_cast<std::size_t>(AiChannel::Group)]<256)
                fail("waypoints.livingWorld","2–16 same-seat planner agents and advisory caps >= 256 required");
            for(std::size_t i=0;i<collective.members.size();++i)
                for(std::size_t k=0;k<i;++k)
                    for(auto a:collective.members[i].points)for(auto b:collective.members[k].points)
                        if(a==b)fail("waypoints.livingWorld","collective lane destinations must be distinct");
            registerAiBlackboardComponents(sim);registerAiGroupComponent(sim);registerAiDecisionLodComponent(sim);
            collective.group=sim.world().create();
            sim.world().add<AiBlackboardComponent>(collective.group);
            sim.world().add<AiGroupPlanComponent>(collective.group);
        }
        sim.registerPersistentComponent<RouteProgress>("demo.ai.route-progress",1);
        registerAiMemoryComponent(sim);
        registerAiPersonalityComponent(sim);
        if(online)registerAiOnlineLearningComponent(sim);
        if(analysis){registerAiPredictionComponent(sim);registerAiCounterfactualComponent(sim);}
        // All bindings are immutable, reconstructed from mapPlaced at setup;
        // native module config participates in GameCore's save/hash identity.
        sim.addSystem("demo.ai.observe",[bindings,model,collective,online,analysis,&game](Simulation& current){
            auto& w=current.world();const World& read=w;
            if(collective.group!=kNullEntity){
                auto* p=w.tryGet<AiBudgetParticipant>(collective.group);
                const auto* plan=read.tryGetConst<AiGroupPlanComponent>(collective.group);
                if(p){
                    p->sampleTick=UINT32_MAX;
                    if(plan&&!plan->plan.active){p->sampleTick=current.tick();p->revision=plan->plan.revision+1;}
                }
            }
            for (const auto& b:bindings) {
                auto* progress=w.tryGet<RouteProgress>(b.actor);
                auto* input=w.tryGet<AiPlanningInputComponent>(b.actor);
                auto* learned=w.tryGet<AiLearnedInputComponent>(b.actor);
                auto* participant=w.tryGet<AiBudgetParticipant>(b.actor);
                if(!progress||!participant||(b.learned?!learned:!input))continue;
                if(input)input->sampleTick=UINT32_MAX;
                if(learned)*learned={model,{},current.tick(),0,false};
                participant->sampleTick=UINT32_MAX;
                if (!eligible(game,current,b)) {
                    if(analysis)(void)expireAiReflection(current,b.actor);
                    if(online&&b.learned)(void)expireAiLearningTrial(current,b.actor);
                    continue;
                }
                const auto* orders=read.tryGetConst<g::Orders>(b.actor);
                const auto* mobile=read.tryGetConst<g::Mobile>(b.actor);
                const auto* tr=read.tryGetConst<Transform>(b.actor);
                const bool idle=orders->queue.empty()&&!mobile->moving;
                auto& p=progress->progress;
                const auto* lane=grouped(collective,b)?assignedLane(current,collective,b.actor):&b;
                if(collective.group!=kNullEntity)
                    (void)sampleAiDecisionLod(current,b.actor,collective.lod,
                        observerDistance(read,b.actor,collective.observer),b.actor.packed()+1,!idle);
                const bool arrived=lane&&p.visited<2 &&
                    (tr->pos-lane->points[p.visited]).xz().length()<=Real::fromRatio(3,4);
                if(analysis)ai_waypoint_demo::observeRouteReflection(game,current,b,lane,idle);
                // Reward the prior accepted movement only when its actual
                // outcome is observable at the existing route owner barrier.
                if(online&&b.learned){
                    if(const auto* learner=read.tryGetConst<AiOnlineLearningComponent>(b.actor);
                       learner&&learner->learning.pending.active){
                        const auto trial=learner->learning.pending;
                        const auto revision=learner->learning.revision;
                        if(idle&&p.visited<2&&trial.action==ai_waypoint_demo::desiredAction(p)){
                            const auto reward=arrived?1000:-500;
                            (void)recordAiLearningOutcome(current,b.actor,revision,trial.receipt,reward,
                                [&](const World& snapshot,Entity actor,std::uint32_t tick,const AiLearningTrial& pending,std::int32_t value){
                                    const auto* route=snapshot.tryGetConst<RouteProgress>(actor);
                                    const auto* position=snapshot.tryGetConst<Transform>(actor);
                                    if(actor!=b.actor||tick<=pending.acceptedTick||!route||!position||
                                        !aiGameOrderActor(game,current,actor,b.owner)||!aiGameOrderIdle(snapshot,actor)||
                                        route->progress.visited>=2||pending.action!=ai_waypoint_demo::desiredAction(route->progress))return false;
                                    const bool reached=(position->pos-b.points[route->progress.visited]).xz().length()<=Real::fromRatio(3,4);
                                    return value==(reached?1000:-500);
                                });
                        }
                        (void)expireAiLearningTrial(current,b.actor);
                    }
                }
                const auto* stamp=read.tryGetConst<AiDispatchComponent>(b.actor);
                const bool consumed=stamp&&stamp->stamp.consumed&&stamp->stamp.revision==p.revision;
                if (!ai_waypoint_demo::observe(p,true,idle,arrived,current.tick(),consumed)) continue;
                if(b.learned){
                    if(p.visited>=2){
                        if(analysis&&ai_waypoint_demo::routeReflectionNeedsSummary(read,b.actor)){
                            participant->revision=p.revision;participant->sampleTick=current.tick();
                        }
                        continue;
                    }
                    const auto* unit=read.tryGetConst<g::Unit>(b.actor);
                    const auto* state=read.resourceConst<g::GameState>();
                    if(!unit||!state)continue;
                    std::uint32_t mask=0;
                    for(std::size_t i=0;i<b.points.size();++i)
                        if(state->grid.passableAt(b.points[i],game.rules().types[unit->type].pathLayer))
                            mask|=std::uint32_t{1}<<i;
                    // The owner knows the route order. Online exploration must
                    // never repeatedly propose an action that cannot be accepted.
                    if(online)mask&=std::uint32_t{1}<<(ai_waypoint_demo::desiredAction(p)-1);
                    if(!mask)continue;
                    *learned={model,{p.visited==0?1000:0,p.visited==1?1000:0,0,0,0,0,0,0},current.tick(),mask,true};
                }else{
                    input->facts=ai_waypoint_demo::facts(p);
                    input->revision=p.revision;input->sampleTick=current.tick();
                }
                participant->revision=p.revision;participant->sampleTick=current.tick();
            }
        });
        SystemAccess observation;
        if(collective.group!=kNullEntity||analysis){
            observation.read<AiBudgetParticipant,AiPersonalityComponent,RouteProgress,Transform,Owner,
                             g::Unit,g::Mobile,g::Needs,g::Orders>()
                .read<PlayerInfo>().readResource<PlayerRoster>().writeResource<AiSharedBudget>();
        }
        if(collective.group!=kNullEntity)
            observation.read<AiBlackboardComponent,AiBlackboardRefComponent,AiMemoryComponent,AiDispatchComponent>()
                .write<AiGroupPlanComponent,AiPlanningInputComponent>().readResource<g::GameState>();
        if(analysis)
            observation.write<AiCounterfactualComponent,AiPredictionComponent>().readResource<g::GameState>();
        installAiAuthoredRuntime(sim,std::move(authored),capture,std::move(observation),
            [collective,bindings,analysis,&game](Simulation& current){
                prepareCollective(game,current,collective);
                if(analysis)ai_waypoint_demo::prepareRouteAnalysis(game,current,collective,bindings);
            });
        if(collective.group!=kNullEntity)
            sim.world().add<AiBudgetParticipant>(collective.group,AiBudgetParticipant{aiChannelBit(AiChannel::Group)});
        for (const auto& b:bindings) {
            auto& w=sim.world();
            w.add<RouteProgress>(b.actor);
            w.add<AiMemoryComponent>(b.actor);
            w.add<AiPersonalityComponent>(b.actor);
            if(b.profile){
                w.get<AiMemoryComponent>(b.actor).memory.config=b.profile->memory;
                auto& person=w.get<AiPersonalityComponent>(b.actor).personality;
                person.traits=b.profile->traits;person.recoveryPerTick=b.profile->recoveryPerTick;
            }
            const bool member=grouped(collective,b);
            if(collective.group!=kNullEntity)w.add<AiDecisionLodComponent>(b.actor);
            if(member){
                w.add<AiBlackboardRefComponent>(b.actor,AiBlackboardRefComponent{collective.group});
                const auto index=static_cast<std::size_t>(std::find_if(collective.members.begin(),collective.members.end(),
                    [&](const auto& m){return m.actor==b.actor;})-collective.members.begin());
                auto& traits=w.get<AiPersonalityComponent>(b.actor).personality.traits;
                if(!b.profile){
                    traits[static_cast<std::size_t>(AiTrait::Caution)]=index%2==0?900:100;
                    traits[static_cast<std::size_t>(AiTrait::Ambition)]=index%2==0?100:900;
                    traits[static_cast<std::size_t>(AiTrait::Discipline)]=static_cast<std::uint16_t>(500+index*20);
                }
            }
            if(analysis){w.add<AiPredictionComponent>(b.actor);w.add<AiCounterfactualComponent>(b.actor);}
            w.add<AiBudgetParticipant>(b.actor,AiBudgetParticipant{aiChannelBit(b.learned?AiChannel::Learned:AiChannel::Planning)|
                (member?aiChannelBit(AiChannel::Motivation):0u)|
                (analysis?(aiChannelBit(AiChannel::Prediction)|aiChannelBit(AiChannel::Counterfactual)):0u)});
            if(b.learned){
                if(online)w.add<AiOnlineLearningComponent>(b.actor,AiOnlineLearningComponent{model,{}});
                w.add<AiLearnedInputComponent>(b.actor,AiLearnedInputComponent{model});
                w.add<AiLearnedIntentComponent>(b.actor);
            }else{
                w.add<AiPlanningInputComponent>(b.actor,AiPlanningInputComponent{b.definition,0,{3,0}});
                w.add<AiPlanningIntentComponent>(b.actor);
            }
            w.add<AiDispatchComponent>(b.actor);
        }
        if(hasLearned)addAiLearnedSystem(sim,"ai.learned");
        sim.addSystem("demo.ai.command",[bindings,collective,&game,capture,online,analysis](Simulation& current){
            for (std::size_t index=0;index<bindings.size();++index) {
                const auto& b=bindings[index];
                if (!eligible(game,current,b)) continue;
                auto& w=current.world();const World& read=w;
                const auto* progress=read.tryGetConst<RouteProgress>(b.actor);
                const auto* orders=read.tryGetConst<g::Orders>(b.actor);
                const auto* mobile=read.tryGetConst<g::Mobile>(b.actor);
                if (!progress||progress->progress.visited>=2||!orders->queue.empty()||mobile->moving) continue;
                // Pre-action features derived solely from this authorized
                // autonomous actor's task state, never from hidden opponents.
                const auto visited=progress->progress.visited;
                const auto desired=ai_waypoint_demo::desiredAction(progress->progress);
                const bool member=grouped(collective,b);
                const auto* lane=member?assignedLane(current,collective,b.actor):&b;
                if(!lane||(member&&visited==1&&!firstArrivalsComplete(current,collective)))continue;
                if(member&&!evaluatedAiChannel(read,b.actor,current.tick(),AiChannel::Motivation))continue;
                const AiFeatures features{visited==0?1000:0,visited==1?1000:0,0,0,0,0,0,0};
                const auto delivery=dispatchAiGameOrder(game,current,b.actor,b.owner,
                    [&](const World&,Entity actor,std::uint32_t action)->std::optional<AiGameOrder>{
                        if(actor!=b.actor||action!=desired||action<1||action>2)return {};
                        return AiGameOrder{AiGameOrderKind::Move,lane->points[action-1],kNullEntity};
                    },
                    [&](const World&,Entity actor,std::uint32_t action,const AiGameOrder& command){
                        return actor==b.actor&&action==desired&&command.kind==AiGameOrderKind::Move&&
                            command.point==lane->points[action-1]&&
                            (!member||assignedLane(current,collective,b.actor)==lane);
                    },b.learned?AiChannel::Learned:AiChannel::Planning);
                const auto status=delivery.status;
                if(delivery.receipt){
                    // Receipt means accepted route request, NOT arrival. The
                    // project's topic 1 and joy impulse describe anticipation.
                    const auto& receipt=*delivery.receipt;
                    if(analysis)ai_waypoint_demo::captureRouteReflection(current,b,receipt);
                    if(online&&b.learned){
                        const auto* learner=read.tryGetConst<AiOnlineLearningComponent>(b.actor);
                        if(learner)(void)recordAiLearningTrial(current,b.actor,learner->learning.revision,receipt.revision,receipt.action,
                            [&](const World& snapshot,Entity actor,std::uint32_t tick,std::uint64_t revision,std::uint32_t action,const AiFeatures& observed){
                                return revision==receipt.revision&&action==receipt.action&&observed==features&&
                                    verifyAiGameOrderReceipt(snapshot,actor,tick,receipt);
                            });
                    }
                    const auto* memory=read.tryGetConst<AiMemoryComponent>(b.actor);
                    const auto* personality=read.tryGetConst<AiPersonalityComponent>(b.actor);
                    if(memory&&personality){
                        const AiLivingEvent event{
                            {receipt.revision,receipt.action,0,receipt.tick,receipt.tick,1,100,1000,AiEpisodeOrigin::Experienced},
                            {receipt.revision,{0,0,100,0},1000}};
                        (void)recordAiLivingEvent(current,b.actor,memory->memory.revision,
                            personality->personality.revision,event,
                            [&](const World& snapshot,Entity actor,std::uint32_t tick,const AiLivingEvent& e){
                                return verifyAiGameOrderReceipt(snapshot,actor,tick,receipt)&&
                                    e.episode.id==receipt.revision&&e.episode.subject==receipt.action&&
                                    e.episode.occurredAt==tick&&e.episode.topic==1&&
                                    e.episode.source==0&&e.episode.importance==100&&
                                    e.episode.confidence==1000&&e.episode.origin==AiEpisodeOrigin::Experienced&&
                                    e.affect.id==receipt.revision&&e.affect.confidence==1000&&
                                    e.affect.impulse==std::array<std::int16_t,aiAffectCount>{0,0,100,0};
                            });
                    }
                }
                // Learned predictions are not teacher demonstrations.
                if(capture&&!b.learned&&delivery.receipt){
                    // Exclusive demo capture owner. Sorted immutable binding
                    // ordinal plus tick gives strictly increasing IDs; no
                    // player ID, entity handle or personal data in samples.
                    const AiTrainingSample sample{(std::uint64_t(current.tick())+1)*256+index,
                        features,delivery.receipt->action};
                    (void)recordCommittedAiSample(current,b.actor,current.tick(),sample,
                        [&](const World& world,Entity actor,std::uint32_t tick,const AiTrainingSample& row){
                            return row.demonstrated==delivery.receipt->action&&row.features==features&&
                                verifyAiGameOrderReceipt(world,actor,tick,*delivery.receipt);
                        });
                }
                if (status==AiDispatchStatus::Accepted||status==AiDispatchStatus::Refused) {
                    auto* updated=w.tryGet<RouteProgress>(b.actor);
                    if (!updated) continue;
                    ai_waypoint_demo::attempted(updated->progress,current.tick());
                    if (status==AiDispatchStatus::Accepted && updated->accepted!=UINT32_MAX) ++updated->accepted;
                }
            }
        });
    }
};
}
std::unique_ptr<aiverse::game::NativeModule> createAiWaypoints() {
    return g::NativeSystem::installer<Waypoints>();
}
