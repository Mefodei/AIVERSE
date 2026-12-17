// SHATTER D4: deterministic debris integrator (CPU reference of the GPU twin) and debris bodies in the tick.
#include "engine/destruction/Destruction.h"
#include "tests/AlwaysCheck.h"
#include <iostream>
#include <cmath>
#include <memory>
#include <vector>

using namespace aiverse;
namespace ds = aiverse::destruction;
namespace fr = aiverse::fracture;

static world::Bounds box(int x0, int y0, int x1, int y1) {
    return {{Real::fromInt(x0), Real::fromInt(y0), Real{}}, {Real::fromInt(x1), Real::fromInt(y1), Real::fromInt(1)}};
}
static ds::DebrisParams params(int gravity, int ground, int bounce, int friction, int rest, int lifetime, int count) {
    ds::DebrisParams p;
    p.motion = {gravity, ground, bounce, friction};
    p.limits = {rest, lifetime, count, 0};
    return p;
}

static void reference() {
    // A 1 m cube (half 128) dropped from 3 m: falls, bounces lower each time and rests exactly on the ground.
    ds::DebrisState s;
    s.pos = {0, 3 * 256, 0, 0};
    s.half = {128, 128, 128, 0};
    s.vel = {1000, 0, -500, 0};
    const auto p = params(65536 * 98 / 10 / 3600, 0, 64, 200, 2000, 100000, 1);
    AIVERSE_TEST_CHECK(ds::validDebrisParams(p) && ds::validDebrisState(s));
    int contacts = 0, restTick = -1;
    std::int32_t prevVy = 0;
    for (int t = 0; t < 2000 && restTick < 0; ++t) {
        prevVy = s.vel[1];
        ds::debrisStep(s, p);
        AIVERSE_TEST_CHECK(s.pos[1] - s.half[1] >= 0);  // never below the ground
        if (s.vel[1] > 0 && prevVy <= 0) ++contacts;
        if (s.pos[3] & ds::kDebrisResting) restTick = t;
    }
    AIVERSE_TEST_CHECK(restTick > 30 && contacts >= 1);
    AIVERSE_TEST_CHECK(s.pos[1] == 128 && s.vel == (std::array<std::int32_t, 4>{0, 0, 0, 0}) && s.sub[0] == 0);
    AIVERSE_TEST_CHECK(s.pos[0] > 0 && s.pos[2] < 0);  // drifted along its velocity, slowed by friction
    const auto rested = s;
    ds::debrisStep(s, p);  // resting: only the age moves
    AIVERSE_TEST_CHECK(s.pos == rested.pos && s.sub[3] == rested.sub[3] + 1);

    // Lifetime: expires after exactly `lifetime` steps, then never changes.
    ds::DebrisState e;
    e.pos = {0, 2560, 0, 0};
    e.half = {10, 10, 10, 0};
    const auto pl = params(100, 0, 0, 0, 1, 5, 1);
    for (int t = 0; t < 5; ++t) ds::debrisStep(e, pl);
    AIVERSE_TEST_CHECK(!(e.pos[3] & ds::kDebrisExpired) && e.sub[3] == 5);
    ds::debrisStep(e, pl);
    AIVERSE_TEST_CHECK(e.pos[3] & ds::kDebrisExpired);
    const auto frozen = e;
    ds::debrisStep(e, pl);
    AIVERSE_TEST_CHECK(e.pos == frozen.pos && e.sub == frozen.sub);

    // Negative sub-step motion: floor division keeps sub in 0..255 and is exact.
    ds::DebrisState n;
    n.pos = {0, 100000, 0, 0};
    n.vel = {-300, 0, 77, 0};
    const auto p0 = params(0, -ds::kMaxDebrisGround, 0, 0, 0, 1000, 1);
    std::int64_t x = 0;
    for (int t = 0; t < 10; ++t) {
        ds::debrisStep(n, p0);
        AIVERSE_TEST_CHECK(n.sub[0] >= 0 && n.sub[0] <= 255);
    }
    x = std::int64_t(n.pos[0]) * 256 + n.sub[0];
    AIVERSE_TEST_CHECK(x == -3000);
    AIVERSE_TEST_CHECK(std::int64_t(n.pos[2]) * 256 + n.sub[2] == 770);

    // Velocity clamp and invalid inputs.
    ds::DebrisState fast;
    fast.pos = {0, 1 << 20, 0, 0};
    fast.vel = {ds::kMaxDebrisSpeed, 0, 0, 0};
    ds::debrisStep(fast, params(ds::kMaxDebrisSpeed, 0, 0, 0, 0, 1000, 1));
    AIVERSE_TEST_CHECK(fast.vel[1] == -ds::kMaxDebrisSpeed);
    AIVERSE_TEST_CHECK(!ds::validDebrisParams(params(-1, 0, 0, 0, 0, 1, 1)));
    AIVERSE_TEST_CHECK(!ds::validDebrisParams(params(1, 0, 256, 0, 0, 1, 1)));
    AIVERSE_TEST_CHECK(!ds::validDebrisParams(params(1, 0, 0, 0, 0, 0, 1)));
    ds::DebrisState bad;
    bad.sub = {256, 0, 0, 0};
    AIVERSE_TEST_CHECK(!ds::validDebrisState(bad));
}

// A tower: base (anchored) - mid - top, plus a loose pair and a lone chunk. Mid's bond carries 20 > 15 and breaks:
// mid + top fall as one island (their bond holds).
struct DebrisHost final {
    Entity base = kNullEntity, mid = kNullEntity, top = kNullEntity, other = kNullEntity, cosmeticTop = kNullEntity;
    ds::DebrisMode mode = ds::DebrisMode::Gameplay;
    std::uint32_t maxBodies = 512;
    std::string name() const { return "destruction-debris-host"; }
    void setup(Simulation& sim, const Json&, const Json&) {
        ds::install(sim);
        auto& w = sim.world();
        auto& settings = w.get<ds::DebrisSettings>(ds::root(w));
        settings.tickRate = 20;
        settings.lifetime = 400;
        settings.maxBodies = maxBodies;
        const Entity t = ds::createDestructible(w, {0, 0, mode});
        // Anchored bracket beside the column (side bond): once it gives way nothing is under the island.
        base = ds::addChunk(w, t, {kNullEntity, 100, 0, true, box(-1, 1, 0, 2), 10});
        mid = ds::addChunk(w, t, {kNullEntity, 100, 0, false, box(0, 1, 1, 2), 10});
        top = ds::addChunk(w, t, {kNullEntity, 100, 0, false, box(0, 2, 1, 3), 10});
        ds::addBond(w, base, mid, 15);
        ds::addBond(w, mid, top, 15);
        // A separate unsupported chunk high up: its own island.
        other = ds::addChunk(w, t, {kNullEntity, 100, 0, false, box(10, 5, 11, 6), 1});
    }
    void applyCommand(Simulation&, const Command&) {}
    void hashState(Simulation&, Hasher&) {}
    int result(Simulation&) { return 0; }
    bool serializeState(Simulation&, Archive& ar) { return ar.ok(); }
};
static std::unique_ptr<Simulation> make(ds::DebrisMode mode = ds::DebrisMode::Gameplay, std::uint32_t maxBodies = 512) {
    auto host = std::make_unique<DebrisHost>();
    host->mode = mode;
    host->maxBodies = maxBodies;
    auto sim = std::make_unique<Simulation>(SimConfig{1, 20, 0, true}, std::move(host));
    sim->setup(Json::object(), Json::object());
    return sim;
}

static void ticks() {
    auto sim = make();
    auto& h = sim->module().as<DebrisHost>();
    auto& w = sim->world();
    sim->step();
    AIVERSE_TEST_CHECK(w.tryGetConst<fr::Member>(h.mid)->detached && w.tryGetConst<fr::Member>(h.top)->detached);
    auto st = ds::stats(w);
    AIVERSE_TEST_CHECK(st.debrisBodies == 2 && st.restingBodies == 0 && st.droppedIslands == 0);
    const auto* pm = w.tryGetConst<ds::DebrisPiece>(h.mid);
    const auto* pt = w.tryGetConst<ds::DebrisPiece>(h.top);
    const auto* po = w.tryGetConst<ds::DebrisPiece>(h.other);
    AIVERSE_TEST_CHECK(pm && pt && po && pm->body == pt->body && pm->body != po->body);
    AIVERSE_TEST_CHECK(!w.has<ds::DebrisPiece>(h.base));
    const auto* island = w.tryGetConst<ds::DebrisBody>(pm->body);
    AIVERSE_TEST_CHECK(island->mass == 20 && island->state.half[1] == 256);  // 2 m tall island, half 1 m

    // Mid-fall save: a restored copy continues bit for bit.
    for (int t = 0; t < 5; ++t) sim->step();
    const std::string saved = sim->serialize();
    auto copy = make();
    std::string why;
    AIVERSE_TEST_CHECK(copy->deserialize(saved, &why));
    for (int t = 0; t < 40; ++t) {
        sim->step();
        copy->step();
    }
    AIVERSE_TEST_CHECK(sim->checksum() == copy->checksum());
    // Both islands rest on the ground plane (y = 0): the chunk boxes moved with their bodies.
    st = ds::stats(w);
    AIVERSE_TEST_CHECK(st.restingBodies == 2);
    // The bodies spin (seeded by their event keys), so they lie tilted: the lowest point touches the ground.
    const Real eps = Real::fromRatio(1, 64);
    auto near = [&](Real a, Real b) { return a - b < eps && b - a < eps; };
    const auto im = ds::chunkBox(w, h.mid), itop = ds::chunkBox(w, h.top);
    AIVERSE_TEST_CHECK(near(fxMin(im.min.y, itop.min.y), Real{}));
    AIVERSE_TEST_CHECK(near(ds::chunkBox(w, h.other).min.y, Real{}));
    AIVERSE_TEST_CHECK(ds::chunkBox(w, h.base).min.y == Real::fromInt(1) && w.tryGetConst<ds::Chunk>(h.mid)->box.min.y == Real::fromInt(1));
    const auto* lying = w.tryGetConst<ds::DebrisBody>(w.tryGetConst<ds::DebrisPiece>(h.other)->body);
    AIVERSE_TEST_CHECK(lying->rotation[3] != 16384 && lying->spin == (std::array<std::int32_t, 4>{0, 0, 0, 0}));

    // Lifetime: bodies leave the world, chunks are marked gone, the dirty region covers the rubble.
    for (int t = 0; t < 400; ++t) sim->step();
    st = ds::stats(w);
    AIVERSE_TEST_CHECK(st.debrisBodies == 0 && st.goneChunks == 3);
    AIVERSE_TEST_CHECK(w.tryGetConst<ds::DebrisPiece>(h.top)->gone);

    // Cosmetic destructibles spawn no bodies; a full budget drops islands and counts them.
    auto cosmetic = make(ds::DebrisMode::Cosmetic);
    cosmetic->step();
    AIVERSE_TEST_CHECK(ds::stats(cosmetic->world()).debrisBodies == 0);
    auto tight = make(ds::DebrisMode::Gameplay, 1);
    tight->step();
    st = ds::stats(tight->world());
    AIVERSE_TEST_CHECK(st.debrisBodies == 1 && st.droppedIslands == 1);

    // External motion: only in the float mode; in the deterministic mode SHATTER keeps integrating.
    auto ext = make();
    ext->world().get<ds::DebrisSettings>(ds::root(ext->world())).external = true;
    ext->step();
    auto& ew = ext->world();
    const auto bodies = ds::externalDebris(ew);
    if (ds::externalDebrisAllowed()) {
        AIVERSE_TEST_CHECK(bodies.size() == 2);
        AIVERSE_TEST_CHECK(ds::setDebrisPose(ew, bodies[0], {Real{}, Real::fromInt(4), Real{}}, {Real{}, Real{}, Real{}, Real::fromInt(1)}, true));
        const auto* b = ew.tryGetConst<ds::DebrisBody>(bodies[0]);
        AIVERSE_TEST_CHECK(b->state.pos[1] == 1024 && (b->state.pos[3] & ds::kDebrisResting) && b->rotation[3] == 16384);
    } else {
        AIVERSE_TEST_CHECK(bodies.empty() && ds::stats(ew).externalBodies == 0);
        const Entity body = ew.tryGetConst<ds::DebrisPiece>(ext->module().as<DebrisHost>().top)->body;
        AIVERSE_TEST_CHECK(!ds::setDebrisPose(ew, body, {}, {Real{}, Real{}, Real{}, Real::fromInt(1)}, false));
    }

    // Same inputs, same state.
    auto a = make(), b = make();
    for (int t = 0; t < 30; ++t) {
        a->step();
        b->step();
    }
    AIVERSE_TEST_CHECK(a->checksum() == b->checksum());
}

// Rotation and contacts of the three-phase tick (Debris.h).
static void contacts() {
    // Quaternion step stays unit; a spin of w rad per tick turns by about w per tick.
    std::array<std::int32_t, 4> q{0, 0, 0, 16384};
    for (int t = 0; t < 100; ++t) ds::debrisRotate(q, {0, 164, 0, 0});  // 0.01 rad per tick about y
    AIVERSE_TEST_CHECK(ds::validDebrisSpin({q, {}, {}}));
    const double angle = 2.0 * std::atan2(double(q[1]), double(q[3]));
    AIVERSE_TEST_CHECK(angle > 0.9 && angle < 1.1);
    AIVERSE_TEST_CHECK(ds::debrisIsqrt(0) == 0 && ds::debrisIsqrt(15) == 3 && ds::debrisIsqrt(16) == 4 &&
                       ds::debrisIsqrt(0xffffffffu) == 65535);
    // Identity rotation: extent == half exactly; 90 degrees about y swaps x and z.
    const std::array<std::int32_t, 4> half{256, 128, 64, 0};
    AIVERSE_TEST_CHECK(ds::debrisExtent({0, 0, 0, 16384}, half) == half);
    const auto e = ds::debrisExtent({0, 11585, 0, 11585}, half);
    AIVERSE_TEST_CHECK(std::abs(e[0] - 64) <= 1 && e[1] == 128 && std::abs(e[2] - 256) <= 1);

    // A body falls onto a static box and rests on its top; a second body lands on the first.
    auto p = params(40, -100000, 0, 200, 300, 1000, 2);
    std::vector<ds::DebrisState> bodies(2);
    std::vector<ds::DebrisSpin> spins(2);
    bodies[0].pos = {0, 1024, 0, 0};
    bodies[0].half = {128, 128, 128, 0};
    bodies[1].pos = {32, 2048, 0, 0};
    bodies[1].half = {128, 128, 128, 0};
    std::vector<ds::DebrisStatic> statics(1);
    statics[0].centre = {0, 0, 0, 0};
    statics[0].half = {512, 256, 512, 0};
    p.limits[3] = 1;
    AIVERSE_TEST_CHECK(ds::validDebrisParams(p) && ds::validDebrisStatic(statics[0]));
    for (int t = 0; t < 200; ++t) ds::debrisTickReference(bodies, spins, statics, p);
    AIVERSE_TEST_CHECK((bodies[0].pos[3] & ds::kDebrisResting) && (bodies[1].pos[3] & ds::kDebrisResting));
    AIVERSE_TEST_CHECK(std::abs(bodies[0].pos[1] - (256 + 128)) <= 8);         // on the box top
    AIVERSE_TEST_CHECK(std::abs(bodies[1].pos[1] - (256 + 256 + 128)) <= 16);  // on the first body
    // Side contact only (touching): no support, the body keeps falling past the box.
    std::vector<ds::DebrisState> side(1);
    std::vector<ds::DebrisSpin> sideSpin(1);
    side[0].pos = {512 + 128, 512, 0, 0};
    side[0].half = {128, 128, 128, 0};
    auto ps = p;
    ps.limits[2] = 1;
    for (int t = 0; t < 120; ++t) ds::debrisTickReference(side, sideSpin, statics, ps);
    AIVERSE_TEST_CHECK(side[0].pos[1] < 0 && !(side[0].pos[3] & ds::kDebrisResting));
    // Overhang: a long slab lands with one end on a narrow post (the column next to the lost one); its centre is
    // beyond the post, so it does not rest there: it slides off that side, tips, and falls past the post.
    std::vector<ds::DebrisState> over(1);
    std::vector<ds::DebrisSpin> overSpin(1);
    over[0].pos = {768, 768, 0, 0};
    over[0].half = {768, 64, 256, 0};  // 6 m x 0.5 m x 2 m, centre 3 m right of the post's middle
    std::vector<ds::DebrisStatic> post(1);
    post[0].half = {64, 640, 64, 0};  // 1 x 5 x 1 m post, top at 2.5 m
    auto po = params(40, -2560, 0, 200, 300, 1000, 1);
    po.limits[3] = 1;
    int t0 = 0;
    for (; t0 < 600 && !(over[0].pos[3] & ds::kDebrisResting); ++t0) ds::debrisTickReference(over, overSpin, post, po);
    AIVERSE_TEST_CHECK(over[0].pos[1] < -640 && over[0].pos[0] > 768);  // ended below the post, pushed away from it
    // The same slab centred over a broad block rests on it.
    std::vector<ds::DebrisState> on(1);
    std::vector<ds::DebrisSpin> onSpin(1);
    on[0].pos = {0, 768, 0, 0};
    on[0].half = {768, 64, 256, 0};
    std::vector<ds::DebrisStatic> block(1);
    block[0].half = {256, 640, 256, 0};
    for (int t = 0; t < 600 && !(on[0].pos[3] & ds::kDebrisResting); ++t) ds::debrisTickReference(on, onSpin, block, po);
    AIVERSE_TEST_CHECK((on[0].pos[3] & ds::kDebrisResting) && std::abs(on[0].pos[1] - (640 + 64)) <= 16);
    // A ghost (born inside a box) falls through it untouched and turns solid once it is free.
    std::vector<ds::DebrisState> g(1);
    std::vector<ds::DebrisSpin> gSpin(1);
    g[0].pos = {0, 0, 0, ds::kDebrisGhost};
    g[0].half = {64, 64, 64, 0};
    std::vector<ds::DebrisStatic> slab(1);
    slab[0].half = {512, 128, 512, 0};
    auto pg = params(4000, -2048, 0, 200, 300, 1000, 1);
    pg.limits[3] = 1;
    ds::debrisTickReference(g, gSpin, slab, pg);
    AIVERSE_TEST_CHECK((g[0].pos[3] & ds::kDebrisGhost) && g[0].pos[1] < 0);
    for (int t = 0; t < 60 && (g[0].pos[3] & ds::kDebrisGhost); ++t) ds::debrisTickReference(g, gSpin, slab, pg);
    AIVERSE_TEST_CHECK(!(g[0].pos[3] & ds::kDebrisGhost) && g[0].pos[1] <= -128 - 64);
    // Two moving bodies that overlap are pushed apart symmetrically.
    std::vector<ds::DebrisState> pair(2);
    std::vector<ds::DebrisSpin> pairSpin(2);
    pair[0].pos = {0, 4096, 0, 0};
    pair[1].pos = {200, 4096, 0, 0};
    pair[0].half = pair[1].half = {128, 128, 128, 0};
    pair[0].vel = {1000, 0, 0, 0};
    pair[1].vel = {-1000, 0, 0, 0};
    auto pp = params(0, -100000, 0, 256, 0, 1000, 2);
    ds::debrisTickReference(pair, pairSpin, {}, pp);
    AIVERSE_TEST_CHECK(pair[1].pos[0] - pair[0].pos[0] >= 254 && pair[0].vel[0] == 0 && pair[1].vel[0] == 0);
}

// Collapse settings: brittle islands (one body per chunk), scatter at spawn, toppling onto the broadest face.
static void collapse() {
    auto sim = make();
    auto& h = sim->module().as<DebrisHost>();
    auto& w = sim->world();
    auto& settings = w.get<ds::DebrisSettings>(ds::root(w));
    settings.brittle = true;
    settings.scatter = Real::fromInt(2);
    settings.tumble = 1024;
    settings.topple = 1024;
    sim->step();
    const auto* pm = w.tryGetConst<ds::DebrisPiece>(h.mid);
    const auto* pt = w.tryGetConst<ds::DebrisPiece>(h.top);
    AIVERSE_TEST_CHECK(pm && pt && pm->body != pt->body && ds::stats(w).debrisBodies == 3);
    const auto* bm = w.tryGetConst<ds::DebrisBody>(pm->body);
    const std::int32_t range = 2 * 65536 / 20;  // 2 m/s at 20 ticks per second
    AIVERSE_TEST_CHECK(std::abs(bm->state.vel[0]) <= range && std::abs(bm->state.vel[2]) <= range && (bm->state.vel[0] | bm->state.vel[2]) != 0);
    // A save keeps the settings; the restored copy continues bit for bit.
    auto copy = make();
    std::string why;
    AIVERSE_TEST_CHECK(copy->deserialize(sim->serialize(), &why));
    const auto& cs = copy->world().get<ds::DebrisSettings>(ds::root(copy->world()));
    AIVERSE_TEST_CHECK(cs.brittle && cs.scatter == Real::fromInt(2) && cs.tumble == 1024 && cs.topple == 1024);
    for (int t = 0; t < 200; ++t) {
        sim->step();
        copy->step();
    }
    AIVERSE_TEST_CHECK(sim->checksum() == copy->checksum() && ds::stats(w).restingBodies == 3);

    // Toppling in the integrator: a 2 x 2 x 0.25 m plate standing on its edge falls over and rests lying flat.
    ds::DebrisState plate;
    plate.pos = {0, 300, 0, 0};
    plate.half = {256, 256, 32, 0};  // thinnest along local z: standing upright
    ds::DebrisSpin r;
    auto p = params(65536 * 98 / 10 / 3600, 0, 32, 200, 1500, 100000, 1);
    p.shape = {1024, 0, 0, 0};
    AIVERSE_TEST_CHECK(ds::validDebrisParams(p));
    std::vector<ds::DebrisState> one{plate};
    std::vector<ds::DebrisSpin> spin{r};
    int t = 0;
    for (; t < 400 && !(one[0].pos[3] & ds::kDebrisResting); ++t) ds::debrisTickReference(one, spin, {}, p);
    const auto m = ds::debrisMatrix(spin[0].rot);
    AIVERSE_TEST_CHECK(t < 400 && std::abs(m[5]) >= 16220);  // local z (column 2) now vertical
    AIVERSE_TEST_CHECK(one[0].pos[1] - ds::debrisExtent(spin[0].rot, one[0].half)[1] == 0);  // lying on the ground
    // Without toppling the same plate rests on its edge.
    p.shape = {};
    std::vector<ds::DebrisState> two{plate};
    std::vector<ds::DebrisSpin> spin2{r};
    for (int k = 0; k < 400 && !(two[0].pos[3] & ds::kDebrisResting); ++k) ds::debrisTickReference(two, spin2, {}, p);
    AIVERSE_TEST_CHECK(spin2[0].rot == (std::array<std::int32_t, 4>{0, 0, 0, 16384}) && two[0].pos[1] == 256);
    // Out-of-range settings are refused.
    p.shape = {ds::kMaxDebrisSpin + 1, 0, 0, 0};
    AIVERSE_TEST_CHECK(!ds::validDebrisParams(p));
}

// splitOnDetach: chunks that lose support break into their runtime Voronoi pieces, which fall as their own bodies.
static void splitOnDetach() {
    auto sim = make();
    auto& h = sim->module().as<DebrisHost>();
    auto& w = sim->world();
    auto& settings = w.get<ds::DebrisSettings>(ds::root(w));
    settings.brittle = true;
    settings.splitOnDetach = true;
    ds::RuntimeFracture rf;
    rf.pieces = 6;
    rf.grid = 12;
    rf.minSize = Real::fromRatio(1, 4);
    w.add<ds::RuntimeFracture>(w.tryGetConst<ds::Chunk>(h.mid)->owner, rf);
    sim->step();
    AIVERSE_TEST_CHECK(w.tryGetConst<fr::Member>(h.mid)->broken && w.tryGetConst<fr::Member>(h.top)->broken);
    AIVERSE_TEST_CHECK(!w.has<ds::DebrisPiece>(h.mid) && !w.has<ds::DebrisPiece>(h.top));
    std::size_t pieces = 0;
    bool fromSplit = true;
    w.eachExistingConst<ds::DebrisPiece>([&](Entity e, const ds::DebrisPiece& p) {
        ++pieces;
        const auto* sp = w.tryGetConst<ds::SplitPiece>(e);
        fromSplit = fromSplit && sp && (sp->parent == h.mid || sp->parent == h.top || sp->parent == h.other) && p.body.valid();
    });
    AIVERSE_TEST_CHECK(pieces >= 5 && fromSplit && ds::stats(w).debrisBodies == pieces);
    // Deterministic: a save restores the setting and the copy continues bit for bit.
    auto copy = make();
    std::string why;
    AIVERSE_TEST_CHECK(copy->deserialize(sim->serialize(), &why));
    AIVERSE_TEST_CHECK(copy->world().get<ds::DebrisSettings>(ds::root(copy->world())).splitOnDetach);
    for (int t = 0; t < 120; ++t) {
        sim->step();
        copy->step();
    }
    AIVERSE_TEST_CHECK(sim->checksum() == copy->checksum());
}

// splitOnImpact: the chunks fall whole and break into their Voronoi pieces when they land; each piece flies on from
// where it is now as its own body, the parent body retires, no bond outlives the split.
static void splitOnImpact() {
    auto sim = make();
    auto& h = sim->module().as<DebrisHost>();
    auto& w = sim->world();
    auto& settings = w.get<ds::DebrisSettings>(ds::root(w));
    settings.brittle = true;
    settings.splitOnImpact = Real::fromInt(2);
    ds::RuntimeFracture rf;
    rf.pieces = 6;
    rf.grid = 12;
    rf.minSize = Real::fromRatio(1, 4);
    w.add<ds::RuntimeFracture>(w.tryGetConst<ds::Chunk>(h.mid)->owner, rf);
    sim->step();
    AIVERSE_TEST_CHECK(!w.tryGetConst<fr::Member>(h.mid)->broken && w.has<ds::DebrisPiece>(h.mid));  // falls whole
    auto copy = make();
    std::string why;
    AIVERSE_TEST_CHECK(copy->deserialize(sim->serialize(), &why));
    bool split = false;
    for (int t = 0; t < 180 && !split; ++t) {
        sim->step();
        copy->step();
        split = w.tryGetConst<fr::Member>(h.mid)->broken;
    }
    AIVERSE_TEST_CHECK(split);
    std::size_t pieces = 0;
    bool own = true;
    w.eachExistingConst<ds::SplitPiece>([&](Entity e, const ds::SplitPiece& sp) {
        if (sp.parent != h.mid) return;
        ++pieces;
        const auto* p = w.tryGetConst<ds::DebrisPiece>(e);
        own = own && p && p->body.valid() && w.tryGetConst<fr::Member>(e)->detached;
        // A piece starts where it is: near the ground, not back at the authored height of the tower.
        own = own && p && ds::chunkBox(w, e).min.y < Real::fromInt(2);
    });
    AIVERSE_TEST_CHECK(pieces >= 2 && own);
    std::size_t bonds = 0;
    w.eachExistingConst<fr::Bond>([&](Entity, const fr::Bond& b) { bonds += b.first == h.mid || b.second == h.mid; });
    AIVERSE_TEST_CHECK(bonds == 0);
    for (int t = 0; t < 120; ++t) {
        sim->step();
        copy->step();
    }
    AIVERSE_TEST_CHECK(sim->checksum() == copy->checksum());
}

int main() {
    reference();
    contacts();
    ticks();
    collapse();
    splitOnDetach();
    splitOnImpact();
    std::cout << "PASS SHATTER D4: debris integrator, islands, rest on ground, save mid-fall, lifetime, budget, external mode; rotation, contacts; brittle, scatter, topple; split on detach / impact\n";
    return 0;
}
