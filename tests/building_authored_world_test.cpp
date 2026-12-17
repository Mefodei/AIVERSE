#include "tests/RuntimeAccess.h"
#include "engine/buildings/BuildingAgentNavigation.h"
#include "engine/core/FixedMath.h"
#include "engine/core/SaveFormat.h"
#include <iostream>
#include <fstream>
#include <iterator>
#include <stdexcept>
using namespace aiverse;
using namespace aiverse::building;
#define CHECK(x) do{if(!(x))throw std::runtime_error(std::string(__FILE__)+":"+std::to_string(__LINE__)+": " #x);}while(false)

class AuthoredModule final {
public:
    explicit AuthoredModule(Json resource):doc(std::move(resource)){}
    std::string name()const {return "authored-bim-world-test";}
    static world::Bounds bodyBounds(const Transform& t){
        const auto r=Real::fromRatio(1,10);
        // Existing motor's transform represents standing surface; keep a
        // small contact skin so fixed-point ride rounding never penetrates it.
        const auto skin=Real::fromRatio(5,1000);
        return {{t.pos.x-r,t.pos.y+skin,t.pos.z-r},
                {t.pos.x+r,t.pos.y+skin+Real::fromRatio(3,10),t.pos.z+r}};
    }
    void setup(Simulation& sim,const Json&,const Json&) {
        CHECK(namespaces.define("instances/buildings/imported",1)&&namespaces.seal());
        runtime=BuildingWorldRuntime::install(sim,spatial,namespaces,0x6b4d,
            BuildingWorldRuntime::commonOwnerPolicy());
        CHECK(runtime);
        const auto& motion=doc["motion"];
        const auto& xz=motion["platformXZMm"];
        const auto mm=[](int64_t n){return Real::fromRatio(n,1000);};
        const Vec3 p{mm((xz[0].integer()+xz[2].integer())/2),
                     mm(motion["floors"][size_t(0)]["platformYmm"].integer()+
                        motion["floorThicknessMm"].integer()+5),
                     mm((xz[1].integer()+xz[3].integer())/2)};
        actor=sim.world().create();
        sim.world().add<Transform>(actor,Transform{p,p,{}});
        sim.world().add<Owner>(actor,Owner{1});
        CHECK(spatial.add({41,bodyBounds(sim.world().get<Transform>(actor))}));
        actorCollider=41;actorGeneration=spatial.colliderGeneration(41);
        BuildingWorldRuntime::Definition d;
        d.sceneId=1;d.instanceKey="instances/buildings/imported";
        d.authorize=[](Entity,const std::string&,bool){return false;};
        d.reachable=[](Entity,const world::Bounds&){return false;};
        d.canUnload=[](){return true;};
        d.physicalPublication=[this](const std::map<uint32_t,world::Bounds>& shapes,
                                      const std::set<uint32_t>&,std::string*){
            ++publications;return shapes.empty()||shapes.size()>1;
        };
        const world::Bounds envelope{{-10_fx,-10_fx,-10_fx},{10_fx,20_fx,10_fx}};
        const world::Bounds lower{{30_fx,0_fx,30_fx},{34_fx,1_fx,34_fx}};
        const world::Bounds upper{{30_fx,3_fx,30_fx},{34_fx,4_fx,34_fx}};
        const world::Bounds wall{{32_fx,1_fx,30_fx},{Real::fromRatio(65,2),3_fx,32_fx}};
        // Synthetic south-facing lift: explicit walkable landing slabs
        // outside the door, in the same anchor-relative Y-up frame.
        const world::Bounds nearLower{{Real::fromRatio(1,2),Real::fromRatio(4,5),0_fx},{2_fx,1_fx,2_fx}};
        const world::Bounds nearUpper{{Real::fromRatio(1,2),Real::fromRatio(19,5),0_fx},{2_fx,4_fx,2_fx}};
        std::vector<world::Bounds> statics{upper,wall,lower,nearUpper,nearLower};
        CHECK(runtime->defineAuthored(std::move(d),std::move(statics),doc,17,envelope,
                                    [](uint32_t,uint32_t){return false;}));
        nav::Config navConfig;
        navConfig.width=72;navConfig.depth=76;navConfig.originX=-2_fx;navConfig.originZ=-4_fx;
        navConfig.cell=Real::fromRatio(1,2);navConfig.tile=8;navConfig.maxSpans=256;
        CHECK(!runtime->configureAuthoredNavigation(1,navigation,navConfig,{wall,wall}));
        CHECK(runtime->configureAuthoredNavigation(1,navigation,navConfig,{lower,upper,nearLower,nearUpper}));
        navigation.setRefreshTelemetryEnabled(true);
        auto admit=[this](Entity e,const Transform&,uint32_t feature,uint32_t){
            return e==actor&&feature==17;
        };
        auto stage=[this](const world::SpatialWorld& w,const std::map<uint64_t,uint32_t>& riders,
                          int64_t delta,std::vector<world::BoxUpdate>& updates){
            if(riders.empty())return true;
            if(riders.size()!=1||!riders.contains(actor.packed())||
               w.colliderGeneration(actorCollider)!=actorGeneration)return false;
            auto b=w.colliders().at(actorCollider).bounds;
            const auto dy=Real::fromRatio(delta,1000);b.min.y+=dy;b.max.y+=dy;
            updates.push_back({actorCollider,actorGeneration,b,authoredPassengerRigidGroup(actor)});
            return true;
        };
        auto refresh=[this](const world::SpatialWorld& w,const std::vector<world::BoxUpdate>&){
            actorGeneration=w.colliderGeneration(actorCollider);
        };
        CHECK(runtime->configureAuthoredPassengers(1,
            [](Entity,const Transform& t)->std::optional<world::Bounds>{return bodyBounds(t);},
            admit,admit,stage,refresh));
    }
    void applyCommand(Simulation&,const Command&) {}
    void hashState(Simulation& sim,Hasher& h) {h.v3(sim.world().get<Transform>(actor).pos);}
    int result(Simulation&) {return 0;}
    bool serializeState(Simulation& sim,Archive& ar) {
        auto& t=sim.world().get<Transform>(actor);ar(t.pos,t.prevPos,t.yaw);return ar.ok();
    }
    void rebuildActor(Simulation& sim,uint32_t id){
        spatial.remove(actorCollider);actorCollider=id;
        CHECK(spatial.add({id,bodyBounds(sim.world().get<Transform>(actor))}));
        actorGeneration=spatial.colliderGeneration(id);
    }
    std::string checkpoint(const Simulation& sim)const{
        return sim.world().resourceConst<BuildingAuthoredLiftWorldCheckpoints>()->scenes.at(1);
    }
    Json doc;world::SpatialWorld spatial;scene::SceneCollisionNamespaces namespaces;
    nav::Mesh navigation;
    std::shared_ptr<BuildingWorldRuntime> runtime;Entity actor{};
    uint32_t actorCollider=0;uint64_t actorGeneration=0;unsigned publications=0;
};
int main(int argc,char** argv){
    try{
        CHECK(argc>=3&&argc<=5);
        std::ifstream reference(argv[2],std::ios::binary);
        CHECK(reference);
        const std::string glb{std::istreambuf_iterator<char>(reference),std::istreambuf_iterator<char>()};
        auto module=std::make_unique<AuthoredModule>(Json::parseFile(argv[1]));
        auto* game=module.get();
        SimConfig cfg;cfg.tickRate=20;cfg.inputDelayTicks=1;
        Simulation sim(cfg,std::move(module));
        sim.setup(Json::object(),Json::parse(R"({"players":[{"name":"Operator"}]})"));
        auto& rt=*game->runtime;
        CHECK(rt.ready()&&rt.authoredLiftFrame(1)&&game->publications);
        CHECK(game->navigation.built()&&!game->navigation.dirty());
        std::vector<Vec3> path;
        uint64_t navRevision=0;
        const Vec3 lowerStart{31_fx,1_fx,31_fx},lowerGoal{33_fx,1_fx,31_fx};
        const Vec3 upperGoal{33_fx,4_fx,31_fx};
        CHECK(rt.agentPath(1,lowerStart,lowerGoal,path,navRevision));
        CHECK(path.size()>=2&&navRevision==game->navigation.revision());
        CHECK(!rt.agentPath(1,lowerStart,upperGoal,path,navRevision)); // no fictitious vertical portal
        const Vec3 wallPoint{Real::fromRatio(129,4),1_fx,31_fx};
        CHECK(!game->navigation.locate(wallPoint,Real::fromRatio(1,20)));
        CHECK(!rt.route(1,"lower","upper").reachable);
        const auto x=Real::fromRatio(5,4);
        const Vec3 entry{ x,1_fx,Real::fromRatio(3,4) };
        const Vec3 exit{ x,4_fx,Real::fromRatio(3,4) };
        const Vec3 start{ x,1_fx,Real::fromRatio(7,4) };
        const Vec3 goal{ x,4_fx,Real::fromRatio(7,4) };
        BuildingWorldRuntime::AuthoredTripPlan tripPlan;
        CHECK(rt.planAuthoredTrip(1,0,1,start,entry,exit,goal,tripPlan));
        CHECK(tripPlan.walkToLanding.size()>=2&&tripPlan.walkFromLanding.size()>=2&&
              tripPlan.navRevision==game->navigation.revision());
        CHECK(!rt.planAuthoredTrip(1,0,1,lowerStart,lowerGoal,upperGoal,upperGoal,tripPlan));
        CHECK(!rt.planAuthoredTrip(1,0,0,start,entry,exit,goal,tripPlan));

        const auto shapes=rt.authoredGraphCollision(1);
        CHECK(shapes&&shapes->size()>1);
        BuildingLiftRenderState renderState;
        const auto initial=*rt.authoredLiftFrame(1);
        auto diagnostics=sim.openDiagnosticSource("building.modules");
        CHECK(bool(diagnostics));
        const auto initialDiagnostic=diagnostics(1)["authoredLift"];
        CHECK(initialDiagnostic.getBool("available")&&initialDiagnostic.getStr("phase")=="open");
        CHECK(initialDiagnostic["nodes"].size()==initial.nodes.size());
        CHECK(initialDiagnostic.getInt("currentFloor")==0&&initialDiagnostic.getInt("passengerCount")==0);
        CHECK(renderState.publishAuthored(initial));
        CHECK(!renderState.initializeAuthored({}));
        BuildingLiftRenderState::AuthoredModels models;
        std::string issue;
        if(!loadAuthoredLiftModels(glb,game->doc,17,models,&issue))
            throw std::runtime_error(issue);
        CHECK(models.size()==initial.nodes.size());
        for(const auto& [id,model]:models){
            CHECK(model&&model->nodes.size()==1&&model->nodes[0].name==id);
            CHECK(model->nodes[0].t.x==0&&model->nodes[0].t.y==0&&model->nodes[0].t.z==0);
            CHECK(!model->vertices.empty()&&!model->indices.empty());
        }
        auto corrupt=glb;corrupt[0]='X';
        CHECK(!loadAuthoredLiftModels(corrupt,game->doc,17,models,&issue));
        CHECK(models.size()==initial.nodes.size());
        auto mismatched=game->doc;
        auto& motion=mismatched.member("motion");
        auto& node=motion.member("nodes").itemsMut().front();
        auto& closed=node.member("closedMm").itemsMut();
        closed[0]=Json::number(closed[0].integer()+100);
        CHECK(!loadAuthoredLiftModels(glb,mismatched,17,models,&issue));
        CHECK(models.size()==initial.nodes.size());
        CHECK(renderState.initializeAuthored(std::move(models)));
        size_t submitted=0;
        CHECK(renderState.submit([&](const render::Model&,const std::string& id,Vec3 p,uint32_t yaw){
            const auto node=std::find_if(initial.nodes.begin(),initial.nodes.end(),
                [&](const auto& n){return id=="authored-lift/"+n.id;});
            ++submitted;return node!=initial.nodes.end()&&!yaw&&
                p.x==node->translationFixed.x&&p.y==node->translationFixed.y&&p.z==node->translationFixed.z;
        }));
        CHECK(submitted==initial.nodes.size());
        const auto vacant=sim.serialize();CHECK(!vacant.empty());
        using Phase=BuildingWorldRuntime::AuthoredTripPhase;
        CHECK(rt.enqueueAuthoredTrip(1,game->actor,0,1));
        CHECK(!rt.enqueueAuthoredTrip(1,game->actor,0,1));
        CHECK(rt.authoredTripPhase(1,game->actor)==Phase::EnterCabin);
        CHECK(!rt.callAuthoredLift(1,1)&&!rt.unload(1));
        const auto waiting=sim.world().create();
        sim.world().add<Transform>(waiting,Transform{start,start,{}});
        CHECK(rt.enqueueAuthoredTrip(1,waiting,1,0));
        CHECK(rt.authoredTripCount(1)==2&&rt.authoredTripPhase(1,waiting)==Phase::Queued);
        CHECK(!rt.boardAuthoredLift(1,waiting)&&rt.cancelAuthoredTrip(1,waiting));
        CHECK(rt.authoredTripCount(1)==1);
        sim.world().destroy(waiting);
        const auto navBeforeBoard=game->navigation.revision();
        CHECK(rt.boardAuthoredLift(1,game->actor));
        CHECK(game->navigation.revision()==navBeforeBoard); // rider binding does not dirty static nav
        CHECK(!rt.cancelAuthoredTrip(1,game->actor));
        CHECK(!rt.unload(1)&&!rt.retireActor(game->actor));
        CHECK(rt.authoredTripPhase(1,game->actor)==Phase::Ride);
        // Dispatch requests destination on its own fixed-tick barrier.
        aiverse::runtime_test::traceAccess(sim);
        for(int i=0;i<21;++i)sim.step();
        aiverse::runtime_test::checkAccess(sim, {"building.world"});
        CHECK(rt.ready());
        const auto refresh=game->navigation.lastRefreshTelemetry();
        CHECK(refresh&&refresh->rebuiltTiles<game->navigation.tileCount());
        AuthoredWorldLiftOwner::BuildingAuthoredLiftCheckpoint cp;
        CHECK(AuthoredWorldLiftOwner::decodeAuthoredCheckpoint(game->checkpoint(sim),cp));
        CHECK(cp.circulation.lifts.at(17).state.phase==lib::systems::BuildingLiftPhase::Traveling);
        const auto moved=*rt.authoredLiftFrame(1);
        CHECK(renderState.publishAuthored(moved));
        CHECK(!renderState.publishAuthored(initial));
        renderState.clear();
        CHECK(renderState.publishAuthored(initial));
        const auto movingDiagnostic=diagnostics(1)["authoredLift"];
        CHECK(movingDiagnostic.getBool("available")&&movingDiagnostic.getStr("phase")=="traveling");
        CHECK(movingDiagnostic.getInt("passengerCount")==1&&movingDiagnostic.getInt("queuedTrips")==1);
        const auto moving=sim.serialize();
        CHECK(moving.starts_with("AVS5")&&moving.find("building.lift.cabin")!=std::string::npos);
        CHECK(sim.world().countExisting<BuildingLiftCabin>()==1);
        const auto cabinEntity=sim.world().readPool<BuildingLiftCabin>()->entityAt(0);
        const auto inTransit=game->checkpoint(sim);
        const auto tick=sim.tick();
        const auto generation=game->actorGeneration;
        const auto rejectOldMatch=[&](const std::string& bytes){
            CHECK(bytes.starts_with("RTSV"));
            std::string error;
            CHECK(!sim.deserialize(bytes,&error)&&error==kLegacySaveError);
            CHECK(error.find("4.x")!=std::string::npos&&error.find("original game version")!=std::string::npos);
            CHECK(rt.ready()&&sim.tick()==tick&&game->actorGeneration==generation);
            CHECK(rt.authoredTripCount(1)==1&&rt.authoredActorRiding(1,game->actor));
            CHECK(sim.world().has<BuildingLiftCabin>(cabinEntity)&&game->checkpoint(sim)==inTransit);
            CHECK(sim.serialize()==moving);
        };
        // Same layout as the live save. Generation alone must stop the load.
        auto oldHeader=moving;
        oldHeader.replace(0,4,"RTSV");
        rejectOldMatch(oldHeader);
        if(argc>=4){
            std::ifstream previous(argv[3],std::ios::binary);
            CHECK(previous);
            const std::string bytes{std::istreambuf_iterator<char>(previous),std::istreambuf_iterator<char>()};
            CHECK(bytes.find("building.lift.passenger")!=std::string::npos);
            CHECK(bytes.find("building.lift.cabin")==std::string::npos);
            rejectOldMatch(bytes);
            std::cout<<"PASS occupied pre-cabin RTSV rejected without changing the live trip\n";
        }
        for(int i=0;i<7;++i)sim.step();
        CHECK(rt.ready());const auto expected=game->checkpoint(sim);
        CHECK(sim.deserialize(moving));CHECK(!rt.ready());
        const auto recoveringDiagnostic=diagnostics(1)["authoredLift"];
        CHECK(recoveringDiagnostic.isObject()&&!recoveringDiagnostic.getBool("available")&&
              !recoveringDiagnostic.has("nodes"));
        game->rebuildActor(sim,42);
        CHECK(rt.reconcile()&&rt.ready());
        CHECK(sim.world().countExisting<BuildingLiftCabin>()==1&&sim.world().has<BuildingLiftCabin>(cabinEntity));
        CHECK(rt.authoredActorRiding(1,game->actor)&&game->checkpoint(sim)==inTransit);
        CHECK(rt.authoredTripCount(1)==0); // transient requests are intentionally discarded
        CHECK(game->navigation.built()&&!game->navigation.dirty());
        for(int i=0;i<7;++i)sim.step();
        CHECK(rt.ready()&&game->checkpoint(sim)==expected);
        if(argc==5){
            // A development build can share AVS5 yet lack the cabin schema.
            // The archive reader must roll back before the next valid load.
            std::ifstream previous(argv[4],std::ios::binary);
            CHECK(previous);
            const std::string bytes{std::istreambuf_iterator<char>(previous),std::istreambuf_iterator<char>()};
            CHECK(bytes.starts_with("AVS5")&&bytes.find("building.lift.cabin")==std::string::npos);
            CHECK(bytes.find("building.lift.passenger")!=std::string::npos);
            const auto before=sim.serialize();
            std::string error;
            CHECK(!sim.deserialize(bytes,&error)&&error.find("schema count differs")!=std::string::npos);
            CHECK(sim.serialize()==before&&sim.world().has<BuildingLiftCabin>(cabinEntity));
            CHECK(game->checkpoint(sim)==expected);
            std::cout<<"PASS incomplete AVS5 schema rejected with transactional rollback\n";
        }
        CHECK(sim.deserialize(vacant));game->rebuildActor(sim,43);
        CHECK(rt.reconcile()&&rt.ready());
        CHECK(!sim.world().has<BuildingLiftPassenger>(game->actor)||
              !sim.world().get<BuildingLiftPassenger>(game->actor).attached);
        // Full NPC trip using the existing motor contract, actual spatial
        // boxes and bounded horizontal steps. Only initial placement is
        // fixture setup; the agent adapter never changes Transform itself.
        sim.world().get<Transform>(game->actor).pos=start;
        game->rebuildActor(sim,43);
        const auto& xz=game->doc["motion"]["platformXZMm"];
        // A 2 mm tangential mismatch must not turn a horizontal threshold
        // traversal into a diagonal crossing or an unverified snap.
        const Vec3 cabin{Real::fromRatio(5,4)+Real::fromRatio(2,1000),start.y,
            Real::fromRatio(xz[1].integer()+xz[3].integer(),2000)};
        BuildingAgentMotor motor;
        motor.stop=[](Simulation&,Entity){};
        motor.move=[&](Simulation& current,Entity actor,Vec3 target,BuildingAgentMoveKind){
            auto& t=current.world().get<Transform>(actor);
            const auto delta=target-t.pos;
            const auto stride=Real::fromRatio(1,10);
            const bool reached=delta.length()<=stride;
            const auto next=reached?target:t.pos+fxNormalize(delta)*stride;
            // Swept volume, not a waypoint teleport. Ignore only the
            // actor's current verified lease; touching a support is legal.
            const auto before=AuthoredModule::bodyBounds(t);
            Transform proposed=t;proposed.pos=next;
            const auto after=AuthoredModule::bodyBounds(proposed);
            const world::Bounds sweep{
                {fxMin(before.min.x,after.min.x),fxMin(before.min.y,after.min.y),fxMin(before.min.z,after.min.z)},
                {fxMax(before.max.x,after.max.x),fxMax(before.max.y,after.max.y),fxMax(before.max.z,after.max.z)}};
            for(auto id:game->spatial.query(sweep)){
                if(id==game->actorCollider)continue;
                const auto& b=game->spatial.colliders().at(id).bounds;
                if(sweep.min.x<b.max.x&&sweep.max.x>b.min.x&&
                   sweep.min.y<b.max.y&&sweep.max.y>b.min.y&&
                   sweep.min.z<b.max.z&&sweep.max.z>b.min.z)
                    return BuildingAgentMoveResult::Blocked;
            }
            if(!game->spatial.applyBoxBatch({{game->actorCollider,game->actorGeneration,after}}))
                return BuildingAgentMoveResult::Blocked;
            game->actorGeneration=game->spatial.colliderGeneration(game->actorCollider);
            t.prevPos=t.pos;t.pos=next;
            return reached?BuildingAgentMoveResult::Reached:BuildingAgentMoveResult::Moving;
        };
        BuildingAuthoredExitLease exitLease=[&](Simulation&,Entity actor)
                ->std::optional<std::pair<uint32_t,uint64_t>>{
            if(actor!=game->actor)return {};
            return std::pair{game->actorCollider,game->actorGeneration};
        };
        CHECK(assignAuthoredBuildingAgentGoal(sim.world(),rt,game->actor,1,0,1,entry,cabin,exit,goal));
        CHECK(!assignBuildingAgentGoal(sim.world(),game->actor,1,"lower","upper"));
        // A lost derived path at the current revision is not arrival.
        auto& pendingRoute=sim.world().get<BuildingAuthoredAgentRoute>(game->actor);
        pendingRoute.path.clear();pendingRoute.waypoint=0;
        advanceAuthoredBuildingAgent(sim,rt,game->actor,pendingRoute,motor,exitLease);
        CHECK(pendingRoute.phase==BuildingAuthoredAgentPhase::Approach);
        CHECK(!pendingRoute.path.empty());
        bool rode=false,finished=false;
        for(int i=0;i<500;++i){
            auto& route=sim.world().get<BuildingAuthoredAgentRoute>(game->actor);
            advanceAuthoredBuildingAgent(sim,rt,game->actor,route,motor,exitLease);
            CHECK(route.phase!=BuildingAuthoredAgentPhase::Blocked);
            rode|=route.phase==BuildingAuthoredAgentPhase::Ride;
            if(route.phase==BuildingAuthoredAgentPhase::Arrived){finished=true;break;}
            const auto before=sim.tick();sim.step();
            CHECK(sim.tick()==before+1&&rt.ready());
        }
        CHECK(rode&&finished&&!rt.authoredActorRiding(1,game->actor)&&rt.authoredTripCount(1)==0);
        CHECK(buildingAgentAt(sim.world(),game->actor,goal));
        CHECK(clearAuthoredBuildingAgentGoal(sim.world(),rt,game->actor));
        sim.world().get<Transform>(game->actor).pos={-50_fx,0_fx,-50_fx};
        game->rebuildActor(sim,44);
        CHECK(rt.unload(1)&&game->namespaces.activeCount()==0&&!game->navigation.built());
        CHECK(!sim.world().alive(cabinEntity)&&!sim.world().countExisting<BuildingLiftCabin>());
        CHECK(rt.shutdown());CHECK(diagnostics(1).isNull());game->spatial.remove(44);
        CHECK(game->spatial.colliders().empty());
        std::cout<<"PASS authored world occupied save, restore, deterministic resume, unload\n";return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
}
