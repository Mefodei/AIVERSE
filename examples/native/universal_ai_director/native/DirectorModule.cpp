#include "engine/game/NativeSystem.h"
#include "DirectorModule.h"
#include <aiverselib/BehaviorGameDirector.h>
#include <aiverselib/BehaviorGameAlliance.h>
#include <aiverselib/BehaviorData.h>
#include <array>
#include <tuple>
#include <stdexcept>

namespace {
using namespace aiverse;
using namespace aiverse::lib;
namespace g=aiverse::game;
using ai_director_lab::Progress;
constexpr std::int64_t restEvent=8201,challengeEvent=8202;
constexpr std::uint8_t participant=2,ally=3,enemy=4;
constexpr std::uint64_t allianceOffer=1;
constexpr std::uint32_t maxChallenges=3,restTicks=60;
bool computer(Simulation& sim,std::uint8_t slot){
    const auto* p=sim.player(slot);return p&&p->alive&&p->controller==SeatController::Computer;
}
bool owns(const World& w,Entity e,std::uint8_t player){
    const auto* o=w.tryGetConst<Owner>(e);const auto* u=w.tryGetConst<g::Unit>(e);
    return w.alive(e)&&o&&o->player==player&&u&&u->hp > Real{}&&
        !(u->flags&(g::kUnitOffMap|g::kUnitPossessed|g::kUnitUnderConstruction));
}
struct DirectorLab {
    static void setup(Simulation& sim, const Json& config) {
        auto& game = sim.module().as<g::GameCore>();
        using namespace ai_data;
        keys(config,"directorLab",{"director","negotiators","challengeType","spawnCell"});
        auto directorConfig=readAiDirectorConfig(required(config,"directorLab","director"));
        const auto* encounter=g::encounterConfig(sim.world());
        if(game.systems()||game.state(sim).grid.surf||!game.rules().scriptedAI||
           !game.rules().mech.diplomacy||!encounter||
           encounter->rules.maxWaveRestTicks<restTicks||!computer(sim,participant)||
           !computer(sim,ally)||!computer(sim,enemy))
            fail("directorLab","requires scripted computer seats, encounter pacing and alliance capability");
        const auto& placed=g::mapPlaced(sim.world());
        if(placed.size()!=4)fail("directorLab","expected observer, participant, ally and opponent anchors");
        const auto anchor=placed[1],partner=placed[2],opponent=placed[3];
        auto& world=sim.world();
        if(!owns(world,anchor,participant)||!owns(world,partner,ally)||!owns(world,opponent,enemy)||
           sim.allied(participant,ally)||sim.allied(participant,enemy))
            fail("directorLab","invalid authored seats or anchor ownership");
        // Separate AI decision actors for director and independent negotiators;
        // anchor entities are actual game participants. Director has its own stamp.
        const Entity director=world.create();
        const auto type=game.rules().findType(config.getStr("challengeType"));
        const auto& cell=array(required(config,"directorLab","spawnCell"),"directorLab.spawnCell",2);
        if(cell.size()!=2||type<0||std::size_t(type)>=game.rules().types.size())
            fail("directorLab","invalid challenge content");
        const auto& unitType=game.rules().types[type];
        if(unitType.structure||unitType.speed <= Real{}||unitType.weapons.empty())
            fail("directorLab","challenge must be a mobile armed unit");
        const auto& grid=game.state(sim).grid;
        const auto x=u32(cell[0],"directorLab.spawnCell.x",0,grid.w-1);
        const auto z=u32(cell[1],"directorLab.spawnCell.z",0,grid.h-1);
        const auto spawnPoint=grid.cellCenter(int(x),int(z));
        if(!grid.passableAt(spawnPoint,unitType.pathLayer))fail("directorLab","blocked spawn point");
        const auto& n=required(config,"directorLab","negotiators");
        keys(n,"directorLab.negotiators",{"participantUtility","allyUtility"});
        const auto left=field(n,"directorLab.negotiators","participantUtility",0,1000);
        const auto right=field(n,"directorLab.negotiators","allyUtility",0,1000);
        const auto parties=std::vector<AiNegotiatingParty>{{participant,1},{ally,1}};
        const auto offers=std::vector<AiNegotiationOffer>{{allianceOffer,{{participant,int32_t(left)},{ally,int32_t(right)}}}};
        registerAiAdaptiveComponents(sim);registerAiSocialComponents(sim);registerAiDispatchComponent(sim);
        sim.registerPersistentResource<Progress>("demo.ai.director.progress",1);
        sim.registerPersistentResource<AiOwnerEventCursor>("demo.ai.director.events",1);
        world.setResource<Progress>();world.setResource<AiOwnerEventCursor>();
        sim.addSystem("demo.ai.director.observe",[director,anchor,partner,&game](Simulation& current){
            auto& w=current.world();
            for(auto e:{director,anchor,partner}){
                if(auto* p=w.tryGet<AiBudgetParticipant>(e)){
                    p->sampleTick=UINT32_MAX;p->revision=std::uint64_t(current.tick())+1;
                }
            }
            if(auto* input=w.tryGet<AiDirectorInputComponent>(director)){
                *input={current.tick(),{},false};
                if(computer(current,participant)&&owns(w,anchor,participant)){
                    const auto* u=static_cast<const World&>(w).tryGetConst<g::Unit>(anchor);
                    const auto maximum=game.stat(current,anchor,g::Stat::MaxHp);
                    if(u&&maximum > Real{}){
                        const auto health=std::clamp<int64_t>((u->hp/maximum*Real::fromInt(1000)).floorInt(),0,1000);
                        const auto* progress=static_cast<const World&>(w).resourceConst<Progress>();
                        // Health is the actual observation, not a scripted
                        // tick threshold. Active challenge raises pressure.
                        const bool active=progress&&w.alive(progress->challenge);
                        input->sample={static_cast<int32_t>(health),
                            static_cast<int32_t>(std::max<int64_t>(1000-health,active?500:0))};
                        input->ready=true;
                        w.get<AiBudgetParticipant>(director).sampleTick=current.tick();
                    }
                }
            }
            if(aiGameAllianceEligible(game,current,anchor,participant,ally))
                w.get<AiBudgetParticipant>(anchor).sampleTick=current.tick();
            if(aiGameAllianceEligible(game,current,partner,ally,participant))
                w.get<AiBudgetParticipant>(partner).sampleTick=current.tick();
        });
        AiSharedBudgetConfig budget;budget.tickCredits=9;budget.caps.fill(0);
        budget.caps[static_cast<std::size_t>(AiChannel::Director)]=1;
        budget.caps[static_cast<std::size_t>(AiChannel::Negotiation)]=2;
        installAiSharedBudget(sim,"ai.budget",budget);
        AiDirectorComponent d;d.config=directorConfig;
        d.state.difficulty=std::clamp(500,d.config.minimum,d.config.maximum);
        world.add<AiBudgetParticipant>(director,AiBudgetParticipant{aiChannelBit(AiChannel::Director)});
        world.add<AiDirectorComponent>(director,d);world.add<AiDirectorInputComponent>(director);
        world.add<AiDirectorIntentComponent>(director);world.add<AiDispatchComponent>(director);
        for(auto e:{anchor,partner}){
            world.add<AiBudgetParticipant>(e,AiBudgetParticipant{aiChannelBit(AiChannel::Negotiation)});
            world.add<AiNegotiationQueryComponent>(e,AiNegotiationQueryComponent{1,2});
            world.add<AiNegotiationIntentComponent>(e);world.add<AiDispatchComponent>(e);
        }
        addAiDirectorSystem(sim,"ai.director");
        addAiNegotiationSystem(sim,SystemAccess::named("ai.negotiation"),[parties,offers](const World&,Entity,
            const AiNegotiationQueryComponent&,std::uint32_t)->std::optional<AiNegotiationSample>{
            return AiNegotiationSample{parties,offers};
        });
        sim.addSystem("demo.ai.director.dispatch",[director,anchor,partner,&game](Simulation& current){
            auto& w=current.world();
            auto* p=w.resource<Progress>();
            if(!p||!g::encounterConfig(w))return;
            (void)dispatchAiDirectorEncounter(current,director,participant,restTicks,restEvent,challengeEvent,
                [&](const World& read,Entity e,std::uint8_t seat,std::uint64_t cue){
                    if(e!=director||seat!=participant||!computer(current,participant)||
                       !owns(read,anchor,participant))return false;
                    if(cue==static_cast<uint8_t>(AiDirectorCue::Challenge))
                        return computer(current,enemy)&&game.hostile(current,participant,enemy)&&
                            p->spawned<maxChallenges&&!read.alive(p->challenge);
                    return cue==static_cast<uint8_t>(AiDirectorCue::Rest);
                });
            for(const auto& [e,from,to]:std::array<std::tuple<Entity,uint8_t,uint8_t>,2>{
                std::tuple{anchor,participant,ally},std::tuple{partner,ally,participant}}){
                const auto result=dispatchAiGameAlliance(game,current,e,from,to,allianceOffer,
                    [&](const World& read,Entity actor,uint8_t source,uint8_t dest,uint64_t offer){
                        return actor==e&&source==from&&dest==to&&offer==allianceOffer&&
                            owns(read,anchor,participant)&&owns(read,partner,ally);
                    });
                if(result.receipt!=AiAllianceReceiptKind::None&&p->allianceRequests!=UINT32_MAX)++p->allianceRequests;
                if(result.receipt==AiAllianceReceiptKind::Allied&&p->alliances<1)++p->alliances;
            }
        });
        sim.addSystem("demo.ai.director.content",[director,anchor,spawnPoint,type,&game](Simulation& current){
            auto& w=current.world();auto* p=w.resource<Progress>();
            auto* cursor=w.resource<AiOwnerEventCursor>();
            if(!p||!cursor||!g::encounterConfig(w))return;
            const auto batch=consumeAiOwnerEvents(current,*cursor,4096,
                [&](const World& read,const SimEvent& ev)->std::optional<AiOwnerEvent>{
                    if(ev.type!=g::kEvNative||ev.player!=participant||ev.a!=director||
                       !owns(read,anchor,participant))return {};
                    if(ev.value==restEvent)return AiOwnerEvent{1,director,anchor,ev.value};
                    if(ev.value==challengeEvent)return AiOwnerEvent{2,director,anchor,ev.value};
                    return {};
                });
            if(batch.status!=AiOwnerEventStatus::Complete)
                throw std::runtime_error("Director content event stage invalid or over budget");
            for(const auto& row:batch.rows){
                if(row.event.kind==1){
                    if(p->restRequests!=UINT32_MAX)++p->restRequests;
                    continue;
                }
                if(p->challengeRequests!=UINT32_MAX)++p->challengeRequests;
                if(p->spawned>=maxChallenges||w.alive(p->challenge)||!computer(current,enemy)||
                   !computer(current,participant)||!owns(w,anchor,participant)||
                   !game.hostile(current,enemy,participant)||!g::encWaveChallengeAllowed(current,participant))continue;
                const auto& grid=game.state(current).grid;
                if(!grid.passableAt(spawnPoint,game.rules().types[type].pathLayer))continue;
                // Authored spawn point, additionally refuse overlap with any
                // live unit. This small authored lab has bounded entities.
                bool occupied=false;
                static_cast<const World&>(w).eachExistingConst<Transform>([&](Entity e,const Transform& tr){
                    if(w.alive(e)&&static_cast<const World&>(w).tryGetConst<g::Unit>(e)&&
                       (tr.pos-spawnPoint).xz().length()<Real::fromInt(2))occupied=true;
                });
                if(occupied)continue;
                const auto e=game.spawn(current,uint16_t(type),enemy,spawnPoint);
                if(!w.alive(e)||!owns(w,e,enemy))continue;
                p->challenge=e;++p->spawned;
                Command attack;attack.tick=current.tick();attack.player=enemy;attack.type=g::kCmdAttack;
                attack.units={e};attack.target=anchor;
                if(const auto* tr=static_cast<const World&>(w).tryGetConst<Transform>(anchor))attack.point=tr->pos;
                game.applyCommand(current,attack);
            }
        });
    }
};
}
std::unique_ptr<aiverse::game::NativeModule> createAiDirectorLab(){return g::NativeSystem::installer<DirectorLab>();}
