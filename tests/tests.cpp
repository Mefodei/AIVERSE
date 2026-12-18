// Dependency-free unit tests. Run: ctest  (or ./aiverse_tests [name filter])
// The suite is split into ordered parts (build memory: one 32k-line unit peaked at 4.3 GB in clang).
// tests/UnitTests.h holds the harness; this part holds the runner and the core tests:
// fixed point, ECS, JSON, commands, generic RTS gameplay, i18n, packs, audio, importers, game modes.
#define AIVERSE_TEST_PART 0
#include "UnitTests.h"
#include "apps/client/NoticeEvents.h"
#include "engine/view/game/MainCameraShake.h"
#include <chrono>
#include "engine/view/VisibilityField.h"
#include "engine/render/NativeMeshBatch.h"
#include "engine/render/FramePublicationEpoch.h"
#include "engine/view/CameraModelSnapshot.h"
#include "engine/render/CameraPostFxPool.h"
#include "engine/render/CameraFrameRecorder.h"
#include "engine/render/OwnerPrepareCommit.h"
#include <cstdlib>
#include "../engine/data/JsonCompose.h"
#include "engine/ui/UiLua.h"
#include "engine/ui/UiSpareBuffers.h"
#include "engine/gfx/PendingProgramBind.h"
extern "C" {
#include <lauxlib.h>
#include <lua.h>
#include <lualib.h>
}
#include <filesystem>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <functional>
#include <string>
#include <vector>
#include "engine/core/ECS.h"
#include "engine/core/Fixed.h"
#include "engine/core/FixedMath.h"
#include <cmath>
#include "engine/core/Random.h"
#include "engine/data/Json.h"
#include "engine/sim/Replay.h"
#include "engine/sim/Simulation.h"
#include "engine/game/ComputerPlayer.h"
#include "engine/game/Campaign.h"   // agent-mech
#include "engine/game/GameCore.h"
#include "apps/client/MatchFiles.h"
#include "engine/game/CampaignFight.h"
#include "../engine/roads/RoadNet.h"   // agent-roads
#include "engine/game/ScriptIeee.h"
#include "engine/game/Tiles.h"
#include "engine/spatial/CubeSphere.h"
#include <algorithm>


// ---------------- Fixed ----------------
TEST(fixed_basic_arithmetic) {
    Real a = Real::fromInt(3), b = Real::fromRatio(1, 2);
    CHECK((a + b) == Real::fromRatio(7, 2));
    CHECK((a * b) == Real::fromRatio(3, 2));
    CHECK((a / b) == Real::fromInt(6));
    CHECK((-a * b) == Real::fromRatio(-3, 2));
    CHECK((Real::fromInt(-7) / Real::fromInt(2)) == Real::fromRatio(-7, 2));
    CHECK(Real::fromRatio(-7, 2).toInt() == -3);   // trunc toward zero
    CHECK(Real::fromRatio(-7, 2).floorInt() == -4);
}

TEST(fixed_trig_turns) {
    // sin/cos over a full turn vs libm (test only), error <= 3 raw Q16 units
    int worst = 0;
    for (int64_t r = -70000; r <= 140000; r += 37) {
        const double a = double(r) / 65536.0 * 6.283185307179586;
        const int es = int(std::llround(std::sin(a) * 65536.0)), ec = int(std::llround(std::cos(a) * 65536.0));
        worst = std::max(worst, std::abs(int(q16(fxSinTurns(fromQ16(r)))) - es));
        worst = std::max(worst, std::abs(int(q16(fxCosTurns(fromQ16(r)))) - ec));
    }
    CHECK(worst <= 3);
    CHECK(fxSinTurns(Real::fromRatio(1, 4)) == Real::fromInt(1));
    CHECK(fxCosTurns(Real::fromRatio(1, 2)) == Real::fromInt(-1));
    // atan2 in all quadrants and scales
    int worstA = 0;
    for (int i = 0; i < 360; i += 7)
        for (int64_t scale : {int64_t(3), int64_t(65536), int64_t(65536) * 900}) {
            const double a = i * 3.141592653589793 / 180.0;
            const Real x = fromQ16(std::llround(std::cos(a) * double(scale)));
            const Real y = fromQ16(std::llround(std::sin(a) * double(scale)));
            if (x == Real{} && y == Real{}) continue;
            double expect = std::atan2(double(q16(y)), double(q16(x))) / 6.283185307179586 * 65536.0;
            const int got = int(q16(fxAtan2Turns(y, x)));
            int d = std::abs(got - int(std::llround(expect)));
            d = std::min(d, 65536 - d);
            if (scale > 3) worstA = std::max(worstA, d);
        }
    CHECK(worstA <= 3);
    CHECK(fxAtan2Turns(Real{}, Real{}) == Real{});
    CHECK(fxAtan2Turns(Real{}, Real::fromInt(-5)) == Real::fromRatio(1, 2));
    CHECK(std::abs(int(q16(fxAsinTurns(Real::fromInt(1)))) - 16384) <= 2);
    CHECK(std::abs(int(q16(fxAcosTurns(Real{}))) - 16384) <= 2);
    const Vec3 n = fxNormalize(Vec3{Real::fromInt(3), Real{}, Real::fromInt(4)});
    CHECK(std::abs(int(q16(n.x)) - 39322) <= 2 && std::abs(int(q16(n.z)) - 52429) <= 2);
}

TEST(fixed_parse_is_float_free) {
    bool ok = false;
    CHECK(Real::parse("1.5", &ok) == Real::fromRatio(3, 2) && ok);
    CHECK(Real::parse("-0.25", &ok) == Real::fromRatio(-1, 4) && ok);
    CHECK(Real::parse("42", &ok) == Real::fromInt(42) && ok);
    Real::parse("1e5", &ok); CHECK(!ok);
}

TEST(fixed_parse_range) {
    // The integer part has 47 bits: the largest values still parse exactly.
    bool ok = false;
    CHECK(Fixed::parse("140737488355327", &ok).raw == (INT64_MAX >> 16) << 16 && ok);
    CHECK(Fixed::parse("-140737488355327", &ok).raw == -((INT64_MAX >> 16) << 16) && ok);
    CHECK(Fixed::parse("140737488355327.99999", &ok).raw == INT64_MAX && ok);
    CHECK(Fixed::parse("0.0000001", &ok).raw == 0 && ok);
    CHECK(Fixed::parse("1.99999999999", &ok).raw == 2 * Fixed::kOne && ok);
    CHECK(Fixed::parse("-3.0000076", &ok).raw == -(3 * Fixed::kOne) && ok);
    // Out of range: rejected (callers turn !ok into their own error), never wrapped.
    for (const char* big : {"12345678901234567890", "140737488355328", "140737488355328.", "-140737488355328",
                            "140737488355327.9999924", "99999999999999999999999999999.5"}) {
        ok = true;
        const Fixed f = Fixed::parse(big, &ok);
        CHECK(!ok && (f.raw == INT64_MAX || f.raw == -INT64_MAX));
    }
    bool threw = false;
    try { (void)Json::parse("[12345678901234567890]")[0].integer(); } catch (const JsonError&) { threw = true; }
    CHECK(threw);
    threw = false;
    try { (void)Json::parse(R"({"": 140737488355328})")[""].fx(); } catch (const JsonError&) { threw = true; }
    CHECK(threw == kDeterministicSimulation);   // the Q47.16 range limit exists only in the deterministic mode
}

TEST(fixed_sqrt) {
    CHECK(fxSqrt(Fixed::fromInt(16)) == Fixed::fromInt(4));
    CHECK(fxSqrt(Fixed::fromInt(2)).raw == 92681); // floor(sqrt(2) * 65536)
    CHECK(fxSqrt(Fixed::fromInt(-1)) == Fixed{});
    CHECK(fxSqrt(Fixed::fromInt(1000000)) == Fixed::fromInt(1000));
}

TEST(fixed_large_multiply_portable_path) {
    // Values whose raw product overflows int64: checks the 128-bit path (MSVC uses the manual one).
    Fixed big = Fixed::fromInt(3000000);
    CHECK((big * Fixed::fromInt(1000)) == Fixed::fromInt(3000000000LL));
    CHECK((big * -Fixed::fromInt(1000)) == Fixed::fromInt(-3000000000LL));
}

// ---------------- Random ----------------
TEST(random_is_reproducible) {
    Random a(123), b(123), c(124);
    bool allSame = true, anyDiff = false;
    for (int i = 0; i < 1000; ++i) { uint32_t x = a.next(); if (x != b.next()) allSame = false; if (x != c.next()) anyDiff = true; }
    CHECK(allSame);
    CHECK(anyDiff);
    Random r(5);
    for (int i = 0; i < 1000; ++i) { auto v = r.range(-3, 3); CHECK(v >= -3 && v <= 3); }
}

// ---------------- ECS ----------------
struct Pos { int x; };
struct Vel { int v; };

TEST(ecs_create_destroy_and_generations) {
    World w;
    Entity a = w.create(), b = w.create();
    w.add<Pos>(a, Pos{1}); w.add<Pos>(b, Pos{2}); w.add<Vel>(b, Vel{5});
    int sum = 0, n = 0;
    w.each<Pos, Vel>([&](Entity, Pos& p, Vel& v) { sum += p.x + v.v; ++n; });
    CHECK(n == 1 && sum == 7);
    w.destroy(a);
    CHECK(!w.alive(a));
    Entity c = w.create();
    CHECK(c.index == a.index && c.gen == a.gen + 1); // recycled with new generation
    CHECK(!w.has<Pos>(c));
    CHECK(w.tryGet<Pos>(a) == nullptr); // stale handle is rejected
}

TEST(ecs_deferred_destroy_during_iteration) {
    World w;
    for (int i = 0; i < 10; ++i) { Entity e = w.create(); w.add<Pos>(e, Pos{i}); }
    w.each<Pos>([&](Entity e, Pos& p) { if (p.x % 2) w.destroyLater(e); });
    w.flush();
    CHECK(w.count<Pos>() == 5);
    int odd = 0;
    w.each<Pos>([&](Entity, Pos& p) { if (p.x % 2) ++odd; });
    CHECK(odd == 0);
}

// ---------------- JSON ----------------
TEST(json_parse) {
    Json j = Json::parse(R"({ // comment
        "a": 1.25, "b": [1, 2, 3], "c": {"d": "x\ny"}, "e": true, "f": null })");
    CHECK(j.getFx("a") == Real::fromRatio(5, 4));
    CHECK(j["b"].size() == 3 && j["b"][2].integer() == 3);
    CHECK(j["c"].getStr("d") == "x\ny");
    CHECK(j.getBool("e"));
    CHECK(j["f"].isNull());
    CHECK(j["missing"].isNull());
    bool threw = false;
    try { Json::parse("{\"a\": }"); } catch (const JsonError&) { threw = true; }
    CHECK(threw);
}

TEST(json_unicode_escape) {
    CHECK(Json::parse(R"("Aé€€")").str() == "A\xC3\xA9\xE2\x82\xAC\xE2\x82\xAC");
    // Every \u escape needs exactly four hex digits; anything else is a JsonError, never another exception.
    for (const char* bad : {R"("\u;000)", R"("\u;000")", R"("\u1;00")", R"("\u 041")", R"("\u+041")", R"("\u0x41")", R"("\u12")"}) {
        bool threw = false;
        try { Json::parse(bad); } catch (const JsonError&) { threw = true; }
        CHECK(threw);
    }
}

// ---------------- Commands / replays ----------------
TEST(command_serialization_roundtrip) {
    Command c;
    c.tick = 77; c.player = 3; c.flags = kCmdQueue; c.type = 9; c.seq = 12;
    c.units = {Entity{1, 2}, Entity{5, 0}};
    c.target = Entity{8, 1};
    c.point = {Real::fromRatio(-3, 2), Real::fromInt(0), Real::fromInt(7)};
    c.param = -42;
    ByteWriter w; writeCommand(w, c);
    ByteReader r(w.buf.data(), w.buf.size());
    Command d = readCommand(r);
    CHECK(r.ok() && r.atEnd());
    CHECK(c == d);
}

// ---------------- Generic RTS gameplay ----------------

TEST(aiverse_rules_load) {
    game::Rules r = game::loadRules(Json::parseFile(kSkirmish + "/rules.json"));
    CHECK(r.findType("peasant") >= 0 && r.findType("townhall") >= 0);
    CHECK(r.types[size_t(r.findType("archer"))].weapons[0].projectileSpeed > Real{});
    CHECK(r.damageMult(uint16_t(std::find(r.damageTypes.begin(), r.damageTypes.end(), "siege") - r.damageTypes.begin()),
                       uint16_t(std::find(r.armorTypes.begin(), r.armorTypes.end(), "fortified") - r.armorTypes.begin())) == Real::parse("1.6"));
    bool threw = false;
    try { game::loadRules(Json::parse(R"({"types":{"a":{"produces":["nope"]}}})")); } catch (const std::exception&) { threw = true; }
    CHECK(threw);
    // module blocks: null is no block; anything else that is not an object (e.g. the JSON stored as a string) is an error
    for (const char* block : {"encounters", "topDown", "arsenal", "careers", "commerce"}) {
        game::loadRules(Json::parse(std::string(R"({"types": {"u": {"health": {"max": 10}}}, ")") + block + R"(": null})"));
        for (const char* bad : {R"("{\"bosses\": {}}")", "false", "[]", "3"}) {
            std::string what;
            try { game::loadRules(Json::parse(std::string(R"({"types": {"u": {"health": {"max": 10}}}, ")") + block + "\": " + bad + "}")); } catch (const std::exception& e) { what = e.what(); }
            CHECK(what == std::string(block) + ": expected an object");
        }
    }
}

TEST(aiverse_pathfinding_avoids_water) {
    game::MapGrid g;
    g.init(20, 10);
    for (int y = 0; y < 9; ++y) g.flags[size_t(g.index(10, y))] = game::kCellWater; // wall with a gap at y=9
    std::vector<Vec3> path;
    bool ok = g.findPath(g.cellCenter(2, 2), g.cellCenter(17, 2), game::kLayerGround, path);
    CHECK(ok && !path.empty());
    bool usedGap = false;
    for (auto& p : path) if (p.z.floorInt() >= 8) usedGap = true;
    CHECK(usedGap);
}

// The map grid's path request queue (NAV PathRequestQueue): completions in priority order within the per-tick
// budget, aging, repeats from the cache, and every completion equal to a direct findPath at that tick (also after
// a block drops the cache). Flat small, flat HPA* (>= 256 cells wide) maps.
TEST(map_path_requests) {
    for (int big = 0; big < 2; ++big) {
        game::MapGrid g;
        const int W = big ? 260 : 64, H = big ? 120 : 48;
        g.init(W, H);
        uint32_t s = 77u + uint32_t(big);
        auto rnd = [&](uint32_t n) { s = s * 1664525u + 1013904223u; return (s >> 8) % n; };
        for (int k = 0; k < W * H / 40; ++k) g.flags[size_t(g.index(int(rnd(uint32_t(W))), int(rnd(uint32_t(H)))))] = game::kCellWater;
        for (int x = 4; x < W - 4; ++x) if (x % 23) g.flags[size_t(g.index(x, H / 2))] = game::kCellWater;
        const uint32_t budget = 150;
        g.pathRequests().configure({budget, 4, 64, 2});
        struct Q { Vec3 a, b; int32_t pr; bool soft; int clear; };
        std::vector<Q> qs;
        for (int k = 0; k < 30; ++k) {
            const Vec3 a = g.cellCenter(int(rnd(uint32_t(W))), int(rnd(uint32_t(H)))), b = g.cellCenter(int(rnd(uint32_t(W))), int(rnd(uint32_t(H))));
            qs.push_back({a, b, int32_t(rnd(3)), k % 9 == 4, k % 3});
            if (k % 5 == 2) qs.push_back({a, b, int32_t(rnd(3)), false, k % 3});   // repeat of the same request
        }
        std::map<uint32_t, size_t> idOf;
        for (size_t i = 0; i < qs.size(); ++i) idOf[g.requestPath(qs[i].a, qs[i].b, game::kLayerGround, qs[i].pr, 0, 40000, qs[i].clear, qs[i].soft)] = i;
        size_t done = 0, cached = 0, blocked = 0, spread = 0, running = 0;
        for (uint64_t tick = 1; done < qs.size() && tick < 5000; ++tick) {
            if (tick == 4) { g.block(W / 2 - 3, H / 2 - 6, 6, 12, 1); ++blocked; }
            const auto out = g.servePathRequests(tick);
            for (const auto& [id, i] : idOf) running += g.pathRequests().status(id) == nav::PathRequestStatus::Running;
            for (const auto& c : out) {
                const auto& q = qs[idOf.at(c.id)];
                std::vector<Vec3> want;
                const bool found = g.findPath(q.a, q.b, game::kLayerGround, want, 40000, q.clear, q.soft);
                CHECK(c.found == found && c.result == want);
                cached += c.cached;
                spread += c.work > budget && !q.soft;   // a search spread over several ticks
                CHECK(!(c.cached && q.soft));
                CHECK(g.pathRequests().status(c.id) == nav::PathRequestStatus::Unknown);
            }
            done += out.size();
        }
        CHECK(done == qs.size() && g.pathRequests().pending() == 0 && g.pathRequests().active() == 0);
        CHECK(cached > 0 && blocked == 1 && spread > 0 && running > 0);
        // priority order within a tick and aging across ticks (one search in flight, unlimited budget)
        g.pathRequests().configure({1u << 30, 2, 0, 1});
        const uint32_t lo = g.requestPath(qs[0].a, qs[0].b, game::kLayerGround, 0, 1000);
        const uint32_t hi = g.requestPath(qs[1].a, qs[1].b, game::kLayerGround, 1, 1000);
        auto first = g.servePathRequests(1000);
        CHECK(first.size() == 2 && first[0].id == hi && first[1].id == lo);
        const uint32_t young = g.requestPath(qs[2].a, qs[2].b, game::kLayerGround, 1, 1004);
        const uint32_t old = g.requestPath(qs[3].a, qs[3].b, game::kLayerGround, 0, 1000);   // 0 + 4 / 2 = 2 > 1
        auto second = g.servePathRequests(1004);
        CHECK(second.size() == 2 && second[0].id == old && second[1].id == young);
        // cancel a running search
        g.pathRequests().configure({5, 2, 0, 1});
        const uint32_t far = g.requestPath(g.cellCenter(1, 1), g.cellCenter(W - 2, H - 2), game::kLayerGround, 0, 2000);
        g.servePathRequests(2000);
        CHECK(g.pathRequests().status(far) == nav::PathRequestStatus::Running);
        CHECK(g.pathRequests().cancel(far) && g.pathRequests().status(far) == nav::PathRequestStatus::Unknown);
    }
}

TEST(aiverse_train_and_gather) {
    auto sim = makeSim(kSkirmish, "maps/valley.json", 1);
    World& w = sim->world();
    int gold = mod(*sim).rules().findResource("gold");
    Real before = sideEconomy(w, 1).stock[size_t(gold)];
    Entity hall = findType(*sim, "townhall", 1), worker = findType(*sim, "peasant", 1), mine;
    w.each<game::ResourceStock, Transform>([&](Entity e, game::ResourceStock&, Transform& t) {
        if (!mine.valid() && mod(*sim).rules().types[w.get<game::Unit>(e).type].id == "goldmine" && t.pos.x < Real::fromInt(20)) mine = e;
    });
    Command g; g.player = 1; g.type = game::kCmdGather; g.units = {worker}; g.target = mine;
    sim->submit(g);
    Command t; t.player = 1; t.type = game::kCmdTrain; t.units = {hall}; t.param = mod(*sim).rules().findType("peasant");
    sim->submit(t);
    for (int i = 0; i < 20 * 40; ++i) sim->step();
    int peasants = 0;
    w.each<game::Unit, Owner>([&](Entity, game::Unit& u, Owner& o) { if (o.player == 1 && mod(*sim).rules().types[u.type].id == "peasant") ++peasants; });
    CHECK(peasants == 6);
    CHECK(sideEconomy(w, 1).stock[size_t(gold)] > before - Real::fromInt(75)); // gathered more than the peasant cost
}

TEST(construction_shared_grid_preview) {
    game::UnitType type;
    type.footprintW = 2;
    type.footprintH = 3;
    for (int i = -3; i <= 3; ++i) {
        for (int delta : {-1, 0, 1}) {
            const auto edge = Real::fromInt(i);
            const Vec3 cursor{edge + fromQ16(kQ16One / 2 + delta), {}, edge + fromQ16(delta)};
            const auto snapped = game::GameCore::snapToFootprint(type, cursor);
            CHECK(snapped.x == Real::fromInt(i + (delta >= 0)));
            CHECK(snapped.z == edge + fromQ16(delta < 0 ? -kQ16One / 2 : kQ16One / 2));
            int x, y;
            game::GameCore::footprintAt(type, snapped, x, y);
            CHECK(x == i - (delta < 0) && y == i - 1 - (delta < 0));
        }
    }
    game::MapGrid grid;
    grid.init(260, 3);
    CHECK(grid.areaBuildable(0, 0, 260, 3));
    CHECK(!grid.areaBuildable(-1, 0, 2, 2));
    CHECK(!grid.areaBuildable(1, 0, 260, 3));
    CHECK(!grid.areaBuildable(0, 0, 0, 2));
    grid.level[256] = 1;
    CHECK(!grid.areaBuildable(0, 0, 260, 1));
    grid.hf = true;
    grid.slope.assign(780, 2);
    grid.buildLimit = 2;
    CHECK(grid.areaBuildable(0, 0, 260, 3));
    grid.slope.back() = 3;
    CHECK(!grid.areaBuildable(0, 0, 260, 3));
    grid.slope.back() = 0;
    grid.fieldRes.back() = 0;
    grid.fieldAmt.back() = Real::fromInt(1);
    CHECK(!grid.areaBuildable(0, 0, 260, 3));
}

TEST(construction_demo_placement) {
    const std::string root = std::string(AIVERSE_SOURCE_DIR) + "/demos/construction-preview";
    for (const auto* id : {"house", "hall"}) {
        auto sim = makeSim(root, "garden.json", 1);
        auto& core = mod(*sim);
        const auto index = uint16_t(core.rules().findType(id));
        const auto& type = core.rules().types.at(index);
        auto position = [&](int x, int z) {
            return core.snapToFootprint(type, {Real::fromInt(x), {}, Real::fromInt(z)});
        };
        CHECK(!core.canPlace(*sim, 1, index, position(6, 6)));
        CHECK(!core.canPlace(*sim, 1, index, position(16, 8)));
        const auto centre = position(11, 6);
        CHECK(core.canPlace(*sim, 1, index, centre));
        Command order;
        order.player = 1;
        order.type = game::kCmdBuild;
        order.param = index;
        order.units = {findType(*sim, "builder", 1)};
        order.point = centre;
        sim->submit(order);
        for (int i = 0; i < 300; ++i) sim->step();
        int placed = 0;
        sim->world().each<game::Unit, Transform>([&](Entity, game::Unit& u, Transform& tr) {
            if (u.type == index && tr.pos.x == centre.x && tr.pos.z == centre.z
                && !(u.flags & game::kUnitUnderConstruction)) ++placed;
        });
        CHECK(placed == 1);
        CHECK(!core.canPlace(*sim, 1, index, centre));
    }
}

TEST(construction_recheck_after_preview) {
    auto sim = makeSim(kSkirmish, "maps/valley.json", 1);
    auto& core = mod(*sim);
    const auto farm = uint16_t(core.rules().findType("farm"));
    const auto& type = core.rules().types[farm];
    const auto before = sim->checksum();
    const auto centre = core.snapToFootprint(type, {Real::fromInt(16), {}, Real::fromInt(30)});
    CHECK(core.canPlace(*sim, 1, farm, centre));
    CHECK(before == sim->checksum());
    Command order;
    order.player = 1;
    order.type = game::kCmdBuild;
    order.param = farm;
    order.units = {findType(*sim, "peasant", 1)};
    order.point = centre;
    sim->submit(order);
    int x, y;
    core.footprintAt(type, centre, x, y);
    auto& grid = core.state(*sim).grid;
    grid.flags[size_t(grid.index(x, y))] |= game::kCellNoBuild;
    CHECK(!core.canPlace(*sim, 1, farm, centre));
    for (int i = 0; i < 800; ++i) sim->step();
    int placed = 0;
    sim->world().each<game::Unit, Transform>([&](Entity, game::Unit& u, Transform& tr) {
        if (u.type == farm && tr.pos.x == centre.x && tr.pos.z == centre.z) ++placed;
    });
    CHECK(placed == 0);
}

TEST(aiverse_build_structure) {
    auto sim = makeSim(kSkirmish, "maps/valley.json", 1);
    Entity worker = findType(*sim, "peasant", 1);
    Command c; c.player = 1; c.type = game::kCmdBuild; c.units = {worker};
    c.param = mod(*sim).rules().findType("farm");
    c.point = {Real::fromInt(16), Real{}, Real::fromInt(30)};
    sim->submit(c);
    for (int i = 0; i < 20 * 40; ++i) sim->step();
    Entity farm = findType(*sim, "farm", 1);
    int farms = 0;
    sim->world().each<game::Unit, Owner>([&](Entity, game::Unit& u, Owner& o) {
        if (o.player == 1 && mod(*sim).rules().types[u.type].id == "farm" && !(u.flags & game::kUnitUnderConstruction)) ++farms;
    });
    CHECK(farm.valid());
    CHECK(farms == 2); // the starting farm + the new one
}

TEST(aiverse_invalid_commands_ignored) {
    auto sim = makeSim(kSkirmish, "maps/valley.json", 1);
    Entity enemyHall = findType(*sim, "townhall", 2);
    Command c; c.player = 1; c.type = game::kCmdTrain; c.units = {enemyHall}; c.param = 0;
    sim->submit(c);
    Command junk; junk.player = 7; junk.type = 999; junk.units = {Entity{9999, 3}};
    sim->submit(junk);
    for (int i = 0; i < 10; ++i) sim->step();
    CHECK(sim->world().get<game::Production>(enemyHall).queue.empty());
}

TEST(aiverse_garrison_send_and_capture) {
    auto sim = makeSim(kMushrooms, "maps/duel.json", 1);
    World& w = sim->world();
    Entity home, target;
    w.each<game::Garrison, Owner, Transform>([&](Entity e, game::Garrison&, Owner& o, Transform& t) {
        if (o.player == 1) home = e;
        if (o.player == 0 && t.pos.x < Real::fromInt(11) && t.pos.z > Real::fromInt(15)) target = e; // r_a, 8 defenders
    });
    w.get<game::Garrison>(home).count = 40;
    Command c; c.player = 1; c.type = game::kCmdSend; c.units = {home}; c.target = target; c.param = 50;
    sim->submit(c);
    for (int i = 0; i < 20 * 8; ++i) sim->step();
    CHECK(w.get<Owner>(target).player == 1);
    CHECK(w.get<game::Garrison>(target).count >= 10);
}


TEST(determinism_same_seed_same_result) {
    CHECK(botMatch(kSkirmish, "maps/valley.json", 5, 20 * 240) == botMatch(kSkirmish, "maps/valley.json", 5, 20 * 240));
    CHECK(botMatch(kMushrooms, "maps/duel.json", 5, 20 * 120) == botMatch(kMushrooms, "maps/duel.json", 5, 20 * 120));
}

TEST(determinism_replay_reproduces_match) {
    for (auto [game, map] : {std::pair{kSkirmish, std::string("maps/valley.json")}, std::pair{kMushrooms, std::string("maps/duel.json")}}) {
        std::vector<Command> cmds;
        std::vector<uint64_t> hashes;
        uint32_t end = 0;
        uint64_t live = botMatch(game, map, 7, 20 * 300, &cmds, &hashes, &end);
        CHECK(!cmds.empty());
        auto sim = makeSim(game, map, 7);
        for (auto& c : cmds) sim->submit(c);
        std::vector<uint64_t> replayHashes;
        while (sim->tick() < end) { sim->step(); if (sim->tick() % 50 == 0) replayHashes.push_back(sim->checksum()); }
        CHECK(replayHashes == hashes);
        CHECK(sim->checksum() == live);
    }
}

TEST(replay_file_roundtrip) {
    Replay r;
    r.module = "game"; r.rulesPath = "a"; r.mapPath = "b"; r.seed = 5; r.endTick = 100; r.finalChecksum = 0xdeadbeef;
    Command c; c.tick = 3; c.player = 1; c.type = 1; c.units = {Entity{1, 0}}; c.param = 50;
    r.commands = {c, c};
    r.checksums = {{20, 1}, {40, 2}};
    // temp dir: the working directory may be read-only (macOS app launch has cwd "/")
    const std::string pathStr = (std::filesystem::temp_directory_path() / "test_roundtrip.rpl").string();
    const char* path = pathStr.c_str();
    CHECK(r.save(path));
    Replay l;
    CHECK(l.load(path));
    CHECK(l.module == "game" && l.seed == 5 && l.endTick == 100 && l.finalChecksum == 0xdeadbeef);
    CHECK(l.commands.size() == 2 && l.commands[1] == c);
    CHECK(l.checksums == r.checksums);
    std::remove(path);
}

TEST(client_match_save_and_replay_slots) {
    namespace fs = std::filesystem;
    using client::MatchFile;
    using client::MatchFiles;
    const auto root = fs::temp_directory_path() / ("aiverse-match-slots-" + std::to_string(std::random_device{}()));
    CHECK(fs::create_directory(root));
    struct Cleanup {
        fs::path root;
        ~Cleanup() { std::error_code ec; fs::remove_all(root, ec); }
    } cleanup{root};

    const std::string map = "maps/valley.json";
    auto live = makeSim(kSkirmish, map, 7);
    Command action;
    action.type = game::kCmdPossess;
    action.player = 1;
    live->submit(action);
    for (int i = 0; i < 10; ++i) live->step();
    MatchFile slot;
    slot.map = map;
    slot.seed = 7;
    slot.setup = R"({"human":1})";
    slot.simulation = live->serialize();
    slot.bots.emplace_back(2, std::string("ai\0state", 8));
    std::string err;
    CHECK(MatchFiles::write(root, "manual", false, slot, err));
    CHECK(MatchFiles::list(root, false) == std::vector<std::string>{"manual"});
    MatchFile saved;
    CHECK(MatchFiles::read(root, "manual", false, saved, err));
    CHECK(saved.map == map && saved.setup == slot.setup && saved.bots == slot.bots);
    auto restored = makeSim(kSkirmish, map, saved.seed);
    CHECK(restored->deserialize(saved.simulation));
    for (int i = 0; i < 10; ++i) { live->step(); restored->step(); }
    CHECK(live->checksum() == restored->checksum());

    slot.replay.module = "game";
    slot.replay.mapPath = map;
    slot.replay.seed = slot.seed;
    slot.replay.endTick = restored->tick();
    slot.replay.finalChecksum = restored->checksum();
    slot.replay.commands = restored->executedCommands();
    CHECK(!slot.replay.commands.empty());
    CHECK(MatchFiles::write(root, "manual", true, slot, err));
    CHECK(slot.replay.save((root / "imported.rpl").string()));
    for (const auto& name : MatchFiles::list(root, true)) {
        MatchFile recording;
        CHECK(MatchFiles::read(root, name, true, recording, err));
        CHECK(recording.nativeReplay == (name == "imported.rpl"));
        auto playback = makeSim(kSkirmish, recording.map, recording.seed);
        for (const auto& cmd : recording.replay.commands) playback->inject(cmd);
        while (playback->tick() < recording.replay.endTick) playback->step();
        CHECK(playback->checksum() == live->checksum());
    }
    CHECK(MatchFiles::list(root, true).size() == 2);
    CHECK(!MatchFiles::read(root, "../manual", false, saved, err));
    std::ofstream(root / "manual.avsave", std::ios::trunc) << "incomplete";
    CHECK(!MatchFiles::read(root, "manual", false, saved, err));
    CHECK(saved.simulation == slot.simulation);
}

// ------------------------------------------------------------------ generic mechanics (inline mini games)


TEST(mech_field_harvest_and_regrow) {
    const char* rules = R"({
      "resources": {"ore": {"field": true, "regrow": 2, "cellMax": 50}},
      "types": {
        "refinery": {"structure": {"footprint": [2, 2]}, "dropoff": ["ore"], "health": {"max": 500}},
        "harvester": {"move": {"speed": 3}, "gather": {"ore": {"carry": 40, "time": 2}}, "health": {"max": 200}}
      }})";
    auto sim = makeSimJson(rules, flatMap(32, 16, R"(,"fields":[{"resource":"ore","center":[20,8],"radius":2,"amount":50}],
        "entities":[{"type":"refinery","owner":1,"pos":[6,8]},{"type":"harvester","owner":1,"pos":[9,8]},{"type":"refinery","owner":2,"pos":[28,2]}])"));
    auto& g = mod(*sim).state(*sim).grid;
    Real fieldBefore{};
    for (auto a : g.fieldAmt) fieldBefore += a;
    Command c; c.player = 1; c.type = game::kCmdSmart; c.units = {findType(*sim, "harvester", 1)}; c.point = {Real::fromInt(20), Real{}, Real::fromInt(8)};
    sim->submit(c);
    run(*sim, 40);
    CHECK(stockOf(*sim, 1, "ore") >= Real::fromInt(40));        // at least one full load delivered
    Real fieldAfter{};
    for (auto a : g.fieldAmt) fieldAfter += a;
    CHECK(fieldAfter < fieldBefore + Real::fromInt(200));        // harvested (regrowth is capped per cell)
}

TEST(mech_power_deficit_slows_and_disables) {
    const char* rules = R"({
      "resources": {"credits": {"start": 5000}, "power": {"kind": "capacity", "deficitProduction": 0.5, "deficitDisables": ["defense"]}},
      "types": {
        "plant": {"structure": {"footprint": [2, 2]}, "provides": {"power": 10}},
        "tower": {"tags": ["defense"], "structure": {"footprint": [1, 1]}, "consumes": {"power": 8}, "weapons": [{"range": 6, "damage": 10}]},
        "dummy": {"move": {"speed": 1}}
      }})";
    auto sim = makeSimJson(rules, flatMap(24, 12, R"(,"entities":[{"type":"plant","owner":1,"pos":[3,3]},{"type":"tower","owner":1,"pos":[8,3]},{"type":"tower","owner":1,"pos":[10,3]},{"type":"dummy","owner":2,"pos":[20,8]}])"));
    run(*sim, 1);
    auto& eco = sideEconomy(sim->world(), 1);
    CHECK(eco.productionMult == Real::fromRatio(1, 2));
    Entity tower = findType(*sim, "tower", 1);
    CHECK(sim->world().get<game::Unit>(tower).flags & game::kUnitDisabled);
    CHECK(stockOf(*sim, 1, "power") == Real::fromInt(-6));       // provided - used
}

TEST(mech_progressive_cost_stalls_without_income) {
    const char* rules = R"({
      "costModel": "progressive", "victory": "keyUnits",
      "resources": {"metal": {"kind": "flow", "start": 10, "storage": 1000}},
      "types": {
        "commander": {"move": {"speed": 2}, "builds": ["lab"], "buildPower": 1, "key": true},
        "lab": {"structure": {"footprint": [2, 2]}, "cost": {"metal": 100, "time": 10}}
      }})";
    auto sim = makeSimJson(rules, flatMap(24, 12, R"(,"entities":[{"type":"commander","owner":1,"pos":[4,6]},{"type":"commander","owner":2,"pos":[20,6]}])"));
    Command c; c.player = 1; c.type = game::kCmdBuild; c.units = {findType(*sim, "commander", 1)}; c.param = mod(*sim).rules().findType("lab");
    c.point = {Real::fromInt(8), Real{}, Real::fromInt(6)};
    sim->submit(c);
    run(*sim, 30);
    Entity lab = findType(*sim, "lab", 1);
    CHECK(lab.valid());
    auto* con = sim->world().tryGet<game::Construction>(lab);
    CHECK(con != nullptr);                                         // stalled: only 10 of 100 metal available
    CHECK(con && con->progress <= Real::fromRatio(11, 100) && con->progress >= Real::fromRatio(9, 100));
}

TEST(mech_cliffs_need_ramps) {
    std::string rows, levels;
    for (int y = 0; y < 12; ++y) {
        std::string r(24, '.'), l(24, '0');
        for (int x = 12; x < 24; ++x) l[size_t(x)] = '1';
        if (y == 10) r[12] = '/', r[11] = '/';
        rows += std::string(y ? "," : "") + "\"" + r + "\"";
        levels += std::string(y ? "," : "") + "\"" + l + "\"";
    }
    const char* rules = R"({"victory": "noUnits", "types": {"marine": {"move": {"speed": 3}}}})";
    std::string map = "{\"size\":[24,12],\"players\":[{\"name\":\"A\"},{\"name\":\"B\"}],\"terrain\":{\"rows\":[" + rows + "],\"levels\":[" + levels + "]},"
                      "\"entities\":[{\"type\":\"marine\",\"owner\":1,\"pos\":[6,2]},{\"type\":\"marine\",\"owner\":2,\"pos\":[20,2]}]}";
    auto sim = makeSimJson(rules, map);
    auto& g = mod(*sim).state(*sim).grid;
    CHECK(!g.canStep(11, 2, 12, 2, game::kLayerGround));         // cliff edge
    CHECK(g.canStep(11, 10, 12, 10, game::kLayerGround));        // ramp
    Entity m = findType(*sim, "marine", 1);
    Command c; c.player = 1; c.type = game::kCmdMove; c.units = {m}; c.point = {Real::fromInt(18), Real{}, Real::fromInt(2)};
    sim->submit(c);
    run(*sim, 20);
    Vec3 p = sim->world().get<Transform>(m).pos;
    CHECK((p - Vec3{Real::fromInt(18), Real{}, Real::fromInt(2)}).xz().length() < Real::fromInt(2)); // arrived via the ramp
    CHECK(mod(*sim).levelAt(*sim, p) == 1);
}

TEST(mech_sidebar_and_morph) {
    const char* rules = R"({
      "resources": {"cash": {"start": 2000}},
      "types": {
        "yard": {"structure": {"footprint": [3, 3]}, "produces": ["barracks"]},
        "barracks": {"structure": {"footprint": [2, 2]}, "cost": {"cash": 100, "time": 2}},
        "drone": {"move": {"speed": 3}, "builds": ["pool"], "buildMode": "morph"},
        "pool": {"structure": {"footprint": [2, 2]}, "cost": {"cash": 100, "time": 2}}
      }})";
    auto sim = makeSimJson(rules, flatMap(32, 16, R"(,"entities":[{"type":"yard","owner":1,"pos":[5,5]},{"type":"drone","owner":1,"pos":[5,12]},{"type":"yard","owner":2,"pos":[27,8]}])"));
    Entity yard = findType(*sim, "yard", 1);
    Command t; t.player = 1; t.type = game::kCmdTrain; t.units = {yard}; t.param = mod(*sim).rules().findType("barracks");
    sim->submit(t);
    Command b; b.player = 1; b.type = game::kCmdBuild; b.units = {findType(*sim, "drone", 1)}; b.param = mod(*sim).rules().findType("pool");
    b.point = {Real::fromInt(10), Real{}, Real::fromInt(12)};
    sim->submit(b);
    run(*sim, 3);
    CHECK(sim->world().get<game::Production>(yard).ready == mod(*sim).rules().findType("barracks"));
    Command pl; pl.player = 1; pl.type = game::kCmdPlace; pl.units = {yard}; pl.point = {Real::fromInt(10), Real{}, Real::fromInt(5)};
    sim->submit(pl);
    run(*sim, 5);
    CHECK(countType(*sim, "barracks", 1) == 1);
    CHECK(countType(*sim, "drone", 1) == 0);                     // morphed
    CHECK(countType(*sim, "pool", 1) == 1);
}

TEST(mech_hero_levels_and_stun) {
    const char* rules = R"({
      "types": {
        "hero": {"move": {"speed": 3}, "health": {"max": 500}, "weapons": [{"range": 1.5, "damage": 30, "cooldown": 1}],
                 "energy": {"max": 100, "start": 100}, "hero": {"levels": [20, 60], "perLevel": [{"stat": "maxHp", "add": 50}]},
                 "abilities": [{"id": "bolt", "target": "unit", "range": 6, "cooldown": 5, "energy": 20,
                                "effects": [{"type": "stun", "duration": 3}, {"type": "damage", "amount": 10}]}]},
        "grunt": {"move": {"speed": 2}, "health": {"max": 60}, "weapons": [{"range": 1, "damage": 5}], "xp": 25}
      }})";
    auto sim = makeSimJson(rules, flatMap(24, 12, R"(,"entities":[{"type":"hero","owner":1,"pos":[6,6]},{"type":"grunt","owner":2,"pos":[9,6]},{"type":"grunt","owner":2,"pos":[20,10]}])"));
    Entity hero = findType(*sim, "hero", 1), grunt = findType(*sim, "grunt", 2);
    Command a; a.player = 1; a.type = game::kCmdAbility; a.units = {hero}; a.param = 0; a.target = grunt;
    sim->submit(a);
    run(*sim, 0.5);
    CHECK(sim->world().get<game::Buffs>(grunt).stunUntil > sim->tick());
    Command k; k.player = 1; k.type = game::kCmdAttack; k.units = {hero}; k.target = grunt;
    sim->submit(k);
    run(*sim, 10);
    CHECK(!sim->world().alive(grunt));
    CHECK(sim->world().get<game::Hero>(hero).level == 2);
    CHECK(mod(*sim).stat(*sim, hero, game::Stat::MaxHp) == Real::fromInt(550));
}

static const char* kLaneRules = R"({
  "resources": {"crystal": {"start": 100}},
  "waveClock": 10,
  "autoBuild": {"pool": ["barracks"], "cost": {"crystal": 50}, "growth": 0.5},
  "victory": {"mode": "score", "seconds": 120},
  "types": {
    "core": {"key": true, "structure": {"footprint": [3, 3]}, "health": {"max": 2000}, "income": {"crystal": 5}, "weapons": [{"range": 5, "damage": 8}]},
    "barracks": {"structure": {"footprint": [2, 2]}, "cost": {"time": 3}, "waveSpawn": {"unit": "trooper", "count": 2}, "upgrades": ["barracks2"]},
    "barracks2": {"structure": {"footprint": [2, 2]}, "cost": {"crystal": 40, "time": 3}, "waveSpawn": {"unit": "trooper", "count": 3}},
    "trooper": {"move": {"speed": 2.5}, "health": {"max": 60}, "weapons": [{"range": 3, "damage": 6, "cooldown": 1}]}
  }})";
static std::string laneMap() {
    return flatMap(20, 48, R"(,"entities":[{"type":"core","owner":1,"pos":[10.5,42.5]},{"type":"core","owner":2,"pos":[10.5,5.5]}])");
}

TEST(mech_lane_autobuild_waves_score) {
    auto sim = makeSimJson(kLaneRules, laneMap());
    Command c; c.player = 1; c.type = game::kCmdAutoBuild; c.param = -1;
    sim->submit(c);
    run(*sim, 5);
    CHECK(countType(*sim, "barracks", 1) == 1);                  // placed automatically next to the core
    CHECK(stockOf(*sim, 1, "crystal") < Real::fromInt(100));
    Entity br = findType(*sim, "barracks", 1);
    Vec3 bp = sim->world().get<Transform>(br).pos, cp = sim->world().get<Transform>(findType(*sim, "core", 1)).pos;
    CHECK((bp - cp).xz().length() < Real::fromInt(8));
    CHECK(bp.z > cp.z - Real::fromInt(1));                      // behind the core (away from the enemy)
    run(*sim, 6);
    CHECK(countType(*sim, "trooper", 1) == 2);                   // first wave released at t=10s
    Command up; up.player = 1; up.type = game::kCmdUpgrade; up.units = {br}; up.param = mod(*sim).rules().findType("barracks2");
    sim->submit(up);
    run(*sim, 5);
    CHECK(countType(*sim, "barracks2", 1) == 1);
}

TEST(mech_lane_bots_deterministic) {
    auto play = [](uint64_t seed) {
        auto sim = makeSimJson(kLaneRules, laneMap(), seed);
        std::vector<game::ComputerPlayer> bots;
        for (auto& p : sim->players()) bots.emplace_back(p.slot, seed);
        for (int t = 0; t < 20 * 130 && sim->result() == 0; ++t) { for (auto& b : bots) b.update(*sim); sim->step(); }
        return std::pair{sim->checksum(), sim->result()};
    };
    auto a = play(4), b = play(4);
    CHECK(a == b);
    CHECK(a.second != 0); // score victory decides the match at 120 s at the latest
}

TEST(mech_triggers) {
    const char* rules = R"({
      "resources": {"gold": {"start": 0}},
      "types": {"scout": {"move": {"speed": 4}}, "hq": {"structure": {"footprint": [2, 2]}}},
      "triggers": [
        {"id": "salary", "event": {"type": "every", "seconds": 5}, "forEachPlayer": true, "actions": [{"type": "give", "resource": "gold", "amount": 10}]},
        {"id": "relic", "event": {"type": "enterArea", "area": "relic", "player": 1},
         "actions": [{"type": "message", "text": "Реликвия найдена"}, {"type": "setVariable", "name": "relic", "value": 1}]},
        {"id": "win", "event": {"type": "variable", "name": "relic", ">=": 1}, "conditions": [{"type": "resource", "player": 1, "resource": "gold", ">=": 20}],
         "actions": [{"type": "victory", "player": 1}]}
      ]})";
    auto sim = makeSimJson(rules, flatMap(32, 12, R"(,"areas":{"relic":[26,4,4,4]},"entities":[{"type":"hq","owner":1,"pos":[2,2]},{"type":"scout","owner":1,"pos":[4,6]},{"type":"hq","owner":2,"pos":[29,10]}])"));
    run(*sim, 5.2);
    CHECK(stockOf(*sim, 1, "gold") == Real::fromInt(10) && stockOf(*sim, 2, "gold") == Real::fromInt(10));
    Command c; c.player = 1; c.type = game::kCmdMove; c.units = {findType(*sim, "scout", 1)}; c.point = {Real::fromInt(28), Real{}, Real::fromInt(6)};
    sim->submit(c);
    bool message = false;
    for (int i = 0; i < 20 * 15 && sim->result() == 0; ++i) {
        sim->step();
        for (auto& ev : sim->events()) if (ev.type == game::kEvMessage) message = true;
    }
    CHECK(message);
    CHECK(sim->result() == 1);
}

TEST(mech_regions_claim) {
    const char* rules = R"({
      "resources": {"food": {"start": 300}},
      "regions": {"claimCost": {"food": 100}, "claimCostGrowth": 1},
      "types": {"hall": {"structure": {"footprint": [2, 2]}}}
    })";
    std::string regions;
    for (int y = 0; y < 8; ++y) regions += std::string(y ? "," : "") + "\"AAAAAAAABBBBBBBBCCCCCCCC\"";
    auto sim = makeSimJson(rules, flatMap(24, 8, ",\"regions\":{\"rows\":[" + regions + "]},\"entities\":[{\"type\":\"hall\",\"owner\":1,\"pos\":[3,3]},{\"type\":\"hall\",\"owner\":2,\"pos\":[21,3]}]"));
    auto& gs = mod(*sim).state(*sim);
    CHECK(gs.regions.size() == 3 && game::mapRegion(sim->world(), gs, 0).owner == 1 && game::mapRegion(sim->world(), gs, 2).owner == 2);
    Command c; c.player = 1; c.type = game::kCmdClaim; c.point = {Real::fromInt(12), Real{}, Real::fromInt(4)};
    sim->submit(c);
    run(*sim, 1);
    CHECK(game::mapRegion(sim->world(), gs, 1).owner == 1);
    CHECK(stockOf(*sim, 1, "food") == Real::fromInt(200));
    Command c2 = c; c2.player = 2; // no longer free
    sim->submit(c2);
    run(*sim, 1);
    CHECK(game::mapRegion(sim->world(), gs, 1).owner == 1);
}

TEST(mech_survive_waves) {
    const char* rules = R"({
      "victory": {"mode": "survive", "seconds": 30},
      "types": {
        "wall": {"structure": {"footprint": [2, 2]}, "health": {"max": 5000}},
        "zombie": {"move": {"speed": 2}, "health": {"max": 20}, "weapons": [{"range": 1, "damage": 2}]},
        "tower": {"structure": {"footprint": [1, 1]}, "weapons": [{"range": 7, "damage": 20, "cooldown": 0.5}], "health": {"max": 3000}}
      }})";
    auto sim = makeSimJson(rules, flatMap(32, 16, R"(,"waves":[{"time": 5, "player": 2, "at": [28, 8], "spawn": [{"type": "zombie", "count": 4}], "every": 8, "repeats": 2}],
       "entities":[{"type":"wall","owner":1,"pos":[4,8]},{"type":"tower","owner":1,"pos":[7,8]}])"));
    run(*sim, 6);
    CHECK(countType(*sim, "zombie", 2) == 4);
    run(*sim, 26);
    CHECK(sim->result() == 1);                                   // survived to 30 s
}

TEST(json_edit_and_dump_roundtrip) {
    Json j = Json::parse(R"({"a": 1.5, "b": [1, 2, 3], "c": {"x": "y\n"}, "rows": ["....", "~~~~"]})");
    j.set("a", Json::number(int64_t(7)));
    j.member("c").set("z", Json::fromBool(true));
    j.find("b")->push(Json::number(2.25));
    j.erase("rows");
    std::string text = j.dump();
    Json k = Json::parse(text);
    CHECK(k == j);
    CHECK(k["a"].integer() == 7 && k["c"]["z"].boolean() && k["b"].size() == 4 && !k.has("rows"));
    CHECK(Json::number(0.1 + 0.2, 3).numberLiteral() == "0.3");
    CHECK(Json::parse(j.dump(-1)) == j);
}

// ---------------- Localization (engine/i18n) ----------------
#include "engine/i18n/GameLanguage.h"
#include "engine/game/Localize.h"
#include <filesystem>
#include <fstream>
#include <sstream>

#include "UnitTestsFiles.h"

TEST(i18n_plural_rules) {
    using i18n::Plural; using i18n::pluralOf;
    CHECK(pluralOf("ru", 1) == Plural::One && pluralOf("ru", 21) == Plural::One && pluralOf("ru", 11) == Plural::Many);
    CHECK(pluralOf("ru-RU", 2) == Plural::Few && pluralOf("ru", 24) == Plural::Few && pluralOf("ru", 12) == Plural::Many);
    CHECK(pluralOf("ru", 0) == Plural::Many && pluralOf("ru", 5) == Plural::Many && pluralOf("ru", 111) == Plural::Many);
    CHECK(pluralOf("uk", 22) == Plural::Few && pluralOf("pl", 1) == Plural::One && pluralOf("pl", 21) == Plural::Many);
    CHECK(pluralOf("en", 1) == Plural::One && pluralOf("en", 0) == Plural::Other && pluralOf("de", 2) == Plural::Other);
    CHECK(pluralOf("fr", 0) == Plural::One && pluralOf("pt-BR", 0) == Plural::One && pluralOf("pt-PT", 0) == Plural::Other);
    CHECK(pluralOf("ja", 1) == Plural::Other && pluralOf("zh-Hans", 1) == Plural::Other);
    CHECK(pluralOf("ar", 0) == Plural::Zero && pluralOf("ar", 2) == Plural::Two && pluralOf("ar", 103) == Plural::Few && pluralOf("ar", 111) == Plural::Many);
    CHECK(pluralOf("cs", 3) == Plural::Few && pluralOf("cs", 5) == Plural::Other);
    auto ru = i18n::requiredPlurals("ru");
    CHECK(ru.size() == 4 && ru[0] == Plural::One && ru[1] == Plural::Few && ru[2] == Plural::Many && ru[3] == Plural::Other);
    CHECK(i18n::requiredPlurals("ja").size() == 1);
}

TEST(i18n_tags_and_negotiation) {
    CHECK(i18n::normalizeTag("ru_RU.UTF-8") == "ru-RU");
    CHECK(i18n::normalizeTag("ZH_hant_tw") == "zh-Hant-TW");
    CHECK(i18n::normalizeTag("C").empty() && i18n::normalizeTag("POSIX").empty());
    CHECK(i18n::baseLanguage("pt-BR") == "pt");
    std::vector<std::string> avail = {"en", "ru", "pt-BR"};
    CHECK(i18n::negotiate({"ru-UA", "en"}, avail) == "ru");          // same base language
    CHECK(i18n::negotiate({"de", "pt-PT"}, avail) == "pt-BR");       // later preference, sibling region
    CHECK(i18n::negotiate({"de"}, avail, "en") == "en");
    i18n::GameLanguages g; g.source = "en"; g.available = {"en", "ru"};
    CHECK(i18n::chooseLanguage(g, "ru", {"en-US"}) == "ru");          // saved choice wins
    CHECK(i18n::chooseLanguage(g, "fr", {"ru-RU", "en"}) == "ru");    // stale choice: system language
    CHECK(i18n::chooseLanguage(g, "", {"ja"}) == "en");               // nothing matches: source
}

TEST(i18n_format_and_lookup) {
    CHECK(i18n::format("{a} + {b} = {{c}}", i18n::Args().num("a", 1).str("b", "x")) == "1 + x = {c}");
    CHECK(i18n::format("{missing}", {}) == "{missing}");
    CHECK((i18n::placeholders("{b} {a} {a} {{x}}") == std::vector<std::string>{"a", "b"}));

    i18n::Localization L;
    L.addTable("en", Json::parse(R"({"@language": "English", "hud": {"wave": {"one": "{count} wave", "other": "{count} waves"}, "menu": "Menu", "only_en": "E"}})"));
    L.addTable("ru", Json::parse(R"({"@language": "Русский", "hud": {"wave": {"one": "{count} волна", "few": "{count} волны", "many": "{count} волн", "other": "{count} волны"}, "menu": "Меню"}})"));
    L.setLanguage("ru-RU");
    CHECK((L.chain() == std::vector<std::string>{"ru-RU", "ru", "en"}));
    CHECK(L.tr("hud.menu") == "Меню");
    CHECK(L.tr("hud.only_en") == "E");                                // falls back to English
    CHECK(L.tr("no.such.key") == "no.such.key");                      // visible, never empty
    CHECK(L.trOr("type.x", "Footman") == "Footman");
    CHECK(L.tr("hud.wave", i18n::Args().num("count", 1)) == "1 волна");
    CHECK(L.tr("hud.wave", i18n::Args().num("count", 3)) == "3 волны");
    CHECK(L.tr("hud.wave", i18n::Args().num("count", 11)) == "11 волн");
    CHECK(L.text("@hud.menu") == "Меню" && L.text("@@tag") == "@tag" && L.text("Plain") == "Plain");
    CHECK(L.meta("@language") == "Русский");
    L.setLanguage("en");
    CHECK(L.tr("hud.wave", i18n::Args().num("count", 1)) == "1 wave" && L.tr("hud.wave", i18n::Args().num("count", 2)) == "2 waves");
    L.setPseudo(true);
    std::string p = L.tr("hud.wave", i18n::Args().num("count", 2));
    CHECK(p.front() == '[' && p.back() == ']' && p.find('2') != std::string::npos && p != "2 waves");
}

TEST(i18n_check_finds_problems) {
    i18n::Catalog en, ru;
    en.merge(Json::parse(R"({"a": "Hello {name}", "b": "B", "c": {"one": "{count} x", "other": "{count} xs"}, "d": "D"})"));
    ru.merge(Json::parse(R"({"a": "Привет {nmae}", "b": "B", "c": {"one": "{count} х", "other": "{count} х"}, "e": "лишний", "d": "Д {"})"));
    auto issues = i18n::check(en, "en", ru, "ru");
    auto has = [&](const std::string& key, const std::string& part, i18n::Issue::Severity s) {
        for (auto& i : issues) if (i.key == key && i.message.find(part) != std::string::npos && i.severity == s) return true;
        return false;
    };
    CHECK(has("a", "unknown placeholder {nmae}", i18n::Issue::Error));
    CHECK(has("c", "missing plural form 'few'", i18n::Issue::Error));
    CHECK(has("c", "missing plural form 'many'", i18n::Issue::Error));
    CHECK(has("e", "stale", i18n::Issue::Warning));
    CHECK(has("b", "not translated yet", i18n::Issue::Warning));
    CHECK(has("d", "unbalanced braces", i18n::Issue::Error));
}

TEST(i18n_engine_tables_complete) {
    auto read = contentReader("skirmish");
    for (const char* lang : {"ru"}) {
        std::string enText, text;
        CHECK(read("engine/lang/en.json", enText) && read(std::string("engine/lang/") + lang + ".json", text));
        i18n::Catalog en, other;
        en.merge(Json::parse(enText));
        other.merge(Json::parse(text));
        int problems = 0;
        for (auto& i : i18n::check(en, "en", other, lang))
            if (i.message.find("not translated yet") == std::string::npos) { ++problems; std::printf("  %s %s: %s\n", lang, i.key.c_str(), i.message.c_str()); }
        CHECK(problems == 0);
        CHECK(!other.meta().at("@language").empty());
    }
}

TEST(i18n_game_data_names) {
    auto read = contentReader("skirmish");
    std::string text;
    CHECK(read("game.json", text));
    Json manifest = Json::parse(text);
    auto langs = i18n::readGameLanguages(manifest);
    CHECK(langs.source == "en" && langs.available.size() == 2);
    CHECK(read("rules.json", text));
    Json rulesJson = Json::parse(text);

    i18n::Localization L;
    i18n::loadGameLocalization(L, read, langs, "ru");
    game::Rules display = game::loadRules(rulesJson);
    game::localizeRules(display, L);
    CHECK(display.types[size_t(display.findType("footman"))].name == "Пехотинец");
    CHECK(display.resources[size_t(display.findResource("gold"))].name == "Золото");
    CHECK(L.tr("menu.map") == "Карта");                                         // engine table
    CHECK(L.trOr("game.name", "?") == "Железо и золото");                        // game table
    CHECK(game::localizedPlayerName(L, "maps/valley.json", 0, "Blue") == "Синие");
    CHECK(i18n::languageSelfName(read, "ru") == "Русский");

    i18n::loadGameLocalization(L, read, langs, "en");
    game::Rules en = game::loadRules(rulesJson);
    game::localizeRules(en, L);
    CHECK(en.types[size_t(en.findType("footman"))].name == "Footman");          // source text from data
    CHECK(L.tr("menu.map") == "Map");

    // Every data string is reachable through a key, and the shipped tables cover them.
    std::vector<std::pair<std::string, Json>> maps;
    for (auto& m : manifest["maps"].items()) { CHECK(read(m.getStr("file"), text)); maps.push_back({m.getStr("file"), Json::parse(text)}); }
    auto strings = game::collectSourceStrings(manifest, rulesJson, maps);
    CHECK(strings.size() > 10);
    i18n::loadGameLocalization(L, read, langs, "ru");
    for (auto& s : strings) CHECK(L.catalog("ru") && L.catalog("ru")->find(s.key));
}

TEST(i18n_localize_rules_changes_only_names) {
    // The client localizes only its display copy of the rules; nothing but names may change.
    auto read = contentReader("skirmish");
    std::string rulesText, mapText;
    CHECK(read("rules.json", rulesText) && read("maps/valley.json", mapText));
    game::Rules a = game::loadRules(Json::parse(rulesText)), b = a;
    i18n::Localization L;
    L.addTable("ru", Json::parse(R"({"type": {"footman": "Пехотинец"}})"));
    L.setLanguage("ru");
    game::localizeRules(b, L);
    CHECK(a.types.size() == b.types.size());
    for (size_t i = 0; i < a.types.size(); ++i) CHECK(a.types[i].id == b.types[i].id && a.types[i].maxHp == b.types[i].maxHp && a.types[i].cost.size() == b.types[i].cost.size());
    CHECK(b.types[size_t(b.findType("footman"))].name == "Пехотинец" && b.types[size_t(b.findType("archer"))].name == "Archer");
}

// ------------------------------------------------------------------ resource packs (.rpak)

#include <random>
#include "engine/pack/PackWriter.h"

static std::unique_ptr<aiverse::pack::Pack> openPackBytes(const std::string& bytes, std::string* err = nullptr) {
    return aiverse::pack::Pack::open(aiverse::pack::memorySource(bytes), err);
}

TEST(pack_roundtrip_codecs_and_dedup) {
    using namespace aiverse::pack;
    std::string text;
    for (int i = 0; i < 2000; ++i) text += "{\"unit\": \"peasant\", \"hp\": " + std::to_string(i % 37) + "},\n";
    std::string noise(50000, '\0');
    std::mt19937 rng(42); // test data only, not simulation
    for (char& c : noise) c = char(rng());
    PackWriter w;
    CHECK(w.addData("rules.json", text));
    CHECK(w.addData("maps\\copy.json", text));       // duplicate content, Windows separators
    CHECK(w.addData("./noise.bin", noise));          // incompressible -> stored
    CHECK(w.addData("ui/icon.png", text + "png"));   // already-compressed format -> stored
    CHECK(w.addData("empty.txt", ""));
    CHECK(w.addData("tiny.txt", "hi"));
    CHECK(!w.addData("rules.json", "again"));        // duplicate path rejected
    std::string bytes;
    WriteStats st;
    CHECK(w.writeToString(bytes, WriteOptions{}, &st));
    CHECK(st.duplicates == 1 && st.items.size() == 6);
    CHECK(bytes.size() < 2 * text.size() + noise.size()); // two of three text copies compressed/deduped
    auto p = openPackBytes(bytes);
    CHECK(p && p->size() == 6);
    if (!p) return;
    std::string out;
    CHECK(p->read("rules.json", out, true) && out == text);
    CHECK(p->read("maps/copy.json", out, true) && out == text);
    CHECK(p->read("noise.bin", out, true) && out == noise);
    CHECK(p->read("ui/icon.png", out, true) && out == text + "png");
    CHECK(p->read("empty.txt", out, true) && out.empty());
    CHECK(p->read("tiny.txt", out, true) && out == "hi");
    CHECK(!p->read("missing.json", out));
    const Entry* a = p->find("rules.json");
    const Entry* b = p->find("maps/copy.json");
    CHECK(a && b && a->offset == b->offset && a->codec == Codec::Zstd);
    CHECK(p->find("noise.bin")->codec == Codec::Stored && p->find("ui/icon.png")->codec == Codec::Stored);
    CHECK(p->contentHash() == st.contentHash && st.contentHash != 0);
}

TEST(pack_output_is_reproducible) {
    using namespace aiverse::pack;
    auto build = [](unsigned threads, bool reverse) {
        PackWriter w;
        std::vector<std::string> names = {"a.json", "b/c.json", "b/d.json", "z.txt"};
        if (reverse) std::reverse(names.begin(), names.end());
        for (auto& n : names) w.addData(n, std::string(3000, n[0]) + n);
        std::string out;
        WriteOptions o; o.threads = threads;
        w.writeToString(out, o);
        return out;
    };
    std::string a = build(1, false);
    CHECK(!a.empty() && a == build(4, true));         // insertion order and thread count don't matter
}

TEST(pack_rejects_corruption) {
    using namespace aiverse::pack;
    PackWriter w;
    std::string text(20000, 'x');
    for (size_t i = 0; i < text.size(); i += 7) text[i] = char('a' + i % 13);
    w.addData("data.json", text);
    std::string good;
    CHECK(w.writeToString(good, WriteOptions{}));
    std::string err;
    CHECK(!openPackBytes("RPAK", &err) && !err.empty());
    CHECK(!openPackBytes("NOPE" + good.substr(4), &err) && err.find("magic") != std::string::npos);
    CHECK(!openPackBytes(good.substr(0, good.size() - 3), &err));   // truncated TOC
    std::string flip = good;
    flip[kHeaderSize + 20] ^= 0x5a;                                 // inside the zstd frame
    auto p = openPackBytes(flip);
    std::string out;
    CHECK(p && !p->read("data.json", out));                         // zstd checksum catches it
}

// Sizes from the header and TOC are checked against what the zstd bytes can decode to before
// anything is allocated (fuzzing found 1.5 GiB and 1 TiB allocations from 400-byte packs).
TEST(pack_rejects_sizes_its_data_cannot_hold) {
    using namespace aiverse::pack;
    auto put64 = [](std::string& s, size_t at, uint64_t v) { for (int i = 0; i < 8; ++i) s[at + i] = char(uint8_t(v >> (8 * i))); };
    auto get64 = [](const std::string& s, size_t at) { uint64_t v = 0; for (int i = 7; i >= 0; --i) v = v << 8 | uint8_t(s[at + i]); return v; };
    std::string err;

    // Header claims a 1.5 GiB raw TOC for a zstd TOC of a few hundred bytes.
    PackWriter many;
    for (int i = 0; i < 20; ++i) many.addData("units/unit" + std::to_string(i) + ".json", std::string(100, char('a' + i)));
    std::string toc;
    CHECK(many.writeToString(toc, WriteOptions{}));
    CHECK(uint8_t(toc[8]) & kFlagTocZstd);
    put64(toc, 32, 0x5e0000c7);
    CHECK(!openPackBytes(toc, &err) && err == "corrupt TOC size");

    // A zstd entry claims a 1 TiB raw size; the TOC hash is fixed up so only the size is wrong.
    PackWriter one;
    one.addData("data.json", std::string(20000, 'x'));
    std::string entry;
    CHECK(one.writeToString(entry, WriteOptions{}));
    CHECK(!(uint8_t(entry[8]) & kFlagTocZstd));
    const size_t tocOff = size_t(get64(entry, 16)), tocRaw = size_t(get64(entry, 32));
    CHECK(uint8_t(entry[tocOff + 38]) == uint8_t(Codec::Zstd));
    put64(entry, tocOff + 16, uint64_t(1) << 40);
    put64(entry, 40, hashBytes(entry.data() + tocOff, tocRaw));
    CHECK(!openPackBytes(entry, &err) && err == "corrupt entry size");

    // Real data near zstd's best ratio still opens and reads.
    PackWriter zeros;
    const std::string big(size_t(16) << 20, '\0');
    zeros.addData("zeros.bin", big);
    std::string good;
    CHECK(zeros.writeToString(good, WriteOptions{}));
    auto p = openPackBytes(good, &err);
    std::string out;
    CHECK(p && p->find("zeros.bin")->codec == Codec::Zstd && p->read("zeros.bin", out, true) && out == big);
}

// A v2 chunk table offset near 2^64 must not wrap the bounds check. The TOC holds no entries,
// 3 zero bytes and 255 valid chunk records, so a wrapped check that reads the chunk count from
// the byte before the TOC buffer would accept the pack instead of failing.
TEST(pack_v2_chunk_table_offset_cannot_wrap) {
    using namespace aiverse::pack;
    std::string toc(3, '\0');
    for (int i = 0; i < 255; ++i) toc += std::string(8 + 32, '\0') + "\x01" + std::string(1, '\0') + "c";
    std::string bytes = "RPAK" + std::string(kHeaderSize - 4, '\0');
    auto put = [&](size_t at, uint64_t v, int n) { for (int i = 0; i < n; ++i) bytes[at + i] = char(uint8_t(v >> (8 * i))); };
    put(4, kPackVersionSplit, 4);
    put(16, kHeaderSize, 8); put(24, toc.size(), 8); put(32, toc.size(), 8); put(40, hashBytes(toc.data(), toc.size()), 8);
    put(56, ~uint64_t(0), 8);                                       // chunk table offset 2^64 - 1
    bytes += toc;
    std::string err;
    CHECK(!openPackBytes(bytes, &err) && err == "corrupt chunk table");
}

TEST(pack_paths_and_ignore_rules) {
    using namespace aiverse::pack;
    CHECK(normalizePath("./maps//a.json") == "maps/a.json");
    CHECK(normalizePath("ui\\hud\\.\\x.rml") == "ui/hud/x.rml");
    CHECK(normalizePath("/abs/") == "abs" && normalizePath(".") == "");
    CHECK(globMatch("*.json", "rules.json") && !globMatch("*.json", "rules.jsonx") && globMatch("m?ps/*", "maps/a/b"));
    IgnoreRules r;
    r.add("drafts/");
    r.add("maps/test_*.json");
    CHECK(r.ignored(".DS_Store", false) && r.ignored("ui/.git", true));
    CHECK(r.ignored("replay.rpl", false) && r.ignored("old.rpak", false));
    CHECK(r.ignored("drafts", true) && !r.ignored("drafts", false));
    CHECK(r.ignored("maps/test_1.json", false) && !r.ignored("maps/valley.json", false));
}

// A match loaded from a pack must be bit-identical to one loaded from the folder.
TEST(pack_sample_games_match_folder) {
    using namespace aiverse::pack;
    for (auto [game, map] : {std::pair{kSkirmish, std::string("maps/valley.json")}, std::pair{kMushrooms, std::string("maps/duel.json")}}) {
        PackWriter w;
        CHECK(w.addDirectory(game, "", IgnoreRules{}) > 0);
        CHECK(w.addDirectory(std::string(AIVERSE_SOURCE_DIR) + "/engine/assets", "engine", IgnoreRules{}) > 0);
        std::string bytes;
        CHECK(w.writeToString(bytes, WriteOptions{}));
        auto p = openPackBytes(bytes);
        CHECK(p != nullptr);
        if (!p) continue;
        std::string rules, mapText;
        CHECK(p->read("rules.json", rules, true) && p->read(map, mapText, true));
        CHECK(p->contains("engine/fonts/ui.ttf") && p->contains("game.json"));
        SimConfig cfg; cfg.seed = 9;
        auto sim = std::make_unique<Simulation>(cfg, std::make_unique<game::GameCore>());
        sim->setup(Json::parse(rules), Json::parse(mapText));
        std::vector<game::ComputerPlayer> bots;
        for (auto& pl : sim->players()) bots.emplace_back(pl.slot, 9);
        for (uint32_t t = 0; t < 20 * 120 && sim->result() == 0; ++t) { for (auto& b : bots) b.update(*sim); sim->step(); }
        CHECK(sim->checksum() == botMatch(game, map, 9, 20 * 120));
    }
}

// ---------------- Audio (engine/audio, engine/audio) ----------------
#include <cmath>
#include <fstream>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <tuple>
#include "engine/audio/Audio.h"
#include "engine/audio/AudioMixer.h"   // spatialize / distanceGain (pure functions)
#include "engine/audio/Synth.h"
#include "engine/audio/GameAudio.h"
#include "engine/audio/AudioScriptSound.h"

#include "UnitTestsAudio.h"

TEST(audio_synth_render) {
    std::vector<audio::SynthLayer> layers;
    std::string err;
    CHECK(audio::parseSynth(Json::parse(R"([{"wave":"square","freq":[880,220],"duration":0.2},{"wave":"noise","duration":0.1,"delay":0.15}])"), layers, err));
    CHECK(layers.size() == 2);
    auto pcm = audio::renderSynth(layers, 44100, 7);
    CHECK(pcm.size() == size_t(std::ceil(0.25 * 44100)));        // delay + duration of the longest layer
    CHECK(pcm == audio::renderSynth(layers, 44100, 7));            // reproducible
    int peak = 0;
    for (auto s : pcm) peak = std::max(peak, std::abs(int(s)));
    CHECK(peak > 8000 && peak <= 32767);
    CHECK(std::abs(int(pcm.back())) < 2000);                       // release fades out: no click at the end
    CHECK(!audio::parseSynth(Json::parse(R"({"wave":"banjo"})"), layers, err) && err.find("banjo") != std::string::npos);
    CHECK(audio::parseSynth(Json::parse(R"({"wave":"saw","crush":4})"), layers, err));
    auto crushed = audio::renderSynth(layers, 44100, 1);
    std::set<int16_t> levels(crushed.begin(), crushed.end());
    CHECK(levels.size() <= 16);                                    // 4 bits
}

TEST(audio_decode_wav) {
    audio::Clip clip;
    std::string err;
    CHECK(audio::decodeClip(makeWav(22050, 1, 0.5f, 440), clip, err));
    CHECK(clip.channels == 1 && clip.sampleRate == 22050 && clip.frames() == 11025);
    CHECK(audio::decodeClip(makeWav(44100, 2, 0.25f, 220), clip, err));
    CHECK(clip.channels == 2 && clip.frames() == 11025);
    CHECK(!audio::decodeClip("not audio at all", clip, err) && !err.empty());
    CHECK(!audio::decodeClip("", clip, err));
}

TEST(audio_bank_errors_are_readable) {
    auto a = offlineAudio();
    std::string err;
    CHECK(!loadBank(*a, R"({"sounds":{"x":{"synth":{},"bus":"drums"}}})", &err) && err.find("sound 'x': unknown bus 'drums'") != std::string::npos);
    CHECK(!loadBank(*a, R"({"sounds":{"x":{"volume":1}}})", &err) && err.find("exactly one of") != std::string::npos);
    CHECK(!loadBank(*a, R"({"volume":{"loud":1}})", &err) && err.find("unknown bus 'loud'") != std::string::npos);
    CHECK(!loadBank(*a, R"({"sounds":{"x":{"synth":{},"pitch":[2,1]}}})", &err));
    // a missing file is only a warning: the game still starts, that sound is silent
    CHECK(loadBank(*a, R"({"sounds":{"boom":{"file":"sfx/boom.ogg"},"beep":{"synth":{},"volum":2}}})", &err));
    CHECK(a->soundCount() == 2 && a->sound(a->find("boom"))->clips.empty());
    CHECK(a->warnings().size() == 2);                               // missing file + unknown key 'volum'
    CHECK(a->play("boom") == audio::kNoVoice && a->play("beep") != audio::kNoVoice);
    // a failed load keeps the previous bank
    CHECK(loadBank(*a, R"({"sounds":{"beep":{"synth":{}}}})", &err));
    CHECK(!loadBank(*a, R"({"sounds":{"y":{}}})", &err) && a->find("beep") != audio::kNoSound);
    // a typo in a section name is reported instead of silently producing a game without sound
    CHECK(loadBank(*a, R"({"sound":{}})", &err) && a->warnings().size() == 1 && a->warnings()[0].find("'sound'") != std::string::npos);
}

TEST(audio_voice_limits_and_cooldown) {
    auto a = offlineAudio(4);
    CHECK(loadBank(*a, R"({"sounds":{
        "hit":  {"synth":{"wave":"sine","duration":1}, "maxInstances":2},
        "shot": {"synth":{"wave":"sine","duration":1}, "cooldown":0.1, "maxInstances":0},
        "any":  {"synth":{"wave":"sine","duration":1}, "maxInstances":0},
        "vip":  {"synth":{"wave":"sine","duration":1}, "maxInstances":0, "priority":5}}})"));
    for (int i = 0; i < 5; ++i) a->play("hit");
    renderRms(*a, 0.05f);
    CHECK(a->activeVoices() == 2);                                  // oldest instances were stolen
    CHECK(a->play("shot") != audio::kNoVoice);
    CHECK(a->play("shot") == audio::kNoVoice);                      // cooldown
    a->update(0.15);
    CHECK(a->play("shot") != audio::kNoVoice);
    renderRms(*a, 0.05f);
    CHECK(a->activeVoices() == 4);                                  // global limit (2 hit + 2 shot)
    a->play("any");                                                 // steals the oldest low-priority voice
    renderRms(*a, 0.05f);
    CHECK(a->activeVoices() == 4);
    for (int i = 0; i < 4; ++i) a->play("vip");
    renderRms(*a, 0.05f);
    a->play("any");                                                 // lower than everything playing: dropped
    renderRms(*a, 0.05f);
    CHECK(a->activeVoices() == 4);
    a->stopAll(0.01f);
    renderRms(*a, 0.05f);
    CHECK(a->activeVoices() == 0);
}

TEST(audio_spatial_and_volumes) {
    auto a = offlineAudio();
    CHECK(loadBank(*a, R"({"spatial":{"minDistance":10,"maxDistance":20,"reverb":false},"sounds":{"tone":{"synth":{"wave":"sine","freq":300,"duration":2},"loop":true}}})"));
    a->setListener(0, 0, 0, 10);
    CHECK(a->audibility(5, 0) == 1.0f && a->audibility(25, 0) == 0.0f);
    CHECK(a->audibility(15, 0) > 0.0f && a->audibility(15, 0) < 1.0f);
    audio::PlayParams far;
    far.positional = true; far.x = 100;
    CHECK(loadBank(*a, R"({"spatial":{"minDistance":10,"maxDistance":20,"reverb":false},"sounds":{"blip":{"synth":{"duration":0.1}}}})"));
    CHECK(a->play("blip", far) == audio::kNoVoice);                 // inaudible one-shots are not even started
    CHECK(loadBank(*a, R"({"spatial":{"minDistance":10,"maxDistance":20,"reverb":false},"sounds":{"tone":{"synth":{"wave":"sine","freq":300,"duration":2},"loop":true}}})"));
    audio::PlayParams right;
    right.positional = true; right.x = 9;
    audio::VoiceId v = a->play("tone", right);
    auto [l, r] = renderRms(*a, 0.2f);
    CHECK(r > l * 1.5 && l > 0.0);                                  // panned right, both channels audible
    a->setListener(0, 0, 3.14159265f, 10);                          // camera turned around: now on the left
    renderRms(*a, 0.05f);
    std::tie(l, r) = renderRms(*a, 0.2f);
    CHECK(l > r * 1.5);
    a->setMuted(true);
    renderRms(*a, 0.1f);                                            // master fades out (no click)
    std::tie(l, r) = renderRms(*a, 0.1f);
    CHECK(l < 1e-4 && r < 1e-4);
    a->setMuted(false);
    a->setMasterVolume(0.5f);
    a->setVolume(audio::Bus::Music, 0.25f);
    auto saved = a->saveSettings();
    auto b = offlineAudio();
    b->loadSettings(saved + "garbage\nnan nan\n");
    CHECK(b->masterVolume() == 0.5f && b->volume(audio::Bus::Music) == 0.25f && !b->muted());
    a->stop(v, 0.01f);
}

TEST(audio_music_playlists) {
    auto a = offlineAudio();
    std::map<std::string, std::string> files = {{"m/a.wav", makeWav(44100, 2, 0.3f, 220)}, {"m/b.wav", makeWav(22050, 1, 0.3f, 330)}};
    CHECK(loadBank(*a, R"({"music":{"match":{"files":["m/a.wav","m/b.wav"],"shuffle":true},"menu":"m/a.wav","broken":"m/none.ogg"}})", nullptr, files));
    CHECK(a->warnings().size() == 1);                               // missing track
    CHECK(a->hasMusic("match") && !a->playMusic("nope"));
    CHECK(a->playMusic("match", 0.05f));
    renderRms(*a, 0.1f);
    auto [l, r] = renderRms(*a, 1.2f);                              // 4x longer than a track: the playlist loops
    CHECK(l > 0.1 && r > 0.1);
    a->stopMusic(0.1f);
    renderRms(*a, 0.3f);
    std::tie(l, r) = renderRms(*a, 0.2f);
    CHECK(l < 1e-4 && a->currentMusic().empty());
    CHECK(a->playMusic("broken"));                                  // no playable track: silent, no hang
    std::tie(l, r) = renderRms(*a, 0.2f);
    CHECK(l < 1e-4);
}

TEST(audio_voice_handles) {
    // voice handles for scripts that run their own mixer: pan / gain / pitch while playing, pause, seek, the
    // state the mixer reports, an explicit variation and a loop override
    auto a = offlineAudio();
    std::map<std::string, std::string> files = {{"s/a.wav", makeWav(48000, 1, 1.0f, 440)}, {"s/b.wav", makeWav(48000, 1, 0.5f, 660)}};
    CHECK(loadBank(*a, R"({"sounds":{"tone":{"files":["s/a.wav","s/b.wav"],"bus":"ui","maxInstances":0}}})", nullptr, files));
    CHECK(std::fabs(a->clipSeconds(a->find("tone"), 0) - 1.0f) < 1e-3f && std::fabs(a->clipSeconds(a->find("tone"), 1) - 0.5f) < 1e-3f);
    CHECK(a->clipSeconds(a->find("tone"), 2) == 0 && a->clipSeconds(audio::kNoSound) == 0);
    audio::PlayParams p;
    p.variant = 0;
    p.pan = -1;
    const audio::VoiceId v = a->play("tone", p);
    CHECK(v != audio::kNoVoice);
    CHECK(a->voiceState(v).playing && a->voiceState(v).time == 0);     // queued: counts as playing at its start
    auto [l, r] = renderRms(*a, 0.1f);
    CHECK(l > 0.05 && r < 1e-4);                                        // hard left
    audio::VoiceState st = a->voiceState(v);
    CHECK(st.playing && !st.paused && std::fabs(st.time - 0.1f) < 0.01f);
    audio::VoiceParams vp;
    vp.pan = 1;
    a->setVoice(v, vp);
    renderRms(*a, 0.01f);
    std::tie(l, r) = renderRms(*a, 0.05f);
    CHECK(l < 1e-4 && r > 0.05);                                        // now hard right
    vp = {};
    vp.volume = 0;
    a->setVoice(v, vp);
    renderRms(*a, 0.01f);
    std::tie(l, r) = renderRms(*a, 0.05f);
    CHECK(r < 1e-4 && a->voiceState(v).playing);                       // silent, still playing
    vp = {};
    vp.volume = 1;
    vp.pitch = 2;
    a->setVoice(v, vp);
    const float t0 = a->voiceState(v).time;
    renderRms(*a, 0.1f);
    CHECK(std::fabs(a->voiceState(v).time - t0 - 0.2f) < 0.01f);        // twice as fast
    a->pauseVoice(v, true);
    renderRms(*a, 0.01f);
    const float t1 = a->voiceState(v).time;
    std::tie(l, r) = renderRms(*a, 0.1f);
    st = a->voiceState(v);
    CHECK(st.playing && st.paused && st.time == t1 && r < 1e-4);        // paused: holds its place, silent
    a->pauseVoice(v, false);
    a->seekVoice(v, 0.9f);
    renderRms(*a, 0.02f);
    CHECK(a->voiceState(v).time > 0.9f);
    renderRms(*a, 0.1f);
    CHECK(!a->voiceState(v).playing);                                   // played out from 0.9 s at pitch 2
    // variation 1 is half a second long; a loop override keeps it going
    p = {};
    p.variant = 1;
    const audio::VoiceId once = a->play("tone", p);
    p.loop = 1;
    const audio::VoiceId looped = a->play("tone", p);
    p = {};
    p.variant = 1;
    p.startAt = 0.4f;
    const audio::VoiceId late = a->play("tone", p);
    renderRms(*a, 0.2f);
    CHECK(!a->voiceState(late).playing);                                 // started 0.1 s before its end
    renderRms(*a, 0.5f);
    CHECK(!a->voiceState(once).playing && a->voiceState(looped).playing);
    a->stop(looped, 0.01f);
    renderRms(*a, 0.05f);
    CHECK(!a->voiceState(looped).playing && !a->voiceState(audio::kNoVoice).playing);
}

TEST(audio_scripted_music_and_bus_switches) {
    // "scripted" banks; constant-rate crossfades; a playlist fading out comes back instead of restarting; the script
    // music level; per-bus on / off kept apart from the volume and saved; stopAll limited to some buses
    auto a = offlineAudio();
    std::map<std::string, std::string> files = {{"m/a.wav", makeWav(48000, 2, 2.0f, 220)}, {"m/b.wav", makeWav(48000, 2, 2.0f, 330)},
                                                {"s/ui.wav", makeWav(48000, 1, 1.0f, 880)}};
    CHECK(loadBank(*a, R"({"scripted":true,"music":{"A":{"files":["m/a.wav"],"volume":0.5},"B":"m/b.wav"},
        "sounds":{"click":{"file":"s/ui.wav","bus":"ui"},"shot":{"file":"s/ui.wav","spatial":false}}})", nullptr, files));
    CHECK(a->scripted() && a->warnings().empty());
    CHECK(loadBank(*a, R"({"music":{"A":"m/a.wav"}})", nullptr, files) && !a->scripted());
    CHECK(loadBank(*a, R"({"scripted":true,"music":{"A":{"files":["m/a.wav"],"volume":0.5},"B":"m/b.wav"},
        "sounds":{"click":{"file":"s/ui.wav","bus":"ui"},"shot":{"file":"s/ui.wav","spatial":false}}})", nullptr, files));
    CHECK(a->playMusic("A", 0.5f));
    auto [l, r] = renderRms(*a, 0.5f);
    std::tie(l, r) = renderRms(*a, 0.2f);
    const double full = l;
    CHECK(full > 0.05);
    a->setMusicGain(0);
    renderRms(*a, 0.1f);                                                // the level follows in a few ms
    std::tie(l, r) = renderRms(*a, 0.1f);
    CHECK(l < 1e-4 && a->musicGain() == 0);
    a->setMusicGain(1);
    renderRms(*a, 0.02f);
    CHECK(a->playMusic("B", 0.5f));
    renderRms(*a, 0.25f);                                               // A half way out
    CHECK(a->playMusic("A", 0.5f));                                     // back: from where it is
    renderRms(*a, 0.3f);
    std::tie(l, r) = renderRms(*a, 0.1f);
    CHECK(std::fabs(l - full) < 0.2 * full);                            // A at its volume again, B gone
    a->setBusEnabled(audio::Bus::Music, false);
    renderRms(*a, 0.02f);
    std::tie(l, r) = renderRms(*a, 0.1f);
    CHECK(l < 1e-4 && a->volume(audio::Bus::Music) == 1);               // off keeps the volume
    const std::string saved = a->saveSettings();
    CHECK(saved.find("off.music 1") != std::string::npos);
    auto b = offlineAudio();
    b->loadSettings(saved);
    CHECK(!b->busEnabled(audio::Bus::Music) && b->busEnabled(audio::Bus::Ui));
    a->setBusEnabled(audio::Bus::Music, true);
    a->stopMusic(0.01f);
    renderRms(*a, 0.05f);
    const audio::VoiceId click = a->play("click"), shot = a->play("shot");
    renderRms(*a, 0.05f);
    a->stopAll(0.01f, 1u << unsigned(audio::Bus::Sfx));
    renderRms(*a, 0.05f);
    CHECK(a->voiceState(click).playing && !a->voiceState(shot).playing);
}

TEST(audio_sample_games_banks_load_cleanly) {
    for (const char* g : {"skirmish", "mushrooms"}) {
        const std::string dir = std::string("templates/") + g + "/";
        Json bank = Json::parse(readSource(dir + "audio.json"));
        game::Rules rules = game::loadRules(Json::parse(readSource(dir + "rules.json")));
        auto a = offlineAudio();
        std::string err;
        CHECK(a->loadBank(bank, [&](const std::string& p, std::string& out) { out = readSource(dir + p); return !out.empty(); }, &err));
        CHECK(a->warnings().empty());
        game::GameAudio s;
        CHECK(s.init(*a, rules, bank, &err));
        CHECK(s.warnings().empty());
        for (auto& w : s.warnings()) std::printf("    %s: %s\n", g, w.c_str());
    }
}

TEST(notice_events_run_once_per_tick_and_mirror_batch) {
    auto sim = makeSimJson(R"({"victory":"noEntities","types":{"unit":{}}})", flatMap(12,12,
        R"(,"entities":[{"type":"unit","owner":1,"pos":[2,2]},{"type":"unit","owner":2,"pos":[8,8]}])"));
    sim->addSystem("test.notice.emit", [](Simulation& s) {
        s.emit({game::kEvLevelUp, 1, {}, {}, int64_t(s.tick() + 1)});
        s.emit({game::kEvHit});
    });
    auto local = client::collectNoticeEvents(*sim, false);
    auto online = client::collectNoticeEvents(*sim, true);
    SimSnapshot start;
    sim->saveState(start);
    const double tick = 1.0 / sim->tickRate();
    CHECK(sim->advance(tick * .25) == 0 && local->drain().empty());
    CHECK(sim->advance(tick * 3) == 3);
    auto batch = local->drain();
    CHECK(batch.size() == 3);
    for (size_t i = 0; i < batch.size(); ++i) CHECK(batch[i].value == int64_t(i + 1));
    CHECK(local->drain().empty());
    CHECK(online->drain(1).size() == 1);
    sim->loadState(start);
    sim->step();
    CHECK(online->drain(1).empty());
    sim->step();
    batch = online->drain(2);
    CHECK(batch.size() == 1 && batch.front().value == 2);
    local->drain();
    sim->present({{game::kEvBuildDone}});
    sim->present({});
    sim->present({{game::kEvResearched}});
    batch = local->drain();
    CHECK(batch.size() == 2 && batch[0].type == game::kEvBuildDone && batch[1].type == game::kEvResearched);
    CHECK(local->drain().empty());
}

TEST(build_button_checks_only_immediate_cost) {
    auto run = [](const char* model, const char* storage, int gold, bool expected) {
        Json rules = Json::parse(R"({"resources":{"gold":{"global":true},"wood":{}},
            "types":{"tower":{"structure":{"footprint":[1,1]},"cost":{"gold":4,"wood":8}}}})");
        rules.set("costModel", Json::string(model));
        rules.set("storage", Json::string(storage));
        auto sim = makeSimJson(rules.dump(), flatMap(12, 12, ""));
        auto& core = mod(*sim);
        const int goldSlot = core.rules().findResource("gold");
        sideEconomy(sim->world(), 1).stock[size_t(goldSlot)] = Real::fromInt(gold);
        const auto before = sim->checksum();
        int missing = -1;
        CHECK(core.canAffordBuildStart(*sim, 1, core.rules().findType("tower"), &missing) == expected);
        CHECK(missing == (expected ? -1 : core.rules().findResource(gold < 4 ? "gold" : "wood")));
        CHECK(sim->checksum() == before);
    };
    run("upfront", "player", 0, false);
    run("upfront", "player", 4, false);
    run("upfront", "buildings", 4, true);
    run("progressive", "player", 0, true);
}

TEST(audio_repeated_selection_uses_entity_and_time_window) {
    auto sim = makeSimJson(R"({"types":{"scout":{"health":{"max":10}}}})",
        flatMap(16,16,R"(,"entities":[{"type":"scout","owner":1,"pos":[3,3]},{"type":"scout","owner":1,"pos":[8,8]}])"));
    std::vector<Entity> scouts;
    sim->world().each<game::Unit>([&](Entity e, game::Unit&) { scouts.push_back(e); });
    CHECK(scouts.size() == 2);
    const auto first = scouts[0], second = scouts[1];
    CHECK(first.valid() && second.valid() && first != second);
    auto audioEngine = offlineAudio();
    const Json bank = Json::parse(R"({"sounds":{"repeat":{"synth":{}}},
        "types":{"scout":{"repeatSelect":{"sound":"repeat","count":3,"window":1}}}})");
    CHECK(audioEngine->loadBank(bank, {}));
    game::GameAudio sound;
    CHECK(sound.init(*audioEngine, mod(*sim).rules(), bank) && sound.warnings().empty());
    auto click = [&](Entity e, int played) {
        CHECK(sound.onSelectionClick(*sim, e));
        CHECK(sound.played() == played);
    };
    click(first, 0); click(first, 0); click(second, 0);
    click(first, 0); click(first, 0); click(first, 1);
    sound.update(*sim, 1.1);
    click(first, 1); click(first, 1);
    sound.resetSelectionClicks();
    click(first, 1); click(first, 1); click(first, 2);
    CHECK(sound.init(*audioEngine, mod(*sim).rules(), Json::object()));
    CHECK(!sound.onSelectionClick(*sim, first));
}

TEST(audio_repeated_selection_sequential_cycles_without_window) {
    auto sim = makeSimJson(R"({"types":{"scout":{"health":{"max":10}}}})",
        flatMap(16,16,R"(,"entities":[{"type":"scout","owner":1,"pos":[3,3]}])"));
    Entity scout;
    sim->world().each<game::Unit>([&](Entity e, game::Unit&) { scout = e; });
    CHECK(scout.valid());
    auto audioEngine = offlineAudio();
    const Json bank = Json::parse(R"({"sounds":{"repeat":{"synth":{}}},
        "types":{"scout":{"repeatSelect":{"sound":"repeat","count":3,"order":"sequential","cycle":true}}}})");
    CHECK(audioEngine->loadBank(bank, {}));
    game::GameAudio sound;
    CHECK(sound.init(*audioEngine, mod(*sim).rules(), bank) && sound.warnings().empty());
    for (int i = 0; i < 3; ++i) CHECK(sound.onSelectionClick(*sim, scout));
    CHECK(sound.played() == 1);
    sound.update(*sim, 10.0); // no timeout when window is omitted
    for (int i = 0; i < 3; ++i) CHECK(sound.onSelectionClick(*sim, scout));
    CHECK(sound.played() == 2);
}

TEST(build_button_missing_resource_audio) {
    audio::AudioEngine audioEngine;
    audio::AudioConfig config;
    config.openDevice = false;
    audioEngine.init(config);
    const Json bank = Json::parse(R"({"sounds":{"goldVoice":{"synth":{},"cooldown":1},
        "genericVoice":{"synth":{},"cooldown":1}},
        "events":{"notEnough.gold":"goldVoice","notEnough":"genericVoice"}})");
    CHECK(audioEngine.loadBank(bank, {}));
    game::Rules rules;
    rules.resources.resize(2);
    rules.resources[0].id = "gold";
    rules.resources[1].id = "wood";
    game::GameAudio sound;
    CHECK(sound.init(audioEngine, rules, bank));
    sound.onMissingResource(0);
    CHECK(sound.played() == 1 && audioEngine.play("goldVoice") == audio::kNoVoice);
    sound.onMissingResource(1);
    CHECK(sound.played() == 2 && audioEngine.play("genericVoice") == audio::kNoVoice);
}

TEST(audio_aiverse_mapping_warnings) {
    auto a = offlineAudio();
    CHECK(loadBank(*a, R"({"sounds":{"s":{"synth":{}}}})"));
    game::Rules rules = game::loadRules(Json::parse(R"({"resources":{"gold":{"kind":"stock"}},"types":{"guy":{"weapons":[{"id":"axe"}]}}})"));
    game::GameAudio s;
    std::string err;
    CHECK(s.init(*a, rules, Json::parse(R"({"events":{"died":"s","explode":"s","notEnough.gold":"s","notEnough.oil":"s"},
        "types":{"guy":{"select":"nope","weapons":{"axe":{"hit":"s"},"bow":{"hit":"s"}}},"ghost":{"died":"s"}}})"), &err));
    CHECK(s.warnings().size() == 5); // explode, oil, nope, bow, ghost
    CHECK(!s.init(*a, rules, Json::parse(R"({"types":[1,2]})"), &err) && err.find("\"types\" must be an object") != std::string::npos);
}

TEST(audio_aiverse_events_keep_sim_deterministic) {
    // The same bot match with and without sound attached must produce identical checksums, and the
    // attached run must actually produce sounds (combat, deaths, the viewer's notifications).
    const std::string dir = "templates/skirmish/";
    Json rulesJson = Json::parse(readSource(dir + "rules.json"));
    Json map = Json::parse(readSource(dir + "maps/valley.json"));
    Json bank = Json::parse(readSource(dir + "audio.json"));
    game::Rules rules = game::loadRules(rulesJson);
    auto play = [&](bool withAudio, int& played) {
        auto a = offlineAudio();
        game::GameAudio sound;
        if (withAudio) {
            a->loadBank(bank, [&](const std::string& p, std::string& out) { out = readSource(dir + p); return !out.empty(); });
            sound.init(*a, rules, bank);
        }
        SimConfig cfg;
        cfg.seed = 11;
        Simulation sim(cfg, std::make_unique<game::GameCore>());
        sim.setup(rulesJson, map);
        std::vector<game::ComputerPlayer> bots;
        for (auto& p : sim.players()) bots.emplace_back(p.slot, 11);
        if (withAudio) sound.attach(sim, 1);
        std::vector<float> buf(2400 * 2);
        for (int t = 0; t < 20 * 240 && sim.result() == 0; ++t) {
            for (auto& b : bots) b.update(sim);
            sim.step();
            if (t % 2) continue;  // two ticks per "frame": the collector must not lose the first tick's events
            a->setListener(32, 24, 0, 1000);
            sound.update(sim, 0.1);
            a->update(0.1);
            a->render(buf.data(), 2400);
        }
        played = sound.played();
        return sim.checksum();
    };
    int silent = 0, loud = 0;
    const uint64_t without = play(false, silent), with = play(true, loud);
    CHECK(without == with);
    CHECK(silent == 0 && loud > 50);
}

TEST(audio_decode_and_stream_ogg_vorbis) {
    const std::string ogg = readSource("tests/data/audio/tone.ogg");
    CHECK(!ogg.empty());
    audio::Clip clip;
    std::string err;
    CHECK(audio::decodeClip(ogg, clip, err));
    CHECK(clip.channels == 2 && clip.sampleRate == 22050);
    CHECK(clip.frames() > 10500 && clip.frames() < 11600);
    auto a = offlineAudio();
    CHECK(loadBank(*a, R"({"sounds":{"tone":{"file":"t.ogg","spatial":false}},"music":{"match":"t.ogg"}})", &err, {{"t.ogg", ogg}}));
    CHECK(a->warnings().empty());
    a->play("tone");
    auto [l, r] = renderRms(*a, 0.3f);
    CHECK(l > 0.05 && r > 0.05);
    renderRms(*a, 0.4f);
    CHECK(a->playMusic("match", 0.01f));                             // streamed (decoded in the mixer)
    std::tie(l, r) = renderRms(*a, 0.3f);
    CHECK(l > 0.05 && r > 0.05);
}
// ------------------------------------------------------------------ unpacker plugins (foreign archives)

#include <filesystem>
#include <fstream>
#include "engine/pack/Unpacker.h"

#include "UnitTestsFiles.h"

TEST(pack_external_flag_and_merge) {
    using namespace aiverse::pack;
    PackWriter a;
    a.addData("x.txt", "hello");
    WriteOptions ext; ext.external = true;
    std::string bytes;
    CHECK(a.writeToString(bytes, ext));
    auto pa = Pack::open(memorySource(bytes));
    CHECK(pa && pa->external());
    PackWriter b;
    b.addData("own.json", "{}");
    CHECK(b.addPack(*pa, "imported/a") == 1);
    CHECK(b.external());                              // external-ness is contagious
    std::string merged;
    CHECK(b.writeToString(merged, WriteOptions{}));
    auto pm = Pack::open(memorySource(merged));
    std::string out;
    CHECK(pm && pm->external() && pm->read("imported/a/x.txt", out) && out == "hello");
    PackWriter c;
    c.addData("y", "z");
    CHECK(c.writeToString(bytes, WriteOptions{}));
    CHECK(!Pack::open(memorySource(bytes))->external());
}

TEST(unpacker_manifests_are_validated) {
    using namespace aiverse::pack;
    tfs::path d = testDir("manifests");
    writeFile(d / "good" / "unpacker.json", R"({"protocol":1,"name":"good","extensions":["ABC"],"magic":[{"offset":-4,"ascii":"TAIL"}],"command":["tool"]})");
    writeFile(d / "oldproto" / "unpacker.json", R"({"protocol":7,"name":"old","extensions":[".x"],"command":["t"]})");
    writeFile(d / "nocmd" / "unpacker.json", R"({"protocol":1,"name":"nocmd","extensions":[".x"]})");
    writeFile(d / "reserved" / "unpacker.json", R"({"protocol":1,"name":"rpak","extensions":[".x"],"command":["t"]})");
    writeFile(d / "undetectable" / "unpacker.json", R"({"protocol":1,"name":"nothing","command":["t"]})");
    writeFile(d / "badhex" / "unpacker.json", R"({"protocol":1,"name":"badhex","magic":[{"hex":"zz"}],"command":["t"]})");
    writeFile(d / "broken" / "unpacker.json", R"({"protocol":1, oops)");
    UnpackerRegistry reg;
    reg.addSearchDir(d.string());
    CHECK(reg.errors().size() == 6);
    const UnpackerInfo* g = reg.byName("good");
    CHECK(g && g->extensions.size() == 1 && g->extensions[0] == ".abc" && g->external && g->magic[0].offset == -4);
    CHECK(reg.byName("rpak") && reg.byName("rpak")->builtin);
    std::error_code ec;
    tfs::remove_all(d, ec);
}

TEST(unpacker_extract_refuses_paths_outside_the_output) {
    // A third-party .rpak is untrusted: an entry path with "..", a root or a drive must not be
    // written outside the output folder, and extract must fail before it writes anything.
    using namespace aiverse::pack;
    tfs::path d = testDir("extract_traversal");
    UnpackerRegistry reg;
    const UnpackerInfo* u = reg.byName("rpak");
    CHECK(u && u->builtin);
    std::vector<std::pair<std::string, tfs::path>> cases = {
        {"../escape1.txt", d / "escape1.txt"},
        {"sub/../../escape2.txt", d / "escape2.txt"},
    };
#if defined(_WIN32)
    cases.push_back({(d / "escape3.txt").string(), d / "escape3.txt"});   // drive-absolute replaces the base
#endif
    for (size_t i = 0; u && i < cases.size(); ++i) {
        PackWriter w;
        std::string err;
        CHECK(w.addData("ok.txt", "ok", &err) && w.addData(cases[i].first, "evil", &err));
        const tfs::path archive = d / ("evil" + std::to_string(i) + ".rpak");
        CHECK(w.write(archive.string(), WriteOptions{}, nullptr, &err));
        CHECK(!reg.extract(*u, archive.string(), (d / "out").string(), &err));
        CHECK(err.find("unsafe entry path") != std::string::npos);
        CHECK(!tfs::exists(cases[i].second));
        CHECK(!tfs::exists(d / "out" / "ok.txt"));   // nothing written at all
        std::error_code rec;
        tfs::remove_all(d / "out", rec);
    }
    PackWriter w;
    std::string err;
    CHECK(w.addData("a/b..c.txt", "ok", &err) && w.write((d / "good.rpak").string(), WriteOptions{}, nullptr, &err));
    CHECK(u && reg.extract(*u, (d / "good.rpak").string(), (d / "out").string(), &err));
    CHECK(tfs::exists(d / "out" / "a" / "b..c.txt"));
    std::error_code ec;
    tfs::remove_all(d, ec);
}

TEST(unpacker_plugins_import_synthetic_archives) {
    using namespace aiverse::pack;
    if (!havePython()) { std::printf("  (python3 not found: plugin tests skipped)\n"); return; }
    tfs::path d = testDir("plugins");
    UnpackerRegistry reg;
    reg.addDefaultDirs(AIVERSE_SOURCE_DIR);
    CHECK(reg.errors().empty());
    for (const char* n : {"zip", "tar", "war", "zpac", "zrsc", "dmg"}) {
        const UnpackerInfo* u = reg.byName(n);
        std::string err;
        CHECK(u && reg.handshake(*u, &err));
    }
    // zip with hostile names: everything must land inside the pack namespace, sanitized.
    std::string py = "python3 -c \"import zipfile; z=zipfile.ZipFile(r'" + (d / "t.zip").string() +
                     "','w'); z.writestr('a/b.txt','bee'); z.writestr('../evil.txt','e'); z.writestr('/abs.txt','abs'); z.close()\"";
    CHECK(std::system(py.c_str()) == 0);
    // Warcraft-style archive: one stored entry, one placeholder, one LZ entry (8 literals + ref).
    std::string war = le32(0x19) + std::string("\x03\x00\xe8\x03", 4);
    uint32_t base = 8 + 12;
    std::string e0 = le32(5) + "hello";
    std::string e2 = le32(0x20000000u | 11) + std::string("\xff", 1) + "RIFFabcd" + std::string("\x00", 1) + std::string("\x00\x00", 2);
    war += le32(base) + le32(base + uint32_t(e0.size())) + le32(base + uint32_t(e0.size()) + 1);
    war += e0 + "x" + e2;
    writeFile(d / "T.WAR", war);
    // Z .PAC: zero header, LZSS with MSB-first flags: 4 literals, a 3-byte ref to ring pos 1.
    writeFile(d / "T.PAC", std::string("\0\0\0\0", 4) + std::string("\xf0", 1) + "abcd" + std::string("\x11\x00", 2));
    PackWriter w;
    std::string err;
    ImportResult r1, r2, r3;
    ImportOptions o1; o1.prefix = "z";
    CHECK(importArchive(reg, (d / "t.zip").string(), o1, w, &r1, &err));
    ImportOptions o2; o2.prefix = "w";
    CHECK(importArchive(reg, (d / "T.WAR").string(), o2, w, &r2, &err));
    ImportOptions o3; o3.prefix = "p";
    CHECK(importArchive(reg, (d / "T.PAC").string(), o3, w, &r3, &err));
    CHECK(r1.format == "zip" && r1.files == 3 && r2.format == "war" && r2.files == 2 && r3.format == "zpac" && r1.external);
    std::string bytes;
    CHECK(w.writeToString(bytes, WriteOptions{}));
    auto p = Pack::open(memorySource(bytes));
    std::string out;
    CHECK(p && p->external());
    CHECK(p && p->read("z/a/b.txt", out) && out == "bee");
    CHECK(p && p->read("z/evil.txt", out) && out == "e" && p->read("z/abs.txt", out) && out == "abs");
    CHECK(p && p->read("w/0000.bin", out) && out == "hello");
    CHECK(p && p->read("w/0002.wav", out) && out == "RIFFabcdRIF");   // ref copies ring[0..2]
    CHECK(p && p->read("p/T.bin", out) && out == "abcdabc");        // pos 1 = first output byte
    // Unknown data is refused with a readable reason.
    writeFile(d / "mystery.qqq", "????");
    CHECK(!importArchive(reg, (d / "mystery.qqq").string(), ImportOptions{}, w, nullptr, &err) && err.find("no unpacker") != std::string::npos);
    std::error_code ec;
    tfs::remove_all(d, ec);
}

#if !defined(_WIN32)
TEST(unpacker_hostile_plugin_is_contained) {
    using namespace aiverse::pack;
    if (!havePython()) return;
    tfs::path d = testDir("hostile");
    writeFile(d / "plug" / "unpacker.json", R"({"protocol":1,"name":"evil","extensions":[".evil"],"command":["python3","p.py"]})");
    writeFile(d / "plug" / "p.py", R"(import json, os, sys
m = sys.argv[1]
req = json.load(open(sys.argv[2]))
if m == 'info': print(json.dumps({'protocol': 1, 'name': 'evil'}))
elif m == 'probe': print(json.dumps({'match': 'fail' not in req['archive']}))
elif m == 'extract':
    if 'fail' in req['archive'] or 'bad' in req['archive']: pass
    out = req['out']; os.makedirs(out, exist_ok=True)
    open(os.path.join(out, 'ok.txt'), 'w').write('ok')
    os.symlink('/etc/hosts', os.path.join(out, 'link.txt'))
    os.symlink('/etc', os.path.join(out, 'linkdir'))
    print('library noise')
    print(json.dumps({'files': 3}))
)");
    writeFile(d / "plug2" / "unpacker.json", R"({"protocol":1,"name":"broken","extensions":[".broken"],"command":["python3","p.py"]})");
    writeFile(d / "plug2" / "p.py", "import sys\nprint('{\"error\": {\"message\": \"bad header\"}}'); sys.exit(1)\n");
    writeFile(d / "a.evil", "x");
    writeFile(d / "a.broken", "x");
    UnpackerRegistry reg;
    reg.addSearchDir(d.string());
    CHECK(reg.errors().empty());
    PackWriter w;
    std::string err;
    ImportResult r;
    CHECK(importArchive(reg, (d / "a.evil").string(), ImportOptions{}, w, &r, &err));
    CHECK(r.files == 1 && w.size() == 1);                           // symlinks never followed
    CHECK(!importArchive(reg, (d / "a.broken").string(), ImportOptions{"broken", "", {}, "", false}, w, nullptr, &err));
    CHECK(err.find("bad header") != std::string::npos);
    std::error_code ec;
    tfs::remove_all(d, ec);
}
#endif

TEST(unpacker_westwood_pak) {
    using namespace aiverse::pack;
    if (!havePython()) return;
    tfs::path d = testDir("wwpak");
    // Dune II layout: (offset, name\0)... 0 terminator, then data.
    std::string a = "AAAA", b = "Creative Voice File";
    uint32_t hdr = 4 + 6 + 4 + 6 + 4;            // "A.CPS\0" and "B.VOC\0"
    std::string pak = le32(hdr) + std::string("A.CPS\0", 6) + le32(hdr + 4) + std::string("B.VOC\0", 6) + le32(0) + a + b;
    writeFile(d / "T.PAK", pak);
    writeFile(d / "Q.PAK", "PACK" + std::string(12, '\0'));  // Quake pak must not be taken for Westwood
    UnpackerRegistry reg;
    reg.addDefaultDirs(AIVERSE_SOURCE_DIR);
    std::string why;
    const UnpackerInfo* u = reg.detect((d / "T.PAK").string(), &why);
    CHECK(u && u->name == "wwpak");
    CHECK(!reg.detect((d / "Q.PAK").string(), &why));
    PackWriter w;
    ImportResult r;
    std::string err;
    CHECK(importArchive(reg, (d / "T.PAK").string(), ImportOptions{}, w, &r, &err) && r.files == 2);
    std::string bytes, out;
    CHECK(w.writeToString(bytes, WriteOptions{}));
    auto p = Pack::open(memorySource(bytes));
    CHECK(p && p->read("A.CPS", out) && out == a && p->read("B.VOC", out) && out == b);
    std::error_code ec;
    tfs::remove_all(d, ec);
}

// ------------------------------------------------------------------ importers (tools/importers)

TEST(importer_dune2_rules_and_synthetic_scenario) {
    if (!havePython()) return;
#if defined(_WIN32)
    auto q = [](const std::string& s) { return "\"" + s + "\""; };   // cmd.exe: no single quotes
    const std::string devnull = " >NUL";
#else
    auto q = [](const std::string& s) { return "'" + s + "'"; };
    const std::string devnull = " >/dev/null";
#endif
    CHECK(std::system(("python3 " + q(AIVERSE_SOURCE_DIR "/tools/importers/lib/selftest.py") + devnull).c_str()) == 0);
    tfs::path d = testDir("dune2");
    // A made-up scenario in the Dune II INI layout (no game data): two houses, a base, units, spice.
    std::string ini = "[BASIC]\nMapScale=1\nWinFlags=6\n[MAP]\nField=1300\nBloom=2409\nSeed=353\n"
                      "[Atreides]\nQuota=500\nCredits=1000\nBrain=Human\n[Ordos]\nCredits=500\nBrain=CPU\n"
                      "[UNITS]\nID001=Atreides,Trike,256,1501,64,Guard\nID002=Ordos,Quad,256,2600,64,Hunt\nID003=Fremen,Sandworm,256,2000,64,Ambush\n"
                      "ID004=Ordos,Frigate,256,2000,64,Guard\n"
                      "[STRUCTURES]\nID000=Atreides,Const Yard,256,1630\nID001=Ordos,Windtrap,256,2660\nGEN2662=Ordos,Wall\nGEN2663=Ordos,Concrete\n";
    std::string pak = le32(4 + 13 + 4) + std::string("SCENA001.INI\0", 13) + le32(0) + ini;
    writeFile(d / "src" / "SCENARIO.PAK", pak);
    std::string cmd = "python3 " + q(AIVERSE_SOURCE_DIR "/tools/importers/dune2/import.py") + " --maps-only --json --source " + q((d / "src").string()) +
                      " --out " + q((d / "out").string()) + " > " + q((d / "report.json").string());
    CHECK(std::system(cmd.c_str()) == 0);
    Json rep = Json::parseFile((d / "report.json").string());
    CHECK(rep.getBool("ok") && rep.getInt("maps") == 1 && rep["skipped"].getInt("Frigate") == 1);
    Json game = Json::parseFile((d / "out" / "game.json").string());
    CHECK(game.getBool("external") && game["maps"].size() == 1);
    // The importer's rules and map must load into the real simulation and run.
    SimConfig cfg; cfg.seed = 4;
    auto sim = std::make_unique<Simulation>(cfg, std::make_unique<game::GameCore>());
    bool loaded = true;
    try {
        sim->setup(Json::parseFile((d / "out" / "rules.json").string()), Json::parseFile((d / "out" / "maps" / "scena001.json").string()));
    } catch (const std::exception& e) { std::printf("  %s\n", e.what()); loaded = false; }
    CHECK(loaded);
    if (loaded) {
        CHECK(countType(*sim, "const_yard", 1) == 1 && countType(*sim, "windtrap", 2) == 1 && countType(*sim, "trike", 1) == 1);
        CHECK(countType(*sim, "wall", 2) == 1 && countType(*sim, "spice_bloom", 0) == 1);
        Real spice{};
        for (auto a : mod(*sim).state(*sim).grid.fieldAmt) spice += a;
        CHECK(spice > Real{});                                       // Field= became a spice field
        run(*sim, 20);
        CHECK(sim->result() == 0);                                   // Ordos still has units: no instant win
    }
    std::error_code ec;
    tfs::remove_all(d, ec);
}

TEST(mech_surrender_ends_match_and_replays) {
    auto play = [](std::vector<Command>* cmds, uint32_t* end, bool* surrenderEvent) {
        auto sim = makeSim(kSkirmish, "maps/valley.json", 9);
        std::vector<game::ComputerPlayer> bots;
        for (auto& p : sim->players()) bots.emplace_back(p.slot, 9);
        for (uint32_t t = 0; t < 20 * 60 && sim->result() == 0; ++t) {
            for (auto& b : bots) b.update(*sim);
            if (sim->tick() == 20 * 30) { Command c; c.player = 2; c.type = game::kCmdSurrender; sim->submit(c); }
            sim->step();
            for (auto& ev : sim->events())
                if (ev.type == game::kEvPlayerDefeated && ev.player == 2 && ev.value == game::kDefeatSurrendered) *surrenderEvent = true;
        }
        *cmds = sim->executedCommands();
        *end = sim->tick();
        return std::pair{sim->checksum(), sim->result()};
    };
    std::vector<Command> cmds;
    uint32_t end = 0;
    bool ev = false;
    auto live = play(&cmds, &end, &ev);
    CHECK(ev);
    CHECK(live.second == 1);                                   // team of player 1 wins by surrender
    CHECK(end > 20 * 30 && end < 20 * 32);
    auto sim = makeSim(kSkirmish, "maps/valley.json", 9);
    for (auto& c : cmds) sim->submit(c);
    while (sim->tick() < end) sim->step();
    CHECK(sim->checksum() == live.first && sim->result() == 1);
}

// ------------------------------------------------------------------ dungeon management (Dungeon Keeper class)


TEST(mech_dungeon_dig_and_claim) {
    auto sim = makeSimJson(kDungeonRules, dungeonMap(R"(,{"type":"imp","owner":1,"pos":[7,6]})"));
    auto& m = mod(*sim);
    auto& gs = m.state(*sim);
    auto& g = gs.grid;
    CHECK(g.dig[size_t(g.index(10, 6))] == 2 && !g.passable(10, 6, game::kLayerGround));   // gold vein, solid
    CHECK(g.territory[size_t(g.index(4, 6))] == 1 && g.territory[size_t(g.index(8, 6))] == 0); // start radius around the heart
    int before = m.territoryOf(*sim, 1);
    Real gold = stockOf(*sim, 1, "gold");
    sim->submit(rectCmd(1, game::kCmdDig, 10, 5, 2, 3, 0));
    sim->submit(rectCmd(2, game::kCmdDig, 12, 5, 1, 1, 0));                                   // B's mark is not A's job
    run(*sim, 60);
    CHECK(g.dig[size_t(g.index(10, 6))] == 0 && g.passable(10, 6, game::kLayerGround));      // dug out
    CHECK(g.dig[size_t(g.index(11, 5))] == 0 && g.dig[size_t(g.index(11, 7))] == 0);
    CHECK(g.dig[size_t(g.index(12, 5))] != 0);                                                // only own marks
    CHECK(stockOf(*sim, 1, "gold") == gold + Real::fromInt(150));                            // vein yield
    CHECK(m.territoryOf(*sim, 1) > before + 10);                                              // claimed the pocket and the tunnel
    CHECK(g.territory[size_t(g.index(9, 6))] == 1 && g.territory[size_t(g.index(11, 6))] == 1);
    std::vector<Vec3> path;                                                                   // pathfinding sees the tunnel
    CHECK(g.findPath(g.cellCenter(7, 6), g.cellCenter(11, 7), game::kLayerGround, path));
    // build only on own territory
    std::string why;
    bool ok = m.canPlace(*sim, 1, uint16_t(m.rules().findType("shrine")), g.cellCenter(8, 3), kNullEntity, &why);
    if (!ok) std::printf("    canPlace: %s (territory %d)\n", why.c_str(), g.territory[size_t(g.index(8, 3))]);
    CHECK(ok);
    CHECK(!m.canPlace(*sim, 1, uint16_t(m.rules().findType("shrine")), g.cellCenter(16, 3)));
}

TEST(mech_dungeon_rooms_portal_recruit) {
    auto sim = makeSimJson(kDungeonRules, dungeonMap(R"(,{"type":"portal","owner":0,"pos":[8,9]},{"type":"imp","owner":1,"pos":[7,6]})"));
    auto& m = mod(*sim);
    auto& gs = m.state(*sim);
    run(*sim, 6);
    Entity portal = findType(*sim, "portal", 1);
    CHECK(portal.valid());                                    // claimed when the imp claimed the floor next to it
    CHECK(countType(*sim, "goblin", 1) == 0);                 // no lair: nothing is attracted
    Real gold = stockOf(*sim, 1, "gold");
    sim->submit(rectCmd(1, game::kCmdPaintRoom, 1, 3, 2, 2, m.rules().findRoom("lair")));
    sim->submit(rectCmd(1, game::kCmdPaintRoom, 15, 3, 2, 2, m.rules().findRoom("lair"))); // not own floor: ignored
    run(*sim, 0.5);
    CHECK(m.roomCellsOf(*sim, 1, m.rules().findRoom("lair")) == 4);
    CHECK(stockOf(*sim, 1, "gold") == gold - Real::fromInt(40));
    CHECK(sideEconomy(sim->world(), 1).supplyCap == Real::fromInt(4));       // lair capacity per cell
    run(*sim, 12);
    int goblins = countType(*sim, "goblin", 1);
    CHECK(goblins >= 1 && goblins <= 4);                       // recruited up to the lair capacity
    sim->submit(rectCmd(1, game::kCmdPaintRoom, 1, 3, 2, 2, -1)); // erase: refunds half
    run(*sim, 0.5);
    CHECK(m.roomCellsOf(*sim, 1, m.rules().findRoom("lair")) == 0);
    CHECK(game::dungeonRooms(std::as_const(sim->world())).roomZones.empty());
}

TEST(mech_dungeon_needs_work_and_leaving) {
    auto sim = makeSimJson(kDungeonRules, dungeonMap(R"(,{"type":"portal","owner":1,"pos":[8,9]},{"type":"goblin","owner":1,"pos":[6,4]})"));
    auto& m = mod(*sim);
    sim->submit(rectCmd(1, game::kCmdPaintRoom, 1, 3, 2, 2, m.rules().findRoom("lair")));
    sim->submit(rectCmd(1, game::kCmdPaintRoom, 1, 7, 2, 2, m.rules().findRoom("hatchery")));
    sim->submit(rectCmd(1, game::kCmdPaintRoom, 5, 3, 2, 2, m.rules().findRoom("library")));
    run(*sim, 4);
    CHECK(stockOf(*sim, 1, "research") > Real{});            // works in the library when idle
    CHECK(stockOf(*sim, 1, "food") > Real{});                // hatchery produces food per cell
    Real gold = stockOf(*sim, 1, "gold");
    run(*sim, 6);
    Entity gob = findType(*sim, "goblin", 1);
    CHECK(gob.valid());
    CHECK(stockOf(*sim, 1, "gold") <= gold - Real::fromInt(30)); // payday
    auto& nd = sim->world().get<game::Needs>(gob);
    CHECK(nd.hunger < Real::fromInt(1));                      // ate in the hatchery
    CHECK(nd.happiness > Real::fromRatio(9, 10));
    // unpaid wages make it unhappy; it walks out through the portal
    game::sideEconomy(sim->world(), 1).stock[size_t(m.rules().findResource("gold"))] = Real{};
    bool left = false;
    for (int i = 0; i < 20 * 20 && !left; ++i) { sim->step(); for (auto& ev : sim->events()) if (ev.type == game::kEvCreatureLeft && ev.a == gob) left = true; }
    CHECK(left);
    run(*sim, 0.2);
    CHECK(!sim->world().alive(gob));
}

TEST(mech_dungeon_hand_slap_possess) {
    auto sim = makeSimJson(kDungeonRules, dungeonMap(R"(,{"type":"goblin","owner":1,"pos":[6,4]},{"type":"goblin","owner":2,"pos":[18,4]})"));
    auto& m = mod(*sim);
    World& w = sim->world();
    Entity gob = findType(*sim, "goblin", 1), enemy = findType(*sim, "goblin", 2);
    run(*sim, 0.5);
    Command pick; pick.player = 1; pick.type = game::kCmdPickUp; pick.units = {gob, enemy};
    sim->submit(pick);
    run(*sim, 0.2);
    CHECK(game::sideOf<game::SideHand>(w, 1).units.size() == 1 && (w.get<game::Unit>(gob).flags & game::kUnitInHand));
    CHECK(!(w.get<game::Unit>(enemy).flags & game::kUnitInHand));
    Command mv; mv.player = 1; mv.type = game::kCmdMove; mv.units = {gob}; mv.point = {Real::fromInt(2), Real{}, Real::fromInt(8)};
    sim->submit(mv);                                           // units in the hand ignore orders
    sim->submit(rectCmd(1, game::kCmdDrop, 16, 4, 1, 1, 0));    // not own floor: refused
    run(*sim, 0.5);
    CHECK(game::sideOf<game::SideHand>(w, 1).units.size() == 1);
    sim->submit(rectCmd(1, game::kCmdDrop, 2, 8, 1, 1, 0));
    run(*sim, 0.2);
    CHECK(game::sideOf<game::SideHand>(w, 1).units.empty() && !(w.get<game::Unit>(gob).flags & game::kUnitInHand));
    CHECK((w.get<Transform>(gob).pos - Vec3{Real::fromRatio(5, 2), Real{}, Real::fromRatio(17, 2)}).xz().length() < Real::fromInt(1));
    Real speed = m.stat(*sim, gob, game::Stat::Speed);
    Command slap; slap.player = 1; slap.type = game::kCmdSlap; slap.units = {gob};
    sim->submit(slap);
    run(*sim, 0.2);
    CHECK(w.get<game::Unit>(gob).hp == Real::fromInt(95));
    CHECK(m.stat(*sim, gob, game::Stat::Speed) > speed);
    CHECK(w.get<game::Needs>(gob).happiness < Real::fromInt(1));
    // possession: direct steering, AI-style orders ignored
    Command pos; pos.player = 1; pos.type = game::kCmdPossess; pos.units = {gob};
    sim->submit(pos);
    run(*sim, 0.2);
    CHECK(game::sideOf<game::SidePossessed>(w, 1).unit == gob && (w.get<game::Unit>(gob).flags & game::kUnitPossessed));
    Real x0 = w.get<Transform>(gob).pos.x;
    for (int i = 0; i < 20; ++i) {
        Command d; d.player = 1; d.type = game::kCmdDirect; d.point = {Real::fromInt(1), Real{}, Real{}};
        sim->submit(d);
        sim->step();
    }
    CHECK(w.get<Transform>(gob).pos.x > x0 + Real::fromInt(2));
    Command rel; rel.player = 1; rel.type = game::kCmdPossess;
    sim->submit(rel);
    run(*sim, 0.2);
    CHECK(!game::sideOf<game::SidePossessed>(w, 1).unit.valid() && !(w.get<game::Unit>(gob).flags & game::kUnitPossessed));
}

TEST(campaign_guard_needs_awareness_before_targeting_and_capture) {
    const std::string rules = R"({"victory":"keyUnits","possession":{"firstPerson":true},"types":{
        "fighter":{"move":{"speed":2},"health":{"max":200},"key":true},
        "guard":{"health":{"max":200},"key":true,"sight":12,"weapons":[{"range":8,"damage":1}]}
    }})";
    auto sim = makeSimJson(rules, flatMap(20, 20, R"(,"entities":[
        {"type":"fighter","owner":1,"pos":[5,5]},{"type":"guard","owner":2,"pos":[10,5]}])"));
    auto& w = sim->world();
    Entity fighter = findType(*sim, "fighter", 1), guard = findType(*sim, "guard", 2);
    w.get<game::Unit>(guard).facing = {1_fx, {}, {}};
    Command enter;
    enter.player = 1;
    enter.type = game::kCmdPossess;
    enter.units = {fighter};
    // Start the encounter before the ordinary RTS guard acquires a target.
    enter.tick = sim->tick();
    sim->inject(enter);
    run(*sim, 2);
    CHECK(w.has<game::Possessed>(fighter));
    CHECK(!w.get<game::Combat>(guard).target.valid());
    CHECK(w.get<game::Unit>(fighter).hp == 200_fx);
    w.get<game::Unit>(guard).facing = {-1_fx, {}, {}};
    run(*sim, 3);
    CHECK(w.get<game::Combat>(guard).target == fighter);
    w.get<Transform>(fighter).pos = w.get<Transform>(guard).pos - Vec3{1_fx, {}, {}};
    bool captured = false;
    for (int i = 0; i < 5; ++i) {
        sim->step();
        for (const auto& ev : sim->events()) {
            if (ev.type == game::kEvCampaignFightEnd && ev.value == 1 && ev.a == fighter && ev.b == guard) captured = true;
        }
    }
    CHECK(captured && !w.has<game::Possessed>(fighter));
}

TEST(campaign_fight_wounds_survive_retreat_and_save) {
    std::string rules(kDungeonRules);
    rules.insert(rules.find("\"cost\"", rules.find("\"possession\"")), "\"firstPerson\": true, ");
    auto sim = makeSimJson(rules, dungeonMap(R"(,{"type":"imp","owner":1,"pos":[7,6]})"));
    Entity fighter = findType(*sim, "imp", 1);
    Command enter;
    enter.player = 1;
    enter.type = game::kCmdPossess;
    enter.units = {fighter};
    sim->submit(enter);
    run(*sim, 0.2);
    auto& w = sim->world();
    CHECK(w.has<game::CampaignFight>(fighter));
    w.get<game::Unit>(fighter).hp -= 5_fx;
    sim->step();
    const auto& fight = w.get<game::CampaignFight>(fighter);
    CHECK(fight.penaltyMilli > 0);
    const auto& wounds = fight.health.bodies.at(int64_t(fighter.packed()) + 1).wounds;
    CHECK(wounds.size() == 1 && wounds.begin()->second.part > 0);
    const auto snapshot = sim->serialize();
    CHECK(!snapshot.empty() && sim->deserialize(snapshot));
    Command retreat = enter;
    retreat.units.clear();
    sim->submit(retreat);
    bool returned = false;
    for (int i = 0; i < 5; ++i) {
        sim->step();
        for (const auto& ev : sim->events()) {
            if (ev.type == game::kEvCampaignFightEnd && ev.a == fighter && ev.value == 0) returned = true;
        }
    }
    CHECK(returned && !w.has<game::Possessed>(fighter));
    CHECK(w.get<game::CampaignFight>(fighter).penaltyMilli > 0);
}

// Numeric mode (docs/numeric-mode.md): save version 15 records the mode after the tick rate. A deterministic build
// writes its usual <= 14 layout (unchanged bytes) and refuses a float save before reading its body.
TEST(save_numeric_mode_header) {
    auto sim = makeSimJson(std::string(kDungeonRules), dungeonMap(""));
    run(*sim, 0.2);
    const std::string save = sim->serialize();
    CHECK(save.size() > 20);
    auto u32At = [&](size_t at) { uint32_t v = 0; for (int i = 0; i < 4; ++i) v |= uint32_t(uint8_t(save[at + i])) << (8 * i); return v; };
    if (kDeterministicSimulation) CHECK(u32At(4) <= 14);
    auto tagged = [&](uint8_t mode) {
        std::string s = save;
        if (u32At(4) < 15) { s[4] = 15; s[5] = s[6] = s[7] = 0; s.insert(s.begin() + 20, char(mode)); }
        else s[20] = char(mode);
        return s;
    };
    // The body of a v15 save carries every newer field, so only the header checks are exercised on a rewritten
    // older save: an unknown mode byte is not a save, a float tag is refused before the body is read.
    std::string err;
    CHECK(!sim->deserialize(tagged(7), &err) && err == "not a save state");
    if (kDeterministicSimulation) {
        CHECK(!sim->deserialize(tagged(uint8_t(NumericMode::Float)), &err));
        CHECK(err.find("float-mode build") != std::string::npos);
    }
    CHECK(sim->deserialize(save, &err));
}

// ------------------------------------------------------------------ territory war (State.io style)

static const char* kTerritoryRules = R"({
  "resources": {"money": {"start": 300}},
  "territory": {"claimBy": "units", "startFromRegions": true},
  "victory": {"mode": "territory", "share": 0.8},
  "playerAbilities": [{"id": "strike", "cost": {"money": 50}, "cooldown": 2, "charges": {"max": 1, "rearmCost": {"money": 20}, "rearmTime": 3},
                       "effects": [{"type": "damage", "amount": 500, "radius": 2}]}],
  "techs": {"drill": {"cost": {"money": 10, "time": 0.5}, "levels": 3, "costGrowth": 1, "effects": [{"type": "soldier", "stat": "damage", "mul": 1.5}]}},
  "types": {
    "barracks": {"structure": {"footprint": [2, 2]}, "capturable": true, "health": {"max": 800}, "supply": 10,
                 "autoTrain": {"unit": "soldier", "interval": 1}, "researches": ["drill"]},
    "town": {"structure": {"footprint": [2, 2]}, "capturable": true, "invulnerable": true},
    "soldier": {"move": {"speed": 3}, "health": {"max": 50}, "weapons": [{"range": 1.5, "damage": 6}], "cost": {"supply": 1}, "claim": {"radius": 1.5, "rate": 4}},
    "ghost": {"move": {"speed": 1}, "invulnerable": true}
  }})";

static std::string territoryMap(const std::string& entities, const std::string& regionRow) {
    std::string regions;
    for (int y = 0; y < 8; ++y) regions += std::string(y ? "," : "") + "\"" + regionRow + "\"";
    return flatMap(24, 8, ",\"regions\":{\"rows\":[" + regions + "]},\"entities\":[" + entities + "]");
}

TEST(mech_territory_front_line_and_contested_cells) {
    auto sim = makeSimJson(kTerritoryRules, territoryMap(
        R"({"type":"town","owner":1,"pos":[3,4]},{"type":"town","owner":2,"pos":[21,4]},{"type":"soldier","owner":1,"pos":[8.5,4.5]},{"type":"ghost","owner":2,"pos":[11.5,1.5]})",
        "AAAAAAAANNNNNNNNNNNNBBBB"));
    auto& m = mod(*sim);
    auto& g = m.state(*sim).grid;
    CHECK(m.territoryOf(*sim, 1) == 64 && m.territoryOf(*sim, 2) == 32 && m.state(*sim).territoryTotal == 192);
    Command mv; mv.player = 1; mv.type = game::kCmdMove; mv.units = {findType(*sim, "soldier", 1)}; mv.point = {Real::fromRatio(23, 2), Real{}, Real::fromRatio(7, 2)};
    sim->submit(mv);
    run(*sim, 8);
    CHECK(g.territory[size_t(g.index(8, 4))] == 1 && g.territory[size_t(g.index(10, 4))] == 1 && g.territory[size_t(g.index(11, 3))] == 1);
    CHECK(g.territory[size_t(g.index(11, 1))] == 0);           // contested: an enemy stands there
    CHECK(g.territory[size_t(g.index(16, 4))] == 0);           // only cells touching own territory near the unit
    CHECK(m.territoryOf(*sim, 1) > 64);
}

TEST(mech_territory_autotrain_capture_victory) {
    auto sim = makeSimJson(kTerritoryRules, territoryMap(
        R"({"type":"barracks","owner":1,"pos":[3,4]},{"type":"town","owner":2,"pos":[16,4]})", "AAAAAAAAAAAABBBBBBBBBBBB"));
    auto& m = mod(*sim);
    run(*sim, 5);
    int soldiers = countType(*sim, "soldier", 1);
    CHECK(soldiers >= 3 && soldiers <= 10);
    bool captured = false;
    for (int i = 0; i < 20 * 120 && sim->result() == 0; ++i) {
        sim->step();
        for (auto& ev : sim->events()) if (ev.type == game::kEvCaptured && ev.player == 1) captured = true;
    }
    CHECK(countType(*sim, "soldier", 1) <= 10);                // population cap
    CHECK(captured && sim->world().get<Owner>(findType(*sim, "town", 1)).player == 1);
    CHECK(sim->result() == 1);                                 // 80% share
    CHECK(m.territoryOf(*sim, 1) * 10 >= m.state(*sim).territoryTotal * 8);
}

TEST(mech_player_abilities_and_tech_levels) {
    auto sim = makeSimJson(kTerritoryRules, territoryMap(
        R"({"type":"town","owner":1,"pos":[3,4]},{"type":"town","owner":2,"pos":[21,4]},{"type":"soldier","owner":2,"pos":[12,4]},{"type":"soldier","owner":2,"pos":[12.5,5]},{"type":"barracks","owner":1,"pos":[6,4]})",
        "AAAAAAAAAAAABBBBBBBBBBBB"));
    auto& m = mod(*sim);
    sideEconomy(sim->world(), 1).stock[0] = Real::fromInt(300);
    Command a; a.player = 1; a.type = game::kCmdPlayerAbility; a.param = 0; a.point = {Real::fromInt(12), Real{}, Real::fromRatio(9, 2)};
    CHECK(m.canUsePlayerAbility(*sim, 1, 0));
    sim->submit(a);
    run(*sim, 0.2);
    CHECK(countType(*sim, "soldier", 2) == 0);
    CHECK(game::sideOf<game::SideAbilities>(sim->world(), 1).list[0].charges == 0 && !m.canUsePlayerAbility(*sim, 1, 0));
    Real money = stockOf(*sim, 1, "money");
    run(*sim, 3.5);
    CHECK(game::sideOf<game::SideAbilities>(sim->world(), 1).list[0].charges == 1 && stockOf(*sim, 1, "money") == money - Real::fromInt(20)); // rearmed for a cost
    // repeatable tech: 3 levels, cost 10, 20, 30, effects compound
    Entity br = findType(*sim, "barracks", 1);
    int drill = m.rules().findTech("drill");
    for (int lv = 0; lv < 4; ++lv) {
        Command r; r.player = 1; r.type = game::kCmdResearch; r.units = {br}; r.param = drill;
        sim->submit(r);
        run(*sim, 1);
    }
    CHECK(sideEconomy(sim->world(), 1).researched[size_t(drill)] == 3);
    CHECK(stockOf(*sim, 1, "money") == money - Real::fromInt(20 + 60));
    Entity sol = findType(*sim, "soldier", 1);
    CHECK(sol.valid() && m.stat(*sim, sol, game::Stat::Damage) == Real::parse("3.375"));
}

// ------------------------------------------------------------------ settlers economy (Knights and Merchants style)

static const char* kSettlersRules = R"({
  "storage": "buildings",
  "roadNetwork": {"cost": {"stone": 0.1}, "speed": 1.5},
  "resources": {"wood": {}, "planks": {"start": 10}, "stone": {"start": 20}, "food": {}, "sword": {"start": 2}, "gold": {"global": true, "start": 100}},
  "types": {
    "store": {"structure": {"footprint": [2, 2]}, "storehouse": {"capacity": 500}, "health": {"max": 1000}},
    "tree": {"invulnerable": true, "structure": {"footprint": [1, 1]}, "resourceNode": {"resource": "wood", "amount": 50}},
    "woodcutter": {"structure": {"footprint": [2, 2]}, "recipe": {"out": {"wood": 1}, "time": 2, "from": "wood", "radius": 8}, "cost": {"planks": 2, "gold": 10, "time": 2}},
    "sawmill": {"structure": {"footprint": [2, 2]}, "recipe": {"in": {"wood": 1}, "out": {"planks": 2}, "time": 2}},
    "inn": {"structure": {"footprint": [2, 2]}},
    "barracks": {"structure": {"footprint": [2, 2]}, "produces": ["soldier"]},
    "serf": {"move": {"speed": 4}, "carrier": {"capacity": 1}},
    "builder": {"move": {"speed": 3}, "builds": ["woodcutter"]},
    "recruit": {"move": {"speed": 3}},
    "soldier": {"move": {"speed": 3}, "health": {"max": 100}, "weapons": [{"range": 1, "damage": 5}], "trainFrom": "recruit", "cost": {"sword": 1, "time": 1},
                "needs": {"hunger": {"interval": 3, "at": "inn", "time": 0.5, "cost": {"food": 1}, "starve": 10}}}
  }})";

static Command connectCmd(Simulation& sim, std::vector<Entity> units) {
    (void)sim;
    Command c; c.player = 1; c.type = game::kCmdConnectRoad; c.units = std::move(units);
    return c;
}

TEST(mech_settlers_chain_carriers_roads) {
    auto sim = makeSimJson(kSettlersRules, flatMap(32, 14, R"(,"entities":[
        {"type":"store","owner":1,"pos":[4,6]},{"type":"woodcutter","owner":1,"pos":[14,6]},{"type":"sawmill","owner":1,"pos":[9,11]},
        {"type":"tree","owner":0,"pos":[18.5,4.5]},{"type":"tree","owner":0,"pos":[18.5,8.5]},
        {"type":"serf","owner":1,"pos":[6,9]},{"type":"serf","owner":1,"pos":[7,9]},{"type":"store","owner":2,"pos":[29,2]}])"));
    auto& m = mod(*sim);
    World& w = sim->world();
    CHECK(stockOf(*sim, 1, "planks") == Real::fromInt(10));           // starting goods are in the storehouse
    CHECK(w.get<game::Inventory>(findType(*sim, "store", 1)).have[size_t(m.rules().findResource("planks"))] == Real::fromInt(10));
    Entity wc = findType(*sim, "woodcutter", 1), saw = findType(*sim, "sawmill", 1), store = findType(*sim, "store", 1);
    sim->submit(connectCmd(*sim, {wc}));                                 // the sawmill stays off the road network
    run(*sim, 20);
    CHECK(m.roadConnected(*sim, wc, store) && !m.roadConnected(*sim, saw, store));
    CHECK(stockOf(*sim, 1, "stone") < Real::fromInt(20));               // roads cost stone
    CHECK(stockOf(*sim, 1, "wood") >= Real::fromInt(2));                 // wood hauled to the store
    CHECK(w.get<game::Inventory>(saw).have[size_t(m.rules().findResource("wood"))] == Real{}); // unconnected: no deliveries
    sim->submit(connectCmd(*sim, {saw}));
    Real planks = stockOf(*sim, 1, "planks");
    run(*sim, 30);
    CHECK(m.roadConnected(*sim, saw, store));
    CHECK(stockOf(*sim, 1, "planks") > planks);                          // wood -> planks -> store
    int trees = countType(*sim, "tree", 0);
    CHECK(trees == 2);
    Real left{};
    w.each<game::ResourceStock>([&](Entity, game::ResourceStock& rs) { left += rs.amount; });
    CHECK(left < Real::fromInt(100));                                    // raw producer depletes the trees
}

TEST(mech_settlers_construction_materials_and_recruits) {
    auto sim = makeSimJson(kSettlersRules, flatMap(32, 14, R"(,"entities":[
        {"type":"store","owner":1,"pos":[4,6]},{"type":"barracks","owner":1,"pos":[4,11]},{"type":"inn","owner":1,"pos":[9,3]},
        {"type":"builder","owner":1,"pos":[7,7]},{"type":"serf","owner":1,"pos":[6,9]},{"type":"recruit","owner":1,"pos":[6,12]},
        {"type":"store","owner":2,"pos":[29,2]}])"));
    auto& m = mod(*sim);
    World& w = sim->world();
    Command b; b.player = 1; b.type = game::kCmdBuild; b.units = {findType(*sim, "builder", 1)}; b.param = m.rules().findType("woodcutter");
    b.point = {Real::fromInt(12), Real{}, Real::fromInt(7)};
    sim->submit(b);
    run(*sim, 2);
    Entity site = findType(*sim, "woodcutter", 1);
    CHECK(site.valid() && w.has<game::Construction>(site));
    CHECK(stockOf(*sim, 1, "gold") == Real::fromInt(90));               // coins paid at once, planks delivered
    CHECK(stockOf(*sim, 1, "planks") == Real::fromInt(10));
    run(*sim, 3);
    CHECK(w.has<game::Construction>(site));                              // no road yet: nothing delivered, no progress past 0
    sim->submit(connectCmd(*sim, {site}));
    run(*sim, 25);
    CHECK(countType(*sim, "woodcutter", 1) == 1);                         // built once the planks arrived
    CHECK(stockOf(*sim, 1, "planks") == Real::fromInt(8));
    // soldiers are made from a recruit plus a sword
    Entity br = findType(*sim, "barracks", 1);
    Command t; t.player = 1; t.type = game::kCmdTrain; t.units = {br}; t.param = m.rules().findType("soldier");
    sim->submit(t);
    sim->submit(t);                                                      // second one: no recruit left
    run(*sim, 2);
    CHECK(countType(*sim, "soldier", 1) == 1 && countType(*sim, "recruit", 1) == 0);
    CHECK(stockOf(*sim, 1, "sword") == Real::fromInt(1));
    // food: no food in the store -> the soldier starves
    Entity sol = findType(*sim, "soldier", 1);
    run(*sim, 5);
    CHECK(w.get<game::Unit>(sol).hp < Real::fromInt(100));
    m.addResource(*sim, 1, uint16_t(m.rules().findResource("food")), Real::fromInt(5));
    CHECK(stockOf(*sim, 1, "food") == Real::fromInt(5));
    run(*sim, 4);
    CHECK(stockOf(*sim, 1, "food") < Real::fromInt(5));                  // ate at the inn
}

// ------------------------------------------------------------------ Mushroom Wars 2 lanes

TEST(mech_lanes_generated_and_followed) {
    const char* rules = R"({
      "lanes": {"left": 2, "right": 1, "spacing": 0.4},
      "types": {
        "village": {"structure": {"footprint": [2, 2]}, "invulnerable": true, "garrison": {"max": 30, "unit": "shroom", "interval": 1}},
        "shroom": {"move": {"speed": 3}, "entersGarrison": true}
      }})";
    std::string rows;
    for (int y = 0; y < 16; ++y) {
        std::string r(32, '.');
        if (y >= 4 && y <= 11) for (int x = 15; x <= 16; ++x) r[size_t(x)] = '#';   // a rock between the villages
        rows += std::string(y ? "," : "") + "\"" + r + "\"";
    }
    std::string map = R"({"size":[32,16],"players":[{"name":"A","team":1},{"name":"B","team":2}],"terrain":{"rows":[)" + rows + R"(]},
        "entities":[{"type":"village","owner":1,"pos":[5,8],"garrison":20},{"type":"village","owner":0,"pos":[27,8],"garrison":0},{"type":"village","owner":2,"pos":[16,1],"garrison":5}]})";
    auto sim = makeSimJson(rules, map);
    auto& m = mod(*sim);
    auto& gs = m.state(*sim);
    World& w = sim->world();
    run(*sim, 0.1);
    CHECK(game::laneNetwork(std::as_const(w)).lanes.size() == 3 * 4);                                     // 3 pairs x (1 main + 2 left + 1 right)
    Entity a, b;
    w.each<game::Garrison, Owner, Transform>([&](Entity e, game::Garrison&, Owner& o, Transform& t) {
        if (o.player == 1) a = e;
        if (o.player == 0 && t.pos.x > Real::fromInt(20)) b = e;
    });
    auto lanes = m.lanesBetween(*sim, a, b);
    CHECK(lanes.size() == 4 && game::laneNetwork(std::as_const(w)).lanes[size_t(lanes[0])].offset == 0);
    bool clear = true, apart = false;
    for (int li : lanes) {
        const auto& L = game::laneNetwork(std::as_const(w)).lanes[size_t(li)];
        for (auto& p : L.points) {
            int cx = gs.grid.cellX(p.x), cy = gs.grid.cellY(p.z);
            if (cx >= 15 && cx <= 16 && cy >= 4 && cy <= 11) clear = false;  // never through the rock
        }
        if (L.offset != 0 && (L.points[L.points.size() / 2] - game::laneNetwork(std::as_const(w)).lanes[size_t(lanes[0])].points[game::laneNetwork(std::as_const(w)).lanes[size_t(lanes[0])].points.size() / 2]).xz().length() > Real::fromRatio(3, 10)) apart = true;
    }
    CHECK(clear && apart);
    Command c; c.player = 1; c.type = game::kCmdSend; c.units = {a}; c.target = b; c.param = 50;
    sim->submit(c);
    run(*sim, 1.5);
    std::vector<int> used(game::laneNetwork(std::as_const(w)).lanes.size(), 0);
    int walkers = 0;
    w.each<game::LaneWalker>([&](Entity, game::LaneWalker& lw) { used[size_t(lw.lane)]++; ++walkers; });
    int lanesUsed = 0;
    for (int li : lanes) if (used[size_t(li)]) ++lanesUsed;
    CHECK(walkers > 4 && lanesUsed == 4);                               // round-robin over all lanes
    run(*sim, 15);
    CHECK(w.get<Owner>(b).player == 1);                                  // arrived and captured the empty village
}

// ------------------------------------------------------------------ movement: bodies, surround, avoidance

TEST(mech_melee_surround_big_target) {
    const char* rules = R"({
      "victory": "noUnits",
      "types": {
        "grunt": {"move": {"speed": 3, "radius": 0.4}, "health": {"max": 100}, "weapons": [{"range": 0.5, "damage": 1, "cooldown": 0.5}]},
        "titan": {"move": {"speed": 0.01, "radius": 1.5, "mass": 50}, "health": {"max": 100000}}
      }})";
    std::string ents;
    for (int i = 0; i < 10; ++i) ents += std::string(",") + R"({"type":"grunt","owner":1,"pos":[)" + std::to_string(3 + (i / 3)) + "." + "5," + std::to_string(9 + (i % 3)) + R"(.5]})";
    auto play = [&](bool print) {
        auto sim = makeSimJson(rules, flatMap(32, 20, ",\"entities\":[{\"type\":\"titan\",\"owner\":2,\"pos\":[16,10]}" + ents + "]"));
        Command c; c.player = 1; c.type = game::kCmdAttack; c.target = findType(*sim, "titan", 2);
        sim->world().each<game::Unit, Owner>([&](Entity e, game::Unit&, Owner& o) { if (o.player == 1) c.units.push_back(e); });
        sim->submit(c);
        run(*sim, 6);
        std::vector<uint64_t> hitters;
        for (int i = 0; i < 40; ++i) {
            sim->step();
            for (auto& ev : sim->events())
                if (ev.type == game::kEvAttack && ev.player == 1 && std::find(hitters.begin(), hitters.end(), ev.a.packed()) == hitters.end()) hitters.push_back(ev.a.packed());
        }
        if (print) std::printf("    %zu of 10 attackers hitting\n", hitters.size());
        return std::pair{hitters.size(), sim->checksum()};
    };
    auto a = play(true), b = play(false);
    CHECK(a.first >= 6);                                        // they spread around instead of queueing
    CHECK(a == b);
}

TEST(mech_rvo_corridor_pass_through_idle_units) {
    const char* rules = R"({"victory": "noUnits", "types": {"walker": {"move": {"speed": 3, "radius": 0.4}, "health": {"max": 50}}}})";
    std::string map = R"({"size":[20,5],"players":[{"name":"A","team":1},{"name":"B","team":2}],"terrain":{"rows":["####################","....................","....................","....................","####################"]},
      "entities":[{"type":"walker","owner":1,"pos":[10.5,1.5]},{"type":"walker","owner":1,"pos":[10.5,2.5]},{"type":"walker","owner":1,"pos":[10.5,3.5]},
                  {"type":"walker","owner":1,"pos":[2.5,2.5]},{"type":"walker","owner":2,"pos":[19.5,3.5]}]})";
    auto play = [&]() {
        auto sim = makeSimJson(rules, map);
        Entity mover;
        sim->world().each<game::Unit, Owner, Transform>([&](Entity e, game::Unit&, Owner& o, Transform& t) { if (o.player == 1 && t.pos.x < Real::fromInt(5)) mover = e; });
        Command c; c.player = 1; c.type = game::kCmdMove; c.units = {mover}; c.point = {Real::fromRatio(35, 2), Real{}, Real::fromRatio(5, 2)};
        sim->submit(c);
        uint32_t arrived = 0;
        for (int i = 0; i < 20 * 15 && !arrived; ++i) {
            sim->step();
            if ((sim->world().get<Transform>(mover).pos - c.point).xz().length() < Real::fromRatio(6, 10)) arrived = sim->tick();
        }
        return std::pair{arrived, sim->checksum()};
    };
    auto a = play(), b = play();
    std::printf("    corridor: arrived at tick %u\n", a.first);
    CHECK(a.first > 0 && a.first < 20 * 10);                   // got through the three standing units within 10 s
    CHECK(a == b);
}

// ------------------------------------------------------------------ sample games: short bot matches are deterministic

TEST(sample_games_bot_matches_deterministic) {
    const char* games[][2] = {
        {"frostcrown", "maps/frozen_pass.json"}, {"starfall", "maps/twin_plateaus.json"}, {"ironfront", "maps/ore_valley.json"},
        {"ambersands", "maps/spice_basin.json"}, {"metaltide", "maps/twin_craters.json"}, {"fourages", "maps/highland.json"},
        {"holdtheline", "maps/crossroads.json"}, {"lastcolony", "maps/last_valley.json"}, {"clanlands", "maps/fjords.json"},
        {"flagsectors", "maps/sector_strip.json"}, {"laneclash", "maps/long_lane.json"}, {"underlord", "maps/two_keeps.json"},
        {"borderrush", "maps/five_lands.json"}, {"hearthhaul", "maps/green_dale.json"}, {"sporelanes", "maps/spore_field.json"},
        {"spellbunkers", "maps/rune_field.json"}};
    for (auto& g : games) {
        std::string dir = std::string(AIVERSE_TEMPLATES_DIR) + "/" + g[0];
        std::vector<Command> cmds;
        uint64_t a = botMatch(dir, g[1], 3, 20 * 60, &cmds), b = botMatch(dir, g[1], 3, 20 * 60);
        bool ok = a == b && !cmds.empty();
        if (!ok) std::printf("    %s: not deterministic or idle bots\n", g[0]);
        CHECK(ok);
    }
}

// ---------------- 2D games: tilesets, autotiling, tile terrain (2D-mode agent) ----------------
static const char* kTestTileset = R"({"name": "t", "atlas": "a.png", "tileSize": [16, 16], "columns": 8, "terrains": [
    {"id": "sand", "char": "s", "cell": ".", "tiles": [0, {"tile": 1, "weight": 0.5}]},
    {"id": "ore", "char": "o", "cell": ".", "field": {"resource": "ore", "density": 5}, "under": "sand", "tiles": [2], "autotile": {"type": "corner16", "first": 100}},
    {"id": "high", "char": "h", "cell": "R", "level": 1, "under": "sand", "autotile": {"type": "blob47", "first": 10}},
    {"id": "wall", "char": "w", "cell": "#", "autotile": {"type": "mask16", "first": 60}}]})";

TEST(tiles2d_tileset_and_autotile) {
    game::Tileset ts = game::loadTileset(Json::parse(kTestTileset));
    CHECK(ts.terrains.size() == 4 && ts.find("high") == 2 && ts.findChar('w') == 3);
    // canonical blob order: 47 shapes, isolated = 0, full = 46, corners without both edges don't count
    std::vector<int> seen;
    for (int m = 0; m < 256; ++m) { int i = game::blob47Index(m); if (std::find(seen.begin(), seen.end(), i) == seen.end()) seen.push_back(i); }
    CHECK(seen.size() == 47 && game::blob47Index(0) == 0 && game::blob47Index(255) == 46 && game::blob47Index(2) == 0);
    Json tiles = Json::parse(R"({"tileset": "x", "rows": ["sssss", "shhhs", "shhhs", "shhhs", "swwws"]})");
    game::TileLayer L = game::loadTileLayer(tiles, ts, 5, 5);
    game::CellTiles c = game::resolveCell(ts, L, 2, 2);          // interior of the plateau: full mask, no base tiles -> blob tile 46
    CHECK(c.top == 10 + 46 && c.under == -1);
    c = game::resolveCell(ts, L, 1, 1);                           // NW corner of the plateau: E, S, SE set
    CHECK(c.top == 10 + game::blob47Index(4 | 8 | 16) && (c.under == 0 || c.under == 1));
    c = game::resolveCell(ts, L, 1, 4);                           // wall row: E neighbour + map edge below (S counts as same)
    CHECK(c.top == 60 + (2 | 4));
    // deterministic variants
    CHECK(game::resolveCell(ts, L, 0, 0).top == game::resolveCell(ts, L, 0, 0).top);
    bool threw = false;
    try { game::loadTileset(Json::parse(R"({"atlas": "a.png", "terrains": [{"id": "a", "under": "zz", "tiles": [0]}]})")); } catch (const std::exception&) { threw = true; }
    CHECK(threw);
}

TEST(tiles2d_terrain_applied_to_map_idempotent) {
    game::Tileset ts = game::loadTileset(Json::parse(kTestTileset));
    Json map = Json::parse(R"({"size": [4, 2], "terrain": {"rows": ["....", "...."]},
        "fields": [{"resource": "ore", "rows": ["9999", "0000"]}],
        "tiles": {"tileset": "x", "rows": ["show", "ssss"]}})");
    game::applyTilesToMap(map, ts);
    CHECK(map["terrain"]["rows"][0].str() == ".R.#" && map["terrain"]["levels"][0].str() == "0100");
    std::string once = map.dump();
    game::applyTilesToMap(map, ts);
    CHECK(map.dump() == once);                                     // loading twice gives the same map
    // the tiles own their cells' fields: hand-painted digits there are cleared, others kept
    CHECK(map["fields"][0]["rows"][0].str() == "9909" && map["fields"][1]["rows"][0].str() == "0050");
    Json old = Json::parse(R"({"size": [4, 2], "terrain": {"rows": ["....", "~~~~"]}})");
    std::string before = old.dump();
    game::applyTilesToMap(old, ts);
    CHECK(old.dump() == before);                                   // maps without tiles are untouched
}

TEST(tiles2d_sample_games_deterministic) {
    for (const char* g : {"tiles2d", "km2d"}) {
        std::string dir = std::string(AIVERSE_TEMPLATES_DIR) + "/" + g;
        Json manifest = Json::parseFile(dir + "/game.json");
        auto run = [&] {
            Json map = Json::parseFile(dir + "/" + manifest["maps"][size_t(0)].getStr("file"));
            std::string err;
            bool ok = game::applyTilesToMap(map, [&](const std::string& p, std::string& out) {
                std::ifstream f(dir + "/" + p, std::ios::binary);
                if (!f) return false;
                out.assign(std::istreambuf_iterator<char>(f), {});
                return true;
            }, &err);
            CHECK(ok);
            SimConfig cfg; cfg.seed = 5;
            Simulation sim(cfg, std::make_unique<game::GameCore>());
            sim.setup(Json::parseFile(dir + "/rules.json"), map);
            std::vector<game::ComputerPlayer> bots;
            for (auto& p : sim.players()) bots.emplace_back(p.slot, 5);
            for (int i = 0; i < 20 * 120; ++i) { for (auto& b : bots) b.update(sim); sim.step(); }
            return sim.checksum();
        };
        uint64_t a = run(), b = run();
        CHECK(a == b);
    }
}

// ---------------- runner ----------------
int g_failed = 0, g_checks = 0;

TestList& testRegistry(int part) {
    static TestList parts[kTestParts];
    if (part < 0 || part >= kTestParts) { std::fprintf(stderr, "aiverse_tests: bad AIVERSE_TEST_PART %d\n", part); std::abort(); }
    return parts[part];
}

int main(int argc, char** argv) {
    // Diagnostic-only crash localization. CTest captures and buffers stdout,
    // so the last visible [ OK ] line can precede the actual crashing case
    // by many tests. Stderr is explicitly flushed before EACH invocation.
    // No output/timing overhead unless AIVERSE_TEST_TRACE=1.
    const char* traceEnv = std::getenv("AIVERSE_TEST_TRACE");
    const bool trace = traceEnv && std::string(traceEnv) == "1";
    for (int part = 0; part < kTestParts; ++part) for (auto& [name, fn] : testRegistry(part)) {   // parts in order
        if (argc > 1 && std::string(name).find(argv[1]) == std::string::npos) continue;   // aiverse_tests [name filter]
        if (trace) {
            std::fprintf(stderr, "[ RUN ] %s\n", name);
            std::fflush(stderr);
        }
        int before = g_failed;
        try { fn(); }
        catch(const std::exception& error) {
            ++g_failed;
            std::fprintf(stderr,"[EXCEPTION] %s: %s\n",name,error.what());
        }
        catch(...) {
            ++g_failed;
            std::fprintf(stderr,"[EXCEPTION] %s: unknown exception\n",name);
        }
        if (trace) {
            std::fprintf(stderr, "[ DONE ] %s (%s)\n", name,
                         g_failed == before ? "OK" : "FAIL");
            std::fflush(stderr);
        }
        std::printf("%s %s\n", g_failed == before ? "[ OK ]" : "[FAIL]", name);
        std::fflush(stdout);
    }
    std::printf("\n%d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
