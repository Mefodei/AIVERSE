// Optional local authoritative host for the Gather Lab. No network listener,
// no client command sink, no external inference during replay or ECS ticks.
#include "examples/native/universal_ai_gather/native/CommunityLlmStrategy.h"
#include <aiverselib/BehaviorLlmHostPump.h>
#include <aiverselib/BehaviorLlmSpoolTransport.h>
#include "engine/sim/Replay.h"
#include "engine/game/GameCore.h"
#include <array>
#include <chrono>
#include <iostream>
#include <thread>

using namespace aiverse;
using namespace aiverse::lib;
using namespace ai_gather_demo;
namespace {
std::unique_ptr<Simulation> make(const std::string& rules,const std::string& map,const SimConfig& cfg){
    std::vector<g::NativeDefinition> defs{{"ai_gather_lab",1,&createAiGatherLab}};
    auto sim=std::make_unique<Simulation>(cfg,std::make_unique<g::GameCore>(std::move(defs)));
    sim->setup(Json::parseFile(rules),Json::parseFile(map));return sim;
}
std::optional<std::string> describe(std::uint64_t catalog,bool option,std::uint32_t id){
    if(catalog==communityStrategyCatalog){
        if(option){
            if(id==1)return "Prefer resource node 1 on a future legal unscored trip";
            if(id==2)return "Prefer resource node 2 on a future legal unscored trip";
            return {};
        }
        switch(id){
        case 1:return "Speaker curiosity, 0 to 1000";
        case 2:return "Retained firsthand successful deliveries at node 1";
        case 3:return "Retained firsthand empty trips at node 1";
        case 4:return "Retained firsthand successful deliveries at node 2";
        case 5:return "Retained firsthand empty trips at node 2";
        default:return {};
        }
    }
    if(catalog!=communityLlmCatalog)return {};
    if(option){
        switch(id){
        case 1:return "Acknowledge the delivery review without disclosing node information";
        case 2:return "Share the historical successful delivery from resource node 1";
        case 3:return "Share the historical successful delivery from resource node 2";
        default:return {};
        }
    }
    switch(id){
    case 1:return "Directed trust toward listener, 0 to 1000";
    case 2:return "Speaker sociability, 0 to 1000";
    case 3:return "Retained firsthand successful delivery memories at node 1";
    case 4:return "Retained firsthand successful delivery memories at node 2";
    default:return {};
    }
}
int replay(const std::string& path){
    Replay rep;std::string error;
    if(!rep.load(path,&error)||!rep.playableHere(&error)||rep.module!="game"||rep.endTick>100000||
       rep.dataHash!=hashGameData(rep.rulesPath,rep.mapPath)){
        std::cerr<<"Replay input refused: "<<error<<"\n";return 2;
    }
    auto sim=make(rep.rulesPath,rep.mapPath,SimConfig{rep.seed,rep.tickRate,rep.inputDelay,true});
    for(const auto& c:rep.commands){
        if(c.player!=0||c.type!=communityLlmReplyCommand||c.tick>=rep.endTick||!c.seq){
            std::cerr<<"Unexpected command in local LLM replay\n";return 2;
        }
        sim->inject(c);
    }
    std::size_t checkpoint=0;
    while(sim->tick()<rep.endTick){
        const auto before=sim->tick();sim->step();
        if(sim->tick()==before)return 2;
        if(checkpoint<rep.checksums.size()&&rep.checksums[checkpoint].first==sim->tick()){
            if(rep.checksums[checkpoint++].second!=sim->checksum()){
                std::cerr<<"Replay mismatch at "<<sim->tick()<<"\n";return 1;
            }
        }
    }
    const bool match=checkpoint==rep.checksums.size()&&sim->checksum()==rep.finalChecksum;
    std::cout<<"Replay "<<(match?"OK":"MISMATCH")<<": "<<sim->tick()<<" ticks\n";
    return match?0:1;
}
int live(const std::string& rules,const std::string& map,const std::string& spool,
    const std::string& output,std::uint32_t ticks){
    const SimConfig cfg{29,20,2,true};
    auto sim=make(rules,map,cfg);
    const auto& placed=g::mapPlaced(sim->world());
    if(placed.size()<5)throw std::invalid_argument("Expected Gather Lab map");
    std::array<Entity,3> workers{placed[2],placed[3],placed[4]};
    std::sort(workers.begin(),workers.end(),[](Entity a,Entity b){return a.packed()<b.packed();});
    const auto base=placed[1],speaker=workers[0],listener=workers[1];
    if(!sim->world().tryGetConst<AiLlmBridgeComponent>(speaker)||
       !sim->world().tryGetConst<CommunityStory>(base)||sim->hasCommandSink()||!sim->config().recordCommands)
        throw std::invalid_argument("Enable community llmReplyTicks or llmStrategyTicks on the authored Gather Lab");
    AiLlmSpoolTransport transport(spool,1,std::chrono::seconds(30));
    AiLlmHostPump pump(transport);if(!pump.reset(1))return 2;
    std::cout<<"Spool ready: "<<transport.directory()<<"\n"<<std::flush;
    Replay rep;rep.module="game";rep.rulesPath=rules;rep.mapPath=map;
    rep.dataHash=hashGameData(rules,map);rep.seed=cfg.seed;rep.tickRate=cfg.tickRate;rep.inputDelay=cfg.inputDelayTicks;
    const std::array actors{speaker};
    std::uint32_t submitted=0;
    while(sim->tick()<ticks){
        const auto before=sim->tick();sim->step();
        if(sim->tick()==before)throw std::runtime_error("Simulation did not advance");
        if(sim->tick()%rep.checksumInterval==0)rep.checksums.emplace_back(sim->tick(),sim->checksum());
        const auto report=pump.pump(*sim,actors,communityLlmReplyCommand,sim->tick()+1,true,false,
            [&](const World& w,Entity actor,const AiLlmRequest& req){
                const auto* person=w.tryGetConst<society::Person>(actor);
                const auto* target=w.tryGetConst<society::Person>(listener);
                auto& game=sim->module().as<g::GameCore>();
                if(actor!=speaker||!person||person->sampledTick!=sim->tick()-1||
                   !communityWorker(game,*sim,base,actor))return false;
                if(req.purpose==AiLlmPurpose::Strategy)return communityStrategyMatches(w,base,actor,req);
                return req.purpose==AiLlmPurpose::Dialogue&&target&&target->sampledTick==sim->tick()-1&&
                    communityLlmMatches(w,base,actor,listener,req)&&communityWorker(game,*sim,base,listener);
            },describe,[&](const Command& cmd){
                // Local sole authority only, exact project command, recorded
                // future tick. No arbitrary player-zero or socket ingress.
                if(sim->hasCommandSink()||!sim->config().recordCommands||cmd.player!=0||
                   cmd.type!=communityLlmReplyCommand||cmd.units.size()!=1||cmd.units.front()!=speaker||
                   cmd.tick!=sim->tick()+1||cmd.tick>=ticks)return false;
                return sim->submit(cmd)==cmd.tick;
            });
        submitted+=report.submitted;
        if(report.queued)std::cout<<"LLM request queued at tick "<<sim->tick()<<"\n"<<std::flush;
        // Outside simulation only. Pace pending inference in this demo host
        // so an already moving worker continues at the configured 20 Hz.
        // Never block a simulation tick on a provider result.
        const auto* c=sim->world().tryGetConst<AiLlmBridgeComponent>(speaker);
        if(c&&c->bridge.phase==AiLlmPhase::Waiting)
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    rep.endTick=sim->tick();rep.finalChecksum=sim->checksum();rep.commands=sim->executedCommands();
    if(!rep.save(output))throw std::runtime_error("Cannot save replay");
    std::cout<<"Recorded "<<rep.commands.size()<<" commands, submitted "<<submitted
             <<"; replay: "<<output<<"\n";
    return 0;
}
}
int main(int argc,char** argv){
    try{
        if(argc==3&&std::string(argv[1])=="--replay")return replay(argv[2]);
        if(argc==7&&std::string(argv[1])=="--live"){
            const std::string count=argv[6];std::size_t parsed=0;
            const auto ticks=std::stoul(count,&parsed);
            if(parsed!=count.size()||!ticks||ticks>100000)throw std::invalid_argument("Invalid tick count");
            return live(argv[2],argv[3],argv[4],argv[5],static_cast<std::uint32_t>(ticks));
        }
        std::cerr<<"Usage: aiverse_community_llm_host --live RULES MAP FRESH_SPOOL REPLAY TICKS\n"
                 <<"       aiverse_community_llm_host --replay REPLAY\n";return 2;
    }catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 2;}
}
