// SHATTER D7: adapters — PHYSIS fracture outbox, StructureDestruction import, breakables.
#include "aiverselib/mechanics/BreakablesShatter.h"
#include "engine/destruction/Adapters.h"
#include "tests/AlwaysCheck.h"
#include <functional>
#include <iostream>
#include <memory>

using namespace aiverse;
namespace ds = aiverse::destruction;
namespace fr = aiverse::fracture;
namespace mech = aiverse::lib::mechanics;

static world::Bounds box(int x0, int y0, int x1, int y1) {
    return {{Real::fromInt(x0), Real::fromInt(y0), Real{}}, {Real::fromInt(x1), Real::fromInt(y1), Real::fromInt(1)}};
}

struct Host final {
    std::function<void(Simulation&)> build;
    std::string name() const { return "destruction-adapters-host"; }
    void setup(Simulation& sim, const Json&, const Json&) {
        ds::install(sim);
        sim.registerPersistentComponent<physis::NatureFractureOutboxComponent>("test.physis_outbox", 1);
        if (build) build(sim);
    }
    void applyCommand(Simulation&, const Command&) {}
    void hashState(Simulation&, Hasher&) {}
    int result(Simulation&) { return 0; }
    bool serializeState(Simulation&, Archive& ar) { return ar.ok(); }
};
static std::unique_ptr<Simulation> make(std::function<void(Simulation&)> build) {
    auto host = std::make_unique<Host>();
    host->build = std::move(build);
    auto sim = std::make_unique<Simulation>(SimConfig{1, 20, 0, true}, std::move(host));
    sim->setup(Json::object(), Json::object());
    return sim;
}
static void pend(World& w, Entity e, std::uint64_t tick) {
    physis::NatureFractureOutboxComponent o;
    o.eventKey = physis::natureFractureEventKey(e, tick);
    o.climateTick = tick;
    o.delivery = physis::NatureFractureDelivery::Pending;
    w.add<physis::NatureFractureOutboxComponent>(e, o);
}

static void physisAdapter() {
    Entity tree = kNullEntity, trunk = kNullEntity, crown = kNullEntity, house = kNullEntity, wall = kNullEntity, other = kNullEntity;
    auto sim = make([&](Simulation& s) {
        auto& w = s.world();
        tree = ds::createDestructible(w);
        trunk = ds::addChunk(w, tree, {kNullEntity, 50, 5, true, box(0, 0, 1, 4), 1});
        crown = ds::addChunk(w, tree, {kNullEntity, 50, 0, false, box(-1, 4, 2, 6), 1});
        ds::addBond(w, trunk, crown, 1000);
        house = ds::createDestructible(w);
        wall = ds::addChunk(w, house, {kNullEntity, 500, 0, true, box(10, 0, 14, 3), 1});
        other = w.create();  // not SHATTER: its event stays for its own host
    });
    auto& w = sim->world();
    pend(w, trunk, 7);  // a chunk
    pend(w, house, 7);  // a destructible: its top chunks break
    pend(w, other, 7);
    const auto st = ds::deliverPhysisFractures(w);
    AIVERSE_TEST_CHECK(st.pending == 3 && st.delivered == 2 && st.skipped == 1 && st.failed == 0);
    AIVERSE_TEST_CHECK(physis::pendingNatureFractures(w).size() == 1 && physis::pendingNatureFractures(w)[0].entity == other);
    AIVERSE_TEST_CHECK(ds::stats(w).queuedDamage == 2);
    sim->step();
    AIVERSE_TEST_CHECK(w.tryGetConst<ds::Chunk>(trunk)->health == 0 && w.tryGetConst<ds::Chunk>(wall)->health == 0);
    AIVERSE_TEST_CHECK(w.tryGetConst<fr::Member>(crown)->detached);  // lost its trunk
    // Delivered events never deliver twice; the keys grew past everything seen.
    AIVERSE_TEST_CHECK(ds::deliverPhysisFractures(w).delivered == 0);
    AIVERSE_TEST_CHECK(ds::allocateDamageKey(w) > w.tryGetConst<ds::DamageInbox>(ds::root(w))->lastKey);
}

static void structureAdapter() {
    // The legacy model: anchored floor, a pillar with a 1 x 2 x 1 fracture grid, a beam on the pillar.
    mech::StructureState legacy;
    mech::StructurePiece floor, pillar, beam;
    floor.box = box(0, 0, 4, 1);
    floor.anchored = true;
    floor.health = 1000;
    pillar.box = box(0, 1, 1, 3);
    pillar.health = 60;
    pillar.fractureY = 2;
    beam.box = box(0, 3, 4, 4);
    beam.health = 80;
    AIVERSE_TEST_CHECK(mech::addPiece(legacy, floor) && mech::addPiece(legacy, pillar) && mech::addPiece(legacy, beam));
    std::optional<ds::StructureImport> imported;
    auto sim = make([&](Simulation& s) { imported = ds::importStructure(s.world(), legacy, mech::StructureConfig{}); });
    AIVERSE_TEST_CHECK(imported && imported->pieces.size() == 3 && imported->children == 2);
    auto& w = sim->world();
    const Entity p = imported->pieces.at(2), b = imported->pieces.at(3);
    AIVERSE_TEST_CHECK(w.tryGetConst<fr::Member>(imported->pieces.at(1))->anchored && ds::stats(w).dormant == 2);
    sim->step();
    AIVERSE_TEST_CHECK(!w.tryGetConst<fr::Member>(b)->detached);  // the beam stands on the pillar
    // A blast at the pillar breaks it; its grid halves activate. The lower half touches the floor, the upper half the
    // beam, and the halves hold each other, so the structure keeps standing.
    AIVERSE_TEST_CHECK(ds::applyStructureDamage(w, {1, {Real::fromRatio(1, 2), Real::fromInt(2), Real::fromRatio(1, 2)}, Real::fromRatio(1, 2), 100, {}}));
    sim->step();
    AIVERSE_TEST_CHECK(w.tryGetConst<ds::Chunk>(p)->health == 0 && ds::stats(w).dormant == 0);
    AIVERSE_TEST_CHECK(!w.tryGetConst<fr::Member>(b)->detached);
    // Invalid legacy input.
    mech::StructureState bad = legacy;
    bad.pieces.begin()->second.health = 0;
    AIVERSE_TEST_CHECK(!ds::importStructure(w, bad, mech::StructureConfig{}));
}

static void breakables() {
    mech::BreakableDef def;
    def.id = 9;
    def.health = 100;
    def.damage = {{1, 500, 10}, {2, 0, 0}};  // type 1 half damage, threshold 10; type 2 immune
    def.stages = {{1, 60, {}}, {2, 20, {}}};
    Entity crate = kNullEntity;
    auto sim = make([&](Simulation& s) { crate = mech::addShatterBreakable(s.world(), def, box(0, 0, 1, 1)); });
    auto& w = sim->world();
    AIVERSE_TEST_CHECK(crate.valid());
    using R = mech::ShatterBreakableResult;
    AIVERSE_TEST_CHECK(mech::applyShatterBreakableDamage(w, def, crate, {1, 9, 2, 100, 0, {}}) == R::Immune);
    AIVERSE_TEST_CHECK(mech::applyShatterBreakableDamage(w, def, crate, {2, 9, 1, 15, 0, {}}) == R::BelowThreshold);
    AIVERSE_TEST_CHECK(mech::applyShatterBreakableDamage(w, def, crate, {3, 9, 1, 100, 0, {}}) == R::Queued);
    sim->step();
    AIVERSE_TEST_CHECK(w.tryGetConst<ds::Chunk>(crate)->health == 50 && mech::shatterBreakableStage(def, w, crate) == 1);
    AIVERSE_TEST_CHECK(mech::applyShatterBreakableDamage(w, def, crate, {4, 9, 3, 60, 0, {}}) == R::Queued);  // default scale
    sim->step();
    AIVERSE_TEST_CHECK(w.tryGetConst<ds::Chunk>(crate)->health == 0 && mech::shatterBreakableStage(def, w, crate) == 2);
    AIVERSE_TEST_CHECK(mech::applyShatterBreakableDamage(w, def, crate, {5, 9, 3, 60, 0, {}}) == R::Broken);
    // Cosmetic debris: the broken crate spawns no gameplay body.
    AIVERSE_TEST_CHECK(ds::stats(w).debrisBodies == 0);
}

int main() {
    physisAdapter();
    structureAdapter();
    breakables();
    std::cout << "PASS SHATTER D7 adapters: PHYSIS outbox delivery, StructureDestruction import + damage, breakables\n";
    return 0;
}
