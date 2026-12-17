// NEREID stage 4: indexed-vs-reference sampling, native hosts and COW replay.
#include "engine/world/nereid/NereidQueryIndex.h"
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
using namespace aiverse;
namespace nw=aiverse::lib::nereid;

static void ensure(bool ok,const char* message) {
    if(!ok)throw std::runtime_error(message);
}
static bool same(const nw::WaterSample& a,const nw::WaterSample& b) {
    return a.body==b.body && a.kind==b.kind && a.surfaceY==b.surfaceY &&
           a.bottomY==b.bottomY && a.depth==b.depth &&
           a.flow==b.flow && a.priority==b.priority &&
           a.found==b.found && a.submerged==b.submerged;
}
struct RacingHostTag {};
struct NavalHostTag {};
template<class Tag> struct Host final {
    Entity probe=kNullEntity,river=kNullEntity;
    std::string name()const{return "nereid-index-host";}
    void setup(Simulation& sim,const Json&,const Json&) {
        nw::registerNereidWaterPersistence(sim);
        nw::registerNereidGeometryPersistence(sim);
        auto& w=sim.world();
        const Entity sea=w.create();
        nw::WaterBodyComponent ocean;
        ocean.footprint=nw::WaterFootprint::Infinite;
        ocean.kind=nw::WaterKind::Ocean;
        ocean.surfaceY=10_fx;ocean.bottomY=-50_fx;
        w.add<nw::WaterBodyComponent>(sea,ocean);
        for(int x=-6;x<=6;++x) {
            const Entity lake=w.create();
            nw::WaterBodyComponent water;
            water.kind=nw::WaterKind::Lake;
            water.footprint=nw::WaterFootprint::Disc;
            water.center={Real::fromInt(x*20),Real{},15_fx};
            water.radius=4_fx;
            water.priority=1;
            water.surfaceY=12_fx; water.bottomY=2_fx;
            w.add<nw::WaterBodyComponent>(lake,water);
        }
        river=w.create();
        nw::WaterBodyComponent stream;
        stream.kind=nw::WaterKind::River;
        stream.footprint=nw::WaterFootprint::Box;
        stream.surfaceY=11_fx;stream.bottomY=3_fx;stream.priority=2;
        w.add<nw::WaterBodyComponent>(river,stream);
        nw::WaterGeometryComponent spline;
        spline.kind=nw::WaterGeometryKind::RiverSpline;
        spline.points={{-30_fx,0_fx,1_fx},{0_fx,0_fx,2_fx},
                       {30_fx,0_fx,3_fx}};
        w.add<nw::WaterGeometryComponent>(river,spline);

        const Entity polygon=w.create();
        nw::WaterBodyComponent polygonBody;
        polygonBody.kind=nw::WaterKind::Lake;
        polygonBody.surfaceY=14_fx;polygonBody.bottomY=1_fx;
        polygonBody.priority=3;
        w.add<nw::WaterBodyComponent>(polygon,polygonBody);
        nw::WaterGeometryComponent shape;
        shape.kind=nw::WaterGeometryKind::Polygon;
        shape.points={{-5_fx,-5_fx,Real{}},{5_fx,-5_fx,Real{}},
                      {5_fx,5_fx,Real{}},{-5_fx,5_fx,Real{}}};
        w.add<nw::WaterGeometryComponent>(polygon,shape);

        // Invalid enabled override must not silently become infinite.
        const Entity invalid=w.create();
        nw::WaterBodyComponent wrong;
        wrong.priority=100;
        wrong.footprint=nw::WaterFootprint::Infinite;
        wrong.surfaceY=100_fx;wrong.bottomY=-100_fx;
        w.add<nw::WaterBodyComponent>(invalid,wrong);
        nw::WaterGeometryComponent bad;
        bad.kind=nw::WaterGeometryKind::Polygon;
        bad.points={{0_fx,0_fx,Real{}}};
        w.add<nw::WaterGeometryComponent>(invalid,bad);

        probe=w.create();w.add<Tag>(probe);
        Transform t;t.pos={0_fx,9_fx,0_fx};
        w.add<Transform>(probe,t);
        w.add<nw::WaterProbeComponent>(probe);
        w.add<nw::WaterContactComponent>(probe);
        nw::addWaterProbeFromTransformSystem(sim,"nereid.probe");
        nw::addIndexedWaterSamplingSystem(sim,"nereid.indexed.sample");
    }
    void applyCommand(Simulation&,const Command&) {}
    void hashState(Simulation&,Hasher&) {}
    int result(Simulation&) {return 0;}
    bool serializeState(Simulation&,Archive& a) {return a.ok();}
};

template<class Tag> uint64_t run(bool cow) {
    auto module=std::make_unique<Host<Tag>>();
    auto* host=module.get();
    Simulation sim(SimConfig{923,20,0,true},std::move(module));
    sim.setup(Json::object(),Json::object());
    if(cow)sim.world().enableCowSnapshots(true);

    const nw::WaterQueryIndex index(sim.world());
    ensure(index.infiniteBodyCount()==1,"unexpected infinite waters");
    ensure(index.finiteBodyCount()==15,"wrong finite water count");
    for(int x=-140;x<=140;x+=7)
        for(int z=-35;z<=35;z+=5)
            for(int y=8;y<=16;y+=4) {
                const Vec3 p{Real::fromInt(x),Real::fromInt(y),Real::fromInt(z)};
                ensure(same(index.sample(p),nw::sampleWater(sim.world(),p)),
                       "indexed and reference queries differ");
            }
    ensure(index.sample({0_fx,9_fx,0_fx}).priority==3,
           "indexed polygon priority");
    ensure(index.sample({12_fx,9_fx,0_fx}).kind==nw::WaterKind::River,
           "indexed spline lookup");
    ensure(index.sample({120_fx,9_fx,40_fx}).kind==nw::WaterKind::Ocean,
           "indexed ocean fallback");
    sim.step();
    auto contact=sim.world().get<nw::WaterContactComponent>(host->probe);
    ensure(contact.sample.kind==nw::WaterKind::Lake &&
           contact.sample.priority==3,"indexed ECS sampling");

    const uint64_t initial=sim.checksum();
    const std::string bytes=sim.serialize();
    auto loaded=std::make_unique<Simulation>(
        SimConfig{923,20,0,true},std::make_unique<Host<Tag>>());
    loaded->setup(Json::object(),Json::object());
    std::string err;
    ensure(loaded->deserialize(bytes,&err),"native indexed host load");
    ensure(loaded->checksum()==initial,"native indexed host checksum");

    SimSnapshot snapshot;sim.saveState(snapshot);
    // Both geometry mutation and probe movement must be reflected next tick;
    // no spatial cache may survive across the rollback boundary.
    sim.world().get<nw::WaterGeometryComponent>(host->river).points[1].halfWidth=8_fx;
    sim.world().get<Transform>(host->probe).pos={6_fx,9_fx,0_fx};
    sim.step();
    const auto sampled=sim.world().get<nw::WaterContactComponent>(host->probe).sample;
    ensure(sampled.kind==nw::WaterKind::River,"index not rebuilt on edit");
    const uint64_t updated=sim.checksum();
    ensure(updated!=initial,"indexed update checksum unchanged");
    sim.loadState(snapshot);
    sim.world().get<nw::WaterGeometryComponent>(host->river).points[1].halfWidth=8_fx;
    sim.world().get<Transform>(host->probe).pos={6_fx,9_fx,0_fx};
    sim.step();
    ensure(sim.checksum()==updated,"indexed rollback replay mismatch");
    return updated;
}
// Equal-priority overlapping bodies must select the same generation-safe
// Entity regardless of the new BVH's partition and visitation order.
static void overlapAndLifetimeParity() {
    World world;
    auto create=[&](nw::WaterFootprint footprint,int priority,int height,int flow) {
        const auto e=world.create();
        nw::WaterBodyComponent b;
        b.footprint=footprint;b.priority=priority;
        b.surfaceY=Real::fromInt(height);b.bottomY=-20_fx;
        b.halfExtents={40_fx,40_fx};b.radius=40_fx;
        b.flow={Real::fromInt(flow),0_fx,0_fx};
        world.add<nw::WaterBodyComponent>(e,b);
        return e;
    };
    const auto retired=create(nw::WaterFootprint::Box,7,10,1);
    const auto winner=create(nw::WaterFootprint::Disc,7,10,2);
    world.destroy(retired);
    const auto ocean=create(nw::WaterFootprint::Infinite,7,10,3);
    for(int i=0;i<19;++i)create(nw::WaterFootprint::Box,7,10,i+4);
    const Vec3 p{0_fx,5_fx,0_fx};
    // Ascending packed IDs, not insertion/pool order, define the winner.
    {
        const nw::WaterQueryIndex index(world);
        const auto expected=nw::sampleWater(world,p);
        ensure(same(index.sample(p),expected),"equal surface/priority parity");
        ensure(expected.body==winner,"generation-safe tie break");
        ensure(index.infiniteBodyCount()==1&&index.finiteBodyCount()==20,
               "overlap counts");
    }
    world.get<nw::WaterBodyComponent>(ocean).surfaceY=11_fx;
    {
        const nw::WaterQueryIndex index(world);
        ensure(index.sample(p).body==ocean,"higher ocean surface wins");
        ensure(same(index.sample(p),nw::sampleWater(world,p)),"ocean tie parity");
    }
    const World before=world;
    world.get<nw::WaterBodyComponent>(winner).priority=8;
    {
        const nw::WaterQueryIndex index(world);
        ensure(index.sample(p).body==winner,"higher finite priority wins");
        ensure(same(index.sample(p),nw::sampleWater(world,p)),"priority parity");
    }
    world=before;
    const nw::WaterQueryIndex restored(world);
    ensure(restored.sample(p).body==ocean,"rebuild after restore");
    ensure(same(restored.sample(p),nw::sampleWater(world,p)),"restore parity");
}

int main() {
    overlapAndLifetimeParity();
    World empty;
    ensure(!nw::WaterQueryIndex(empty).sample({}).found,"empty-world query");
    const uint64_t baseline=run<NavalHostTag>(false);
    ensure(run<RacingHostTag>(false)==baseline,"cross-genre result differs");
    ensure(run<NavalHostTag>(true)==baseline,"naval COW result differs");
    ensure(run<RacingHostTag>(true)==baseline,"racing COW result differs");
    std::cout<<"PASS NEREID broadphase/reference parity, native save and rollback\n";
}
