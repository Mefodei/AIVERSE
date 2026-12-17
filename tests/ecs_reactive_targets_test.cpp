// Shared ECS reactive targets: hit zones (knock down / spin / wobble), ring scoring, reset after
// the delay, station pickup / put back / auto-return, no fire outside the zone or without the
// tool, dry fire, reload, cadence, host obstruction and a deterministic replay.
#include "tests/RuntimeAccess.h"
#include "engine/mechanics/EcsReactiveTargets.h"
#include <cstdio>
#include <functional>
#include <iostream>
#include <memory>
#include <stdexcept>

using namespace aiverse;
namespace lg = aiverse::lib::mechanics;

static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++failures; } } while (0)

struct RangeIds { Entity shooter = kNullEntity, target = kNullEntity, second = kNullEntity; };

class RangeHost final {
public:
    std::string name() const { return "reactive-range-test"; }
    void setup(Simulation& sim, const Json&, const Json&) {
        auto& w = sim.world();
        lg::addReactiveRangeSystems(sim, "range");
        RangeIds ids;
        lg::ReactiveTargetComponent plate;
        plate.base = {0_fx, 0_fx, 10_fx};
        plate.resetTicks = 30;
        ids.target = w.create();
        w.add<lg::ReactiveTargetComponent>(ids.target, plate);
        plate.base = {3_fx, 0_fx, 20_fx};
        ids.second = w.create();
        w.add<lg::ReactiveTargetComponent>(ids.second, plate);
        ids.shooter = w.create();
        w.add<lg::RangeStationInputComponent>(ids.shooter);
        lg::StationItemComponent item;
        item.stand = {0_fx, 1_fx, 0_fx};
        item.zoneMin = {-5_fx, -2_fx}; item.zoneMax = {5_fx, 1_fx};
        w.add<lg::StationItemComponent>(ids.shooter, item);
        lg::WeaponStateComponent weapon; weapon.ammo = 3;
        w.add<lg::WeaponStateComponent>(ids.shooter, weapon);
        lg::WeaponReloadComponent reload; reload.reserve = 9; reload.magazineCapacity = 3; reload.durationTicks = 20;
        w.add<lg::WeaponReloadComponent>(ids.shooter, reload);
        lg::WeaponParametersComponent params; params.fireInterval = 6;
        w.add<lg::WeaponParametersComponent>(ids.shooter, params);
        w.setResource<RangeIds>(ids);
    }
    void applyCommand(Simulation&, const Command&) {}
    void hashState(Simulation& sim, Hasher& h) {
        const World& w = sim.world();
        w.eachExistingConst<lg::ReactiveTargetComponent>([&](Entity e, const lg::ReactiveTargetComponent& t) {
            h.u64(e.packed()); h.fx(t.pitch); h.fx(t.yaw); h.u32(uint32_t(t.phase)); h.u32(t.hits);
        });
        const auto* s = w.resourceConst<lg::ReactiveRangeSession>();
        h.u32(s->shots); h.u32(s->hits); h.i32(s->score);
    }
    int result(Simulation&) { return 0; }
};

struct Rig {
    Simulation sim{SimConfig{11, 60, 0, false}, std::make_unique<RangeHost>()};
    RangeIds ids;
    Rig() { sim.setup(Json::object(), Json::object()); aiverse::runtime_test::traceAccess(sim); ids = *sim.world().resource<RangeIds>(); }
    lg::RangeStationInputComponent& input() { return *sim.world().tryGet<lg::RangeStationInputComponent>(ids.shooter); }
    lg::ReactiveTargetComponent& plate(Entity e) { return *sim.world().tryGet<lg::ReactiveTargetComponent>(e); }
    lg::ReactiveRangeSession& session() { return *sim.world().resource<lg::ReactiveRangeSession>(); }
    lg::WeaponStateComponent& weapon() { return *sim.world().tryGet<lg::WeaponStateComponent>(ids.shooter); }
    bool held() { return sim.world().tryGet<lg::StationItemComponent>(ids.shooter)->held; }
    // Shoot from (x, y, 0) straight down range (+Z, 40 m).
    void aim(Real x, Real y, Real maxFraction = 1_fx) {
        auto& in = input();
        in.origin = {x, y, 0_fx}; in.delta = {0_fx, 0_fx, 40_fx}; in.maximumFraction = maxFraction;
    }
    void step(int n = 1) { for (int i = 0; i < n; ++i) sim.step();
        aiverse::runtime_test::checkAccess(sim, {"range.gate", "range.candidates", "range.hitscan", "range.targets"});
    }
    void stand(Real x, Real z) { input().holder = {x, 0_fx, z}; }
    const lg::ReactiveShotEvent* fire(Real x, Real y, Real maxFraction = 1_fx) {
        aim(x, y, maxFraction); input().trigger = true; step();
        return session().events.empty() ? nullptr : &session().events.front();
    }
};

static void noFireWithoutTool() {
    Rig r;
    r.stand(0_fx, 0_fx);
    const auto* e = r.fire(0_fx, Real::fromRatio(45, 100));
    CHECK(e == nullptr);
    CHECK(r.session().shots == 0);
    CHECK(r.plate(r.ids.target).hits == 0);
    // Too far from the stand: no pickup.
    r.stand(4_fx, 0_fx); r.input().use = true; r.step();
    CHECK(!r.held());
    // At the stand: pickup, then put back with the same key.
    r.stand(Real::fromRatio(1, 2), 0_fx); r.input().use = true; r.step();
    CHECK(r.held());
    CHECK(r.input().lastAction == lg::StationItemAction::PickedUp);
    r.input().use = true; r.step();
    CHECK(!r.held());
    CHECK(r.input().lastAction == lg::StationItemAction::PutBack);
}

static void knockDownAndReset() {
    Rig r;
    r.stand(0_fx, 0_fx); r.input().use = true; r.step();
    CHECK(r.held());
    // Upper face, slightly left of centre: knock down, score from the ring distance.
    const auto* e = r.fire(Real::fromRatio(-2, 100), Real::fromRatio(60, 100));
    CHECK(e && e->fired && e->hit && e->target == r.ids.target);
    CHECK(e && e->reaction == lg::ReactiveTargetReaction::KnockDown);
    CHECK(e && e->score == 7);   // distance ~0.153 m from the ring centre, 0.05 m rings
    CHECK(r.session().shots == 1 && r.session().hits == 1 && r.session().knockdowns == 1);
    r.step(25);   // falls in ~19 ticks, then lies for resetTicks (30)
    CHECK(r.plate(r.ids.target).phase == lg::ReactiveTargetPhase::Down);
    CHECK(r.plate(r.ids.target).pitch == r.plate(r.ids.target).fallAngle);
    // A down plate is not hittable: the shot passes (the host sees a miss / backstop).
    e = r.fire(0_fx, Real::fromRatio(40, 100));
    CHECK(e && e->fired && !e->hit);
    r.input().reload = true; r.step(25);   // two rounds left of three: reload to a full magazine
    CHECK(r.weapon().ammo == 3);
    // Reset after resetTicks (30) plus the rise: hittable again.
    r.step(80);
    CHECK(r.plate(r.ids.target).phase == lg::ReactiveTargetPhase::Ready);
    CHECK(r.plate(r.ids.target).pitch == Real{});
    e = r.fire(0_fx, Real::fromRatio(45, 100));
    CHECK(e && e->hit && e->score == 10);
}

static void spinAndWobble() {
    Rig r;
    r.stand(0_fx, 0_fx); r.input().use = true; r.step();
    const auto* e = r.fire(Real::fromRatio(22, 100), Real::fromRatio(30, 100));   // right edge
    CHECK(e && e->reaction == lg::ReactiveTargetReaction::Spin);
    r.step(3);
    CHECK(r.plate(r.ids.target).yaw < Real{});
    CHECK(r.plate(r.ids.target).phase == lg::ReactiveTargetPhase::Spin);
    r.step(240);
    CHECK(r.plate(r.ids.target).phase == lg::ReactiveTargetPhase::Ready);
    CHECK(r.plate(r.ids.target).yaw == Real{});
    e = r.fire(0_fx, Real::fromRatio(20, 100));   // lower centre
    CHECK(e && e->reaction == lg::ReactiveTargetReaction::Wobble);
    r.step(2);
    CHECK(r.plate(r.ids.target).pitch > Real{});
    r.step(240);
    CHECK(r.plate(r.ids.target).phase == lg::ReactiveTargetPhase::Ready);
    // The second, farther plate behind a host obstruction (a wall at 30% of the ray): no hit.
    e = r.fire(3_fx, Real::fromRatio(45, 100), Real::fromRatio(3, 10));
    CHECK(e && e->fired && !e->hit);
    CHECK(r.plate(r.ids.second).hits == 0);
}

static void zoneAmmoCadence() {
    Rig r;
    r.stand(0_fx, 0_fx); r.input().use = true; r.step();
    // Two trigger pulls one tick apart: the 6-tick cadence lets only the first through.
    auto* e = r.fire(0_fx, Real::fromRatio(30, 100));
    CHECK(e && e->fired);
    e = r.fire(0_fx, Real::fromRatio(30, 100));
    CHECK(e == nullptr);
    r.step(6);
    e = r.fire(0_fx, Real::fromRatio(30, 100)); CHECK(e && e->fired);
    r.step(6);
    e = r.fire(0_fx, Real::fromRatio(30, 100)); CHECK(e && e->fired);
    r.step(6);
    e = r.fire(0_fx, Real::fromRatio(30, 100));   // magazine of three is empty
    CHECK(e && e->dry && !e->fired);
    CHECK(r.session().shots == 3);
    // Walking out of the zone returns the tool; shots outside are refused.
    r.stand(0_fx, 3_fx); r.step();
    CHECK(!r.held());
    CHECK(r.input().lastAction == lg::StationItemAction::AutoReturned);
    r.input().reload = true; r.step(30);
    CHECK(r.weapon().ammo == 0);   // no reload without the tool
    e = r.fire(0_fx, Real::fromRatio(30, 100));
    CHECK(e == nullptr);
    // Pickup again from outside the zone is refused even within reach of the stand.
    r.stand(0_fx, Real::fromRatio(12, 10)); r.input().use = true; r.step();
    CHECK(!r.held());
}

static uint64_t replay() {
    Rig r;
    r.stand(0_fx, 0_fx); r.input().use = true; r.step();
    for (int i = 0; i < 12; ++i) {
        const auto s = lg::reactiveShotSpread(uint32_t(i + 1), 7);
        r.fire(s.x / 4, Real::fromRatio(45, 100) + s.y / 4);
        if (i % 3 == 2) { r.input().reload = true; }
        r.step(7);
    }
    r.step(200);
    return r.sim.checksum();
}

int main() {
    noFireWithoutTool();
    knockDownAndReset();
    spinAndWobble();
    zoneAmmoCadence();
    const uint64_t a = replay(), b = replay();
    CHECK(a == b);
    const auto s1 = lg::reactiveShotSpread(5, 9), s2 = lg::reactiveShotSpread(5, 9), s3 = lg::reactiveShotSpread(6, 9);
    CHECK(s1 == s2 && !(s1 == s3));
    CHECK(fxAbs(s1.x) <= 1_fx && fxAbs(s1.y) <= 1_fx);
    if (failures) { std::fprintf(stderr, "%d failure(s)\n", failures); return 1; }
    std::printf("ecs_reactive_targets_test: all checks passed\n");
    return 0;
}
