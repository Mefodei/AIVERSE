// V1 visuals (engine/view/VehicleBodyPresentation.h): the authoritative sprung-body motion of a suspended car reaches
// the draw transform. CPU only, no graphics device:
//  - the shared helper: rest pose = identity frame, braking dive lowers the nose, roll lowers the library's right side,
//    a kerb under one wheel lifts that wheel's hub by the kerb height while every tyre stays on its road, ticks blend;
//  - the grid-map host view: sceneFromSim fills SceneObject::vehicleBody from the Driving car (interpolated between
//    ticks with the position's alpha), leaves other units inactive and never changes the simulation checksum.
#include "engine/game/Driving.h"
#include "engine/game/GameCore.h"
#include "engine/view/VehicleBodyPresentation.h"
#include "engine/view/game/GameView.h"
#include <cmath>
#include <cstdio>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
using namespace aiverse;
namespace lm = aiverse::lib::mechanics;
namespace g = aiverse::game;

static int checks = 0;
static void check(bool yes, const std::string& what) { ++checks; if (!yes) throw std::runtime_error(what); }
static bool near(float a, float b, float eps) { return std::fabs(a - b) <= eps; }
static float yAt(const render::mat4& m, render::float3 p) { return m.transformPoint(p).y; }

static lm::VehicleControllerDef suspendedCar() {
    lm::VehicleControllerDef d;
    auto& s = d.wheeled.suspension;
    s.stiffness = Real::fromInt(40000); s.damping = Real::fromInt(4000); s.antiRoll = Real::fromInt(8000);
    return d;
}

static void helperPose() {
    const Real dt = Real::fromRatio(1, 60);
    const auto def = suspendedCar();
    const render::float3 ground{10, 2, -4}, north{0, 0, 1};
    // At rest (static sag): nothing moves; the frame is the identity.
    {
        const auto s = lm::makeVehicleState(def, {}, Real{});
        const auto p = view::vehicleBodyPose(def, s);
        check(p.active && p.wheels == 4 && near(p.pitch, 0, 1e-6f) && near(p.roll, 0, 1e-6f) && near(p.drop, 0, 1e-5f), "rest pose");
        for (int i = 0; i < 4; ++i) check(near(p.wheelLift[i], 0, 1e-5f), "rest wheel lift");
        const auto m = view::vehicleBodyFrame(p, ground, north, 1);
        const auto q = m.transformPoint({11, 3, -2});
        check(near(q.x, 11, 1e-5f) && near(q.y, 3, 1e-5f) && near(q.z, -2, 1e-5f), "rest frame is identity");
    }
    // Without suspension (or another kind): inactive, identity.
    {
        lm::VehicleControllerDef plain;
        const auto p = view::vehicleBodyPose(plain, lm::makeVehicleState(plain, {}, Real{}));
        check(!p.active && view::vehicleBodyFrame(p, ground, north, 1).transformPoint({1, 2, 3}).y == 2.0f, "plain car stays level");
    }
    // Hard braking from speed: the controller dives; the drawn nose drops below the tail.
    {
        auto s = lm::makeVehicleState(def, {}, Real{});
        uint32_t t = 0;
        for (; t < 180; ++t) check(bool(lm::stepVehicle(def, s, t, dt, {1_fx}, {})), "accelerate");
        float minPitch = 0;
        lm::VehicleState dive = s;
        for (int i = 0; i < 20; ++i, ++t) {
            check(bool(lm::stepVehicle(def, s, t, dt, {Real{}, 1_fx}, {})), "brake");
            const float pitch = view::vehicleBodyPose(def, s).pitch;
            if (pitch < minPitch) { minPitch = pitch; dive = s; }
        }
        const auto p = view::vehicleBodyPose(def, dive);
        check(p.pitch < -0.001f, "braking dives (pitch " + std::to_string(p.pitch) + ")");
        const auto m = view::vehicleBodyFrame(p, ground, north, 1);
        const float nose = yAt(m, {ground.x, ground.y + 0.6f, ground.z + 2}), tail = yAt(m, {ground.x, ground.y + 0.6f, ground.z - 2});
        check(nose < tail - 0.004f, "nose drawn below the tail while diving");
        // Front springs compress more than the rear ones: the front hubs lift relative to the body.
        check(p.wheelLift[0] > p.wheelLift[2] && p.wheelLift[1] > p.wheelLift[3], "front wheels compress under braking");
    }
    // Roll + = the library's right side down; for a car facing +z the library's right is world +x.
    {
        auto s = lm::makeVehicleState(def, {}, Real{});
        auto b = lm::vehicleBody(s); b.roll = Real::fromRatio(1, 100); lm::setVehicleBody(s, b);   // 3.6 degrees
        const auto p = view::vehicleBodyPose(def, s);
        check(near(p.roll, 0.0628318f, 1e-4f), "roll in radians");
        const auto m = view::vehicleBodyFrame(p, ground, north, 1);
        check(yAt(m, {ground.x + 1, ground.y + 0.6f, ground.z}) < yAt(m, {ground.x - 1, ground.y + 0.6f, ground.z}) - 0.1f, "right side drawn lower");
        // The same pose facing +x: the library's right is world -z.
        const auto e = view::vehicleBodyFrame(p, ground, {1, 0, 0}, 1);
        check(yAt(e, {ground.x, ground.y + 0.6f, ground.z - 1}) < yAt(e, {ground.x, ground.y + 0.6f, ground.z + 1}) - 0.1f, "right side follows the facing");
        // Grid maps: world units per metre scale the drop and the pivot, not the angles.
        auto h = lm::vehicleBody(s); h.roll = Real{}; h.heave = lm::vehicleStaticSag(def.wheeled) + Real::fromRatio(1, 10); lm::setVehicleBody(s, h);
        const auto dropPose = view::vehicleBodyPose(def, s);
        check(near(dropPose.drop, 0.1f, 1e-4f), "heave above the sag is the drawn drop");
        check(near(view::vehicleBodyFrame(dropPose, ground, north, 0.25f).transformPoint({0, 1, 0}).y, 1 - 0.025f, 1e-4f), "drop in host units");
    }
    // A kerb under the front-right wheel (telemetry from the host's per-wheel heights): that hub lifts by the kerb
    // height; with the body pitched and rolled, every hub stays one radius above its own road.
    {
        auto s = lm::makeVehicleState(def, {}, Real{});
        lm::VehicleContacts kerb; kerb.wheels.assign(4, lm::VehicleWheelContact{}); kerb.wheels[1].height = Real::fromRatio(8, 100);
        lm::VehicleInput park; park.handbrake = true;
        lm::VehicleTelemetry tel;
        for (uint32_t t = 0; t < 90; ++t) { auto r = lm::stepVehicle(def, s, t, dt, park, kerb); check(bool(r), "kerb step"); tel = r->telemetry; }
        const auto flat = view::vehicleBodyPose(def, s), p = view::vehicleBodyPose(def, s, tel);
        check(p.roll < 0 && p.pitch > 0, "kerb lifts the front-right corner");
        check(p.wheelLift[1] > p.wheelLift[0] + 0.02f, "kerb wheel lifts in the body frame");
        check(p.wheelLift[1] > flat.wheelLift[1] + 0.05f, "telemetry adds the kerb height the flat estimate lacks");
        for (uint8_t i = 0; i < 4; ++i) {
            const auto& w = def.wheeled.wheels[i];
            const float r = float(w.radius.toDouble()), road = i == 1 ? 0.08f : 0.0f;
            for (render::float3 f : {render::float3{0, 0, 1}, render::float3{0.6f, 0, -0.8f}}) {
                const auto hub = view::vehicleWheelHub(p, i, ground, f, 1, {float(w.offset.x.toDouble()), r, float(w.offset.z.toDouble())});
                check(near(hub.y, ground.y + r + road, 0.006f), "hub " + std::to_string(i) + " on its road (" + std::to_string(hub.y - ground.y - r - road) + ")");
            }
        }
    }
    // Interpolation between ticks.
    {
        auto s = lm::makeVehicleState(def, {}, Real{});
        const auto a = view::vehicleBodyPose(def, s);
        auto b = lm::vehicleBody(s); b.pitch = Real::fromRatio(2, 100); lm::setVehicleBody(s, b);
        const auto c = view::vehicleBodyPose(def, s), mid = view::lerp(a, c, 0.5f);
        check(near(mid.pitch, c.pitch * 0.5f, 1e-6f) && near(mid.wheelLift[0], c.wheelLift[0] * 0.5f, 1e-6f), "half-way blend");
    }
}

static std::string flatMap(int w, int h, const std::string& entities) {
    std::string rows;
    for (int y = 0; y < h; ++y) rows += std::string(y ? "," : "") + "\"" + std::string(size_t(w), '.') + "\"";
    return "{\"size\":[" + std::to_string(w) + "," + std::to_string(h) + "],\"players\":[{\"name\":\"A\",\"team\":1},{\"name\":\"B\",\"team\":2}],"
           "\"terrain\":{\"rows\":[" + rows + "]},\"entities\":[" + entities + "]}";
}

static void gridHostScene() {
    const char* rules = R"J({
      "victory": "noUnits",
      "topDown": {"heroes": ["guy"]},
      "driving": {"metersPerCell": 4, "vehicles": {"sedan": {"length": 1.1, "width": 0.5,
        "wheeled": {"massMilli": 1200000, "suspension": {"stiffness": 40000, "dampingMilli": 4000000, "antiRoll": 8000}}}}},
      "types": {
        "guy":   {"health": {"max": 100}, "move": {"speed": 4, "radius": 0.3}, "sight": 10},
        "sedan": {"health": {"max": 400}, "move": {"speed": 0, "radius": 0.5}, "sight": 2}
      }})J";
    SimConfig cfg; cfg.seed = 3;
    Simulation sim(cfg, std::make_unique<g::GameCore>());
    sim.setup(Json::parse(rules), Json::parse(flatMap(24, 12, R"({"type":"guy","owner":1,"pos":[4.5,4.5]},{"type":"sedan","owner":0,"pos":[8.5,6.5]})")));
    auto& core = sim.module().as<g::GameCore>();
    const g::DrivingData* drive = g::drivingData(sim.world());
    check(drive != nullptr, "driving active");
    Entity car, guy;
    sim.world().each<g::Unit, Transform>([&](Entity e, g::Unit& u, Transform&) {
        if (core.rules().types[u.type].id == "sedan") car = e;
        if (core.rules().types[u.type].id == "guy") guy = e;
    });
    check(car.valid() && guy.valid(), "car and hero placed");
    vehicles::VehicleDrive* d = vehicles::driveOf(sim.world(), car);
    check(d != nullptr, "the sedan is a vehicle");
    const vehicles::VehicleType* type = drive->rules.type(d->type);
    check(type && type->def.wheeled.suspension.enabled(), "suspension read from rules");
    // Test setup only: put the body in a dive with a roll (the simulation would get there by braking in a turn).
    auto b = lm::vehicleBody(d->controller);
    b.heave = lm::vehicleStaticSag(type->def.wheeled) + Real::fromRatio(3, 100);
    b.pitch = -Real::fromRatio(1, 100); b.roll = Real::fromRatio(1, 200); b.heaveRate = Real::fromInt(1);
    lm::setVehicleBody(d->controller, b);
    const auto expectA = view::vehicleBodyPose(type->def, d->controller);

    g::GameScene scene;
    const uint64_t before = sim.checksum();
    g::sceneFromSim(sim, scene, 1.0f, 0);
    check(sim.checksum() == before, "the view does not change the simulation");
    const g::SceneObject* so = nullptr;
    for (const auto& o : scene.objects) {
        if (o.entity == car) so = &o;
        if (o.entity == guy) check(!o.vehicleBody.active, "a walker has no vehicle body");
    }
    check(so && so->vehicleBody == expectA, "scene object carries the tick's body pose");
    check(near(so->vehicleUnitsPerMetre, 0.25f, 1e-6f), "grid units per metre = 1 / metersPerCell");
    check(so->vehicleBody.pitch < 0 && so->vehicleBody.roll > 0 && so->vehicleBody.drop > 0.02f, "dive, roll and drop visible");
    // The draw premultiplier the host view applies (GameViewDraw.cpp) lowers the nose of this car.
    const render::float3 at{so->pos.x, 0, so->pos.z};
    const auto m = view::vehicleBodyFrame(so->vehicleBody, at, so->facing, so->vehicleUnitsPerMetre);
    const float fl = std::sqrt(so->facing.x * so->facing.x + so->facing.z * so->facing.z);
    const render::float3 f{so->facing.x / fl, 0, so->facing.z / fl};
    check(yAt(m, {at.x + f.x * 0.5f, 0.15f, at.z + f.z * 0.5f}) < yAt(m, {at.x - f.x * 0.5f, 0.15f, at.z - f.z * 0.5f}), "nose drawn low");

    // Next tick: the view blends the two ticks' poses with the frame's alpha.
    sim.step();
    const auto expectB = view::vehicleBodyPose(type->def, vehicles::driveOf(sim.world(), car)->controller);
    g::sceneFromSim(sim, scene, 0.5f, 0);
    so = nullptr;
    for (const auto& o : scene.objects) if (o.entity == car) so = &o;
    const auto mid = view::lerp(expectA, expectB, 0.5f);
    check(so && near(so->vehicleBody.pitch, mid.pitch, 1e-6f) && near(so->vehicleBody.drop, mid.drop, 1e-6f) &&
          near(so->vehicleBody.roll, mid.roll, 1e-6f), "pose interpolated between ticks");
}

// aiverse_runtime (renderer, platform) supplies main() and calls aiverseMain, like tests/unit_authored_pose_test.cpp.
int aiverseMain(int, char**) {
    try {
        helperPose();
        gridHostScene();
    } catch (const std::exception& e) {
        std::cerr << "vehicle_body_presentation FAILED: " << e.what() << " (after " << checks << " checks)\n";
        return 1;
    }
    std::printf("vehicle_body_presentation: %d checks passed\n", checks);
    return 0;
}
