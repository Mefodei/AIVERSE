#include "engine/physics/PolarisBox3D.h"
#include <array>
#include <cmath>
#include <iostream>

using namespace aiverse;
using namespace aiverse::physics;
using namespace aiverse::lib::mechanics::polaris;

static void check(bool result, const char* message) {
    if (!result) throw std::runtime_error(message);
}

static void pairTest(bool anchor, bool repel, bool sensor = false) {
    World world;
    SceneConfig config;
    config.gravity = {};
    Scene scene(config);
    BodyDesc d;
    d.position = {-1,0,0};
    d.density = 1;
    d.motion = anchor ? Motion::Static : Motion::Dynamic;
    d.linearDamping = 0;
    const auto left = scene.create(d);
    d.position = {1,0,0};
    d.motion = Motion::Dynamic;
    d.sensor = sensor;
    const auto right = scene.create(d);
    check(left && right, "native bodies");
    const auto a = world.create(), b = world.create();
    world.add<Magnet>(a,Magnet{Pole::North,1_fx,4_fx,60_fx});
    world.add<Magnet>(b,Magnet{repel ? Pole::North : Pole::South,1_fx,4_fx,60_fx});
    std::array<PolarisBinding,2> bindings{{{b,right},{a,left}}};
    check(!applyPolaris(world,scene,0,bindings),"pass must opt in");
    world.setResource<PolarisPass>();
    auto bad = bindings;
    bad[0].body = left;
    check(!applyPolaris(world,scene,0,bad),"body alias");
    bad = bindings;
    bad[1].owner = b;
    check(!applyPolaris(world,scene,0,bad),"owner alias");
    check(!applyPolaris(world,scene,1,bindings) && scene.linearVelocity(right).x == 0,"wrong scene tick");
    const auto report = applyPolaris(world,scene,0,bindings);
    check(bool(report),"admit");
    if (sensor) {
        check(!report->activePairs && !report->impulses,"sensor exclusion");
        return;
    }
    check(report->candidates == 1 && report->activePairs == 1 && report->impulses == (anchor ? 1u : 2u),
          "one unordered pair");
    const float vx = scene.linearVelocity(right).x;
    const float expected = (repel ? 1.f : -1.f) * (0.75f - 1.f/8192.f);
    check(std::abs(vx-expected) < 0.00001f,"one impulse at scene dt");
    check(anchor ? scene.linearVelocity(left).x == 0 : scene.linearVelocity(left).x == -vx,"reaction");
    check(!applyPolaris(world,scene,0,bindings) && scene.linearVelocity(right).x == vx,"duplicate pass");
    scene.step();
    check(scene.tick() == 1 && (repel ? scene.position(right).x > 1 : scene.position(right).x < 1),"scene movement");
    check(anchor ? scene.position(left).x == -1 : std::abs(scene.position(left).x+scene.position(right).x) < 0.00001f,
          "fixed or symmetric trajectory");
    std::swap(bindings[0],bindings[1]);
    check(applyPolaris(world,scene,1,bindings).has_value(),"next tick reversed bindings");
    scene.step();
    world.destroy(a);
    const auto recycled = world.create();
    world.add<Magnet>(recycled,Magnet{Pole::North,1_fx,4_fx,60_fx});
    check(recycled.index == a.index && !applyPolaris(world,scene,2,bindings),"stale ECS generation");
    bindings[0].owner = recycled;
    check(scene.destroy(right),"remove native body");
    const auto newBody = scene.create(d);
    check(newBody && newBody != right && !applyPolaris(world,scene,2,bindings),"stale scene handle");
    bindings[1].body = newBody;
    check(applyPolaris(world,scene,2,bindings).has_value(),"retry after correcting binding");
}

int main() {
    pairTest(false,false);
    pairTest(false,true);
    pairTest(true,false);
    pairTest(false,false,true);
    std::cout << "POLARIS native Box3D pairs, anchored body and generations passed\n";
}
