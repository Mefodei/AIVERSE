#pragma once
// Building functional modules — runtime open/close of doors, gates,
// operable windows and the sliding roof, as deterministic ECS state.
//
// Owners (reused, not duplicated):
//  * BuildingWorldRuntime: Simulation command handler + "building.world"
//    fixed-tick system; persists BuildingEcsSceneCollection ("building.scenes" v2).
//  * BuildingDualLeafOwner: the only writer of the leaf colliders in the
//    existing world::SpatialWorld; graph router -> regional nav::Mesh refresh.
//  * BuildingAperturePresentation / BuildingRenderer3DScene: view-side leaf
//    animation from committed physical steps only.
//
// This header adds the gameplay/AI facade (commands, queries, events) and a
// headless sandbox that runs the REAL owners for one recipe. The sandbox is
// used by the MCP op building_module_simulate, Studio's Runtime modules
// section, the native tests and the Mac capture tool. It is not a second
// simulation of doors: it instantiates Simulation + BuildingWorldRuntime.
#include "engine/buildings/BuildingWorldRuntime.h"
#include "engine/buildings/BuildingModuleTypes.h"
#include "engine/sim/CommonComponents.h"
#include "engine/sim/Simulation.h"
#include "engine/toolkit/BuildingFeatureGenerator.h"
#include <algorithm>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace aiverse::building {

// ---- Gameplay / AI facade -------------------------------------------------

// Server / host ingress for an authenticated player (network or local input).
inline bool requestBuildingModule(BuildingWorldRuntime& runtime,uint8_t authenticatedSlot,
        Entity actor,uint64_t sceneId,const std::string& socket,BuildingModuleAction action,
        uint32_t sequence,uint16_t stepPermille=0,std::string* error=nullptr){
    auto command=runtime.makeModuleCommand(sceneId,socket,actor,authenticatedSlot,action,stepPermille);
    if(!command){if(error)*error="Unknown module, inactive scene or invalid speed";return false;}
    command->seq=sequence;
    return runtime.submitAuthenticated(authenticatedSlot,std::move(*command),nullptr,error);
}
// Deterministic in-simulation request (AI systems, gameplay triggers):
// executed in the current tick's ordered command stream. Use only for
// entities whose decisions are made inside the simulation.
inline bool requestBuildingModuleFromSystem(BuildingWorldRuntime& runtime,uint8_t slot,
        Entity actor,uint64_t sceneId,const std::string& socket,BuildingModuleAction action,
        uint32_t sequence,uint16_t stepPermille=0){
    auto command=runtime.makeModuleCommand(sceneId,socket,actor,slot,action,stepPermille);
    if(!command)return false;
    command->seq=sequence;
    return runtime.enqueueAgentCommand(std::move(*command));
}
// Transitions committed by the current tick (read in systems that run
// after "building.world"). Empty when the runtime is not installed.
inline const std::vector<BuildingModuleEvent>& buildingModuleEvents(const World& world){
    static const std::vector<BuildingModuleEvent> none;
    const auto* log=world.resourceConst<BuildingModuleEventLog>();
    return log?log->events:none;
}
// Convert travel time to the per-tick step used by commands (rounded up,
// clamped to 1..250 permille). E.g. 1.5 s at 20 Hz -> 34 permille.
inline uint16_t buildingModuleStepForDuration(uint32_t durationMs,uint32_t tickRate){
    if(!tickRate)return 0;
    if(!durationMs)return kBuildingModuleMaxStep;
    const uint64_t ticks=std::max<uint64_t>(1,(uint64_t(durationMs)*tickRate+999)/1000);
    return uint16_t(std::clamp<uint64_t>((1000+ticks-1)/ticks,1,kBuildingModuleMaxStep));
}

// ---- Headless sandbox -----------------------------------------------------

struct BuildingModuleScriptStep {
    uint32_t tick=0;          // command issued before this fixed tick
    std::string socketId;
    BuildingModuleAction action=BuildingModuleAction::Toggle;
    uint16_t stepPermille=0;  // 0 = scene default
};
// A body that occupies the closed aperture of a socket (obstruction probe
// input, e.g. a crate in a doorway) from tick `from` until tick `until`.
struct BuildingModuleBlocker {
    std::string socketId;
    uint32_t from=0,until=0;
};
struct BuildingModuleSandboxOptions {
    std::string styleJson;               // building-style document text
    FunctionalBuildingRecipe recipe;
    uint32_t ticks=60;                   // fixed ticks to run (<= 4000)
    uint32_t tickRate=20;
    uint16_t defaultStepPermille=100;    // scene default travel per tick
    std::vector<BuildingModuleScriptStep> script;
    std::vector<BuildingModuleBlocker> blockers;
    uint32_t sampleEvery=1;              // timeline sampling period (ticks)
    bool verifyReplay=true;              // rerun + snapshot/restore checksum parity
};
struct BuildingModuleSample {
    uint32_t tick=0;
    std::vector<BuildingModuleState> modules;
    std::vector<bool> passable;          // SpatialWorld query through the closed aperture
    std::vector<int8_t> navigable;       // -1 n/a, 0/1 native nav path outside->inside
    uint64_t checksum=0;
};
struct BuildingModuleSandboxResult {
    bool ok=false;
    std::string error;
    std::vector<BuildingModuleState> initial;
    std::vector<BuildingModuleSample> samples;
    std::vector<BuildingModuleEvent> events;
    std::vector<std::string> rejected;   // script steps that produced no command
    uint64_t finalChecksum=0;
    bool replayChecked=false,replayMatches=false,restoreMatches=false;
    size_t dynamicColliders=0;           // leaf colliders at the end
};

namespace moduleSandboxDetail {
// Marker on sandbox obstruction bodies; lives in the World so snapshot
// restore and replay see exactly the same bodies.
struct Blocker {uint32_t index=0;};
class Module final {
public:
    explicit Module(const BuildingModuleSandboxOptions& o):options_(o){}
    std::string name()const {return "building-module-sandbox";}
    void setup(Simulation& sim,const Json&,const Json&) {
        std::string error;
        if(!namespaces.define("instances/buildings/module-sandbox",1)||!namespaces.seal())
            throw std::runtime_error("Sandbox namespace setup failed");
        if(!generator.registerStyleJson(options_.styleJson,&error))
            throw std::runtime_error("Invalid building style: "+error);
        const auto ids=generator.styleIds();
        if(ids.size()!=1)throw std::runtime_error("Sandbox requires exactly one style");
        styleId=ids.front();
        runtime=BuildingWorldRuntime::install(sim,spatial,namespaces,0x6b4d,
            BuildingWorldRuntime::commonOwnerPolicy(),&error,
            BuildingWorldRuntime::RecoveryMode::DeterministicLockstep);
        if(!runtime)throw std::runtime_error("Building runtime install failed: "+error);
        auto& ecs=sim.world();
        // A scripted operator: owned by player 1, far from every aperture,
        // so it never obstructs motion. Reach is granted by the sandbox
        // policy below (a game supplies its own interaction-range guard).
        operatorEntity=ecs.create();
        const Vec3 away{Real::fromInt(-500),0_fx,Real::fromInt(-500)};
        ecs.add<Transform>(operatorEntity,Transform{away,away,{}});
        ecs.add<Owner>(operatorEntity,Owner{1});
        BuildingWorldRuntime::Definition d;
        d.sceneId=1;d.instanceKey="instances/buildings/module-sandbox";
        d.stepPermille=options_.defaultStepPermille;
        d.regionalNavigation=&nav;
        d.authorize=[&sim](Entity actor,const std::string&,bool){
            return sim.world().alive(actor)&&sim.world().has<Owner>(actor);
        };
        d.reachable=[](Entity,const world::Bounds&){return true;};
        d.canUnload=[](){return true;};
        if(!runtime->define(std::move(d),generator,styleId,options_.recipe,&error))
            throw std::runtime_error("Building definition rejected: "+error);
    }
    void applyCommand(Simulation&,const Command&) {}
    void hashState(Simulation& sim,Hasher& h) {
        const auto& t=sim.world().get<Transform>(operatorEntity);
        h.v3(t.pos);
        sim.world().eachExistingConst<Blocker>([&](Entity e,const Blocker& b){
            h.u32(b.index);
            if(const auto* bt=sim.world().tryGetConst<Transform>(e))h.v3(bt->pos);
        });
    }
    int result(Simulation&) {return 0;}
    bool serializeState(Simulation& sim,Archive& a) {
        // Operator identity only; building state is in the registered
        // persistent ECS resources. Blocker bodies are not saved.
        if(!sim.world().alive(operatorEntity))return false;
        auto& t=sim.world().get<Transform>(operatorEntity);
        a(t.pos,t.prevPos,t.yaw);
        return a.ok();
    }
    const BuildingModuleSandboxOptions& options_;
    RuntimeBuildingGenerator generator;
    std::string styleId;
    std::shared_ptr<BuildingWorldRuntime> runtime;
    world::SpatialWorld spatial;
    scene::SceneCollisionNamespaces namespaces;
    nav::Mesh nav;
    Entity operatorEntity{};
};
inline world::Bounds shrink(world::Bounds b){
    const Real e=Real::fromRatio(1,50);
    b.min.x+=e;b.min.y+=e;b.min.z+=e;b.max.x-=e;b.max.y-=e;b.max.z-=e;
    return b;
}
struct Run{
    std::unique_ptr<Simulation> sim;
    Module* game=nullptr;
};
inline Run start(const BuildingModuleSandboxOptions& o){
    auto module=std::make_unique<Module>(o);
    Run r;r.game=module.get();
    SimConfig cfg;cfg.tickRate=int(o.tickRate);cfg.inputDelayTicks=1;
    r.sim=std::make_unique<Simulation>(cfg,std::move(module));
    r.sim->setup(Json::object(),Json::parse(R"({"players":[{"name":"Operator"}]})"));
    if(!r.game->runtime->ready())throw std::runtime_error("Building runtime not ready: "+r.game->runtime->lastError());
    return r;
}
// Issue this tick's script commands and blocker changes (deterministic).
inline void drive(Run& r,const BuildingModuleSandboxOptions& o,uint32_t tick,
                  std::vector<std::string>* rejected){
    auto& sim=*r.sim;auto& game=*r.game;
    uint32_t seq=0;
    for(const auto& step:o.script){
        if(step.tick!=tick)continue;
        auto c=game.runtime->makeModuleCommand(1,step.socketId,game.operatorEntity,1,
                                               step.action,step.stepPermille);
        if(!c){
            if(rejected)rejected->push_back("tick "+std::to_string(tick)+" "+step.socketId+
                                            " "+buildingModuleActionName(step.action));
            continue;
        }
        c->tick=sim.tick();c->seq=++seq;sim.inject(*c);
    }
    const auto poses=game.runtime->committedPoses(1);
    for(size_t i=0;i<o.blockers.size();++i){
        const auto& b=o.blockers[i];
        if(tick==b.from){
            const auto pose=std::find_if(poses.begin(),poses.end(),
                [&](const auto& p){return p.socketId==b.socketId;});
            if(pose==poses.end())continue;
            const Vec3 centre{(pose->bounds.min.x+pose->bounds.max.x)/2,
                              (pose->bounds.min.y+pose->bounds.max.y)/2,
                              (pose->bounds.min.z+pose->bounds.max.z)/2};
            const Entity e=sim.world().create();
            sim.world().add<Transform>(e,Transform{centre,centre,{}});
            const Vec3 half{Real::fromRatio(1,5),Real::fromRatio(1,5),Real::fromRatio(1,5)};
            sim.world().add<BuildingPhysicalExtent>(e,BuildingPhysicalExtent{half,true,{}});
            sim.world().add<Blocker>(e,Blocker{uint32_t(i)});
        }
        if(tick==b.until){
            std::vector<Entity> gone;
            sim.world().eachExistingConst<Blocker>([&](Entity e,const Blocker& marker){
                if(marker.index==i)gone.push_back(e);
            });
            for(Entity e:gone)sim.world().destroy(e);
        }
    }
}
inline BuildingModuleSample sample(Run& r,uint32_t tick){
    auto& game=*r.game;
    BuildingModuleSample out;out.tick=tick;
    out.modules=game.runtime->moduleStates(1);
    const auto poses=game.runtime->committedPoses(1);
    for(const auto& m:out.modules){
        const auto pose=std::find_if(poses.begin(),poses.end(),
            [&](const auto& p){return p.socketId==m.socketId;});
        out.passable.push_back(pose!=poses.end()&&!game.spatial.blocked(shrink(pose->bounds)));
        int8_t navigable=-1;
        BuildingWorldRuntime::AgentEntrance entrance;
        if(game.runtime->agentEntrance(1,m.socketId,entrance)){
            // The regional mesh covers the footprint only: route from the
            // threshold cell inside the wall opening (0.25 m past the facade
            // plane; outside is 1 m before it, inside 0.9 m after it).
            const Real f=Real::fromRatio(25,38);
            const Vec3 threshold=entrance.outside+(entrance.inside-entrance.outside)*f;
            std::vector<Vec3> path;uint64_t revision=0;
            navigable=game.runtime->agentPath(1,threshold,entrance.inside,path,revision)?1:0;
        }
        out.navigable.push_back(navigable);
    }
    out.checksum=r.sim->checksum();
    return out;
}
} // namespace moduleSandboxDetail

// Runs the scripted session on the real owners. Never throws.
inline BuildingModuleSandboxResult runBuildingModuleSandbox(const BuildingModuleSandboxOptions& o){
    using namespace moduleSandboxDetail;
    BuildingModuleSandboxResult result;
    if(o.ticks==0||o.ticks>4000||o.tickRate==0||o.tickRate>240||!o.sampleEvery||
       o.defaultStepPermille==0||o.defaultStepPermille>kBuildingModuleMaxStep||
       o.script.size()>512||o.blockers.size()>16){
        result.error="Invalid sandbox limits";return result;
    }
    for(const auto& s:o.script)
        if(s.stepPermille>kBuildingModuleMaxStep||s.tick>=o.ticks){
            result.error="Script step out of range";return result;
        }
    try{
        auto run=start(o);
        result.initial=run.game->runtime->moduleStates(1);
        if(result.initial.empty()){result.error="Recipe has no operable modules";return result;}
        SimSnapshot middle;uint64_t middleChecksum=0;const uint32_t half=o.ticks/2;
        for(uint32_t t=0;t<o.ticks;++t){
            if(o.verifyReplay&&t==half){run.sim->saveState(middle);middleChecksum=run.sim->checksum();}
            drive(run,o,t,&result.rejected);
            run.sim->step();
            if(!run.game->runtime->ready()){
                result.error="Building runtime faulted at tick "+std::to_string(t)+": "+
                             run.game->runtime->lastError();
                return result;
            }
            for(const auto& e:buildingModuleEvents(run.sim->world()))result.events.push_back(e);
            if((t+1)%o.sampleEvery==0||t+1==o.ticks)result.samples.push_back(sample(run,t+1));
        }
        result.finalChecksum=run.sim->checksum();
        result.dynamicColliders=0;
        {
            const auto poses=run.game->runtime->committedPoses(1);
            for(const auto& p:poses)if(!p.open)result.dynamicColliders+=2;
        }
        if(o.verifyReplay){
            result.replayChecked=true;
            // 1) Independent rerun of the same inputs.
            auto again=start(o);
            for(uint32_t t=0;t<o.ticks;++t){drive(again,o,t,nullptr);again.sim->step();}
            result.replayMatches=again.sim->checksum()==result.finalChecksum;
            // 2) Restore the mid-run snapshot (moving leaves, queued commands)
            //    and resimulate the second half on the same world.
            run.sim->loadState(middle);
            bool restored=run.game->runtime->ready()&&run.sim->checksum()==middleChecksum;
            for(uint32_t t=half;restored&&t<o.ticks;++t){drive(run,o,t,nullptr);run.sim->step();}
            result.restoreMatches=restored&&run.sim->checksum()==result.finalChecksum;
            again.game->runtime->shutdown();
        }
        run.game->runtime->shutdown();
        result.ok=result.rejected.empty()&&(!o.verifyReplay||(result.replayMatches&&result.restoreMatches));
        if(!result.ok&&result.error.empty())
            result.error=result.rejected.empty()?"Replay or restore checksum mismatch":
                "Some script steps were rejected";
    }catch(const std::exception& e){result.error=e.what();}
    return result;
}

inline Json buildingModuleSandboxJson(const BuildingModuleSandboxResult& r){
    Json out=Json::object();
    out.set("ok",Json::fromBool(r.ok));
    if(!r.error.empty())out.set("error",Json::string(r.error));
    Json initial=Json::array();
    for(const auto& m:r.initial)initial.push(buildingModuleStateJson(m));
    out.set("modules",std::move(initial));
    Json timeline=Json::array();
    for(const auto& s:r.samples){
        Json row=Json::object(),mods=Json::array();
        row.set("tick",Json::number(int64_t(s.tick)));
        for(size_t i=0;i<s.modules.size();++i){
            auto m=buildingModuleStateJson(s.modules[i]);
            m.set("passable",Json::fromBool(i<s.passable.size()&&s.passable[i]));
            if(i<s.navigable.size()&&s.navigable[i]>=0)m.set("navigable",Json::fromBool(s.navigable[i]==1));
            mods.push(std::move(m));
        }
        row.set("modules",std::move(mods));
        row.set("checksum",Json::string(std::to_string(s.checksum)));
        timeline.push(std::move(row));
    }
    out.set("timeline",std::move(timeline));
    Json events=Json::array();
    for(const auto& e:r.events)events.push(buildingModuleEventJson(e));
    out.set("events",std::move(events));
    Json rejected=Json::array();
    for(const auto& x:r.rejected)rejected.push(Json::string(x));
    out.set("rejected",std::move(rejected));
    out.set("finalChecksum",Json::string(std::to_string(r.finalChecksum)));
    out.set("dynamicColliders",Json::number(int64_t(r.dynamicColliders)));
    Json replay=Json::object();
    replay.set("checked",Json::fromBool(r.replayChecked));
    replay.set("rerunMatches",Json::fromBool(r.replayMatches));
    replay.set("snapshotRestoreMatches",Json::fromBool(r.restoreMatches));
    out.set("replay",std::move(replay));
    return out;
}

} // namespace aiverse::building
