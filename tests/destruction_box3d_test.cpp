// SHATTER D4: float-mode debris bridge to Box3D. The numeric-mode independent core runs in every build; the ECS
// glue moves bodies only in the float numeric mode (in the deterministic mode SHATTER keeps its integrator).
#include "engine/destruction/DestructionDebris.h"
#include "tests/AlwaysCheck.h"
#include <cmath>
#include <iostream>
#include <memory>

using namespace aiverse;
namespace ds = aiverse::destruction;

struct Host final {
    std::string name() const { return "destruction-box3d-host"; }
    void setup(Simulation& sim, const Json&, const Json&) {
        ds::install(sim);
        auto& w = sim.world();
        w.get<ds::DebrisSettings>(ds::root(w)).external = true;
        const Entity t = ds::createDestructible(w);
        ds::addChunk(w, t, {kNullEntity, 100, 0, false, {{Real{}, Real::fromInt(3), Real{}}, {Real::fromInt(1), Real::fromInt(4), Real::fromInt(1)}}, 5});
    }
    void applyCommand(Simulation&, const Command&) {}
    void hashState(Simulation&, Hasher&) {}
    int result(Simulation&) { return 0; }
    bool serializeState(Simulation&, Archive& ar) { return ar.ok(); }
};

int main() {
    physics::Scene scene;
    physics::BodyDesc ground;
    ground.motion = physics::Motion::Static;
    ground.size = {40, 1, 40};
    ground.position = {0, -0.5f, 0};
    AIVERSE_TEST_CHECK(scene.create(ground) != physics::kNoBody);

    // Core: two islands dropped onto the ground and onto each other; Box3D stacks them and they fall asleep.
    physics::DestructionDebrisBridge bridge;
    std::vector<physics::DebrisBodyDesc> live{{1, {0, 2, 0}, {0.5f, 0.5f, 0.5f}, 10}, {2, {0.1f, 4, 0}, {0.5f, 0.25f, 0.5f}, 3}};
    bridge.syncBodies(scene, live);
    AIVERSE_TEST_CHECK(bridge.bodyCount() == 2);
    for (int t = 0; t < 600; ++t) scene.step();
    auto poses = bridge.poses(scene);
    AIVERSE_TEST_CHECK(poses.size() == 2 && poses[0].id == 1 && poses[1].id == 2);
    AIVERSE_TEST_CHECK(std::abs(poses[0].centre.y - 0.5f) < 0.03f);
    AIVERSE_TEST_CHECK(std::abs(poses[1].centre.y - 1.25f) < 0.05f);  // rests on the first island
    AIVERSE_TEST_CHECK(poses[0].resting && poses[1].resting);
    // An id that leaves the live list loses its body; syncing again creates nothing twice.
    live.erase(live.begin());
    bridge.syncBodies(scene, live);
    bridge.syncBodies(scene, live);
    AIVERSE_TEST_CHECK(bridge.bodyCount() == 1 && scene.bodyCount() == 2);

    // ECS glue: in the deterministic mode no body is external, so the bridge leaves SHATTER's integrator alone.
    auto sim = std::make_unique<Simulation>(SimConfig{1, 20, 0, true}, std::make_unique<Host>());
    sim->setup(Json::object(), Json::object());
    sim->step();
    physics::Scene s2;
    physics::DestructionDebrisBridge glue;
    glue.sync(sim->world(), s2);
    if (ds::externalDebrisAllowed()) {
        AIVERSE_TEST_CHECK(glue.bodyCount() == 1);
        for (int t = 0; t < 10; ++t) {
            s2.step();
            glue.writeBack(sim->world(), s2);
        }
        AIVERSE_TEST_CHECK(ds::stats(sim->world()).externalBodies == 1);
    } else {
        AIVERSE_TEST_CHECK(glue.bodyCount() == 0 && ds::stats(sim->world()).debrisBodies == 1 &&
                           ds::stats(sim->world()).externalBodies == 0);
    }
    std::cout << "PASS SHATTER D4 Box3D bridge: bodies stack and sleep, lifecycle, deterministic mode untouched\n";
    return 0;
}
