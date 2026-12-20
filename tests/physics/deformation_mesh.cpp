#include "engine/view/game/DeformationMesh.h"
#include "engine/game/GameCore.h"
#include "engine/game/DeformationMotion.h"
#include "engine/view/game/GameView.h"
#include "engine/game/ObjectDeformation.h"
#include "engine/game/Components.h"
#include "engine/sim/CommonComponents.h"
#include <cstdio>
#include "engine/physics/MeshPairCompute.h"
#include "engine/physics/MeshSweep.h"
#include "third_party/box3d/src/mesh_pair_axes.h"

using namespace aiverse;
using namespace aiverse::game;

namespace {
void require(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
void exercise(bool sprite,bool dynamic,bool pair=false,bool bulge=false,bool ccd=false,bool guard=false,bool convex=false,bool turn=false,bool single=false,bool curve=false,bool nativeStop=false){
    auto rules=Json::parse(R"({"types":{"plate":{"health":{"max":10}}}})");
    auto& t=rules.member("types").member("plate");
    if(sprite)t.set("sprite",Json::parse(R"({"sheet":"plate.png","size":[2,2],"anchor":[0.5,0.5],"deformation":{"box3dMesh":true,"strength":0}})"));
    else t.set("view",Json::parse(R"({"model":"plate.obj","forward":"+x","center":false,"deformation":{"box3dMesh":true,"points":[]}})"));
    if(dynamic){
        auto& recipe=t.member(sprite?"sprite":"view").member("deformation");
        if(ccd)recipe.set("box3dMeshImpactPolicy",Json::parse(R"("stop")"));
        if(ccd)recipe.set("box3dMeshImpactLimit",Json::number(int64_t(1)));
        if(ccd)recipe.set("box3dRestitution",Json::number(int64_t(1)));
        recipe.set("box3dMeshCCD",Json::fromBool(ccd));
        recipe.set("box3dDynamic",Json::fromBool(true));
        recipe.set("box3dMass",Json::number(int64_t(2)));
        recipe.set("box3dInertia",Json::number(int64_t(3)));
    }
    const auto map=Json::parse(R"({"size":[8,8],"players":[{"name":"A","team":1}],
        "terrain":{"rows":["........","........","........","........","........","........","........","........"]},
        "entities":[{"type":"plate","owner":1,"pos":[3,3]},{"type":"plate","owner":1,"pos":[6,3]}]})");
    SimConfig cfg;cfg.singleAuthorityPhysics=true;
    if(curve||nativeStop)cfg.tickRate=60;
    Simulation sim(cfg,std::make_unique<GameCore>());
    sim.setup(rules,map);
    auto& w=sim.world();
    Entity e;
    w.each<Unit,Transform>([&](Entity id,Unit& u,Transform& tr){
        u.facing={Real::fromInt(1),Real{},Real{}};
        if(tr.pos.x<Real::fromInt(4))e=id;
    });
    const auto read=[](const std::string&,std::string& data){
        data="v -1 -1 0\nv 1 -1 0\nv 1 1 0\nv -1 1 0\nv 0 0 0\nf 1 2 5\nf 2 3 5\nf 3 4 5\nf 4 1 5\n";
        return true;
    };
    Entity other;
    if(pair)w.each<Unit,Transform>([&](Entity id,Unit&,Transform& tr){
        if(id==e)return;
        other=id;
        tr.pos=w.get<Transform>(e).pos;
        if(sprite)tr.pos.x+=realFromDouble(bulge?2.4:1.995);
        else tr.pos.z+=realFromDouble(bulge?.3:.005);
        tr.prevPos=tr.pos;
    });
    auto existing=sprite&&!pair?std::make_shared<physics::Scene>():nullptr;
    if(single){
        physics::SceneConfig config;
        config.tickRate=int(cfg.tickRate);
        config.substeps=1;
        existing=std::make_shared<physics::Scene>(config);
    }
    require(installDeformationMeshes(sim,read,existing),"installation");
    require(!installDeformationMeshes(sim,read),"no duplicate owner");
    auto host=[&]()->const DeformationMeshes&{return *sim.world().resourceConst<DeformationMeshes>();};
    auto scene=host().scene;
    if(existing)require(existing==scene,"existing scene retained");
    auto h=host().body(e);
    require(scene->valid(h)&&scene->bodyCount()==2,"created two separate bodies");
    require(scene->motion(h)==(dynamic?physics::Motion::Dynamic:physics::Motion::Static),"body motion");
    if(pair){
        auto k=host().body(other);
        auto dent=[&](Entity id,bool first){
            DeformationPoint p;
            p.x=realFromDouble(sprite&&first?1:0);
            p.y=realFromDouble(sprite?.5:0);
            p.radius=realFromDouble(sprite?(bulge?.5:1):10);
            p.dy=Real{};
            if(sprite)p.dx=realFromDouble(first?-1:1);
            else p.dz=realFromDouble(first?-.15:.15);
            if(bulge){
                if(sprite)p.dx=realFromDouble(first?.46:-.46);
                else p.dz=-p.dz;
            }
            DeformationShape shape;shape.points.push_back(p);
            require(setObjectDeformation(w,id,shape,sprite),"publish pair dent");
        };
        auto touches=[&]{
            sim.step();
            for(auto& c:scene->contactBegins())if((c.a==h&&c.b==k)||(c.a==k&&c.b==h))return true;
            return false;
        };
        if(ccd){
            require(scene->meshImpactLimit(h)==1&&scene->meshImpactLimit(k)==1,"type limit");
            using Policy=physics::MeshImpactPolicy;
            require(scene->meshImpactPolicy(h)==Policy::Stop,"type policy");
            auto& m=w.get<DeformationMotion>(e);
            require(m.setMeshImpactPolicy(Policy::Continue)&&!m.setMeshImpactPolicy(Policy::None),"live policy");
            require(m.setMeshImpactLimit(4)&&!m.setMeshImpactLimit(0)&&!m.setMeshImpactLimit(257),"runtime validation");
            sim.step();
            require(scene->meshImpactLimit(h)==4&&scene->meshImpactLimit(k)==1&&
                    host().body(e)==h&&host().rebuilds==2,"per entity override without rebuild");
            require(scene->meshImpactPolicy(h)==Policy::Continue&&scene->meshImpactPolicy(k)==Policy::Stop,"independent override");
            auto bytes=sim.serialize();
            w.get<DeformationMotion>(e).clearMeshImpactPolicy();
            w.get<DeformationMotion>(e).clearMeshImpactLimit();
            sim.step();
            require(scene->meshImpactLimit(h)==1&&scene->meshImpactPolicy(h)==Policy::Stop,"clear restores recipe");
            std::string error;
            if(!sim.deserialize(bytes,&error))throw std::runtime_error(error);
            h=host().body(e);k=host().body(other);
            require(scene->meshImpactLimit(h)==4&&scene->meshImpactLimit(k)==1,"restored override");
            require(scene->meshImpactPolicy(h)==Policy::Continue&&scene->meshImpactPolicy(k)==Policy::Stop,"restored policy");
            std::printf("PASS ECS %s CCD impact limit, reset and save/load\n",sprite?"sprite":"model");
            if(guard)require(w.get<DeformationMotion>(e).setMeshImpactLimit(1),"enable last-hit sweep");
            b3Vec3 dir=sprite?b3Vec3{1,0,0}:b3Vec3{0,0,1};
            scene->setLinearVelocity(h,b3MulSV(90,dir));
            scene->setLinearVelocity(k,b3MulSV(-90,dir));
            physics::BodyDesc wall;
            wall.motion=physics::Motion::Static;wall.shape=physics::ShapeKind::Mesh;
            wall.meshPairs=wall.meshCCD=true;
            wall.position=b3MulAdd(scene->position(h),sprite?-1.4f:-.4f,dir);
            wall.vertices=sprite?std::vector<b3Vec3>{{0,-2,-2},{0,2,-2},{0,0,2}}:
                                 std::vector<b3Vec3>{{-2,-2,0},{2,-2,0},{0,2,0}};
            wall.indices={0,1,2};
            if(convex){
                wall.motion=sprite?physics::Motion::Kinematic:physics::Motion::Dynamic;
                wall.shape=physics::ShapeKind::Sphere;wall.radius=.05f;
                wall.linearVelocity=b3MulSV(12,dir);
                wall.gravityScale=wall.linearDamping=0;
            }
            if(turn){
                // The sphere returns to its starting point after the last interval.
                wall.motion=physics::Motion::Dynamic;
                b3World_SetGravity(scene->world(),b3MulSV(-1000,dir));
                float intervals=single?4.f:16.f;
                wall.gravityScale=2*intervals/((intervals+1)*1000*scene->dt()*scene->dt());
                wall.linearVelocity=b3MulSV(1/scene->dt(),dir);
            }
            if(curve){
                // Meet the returning mesh near the apex of the second interval.
                wall.gravityScale=14.4f;
                wall.linearVelocity=b3MulSV(120,dir);
                wall.position=b3MulAdd(scene->position(h),(sprite?-.6f:.3f)-.5625f-.33f,dir);
            }
            if(nativeStop){
                wall.motion=physics::Motion::Dynamic;
                wall.category=64;
                wall.position=b3MulAdd(scene->position(h),sprite?-1.6f:-.6f,dir);
                wall.linearVelocity=b3MulSV(60,dir);
                wall.gravityScale=0;
                physics::BodyDesc barrier;
                barrier.motion=physics::Motion::Static;barrier.category=128;barrier.mask=64;
                barrier.size={.1f,.1f,.1f};
                barrier.position=b3MulAdd(wall.position,.3f,dir);
                require(scene->create(barrier)!=0,"native CCD barrier");
            }
            auto obstacle=scene->create(wall);
            require(obstacle!=0,"second impact wall");
            auto before=scene->tick();
            sim.step();
            if(single){
                scene->step();
                publishDeformationMotion(sim);
            }
            require(scene->tick()==before+1,"one Box3D tick");
            const auto& hits=scene->meshImpacts();
            if(guard){
                float clearance=b3Dot(dir,b3Sub(scene->position(h),scene->position(obstacle)))-(sprite?1.f:0.f)-(convex?.05f:0.f);
                require(hits.size()==1&&clearance>=-.0001f&&clearance<(convex?.012f:.002f),"safe ECS continuation");
                if(convex)require(b3Dot(dir,b3Sub(scene->position(obstacle),wall.position))>.01f,"moving collider advanced");
                if(nativeStop)require(std::abs(b3Dot(dir,b3Sub(scene->position(obstacle),wall.position))-.2f)<.015f,
                                      "native CCD pose held until mesh arrival");
                if(curve)require(b3Dot(dir,b3Sub(scene->position(obstacle),wall.position))>.27f,
                                 "guard clips beyond both interval endpoints");
                auto pos=w.get<Transform>(e).pos;
                require(std::abs(float((sprite?pos.x:pos.z).toDouble())-b3Dot(dir,scene->position(h)))<.001f,
                        "guarded pose published to ECS");
                std::printf("PASS ECS %s CCD %s\n",sprite?"sprite":"model",nativeStop?"native stop timing":curve?"intra-interval reversal":single?"intra-substep reversal":turn?"substep reversal":convex?"moving convex guard":"safe continuation");
                return;
            }
            require(hits.size()>=2&&hits.front().fraction<hits.back().fraction,"multiple ECS impacts");
            require(b3Dot(dir,scene->linearVelocity(h))>80&&b3Length(scene->linearVelocity(k))<.001f,
                    "stopped peer and moving rebound");
            auto peer=sim.world().tryGetConst<DeformationMotion>(other);
            require(peer&&peer->linear.x==Real{}&&peer->linear.z==Real{},"published peer stop");
            require((hits[0].a==k?hits[0].exhaustedA:hits[0].exhaustedB)==Policy::Stop&&
                    (hits[0].a==h?hits[0].exhaustedA:hits[0].exhaustedB)==Policy::None,"exhausted peer only");
            std::printf("PASS ECS %s CCD exhaustion policy\n",sprite?"sprite":"model");
            auto motion=w.tryGetConst<DeformationMotion>(e);
            require(motion&&(sprite?motion->linear.x:motion->linear.z)>Real::fromInt(80),"same tick ECS velocity");
            std::printf("PASS ECS %s CCD fast pair\n",sprite?"sprite":"model");
            return;
        }
        if(bulge){
            require(!touches(),"original surfaces separated");
            dent(e,true);
            require(!touches(),"one displacement insufficient");
            dent(other,false);
            require(touches(),"two independently displaced meshes touch");
            require(host().rebuilds==4&&host().body(e)==h&&host().body(other)==k,"both body handles preserved");
            clearObjectDeformation(w,e);clearObjectDeformation(w,other);
            require(!touches()&&host().error.empty(),"contact removed after reset");
            std::printf("PASS ECS %s both deformed surfaces required to close gap\n",sprite?"sprite":"model");
            return;
        }
        dent(e,true);dent(other,false);
        require(!touches(),"both dents leave a gap");
        clearObjectDeformation(w,e);
        require(!touches(),"second dent still leaves a gap");
        clearObjectDeformation(w,other);
        const b3Vec3 v=sprite?b3Vec3{.1f,0,0}:b3Vec3{0,0,.1f};
        scene->setLinearVelocity(h,v);scene->setLinearVelocity(k,b3Neg(v));
        require(touches(),"restoring both surfaces creates a contact");
        require(b3Dot(scene->linearVelocity(h),v)<.009f&&b3Dot(scene->linearVelocity(k),v)>-.009f,
                "solver impulse affects both meshes");
        dent(e,true);dent(other,false);
        require(!touches()&&host().body(e)==h&&host().body(other)==k,"recook releases contact without changing bodies");
        require(host().error.empty()&&host().rebuilds==8,"two independent ECS updates");
        std::printf("PASS ECS %s mesh pair, two dents, restore, bilateral impulse and release\n",sprite?"sprite":"model");
        return;
    }
    auto cast=[&](float x,float y){return scene->raycast({x,y,5},{0,0,-4});};
    float y=sprite?.90f:.04f;
    require(cast(3,y).body==h,"original ray");
    sim.step();
    require(host().rebuilds==2,"no rebuild on clean tick");
    DeformationShape shape;shape.columns=10;shape.rows=6;
    DeformationPoint p;
    const auto one=Real::fromInt(1);
    p.x=sprite?one/2:Real{};p.radius=one/2;
    p.dy=sprite?one:Real{};p.dz=sprite?Real{}:-one/2;
    shape.points.push_back(p);
    require(setObjectDeformation(w,e,shape,sprite),"publish");
    sim.step();
    require(host().error.empty()&&host().body(e)==h&&host().rebuilds==3,"stable replacement");
    b3ShapeId id=b3_nullShapeId;
    require(b3Body_GetShapes(scene->native(h),&id,1)==1,"one mesh shape");
    auto mesh=b3Shape_GetMesh(id);
    require(mesh.data->triangleCount==(sprite?120:4),"exact triangle count");
    auto hit=cast(3,y);
    require(sprite?hit.body==physics::kNoBody:hit.body==h&&std::abs(hit.point.z-2.52f)<.001f,"deformed triangle");
    require(cast(3.87f,y).body==h&&cast(6,y).point.z==3.f,"other side and instance");
    auto contactProbe=[&]{
        physics::BodyDesc sphere;
        sphere.shape=physics::ShapeKind::Sphere;sphere.radius=.08f;
        sphere.position={3,y,3.04f};sphere.gravityScale=0;
        auto probe=scene->create(sphere);
        require(scene->valid(probe),"dynamic sphere");
        sim.step();
        if(existing){existing->step();publishDeformationMotion(sim);}
        bool touched=false;
        for(const auto& event:scene->contactBegins())
            touched|=(event.a==probe&&event.b==h)||(event.b==probe&&event.a==h);
        scene->destroy(probe);
        return touched;
    };
    require(!contactProbe(),"sphere clears dent");
    const auto bytes=sim.serialize();
    require(!scene->replaceMesh(h,{{0,0,0},{1,0,0},{2,0,0}},{0,1,2})&&scene->valid(h),"reject degenerate");
    require(!scene->replaceMesh(h,{{0,0,0},{1,0,0},{0,1,0}},{0,1,4}),"reject invalid indices");
    clearObjectDeformation(w,e);
    sim.step();
    require(cast(3,y).body==h&&std::abs(cast(3,y).point.z-3)<.001f,"restore original");
    require(contactProbe(),"sphere contacts restored triangles");
    std::string error;
    if(!sim.deserialize(bytes,&error))throw std::runtime_error(error);
    require(!scene->valid(h)&&scene->bodyCount()==2,"recreate after restore");
    require(sprite?cast(3,y).body==physics::kNoBody:std::abs(cast(3,y).point.z-2.52f)<.001f,"restored dent");
    shape.byHealth=true;
    require(setObjectDeformation(sim.world(),e,shape,sprite),"health change");
    sim.step();
    require(cast(3,y).body==host().body(e)&&std::abs(cast(3,y).point.z-3)<.001f,"full HP");
    sim.world().get<Unit>(e).hp=Real::fromInt(5);
    sim.step();
    require(sprite?cast(3,y).body==physics::kNoBody:std::abs(cast(3,y).point.z-2.76f)<.001f,"half HP");
    if(dynamic){
        h=host().body(e);
        require(scene->setLinearVelocity(h,{1,0,0})&&scene->setAngularVelocity(h,{0,0,2}),"set motion");
        clearObjectDeformation(sim.world(),e);
        sim.step();
        if(existing){existing->step();publishDeformationMotion(sim);}
        require(host().body(e)==h&&scene->position(h).x>3&&scene->rotation(h).v.z>0,"moving recook");
        const auto* motion=sim.world().tryGetConst<DeformationMotion>(e);
        require(motion&&motion->linear.x>Real{}&&motion->angular.z>Real{},"publish motion");
        const auto pos=scene->position(h);
        const auto rot=scene->rotation(h);
        require(std::abs(float(sim.world().get<Transform>(e).pos.x.toDouble())-pos.x)<.0001f,"ECS position");
        GameScene frame;
        sceneFromSim(sim,frame,1,0);
        require(frame.entityFrames.count(e.packed())==1,"view inherits physical frame");
        auto movingSave=sim.serialize();
        scene->setLinearVelocity(h,{0,0,0});
        if(!sim.deserialize(movingSave,&error))throw std::runtime_error(error);
        h=host().body(e);
        require(std::abs(scene->position(h).x-pos.x)<.0001f&&std::abs(scene->rotation(h).v.z-rot.v.z)<.0001f&&
            scene->linearVelocity(h).x>.9f&&scene->angularVelocity(h).z>1.8f,"restore motion");
        require(b3Body_GetMass(scene->native(h))==2&&b3Body_GetLocalRotationalInertia(scene->native(h)).cz.z==3,"mass and inertia");
    }
    sim.world().get<Unit>(e).flags|=kUnitInHand;
    sim.step();
    require(scene->bodyCount()==1,"remove inactive collider");
    std::printf("PASS Box3D %s %s triangle count, dynamic contact, HP, query, reset, restore and removal\n",dynamic?"dynamic":"static",sprite?"sprite":"model");
}
}
#if defined(__APPLE__)
static void axesMetal(bool sweep=false,bool impact=false){
    auto device=gfx::createMetalDevice(nullptr);
    require(device&&device->supportsCompute(),"Metal device");
    auto& dev=*device;
    auto pipeline=physics::createMeshPairAxes(dev,sweep);
    if(!pipeline.valid())throw std::runtime_error(dev.lastError());
    std::vector<render::float4> input,expected;
    for(int i=-40;i<=40;++i){
        float z=i*.025f;
        for(int variant=0;variant<3;variant++){
            b3Vec3 a[]={{0,0,0},{1,0,0},{0,1,0}};
            b3Vec3 b[]={{.13f,.24f,z},{1.21f,.31f,z},{.17f,1.15f,z}};
            if(variant==1)b[2].z+=.42f;
            if(variant==2)for(auto& v:b){v.x+=z;v.z=0;}
            const b3Vec3 centres=b[0];
            b3Vec3 n;
            if(impact){
                b3Vec3 vel={.7f,.1f,z},axis={0,0,1},ra={z,.1f,.2f},rb={.4f,z,-.2f};
                float bounce=variant*.5f;
                auto impulse=physics::meshImpactImpulse(vel,axis,ra,rb,1.5f,1,.5f,bounce,.3f);
                expected.push_back({impulse.x,impulse.y,impulse.z,impulse.z});
                input.insert(input.end(),{{.7f,.1f,z,1.5f},{0,0,1,0},{z,.1f,.2f,1},{.4f,z,-.2f,.5f},{bounce,.3f,0,0}});
                continue;
            }
            if(sweep){
                b3Vec3 p[]={a[0],a[1],a[2],b[0],b[1],b[2]},q[6];
                for(int j=0;j<6;++j){
                    q[j]=p[j];
                    q[j].z+=(j<3?1.f:-1.f)*(.7f+.01f*j);
                    input.push_back({p[j].x,p[j].y,p[j].z,j==0?.0001f:0.f});
                }
                for(auto v:q)input.push_back({v.x,v.y,v.z,0});
                float f=physics::meshSweep(p,q,.0001f,n);
                expected.push_back({0,0,0,f});
                continue;
            }
            float gap=b3MeshPairAxes(a,b,centres,&n);
            expected.push_back({n.x,n.y,n.z,gap});
            for(auto v:{a[0],a[1],a[2],b[0],b[1],b[2],centres})input.push_back({v.x,v.y,v.z,0});
        }
    }
    gfx::BufferDesc desc{};desc.type=gfx::BufferType::Storage;
    desc.size=input.size()*16;desc.data=input.data();auto src=dev.createBuffer(desc);
    desc.size=expected.size()*16;desc.data=nullptr;auto dst=dev.createBuffer(desc);
    dev.beginFrame(16,16);
    bool ok=physics::dispatchMeshPairAxes(dev,pipeline,src,dst,uint32_t(expected.size()),sweep,impact);
    dev.endFrame();
    std::vector<render::float4> out(expected.size());
    require(ok&&dev.waitForResourceIdle()&&dev.readBuffer(dst,out.data(),desc.size),"axis dispatch");
    float error=0;
    for(size_t i=0;i<out.size();++i){
        auto a=expected[i],b=out[i];
        require(std::isfinite(b.x+b.y+b.z+b.w),"finite axis");
        if(sweep&&!impact){error=std::max(error,std::abs(a.w-b.w));continue;}
        error=std::max({error,std::abs(a.x-b.x),std::abs(a.y-b.y),std::abs(a.z-b.z),std::abs(a.w-b.w)});
    }
    dev.destroyBuffer(src);dev.destroyBuffer(dst);dev.destroyCompute(pipeline);
    std::printf("Metal mesh axes %s %zu pairs, maximum error %.8f (limit 0.0001)\n",impact?"impact":sweep?"CCD":"SAT",out.size(),error);
    require(error<.0001f,"mesh pair CPU/Metal mismatch");
}
#endif
int aiverseMain(int argc,char** argv){
    try{
#if defined(__APPLE__)
        if(argc>1&&std::string(argv[1])=="--metal"){axesMetal();axesMetal(true);axesMetal(true,true);return 0;}
#else
        (void)argc;(void)argv;
#endif
        {
            DeformationMotion old;
            old.linear.x=Real::fromInt(7);
            std::string bytes;
            Archive writer(&bytes);
            writer(old.rotation,old.linear,old.angular,old.scalar,old.asleep);
            DeformationMotion restored;
            restored.setMeshImpactLimit(10);
            Archive reader(bytes);
            DeformationMotion::readV1(reader,restored);
            require(reader.ok()&&restored.linear.x==old.linear.x&&!restored.meshImpactLimitOverride&&
                    restored.meshImpactPolicyOverride==physics::MeshImpactPolicy::None,"legacy motion inherits type");
            old.setMeshImpactLimit(7);
            std::string v2;
            Archive writer2(&v2);
            writer2(old.rotation,old.linear,old.angular,old.scalar,old.asleep,old.meshImpactLimitOverride);
            Archive reader2(v2);
            restored.setMeshImpactPolicy(physics::MeshImpactPolicy::Stop);
            DeformationMotion::readV2(reader2,restored);
            require(reader2.ok()&&restored.meshImpactLimitOverride==7&&
                    restored.meshImpactPolicyOverride==physics::MeshImpactPolicy::None,"v2 inherits policy and keeps limit");
        }
        for(bool sprite:{false,true})exercise(sprite,true,true,true,true,true,true,false,true,false,true);
        exercise(false,true,true,true,true,true,true,true,true,true);exercise(true,true,true,true,true,true,true,true,true,true);
        exercise(false,true,true,true,true,true,true,true,true);exercise(true,true,true,true,true,true,true,true,true);
        exercise(false,true,true,true,true,true,true,true);exercise(true,true,true,true,true,true,true,true);
        exercise(false,true,true,true,true,true,true);exercise(true,true,true,true,true,true,true);
        exercise(false,true,true,true,true,true);exercise(true,true,true,true,true,true);
        exercise(false,true,true,true,true);exercise(true,true,true,true,true);
        exercise(false,true,true);exercise(true,true,true);
        exercise(false,true,true,true);exercise(true,true,true,true);
        for(bool dynamic:{false,true}){exercise(false,dynamic);exercise(true,dynamic);}return 0;}
    catch(const std::exception& e){std::fprintf(stderr,"FAIL %s\n",e.what());return 1;}
}
