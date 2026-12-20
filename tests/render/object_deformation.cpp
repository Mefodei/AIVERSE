#include "engine/game/GameCore.h"
#include "engine/game/DeformationCollision.h"
#include "engine/game/ColliderShape.h"
#include "engine/view/game/GameView.h"
#include "engine/view/game/ObjectDeformationCache.h"
#include "tests/cloth/FakeDevice.h"
#include "engine/render/RenderTargetPool.h"
#include "engine/render/CameraPng.h"
#include <cstdio>
#include <cstdlib>
#include <thread>

namespace {
using namespace aiverse;
using namespace aiverse::game;
using namespace aiverse::render;
void check(bool valid,const char* why){if(!valid)throw std::runtime_error(why);}

void simulation(){
    auto rules=Json::parse(R"({"types":{"plate":{"health":{"max":10},"sprite":{"sheet":"plate.png","deformation":{"points":[{"x":0.5,"y":0}]}}}},
        "scripts":["test.lua"]})");
    auto sources=Json::object();
    sources.set("test.lua",Json::string(R"lua(
on("tick",function()
    local h=game.units{player=1}[1]
    game.set_deformation(h,{columns=19,rows=7})
    assert(not pcall(game.set_deformation,h,{columns=60}))
end)
)lua"));
    rules.set("$scriptSources",sources);
    const auto map=Json::parse(R"({"size":[8,8],"players":[{"name":"A","team":1},{"name":"B","team":2}],
        "terrain":{"rows":["........","........","........","........","........","........","........","........"]},
        "entities":[{"type":"plate","owner":1,"pos":[2,2],"components":{"Deformation":{"columns":20,"points":[{"x":0.5,"y":0,"strength":0.5}]}}},
                    {"type":"plate","owner":2,"pos":[5,5]}]})");
    Simulation sim(SimConfig{},std::make_unique<GameCore>());
    sim.setup(rules,map);
    auto& w=sim.world();
    Entity first{},second{};
    w.each<Unit,Owner>([&](Entity e,Unit&,Owner& owner){(owner.player==1?first:second)=e;});
    check(first.valid()&&second.valid(),"units");
    check(w.has<ObjectDeformation>(first)&&!w.has<ObjectDeformation>(second),"per entity map hydration");
    auto initial=w.get<ObjectDeformation>(first).shape;
    check(initial&&initial->columns==20,"map grid");
    sim.step();
    auto updated=w.get<ObjectDeformation>(first).shape;
    check(updated->columns==19&&updated->rows==7&&updated->points.size()==1,"Lua patch");
    check(initial->columns==20,"snapshot isolation");
    const auto checksum=sim.checksum();
    const auto bytes=sim.serialize();
    DeformationShape shape=*updated;
    shape.columns=24;shape.rows=12;
    check(setObjectDeformation(w,first,shape,true)&&sim.checksum()!=checksum,"native ECS update");
    GameScene scene;
    sceneFromSim(sim,scene,1,0);
    bool projected=false;
    for(const auto& o:scene.objects)if(o.entity==first&&o.deformation){
        const auto mesh=bakeSpriteOverride(*o.deformation);
        check(mesh&&mesh->columns==24&&mesh->rows==12,"sprite projection");
        check(std::abs(mesh->points[12].offset.y-.099f)<.001f,"strength");
        projected=true;
    }
    check(projected,"scene projection");
    clearObjectDeformation(w,first);
    check(!w.has<ObjectDeformation>(first),"clear");
    std::string error;
    if(!sim.deserialize(bytes,&error))throw std::runtime_error(error);
    check(sim.checksum()==checksum&&sim.world().get<ObjectDeformation>(first).shape->columns==19,"restore");
    std::puts("PASS map, simulation Lua, native ECS, scene projection, sprite strength, checksum and restore");
}

void collision(bool sprite,bool enabled,bool runtimeOnly=false){
    auto rules=Json::parse(R"({"types":{"plate":{"move":{"speed":2,"radius":0.5},"health":{"max":10}}}})");
    auto& type=rules.member("types").member("plate");
    auto config=Json::parse(R"({"points":[]})");
    config.set("collision",Json::fromBool(enabled));
    if(sprite){
        type.set("sprite",Json::parse(R"({"sheet":"plate.png"})"));
        if(runtimeOnly)rules.set("objectDeformation",Json::fromBool(true));
        else type.member("sprite").set("deformation",config);
    }else{
        type.set("view",Json::object());
        type.member("view").set("deformation",config);
    }
    const auto map=Json::parse(R"({"size":[8,8],"players":[{"name":"A","team":1},{"name":"B","team":2}],
        "terrain":{"rows":["........","........","........","........","........","........","........","........"]},
        "entities":[{"type":"plate","owner":1,"pos":[3,3]},{"type":"plate","owner":2,"pos":[3.85,3]}]})");
    Simulation sim(SimConfig{},std::make_unique<GameCore>());
    sim.setup(rules,map);
    auto& w=sim.world();
    Entity a{},b{};
    w.each<Unit,Owner>([&](Entity e,Unit&,Owner& owner){(owner.player==1?a:b)=e;});
    const auto& types=sim.module().as<GameCore>().rules();
    const auto one=Real::fromInt(1),base=one/2;
    const Vec3 right{one,Real{},Real{}},left=right*Real::fromInt(-1);
    auto contact=[&]{return deformationContact(w,types,a);};
    w.get<Unit>(a).facing=right;
    check(contact().radius(right,base)==base,"intact collision");
    DeformationShape shape;
    DeformationPoint p;
    p.x=sprite?one:base;p.y=sprite?base:Real{};p.radius=base;
    p.dx=-one;p.dy=Real{};p.strength=sprite?one:one/4;
    shape.points.push_back(p);
    check(setObjectDeformation(w,a,shape,sprite),"publish collision points");
    check(contact().radius(left,base)==base,"opposite side unchanged");
    check(contact().radius(right,base)==(enabled?(sprite?base-Real::fromRatio(44,100)*base:base-one/4):base),"dent radius");
    if(enabled){
        check(!sweptDeformation(contact(),right,left,Real::fromRatio(6,10),base,Real{},Real{}),"shot stops in dent");
        auto hit=sweptDeformation(contact(),right,left,one*2,base,Real{},Real{});
        check(hit&&*hit>Real::fromRatio(69,100),"shot reaches recessed surface");
    }
    const auto start=w.get<Transform>(a).pos;
    ColliderShape circle;circle.radius=base;
    w.add<ColliderShape>(a,circle);
    SpatialHash hash;hash.reset(8,8,4);hash.insert(a,start);
    const auto probe=start+right*Real::fromRatio(4,10);
    check((nearestColliderGap(w,hash,probe,one,base)>Real{})==enabled,"ECS collider gap");
    const float from[]={4.f,0.f,3.f},toward[]={-1.f,0.f,0.f};
    const auto travel=sweepColliders(w,hash,from,toward,1.f,.04f,base);
    check((travel>.55f)==enabled,"camera sweep follows dent");
    w.remove<ColliderShape>(a);
    sim.step();
    check((w.get<Transform>(a).pos.x==start.x)==enabled,"runtime separation responds to local dent");
    clearObjectDeformation(w,a);
    check(contact().radius(right,base)==base,"restore collider");
    if(enabled){
        sim.step();
        check(w.get<Transform>(a).pos.x<start.x,"restored contact pushes bodies apart");
        w.get<Unit>(a).facing=right;
        shape.byHealth=true;shape.points[0].dx=one;
        check(setObjectDeformation(w,a,shape,sprite),"publish swelling");
        check(contact().radius(right,base)==base,"full health radius");
        w.get<Unit>(a).hp=Real::fromInt(5);
        check(contact().radius(right,base)>base,"health-driven outward displacement");
    }
    std::printf("PASS %s collision enabled=%d, directional contact and reset\n",sprite?"sprite":"model",enabled);
}
void modelStream(){
    struct Device final:FakeDevice {bool waitForResourceIdle()override{return true;}} dev;
    dev.info_.backend=gfx::Backend::Metal;
    ObjectDeformationCache cache;
    Model model;
    model.vb={900};model.ib={901};
    model.nodes.resize(3);model.meshes.resize(3);model.vertices.resize(9);
    for(int i=0;i<3;i++){
        model.nodes[i].name=std::string("part")+std::to_string(i);
        model.nodes[i].mesh=i;
        Primitive p;p.firstVertex=3*i;p.vertexCount=3;p.indexCount=3;
        model.meshes[i].primitives.push_back(p);
    }
    model.vertices[1].pos={2,0,0};
    Json config=Json::parse(R"({"interiors":[{"node":"part1","x":0,"threshold":0.2},{"node":"part2","x":2,"threshold":0.2}]})");
    ModelDraw draw;draw.model=&model;
    cache.apply(dev,1,1,7,{},config,1,draw);
    check(!draw.vertexOverride.valid()&&*draw.nodeMask==std::vector<uint8_t>({1,0,0}),"closed interiors");
    auto dent=std::make_shared<DeformationShape>(readDeformation(Json::parse(R"({"points":[{"radius":1,"strength":0.5}]})"),false));
    cache.apply(dev,1,2,7,dent,config,1,draw);
    check(draw.vertexOverride.valid()&&*draw.nodeMask==std::vector<uint8_t>({1,1,0}),"local interior");
    ModelVertex v[9];
    check(dev.readBuffer(draw.vertexOverride,v,sizeof v),"stream read");
    check(v[0].pos.y==.5f&&v[1].pos.y==0&&v[3].pos.y==0&&model.vertices[0].pos.y==0,"instance-specific shell");
    const auto handle=draw.vertexOverride;
    cache.apply(dev,1,3,7,dent,config,1,draw);
    check(handle==draw.vertexOverride,"cached stream");
    ModelDraw other;other.model=&model;
    cache.apply(dev,2,3,7,{},config,1,other);
    check(!other.vertexOverride.valid()&&!(*other.nodeMask)[1],"unmodified neighbor");
    cache.shutdown(dev);
    check(dev.buffers.empty(),"retirement");
    std::puts("PASS per-instance vertex stream, interior masks, reuse and retirement");
}
#ifdef __APPLE__
void raster(gfx::Device& dev){
    constexpr int width=456,height=256;
    Renderer3D renderer;
    CameraRenderTargetPool targets;
    check(renderer.init(dev)&&targets.init(dev),"Metal renderer");
    renderer.setShadowQuality(ShadowQuality::Off);
    renderer.lighting.fogDensity=0;
    renderer.lighting.sunDir=normalize(float3{-.35f,.7f,.85f});
    MeshBuilder shell,left,right;
    for(int i=0;i<24;i++){
        float x=(float(i)-11.5f)*.1f;
        shell.color(rgba(93,143,171)).box({x,0,0},{.099f,1.12f,.18f});
        for(float y:{-.54f,.54f})
            shell.color(rgba(195,215,220)).box({x,y,.04f},{.1f,.075f,.22f});
        if(i%3==1)for(float y:{-.42f,.42f})
            shell.color(rgba(39,59,80)).sphere({x,y,.088f},.036f);
    }
    for(int side:{-1,1}){
        auto& part=side<0?left:right;
        float x=.5f*side;
        part.color(rgba(39,49,61)).box({x,0,-.045f},{.63f,.55f,.08f});
        for(int i=-2;i<=2;++i)
            part.color(rgba(255,131,49)).cylinder({x+.105f*i,-.235f,.018f},.036f,.47f,12);
    }
    Material material;material.doubleSided=true;
    auto model=modelFromParts("plate",{{"shell",&shell,material,{}},{"left",&left,material,{}},{"right",&right,material,{}}});
    model->batching.allowGeometryPool=false;model->batching.autoLod=false;
    check(uploadModel(dev,*model,true),"Metal model upload");
    ObjectDeformationCache cache;
    auto zones=Json::parse(R"({"interiors":[{"node":"left","x":-0.5,"threshold":0.1},{"node":"right","x":0.5,"threshold":0.1}]})");
    const auto dent=std::make_shared<const DeformationShape>(readDeformation(Json::parse(R"({"points":[
        {"x":-0.5,"radius":0.95,"dy":0,"dz":-1,"strength":0.51},
        {"x":0.72,"y":0.5,"radius":0.43,"dy":-1,"strength":0.19}]})"),false));
    auto rules=Json::parse(R"({"types":{"plate":{"health":{"max":10},"view":{}}}})");
    rules.member("types").member("plate").member("view").set("deformation",zones);
    const auto map=Json::parse(R"({"size":[8,8],"players":[{"name":"A","team":1},{"name":"B","team":2}],
        "terrain":{"rows":["........","........","........","........","........","........","........","........"]},
        "entities":[{"type":"plate","owner":1,"pos":[2,2]}]})");
    Simulation sim(SimConfig{},std::make_unique<GameCore>());
    sim.setup(rules,map);
    Entity entity{};
    sim.world().each<Unit>([&](Entity e,Unit&){entity=e;});
    check(entity.valid(),"plate entity");
    std::array<std::vector<uint8_t>,3> frames;
    for(int n=0;n<3;n++){
        const auto* target=targets.acquire(n+1,width,height);
        check(target!=nullptr,"target");
        dev.beginFrame(width,height);
        Camera camera;camera.ortho=true;camera.orthoHalfHeightOverride=.88f;
        camera.distance=5;camera.pitch=.21f;camera.yaw=.18f;camera.target={0,0,0};
        renderer.beginScene(camera,width,height);
        ModelDraw draw;draw.model=model.get();
        if(n==1)check(setObjectDeformation(sim.world(),entity,*dent),"apply ECS points");
        if(n==2)clearObjectDeformation(sim.world(),entity);
        GameScene scene;
        sceneFromSim(sim,scene,1,0);
        const auto found=std::find_if(scene.objects.begin(),scene.objects.end(),
            [&](const SceneObject& item){return item.entity==entity;});
        check(found!=scene.objects.end(),"3D scene entity");
        cache.apply(dev,entity.packed(),n+1,1,found->deformation,zones,found->hp,draw);
        check(draw.vertexOverride.valid()==(n==1),"Metal vertex override");
        renderer.drawModel(draw);
        gfx::PassDesc pass;pass.colorTarget=target->color;pass.depthTarget=target->depth;
        renderer.render(pass);dev.endPass();
        check(renderer.modelError().empty(),"Model submission");
        check(dev.captureTexture(target->color,[&,n](int,int,std::vector<uint8_t> pixels){frames[n]=std::move(pixels);}),"capture");
        dev.endFrame();
        for(int poll=0;poll<120&&frames[n].empty();++poll){
            dev.beginFrame(width,height);dev.endFrame();std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        check(frames[n].size()==width*height*4,"Metal frame readback");
        if(const auto* root=std::getenv("AIVERSE_DEFORM_CAPTURE"))
            check(cameraWritePngRgba8(std::string(root)+"/plate-"+std::to_string(n)+".png",width,height,frames[n]),"capture output");
    }
    check(dev.waitForResourceIdle(),"Metal idle");
    cache.shutdown(dev);targets.shutdownAfterGpuIdle();renderer.shutdown();releaseModel(dev,*model);
    size_t changed=0;
    for(size_t i=0;i<frames[0].size();i+=4)changed+=frames[0][i]!=frames[1][i];
    check(changed>500&&frames[0]==frames[2],"Metal changed and restored image");
    std::printf("PASS Metal raster: %zu changed pixels and exact reset\n",changed);
}
void gpu(){
    auto device=gfx::createMetalDevice(nullptr);
    check(device&&device->supportsCompute(),"Metal unavailable");
    auto& dev=*device;
    auto pipeline=createPointDeformation(dev);
    if(!pipeline.valid())throw std::runtime_error(dev.lastError());
    std::vector<PointPush> points(1025,{{.2f,.1f,0},.8f,{0,-.0001f,.0002f}});
    points.push_back({{-.5f,0,0},1.f,{.1f,0,.4f}});
    std::vector<float4> data;
    for(int i=-34;i<=34;++i){
        data.push_back({float(i)*.05f,.1f,0,1});
        data.push_back({1,0,0,0});data.push_back({0,1,0,0});
    }
    auto storage=[&](size_t size,const void* initial){
        gfx::BufferDesc desc{};desc.type=gfx::BufferType::Storage;desc.size=size;desc.data=initial;
        return dev.createBuffer(desc);
    };
    const size_t size=data.size()*sizeof(float4);
    auto src=storage(size,data.data()),push=storage(points.size()*sizeof(PointPush),points.data()),dst=storage(size,nullptr);
    dev.beginFrame(16,16);
    bool sent=dispatchPointDeformation(dev,pipeline,src,push,dst,uint32_t(data.size()/3),uint32_t(points.size()));
    dev.endFrame();
    std::vector<float4> out(data.size());
    check(sent&&dev.waitForResourceIdle()&&dev.readBuffer(dst,out.data(),size),"GPU dispatch or readback");
    float error=0;
    for(size_t i=0;i<data.size();i+=3){
        float3 p{data[i].x,data[i].y,data[i].z},t{1,0,0},b{0,1,0};
        auto q=p+pointDisplacement(p,points,&t,&b);
        size_t k=i;
        for(auto expected:{q,t,b}){
            const auto v=out[k++];
            const float distance=length(expected-float3{v.x,v.y,v.z});
            check(std::isfinite(distance),"nonfinite GPU result");
            error=std::max(error,distance);
        }
    }
    dev.destroyBuffer(src);dev.destroyBuffer(push);dev.destroyBuffer(dst);dev.destroyCompute(pipeline);
    std::printf("Metal 1026 points, max position/tangent/bitangent error %.8f (limit 0.0001)\n",error);
    check(error<.0001f,"GPU mismatch");
    raster(dev);
}
#endif
}
int aiverseMain(int argc,char** argv){
    (void)argc;(void)argv;
    try{
#ifdef __APPLE__
        if(argc>1&&std::string(argv[1])=="--metal"){gpu();return 0;}
#endif
        simulation();collision(true,true,true);collision(true,true);collision(false,true);collision(true,false);collision(false,false);modelStream();return 0;
    }catch(const std::exception& e){std::fprintf(stderr,"FAIL %s\n",e.what());return 1;}
}
