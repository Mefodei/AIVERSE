// Real Simulation + PersistentEcsRegistry + Box3D; static geometry only.
// Dynamic physics state and contacts are not serialized by this adapter.
#include "tests/RuntimeAccess.h"
#include "engine/physics/StaticBoxSimulation.h"
#include "engine/physics/StaticBoxScene.h"
#include <iostream>
#include <stdexcept>
#include <string>

using namespace aiverse;
using namespace aiverse::physics;
namespace {
void check(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
struct Host final {
    Scene scene{SceneConfig{.tickRate=60,.maxBodies=32}};
    using Bindings=StaticBoxSimulationBindings<StaticBoxSceneBackend>;
    std::shared_ptr<Bindings> bindings; // destroyed before Scene
    const std::vector<StaticBoxInput> slab{
        {{-1.5,-.25,0},{.5,.25,2}},{{1.5,-.25,0},{.5,.25,2}},
        {{0,-.25,-1.5},{1,.25,.5}},{{0,-.25,1.5},{1,.25,.5}}};
    Entity entity=kNullEntity;
    bool available=true,removeNext=false,admitted=false,duplicateRefused=false,ready=false;
    unsigned physicsCalls=0,failures=0,consumerCalls=0;
    std::string name()const {return "static-box-fixture";}
    void setup(Simulation& s,const Json&,const Json&) {
        registerStaticBoxAssetRefs(s);
        entity=s.world().create();
        s.world().add<StaticBoxAssetRef>(entity,StaticBoxAssetRef{7,1,{}});
        bindings=std::make_shared<Bindings>(s,StaticBoxSceneBackend{scene});
        s.addSystem("fixture.structural",[this](Simulation& sim){
            if(removeNext){sim.world().destroyLater(entity);removeNext=false;}
        });
        auto token=[](Entity e){return e.index+1;}; // test namespace only
        auto resolve=[this](const StaticBoxAssetRef& a)->const std::vector<StaticBoxInput>*{
            return available&&a.assetId==7&&a.revision==1?&slab:nullptr;
        };
        auto step=[this](Simulation&){ready=true;++physicsCalls;scene.step();};
        auto failure=[this](Simulation&){ready=false;++failures;};
        try {
            insertStaticBoxPhysicsSystem(s,s.systemCount(),bindings,token,resolve,step,failure);
            admitted=true;
        } catch(const std::invalid_argument&) {return;}
        try {
            insertStaticBoxPhysicsSystem(s,s.systemCount(),bindings,token,resolve,step,failure);
        } catch(const std::invalid_argument&) {duplicateRefused=true;}
        s.addSystem("fixture.consumer",[this](Simulation&){
            // Host failure policy: no downstream physics queries when not ready.
            if(ready)++consumerCalls;
        });
    }
    void applyCommand(Simulation&,const Command&) {}
    void hashState(Simulation&,Hasher&) {}
    int result(Simulation&) {return 0;}
    bool serializeState(Simulation&,Archive& a) {return a.ok();}
    bool readyToStep(Simulation&) {return available;} // immutable-content gate
};
}
int main(){
    auto module=std::make_unique<Host>();auto* host=module.get();
    SimConfig cfg;cfg.tickRate=60;cfg.singleAuthorityPhysics=true;
    Simulation sim(cfg,std::move(module));
    sim.setup(Json::object(),Json::object());
    check(host->admitted&&host->duplicateRefused,"single installation");
    const Entity e=host->entity;
    check(sim.systemCount()>=3,"scheduler fixture systems");
    aiverse::runtime_test::traceAccess(sim);
    sim.step();
    aiverse::runtime_test::checkAccess(sim, {"physics.static-box-host"});
    check(host->physicsCalls==1&&host->scene.tick()==1&&host->scene.bodyCount()==4,"one native physics step");
    auto hit=[&](){return host->scene.raycast({-1.5f,2,0},{0,-4,0}).body;};
    auto old=hit();
    check(old&&host->bindings->owner(old)==e,"ray resolves ECS owner");
    check(!host->scene.raycast({0,2,0},{0,-4,0}).body,"hole remains open");

    SimSnapshot snap;sim.saveState(snap);
    const auto saved=sim.serialize();const auto digest=sim.checksum();
    check(!saved.empty(),"native save");
    host->removeNext=true;sim.step();
    check(!sim.world().alive(e)&&host->scene.bodyCount()==0&&!host->scene.valid(old),"deferred destroy flush precedes physics");
    sim.loadState(snap);
    check(sim.world().alive(e)&&host->scene.bodyCount()==0&&sim.checksum()==digest,"snapshot restore invalidates cache");
    sim.step();auto rebuilt=hit();
    check(rebuilt&&host->bindings->owner(rebuilt)==e&&!host->scene.valid(old),"snapshot rebuild");

    std::string error;
    check(sim.deserialize(saved,&error),"binary restore");
    check(host->scene.bodyCount()==0&&!host->scene.valid(rebuilt)&&sim.checksum()==digest,"binary restore invalidates");
    sim.step();auto current=hit();
    check(current&&host->bindings->owner(current)==e,"binary rebuild");
    const auto before=sim.checksum();
    auto corrupt=saved;corrupt.back()=char(static_cast<unsigned char>(corrupt.back())^1u);
    check(!sim.deserialize(corrupt,&error)&&sim.checksum()==before,"bad checksum rollback");
    check(host->scene.bodyCount()==0&&!host->scene.valid(current),"failed load invalidates old handles");
    sim.step();check(hit()!=0,"failed load rebuild");

    // Missing revision in the asset catalog: fail closed even when the host
    // readiness gate cannot predict a component change during the tick.
    const auto calls=host->physicsCalls,consumers=host->consumerCalls;
    sim.world().get<StaticBoxAssetRef>(e).revision=2;
    sim.step();
    check(host->failures==1&&host->physicsCalls==calls&&host->consumerCalls==consumers&&host->scene.bodyCount()==0,"missing asset blocks physics and consumers");
    sim.world().get<StaticBoxAssetRef>(e).revision=1;
    sim.step();check(host->physicsCalls==calls+1&&hit()!=0,"recovery");

    // A late network sink is rejected even after the setup admission check.
    sim.setCommandSink([](Command&&){return 0u;});
    sim.step();
    check(host->failures==2&&host->physicsCalls==calls+1&&host->scene.bodyCount()==0,"late peer admission denied");
    sim.setCommandSink({});
    sim.step();check(hit()!=0,"single authority resumes");
    host->bindings->invalidate();check(host->scene.bodyCount()==0,"explicit unload");

    auto peerModule=std::make_unique<Host>();auto* peer=peerModule.get();
    Simulation denied(SimConfig{},std::move(peerModule));
    denied.setup(Json::object(),Json::object());denied.step();
    check(!peer->admitted&&peer->physicsCalls==0&&peer->scene.bodyCount()==0,"default lockstep host refused");
    std::cout<<"PASS native scheduler, static collision save/restore, failure and authority gates\n";
}
