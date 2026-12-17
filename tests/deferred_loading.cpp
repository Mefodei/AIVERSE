#include "engine/view/game/GameView.h"
#include "engine/view/game/Game2DView.h"
#include "engine/view/CollectEvents.h"
#include <iostream>
#include <map>
#include <thread>
#include <future>
#include "engine/render/Animation.h"
#include "engine/render/graph/TextureGraphImageReclamation.h"
#include <stdexcept>
using namespace aiverse;
class FakeDevice final : public aiverse::gfx::Device {
public:
    std::vector<std::pair<int, int>> created;
    int alive = 0;
    aiverse::gfx::DeviceInfo info_;
    std::string err_;
    const aiverse::gfx::DeviceInfo& info() const override { return info_; }
    aiverse::gfx::BufferHandle createBuffer(const aiverse::gfx::BufferDesc&) override { return {1}; }
    void updateBuffer(aiverse::gfx::BufferHandle, const void*, size_t, size_t) override {}
    void destroyBuffer(aiverse::gfx::BufferHandle) override {}
    aiverse::gfx::TextureHandle createTexture(const aiverse::gfx::TextureDesc& d) override { created.push_back({d.width, d.height}); ++alive; return {uint32_t(created.size())}; }
    void updateTexture(aiverse::gfx::TextureHandle, int, int, int, int, const void*, int) override {}
    void destroyTexture(aiverse::gfx::TextureHandle) override { --alive; }
    aiverse::gfx::ShaderHandle createShader(const aiverse::gfx::ShaderDesc&) override { return {1}; }
    void destroyShader(aiverse::gfx::ShaderHandle) override {}
    aiverse::gfx::PipelineHandle createPipeline(const aiverse::gfx::PipelineDesc&) override { return {1}; }
    void destroyPipeline(aiverse::gfx::PipelineHandle) override {}
    const std::string& lastError() const override { return err_; }
    // The fake device executes all commands synchronously and queues no GPU
    // work, so every submitted operation is already idle on return.
    bool idle = true;
    bool waitForResourceIdle() override { return idle; }
    void beginFrame(int, int) override {}
    void endFrame() override {}
    void beginPass(const aiverse::gfx::PassDesc&) override {}
    void endPass() override {}
    void setViewport(const aiverse::gfx::Rect&) override {}
    void setScissor(const aiverse::gfx::Rect&) override {}
    void setPipeline(aiverse::gfx::PipelineHandle) override {}
    void setVertexBuffer(aiverse::gfx::BufferHandle, size_t) override {}
    void setIndexBuffer(aiverse::gfx::BufferHandle, size_t) override {}
    void setTexture(int, aiverse::gfx::TextureHandle) override {}
    void setUniforms(int, const void*, size_t) override {}
    void draw(uint32_t, uint32_t) override {}
    void drawIndexed(uint32_t, uint32_t, int32_t, uint32_t) override {}
};
void check(bool value, const char* message) { if (!value) throw std::runtime_error(message); }
// Exercise the real Simulation scheduler and access discovery with only the
// three production collectors. No game module systems enter this fixture.
static void checkViewCollectors() {
    struct Host final {
        std::string name() const { return "view-audit"; }
        void setup(Simulation&, const Json&, const Json&) {}
        void applyCommand(Simulation&, const Command&) {}
        void hashState(Simulation&, Hasher&) {}
        int result(Simulation&) { return 0; }
    };
    Simulation sim({}, std::make_unique<Host>());
    struct Sink { std::vector<SimEvent> events; bool enabled = true; };
    auto audio = std::make_shared<Sink>(), fx = std::make_shared<Sink>(), script = std::make_shared<Sink>();
    sim.setAccessAudit(true);
    sim.setAccessDiscovery(true);
    sim.addSystem(SystemAccess::named("view.audit.emit").hasOrderedEffects(), [](Simulation& s) {
        SimEvent e;
        for (auto v : {17, 4}) { e.value = v; s.emit(e); }
    });
    view::collectEvents(sim, "audio.collect", std::weak_ptr{audio});
    view::collectEvents(sim, "fx.collect", std::weak_ptr{fx});
    view::collectEvents(sim, "viewscripts.collect", std::weak_ptr{script}, 20000);
    script->events.resize(19999);
    sim.step();
    check(script->events.size() == 20001 && script->events.back().value == 4, "retain full final script batch");
    for (const auto& sink : {fx, audio})
        check(sink->events.size() == 2 && sink->events[0].value == 17 && sink->events[1].value == 4, "collector order");
    audio.reset();
    fx->enabled = false;
    sim.step();
    check(fx->events.size() == 2 && script->events.size() == 20001, "disabled and over-limit collectors");
    check(sim.accessViolations().empty() && sim.dependencyWaves().size() == 4, "ordered presentation barriers");
    size_t i = 1;
    for (auto name : {"audio.collect", "fx.collect", "viewscripts.collect"}) {
        const auto& a = sim.systemAccess(i++);
        const auto& d = sim.discoveredAccess().at(name);
        check(a.name == name && a.stageName == "presentation.collect" && a.orderedSideEffects &&
              d.declared && d.runs == 2 && !a.structural && !d.structural, "ordered collector declaration");
        check(a.reads.empty() && a.writes.empty() && a.resourceReads.empty() && a.resourceWrites.empty() &&
              d.reads.empty() && d.writes.empty() && d.resourceReads.empty() && d.resourceWrites.empty(),
              "collector must not touch the World");
    }
    std::cout << "PASS 3 ordered collectors, 2 audited ticks, no component or resource access\n";
}

static void checkPresentationSources() {
    // Force head, interior and tail deletion from one bucket, then rehash
    // while holding a source iterator. Never keep a component reference.
    view::SceneRows<int, true> ordered;
    uint64_t collision[6]{};
    for (uint64_t key = 0, n = 0; n < 6; ++key)
        if (splitMix64(key) % 8 == 3) collision[n++] = key;
    for (int i : {4, 0, 5, 1, 3, 2}) ordered[collision[i]] = i;
    auto keepSource = ordered.find(collision[3]);
    for (int i : {2, 5, 4}) check(ordered.erase(collision[i]) == 1, "collision removal");
    ordered.reserve(512);
    check(keepSource->second == 3 && ordered.get(collision[5]) == nullptr, "rehash and dense swap");
    int expected = 0;
    for (auto it = ordered.begin(); it != ordered.end();) {
        check(it->second == (expected == 2 ? 3 : expected), "ascending source order");
        ++expected;
        it = ordered.erase(it);
    }
    check(ordered.empty() && expected == 3, "ordered erase while iterating");
    struct Exclusive { std::unique_ptr<int> owner; };
    static_assert(!std::is_copy_constructible_v<view::SceneRows<Exclusive>>);
    view::SceneRows<Exclusive> pins;
    auto* stable = &pins[UINT64_MAX];
    stable->owner = std::make_unique<int>(21);
    for (uint64_t i = 0; i < 128; ++i) pins[i];
    pins.erase(0);
    check(pins.get(UINT64_MAX) == stable && *stable->owner == 21, "pinned exclusive lifetime");
    constexpr uint64_t old = Entity{4,1}.packed(), next = Entity{4,2}.packed();
    constexpr uint64_t preview = (uint64_t(1) << 63) | 4;
    game::EntityFxStore fx;
    fx.animations[old].notifies.push_back({"walk", "step"});
    fx.animations[next].state = "idle";
    fx.animations[preview].error = "preview";
    fx.animations[0].state = "anonymous";
    auto keep = fx.animations.find(next);
    fx.animations.erase(old);
    check(keep->second.state == "idle" && keep->second.notifies.empty(), "independent notify lifetimes");
    fx.animations[old].state = "reused";
    check(fx.animations.at(old).notifies.empty(), "no stale notifies after reuse");
    auto copy = fx.animations;
    for (auto it = copy.begin(); it != copy.end();) {
        if (it->first != preview) it = copy.erase(it);
        else ++it;
    }
    check(copy.size() == 1 && copy.begin()->second.error == "preview", "erase during script iteration");
    copy.begin()->second.error.clear();
    check(fx.animations.at(preview).error == "preview" && fx.animations.size() == 4, "independent snapshots");

    game::EntityFxEntry curve;
    curve.to.v[game::EntityFxValues::kScale] = 3;
    curve.time = 2;
    fx.entries.emplace(old, curve);
    fx.entries.emplace(old, game::EntityFxEntry{});
    fx.entries[next].shadowScaleOwn = true;
    fx.advance(1);
    game::EntityFxValues values;
    check(fx.lookup(old, values) && values.scale(0) == 2 &&
          values.v[game::EntityFxValues::kShadowScale] == 2, "first FX curve and shadow easing");
    fx.entries.erase(old);
    check(!fx.lookup(old, values) && fx.entries.at(next).age == 1, "dense FX removal");

    std::vector<game::SceneObject> objects(5);
    for (auto& o : objects) o.entity = Entity{4,1};
    objects[0].isProjectile = objects[4].isProjectile = true;
    objects[2].entity = Entity{4,2};
    objects[1].type = 11;
    objects[3].type = 17;
    using Events = game::EventObjects;
    const Events animation(objects, Events::Duplicate::First), lights(objects, Events::Duplicate::Last);
    check(animation.find(old) == &objects[1] && lights.find(old) == &objects[3], "event duplicate policy");
    check(animation.find(next) == lights.find(next) && lights.find(next) == &objects[2] &&
          !lights.find(preview) && !animation.find(0), "event identity and absence");

    game::GameScene scene;
    std::map<uint64_t, render::mat4> supplied{{next, render::mat4::translate({1,2,3})}};
    scene.entityFrames = supplied;
    auto frames = scene.entityFrames;
    scene.entityFrames.clear();
    check(frames.get(next) && frames.at(next).m[12] == 1 && scene.entityFrames.empty(), "native frame copy");
    std::cout << "PASS animation, notify expiry, FX, event sources and native frames\n";
}

// Presentation identities may overlap across generations and anonymous previews.
// Exercise the same component storage and prepared-frame copy used by GameView.
static void checkAppearanceHistory() {
    using std::swap;
    static_assert(std::is_nothrow_swappable_v<World>);
    static_assert(std::is_nothrow_swappable_v<view::SceneSources>);
    static_assert(std::is_nothrow_swappable_v<game::AppearanceHistory>);
    {
        WorldAccessAudit liveAudit, stagedAudit;
        World live, staged;
        struct Mark { int value; };
        live.trackComponentChanges<Mark>();
        const Entity active=live.create(), pending=live.create(), spare=live.create();
        live.add<Mark>(active, Mark{41});
        live.destroy(spare);
        live.destroyLater(pending);
        live.setResource<int>(12);
        live.enableCowSnapshots();
        const World snapshot=live;
        const Entity other=staged.create();
        staged.add<Mark>(other, Mark{8});
        staged.setResource<std::string>("candidate");
        live.setAccessAudit(&liveAudit);
        staged.setAccessAudit(&stagedAudit);
        swap(live, staged);
        check(live.accessAudit()==&stagedAudit && staged.accessAudit()==&liveAudit &&
              !live.cowSnapshotsEnabled() && staged.cowSnapshotsEnabled(), "swap audit and COW mode");
        check(live.tryGetConst<Mark>(other)->value==8 && staged.tryGetConst<Mark>(active)->value==41 &&
              !live.componentChangesTracked<Mark>() && staged.takeComponentChanges<Mark>().contains(active.packed()),
              "swap pools and journal");
        const World copy=live;
        check(*copy.resourceConst<std::string>()=="candidate", "swap deep-copy operations");
        *staged.resource<int>()=27;
        staged.get<Mark>(active).value=53;
        check(*snapshot.resourceConst<int>()==12 && snapshot.tryGetConst<Mark>(active)->value==41,
              "swap preserves snapshot isolation");
        const Entity reused=staged.create();
        check(reused.index==spare.index && reused.gen==spare.gen+1 && !staged.alive(spare),
              "swap allocator generations and free list");
        staged.flush();
        check(!staged.alive(pending) && snapshot.alive(pending) && live.alive(other),
              "swap deferred destruction queue");
    }
    checkPresentationSources();
    struct Pose { std::unique_ptr<int> clock; };
    struct Overlay { std::vector<float> materials; };
    using Rows = game::PublishedRows<Pose, Overlay>;
    static_assert(!std::is_copy_constructible_v<Rows> && std::is_nothrow_swappable_v<Rows>);
    Rows rows;
    constexpr uint64_t oldKey = Entity{4,1}.packed(), nextKey = Entity{4,2}.packed();
    rows.ensure(oldKey);
    rows.ensure<Overlay>(oldKey);
    auto& pose = rows.ensure(nextKey);
    pose.clock = std::make_unique<int>(37);
    auto* materials = &rows.ensure<Overlay>(nextKey).materials;
    materials->push_back(4);
    for (uint64_t i=0; i<4096; ++i) {
        rows.ensure(i);
        rows.ensure<Overlay>(i);
    }
    rows.erase<Pose>(oldKey);
    check(rows.find<Overlay>(oldKey) && !rows.find(oldKey), "independent overlay lifetime");
    rows.erase<Overlay>(oldKey);
    for (uint64_t i=0; i<4096; ++i) {
        rows.erase<Overlay>(i);
        rows.erase<Pose>(i);
    }
    check(rows.size()==1 && rows.find(nextKey)==&pose && *pose.clock==37 &&
          &rows.find<Overlay>(nextKey)->materials==materials && materials->front()==4,
          "draw references survive growth and swap removal");
    rows.clear<Overlay>();
    check(rows.count<Overlay>()==0 && rows.find(nextKey)==&pose, "model invalidation retains pose");
    Rows poseCandidate;
    poseCandidate.ensure(nextKey).clock = std::make_unique<int>(*pose.clock);
    swap(rows,poseCandidate);
    *rows.find(nextKey)->clock = 91;
    swap(rows,poseCandidate);
    check(rows.find(nextKey)==&pose && *pose.clock==37, "published owner restored after rollback");
    rows.erase<Pose>(nextKey);
    check(rows.empty(), "last component releases local identity");

    using Surfaces = render::detail::MotionFrame<uint64_t, render::mat4>;
    auto surfaces = std::make_shared<Surfaces>();
    constexpr auto surface = UINT64_MAX - 1;
    surfaces->replace(surface, render::mat4::translate({1,2,3}));
    surfaces->replace(surface, render::mat4::translate({5,6,7}));
    auto retained = [surfaces, surface] { return surfaces->find(surface)->transformPoint({0,0,0}); };
    surfaces.reset();
    const auto point = retained();
    check(point.x==5 && point.y==6 && point.z==7, "contact transform retained by previous frame callback");

    game::SpriteHistory sprites;
    static_assert(std::is_nothrow_swappable_v<game::SpriteHistory>);
    sprites.put(nextKey, {4,0,{}, {},true,1});
    sprites.put(oldKey, {3,0,{}, {},true,1});
    sprites.put(0, {1,0,{}, {},false,1});
    auto rollback = sprites;
    sprites.put(nextKey, {5,0,{}, {},true,2});
    std::vector<uint16_t> expired;
    auto collect = [&](const auto& sample) { expired.push_back(sample.type); };
    sprites.expire(2,collect);
    check(expired==std::vector<uint16_t>({1,3}), "ordered sprite expiry across generations");
    sprites.expire(3,collect);
    check(expired.back()==5 && sprites.empty(), "latest sprite appearance survives");
    swap(rollback,sprites);
    expired.clear();
    sprites.expire(2,collect);
    check(expired==std::vector<uint16_t>({1,3,4}), "sprite rollback restores old payloads and order");

    render::detail::MotionFrame<uint64_t,float> amounts;
    amounts.replace(oldKey, 8.f);
    amounts.replace(nextKey, 4.f);
    auto previous = amounts;
    amounts.clear();
    check(!amounts.find(oldKey) && *previous.find(oldKey)==8 && *previous.find(nextKey)==4,
          "gather popup uses previous frame and full source key");

    game::EntityHierarchy links;
    check(links.set(oldKey, {0,{1,2,3},.5f}) && links.set(nextKey, {oldKey,{2,0,1},.2f}),
          "nested projected frame");
    using Mat = render::mat4;
    game::EntityHierarchy::Inputs inputs;
    const auto effect = Mat::scale({1,2,3});
    const auto identity = Mat::identity();
    inputs.replace(oldKey, {identity,effect});
    inputs.replace(nextKey, {identity,identity});
    check(!links.resolveFrame(inputs).find(nextKey), "attachment hidden without parent");
    for (int tick=0; tick<120; ++tick) {
        const auto root = Mat::rotateY(.02f*tick)*Mat::translate({1,2,3});
        inputs.replace(0, {root,identity});
        auto projected = links.resolveFrame(inputs);
        auto reference = links.resolve({{0,root},{oldKey,identity},{nextKey,identity}}, {{oldKey,effect}});
        for (auto id : std::array<uint64_t,3>{0,oldKey,nextKey}) {
            const auto* frame = projected.find(id);
            check(frame && std::equal(frame->m,frame->m+16,reference.at(id).m),
                  "attachment components preserve every matrix element");
        }
    }
    std::cout << "PASS 120 hierarchy frames, sprite expiry, gather snapshot and rollback\n";
    using History = game::AppearanceHistory;
    using Reload = History::ReloadPlayback;
    using Choice = History::StreamingChoice;
    using Place = History::PlanetPlace;
    History h;
    const auto old = Entity{4, 0}.packed();
    const auto live = Entity{4, 1}.packed();
    const uint64_t preview = (uint64_t(1) << 63) | 4;
    Reload seed;
    seed.type = 7;
    seed.capturedFrame = 20;
    seed.baseClip = "walk";
    seed.basePhase = .25f;
    seed.choice = 2;
    seed.eventAge[0] = .125f;
    h.put(old, seed);
    h.put(old, Choice{7, 2});
    h.put(old, Place{2, {1, 2, 3}, .5f});
    h.put(live, Choice{8, 3});
    h.put(preview, Choice{7, 4});
    check(h.size() == 3 && !h.find<Reload>(live) && !h.find<Reload>(preview), "isolated generations");
    check(h.find<Choice>(preview)->choice == 4 && h.find<Choice>(live)->choice == 3, "preview identity");
    check(History::compatible(seed, 7, 140) && !History::compatible(seed, 7, 141) &&
          !History::compatible(seed, 7, 19) && !History::compatible(seed, 8, 20), "reload validity");
    auto candidate = h;
    const auto* originalSeed = h.find<Reload>(old);
    swap(h, candidate);
    const auto playback = h.takeReload(old);
    check(playback && playback->baseClip == "walk" && playback->basePhase == .25f &&
          playback->choice == 2 && playback->eventAge[0] == .125f, "reload snapshot");
    check(!h.takeReload(old) && !h.takeReload(live), "consume once");
    h.forgetChoices([](uint16_t type) { return type == 7; });
    check(!h.find<Choice>(old) && !h.find<Choice>(preview) && h.find<Choice>(live) &&
          h.find<Place>(old)->lift == .5f, "selective removal");
    h.forgetPlace(old);
    check(h.size() == 1 && h.find<Choice>(live)->choice == 3, "release final component");
    swap(h, candidate);
    check(h.size() == 3 && h.find<Reload>(old) == originalSeed && h.find<Place>(old)->body == 2 &&
          h.find<Choice>(preview)->choice == 4, "failed frame restores published rows");
    h.clear();
    check(!h.size() && !h.takeReload(old), "session reset");

    for (uint64_t i = 0; i < History::maxPending; ++i) h.put(i, seed);
    seed.capturedFrame = 140;
    h.put(preview, seed);
    check(!h.find<Reload>(preview) && h.size() == 8192, "capacity at inclusive age boundary");
    h.put(old, seed);
    h.put(live, Choice{1, 1});
    h.put(0, Choice{2, 2});
    seed.capturedFrame = 141;
    h.put(preview, seed);
    check(h.size() == 4 && h.find<Reload>(old)->capturedFrame == 140 &&
          h.find<Reload>(preview) && !h.find<Reload>(0) && h.find<Choice>(0) &&
          h.find<Choice>(live), "evict only expired seeds and retain siblings");
    std::cout << "PASS appearance history, generation, variants, placement, rollback, lifetime and capacity\n";
}

int aiverseMain(int, char**) {
    checkViewCollectors();
    checkAppearanceHistory();
    FakeDevice dev;
    game::Rules rules;
    for (const char* id : {"a", "b", "missing"}) {
        game::UnitType t; t.id=id; t.name=id;
        t.view=Json::parse(std::string("{\"model\":\"")+id+".obj\"}");
        rules.types.push_back(t);
    }
    rules.types[0].view = Json::parse(R"({"height":2,"model":[{"file":"a.obj","height":1},{"file":"a.obj","materials":{"*":{"color":[1,0,0]}}}]})");
    std::map<std::string,int> reads;
    auto reader=[&](const std::string& path,std::string& out) {
        ++reads[path];
        if(path=="a.obj" || path=="b.obj") { out="v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n"; return true; }
        return false;
    };
    game::GameView view;
    view.setDeferredLoading(true);
    check(view.init(dev,rules,reader),"init");
    check(reads["a.obj"]==0 && reads["b.obj"]==0,"menu read type assets");
    view.loadType(0);
    check(view.typeLoaded(0) && !view.typeLoaded(1),"map subset readiness");
    check(reads["a.obj"]==1 && reads["b.obj"]==0,"unselected model read");
    view.loadType(0); check(reads["a.obj"]==1,"reloaded cached type");
    view.setAsyncReader(reader);
    for (int i=0; !view.prepareType(1); ++i) {
        check(i<10000,"async preparation timeout");
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    check(!view.typeLoaded(1),"preparation should not finalize a type");
    view.loadType(1); check(reads["b.obj"]==1 && view.modelOf(1),"later spawn not loaded");
    view.loadType(2); view.loadType(2); view.loadType(65535);
    check(reads["missing.obj"]==1 && !view.warnings().empty(),"missing model retry or no warning");
    view.shutdown(dev);
    check(view.init(dev,rules,reader),"reinit");
    check(!view.typeLoaded(0),"stale readiness after reinit");
    view.loadType(0);check(reads["a.obj"]==2,"reinit failed to reload");
    view.shutdown(dev);
    view.setDeferredLoading(false);
    check(view.init(dev,rules,reader),"eager init");
    check(view.typeLoaded(0)&&view.typeLoaded(1),"editor eager loading changed");
    view.shutdown(dev);
    rules.types[0].view = Json::parse(R"({"streaming":{"initialModels":1},"model":["a.obj",{"file":"a.obj","materials":{"*":{"color":[1,0,0]}}},"b.obj"]})");
    reads.clear();
    view.setDeferredLoading(true);
    check(view.init(dev,rules,reader),"streaming init");
    while (!view.prepareType(0)) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    view.loadType(0);
    check(view.modelChoiceCount(0)==1 && view.pendingModelVariants()==2,"initial unique model limit");
    check(reads["a.obj"]==1 && reads["b.obj"]==0,"background model loaded before gameplay");
    const auto* firstModel=view.modelOf(0);
    for(int i=0;view.pendingModelVariants();++i) {
        check(i<10000,"background timeout");
        view.streamModelVariants(0.1);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    check(view.modelChoiceCount(0)==3,"variants not completed");
    check(view.modelOf(0)==firstModel && view.modelOf(0,1)==firstModel,"existing choice reordered");
    check(reads["a.obj"]==1 && reads["b.obj"]==1,"background cache failure");
    view.shutdown(dev);
    view.setDeferredLoading(false);
    check(view.init(dev,rules,reader) && view.modelChoiceCount(0)==3,"eager mode obeyed streaming cap");
    view.shutdown(dev);
    // Editor residency policy: a type loaded for a previous map can be
    // retired while currently referenced models remain valid, then loaded
    // again through the same on-demand path.
    rules.types[0].view = Json::parse(R"({"model":"a.obj"})");
    rules.types[1].view = Json::parse(R"({"model":"b.obj"})");
    view.setDeferredLoading(true);
    reads.clear();
    check(view.init(dev,rules,reader),"editor residency init");
    check(view.assetResidencyStats().loadedTypes==0,"editor should not eagerly load whole rules catalog");
    view.loadType(0);
    view.loadType(1);
    const auto beforeTrim = view.assetResidencyStats();
    check(beforeTrim.loadedTypes==2 && beforeTrim.cachedModels>=2,"resident models tracked");
    {
        const auto read=view.readModelOf(1);
        check(read.valid() && view.activeModelReadLeases()==1,"choice reader must retain exact cache lease");
        check(!view.readModelOf(65535) && !view.readModelOf(1,999),"invalid choices must not acquire reader");
        check(view.activeModelReadLeases()==1,"invalid choice leaked a reader");
        view.trimTypes(std::vector<bool>{true,false,false},true);
        check(view.typeLoaded(1) && read.valid(),"trim must refuse before detaching live choice");
        const auto generation=view.modelResources().generation();
        const auto beforeAlive=dev.alive;
        check(!view.prepareType(2),"reader must defer CPU preparation publication");
        view.loadType(2);
        check(!view.typeLoaded(2),"reader must defer type publication");
        size_t refreshed=99;
        check(!view.reloadAppearanceTypes({1},false,&refreshed)&&refreshed==0,
              "reader must refuse appearance staging");
        check(view.reloadModelSources({"b.obj"})==0,"reader must defer source reload");
        bool initRefused=false,shutdownRefused=false;
        try { (void)view.init(dev,rules,reader); }
        catch(const std::logic_error&) { initRefused=true; }
        try { view.shutdown(dev); }
        catch(const std::logic_error&) { shutdownRefused=true; }
        check(initRefused&&shutdownRefused,"reader must refuse init and shutdown");
        check(read.valid()&&view.typeLoaded(1)&&view.modelResources().generation()==generation&&dev.alive==beforeAlive,
              "refused mutations must preserve model generation and GPU owners");
    }
    check(view.activeModelReadLeases()==0,"choice reader leaked after scope");
    view.trimTypes(std::vector<bool>{true,false,false},true);
    check(!view.readModelOf(1),"trimmed choice remained readable");
    const auto afterTrim = view.assetResidencyStats();
    check(view.typeLoaded(0) && !view.typeLoaded(1) && view.modelOf(0)!=nullptr,
          "trimming unused type must not discard the currently edited map type");
    check(afterTrim.loadedTypes==1 && afterTrim.cachedModels<beforeTrim.cachedModels,
          "GPU model cache should shrink when no live type owns an asset");
    const int bReads=reads["b.obj"];
    view.loadType(1);
    check(view.typeLoaded(1) && reads["b.obj"]==bReads+1,
          "trimmed type must reload on demand");
    {
        FakeDevice replacement;
        auto rejectReplacement = [&] {
            bool refused = false;
            try { (void)view.init(replacement, rules, reader); }
            catch (const std::logic_error&) { refused = true; }
            check(refused, "a live view must reject a foreign device");
        };
        rejectReplacement();
        dev.idle = false;
        bool failed = false;
        try { view.shutdown(dev); }
        catch (const std::runtime_error&) { failed = true; }
        check(failed, "shutdown requires a successful GPU idle barrier");
        rejectReplacement();
        dev.idle = true;
        view.shutdown(dev);
        check(view.init(replacement, rules, reader), "rebind after successful shutdown");
        view.shutdown(replacement);
    }
    // Deferred *type* loading must not reduce the number of model variants
    // available to the editor. Client streaming keeps its original default.
    rules.types[0].view = Json::parse(R"({"streaming":{"initialModels":1},"model":["a.obj",{"file":"a.obj","materials":{"*":{"color":[1,0,0]}}},"b.obj"]})");
    view.setDeferredLoading(true);
    view.setDeferAppearanceVariants(false);
    check(view.init(dev,rules,reader),"editor full appearance init");
    view.loadType(0);
    check(view.modelChoiceCount(0)==3 && view.pendingModelVariants()==0,
          "lazy editor type must expose every model variant");
    view.shutdown(dev);
    view.setDeferAppearanceVariants(true);
    // Real cache/device-epoch setup, no GPU graph dispatch. A trusted apply
    // callback may refuse or throw, but must not reenter the same View.
    {
        render::RenderDeviceLifetime lifetime(dev);
        game::GameView guarded;
        guarded.setGpuDeviceLease(lifetime.lease());
        guarded.setDeferredLoading(true);
        check(guarded.init(dev,rules,reader),"callback guard init");
        guarded.loadType(0);
        const auto target=guarded.graphMaterialTarget(0,0,0);
        check(bool(target),"callback guard fixture target");
        const auto generation=guarded.modelResources().generation();
        bool invoked=false;
        std::string error;
        const bool applied=guarded.applyGraphMaterial(0,0,target->identity,
            [&](auto&,auto&,auto&,auto&,const auto&,auto&,std::string*) -> bool {
                invoked=true;
                check(guarded.modelMutationBlocked(),"callback mutation flag");
                check(!guarded.readModelOf(0),"callback must refuse nested reader");
                check(!guarded.graphMaterialTarget(0,0,0),"callback must refuse nested target");
                check(!guarded.collectAutomaticGraphImages(),"callback must refuse nested sweep");
                guarded.trimTypes(std::vector<bool>{false,false,false},true);
                check(guarded.typeLoaded(0),"callback must not trim live target");
                bool refused=false;
                try { guarded.setAutomaticGraphImageCollection({}); }
                catch(const std::logic_error&) { refused=true; }
                check(refused,"callback must not replace root provider");
                throw std::runtime_error("intentional callback refusal");
            },&error);
        check(invoked&&!applied&&error=="intentional callback refusal","callback refusal evidence");
        check(!guarded.modelMutationBlocked()&&guarded.graphMaterialTarget(0,0,0)&&
              guarded.modelResources().generation()==generation,"callback guard must unwind");
        guarded.shutdown(dev);
    }
    // Legacy raw-index attachment roots are deliberately unpinned here:
    // a complete explicit collector must still enumerate them. Production
    // graph publication uses pins; this fixture injects an old-style image
    // through the trusted transaction callback to exercise the root audit.
    {
        using namespace render::texture_graph;
        render::RenderDeviceLifetime lifetime(dev);
        game::GameView attached;
        rules.types[0].view=Json::parse(R"({"model":"a.obj"})");
        rules.types[1].view=Json::parse(R"({"model":"b.obj","attach":[{"model":"a.obj"}]})");
        attached.setGpuDeviceLease(lifetime.lease());
        attached.setDeferredLoading(true);
        check(attached.init(dev,rules,reader),"attachment root init");
        attached.loadType(0);
        auto target=attached.graphMaterialTarget(0,0,0);
        check(bool(target),"attachment source material target");
        int slot=-1;
        std::string error;
        check(attached.applyGraphMaterial(0,0,target->identity,
            [&](auto&,auto&,render::Model& model,gfx::Device& device,
                const auto&,auto&,std::string*) {
                check(!model.materials.empty(),"attachment source materials");
                render::Image image;
                image.name="#texture-graph/legacy-attachment";
                image.proceduralGraphImage=true;
                image.width=image.height=1;
                gfx::TextureDesc desc;
                desc.width=desc.height=1;
                image.tex=device.createTexture(desc);
                slot=int(model.images.size());
                model.images.push_back(std::move(image));
                model.materials[0].baseTex=slot;
                model.markMaterialChanged();
                return true;
            },&error),"inject legacy graph image");
        attached.loadType(1); // copies source model materials into attachment
        check(attached.typeLoaded(1),"attachment host resident");
        target=attached.graphMaterialTarget(0,0,0);
        check(bool(target),"attachment target after copy");
        check(attached.applyGraphMaterial(0,0,target->identity,
            [&](auto&,auto&,render::Model& model,auto&,const auto&,auto&,std::string*) {
                model.materials[0].baseTex=-1;
                model.markMaterialChanged();
                return true;
            },&error),"detach base root");
        target=attached.graphMaterialTarget(0,0,0);
        check(bool(target),"attachment target before collection");
        const GraphImageRoots proof{true,0,{},false,false};
        const auto retained=attached.collectGraphMaterialImages(0,0,0,target->identity,proof);
        check(retained.detached==0&&retained.live==1,"live attachment must retain legacy graph image");
        attached.trimTypes(std::vector<bool>{true,false,false},true);
        target=attached.graphMaterialTarget(0,0,0);
        check(bool(target),"attachment target after trim");
        const auto reclaimed=attached.collectGraphMaterialImages(0,0,0,target->identity,proof);
        check(reclaimed.detached==1&&reclaimed.tombstones==1,"removed attachment permits image collection");
        {
            const auto read=attached.readModelOf(0);
            check(read.valid()&&slot>=0&&read.get()->images[size_t(slot)].proceduralGraphRetired,
                  "attachment image tombstone");
        }
        attached.shutdown(dev);
    }
    // Projectile appearance shares the same deferred model owner and trim rules.
    game::WeaponDef weapon;weapon.id="bow";
    rules.types[0].weapons={weapon};
    rules.types[0].view=Json::parse(R"({"model":"a.obj","projectiles":{"bow":{"model":"b.obj","scale":0.5,"forward":"+z","tint":[1,0.5,0.2,1]}}})");
    reads.clear();
    check(view.init(dev,rules,reader),"projectile appearance init");
    view.setAsyncReader(reader);
    for(int i=0;!view.prepareType(0);++i) {
        check(i<10000,"projectile preparation timeout");
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    view.loadType(0);
    check(view.projectileModelOf(0,0)!=nullptr && reads["b.obj"]==1,"projectile asset not loaded once");
    const auto* shot=view.projectileModelOf(0,0);
    view.trimTypes(std::vector<bool>{true,false,false},true);
    check(view.projectileModelOf(0,0)==shot,"trim removed live projectile model");
    check(view.reloadModelSources({"b.obj"})>0 && view.projectileModelOf(0,0)!=nullptr,"projectile source reload");
    view.shutdown(dev);
    {
        using namespace game::view_adapter;
        using namespace render;
        auto appearance=parseProjectileAppearance(Json::parse(R"({"model":"b.obj","forward":"+z","scale":0.5})"));
        const float3 launch{0,2,0}, muzzle{1,5,0}, impact{10,1,0};
        check(length(straightShotPoint(launch,muzzle,launch,impact)-muzzle)<1e-5f,"straight shot starts at muzzle");
        check(length(straightShotPoint(launch,muzzle,{5,2,0},impact)-float3{5.5f,3,0})<1e-5f,"straight shot half height");
        check(length(straightShotPoint(launch,muzzle,{12,2,0},impact)-impact)<1e-5f,"straight shot clamps to target height");
        check(length(straightShotPoint(launch,muzzle,launch,{0,1,0})-float3{0,1,0})<1e-5f,"coincident shot footprint");
        auto matrix=projectileFlightFrame({1,2,3},{0,1,0},{0,1,0})*appearance.axisFix;
        auto front=matrix.transformPoint({0,0,1})-matrix.transformPoint({0,0,0});
        check(length(front-float3{0,1,0})<0.001f,"vertical projectile orientation");
        auto diagonal=normalize(float3{2,-1,3});
        matrix=projectileFlightFrame({1,2,3},diagonal,{0,1,0});
        front=matrix.transformPoint({1,0,0})-matrix.transformPoint({0,0,0});
        check(length(front-diagonal)<0.001f,"ballistic projectile pitch/yaw");
        game::Projectile projectile;projectile.sourceType=0;projectile.weapon=0;
        check(projectileAppearanceSlot(rules,projectile)==0,"weapon appearance without live shooter");
        projectile.effList=0;
        check(projectileAppearanceSlot(rules,projectile)==-1,"ability projectile must not use weapon appearance");
        bool rejected=false;try{(void)parseProjectileAppearance(Json::parse(R"({"model":"b.obj","scale":-1})"));}catch(const std::exception&){rejected=true;}
        check(rejected,"invalid projectile scale accepted");
    }
    auto cache = std::make_shared<render::ModelTextureCache>();
    int imageReads = 0;
    auto images = [&](const std::string&, std::string& bytes) {
        ++imageReads;
        // One uncompressed 24-bit TGA pixel.
        bytes.assign(18, '\0'); bytes[2]=2; bytes[12]=1; bytes[14]=1; bytes[16]=24;
        bytes += std::string("\x11\x22\x33",3); return true;
    };
    render::Image imageA, imageB;
    auto decodeA=std::async(std::launch::async,[&] { return cache->read("models/a/../tex/a.tga",images,imageA); });
    auto decodeB=std::async(std::launch::async,[&] { return cache->read("models/tex/a.tga",images,imageB); });
    check(decodeA.get() && decodeB.get(),"concurrent cache decode");
    check(imageReads==1 && imageA.sharedRgba==imageB.sharedRgba,"duplicate decoded pixels");
    check(cache->decodedBytes()>=4,"CPU decoded cache bytes tracked");
    const int beforeTextures=dev.alive;
    render::Model texturedA,texturedB;
    texturedA.images.push_back(imageA);texturedB.images.push_back(imageB);
    render::uploadModel(dev,texturedA);render::uploadModel(dev,texturedB);
    check(dev.alive==beforeTextures+1 && texturedA.images[0].tex.id==texturedB.images[0].tex.id,"duplicate GPU texture");
    imageB.nearest=true;render::Model nearest;nearest.images.push_back(imageB);render::uploadModel(dev,nearest);
    check(dev.alive==beforeTextures+2,"sampler modes aliased");
    render::releaseModel(dev,texturedA);render::releaseModel(dev,texturedB);render::releaseModel(dev,nearest);
    check(dev.alive==beforeTextures+2,"model destroyed shared texture");
    // Explicit model release must return the shared-image leases so a
    // residency trim can free abandoned GPU images and decoded source bytes.
    cache->trim(dev);
    check(dev.alive==beforeTextures && cache->decodedBytes()==0 && cache->gpuCount()==0,
          "trim did not release unreferenced GPU textures and CPU decoded cache");
    cache->shutdown(dev);
    check(dev.alive==beforeTextures,"shared texture shutdown leak");
    render::Model skin;
    render::Node node; node.skin=0; node.mesh=0; skin.nodes.push_back(node);
    render::Skin bones; bones.joints.push_back(0); bones.inverseBind.push_back(render::mat4{}); skin.skins.push_back(bones);
    skin.bindWorld.push_back(render::mat4{});
    check(render::prepareAnimationBake(skin),"CPU animation bake");
    check(!skin.baked.tex.valid() && !skin.baked.pending.empty(),"CPU bake used GPU");
    check(render::bakeAnimations(dev,skin),"prepared animation upload");
    check(skin.baked.tex.valid() && skin.baked.pending.empty(),"animation staging not freed");
    std::cout<<"deferred loading: subset, cache, later spawn, missing asset, reinit, eager mode, editor trim/reload + memory metrics passed\n";
    return 0;
}
