#include "DeformationMesh.h"
#include "engine/game/DeformationMotion.h"
#include "DeformationProjection.h"
#include "ModelPlacement.h"
#include "engine/game/GameCore.h"
#include "engine/game/Components.h"
#include "engine/sim/CommonComponents.h"
#include "engine/core/SceneRows.h"
#include <map>

namespace aiverse::game {
namespace {
using namespace render;
using namespace physics;
struct Source {
    std::unique_ptr<Model> model;
    mat4 local;
    Json recipe;
    DeformationShape defaults;
    bool dynamic=false;
    float mass=1,inertia=1,gravity=0;
    int impactLimit=kDefaultMeshImpactLimit;
    MeshImpactPolicy impactPolicy=MeshImpactPolicy::Hold;
    float width=0,height=0,ax=.5f,ay=1;
};
struct Instance {
    BodyHandle handle=kNoBody;
    std::shared_ptr<const DeformationShape> controls;
    int type=-1;
    float hp=-1,yaw=0;
    b3Vec3 position{};
    Entity entity;
    bool dynamic=false,seen=false;
};
float f(Real v){return float(v.toDouble());}

// Reuse the renderer's original-space point field, triangle ordering and interior gates.
// GPU-TWIN: exempt — native topology packing for Box3D; the point kernel has its own twin.
bool bake(const Source& src,const DeformationShape& shape,float hp,bool authored,BodyDesc& out){
    out.shape=ShapeKind::Mesh;
    out.motion=src.dynamic?Motion::Dynamic:Motion::Static;
    out.meshMass=src.mass;
    out.meshInertia=src.inertia;
    out.gravityScale=src.gravity;
    out.restitution=float(src.recipe["box3dRestitution"].toDouble(0));
    out.exactMesh=true;
    out.meshImpactLimit=src.impactLimit;
    out.meshImpactPolicy=src.impactPolicy;
    out.meshCCD=src.recipe.getBool("box3dMeshCCD",false);
    out.meshPairs=src.recipe.getBool("box3dMeshPairs",true);
    if(!src.model){
        if(!shape.valid(true))return false;
        auto grid=authored?std::make_shared<const SpriteDeformation>(makeSpriteDeformation(src.recipe))
                          :bakeSpriteOverride(shape);
        if(!grid){
            Json flat=Json::object();
            flat.set("columns",Json::number(int64_t(shape.columns)));
            flat.set("rows",Json::number(int64_t(shape.rows)));
            flat.set("strength",Json::number(int64_t(0)));
            grid=std::make_shared<const SpriteDeformation>(makeSpriteDeformation(flat));
        }
        for(const auto& p:grid->points){
            const auto amount=grid->amount(hp);
            out.vertices.push_back({(p.uv.x+p.offset.x*amount-src.ax)*src.width,
                                    (src.ay-p.uv.y-p.offset.y*amount)*src.height,0});
        }
        grid->triangles([&](int a,int b,int c){out.indices.insert(out.indices.end(),{a,c,b});});
        return true;
    }
    const auto& m=*src.model;
    const auto pushes=deformationPushes(shape,hp);
    std::vector<uint8_t> visible,closed;
    std::vector<bool> interior;
    deformationVisibility(m,src.recipe,pushes,visible,closed,interior);
    for(size_t n=0;n<m.nodes.size();++n){
        const auto& node=m.nodes[n];
        if(!visible[n]||node.mesh<0)continue;
        if(node.skin>=0||size_t(node.mesh)>=m.meshes.size()||n>=m.bindWorld.size())return false;
        const auto transform=src.local*m.bindWorld[n];
        for(const auto& prim:m.meshes[node.mesh].primitives){
            const size_t end=size_t(prim.firstVertex)+prim.vertexCount;
            const size_t stop=size_t(prim.firstIndex)+prim.indexCount;
            if(end>m.vertices.size()||stop>m.indices.size()||prim.indexCount%3||
               out.vertices.size()+prim.vertexCount>65536||out.indices.size()+prim.indexCount>393216)return false;
            const auto start=out.vertices.size();
            for(size_t v=prim.firstVertex;v<end;++v){
                auto p=m.vertices[v].pos;
                if(!interior[node.mesh])p=p+pointDisplacement(p,pushes);
                p=transform.transformPoint(p);
                out.vertices.push_back({p.x,p.y,p.z});
            }
            for(size_t i=prim.firstIndex;i<stop;++i){
                const auto v=m.indices[i];
                if(v<prim.firstVertex||v>=end)return false;
                out.indices.push_back(int32_t(start+v-prim.firstVertex));
            }
        }
    }
    return !out.indices.empty();
}
} // namespace

struct DeformationMeshes::State {
    std::map<int,Source> sources;
    // Presentation rows keyed by packed entity, traversed in key order like the previous ordered map.
    view::OrderedSceneRows<Instance> instances;
    std::shared_ptr<physics::Scene> scene;
    bool ownsStep=false;
    void clear(){
        for(auto [key,instance]:instances)scene->destroy(instance.handle);
        instances.clear();
    }
    ~State(){clear();}
};
physics::BodyHandle DeformationMeshes::body(Entity e)const{
    const auto it=state->instances.find(e.packed());
    return it==state->instances.end()?physics::kNoBody:it->second.handle;
}

static Vec3 toSim(b3Vec3 v){
    return {realFromDouble(v.x),realFromDouble(v.y),realFromDouble(v.z)};
}
static b3Vec3 toPhysics(Vec3 v){return {f(v.x),f(v.y),f(v.z)};}

void publishDeformationMotion(Simulation& sim){
    auto& w=sim.world();
    auto* host=w.resource<DeformationMeshes>();
    if(!host||!sim.canUseSingleAuthorityPhysics())return;
    auto& scene=*host->scene;
    for(auto [key,entry]:host->state->instances){
        const auto h=entry.handle;
        const auto e=entry.entity;
        if(!entry.dynamic||!scene.valid(h)||!w.alive(e))continue;
        auto* tr=w.tryGet<Transform>(e);
        auto* unit=w.tryGet<Unit>(e);
        if(!tr||!unit||unit->type!=entry.type)continue;
        auto* motion=w.tryGet<DeformationMotion>(e);
        if(!motion)motion=&w.add<DeformationMotion>(e);
        const auto q=scene.rotation(h);
        motion->rotation=toSim(q.v);motion->scalar=realFromDouble(q.s);
        motion->linear=toSim(scene.linearVelocity(h));
        motion->angular=toSim(scene.angularVelocity(h));
        motion->asleep=!scene.awake(h);
        tr->pos=toSim(scene.position(h));
        entry.position=toPhysics(tr->pos);
        auto facing=b3RotateVector(q,{1,0,0});
        facing.y=0;
        if(b3Length(facing)>1e-5f)unit->facing=toSim(b3Normalize(facing));
    }
}

static void syncMeshes(Simulation& sim,bool advance){
    auto& w=sim.world();
    auto& host=*w.resource<DeformationMeshes>();
    auto& state=*host.state;
    auto& scene=*host.scene;
    host.error.clear();
    if(!sim.canUseSingleAuthorityPhysics()){state.clear();return;}
    const auto* rules=gameRules(w);
    if(!rules){state.clear();return;}
    state.instances.each([](Instance& entry){entry.seen=false;});
    w.eachExistingConst<Unit>([&](Entity e,const Unit& u){
        const auto found=state.sources.find(u.type);
        if((found==state.sources.end()||!found->second.dynamic)&&w.has<DeformationMotion>(e))
            w.remove<DeformationMotion>(e);
        if(found==state.sources.end()||(u.flags&kUnitOffMap))return;
        const auto* tr=w.tryGetConst<Transform>(e);
        if(!tr)return;
        const auto& src=found->second;
        auto& entry=state.instances[e.packed()];
        if(entry.type>=0&&entry.type!=u.type){
            scene.destroy(entry.handle);
            entry=Instance{};
        }
        entry.entity=e;
        entry.dynamic=src.dynamic;
        entry.seen=true;
        const auto* override=w.tryGetConst<ObjectDeformation>(e);
        auto controls=override?override->shape:nullptr;
        const auto& shape=controls?*controls:src.defaults;
        const auto maxHp=rules->types[u.type].maxHp;
        const float hp=shape.byHealth&&maxHp>Real{}?std::clamp(f(u.hp/maxHp),0.f,1.f):1.f;
        const b3Vec3 position{f(tr->pos.x),f(tr->pos.y),f(tr->pos.z)};
        const float yaw=std::atan2(-f(u.facing.z),f(u.facing.x));
        const auto rot=b3MakeQuatFromAxisAngle({0,1,0},yaw);
        const bool live=scene.valid(entry.handle);
        if(!live||entry.type!=u.type||entry.controls!=controls||entry.hp!=hp){
            physics::BodyDesc d;
            d.position=position;d.rotation=rot;d.userData=e.index;
            const auto* saved=src.dynamic&&!live?w.tryGetConst<DeformationMotion>(e):nullptr;
            if(saved){
                d.rotation={toPhysics(saved->rotation),f(saved->scalar)};
                d.linearVelocity=toPhysics(saved->linear);
                d.angularVelocity=toPhysics(saved->angular);
            }
            if(!bake(src,shape,hp,!controls,d)||
               (live?!scene.replaceMesh(entry.handle,d.vertices,d.indices):
                       (entry.handle=scene.create(d))==physics::kNoBody)){
                host.error="Box3D rejected deformation for entity "+std::to_string(e.index);
                return;
            }
            entry.controls=controls;entry.hp=hp;entry.type=u.type;
            if(saved&&saved->asleep)scene.setAwake(entry.handle,false);
            ++host.rebuilds;
        }
        if(src.dynamic&&scene.meshImpactLimit(entry.handle)){
            const auto* motion=w.tryGetConst<DeformationMotion>(e);
            int limit=motion&&motion->meshImpactLimitOverride?motion->meshImpactLimitOverride:src.impactLimit;
            auto policy=motion&&motion->meshImpactPolicyOverride!=MeshImpactPolicy::None?
                motion->meshImpactPolicyOverride:src.impactPolicy;
            if(!validMeshImpactPolicy(policy)||!scene.setMeshImpactLimit(entry.handle,limit)||
               !scene.setMeshImpactPolicy(entry.handle,policy)){
                host.error="Invalid mesh impact limit or policy for entity "+std::to_string(e.index);
                return;
            }
        }
        if(live&&(position.x!=entry.position.x||position.y!=entry.position.y||
                  position.z!=entry.position.z||(!src.dynamic&&yaw!=entry.yaw))){
            if(!scene.setTransform(entry.handle,position,src.dynamic?scene.rotation(entry.handle):rot)){host.error="Invalid mesh transform";return;}
        }
        entry.position=position;entry.yaw=yaw;
    });
    for(auto it=state.instances.begin();it!=state.instances.end();){
        if(it->second.seen){++it;continue;}
        scene.destroy(it->second.handle);
        it=state.instances.erase(it);
    }
    if(advance&&state.ownsStep)scene.step();
    if(!advance||state.ownsStep)publishDeformationMotion(sim);
}

bool installDeformationMeshes(Simulation& sim,const render::FileReader& read,
                              std::shared_ptr<physics::Scene> existing){
    auto& w=sim.world();
    const auto* rules=gameRules(w);
    if(!rules||!sim.canUseSingleAuthorityPhysics()||
       w.resourceConst<DeformationMeshes>())return false;
    auto state=std::make_shared<DeformationMeshes::State>();
    for(size_t i=0;i<rules->types.size();++i){
        const auto& type=rules->types[i];
        const auto& v=type.view;
        const auto& sp=v["sprite"];
        const auto& recipe=(sp.isObject()?sp:v)["deformation"];
        if(!recipe.getBool("box3dMesh")||!recipe.getBool("collision",true))continue;
        auto& src=state->sources[int(i)];
        src.recipe=recipe;
        src.dynamic=dynamicDeformationMesh(recipe);
        src.impactPolicy=readMeshImpactPolicy(recipe,"box3dMeshImpactPolicy");
        if(!validMeshImpactPolicy(src.impactPolicy))
            throw std::invalid_argument("box3dMeshImpactPolicy must be hold, stop or continue");
        src.impactLimit=readMeshImpactLimit(recipe,"box3dMeshImpactLimit");
        if(!src.impactLimit)throw std::invalid_argument("box3dMeshImpactLimit must be an integer from 1 to 256");
        if(src.dynamic){
            src.mass=float(recipe["box3dMass"].toDouble(1));
            src.inertia=float(recipe["box3dInertia"].toDouble(1));
            src.gravity=float(recipe["box3dGravity"].toDouble(0));
            if(!(src.mass>=.001f&&src.mass<=1e6f&&src.inertia>=.001f&&src.inertia<=1e6f&&
                 src.gravity>=-100&&src.gravity<=100))
                throw std::invalid_argument("Invalid dynamic mesh mass, inertia or gravity scale");
        }
        src.defaults=readDeformation(recipe,sp.isObject());
        if(sp.isObject()){
            const float scale=float(sp["scale"].toDouble(1));
            src.width=scale*float(sp["size"][0].toDouble(0));
            src.height=scale*float(sp["size"][1].toDouble(0));
            src.ax=float(sp["anchor"][0].toDouble(.5));src.ay=float(sp["anchor"][1].toDouble(1));
            if(sp.has("pixelsPerCell")||!(src.width>0&&src.height>0)||sp.getStr("mode")=="ground")
                throw std::invalid_argument("Box3D sprite requires [width,height] and a non-ground mode");
            (void)render::makeSpriteDeformation(recipe);
        }else{
            const float scale=float(v["scale"].toDouble(1));
            if(!read||v.getStr("model").empty()||!(scale>0)||
               !(src.model=render::loadModel(v.getStr("model"),read)))
                throw std::invalid_argument("Box3D deformation requires a readable rigid model and positive scale");
            src.local=render::mat4::scale({scale,scale,scale})*modelPlacement(type,v,*src.model,false);
        }
    }
    if(state->sources.empty())return false;
    state->ownsStep=!existing;
    physics::SceneConfig config;config.tickRate=int(sim.config().tickRate);
    state->scene=existing?std::move(existing):std::make_shared<physics::Scene>(config);
    auto& host=w.setResource<DeformationMeshes>();
    host.scene=state->scene;host.state=state;
    syncMeshes(sim,false);
    if(!host.error.empty())throw std::runtime_error(host.error);
    sim.addStateRestoredHook([](Simulation& s){
        s.world().resource<DeformationMeshes>()->state->clear();
        syncMeshes(s,false);
    });
    sim.addSystem(SystemAccess::named("physics.deformed-mesh").read<ObjectDeformation>().write<Unit,Transform,DeformationMotion>().changesStructure()
        .readResource<RulesConfig>().writeResource<DeformationMeshes>(),[](Simulation& s){syncMeshes(s,true);});
    return true;
}
} // namespace aiverse::game
