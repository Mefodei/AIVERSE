#include "tests/AlwaysCheck.h"
#include "aiverselib/world/EchoEcs.h"
#include "aiverselib/world/PolarisHost.h"
#include "aiverselib/world/ResonanceHost.h"
#include "engine/mechanics/UmbraSupport.h"
#include <iostream>

using namespace aiverse;
namespace m = lib::mechanics;

static Entity device(World& w) {
    auto node = w.create(), output = w.create();
    w.add<circuit::Node>(node,circuit::Node{10,1});
    w.add<circuit::Switch>(output,circuit::Switch{node});
    w.add<circuit::Device>(output,circuit::Device{node});
    return output;
}
static void sample(World& w, uint32_t tick) {
    AIVERSE_TEST_CHECK(circuit::synchronizeSwitches(w));
    AIVERSE_TEST_CHECK(circuit::advance(w,tick));
    AIVERSE_TEST_CHECK(circuit::updateDevices(w,tick));
}

static void magnets() {
    using namespace m::polaris;
    using namespace physics;
    World w;
    SceneConfig cfg;
    cfg.gravity = {};
    Scene scene(cfg);
    w.setResource<PolarisPass>();
    w.setResource<Grip>();
    const auto arm = w.create(), part = w.create();
    w.add<Magnet>(arm,Magnet{Pole::North,1_fx,4_fx,1000_fx});
    w.add<Magnet>(part,Magnet{Pole::South,1_fx,4_fx,1000_fx});
    BodyDesc d;
    d.motion = Motion::Static;
    auto base = scene.create(d);
    d.motion = Motion::Dynamic;
    d.position = {1.25f,0,0};
    d.density = 1;
    d.linearDamping = 0;
    auto body = scene.create(d);
    Actuator config{{arm,base},{part,body,false,3_fx},device(w),device(w),2_fx};
    AIVERSE_TEST_CHECK(circuit::setSwitch(w,config.power,true));
    sample(w,0);
    AIVERSE_TEST_CHECK(!stepActuator(w,scene,1,config));
    AIVERSE_TEST_CHECK(stepActuator(w,scene,0,config).value().activePairs == 1);
    const auto joint = w.resourceConst<Grip>()->joint;
    AIVERSE_TEST_CHECK(scene.ecs().alive(joint));
    float vx = scene.linearVelocity(body).x;
    AIVERSE_TEST_CHECK(vx < 0 && vx >= -3*scene.dt());
    AIVERSE_TEST_CHECK(!stepActuator(w,scene,0,config) && scene.linearVelocity(body).x == vx);
    AIVERSE_TEST_CHECK(scene.applyImpulse(body,{0,3,0}));
    scene.step();
    AIVERSE_TEST_CHECK(std::abs(scene.position(body).y) < 0.01f);
    AIVERSE_TEST_CHECK(circuit::setSwitch(w,config.reverse,true));
    sample(w,1);
    vx = scene.linearVelocity(body).x;
    AIVERSE_TEST_CHECK(stepActuator(w,scene,1,config));
    AIVERSE_TEST_CHECK(!scene.ecs().alive(joint) && scene.linearVelocity(body).x > vx);
    AIVERSE_TEST_CHECK(w.get<Magnet>(arm).pole == Pole::North);
    scene.step();
    AIVERSE_TEST_CHECK(circuit::setSwitch(w,config.reverse,false));
    sample(w,2);
    AIVERSE_TEST_CHECK(stepActuator(w,scene,2,config));
    AIVERSE_TEST_CHECK(scene.ecs().alive(w.resourceConst<Grip>()->joint));
    scene.step();
    AIVERSE_TEST_CHECK(circuit::setSwitch(w,config.power,false));
    sample(w,3);
    AIVERSE_TEST_CHECK(stepActuator(w,scene,3,config).value().impulses == 0);
    AIVERSE_TEST_CHECK(!w.resourceConst<Grip>()->joint.valid());
    AIVERSE_TEST_CHECK(scene.applyImpulse(body,{0,3,0}));
    scene.step();
    AIVERSE_TEST_CHECK(scene.position(body).y > 0.03f);
    AIVERSE_TEST_CHECK(circuit::setSwitch(w,config.power,true));
    sample(w,4);
    AIVERSE_TEST_CHECK(stepActuator(w,scene,4,config));
    const auto held = w.resourceConst<Grip>()->joint;
    AIVERSE_TEST_CHECK(scene.ecs().alive(held));
    scene.step();
    AIVERSE_TEST_CHECK(stepActuator(w,scene,5,config).value().impulses == 0); // stale power
    AIVERSE_TEST_CHECK(!scene.ecs().alive(held));
    scene.step();
    sample(w,6);
    AIVERSE_TEST_CHECK(stepActuator(w,scene,6,config));
    const auto finalJoint = w.resourceConst<Grip>()->joint;
    AIVERSE_TEST_CHECK(scene.ecs().alive(finalJoint));
    scene.step();
    w.destroy(part);
    w.add<Magnet>(w.create(),Magnet{Pole::South,1_fx,4_fx,1000_fx});
    sample(w,7);
    AIVERSE_TEST_CHECK(stepActuator(w,scene,7,config).value().impulses == 0);
    AIVERSE_TEST_CHECK(!scene.ecs().alive(finalJoint));
    const auto weld = scene.attachFixed(base,body);
    AIVERSE_TEST_CHECK(weld.valid() && scene.destroy(body));
    AIVERSE_TEST_CHECK(!scene.ecs().alive(weld) && !scene.releaseFixed(weld));
    std::cout << "POLARIS power, magnetic acceleration, native grip, release and deletion passed\n";
}

static void vibration() {
    using namespace m::resonance;
    World w;
    const auto root = destruction::createDestructible(w);
    destruction::ChunkSpec chunk;
    chunk.anchored = true;
    const auto a = destruction::addChunk(w,root,chunk);
    const auto b = destruction::addChunk(w,root,chunk);
    AIVERSE_TEST_CHECK(destruction::addBond(w,a,b,100).valid());
    const auto channel = device(w), zone = w.create();
    w.add<Receiver>(channel,Receiver{b,{80_fx,1_fx,1_fx,Real::fromRatio(2,5)},35});
    w.add<echo::AcousticZone>(zone);
    w.add<echo::AcousticEmitter>(a,echo::AcousticEmitter{zone,100,false});
    w.add<echo::AcousticReceiver>(b,echo::AcousticReceiver{zone});
    w.add<echo::AcousticHearing>(b);
    Pulse pulse{0,a,{80_fx,1_fx}};
    AIVERSE_TEST_CHECK(!stepReceiver(w,channel,1,pulse));
    auto& inbox = w.get<destruction::DamageInbox>(destruction::root(w));
    inbox.lastKey = UINT64_MAX;
    AIVERSE_TEST_CHECK(!stepReceiver(w,channel,0,pulse));
    AIVERSE_TEST_CHECK(w.get<Receiver>(channel).level == 0_fx && !w.get<circuit::Switch>(channel).closed);
    inbox.lastKey = 0;
    AIVERSE_TEST_CHECK(stepReceiver(w,channel,0,pulse).value().crossed);
    AIVERSE_TEST_CHECK(!stepReceiver(w,channel,0,pulse));
    AIVERSE_TEST_CHECK(w.get<destruction::Chunk>(b).health == 100);
    destruction::applyStage(w,0);
    sample(w,0);
    AIVERSE_TEST_CHECK(w.get<circuit::Device>(channel).active && w.get<destruction::Chunk>(b).health == 65);
    AIVERSE_TEST_CHECK(echo::propagate(w,0) && !w.get<echo::AcousticHearing>(b).audible);
    pulse.tick = 1;
    AIVERSE_TEST_CHECK(!stepReceiver(w,channel,1,pulse).value().crossed);
    destruction::applyStage(w,1);
    AIVERSE_TEST_CHECK(w.get<destruction::Chunk>(b).health == 65);
    w.get<echo::AcousticEmitter>(a).enabled = true;
    pulse.tick = 2;
    pulse.drive.frequencyHz = 160_fx;
    AIVERSE_TEST_CHECK(!stepReceiver(w,channel,2,pulse).value().crossed);
    sample(w,2);
    AIVERSE_TEST_CHECK(!w.get<circuit::Device>(channel).active);
    AIVERSE_TEST_CHECK(echo::propagate(w,2) && w.get<echo::AcousticHearing>(b).audible);
    pulse.tick = 3;
    pulse.drive.frequencyHz = 80_fx;
    AIVERSE_TEST_CHECK(stepReceiver(w,channel,3,pulse).value().crossed);
    destruction::applyStage(w,3);
    AIVERSE_TEST_CHECK(w.get<destruction::Chunk>(b).health == 30);
    w.destroy(b);
    const auto replacement = destruction::addChunk(w,root,chunk);
    AIVERSE_TEST_CHECK(replacement.index == b.index && replacement != b);
    pulse.tick = 4;
    AIVERSE_TEST_CHECK(stepReceiver(w,channel,4,pulse).value().level == 0_fx);
    sample(w,4);
    AIVERSE_TEST_CHECK(!w.get<circuit::Device>(channel).active);
    destruction::applyStage(w,4);
    AIVERSE_TEST_CHECK(w.get<destruction::Chunk>(replacement).health == 100);
    std::cout << "RESONANCE mechanical threshold, CIRCUIT, SHATTER, independent ECHO and deletion passed\n";
}

static void shadows() {
    using namespace m::umbra;
    World w;
    const auto rider = w.create(), caster = w.create(), a = w.create(), b = w.create();
    w.add<Pin>(rider);
    w.add<m::LocomotionParametersComponent>(rider);
    w.add<m::LocomotionStateComponent>(rider);
    w.add<m::LocomotionInputComponent>(rider).value.wish.x = 1_fx;
    w.add<m::LocomotionOutputComponent>(rider);
    Projection p;
    p.source = {1_fx,2_fx,{}};
    p.caster = {{{{},1_fx,{}},{4_fx,1_fx,{}},{{},1_fx,4_fx}}};
    const auto before = project(p);
    p.source = {{},2_fx,1_fx};
    Support s{before.value(),project(p).value(),{1_fx,1_fx},Real::fromRatio(1,4)};
    std::array layers{Layer{caster,b,s,{},true},Layer{caster,a,s,{},true}};
    SupportFrame frame{0,{},{},false,true,false,layers};
    int sweeps = 0;
    Vec3 moved{};
    bool blocked = false;
    auto step = [&](uint32_t t){
        return stepRider(w,rider,t,Real::fromRatio(1,60),frame,[&](Vec3 delta) {
            ++sweeps;
            if (blocked) return false;
            moved += delta;
            return true;
        });
    };
    AIVERSE_TEST_CHECK(!step(1) && step(0) && !step(0));
    AIVERSE_TEST_CHECK(sweeps == 1 && moved.x == 1_fx && moved.z == -1_fx);
    AIVERSE_TEST_CHECK(w.get<Pin>(rider).light == a);
    auto velocity = [&]{ return w.get<m::LocomotionOutputComponent>(rider).value.velocity; };
    AIVERSE_TEST_CHECK(velocity().x == 0_fx && velocity().y == 0_fx);
    frame.tick = 1;
    frame.pinPressed = false;
    layers[1].lit = false;
    AIVERSE_TEST_CHECK(step(1) && !w.get<Pin>(rider).owner.valid());
    AIVERSE_TEST_CHECK(velocity().x > 0_fx && velocity().y == 0_fx);
    frame.tick = 2;
    frame.pinPressed = true;
    AIVERSE_TEST_CHECK(step(2) && w.get<Pin>(rider).light == b);
    frame.tick = 3;
    frame.pinPressed = false;
    blocked = true;
    const auto prior = moved;
    AIVERSE_TEST_CHECK(step(3) && moved == prior && velocity().y < 0_fx && !w.get<Pin>(rider).light.valid());
    blocked = false;
    frame.tick = 4;
    frame.pinPressed = true;
    AIVERSE_TEST_CHECK(step(4) && w.get<Pin>(rider).light == b);
    w.destroy(caster);
    AIVERSE_TEST_CHECK(w.create().index == caster.index);
    frame.tick = 5;
    AIVERSE_TEST_CHECK(step(5) && !w.get<Pin>(rider).owner.valid() && sweeps == 5);
    AIVERSE_TEST_CHECK(velocity().x > 0_fx && velocity().y < 0_fx);
    w.destroy(rider);
    frame.tick = 6;
    AIVERSE_TEST_CHECK(!step(6) && sweeps == 5);
    std::cout << "UMBRA projected carry, pin, light handover, blocked sweep and deletion passed\n";
}

int main() {
    magnets();
    vibration();
    shadows();
}
