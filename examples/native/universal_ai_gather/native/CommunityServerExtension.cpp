// Optional server-only extension for the existing confirmed-input relay.
// Clients simulate the same recorded inputs; only this trusted server process
// may generate LLM replies. This is not a thin-client snapshot protocol.
#include "CommunityLlmStrategy.h"
#include "apps/server/GameData.h"
#include "engine/net/server/ServerExtension.h"
#include "engine/sim/Replay.h"
#include <aiverselib/BehaviorLlmHostPump.h>
#include <aiverselib/BehaviorLlmSpoolTransport.h>
#include <array>
#include <filesystem>
#include <iostream>
#include <map>

namespace {
using namespace aiverse;
using namespace aiverse::lib;
using namespace ai_gather_demo;
namespace net=aiverse::net;
namespace fs=std::filesystem;
constexpr const char* gameId="org.aiverse.universal_ai.gather";
constexpr const char* mapFile="maps/gather.json";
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
class CommunityInput final:public net::ConfirmedSystemInput {
    std::shared_ptr<int> lease_; // one reference match at a time
    std::unique_ptr<Simulation> sim_;
    Entity base_{kNullEntity},speaker_{kNullEntity},listener_{kNullEntity};
    AiLlmSpoolTransport transport_;
    AiLlmHostPump<AiLlmSpoolTransport> pump_;
    std::optional<Command> pending_;
    std::map<std::uint32_t,std::uint64_t> checks_;
    std::uint32_t interval_;
public:
    CommunityInput(std::shared_ptr<int> lease,std::unique_ptr<Simulation> sim,
        fs::path spool,std::uint32_t interval):lease_(std::move(lease)),sim_(std::move(sim)),
        transport_(std::move(spool),1,std::chrono::seconds(30)),pump_(transport_),interval_(interval){
        const auto& placed=g::mapPlaced(sim_->world());
        if(placed.size()!=7)throw std::invalid_argument("Unexpected Gather Lab cast");
        base_=placed[1];std::array<Entity,3> actors{placed[2],placed[3],placed[4]};
        std::sort(actors.begin(),actors.end(),[](Entity a,Entity b){return a.packed()<b.packed();});
        speaker_=actors[0];listener_=actors[1];
        const World& w=sim_->world();
        if(!w.tryGetConst<AiLlmBridgeComponent>(speaker_)||!w.tryGetConst<CommunityStory>(base_)||
           sim_->hasCommandSink()||!pump_.reset(1))
            throw std::invalid_argument("Community LLM is not enabled in the exact match rules");
        std::cout<<"Community LLM server spool: "<<transport_.directory()<<"\n"<<std::flush;
    }
    std::vector<std::uint8_t> systemOwnedSlots()const override{return {communitySeat};}
    std::optional<Command> take(std::uint32_t tick) override{
        if(!pending_)return {};
        if(pending_->tick>tick)return {};
        if(pending_->tick<tick){pending_.reset();return {};}
        auto out=std::move(pending_);pending_.reset();return out;
    }
    std::optional<std::uint64_t> checksumAt(std::uint32_t tick)const override{
        const auto it=checks_.find(tick);return it==checks_.end()?std::optional<std::uint64_t>{}:it->second;
    }
    bool observe(std::uint32_t tick,std::span<const Command> batch)override{
        // Never run speculative ticks, re-run old inputs, wait for inference,
        // or accept a command from a worker thread. The relay owns ordering.
        if(sim_->tick()!=tick||tick>=6000||batch.size()>256||sim_->hasCommandSink())return false;
        for(const auto& cmd:batch){
            if(cmd.tick!=tick||!cmd.seq)return false;
            sim_->inject(cmd);
        }
        sim_->step();
        if(sim_->tick()!=tick+1)return false;
        if(interval_&&sim_->tick()%interval_==0){
            checks_[sim_->tick()]=sim_->checksum();
            while(checks_.size()>256)checks_.erase(checks_.begin());
        }
        auto& game=sim_->module().as<g::GameCore>();
        if(sim_->result()!=0||!communityWorker(game,*sim_,base_,speaker_))return false;
        const std::array actors{speaker_};
        (void)pump_.pump(*sim_,actors,communityLlmReplyCommand,sim_->tick()+1,true,false,
            [&](const World& w,Entity actor,const AiLlmRequest& req){
                const auto* person=w.tryGetConst<society::Person>(actor);
                if(actor!=speaker_||!person||person->sampledTick!=tick||
                   !communityWorker(game,*sim_,base_,actor))return false;
                if(req.purpose==AiLlmPurpose::Strategy)return communityStrategyMatches(w,base_,actor,req);
                const auto* target=w.tryGetConst<society::Person>(listener_);
                return req.purpose==AiLlmPurpose::Dialogue&&target&&target->sampledTick==tick&&
                    communityLlmMatches(w,base_,actor,listener_,req)&&communityWorker(game,*sim_,base_,listener_);
            },describe,[&](const Command& cmd){
                if(pending_||cmd.player||cmd.seq||cmd.type!=communityLlmReplyCommand||
                   cmd.tick!=sim_->tick()+1||cmd.units.size()!=1||cmd.units.front()!=speaker_)return false;
                pending_=cmd;return true;
            });
        return true;
    }
};

class CommunityLlmServer final:public net::ServerExtension {
public:
    void configure(const Json& config,net::ServerConfig& server)override{
        if(!config.isObject()||config.size()!=1||!config["spoolParent"].isString())
            throw std::invalid_argument("community-llm requires {spoolParent: private directory}");
        if(server.systemInputFactory||server.systemInputType||server.replayDir.empty())
            throw std::invalid_argument("community-llm requires exclusive system input slot and replay directory");
        const auto it=server.gameDirs.find(gameId);
        if(it==server.gameDirs.end()||server.gameDirs.size()!=1)
            throw std::invalid_argument("community-llm requires a dedicated Gather Lab server game directory");
        const fs::path parent=config.getStr("spoolParent");
        const auto status=fs::symlink_status(parent);
        if(!parent.is_absolute()||status.type()!=fs::file_type::directory||
           (status.permissions()&(fs::perms::group_all|fs::perms::others_all))!=fs::perms::none)
            throw std::invalid_argument("spoolParent must be an absolute private existing directory");
        const auto dir=it->second;
        auto active=std::make_shared<std::weak_ptr<int>>();
        server.systemInputType=communityLlmReplyCommand;
        server.systemInputFactory=[parent,dir,active](const net::ConfirmedInputContext& ctx)
            ->std::unique_ptr<net::ConfirmedSystemInput>{
            if(ctx.gameId!=gameId||ctx.map.file!=mapFile||ctx.players.size()!=2||
               ctx.settings.tickRate!=20||!active->expired())return {};
            if(ctx.players[0].slot!=1||ctx.players[0].kind!=net::SlotKind::Human||
               ctx.players[1].slot!=2||ctx.players[1].kind!=net::SlotKind::Bot)return {};
            auto data=netgame::loadMatchData(dir,mapFile);
            const auto rules=dir+"/"+data.manifest.getStr("rules","rules.json");
            if(data.module!="game"||hashGameData(rules,dir+"/"+mapFile)!=ctx.map.dataHash)return {};
            const auto& modules=data.rules["nativeModules"];
            if(!modules.isArray()||modules.size()!=1||modules[std::size_t{0}].getStr("id")!="ai_gather_lab")return {};
            const auto& c=modules[std::size_t{0}]["config"]["community"];
            if(c.getInt("llmReplyTicks",0)<=0&&c.getInt("llmStrategyTicks",0)<=0)return {};
            auto sim=netgame::makeSimulation(data.module,SimConfig{ctx.seed,ctx.settings.tickRate,ctx.settings.inputDelay,false});
            if(!sim)return {};
            sim->setup(data.rules,data.map);
            auto lease=std::make_shared<int>(0);
            auto source=std::make_unique<CommunityInput>(lease,std::move(sim),
                parent/("room-"+std::to_string(ctx.roomId)),ctx.settings.checksumInterval);
            *active=lease;return source;
        };
    }
};
AIVERSE_SERVER_EXTENSION("community-llm",CommunityLlmServer);
}
