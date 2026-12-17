// SHATTER D8b: damage as lockstep commands, server -> client destruction views.
#include "engine/destruction/Net.h"
#include "tests/AlwaysCheck.h"
#include <iostream>
#include <memory>

using namespace aiverse;
namespace ds = aiverse::destruction;
namespace fr = aiverse::fracture;
constexpr std::uint16_t kDamage = 900;

static world::Bounds box(int x0, int y0, int x1, int y1) {
    return {{Real::fromInt(x0), Real::fromInt(y0), Real{}}, {Real::fromInt(x1), Real::fromInt(y1), Real::fromInt(1)}};
}
struct Host final {
    Entity base = kNullEntity, top = kNullEntity;
    std::string name() const { return "destruction-net-host"; }
    void setup(Simulation& sim, const Json&, const Json&) {
        ds::install(sim);
        AIVERSE_TEST_CHECK(ds::registerDamageCommands(sim, kDamage));
        auto& w = sim.world();
        w.get<ds::DebrisSettings>(ds::root(w)).tickRate = 20;
        const Entity t = ds::createDestructible(w);
        base = ds::addChunk(w, t, {kNullEntity, 100, 0, true, box(0, 0, 1, 1), 1});
        top = ds::addChunk(w, t, {kNullEntity, 100, 0, false, box(0, 1, 1, 2), 1});
        ds::addBond(w, base, top, 1000);
    }
    void applyCommand(Simulation&, const Command&) {}
    void hashState(Simulation&, Hasher&) {}
    int result(Simulation&) { return 0; }
    bool serializeState(Simulation&, Archive& ar) { return ar.ok(); }
};
static std::unique_ptr<Simulation> make() {
    auto sim = std::make_unique<Simulation>(SimConfig{1, 20, 0, true}, std::make_unique<Host>());
    sim->setup(Json::object(), Json::object());
    return sim;
}

int main() {
    // Two peers get the same commands and stay in lockstep.
    auto a = make(), b = make();
    auto& h = a->module().as<Host>();
    for (auto* s : {a.get(), b.get()}) {
        s->step();
        auto hit = ds::damageCommand(kDamage, s->tick() + 1, h.base, 500);
        hit.player = 1;
        hit.seq = 1;
        auto blast = ds::areaDamageCommand(kDamage, s->tick() + 1, {Real::fromInt(5), Real{}, Real{}}, Real::fromRatio(3, 2), 10);
        blast.player = 1;
        blast.seq = 2;
        s->inject(hit);
        s->inject(blast);
    }
    const auto before = ds::makeView(a->world(), a->tick());
    for (int t = 0; t < 30; ++t) {
        a->step();
        b->step();
    }
    AIVERSE_TEST_CHECK(a->checksum() == b->checksum());
    auto& w = a->world();
    AIVERSE_TEST_CHECK(w.tryGetConst<ds::Chunk>(h.base)->health == 0 && w.tryGetConst<fr::Member>(h.top)->detached);
    AIVERSE_TEST_CHECK(!ds::applyDamageCommand(w, Command{}));

    // Server view: the base is broken, the top fell (its box moved down with its debris body).
    const auto now = ds::makeView(w, a->tick());
    AIVERSE_TEST_CHECK(now.chunks.size() == 2 && now.debris.size() == 1);
    AIVERSE_TEST_CHECK(now.chunks[0].state == ds::ChunkView::Broken && now.chunks[1].state == ds::ChunkView::Fallen);
    AIVERSE_TEST_CHECK(now.chunks[1].box.min.y < Real::fromInt(1));
    const auto delta = ds::diffView(before, now);
    AIVERSE_TEST_CHECK(delta.chunks.size() == 2 && delta.debris.size() == 1);
    AIVERSE_TEST_CHECK(ds::diffView(now, now).chunks.empty() && ds::diffView(now, now).debris.empty());
    // Archive round trip of the view.
    std::string bytes;
    Archive out(&bytes);
    auto copy = now;
    ds::io(out, copy);
    Archive in(bytes);
    ds::DestructionView back;
    ds::io(in, back);
    AIVERSE_TEST_CHECK(in.ok() && back.chunks.size() == 2 && back.chunks[1].box.min == now.chunks[1].box.min &&
                       back.debris[0].pos == now.debris[0].pos);
    std::cout << "PASS SHATTER D8b network: lockstep damage commands, server view, diff, archive round trip\n";
    return 0;
}
