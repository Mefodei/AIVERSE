#include "engine/game/NativeSystem.h"
#include "GatherModule.h"
#include "CommunityStory.h"
#include "CommunityReports.h"
#include "CommunityPresentation.h"
#include <aiverselib/BehaviorAuthoredEcs.h>
#include <aiverselib/BehaviorOwnerEvents.h>
#include <array>
#include <set>

namespace {
using namespace aiverse;
using namespace aiverse::lib;
using namespace ai_gather_demo;
namespace g=aiverse::game;
constexpr std::uint32_t gatherAction=1;
constexpr systems::MemoryConfig memoryConfig{16,40};
struct Agent {Entity actor;std::uint32_t definition;};
struct Slot {Entity object;std::int64_t key;};
constexpr std::uint8_t seat=2;

std::uint32_t after(std::uint32_t tick,std::uint32_t delay){
    return tick>UINT32_MAX-delay?UINT32_MAX:tick+delay;
}
bool authorized(const World& world,Entity actor,Entity slot,Entity object,std::uint64_t action,
                std::span<const Agent> agents,std::span<const Slot> slots){
    return action==gatherAction&&slot==object&&world.alive(actor)&&world.alive(object)&&
        std::any_of(agents.begin(),agents.end(),[&](const auto& a){return a.actor==actor;})&&
        std::any_of(slots.begin(),slots.end(),[&](const auto& s){return s.object==object;});
}
struct GatherLab {
    static Json viewSnapshot(g::GameCore& game,Simulation& sim,std::uint8_t viewer){
        return communityPresentation(game,sim,viewer);
    }
    static void inspectComponents(World& world,Entity e,Json& components,Json& schemas){
        community_inspect::append(static_cast<const World&>(world),e,components,schemas);
    }
    static void setup(Simulation& sim, const Json& config) {
        auto& game = sim.module().as<g::GameCore>();
        using namespace ai_data;
        keys(config,"gatherLab",{"planning","actors","nodes","base","community"});
        if(game.systems()||!game.rules().scriptedAI||game.state(sim).grid.surf)
            throw std::invalid_argument("Gather Lab requires shared planar orders and exclusive scripted AI");
        auto authored=readAiPlanning(required(config,"gatherLab","planning"));
        if(!authored.sharedBudget||authored.capture)fail("gatherLab","shared planning budget required; capture disabled");
        CommunityConfig community;
        if(config.has("community")){
            const auto& c=config["community"];keys(c,"gatherLab.community",{"deliveriesPerWorker","delegationTicks","llmReplyTicks","llmStrategyTicks"});
            community={true,field(c,"gatherLab.community","deliveriesPerWorker",1,1000),
                field(c,"gatherLab.community","delegationTicks",1,36000)};
            if(c.has("llmReplyTicks"))community.llmReplyTicks=field(c,"gatherLab.community","llmReplyTicks",0,1200);
            if(c.has("llmStrategyTicks"))community.llmStrategyTicks=field(c,"gatherLab.community","llmStrategyTicks",0,1200);
            if((community.llmReplyTicks||community.llmStrategyTicks)&&authored.sharedBudget->caps[static_cast<std::size_t>(AiChannel::LlmBridge)]<aiLlmBridgeCredits)
                fail("gatherLab.community","LLM bridge cap insufficient");
            if(authored.sharedBudget->caps[static_cast<std::size_t>(AiChannel::Organization)]<communityOrganizationCredits)
                fail("gatherLab.community","Organization cap >= 256 required");
            if(authored.sharedBudget->caps[static_cast<std::size_t>(AiChannel::Intelligence)]<communityIntelligenceCredits)
                fail("gatherLab.community","Intelligence cap >= 65 required");
            if(authored.sharedBudget->caps[static_cast<std::size_t>(AiChannel::Story)]<communityStoryCredits||
               authored.sharedBudget->caps[static_cast<std::size_t>(AiChannel::Dialogue)]<communityDialogueCredits)
                fail("gatherLab.community","Story and Dialogue caps insufficient");
            if(authored.sharedBudget->caps[static_cast<std::size_t>(AiChannel::Evolution)]<aiEvolutionCredits)
                fail("gatherLab.community","Evolution cap insufficient");
        }
        std::optional<AiPlanningDefinition> creativeDefinition;
        for(const auto& d:authored.definitions){
            if(d.id==communityCreativeDefinition){
                if(!validCommunityCreativeDefinition(d))fail("gatherLab.planning","invalid creative vocabulary");
                if(community.enabled)creativeDefinition=d;
                continue;
            }
            if(d.actions.size()!=1||d.actions.front().id!=gatherAction)
                fail("gatherLab.planning","expected one Gather action");
            for(const auto facts:{AiFacts{0},AiFacts{1}}){
                const auto decision=evaluateAiDefinition(d,facts,{1,0},{});
                if(decision.status!=AiPlanStatus::Found||decision.action!=(facts?0u:gatherAction))
                    fail("gatherLab.planning","definition does not match delivery goal");
            }
        }
        auto& world=sim.world();const World& read=world;
        const auto placed=[&](std::uint32_t index){
            if(index>=g::mapPlaced(read).size()||!read.alive(g::mapPlaced(read)[index]))
                fail("gatherLab","invalid placed entity");
            return g::mapPlaced(read)[index];
        };
        const auto base=placed(field(config,"gatherLab","base",0,65535));
        const auto resource=game.rules().findResource("ore");
        const auto* baseOwner=read.tryGetConst<Owner>(base);
        const auto* baseUnit=read.tryGetConst<g::Unit>(base);
        if(resource<0||resource>=32||!baseOwner||baseOwner->player!=seat||!baseUnit||
           baseUnit->type>=game.rules().types.size()||
           !(game.rules().types[baseUnit->type].dropoffMask&(1u<<resource))||
           game.rules().resources[resource].kind!=g::ResourceKind::Stock)
            fail("gatherLab.base","expected own stock resource dropoff");
        std::vector<Agent> agents;std::vector<Slot> slots;std::set<std::uint64_t> seen{base.packed()};
        const auto& actorRows=array(required(config,"gatherLab","actors"),"gatherLab.actors",16);
        const auto& nodeRows=array(required(config,"gatherLab","nodes"),"gatherLab.nodes",16);
        if(actorRows.empty()||nodeRows.empty())fail("gatherLab","actors and nodes required");
        for(std::size_t i=0;i<actorRows.size();++i){
            const auto p=at("gatherLab.actors",i);const auto& row=actorRows[i];
            keys(row,p,{"placedIndex","definition"});
            const auto e=placed(field(row,p,"placedIndex",0,65535));
            const auto definition=field(row,p,"definition");
            if((definition==communityCreativeDefinition&&!creativeDefinition)||
               !aiGameOrderActor(game,sim,e,seat)||!read.tryGetConst<g::Cargo>(e)||
               !seen.insert(e.packed()).second||std::none_of(authored.definitions.begin(),authored.definitions.end(),
                   [&](const auto& d){return d.id==definition;}))fail(p,"ineligible or duplicate actor");
            const auto* unit=read.tryGetConst<g::Unit>(e);
            if(std::none_of(game.rules().types[unit->type].gathers.begin(),game.rules().types[unit->type].gathers.end(),
                [&](const auto& def){return def.res==resource&&def.carry > Real{};}))fail(p,"missing ore gather capability");
            agents.push_back({e,definition});
        }
        for(std::size_t i=0;i<nodeRows.size();++i){
            const auto e=placed(u32(nodeRows[i],at("gatherLab.nodes",i),0,65535));
            const auto* stock=read.tryGetConst<g::ResourceStock>(e);
            const auto* unit=read.tryGetConst<g::Unit>(e);
            const auto* tr=read.tryGetConst<Transform>(e);
            if(!seen.insert(e.packed()).second||!stock||stock->res!=resource||!unit||
               unit->type>=game.rules().types.size()||!tr||!stock->infinite||
               game.rules().types[unit->type].structure||game.rules().types[unit->type].dropoffMask)
                fail("gatherLab.nodes","expected distinct nonblocking infinite stock nodes");
            slots.push_back({e,static_cast<std::int64_t>(i+1)});
        }
        std::sort(agents.begin(),agents.end(),[](auto a,auto b){return a.actor.packed()<b.actor.packed();});
        if(creativeDefinition&&(slots.size()!=2||authored.sharedBudget->caps[static_cast<std::size_t>(AiChannel::Creativity)]<communityCreativeCredits))
            fail("gatherLab.community","Creativity requires two nodes and sufficient credits");
        std::vector<Entity> candidates;systems::Quantities capacity;
        registerAiSmartSlotComponent(sim);
        sim.registerPersistentResource<GatherBook>("demo.ai.gather.book",1);
        sim.registerPersistentResource<AiInteractionLeaseScope>("demo.ai.gather.leases",1);
        sim.registerPersistentResource<AiOwnerEventCursor>("demo.ai.gather.deposit-cursor",1);
        sim.registerPersistentComponent<GatherProgress>("demo.ai.gather.progress",1);
        world.setResource<GatherBook>();world.setResource<AiInteractionLeaseScope>();
        world.setResource<AiOwnerEventCursor>();
        for(const auto& s:slots){
            // One real resource entity doubles as its single authored slot.
            world.add<AiSmartSlotComponent>(s.object,AiSmartSlotComponent{s.object,s.key,gatherAction,1});
            candidates.push_back(s.object);capacity.emplace(s.key,1);
        }
        sim.addPersistentLoadValidator("demo.ai.gather.scope",[capacity,agents,slots](const World& w,std::string& reason){
            const auto* book=w.resourceConst<GatherBook>();const auto* scope=w.resourceConst<AiInteractionLeaseScope>();
            if(!book||!scope||!aiInteractionScopeMatches(book->book,*scope)||
               book->book.tickets.size()!=scope->leases.size()){
                reason="Gather reservation scope differs";return false;
            }
            for(const auto& lease:scope->leases)
                if(!aiInteractionTicketMatches(book->book,lease)||!capacity.contains(lease.ref.capacityKey)||
                   std::none_of(agents.begin(),agents.end(),[&](const auto& a){return a.actor==lease.ref.actor;})||
                   std::none_of(slots.begin(),slots.end(),[&](const auto& s){return s.object==lease.ref.slot&&
                       s.object==lease.object&&s.key==lease.ref.capacityKey;})||lease.action!=gatherAction){
                    reason="Gather lease outside authored scope";return false;
                }
            for(const auto& [key,amount]:capacity){
                (void)amount;std::size_t used=0;
                for(const auto& lease:scope->leases)if(lease.ref.capacityKey==key)++used;
                if(used>1){reason="Gather slot capacity exceeded";return false;}
            }
            return true;
        });
        if(community.enabled){
            setupCommunity(sim,base,agents,slots);
            setupCommunityStory(sim,base);
            if(community.llmStrategyTicks&&(!creativeDefinition||agents[0].definition!=communityCreativeDefinition))
                fail("gatherLab.community","LLM strategy requires creative speaker");
            if(community.llmReplyTicks||community.llmStrategyTicks){
                registerAiLlmBridgeComponent(sim);
                world.add<AiLlmBridgeComponent>(agents[0].actor);
                if(community.llmReplyTicks){
                    sim.registerPersistentComponent<CommunityLlmDialogueState>("demo.ai.community.llm-dialogue",1);
                    world.add<CommunityLlmDialogueState>(agents[0].actor);
                }
                if(community.llmStrategyTicks){
                    sim.registerPersistentComponent<CommunityLlmStrategy>("demo.ai.community.llm-strategy",1);
                    world.add<CommunityLlmStrategy>(agents[0].actor);
                    const auto speaker=agents[0].actor;
                    const auto model=aiDefinitionHash(std::span<const AiPlanningDefinition>(&*creativeDefinition,1));
                    sim.addPersistentLoadValidator("demo.ai.community.llm-strategy",[speaker,model](const World& r,std::string& reason){
                        if(!r.alive(speaker))return true;
                        const auto* c=r.tryGetConst<CommunityLlmStrategy>(speaker);
                        const auto* p=r.tryGetConst<GatherProgress>(speaker);
                        const auto* b=r.tryGetConst<AiLlmBridgeComponent>(speaker);
                        if(!c||!p||!b||!validCommunityLlmStrategy(*c)||c->lastTrip>p->accepted||
                           (c->choice&&(c->model!=model||c->request>b->bridge.lastRequest))){
                            reason="Community LLM strategy state invalid";return false;
                        }
                        return true;
                    });
                }
                installAiLlmReplyCommand(sim,communityLlmReplyCommand);
                addAiLlmExpirySystem(sim,"demo.ai.community.llm-expiry");
            }
            setupCommunityReports(sim,agents);
            setupCommunityEvolution(sim,base,agents);
            if(creativeDefinition)setupCommunityCreativity(sim,agents,slots,*creativeDefinition);
            for(const auto& a:agents)world.add<AiDialogueComponent>(a.actor);
        }
        const auto questDefs=communityQuestDefs();const auto narrative=communityNarrativeWorld();
        // GameCore orders, movement and visibility run before these native
        // stages. Count only the real owner deposit event, never planner effects.
        sim.addSystem("demo.ai.gather.observe",[agents,slots,candidates,capacity,base,resource,community,&game](Simulation& current){
            auto& w=current.world();const World& read=w;
            auto* book=w.resource<GatherBook>();auto* scope=w.resource<AiInteractionLeaseScope>();
            if(!book||!scope)return;
            const auto permit=[&](const World& r,Entity a,Entity slot,Entity object,std::uint64_t action){
                return authorized(r,a,slot,object,action,agents,slots);
            };
            const auto cleanup=reconcileAiGameGatherSlots(game,current,book->book,*scope,256,permit);
            if(!cleanup.valid)throw std::runtime_error("Gather lease reconciliation failed");
            const auto tick=current.tick();
            auto* cursor=w.resource<AiOwnerEventCursor>();
            if(!cursor)throw std::runtime_error("Gather event cursor missing");
            const auto projectDeposit=[&](const World& r,const SimEvent& ev)->std::optional<AiOwnerEvent>{
                    if(ev.type!=g::kEvGathered||ev.player!=seat||ev.b!=base||ev.value!=resource||
                       !r.alive(ev.a)||!r.alive(base)||
                       std::none_of(agents.begin(),agents.end(),[&](const auto& a){return a.actor==ev.a;}))return {};
                    const auto* actorOwner=r.tryGetConst<Owner>(ev.a);
                    const auto* depotOwner=r.tryGetConst<Owner>(base);
                    if(!actorOwner||!depotOwner||actorOwner->player!=seat||depotOwner->player!=seat)return {};
                    return AiOwnerEvent{1,ev.a,base,ev.value};
                };
            const auto deposits=consumeAiOwnerEvents(current,*cursor,4096,projectDeposit);
            if(deposits.status!=AiOwnerEventStatus::Complete)
                throw std::runtime_error("Gather event stage repeated or event budget exceeded");
            if(community.enabled&&communityDepot(read,base)){
                // Independent canonical observer cursor, not a second event bus.
                const auto story=collectAiStoryEvents(current,base,4096,projectDeposit,
                    [&](const World&,const auto& row)->std::optional<AiStoryEvent>{
                        return AiStoryEvent{0,row.event.actor.packed(),base.packed(),row.tick,1,1000};
                    });
                if(story!=AiOwnerEventStatus::Complete)
                    throw std::runtime_error("Community story event collection failed");
            }
            if(community.enabled){
                sampleCommunity(game,current,base);
                sampleCommunityStory(game,current,base);
            }
            for(std::size_t ordinal=0;ordinal<agents.size();++ordinal){
                const auto& a=agents[ordinal];
                auto* p=w.tryGet<GatherProgress>(a.actor);
                auto* input=w.tryGet<AiPlanningInputComponent>(a.actor);
                auto* participant=w.tryGet<AiBudgetParticipant>(a.actor);
                if(!p||!input||!participant)continue;
                input->sampleTick=UINT32_MAX;participant->sampleTick=UINT32_MAX;p->candidateTick=UINT32_MAX;
                if((community.llmReplyTicks||community.llmStrategyTicks)&&a.actor==agents[0].actor){
                    const bool dialogue=communityDialoguePending(game,current,base,agents,a.actor);
                    if((communityDialogueLlmPending(read,a.actor)&&!dialogue)||
                       (communityStrategyPending(read,a.actor)&&(!p->inFlight||dialogue||
                         !communityWorker(game,current,base,a.actor))))cancelCommunityLlm(current,a.actor);
                }
                if(!aiGameOrderActor(game,current,a.actor,seat)){
                    if(community.enabled&&a.definition==communityCreativeDefinition)cancelCommunityCreativeTrip(current,a.actor);
                    continue;
                }
                const auto* cargo=read.tryGetConst<g::Cargo>(a.actor);
                const auto* orders=read.tryGetConst<g::Orders>(a.actor);
                if(!cargo||!orders)continue;
                if(p->inFlight){
                    const bool deposited=std::any_of(deposits.rows.begin(),deposits.rows.end(),[&](const auto& row){
                        return row.event.actor==a.actor&&row.event.kind==1;
                    });
                    if(deposited){
                        if(community.llmStrategyTicks)cancelCommunityStrategyRequest(current,a.actor);
                        if(community.enabled){
                            if(a.definition==communityCreativeDefinition)finishCommunityCreativeTrip(game,current,base,a.actor,ordinal,deposits);
                            finishCommunityTrial(game,current,base,a.actor,ordinal,deposits,true);
                            recordCommunityOutcome(game,current,base,a.actor,ordinal,*p,deposits,true);
                        }
                        if(p->delivered<community.deliveries)++p->delivered;
                        p->inFlight=false;p->retryAt=tick;
                    }else if(orders->queue.empty()){
                        if(community.llmStrategyTicks)cancelCommunityStrategyRequest(current,a.actor);
                        if(community.enabled){
                            if(a.definition==communityCreativeDefinition)cancelCommunityCreativeTrip(current,a.actor);
                            if(cargo->amount == Real{}){
                                finishCommunityTrial(game,current,base,a.actor,ordinal,deposits,false);
                                recordCommunityOutcome(game,current,base,a.actor,ordinal,*p,deposits,false);
                            }else cancelCommunityTrial(current,a.actor);
                        }
                        p->inFlight=false;p->retryAt=after(tick,10);
                    }else if(orders->queue.front().type==g::OrderType::Gather&&
                        orders->queue.front().param==g::kGatherOnceParam&&
                        std::none_of(scope->leases.begin(),scope->leases.end(),[&](const auto& l){return l.ref.actor==a.actor;})){
                        // Expired or unauthorized exact Gather: use normal Stop.
                        Command stop;stop.tick=tick;stop.player=seat;stop.type=g::kCmdStop;stop.units={a.actor};
                        game.applyCommand(current,stop);
                        p->retryAt=after(tick,10);continue;
                    }else{
                        if(community.llmStrategyTicks&&a.actor==agents[0].actor&&
                           !communityDialoguePending(game,current,base,agents,a.actor))sampleCommunityStrategy(current,a.actor);
                        continue;
                    }
                }
                if(!aiGameOrderIdle(read,a.actor)||cargo->amount > Real{}||tick<p->retryAt)continue;
                if(community.enabled&&communityDialoguePending(game,current,base,agents,a.actor)){
                    if(community.llmReplyTicks&&communityDialogueLlmPending(read,a.actor)){
                        participant->revision=p->revision;participant->sampleTick=tick;
                    }else if(p->revision!=UINT64_MAX){++p->revision;participant->revision=p->revision;participant->sampleTick=tick;}
                    continue; // one shared action gate: no Gather proposal this tick
                }
                if(p->delivered>=community.deliveries){
                    input->facts=1;input->revision=p->revision;input->sampleTick=tick;
                    participant->revision=p->revision;participant->sampleTick=tick;continue;
                }
                if(community.enabled&&!communityMayWork(read,base,a.actor,tick))continue;
                const auto* unit=read.tryGetConst<g::Unit>(a.actor);
                const auto* tr=read.tryGetConst<Transform>(a.actor);
                if(!unit||!tr)continue;
                const auto& type=game.rules().types[unit->type];
                auto& grid=game.state(current).grid;
                if(community.enabled)beginCommunityTrial(game,current,base,agents,ordinal);
                const bool creative=community.enabled&&a.definition==communityCreativeDefinition;
                const auto ranked=observeAiGameGatherSlots(game,current,a.actor,seat,gatherAction,candidates,
                    p->memory,memoryConfig,book->book,capacity,AiQueryConfig{},16,creative?2:1,4096,permit,
                    [&](const World& r,Entity,Entity slot,Entity object)->std::optional<AiQueryCandidate>{
                        const auto* desc=r.tryGetConst<AiSmartSlotComponent>(slot);
                        const auto* target=r.tryGetConst<Transform>(object);
                        if(!desc||!target)return {};
                        std::vector<Vec3> path;
                        const bool reachable=grid.findPath(tr->pos,target->pos,type.pathLayer,path,2048,
                            g::MapGrid::clearanceFor(type.radius));
                        // Actual owner path, not a second solver or Euclidean reachability.
                        Real distance{};auto previous=tr->pos;
                        for(const auto& point:path){distance+=(point-previous).xz().length();previous=point;}
                        return AiQueryCandidate{static_cast<std::uint64_t>(desc->capacityKey),desc->tags,
                            static_cast<std::int32_t>(std::clamp<std::int64_t>(distance.floorInt(),0,1000000)),0,
                            community.enabled?(communitySlotUtility(r,base,a.actor,desc->capacityKey,tick)+
                                communityReportUtility(r,a.actor,desc->capacityKey,tick)+
                                communityEvolutionUtility(current,a.actor,desc->capacityKey)):0,reachable};
                    });
                if(ranked.status!=AiQueryStatus::Complete||ranked.ranked.empty()){p->retryAt=after(tick,10);continue;}
                const auto best=std::find_if(slots.begin(),slots.end(),[&](const auto& s){return std::uint64_t(s.key)==ranked.ranked.front().id;});
                if(best==slots.end())continue;
                AiFacts facts=0;
                if(creative){
                    // Do not change the tested genome\x27s policy during scored trials.
                    facts=communityNodeFact(static_cast<std::uint32_t>(best->key));
                    if(!currentAiEvolutionGenome(current,a.actor))for(const auto& row:ranked.ranked)
                        facts|=communityNodeFact(static_cast<std::uint32_t>(row.id));
                }
                const auto* stamp=read.tryGetConst<AiDispatchComponent>(a.actor);
                const bool consumed=stamp&&stamp->stamp.consumed&&stamp->stamp.revision==p->revision;
                if(consumed||p->object!=best->object||p->key!=best->key||input->facts!=facts){
                    if(p->revision==UINT64_MAX)continue;
                    ++p->revision;
                }
                p->object=best->object;p->slot=best->object;p->key=best->key;p->candidateTick=tick;
                input->facts=facts;input->revision=p->revision;input->sampleTick=tick;
                participant->revision=p->revision;participant->sampleTick=tick;
            }
            if(community.enabled)sampleCommunityEvolution(game,current,base,agents);
        });
        if(community.enabled)sim.addSystem("demo.ai.community.knowledge",[agents,base,&game](Simulation& current){
            if(!society::advance(current.world(),current.tick()))throw std::runtime_error("Community SOCIETY stage failed");
            relayCommunityReports(game,current,base,agents);
        });
        SystemAccess observation;
        if(community.enabled){
            observation.read<Owner,Transform,g::Unit,g::Mobile,g::Needs,g::Orders,GatherProgress>()
                .read<AiBudgetParticipant,AiPersonalityComponent,AiMemoryComponent,AiEvolutionTrialComponent>()
                .read<AiBlackboardComponent,AiBlackboardRefComponent,society::Person,society::DisclosureScope,society::Contact>()
                .read<PlayerInfo>().readResource<PlayerRoster>()
                .write<CommunityStory,AiEmergentStoryComponent,AiDialogueComponent,AiOrganizationComponent>()
                .write<AiDispatchComponent,AiIntelligenceComponent,AiEvolutionComponent>()
                .writeResource<AiSharedBudget>();
            if(community.llmReplyTicks)
                observation.write<CommunityLlmDialogueState,AiLlmBridgeComponent>();
            else if(!(creativeDefinition&&community.llmStrategyTicks))
                observation.read<AiLlmBridgeComponent>();
            if(creativeDefinition){
                observation.read<AiPlanningInputComponent>().write<AiCreativityComponent>();
                if(community.llmStrategyTicks)
                    observation.read<CommunityCreativeTrip>().write<AiLlmBridgeComponent,CommunityLlmStrategy>();
            }
        }
        installAiAuthoredRuntime(sim,std::move(authored),false,std::move(observation),
            [agents,base,community,questDefs,narrative,creativeDefinition,&game](Simulation& current){
            if(community.enabled){
                prepareCommunity(game,current,base,agents,community);
                assessCommunityIntelligence(game,current,base,agents);
                advanceCommunityStory(game,current,base,agents,questDefs,narrative,community.llmReplyTicks);
                advanceCommunityEvolution(game,current,base,agents);
                if(community.llmStrategyTicks&&creativeDefinition&&
                   !communityDialoguePending(game,current,base,agents,agents[0].actor))
                    advanceCommunityStrategy(game,current,base,agents[0].actor,community.llmStrategyTicks,*creativeDefinition);
                if(creativeDefinition)for(const auto& a:agents)if(a.definition==creativeDefinition->id)
                    evaluateCommunityCreativity(game,current,base,a.actor,*creativeDefinition);
            }
        });
        if(community.enabled){
            world.add<AiBudgetParticipant>(base,AiBudgetParticipant{aiChannelBit(AiChannel::Organization)|aiChannelBit(AiChannel::Story)|aiChannelBit(AiChannel::Evolution)});
            world.add<AiDispatchComponent>(base);
        }
        for(const auto& a:agents){
            world.add<GatherProgress>(a.actor);
            world.add<AiBudgetParticipant>(a.actor,AiBudgetParticipant{aiChannelBit(AiChannel::Planning)|
                (community.enabled?(aiChannelBit(AiChannel::Intelligence)|aiChannelBit(AiChannel::Dialogue)):0u)|
                (creativeDefinition&&a.definition==creativeDefinition->id?aiChannelBit(AiChannel::Creativity):0u)|
                ((community.llmReplyTicks||community.llmStrategyTicks)&&a.actor==agents[0].actor?aiChannelBit(AiChannel::LlmBridge):0u)});
            world.add<AiPlanningInputComponent>(a.actor,AiPlanningInputComponent{a.definition,0,{1,0}});
            world.add<AiPlanningIntentComponent>(a.actor);world.add<AiDispatchComponent>(a.actor);
        }
        sim.addSystem("demo.ai.gather.dispatch",[agents,slots,capacity,base,community,creativeDefinition,&game](Simulation& current){
            auto& w=current.world();
            auto* book=w.resource<GatherBook>();auto* scope=w.resource<AiInteractionLeaseScope>();
            if(!book||!scope)return;
            for(std::size_t i=0;i<agents.size();++i){
                const auto& a=agents[i];auto* p=w.tryGet<GatherProgress>(a.actor);
                if(!p||p->inFlight||p->delivered>=community.deliveries||p->candidateTick!=current.tick()||
                    (community.enabled&&!communityMayWork(w,base,a.actor,current.tick())))continue;
                auto logicalAction=gatherAction;
                const bool creative=creativeDefinition&&a.definition==creativeDefinition->id;
                if(creative){
                    const auto preference=communityStrategyPreference(current,a.actor,*creativeDefinition);
                    const auto choice=selectCommunityCreativeAction(current,a.actor,*creativeDefinition,slots,preference);
                    if(!choice)continue;
                    logicalAction=*choice;p=w.tryGet<GatherProgress>(a.actor);
                    if(!p)continue;
                }
                const auto ticket=static_cast<std::int64_t>((std::uint64_t(current.tick())+1)*256+i);
                const auto result=dispatchAiGameGatherSlot(game,current,a.actor,seat,p->slot,p->key,p->object,
                    gatherAction,ticket,1200,p->memory,book->book,capacity,*scope,
                    [&](const World& r,Entity actor,Entity slot,Entity object,std::uint64_t action){
                        return authorized(r,actor,slot,object,action,agents,slots)&&
                            (!community.enabled||communityMayWork(r,base,actor,current.tick()));
                    },logicalAction);
                if(result.receipt){
                    if(creative)beginCommunityCreativeTrip(current,a.actor,*result.receipt,*creativeDefinition);
                    if(p->accepted!=UINT32_MAX)++p->accepted;
                    p->inFlight=true;
                }else if(result.status==AiDispatchStatus::Refused)p->retryAt=after(current.tick(),10);
            }
            if(community.enabled)for(const auto& a:agents){
                const auto* p=w.tryGetConst<GatherProgress>(a.actor);
                if(!p||!p->inFlight){
                    cancelCommunityTrial(current,a.actor);
                    if(a.definition==communityCreativeDefinition)cancelCommunityCreativeTrip(current,a.actor);
                }
            }
        });
    }
};
}
std::unique_ptr<aiverse::game::NativeModule> createAiGatherLab(){return g::NativeSystem::installer<GatherLab>();}
