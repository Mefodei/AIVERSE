// NEREID sphere water: radial sampling, currents, priority, buoyancy and save/restore in a host module.
#include "engine/world/nereid/NereidNativeWater.h"
#include "engine/world/nereid/NereidSphereDrift.h"
#include "engine/world/nereid/NereidSphereSwell.h"
#include <iostream>
#include <memory>
#include <stdexcept>
using namespace aiverse;
namespace nw = aiverse::lib::nereid;
static void check(bool v, const char* why) { if (!v) throw std::runtime_error(why); }

class Host final {
public:
    Entity boat = kNullEntity;
    std::string name() const { return "nereid-sphere-host"; }
    void setup(Simulation& sim, const Json&, const Json&) {
        auto& w = sim.world();
        const Entity sea = w.create();
        nw::WaterSphereComponent s;
        s.center = {1000_fx, Real{}, Real{}};
        s.surfaceRadius = 80_fx; s.floorRadius = 70_fx; s.currentSpeed = 2_fx;
        w.add<nw::WaterSphereComponent>(sea, s);
        boat = w.create();
        Transform t; t.pos = {1000_fx, Real{}, 79_fx};   // 1 m under the surface, on the +Z side
        w.add<Transform>(boat, t);
        w.add<nw::WaterProbeComponent>(boat);
        w.add<nw::WaterSphereContactComponent>(boat);
        nw::WaterBuoyancyComponent b; b.buoyancyAcceleration = 10_fx; b.immersionHeight = 2_fx; b.linearDrag = Real{};
        w.add<nw::WaterBuoyancyComponent>(boat, b);
        w.add<nw::WaterVelocityInputComponent>(boat);
        w.add<nw::WaterForceComponent>(boat);
        nw::SphereWaterActorOptions ao; ao.buoyancy = true; ao.buoyancyParams = b;
        nw::attachSphereWaterActor(w, boat, ao);   // keeps the components added above, adds events
        nw::NativeWaterPipelineConfig cfg; cfg.enableBuoyancy = true; cfg.enableInteractions = true; cfg.enableSphereWater = true;
        nw::registerNativeWaterPipeline(sim, "nereid", cfg);
    }
    void applyCommand(Simulation&, const Command&) {}
    void hashState(Simulation&, Hasher&) {}
    int result(Simulation&) { return 0; }
    bool serializeState(Simulation&, Archive& a) { return a.ok(); }
};

int main() {
    try {
        nw::WaterSphereComponent s;
        s.center = {}; s.surfaceRadius = 10_fx; s.floorRadius = 4_fx;
        const Entity e = Entity{};
        // below the surface along any axis: submerged, radial up, radial depth
        auto in = nw::sampleWaterSphere(e, s, {Real{}, -9_fx, Real{}});
        check(in.found && in.submerged && in.depth == 1_fx && in.up.y == -1_fx, "south pole sample");
        auto above = nw::sampleWaterSphere(e, s, {12_fx, Real{}, Real{}});
        check(above.found && !above.submerged && above.depth == Real{}, "above the surface");
        auto deep = nw::sampleWaterSphere(e, s, {3_fx, Real{}, Real{}});
        check(!deep.submerged, "below the floor");
        check(!nw::sampleWaterSphere(e, s, {}).found, "centre has no direction");
        // current: eastward about +Y; at +Z the east direction is +X
        s.currentSpeed = 3_fx;
        auto cur = nw::sampleWaterSphere(e, s, {Real{}, Real{}, 9_fx});
        check(cur.flow.x == 3_fx && cur.flow.y == Real{} && cur.flow.z == Real{}, "eastward current");
        // Exercise all six faces at the exact waterline, both directions, and vetoes.
        for (Vec3 p : {Vec3{10_fx,{},{}}, Vec3{-10_fx,{},{}}, Vec3{{},10_fx,{}},
                       Vec3{{},-10_fx,{}}, Vec3{{},{},10_fx}, Vec3{{},{},-10_fx}}) {
            auto sea = s;
            if (q16(p.y)) sea.axis = {1_fx,{},{}};
            const auto allow = [](Vec3) { return true; };
            const auto dt = Real::fromRatio(1,20);
            const auto water = nw::sampleWaterSphere(e,sea,p);
            const auto next = nw::advectSphereCurrent(p,{},water,dt,allow);
            check((next-p).dot(water.flow)>Real{}, "waterline drift");
            check(nw::advectSphereCurrent(p,{},water,dt,[](Vec3){return false;})==p, "blocked coast");
            check(nw::advectSphereCurrent(p,{},water,{},allow)==p, "paused");
            sea.currentSpeed = -3_fx;
            const auto back = nw::advectSphereCurrent(p,{},nw::sampleWaterSphere(e,sea,p),dt,allow);
            check((back-p).dot(water.flow)<Real{}, "reversed flow");
            auto point = p;
            for (int i=0; i<100; ++i) {
                const auto before = point;
                point = nw::advectSphereCurrent(before,{},nw::sampleWaterSphere(e,sea,before),dt,allow);
                check(point!=before, "waterline stopped after reprojection");
            }
            check(fxAbs(point.length()-10_fx)<Real::fromRatio(1,1000), "radial drift");
        }
        // buoyancy points along up at the south pole
        nw::WaterBuoyancyComponent b; b.buoyancyAcceleration = 10_fx; b.immersionHeight = 2_fx; b.linearDrag = Real{};
        auto f = nw::computeSphereWaterForces(in, b, Vec3{});
        check(f.acceleration.y < Real{} && f.immersedFraction == Real::fromRatio(1, 2), "radial buoyancy");

        // surface point, waves
        check(in.surfacePoint.y == -10_fx && in.surfacePoint.x == Real{}, "surface point");
        nw::WaterSphereWavesComponent wv; wv.amplitude = 1_fx; wv.period = 4_fx; wv.cycles = Real{};
        auto crest = nw::sampleWaterSphere(e, s, {Real{}, Real{}, 10_fx + Real::fromRatio(1, 2)}, &wv, 1_fx);   // sin(1/4 turn) = 1
        check(crest.submerged && crest.surfaceRadius > 10_fx + Real::fromRatio(9, 10), "wave crest lifts the sea");
        auto calm = nw::sampleWaterSphere(e, s, {Real{}, Real{}, 10_fx + Real::fromRatio(1, 2)}, &wv, 2_fx);
        check(!calm.submerged, "between crests the point is dry");
        // JSON spec
        Json spec = Json::parse(R"({"depth": 3, "current": 1, "axis": [0, 0, 1], "kind": "lake",
                                     "waves": {"amplitude": 0.5, "period": 6, "cycles": 3}})");
        auto ws = nw::waterSphereFromJson(spec, {1_fx, 2_fx, 3_fx}, 20_fx, "test");
        check(ws.body.floorRadius == 17_fx && ws.body.kind == nw::WaterKind::Lake && ws.hasWaves &&
              ws.waves.cycles == 3_fx && ws.body.axis.z == 1_fx, "json spec");
        check(nw::waterSphereFromJson(Json::parse("true"), {}, 8_fx, "t").body.floorRadius == 6_fx, "json default depth");
        bool threw = false;
        try { nw::waterSphereFromJson(Json::parse(R"({"depth": 30})"), {}, 8_fx, "t"); } catch (const std::exception&) { threw = true; }
        check(threw, "json depth check");
        // interaction policy: init in water (no splash), wake after spacing, exit, enter
        nw::WaterInteractionComponent ic; nw::WaterInteractionStateComponent st;
        auto ev = [&](Vec3 p) { return nw::evaluateSphereWaterInteraction(nw::sampleWaterSphere(e, s, p), p, ic, st, 1).kind; };
        check(ev({Real{}, Real{}, 9_fx + Real::fromRatio(1, 2)}) == nw::WaterInteractionKind::None, "no splash at spawn");
        check(ev({Real{}, Real::fromRatio(1, 2), 9_fx + Real::fromRatio(1, 2)}) == nw::WaterInteractionKind::None, "short move: no wake");
        check(ev({Real{}, 3_fx, 9_fx}) == nw::WaterInteractionKind::SurfaceWake, "wake");
        check(ev({Real{}, Real{}, 11_fx}) == nw::WaterInteractionKind::Exit, "exit");
        check(ev({Real{}, Real{}, 9_fx}) == nw::WaterInteractionKind::Enter, "enter");

        // host: systems, determinism, save/restore
        auto run = [](int ticks, std::string* save) {
            auto mod = std::make_unique<Host>();
            Host* h = mod.get();
            Simulation sim(SimConfig{7, 20, 0, true}, std::move(mod));
            sim.setup(Json::object(), Json::object());
            for (int i = 0; i < ticks; ++i) sim.step();
            const auto* c = sim.world().tryGetConst<nw::WaterSphereContactComponent>(h->boat);
            const auto* fc = sim.world().tryGetConst<nw::WaterForceComponent>(h->boat);
            check(c && c->sample.submerged && c->sample.depth == 1_fx, "host contact");
            check(fc && fc->acceleration.z > Real{}, "host buoyancy along +Z");
            check(sim.world().has<nw::WaterSphereInteractionStateComponent>(h->boat), "actor events attached");
            if (save) *save = sim.serialize();
            return sim.checksum();
        };
        std::string a, b2;
        const uint64_t c1 = run(10, &a), c2 = run(10, &b2);
        check(c1 == c2 && a == b2, "deterministic");
        {   // save -> fresh sim -> same checksum
            auto mod = std::make_unique<Host>();
            Simulation sim(SimConfig{7, 20, 0, true}, std::move(mod));
            sim.setup(Json::object(), Json::object());
            std::string err;
            check(sim.deserialize(a, &err) && sim.checksum() == c1, "save/load");
        }
        {
            auto mod = std::make_unique<Host>();
            auto* host = mod.get();
            Simulation sim(SimConfig{7, 20, 0, true}, std::move(mod));
            sim.setup(Json::object(),Json::object());
            auto& world = sim.world();
            std::vector<nw::SwellFrame> frames;
            auto read = [&] {
                nw::collectSphereSwells(world,sim.tick(),sim.dt(),2,
                    [](int i){return Vec3{Real::fromInt(1000+100*i),{}, {}};},frames);
            };
            read();
            check(frames.empty(), "flat seas must not allocate a wave frame");
            sim.step();
            const auto sea = world.get<nw::WaterSphereContactComponent>(host->boat).sample.body;
            nw::WaterSphereWavesComponent wave;
            wave.amplitude=2_fx; wave.period=4_fx; wave.cycles=3_fx; wave.direction={2_fx,3_fx,-4_fx};
            world.add<nw::WaterSphereWavesComponent>(sea,wave);
            for (int i=0;i<80;++i) {
                sim.step();
                read();
                check(frames.size()==2 && frames[1].amplitude==0,"swell leaked to moon");
                const auto& contact=world.get<nw::WaterSphereContactComponent>(host->boat);
                const auto& n=contact.sample.up;
                const auto shown=frames[0].offset(float(n.x.toDouble()),float(n.y.toDouble()),float(n.z.toDouble()));
                check(std::abs(shown-(contact.sample.surfaceRadius-80_fx).toDouble())<0.001,
                      "vessel and sampled sea differ by a tick");
                for (Vec3 up : {Vec3{1_fx,{},{}},Vec3{-1_fx,{},{}},Vec3{{},1_fx,{}},
                                Vec3{{},-1_fx,{}},Vec3{{},{},1_fx},Vec3{{},{},-1_fx}}) {
                    const Real ref=nw::sphereWaveOffset(&wave,up,sim.dt()*Real::fromInt(contact.sampledTick));
                    check(std::abs(frames[0].offset(float(up.x.toDouble()),float(up.y.toDouble()),float(up.z.toDouble()))-
                          ref.toDouble())<0.001,"cube face phase");
                }
            }
            SimSnapshot paused; sim.saveState(paused);
            const auto phase=frames[0].phase;
            const auto hash=sim.checksum();
            read();
            check(frames[0].phase==phase&&sim.checksum()==hash,"presentation changed paused state");
            sim.step(); read();
            check(frames[0].phase!=phase,"phase did not advance");
            sim.loadState(paused); read();
            check(frames[0].phase==phase&&sim.checksum()==hash,"rollback retained future phase");
            world.get<nw::WaterSphereComponent>(sea).enabled=false;
            read();
            check(frames[0].amplitude==0,"disabled water retained old swell");
        }
        std::cout << "nereid sphere water: ok\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "FAIL: " << ex.what() << "\n";
        return 1;
    }
}
