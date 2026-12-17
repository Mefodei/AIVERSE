// First executable native SpectraFX contract checks: presentation-only,
// no RHI device, editor, network, or GPU requirements.
#include "apps/client/ClientFxEvents.h"
#include "apps/client/NoticeEvents.h"
#include "engine/fx/SpectraFxGraphCollector.h"
#include "engine/fx/SpectraSceneCollision.h"
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>
#include "engine/fx/SpectraFxGpuRoutes.h"
#include "engine/fx/SpectraFxView.h"
#include "engine/fx/SpectraFxCueInbox.h"
#include "engine/fx/SpectraFxSignificance.h"
#include "engine/fx/SpectraFxAccelerationFields.h"
#include "engine/fx/SpectraFxGpuLod.h"
#include "engine/fx/SpectraFxGpuBudgetGovernor.h"
#include "engine/fx/SpectraFxGpuEmitterLibrary.h"
#include "engine/fx/SpectraGpuCueBridge.h"

using namespace aiverse;
using namespace aiverse::fx;

namespace {
int failures=0;
void expect(bool value,const char* test) {
    if(!value) {
        std::fprintf(stderr,"FAILED SpectraFX contract: %s\n",test);
        ++failures;
    }
}
class FxEventsFixture final {
public:
    Entity source{};
    std::string name() const { return "fx-events"; }
    void setup(Simulation& sim,const Json&,const Json&) {
        source=sim.world().create();
        sim.world().add<game::Unit>(source).type=37;
        sim.addSystem(SystemAccess::named("emit").hasOrderedEffects(),[this](Simulation& frame){
            SimEvent e;
            e.a=source;e.player=1;e.type=game::kEvAttackReleased;
            frame.emit(e);
            e.player=2;e.type=game::kEvMessage;
            frame.emit(e);
        });
    }
    void applyCommand(Simulation&,const Command&) {}
    void hashState(Simulation&,Hasher&) {}
    int result(Simulation&) {return 0;}
};

void checkCollectors(){
    auto fixture=std::make_unique<FxEventsFixture>();
    auto* gameFixture=fixture.get();
    ParticleSystem particles;
    SpectraGraphAssets assets(particles,{});
    SpectraFxGraphPlayback graph(particles,assets);
    SpectraFxCueBridge bridge;
    SpectraFxCommandQueue commands;
    bridge.bind(7,{"smoke"});
    Simulation sim(SimConfig{},std::move(fixture));
    sim.setup(Json::object(),Json::object());
    sim.setAccessAudit(true);
    const auto first=sim.systemCount();
    auto entity=std::make_shared<client::EntityEventInbox>();
    entity->active=true;
    auto gpu=std::make_shared<client::GpuEventInbox>();
    gpu->active=true;gpu->viewer=1;
    gpu->permitted={game::kEvAttackReleased,game::kEvMessage};
    client::collectEntityFxEvents(sim,entity);
    client::collectGpuFxEvents(sim,gpu);
    auto notices=client::collectNoticeEvents(sim,false);
    auto translate=[](const SimEvent& event,SpectraFxCue& out){
        out.id=7;
        return event.type==game::kEvAttackReleased;
    };
    installSpectraFxCollector(sim,bridge,commands,translate);
    installSpectraFxGraphCollector(sim,graph,translate);
    expect(sim.systemCount()==first+5,"five FX and notice collectors");
    for(size_t i=first;i<sim.systemCount();++i){
        const auto& a=sim.systemAccess(i);
        expect(sim.systemDeclared(i)&&a.stageName=="presentation.collect"&&a.orderedSideEffects&&
               a.writes.empty()&&a.resourceWrites.empty()&&a.resourceReads.empty()&&!a.structural,
               "ordered collectors do not mutate simulation");
        expect(i==first ? a.reads.size()==1&&a.mayRead(accessId<game::Unit>()) : a.reads.empty(),
               "only entity effects read unit type");
    }
    sim.step();
    expect(sim.accessViolations().empty(),"collector access audit");
    expect(entity->pending.size()==1&&entity->pending.front().unitType==37&&
           entity->pending.front().type==game::kEvAttack,"release uses the source type");
    expect(gpu->pending.size()==1&&notices->drain().size()==1,"viewer and notice filters");
    expect(commands.pending()==1&&graph.stats().received==1,"queue and graph translation");
    const auto old=gameFixture->source;
    sim.world().destroy(old);
    const auto fresh=sim.world().create();
    sim.world().add<game::Unit>(fresh).type=41;
    SimEvent mirrored;mirrored.type=game::kEvAttackReleased;mirrored.a=old;mirrored.player=1;
    WorldAccessAudit mirror;
    sim.world().setAccessAudit(&mirror);
    sim.present({mirrored});
    sim.world().setAccessAudit(nullptr);
    expect(entity->pending.size()==2&&entity->pending.back().unitType==-1,"stale mirror generation");
    expect(mirror.components.empty()&&mirror.resources.empty()&&!mirror.structural,"read-only mirror");
    entity.reset();gpu.reset();notices.reset();
    sim.step();
    expect(sim.accessViolations().empty()&&commands.pending()==3,"expired client owners ignored");
}

void checkSourceSlots(){
    view::SceneSlotRows<int,size_t> bindings;
    const auto full=~uint64_t{0};
    bindings[{full,2}]=21;
    bindings[{full,1}]=19;
    bindings[{0,1}]=17;
    expect(bindings.size()==3&&bindings.begin()->first.first==0,"full-width source and ordered slots");
    const auto retired=bindings.find({full,1}).entity();
    bindings.erase({full,1});
    bindings[{full,1}]=23;
    expect(bindings.find({full,1}).entity()!=retired&&bindings.at({full,2})==21&&bindings.at({0,1})==17,
           "slot reuse keeps independent sources");
    bindings.clear();
    expect(bindings.empty(),"slot reset");
}

void checkProviders(){
    SceneCollisionRegistry registry;
    const auto plane=[](const SceneCollisionQuery&,SceneCollisionHit& hit){
        hit.fraction=.5f;hit.normal={0,1,0};return true;
    };
    for(size_t i=SceneCollisionRegistry::kMaxProviders;i>0;--i)expect(registry.bind(i,plane),"provider slot");
    expect(!registry.bind(99,plane)&&registry.bind(2,plane),"capacity and replacement");
    SceneCollisionStats stats;
    SceneCollisionHit hit;
    expect(registry.sweep({},hit,stats)&&hit.provider==1,"provider tie order");
    expect(registry.unbind(1)&&!registry.unbind(1)&&registry.bind(99,plane)&&
           registry.sweep({},hit,stats)&&hit.provider==2,"ordered provider reuse");
}
} // namespace

int main() {
    checkCollectors();
    checkProviders();
    checkSourceSlots();
    std::string error;
    SpectraFxHybridEmitter::Config emitter;
    expect(SpectraFxGpuEmitterAsset::readText(
        R"JSON({"version":1,"cpuEffect":"smoke","preference":"auto",
                 "particles":128,"allowCpuFallback":true,
                 "appearance":{"additive":true},
                 "spawn":{"burst":8,"rate":20,"life":0.5}})JSON",
        emitter,&error), "valid authored GPU emitter");
    expect(emitter.backend.particles==128,"GPU capacity parsed");
    expect(emitter.appearance.additive,"additive flag parsed");
    expect(!SpectraFxGpuEmitterAsset::readText(
        R"JSON({"version":1,"cpuEffect":"smoke","particles":128,
                 "gpuSortAlpha":true,"gpuIndirectCompaction":true})JSON",
        emitter,&error), "sorting and compaction mutually exclusive");


    // The authored crystal shape is independent of CPU/GPU simulation and
    // uses the same normalized MACRO solid; malformed edits are transactional.
    {
        using Shape=SpectraFxGpuBillboardRenderer::Shape;
        SpectraFxHybridEmitter::Config crystal;
        expect(emitter.appearance.shape==Shape::Billboard,"legacy shape remains billboard");
        expect(SpectraFxGpuEmitterAsset::readText(
            R"JSON({"version":1,"particles":128,"appearance":{"shape":"snowflake","radius":0.001,"crystalThicknessRatio":0.08,"crystalNormal":[0,1,1]}})JSON",crystal,&error),
            "snowflake emitter accepts metric radius and orientation");
        expect(crystal.appearance.shape==Shape::Snowflake&&crystal.appearance.radius==.001f&&
            crystal.appearance.crystalThicknessRatio==.08f&&crystal.appearance.crystalNormal.y==1.f,"crystal fields parsed");
        for(const auto* invalid:{
            R"({"version":1,"particles":128,"appearance":{"shape":"unknown"}})",
            R"({"version":1,"particles":128,"appearance":{"shape":9}})",
            R"({"version":1,"particles":128,"appearance":{"shape":"hexCrystal","crystalThicknessRatio":0}})",
            R"({"version":1,"particles":128,"appearance":{"shape":"hexCrystal","crystalThicknessRatio":1.1}})",
            R"({"version":1,"particles":128,"appearance":{"shape":"hexCrystal","crystalNormal":[0,0,0]}})"})
            expect(!SpectraFxGpuEmitterAsset::readText(invalid,crystal,&error)&&
                crystal.appearance.shape==Shape::Snowflake,"invalid crystal asset retains previous config");
        auto a=crystal.appearance;a.shape=static_cast<Shape>(7);
        expect(!SpectraFxGpuBillboardRenderer::validAppearance(a),"invalid native shape rejected");
        a=crystal.appearance;a.crystalNormal={0,0,0};
        expect(!SpectraFxGpuBillboardRenderer::validAppearance(a),"degenerate native crystal orientation rejected");
        expect(gpu_render_shaders::kCrystalParticleFS.find("macroCrystalShapeHit")!=std::string::npos&&
               gpu_render_shaders::kCrystalParticleFS.find("gl_FragDepth=s.depth")!=std::string::npos&&
               gpu_render_shaders::kCrystalParticleMetal.find("[[depth(any)]]")!=std::string::npos,
               "shared normalized ray kernel and native resolved depth output");
        expect(gpu_render_shaders::kCrystalParticleFS.find("if(!(detail>0.0))return o;")!=std::string::npos,
               "unresolved crystal skips analytical intersection");
    }

    // Birth IDs are exact across the entire uint32 range, not float-cast
    // slot IDs. A zero ID marks dormant particles. The hash is independent
    // of camera, draw order and normalized lifetime.
    {
        using R=SpectraFxGpuBillboardRenderer;
        for(uint32_t id:{0u,1u,255u,256u,65535u,65536u,16777217u,0xdeadbeefu,0xffffffffu})
            expect(unpackCrystalIdentity(packCrystalIdentity(id))==id,"exact RGBA8 birth ID round trip");
        uint32_t serial=0;
        expect(nextCrystalIdentity(serial)==1u&&nextCrystalIdentity(serial)==2u,"new birth increments identity");
        serial=0xffffffffu;
        expect(nextCrystalIdentity(serial)==1u,"birth serial reserves zero on wrap");
        const auto r=crystalIdentityRandom(123u,42u,3u);
        expect(r>=0.f&&r<=1.f&&r==crystalIdentityRandom(123u,42u,3u)&&
               r!=crystalIdentityRandom(124u,42u,3u)&&r!=crystalIdentityRandom(123u,43u,3u),
               "birth/salt variation is deterministic and independent");
        SpectraFxHybridEmitter::Config cfg;
        expect(SpectraFxGpuEmitterAsset::readText(
            R"({"version":1,"particles":128,"appearance":{"shape":"snowflake","crystalVariation":0.8,"crystalTumbleTurns":2.5,"crystalEdgeAA":true,"crystalSeed":16777215}})",cfg,&error),
            "animated crystal fields parsed");
        expect(R::requiresCrystalIdentity(cfg.appearance)&&cfg.appearance.crystalVariation==.8f&&
               cfg.appearance.crystalTumbleTurns==2.5f&&cfg.appearance.crystalEdgeAA&&
               cfg.appearance.crystalSeed==16777215u,"animated crystal config and opt-in allocation");
        for(const auto* invalid:{
            R"({"version":1,"particles":128,"appearance":{"shape":"snowflake","crystalVariation":1.1}})",
            R"({"version":1,"particles":128,"appearance":{"shape":"snowflake","crystalTumbleTurns":-1}})",
            R"({"version":1,"particles":128,"appearance":{"shape":"snowflake","crystalTumbleTurns":9}})",
            R"({"version":1,"particles":128,"appearance":{"shape":"snowflake","crystalSeed":16777216}})",
            R"({"version":1,"particles":128,"appearance":{"shape":"snowflake","crystalEdgeAA":1}})"})
            expect(!SpectraFxGpuEmitterAsset::readText(invalid,cfg,&error)&&
                   cfg.appearance.crystalSeed==16777215u,"invalid animated crystal preserves config");
        auto a=cfg.appearance;a.shape=R::Shape::Billboard;
        expect(!R::requiresCrystalIdentity(a),"legacy billboard requires no identity texture");
        a.shape=R::Shape::Snowflake;a.crystalVariation=0.f;a.crystalTumbleTurns=0.f;
        expect(!R::requiresCrystalIdentity(a),"fixed crystal with AA requires no identity texture");
        expect(std::string(gpu_render_shaders::kCrystalParticleVS).find("crystalBirthId(texelFetch(tex2,address,0))")!=std::string::npos&&
               gpu_render_shaders::kCrystalParticleMetal.find("crystalBirthId(tex2.read(address))")!=std::string::npos&&
               gpu_render_shaders::kCrystalParticleFS.find("int taps=edgeAA?4:1;")!=std::string::npos,
               "birth identity fetched by remapped address; bounded optional AA");
    }

    // Cached GPU emitter assets are served without file IO on every Play;
    // only an explicit invalidate re-reads (and bumps the revision only
    // when the authored bytes changed).
    {
        int reads=0;
        std::string assetText=R"JSON({"version":1,"cpuEffect":"smoke","particles":64})JSON";
        SpectraFxGpuEmitterLibrary library([&](const std::string& path,std::string& text) {
            if(path!="fx/gpu/spark.gpu.json") return false;
            ++reads;text=assetText;return true;
        });
        const auto first=library.load("spark");
        expect(first.valid && first.reloaded && reads==1,"library loads asset once");
        for(int i=0;i<100;++i) library.load("spark");
        expect(reads==1,"cached library load performs no file IO");
        library.invalidate("spark");
        const auto same=library.load("spark");
        expect(reads==2 && same.valid && !same.reloaded && same.revision==first.revision,
               "invalidate re-reads; unchanged bytes keep revision");
        library.load("spark");
        expect(reads==2,"revalidated asset is cached again");
        assetText=R"JSON({"version":1,"cpuEffect":"smoke","particles":128})JSON";
        library.load("spark");
        expect(reads==2 && library.find("spark")->config.backend.particles==64,
               "edited file is not picked up without invalidate");
        library.invalidateAll();
        const auto edited=library.load("spark");
        expect(reads==3 && edited.reloaded && edited.revision==first.revision+1 &&
               library.find("spark")->config.backend.particles==128,
               "invalidateAll reloads edited asset with a new revision");
        assetText="{broken";
        library.invalidate("spark");
        const auto broken=library.load("spark");
        library.load("spark");
        expect(broken.valid && broken.fallback && reads==4,
               "failed reload keeps last known-good asset without retry storm");
    }

    SpectraFxGpuRouteAsset::Routes routes;
    std::optional<FxQuality> sceneQuality;
    SpectraFxGpuBudgetGovernor::Config budget;
    SpectraFxSignificance::Config authoredPriority;
    authoredPriority.enabled=true;
    expect(SpectraFxGpuRouteAsset::readText(
        R"JSON({"version":1,"sceneQuality":"low",
                 "gpuFrameBudgetMs":12,"minGpuSpawnScale":0.25,
                 "routes":[{"eventType":7,"asset":"smoke",
                            "sharedPool":"fire","sharedPoolCapacity":1024}]})JSON",
        routes,&error,&budget,&sceneQuality,&authoredPriority), "valid project routes");
    expect(routes.count(7)==1 && routes.at(7).playback.sharedPool=="fire",
           "route pool resolved");
    expect(sceneQuality && *sceneQuality==FxQuality::Low,
           "scene quality parsed");
    expect(budget.targetFrameMs==12.0f,"GPU budget parsed");
    expect(!authoredPriority.enabled,"legacy route asset defaults to FIFO");
    expect(SpectraFxGpuRouteAsset::readText(
        R"JSON({"version":1,"cuePriority":{"nearDistance":8,
                "farDistance":150,"targetRadiusPixels":32},
                "routes":[{"eventType":9,"asset":"spark","importance":5.5}]})JSON",
        routes,&error,nullptr,nullptr,&authoredPriority),
        "authored cue ranking parsed");
    expect(authoredPriority.enabled && authoredPriority.nearDistance==8 &&
           routes.at(9).importance==5.5f,
           "camera priority and per-event importance loaded");
    const auto preserved=routes;
    const auto previousImportance=authoredPriority;
    expect(!SpectraFxGpuRouteAsset::readText(
        R"JSON({"version":1,"routes":[{"eventType":7,"asset":"smoke"},
                  {"eventType":7,"asset":"smoke2"}]})JSON",
        routes,&error), "duplicate cue rejected");
    expect(routes.size()==preserved.size() && routes.count(9)==1,
           "failed route edit preserves old map");
    expect(!SpectraFxGpuRouteAsset::readText(
        R"JSON({"version":1,"cuePriority":{"nearDistance":200,
                "farDistance":10},"routes":[]})JSON",
        routes,&error,nullptr,nullptr,&authoredPriority) &&
        authoredPriority.nearDistance==previousImportance.nearDistance,
        "invalid cue policy rejected without changing previous config");
    expect(!SpectraFxGpuRouteAsset::readText(
        R"JSON({"version":1,"routes":[{"eventType":1,"asset":"smoke",
                 "ownPlayerOnly":false}]})JSON",routes,&error),
           "invisible/unauthorized routes rejected");

    SpectraFxCueInbox inbox(2);
    const auto epoch=inbox.epoch();
    SpectraFxCue play{};
    play.id=7; play.key=5;
    expect(inbox.submit(play,true,epoch),"enqueue keyed play");
    SpectraFxCue move=play;
    move.action=SpectraFxCue::Action::Move;
    move.position={1,2,3};
    expect(inbox.submit(move,true,epoch),"enqueue move");
    move.position={4,5,6};
    expect(inbox.submit(move,true,epoch),"coalesce same-key move");
    expect(inbox.pending()==2 && inbox.stats().coalescedMoves==1,
           "move coalescing preserves capacity");
    SpectraFxCue kill=play;kill.action=SpectraFxCue::Action::Kill;
    expect(inbox.submit(kill,true,epoch),"kill prioritized in full queue");
    expect(inbox.pending()==2 && inbox.stats().evicted==1,
           "full queue evicts a cosmetic cue for Kill");
    int killed=0;
    inbox.drain([&](const SpectraFxCue& cue) {
        if(cue.action==SpectraFxCue::Action::Kill) ++killed;
        return true;
    });
    expect(killed==1,"bounded inbox drains lifecycle action");
    {
        // A queue saturated with other keys' Stop/Kill must still accept a
        // Stop for a looping effect (reserve), and coalesce same-key stops.
        SpectraFxCueInbox lifecycle(2);
        const auto e=lifecycle.epoch();
        SpectraFxCue stop{};stop.id=7;stop.action=SpectraFxCue::Action::Stop;
        stop.key=1; expect(lifecycle.submit(stop,true,e),"stop 1 queued");
        stop.key=2; expect(lifecycle.submit(stop,true,e),"stop 2 queued");
        stop.key=3; expect(lifecycle.submit(stop,true,e),"stop beyond capacity reserved");
        SpectraFxCue killOne=stop;killOne.key=1;killOne.action=SpectraFxCue::Action::Kill;
        expect(lifecycle.submit(killOne,true,e) && lifecycle.stats().coalescedStops==1,
               "same-key Kill coalesces into pending Stop");
        stop.key=4; expect(lifecycle.submit(stop,true,e),"reserve holds up to 2x capacity");
        stop.key=5; expect(!lifecycle.submit(stop,true,e),"lifecycle reserve is bounded");
        SpectraFxCue loop=stop;loop.action=SpectraFxCue::Action::Play;loop.key=9;
        expect(!lifecycle.submit(loop,true,e),"Play never uses the lifecycle reserve");
        int kills=0,stops=0;
        lifecycle.drain([&](const SpectraFxCue& c) {
            if(c.action==SpectraFxCue::Action::Kill && c.key==1) ++kills;
            if(c.action==SpectraFxCue::Action::Stop) ++stops;
            return true;
        });
        expect(kills==1 && stops==3,"upgraded Kill and reserved Stops drained");
    }
    inbox.reset();
    expect(!inbox.submit(play,true,epoch) && inbox.stats().stale==1,
           "old scene generation rejected");
    expect(!inbox.submit(play,false,inbox.epoch()),
           "visibility denial is honored");

    // Camera roll/vertical viewpoint must remain usable without an RTS
    // camera instance or any Editor/FPS module.
    SpectraFxView arbitraryView;
    arbitraryView.eye={0,10,0};
    arbitraryView.forward={0,-1,0};
    arbitraryView.right={1,0,0};
    arbitraryView.up={0,0,-1};
    arbitraryView.projectionYScale=1.75f;
    arbitraryView.width=1920;
    arbitraryView.height=1080;
    expect(arbitraryView.valid(),"genre-neutral vertical cinematic view");
    const auto verticalMatrix=render::mat4::lookAt(
        arbitraryView.eye,{0,0,0},arbitraryView.up);
    expect(verticalMatrix.at(0,0)>0.99f &&
           verticalMatrix.at(1,2)<-0.99f,
           "camera-defined up/right basis survives overhead lookAt");
    arbitraryView.width=0;
    expect(!arbitraryView.valid(),"zero-width view rejected");
    arbitraryView.width=1920;
    arbitraryView.projectionYScale=0;
    expect(!arbitraryView.valid(),"invalid projection scale rejected");

    SpectraFxGpuLodSettings lod;
    lod.nearDistance=10;lod.farDistance=100;
    expect(lod.validate(),"valid camera LOD");
    expect(lod.spawnScale(0)==1.0f && lod.spawnScale(101)==0,
           "distance LOD bounds");

    SpectraFxGpuBudgetGovernor governor;
    SpectraFxGpuBudgetGovernor::Config config;
    config.targetFrameMs=12;
    expect(governor.configure(config),"valid GPU frame-budget config");
    for(int i=0;i<60;++i) governor.observe(24,1.0f/60);
    expect(governor.spawnScale()<1,"over-budget GPU frames lower new-spawn scale");
    expect(governor.spawnScale()>=config.minSpawnScale,
           "spawn governor never goes below configured minimum");
    {
        // GpuCueBridge keeps cues the pool rejected (per-frame burst budget)
        // for the next flush instead of losing them; bounded retries.
        aiverse::spectra::PoolWorldBudgets poolBudgets;
        poolBudgets.maxBurstsPerFrame=2;
        aiverse::spectra::GpuPoolWorld pool;
        expect(pool.init(nullptr,poolBudgets),"headless CPU pool world");
        const Json graph=Json::parse(R"JSON({"version":1,"nodes":[
            {"id":"spawn","type":"Spawn","properties":{"burst":1}},
            {"id":"initialize","type":"Initialize","properties":{"life":1,"speed":0}},
            {"id":"update","type":"Update","properties":{}},
            {"id":"sprite","type":"SpriteOutput","properties":{"texture":"builtin:spark"}}],
            "links":[{"from":"spawn","to":"initialize"},{"from":"initialize","to":"update"},
                     {"from":"update","to":"sprite"}],"outputs":["sprite"]})JSON");
        expect(pool.defineGraph("spark",graph),"pooled CPU effect defined");
        aiverse::spectra::GpuCueBridge bridge(pool);
        expect(bridge.bind(1,"spark"),"cue kind bound");
        std::vector<aiverse::spectra::GpuCueEvent> events(5);
        for(auto& e:events) e.kind=1;
        expect(bridge.accept(1,events) && bridge.stats().queued==5,"five cues queued");
        SpectraFxView poolView;
        poolView.eye={0,5,-5};poolView.forward={0,0,1};poolView.right={1,0,0};
        poolView.up={0,1,0};poolView.projectionYScale=1;poolView.width=64;poolView.height=64;
        uint32_t emitted=0;
        for(int frame=0;frame<3;++frame) {
            expect(pool.beginPresentationFrame(poolView),"pool frame begins");
            emitted+=bridge.flush();
            expect(pool.step(1.0f/60),"pool steps");
            pool.draw();
            pool.endPresentationFrame();
        }
        expect(emitted==5 && bridge.stats().submitted==5 &&
               bridge.stats().rejectedByWorld==0 && bridge.stats().queued==0,
               "budget-rejected cues are emitted on later frames, not lost");
        expect(bridge.stats().deferredByWorld>0,"deferrals are reported");
        // A cue rejected every frame is dropped after bounded attempts.
        expect(bridge.bind(2,"missing_effect"),"bind unknown pooled effect");
        std::vector<aiverse::spectra::GpuCueEvent> bad(1);bad[0].kind=2;
        expect(bridge.accept(2,bad),"bad cue queued");
        for(int frame=0;frame<aiverse::spectra::GpuCueBridge::kMaxFlushAttempts;++frame) {
            expect(pool.beginPresentationFrame(poolView),"pool frame begins");
            bridge.flush();
            pool.step(1.0f/60);pool.endPresentationFrame();
        }
        expect(bridge.stats().queued==0 && bridge.stats().rejectedByWorld==1,
               "permanently rejected cue dropped after bounded retries");
        pool.shutdown();
    }
    // Camera significance is opt-in, bounded and presentation-only.
    {
        SpectraFxSignificance importance;
        SpectraFxSignificance::Config settings;
        settings.enabled=true;
        settings.nearDistance=12;
        settings.farDistance=250;
        expect(importance.configure(settings) && importance.enabled(),
               "importance policy configured");
        const auto previous=importance.config();
        settings.targetRadiusPixels=0;
        expect(!importance.configure(settings) &&
               importance.config().targetRadiusPixels==previous.targetRadiusPixels,
               "invalid importance config preserves existing settings");
        SpectraFxView view;
        view.eye={0,0,0};view.forward={0,0,-1};
        view.right={1,0,0};view.up={0,1,0};
        view.width=1920;view.height=1080;view.projectionYScale=1;
        SpectraFxCue near{};near.id=13;near.position={0,0,-3};
        SpectraFxCue far=near;far.position={0,0,-150};
        SpectraFxCue behind=near;behind.position={0,0,3};
        expect(importance.score(near,view)>importance.score(far,view) &&
               importance.score(far,view)>importance.score(behind,view),
               "near/front cue ranks above distant and rear cues");
        expect(!importance.setEventWeight(13,-1) &&
               importance.eventWeight(13)==1,
               "invalid weight leaves policy unchanged");
        expect(importance.setEventWeight(13,5) &&
               importance.eventWeight(13)==5,
               "host priority weights override default importance");

        SpectraFxCueInbox priority(8);
        const auto generation=priority.epoch();
        SpectraFxCue keyed{};keyed.id=1;keyed.key=77;
        SpectraFxCue low{};low.id=2;low.key=0;
        SpectraFxCue stop=keyed;stop.action=SpectraFxCue::Action::Stop;
        SpectraFxCue high{};high.id=3;high.key=0;
        expect(priority.submit(keyed,true,generation) &&
               priority.submit(low,true,generation) &&
               priority.submit(stop,true,generation) &&
               priority.submit(high,true,generation),
               "importance fixture queues lifecycle and independent one-shots");
        std::vector<uint32_t> seen;
        const auto score=[](const SpectraFxCue& cue) {
            return cue.id==3?100.0:cue.id==2?0.01:0.0;
        };
        priority.drainPrioritized(score,[&](const SpectraFxCue& cue) {
            seen.push_back(cue.id);
            return true;
        },2);
        expect(seen.size()==2 && seen[0]==1 && seen[1]==1 &&
               priority.pending()==2,
               "keyed Play precedes Stop and lifecycle cannot starve");
        seen.clear();
        priority.drainPrioritized(score,[&](const SpectraFxCue& cue) {
            seen.push_back(cue.id);
            return true;
        });
        expect(seen.size()==2 && seen[0]==3 && seen[1]==2 &&
               priority.pending()==0 && priority.stats().priorityDrained==4,
               "one-shot importance order and drain stats");
        // A callback may enqueue new cues; they cannot enter this drain
        // snapshot and will be available next frame.
        expect(priority.submit(low,true,generation) &&
               priority.submit(high,true,generation),"snapshot fixtures queued");
        int dispatched=0;
        priority.drainPrioritized(score,[&](const SpectraFxCue&) {
            ++dispatched;
            priority.submit(keyed,true,generation);
            return true;
        },1);
        expect(dispatched==1 && priority.pending()==2,
               "priority callbacks enqueue to the next-frame snapshot");
        int remaining=0;
        priority.drain([&](const SpectraFxCue&){++remaining;return true;});
        expect(remaining==2 && priority.pending()==0,
               "FIFO compatibility remains available after priority drain");
    }

    // External environment sources are read-only acceleration snapshots.
    // Invalid providers are ignored without poisoning the Metal uniform or
    // CPU twin integration state.
    {
        SpectraFxAccelerationFields fields;
        SpectraFxAccelerationFields::Point a{};
        SpectraFxAccelerationFields::Stats telemetry{};
        expect(!fields.evaluate({0,0,0},a,&telemetry) &&
               telemetry.consulted==0,"empty acceleration registry is zero");
        expect(fields.bind(1,1,[](render::float3,render::float3& v) {
            v={1,2,3};return true;
        }),"register first external field");
        expect(fields.bind(2,0.5f,[](render::float3,render::float3& v) {
            v={0,4,0};return true;
        }),"register second external field");
        expect(fields.evaluate({0,0,0},a,&telemetry) &&
               a.x==1 && a.y==4 && a.z==3 &&
               telemetry.accepted==2,"weighted field aggregation");
        expect(fields.bind(1,2,[](render::float3,render::float3& v) {
            v={3,0,0};return true;
        }) && fields.size()==2,"provider hot replacement preserves slot count");
        expect(fields.evaluate({0,0,0},a) &&
               a.x==6 && a.y==2 && a.z==0,
               "replaced provider produces current value");
        expect(fields.bind(3,1,[](render::float3,render::float3& v) {
            v={NAN,0,0};return true;
        }),"invalid-result provider can be registered");
        expect(fields.evaluate({0,0,0},a,&telemetry) &&
               telemetry.invalid==1 && a.x==6 && a.y==2,
               "nonfinite provider result is isolated");
        expect(!fields.evaluate({NAN,0,0},a,&telemetry) &&
               telemetry.invalid==1 &&
               a.x==0 && a.y==0 && a.z==0,
               "nonfinite query is rejected and output cleared");
        expect(!fields.bind(0,1,[](render::float3,render::float3&){return true;}) &&
               !fields.bind(4,17,[](render::float3,render::float3&){return true;}),
               "invalid identifiers and extreme weights rejected");
        expect(fields.unbind(3) && fields.unbind(2) &&
               fields.unbind(1) && fields.empty(),
               "all external field callbacks detached");

        SpectraFxHybridEmitter dedicated;
        expect(dedicated.setExternalAcceleration({2,-3,1}) &&
               dedicated.externalAcceleration().y==-3,
               "dedicated hybrid emitter accepts visual field acceleration");
        expect(!dedicated.setExternalAcceleration({NAN,0,0}) &&
               dedicated.externalAcceleration().y==-3,
               "invalid acceleration preserves prior valid setting");
        dedicated.stop();
        expect(dedicated.externalAcceleration().y==0,
               "emitter retirement clears external acceleration");
    }

    if(failures) {
        std::fprintf(stderr,"%d SpectraFX contract failures\n",failures);
        return 1;
    }
    std::puts("SpectraFX native contracts passed");
    return 0;
}
