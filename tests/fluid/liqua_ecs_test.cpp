// LIQUA ECS: install into a Simulation, emitters/drains/bodies through components, save/load mid-run and
// identical checksums afterwards (replay determinism), body impulses on a floating box.
#include "engine/fluid/LiquaInstall.h"
#include <cstdio>
#include <memory>
#include <stdexcept>
#include <string>

using namespace aiverse;
using namespace aiverse::fluid;

static void check(bool ok, const std::string& why) { if (!ok) throw std::runtime_error(why); }

struct Host final {
    Entity volume, emitter, drain, body;
    std::string name() const { return "liqua-ecs-test"; }
    void setup(Simulation& s, const Json&, const Json&) {
        install(s);
        World& w = s.world();
        volume = w.create();
        LiquaVolume vol;
        LiquaParams p;
        p.boxHi = {Real::fromRatio(6, 10), Real::fromRatio(6, 10), Real::fromRatio(4, 10)};
        p.materials[1] = liquaPreset<Real>(LiquaPreset::Honey);
        check(vol.solver.configure(p), "configure");
        vol.solver.fillBox({}, {Real::fromRatio(6, 10), Real::fromRatio(2, 10), Real::fromRatio(4, 10)});
        w.add<LiquaVolume>(volume, std::move(vol));
        emitter = w.create();
        LiquaEmitterLink e;
        e.volume = volume;
        e.emitter.position = {Real::fromRatio(5, 100), Real::fromRatio(40, 100), Real::fromRatio(34, 100)};
        e.emitter.velocity = {Real::fromInt(1), Real{}, Real{}};
        e.emitter.material = 1;
        w.add<LiquaEmitterLink>(emitter, e);
        drain = w.create();
        LiquaDrainLink d;
        d.volume = volume;
        d.lo = {Real::fromRatio(50, 100), Real{}, Real{}};
        d.hi = {Real::fromRatio(60, 100), Real::fromRatio(60, 100), Real::fromRatio(5, 100)};
        w.add<LiquaDrainLink>(drain, d);
        body = w.create();
        LiquaBodyLink b;
        b.volume = volume;
        b.halfExtents = {Real::fromRatio(6, 100), Real::fromRatio(6, 100), Real::fromRatio(6, 100)};
        w.add<LiquaBodyLink>(body, b);
        WorldTransform t;
        t.position = {Real::fromRatio(30, 100), Real::fromRatio(20, 100), Real::fromRatio(20, 100)};
        w.add<WorldTransform>(body, t);
    }
    void applyCommand(Simulation&, const Command&) {}
    void hashState(Simulation&, Hasher&) {}
    int result(Simulation&) { return 0; }
    bool serializeState(Simulation&, Archive& a) { return a.ok(); }
};

static std::unique_ptr<Simulation> make() {
    auto s = std::make_unique<Simulation>(SimConfig{}, std::make_unique<Host>());
    s->setup(Json::object(), Json::object());
    return s;
}

int main() {
    try {
        auto a = make();
        for (int k = 0; k < 40; ++k) a->step();
        Host& ha = a->module().as<Host>();
        const auto& vol = a->world().get<LiquaVolume>(ha.volume);
        check(vol.steps == 80, "two substeps per tick");
        const auto& em = a->world().get<LiquaEmitterLink>(ha.emitter);
        check(em.emitted > 0, "emitter added particles");
        const auto& body = a->world().get<LiquaBodyLink>(ha.body);
        check(body.impulse.y > Real{}, "liquid pushes the submerged box up");
        std::printf("liqua ecs: %zu particles, emitted %llu, body impulse y %.4f N*s per tick\n", vol.solver.size(),
                    (unsigned long long)em.emitted, body.impulse.y.toDouble());

        // Save mid-run, load into a fresh simulation, continue both: identical checksums every tick.
        const std::string save = a->serialize();
        auto b = make();
        std::string err;
        check(b->deserialize(save, &err), "load: " + err);
        check(a->checksum() == b->checksum(), "checksum after load");
        for (int k = 0; k < 20; ++k) {
            a->step();
            b->step();
            check(a->checksum() == b->checksum(), "checksum diverged at tick " + std::to_string(k));
        }
        const auto& va = a->world().get<LiquaVolume>(ha.volume);
        const auto& vb = b->world().get<LiquaVolume>(b->module().as<Host>().volume);
        check(va.solver.hash() == vb.solver.hash(), "solver state after load");
        const auto& dr = a->world().get<LiquaDrainLink>(ha.drain);
        std::printf("liqua ecs: save/load %zu bytes, 20 more ticks identical, drained %llu\n", save.size(),
                    (unsigned long long)dr.removed);
    } catch (const std::exception& e) {
        std::printf("liqua ecs FAIL: %s\n", e.what());
        return 1;
    }
    std::printf("liqua ecs: all checks passed\n");
    return 0;
}
