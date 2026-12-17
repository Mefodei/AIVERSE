#include "engine/physics/World.h"
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>
using namespace aiverse;
void require(bool b,const char* why){if(!b)throw std::runtime_error(why);}
void verifyComponents(const physics::World& scene){
    const auto& ecs=scene.ecs();
    const auto* solver=ecs.resourceConst<physics::Box3DBackend>();
    require(solver&&b3StoreWorldId(solver->world)==b3StoreWorldId(scene.nativeId()),"backend binding");
    require(solver->tick==scene.tick()&&solver->tickRate==scene.tickRate(),"backend clock");
    for(size_t i=0;i<scene.objects().size();++i){
        const Entity e=scene.bodyEntity(i);
        const auto* body=ecs.tryGetConst<physics::RigidBody>(e);
        const auto* collider=ecs.tryGetConst<physics::Collider>(e);
        require(body==&scene.objects()[i]&&scene.find(body->id)==body,"manifest must borrow body components");
        require(collider&&b3Shape_IsValid(collider->shape),"invalid collider");
        require(B3_ID_EQUALS(b3Shape_GetBody(collider->shape),body->body),"collider on wrong body");
    }
    for(size_t i=0;i<scene.joints().size();++i){
        const Entity e=scene.jointEntity(i);
        const auto* link=ecs.tryGetConst<physics::Joint>(e);
        const auto& info=scene.joints()[i];
        require(ecs.tryGetConst<physics::JointInfo>(e)==&info,"joint frames outside ECS");
        require(link&&link->a==scene.bodyEntity(info.a)&&link->b==scene.bodyEntity(info.b),"joint endpoints");
        require(ecs.alive(link->a)&&ecs.alive(link->b)&&!ecs.has<physics::RigidBody>(e),"joint identity");
    }
    require(!scene.bodyEntity(scene.objects().size()).valid()&&!scene.jointEntity(scene.joints().size()).valid(),
            "out-of-range manifest lookup");
}
int main(int argc,char** argv){try{
    {
        World ecs;
        require(!ecs.readPool<int>()&&ecs.poolCount()==0,"read created a pool");
        const auto e=ecs.create();ecs.add<int>(e,42);
        require(ecs.readPool<int>()->contiguousData()->at(0)==42,"flat read");
        ecs.enableCowSnapshots();
        require(!ecs.readPool<int>()->contiguousData(),"paged snapshot exposed a flat vector");
        World copy=ecs;
        copy.get<int>(e)=13;
        require(*ecs.tryGetConst<int>(e)==42&&*copy.tryGetConst<int>(e)==13,"snapshot isolation");
    }
    {
        physics::World empty(Json::parse(R"({"bodies":[]})"));
        verifyComponents(empty);
        require(empty.objects().empty()&&empty.joints().empty()&&empty.jointValue(0)==0,"empty manifest");
    }
    require(argc==2,"scene path required");auto scene=Json::parseFile(argv[1]);
    physics::World w(scene), parallel(scene,4);
    verifyComponents(w);
    const auto first=w.bodyEntity(0),constraint=w.jointEntity(0);
    require(first.valid()&&constraint.valid(),"missing test scene entities");
    const auto oldShape=w.ecs().tryGetConst<physics::Collider>(first)->shape;
    for(int i=0;i<180;++i){w.step();parallel.step();require(w.trajectoryHash()==parallel.trajectoryHash(),"worker trajectories differ");}
    auto saved=w.save();auto atSave=w.trajectoryHash();
    for(int i=0;i<120;++i)w.step();auto expected=w.trajectoryHash();
    std::string error;auto restored=w.restore(saved,&error);require(restored,error.c_str());require(w.trajectoryHash()==atSave,"snapshot state differs");
    verifyComponents(w);
    require(first==w.bodyEntity(0)&&constraint==w.jointEntity(0),"entity changed across restore");
    require(!B3_ID_EQUALS(oldShape,w.ecs().tryGetConst<physics::Collider>(first)->shape),"stale shape after restore");
    for(int i=0;i<120;++i)w.step();require(w.trajectoryHash()==expected,"snapshot continuation differs");
    auto bad=saved;bad.back()^=1;require(!w.restore(bad),"corruption accepted");require(w.trajectoryHash()==expected,"failed restore mutated world");
    verifyComponents(w);
    require(!w.restore(saved.substr(0,40)),"truncation accepted");
    require(!w.impulse("ground",{1,0,0})&&!w.impulse("missing",{0,0,0}),"invalid impulse accepted");
    require(!w.impulse("ball",{std::numeric_limits<float>::quiet_NaN(),0,0}),"NaN impulse accepted");
    require(w.impulse("ball",{0,3000,0}),"impulse failed");
    auto y=b3Body_GetPosition(w.find("ball")->body).y;w.step();require(b3Body_GetPosition(w.find("ball")->body).y>y,"impulse did not lift sphere");
    for(int i=0;i<600;++i)w.step();
    for(auto& o:w.objects())if(o.dynamic){auto p=b3Body_GetPosition(o.body);require(std::isfinite(p.y)&&p.y>0,"body fell through ground");}
    auto a=b3Body_GetPosition(w.find("anchor")->body),b=b3Body_GetPosition(w.find("pendulum")->body);
    auto dx=a.x-b.x,dy=a.y-b.y,dz=a.z-b.z;require(std::abs(std::sqrt(dx*dx+dy*dy+dz*dz)-2.828427f)<.05f,"distance joint drift");
    auto hit=b3World_CastRayClosest(w.nativeId(),{10,10,7},{0,-20,0},b3DefaultQueryFilter());require(hit.hit,"ground ray missed");
    for(auto text:{R"({"tickRate":60.5,"bodies":[]})",R"({"bodies":[{"id":"a","size":[0,1,1]}]})",R"({"bodies":[{"id":"a"},{"id":"a"}]})",R"({"bodies":[],"joints":[{"a":"x","b":"y"}]})"}){
        bool rejected=false;try{physics::World invalid(Json::parse(text));}catch(const JsonError&){rejected=true;}require(rejected,"invalid scene accepted");
    }
    {   // World-axis joints: a lid on a horizontal hinge falls open to its limit, a drawer on a tilted slider slides to its
        // stop, a motor turns a wheel, a welded block stays put; joint values survive save/restore.
        auto scene=Json::parse(R"({"tickRate":60,"substeps":4,"bodies":[
          {"id":"box","motion":"static","position":[0,0.5,0],"size":[1,1,1]},
          {"id":"lid","position":[0,1.05,0.1],"size":[1,0.1,0.8]},
          {"id":"rail","motion":"static","position":[3,1,0],"size":[0.2,0.2,0.2]},
          {"id":"drawer","position":[3,1,0.6],"size":[0.4,0.2,0.4]},
          {"id":"axle","motion":"static","position":[-3,1,0],"size":[0.1,0.1,0.1]},
          {"id":"wheel","shape":"sphere","radius":0.3,"position":[-3,1,0.5]},
          {"id":"post","motion":"static","position":[6,1,0],"size":[0.2,0.2,0.2]},
          {"id":"block","position":[6,1.6,0],"size":[0.3,0.3,0.3]}],
          "joints":[
          {"kind":"hinge","a":"box","b":"lid","pivot":[0,1.05,-0.3],"axis":[1,0,0],"limits":[-0.1,1.2],"value":-0.0},
          {"kind":"slider","a":"rail","b":"drawer","pivot":[3,1,0.6],"axis":[0,-0.5,1],"limits":[-0.2,0.5],"value":0.1},
          {"kind":"hinge","a":"axle","b":"wheel","pivot":[-3,1,0.5],"axis":[0,0,1],"value":0.4,"motor":{"speed":3,"maxTorque":1000}},
          {"kind":"fixed","a":"post","b":"block","pivot":[6,1.3,0]}]})");
        physics::World j(scene);
        require(j.joints().size()==4&&std::abs(j.jointValue(1)-0.1f)<1e-4f,"slider start value");
        require(std::abs(j.jointValue(0))<1e-4f&&std::abs(j.jointValue(2)-0.4f)<1e-4f,"hinge start value");
        for(int i=0;i<240;++i)j.step();
        // hinge axis +X through the back edge: the lid falls to one of its limits
        const float lid=j.jointValue(0),drawer=j.jointValue(1),wheel=j.jointValue(2);
        std::cout<<"joints: lid "<<lid<<" drawer "<<drawer<<" wheel "<<wheel<<"\n";
        require(std::abs(lid-1.2f)<0.05f||std::abs(lid+0.1f)<0.05f,"lid did not reach a hinge limit");
        require(std::abs(drawer-0.5f)<0.03f,"drawer did not slide to its limit");
        auto pb=b3Body_GetPosition(j.find("block")->body);require(std::abs(pb.y-1.6f)<0.03f,"weld joint let the block fall");
        auto saved=j.save();const float before=j.jointValue(0);
        for(int i=0;i<30;++i)j.step();
        std::string err;require(j.restore(saved,&err),err.c_str());require(std::abs(j.jointValue(0)-before)<1e-6f,"joint value after restore");
        verifyComponents(j);
        const auto spin=b3Body_GetAngularVelocity(j.find("wheel")->body);require(std::abs(spin.z-3)<0.1f,"hinge motor speed");
        (void)wheel;
        for(auto text:{R"({"bodies":[{"id":"a"},{"id":"b"}],"joints":[{"kind":"hinge","a":"a","b":"b","axis":[0,0,0]}]})",
                       R"({"bodies":[{"id":"a"},{"id":"b"}],"joints":[{"kind":"slider","a":"a","b":"b","limits":[1,0]}]})",
                       R"({"bodies":[{"id":"a"},{"id":"b"}],"joints":[{"kind":"spring","a":"a","b":"b"}]})"}){
            bool rejected=false;try{physics::World invalid(Json::parse(text));}catch(const JsonError&){rejected=true;}require(rejected,"invalid joint accepted");
        }
    }
    std::cout<<"physics: collision, joint, ray, impulse, worker replay, snapshot continuation and validation passed\n";return 0;
}catch(const std::exception& e){std::cerr<<"physics: "<<e.what()<<'\n';return 1;}}
