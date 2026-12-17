#include "../PresentationAccess.h"
#include "engine/animation/EcsAnimationSystems.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>

// Host tests do not link the platform runtime, matching animation_graphs.
namespace aiverse::platform { bool readContentFile(const std::string&,std::string&){return false;} }
using namespace aiverse;
using namespace aiverse::render;
using namespace aiverse::lib::animation;
static void require(bool ok,const char* msg) {
    if (!ok) { std::fprintf(stderr,"animation ECS: %s\n",msg); std::exit(1); }
}
int main() {
    Model m; m.nodes.resize(1); m.nodes[0].name="root"; m.order={0};
    AnimClip clip; clip.name="Move"; clip.duration=1.f;
    AnimChannel c; c.node=0; c.times={0.f,1.f};
    c.values={0.f,0.f,0.f,2.f,0.f,0.f};
    clip.channels.push_back(c); m.clips.push_back(clip);
    const auto graph=AnimationGraph::compile(m,Json::parse(R"({
        "parameters":{"speed":1},
        "nodes":[{"id":"move","kind":"clip","clip":"Move","parameter":"speed"}],
        "output":"move"})"));
    World rts,fps;
    auto create=[&](World& w) {
        Entity e=w.create();
        auto& asset=w.add<AnimationAssetComponent>(e);
        asset.model=&m; asset.graph=graph;
        w.add<AnimationInputsComponent>(e);
        w.add<AnimationPlayerComponent>(e);
        w.add<AnimationPoseComponent>(e);
        w.add<AnimationBudgetComponent>(e);
        w.add<AnimationDiagnosticsComponent>(e);
        return e;
    };
    Entity a=create(rts),b=create(fps);
    rts.add<AnimationMontageSlotsComponent>(a);
    rts.add<AnimationGraphNotifiesComponent>(a);
    rts.add<AnimationRecoveryComponent>(a);
    rts.add<AnimationPhaseSeedComponent>(a);
    rts.add<AnimationFacialControlComponent>(a);
    rts.add<AnimationPhysicalPoseComponent>(a);
    WorldAccessAudit audit;
    rts.setAccessAudit(&audit);
    stepAnimationPresentation(rts,.25f);
    rts.setAccessAudit(nullptr);
    require(exactPresentationAccess(animationPresentationAccess(), audit), "exact animation pool access");
    auto missing = animationPresentationAccess();
    missing.writes.pop_back();
    require(!exactPresentationAccess(missing, audit), "undeclared prepared write is observable");
    stepAnimationPresentation(fps,.5f);
    require(rts.get<AnimationPoseComponent>(a).valid,"RTS pose");
    require(fps.get<AnimationPoseComponent>(b).valid,"FPS pose");
    require(std::abs(rts.get<AnimationPoseComponent>(a).local[0].t.x-.5f)<.001f,"RTS time");
    require(std::abs(fps.get<AnimationPoseComponent>(b).local[0].t.x-1.f)<.001f,"FPS time");
    rts.get<AnimationBudgetComponent>(a).interval=.2f;
    stepAnimationPresentation(rts,.1f);
    require(rts.get<AnimationDiagnosticsComponent>(a).evaluations==1,"throttled");
    stepAnimationPresentation(rts,.1f);
    require(rts.get<AnimationDiagnosticsComponent>(a).evaluations==2,"updated");
    require(std::abs(rts.get<AnimationPoseComponent>(a).local[0].t.x-.9f)<.001f,"LOD clock");
    rts.get<AnimationInputsComponent>(a).overrides.set("speed",0.f);
    stepAnimationPresentation(rts,.2f);
    require(std::abs(rts.get<AnimationPoseComponent>(a).local[0].t.x-.9f)<.001f,"parameter");
    rts.get<AnimationInputsComponent>(a).overrides.values.clear();
    rts.get<AnimationPlayerComponent>(a).restart=true;
    stepAnimationPresentation(rts,.1f);
    require(std::abs(rts.get<AnimationPoseComponent>(a).local[0].t.x-.2f)<.001f,"restart");
    fps.get<AnimationAssetComponent>(b).graph.reset();
    stepAnimationPresentation(fps,.1f);
    require(!fps.get<AnimationPoseComponent>(b).valid,"invalidated");
    require(!fps.get<AnimationDiagnosticsComponent>(b).healthy,"diagnostic");
    const auto nested=AnimationGraph::compile(m,Json::parse(R"({
        "graphs":{"walk":{"nodes":[{"id":"move","kind":"clip","clip":"Move"}],"output":"move"}},
        "nodes":[{"id":"body","kind":"subgraph","graph":"walk"}],"output":"body"})"));
    audit.clear();
    rts.setAccessAudit(&audit);
    const auto rebound=rebindAnimationPresentationGraph(rts,a,m,nested);
    rts.setAccessAudit(nullptr);
    require(rebound.replaced && exactPresentationAccess(animationRebindAccess(),audit),"exact graph rebind access");
    for (bool cow : {false,true}) {
        World source;
        const Entity entity=create(source);
        source.get<AnimationAssetComponent>(entity).graph=nested;
        stepAnimationPresentation(source,.1f);
        source.enableCowSnapshots(cow);
        World staged=source;
        stepAnimationPresentation(staged,.2f);
        auto& old=*source.get<AnimationPlayerComponent>(entity).instance;
        auto& fresh=*staged.get<AnimationPlayerComponent>(entity).instance;
        auto* child=AnimationGraphInstance::child(old,"body");
        auto* next=AnimationGraphInstance::child(fresh,"body");
        require(child && next && child!=next && old.graph()==fresh.graph(),"share only immutable graph");
        require(std::abs(child->stateTime()-.1f)<.001f && std::abs(next->stateTime()-.3f)<.001f,
                "nested clocks detached");
        stepAnimationPresentation(source,.1f);
        require(std::abs(source.get<AnimationPoseComponent>(entity).local[0].t.x-.4f)<.001f,
                "independent source pose");
        require(std::abs(staged.get<AnimationPoseComponent>(entity).local[0].t.x-.6f)<.001f,
                "independent staged pose");
    }
    std::puts("animation ECS presentation OK");
}
