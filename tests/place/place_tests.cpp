// Physics sandbox place over replica (docs/replica.md "First milestone"): 16 clients on SimNet "4g",
// convergence, prediction, late join, pushes, spawn rate limits, server tick time, hostile input.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <algorithm>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <random>
#include <string>
#include <vector>
#include "apps/place/PlaceSim.h"
#include "engine/net/replica/WorldReplica.h"
#include "engine/net/replica/EcsRpcLua.h"
extern "C" {
#include <lauxlib.h>
}

using namespace aiverse;
using namespace aiverse::place;

namespace {
int g_failed = 0, g_checks = 0;
#define CHECK(cond) do { ++g_checks; if (!(cond)) { ++g_failed; std::printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)
std::vector<std::pair<const char*, std::function<void()>>>& registry() { static std::vector<std::pair<const char*, std::function<void()>>> r; return r; }
struct Reg { Reg(const char* n, std::function<void()> f) { registry().push_back({n, std::move(f)}); } };
#define TEST(name) static void name(); static Reg reg_##name(#name, name); static void name()

std::string g_scenePath;
Json exampleScene() {
    std::ifstream f(g_scenePath, std::ios::binary);
    return Json::parse(std::string((std::istreambuf_iterator<char>(f)), {}));
}
// A flat test place: ground, one box in front of the spawn point (looking along -Z), a far pile.
Json smallScene() {
    return Json::parse(R"({"tickRate": 60, "substeps": 4,
      "place": {"spawns": [[0, 0.05, 0]], "spawnBox": {"perSecond": 2, "burst": 3, "maxPerPlayer": 5}},
      "bodies": [
        {"id": "ground", "motion": "static", "position": [0, -0.5, 0], "size": [80, 1, 80]},
        {"id": "crate", "position": [0, 0.35, -1.9], "size": [0.7, 0.7, 0.7], "density": 250},
        {"id": "far", "position": [20, 0.35, 20], "size": [0.7, 0.7, 0.7]}]})");
}

// Server + loopback clients on a virtual clock, input chosen by the test.
struct Loop {
    PlaceServer server;
    std::vector<std::unique_ptr<PlaceClient>> clients;
    uint64_t now = 1000, ticks = 0;
    std::function<Input(size_t)> input = [](size_t) { return Input{}; };
    explicit Loop(const Json& scene) : server(scene) {}
    PlaceClient& add(net::LoopbackOptions lo = {20, 5, 1}, const std::string& name = {}) {
        lo.seed = clients.size() + 1;
        auto [a, b] = net::makeLoopbackPair(lo);
        server.attach(std::move(a), name);
        clients.push_back(std::make_unique<PlaceClient>(std::move(b)));
        return *clients.back();
    }
    void frame() {
        ++ticks;
        now = 1000 + ticks * 1000 / 60;
        server.update(now);
        for (size_t i = 0; i < clients.size(); ++i) { clients[i]->update(now, input(i)); clients[i]->advanceSmoothing(1000.0f / 60); }
    }
    void run(double s) { for (int i = 0; i < int(s * 60); ++i) frame(); }
    size_t bodiesSeen(const PlaceClient& c) const {
        size_t n = 0;
        for (auto id : c.replica().objects()) n += c.replica().classOf(id) == c.schema().body;
        return n;
    }
};

TEST(ecs_owner_prediction_under_asymmetric_load) {
    auto scene=smallScene();
    scene.set("replication",Json::parse(R"([{"target":"gate","owner":"alice","key":"Gate.level",
        "read":"public","write":"owner","min":0,"max":1000,"initial":0,"prediction":true}])"));
    Loop w(scene);
    auto& owner=w.add({75,60,1,true,10},"alice");
    auto& observer=w.add({1,0,2,true,0},"bob");
    w.run(2);
    const auto id=w.server.entities().find("gate");
    CHECK(id && owner.ready() && observer.ready());
    auto level=[&](PlaceClient& c) {
        return c.fieldValue(id,"Gate.level").value_or(Json::number(int64_t(-1))).integer();
    };
    CHECK(!observer.requestValue(id,"Gate.level",Json::number(int64_t(1))));
    for (int n=1;n<=240;++n) {
        CHECK(owner.requestValue(id,"Gate.level",Json::number(int64_t(n))));
        CHECK(level(owner)==n);
        CHECK(level(observer)<n);
        w.frame();
        CHECK(level(owner)==n);
    }
    const auto peak=owner.predictionStats().pending;
    CHECK(peak>1 && peak<=128);
    w.run(2);
    CHECK(owner.predictionStats().pending==0);
    CHECK(owner.predictionStats().replays>0);
    CHECK(observer.predictionStats().pending==0);
    const auto confirmed=w.server.entities().value(id,"Gate.level").value_or(Json{}).integer();
    CHECK(confirmed>0 && confirmed<=240 && w.server.replica().stats().rejected>0);
    CHECK(level(owner)==confirmed && level(observer)==confirmed);
    CHECK(owner.predictionStats().corrections>0);
    CHECK(owner.requestValue(id,"Gate.level",Json::number(int64_t(241))));
    w.run(1);
    CHECK(level(owner)==241 && level(observer)==241 && owner.predictionStats().pending==0);
    const double slow=owner.replica().interpolationDelayMs();
    const double fast=observer.replica().interpolationDelayMs();
    CHECK(slow>fast && slow<=defaultClientOptions().maxDelayMs);
    std::printf("  prediction load: 240 writes, %llu outstanding before drain, %.1f / %.1f ms interpolation\n",
                static_cast<unsigned long long>(peak),slow,fast);
}

float dist(b3Vec3 a, b3Vec3 b) { return std::sqrt((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y) + (a.z - b.z) * (a.z - b.z)); }

// A load test runs many thousands of *virtual* 60 Hz ticks. Print an
// inexpensive checkpoint every five virtual seconds, not per frame.
// fflush makes these updates immediately visible to a directly invoked
// executable and to verbose CTest; no simulation/physics load is reduced.
using PlaceClock = std::chrono::steady_clock;
void placeProgress(const char* phase, const SimPlace& sim, double finish,
                   PlaceClock::time_point started) {
    const auto& stats = sim.server.stats();
    const double wall = std::chrono::duration<double>(
        PlaceClock::now() - started).count();
    std::printf("  [place progress] %-23s virtual %5.1f/%5.1f s | wall %6.1f s | "
                "server avg %6.3f ms worst %6.3f ms | clients %zu | bodies %zu\n",
                phase, sim.seconds(), finish, wall, stats.tickMsAvg(),
                stats.tickMsWorst, sim.clients.size(), sim.server.bodies().size());
    const auto& p = stats.phases;
    if (p.samples) {
        const double d = double(p.samples);
        std::printf("  [place phases] poll %.3f + players %.3f + Box3D %.3f + "
                    "sync %.3f + broadcast %.3f ms/tick (%llu samples)\n",
                    p.pollMs/d, p.playersMs/d, p.physicsMs/d,
                    p.syncMs/d, p.broadcastMs/d,
                    (unsigned long long)p.samples);
    }
    std::fflush(stdout);
}

void runPlaceProgress(SimPlace& sim, double seconds, const char* phase) {
    const double finish = sim.seconds() + seconds;
    const int frames = int(seconds * 60 + 0.5); // same rounding as SimPlace::run
    const auto started = PlaceClock::now();
    for (int i = 0; i < frames; ++i) {
        sim.frame();
        if ((i + 1) % 300 == 0 || i + 1 == frames)
            placeProgress(phase, sim, finish, started);
    }
}
}

TEST(sixteen_clients_over_4g_converge_predict_and_late_join) {
    Json scene = exampleScene();
    SimPlace sim(scene, 11);
    // Measure the server phases without altering simulation, clients or the
    // strict <5ms budget. No profiling or output in the hot per-frame loop.
    sim.server.setTickPhaseProfiling(true);
    // 15 wandering / pushing / spawning bots and one steady walker patrolling open static ground.
    for (int i = 0; i < 15; ++i) sim.add("4g", std::make_unique<Bot>(uint32_t(100 + i)));
    auto probeBot = std::make_unique<Bot>(7, std::vector<b3Vec3>{{37, 0, 27}, {43, 0, 27}, {43, 0, 33}, {37, 0, 33}});
    PlaceClient& probe = sim.add("4g", std::move(probeBot));
    sim.run(1);
    // Bodies settle while the players walk over from the spawn; pushes are measured from here.
    std::map<replica::ObjectId, b3Vec3> start;
    for (auto id : sim.server.bodies()) start[id] = sim.server.scene().position(sim.server.bodyHandle(id));
    sim.server.resetTickTiming();
    size_t late = 0;
    uint64_t probeCorrectionsAtArrival = 0;
    float probeMaxAfterArrival = 0;
    bool probeArrived = false;
    const auto loadStarted = PlaceClock::now();
    while (sim.seconds() < 30) {
        if (!late && sim.seconds() >= 20) { late = sim.clients.size(); sim.add("4g", std::make_unique<Bot>(999)); }
        sim.frame();
        // The probe walks from the spawn to its square first; measure once it patrols there.
        auto p = probe.predicted().position;
        if (!probeArrived && p.x > 36 && p.z > 26 && p.z < 34) { probeArrived = true; probeCorrectionsAtArrival = probe.stats().corrections; }
        if (probeArrived) probeMaxAfterArrival = std::max(probeMaxAfterArrival, probe.stats().lastCorrection);
        const auto frame = uint64_t(std::llround(sim.seconds() * 60.0));
        if (frame && frame % 300 == 0)
            placeProgress("16 clients / 4g / +late", sim, 30, loadStarted);
    }
    double tickAvg = sim.server.stats().tickMsAvg(), tickWorst = sim.server.stats().tickMsWorst;
    sim.botsActive = false;
    runPlaceProgress(sim, 6, "quiet convergence");
    bool ready = true;
    float worst = 0, meanAwake = 0;
    size_t missing = 0, extra = 0, awake = 0;
    for (auto& e : sim.clients) {
        if (!e.client->ready()) std::printf("    not ready: slot %u connected %d replica ready %d scene %d own %u\n", e.client->replica().slot(), e.client->connected(), e.client->replica().ready(), e.client->scene() != nullptr, e.client->own());
        ready &= e.client->ready();
        auto c = sim.convergence(*e.client);
        worst = std::max(worst, c.worst);
        awake = c.awake;
        meanAwake = std::max(meanAwake, c.meanAwake);
        missing += c.missing;
        extra += c.extra;
    }
    auto lateC = sim.convergence(*sim.clients[late].client);
    size_t moved = 0;
    for (auto& [id, p] : start) if (sim.server.bodyHandle(id) && dist(p, sim.server.scene().position(sim.server.bodyHandle(id))) > 0.5f) ++moved;
    const auto& ss = sim.server.stats();
    const auto& ps = probe.stats();
    double bytes = 0;
    for (auto& e : sim.clients) bytes += double(e.client->replica().stats().bytesIn);
    bytes /= double(sim.clients.size()) * sim.seconds();
    std::printf("    %zu bodies, tick avg %.3f ms worst %.3f ms, %.0f B/s per client, convergence: resting bodies worst %.4f m, %zu awake mean %.3f m (missing %zu, extra %zu)\n",
                sim.server.bodies().size(), tickAvg, tickWorst, bytes, worst, awake, meanAwake, missing, extra);
    std::printf("    late joiner: worst %.4f m, missing %zu, extra %zu; %zu scene bodies moved > 0.5 m; %llu pushes, %llu boxes spawned\n", lateC.worst,
                lateC.missing, lateC.extra, moved, (unsigned long long)ss.pushes, (unsigned long long)ss.spawned);
    std::printf("    probe on static ground: %s, %llu reconciles, corrections > 1 cm %llu (%llu while patrolling), max while patrolling %.4f m, mean %.5f m\n",
                probeArrived ? "patrolled" : "NOT ARRIVED", (unsigned long long)ps.reconciles, (unsigned long long)ps.corrections,
                (unsigned long long)(ps.corrections - probeCorrectionsAtArrival), probeMaxAfterArrival, ps.reconciles ? ps.sumCorrection / double(ps.reconciles) : 0.0);
    CHECK(ready);
    CHECK(missing == 0 && extra == 0);
    CHECK(worst < 0.02f);
    CHECK(lateC.missing == 0 && lateC.extra == 0 && lateC.worst < 0.02f);
    CHECK(moved >= 10);
    CHECK(ss.spawned > 0);
    CHECK(probeArrived);
    // On static ground a correction only comes from an input frame lost in every redundant copy (the server
    // skips it): one step of walking, 7.5 cm. Corrections stay rare and that small.
    CHECK(probeMaxAfterArrival < 0.16f);
    CHECK(ps.corrections - probeCorrectionsAtArrival <= 3);
    CHECK(ps.sumCorrection / double(std::max<uint64_t>(1, ps.reconciles)) < 0.01);
    CHECK(tickAvg < 5.0);
}

TEST(example_scene_settles_without_players) {
    Json scene = exampleScene();
    PlaceServer server(scene);
    server.setTickPhaseProfiling(true);
    std::map<physics::BodyHandle, b3Vec3> start;
    for (auto id : server.bodies()) start[server.bodyHandle(id)] = server.scene().position(server.bodyHandle(id));
    uint64_t now = 1000;
    for (int i = 0; i < 600; ++i) server.update(now += 16);
    size_t moved = 0, awake = 0, bodies = 0;
    for (auto& [h, p] : start) {
        if (server.scene().motion(h) != physics::Motion::Dynamic) continue;
        ++bodies;
        moved += dist(p, server.scene().position(h)) > 0.3f;
        awake += server.scene().awake(h);
    }
    std::printf("    %zu dynamic bodies: %zu moved > 0.3 m, %zu awake after 10 s, tick avg %.3f ms\n", bodies, moved, awake, server.stats().tickMsAvg());
    const auto& phases = server.stats().phases;
    CHECK(phases.samples == 600);
    CHECK(phases.pollMs >= 0 && phases.playersMs >= 0 &&
          phases.physicsMs >= 0 && phases.syncMs >= 0 &&
          phases.broadcastMs >= 0);
    const double phaseSum = phases.pollMs + phases.playersMs +
        phases.physicsMs + phases.syncMs + phases.broadcastMs;
    CHECK(phaseSum <= server.stats().tickMsSum + 1.0);
    CHECK(bodies == 500);
    CHECK(moved <= 10);
    CHECK(awake <= 25);
}

// Start the slot-one capsule at the origin, facing the test crate.
Json networkPhysicsScene(int radius,int compensationMs) {
    auto scene=smallScene();
    auto place=scene["place"];
    place.set("spawns",Json::parse("[[0.6,0.05,1.8]]"));
    place.set("bodyPredictionRadius",Json::number(int64_t(radius)));
    auto push=Json::object();
    push.set("lagCompensationMs",Json::number(int64_t(compensationMs)));
    place.set("push",push);
    scene.set("place",place);
    return scene;
}

Json streamScene() {
    auto scene=smallScene();
    scene.set("replication",Json::parse(R"([
      {"target":"gate","key":"Gate.open","type":"bool","read":"public","write":"server","min":0,"max":1,"initial":false},
      {"target":"panel","key":"Panel.hp","read":"public","write":"server","min":0,"max":100,"initial":100},
      {"target":"private","key":"Node.id","read":"public","write":"server","min":0,"max":10,"initial":0}
    ])"));
    scene.set("worldReplication",Json::parse(R"([
      {"target":"gate","fracture":true,"deformation":"mesh","plant":{"speciesId":1,"key":"18446744073709551615"}},
      {"target":"panel","deformation":"sprite"}
    ])"));
    return scene;
}

TEST(place_world_streams_late_join_and_clear) {
    namespace tw=terraweave;
    auto scene=streamScene();
    CHECK(!staticPart(scene).has("worldReplication"));
    Loop w(scene);
    auto& host=w.server.entities();
    auto& world=w.server.world();
    const auto id=host.find("gate"), panel=host.find("panel"), hidden=host.find("private");
    const auto e=host.entity(id);
    world.add<fracture::Member>(e).anchored=true;
    world.add<fracture::Member>(host.entity(hidden)).broken=true;
    game::DeformationShape shape;
    shape.columns=32;
    shape.rows=24;
    shape.byHealth=true;
    shape.points.resize(145);
    shape.points.back().dz=Real::fromInt(2);
    CHECK(game::setObjectDeformation(world,e,shape));
    game::DeformationShape sprite;
    sprite.points.resize(1);
    CHECK(game::setObjectDeformation(world,host.entity(panel),sprite,true));
    tw::ForestEcologyPlantState plant;
    plant.id={1,UINT64_MAX};
    plant.recruited=true;
    plant.lineage={17,1,950,1100,true};
    auto& forest=world.setResource<tw::ForestEcologyResource>();
    forest.version=2;
    forest.plants.push_back(plant);
    tw::AnchoredPlant grass;
    grass.anchor.speciesId=1;
    grass.anchor.plantKey=UINT64_MAX;
    grass.anchor.roots.habit=tw::PlantHabit::Grass;
    grass.support.habit=tw::PlantHabit::Grass;
    grass.environment.ageTicks=12;
    auto& roots=world.setResource<tw::TerraWeaveAuthorityResource>();
    roots.rooted.push_back(grass);
    auto& a=w.add({30,5,1,true,5},"alice");
    w.run(1);
    auto read=[](PlaceClient& c,replica::ObjectId object) {
        return replica::WorldReplica::read(c.replica(),c.schema().entity,object);
    };
    const auto mirror=a.trackWorldMirror(id);
    const auto& view=a.mirrors().world();
    CHECK(view.alive(mirror) && a.trackWorldMirror(id)==kNullEntity);
    CHECK(view.has<game::ObjectDeformation>(mirror) && view.has<replica::PlantReplica>(mirror));
    auto sample=read(a,id);
    CHECK(sample && sample->fracture && sample->fracture->anchored && !sample->fracture->broken);
    CHECK(sample && sample->deformation && !sample->sprite && sample->deformation->points.size()==145 &&
          sample->deformation->points.back().dz==Real::fromInt(2) && sample->deformation->byHealth &&
          sample->deformation->columns==32 && sample->deformation->rows==24);
    CHECK(sample && sample->plant && sample->plant->state.id==plant.id &&
          sample->plant->state.lineage==plant.lineage && sample->plant->habit==tw::PlantHabit::Grass &&
          sample->plant->environment.ageTicks==12);
    auto icon=read(a,panel);
    CHECK(icon && icon->sprite && icon->deformation && icon->deformation->points.size()==1);
    auto secret=read(a,hidden);
    CHECK(secret && !secret->fracture && !secret->plant && !secret->deformation);
    CHECK(!read(a,a.own()));
    auto& member=world.get<fracture::Member>(e);
    member.anchored=false;
    member.broken=member.detached=true;
    roots.rooted.front().environment.ageTicks=67;
    roots.rooted.front().fallen=true;
    forest.plants.front().dead=true;
    shape.points[69].strength=Real::fromInt(4);
    CHECK(game::setObjectDeformation(world,e,shape));
    w.run(.5);
    auto& b=w.add({50,5,1,true,3},"bob");
    w.run(1);
    for(auto* c:{&a,&b}) {
        auto updated=read(*c,id);
        CHECK(updated && updated->fracture && updated->fracture->broken && updated->fracture->detached);
        CHECK(updated && updated->plant && updated->plant->state.dead && updated->plant->fallen &&
              updated->plant->environment.ageTicks==67);
        CHECK(updated && updated->deformation && updated->deformation->points.size()==145 &&
              updated->deformation->points[69].strength==Real::fromInt(4));
    }
    const auto* damage=view.tryGetConst<fracture::Member>(mirror);
    const auto* ecology=view.tryGetConst<replica::PlantReplica>(mirror);
    const auto* mesh=view.tryGetConst<game::ObjectDeformation>(mirror);
    CHECK(damage && damage->detached && damage->broken);
    CHECK(ecology && ecology->fallen && ecology->environment.ageTicks==67);
    CHECK(mesh && mesh->shape && mesh->shape->points.size()==145 &&
          mesh->shape->points[69].strength==Real::fromInt(4));
    shape.points.resize(replica::DamageReplica::maxPoints+1);
    CHECK(game::setObjectDeformation(world,e,shape));
    w.run(.5);
    CHECK(w.server.worldStreams().rejectedShapes()==1);
    auto overflow=read(a,id);
    CHECK(overflow && !overflow->deformation && overflow->fracture);
    shape.points.resize(1);
    CHECK(game::setObjectDeformation(world,e,shape));
    w.run(.5);
    auto restored=read(b,id);
    CHECK(restored && restored->deformation && restored->deformation->points.size()==1);
    world.remove<game::ObjectDeformation>(e);
    world.remove<fracture::Member>(e);
    forest.plants.clear();
    roots.rooted.clear();
    w.run(.5);
    for(auto* c:{&a,&b}) {
        auto cleared=read(*c,id);
        CHECK(cleared && !cleared->plant && !cleared->fracture && !cleared->deformation);
    }
    CHECK(!view.has<fracture::Member>(mirror) && !view.has<replica::PlantReplica>(mirror) &&
          !view.has<game::ObjectDeformation>(mirror));
    CHECK(host.unbind(id));
    w.run(.5);
    CHECK(!view.alive(mirror));
    CHECK(!read(a,id) && !read(b,id));
}

TEST(place_world_stream_validation) {
    for(auto invalid:{R"({})",R"([{"target":"missing","fracture":true}])",
        R"([{"target":"gate"}])",R"([{"target":"gate","fracture":false}])",
        R"([{"target":"gate","deformation":"bad"}])",R"([{"target":"gate","secret":true}])",
        R"([{"target":"gate","fracture":true},{"target":"gate","deformation":"sprite"}])",
        R"([{"target":"gate","plant":{"speciesId":1,"key":"01"}}])",
        R"([{"target":"gate","plant":{"speciesId":1,"key":"18446744073709551616"}}])",
        R"([{"target":"gate","plant":{"speciesId":1.5,"key":"1"}}])"}) {
        auto scene=streamScene();
        scene.set("worldReplication",Json::parse(invalid));
        bool rejected=false;
        try { PlaceServer server(scene); } catch(const JsonError&) { rejected=true; }
        CHECK(rejected);
    }
    CHECK(!replica::DamageReplica::decodeFracture(std::string(4,'x')));
    CHECK(!replica::DamageReplica::decodeDeformation(std::string(1024,'x'),false));
    CHECK(!replica::PlantReplica::decode(std::string(33,'x')));
}

TEST(place_network_physics_policy) {
    auto defaults=PlaceConfig::read(smallScene());
    CHECK(defaults.bodyPredictionRadius==0 && defaults.pushLagCompensationMs==0);
    auto config=PlaceConfig::read(staticPart(networkPhysicsScene(25,250)));
    CHECK(config.bodyPredictionRadius==25 && config.pushLagCompensationMs==250);
    for (auto invalid: {R"({"bodyPredictionRadius":-1})",R"({"bodyPredictionRadius":26})",
                        R"({"bodyPredictionRadius":2.5})",R"({"bodyPredictionRadius":"8"})",
                        R"({"push":{"lagCompensationMs":-1}})",R"({"push":{"lagCompensationMs":251}})",
                        R"({"push":{"lagCompensationMs":1.5}})",R"({"push":{"lagCompensationMs":true}})"}) {
        auto scene=smallScene();
        scene.set("place",Json::parse(invalid));
        bool rejected=false;
        try { PlaceConfig::read(scene); } catch(const JsonError&) { rejected=true; }
        CHECK(rejected);
    }
}

TEST(place_compensated_push_uses_bounded_contact_history) {
    // At 100 ms one-way, the server sees the push after the crate has moved.
    auto trial=[](int window,float drift,bool hit,bool historical) {
        Loop w(networkPhysicsScene(0,window));
        auto& c=w.add({100,0,1});
        w.run(1);
        CHECK(c.ready());
        auto& scene=w.server.scene();
        const auto crate=scene.find("crate");
        auto p=scene.position(crate);
        p.z=-2.4f;
        CHECK(scene.setTransform(crate,p,b3Quat_identity));
        w.run(.5);
        // Two successive inputs exercise cooldown, even on historical hits.
        int n=0;
        w.input=[&](size_t) { Input in; if(n++<2) in.actions=kActionPush; return in; };
        for(int i=0;i<4;++i) w.frame();
        CHECK(w.server.stats().pushes==0);
        p.z-=drift;
        CHECK(scene.setTransform(crate,p,b3Quat_identity));
        for(int i=0;i<10;++i) w.frame();
        const auto& stats=w.server.stats();
        CHECK(stats.pushes==1);
        CHECK(stats.pushedBodies==uint64_t(hit));
        CHECK(stats.compensatedBodies==uint64_t(historical));
        CHECK((scene.linearVelocity(crate).z < -1.f)==hit);
    };
    trial(160,0,true,false);
    trial(160,.55f,true,true);
    trial(0,.55f,false,false);
    trial(16,.55f,false,false);
    trial(160,5,false,false);
}

TEST(place_dynamic_pose_leads_server_and_converges) {
    for(int radius:{0,10}) {
        Loop w(networkPhysicsScene(radius,0));
        auto& c=w.add({100,0,1});
        w.run(1);
        CHECK(c.ready());
        auto& scene=w.server.scene();
        const auto crate=scene.find("crate");
        replica::ObjectId id=0,far=0;
        for(auto object:w.server.bodies()) {
            if(w.server.bodyHandle(object)==crate) id=object;
            if(w.server.bodyHandle(object)==scene.find("far")) far=object;
        }
        CHECK(id && far);
        b3Vec3 predicted{};
        b3Quat rotation{};
        CHECK(!c.predictedBodyPose(far,predicted,rotation));
        const auto start=scene.position(crate);
        int n=0;
        w.input=[&](size_t) { Input in; if(n++==0) in.actions=kActionPush; return in; };
        for(int i=0;i<4;++i) w.frame();
        CHECK(w.server.stats().pushes==0 && dist(start,scene.position(crate))<.01f);
        CHECK(c.predictedBodyPose(id,predicted,rotation)==(radius>0));
        if(radius) {
            CHECK(c.bodyPredictionStats().pushes>0);
            CHECK(predicted.z<start.z-.05f);
            CHECK(std::isfinite(rotation.s));
            std::printf("  predicted crate lead %.3f m before server push\n",start.z-predicted.z);
        }
        w.run(3);
        CHECK(w.server.stats().pushedBodies==1);
        auto at=scene.position(crate);
        auto sampled=c.replica().sample(id,Schema::kBodyPos).f;
        if(!c.predictedBodyPose(id,predicted,rotation)) predicted={sampled[0],sampled[1],sampled[2]};
        CHECK(dist(at,predicted)<.1f);
    }
}

TEST(place_predicted_contact_transfers_impulse_and_expires) {
    auto scene=networkPhysicsScene(10,150);
    auto bodies=scene["bodies"];
    auto rear=bodies[size_t(2)];
    rear.set("position",Json::parse("[0,0.35,-2.9]"));
    auto pair=Json::array();
    pair.push(bodies[size_t(0)]);
    pair.push(bodies[size_t(1)]);
    pair.push(rear);
    scene.set("bodies",pair);
    Loop w(scene);
    auto& c=w.add({130,0,1});
    w.run(1);
    auto& world=w.server.scene();
    const auto second=world.find("far");
    replica::ObjectId id=0;
    for (auto object:w.server.bodies()) if (w.server.bodyHandle(object)==second) id=object;
    CHECK(id && c.ready());
    b3Vec3 pose{};
    b3Quat rotation{};
    const auto start=world.position(second);
    CHECK(c.predictedBodyPose(id,pose,rotation) && dist(start,pose)<.02f);
    int n=0;
    w.input=[&](size_t) { Input in; if(n++==0) in.actions=kActionPush; return in; };
    for(int i=0;i<7;++i) w.frame();
    CHECK(w.server.stats().pushes==0 && dist(start,world.position(second))<.01f);
    CHECK(c.predictedBodyPose(id,pose,rotation) && pose.z<start.z-.025f);
    std::printf("  second crate lead %.3f m from contact before server push\n",start.z-pose.z);
    w.run(3);
    CHECK(w.server.stats().pushedBodies==1 && w.server.stats().compensatedBodies==0);
    CHECK(world.position(second).z<start.z-.1f);
    CHECK(c.predictedBodyPose(id,pose,rotation) && dist(world.position(second),pose)<.1f);
    // Keep consuming local frames after all in-flight server snapshots have arrived.
    for(int i=1;i<=45;++i) c.update(w.now+uint64_t(i)*1000/60,{});
    CHECK(c.ready() && c.replica().connected() && !c.predictedBodyPose(id,pose,rotation));
}

TEST(push_action_and_walking_move_boxes) {
    Loop w(smallScene());
    auto& c = w.add();
    w.run(1);
    CHECK(c.ready());
    auto crate = w.server.scene().find("crate");
    b3Vec3 before = w.server.scene().position(crate);
    int n = 0;
    w.input = [&](size_t) { Input in; in.move.yaw = 0; if (n++ % 30 == 0) in.actions = kActionPush; return in; };
    w.run(0.6);
    b3Vec3 after = w.server.scene().position(crate);
    std::printf("    push moved the crate %.2f m along -Z (%llu pushes)\n", before.z - after.z, (unsigned long long)w.server.stats().pushes);
    CHECK(before.z - after.z > 0.5f);
    CHECK(w.server.stats().pushedBodies >= 1);
    // the cooldown limits pushes: 0.6 s at one request every 30 ticks, cooldown 18 ticks -> every request goes through
    CHECK(w.server.stats().pushes >= 1 && w.server.stats().pushes <= 2);
    // The client sees the crate move too (newest snapshot).
    w.input = [](size_t) { Input in; return in; };
    w.run(2);
    replica::ObjectId crateId = 0;
    for (auto id : w.server.bodies()) if (w.server.bodyHandle(id) == crate) crateId = id;
    auto seen = c.replica().latest(crateId, Schema::kBodyPos).f;
    auto at = w.server.scene().position(crate);
    CHECK(std::fabs(seen[2] - at.z) < 0.02f);
    // Walking into a light box pushes it as well (stepCharacter pushes -> Scene::applyPushes).
    auto far = w.server.scene().find("far");
    b3Vec3 f0 = w.server.scene().position(far);
    w.input = [&](size_t) {
        Input in;
        auto p = c.predicted().position;
        auto t = w.server.scene().position(far);
        in.move.yaw = std::atan2(-(t.x - p.x), -(t.z - p.z));
        in.move.moveZ = 1;
        return in;
    };
    w.run(8);
    CHECK(dist(f0, w.server.scene().position(far)) > 0.5f);
}

TEST(place_snapshot_delivery_policy) {
    auto scene=smallScene();
    scene.set("network",Json::parse(R"({"snapshotRate":10,"bytesPerSecond":32000,"maxSnapshotBytes":512})"));
    CHECK(!staticPart(scene).has("network"));
    Loop w(scene);
    auto& a=w.add({},"alice");
    auto& b=w.add({},"bob");
    w.run(1);
    auto& server=w.server.replica();
    const auto slot=a.replica().slot();
    const auto other=b.replica().slot();
    auto before=server.peerStats(slot);
    CHECK(before && before->bytesPerSecond==32000 && before->relevant>0);
    if (!before) return;
    CHECK(server.setPeerBudget(slot,8192));
    w.run(2);
    auto after=server.peerStats(slot);
    CHECK(after && after->bytesPerSecond==8192);
    if (!after) return;
    CHECK(after->snapshots-before->snapshots==20);
    CHECK(after->snapshotBytes>before->snapshotBytes && after->snapshotBytes-before->snapshotBytes<=20*512);
    auto second=server.peerStats(other);
    CHECK(second && second->bytesPerSecond==32000);
    CHECK(server.setPeerBudget(slot,0));
    auto restored=server.peerStats(slot);
    CHECK(restored && restored->bytesPerSecond==32000);
    for (auto bad:{"null","[]",R"({"snapshotRate":0})",R"({"snapshotRate":121})",
                   R"({"bytesPerSecond":4095})",R"({"bytesPerSecond":10000001})",
                   R"({"maxSnapshotBytes":511})",R"({"maxSnapshotBytes":120001})",
                   R"({"snapshotRate":1.5})",R"({"bytesPerSecond":"5000"})",
                   R"({"maxSnapshotBytes":false})",R"({"unknown":1})"}) {
        scene.set("network",Json::parse(bad));
        bool rejected=false;
        try { PlaceServer invalid(scene); } catch (const JsonError&) { rejected=true; }
        CHECK(rejected);
    }
    scene.set("network",Json::parse(R"({"snapshotRate":120,"bytesPerSecond":4096,"maxSnapshotBytes":120000})"));
    Loop fast(scene);
    auto& c=fast.add({});
    fast.run(1);
    CHECK(c.ready());
    CHECK(c.replica().stats().snapshots<=60);
}

TEST(visual_range_owner_rpc_and_reentry) {
    auto scene=smallScene();
    scene.set("replication",Json::parse(R"([
      {"target":"beacon","owner":"alice","key":"Pose.pos","binding":"LocalTransform.position","visual":"sphere","radius":5,"priority":3,"type":"vec3","read":"public","write":"owner","min":-100,"max":100,"initial":[30,1,0]},
      {"target":"beacon","owner":"alice","key":"Lamp.level","read":"public","write":"server","min":0,"max":100,"initial":7}
    ])"));
    scene.set("rpc",Json::parse(R"([{"name":"moveBeacon","event":"moved","target":"beacon","field":"Pose.pos","cooldownTicks":120,"burst":1}])"));
    Loop w(scene);
    auto& owner=w.add({20,5,1},"alice");
    auto& observer=w.add({20,5,1},"bob");
    w.run(1);
    auto& host=w.server.entities();
    const auto id=host.find("beacon");
    CHECK(id && owner.entityByName("beacon")==id);
    CHECK(!observer.entityByName("beacon") && !observer.fieldValue(id,"Lamp.level"));
    CHECK(owner.callRpc(id,"moveBeacon",Json::parse("[1,1,0]")));
    CHECK(owner.callRpc(id,"moveBeacon",Json::parse("[25,1,0]")));
    w.run(.5);
    CHECK(observer.entityByName("beacon")==id);
    CHECK(w.server.stats().rpcRateLimited==1);
    auto first=observer.replica().incarnation(id);
    auto policy=replica::EcsFields::read(Json::parse(R"({"replication":[
      {"key":"Pose.pos","binding":"LocalTransform.position","type":"vec3","read":"public","write":"server","min":-100,"max":100,"initial":[0,0,0]}
    ]})"));
    auto local=observer.trackMirror(id,policy);
    CHECK(local!=kNullEntity);
    CHECK(host.set(id,"Pose.pos",Json::parse("[30,1,0]")));
    w.run(.5);
    CHECK(!observer.replica().exists(id) && !observer.mirrors().world().alive(local));
    CHECK(host.set(id,"Lamp.level",Json::parse("81")));
    auto& late=w.add({20,5,1},"charlie");
    w.run(.5);
    CHECK(!late.replica().exists(id) && !observer.fieldValue(id,"Lamp.level"));
    CHECK(!host.setInterest(id,-1,1) && !host.setInterest(id,0,0));
    CHECK(host.setInterest(id,0,2));
    w.run(.5);
    CHECK(observer.replica().incarnation(id)!=first);
    CHECK(observer.fieldValue(id,"Lamp.level").value_or(Json{}).integer()==81);
    CHECK(late.fieldValue(id,"Lamp.level").value_or(Json{}).integer()==81);
    CHECK(host.setInterest(id,5));
    CHECK(host.setOwner(id,observer.replica().slot()));
    w.run(.5);
    CHECK(!owner.replica().exists(id) && !late.replica().exists(id));
    CHECK(observer.entityByName("beacon")==id);
    CHECK(host.unbind(id) && !host.setInterest(id,5));
}

TEST(visual_interest_policy_validation) {
    for (auto options:{R"("radius":0.099)",R"("priority":10.01)",R"("radius":1025)",
                       R"("priority":0)",R"("radius":"1")",R"("priority":true)"}) {
        auto config=Json::parse(std::string(R"({"replication":[{"key":"Pose.pos","type":"vec3","read":"public","write":"server","min":-20,"max":20,"initial":[0,1,0],"binding":"Transform.pos","visual":"box",)")+options+"}]}");
        bool rejected=false;
        try { replica::EcsFields::read(config); } catch (const std::runtime_error&) { rejected=true; }
        CHECK(rejected);
    }
    bool rejected=false;
    try { replica::EcsFields::read(Json::parse(R"({"replication":[{"key":"Lamp.level","read":"public","write":"server","min":0,"max":10,"initial":1,"priority":2}]})")); }
    catch (const std::runtime_error&) { rejected=true; }
    CHECK(rejected);
}

TEST(prefab_playback_late_join) {
    using F=replica::EcsEntities;
    auto scene=smallScene();
    scene.set("prefabs",Json::parse(R"([{"id":"wind","parts":[{"model":"mill.gltf"},{"sprite":"sign.png","parent":0}]}])"));
    scene.set("replication",Json::parse(R"([{"target":"mill","owner":"alice","key":"Pose.pos","binding":"LocalTransform.position","visual":"prefab","prefab":"wind","clip":"Run","type":"vec3","read":"public","write":"owner","min":-20,"max":20,"initial":[0,1,2]}])"));
    scene.set("rpc",Json::parse(R"([{"name":"moveMill","target":"mill","field":"Pose.pos","event":"moved"}])"));
    CHECK(!staticPart(scene).has("prefabs"));
    CHECK(replica::readPrefabs(scene).at("wind")[1].sprite);
    for (auto bad:{R"([{"id":"wind","parts":[{"model":"../escape"}]}])",
                   R"([{"id":"wind","parts":[{"sprite":"sign.png","parent":0}]}])"}) {
        auto copy=scene;
        copy.set("prefabs",Json::parse(bad));
        bool rejected=false;
        try { replica::readPrefabs(copy); } catch (const std::runtime_error&) { rejected=true; }
        CHECK(rejected);
    }
    Loop w(scene);
    auto& a=w.add({20,5,1},"alice");
    w.run(1);
    auto& host=w.server.entities();
    auto id=host.find("mill");
    auto data=[&](auto& c){return c.replica().latest(id,F::Playback).s;};
    CHECK(a.replica().sample(id,F::Shape).i==int(F::Visual::Prefab));
    auto initial=replica::ReplicaPlayback::decode(data(a));
    CHECK(initial && initial->prefab=="wind" && initial->clip.name=="Run");
    CHECK(a.callRpc(id,"moveMill",Json::parse("[1,2,3]")));
    w.run(.5);
    CHECK(!host.play(id,"Stop",9));
    CHECK(host.play(id,"Stop",.5f,false,.4f));
    w.run(.5);
    auto& b=w.add();
    w.run(1);
    CHECK(data(a)==data(b));
    auto late=replica::ReplicaPlayback::decode(data(b));
    CHECK(late && late->clip.name=="Stop" && late->previous.name=="Run");
    CHECK(!late->clip.loop && late->clip.tick>late->previous.tick && late->fade==.4f);
    CHECK(late->clip.time(1,2)==.5f && late->clip.time(6,2)==2);
    CHECK(!replica::ReplicaPlayback::decode(data(b)+"x"));
    CHECK(host.unbind(id));
    w.run(1);
    CHECK(!b.entityByName("mill"));
}

TEST(public_ecs_visuals_interpolate_and_hide_private_members) {
    using F = replica::EcsEntities;
    auto scene = smallScene();
    auto fields = Json::parse(R"([
      {"target":"gate","key":"Pose.pos","binding":"LocalTransform.position","visual":"box","type":"vec3","read":"public","write":"server","min":-20,"max":20,"initial":[0,1,2]},
      {"target":"gate","key":"Pose.rot","binding":"LocalTransform.rotation","type":"quat","read":"public","write":"server","min":-1,"max":1,"initial":[0,0,0,1]},
      {"target":"gate","key":"Pose.size","binding":"LocalTransform.scale","type":"vec3","read":"public","write":"server","min":0,"max":10,"initial":[1,2,3]},
      {"target":"orb","key":"Pose.pos","binding":"Transform.pos","visual":"sphere","type":"vec3","read":"public","write":"server","min":-20,"max":20,"initial":[-1,2,1]},
      {"target":"orb","key":"Pose.yaw","binding":"Transform.yaw","type":"float","read":"owner","write":"server","min":0,"max":0.99,"initial":0.25}
    ])");
    scene.set("replication",fields);
    Loop w(scene);
    auto& a = w.add();
    auto& b = w.add();
    w.run(1);
    auto gate = a.entityByName("gate"), orb = b.entityByName("orb");
    CHECK(gate && orb && b.entityByName("gate")==gate);
    auto& r = a.replica();
    CHECK(r.sample(gate,F::Shape).i==int(F::Visual::Box));
    CHECK(r.sample(orb,F::Shape).i==int(F::Visual::Sphere));
    CHECK(std::abs(r.sample(orb,F::Orientation).f[1])<.001f);
    CHECK(std::abs(r.sample(gate,F::Scale).f[2]-3)<.01f);
    auto& host = w.server.entities();
    CHECK(host.set(gate,"Pose.pos",Json::parse("[10,1,2]")));
    CHECK(host.set(gate,"Pose.rot",Json::parse("[0,1,0,1]")));
    bool interpolated=false;
    for(int i=0;i<30;++i) {
        w.frame();
        auto x = r.sample(gate,F::Position).f[0];
        if (x>.01f && x<9.99f) interpolated=true;
    }
    CHECK(interpolated);
    CHECK(std::abs(b.replica().sample(gate,F::Position).f[0]-10)<.01f);
    CHECK(std::abs(r.sample(gate,F::Orientation).f[1]-.7071f)<.002f);
    CHECK(host.set(gate,"Pose.size",Json::parse("[0,1,2]")));
    w.run(.5);
    CHECK(!r.sample(gate,F::Shape).i);
    CHECK(host.unbind(gate));
    w.run(.5);
    CHECK(!r.exists(gate) && !b.replica().exists(gate));
    auto row = fields[size_t(0)];
    row.erase("target");
    for (auto key : {"read","visual","binding"}) {
        auto bad = row;
        bad.set(key, Json::string(std::string(key)=="read" ? "owner" : std::string(key)=="visual" ? "unknown" : "LocalTransform.scale"));
        Json rows = Json::array(), config = Json::object();
        rows.push(bad);
        config.set("replication",rows);
        bool rejected=false;
        try { replica::EcsFields::read(config); } catch (const std::runtime_error&) { rejected=true; }
        CHECK(rejected);
    }
}

TEST(owner_rpc_replies_events_and_lua) {
    auto scene=smallScene();
    scene.set("replication",Json::parse(R"([
      {"key":"Ready.flag","type":"bool","read":"public","write":"owner","min":0,"max":1,"initial":false},
      {"target":"gate","owner":"alice","key":"Gate.power","read":"owner","write":"owner","min":0,"max":10,"initial":0},
      {"target":"gate","owner":"alice","key":"Gate.secret","read":"server","write":"server","min":0,"max":10,"initial":0}
    ])"));
    auto methods=Json::parse(R"([
      {"name":"setPower","target":"gate","field":"Gate.power","event":"powerChanged"},
      {"name":"ready","field":"Ready.flag","event":"readyChanged"}
    ])");
    scene.set("rpc",methods);
    CHECK(!staticPart(scene).has("rpc"));
    auto explicitPlayer=scene;
    explicitPlayer.set("rpc",Json::parse(R"([{"name":"ready","target":"","field":"Ready.flag","event":"readyChanged"}])"));
    CHECK(replica::RpcCatalog(explicitPlayer).call("ready")!=nullptr);
    Loop w(scene);
    auto& a=w.add({20,5,1},"alice");
    auto& b=w.add({20,5,1},"bob");
    w.run(1);
    auto id=a.entityByName("gate");
    auto slot=a.replica().slot();
    CHECK(id && !b.callRpc(id,"setPower",Json::parse("4")));
    auto seq=a.callRpc(id,"setPower",Json::parse("4"));
    CHECK(seq && !a.callRpc(id,"bad.name",Json::parse("5")));
    w.run(.5);
    auto command=w.server.takeRpc(slot),reply=a.takeRpc(),event=a.takeRpc();
    CHECK(command && command->request==seq && command->name=="setPower" && command->value.integer()==4);
    CHECK(reply && reply->accepted && !reply->event && reply->request==seq);
    CHECK(event && event->event && event->request==seq && event->name=="powerChanged" && event->value.integer()==4);
    CHECK(!b.takeRpc() && !b.fieldValue(id,"Gate.power"));
    CHECK(!w.server.emitEvent(id,"powerChanged",Json::parse("11")));
    CHECK(!w.server.emitEvent(id,"unlisted",Json::parse("2")));
    CHECK(a.callRpc(id,"setPower",Json::parse("11")));
    CHECK(a.callRpc(id,"setPower",Json::string("2")));
    CHECK(a.callRpc(id,"unknown",Json::parse("2")));
    CHECK(a.callRpc(a.own(),"setPower",Json::parse("3")));
    w.run(.5);
    for (int i=0;i<4;++i) {
        auto refused=a.takeRpc();
        CHECK(refused && !refused->accepted && !refused->event);
    }
    CHECK(!a.takeRpc() && !w.server.takeRpc(slot));
    auto power=[&]{return w.server.entities().value(id,"Gate.power").value_or(Json{}).integer();};
    CHECK(power()==4);

    auto vm=std::unique_ptr<lua_State,decltype(&lua_close)>(luaL_newstate(),lua_close);
    auto* L=vm.get();
    auto script=[&](const char* code) {
        const auto status=luaL_dostring(L,code);
        if (status!=LUA_OK) std::fprintf(stderr,"RPC Lua: %s\n",lua_tostring(L,-1));
        CHECK(status==LUA_OK && lua_toboolean(L,-1));
        lua_settop(L,0);
    };
    lua_pushinteger(L,a.own());lua_setglobal(L,"hero");
    lua_pushinteger(L,id);lua_setglobal(L,"gate");
    lua_pushinteger(L,slot);lua_setglobal(L,"slot");
    replica::openRpcClient(L,a);
    script("seq=rpc.call(hero,'ready',true) return seq>0 and rpc.call(hero,'ready',{1,2,x=3})==nil");
    w.run(.5);
    script("local r,e=rpc.take(),rpc.take() return r.accepted and r.request==seq and e.event and e.value");
    replica::openRpcServer(L,w.server);
    script("local m=rpc.take(slot) return m.name=='ready' and m.value and rpc.emit(gate,'powerChanged',8)");
    w.run(.5);
    replica::openRpcClient(L,a);
    script("local e=rpc.take() return e.event and e.value==8 and e.request==0 and e.object==gate");
    CHECK(power()==4 && !b.takeRpc());

    auto previous=w.server.replica().ownerLease(id);
    auto forged=replica::encodeRpc({id,previous,1,"setPower",Json::parse("9")});
    b.replica().send(kChannelRpc,forged); // even a known token cannot impersonate another slot
    a.replica().send(kChannelRpc,forged); // duplicate sequence
    w.run(.5);
    CHECK(power()==4 && !w.server.takeRpc(slot));
    CHECK(w.server.emitEvent(id,"powerChanged",Json::parse("5")));
    CHECK(a.callRpc(id,"setPower",Json::parse("9")));
    CHECK(w.server.entities().setOwner(id,b.replica().slot()));
    w.run(.5);
    CHECK(!a.takeRpc() && !b.takeRpc() && power()==4);
    CHECK(b.callRpc(id,"setPower",Json::parse("6")));
    w.run(.5);
    CHECK(power()==6);

    for (const auto& bad : {R"({"name":"set","target":"gate","field":"Gate.secret","event":"e"})",
                            R"({"name":"set","field":"Ready.flag","event":"bad name"})"}) {
        auto rows=Json::array();rows.push(Json::parse(bad));
        scene.set("rpc",rows);
        bool rejected=false;
        try { PlaceServer invalid(scene); } catch (const std::exception&) { rejected=true; }
        CHECK(rejected);
    }
}

TEST(owner_rpc_server_tick_limits) {
    auto scene=smallScene();
    scene.set("replication",Json::parse(R"([
      {"key":"Bag.slot","read":"owner","write":"owner","min":0,"max":10,"initial":0},
      {"target":"gate","owner":"alice","key":"Bag.slot","read":"owner","write":"owner","min":0,"max":10,"initial":0},
      {"key":"Bag.free","read":"owner","write":"owner","min":0,"max":10,"initial":0}
    ])"));
    auto methods=Json::parse(R"([
      {"name":"pick","field":"Bag.slot","event":"picked","cooldownTicks":60,"burst":2},
      {"name":"open","target":"gate","field":"Bag.slot","event":"opened","cooldownTicks":3600},
      {"name":"free","field":"Bag.free","event":"changed","cooldownTicks":0,"burst":1}
    ])");
    scene.set("rpc",methods);
    Loop w(scene);
    w.server.setReconnectSeconds(20);
    auto& a=w.add({},"alice");
    auto& b=w.add({},"bob");
    w.run(1);
    auto gate=a.entityByName("gate"),hero=a.own();
    auto slot=a.replica().slot();
    auto call=[](PlaceClient& c,replica::ObjectId id,const char* method,int n) {
        auto seq=c.callRpc(id,method,Json::number(int64_t(n)));
        CHECK(seq);
        return seq;
    };
    auto expect=[](PlaceClient& c,uint32_t seq,bool accepted) {
        auto reply=c.takeRpc();
        CHECK(reply && reply->request==seq && !reply->event && reply->accepted==accepted);
        if (accepted) {
            auto event=c.takeRpc();
            CHECK(event && event->request==seq && event->event);
        }
    };
    auto bad=call(a,hero,"pick",11);
    auto first=call(a,hero,"pick",1);
    auto second=call(a,hero,"pick",2);
    auto denied=call(a,hero,"pick",3);
    auto malformed=call(a,hero,"pick",11);
    auto wrong=call(a,gate,"pick",4);
    auto independent=call(a,gate,"open",5);
    auto bob=call(b,b.own(),"pick",6);
    w.frame();
    expect(a,bad,false);
    expect(a,first,true);
    expect(a,second,true);
    expect(a,denied,false);
    expect(a,malformed,false);
    expect(a,wrong,false);
    expect(a,independent,true);
    expect(b,bob,true);
    CHECK(!a.takeRpc() && w.server.stats().rpcRateLimited==1);
    for (auto seq:{first,second,independent}) {
        auto message=w.server.takeRpc(slot);
        CHECK(message && message->request==seq);
    }
    CHECK(!w.server.takeRpc(slot));
    CHECK(w.server.playerField(b.replica().slot(),"Bag.slot")==6);
    CHECK(a.requestField("Bag.slot",7));
    CHECK(a.requestValue(hero,"Bag.slot",Json::parse("8")));
    CHECK(a.requestValue(gate,"Bag.slot",Json::parse("9")));
    CHECK(a.requestField("Bag.free",10));
    w.frame();
    CHECK(w.server.playerField(slot,"Bag.slot")==2 && w.server.playerField(slot,"Bag.free")==10);
    auto gateValue=[&]{return w.server.entities().value(gate,"Bag.slot").value_or(Json{}).integer();};
    CHECK(gateValue()==5 && w.server.stats().rpcRateLimited==1);

    for (int i=0;i<57;++i) w.frame();
    auto early=call(a,hero,"pick",4); // 59 ticks since first spend
    w.frame();
    expect(a,early,false);
    auto refilled=call(a,hero,"pick",4);
    auto empty=call(a,hero,"pick",5);
    w.frame();
    expect(a,refilled,true);
    expect(a,empty,false);
    CHECK(w.server.playerField(slot,"Bag.slot")==4 && w.server.stats().rpcRateLimited==3);
    auto closed=call(a,gate,"open",7);
    w.frame();
    expect(a,closed,false);
    CHECK(gateValue()==5 && w.server.stats().rpcRateLimited==4);

    CHECK(w.server.entities().setOwner(gate,b.replica().slot()));
    w.run(.1);
    auto moved=call(b,gate,"open",7);
    w.frame();
    expect(b,moved,true);
    CHECK(w.server.entities().setOwner(gate,slot));
    w.run(.1);
    auto back=call(a,gate,"open",8);
    w.frame();
    expect(a,back,true);
    CHECK(gateValue()==8);
    w.server.replica().kick(slot);
    w.run(.1);
    auto& resumed=w.add({},"alice");
    w.run(.25);
    CHECK(resumed.own()==hero);
    auto again=call(resumed,hero,"pick",9);
    auto twice=call(resumed,hero,"pick",10);
    w.frame();
    expect(resumed,again,true);
    expect(resumed,twice,true);
    CHECK(w.server.playerField(resumed.replica().slot(),"Bag.slot")==10);

    auto rejects=[&](Json rows) {
        scene.set("rpc",rows);
        try { (void)replica::RpcCatalog(scene); } catch (const JsonError&) { return true; }
        return false;
    };
    for (const auto& pair:std::vector<std::pair<std::string,std::string>>{
            {"cooldownTicks","-1"},{"cooldownTicks","3601"},{"cooldownTicks","0"},
            {"cooldownTicks","1.5"},{"cooldownTicks","false"},{"burst","0"},{"burst","17"},
            {"burst","1.5"},{"burst","null"},{"burst",R"("2")"}}) {
        auto row=methods[size_t(0)];
        row.set(pair.first,Json::parse(pair.second));
        auto rows=Json::array();
        rows.push(row);
        CHECK(rejects(rows));
    }
    auto alias=Json::parse(R"({"name":"alias","field":"Bag.slot","event":"other"})");
    methods.push(alias);
    CHECK(rejects(methods));

    replica::RpcBucket bucket;
    CHECK(bucket.spend(1,1,1,10,2) && bucket.spend(1,1,1,10,2));
    CHECK(bucket.spend(1,1,16,10,2) && bucket.spend(1,1,21,10,2)); // partial interval retained
    CHECK(bucket.spend(1,1,300,10,2) && bucket.spend(1,1,300,10,2));
    CHECK(!bucket.spend(1,1,309,10,2) && bucket.spend(1,1,310,10,2)); // idle time capped
}

TEST(owner_prediction_replays_assignments_and_retires_lease) {
    auto scene=smallScene();
    scene.set("replication",Json::parse(R"([
        {"target":"gate","owner":"alice","key":"Pose.pos","binding":"LocalTransform.position","type":"vec3","read":"public","write":"owner","min":-20,"max":20,"initial":[1,2,3],"visual":"box","prediction":true},
        {"target":"gate","owner":"alice","key":"Gate.open","type":"bool","read":"owner","write":"owner","min":0,"max":1,"initial":false,"prediction":true}
    ])"));
    Loop w(scene);
    auto& a=w.add({80,0,0},"alice");
    auto& b=w.add({20,0,0},"bob");
    auto& host=w.server.entities();
    w.run(1);
    auto id=host.find("gate");
    auto policy=replica::EcsFields::read(Json::parse(R"({"replication":[
        {"key":"Pose.pos","binding":"LocalTransform.position","type":"vec3","read":"public","write":"owner","min":-20,"max":20,"initial":[1,2,3]}
    ]})"));
    auto e=a.trackMirror(id,policy);
    auto x=[&] { return a.fieldValue(id,"Pose.pos").value_or(Json{})[size_t(0)].integer(); };
    CHECK(!a.requestValue(id,"Pose.pos",Json::parse("[999,0,0]")));
    CHECK(a.requestValue(id,"Pose.pos",Json::parse("[4,5,6]")));
    CHECK(a.requestValue(id,"Gate.open",Json::fromBool(true)));
    CHECK(a.predictionStats().pending==2 && x()==4);
    std::array<float,4> p{},q{},s{};
    b.applyVisualPrediction(id,p,q,s);
    CHECK(p[0]==0);
    a.applyVisualPrediction(id,p,q,s);
    CHECK(p[0]==4 && p[1]==5 && p[2]==6);
    CHECK(a.fieldValue(id,"Gate.open").value_or(Json{}).boolean() && !b.fieldValue(id,"Gate.open"));
    CHECK(a.mirrors().world().has<LocalTransform>(e) &&
          a.mirrors().world().tryGetConst<LocalTransform>(e)->position.x==4_fx);
    CHECK(host.value(id,"Pose.pos").value_or(Json{})[size_t(0)].integer()==1);
    w.run(.05);
    CHECK(a.requestValue(id,"Pose.pos",Json::parse("[7,8,9]")));
    for (int i=0;i<35;++i) { w.frame(); CHECK(x()==7); }
    CHECK(a.predictionStats().pending==0 && a.predictionStats().replays>0);
    CHECK(b.fieldValue(id,"Pose.pos").value_or(Json{})[size_t(0)].integer()==7);
    CHECK(a.requestValue(id,"Pose.pos",Json::parse("[3,4,5]")));
    CHECK(host.setOwner(id,b.replica().slot()));
    w.run(.6);
    CHECK(a.predictionStats().pending==0 && x()==7 && !a.fieldValue(id,"Gate.open"));
    CHECK(b.requestValue(id,"Gate.open",Json::fromBool(false)));
    CHECK(!b.fieldValue(id,"Gate.open").value_or(Json{}).boolean(true));
}

TEST(typed_entity_replication_tracks_native_components) {
    auto scene = smallScene();
    scene.set("replication", Json::parse(R"([
      {"key":"Player.flag","type":"bool","read":"public","write":"owner","min":0,"max":1,"initial":false},
      {"target":"gate","owner":"alice","key":"Pose.pos","binding":"LocalTransform.position","type":"vec3","read":"public","write":"owner","min":-20,"max":20,"initial":[1,2,3]},
      {"target":"gate","owner":"alice","key":"Pose.rot","binding":"LocalTransform.rotation","type":"quat","read":"public","write":"owner","min":-1,"max":1,"initial":[0,0,0,1]},
      {"target":"gate","owner":"alice","key":"Gate.label","type":"string","read":"owner","write":"owner","min":0,"max":0,"initial":"личное"},
      {"target":"gate","owner":"alice","key":"Gate.uv","type":"vec2","read":"public","write":"server","min":0,"max":1,"initial":[0.2,0.5]},
      {"target":"gate","owner":"alice","key":"Gate.speed","type":"float","read":"public","write":"owner","min":-1,"max":1,"initial":0.25}
    ])"));
    Loop w(scene);
    auto& a = w.add({20,5,1},"alice");
    auto& b = w.add({20,5,1},"bob");
    auto& host = w.server.entities();
    auto& world = w.server.world();
    w.run(1);
    auto id = host.find("gate");
    auto e = host.entity(id);
    CHECK(world.alive(e) && a.entityByName("gate") == id && b.entityByName("gate") == id);
    CHECK(world.get<LocalTransform>(e).position.z == 3_fx);
    auto read = [&](PlaceClient& c,const char* key) { return c.fieldValue(id,key).value_or(Json{}); };
    CHECK(read(a,"Gate.label").str() == "личное" && !b.fieldValue(id,"Gate.label"));
    CHECK(!b.requestValue(id,"Pose.pos",Json::parse("[0,0,0]")));
    CHECK(a.requestValue(id,"Pose.pos",Json::parse("[2,3,4]")));
    CHECK(a.requestValue(id,"Pose.rot",Json::parse("[0,2,0,2]")));
    CHECK(a.requestValue(id,"Gate.label",Json::string("open")));
    CHECK(a.requestValue(id,"Gate.speed",Json::parse("-0.125")));
    CHECK(a.requestValue(a.own(),"Player.flag",Json::fromBool(true)));
    CHECK(host.set(id,"Gate.uv",Json::parse("[0.5,1]")));
    w.run(.5);
    CHECK(world.get<LocalTransform>(e).position.x == 2_fx);
    CHECK(std::abs(world.get<LocalTransform>(e).rotation.y.toDouble()-.707107)<.0001);
    CHECK(read(b,"Pose.pos").dump(-1) == "[2,3,4]");
    CHECK(std::abs(read(b,"Pose.rot")[size_t(3)].toDouble()-.707107)<.0001);
    CHECK(host.value(id,"Gate.speed").value_or(Json{}).toDouble()==-.125);
    CHECK(w.server.playerValue(a.replica().slot(),"Player.flag").value_or(Json{}).boolean());
    CHECK(read(b,"Gate.speed").toDouble()==-.125 && read(b,"Gate.uv").dump(-1)=="[0.5,1]");
    CHECK(b.fieldValue(a.own(),"Player.flag").value_or(Json{}).boolean());
    CHECK(read(a,"Gate.label").str()=="open" && !b.fieldValue(id,"Gate.label"));
    auto before=w.server.stats().badMessages;
    CHECK(a.requestValue(id,"Pose.pos",Json::parse("[0,0,21]")));
    CHECK(a.requestValue(id,"Pose.rot",Json::parse("[0,0,0,0]")));
    CHECK(a.requestValue(id,"Gate.speed",Json::fromBool(true)));
    CHECK(a.requestValue(id,"Gate.speed",Json::numberText("1e")));
    CHECK(a.requestValue(id,"Gate.speed",Json::numberText("1e9999")));
    CHECK(a.requestValue(id,"Gate.uv",Json::parse("[0,0]")));
    CHECK(a.requestValue(id,"Gate.label",Json::string(std::string(300,'x'))));
    CHECK(a.requestValue(id,"Pose.pos",Json::parse("[1,2]")));
    w.run(.5);
    CHECK(w.server.stats().badMessages==before+8);
    CHECK(world.get<LocalTransform>(e).position.x==2_fx);
    world.get<LocalTransform>(e).position.y=8_fx;
    CHECK(a.requestValue(id,"Gate.label",Json::string("stale")));
    CHECK(host.setOwner(id,b.replica().slot()));
    w.run(.5);
    CHECK(!a.fieldValue(id,"Gate.label") && read(b,"Gate.label").str()=="open");
    CHECK(read(a,"Pose.pos").dump(-1)=="[2,8,4]");
    CHECK(!a.requestValue(id,"Gate.label",Json::string("old")));
    CHECK(b.requestValue(id,"Gate.label",Json::string("new")));
    w.run(.5);
    CHECK(read(b,"Gate.label").str()=="new");
    world.destroy(e);
    auto replacement = world.create();
    world.add<Transform>(replacement).pos.x=9_fx;
    w.run(.5);
    CHECK(!a.entityByName("gate") && !b.entityByName("gate") && !host.find("gate"));
    auto policy = replica::EcsFields::read(Json::parse(R"({"replication":[
      {"key":"Pose.pos","binding":"Transform.pos","type":"vec3","read":"public","write":"server","min":-20,"max":20,"initial":[0,0,0]}
    ]})"));
    CHECK(policy.sync(world,replacement));
    std::string shared, owner;
    CHECK(policy.project(shared,owner));
    auto existing = host.bind(replacement,"existing",policy);
    w.run(.5);
    CHECK(existing && a.fieldValue(existing,"Pose.pos").value_or(Json{}).dump(-1)=="[9,0,0]");
    World mirror;
    auto local = mirror.create();
    mirror.add<Transform>(local);
    CHECK(policy.applyToMirror(mirror,local,"Pose.pos",a.fieldValue(existing,"Pose.pos").value_or(Json{})));
    CHECK(mirror.get<Transform>(local).pos.x==9_fx);
    CHECK(!policy.applyToMirror(mirror,local,"Pose.pos",Json::parse("[0,1,50]")));
    CHECK(!policy.applyToMirror(mirror,local,"Owner.player",Json::number(int64_t(2))));
    CHECK(a.trackMirror(a.own(),policy)==kNullEntity);
    CHECK(a.trackMirror(existing,{})==kNullEntity);
    auto tracked = a.trackMirror(existing,policy);
    const auto& view = a.mirrors().world();
    CHECK(view.alive(tracked) && view.has<Transform>(tracked));
    CHECK(view.tryGetConst<Transform>(tracked)->prevPos.x==9_fx);
    CHECK(a.trackMirror(existing,policy)==kNullEntity && a.mirrors().entity(existing)==tracked);
    CHECK(host.set(existing,"Pose.pos",Json::parse("[3,4,5]")));
    w.run(.5);
    CHECK(view.tryGetConst<Transform>(tracked) && view.tryGetConst<Transform>(tracked)->pos.x==3_fx);
    CHECK(view.tryGetConst<Transform>(tracked)->prevPos.x==9_fx);
    a.untrackMirror(existing);
    CHECK(!view.alive(tracked) && world.alive(replacement));
    tracked = a.trackMirror(existing,policy);
    CHECK(view.alive(tracked));
    CHECK(world.get<Transform>(replacement).pos.x==3_fx);
    world.remove<Transform>(replacement);
    w.run(.5);
    CHECK(!host.find("existing") && world.alive(replacement) && !a.entityByName("existing"));
    CHECK(!view.alive(tracked) && a.mirrors().entity(existing)==kNullEntity);
}

TEST(ecs_mirrors_revoke_private_components_and_reject_invalid_updates) {
    Loop w(smallScene());
    auto& a = w.add({20,5,1},"alice");
    auto& b = w.add({20,5,1},"bob");
    w.run(1);
    auto& host = w.server.entities();
    auto& world = w.server.world();
    auto e = world.create();
    world.add<Transform>(e).pos.x=2_fx;
    world.add<LocalTransform>(e).position.z=4_fx;
    auto policy = replica::EcsFields::read(Json::parse(R"({"replication":[
        {"key":"Pose.pos","binding":"Transform.pos","type":"vec3","read":"public","write":"server","min":-20,"max":20,"initial":[0,0,0]},
        {"key":"Pose.secret","binding":"LocalTransform.position","type":"vec3","read":"owner","write":"server","min":-20,"max":20,"initial":[0,0,0]},
        {"key":"Pose.hidden","binding":"Rotation","type":"quat","read":"server","write":"server","min":-1,"max":1,"initial":[0,0,0,1]}
    ]})"));
    world.add<Rotation>(e);
    auto id = host.bind(e,"item",policy);
    CHECK(id && host.setOwner(id,a.replica().slot()));
    w.run(.5);
    auto first = a.trackMirror(id,policy);
    auto second = b.trackMirror(id,policy);
    const auto& aw = a.mirrors().world();
    const auto& bw = b.mirrors().world();
    CHECK(aw.has<LocalTransform>(first) && aw.tryGetConst<LocalTransform>(first)->position.z==4_fx);
    CHECK(!aw.has<Rotation>(first) && !bw.has<LocalTransform>(second) && bw.has<Transform>(second));
    CHECK(host.setOwner(id,b.replica().slot()));
    w.run(.5);
    auto next = a.mirrors().entity(id);
    CHECK(!aw.alive(first) && aw.has<Transform>(next) && !aw.has<LocalTransform>(next));
    CHECK(!bw.alive(second) && bw.has<LocalTransform>(b.mirrors().entity(id)));
    b.forgetPrivateState();
    CHECK(b.mirrors().entity(id)==kNullEntity);
    CHECK(host.unbind(id));
    auto other = host.bind(e,"item",policy);
    w.run(.5);
    CHECK(other && !aw.alive(next) && a.mirrors().entity(other)==kNullEntity);
    replica::EcsMirrors mirrors;
    std::string payload=R"({"Pose.pos":[1,2,3]})";
    auto handle = mirrors.track(other,1,policy,payload,nullptr);
    CHECK(mirrors.world().alive(handle));
    payload=R"({"Pose.pos":[1,2,999]})";
    mirrors.sync([&](auto,auto){return &payload;},[](auto){return nullptr;});
    CHECK(!mirrors.world().alive(handle) && mirrors.entity(other)==kNullEntity);
    CHECK(mirrors.track(other,1,policy,"{",nullptr)==kNullEntity);

    auto active = a.trackMirror(other,policy);
    auto lifetime = a.replica().incarnation(other);
    CHECK(aw.alive(active) && lifetime);
    for (int i=0; i<180; ++i) {
        world.get<Transform>(e).pos.x = realFromDouble(i%17);
        w.frame();
    }
    w.run(.5);
    CHECK(aw.has<Transform>(active) && aw.tryGetConst<Transform>(active)->pos.x==world.get<Transform>(e).pos.x);
    w.server.replica().setVisibleTo(other,a.replica().slot(),false);
    w.run(.5);
    CHECK(!a.replica().incarnation(other) && !aw.alive(active));
    w.server.replica().resetVisibility(other,a.replica().slot());
    w.run(.5);
    CHECK(a.replica().incarnation(other) && a.replica().incarnation(other)!=lifetime);
    CHECK(a.mirrors().entity(other)==kNullEntity);
}

TEST(ecs_field_policy_validates_and_filters_player_data) {
    auto scene = smallScene();
    const auto rules = Json::parse(R"([
        {"key":"Stats.score","read":"public","write":"server","min":-5,"max":100,"initial":1},
        {"key":"Team.ready","read":"public","write":"owner","min":0,"max":1,"initial":0},
        {"key":"Bag.slot","read":"owner","write":"owner","min":0,"max":8,"initial":2},
        {"key":"Host.secret","read":"server","write":"server","min":0,"max":100,"initial":73}
    ])");
    scene.set("replication", rules);
    CHECK(!staticPart(scene).has("replication"));
    Loop w(scene);
    auto& a = w.add({20,5,1}, "alice");
    auto& b = w.add();
    w.run(1);
    auto id = a.own();
    auto slot = a.replica().slot();
    CHECK(a.spawnCredits(id) == 3 && a.playerField(id, "Bag.slot") == 2);
    CHECK(!b.playerField(id, "Bag.slot") && !a.playerField(id, "Host.secret"));
    CHECK(b.replica().latest(id, Schema::kCharFields).s.find("Bag") == std::string::npos);
    CHECK(w.server.playerField(slot, "Host.secret") == 73);
    CHECK(w.server.setPlayerField(slot, "Stats.score", -4));
    CHECK(!w.server.setPlayerField(slot, "Stats.score", 101));
    CHECK(a.requestField("Bag.slot", 7) && a.requestField("Team.ready", 1));
    CHECK(a.requestField("Stats.score", 17) && a.requestField("Host.secret", 0));
    CHECK(a.requestField("Bag.slot", 9) && a.requestField("Bogus.key", 0));
    b.replica().send(kChannelField, net::Bytes(4, 0));
    ByteWriter forged;
    forged.u64(0); forged.str("Bag.slot"); forged.i64(4);
    b.replica().send(kChannelField, forged.buf);
    w.run(.5);
    CHECK(w.server.stats().badMessages == 6);
    CHECK(b.playerField(id, "Stats.score") == -4 && b.playerField(id, "Team.ready") == 1);
    CHECK(a.playerField(id, "Bag.slot") == 7 && b.playerField(b.own(), "Bag.slot") == 2);
    CHECK(!b.playerField(id, "Bag.slot") && w.server.playerField(slot, "Host.secret") == 73);
    w.server.replica().setVisibleTo(id, slot, false);
    w.run(.5);
    CHECK(!a.playerField(id, "Bag.slot") && !a.requestField("Bag.slot", 3));
    w.server.replica().resetVisibility(id, slot);
    w.run(.5);
    CHECK(a.playerField(id, "Bag.slot") == 7);
    auto& resumed = w.add({20,5,1}, "alice");
    w.run(1);
    CHECK(resumed.own() == id && resumed.playerField(id, "Bag.slot") == 7);
    CHECK(!a.playerField(id, "Bag.slot") && !b.playerField(id, "Bag.slot"));
    auto rejects = [&](Json rows) {
        scene.set("replication", rows);
        try { (void)replica::EcsFields::read(scene); } catch (const std::exception&) { return true; }
        return false;
    };
    Json full = Json::array();
    for (int i = 0; i < 32; ++i) {
        auto row = rules[size_t(0)];
        row.set("key", Json::string(std::string(60, 'x') + ".f" + std::to_string(i)));
        full.push(row);
    }
    scene.set("replication", full);
    auto fields = replica::EcsFields::read(scene);
    std::string shared, owner;
    CHECK(fields.project(shared, owner) && shared.size() <= 4096 && Json::parse(shared).size() == 32);
    CHECK(owner.empty() && !fields.project(shared, owner));
    // Public predicted values also travel in the reliable owner envelope.
    Json bulky=Json::array();
    for (int i=0;i<13;++i) {
        auto item=rules[size_t(1)];
        item.set("key",Json::string("Team.label"+std::to_string(i)));
        item.set("type",Json::string("string"));
        item.set("initial",Json::string(""));
        item.set("prediction",Json::fromBool(true));
        bulky.push(item);
    }
    CHECK(rejects(bulky));
    full.push(rules[size_t(1)]);
    CHECK(rejects(full));
    auto duplicate = rules;
    duplicate.push(rules[size_t(0)]);
    CHECK(rejects(duplicate));
    auto row = rules[size_t(3)];
    row.set("write", Json::string("owner"));
    { auto rows=Json::array(); rows.push(row); CHECK(rejects(rows)); }
    row = rules[size_t(1)];
    row.set("initial", Json::numberText("0.5"));
    { auto rows=Json::array(); rows.push(row); CHECK(rejects(rows)); }
}

TEST(ecs_private_budget_follows_only_the_owner) {
    Loop w(smallScene());
    auto& a = w.add({20,5,1},"owner");
    auto& b = w.add();
    w.run(1);
    CHECK(a.ready() && b.ready() && a.own()!=b.own());
    CHECK(a.replica().exists(b.own()) && b.replica().exists(a.own()));
    CHECK(a.spawnCredits(a.own()) == 3 && b.spawnCredits(b.own()) == 3);
    CHECK(!a.spawnCredits(b.own()) && !b.spawnCredits(a.own()));
    auto id=a.own();
    auto slot=a.replica().slot();
    w.server.replica().setVisibleTo(id,slot,false);
    w.run(.5);
    CHECK(!a.spawnCredits(id));
    w.server.replica().resetVisibility(id,slot);
    w.run(.5);
    CHECK(a.own()==id && a.spawnCredits(id)==3);
    // An authenticated transport without a valid Replica Hello cannot replace a live player.
    auto [pending, silent]=net::makeLoopbackPair();
    CHECK(silent && w.server.attach(std::move(pending),"owner")!=0);
    w.run(.75);
    CHECK(a.ready() && w.server.characterOfPlayer("owner")==id && w.server.stats().replaced==0);
    a.spawnBox();
    b.replica().send(kChannelSpawnBox, net::Bytes(8,0));
    w.run(.1);
    CHECK(w.server.stats().spawned == 1 && w.server.stats().badMessages == 1);
    CHECK(a.spawnCredits(a.own()) == 2 && b.spawnCredits(b.own()) == 3);
    CHECK(!b.spawnCredits(a.own()));
}

TEST(spawn_box_messages_work_and_are_rate_limited) {
    Loop w(smallScene());
    auto& c = w.add();
    w.run(1);
    CHECK(c.ready());
    size_t base = w.bodiesSeen(c);
    for (int i = 0; i < 10; ++i) c.spawnBox();      // burst 3: 7 refused
    w.run(1.5);
    CHECK(w.server.stats().spawned == 3);
    CHECK(w.server.stats().spawnDenied == 7);
    CHECK(c.stats().spawnDenied == 7);
    CHECK(w.bodiesSeen(c) == base + 3);
    // 2 per second refill: 6 s later the bucket is full again (burst 3)
    w.run(6);
    for (int i = 0; i < 4; ++i) c.spawnBox();
    w.run(1);
    CHECK(w.server.stats().spawned == 6);
    // At most maxPerPlayer (5) of one player's boxes live: the oldest makes room.
    for (int k = 0; k < 4; ++k) { c.spawnBox(); w.run(0.6); }
    w.run(1);
    std::printf("    spawned %llu, refused %llu, bodies %zu (base %zu)\n", (unsigned long long)w.server.stats().spawned,
                (unsigned long long)w.server.stats().spawnDenied, w.server.bodies().size(), base);
    CHECK(w.server.bodies().size() == base + 5);
    CHECK(w.bodiesSeen(c) == base + 5);
    // A spawned box falls and lands (a real dynamic body; spawned ones stack in front of the player).
    auto ids = w.server.bodies();
    auto h = w.server.bodyHandle(ids.back());
    w.run(3);
    CHECK(w.server.scene().position(h).y < 2.5f && w.server.scene().position(h).y > 0.2f);
}

TEST(prediction_correction_small_on_static_ground) {
    // A walker far from the boxes circling on open ground: only quantization is left to correct.
    Json scene = smallScene();
    Json place = scene["place"];
    place.set("spawns", Json::parse("[[-20, 0.05, -20]]"));
    scene.set("place", place);
    Loop w(scene);
    auto& c = w.add({60, 20, 1});
    w.run(1);
    CHECK(c.ready());
    int t = 0;
    w.input = [&](size_t) {   // circles with runs and jumps, away from the boxes
        Input in;
        ++t;
        in.move.yaw = 3.9f + float(t) * 0.02f;
        in.move.moveZ = 1;
        in.move.run = (t / 120) % 2;
        in.move.jump = t % 100 == 0;
        return in;
    };
    w.run(15);
    const auto& s = c.stats();
    float d = dist(c.predicted().position, w.server.characterState(c.replica().slot())->position);
    std::printf("    %llu reconciles, %llu over 1 cm, mean %.5f m, max %.4f m; predicted vs server now %.3f m\n", (unsigned long long)s.reconciles,
                (unsigned long long)s.corrections, s.sumCorrection / double(std::max<uint64_t>(1, s.reconciles)), s.maxCorrection, d);
    CHECK(s.reconciles > 200);
    CHECK(s.maxCorrection < 0.02f);
    CHECK(s.corrections == 0);
}

namespace {
struct Share {
    uint64_t reconciles = 0, corrections = 0;
    double sum = 0;
    float max = 0;
    void add(const PlaceClientStats& s, const PlaceClientStats& from = {}) {
        reconciles += s.reconciles - from.reconciles;
        corrections += s.corrections - from.corrections;
        sum += s.sumCorrection - from.sumCorrection;
        max = std::max(max, s.maxCorrection);
    }
    double percent() const { return reconciles ? 100.0 * double(corrections) / double(reconciles) : 0; }
    double mean() const { return reconciles ? sum / double(reconciles) : 0; }
    void print(const char* what) const {
        std::printf("    %-26s %6llu reconciles, %5.2f %% over 1 cm, mean %.4f m, max %.3f m\n", what, (unsigned long long)reconciles, percent(), mean(), max);
    }
};
// A low kinematic platform (walkable from the ground by the step-up) shuttling 8 m along X, a box pile beside it.
Json riderScene() {
    std::string bodies = R"({"id": "ground", "motion": "static", "position": [0, -0.5, 0], "size": [80, 1, 80]},
        {"id": "platform", "motion": "kinematic", "position": [0, 0.125, -6], "size": [4, 0.25, 4], "color": [0.9, 0.6, 0.2]})";
    for (int i = 0; i < 12; ++i)
        bodies += ",{\"id\": \"b" + std::to_string(i) + "\", \"position\": [" + std::to_string(-6 + (i % 3) * 0.75) + ", " +
                  std::to_string(0.35 + (i / 6) * 0.7) + ", " + std::to_string(-6 + (i / 3 % 2) * 0.75) + "], \"size\": [0.7, 0.7, 0.7], \"density\": 200}";
    return Json::parse(R"({"tickRate": 60, "substeps": 4, "place": {"spawns": [[0, 0.05, 0]],
        "movers": [{"body": "platform", "offset": [8, 0, 0], "period": 8}]}, "bodies": [)" + bodies + "]}");
}
}

// Prediction near bodies and other characters (docs/replica.md § Prediction against bodies): a walker on open
// ground, bots pushing piles all the time (example scene, 4g), a rider standing / walking / jumping on a moving
// platform. Prints the share of reconciles that corrected the prediction by more than 1 cm, for the full
// prediction world and for kinematic stand-ins only, and how fast the drawn position moves from corrections.
TEST(prediction_near_dynamic_obstacles) {
    auto pushers = [&](bool simulate, Share& walker, Share& bots, float& visible99, float& visibleMax) {
        SimPlace sim(exampleScene(), 21);
        sim.server.setTickPhaseProfiling(true);
        for (int i = 0; i < 15; ++i) sim.add("4g", std::make_unique<Bot>(uint32_t(300 + i)));
        sim.add("4g", std::make_unique<Bot>(7, std::vector<b3Vec3>{{37, 0, 27}, {43, 0, 27}, {43, 0, 33}, {37, 0, 33}}));
        for (auto& e : sim.clients) e.client->simulateBodies = e.client->stepOthers = simulate;
        // Correction motion of the camera per frame: camera position minus predicted.
        std::vector<float> visible;
        std::vector<b3Vec3> lastOffset(15);
        std::vector<uint64_t> lastReconciles(15);
        const auto started = PlaceClock::now();
        for (int f = 0; f < 30 * 60; ++f) {
            sim.frame();
            for (size_t i = 0; i < 15; ++i) {
                auto& c = *sim.clients[i].client;
                if (!c.ready()) continue;
                b3Vec3 d = c.cameraPosition(), p = c.predicted().position;
                b3Vec3 off{d.x - p.x, d.y - p.y, d.z - p.z};
                // A reconcile frame moves the offset by the correction itself (the drawn position stays): skip it.
                if (f > 60 && c.stats().reconciles == lastReconciles[i]) visible.push_back(dist(off, lastOffset[i]));
                lastOffset[i] = off;
                lastReconciles[i] = c.stats().reconciles;
            }
            if ((f + 1) % 300 == 0)
                placeProgress(simulate ? "predicted dynamic bodies" :
                                          "kinematic stand-ins", sim, 30, started);
        }
        for (size_t i = 0; i < 15; ++i) bots.add(sim.clients[i].client->stats());
        walker.add(sim.clients.back().client->stats());
        std::sort(visible.begin(), visible.end());
        visible99 = visible.empty() ? 0 : visible[visible.size() * 99 / 100];
        visibleMax = visible.empty() ? 0 : visible.back();
        auto& ss = sim.server.stats();
        std::printf("    server input buffer: %llu inputs, %llu underruns, %llu catch-ups\n", (unsigned long long)ss.inputs,
                    (unsigned long long)ss.inputUnderruns, (unsigned long long)ss.inputCatchUps);
        CHECK(ss.inputUnderruns + ss.inputCatchUps < ss.inputs / 100);
    };
    Share walker, bots, walkerK, botsK;
    float v99 = 0, vMax = 0, v99K = 0, vMaxK = 0;
    pushers(true, walker, bots, v99, vMax);
    pushers(false, walkerK, botsK, v99K, vMaxK);

    auto rider = [&](bool simulate) {
        Share out;
        Json scene = riderScene();
        SimPlace sim(scene, 5);
        PlaceClient& c = sim.add("4g", nullptr);
        c.simulateBodies = c.stepOthers = simulate;
        const auto platform = sim.server.scene().find("platform");
        bool aboard = false;
        PlaceClientStats from;
        int t = 0;
        sim.clients.back().script = [&](PlaceClient& cl) {
            Input in;
            if (!cl.ready()) return in;
            ++t;
            // Decisions from the server's state: what the bot does must not depend on the prediction it measures.
            const auto* st = sim.server.characterState(cl.replica().slot());
            if (!st) return in;
            auto p = st->position;
            auto q = sim.server.scene().position(platform);
            float dx = q.x - p.x, dz = q.z - p.z;
            bool on = st->ground == platform;
            if (on && !aboard) { aboard = true; from = cl.stats(); }
            if (!aboard || (!on && dx * dx + dz * dz > 1.5f * 1.5f && st->grounded)) {
                in.move.yaw = std::atan2(-dx, -dz);   // walk (back) onto the platform
                in.move.moveZ = 1;
                return in;
            }
            int phase = (t / 120) % 3;              // stand, walk a circle, jump in place
            in.move.yaw = float(t) * 0.03f;
            if (phase == 1) { in.move.moveZ = 0.5f; if (dx * dx + dz * dz > 1.0f) { in.move.yaw = std::atan2(-dx, -dz); in.move.moveZ = 0.6f; } }
            if (phase == 2) in.move.jump = t % 50 == 0;
            return in;
        };
        runPlaceProgress(sim, 40, simulate ? "moving platform / sim" :
                                                    "moving platform / stand-ins");
        CHECK(aboard);
        // The client's prediction world has the platform where the server has it (exactly, from the tick).
        auto* cp = c.staticScene();
        CHECK(cp && cp->find("platform") != physics::kNoBody);
        b3Vec3 at = moverPosition({0, 0.125f, -6}, {8, 0, 0}, 8, sim.server.replica().serverTick(), sim.server.scene().dt());
        CHECK(dist(at, sim.server.scene().position(platform)) < 1e-4f);
        out.add(c.stats(), from);
        out.max = c.stats().maxCorrection;
        return out;
    };
    Share ride = rider(true);
    walker.print("walker on open ground:");
    bots.print("15 bots pushing piles:");
    ride.print("platform rider:");
    walkerK.print("  stand-ins only, walker:");
    botsK.print("  stand-ins only, bots:");
    std::printf("    camera correction motion per frame: 99th percentile %.4f m, max %.3f m (stand-ins only %.4f / %.3f)\n", v99, vMax, v99K, vMaxK);
    CHECK(walker.corrections <= 3);
    CHECK(ride.percent() < 3);
    CHECK(bots.mean() < 0.035);           // was 0.059 m against the static copy only
    CHECK(bots.percent() < botsK.percent() + 1);
    CHECK(v99 < 0.05f && v99 < v99K);     // the camera glides corrections in (150 ms half-life), no jumps
}

TEST(malformed_input_and_messages_never_crash_the_server) {
    Loop w(smallScene());
    auto& good = w.add();
    auto& evil = w.add();
    // A raw peer that never speaks the protocol and sends garbage.
    auto [a, b] = net::makeLoopbackPair();
    w.server.attach(std::move(a));
    std::mt19937 rng(5);
    w.run(1);
    CHECK(good.ready() && evil.ready());
    for (int i = 0; i < 600; ++i) {
        net::Bytes junk(rng() % 300);
        for (auto& x : junk) x = uint8_t(rng());
        b->send(junk);
        b->update(w.now);
        evil.replica().sendInput(junk);                                  // hostile input frames of any size
        net::Bytes msg(rng() % 64);
        for (auto& x : msg) x = uint8_t(rng());
        evil.replica().send(uint16_t(rng() % 6), msg);                   // hostile remote messages
        if (i % 50 == 0) evil.replica().send(kChannelSpawnBox, net::Bytes(5000, 0xFF));
        w.frame();
    }
    w.input = [](size_t) { return Input{}; };
    w.run(3);
    CHECK(good.ready());
    CHECK(w.server.players() >= 1);
    CHECK(w.server.stats().badMessages > 0);
    auto st = w.server.characterState(evil.replica().slot());
    CHECK(!st || (std::isfinite(st->position.x) && std::isfinite(st->position.y) && std::fabs(st->position.x) < 1000));
    std::printf("    %llu inputs, %llu bad frames / messages, %llu spawned, %llu refused\n", (unsigned long long)w.server.stats().inputs,
                (unsigned long long)w.server.stats().badMessages, (unsigned long long)w.server.stats().spawned,
                (unsigned long long)w.server.stats().spawnDenied);
}

TEST(scene_config_errors_are_readable) {
    auto bad = [](const char* text) {
        try { PlaceServer s(Json::parse(text)); } catch (const JsonError& e) { return std::string(e.what()); }
        return std::string();
    };
    CHECK(bad(R"({"bodies": [], "place": {"movers": [{"body": "nope", "offset": [1, 0, 0]}]}})").find("mover body 'nope'") != std::string::npos);
    CHECK(bad(R"({"bodies": [], "place": {"spawns": []}})").find("spawns") != std::string::npos);
    CHECK(bad(R"({"bodies": [], "place": {"spawnBox": {"size": [0, 1, 1]}}})").find("spawnBox.size") != std::string::npos);
    CHECK(bad(R"({"bodies": [{"id": "a", "shape": "cone"}]})").find("unsupported shape") != std::string::npos);
}

int main(int argc, char** argv) {
    g_scenePath = argc > 1 ? argv[1] : "examples/place/scene.json";
    std::string only = argc > 2 ? argv[2] : "";
    size_t selected = 0;
    for (auto& entry : registry())
        if (only.empty() || only == entry.first) ++selected;
    size_t ordinal = 0;
    for (auto& [name, fn] : registry()) {
        if (!only.empty() && only != name) continue;
        ++ordinal;
        const auto started = PlaceClock::now();
        std::printf("[place %zu/%zu] START %s\n", ordinal, selected, name);
        std::fflush(stdout);
        int before = g_failed;
        fn();
        const double wall = std::chrono::duration<double>(
            PlaceClock::now() - started).count();
        std::printf("[place %zu/%zu] %s %s | wall %.1f s\n",
                    ordinal, selected, g_failed == before ? "PASS" : "FAIL",
                    name, wall);
        std::fflush(stdout);
    }
    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
