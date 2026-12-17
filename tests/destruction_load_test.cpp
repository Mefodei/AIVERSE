// SHATTER D3: area damage kernel, load paths (CPU references of the GPU twins) and their use in the tick.
#include "engine/destruction/Destruction.h"
#include "tests/AlwaysCheck.h"
#include <iostream>
#include <memory>

using namespace aiverse;
namespace ds = aiverse::destruction;
namespace fr = aiverse::fracture;

static ds::AreaChunk chunk(int x0, int y0, int z0, int x1, int y1, int z1, int armor = 0) {
    ds::AreaChunk c;
    c.lo = {x0, y0, z0, armor};
    c.hi = {x1, y1, z1, 1};
    return c;
}
static ds::AreaRequest request(int x, int y, int z, int radius, unsigned amount) {
    ds::AreaRequest r;
    r.centre = {x, y, z, radius};
    r.amount = {amount, 0, 0, 0};
    return r;
}
static world::Bounds box(int x0, int y0, int x1, int y1) {
    return {{Real::fromInt(x0), Real::fromInt(y0), Real{}}, {Real::fromInt(x1), Real::fromInt(y1), Real::fromInt(1)}};
}

static void kernels() {
    // Centre inside: full weight 65535/65536 of the amount; armor subtracts; inactive chunks take nothing.
    AIVERSE_TEST_CHECK(ds::areaHit(chunk(0, 0, 0, 256, 256, 256), request(10, 10, 10, 512, 65536)) == 65535);
    AIVERSE_TEST_CHECK(ds::areaHit(chunk(0, 0, 0, 256, 256, 256, 35), request(10, 10, 10, 512, 65536)) == 65500);
    auto off = chunk(0, 0, 0, 256, 256, 256);
    off.hi[3] = 0;
    AIVERSE_TEST_CHECK(ds::areaHit(off, request(10, 10, 10, 512, 65536)) == 0);
    // Falloff: farther is weaker, at or beyond the radius nothing; small and large radii both reach full weight.
    std::uint32_t prev = 0xffffffffu;
    for (int d = 0; d <= 600; d += 50) {
        const auto h = ds::areaHit(chunk(d, 0, 0, d + 10, 10, 10), request(0, 5, 5, 512, 1000000));
        AIVERSE_TEST_CHECK(h <= prev);
        prev = h;
        if (d >= 512) AIVERSE_TEST_CHECK(h == 0);
    }
    AIVERSE_TEST_CHECK(ds::areaHit(chunk(0, 0, 0, 1, 1, 1), request(0, 0, 0, 1, 1u << 30)) > (1u << 30) - (1u << 15));
    AIVERSE_TEST_CHECK(ds::areaHit(chunk(0, 0, 0, 1, 1, 1), request(0, 0, 0, 32768, 1u << 30)) > (1u << 30) - (1u << 15));
    // Far corners never overflow: gaps just under the radius on all three axes.
    AIVERSE_TEST_CHECK(ds::areaHit(chunk(32767, 32767, 32767, 40000, 40000, 40000), request(0, 0, 0, 32768, 1u << 30)) == 0);
    // Several requests add up with saturation.
    std::vector<ds::AreaRequest> many(64, request(5, 5, 5, 300, 1u << 30));
    const auto hits = ds::areaDamageReference({chunk(0, 0, 0, 10, 10, 10), chunk(5000, 0, 0, 5010, 10, 10)}, many);
    AIVERSE_TEST_CHECK(hits.size() == 2 && hits[0] == 0xffffffffu && hits[1] == 0);

    // Load paths: chain a(anchor) - b - c - d with masses 1..4.
    ds::LoadGraph g;
    g.mass = {1, 2, 3, 4};
    g.anchor = {1, 0, 0, 0};
    g.offsets = {0, 1, 3, 5, 6};
    g.adjacency = {1, 0, 2, 1, 3, 2};
    AIVERSE_TEST_CHECK(ds::validLoadGraph(g));
    auto r = ds::loadPathsReference(g);
    AIVERSE_TEST_CHECK(r.depth == 3 && r.level == (std::vector<std::uint32_t>{0, 1, 2, 3}));
    AIVERSE_TEST_CHECK(r.load == (std::vector<std::uint32_t>{10, 9, 7, 4}));
    // Diamond: 0 anchored, 1 and 2 both one step away, 3 touches both -> parent is the lower index (1).
    ds::LoadGraph d;
    d.mass = {1, 1, 1, 5};
    d.anchor = {1, 0, 0, 0};
    d.offsets = {0, 2, 4, 6, 8};
    d.adjacency = {1, 2, 0, 3, 0, 3, 1, 2};
    r = ds::loadPathsReference(d);
    AIVERSE_TEST_CHECK(r.parent[3] == 1 && r.load[1] == 6 && r.load[2] == 1 && r.load[0] == 8);
    // Shared load on the diamond: chunk 3 (mass 5) rests on 1 and 2 -> 3 to the lower support (remainder), 2 to the other.
    r = ds::loadPathsReference(d, true);
    AIVERSE_TEST_CHECK(r.parent[3] == 1 && r.load[1] == 4 && r.load[2] == 3 && r.load[0] == 8);
    AIVERSE_TEST_CHECK(ds::loadShare(d, r, 3, 1) == 3 && ds::loadShare(d, r, 3, 2) == 2 && ds::loadShare(d, r, 3, 0) == 0);
    // A slab (mass 400) on four columns (mass 10, each on its own anchored footing): a quarter on each column.
    ds::LoadGraph slab;
    slab.mass = {1, 1, 1, 1, 10, 10, 10, 10, 400};
    slab.anchor = {1, 1, 1, 1, 0, 0, 0, 0, 0};
    slab.offsets = {0, 1, 2, 3, 4, 6, 8, 10, 12, 16};
    slab.adjacency = {4, 5, 6, 7, 0, 8, 1, 8, 2, 8, 3, 8, 4, 5, 6, 7};
    AIVERSE_TEST_CHECK(ds::validLoadGraph(slab));
    r = ds::loadPathsReference(slab, true);
    for (std::uint32_t c = 4; c < 8; ++c) AIVERSE_TEST_CHECK(r.load[c] == 110 && ds::loadShare(slab, r, 8, c) == 100);
    const auto tree = ds::loadPathsReference(slab);
    AIVERSE_TEST_CHECK(tree.load[4] == 410 && tree.load[5] == 10);  // the tree sends the whole slab down one column
    // Gravity: a slab between a column below (footing 0) and a column above it. The upper column stands on the
    // slab; the slab never hangs from it, so with the lower column gone the slab has no support at all.
    ds::LoadGraph gv;
    gv.mass = {1, 10, 100, 10};  // footing, column, slab, upper column
    gv.anchor = {1, 0, 0, 0};
    gv.offsets = {0, 1, 3, 5, 6};
    gv.adjacency = {1, 0, 2, 1, 3, 2};
    gv.height = {0, 1, 5, 6};
    AIVERSE_TEST_CHECK(ds::validLoadGraph(gv));
    r = ds::loadPathsReference(gv, true);
    AIVERSE_TEST_CHECK(r.load[1] == 120 && r.load[2] == 110 && r.level[3] == 3);
    gv.height = {0, 7, 5, 6};  // the "column" now sits above the slab: the slab cannot rest on it
    r = ds::loadPathsReference(gv, true);
    AIVERSE_TEST_CHECK(r.level[1] == 1 && r.level[2] == ds::kNone && r.level[3] == ds::kNone);
    AIVERSE_TEST_CHECK(ds::loadShare(gv, r, 2, 1) == 0);
    // Gravity, longest support chains: footing 0; columns 1 and 2 on it; a stub 3 on column 1 (one layer higher);
    // slab 4 on column 2 and on the stub. Breadth-first layers reach the slab through column 2 at the stub's layer;
    // with heights every supported chunk below counts, so the stub carries its half and the slab is one level up.
    ds::LoadGraph st;
    st.mass = {1, 10, 10, 5, 100};
    st.anchor = {1, 0, 0, 0, 0};
    st.offsets = {0, 2, 4, 6, 8, 10};
    st.adjacency = {1, 2, 0, 3, 0, 4, 1, 4, 2, 3};
    st.height = {0, 1, 1, 3, 6};
    AIVERSE_TEST_CHECK(ds::validLoadGraph(st));
    r = ds::loadPathsReference(st, true);
    AIVERSE_TEST_CHECK(r.level[3] == 2 && r.level[4] == 3 && r.parent[4] == 2);
    AIVERSE_TEST_CHECK(ds::loadShare(st, r, 4, 2) == 50 && ds::loadShare(st, r, 4, 3) == 50 && r.load[1] == 65);
    // Bending: a 4 x 4 m slab (0.4 m thick) on columns at two opposite corners carries a column standing on a third
    // corner: its load acts far from the line between its supports and the joints see the moment. Under all four
    // corners the same load is over the supports: no bending.
    auto q8 = [](double v) { return std::int32_t(v * 256); };
    auto boxQ = [&](double x0, double y0, double z0, double x1, double y1, double z1) {
        return std::array<std::int32_t, 6>{q8(x0), q8(y0), q8(z0), q8(x1), q8(y1), q8(z1)};
    };
    ds::LoadGraph bg;  // 0 footing, 1..4 corner columns (0,0) (4,0) (4,4) (0,4), 5 slab, 6 column on corner (4,0)
    bg.mass = {1, 10, 10, 10, 10, 100, 200};
    bg.anchor = {1, 0, 0, 0, 0, 0, 0};
    bg.offsets = {0, 4, 6, 8, 10, 12, 17, 18};
    bg.adjacency = {1, 2, 3, 4, 0, 5, 0, 5, 0, 5, 0, 5, 1, 2, 3, 4, 6, 5};
    bg.box = {boxQ(-1, -1, -1, 5, 0, 5), boxQ(0, 0, 0, .4, 3, .4), boxQ(3.6, 0, 0, 4, 3, .4), boxQ(3.6, 0, 3.6, 4, 3, 4),
              boxQ(0, 0, 3.6, .4, 3, 4), boxQ(0, 3, 0, 4, 3.4, 4), boxQ(3.6, 3.4, 0, 4, 6, .4)};
    for (const auto& b : bg.box) bg.height.push_back(std::uint32_t(b[1] + ds::kMaxQuantized));
    AIVERSE_TEST_CHECK(ds::validLoadGraph(bg));
    r = ds::loadPathsReference(bg, true);
    auto bend = ds::bendingStress(bg, r);
    AIVERSE_TEST_CHECK(bend[5] == 0 && bend[6] == 0);  // all four corners: the corner load is over the supports
    // Lose the columns at (4,0) and (0,4), keep (0,0) and (4,4): the diagonal. The column on (4,0) now pulls on the
    // corner the slab has lost: the load centre (3.2, 0.8) lies 1.41 m off the hull of the two corner patches,
    // M / (k h) = 300 * 1.41 / (2 * 0.4) = 530 per support.
    ds::LoadGraph dg = bg;
    dg.offsets = {0, 2, 4, 4, 6, 6, 9, 10};
    dg.adjacency = {1, 3, 0, 5, 0, 5, 1, 3, 6, 5};
    AIVERSE_TEST_CHECK(ds::validLoadGraph(dg));
    r = ds::loadPathsReference(dg, true);
    bend = ds::bendingStress(dg, r);
    AIVERSE_TEST_CHECK(r.level[5] == 2 && bend[5] > 500 && bend[5] < 545 && bend[6] == 0);
    dg.box.clear();  // without boxes: shares only
    AIVERSE_TEST_CHECK(ds::bendingStress(dg, r)[5] == 0);
    // Unsupported island keeps kNone and its own mass.
    ds::LoadGraph u;
    u.mass = {3, 4};
    u.anchor = {0, 0};
    u.offsets = {0, 1, 2};
    u.adjacency = {1, 0};
    r = ds::loadPathsReference(u);
    AIVERSE_TEST_CHECK(r.level[0] == ds::kNone && r.parent[1] == ds::kNone && r.load == (std::vector<std::uint32_t>{3, 4}));
    // Invalid graphs.
    auto bad = g;
    bad.adjacency = {1, 2, 0, 1, 3, 2};  // node 1 lists 2 before 0: not ascending
    AIVERSE_TEST_CHECK(!ds::validLoadGraph(bad));
}

// A tower: base (anchored, mass 10) - mid (10) - top (10); bonds hold 15. Mid's bond carries 20 and breaks.
struct TowerHost final {
    Entity base = kNullEntity, mid = kNullEntity, top = kNullEntity, far = kNullEntity;
    std::int64_t strength = 15;
    std::string name() const { return "destruction-tower-host"; }
    void setup(Simulation& sim, const Json&, const Json&) {
        ds::install(sim);
        auto& w = sim.world();
        const Entity t = ds::createDestructible(w);
        base = ds::addChunk(w, t, {kNullEntity, 100, 0, true, box(0, 0, 1, 1), 10});
        mid = ds::addChunk(w, t, {kNullEntity, 100, 0, false, box(0, 1, 1, 2), 10});
        top = ds::addChunk(w, t, {kNullEntity, 100, 0, false, box(0, 2, 1, 3), 10});
        far = ds::addChunk(w, t, {kNullEntity, 100, 0, true, box(50, 0, 51, 1), 1});
        ds::addBond(w, base, mid, strength);
        ds::addBond(w, mid, top, strength);
    }
    void applyCommand(Simulation&, const Command&) {}
    void hashState(Simulation&, Hasher&) {}
    int result(Simulation&) { return 0; }
    bool serializeState(Simulation&, Archive& ar) { return ar.ok(); }
};
static std::unique_ptr<Simulation> tower(std::int64_t strength) {
    auto host = std::make_unique<TowerHost>();
    host->strength = strength;
    auto sim = std::make_unique<Simulation>(SimConfig{1, 20, 0, true}, std::move(host));
    sim->setup(Json::object(), Json::object());
    return sim;
}

static void ticks() {
    auto weak = tower(15);
    auto& h = weak->module().as<TowerHost>();
    weak->step();
    auto& w = weak->world();
    AIVERSE_TEST_CHECK(w.tryGetConst<fr::Member>(h.mid)->detached && w.tryGetConst<fr::Member>(h.top)->detached);
    AIVERSE_TEST_CHECK(!w.tryGetConst<fr::Member>(h.base)->detached);
    AIVERSE_TEST_CHECK(ds::dirtyRegion(w).has_value());

    auto strong = tower(25);  // carries 20: holds
    auto& s = strong->module().as<TowerHost>();
    strong->step();
    auto& sw = strong->world();
    AIVERSE_TEST_CHECK(!sw.tryGetConst<fr::Member>(s.mid)->detached && !sw.tryGetConst<fr::Member>(s.top)->detached);
    // Load can be switched off.
    auto off = tower(15);
    off->world().get<ds::Settings>(ds::root(off->world())).loadPaths = false;
    off->step();
    AIVERSE_TEST_CHECK(!off->world().tryGetConst<fr::Member>(off->module().as<TowerHost>().mid)->detached);

    // Gravity (sharedLoad): the same tower hung from its top. The tree model lets the anchored top carry the two
    // chunks under it (20 < 25); with supports only from below they hang on nothing and their bonds tear.
    for (const bool shared : {false, true}) {
        auto hung = tower(25);
        auto& hh = hung->module().as<TowerHost>();
        auto& hw = hung->world();
        hw.get<fr::Member>(hh.base).anchored = false;
        hw.get<ds::Chunk>(hh.base).anchored = false;
        hw.get<fr::Member>(hh.top).anchored = true;
        hw.get<ds::Chunk>(hh.top).anchored = true;
        hw.get<ds::Settings>(ds::root(hw)).sharedLoad = shared;
        hung->step();
        AIVERSE_TEST_CHECK(hw.tryGetConst<fr::Member>(hh.mid)->detached == shared && !hw.tryGetConst<fr::Member>(hh.top)->detached);
    }

    // Area damage: an explosion at the top breaks it, the far anchor is untouched; keys shared with direct damage.
    AIVERSE_TEST_CHECK(ds::applyAreaDamage(sw, {5, {Real::fromRatio(1, 2), Real::fromInt(3), Real::fromRatio(1, 2)}, Real::fromInt(2), 110}));
    AIVERSE_TEST_CHECK(!ds::applyDamage(sw, {5, s.mid, 1}));
    AIVERSE_TEST_CHECK(!ds::applyAreaDamage(sw, {6, {}, Real::fromInt(200), 10}));  // radius over 128 m
    AIVERSE_TEST_CHECK(!ds::applyAreaDamage(sw, {6, {}, Real::fromInt(2), 0}));
    strong->step();
    AIVERSE_TEST_CHECK(sw.alive(s.top) && sw.tryGetConst<ds::Chunk>(s.top)->health == 0);
    AIVERSE_TEST_CHECK(sw.tryGetConst<ds::Chunk>(s.mid)->health < 100 && sw.tryGetConst<ds::Chunk>(s.mid)->health > 0);
    AIVERSE_TEST_CHECK(sw.tryGetConst<ds::Chunk>(s.far)->health == 100);
    AIVERSE_TEST_CHECK(!ds::applyAreaDamage(sw, {5, {}, Real::fromInt(1), 10}));  // key not above the last

    // Same inputs, same state; save/load keeps queued area damage.
    auto a = tower(25), b = tower(25);
    for (auto* x : {a.get(), b.get()})
        AIVERSE_TEST_CHECK(ds::applyAreaDamage(x->world(), {9, {Real{}, Real::fromInt(1), Real{}}, Real::fromInt(3), 70}));
    const std::string saved = a->serialize();
    auto c = tower(25);
    std::string why;
    AIVERSE_TEST_CHECK(c->deserialize(saved, &why) && ds::stats(c->world()).queuedDamage == 0);
    a->step();
    b->step();
    c->step();
    AIVERSE_TEST_CHECK(a->checksum() == b->checksum() && a->checksum() == c->checksum());
}

// A bay: three columns on a footing carry two slab cells; an upper column stands on both cells over the middle one.
// Losing the middle column leaves each cell held at its far edge only. With bending the joints tear and the bay
// (both cells and the upper column) comes down while the outer columns stand; with shares alone the cells hang on.
struct BayHost final {
    Entity footing = kNullEntity, left = kNullEntity, middle = kNullEntity, right = kNullEntity, s1 = kNullEntity,
           s2 = kNullEntity, upper = kNullEntity;
    bool bending = true;
    std::string name() const { return "destruction-bay-host"; }
    void setup(Simulation& sim, const Json&, const Json&) {
        ds::install(sim);
        auto& w = sim.world();
        const Entity t = ds::createDestructible(w);
        footing = ds::addChunk(w, t, {kNullEntity, 1000, 0, true, box(0, 0, 9, 1), 1});
        left = ds::addChunk(w, t, {kNullEntity, 1000, 0, false, box(0, 1, 1, 4), 10});
        middle = ds::addChunk(w, t, {kNullEntity, 1000, 0, false, box(4, 1, 5, 4), 10});
        right = ds::addChunk(w, t, {kNullEntity, 1000, 0, false, box(8, 1, 9, 4), 10});
        s1 = ds::addChunk(w, t, {kNullEntity, 1000, 0, false, {{Real::fromInt(0), Real::fromInt(4), Real{}}, {Real::fromRatio(9, 2), Real::fromInt(5), Real::fromInt(1)}}, 100});
        s2 = ds::addChunk(w, t, {kNullEntity, 1000, 0, false, {{Real::fromRatio(9, 2), Real::fromInt(4), Real{}}, {Real::fromInt(9), Real::fromInt(5), Real::fromInt(1)}}, 100});
        upper = ds::addChunk(w, t, {kNullEntity, 1000, 0, false, box(4, 5, 5, 8), 200});
        for (const auto& [a, b] : {std::pair{footing, left}, std::pair{footing, middle}, std::pair{footing, right}, std::pair{left, s1},
                                  std::pair{middle, s1}, std::pair{middle, s2}, std::pair{right, s2}, std::pair{s1, s2},
                                  std::pair{upper, s1}, std::pair{upper, s2}})
            ds::addBond(w, a, b, 500);
        auto& st = w.get<ds::Settings>(ds::root(w));
        st.sharedLoad = true;
        st.bendingLoad = bending;
    }
    void applyCommand(Simulation&, const Command&) {}
    void hashState(Simulation&, Hasher&) {}
    int result(Simulation&) { return 0; }
    bool serializeState(Simulation&, Archive& ar) { return ar.ok(); }
};
static void bay() {
    for (const bool bending : {true, false}) {
        auto host = std::make_unique<BayHost>();
        host->bending = bending;
        auto sim = std::make_unique<Simulation>(SimConfig{1, 20, 0, true}, std::move(host));
        sim->setup(Json::object(), Json::object());
        auto& h = sim->module().as<BayHost>();
        auto& w = sim->world();
        for (int t = 0; t < 3; ++t) sim->step();
        auto down = [&](Entity e) { return w.tryGetConst<fr::Member>(e)->detached; };
        AIVERSE_TEST_CHECK(!down(h.s1) && !down(h.s2) && !down(h.upper) && !down(h.middle));  // intact: stands
        AIVERSE_TEST_CHECK(ds::applyDamage(w, {77, h.middle, 5000}));
        for (int t = 0; t < 6; ++t) sim->step();
        AIVERSE_TEST_CHECK(!down(h.left) && !down(h.right));
        AIVERSE_TEST_CHECK(down(h.s1) == bending && down(h.s2) == bending && down(h.upper) == bending);
    }
}

int main() {
    kernels();
    ticks();
    bay();
    std::cout << "PASS SHATTER D3: area damage kernel, load paths (longest support chains, bending), tower collapse, bay over a lost column, area damage in the tick, determinism\n";
    return 0;
}
