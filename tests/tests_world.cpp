#include "tests/NumericCheck.h"
// aiverse_tests part 4: planets, fidelity mechanics, HPA*, flow fields, crowds, mech / SC2 / field
// operations, post-processing data, toolchains, Lua scripting, terrain detail, UI Lua and the UI
// meta layer (registered after part 3, see tests/UnitTests.h).
#define AIVERSE_TEST_PART 4
#include "UnitTests.h"
#include "engine/ui/UiLua.h"
#include "engine/game/Campaign.h"
#include "engine/game/ScriptIeee.h"
#include "engine/game/Tiles.h"
#include "engine/spatial/CubeSphere.h"
#include "tools/atlas/AtlasBuild.h"
#include "engine/pack/FileCopy.h"
#include "engine/fx/ParticleSystem.h"
#include "engine/view/game/GameTerrainSurface.h"
#include "engine/view/game/GameLights.h"
#include "engine/view/game/GameOverlayData.h"
#include "engine/view/game/GameView.h"
#include "engine/game/gen/MapGen.h"
#include "engine/game/ComputerPlayerTerrain.h"
#include "engine/view/game/GameOverlays.h"
using namespace aiverse::render;   // as from this point of the former single tests.cpp
#include "UnitTestsAudio.h"
#include "UnitTestsAtlas.h"
#include "UnitTestsFx.h"
#include "UnitTestsRaid.h"


// ---------------- Planets: surface, world block, orbit layer, transit ----------------

TEST(planet_surface_offsets_and_hash_buckets) {
    using namespace aiverse::game;
    spatial::CubeSphere s(12);
    // offsets inside a face are exact; across seams they agree with neighbour steps
    int bad = 0;
    for (int id = 0; id < s.cellCount(); ++id) {
        for (int k = 0; k < 4; ++k) {
            static const int d[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
            if (s.offset(id, d[k][0], d[k][1]) != s.neighbor(id, d[k][0], d[k][1])) ++bad;
        }
        // a 2-step walk ends near (2 cells) the start, never on itself
        for (int dx = -2; dx <= 2; ++dx) {
            const int o = s.offset(id, dx, 0);
            if (o < 0) continue;
            const Real arc = spatial::sphereArcTurns(s.cellCenterDir(id), s.cellCenterDir(o));
            if ((dx != 0 && o == id) || arc > Real::fromRatio(3 * (dx < 0 ? -dx : dx) + 1, 4 * 12 * 2)) ++bad;
        }
    }
    CHECK(bad == 0);
    Surface S;
    BodyDef b; b.id = "p"; b.radius = Real::fromInt(20); b.faceSize = 12;
    S.bodies = {b};
    S.build();
    CHECK(S.W == 12 && S.H == 72 && S.bucketCount() == 6 * 3 * 3);
    // every cell centre maps back to its cell, and lies on body 0 at radius
    int bad2 = 0;
    for (int c = 0; c < S.W * S.H; ++c) {
        const Vec3 p = S.cellCenter(c);
        if (S.cellAt(p) != c || S.bodyAt(p) != 0 || fxAbs(S.altitude(p)) > Real::fromRatio(1, 100)) ++bad2;
        std::vector<int32_t> near;
        S.bucketsAround(p, Real::fromInt(3), near);
        if (std::find(near.begin(), near.end(), S.bucketOf(p)) == near.end()) ++bad2;
    }
    CHECK(bad2 == 0);
    // ground distance is the chord, symmetric
    const Vec3 a = S.cellCenter(S.gridCell(0, 4, 6, 6)), c = S.cellCenter(S.gridCell(0, 5, 6, 6));
    CHECK(S.groundDist(a, c) == S.groundDist(c, a) && S.groundDist(a, c) > Real::fromInt(39));
    CHECK(!Surface::onSphere(Vec3{Real::fromInt(2048), Real{}, Real::fromInt(2048)}) && Surface::onSphere(a));
}

TEST(spatium_gamecore_ordered_bucket_adapters) {
    using namespace aiverse::game;
    SpatialHash hash;
    hash.reset(128,96,4);
    std::vector<std::vector<Entity>> expected(size_t(hash.w*hash.h));
    for(uint32_t i=0;i<257;++i){
        Vec3 p{Real::fromRatio(int64_t(i%43)*7-50,3),Real{},
               Real::fromRatio(int64_t(i%31)*13-55,2)};
        Entity e{i%19,1+i/19};
        hash.insert(e,p);
        const int x=std::clamp(int(p.x.floorInt())/hash.cell,0,hash.w-1);
        const int y=std::clamp(int(p.z.floorInt())/hash.cell,0,hash.h-1);
        expected[size_t(y*hash.w+x)].push_back(e);
    }
    CHECK(hash.buckets==expected);
    for(int q=-20;q<150;++q){
        const Vec3 p{Real::fromRatio(q*3-1,3),Real{},Real::fromRatio(q-20,2)};
        for(int radius:{0,1,7,150}){
            const auto r=Real::fromInt(radius);
            const int rr=int((q16(r)>>kQ16FracBits)/hash.cell)+1;
            const int cx=int(p.x.floorInt())/hash.cell,cy=int(p.z.floorInt())/hash.cell;
            std::vector<Entity> old,actual;
            for(int y=std::max(0,cy-rr);y<=std::min(hash.h-1,cy+rr);++y)
                for(int x=std::max(0,cx-rr);x<=std::min(hash.w-1,cx+rr);++x)
                    for(Entity e:expected[size_t(y*hash.w+x)])old.push_back(e);
            hash.query(p,r,[&](Entity e){actual.push_back(e);});
            CHECK(actual==old);
        }
    }
    auto surface=std::make_shared<Surface>();
    BodyDef b;b.id="p";b.radius=Real::fromInt(20);b.faceSize=12;
    surface->bodies={b};surface->build();
    hash.surf=surface;
    hash.reset(128,96,4);
    expected.assign(size_t(surface->bucketCount()),{});
    for(int i=0;i<surface->W*surface->H;++i){
        const Vec3 p=surface->cellCenter(i);
        const Entity e{uint32_t(i),1};
        hash.insert(e,p);
        expected[size_t(surface->bucketOf(p))].push_back(e);
    }
    CHECK(hash.buckets==expected);
    for(int i=0;i<surface->W*surface->H;++i){
        const Vec3 p=surface->cellCenter(i);
        for(int radius:{0,3,40}){
            const auto r=Real::fromInt(radius);
            std::vector<int32_t> near;
            surface->bucketsAround(p,r,near);
            std::vector<Entity> old,actual;
            for(int32_t n:near)for(Entity e:expected[size_t(n)])old.push_back(e);
            hash.query(p,r,[&](Entity e){actual.push_back(e);});
            CHECK(actual==old);
        }
    }
    const auto copy=hash;
    hash.reset(128,96,4);
    CHECK(copy.buckets==expected&&hash.used.empty());
    for(const auto& bucket:hash.buckets)CHECK(bucket.empty());
}

TEST(planet_world_loads_and_paths_cross_seams) {
    auto sim = makeSim(kPlanets, "maps/two_worlds.json", 1);
    auto& m = mod(*sim);
    const game::Surface* S = m.surface(*sim);
    CHECK(S != nullptr);
    if (!S) return;
    CHECK(S->bodies.size() == 3 && S->findBody("terra") == 1 && S->startBody == 1);
    CHECK(S->bodies[1].hasSurface() && !S->bodies[0].hasSurface());
    // commanders on opposite faces of terra
    Entity c1 = findType(*sim, "commander", 1), c2 = findType(*sim, "commander", 2);
    CHECK(c1.valid() && c2.valid());
    const Vec3 p1 = sim->world().get<Transform>(c1).pos, p2 = sim->world().get<Transform>(c2).pos;
    CHECK(m.bodyOf(*sim, p1) == 1 && m.bodyOf(*sim, p2) == 1);
    // ground path from one pole to the other: crosses at least two face seams, every step a neighbour
    auto& g = m.state(*sim).grid;
    std::vector<Vec3> path;
    CHECK(g.findPath(p1, p2, game::kLayerGround, path, 400000));
    CHECK(path.size() >= 2);
    if (!path.empty()) CHECK(path.back() == p2);
    // the route (waypoints joined by great-circle chords) visits at least one face besides the two poles
    std::vector<int> faces;
    Vec3 prev = p1;
    for (auto& p : path) {
        for (int k = 1; k <= 16; ++k) {
            int b, f, x, y;
            S->cellFace(S->cellAt(prev + (p - prev) * Real::fromRatio(k, 16)), b, f, x, y);
            if (std::find(faces.begin(), faces.end(), f) == faces.end()) faces.push_back(f);
        }
        prev = p;
    }
    CHECK(faces.size() >= 3);
    // a move order gets the commander around the planet
    Command mv; mv.player = 1; mv.type = game::kCmdMove; mv.units = {c1}; mv.point = S->cellCenter(S->gridCell(1, 0, 12, 12));
    sim->submit(mv);
    const Real before = S->groundDist(sim->world().get<Transform>(c1).pos, mv.point);
    for (int i = 0; i < 20 * 15; ++i) sim->step();
    const Vec3 now = sim->world().get<Transform>(c1).pos;
    CHECK(S->groundDist(now, mv.point) < before - Real::fromInt(10));
    CHECK(fxAbs(S->altitude(now) - S->heightAt(now)) < Real::fromRatio(1, 20));   // stays on the surface
    // body orbits: terra moves around the sun, luna around terra, positions are Fixed and periodic
    const Vec3 t0 = m.bodyWorldPosition(*sim, 1, 0), t1 = m.bodyWorldPosition(*sim, 1, 20 * 1200);
    CHECK(fxAbs((t0 - t1).length()) < Real::fromRatio(1, 2));
    CHECK(fxAbs((m.bodyWorldPosition(*sim, 2, 777) - m.bodyWorldPosition(*sim, 1, 777)).length() - Real::fromInt(60)) < Real::fromRatio(1, 4));
    // vision: own commander's cell is visible, the enemy pole is not
    int b, f, x, y;
    S->cellFace(S->cellAt(now), b, f, x, y);
    CHECK(m.cellVision(*sim, 1, b, f, x, y) == 2);
    S->cellFace(S->cellAt(p2), b, f, x, y);
    CHECK(m.cellVision(*sim, 1, b, f, x, y) == 0);
}

TEST(planet_orbit_units_and_transit) {
    auto sim = makeSim(kPlanets, "maps/two_worlds.json", 2);
    auto& m = mod(*sim);
    const game::Surface* S = m.surface(*sim);
    if (!S) { CHECK(false); return; }
    const int gun = m.rules().findType("gunship");
    CHECK(gun >= 0 && (m.rules().types[size_t(gun)].layer & game::kLayerOrbit));
    Entity c1 = findType(*sim, "commander", 1);
    const Vec3 home = sim->world().get<Transform>(c1).pos;
    Entity g1 = m.spawn(*sim, uint16_t(gun), 1, home);
    const Vec3 gp = sim->world().get<Transform>(g1).pos;
    CHECK(fxAbs((gp - game::Surface::anchor(1)).length() - S->bodies[1].shellRadius()) < Real::fromRatio(1, 50));   // on the shell
    // can't transit to its own body or a star; can to luna
    CHECK(!m.canTransit(*sim, g1, 1) && !m.canTransit(*sim, g1, 0) && m.canTransit(*sim, g1, 2));
    Command t; t.player = 1; t.type = game::kCmdTransit; t.units = {g1}; t.param = 2;
    sim->submit(t);
    for (int i = 0; i < 3; ++i) sim->step();   // input delay
    CHECK(sim->world().has<game::Transit>(g1));
    const auto tx = sim->world().get<game::Transit>(g1);
    CHECK(tx.arrive > tx.depart && (sim->world().get<game::Unit>(g1).flags & game::kUnitInTransit));
    // halfway: the world position lies between the two shell points
    const Vec3 mid = m.worldPosition(*sim, g1, (tx.depart + tx.arrive) / 2);
    CHECK(fxAbs((mid - (tx.fromWorld + tx.toWorld) * Real::fromRatio(1, 2)).length()) < Real::fromInt(3));   // within a tick of travel
    while (sim->tick() <= tx.arrive) sim->step();
    CHECK(!sim->world().has<game::Transit>(g1));
    const Vec3 arr = sim->world().get<Transform>(g1).pos;
    CHECK(m.bodyOf(*sim, arr) == 2);
    CHECK(fxAbs((arr - game::Surface::anchor(2)).length() - S->bodies[2].shellRadius()) < Real::fromRatio(1, 50));
    // an orbit unit sees the surface below it
    int b, f, x, y;
    S->cellFace(S->cellAt(arr), b, f, x, y);
    for (int i = 0; i < 6; ++i) sim->step();
    CHECK(m.cellVision(*sim, 1, b, f, x, y) == 2);
    // ground weapons without "orbit" can't hit it, the defender's can
    const auto& peewee = m.rules().types[size_t(m.rules().findType("peewee"))];
    const auto& defender = m.rules().types[size_t(m.rules().findType("defender"))];
    CHECK(!game::layerHit(peewee.weapons[0].targets, m.rules().types[size_t(gun)].layer));
    CHECK(game::layerHit(defender.weapons[0].targets, m.rules().types[size_t(gun)].layer));
}

TEST(planet_matches_deterministic_and_replay) {
    auto run = [](uint64_t seed, std::vector<Command>* rec, const std::vector<Command>* play) {
        auto sim = makeSim(kPlanets, "maps/two_worlds.json", seed);
        game::ComputerPlayer a(1, seed), b(2, seed);
        if (play) for (const Command& c : *play) sim->submit(c);   // recorded with their execution ticks
        for (int t = 0; t < 20 * 90; ++t) {
            if (!play) { a.update(*sim); b.update(*sim); }
            sim->step();
        }
        if (rec) *rec = sim->executedCommands();
        return sim->checksum();
    };
    std::vector<Command> cmds;
    const uint64_t c1 = run(3, &cmds, nullptr), c2 = run(3, nullptr, nullptr);
    CHECK(c1 == c2);
    CHECK(!cmds.empty());
    CHECK(run(3, nullptr, &cmds) == c1);   // replaying the recorded commands gives the same state
}

#ifdef AIVERSE_TESTS_EDITOR_CORE
#include "apps/editor/core/MapDoc.h"
TEST(planet_mapdoc_round_trip_and_validate) {
    editor::MapDoc doc;
    std::string err;
    CHECK(doc.load(kPlanets + "/maps/two_worlds.json", &err));
    CHECK(doc.data.planet() && doc.data.bodies.size() == 3);
    const Json orig = Json::parseFile(kPlanets + "/maps/two_worlds.json");
    const Json back = doc.toJson();
    CHECK(back["world"]["bodies"][size_t(1)]["terrain"]["corners"] == orig["world"]["bodies"][size_t(1)]["terrain"]["corners"]);
    CHECK(back["entities"][size_t(0)]["at"] == orig["entities"][size_t(0)]["at"]);
    CHECK(back["players"][size_t(0)]["start"] == orig["players"][size_t(0)]["start"]);
    CHECK(!back.has("size") && !back.has("terrain"));
    const Json rulesJson = Json::parseFile(kPlanets + "/rules.json");
    const game::Rules rules = game::loadRules(rulesJson);
    auto issues = doc.validate(rules, rulesJson);
    int errors = 0;
    for (auto& i : issues) if (i.error) { ++errors; std::printf("    issue: %s\n", i.text.c_str()); }
    CHECK(errors == 0);
    // a seam mismatch is reported, a bad position is an error
    doc.data.bodies[1].corners[0] += 5;
    doc.data.entities[0].at.set("face", Json::number(int64_t(9)));
    issues = doc.validate(rules, rulesJson);
    bool seam = false, pos = false;
    for (auto& i : issues) { seam |= !i.error && i.text.find("швах") != std::string::npos; pos |= i.error && i.text.find("0..5") != std::string::npos; }
    CHECK(seam && pos);
}
#endif
// ------------------------------------------------------------------ fidelity mechanics (Originals.cpp)


TEST(orig_crush_infantry_and_spice_bloom) {
    const char* rules = R"({"victory": "noUnits",
      "resources": {"spice": {"field": true, "regrow": 0, "cellMax": 100}},
      "types": {
        "tank": {"tags": ["vehicle"], "move": {"speed": 4, "radius": 0.5}, "health": {"max": 300}, "crush": {"tags": ["infantry", "bloom"]}},
        "soldier": {"tags": ["infantry"], "move": {"speed": 1, "radius": 0.25}, "health": {"max": 40}},
        "bloom": {"tags": ["bloom"], "health": {"max": 1}, "countsForVictory": false, "deathField": {"resource": "spice", "radius": 3, "amount": 100}}
      }})";
    auto sim = makeSimJson(rules, flatMap(32, 16, ""));
    auto& gs = mod(*sim).state(*sim);
    Entity tank = spawnAt(*sim, "tank", 1, 4, 8);
    Entity foe = spawnAt(*sim, "soldier", 2, 10, 8);
    Entity friendly = spawnAt(*sim, "soldier", 1, 14, 8.6);
    spawnAt(*sim, "bloom", 0, 20, 8);
    Command c; c.player = 1; c.type = game::kCmdMove; c.units = {tank}; c.point = {Real::fromInt(26), Real{}, Real::fromInt(8)};
    sim->submit(c);
    run(*sim, 8);
    CHECK(!sim->world().alive(foe));                       // run over
    CHECK(sim->world().alive(friendly));                   // own infantry is safe
    CHECK(countType(*sim, "bloom", 0) == 0);               // the bloom burst...
    CHECK(gs.grid.fieldAmt[size_t(gs.grid.index(20, 8))] > Real::fromInt(50));   // ...into a spice field
    Real before = gs.grid.fieldAmt[size_t(gs.grid.index(21, 8))];
    run(*sim, 5);
    CHECK(gs.grid.fieldAmt[size_t(gs.grid.index(21, 8))] == before);                // no regrowth
}

TEST(orig_sandworm_eats_submerges_and_resurfaces) {
    const char* rules = R"({"victory": "noStructures",
      "types": {
        "hq": {"structure": {"footprint": [2, 2]}, "health": {"max": 1000}},
        "worm": {"move": {"speed": 3, "radius": 0.6, "layer": "sand"}, "health": {"max": 3000}, "sight": 10,
                 "weapons": [{"range": 1.2, "damage": 2000, "cooldown": 1}], "neutral": {"wander": true, "wanderRadius": 5, "leash": 30, "eats": 2, "resurface": 5},
                 "countsForVictory": false},
        "quad": {"move": {"speed": 0.5, "radius": 0.4}, "health": {"max": 130}}
      }})";
    auto sim = makeSimJson(rules, flatMap(32, 16, R"(,"entities":[{"type":"hq","owner":1,"pos":[2,2]},{"type":"hq","owner":2,"pos":[29,13]},{"type":"worm","owner":-1,"pos":[16,8]}])"));
    spawnAt(*sim, "quad", 1, 18, 8);
    spawnAt(*sim, "quad", 2, 14, 8);
    spawnAt(*sim, "quad", 1, 16, 10);
    run(*sim, 6);
    CHECK(countType(*sim, "quad", 1) + countType(*sim, "quad", 2) == 1);   // two eaten
    CHECK(countType(*sim, "worm", game::kHostileNeutral) == 0);            // full: dived
    CHECK(game::resurfaceQueue(std::as_const(sim->world())).resurface.size() == 1);
    run(*sim, 6);
    CHECK(countType(*sim, "worm", game::kHostileNeutral) == 1);            // back somewhere on the sand
}

TEST(orig_armor_models_bonus_and_shields) {
    const char* rules = R"({"victory": "noUnits", "armor": {"model": "percent", "perPoint": 0.06},
      "types": {
        "dummy": {"tags": ["cavalry"], "health": {"max": 1000, "armor": 5}},
        "shielded": {"health": {"max": 100, "shields": 50, "shieldRegen": 50, "shieldDelay": 1}},
        "spear": {"weapons": [{"damage": 10, "bonus": {"cavalry": 15}}]}
      }})";
    auto sim = makeSimJson(rules, flatMap(16, 16, ""));
    auto& m = mod(*sim);
    Entity d = spawnAt(*sim, "dummy", 2, 4, 4);
    m.dealDamage(*sim, d, Real::fromInt(100), 0, kNullEntity, 1);
    Real hp = sim->world().get<game::Unit>(d).hp;
    CHECK(hp > Real::fromInt(922) && hp < Real::fromInt(925));            // 100 * (1 - 0.3 / 1.3) = 76.9 taken
    const game::WeaponDef& wd = m.rules().types[size_t(m.rules().findType("spear"))].weapons[0];
    m.dealDamage(*sim, d, Real::fromInt(10), 0, kNullEntity, 1, &wd);       // +15 vs cavalry
    Real hp2 = sim->world().get<game::Unit>(d).hp;
    CHECK(hp - hp2 > Real::fromInt(19) && hp - hp2 < Real::fromInt(20));   // 25 * 0.769
    Entity s = spawnAt(*sim, "shielded", 2, 8, 8);
    m.dealDamage(*sim, s, Real::fromInt(30), 0, kNullEntity, 1);
    CHECK(sim->world().get<game::Unit>(s).hp == Real::fromInt(100));        // soaked by the shield
    m.dealDamage(*sim, s, Real::fromInt(30), 0, kNullEntity, 1);
    CHECK(sim->world().get<game::Unit>(s).hp < Real::fromInt(100));
    run(*sim, 3);
    CHECK(sim->world().get<game::Shield>(s).value == Real::fromInt(50));    // regenerated after the pause
}

TEST(orig_hero_skills_limit_free_first_and_revive) {
    const char* rules = R"({"victory": "noStructures",
      "resources": {"gold": {"start": 2000}},
      "heroes": {"skills": true, "max": 2, "freeFirst": true, "tiers": ["hall", "keep"], "revive": {"costShare": 0.5, "perLevel": 0.1}},
      "types": {
        "hall": {"structure": {"footprint": [2, 2]}, "health": {"max": 1000}, "upgrades": ["keep"]},
        "keep": {"structure": {"footprint": [2, 2]}, "health": {"max": 1200}, "cost": {"gold": 100, "time": 1}},
        "altar": {"structure": {"footprint": [2, 2]}, "health": {"max": 1000}, "produces": ["bm", "fs"]},
        "bm": {"hero": {"levels": [10, 20, 30]}, "move": {"speed": 2}, "health": {"max": 500}, "energy": {"max": 100, "start": 100},
               "cost": {"gold": 400, "time": 1, "supply": 0},
               "abilities": [{"id": "whirl", "target": "none", "cooldown": 1, "energy": 1, "effects": [{"type": "damage", "amount": 1, "radius": 1}]},
                             {"id": "ult", "target": "none", "cooldown": 1, "energy": 1, "learnAt": [6], "effects": [{"type": "damage", "amount": 1, "radius": 1}]}]},
        "fs": {"hero": {"levels": [10]}, "move": {"speed": 2}, "health": {"max": 400}, "cost": {"gold": 400, "time": 1}}
      }})";
    auto sim = makeSimJson(rules, flatMap(16, 16, R"(,"entities":[{"type":"hall","owner":1,"pos":[3,3]},{"type":"altar","owner":1,"pos":[8,3]},{"type":"hall","owner":2,"pos":[13,13]}])"));
    auto& m = mod(*sim);
    auto& eco = sideEconomy(sim->world(), 1);
    Entity altar = findType(*sim, "altar", 1);
    Command t; t.player = 1; t.type = game::kCmdTrain; t.units = {altar}; t.param = m.rules().findType("bm");
    sim->submit(t);
    run(*sim, 2);
    Entity bm = findType(*sim, "bm", 1);
    CHECK(bm.valid() && stockOf(*sim, 1, "gold") == Real::fromInt(2000));   // the first hero is free
    CHECK(sim->world().get<game::Hero>(bm).points == 1);
    CHECK(!m.canCast(*sim, bm, 0));                                          // not learned yet
    CHECK(!m.canTrain(*sim, 1, uint16_t(m.rules().findType("fs"))));         // second hero needs the keep
    Command l; l.player = 1; l.type = game::kCmdLearn; l.units = {bm}; l.param = 1;   // ultimate: level 6 only
    sim->submit(l);
    run(*sim, 0.2);
    CHECK(sim->world().get<game::Hero>(bm).skill[1] == 0);
    l.param = 0; sim->submit(l);
    run(*sim, 0.2);
    CHECK(sim->world().get<game::Hero>(bm).skill[0] == 1 && m.canCast(*sim, bm, 0));
    m.addHeroXp(*sim, bm, Real::fromInt(25), 1);                            // level 3: two more points
    CHECK(sim->world().get<game::Hero>(bm).points == 2);
    sim->world().get<game::Unit>(bm).hp = Real{};
    run(*sim, 0.2);
    CHECK(eco.deadHeroes.size() == 1 && eco.deadHeroes[0].level == 3);
    auto cost = m.trainCost(*sim, 1, uint16_t(m.rules().findType("bm")));
    CHECK(cost.size() == 1 && cost[0].value > Real::fromInt(279) && cost[0].value < Real::fromInt(281));   // 400 * (0.5 + 0.1 * 2)
    sim->submit(t);
    run(*sim, 2);
    bm = findType(*sim, "bm", 1);
    CHECK(bm.valid() && sim->world().get<game::Hero>(bm).level == 3 && sim->world().get<game::Hero>(bm).skill[0] == 1);
    CHECK(stockOf(*sim, 1, "gold") > Real::fromInt(1719) && stockOf(*sim, 1, "gold") < Real::fromInt(1721));
}

TEST(orig_gatherer_limit_and_upkeep_per_resource) {
    const char* rules = R"({"victory": "noStructures",
      "resources": {"gold": {}, "wood": {}},
      "upkeep": [{"supply": 2, "gatherMult": 0.5, "resources": ["gold"]}],
      "types": {
        "hall": {"structure": {"footprint": [2, 2]}, "health": {"max": 1000}, "dropoff": ["gold", "wood"], "supply": 10},
        "mine": {"structure": {"footprint": [2, 2]}, "invulnerable": true, "resourceNode": {"resource": "gold", "amount": 10000, "maxGatherers": 1}},
        "peon": {"move": {"speed": 3, "radius": 0.3}, "health": {"max": 50}, "cost": {"supply": 1}, "gather": {"gold": {"carry": 10, "time": 2}}}
      }})";
    auto sim = makeSimJson(rules, flatMap(24, 12, R"(,"entities":[{"type":"hall","owner":1,"pos":[3,6]},{"type":"mine","owner":0,"pos":[8,6]},{"type":"hall","owner":2,"pos":[21,6]}])"));
    auto& m = mod(*sim);
    Entity a = spawnAt(*sim, "peon", 1, 6, 5), b = spawnAt(*sim, "peon", 1, 6, 7);
    Entity mine = findType(*sim, "mine", 0);
    Command g; g.player = 1; g.type = game::kCmdGather; g.units = {a, b}; g.target = mine;
    sim->submit(g);
    int maxAt = 0;
    for (int i = 0; i < 20 * 20; ++i) { sim->step(); maxAt = std::max(maxAt, m.gatherersAt(*sim, mine)); }
    CHECK(maxAt == 1);
    CHECK(m.gatherMultFor(*sim, 1, m.rules().findResource("gold")) == Real::fromRatio(1, 2));   // 2 supply used
    CHECK(m.gatherMultFor(*sim, 1, m.rules().findResource("wood")) == Real::fromInt(1));
}

TEST(orig_power_field_placement_and_switch_off) {
    const char* rules = R"({"victory": "noStructures",
      "types": {
        "pylon": {"structure": {"footprint": [2, 2]}, "health": {"max": 200}, "powerField": {"radius": 6}},
        "gate": {"structure": {"footprint": [2, 2], "needsField": 0}, "health": {"max": 500}, "produces": ["zealot"]},
        "zealot": {"move": {"speed": 2}, "health": {"max": 100}, "cost": {"time": 1}}
      }})";
    auto sim = makeSimJson(rules, flatMap(32, 16, R"(,"entities":[{"type":"pylon","owner":1,"pos":[5,8]},{"type":"gate","owner":1,"pos":[9,8]},{"type":"pylon","owner":2,"pos":[28,8]}])"));
    auto& m = mod(*sim);
    uint16_t gt = uint16_t(m.rules().findType("gate"));
    CHECK(m.canPlace(*sim, 1, gt, {Real::fromInt(7), Real{}, Real::fromInt(12)}));
    CHECK(!m.canPlace(*sim, 1, gt, {Real::fromInt(20), Real{}, Real::fromInt(8)}));
    run(*sim, 0.2);
    Entity gate = findType(*sim, "gate", 1);
    CHECK(!(sim->world().get<game::Unit>(gate).flags & game::kUnitDisabled));
    sim->world().get<game::Unit>(findType(*sim, "pylon", 1)).hp = Real{};
    run(*sim, 0.2);
    CHECK(sim->world().get<game::Unit>(gate).flags & game::kUnitDisabled);
}

TEST(orig_crews_snipers_and_empty_vehicles) {
    const char* rules = R"({"victory": "noStructures",
      "types": {
        "fort": {"structure": {"footprint": [2, 2]}, "health": {"max": 1000}},
        "jeep": {"move": {"speed": 0.1, "radius": 0.5}, "health": {"max": 200}, "crew": "robot"},
        "sniper": {"move": {"speed": 2}, "health": {"max": 50}, "weapons": [{"range": 8, "damage": 1, "cooldown": 0.5, "killsCrew": 1}]},
        "robot": {"move": {"speed": 3, "radius": 0.3}, "health": {"max": 70}, "crews": true}
      }})";
    auto sim = makeSimJson(rules, flatMap(32, 16, R"(,"entities":[{"type":"fort","owner":1,"pos":[2,2]},{"type":"fort","owner":2,"pos":[29,13]}])"));
    auto& m = mod(*sim);
    Entity jeep = spawnAt(*sim, "jeep", 2, 12, 8);
    Entity sniper = spawnAt(*sim, "sniper", 1, 6, 8);
    run(*sim, 1.5);
    CHECK(sim->world().get<Owner>(jeep).player == 0);                     // driver shot, vehicle empty
    sim->world().get<game::Unit>(sniper).hp = Real{};
    Entity robot = spawnAt(*sim, "robot", 1, 9, 8);
    Command c; c.player = 1; c.type = game::kCmdSmart; c.units = {robot}; c.target = jeep;
    sim->submit(c);
    run(*sim, 3);
    CHECK(sim->world().get<Owner>(jeep).player == 1 && !sim->world().alive(robot));
    (void)m;
}

TEST(orig_infection_and_death_payload) {
    const char* rules = R"({"victory": "noStructures",
      "types": {
        "hq": {"structure": {"footprint": [2, 2]}, "health": {"max": 1000}},
        "walker": {"tags": ["infected"], "move": {"speed": 2, "radius": 0.3}, "health": {"max": 60}, "weapons": [{"range": 0.5, "damage": 100, "cooldown": 1}]},
        "colonist": {"move": {"speed": 0.01, "radius": 0.3}, "health": {"max": 30}, "infect": {"by": ["infected"], "spawn": "walker", "count": 1}},
        "bomb": {"health": {"max": 10}, "onDeath": [{"type": "damage", "amount": 500, "radius": 3, "affects": "any"}]}
      }})";
    auto sim = makeSimJson(rules, flatMap(32, 16, R"(,"entities":[{"type":"hq","owner":1,"pos":[2,2]},{"type":"hq","owner":2,"pos":[29,13]}])"));
    spawnAt(*sim, "walker", 2, 10, 8);
    spawnAt(*sim, "colonist", 1, 11, 8);
    run(*sim, 2);
    CHECK(countType(*sim, "colonist", 1) == 0 && countType(*sim, "walker", 2) == 2);   // the victim rose
    Entity bomb = spawnAt(*sim, "bomb", 1, 20, 4);
    Entity near = spawnAt(*sim, "colonist", 1, 21, 4);
    sim->world().get<game::Unit>(bomb).hp = Real{};
    run(*sim, 0.2);
    CHECK(!sim->world().alive(near));
}

TEST(orig_garrison_upgrades_capture_level_keep_and_forges) {
    const char* rules = R"({"victory": "noEntities",
      "types": {
        "shroom": {"move": {"speed": 3, "radius": 0.15}, "health": {"max": 1}, "entersGarrison": true},
        "v1": {"structure": {"footprint": [2, 2]}, "invulnerable": true, "level": 1, "garrison": {"max": 20, "unit": "shroom", "interval": 100, "keep": 1}, "upgrades": ["v2"]},
        "v2": {"structure": {"footprint": [2, 2]}, "invulnerable": true, "level": 2, "garrison": {"max": 30, "unit": "shroom", "interval": 100, "onCapture": "v1", "keep": 1},
               "cost": {"garrison": 10, "time": 0.5}},
        "forge": {"structure": {"footprint": [2, 2]}, "invulnerable": true, "garrison": {"max": 10, "unit": "shroom"},
                  "playerMods": {"max": 2, "mods": [{"type": "shroom", "stat": "damage", "mul": 1.5}]}}
      }})";
    auto sim = makeSimJson(rules, flatMap(32, 16, R"(,"entities":[{"type":"v1","owner":1,"pos":[4,8],"garrison":15},{"type":"v2","owner":2,"pos":[20,8],"garrison":3},{"type":"forge","owner":1,"pos":[4,3]}])"));
    auto& m = mod(*sim);
    Entity a = findType(*sim, "v1", 1), b = findType(*sim, "v2", 2);
    Command u; u.player = 1; u.type = game::kCmdUpgrade; u.units = {a}; u.param = m.rules().findType("v2");
    sim->submit(u);
    run(*sim, 1);
    CHECK(sim->world().get<game::Unit>(a).type == m.rules().findType("v2") && sim->world().get<game::Garrison>(a).count == 5);
    Command s; s.player = 1; s.type = game::kCmdSend; s.units = {a}; s.target = b; s.param = 100;
    sim->submit(s);
    run(*sim, 0.3);
    CHECK(sim->world().get<game::Garrison>(a).count + sim->world().get<game::Garrison>(a).pendingOut >= 1);   // one stays home
    CHECK(sim->world().get<game::Garrison>(a).count == 1);
    run(*sim, 10);
    // 4 shrooms at x1.5 attack vs 3 defenders: captured, and the level 2 building dropped to level 1
    CHECK(sim->world().get<Owner>(b).player == 1 && sim->world().get<game::Unit>(b).type == m.rules().findType("v1"));
}

TEST(orig_faction_only_types) {
    const char* rules = R"({"victory": "noStructures",
      "factions": {"atreides": {"name": "A", "start": []}, "harkonnen": {"name": "H", "start": []}},
      "types": {
        "yard": {"structure": {"footprint": [2, 2]}, "health": {"max": 1000}, "produces": ["sonic", "devastator"]},
        "sonic": {"move": {"speed": 2}, "health": {"max": 100}, "factions": ["atreides"]},
        "devastator": {"move": {"speed": 2}, "health": {"max": 100}, "factions": ["harkonnen"]}
      }})";
    auto sim = makeSimJson(rules, flatMap(16, 16, R"(,"entities":[{"type":"yard","owner":1,"pos":[3,3]},{"type":"yard","owner":2,"pos":[12,12]}])",
                                         R"([{"name":"A","team":1,"faction":"atreides"},{"name":"H","team":2,"faction":"harkonnen"}])"));
    auto& m = mod(*sim);
    CHECK(m.canTrain(*sim, 1, uint16_t(m.rules().findType("sonic"))) && !m.canTrain(*sim, 1, uint16_t(m.rules().findType("devastator"))));
    CHECK(m.canTrain(*sim, 2, uint16_t(m.rules().findType("devastator"))) && !m.canTrain(*sim, 2, uint16_t(m.rules().findType("sonic"))));
}

TEST(sprite_shadow_lighting_sun_dir_and_softness) {
    const game::Rules rules = game::loadRules(Json::parseFile(kSkirmish + "/rules.json"));
    game::GameLights L;
    L.init(rules);
    L.configure(Json::parse(R"({"sunDir": [-1.0, 1.2, 0.45], "shadowSoftness": 0.07})"), Json{}, Json{});
    render::Lighting l;
    L.updateSky(l, 0);   // time 0.5 = noon: the sun stands at the given azimuth
    CHECK(l.sunDir.x < -0.5f && l.sunDir.z > 0.1f && l.sunDir.y > 0.5f);
    CHECK(std::fabs(l.shadowSoftness - 0.07f) < 1e-4f);
    L.configure(Json::parse("{}"), Json{}, Json{});   // another game: back to the renderer default
    L.updateSky(l, 0);
    CHECK(std::fabs(l.shadowSoftness - render::Lighting{}.shadowSoftness) < 1e-5f);
}


// ---------------------------------------------------------------------------------------------
// Materials on request: procedural textures, material library ops (models agent)
// ---------------------------------------------------------------------------------------------
#include "engine/render/TextureGen.h"
TEST(materials_texture_patterns_tile_and_repeat) {
    using namespace aiverse::render;
    for (const auto& pat : texturePatterns()) {
        Json spec = Json::object();
        spec.set("pattern", Json::string(pat));
        spec.set("size", Json::number(int64_t(64)));
        spec.set("seed", Json::number(int64_t(7)));
        Image a, b;
        generateTexture(spec, a);
        generateTexture(spec, b);
        CHECK(a.width == 64 && a.height == 64 && a.rgba.size() == 64u * 64u * 4u && a.rgba == b.rgba);   // deterministic
        if (pat == "gradient") continue;
        // tileable: the left column continues the right one about as smoothly as neighbours do
        long seam = 0, inner = 0;
        for (int y = 0; y < 64; ++y)
            for (int c = 0; c < 3; ++c) {
                seam += std::abs(int(a.rgba[(size_t(y) * 64 + 0) * 4 + size_t(c)]) - int(a.rgba[(size_t(y) * 64 + 63) * 4 + size_t(c)]));
                inner += std::abs(int(a.rgba[(size_t(y) * 64 + 31) * 4 + size_t(c)]) - int(a.rgba[(size_t(y) * 64 + 32) * 4 + size_t(c)]));
            }
        if (seam > inner * 3 + 64 * 3 * 40) std::printf("  pattern %s: seam %ld vs inner %ld\n", pat.c_str(), seam, inner);
        CHECK(seam <= inner * 3 + 64 * 3 * 40);
    }
    Json mask = Json::parse(R"({"pattern": "stripes", "size": 32, "scale": 4, "output": "mask"})");
    Image m;
    generateTexture(mask, m);
    int white = 0;
    for (size_t i = 0; i < m.rgba.size(); i += 4) white += m.rgba[i] > 128 ? 1 : 0;
    CHECK(white > 32 * 32 / 4 && white < 32 * 32 * 3 / 4);
    Json nrm = Json::parse(R"({"pattern": "brick", "size": 32, "output": "normal"})");
    Image n;
    generateTexture(nrm, n);
    CHECK(n.rgba[2] > 127);   // normals point out of the surface
    bool threw = false;
    try { Image x; generateTexture(Json::parse(R"({"pattern": "plaid"})"), x); } catch (const std::exception& e) { threw = std::string(e.what()).find("brick") != std::string::npos; }
    CHECK(threw);
}

#ifdef AIVERSE_TESTS_EDITOR_CORE
#include "apps/editor/core/Workspace.h"
TEST(materials_library_ops_round_trip) {
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / ("aiverse_mat_test_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::remove_all(root);
    fs::create_directories(root / "games");
    fs::copy(fs::path(AIVERSE_TEMPLATES_DIR) / "showcase", root / "games" / "showcase", fs::copy_options::recursive);
    editor::Workspace ws;
    ws.engineDir = AIVERSE_SOURCE_DIR;
    std::string err;
    CHECK(ws.openGame((root / "games" / "showcase").string(), &err));
    auto ok = [](const Json& r) { if (r.has("error")) std::printf("  (op error) %s\n", r.getStr("error").c_str()); return !r.has("error"); };
    Json r = ws.call("texture_generate", Json::parse(R"({"pattern": "panels", "size": 64, "seed": 4})"));
    CHECK(ok(r) && r.getStr("path") == "textures/panels_4.png" && fs::file_size(root / "games/showcase/textures/panels_4.png") > 100);
    CHECK(ok(ws.call("material_set", Json::parse(R"({"name": "steel", "material": {"color": [0.7,0.7,0.75], "metallic": 0.9, "texture": "textures/panels_4.png"}})"))));
    CHECK(ok(ws.call("material_set", Json::parse(R"({"name": "rust", "material": {"base": "steel", "roughness": 0.9}})"))));
    CHECK(!ok(ws.call("material_set", Json::parse(R"({"name": "x", "material": {"metallic": 3}})"))));
    CHECK(!ok(ws.call("material_set", Json::parse(R"({"name": "y", "material": {"base": "nothing"}})"))));
    Json g = ws.call("material_get", Json::parse(R"({"name": "rust"})"));
    CHECK(g["resolved"].getStr("texture") == "textures/panels_4.png" && g["chain"].size() == 2);
    CHECK(ok(ws.call("material_apply", Json::parse(R"({"type": "catapult", "node": "Turret", "material": "rust"})"))));
    CHECK(ok(ws.call("material_apply", Json::parse(R"({"type": "footman", "target": "*", "material": {"use": "steel", "roughness": 0.2}})"))));
    CHECK(ws.project.rulesJson["types"]["catapult"]["view"]["assign"].getStr("Turret") == "rust");
    CHECK(ws.project.rulesJson["types"]["footman"]["view"]["materials"]["*"].getStr("use") == "steel");
    Json l = ws.call("material_list", Json::parse(R"({"type": "catapult"})"));
    CHECK(l["library"].has("steel") && l["types"].size() == 1 && l["types"][size_t(0)]["models"].size() == 2);
    CHECK(!ok(ws.call("material_delete", Json::parse(R"({"name": "steel"})"))));   // used by rust and footman
    CHECK(ok(ws.call("material_apply", Json::parse(R"({"type": "catapult", "node": "Turret", "remove": true})"))));
    CHECK(!ws.project.rulesJson["types"]["catapult"]["view"].has("assign"));
    CHECK(ok(ws.call("material_delete", Json::parse(R"({"name": "rust"})"))));
    Json saved = Json::parseFile((root / "games/showcase/materials.json").string());
    CHECK(saved["materials"].has("steel") && !saved["materials"].has("rust"));
    fs::remove_all(root);
}
#endif

#include "tests_fidelity.inc"

// ---------------- Planets: HPA* on cube-sphere bodies ----------------
namespace {
// A planet map JSON: bodies with random obstacle blobs (seeded), walls along seams with gaps, a blocked cube corner.
Json hpaPlanetMap(uint64_t seed, std::vector<int> faceSizes) {
    Random rng(seed, 7);
    Json bodies = Json::array();
    for (size_t bi = 0; bi < faceSizes.size(); ++bi) {
        const int N = faceSizes[bi];
        std::vector<std::string> rows(size_t(6 * N), std::string(size_t(N), '.'));
        auto at = [&](int f, int x, int y) -> char& { return rows[size_t(f * N + y)][size_t(x)]; };
        for (int k = 0; k < 6 * N * N / 60; ++k) {   // blobs
            const int f = int(rng.below(6)), x = int(rng.below(uint32_t(N))), y = int(rng.below(uint32_t(N))), r = 1 + int(rng.below(3));
            for (int dy = -r; dy <= r; ++dy) for (int dx = -r; dx <= r; ++dx)
                if (x + dx >= 0 && y + dy >= 0 && x + dx < N && y + dy < N && dx * dx + dy * dy <= r * r) at(f, x + dx, y + dy) = rng.below(3) ? '#' : '~';
        }
        for (int y = 0; y < N; ++y) if (y % 9 != 4) at(4, 0, y) = '#';   // wall on the seam 4|0 side, gaps every 9
        for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) at(2, N - 1 - i, N - 1 - j) = '#';  // a cube corner
        Json faces = Json::array();
        for (int f = 0; f < 6; ++f) {
            Json rj = Json::array();
            for (int y = 0; y < N; ++y) rj.push(Json::string(rows[size_t(f * N + y)]));
            Json fj = Json::object(); fj.set("rows", rj); faces.push(fj);
        }
        Json t = Json::object(); t.set("faces", faces);
        Json b = Json::object();
        b.set("id", Json::string("b" + std::to_string(bi)));
        b.set("kind", Json::string("planet"));
        b.set("radius", Json::number(int64_t(N / 2 + 4)));
        b.set("faceSize", Json::number(int64_t(N)));
        b.set("terrain", t);
        bodies.push(b);
    }
    Json w = Json::object(); w.set("bodies", bodies);
    Json m = Json::object();
    m.set("name", Json::string("hpa"));
    Json pl = Json::array();
    for (int p = 0; p < 2; ++p) { Json pj = Json::object(); pj.set("name", Json::string("P")); pj.set("team", Json::number(int64_t(p + 1))); pl.push(pj); }
    m.set("players", pl);
    m.set("world", w);
    return m;
}
int pathCost(const game::Surface& S, const std::vector<int>& cells) {
    int c = 0;
    for (size_t i = 1; i < cells.size(); ++i) {
        int k = -1;
        for (int n = 0; n < 8; ++n) if (S.neighbor(cells[i - 1], n) == cells[i]) k = n;
        if (k < 0) return -1;
        c += k >= 4 ? 14 : 10;
    }
    return c;
}
std::unique_ptr<Simulation> planetSim(const Json& map) {
    SimConfig cfg; cfg.seed = 1;
    auto sim = std::make_unique<Simulation>(cfg, std::make_unique<game::GameCore>());
    sim->setup(Json::parseFile(kPlanets + "/rules.json"), map);
    return sim;
}
} // namespace

TEST(planet_hpa_matches_astar) {
    auto len3 = [](Vec3 from, const std::vector<Vec3>& p) { double l = 0; for (auto& q : p) { l += (q - from).length().toDouble(); from = q; } return l; };
    for (uint64_t seed : {1u, 2u, 3u}) {
        auto sim = planetSim(hpaPlanetMap(seed, {53, 24}));   // 53: partial clusters (16 + 16 + 16 + 5)
        auto& g = mod(*sim).state(*sim).grid;
        const game::Surface& S = *g.surf;
        Random rng(seed, 3);
        int pairs = 0, bothFound = 0, mismatch = 0, worse = 0, broken = 0, crossBody = 0, rawMismatch = 0;
        double ratioSum = 0;
        const uint8_t layers[2] = {game::kLayerGround, game::kLayerNaval};
        for (int q = 0; q < 200; ++q) {
            const int body = q % 3 == 2 ? 1 : 0, N = S.bodies[size_t(body)].faceSize;
            const uint8_t layer = layers[(q / 3) % 2];
            const int a = S.gridCell(body, int(rng.below(6)), int(rng.below(uint32_t(N))), int(rng.below(uint32_t(N))));
            const int b = S.gridCell(body, int(rng.below(6)), int(rng.below(uint32_t(N))), int(rng.below(uint32_t(N))));
            if (!g.passable(a % g.w, a / g.w, layer) || !g.passable(b % g.w, b / g.w, layer)) continue;
            ++pairs;
            // raw cell paths: HPA* exists iff A* exists, and every HPA* step is a legal move
            std::vector<int> ph, pa;
            g.sphereHpaMinCells = 0;
            const bool fh = g.sphereCellPath(a, b, layer, true, ph), fa = g.sphereCellPath(a, b, layer, false, pa);
            if (fh != fa) ++rawMismatch;
            if (fh && (ph.front() != a || ph.back() != b || pathCost(S, ph) < 0)) ++broken;
            for (size_t i = 1; fh && i < ph.size(); ++i) if (!g.canMoveCells(ph[i - 1], ph[i], layer)) ++broken;
            // game paths (string pulled): HPA* mode vs plain unbounded A*
            std::vector<Vec3> wh, wa;
            g.sphereHpaMinCells = 0;
            const bool gh = g.findPath(S.cellCenter(a), S.cellCenter(b), layer, wh, 1 << 30);
            g.sphereHpaMinCells = 1 << 30;
            const bool ga = g.findPath(S.cellCenter(a), S.cellCenter(b), layer, wa, 1 << 30);
            if (gh != ga) ++mismatch;
            if (!gh || !ga) continue;
            ++bothFound;
            const double lh = len3(S.cellCenter(a), wh), la = len3(S.cellCenter(a), wa);
            ratioSum += la > 0 ? lh / la : 1.0;
            if (lh > la * 1.15 + 4) ++worse;
        }
        std::vector<int> x;
        g.sphereHpaMinCells = 0;
        crossBody += g.sphereCellPath(S.gridCell(0, 0, 3, 3), S.gridCell(1, 0, 3, 3), game::kLayerGround, true, x);
        std::printf("  hpa seed %d: pairs=%d both=%d mismatch=%d/%d broken=%d worse=%d ratio=%.3f hpa=%d\n", int(seed), pairs, bothFound, mismatch, rawMismatch, broken, worse, bothFound ? ratioSum / bothFound : 0.0, g.hpaStats[0]);
        CHECK(pairs > 50 && bothFound > 40 && g.hpaStats[0] > 20);
        CHECK(mismatch == 0 && rawMismatch == 0);
        CHECK(broken == 0);
        CHECK(worse == 0);
        CHECK(ratioSum / std::max(1, bothFound) < 1.04);   // within a few % of A* on average
        CHECK(crossBody == 0);
    }
}

TEST(planet_hpa_incremental_equals_full_and_deterministic) {
    auto sim = planetSim(hpaPlanetMap(5, {40}));
    auto& g = mod(*sim).state(*sim).grid;
    const game::Surface& S = *g.surf;
    g.sphereHpaMinCells = 0;
    const uint64_t before = g.hpaSphereDigest(game::kLayerGround);
    // structures on a seam-adjacent cluster and near a cube corner, then a "dug" cell
    g.block(S.gridCell(0, 0, 30, 30) % g.w, S.gridCell(0, 0, 30, 30) / g.w, 3, 3, +1);
    g.block(S.gridCell(0, 4, 0, 10) % g.w, S.gridCell(0, 4, 0, 10) / g.w, 2, 4, +1);
    const int dug = S.gridCell(0, 3, 15, 16);
    g.flags[size_t(dug)] = 0; g.cellChanged(dug % g.w, dug / g.w);
    const uint64_t inc = g.hpaSphereDigest(game::kLayerGround);
    g.resetHpaSphere();
    const uint64_t full = g.hpaSphereDigest(game::kLayerGround);
    CHECK(inc == full);
    CHECK(inc != before);
    // removing the structures restores the original graph
    g.block(S.gridCell(0, 0, 30, 30) % g.w, S.gridCell(0, 0, 30, 30) / g.w, 3, 3, -1);
    g.block(S.gridCell(0, 4, 0, 10) % g.w, S.gridCell(0, 4, 0, 10) / g.w, 2, 4, -1);
    g.flags[size_t(dug)] = game::kCellGround; g.cellChanged(dug % g.w, dug / g.w);
    CHECK(g.hpaSphereDigest(game::kLayerGround) == before);
    // same map + seed twice -> identical graph and identical paths
    auto sim2 = planetSim(hpaPlanetMap(5, {40}));
    auto& g2 = mod(*sim2).state(*sim2).grid;
    g2.sphereHpaMinCells = 0;
    CHECK(g2.hpaSphereDigest(game::kLayerGround) == before);
    std::vector<Vec3> p1, p2;
    const Vec3 a = S.cellCenter(S.gridCell(0, 4, 20, 20)), b = S.cellCenter(S.gridCell(0, 5, 20, 20));
    g.findPath(a, b, game::kLayerGround, p1);
    g2.findPath(a, b, game::kLayerGround, p2);
    CHECK(!p1.empty() && p1 == p2 && g.hpaStats[0] > 0);
}

TEST(planet_hpa_threshold_and_slope_classes) {
    // templates/planets (faceSize 24) stays on plain A*; a 128 body uses HPA* by default
    auto small = makeSim(kPlanets, "maps/two_worlds.json", 1);
    auto& gs = mod(*small).state(*small).grid;
    CHECK(!gs.sphereHpaBody(1) && !gs.sphereHpaBody(2));
    auto big = planetSim(hpaPlanetMap(2, {105, 16}));   // 6 * 105^2 = 66150 >= 65536
    auto& gb = mod(*big).state(*big).grid;
    CHECK(gb.sphereHpaBody(0) && !gb.sphereHpaBody(1));
    // slope classes: templates/planets types with move.maxSlope get their own layer graphs on a heightfield body
    const auto& R = mod(*big).rules();
    const auto& cons = R.types[size_t(R.findType("constructor"))];
    const auto& cmdr = R.types[size_t(R.findType("commander"))];
    CHECK(cons.pathLayer != cmdr.pathLayer);
    CHECK(gb.hpaSphereDigest(cons.pathLayer) != 0 && gb.hpaSphereDigest(cmdr.pathLayer) != 0);
}

// ---------------- Flow fields ----------------
namespace {
// Follows the field's direction from `s`; returns the number of steps to the goal area (-1: stuck / loop).
int flowWalk(game::MapGrid& g, int fi, int s, int64_t* cost = nullptr) {
    int cur = s;
    int64_t c = 0;
    for (int i = 0; i < 100000; ++i) {
        if (g.flowValue(fi, cur) == 0) { if (cost) *cost = c; return i; }
        const int k = g.flowDir(fi, cur);
        if (k < 0) return -1;
        static const int dx[8] = {1, -1, 0, 0, 1, 1, -1, -1}, dy[8] = {0, 0, 1, -1, 1, -1, 1, -1};
        const int n = g.surf ? g.surf->neighbor(cur, k) : cur + dy[k] * g.w + dx[k];
        if (g.flowValue(fi, n) >= g.flowValue(fi, cur)) return -1;
        c += k >= 4 ? 14 : 10;
        cur = n;
    }
    return -1;
}
void flatObstacles(game::MapGrid& g, uint64_t seed) {
    Random rng(seed, 11);
    for (int k = 0; k < g.w * g.h / 50; ++k) {
        const int x = int(rng.below(uint32_t(g.w))), y = int(rng.below(uint32_t(g.h))), r = 1 + int(rng.below(3));
        for (int dy = -r; dy <= r; ++dy) for (int dx = -r; dx <= r; ++dx)
            if (g.inside(x + dx, y + dy) && dx * dx + dy * dy <= r * r) g.flags[size_t(g.index(x + dx, y + dy))] = rng.below(4) ? 0 : uint8_t(game::kCellWater);
    }
    for (int y = 0; y < g.h; ++y) if (y % 23 > 2) g.flags[size_t(g.index(g.w / 2, y))] = 0;   // a wall with gaps
}
struct FieldStats { int pairs = 0, mismatch = 0, worse = 0, badWalk = 0; double ratio = 0; int compared = 0; };
void compareField(game::MapGrid& g, int goalCell, uint8_t layer, Random& rng, int samples, FieldStats& st, bool exact) {
    const int fi = g.flowAcquire(g.centerOf(goalCell), 0, layer, 0, 1);
    if (fi < 0) return;
    for (int q = 0; q < samples; ++q) {
        const int s = int(rng.below(uint32_t(g.w * g.h)));
        if (!g.passable(s % g.w, s / g.w, layer)) continue;
        if (g.surf && g.surf->bodyOfCell(s) != g.surf->bodyOfCell(goalCell)) continue;
        ++st.pairs;
        const int64_t a = g.astarCellCost(s, goalCell, layer);
        const uint32_t v = g.flowValue(fi, s);
        if ((a < 0) != (v == game::FlowField::kInf)) { ++st.mismatch; continue; }
        if (a < 0) continue;
        int64_t walked = 0;
        if (flowWalk(g, fi, s, &walked) < 0 || walked > int64_t(v)) ++st.badWalk;   // descent is at most the value
        // full fields are exact; hierarchical ones snap to HPA* entrances: never below the optimum, a bounded excess
        if (exact ? int64_t(v) != a : (int64_t(v) < a || int64_t(v) > a * 125 / 100 + 40)) ++st.worse;
        st.ratio += a > 0 ? double(v) / double(a) : 1.0;
        ++st.compared;
    }
}
} // namespace

TEST(flow_field_flat_matches_astar) {
    for (uint64_t seed : {1u, 2u}) {
        for (int size : {60, 256}) {   // 60: full field (exact); 256: hierarchical over HPA*
            game::MapGrid g;
            g.init(size, size);
            flatObstacles(g, seed);
            Random rng(seed, 5);
            FieldStats st;
            for (int goals = 0; goals < 3; ++goals) {
                int gc;
                do gc = int(rng.below(uint32_t(size * size))); while (!g.passable(gc % size, gc / size, game::kLayerGround));
                compareField(g, gc, game::kLayerGround, rng, size == 60 ? 60 : 25, st, size == 60);
                compareField(g, gc, game::kLayerNaval, rng, 10, st, size == 60);
            }
            std::printf("  flow flat %d seed %d: pairs=%d compared=%d mismatch=%d worse=%d badWalk=%d ratio=%.3f\n", size, int(seed), st.pairs, st.compared, st.mismatch, st.worse, st.badWalk, st.compared ? st.ratio / st.compared : 0.0);
            CHECK(st.compared > 20);
            CHECK(st.mismatch == 0 && st.worse == 0 && st.badWalk == 0);
            if (size == 256) CHECK(st.ratio / st.compared < 1.10);
        }
    }
}

TEST(flow_field_sphere_matches_astar) {
    for (uint64_t seed : {1u, 2u}) {
        for (int forceHpa : {0, 1}) {
            auto sim = planetSim(hpaPlanetMap(seed, {37, 20}));   // seams, a blocked cube corner, a second body
            auto& g = mod(*sim).state(*sim).grid;
            const game::Surface& S = *g.surf;
            g.sphereHpaMinCells = forceHpa ? 0 : (1 << 30);
            Random rng(seed, 9);
            FieldStats st;
            for (int goals = 0; goals < 3; ++goals) {
                const int body = goals == 2 ? 1 : 0, N = S.bodies[size_t(body)].faceSize;
                int gc;
                do gc = S.gridCell(body, int(rng.below(6)), int(rng.below(uint32_t(N))), int(rng.below(uint32_t(N))));
                while (!g.passable(gc % g.w, gc / g.w, game::kLayerGround));
                compareField(g, gc, game::kLayerGround, rng, 60, st, !forceHpa);
            }
            // a goal on a cube-corner cell of face 0 (7 neighbours)
            int corner = S.gridCell(0, 0, 0, 0);
            if (g.passable(corner % g.w, corner / g.w, game::kLayerGround)) compareField(g, corner, game::kLayerGround, rng, 40, st, !forceHpa);
            std::printf("  flow sphere seed %d hpa %d: pairs=%d compared=%d mismatch=%d worse=%d badWalk=%d ratio=%.3f\n", int(seed), forceHpa, st.pairs, st.compared, st.mismatch, st.worse, st.badWalk, st.compared ? st.ratio / st.compared : 0.0);
            CHECK(st.compared > 30);
            CHECK(st.mismatch == 0 && st.worse == 0 && st.badWalk == 0);
            CHECK(st.ratio / st.compared < 1.10);
            // no field values on the other body
            const int fi = g.flowAcquire(S.cellCenter(S.gridCell(0, 4, 5, 5)), 0, game::kLayerGround, 0, 1);
            if (fi >= 0) CHECK(g.flowValue(fi, S.gridCell(1, 4, 5, 5)) == game::FlowField::kInf);
        }
    }
}

TEST(flow_field_incremental_equals_rebuild) {
    for (int size : {60, 256}) {
        game::MapGrid g;
        g.init(size, size);
        flatObstacles(g, 4);
        Random rng(4, 2);
        int gc;
        do gc = int(rng.below(uint32_t(size * size))); while (!g.passable(gc % size, gc / size, game::kLayerGround));
        std::vector<int> probe;
        while (probe.size() < 200) { int s = int(rng.below(uint32_t(size * size))); if (g.passable(s % size, s / size, game::kLayerGround)) probe.push_back(s); }
        int fi = g.flowAcquire(g.centerOf(gc), 2, game::kLayerGround, 0, 1);
        for (int s : probe) g.flowValue(fi, s);   // build the blocks units would use
        // structures appear (and one goes away), a cell is "dug"
        for (int k = 0; k < 6; ++k) { const int x = int(rng.below(uint32_t(size - 4))), y = int(rng.below(uint32_t(size - 4))); g.block(x, y, 3, 3, +1); if (k == 5) g.block(x, y, 3, 3, -1); }
        const int dug = size / 2 + (size / 2) * size; g.flags[size_t(dug)] = game::kCellGround; g.cellChanged(dug % size, dug / size);
        std::vector<uint32_t> inc;
        fi = g.flowAcquire(g.centerOf(gc), 2, game::kLayerGround, 0, 2);
        for (int s : probe) inc.push_back(g.flowValue(fi, s));
        g.flowDropAll();
        fi = g.flowAcquire(g.centerOf(gc), 2, game::kLayerGround, 0, 3);
        int diff = 0;
        for (size_t i = 0; i < probe.size(); ++i) diff += g.flowValue(fi, probe[i]) != inc[i];
        CHECK(diff == 0);
    }
}

namespace {
// 60 units ordered to one point across the skirmish map; with fields on (minGroup) they must all get close.
uint64_t flowGroupMatch(bool fields, int* arrived, uint64_t* hash2 = nullptr) {
    Json rules = Json::parseFile(kSkirmish + "/rules.json");
    if (fields) { Json ff = Json::object(); ff.set("minGroup", Json::number(int64_t(8))); rules.member("movement").set("flowField", ff); }
    SimConfig cfg; cfg.seed = 7;
    auto sim = std::make_unique<Simulation>(cfg, std::make_unique<game::GameCore>());
    sim->setup(rules, Json::parseFile(kSkirmish + "/maps/valley.json"));
    auto& m = mod(*sim);
    const int ft = m.rules().findType("footman");
    Command c; c.player = 1; c.type = game::kCmdMove;
    for (int i = 0; i < 60; ++i) c.units.push_back(m.spawn(*sim, uint16_t(ft), 1, {Real::fromInt(6 + i % 8), Real{}, Real::fromInt(6 + i / 8)}));
    c.point = {Real::fromInt(52), Real{}, Real::fromInt(40)};
    sim->submit(c);
    for (int t = 0; t < 20 * 60; ++t) sim->step();
    int n = 0;
    for (Entity e : c.units) if (sim->world().alive(e) && (sim->world().get<Transform>(e).pos - c.point).xz().length() < Real::fromInt(7)) ++n;
    *arrived = n;
    if (hash2) *hash2 = sim->checksum();
    return sim->checksum();
}
} // namespace

TEST(flow_field_group_reaches_goal_deterministic) {
    int a1 = 0, a2 = 0, a0 = 0;
    const uint64_t h1 = flowGroupMatch(true, &a1), h2 = flowGroupMatch(true, &a2);
    flowGroupMatch(false, &a0);
    std::printf("  flow group: arrived %d (fields) %d (per-unit)\n", a1, a0);
    CHECK(h1 == h2 && a1 == a2);
    CHECK(a1 >= 54);
}

TEST(flow_field_cache_lru_and_sharing) {
    game::MapGrid g;
    g.init(80, 80);
    flatObstacles(g, 6);
    g.flowMaxFields = 4;
    std::vector<int> goals;
    Random rng(6, 1);
    while (goals.size() < 6) { int c = int(rng.below(6400)); if (g.passable(c % 80, c / 80, game::kLayerGround)) goals.push_back(c); }
    // same goal + radius + layer: one shared field
    const int a = g.flowAcquire(g.centerOf(goals[0]), 2, game::kLayerGround, 0, 1);
    CHECK(g.flowAcquire(g.centerOf(goals[0]), 2, game::kLayerGround, 0, 1) == a && g.flowCount() == 1);
    CHECK(g.flowAcquire(g.centerOf(goals[0]), 3, game::kLayerGround, 0, 1) != a);   // other goal area: other field
    // more fields than the budget: the least recently used unreferenced ones go, a referenced one stays
    for (size_t i = 1; i < goals.size(); ++i) g.flowAcquire(g.centerOf(goals[i]), 2, game::kLayerGround, 0, uint32_t(10 + i));
    g.flowResetRefs();
    const int keep = g.flowFind(goals[1], 2, game::kLayerGround, 0);
    CHECK(keep >= 0);
    g.flowRef(keep, 1);   // oldest use, but referenced
    g.flowHousekeeping();
    CHECK(int(g.flowCount()) <= 4);
    CHECK(g.flowFind(goals[1], 2, game::kLayerGround, 0) >= 0);
    CHECK(g.flowFind(goals[0], 2, game::kLayerGround, 0) < 0);   // LRU, unreferenced: evicted
    CHECK(g.flowBytes() > 0);
}

// ---------------- Crowds (flow-field groups settle instead of jamming) ----------------
namespace {
Json crowdMap(int n, uint64_t seed) {
    Random rng(seed, 21);
    std::vector<std::string> rows(size_t(n), std::string(size_t(n), '.'));
    for (int k = 0; k < n * n / 120; ++k) {
        const int x = int(rng.below(uint32_t(n))), y = int(rng.below(uint32_t(n))), r = 1 + int(rng.below(2));
        for (int dy = -r; dy <= r; ++dy) for (int dx = -r; dx <= r; ++dx)
            if (x + dx >= 0 && y + dy >= 0 && x + dx < n && y + dy < n && dx * dx + dy * dy <= r * r) rows[size_t(y + dy)][size_t(x + dx)] = '#';
    }
    for (int y = 0; y < n; ++y) if (y % 19 > 3) rows[size_t(y)][size_t(n / 2)] = '#';   // a wall with gaps: funnels
    for (int y = 0; y < 24; ++y) for (int x = 0; x < 24; ++x) rows[size_t(y)][size_t(x)] = '.';
    for (int y = n - 20; y < n - 4; ++y) for (int x = n - 20; x < n - 4; ++x) rows[size_t(y)][size_t(x)] = '.';
    Json m = Json::object();
    m.set("name", Json::string("crowd"));
    Json size = Json::array(); size.push(Json::number(int64_t(n))); size.push(Json::number(int64_t(n))); m.set("size", size);
    Json pl = Json::array();
    for (int p = 0; p < 2; ++p) { Json pj = Json::object(); pj.set("name", Json::string("P")); pj.set("team", Json::number(int64_t(p + 1))); pl.push(pj); }
    m.set("players", pl);
    Json t = Json::object(), rj = Json::array();
    for (auto& r : rows) rj.push(Json::string(r));
    t.set("rows", rj); m.set("terrain", t);
    Json ents = Json::array();
    for (int p = 1; p <= 2; ++p) {   // keep both players alive
        Json e = Json::object(); e.set("type", Json::string("farm")); e.set("owner", Json::number(int64_t(p)));
        Json pos = Json::array(); pos.push(Json::number(int64_t(p == 1 ? 20 : n - 8))); pos.push(Json::number(int64_t(p == 1 ? 3 : 3))); e.set("pos", pos);
        ents.push(e);
    }
    m.set("entities", ents);
    Json mv = Json::object(), ff = Json::object(); ff.set("minGroup", Json::number(int64_t(8))); mv.set("flowField", ff); m.set("movement", mv);
    return m;
}
struct CrowdRun { int arrived = 0, settled = 0; double t90 = -1; uint64_t sum = 0; std::vector<Command> cmds; bool roundTrip = true; };
CrowdRun crowdRun(int units, uint64_t seed, const std::vector<Command>* replay = nullptr) {
    SimConfig cfg; cfg.seed = seed;
    auto sim = std::make_unique<Simulation>(cfg, std::make_unique<game::GameCore>());
    sim->setup(Json::parseFile(kSkirmish + "/rules.json"), crowdMap(96, seed));
    auto& m = mod(*sim);
    const int ft = m.rules().findType("footman");
    auto& g = m.state(*sim).grid;
    Command c; c.player = 1; c.type = game::kCmdMove;
    for (int i = 0; c.units.size() < size_t(units) && i < 24 * 24 * 4; ++i) {
        const int x = 2 + (i % 40) / 2, y = 2 + i / 40;
        if (!g.passable(x, y, game::kLayerGround)) continue;
        c.units.push_back(m.spawn(*sim, uint16_t(ft), 1, {Real::fromInt(x) + Real::fromRatio((i & 1) ? 3 : 1, 4), Real{}, Real::fromInt(y) + Real::fromRatio(1, 2)}));
    }
    c.point = {Real::fromInt(84), Real{}, Real::fromInt(84)};
    if (replay) for (const Command& rc : *replay) sim->submit(rc); else sim->submit(c);
    // window from distance and speed: the mean straight distance at walking speed, x1.6, + 20 s to settle
    Real mean{};
    for (Entity e : c.units) mean += (sim->world().get<Transform>(e).pos - c.point).xz().length();
    mean = mean / int64_t(c.units.size());
    const Real speed = m.rules().types[size_t(ft)].speed;
    const int window = int((mean / speed * Real::fromRatio(16, 10)).toInt()) + 20;
    const Real arriveR = Real::fromRatio(int64_t(std::sqrt(double(units)) * 60) + 600, 100);
    CrowdRun r;
    for (int t = 0; t < window * 20; ++t) {
        sim->step();
        if (t == window * 12 && !replay) {   // save / load mid-settling (crowd state on Mobile): both copies stay identical
            const std::string bytes = sim->serialize();
            SimConfig cb; cb.seed = seed;
            Simulation b(cb, std::make_unique<game::GameCore>());
            b.setup(Json::parseFile(kSkirmish + "/rules.json"), crowdMap(96, seed));
            std::string err;
            if (bytes.empty() || !b.deserialize(bytes, &err)) r.roundTrip = false;
            for (int i = 0; i < 200 && r.roundTrip; ++i) { sim->step(); b.step(); ++t; if (sim->checksum() != b.checksum()) r.roundTrip = false; }
            if (r.roundTrip && sim->serialize() != b.serialize()) r.roundTrip = false;
        }
        if (t % 20 == 0 && r.t90 < 0) {
            int near = 0;
            for (Entity e : c.units) if ((sim->world().get<Transform>(e).pos - c.point).xz().length() < arriveR) ++near;
            if (near * 10 >= units * 9) r.t90 = t / 20.0;
        }
    }
    for (Entity e : c.units) {
        if ((sim->world().get<Transform>(e).pos - c.point).xz().length() < arriveR) ++r.arrived;
        if (sim->world().get<game::Mobile>(e).flowArrived >= 0) ++r.settled;
    }
    r.sum = sim->checksum();
    r.cmds = sim->executedCommands();
    std::printf("  crowd %d: window %d s, arrived %d, settled %d, 90%% at %.0f s\n", units, window, r.arrived, r.settled, r.t90);
    return r;
}
} // namespace

TEST(crowd_flow_group_arrives_and_settles) {
    const CrowdRun a = crowdRun(200, 3);
    CHECK(a.arrived * 10 >= 200 * 9);    // >= 90% inside the crowd disc within the window
    CHECK(a.settled * 10 >= 200 * 9);    // and they stopped there (no circling)
    CHECK(a.t90 > 0);
    CHECK(a.roundTrip);                  // serialize / deserialize while the crowd settles: exact
    const CrowdRun b = crowdRun(200, 3);
    CHECK(a.sum == b.sum);               // deterministic
    const CrowdRun rp = crowdRun(200, 3, &a.cmds);
    CHECK(rp.sum == a.sum);              // replaying the executed commands gives the same state
}

TEST(crowd_blocked_goal_nearest) {
    // movement.blockedGoals: "nearest" - a path to a goal inside a structure ends next to it, without a full search
    game::MapGrid g;
    g.init(80, 80);
    g.block(60, 60, 4, 4, +1);
    std::vector<Vec3> p1, p2;
    const Vec3 from{Real::fromInt(5), Real{}, Real::fromInt(5)}, to{Real::fromInt(62), Real{}, Real::fromInt(62)};
    g.findPath(from, to, game::kLayerGround, p1);
    g.blockedGoalNearest = true;
    CHECK(!g.findPath(from, to, game::kLayerGround, p2));    // the goal itself stays unreachable
    CHECK(!p2.empty());
    const Vec3 end = p2.back();
    const int ex = int(end.x.floorInt()), ey = int(end.z.floorInt());
    CHECK(g.passable(ex, ey, game::kLayerGround) && ex >= 59 && ex <= 64 && ey >= 59 && ey <= 64);   // next to the footprint
    CHECK(ex <= 61 || ey <= 61);   // on the side facing the start
}

TEST(pack_file_copy_into_existing) {
    // fs::copy / copy_file(overwrite_existing) fail on MinGW when the destination exists;
    // aiversebuild re-stages into the same folders, the editor copies a template over dst/maps.
    namespace fs = std::filesystem;
    fs::path dir = fs::temp_directory_path() / "aiverse_filecopy_test";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir / "src" / "maps" / "sub");
    std::ofstream(dir / "src" / "a.txt") << "new";
    std::ofstream(dir / "src" / "maps" / "sub" / "b.txt") << "b";
    fs::create_directories(dir / "dst" / "maps");
    std::ofstream(dir / "dst" / "a.txt") << "old-and-longer";
    CHECK(aiverse::pack::copyTree(dir / "src", dir / "dst", ec));
    CHECK(aiverse::pack::copyTree(dir / "src", dir / "dst", ec));   // twice: every file exists now
    std::ifstream a(dir / "dst" / "a.txt");
    std::string av((std::istreambuf_iterator<char>(a)), {});
    a.close();
    CHECK(av == "new" && fs::exists(dir / "dst" / "maps" / "sub" / "b.txt"));
    CHECK(aiverse::pack::copyFileReplace(dir / "src" / "a.txt", dir / "dst" / "maps" / "a2.txt", ec));
    CHECK(aiverse::pack::copyFileReplace(dir / "src" / "a.txt", dir / "dst" / "maps" / "a2.txt", ec));
    CHECK(!aiverse::pack::copyFileReplace(dir / "src" / "a.txt", dir / "src" / "." / "a.txt", ec));   // never onto itself
    CHECK(fs::file_size(dir / "src" / "a.txt", ec) == 3);
    fs::remove_all(dir, ec);
}

// ---- agent-mech-tools: JsonAccessLog (rules_lint / rules_schema) and kEvTriggerFired (scenario_run trigger log)


#include "tests_mech.inc"   // agent-mech
#include "tests_sc2.inc"    // agent-sc2: magic box, overkill targeting, warp-in
#include "tests_fieldops.inc"   // radar / sonar / jammers, field operations (repair, reclaim, stockpiles, ...)

// ---- post-processing data (postfx agent): parsing, map overrides, cost model, presets
#include "engine/render/PostFxData.h"
TEST(postfx_parse_merge_and_cost) {
    using namespace aiverse::render;
    Json game = Json::parse(R"({"effects": [{"type": "bloom", "intensity": 1.5}, {"type": "vignette"}, {"type": "colorGrade", "saturation": 9}]})");
    Json map = Json::parse(R"({"effects": [{"type": "bloom", "threshold": 0.5}, {"type": "vignette", "enabled": false}, {"type": "grain"}]})");
    std::vector<std::string> issues;
    PostFxSettings s = parsePostFx(game, map, &issues);
    CHECK(s.effects.size() == 4);
    const PostFxEffect* b = s.find(PostFxType::Bloom);
    CHECK(b && std::fabs(b->get("intensity") - 1.5f) < 1e-4f && std::fabs(b->get("threshold") - 0.5f) < 1e-4f);   // map overlays params
    CHECK(b && b->minQuality == PostFxQuality::Medium);                     // heavy: skipped on weak phones by default
    CHECK(s.find(PostFxType::Vignette) && !s.find(PostFxType::Vignette)->enabled);
    CHECK(std::fabs(s.find(PostFxType::ColorGrade)->get("saturation") - 2.0f) < 1e-4f && !issues.empty());   // clamped + reported
    CHECK(s.effects[0].type == PostFxType::Bloom && s.effects.back().type == PostFxType::Grain);   // catalog order
    CHECK(s.activeAt(PostFxQuality::Low).size() == 2 && s.activeAt(PostFxQuality::High).size() == 3);
    CHECK(s.activeAt(PostFxQuality::Off).empty());
    // replace + disable on the map
    PostFxSettings r = parsePostFx(game, Json::parse(R"({"replace": true, "effects": [{"type": "fade"}]})"));
    CHECK(r.effects.size() == 1 && r.effects[0].type == PostFxType::Fade);
    CHECK(!parsePostFx(game, Json::parse(R"({"enabled": false})")).anyActive(PostFxQuality::High));
    CHECK(!parsePostFx(Json(), Json()).anyActive(PostFxQuality::High));   // no block: no post pass at all
    // strict validation (MCP)
    bool threw = false;
    try { parsePostFxEffect(Json::parse(R"({"type": "bloom", "strength": 1})"), true); } catch (const std::exception&) { threw = true; }
    CHECK(threw);
    threw = false;
    try { parsePostFxEffect(Json::parse(R"({"type": "nope"})"), true); } catch (const std::exception&) { threw = true; }
    CHECK(threw);
    // JSON round trip keeps only non-defaults
    Json j = postFxEffectJson(*b);
    CHECK(j.getStr("type") == "bloom" && j.has("intensity") && !j.has("knee") && !j.has("minQuality"));
    // cost: heavy > cheap, tiers grow, heavy effects warn, cheap ones don't
    const auto& weak = postFxProfiles()[0];
    PostFxEffect vg = defaultPostFxEffect(PostFxType::Vignette), bl = defaultPostFxEffect(PostFxType::Bloom);
    CHECK(postFxMs(postFxEffectWork(bl, PostFxQuality::Low, true), weak) > 5 * postFxMs(postFxEffectWork(vg, PostFxQuality::Low, true), weak));
    CHECK(postFxEffectWork(bl, PostFxQuality::High).units > postFxEffectWork(bl, PostFxQuality::Medium).units);
    CHECK(postFxEffectWork(bl, PostFxQuality::Low).units == 0);   // minQuality medium
    CHECK(!postFxEffectWarnings(bl).empty() && postFxEffectWarnings(vg).empty());
    bl.minQuality = PostFxQuality::Low;
    CHECK(postFxEffectWarnings(bl)[0].find("forces it onto weak phones") != std::string::npos);
    Json rep = postFxCostReport(s);
    CHECK(rep["total"]["weakPhone"]["ms"].toDouble() > 0 && rep["total"]["desktop"]["passes"].integer() > 1);
    for (auto& p : postFxPresets()) {   // every preset parses cleanly
        Json g = Json::object();
        g.set("effects", Json::parse(p.effectsJson));
        std::vector<std::string> pi;
        CHECK(!parsePostFx(g, Json(), &pi).effects.empty() && pi.empty());
    }
}

#ifdef AIVERSE_TESTS_EDITOR_CORE
#include "apps/editor/core/PostFxOps.h"
TEST(postfx_neutral_lut_png) {
    const std::vector<uint8_t> px = aiverse::editor::neutralLut(16);
    CHECK(px.size() == 256u * 16u * 4u);
    const std::string png = aiverse::editor::encodePngRgba(256, 16, px);
    CHECK(png.compare(0, 8, "\x89PNG\r\n\x1a\n") == 0 && png.find("IHDR") == 12 && png.find("IEND") != std::string::npos);
    // IDAT = zlib header + stored blocks: unpack and compare with the filter-0 rows
    const size_t at = png.find("IDAT");
    const uint32_t len = (uint32_t(uint8_t(png[at - 4])) << 24) | (uint32_t(uint8_t(png[at - 3])) << 16) | (uint32_t(uint8_t(png[at - 2])) << 8) | uint8_t(png[at - 1]);
    std::string z = png.substr(at + 4, len), raw;
    for (size_t q = 2; q + 5 <= z.size() - 4;) {
        const size_t n = size_t(uint8_t(z[q + 1])) | (size_t(uint8_t(z[q + 2])) << 8);
        raw += z.substr(q + 5, n);
        const bool last = z[q] & 1;
        q += 5 + n;
        if (last) break;
    }
    CHECK(raw.size() == 16u * (256u * 4u + 1u) && raw[0] == 0 && std::memcmp(raw.data() + 1, px.data(), 1024) == 0);
    // Unreal layout: red grows inside a square, blue per square, green down the rows
    CHECK(px[(0 * 256 + 15) * 4 + 0] == 255 && px[(0 * 256 + 16) * 4 + 2] == 17 && px[(15 * 256 + 0) * 4 + 1] == 255);
}
#endif

// ---- aiversebuild: a rebuild into the same --out removes the old Gradle project, whose deepest files pass 260 chars
#include "tools/aiversebuild/ShellPath.h"
TEST(aiversebuild_remove_tree_long_paths) {
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / "aiverse_remove_tree_test";
    std::error_code ec;
    aiverse::build::removeTree(root, ec);
    fs::path deep = root;
    // over 260 chars only where removeTree takes the long form (MSVC); elsewhere a short tree of the same shape
#if defined(_MSC_VER)
    while (deep.native().size() < 300) deep /= std::string(40, 'd');
    // creating it needs the long form too; this checks removal, not creation
    const fs::path made = L"\\\\?\\" + fs::absolute(deep).lexically_normal().wstring();
#else
    deep = deep / "app" / "build";
    const fs::path made = deep;
#endif
    fs::create_directories(made, ec);
    CHECK(!ec);
    std::ofstream(made / "graph.bin") << "x";
    CHECK(fs::exists(made / "graph.bin", ec));
    ec.clear();
#if defined(_MSC_VER)
    aiverse::build::removeTree(root.string() + "/", ec);   // the long form must also take a trailing separator and '/'
#else
    aiverse::build::removeTree(root, ec);
#endif
    if (ec) std::printf("  removeTree: %d %s\n", ec.value(), ec.message().c_str());
    CHECK(!ec);
    CHECK(!fs::exists(root, ec));
    aiverse::build::removeTree(root, ec);   // a missing tree is not an error
    if (ec) std::printf("  removeTree (missing): %d %s\n", ec.value(), ec.message().c_str());
    CHECK(!ec);
}

// ---- toolchains agent: what each build target needs (tools/aiversebuild/Toolchains.h), fake HOME
#include "tools/aiversebuild/Toolchains.h"
TEST(toolchain_detection_fake_home) {
    namespace fs = std::filesystem;
    using namespace aiverse::build;
    fs::path home = fs::temp_directory_path() / "aiverse_toolchain_test";
    std::error_code ec;
    fs::remove_all(home, ec);
    fs::create_directories(home / "bin");
    auto touch = [](const fs::path& p, const std::string& text = "") { fs::create_directories(p.parent_path()); std::ofstream(p) << text; };
    ToolEnv env;
    env.host = "linux";
    env.home = home;
    env.inherit = false;   // nothing from the real machine: no PATH, no system folders, no probing
    env.probe = false;
#if defined(_WIN32)
    // the simulated Linux host splits PATH at ':', which a "C:\..." entry can't survive: the fake python3 goes to
    // ~/.local/bin (pip --user, searched after PATH) instead; systemDirs would also probe the real /usr/lib/jvm
    const fs::path fakeBin = home / ".local" / "bin";
#else
    const fs::path fakeBin = home / "bin";
    env.vars["PATH"] = fakeBin.string();
#endif

    ToolchainStatus st = checkToolchain("web", env);
    CHECK(!st.ok());
    CHECK(machineLine(st) == "AIVERSE_MISSING_TOOLCHAIN web: cmake,python3,emsdk");   // ninja is optional
    CHECK(st.find("emsdk") && st.find("emsdk")->autoInstall && !st.find("emsdk")->size.empty());
    CHECK(st.toJson()["missing"].size() == 3);

    // a not activated emsdk in ~/emsdk is reported, not used
    touch(home / "emsdk" / "emsdk.py");
    touch(home / "emsdk" / "upstream" / "emscripten" / "emcc");
    st = checkToolchain("web", env);
    CHECK(!st.find("emsdk")->found && st.find("emsdk")->detail.find("emsdk install") != std::string::npos);

    // what our installers leave in ~/.aiverse/toolchains
    const fs::path tcd = home / ".aiverse" / "toolchains";
    CHECK(toolchainsDir(env) == tcd);
    touch(tcd / "py" / "bin" / "cmake");
    touch(tcd / "py" / "bin" / "ninja");
    touch(fakeBin / "python3");
    touch(tcd / "emsdk" / "upstream" / "emscripten" / "emcc");
    touch(tcd / "emsdk" / "upstream" / "emscripten" / "emscripten-version.txt", "\"3.1.70\"\n");
    touch(tcd / "emsdk" / ".emscripten");
    fs::create_directories(tcd / "emsdk" / "node" / "20.18.0_64bit" / "bin");
    st = checkToolchain("web", env);
    CHECK(st.ok());
    CHECK(st.find("emsdk")->version == "3.1.70" && st.find("emsdk")->path == (tcd / "emsdk").string());
    CHECK(st.find("cmake")->path == (tcd / "py" / "bin" / "cmake").string());
    CHECK(st.env["EMSDK"] == (tcd / "emsdk").string() && st.env.count("EM_CONFIG"));
    CHECK(std::find(st.binDirs.begin(), st.binDirs.end(), tcd / "emsdk" / "node" / "20.18.0_64bit" / "bin") != st.binDirs.end());
    CHECK(machineLine(st) == "AIVERSE_MISSING_TOOLCHAIN web:");
    // an emsdk too old for the engine is not used
    touch(tcd / "emsdk" / "upstream" / "emscripten" / "emscripten-version.txt", "\"3.1.6\"\n");
    st = checkToolchain("web", env);
    CHECK(!st.find("emsdk")->found && st.find("emsdk")->detail.find("3.1.6") != std::string::npos);
    touch(tcd / "emsdk" / "upstream" / "emscripten" / "emscripten-version.txt", "\"4.0.12\"\n");
    CHECK(checkToolchain("web", env).ok());

    // AIVERSE_TOOLCHAINS_DIR moves our folder
    env.vars["AIVERSE_TOOLCHAINS_DIR"] = (home / "elsewhere").string();
    CHECK(toolchainsDir(env) == home / "elsewhere");
    CHECK(checkToolchain("web", env).find("cmake")->found == false);
    env.vars.erase("AIVERSE_TOOLCHAINS_DIR");

    // Android: a too new JAVA_HOME is skipped for our JDK 17; newest NDK wins
    CHECK(javaMajorFromRelease("JAVA_VERSION=\"17.0.12\"") == 17 && javaMajorFromRelease("JAVA_VERSION=\"1.8.0_392\"") == 8);
    touch(home / "jdk25" / "release", "JAVA_VERSION=\"25\"\n");
    touch(home / "jdk25" / "bin" / "java");
    env.vars["JAVA_HOME"] = (home / "jdk25").string();
    st = checkToolchain("android", env);
    CHECK(!st.find("jdk")->found && st.find("jdk")->detail.find("25") != std::string::npos);
    touch(tcd / "jdk-17" / "Contents" / "Home" / "release", "JAVA_VERSION=\"17.0.12\"\n");   // macOS layout
    touch(tcd / "jdk-17" / "Contents" / "Home" / "bin" / "java");
    const fs::path sdk = home / "Android" / "Sdk";
    fs::create_directories(sdk / "platforms" / "android-35");
    fs::create_directories(sdk / "build-tools" / "35.0.0");
    fs::create_directories(sdk / "platform-tools");
    fs::create_directories(sdk / "ndk" / "25.1.8937393");
    fs::create_directories(sdk / "ndk" / "27.0.12077973");
    st = checkToolchain("android", env);
    CHECK(st.find("jdk")->found && st.find("jdk")->version == "17" && st.env["JAVA_HOME"] == (tcd / "jdk-17" / "Contents" / "Home").string());
    CHECK(st.find("android-sdk")->found && st.env["ANDROID_HOME"] == sdk.string());
    CHECK(st.find("android-ndk")->version == "27.0.12077973");
    CHECK(machineLine(st) == "AIVERSE_MISSING_TOOLCHAIN android: android-cmake,gradle");
    fs::create_directories(sdk / "cmake" / "3.22.1");
    touch(tcd / "gradle-8.10.2" / "bin" / "gradle");
    st = checkToolchain("android", env);
    CHECK(st.ok() && st.find("gradle")->version == "8.10.2");

    // targets this host can't build are not "missing"
    st = checkToolchain("macos", env);
    CHECK(!st.hostSupported && st.ok());
    st = checkToolchain("linux", env);
    CHECK(!st.ok() && st.find("cxx") && !st.find("cxx")->autoInstall);
    fs::remove_all(home, ec);
}

TEST(gen_planet_world_players) {
    // a whole planet map from a planet preset: players, kit, objects, moons, engine-path fairness, determinism
    const std::string rules = R"({"victory": "keyUnits", "terrain": {"model": "heightfield", "maxSlope": {"ground": 0.8}},
      "resources": {"metal": {"start": 500}},
      "types": {"boss": {"key": true, "move": {"speed": 2, "radius": 0.5}, "builds": ["lab"], "weapons": [{"range": 2, "damage": 5, "cooldown": 1}]},
                "lab": {"structure": {"footprint": [3, 3]}, "produces": ["ship"]},
                "ship": {"move": {"speed": 3, "radius": 0.5, "layer": "orbit"}},
                "spot": {"structure": {"footprint": [2, 2]}, "invulnerable": true},
                "drill": {"structure": {"footprint": [2, 2], "on": "spot"}, "income": {"metal": 2}},
                "rock": {"structure": {"footprint": [1, 1]}, "invulnerable": true, "resourceNode": {"resource": "metal", "amount": 100}}}})";
    Json rj = Json::parse(rules);
    game::Rules R = game::loadRules(rj);
    auto make = [&](int players, uint64_t seed, const std::string& layout, Json& out) {
        gen::GenRequest req;
        req.preset = "rocky"; req.seed = seed; req.players = players;
        req.params = Json::object();
        req.params.set("layout", Json::string(layout));
        out = Json::parse(R"({"name": "w", "players": []})");
        std::string err;
        const bool ok = gen::generateMap(req, R, rj, out, &err);
        if (!ok) std::printf("  planet gen error: %s\n", err.c_str());
        return ok;
    };
    uint64_t worldGold = 0;   // planet worlds incl. route repairs (SPATIUM search since stage 45)
    for (int np : {2, 3, 4}) {
        Json m;
        CHECK(make(np, 5, "shared", m));
        worldGold = worldGold * 31 + gen::mapHash(m);
        if (np == 4) { std::printf("  planet world gold %016llx\n", (unsigned long long)worldGold); CHECK(aiverse::test::goldenEq(worldGold, NAV_PATH_GOLD_PLANET_GEN)); }
        const Json& g = m["generated"];
        CHECK(g.getBool("connected"));
        CHECK(int(m["players"].size()) == np);
        int own[9] = {}, moon = 0;
        for (auto& e : m["entities"].items()) {
            const int o = int(e.getInt("owner"));
            if (o >= 1 && o <= 8) own[o]++;
            if (e["at"].getStr("body") == "luna") moon++;
            CHECK(e["at"].isObject());
        }
        for (int p = 2; p <= np; ++p) CHECK(own[p] == own[1]);
        CHECK(own[1] >= 1 && moon > 0);
        const Json& nr = g["nearResources"];
        for (size_t p = 1; p < nr.size(); ++p) CHECK(nr[p].integer() == nr[size_t(0)].integer());
        if (np == 2 || np == 4) CHECK(g.getInt("pathSpread", 99) <= 2);     // exact quarter / half turn symmetry
        else CHECK(g.getInt("pathSpread", 999) <= 150);
        // the generated map loads and plays deterministically
        auto run = [&]() {
            SimConfig cfg; cfg.seed = 3;
            Simulation sim(cfg, std::make_unique<game::GameCore>());
            sim.setup(rj, m);
            for (int i = 0; i < 60; ++i) sim.step();
            return sim.checksum();
        };
        CHECK(run() == run());
        if (np == 2) {
            std::printf("  planet world 2p %016llx\n", (unsigned long long)gen::mapHash(m));
            CHECK(aiverse::test::goldenEq(gen::mapHash(m), GEN_GOLD_PLANET_WORLD));
        }
    }
    Json a, b;
    CHECK(make(3, 9, "separate", a) && make(3, 9, "separate", b));
    CHECK(gen::mapHash(a) == gen::mapHash(b));
    CHECK(a["world"]["bodies"].size() >= 4);                      // star + 3 worlds (+ moon)
    CHECK(a["generated"]["nearResources"][size_t(0)].integer() == a["generated"]["nearResources"][size_t(2)].integer());
    // match-time: "generate" with a planet preset regenerates from the match seed
    Json mm = Json::parse(R"({"name": "m", "players": [{}, {}], "generate": {"preset": "moon", "seed": "match", "players": 2}})");
    CHECK(gen::prepareGenerate(mm, [](const std::string&, std::string&) { return false; }, nullptr));
    auto runMatch = [&](uint64_t seed) {
        SimConfig cfg; cfg.seed = seed;
        Simulation sim(cfg, std::make_unique<game::GameCore>());
        sim.setup(rj, mm);
        auto* mod = sim.module().getIf<game::GameCore>();
        CHECK(mod->surface(sim) != nullptr && mod->generatedMap() != nullptr);
        for (int i = 0; i < 40; ++i) sim.step();
        return sim.checksum();
    };
    CHECK(runMatch(4) == runMatch(4));
    CHECK(runMatch(4) != runMatch(5));
}

// ---------------- Lua scripting (scripting agent) ----------------
#include "engine/game/Script.h"
#include "engine/game/ScriptInternal.h"
#include "engine/game/MatchChat.h"
#include <fstream>
#include <iterator>

// skirmish rules + map with inline simulation scripts {path: source}

TEST(match_chat_replays_player_text_to_simulation_script) {
    const char* source = R"(
        on("chat", function(e)
            if e.text == "/точка 2" then game.add_var("sender_total", e.player) end
        end)
    )";
    auto run = [&](const std::vector<Command>& commands) {
        auto sim = scriptSim({{"chat.lua", source}});
        for (const auto& command : commands) sim->submit(command);
        for (int tick = 0; tick < 5; ++tick) sim->step();
        CHECK(mod(*sim).scripts()->errorCount() == 0);
        CHECK(game::triggerState(sim->world()).vars["sender_total"] == Real::fromInt(3));
        return sim->checksum();
    };
    Replay live;
    Command chat = game::chatCommand("/точка 2");
    for (uint8_t sender : {1, 2}) {
        chat.tick = sender;
        chat.player = sender;
        live.commands.push_back(chat);
    }
    live.finalChecksum = run(live.commands);
    Replay playback;
    CHECK(playback.decode(live.encode()));
    CHECK(playback.commands == live.commands);
    CHECK(run(playback.commands) == live.finalChecksum);
    CHECK(!game::chatCommand(std::string(257, 'a')).param);
    CHECK(!game::chatCommand("  ").param);
}

TEST(script_no_scripts_no_vm) {   // only the standard library: no "scripts" system, ScriptStore not hashed
    auto sim = makeSim(kSkirmish, "maps/valley.json", 3);
    CHECK(mod(*sim).scripts() && !mod(*sim).scripts()->hasUserScripts());
    CHECK(sim->world().resource<game::ScriptStore>() && !sim->world().resource<game::ScriptStore>()->userScripts);
    CHECK(mod(*sim).scripts()->errorCount() == 0);
}

TEST(script_syntax_and_float_literals) {
    CHECK(game::checkScriptSyntax("a.lua", "local x = 1 + 2\nreturn x // 2").empty());
    std::string e = game::checkScriptSyntax("a.lua", "local x = 1\nlocal y = x * 1.5\n");
    CHECK(e.find("a.lua:2:") != std::string::npos && e.find("1.5") != std::string::npos);
    CHECK(game::checkScriptSyntax("a.lua", "local s = \"1.5\" -- 2.5\n--[[ 3.5 ]] local t = [[4.5]]").empty());
    CHECK(!game::checkScriptSyntax("a.lua", "local x = 1e3").empty());
    CHECK(!game::checkScriptSyntax("a.lua", "local x = .5").empty());
    CHECK(!game::checkScriptSyntax("a.lua", "local x = 1..'a'").empty());              // malformed number in Lua too
    CHECK(game::checkScriptSyntax("a.lua", "local x = 1 ..'a'").empty());
    CHECK(game::checkScriptSyntax("a.lua", "local x = 7 / 2").find("float arithmetic") != std::string::npos); // constant folding
    CHECK(game::checkScriptSyntax("a.lua", "local s = 'a'..1").empty());
    CHECK(game::checkScriptSyntax("v.lua", "local x = 1.5", false).empty());          // view scripts: floats are fine
    CHECK(game::checkScriptSyntax("a.lua", "x = = 1").find("a.lua:1:") != std::string::npos);
}

TEST(script_api_basics) {
    auto sim = scriptSim({{"scripts/a.lua", R"(
        function on_start()
          state.started = game.tick()
          game.give(1, "gold", 100)
          local hall = game.units{owner = 1, type = "townhall"}[1]
          local x, z = game.pos(hall)
          state.spawned = game.spawn("footman", 1, x + 3, z)
          state.half = tostring(fx(1, 2))
          state.sq = fx.sqrt(16) == fx(4)
        end
        every(1, function(tick) state.ticks = (state.ticks or 0) + 1 end)
        on("spawned", function(e) state.last_spawn = e.unit_type end)
    )"}});
    const Real g0 = gold(*sim, 1);
    for (int i = 0; i < 45; ++i) sim->step();
    CHECK(gold(*sim, 1) >= g0 + Real::fromInt(100) - Real::fromInt(1000));   // started (bots absent: no spending)
    CHECK(gold(*sim, 1) == g0 + Real::fromInt(100));
    CHECK(sim->world().count<game::Unit>() > 0);
    CHECK(findType(*sim, "footman", 1).valid());
    CHECK(mod(*sim).scripts()->errorCount() == 0);
    for (auto& e : mod(*sim).scripts()->log()) if (e.error) std::printf("  log: %s\n", e.text.c_str());
}

TEST(script_sandbox) {
    auto sim = scriptSim({{"scripts/a.lua", R"(
        state.os = os == nil and io == nil and load == nil and package == nil and collectgarbage == nil and next == nil
        state.debug = debug == nil and string.dump == nil
        function on_start()
          game.set_var("os_absent", state.os and state.debug and 1 or 0)
        end
        on("tick", function(tick) if tick == 2 then local x = tick / 2 end end)                -- float arithmetic
        on("tick", function(tick) if tick == 3 then while true do end end end)              -- runaway loop
        on("tick", function(tick) if tick == 4 then game.give(1, "gold", tonumber("2.5")) end end)
        on("tick", function(tick) if tick == 5 then pcall(function() while true do end end) end end) -- budget beats pcall
        on("tick", function(tick) if tick == 6 then setmetatable({}, {__mode = "k"}) end end)
        on("tick", function(tick) if tick == 7 then newglobal = 1 end end)
        on("tick", function(tick) if tick == 8 then game.give(1, "gold", fx(5)) ; game.set_var("alive", 1) end end)
        on("tick", function(tick) if tick == 9 then for k in pairs({[{}] = 1}) do end end end)
    )"}});
    for (int i = 0; i < 12; ++i) sim->step();
    auto& vars = game::triggerState(sim->world()).vars;
    CHECK(vars["os_absent"] == Real::fromInt(1));
    CHECK(vars["alive"] == Real::fromInt(1));                     // the game and other handlers go on
    CHECK(scriptLogHas(*sim, "float arithmetic is not allowed"));
    CHECK(scriptLogHas(*sim, "instruction budget exceeded"));
    CHECK(scriptLogHas(*sim, "is a float: use fx("));
    CHECK(scriptLogHas(*sim, "__mode is not allowed"));
    CHECK(scriptLogHas(*sim, "can't create global 'newglobal'"));
    CHECK(scriptLogHas(*sim, "no deterministic order"));
    CHECK(scriptLogHas(*sim, "scripts/a.lua:"));                   // errors carry file:line
    CHECK(mod(*sim).scripts()->errorCount() == 7);                 // each failing handler once: then disabled
    auto* st = sim->world().resource<game::ScriptStore>();
    int disabled = 0;
    for (auto d : st->disabled) disabled += d;
    CHECK(disabled == 7);
}

TEST(script_state_hashed_and_rollback) {
    const char* src = R"(
        function on_start() state.n = 0; state.list = {} end
        on("tick", function(tick)
          state.n = state.n + game.var("step")
          if tick % 3 == 0 then state.list[#state.list + 1] = fx(tick, 4) end
          if tick == 6 then game.after(1, "later", {n = state.n}) end
        end)
        function later(arg) game.give(1, "gold", arg.n) end
    )";
    auto a = scriptSim({{"scripts/a.lua", src}});
    auto b = scriptSim({{"scripts/a.lua", src}});
    game::triggerState(a->world()).vars["step"] = Real::fromInt(1);
    game::triggerState(b->world()).vars["step"] = Real::fromInt(1);
    for (int i = 0; i < 10; ++i) { a->step(); b->step(); }
    CHECK(a->checksum() == b->checksum());
    // a script-only difference changes the hash
    auto* sb = b->world().resource<game::ScriptStore>();
    const std::string before = sb->state;
    game::triggerState(b->world()).vars["step"] = Real::fromInt(2);
    game::triggerState(a->world()).vars["step"] = Real::fromInt(2);
    a->step(); b->step();
    b->checksum();                  // state reaches the world lazily (when observed)
    CHECK(sb->state != before);
    // rollback: save, run ahead, load, re-run -> identical to a straight run
    SimSnapshot snap;
    b->saveState(snap);
    for (int i = 0; i < 30; ++i) b->step();
    const uint64_t ahead = b->checksum();
    b->loadState(snap);
    for (int i = 0; i < 30; ++i) { b->step(); a->step(); }
    CHECK(b->checksum() == ahead);
    CHECK(a->checksum() == b->checksum());
    CHECK(gold(*a, 1) == gold(*b, 1));
    CHECK(mod(*b).scripts()->errorCount() == 0);
}

TEST(script_data_hooks) {
    Json rules;
    auto sim = scriptSim({{"scripts/a.lua", R"(
        function cond(ctx) return game.var("go") >= 1 end
        function act(ctx) game.give(ctx.args.player, "gold", ctx.args.amount) end
    )"}}, 1, &rules);
    // re-create with a trigger using both
    Json trig = Json::parse(R"([{"id": "t", "once": false, "forEachPlayer": false,
        "event": {"type": "every", "seconds": 1},
        "conditions": [{"type": "script", "fn": "cond"}],
        "actions": [{"type": "script", "fn": "act", "amount": 7, "player": 1}]}])");
    rules.set("triggers", trig);
    SimConfig cfg;
    sim = std::make_unique<Simulation>(cfg, std::make_unique<game::GameCore>());
    sim->setup(rules, Json::parseFile(kSkirmish + "/maps/valley.json"));
    const Real g0 = gold(*sim, 1);
    for (int i = 0; i < 25; ++i) sim->step();
    CHECK(gold(*sim, 1) == g0);                                       // condition false
    game::triggerState(sim->world()).vars["go"] = Real::fromInt(1);
    for (int i = 0; i < 20; ++i) sim->step();
    CHECK(gold(*sim, 1) == g0 + Real::fromInt(7));
    CHECK(mod(*sim).scripts()->errorCount() == 0);
    // unknown function reported at load
    rules.set("triggers", Json::parse(R"([{"id": "u", "event": "start", "actions": [{"type": "script", "fn": "nope"}]}])"));
    sim = std::make_unique<Simulation>(cfg, std::make_unique<game::GameCore>());
    sim->setup(rules, Json::parseFile(kSkirmish + "/maps/valley.json"));
    CHECK(scriptLogHas(*sim, "'nope' is not defined"));
}

static std::unique_ptr<Simulation> scriptedGame(uint64_t seed) {
    const std::string dir = std::string(AIVERSE_TEMPLATES_DIR) + "/scripted";
    Json rules = Json::parseFile(dir + "/rules.json");
    Json map = Json::parseFile(dir + "/maps/valley.json");
    std::string err;
    bool ok = game::embedScripts(rules, map, [&](const std::string& p, std::string& out) {
        std::ifstream f(dir + "/" + p, std::ios::binary);
        if (!f) return false;
        out.assign(std::istreambuf_iterator<char>(f), {});
        return true;
    }, &err);
    CHECK(ok);
    SimConfig cfg; cfg.seed = seed;
    auto sim = std::make_unique<Simulation>(cfg, std::make_unique<game::GameCore>());
    sim->setup(rules, map);
    return sim;
}

TEST(script_sample_deterministic) {
    auto run = [](uint64_t seed) {
        auto sim = scriptedGame(seed);
        std::vector<game::ComputerPlayer> bots;
        for (auto& p : sim->players()) bots.emplace_back(p.slot, seed);
        for (int i = 0; i < 20 * 120; ++i) { for (auto& b : bots) b.update(*sim); sim->step(); }
        CHECK(mod(*sim).scripts() && mod(*sim).scripts()->errorCount() == 0);
        return sim->checksum();
    };
    const uint64_t a = run(3), b = run(3), c = run(4);
    CHECK(a == b);
    CHECK(a != c);
}

TEST(script_embed_requires) {
    Json rules = Json::parse(R"({"scripts": ["scripts/main.lua"]})");
    std::map<std::string, std::string> files = {{"scripts/main.lua", "local u = require(\"lib.u\")"}, {"scripts/lib/u.lua", "return {}"}};
    std::string err;
    CHECK(game::embedScripts(rules, Json::object(), [&](const std::string& p, std::string& out) {
        auto it = files.find(p); if (it == files.end()) return false; out = it->second; return true; }, &err));
    CHECK(rules["$scriptSources"].has("scripts/lib/u.lua"));
    Json bad = Json::parse(R"({"scripts": ["scripts/missing.lua"]})");
    CHECK(!game::embedScripts(bad, Json::object(), [](const std::string&, std::string&) { return false; }, &err) && err.find("missing.lua") != std::string::npos);
    CHECK(game::scriptApiReference().has("actions"));
}

#include "engine/view/game/GameViewScript.h"
TEST(local_order_feedback_is_delivered_once_without_a_tick) {
    Json rules = Json::parseFile(kSkirmish + "/rules.json");
    rules.set("viewScripts", Json::parse(R"(["scripts/view/order.lua"])"));
    rules.set("$scriptSources", Json::parse(R"J({"scripts/view/order.lua":
        "view.on('order', function(e) assert(e.event == 'order' and e.kind == 'attack' and e.queued and e.player == 1 and e.x == 0 and e.y == 2 and e.z == 0); view.notice(e.kind) end)"})J"));
    Json map = Json::parseFile(kSkirmish + "/maps/valley.json");
    Simulation sim(SimConfig{}, std::make_unique<game::GameCore>());
    sim.setup(rules, map);
    game::ViewScripts scripts;
    CHECK(scripts.load(sim, rules, map, 1));
    scripts.attach(sim);
    const auto before = sim.checksum();
    std::vector<SimEvent> events{{game::kViewEventOrder, 1, kNullEntity, kNullEntity,
        game::kCmdAttack, {Real{}, Real::fromInt(2), Real{}}, kCmdQueue}};
    scripts.queueLocalOrder(events.front());
    scripts.update(sim, .016f);
    const auto requests = scripts.takeRequests();
    CHECK(requests.size() == 1 && requests.front().text == "attack");
    scripts.update(sim, .016f);
    CHECK(scripts.takeRequests().empty() && scripts.log().empty());

    game::GameOverlays overlays;
    overlays.init(mod(sim).rules(), Json::parse(R"([{"id":"orders","event":{"on":"order","lifetime":1,"rise":1,"grow":2},"shape":"ring"}])"), Json(), "");
    CHECK(overlays.set().warnings.empty());
    game::OverlayContext context;
    context.player = 1;
    context.orders = &events;
    overlays.setContext(context);
    game::GameScene scene;
    const auto& grid = mod(sim).state(sim).grid;
    std::vector<uint8_t> fog(size_t(grid.w * grid.h), 0);
    overlays.prepare(scene, 0, &fog, grid, 20);
    CHECK(overlays.popupCount() == 1);
    events.clear();
    overlays.prepare(scene, .5, &fog, grid, 20);
    CHECK(overlays.popupCount() == 1);
    overlays.prepare(scene, 2, &fog, grid, 20);
    CHECK(overlays.popupCount() == 0 && sim.checksum() == before);
}

TEST(structure_upgrade_appearance_projects_only_active_production) {
    game::Rules rules;
    rules.types.resize(3);
    auto& source = rules.types.front();
    source.structure = true;
    game::Production production;
    production.queue.push_back({1, {}, {}, false});
    production.queue.push_back({2, Real::fromRatio(1, 4), {}, true});
    auto project = [&] {
        game::SceneObject object;
        game::projectProductionAppearance(object, rules, production);
        return object;
    };
    CHECK(project().modelType() == 0);
    source.view = Json::parse(R"({"showUpgradeTarget":true})");
    CHECK(project().modelType() == 0);
    source.queueSlots = 2;
    auto preview = project();
    CHECK(preview.type == 0 && preview.modelType() == 2 && preview.build == .25f);
    production.queue.back().progress = Real{};
    CHECK(project().modelType() == 2 && project().build == 0);
    production.queue.pop_back();
    CHECK(project().modelType() == 0 && project().build == 1);
    production.queue.clear();
    CHECK(!project().producing);
}

TEST(script_view_scripts) {
    Json rules = Json::parseFile(kSkirmish + "/rules.json");
    rules.set("viewScripts", Json::parse(R"(["scripts/view/v.lua"])"));
    rules.set("$scriptSources", Json::parse(R"J({"scripts/view/v.lua":
        "local n = 0.5\nview.on('unit_died', function(e) n = n + 1 end)\nview.on_frame(function(dt) n = n + dt * 2.0; if n > 0.5 then view.notice('spawned ' .. game.count{}) ; n = -100 end end)"})J"));
    Json map = Json::parseFile(kSkirmish + "/maps/valley.json");
    Simulation sim(SimConfig{}, std::make_unique<game::GameCore>());
    sim.setup(rules, map);
    CHECK(!mod(sim).scripts()->hasUserScripts());           // view scripts alone: no simulation scripts
    const uint64_t before = sim.checksum();
    game::ViewScripts vs;
    CHECK(vs.load(sim, rules, map, 1));
    vs.attach(sim);
    Simulation ref(SimConfig{}, std::make_unique<game::GameCore>());
    ref.setup(rules, map);
    CHECK(before == ref.checksum());
    int t = mod(sim).rules().findType("footman");
    mod(sim).spawn(sim, uint16_t(t), 1, {Real::fromInt(10), Real{}, Real::fromInt(10)});
    sim.step(); ref.step();
    vs.update(sim, 0.016f);
    auto req = vs.takeRequests();
    CHECK(req.size() == 1 && req[0].kind == game::ViewRequest::Notice && req[0].text.rfind("spawned ", 0) == 0);
    for (auto& e : vs.log()) if (e.error) std::printf("  view log: %s\n", e.text.c_str());
    CHECK(vs.log().empty());
}

TEST(script_std_sell_refund) {   // lua/commands.lua: same formula as the former C++ (cost * sellRefund * hp / maxHp)
    auto sim = makeSim(kSkirmish, "maps/valley.json", 3);
    auto& m = mod(*sim);
    Entity hall = findType(*sim, "townhall", 1);
    CHECK(hall.valid());
    auto& u = sim->world().get<game::Unit>(hall);
    u.hp = u.hp / 3;
    const game::UnitType& t = m.rules().types[u.type];
    const Real frac = m.rules().sellRefund * (u.hp / fxMax(t.maxHp, Real::fromInt(1)));
    const Real g0 = gold(*sim, 1);
    Real expect = g0;
    for (auto& c : t.cost) if (m.rules().resources[c.res].id == "gold") expect += c.value * frac;
    Command c; c.player = 1; c.type = game::kCmdSell; c.units = {hall};
    m.applyCommand(*sim, c);
    CHECK(gold(*sim, 1) == expect && expect > g0);
    CHECK(sim->world().get<game::Unit>(hall).hp == Real{});
    CHECK(m.scripts()->errorCount() == 0);
}

// ---- terrain detail surface (agent-terrain): sub-cell visual heightmap
#include "engine/view/game/GameTerrainDetail.h"

TEST(terrain_detail_synthesis_is_deterministic_and_keeps_corners) {
    game::MapGrid g;
    g.init(8, 6);
    g.corner.assign(size_t(9 * 7), 0);
    for (int y = 0; y <= 6; ++y) for (int x = 0; x <= 8; ++x) g.corner[size_t(y * 9 + x)] = int16_t((x * 7 + y * 3) % 23 * 4);
    game::terrain::DetailParams p; p.noise = 0;
    game::terrain::DetailSurface a, b;
    a.init(8, 6, 4); b.init(8, 6, 4);
    game::terrain::synthCorners(g, p, a);
    game::terrain::synthCorners(g, p, b);
    CHECK(a.hgt == b.hgt);
    // bicubic passes through every corner (the simulation's surface at the corners is kept)
    for (int Y = 0; Y <= 6; ++Y)
        for (int X = 0; X <= 8; ++X) CHECK(std::fabs(a.at(X * 4, Y * 4) - float(g.corner[size_t(Y * 9 + X)]) / 16.0f) < 1e-4f);
    // incremental synthesis of a sub-rect equals the full synthesis there
    game::terrain::DetailSurface c;
    c.init(8, 6, 4);
    game::terrain::synthCorners(g, p, c, 4, 4, 20, 16);
    for (int j = 4; j < 16; ++j) for (int i = 4; i < 20; ++i) CHECK(c.at(i, j) == a.at(i, j));
}

TEST(terrain_detail_levels_bevels_cliffs_and_samples_like_the_mesh) {
    game::MapGrid g;
    g.init(12, 8);
    for (auto& f : g.flags) f = game::kCellGround;
    for (int y = 0; y < 8; ++y) for (int x = 6; x < 12; ++x) g.level[size_t(g.index(x, y))] = 1;
    game::terrain::DetailParams p; p.noise = 0; p.wobble = 0; p.bevel = 0.5f;
    game::terrain::DetailSurface d;
    d.init(12, 8, 4);
    game::terrain::synthLevels(g, 1.5f, false, p, d);
    // far from the edge the plateau heights are kept, across the edge the height rises monotonically (a slope, no wall)
    CHECK(std::fabs(d.sample(2.0f, 4.0f) - 0.0f) < 1e-3f);
    CHECK(std::fabs(d.sample(10.0f, 4.0f) - 1.5f) < 1e-3f);
    float prev = -1;
    bool mono = true;
    for (int i = 16; i <= 32; ++i) { float h = d.at(i, 16); if (h < prev - 1e-4f) mono = false; prev = h; }
    CHECK(mono);
    CHECK(d.at(24, 16) > 0.2f && d.at(24, 16) < 1.3f);
    // sample() uses the mesh triangles (diagonal (0,0)-(1,1)) of the sample grid
    const float q = d.sample(5.6f, 3.1f);
    const int i = int(5.6f * 4), j = int(3.1f * 4);
    const float fx = 5.6f * 4 - float(i), fz = 3.1f * 4 - float(j);
    CHECK(std::fabs(q - game::terrain::quadSurface(d.at(i, j), d.at(i + 1, j), d.at(i, j + 1), d.at(i + 1, j + 1), fx, fz)) < 1e-5f);
}

TEST(terrain_detail_codec_roundtrip) {
    game::terrain::DetailSurface d;
    d.init(3, 2, 2);
    for (size_t i = 0; i < d.hgt.size(); ++i) d.hgt[i] = float(int(i) - 7) * 0.25f;
    std::string bytes = game::terrain::encodeDetail(d);
    CHECK(bytes.size() == size_t(7 * 5 * 2));
    game::terrain::DetailSurface e;
    CHECK(game::terrain::decodeDetail(bytes, 3, 2, 2, e, nullptr) && e.hgt == d.hgt);
    std::string err;
    CHECK(!game::terrain::decodeDetail(bytes, 3, 2, 4, e, &err) && err.find("expected") != std::string::npos);
    Json map = Json::parse(R"({"size": [3, 2], "terrain": {"detail": {"scale": 2, "file": "maps/x.detail.r16"}}})");
    std::vector<uint8_t> splat;
    CHECK(game::terrain::loadMapDetail(map, [&](const std::string& f, std::string& o) { o = bytes; return f == "maps/x.detail.r16"; }, e, splat, nullptr));
    CHECK(e.k == 2 && e.hgt == d.hgt && splat.empty());
}

// Lua lab (docs/lua-coverage.md): prototypes of mechanics the C++ core doesn't have, written with the
// public Lua API only (fire spread, attrition, unit programs, rewind, bounty flags).
static std::unique_ptr<Simulation> luaLabGame(uint64_t seed) {
    const std::string dir = std::string(AIVERSE_SOURCE_DIR) + "/tests/checksums/games/lua_lab";
    Json rules = Json::parseFile(dir + "/rules.json");
    Json map = Json::parseFile(dir + "/maps/valley.json");
    std::string err;
    CHECK(game::embedScripts(rules, map, [&](const std::string& p, std::string& out) {
        std::ifstream f(dir + "/" + p, std::ios::binary);
        if (!f) return false;
        out.assign(std::istreambuf_iterator<char>(f), {});
        return true;
    }, &err));
    SimConfig cfg; cfg.seed = seed;
    auto sim = std::make_unique<Simulation>(cfg, std::make_unique<game::GameCore>());
    sim->setup(rules, map);
    return sim;
}

TEST(lua_lab_prototypes) {
    auto countType = [](Simulation& sim, const char* id) {
        const int t = mod(sim).rules().findType(id);
        int n = 0;
        sim.world().each<game::Unit>([&](Entity, game::Unit& u) { if (u.type == t && u.hp > Real{}) ++n; });
        return n;
    };
    auto sim = luaLabGame(3);
    auto& m = mod(*sim);
    CHECK(m.scripts() && m.scripts()->hasUserScripts());
    // rewind: units come back to where they were 10 s ago
    for (int i = 0; i < 20 * 12; ++i) sim->step();
    Entity p = findType(*sim, "peasant", 1);
    CHECK(p.valid());
    const Vec3 at = sim->world().get<Transform>(p).pos;
    Command mv; mv.player = 1; mv.type = game::kCmdMove; mv.units = {p}; mv.point = at + Vec3{Real::fromInt(6), Real{}, Real{}};
    m.applyCommand(*sim, mv);
    for (int i = 0; i < 20 * 5; ++i) sim->step();
    CHECK(dist2DTest(sim->world().get<Transform>(p).pos, at) > Real::fromInt(3));
    Command rw; rw.player = 1; rw.type = game::kCmdPlayerAbility; rw.param = m.rules().findPlayerAbility("rewind");
    m.applyCommand(*sim, rw);
    for (int i = 0; i < 20 * 2; ++i) sim->step();
    CHECK(dist2DTest(sim->world().get<Transform>(p).pos, at) < Real::fromInt(2));
    const int trees0 = countType(*sim, "tree");
    // ignite a forest corner (player ability with a script effect = a custom command from the UI)
    Command c; c.player = 1; c.type = game::kCmdPlayerAbility; c.param = m.rules().findPlayerAbility("ignite");
    c.point = {Real::fromRatio(5, 2), Real{}, Real::fromRatio(3, 2)};
    m.addResource(*sim, 1, uint16_t(m.rules().findResource("gold")), Real::fromInt(1000));
    m.applyCommand(*sim, c);
    for (int i = 0; i < 20 * 20; ++i) sim->step();
    CHECK(countType(*sim, "fire") > 0 || countType(*sim, "tree") < trees0);
    for (int i = 0; i < 20 * 40; ++i) sim->step();
    CHECK(countType(*sim, "tree") < trees0);                        // the fire spread and burnt trees
    for (auto& e : m.scripts()->log()) if (e.error) std::printf("  lua_lab log: %s\n", e.text.c_str());
    CHECK(m.scripts()->errorCount() == 0);
    // determinism with bots
    auto run = [](uint64_t seed) {
        auto s = luaLabGame(seed);
        std::vector<game::ComputerPlayer> bots;
        for (auto& pl : s->players()) bots.emplace_back(pl.slot, seed);
        for (int i = 0; i < 20 * 150; ++i) { for (auto& b : bots) b.update(*s); s->step(); }
        CHECK(mod(*s).scripts()->errorCount() == 0);
        return s->checksum();
    };
    CHECK(run(3) == run(3));
}

// ---- G3: per-entity data (game.data) and lazily persisted state
static const char* kDataScript = R"(
    function on_start()
      for _, h in ipairs(game.units{owner = 1}) do game.data(h).morale = 10 end
      state.ticks = 0
    end
    on("tick", function(tick)
      state.ticks = state.ticks + 1
      for _, h in ipairs(game.units{has = "morale"}) do
        local d = game.data(h)
        d.morale = d.morale + (tick % 3 == 0 and 1 or 0)
        if tick % 7 == 0 then d.hist = d.hist or {}; d.hist[#d.hist + 1] = fx(tick, 3) end
      end
      if tick == 40 then
        local h = game.units{has = "morale"}[1]
        game.data(h).marked = true
      end
    end)
)";
static int sumMorale(Simulation& sim) {
    int total = 0, n = 0;
    sim.world().each<game::ScriptData>([&](Entity, game::ScriptData& d) { if (game::script::blobHasKey(d.blob, "morale")) ++n; });
    total = n;
    return total;
}
TEST(script_g3_entity_data) {
    auto a = scriptSim({{"scripts/d.lua", kDataScript}});
    auto b = scriptSim({{"scripts/d.lua", kDataScript}});
    for (int i = 0; i < 30; ++i) { a->step(); b->step(); }
    CHECK(a->checksum() == b->checksum());
    CHECK(sumMorale(*a) > 0);
    CHECK(mod(*a).scripts()->errorCount() == 0);
    // data is part of the hash
    {
        auto c = scriptSim({{"scripts/d.lua", kDataScript}});
        for (int i = 0; i < 30; ++i) c->step();
        const uint64_t c0 = c->checksum();
        int nn = 0;
        c->world().each<game::ScriptData>([&](Entity, game::ScriptData& d) { d.hash ^= 1; ++nn; });
        CHECK(nn > 0 && c0 == a->checksum());   // flushed data, then a change only in the world
        CHECK(c->checksum() != a->checksum());
    }
    // rollback: save, run ahead, load, run again == straight run
    SimSnapshot snap;
    b->saveState(snap);
    for (int i = 0; i < 25; ++i) b->step();
    const uint64_t ahead = b->checksum();
    b->loadState(snap);
    for (int i = 0; i < 25; ++i) { b->step(); a->step(); }
    CHECK(b->checksum() == ahead && a->checksum() == ahead);
    // save state bytes: load into a fresh simulation and continue identically
    std::string bytes = a->serialize(), err;
    auto c = scriptSim({{"scripts/d.lua", kDataScript}});
    CHECK(c->deserialize(bytes, &err));
    CHECK(c->checksum() == a->checksum());
    for (int i = 0; i < 20; ++i) { a->step(); c->step(); }
    CHECK(c->checksum() == a->checksum());
    // data dies with its entity; the filter sees it
    Entity some;
    a->world().each<game::ScriptData>([&](Entity e, game::ScriptData&) { if (!some.valid()) some = e; });
    CHECK(some.valid());
    a->world().get<game::Unit>(some).hp = Real{};
    for (int i = 0; i < 3; ++i) a->step();
    CHECK(!a->world().alive(some));
    CHECK(mod(*a).scripts()->errorCount() == 0 && mod(*c).scripts()->errorCount() == 0);
}

TEST(script_g3_state_flushed_every_tick) {   // ECS-only E4.3: system "scripts.flush" writes state each tick
    auto a = scriptSim({{"scripts/d.lua", kDataScript}});
    for (int i = 0; i < 50; ++i) a->step();
    auto* st = a->world().resource<game::ScriptStore>();
    const std::string after50 = st->state;         // written by the tick itself, not by an observer
    CHECK(game::script::blobHasKey(after50, "ticks"));
    a->checksum();                                 // nothing left to flush
    CHECK(st->state == after50);
    std::vector<std::string> blobs;
    a->world().each<game::ScriptData>([&](Entity, game::ScriptData& d) { blobs.push_back(d.blob); });
    CHECK(!blobs.empty());
    a->step();                                     // the next tick lands without an observer
    CHECK(st->state != after50);
    // a value that can't be stored is left out, logged, and the game goes on
    auto b = scriptSim({{"scripts/e.lua", "on('tick', function(t) state.f = function() end; state.n = t end)"}});
    for (int i = 0; i < 5; ++i) b->step();
    b->checksum();
    CHECK(scriptLogHas(*b, "can't be kept in state"));
    CHECK(game::script::blobHasKey(b->world().resource<game::ScriptStore>()->state, "n"));
    CHECK(!game::script::blobHasKey(b->world().resource<game::ScriptStore>()->state, "f"));
}

// ---- UI Lua sandbox (engine/ui/UiLua.h): game UI scripts can't reach files, the OS or bytecode
TEST(ui_lua_sandbox) {
    std::map<std::string, std::string> files = {
        {"ui/shop.lua", "local M = {n = 0} function M.buy() M.n = M.n + 1 return M.n end return M"},
        {"ui/menu/tabs.lua", "return {count = 3}"},
    };
    auto read = [&](const std::string& p, std::string& out) { auto it = files.find(p); if (it == files.end()) return false; out = it->second; return true; };
    lua_State* L = luaL_newstate();
    ui::luaSandbox(L, read, {"ui/"});
    std::string err;
    auto truthy = [&](const char* expr) {
        std::string code = std::string("assert(") + expr + ")";
        bool ok = ui::luaRunString(L, code, "=test", &err);
        if (!ok) std::printf("    lua: %s\n", err.c_str());
        return ok;
    };
    CHECK(truthy("io == nil and package == nil and debug == nil"));
    CHECK(truthy("dofile == nil and loadfile == nil and string.dump == nil"));
    CHECK(truthy("os.execute == nil and os.remove == nil and os.getenv == nil and os.exit == nil"));
    CHECK(truthy("type(os.time()) == 'number' and type(os.clock()) == 'number' and type(os.date('%Y')) == 'string'"));
    CHECK(truthy("load('return 1 + 2')() == 3"));
    CHECK(truthy("select(2, load(string.char(27) .. 'LuaT')):find('binary') ~= nil"));
    CHECK(truthy("load('return x', 'c', 'bt', {x = 7})() == 7"));            // env kept, mode forced to text
    CHECK(truthy("require('shop').buy() == 1 and require('shop').buy() == 2")); // loaded once, state kept
    CHECK(truthy("require('menu.tabs').count == 3"));
    CHECK(truthy("not pcall(require, 'missing') and not pcall(require, '../secret')"));
    CHECK(!ui::luaRunString(L, "error('boom')", "=test", &err) && err.find("boom") != std::string::npos);
    CHECK(!ui::luaRunString(L, std::string("\x1bLua"), "=bin", &err));
    CHECK(ui::luaRunFile(L, read, "ui/shop.lua") && !ui::luaRunFile(L, read, "ui/none.lua", &err));
    lua_close(L);
}


// ---- UI meta layer: engine/ui/lib/meta.lua and the screen templates compile; JSON <-> Lua round trip
TEST(ui_lua_meta_and_templates) {
    auto readFile = [](const std::string& p, std::string& out) {
        std::ifstream f(p, std::ios::binary);
        if (!f) return false;
        std::stringstream ss; ss << f.rdbuf(); out = ss.str();
        return true;
    };
    const std::string root = AIVERSE_SOURCE_DIR;
    lua_State* L = luaL_newstate();
    std::string code, err;
    CHECK(readFile(root + "/engine/assets/ui/lib/meta.lua", code));
    CHECK(luaL_loadbufferx(L, code.data(), code.size(), "@meta.lua", "t") == LUA_OK);
    lua_settop(L, 0);
    int scripts = 0;
    for (auto& e : std::filesystem::directory_iterator(root + "/engine/ui/templates")) {
        if (e.path().extension() != ".rml") continue;
        std::string rml;
        CHECK(readFile(e.path().string(), rml));
        for (size_t at = rml.find("<script>"); at != std::string::npos; at = rml.find("<script>", at + 1)) {
            const size_t end = rml.find("</script>", at);
            std::string body = rml.substr(at + 8, end - at - 8);
            for (size_t k = body.find("$NAME"); k != std::string::npos; k = body.find("$NAME")) body.replace(k, 5, "x");
            const bool ok = luaL_loadbufferx(L, body.data(), body.size(), e.path().filename().string().c_str(), "t") == LUA_OK;
            if (!ok) std::printf("    %s\n", lua_tostring(L, -1));
            CHECK(ok);
            lua_settop(L, 0);
            ++scripts;
        }
    }
    CHECK(scripts >= 6);
    // JSON round trip: integers stay integers, floats floats, arrays arrays, keys sorted
    Json j = Json::parse(R"({"b": [1, 2, 3], "a": {"x": 1.5, "y": true, "s": "привет"}, "e": {}})");
    ui::luaPushJson(L, j);
    Json back = ui::luaToJson(L, -1);
    CHECK(back["b"].isArray() && back["b"].items().size() == 3 && back["b"].items()[2].numberLiteral() == "3");
    CHECK(back["a"]["x"].numberLiteral() == "1.5" && back["a"].getBool("y") && back["a"].getStr("s") == "привет");
    CHECK(back.members().front().first == "a");
    lua_close(L);
}

// core.ratio with a zero denominator raises a Lua error instead of dividing by zero.
TEST(script_core_ratio_zero_denominator) {
    const char* source = R"(
      function on_start()
        assert(core.ratio(1, 2) == fx("0.5"))
        assert(not pcall(core.ratio, 1, 0))
        state.done = true
      end
    )";
    Json rules = Json::parse(R"({"victory":{"mode":"survive","seconds":600},"types":{"pawn":{"move":{"speed":1,"radius":1}}}})");
    Json scripts = Json::array(), sources = Json::object();
    scripts.push(Json::string("scripts/test.lua")); sources.set("scripts/test.lua", Json::string(source));
    rules.set("scripts", scripts); rules.set("$scriptSources", sources);
    Json map = Json::parse(R"({"size":[8,8],"players":[{},{}]})");
    auto s = std::make_unique<Simulation>(SimConfig{}, std::make_unique<game::GameCore>());
    s->setup(rules, map);
    for (int i = 0; i < 3; ++i) s->step();
    for (auto& e : mod(*s).scripts()->log()) if (e.error) std::printf("%s\n", e.text.c_str());
    CHECK(mod(*s).scripts()->errorCount() == 0);
}

TEST(script_territory_brush_frontier_and_placement) {
    const char* source = R"(
      function on_start()
        assert(game.territory_at(-1, 2) == nil)
        assert(game.paint_territory(1, fx("2.5"), fx("2.5"), 1) == 5)
        assert(game.territory_count(1) == 5)
        local f = game.frontier(1)
        assert(#f == 12)
        assert(game.paint_territory(2, fx("2.5"), fx("2.5"), 0) == 1)
        assert(game.territory_count(1) == 4 and game.territory_count(2) == 1)
        assert(game.territory_at(fx("2.5"), fx("2.5")) == 2)
        assert(game.paint_territory(1, fx("6.5"), fx("6.5"), 0, true) == 0)
        local a = game.units{type="pawn"}
        assert(game.set_position(a[1], fx("3.25"), fx("3.25")))
        assert(game.set_position(a[2], fx("3.25"), fx("3.25")))
        assert(not game.set_position(a[1], -1, 3))
        assert(not game.set_position(-1, 2, 2))
        state.a = a[1]
      end
      on("tick", function(tick)
        if tick > 1 then
          local x,z = game.pos(state.a)
          assert(x == fx("3.25") and z == fx("3.25"))
        end
      end)
    )";
    Json rules = Json::parse(R"({"victory":{"mode":"survive","seconds":600},
      "territory":{"startRadius":0,"startFromRegions":false},"movement":{"avoidance":"none"},
      "types":{"pawn":{"move":{"speed":1,"radius":1}}}})");
    Json scripts = Json::array(), sources = Json::object();
    scripts.push(Json::string("scripts/test.lua")); sources.set("scripts/test.lua", Json::string(source));
    rules.set("scripts",scripts); rules.set("$scriptSources",sources);
    Json map = Json::parse(R"({"size":[8,8],"players":[{},{}],"entities":[
      {"type":"pawn","owner":1,"pos":[1,1]},{"type":"pawn","owner":2,"pos":[6,6]}]})");
    auto make = [&]() {
        auto s=std::make_unique<Simulation>(SimConfig{},std::make_unique<game::GameCore>());
        s->setup(rules,map); return s;
    };
    auto a=make(), b=make();
    for(int i=0;i<20;++i) { a->step(); b->step(); }
    for(auto& e: mod(*a).scripts()->log()) if(e.error) std::printf("%s\n",e.text.c_str());
    CHECK(mod(*a).scripts()->errorCount()==0);
    CHECK(mod(*a).territoryOf(*a,1)==4);
    CHECK(mod(*a).territoryOf(*a,2)==1);
    CHECK(a->checksum()==b->checksum());
    SimSnapshot snap; b->saveState(snap);
    for(int i=0;i<20;++i) b->step();
    auto checksum=b->checksum(); b->loadState(snap);
    for(int i=0;i<20;++i) { a->step(); b->step(); }
    CHECK(b->checksum()==checksum && a->checksum()==b->checksum());
}

TEST(script_paint_layers_are_bounded_and_view_only) {
    Json rules=Json::parseFile(kSkirmish+"/rules.json");
    rules.set("viewScripts",Json::parse(R"(["scripts/view/paint.lua"])"));
    Json sources=Json::object();
    sources.set("scripts/view/paint.lua",Json::string(R"LUA(
local p=view.paint_layer{bounds={0,0,96,64},resolution=768,color={0.2,0.5,1}}
p:stroke(10,10,14,12,{radius=0.8,softness=0.1})
assert(not pcall(function() view.paint_layer{bounds={0,0,0,64}} end))
assert(not pcall(function() view.paint_layer{bounds={0,0,96,64},resolution=0/0} end))
assert(not pcall(function() p:stroke(0,0,1,1,{radius=-1}) end))
local t=view.paint_layer{bounds={0,0,64,48},source="territory",owner=1}
assert(not pcall(function() t:stroke(0,0,1,1,{}) end))
local d=view.paint_layer{bounds={0,0,4,4}}
d:destroy()
local texture=view.render_texture{width=256,height=128}
texture:stroke(2,3,50,60,{radius=8})
local copy=view.render_texture{width=256,height=128}
copy:copy_from(texture)
assert(not pcall(function() texture:copy_from(copy) end))
local display=view.paint_layer{bounds={0,0,96,64},texture=texture}
assert(not pcall(function() display:stroke(0,0,1,1,{}) end))
view.on_frame(function(dt) p:clear();p:stroke(20,20,21,21,{radius=1}) end)
)LUA"));
    rules.set("$scriptSources",sources);
    Json map=Json::parseFile(kSkirmish+"/maps/valley.json");
    Simulation sim(SimConfig{},std::make_unique<game::GameCore>());sim.setup(rules,map);
    const auto hash=sim.checksum();game::ViewScripts view;
    CHECK(view.load(sim,rules,map,1));
    for(auto& e:view.log())if(e.error)std::printf("paint error: %s\n",e.text.c_str());
    CHECK(view.log().empty());
    auto layers=view.paintLayers();CHECK(layers->layers.size()==5);
    auto& layer=layers->layers.begin()->second;
    CHECK(layer.width==768&&layer.height==512);
    CHECK(layer.strokes.size()==1);
    CHECK(std::abs(layer.strokes[0].radius-0.8f/64)<0.00001f);
    view.update(sim,0.016f);CHECK(layer.clear&&layer.strokes.size()==1);
    CHECK(sim.checksum()==hash);
    CHECK(view.load(sim,rules,map,1));CHECK(view.paintLayers()!=layers);
}


TEST(script_attack_event_is_visual_only) {
    Json rules=Json::parse(R"({"victory":{"mode":"survive","seconds":600},"types":{"pawn":{"health":{"max":40},"move":{"speed":1}}}})");
    Json files=Json::array(), sources=Json::object(); files.push(Json::string("scripts/test.lua"));
    sources.set("scripts/test.lua",Json::string(R"(
      on('tick',function(t)
        local u=game.units{type='pawn'}
        assert(not game.attack_event(-1,u[1]))
        assert(not game.attack_event(u[1],-1))
        local hp=game.hp(u[2])
        assert(game.attack_event(u[1],u[2]))
        assert(game.hp(u[2])==hp)
      end)
    )"));
    rules.set("scripts",files);rules.set("$scriptSources",sources);
    Json map=Json::parse(R"({"size":[8,8],"players":[{},{}],"entities":[{"type":"pawn","owner":1,"pos":[1,1]},{"type":"pawn","owner":2,"pos":[6,6]}]})");
    Simulation sim(SimConfig{},std::make_unique<game::GameCore>());sim.setup(rules,map);sim.step();
    CHECK(mod(sim).scripts()->errorCount()==0);
    int cues=0;for(const auto& e:sim.events())if(e.type==game::kEvAttack){++cues;CHECK(e.value==-1);}
    CHECK(cues==1);
}

#include "engine/view/game/RegionSwipe.h"
TEST(region_swipe_commands_and_cancellation) {
    Json rules=Json::parse(R"({"victory":{"mode":"survive","seconds":600},"types":{"base":{"tags":["zone"],"structure":true,"abilities":[{"id":"send","target":"point","range":100,"effects":[]}]}}})");
    Json map=Json::parse(R"({"size":[6,4],"regions":{"rows":["AABBCC","AABBCC","AABBCC","AABBCC"],"names":{"A":"a","B":"b","C":"c"}},"players":[{},{}],"entities":[{"type":"base","owner":1,"pos":[1,1]},{"type":"base","owner":1,"pos":[3,1]},{"type":"base","owner":2,"pos":[5,1]}]})");
    Simulation sim(SimConfig{},std::make_unique<game::GameCore>());sim.setup(rules,map);
    game::RegionSwipe swipe;
    swipe.configure(Json::parse(R"({"controls":{"mode":"regionSwipe","anchorTag":"zone","dispatchAbilities":["send","send","send"]}})"));
    swipe.refresh(sim,mod(sim),1);const auto checksum=sim.checksum();
    std::vector<Command> cmds;
    swipe.begin({1,0,1});swipe.move({3,0,1});CHECK(swipe.sources.size()==2);
    swipe.move({5,0,1});CHECK(swipe.valid());swipe.release(1,[&](Command c){cmds.push_back(c);});
    CHECK(cmds.size()==2);CHECK(cmds[0].type==game::kCmdAbility);CHECK(cmds[0].point.x==Real::fromInt(5));
    CHECK(sim.checksum()==checksum);CHECK(swipe.arrows.size()==2);
    swipe.begin({1,0,1});swipe.release(2,[&](Command c){cmds.push_back(c);});CHECK(cmds.size()==2);
    swipe.begin({1,0,1});swipe.cursor={-1,0,-1};CHECK(!swipe.valid());swipe.release(2,[&](Command c){cmds.push_back(c);});CHECK(cmds.size()==2);
    swipe.begin({5,0,1});CHECK(!swipe.dragging);
    swipe.begin({1,0,1});swipe.move({5,0,1});swipe.cancel();CHECK(swipe.sources.empty());
}

TEST(region_dispatch_preview_nearest_percentage) {
    auto sim=makeSimJson(R"({"victory":{"mode":"survive","seconds":600},"types":{"base":{"structure":true,"tags":["zone"],"abilities":[{"id":"send","target":"point","range":100,"effects":[]}]},"soldier":{"tags":["soldier"],"hp":40}}})",
        R"({"size":[6,4],"regions":{"rows":["AAABBB","AAABBB","AAABBB","AAABBB"]},"players":[{},{}],"entities":[{"type":"base","owner":1,"pos":[1,2]},{"type":"base","owner":2,"pos":[4,2]},{"type":"soldier","owner":1,"pos":[0.5,1.5]},{"type":"soldier","owner":1,"pos":[1.5,1.5]},{"type":"soldier","owner":1,"pos":[2.5,1.5]}]})",3);
    auto& grid=mod(*sim).state(*sim).grid;grid.territory.resize(24);
    for(int c=0;c<24;++c)grid.territory[size_t(c)]=c%6<3?1:2;
    game::RegionSwipe swipe;swipe.configure(Json::parse(R"({"controls":{"mode":"regionSwipe","anchorTag":"zone","unitTag":"soldier","dispatchAbilities":["send","send","send"]}})"));
    swipe.refresh(*sim,mod(*sim),1);auto hash=sim->checksum();swipe.begin({1,0,2});swipe.move({4,0,2});
    CHECK(swipe.preview().size()==1);CHECK(swipe.preview()[0].x==Real::fromRatio(5,2));
    swipe.ratio=100;CHECK(swipe.preview().size()==2);CHECK(swipe.count()==2);CHECK(sim->checksum()==hash);
    swipe.cancel();CHECK(swipe.preview().empty());
}

TEST(region_dispatch_preview_excludes_accepted) {
    auto sim=makeSimJson(R"({"victory":{"mode":"survive","seconds":600},"types":{"base":{"structure":true,"tags":["zone"],"abilities":[{"id":"send","target":"point","range":100,"effects":[]}]},"soldier":{"tags":["soldier"],"hp":40}}})",
        R"({"size":[6,4],"regions":{"rows":["AAABBB","AAABBB","AAABBB","AAABBB"]},"players":[{},{}],"entities":[{"type":"base","owner":1,"pos":[1,2]},{"type":"base","owner":2,"pos":[4,2]},{"type":"soldier","owner":1,"pos":[0.5,1.5]},{"type":"soldier","owner":1,"pos":[1.5,1.5]},{"type":"soldier","owner":1,"pos":[2.5,1.5]}]})",3);
    auto& grid=mod(*sim).state(*sim).grid;grid.territory.resize(24);
    for(int c=0;c<24;++c)grid.territory[size_t(c)]=c%6<3?1:2;
    game::RegionSwipe swipe;swipe.configure(Json::parse(R"({"controls":{"mode":"regionSwipe","anchorTag":"zone","unitTag":"soldier","orderTargetCellVariablePrefix":"dispatch_","dispatchAbilities":["send","send","send"]}})"));
    swipe.refresh(*sim,mod(*sim),1);auto hash=sim->checksum();swipe.begin({1,0,2});swipe.move({4,0,2});
    CHECK(swipe.preview().size()==1);CHECK(swipe.preview()[0].x==Real::fromRatio(5,2));
    CHECK(sim->checksum()==hash);
    const auto sent=swipe.preview()[0].entity;
    game::triggerState(sim->world()).vars["dispatch_"+std::to_string(sent.index)]=Real::fromInt(17);
    sim->step();swipe.refresh(*sim,mod(*sim),1);
    CHECK(swipe.accepted().size()==1);CHECK(swipe.accepted()[0].entity==sent);
    CHECK(swipe.preview().size()==1);CHECK(swipe.preview()[0].x==Real::fromRatio(3,2));
    CHECK(swipe.preview()[0].entity!=sent);CHECK(swipe.count()==1);
    swipe.cancel();CHECK(swipe.accepted().empty());CHECK(swipe.preview().empty());
}


TEST(region_shared_anchor_selects_local_owner) {
    auto sim=makeSimJson(R"({"victory":{"mode":"survive","seconds":600},"types":{"base":{"structure":true,"tags":["zone"],"abilities":[{"id":"send","target":"point","range":100,"effects":[]}]}}})",
        R"({"size":[6,4],"regions":{"rows":["AAABBB","AAABBB","AAABBB","AAABBB"]},"players":[{},{}],"entities":[{"type":"base","owner":1,"pos":[1,2]},{"type":"base","owner":2,"pos":[2,2]},{"type":"base","owner":0,"pos":[4,2]}]})",3);
    game::RegionSwipe swipe;swipe.configure(Json::parse(R"({"controls":{"mode":"regionSwipe","anchorTag":"zone","sharedRegionInfoKey":"shared","dispatchAbilities":["send","send","send"]}})"));
    for(uint8_t player:{1,2}){
        swipe.refresh(*sim,mod(*sim),player);swipe.begin({1,0,2});
        CHECK(swipe.dragging);CHECK(swipe.anchors.at(swipe.sources[0]).owner==player);
        CHECK(swipe.infoKey()=="shared");swipe.move({4,0,2});
        int commands=0;swipe.release(0,[&](Command c){++commands;CHECK(sim->world().get<Owner>(c.units[0]).player==player);});
        CHECK(commands==1);
    }
    auto& grid=mod(*sim).state(*sim).grid;grid.territory.assign(24,2);grid.territory[0]=1;
    swipe.refresh(*sim,mod(*sim),1);
    auto a=swipe.anchors.at(swipe.region(1,2));auto flag=swipe.controlFlagPoint(a);
    CHECK(flag.x==.5f&&flag.z==.5f);CHECK(a.point.x==1&&a.point.z==2);
}


#include "engine/view/game/ScriptHud.h"
TEST(script_hud_player_binding_and_invalid_option) {
    auto sim=makeSimJson(R"({"playerAbilities":[{"id":"choose","target":"none","effects":[]}],"types":{"unit":{"hp":10}}})",
        R"({"size":[4,4],"players":[{},{}]})",3);
    const auto manifest=Json::parse(R"({"scriptHudOptions":{"cards":[{"label":"card","description":"tip"}]},
        "scriptHud":[{"title":"title","visibleVar":"open_{player}","items":[
        {"optionVar":"choice_{player}","options":"cards","ability":"choose","enabledVar":"ready_{player}","args":{"gold":"gold_{player}"}}]}]})");
    i18n::Localization loc;loc.addTable("en",Json::parse(R"({"title":"Draft","card":"Buy {gold}","tip":"A card"})"));loc.setLanguage("en");
    game::triggerState(sim->world()).vars["open_1"]=1_fx;game::triggerState(sim->world()).vars["choice_1"]=1_fx;game::triggerState(sim->world()).vars["gold_1"]=110_fx;
    const auto hash=sim->checksum();
    auto panels=game::scriptHud(manifest,game::triggerState(std::as_const(sim->world())),mod(*sim).rules(),1,loc);
    CHECK(panels.size()==1);CHECK(panels[0].items.size()==1);
    CHECK(panels[0].items[0].label=="Buy 110");CHECK(!panels[0].items[0].enabled);CHECK(panels[0].items[0].ability==0);
    CHECK(game::scriptHud(manifest,game::triggerState(std::as_const(sim->world())),mod(*sim).rules(),2,loc).empty());CHECK(sim->checksum()==hash);
    game::triggerState(sim->world()).vars["choice_1"]=99_fx;CHECK(game::scriptHud(manifest,game::triggerState(std::as_const(sim->world())),mod(*sim).rules(),1,loc).empty());
    CHECK(game::scriptHudAbility(manifest,"choose"));CHECK(!game::scriptHudAbility(manifest,"other"));
}

TEST(script_hud_targeted_action_binding) {
    auto sim=makeSimJson(R"({"playerAbilities":[{"id":"strike","target":"point","effects":[]}],"types":{"unit":{"hp":10}}})",
        R"({"size":[4,4],"players":[{},{}]})",3);
    const auto manifest=Json::parse(R"({"scriptHud":[{"title":"Support","items":[{"label":"Strike","ability":"strike"},{"label":"Status"}]}]})");
    i18n::Localization loc;
    const auto hash=sim->checksum();
    const auto panels=game::scriptHud(manifest,game::triggerState(std::as_const(sim->world())),mod(*sim).rules(),1,loc);
    CHECK(panels.size()==1);CHECK(panels[0].items[0].pointTarget);CHECK(panels[0].items[0].ability==0);
    CHECK(!panels[0].items[1].pointTarget);CHECK(panels[0].items[1].ability==-1);CHECK(sim->checksum()==hash);
}

TEST(script_hud_card_layout_and_cooldown) {
    auto sim=makeSimJson(R"({"types":{"unit":{"hp":10}}})",R"({"size":[4,4],"players":[{},{}]})",3);
    const auto manifest=Json::parse(R"({"scriptHud":[{"layout":"cards","items":[{"label":"Choice","image":"ui/card.png"}]},{"layout":"support","items":[{"label":"Support","cooldownVar":"left_{player}","durationVar":"total_{player}"}]}]})");
    game::triggerState(sim->world()).vars["left_1"]=15_fx;game::triggerState(sim->world()).vars["total_1"]=30_fx;
    i18n::Localization loc;loc.addTable("en",Json::parse(R"({"hud.ready":"Ready","hud.cooldown_seconds":"{seconds}s"})"));loc.setLanguage("en");
    const auto hash=sim->checksum();auto panels=game::scriptHud(manifest,game::triggerState(std::as_const(sim->world())),mod(*sim).rules(),1,loc);
    CHECK(panels[0].layout=="support");CHECK(panels[0].items[0].progress==.5f);CHECK(panels[0].items[0].status=="15s");
    CHECK(panels[1].items[0].image=="ui/card.png");CHECK(sim->checksum()==hash);
    game::triggerState(sim->world()).vars["left_1"]=0_fx;game::triggerState(sim->world()).vars["total_1"]=0_fx;
    panels=game::scriptHud(manifest,game::triggerState(std::as_const(sim->world())),mod(*sim).rules(),1,loc);
    CHECK(panels[0].items[0].progress==1.f);CHECK(panels[0].items[0].status=="Ready");
}

#if defined(AIVERSE_TESTS_EDITOR_CORE)
#include "apps/editor/core/Net.h"
TEST(editor_mcp_ports_are_unique_and_route_to_the_right_listener) {
    using namespace aiverse::editor::net;
    LineServer first, second, third, exact;
    CHECK(first.listen(0));
    if (!first.listening()) return;
    CHECK(first.port() > 0);
    CHECK(!exact.listen(first.port()));
    CHECK(second.listenAvailable(first.port()));
    CHECK(third.listenAvailable(first.port()));
    CHECK(second.port() > 0 && second.port() != first.port());
    CHECK(third.port() > 0 && third.port() != first.port() && third.port() != second.port());
    for (LineServer* server : {&first, &second, &third}) {
        LineClient client;
        CHECK(client.connect(server->port()));
        CHECK(client.send("identify"));
        std::vector<LineServer::Msg> messages;
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        while (messages.empty() && std::chrono::steady_clock::now() < deadline) messages = server->poll();
        CHECK(messages.size() == 1);
        if (messages.size() != 1) continue;
        CHECK(messages[0].line == "identify");
        server->send(messages[0].client, std::to_string(server->port()));
        std::string reply;
        CHECK(client.recv(reply, 1000));
        CHECK(reply == std::to_string(server->port()));
    }
    CHECK(!exact.listen(-1));
    CHECK(!exact.listen(65536));
}
#endif

TEST(script_manual_layers_from_fixed_variables) {
    Json rules=Json::parseFile(kSkirmish+"/rules.json");
    rules.set("viewScripts",Json::parse(R"(["scripts/view/route.lua"])"));
    Json sources=Json::object();sources.set("scripts/view/route.lua",Json::string(R"LUA(
for owner=1,8 do view.paint_layer{bounds={0,0,64,48},source='territory',owner=owner} end
-- Cached ground decals; rebuild only after an authoritative route revision.
local ties=view.paint_layer{bounds={0,0,96,64},resolution=1536,color={0.23,0.18,0.13},opacity=0.85,border=0,lift=0.12}
local rails=view.paint_layer{bounds={0,0,96,64},resolution=1536,color={0.63,0.64,0.57},opacity=0.9,border=0,lift=0.14}
local revision,index,count=-1,1,0
view.on_frame(function()
 local nextRevision=game.var('rail_revision'):int()
 if nextRevision~=revision then revision=nextRevision;ties:clear();rails:clear();index=1;count=game.var('rail_count'):int() end
 -- Bound uploads even when a large connected network changes at once.
 for i=index,math.min(index+127,count) do
  local a,b=game.var('rail_a_'..i):int(),game.var('rail_b_'..i):int()
  local x,z=a%96+0.5,math.floor(a/96)+0.5
  local xx,zz=b%96+0.5,math.floor(b/96)+0.5
  local dx,dz=xx-x,zz-z;local nx,nz=-dz*0.13,dx*0.13
  rails:stroke(x+nx,z+nz,xx+nx,zz+nz,{radius=0.045,softness=0.015})
  rails:stroke(x-nx,z-nz,xx-nx,zz-nz,{radius=0.045,softness=0.015})
  for _,t in ipairs({0.25,0.75}) do
   local cx,cz=x+dx*t,z+dz*t
   ties:stroke(cx-nx*1.6,cz-nz*1.6,cx+nx*1.6,cz+nz*1.6,{radius=0.055,softness=0.015})
  end
 end
 index=math.min(count+1,index+128)
end)

)LUA"));rules.set("$scriptSources",sources);
    Json map=Json::parseFile(kSkirmish+"/maps/valley.json");
    Simulation sim(SimConfig{},std::make_unique<game::GameCore>());sim.setup(rules,map);
    auto& vars=game::triggerState(sim.world()).vars;
    vars["rail_revision"]=1_fx;vars["rail_count"]=1_fx;vars["rail_a_1"]=970_fx;vars["rail_b_1"]=971_fx;
    game::ViewScripts view;CHECK(view.load(sim,rules,map,1));view.update(sim,.016f);
    for(auto& e:view.log())if(e.error)std::printf("route view error: %s\n",e.text.c_str());
    CHECK(view.log().empty());CHECK(view.paintLayers()->layers.size()==10);
    if(view.paintLayers()->layers.empty())return;
    auto& last=view.paintLayers()->layers.rbegin()->second;CHECK(last.strokes.size()==2);
    view.update(sim,.016f);CHECK(last.strokes.size()==2);
    vars["rail_revision"]=2_fx;vars["rail_count"]=0_fx;view.update(sim,.016f);CHECK(last.strokes.empty());
}

#include "apps/editor/core/BuildFixes.h"
TEST(atlas_build_resize_fixes_preserve_rules_and_fit) {
    using namespace aiverse::atlas;
    std::vector<SourceImage> images = {
        atlasSrc("ui/big.png", atlasTestImage(80, 80, 0, 0, 80, 80, 1)),
        atlasSrc("ui/other.png", atlasTestImage(80, 80, 0, 0, 80, 80, 2)),
        {"ui/broken.png", "invalid image"}
    };
    auto cfg = atlasCfg(R"({"atlas":{"maxPage":256}})");
    AtlasOutput before;
    CHECK(buildAtlas(images, cfg, before));
    CHECK(before.stats.resizeFixes.size() == 2);
    CHECK(before.stats.resizeFixes.at("ui/big.png") == 64);
    const Json excluded = before.stats.toJson()["excluded"];
    const Json rules = Json::parse(R"([{"match":"ui/*","maxSize":1024},{"match":"ui/big.png","scale":0.8,"level":7},{"match":"sound/*","level":2},{"match":"sound/*","exclude":true}])");
    const Json fixed = editor::atlasSizeFixRules(rules, excluded);
    CHECK(fixed.size() == 5);
    CHECK(fixed[0].getStr("match") == "ui/big.png");
    CHECK(fixed[0]["maxSize"].integer() == 64);
    CHECK(fixed[0]["level"].integer() == 7);
    CHECK(!fixed[0].has("scale"));
    CHECK(fixed[2].getStr("match") == "ui/*");
    CHECK(fixed[4].getBool("exclude"));
    CHECK(editor::atlasSizeFixRules(fixed, excluded).dump() == fixed.dump());
    // Oversized images become eligible at the proposed size; corrupt inputs stay excluded.
    images[0] = atlasSrc("ui/big.png", atlasTestImage(64, 64, 0, 0, 64, 64, 1));
    images[1] = atlasSrc("ui/other.png", atlasTestImage(64, 64, 0, 0, 64, 64, 2));
    AtlasOutput after;
    CHECK(buildAtlas(images, cfg, after));
    CHECK(after.stats.atlased == 2);
    CHECK(after.stats.resizeFixes.empty());
    CHECK(after.stats.excluded.size() == 1);
}

#include "tools/aiversebuild/UiSpriteSheets.h"
TEST(ui_spritesheet_build_protection) {
    const auto paths = build::uiSpriteSheetImages(R"css(
        /* @spritesheet ignored { src: bad.png; } */
        @spritesheet cards { src: art/cards.png; blue: 0px 0px 520px 756px; }
        @spritesheet buttons { src: url('../shared/buttons.png'); normal: 0 0 10 20; }
        @spritesheet quoted { src: "art/with space.png"; a: 0 0 1 1; }
        body { background: url(unrelated.png); }
    )css", "ui/custom.rcss");
    CHECK(paths.size() == 3);
    CHECK(paths[0] == "ui/art/cards.png");
    CHECK(paths[1] == "shared/buttons.png");
    CHECK(paths[2] == "ui/art/with space.png");
}

TEST(view_script_targeting_context_is_local) {
    Json rules=Json::parseFile(kSkirmish+"/rules.json");
    rules.set("viewScripts",Json::parse(R"(["scripts/view/target.lua"])"));
    Json sources=Json::object();sources.set("scripts/view/target.lua",Json::string(R"LUA(
local layer=view.paint_layer{bounds={0,0,4,4}}
layer:set_opacity(0.4)
view.on_frame(function()
 local t=view.targeting()
 if t.active then assert(t.ability=='probe' and t.x==12.5 and t.z==8 and t.overWorld);view.notice('active')
 else view.notice('inactive') end
end)
)LUA"));rules.set("$scriptSources",sources);
    Json map=Json::parseFile(kSkirmish+"/maps/valley.json");
    Simulation sim(SimConfig{},std::make_unique<game::GameCore>());sim.setup(rules,map);
    game::ViewScripts view;CHECK(view.load(sim,rules,map,1));
    view.setTargeting({"probe",12.5f,8.f,true,true});view.update(sim,.016f);
    auto messages=view.takeRequests();CHECK(messages.size()==1);if(!messages.empty())CHECK(messages[0].text=="active");
    view.setTargeting({});view.update(sim,.016f);
    messages=view.takeRequests();CHECK(messages.size()==1);if(!messages.empty())CHECK(messages[0].text=="inactive");
    CHECK(view.log().empty());
    CHECK(std::abs(view.paintLayers()->layers.begin()->second.opacity-.4f)<.0001f);
}

#include "engine/game/InitialVars.h"
TEST(script_initial_vars_setup_validation_and_hash) {
    const Json rules = Json::parseFile(kSkirmish + "/rules.json");
    Json map = Json::parseFile(kSkirmish + "/maps/valley.json");
    map.set("initialVars", Json::parse(R"({"loadout.support":2,"keep":4})"));
    game::mergeInitialVars(map, Json::parse(R"({"loadout.support":3,"card_1":7})"));
    CHECK(map["initialVars"].getInt("keep") == 4);
    auto run = [&](const Json& m) {
        auto sim = std::make_unique<Simulation>(SimConfig{}, std::make_unique<game::GameCore>());
        sim->setup(rules, m);
        CHECK(game::triggerState(sim->world()).vars.at("loadout.support") == Real::fromInt(3));
        for (int i = 0; i < 20; ++i) sim->step();
        return sim->checksum();
    };
    const auto first = run(map); CHECK(first == run(map));
    Json changed = map; game::mergeInitialVars(changed, Json::parse(R"({"card_1":8})"));
    CHECK(first != run(changed));
    for (const auto* bad : {R"([])", R"({"":1})", R"({"x":1.5})", R"({"x":true})", R"({"x":1000001})", R"({"bad key":1})"}) {
        const Json before = map; bool rejected = false;
        try { game::mergeInitialVars(map, Json::parse(bad)); } catch (const std::exception&) { rejected = true; }
        CHECK(rejected); CHECK(map == before);
    }
}

TEST(region_swipe_single_unit_command) {
    auto sim=makeSimJson(R"({"victory":{"mode":"survive","seconds":600},"types":{"base":{"structure":true,"tags":["zone"],"abilities":[{"id":"send","target":"point","range":100,"effects":[]}]},"elite":{"tags":["elite"],"hp":40,"abilities":[{"id":"solo","target":"point","range":100,"effects":[]}]}}})",
        R"({"size":[6,4],"regions":{"rows":["AABBCC","AABBCC","AABBCC","AABBCC"]},"players":[{},{}],"entities":[{"type":"base","owner":1,"pos":[1,2]},{"type":"base","owner":1,"pos":[3,2]},{"type":"base","owner":2,"pos":[5,2]},{"type":"elite","owner":1,"pos":[1,1]},{"type":"elite","owner":2,"pos":[5,1]}]})",3);
    game::RegionSwipe swipe;swipe.configure(Json::parse(R"({"controls":{"mode":"regionSwipe","anchorTag":"zone","singleUnitTag":"elite","singleUnitAbility":"solo","singleUnitRadius":0.6,"orderTargetCellVariablePrefix":"dispatch_","dispatchAbilities":["send","send","send"]}})"));
    swipe.refresh(*sim,mod(*sim),1);auto hash=sim->checksum();
    swipe.begin({1,0,1});swipe.move({3,0,1});swipe.move({5,0,2});
    CHECK(swipe.valid());CHECK(swipe.sources.size()==1);CHECK(swipe.preview().size()==1);
    const auto caster=swipe.preview()[0].entity;
    swipe.ratio=35;CHECK(swipe.count()==1);swipe.ratio=100;CHECK(swipe.count()==1);
    std::vector<Command> cmds;swipe.release(1,[&](Command c){cmds.push_back(c);});
    CHECK(cmds.size()==1);CHECK(cmds[0].units.size()==1);CHECK(cmds[0].units[0]==caster);CHECK(cmds[0].param==0);
    CHECK(cmds[0].point.x==Real::fromInt(5));CHECK(swipe.arrows[0].from.z==1);CHECK(sim->checksum()==hash);
    // A same-tick refresh must invalidate both preview selection and accepted orders.
    game::triggerState(sim->world()).vars["dispatch_"+std::to_string(caster.index)]=Real::fromInt(18);
    swipe.refresh(*sim,mod(*sim),1);swipe.begin({1,0,1});swipe.move({5,0,2});
    CHECK(!swipe.valid());CHECK(swipe.preview().empty());CHECK(swipe.accepted().size()==1);
    swipe.release(2,[&](Command c){cmds.push_back(c);});CHECK(cmds.size()==1);
    swipe.begin({5,0,1});CHECK(!swipe.dragging);
    swipe.begin({1,0,1});swipe.move({-1,0,-1});swipe.release(2,[&](Command c){cmds.push_back(c);});CHECK(cmds.size()==1);
    // Death during the gesture cancels instead of silently dispatching the region.
    swipe.begin({1,0,1});sim->world().get<game::Unit>(caster).hp=Real{};swipe.refresh(*sim,mod(*sim),1);
    CHECK(!swipe.dragging);swipe.move({5,0,2});swipe.release(2,[&](Command c){cmds.push_back(c);});CHECK(cmds.size()==1);
    // Away from the unit, ordinary multi-source region dispatch still applies.
    swipe.begin({1,0,3});swipe.move({3,0,3});swipe.move({5,0,3});
    CHECK(swipe.sources.size()==2);swipe.release(3,[&](Command c){cmds.push_back(c);});CHECK(cmds.size()==3);
}

TEST(region_swipe_connected_ownership_domains) {
    auto sim=makeSimJson(R"({"victory":{"mode":"survive","seconds":600},"types":{"base":{"structure":true,"tags":["zone"],"abilities":[{"id":"send","target":"point","range":100,"effects":[]}]},"soldier":{"tags":["soldier"],"hp":40}}})",
        R"({"size":[8,4],"regions":{"rows":["AABBCCDD","AABBCCDD","AABBCCDD","AABBCCDD"]},"players":[{},{}],"entities":[{"type":"base","owner":1,"pos":[0.5,0.5]},{"type":"base","owner":1,"pos":[2.5,0.5]},{"type":"base","owner":2,"pos":[4.5,0.5]},{"type":"base","owner":2,"pos":[6.5,0.5]},{"type":"soldier","owner":1,"pos":[1.5,1.5]},{"type":"soldier","owner":1,"pos":[3.5,1.5]}]})",3);
    auto& grid=mod(*sim).state(*sim).grid;grid.territory.resize(32);
    for(int c=0;c<32;++c)grid.territory[size_t(c)]=c%8<4?1:2;
    const auto original=grid.region;auto hash=sim->checksum();
    game::RegionSwipe swipe;swipe.configure(Json::parse(R"({"controls":{"mode":"regionSwipe","mergeConnectedTerritory":true,"anchorTag":"zone","unitTag":"soldier","dispatchAbilities":["send","send","send"]}})"));
    swipe.refresh(*sim,mod(*sim),1);
    CHECK(swipe.region(.5f,.5f)==swipe.region(2.5f,.5f));CHECK(swipe.region(4.5f,.5f)==swipe.region(6.5f,.5f));
    swipe.begin({.5f,0,.5f});swipe.move({2.5f,0,.5f});swipe.move({6.5f,0,.5f});CHECK(swipe.sources.size()==1);CHECK(swipe.valid());
    CHECK(swipe.count()==1);CHECK(swipe.preview()[0].x==Real::fromRatio(7,2));
    int commands=0;swipe.release(0,[&](Command){++commands;});CHECK(commands==1);CHECK(grid.region==original);CHECK(sim->checksum()==hash);
    // A lost bridge splits command domains even when original region IDs do not change.
    for(int z=0;z<4;++z)grid.territory[size_t(z*8+2)]=2;
    swipe.refresh(*sim,mod(*sim),1);CHECK(swipe.region(.5f,.5f)!=swipe.region(3.5f,.5f));
    // Unclaimed adjacent provinces are still separate targets.
    for(int c=0;c<32;++c)grid.territory[size_t(c)]=0;
    swipe.refresh(*sim,mod(*sim),1);CHECK(swipe.region(.5f,.5f)!=swipe.region(2.5f,.5f));
}

TEST(region_swipe_air_island_order) {
    auto sim=makeSimJson(R"({"victory":{"mode":"survive","seconds":600},"types":{"base":{"structure":true,"tags":["zone"],"abilities":[{"id":"send","target":"point","range":100,"effects":[]}]},"flyer":{"tags":["elite"],"move":{"speed":3,"layer":"air"},"hp":80,"abilities":[{"id":"solo","target":"point","range":100,"effects":[]}]},"tank":{"tags":["elite"],"hp":110,"abilities":[{"id":"solo","target":"point","range":100,"effects":[]}]}}})",
        R"({"size":[6,4],"regions":{"rows":["AABBCC","AABBCC","AABBCC","AABBCC"]},"players":[{},{}],"entities":[{"type":"base","owner":1,"pos":[1,2]},{"type":"base","owner":2,"pos":[5,2]},{"type":"flyer","owner":1,"pos":[1,1]},{"type":"tank","owner":1,"pos":[1,3]}]})",3);
    auto& grid=mod(*sim).state(*sim).grid;
    for(int z=0;z<4;++z)for(int x=2;x<4;++x)grid.region[size_t(z*6+x)]=-1;
    auto config=Json::parse(R"({"controls":{"mode":"regionSwipe","anchorTag":"zone","singleUnitTag":"elite","singleUnitAbility":"solo","singleUnitRadius":0.6,"singleUnitAirRoutes":true,"dispatchAbilities":["send","send","send"]}})");
    game::RegionSwipe swipe;swipe.configure(config);swipe.refresh(*sim,mod(*sim),1);
    auto hash=sim->checksum();swipe.begin({1,0,1});swipe.move({5,0,2});
    CHECK(swipe.valid());CHECK(swipe.count()==1);auto flyer=swipe.preview()[0].entity;
    int sent=0;swipe.release(0,[&](Command c){++sent;CHECK(c.units.size()==1&&c.units[0]==flyer);});CHECK(sent==1);
    swipe.begin({1,0,3});swipe.move({5,0,2});CHECK(!swipe.valid());CHECK(swipe.preview().empty());
    swipe.begin({1,0,1});swipe.move({3,0,2});CHECK(!swipe.valid());CHECK(sim->checksum()==hash);
    // A flyer can be selected and redirected while over water.
    sim->world().get<Transform>(flyer).pos.x=Real::fromInt(3);
    swipe.refresh(*sim,mod(*sim),1);swipe.begin({3,0,1});swipe.move({1,0,2});CHECK(swipe.valid());
    swipe.release(0,[&](Command c){++sent;CHECK(c.units[0]==flyer);});CHECK(sent==2);
    // Existing games retain their ground-connectivity restriction by default.
    auto controls=config["controls"];controls.set("singleUnitAirRoutes",Json::fromBool(false));config.set("controls",controls);swipe.configure(config);
    sim->world().get<Transform>(flyer).pos.x=Real::fromInt(1);
    swipe.refresh(*sim,mod(*sim),1);swipe.begin({1,0,1});swipe.move({5,0,2});CHECK(!swipe.valid());
}

TEST(script_air_position_over_water) {
    Json rules=Json::parse(R"({"victory":{"mode":"survive","seconds":600},"movement":{"avoidance":"none"},"types":{"air":{"move":{"speed":3,"layer":"air"}},"ground":{"move":{"speed":3}}}})");
    Json scripts=Json::array(),sources=Json::object();scripts.push(Json::string("probe.lua"));
    sources.set("probe.lua",Json::string(R"(
        function on_start()
            local a=game.units{type='air'}[1];local g=game.units{type='ground'}[1]
            assert(game.set_position(a,fx('3.5'),fx('1.5')))
            assert(not game.set_position(g,fx('3.5'),fx('1.5')))
            assert(not game.set_position(a,-1,1))
            assert(not game.set_position(a,8,1))
            local x,z=game.pos(a);assert(x==fx('3.5') and z==fx('1.5'))
        end
    )"));rules.set("scripts",scripts);rules.set("$scriptSources",sources);
    auto map=Json::parse(R"({"size":[8,4],"terrain":{"rows":["..~~~~..","..~~~~..","..~~~~..","..~~~~.."]},"players":[{},{}],"entities":[{"type":"air","owner":1,"pos":[1,1]},{"type":"ground","owner":1,"pos":[1,2]}]})");
    auto make=[&](){auto s=std::make_unique<Simulation>(SimConfig{},std::make_unique<game::GameCore>());s->setup(rules,map);return s;};
    auto a=make(),b=make();for(int i=0;i<20;++i){a->step();b->step();}
    CHECK(mod(*a).scripts()->errorCount()==0);CHECK(a->checksum()==b->checksum());
    SimSnapshot snap;a->saveState(snap);for(int i=0;i<20;++i)a->step();auto hash=a->checksum();
    a->loadState(snap);for(int i=0;i<20;++i)a->step();CHECK(a->checksum()==hash);
}

TEST(region_swipe_arrows_start_at_gesture) {
    Json rules=Json::parse(R"({"victory":{"mode":"survive","seconds":600},"types":{"base":{"tags":["zone"],"structure":true,"abilities":[{"id":"send","target":"point","range":100,"effects":[]}]}}})");
    Json map=Json::parse(R"({"size":[6,4],"regions":{"rows":["AABBCC","AABBCC","AABBCC","AABBCC"],"names":{"A":"a","B":"b","C":"c"}},"players":[{},{}],"entities":[{"type":"base","owner":1,"pos":[1,1]},{"type":"base","owner":1,"pos":[3,1]},{"type":"base","owner":2,"pos":[5,1]}]})");
    Simulation sim(SimConfig{},std::make_unique<game::GameCore>());sim.setup(rules,map);
    game::RegionSwipe swipe;
    swipe.configure(Json::parse(R"({"controls":{"mode":"regionSwipe","anchorTag":"zone","dispatchAbilities":["send","send","send"]}})"));
    swipe.refresh(sim,mod(sim),1);const auto checksum=sim.checksum();
    std::vector<Command> cmds;
    swipe.begin({0.5f,0,2.5f});swipe.move({2.5f,0,3.5f});CHECK(swipe.sources.size()==2);
    swipe.move({5,0,1});CHECK(swipe.valid());swipe.release(1,[&](Command c){cmds.push_back(c);});
    CHECK(cmds.size()==2);CHECK(cmds[0].type==game::kCmdAbility);CHECK(cmds[0].point.x==Real::fromInt(5));
    CHECK(sim.checksum()==checksum);CHECK(swipe.arrows.size()==2);
    CHECK(swipe.arrows[0].from.x==0.5f);CHECK(swipe.arrows[0].from.z==2.5f);
    CHECK(swipe.arrows[1].from.x==2.5f);CHECK(swipe.arrows[1].from.z==3.5f);
}

TEST(script_immutable_match_seed) {
    Json rules=Json::parse(R"({"victory":{"mode":"survive","seconds":600},"types":{"probe":{"hp":1}}})");
    Json scripts=Json::array(),sources=Json::object();scripts.push(Json::string("seed.lua"));
    sources.set("seed.lua",Json::string(R"(
        function on_start()
            state.seed=game.seed()
            assert(math.type(state.seed)=='integer')
            for i=1,100 do game.random(1000) end
            assert(game.seed()==state.seed)
        end
        on('tick',function() assert(game.seed()==state.seed) end)
    )"));rules.set("scripts",scripts);rules.set("$scriptSources",sources);
    auto map=Json::parse(R"({"size":[4,4],"players":[{},{}]})");
    for (uint64_t seed : {uint64_t(3),uint64_t(1)<<63,UINT64_MAX}) {
        auto checkedSources=sources;
        std::string checked=sources["seed.lua"].str();
        checked.insert(checked.find("state.seed=game.seed()"),
            "assert(tostring(game.seed())=='"+std::to_string(static_cast<int64_t>(seed))+"')\n");
        checkedSources.set("seed.lua",Json::string(checked));rules.set("$scriptSources",checkedSources);
        SimConfig cfg;cfg.seed=seed;
        Simulation sim(cfg,std::make_unique<game::GameCore>());sim.setup(rules,map);
        for(int i=0;i<3;++i)sim.step();
        CHECK(mod(sim).scripts()->errorCount()==0);
        SimSnapshot snap;sim.saveState(snap);
        for(int i=0;i<5;++i)sim.step();
        auto hash=sim.checksum();
        sim.loadState(snap);
        for(int i=0;i<5;++i)sim.step();
        CHECK(sim.checksum()==hash);
    }
}

// third_party/lua/lvm.c local change: a count-only hook is counted down inline. The hook must still fire
// exactly once per `count` instructions: with count 1 every instruction goes through luaG_traceexec (the
// unpatched path), so N instructions give N calls and count k must give floor(N / k) calls.
TEST(lua_count_hook_inline_countdown) {
    static int calls = 0;
    auto run = [](int count) {
        lua_State* L = luaL_newstate();
        calls = 0;
        lua_sethook(L, [](lua_State*, lua_Debug*) { ++calls; }, LUA_MASKCOUNT, count);
        const char* code = "local t, s = {}, 0 for i = 1, 3000 do t[i % 17] = i; s = s + (t[(i * 7) % 17] or 0) end "
                           "local function f(n) if n < 2 then return n end return f(n - 1) + f(n - 2) end return s + f(15)";
        if (luaL_loadstring(L, code) != LUA_OK || lua_pcall(L, 0, 1, 0) != LUA_OK) calls = -1;
        lua_close(L);
        return calls;
    };
    const int n = run(1);
    CHECK(n > 20000);
    for (int k : {2, 3, 7, 1000, 4096}) CHECK(run(k) == n / k);
}

// Sorted pairs (prelude): booleans, then numbers, then strings, each ascending; a table with only numbers or
// only strings is sorted with the native comparison (same order).
TEST(script_sorted_pairs_order) {
    Json rules=Json::parse(R"({"victory":{"mode":"survive","seconds":600},"types":{"probe":{"hp":1}}})");
    Json scripts=Json::array(),sources=Json::object();scripts.push(Json::string("pairs.lua"));
    sources.set("pairs.lua",Json::string(R"(
        local function keys(t) local out = {} for k in pairs(t) do out[#out + 1] = tostring(k) end return table.concat(out, ",") end
        function on_start()
            local ints = {} for i = 1, 200 do ints[(i * 7919) % 1009 - 500] = i end
            local list, last = {}, nil
            for k in pairs(ints) do assert(last == nil or last < k); last = k; list[#list + 1] = k end
            assert(#list == 200)
            assert(keys({b = 1, a = 2, ab = 3, [""] = 4, B = 5}) == ",B,a,ab,b")
            assert(keys({[3] = 1, [-2] = 1, x = 1, [true] = 1, [false] = 1, [10] = 1, a = 1}) == "false,true,-2,3,10,a,x")
            assert(keys({[2] = 1, [1] = 1, z = 1}) == "1,2,z")
            assert(keys({}) == "")
            local ok, err = pcall(pairs, {[{}] = 1}); assert(not ok and err:find("pairs: table keys have no deterministic order", 1, true))
            ok, err = pcall(pairs, 5); assert(not ok and err:find("pairs: table expected, got number", 1, true))
            local t = setmetatable and {} or {}; t[1] = "a"; t[2] = "b"; local n = 0
            for k, v in pairs(t) do n = n + 1; assert(t[k] == v) end; assert(n == 2)
            assert(table.count({}) == 0 and table.count({1, 2, x = 3, [true] = 4}) == 4 and not pcall(table.count, 1))
        end
    )"));rules.set("scripts",scripts);rules.set("$scriptSources",sources);
    auto map=Json::parse(R"({"size":[4,4],"players":[{},{}]})");
    Simulation sim({},std::make_unique<game::GameCore>());sim.setup(rules,map);
    sim.step();
    CHECK(mod(sim).scripts()->errorCount()==0);
}

// f32 / f64 bit-pattern arithmetic (ScriptIeee.cpp): known IEEE results, canonical NaN, argument checks,
// a simulation script using them deterministically, and a differential run against the host's IEEE operations.
TEST(script_ieee_bit_patterns) {
    Json rules=Json::parse(R"({"victory":{"mode":"survive","seconds":600},"types":{"probe":{"hp":1}}})");
    Json scripts=Json::array(),sources=Json::object();scripts.push(Json::string("ieee.lua"));
    sources.set("ieee.lua",Json::string(R"(
        function on_start()
            local one,two=0x3f800000,0x40000000
            assert(f32.add(0x3dcccccd,0x3e4ccccd)==0x3e99999a)          -- 0.1f+0.2f
            assert(f32.div(one,0x40400000)==0x3eaaaaab)                 -- 1/3
            assert(f32.sqrt(two)==0x3fb504f3)
            assert(f32.sub(one,one)==0 and f32.mul(0x80000000,one)==0x80000000)
            assert(f32.mul(0x00800000,0x3f000000)==0x00400000)          -- subnormal result kept
            assert(f32.add(one,0x33800000)==one and f32.add(one,0x33800001)==0x3f800001) -- ties to even
            assert(f32.fromint(16777217)==0x4b800000 and f32.fromint(-3)==0xc0400000)
            assert(f32.div(0,0)==0x7fc00000 and f32.sqrt(0xbf800000)==0x7fc00000 and f32.sub(0x7f800000,0x7f800000)==0x7fc00000)
            assert(f32.div(one,0)==0x7f800000 and f32.sqrt(0x80000000)==0x80000000)
            assert(f32.lt(0x80000000,0)==false and f32.eq(0x80000000,0) and f32.le(one,one) and not f32.eq(0x7fc00000,0x7fc00000))
            assert(f32.lt(0xbf800000,one) and not f32.lt(0x7fc00000,one))
            assert(f32.tof64(0x3dcccccd)==0x3fb99999a0000000)
            -- dot2: a*b+c*d rounded once. (1+2^-23)*1 + 2^-24*(1-2^-46): the binary64 sum is the midpoint
            -- 1+2^-23+2^-24 (a tie that would go to the even 1+2^-22); the exact sum is below it.
            assert(f32.dot2(0x3f800001,one,0x33800001,0x3f7ffffe)==0x3f800001)
            assert(f32.dot2(0x3f800001,one,0x33800001,0x3f800001)==0x3f800002)   -- exact sum above the midpoint
            assert(f32.dot2(0x3f800001,one,0x33800000,one)==0x3f800002)          -- exact tie: to even
            assert(f32.dot2(one,one,0xbf800000,one)==0 and f32.dot2(0x80000000,one,0x80000000,one)==0x80000000)
            assert(f32.dot2(0x7f7fffff,two,0,0)==0x7f800000 and f32.dot2(0x7f800000,one,0xff800000,one)==0x7fc00000)
            assert(f32.dot2(0x40400000,0x40800000,0x40a00000,0x40c00000)==0x42280000)   -- 3*4+5*6
            assert(f32.fdot2(0x40400000,0x40800000,0x40a00000,0x40c00000)==0x42280000)
            assert(not pcall(f32.fdot2,0x7f800000,one,0,0) and not pcall(f32.fdot2,one,one,0x7fc00000,one))
            assert(f32.sqdist({x=0x40400000,y=0},{x=0,y=0x40800000})==0x41c80000)            -- 3^2+4^2
            assert(not pcall(f32.sqdist,{x=0x7f7fffff,y=0},{x=0xff7fffff,y=0}))              -- difference overflows
            assert(f32.floorint(0x3fc00000)==1 and f32.floorint(0xbfc00000)==-2 and f32.floorint(0x80000000)==0)
            assert(f32.floorint(1)==0 and f32.floorint(0x80000001)==-1 and f32.floorint(0x4effffff)==2147483520)
            assert(not pcall(f32.floorint,0x4f000000) and not pcall(f32.floorint,0x7f800000) and not pcall(f32.floorint,0x7fc00000))
            -- atan2 / sincos: exact Q96 series rounded once (here equal to the correctly rounded values)
            assert(f32.atan2(one,one)==0x3f490fdb and f32.atan2(0x40400000,0x40800000)==0x3f24bc7d)
            assert(f32.atan2(0,0xbf800000)==0x40490fdb and f32.atan2(0xbf800000,0)==0xbfc90fdb and f32.atan2(0x80000000,one)==0x80000000)
            assert(not pcall(f32.atan2,0x7f800000,one))
            local s1,c1=f32.sincos(one);assert(s1==0x3f576aa4 and c1==0x3f0a5140)
            local s2,c2=f32.sincos(0x42c80000);assert(s2==0xbf01a12e and c2==0x3f5cc0ee)                -- 100 rad
            local s3,c3=f32.sincos(0x80000001);assert(s3==0x80000001 and c3==one)
            assert(not pcall(f32.sincos,0x50800000) and not pcall(f32.sincos,0x7fc00000))            -- beyond 2^33, NaN
            -- segment: 4x3 grid owned by 1, cell 5 (x=1,y=1) owned by 2, cell 6 unwalkable
            local wk,ow={},{};for c=0,11 do wk[c]=c~=6;ow[c]=c==5 and 2 or 1 end
            local p=function(x,y)return {x=f32.div(f32.fromint(2*x+1),two),y=f32.div(f32.fromint(2*y+1),two)} end   -- cell centers
            assert(f32.segment(wk,nil,ow,4,3,1,nil,p(0,0),p(3,0)))                  -- along the top row
            assert(not f32.segment(wk,nil,ow,4,3,1,nil,p(0,1),p(3,1)))              -- through the enemy cell 5
            assert(f32.segment(wk,nil,ow,4,3,1,2,p(0,1),p(1,1)))                    -- second owner allowed
            assert(not f32.segment(wk,nil,ow,4,3,1,2,p(1,1),p(3,1)))                -- cell 6 not walkable
            assert(not f32.segment(wk,{[4]=one},ow,4,3,1,nil,p(0,0),p(0,2)))        -- burning cell 4
            assert(f32.segment(wk,{},ow,4,3,1,nil,p(0,0),p(0,2)))
            assert(not f32.segment(wk,nil,ow,4,3,1,nil,p(0,0),p(2,2)))              -- corner through 5 / 6
            assert(f32.cellat({x=0x40200000,y=0x3fc00000},4,3)==6 and f32.cellat({x=0xbf000000,y=0},4,3)==-1 and f32.cellat({x=0,y=0x40400000},4,3)==-1)
            assert(f64.add(0x3fb999999999999a,0x3fc999999999999a)==0x3fd3333333333334) -- 0.1+0.2
            assert(f64.fromint(9007199254740993)==0x4340000000000000)
            assert(f64.tof32(0x3ff0000010000000)==one and f64.tof32(0x3ff0000010000001)==0x3f800001)
            assert(f64.sqrt(0x4000000000000000)==0x3ff6a09e667f3bcd)
            assert(f64.div(0,0)==0x7ff8000000000000 and f64.mul(0x0010000000000000,0x3fe0000000000000)==0x0008000000000000)
            assert(f64.lt(-0x4010000000000000,0x3ff0000000000000) and f64.eq(math.mininteger,0))
            state.x=one
        end
        on('tick',function() state.x=f32.add(f32.mul(state.x,0x3f8ccccd),0x3dcccccd) end)
    )"));rules.set("scripts",scripts);rules.set("$scriptSources",sources);
    auto map=Json::parse(R"({"size":[4,4],"players":[{},{}]})");
    Simulation sim({},std::make_unique<game::GameCore>());sim.setup(rules,map);
    for(int i=0;i<3;++i)sim.step();
    CHECK(mod(sim).scripts()->errorCount()==0);
    SimSnapshot snap;sim.saveState(snap);
    for(int i=0;i<5;++i)sim.step();
    const auto hash=sim.checksum();
    sim.loadState(snap);
    for(int i=0;i<5;++i)sim.step();
    CHECK(sim.checksum()==hash);
    for (const char* bad : {"f32.add(-1,0)", "f32.add(0x100000000,0)", "f32.mul(0,'1')", "f64.add(0,fx(1))", "f32.fromint(fx(1,2))", "f32.sqrt()"}) {
        sources.set("ieee.lua",Json::string(std::string("function on_start() local x=")+bad+" end"));rules.set("$scriptSources",sources);
        Simulation invalid({},std::make_unique<game::GameCore>());invalid.setup(rules,map);invalid.step();
        CHECK(mod(invalid).scripts()->errorCount()>0);
    }
    // differential: random bit patterns (biased to small exponents, subnormals and specials) vs host IEEE
    lua_State* L=luaL_newstate();game::script::openIeee(L);
    auto call=[&](const char* lib,const char* fn,int64_t a,int64_t b,bool two)->int64_t{
        lua_getglobal(L,lib);lua_getfield(L,-1,fn);lua_pushinteger(L,a);if(two)lua_pushinteger(L,b);
        lua_call(L,two?2:1,1);int64_t r=lua_isboolean(L,-1)?int64_t(lua_toboolean(L,-1)):int64_t(lua_tointeger(L,-1));lua_pop(L,2);return r;};
    auto f=[](uint32_t b){float x;std::memcpy(&x,&b,4);return x;};auto fb=[](float x){uint32_t b;std::memcpy(&b,&x,4);return x!=x?0x7fc00000u:b;};
    auto d=[](uint64_t b){double x;std::memcpy(&x,&b,8);return x;};auto db=[](double x){uint64_t b;std::memcpy(&b,&x,8);return x!=x?0x7ff8000000000000ull:b;};
    Random rng(12345);int bad=0;
    auto r32=[&]()->uint32_t{const uint32_t k=rng.below(8),v=uint32_t(rng.next());
        if(k==0)return v&0x807fffffu;
        if(k==1){const uint32_t s[]={0,0x80000000u,0x7f800000u,0xff800000u,0x7fc00001u,1,0x3f800000u,0x00800000u};return s[rng.below(8)];}
        return (v&0x807fffffu)|((112u+rng.below(32))<<23);};
    auto r64=[&]()->uint64_t{const uint32_t k=rng.below(8);const uint64_t v=(uint64_t(rng.next())<<32)^rng.next();
        if(k==0)return v&0x800fffffffffffffull;
        if(k==1)return 0x7ff0000000000000ull|(v&1);
        return (v&0x800fffffffffffffull)|(uint64_t(1000+rng.below(48))<<52);};
    for(int i=0;i<20000;++i){
        const uint32_t a=r32(),b=r32();const float x=f(a),y=f(b);
        bad+=call("f32","add",a,b,true)!=int64_t(fb(x+y));bad+=call("f32","sub",a,b,true)!=int64_t(fb(x-y));
        bad+=call("f32","mul",a,b,true)!=int64_t(fb(x*y));bad+=call("f32","div",a,b,true)!=int64_t(fb(x/y));
        bad+=call("f32","sqrt",a,0,false)!=int64_t(fb(std::sqrt(x)));bad+=call("f32","lt",a,b,true)!=int64_t(x<y);
        bad+=call("f32","eq",a,b,true)!=int64_t(x==y);bad+=call("f32","tof64",a,0,false)!=int64_t(db(double(x)));
        const uint64_t p=r64(),q=r64();const double u=d(p),v=d(q);
        bad+=call("f64","add",int64_t(p),int64_t(q),true)!=int64_t(db(u+v));bad+=call("f64","mul",int64_t(p),int64_t(q),true)!=int64_t(db(u*v));
        bad+=call("f64","div",int64_t(p),int64_t(q),true)!=int64_t(db(u/v));bad+=call("f64","sqrt",int64_t(p),0,false)!=int64_t(db(std::sqrt(u)));
        bad+=call("f64","tof32",int64_t(p),0,false)!=int64_t(fb(float(u)));bad+=call("f64","le",int64_t(p),int64_t(q),true)!=int64_t(u<=v);
        const int64_t n=int64_t((uint64_t(rng.next())<<32)^rng.next())>>rng.below(63);
        bad+=call("f32","fromint",n,0,false)!=int64_t(fb(float(n)));bad+=call("f64","fromint",n,0,false)!=int64_t(db(double(n)));
        // floorint against an integer-only floor (the script implementation): sign, exponent, mantissa
        if(((a>>23)&255u)<=157u){
            const int64_t mant=(a>>23&255u)?int64_t((a&0x7fffffu)|0x800000u):int64_t(a&0x7fffffu);const int e=(a>>23&255u)?int((a>>23)&255u)-150:-149;
            int64_t fl;if(e>=0)fl=mant<<e;else{const int k=-e;const int64_t q=k>=63?0:mant>>k;const bool rem=k>=63?mant!=0:(mant-(q<<k))!=0;fl=(a>>31)?-q-(rem?1:0):q;}
            if(e>=0&&(a>>31))fl=-fl;
            bad+=call("f32","floorint",a,0,false)!=fl;
        }
    }
    lua_close(L);CHECK(bad==0);
}

TEST(script_grid_path) {
    Json rules=Json::parse(R"({"victory":{"mode":"survive","seconds":600},"types":{"probe":{"hp":1}}})");
    Json scripts=Json::array(),sources=Json::object();scripts.push(Json::string("grid.lua"));
    sources.set("grid.lua",Json::string(R"(
        function on_start()
            local w,h=12,12
            for pattern=1,64 do
                local cells,reverse={},{}
                for c=0,w*h-1 do cells[c]=c==0 or c==143 or (c*19+pattern*17)%23>=6 end
                for c=w*h-1,0,-1 do reverse[c]=cells[c] end
                local queue,dist={0},{[0]=0}
                for _,c in ipairs(queue) do
                    local ns={}
                    if c%w>0 then ns[#ns+1]=c-1 end
                    if c%w+1<w then ns[#ns+1]=c+1 end
                    if c>=w then ns[#ns+1]=c-w end
                    if c+w<w*h then ns[#ns+1]=c+w end
                    for _,n in ipairs(ns) do if cells[n] and dist[n]==nil then dist[n]=dist[c]+1;queue[#queue+1]=n end end
                end
                local path=game.grid_path(w,h,cells,0,143)
                local again=game.grid_path(w,h,reverse,0,143)
                assert((path~=nil)==(dist[143]~=nil))
                if path then
                    assert(#path==dist[143]);local last=0
                    for i,c in ipairs(path) do
                        assert(cells[c] and c==again[i])
                        assert(math.abs(c%w-last%w)+math.abs(c//w-last//w)==1)
                        last=c
                    end
                    assert(last==143)
                end
            end
            assert(game.grid_path(2,2,{},-1,3)==nil)
            assert(game.grid_path(2,2,{},0,4)==nil)
            assert(game.grid_path(2,2,{},0,3)==nil)
            assert(#game.grid_path(2,2,{},0,0)==0)
            assert(game.grid_path(2,2,{[1]=true,[2]=true},1,2)==nil) -- no row wrap
            local labels={[0]=7,[1]=0,[2]=0,[3]=0}
            local path=game.grid_path(4,1,labels,0,3,0)
            assert(#path==3 and path[1]==1 and path[3]==3) -- blocked start is escapable
            assert(game.grid_path(4,1,labels,0,3)==nil) -- integers are not boolean masks
            assert(game.grid_path(4,1,labels,0,3,7)==nil)
            state.cells=labels
        end
        on('tick',function(t)
            state.cells[2]=t%2
            state.path=game.grid_path(4,1,state.cells,0,3,0)
            assert((state.path~=nil)==(t%2==0)) -- no stale mask cache
        end)
    )"));rules.set("scripts",scripts);rules.set("$scriptSources",sources);
    auto map=Json::parse(R"({"size":[4,4],"players":[{},{}]})");
    Simulation sim({},std::make_unique<game::GameCore>());sim.setup(rules,map);
    for(int i=0;i<3;++i)sim.step();
    CHECK(mod(sim).scripts()->errorCount()==0);
    SimSnapshot snap;sim.saveState(snap);
    for(int i=0;i<5;++i)sim.step();
    const auto hash=sim.checksum();
    sim.loadState(snap);for(int i=0;i<5;++i)sim.step();
    CHECK(sim.checksum()==hash);CHECK(mod(sim).scripts()->errorCount()==0);
    for (const char* args : {"0,4,{},0,1", "4096,4096,{},0,1", "4,4,false,0,1", "4,4,{},0,1,'x'"}) {
        sources.set("grid.lua",Json::string(std::string("function on_start() game.grid_path(")+args+") end"));
        rules.set("$scriptSources",sources);
        Simulation invalid({},std::make_unique<game::GameCore>());invalid.setup(rules,map);invalid.step();
        CHECK(mod(invalid).scripts()->errorCount()>0);
    }
}

TEST(script_grid_sample_segment) {
    auto rules=Json::parse(R"({"scriptBudget":6000000,"victory":{"mode":"survive","seconds":600},"types":{"probe":{"hp":1}}})");
    Json scripts=Json::array(),sources=Json::object();scripts.push(Json::string("segment.lua"));
    sources.set("segment.lua",Json::string(R"(
        function on_start()
            local w,h=16,12
            local mask={};for c=0,w*h-1 do mask[c]=(c*19)%23>=4 end
            local function reference(x,z,tx,tz,m,density)
                local function own(a,b)
                    if a<0 or b<0 or a>=w or b>=h then return false end
                    return mask[fx.floor(b)*w+fx.floor(a)]==true
                end
                if x<0 or z<0 or x>=w or z>=h or tx<0 or tz<0 or tx>=w or tz>=h then return false end
                local dx,dz=tx-x,tz-z
                local steps=fx.floor(fx.sqrt(dx*dx+dz*dz)*density)+1
                for i=1,steps do
                    local a,b=x+dx*fx(i,steps),z+dz*fx(i,steps)
                    if not (own(a,b) and own(a-m,b) and own(a+m,b) and own(a,b-m) and own(a,b+m)) then return false end
                end
                return true
            end
            for i=1,256 do
                local x,z=fx((i*7)%155,10),fx((i*11)%115,10)
                local tx,tz=fx((i*13+2)%155,10),fx((i*17+3)%115,10)
                local margin=fx(i%4,10);local density=i%16+1
                assert(game.grid_sample_segment(w,h,mask,x,z,tx,tz,nil,margin,density)==reference(x,z,tx,tz,margin,density))
            end
            local all={[0]=0,[1]=0,[2]=0,[3]=0}
            assert(game.grid_sample_segment(2,2,all,fx(1,2),fx(1,2),fx(3,2),fx(3,2),0))
            assert(not game.grid_sample_segment(2,2,all,0,0,1,1))
            assert(not game.grid_sample_segment(2,2,all,0,0,1,1,0,fx(1,2)))
            assert(not game.grid_sample_segment(2,2,all,-1,0,1,1,0))
            assert(not game.grid_sample_segment(2,2,all,1,1,2,1,0))
            all[3]=nil
            assert(not game.grid_sample_segment(2,2,all,fx(1,2),fx(1,2),fx(3,2),fx(3,2),0))
            state.checked=true
        end
    )"));rules.set("scripts",scripts);rules.set("$scriptSources",sources);
    auto map=Json::parse(R"({"size":[4,4],"players":[{},{}]})");
    Simulation sim({},std::make_unique<game::GameCore>());sim.setup(rules,map);sim.step();
    CHECK(mod(sim).scripts()->errorCount()==0);
    for (const char* args : {"0,4,{},0,0,1,1", "4,4,false,0,0,1,1", "4,4,{},0,0,1,1,'x'", "4,4,{},0,0,1,1,nil,-1", "4,4,{},0,0,1,1,nil,0,17"}) {
        sources.set("segment.lua",Json::string(std::string("function on_start() game.grid_sample_segment(")+args+") end"));
        rules.set("$scriptSources",sources);
        Simulation invalid({},std::make_unique<game::GameCore>());invalid.setup(rules,map);invalid.step();
        CHECK(mod(invalid).scripts()->errorCount()>0);
    }
}


#include "engine/view/game/EntityActionControls.h"
TEST(entity_action_controls_preserve_source_and_cancel_invalid_drags) {
    auto sim=makeSimJson(R"({"victory":{"mode":"survive","seconds":600},"types":{"base":{"structure":true,"tags":["launcher"],"abilities":[{"id":"launch","target":"point","range":100,"effects":[]}]}}})",
        R"({"size":[8,4],"players":[{},{}],"entities":[{"type":"base","owner":1,"pos":[1,1]},{"type":"base","owner":1,"pos":[3,1]},{"type":"base","owner":2,"pos":[6,1]}]})",3);
    const auto defs=Json::parse(R"([{"tag":"launcher","ability":"launch","label":"launch.title","readyPrefix":"ready_","costPrefix":"cost_","remainingPrefix":"left_","durationPrefix":"total_"}])");
    game::EntityActionControls controls;controls.refresh(*sim,mod(*sim),1,defs);
    CHECK(controls.items().size()==2);
    auto a=controls.items()[0].entity,b=controls.items()[1].entity;
    render::Camera camera;camera.target={4,0,2};camera.distance=15;
    auto boxes=controls.screen(camera,640,480);CHECK(boxes.size()==2);
    CHECK(controls.press(camera,640,480,boxes[0].x+10,boxes[0].y+10));CHECK(!controls.active());
    CHECK(!controls.press(camera,640,480,-10,-10));
    CHECK(!controls.begin(a,"launch"));
    auto& vars=game::triggerState(sim->world()).vars;
    for(auto e:{a,b}) {vars["ready_"+std::to_string(e.packed())]=Real::fromInt(1);vars["total_"+std::to_string(e.packed())]=Real::fromInt(20);}
    vars["cost_"+std::to_string(b.packed())]=Real::fromInt(300);
    vars["left_"+std::to_string(b.packed())]=Real::fromInt(5);
    controls.refresh(*sim,mod(*sim),1,defs);const auto hash=sim->checksum();
    CHECK(controls.items()[0].cost==0);CHECK(controls.items()[1].cost==300);CHECK(controls.items()[1].progress()==.75f);
    CHECK(controls.begin(b,"launch"));controls.refresh(*sim,mod(*sim),1,defs);
    auto cmd=controls.release({7,0,2},true,true);CHECK(cmd.has_value());
    CHECK(cmd->type==game::kCmdAbility);CHECK(cmd->units.size()==1 && cmd->units[0]==b);CHECK(cmd->param==0);CHECK(cmd->point.x==Real::fromInt(7));
    CHECK(!controls.active());CHECK(sim->checksum()==hash);
    for(int reason=0;reason<4;++reason){
        CHECK(controls.begin(a,"launch"));
        auto invalid=controls.release({reason==2?-1.f:2.f,0,reason==3?5.f:2.f},reason!=0,reason!=1);
        CHECK(!invalid);CHECK(!controls.active());
    }
    CHECK(controls.begin(a,"launch"));controls.cancel();CHECK(!controls.release({2,0,2},true,true));
    CHECK(controls.begin(a,"launch"));vars["ready_"+std::to_string(a.packed())]=Real{};
    controls.refresh(*sim,mod(*sim),1,defs);CHECK(!controls.active());CHECK(!controls.release({2,0,2},true,true));
    CHECK(controls.begin(b,"launch"));sim->world().get<Owner>(b).player=2;
    controls.refresh(*sim,mod(*sim),1,defs);CHECK(!controls.active());CHECK(controls.items().size()==1);
    vars["ready_"+std::to_string(a.packed())]=Real::fromInt(1);controls.refresh(*sim,mod(*sim),1,defs);
    CHECK(controls.begin(a,"launch"));sim->world().get<game::Unit>(a).hp=Real{};
    controls.refresh(*sim,mod(*sim),1,defs);CHECK(!controls.active());CHECK(controls.items().empty());
    controls.refresh(*sim,mod(*sim),0,defs);CHECK(controls.items().empty());
}

TEST(script_view_effect_height_and_queue) {
    Json rules = Json::parseFile(kSkirmish + "/rules.json");
    rules.set("viewScripts", Json::parse(R"(["scripts/view/v.lua"])"));
    Json sources = Json::object();
    sources.set("scripts/view/v.lua", Json::string(R"(
        view.on_frame(function(dt)
            view.effect('ground', 2, 3)
            view.effect('flight', 4, 5, 12.25)
            view.effect('fixed', fx(6), fx(7), fx('2.5'))
        end)
    )"));
    rules.set("$scriptSources", sources);
    Json map = Json::parseFile(kSkirmish + "/maps/valley.json");
    Simulation sim(SimConfig{}, std::make_unique<game::GameCore>());
    sim.setup(rules, map);
    const auto before = sim.checksum();
    game::ViewScripts vs;
    CHECK(vs.load(sim, rules, map, 1));
    vs.update(sim, 0.016f);
    const auto requests = vs.takeRequests();
    CHECK(requests.size() == 3);
    if (requests.size() == 3) {
        CHECK(requests[0].kind == game::ViewRequest::Effect && requests[0].y == 0.5f);
        CHECK(requests[1].x == 4 && requests[1].z == 5 && requests[1].y == 12.25f);
        CHECK(requests[2].x == 6 && requests[2].z == 7 && requests[2].y == 2.5f);
    }
    CHECK(vs.takeRequests().empty());
    CHECK(vs.log().empty());
    CHECK(sim.checksum() == before);
    for (const char* axis : {"1/0, 0, 0", "0, 0/0, 0", "0, 0, 1/0"}) {
        sources.set("scripts/view/v.lua", Json::string(std::string("view.on_frame(function() view.effect('bad', ") + axis + ") end)"));
        rules.set("$scriptSources", sources);
        game::ViewScripts invalid;
        CHECK(invalid.load(sim, rules, map, 1));
        invalid.update(sim, 0.016f);
        CHECK(invalid.takeRequests().empty());
        CHECK(!invalid.log().empty());
        CHECK(sim.checksum() == before);
    }
}

TEST(fx_orthographic_culling_uses_projection_scale) {
    fx::ParticleSystem ps;
    ps.setQuality(fx::FxQuality::High);
    CHECK(ps.init(nullptr));
    const int id = ps.define("ortho", fxParse(R"({"emitters":[{"burst":1,"life":1,"speed":0,"size":8}]})"));
    render::Camera cam;
    cam.ortho = true;
    cam.target = {0, 0, 0};
    cam.distance = 30;
    ps.setView(cam, cam.proj(1, false) * cam.view(), 900, 900);
    CHECK(ps.play(id, {0, 0, 0}).valid());
    CHECK(!ps.play(id, {40, 0, 0}).valid());
    cam.distance = 150;
    ps.setView(cam, cam.proj(1, false) * cam.view(), 900, 900);
    CHECK(ps.play(id, {40, 0, 0}).valid());
}

TEST(entity_action_fractional_progress_binding) {
    auto sim=makeSimJson(R"({"victory":{"mode":"survive","seconds":600},"types":{"base":{"structure":true,"tags":["launcher"],"abilities":[{"id":"launch","target":"point","range":100,"effects":[]}]}}})",
        R"({"size":[8,4],"players":[{},{}],"entities":[{"type":"base","owner":1,"pos":[1,1]}]})",3);
    const auto defs=Json::parse(R"([{"tag":"launcher","ability":"launch","remainingPrefix":"left_","durationPrefix":"total_","progressPrefix":"charge_"}])");
    game::EntityActionControls controls;controls.refresh(*sim,mod(*sim),1,defs);
    CHECK(controls.items().size()==1);
    const auto suffix=std::to_string(controls.items()[0].entity.packed());
    auto& vars=game::triggerState(sim->world()).vars;
    vars["left_"+suffix]=Real::fromInt(5);vars["total_"+suffix]=Real::fromInt(20);
    controls.refresh(*sim,mod(*sim),1,defs);CHECK(controls.items()[0].progress()==.75f);
    vars["charge_"+suffix]=Real::fromRatio(151,200);
    const auto hash=sim->checksum();controls.refresh(*sim,mod(*sim),1,defs);
    CHECK(std::abs(controls.items()[0].progress()-.755f)<.00002f);CHECK(sim->checksum()==hash);
    vars["charge_"+suffix]=Real::fromInt(3);controls.refresh(*sim,mod(*sim),1,defs);CHECK(controls.items()[0].progress()==1.f);
    vars["charge_"+suffix]=Real::fromInt(-2);controls.refresh(*sim,mod(*sim),1,defs);CHECK(controls.items()[0].progress()==0.f);
}

#include "engine/view/game/WorldCounters.h"
TEST(world_counter_script_bindings) {
    std::map<std::string,Real> vars{{"on",Real::fromInt(1)},{"count_7",Real::fromInt(12)},
        {"x_7",Real::fromRatio(3,2)},{"z_7",Real::fromInt(4)},{"visible_7",Real::fromInt(1)},
        {"count_8",Real::fromInt(99)},{"x_8",Real::fromInt(9)},{"z_8",Real::fromInt(9)}};
    auto defs=Json::parse(R"([{"enabledVar":"on","valuePrefix":"count_","xPrefix":"x_","zPrefix":"z_","visiblePrefix":"visible_","height":0.2}])");
    const auto original=vars;auto labels=game::worldCounters(vars,defs);
    CHECK(labels.size()==1);CHECK(labels[0].value==12);CHECK(labels[0].position.x==1.5f);CHECK(labels[0].position.z==4.f);CHECK(vars==original);
    vars["count_7"]=Real{};labels=game::worldCounters(vars,defs);CHECK(labels.size()==1&&labels[0].value==0);
    vars["visible_7"]=Real{};CHECK(game::worldCounters(vars,defs).empty());
    vars["visible_7"]=Real::fromInt(1);vars.erase("x_7");CHECK(game::worldCounters(vars,defs).empty());
    vars=original;vars["on"]=Real{};CHECK(game::worldCounters(vars,defs).empty());
    CHECK(game::worldCounters(original,Json{}).empty());
    CHECK(game::worldCounters(original,Json::parse(R"([{"valuePrefix":"count_"}])")).empty());
}

TEST(region_swipe_scripted_groups_and_source_anchor) {
    auto sim=makeSimJson(R"({"victory":{"mode":"survive","seconds":600},"types":{"base":{"structure":true,"tags":["zone"],"abilities":[{"id":"send","target":"point","range":100,"effects":[]}]}}})",
        R"({"size":[8,4],"regions":{"rows":["AABBCCDD","AABBCCDD","AABBCCDD","AABBCCDD"]},"players":[{},{}],"entities":[{"type":"base","owner":1,"pos":[0.5,0.5]},{"type":"base","owner":1,"pos":[2.5,0.5]},{"type":"base","owner":1,"pos":[4.5,0.5]},{"type":"base","owner":2,"pos":[6.5,0.5]}]})",3);
    auto& gs=mod(*sim).state(*sim);gs.grid.territory.resize(32);
    for(int c=0;c<32;++c)gs.grid.territory[size_t(c)]=c%8<6?1:2;
    const auto original=gs.grid.region;
    game::RegionSwipe swipe;swipe.configure(Json::parse(R"({"controls":{"mode":"regionSwipe","mergeConnectedTerritory":true,"anchorTag":"zone","dispatchAbilities":["send","send","send"],"regionGroups":{"enabledVar":"groups_on","groupPrefix":"group_"}}})"));
    swipe.refresh(*sim,mod(*sim),1);CHECK(swipe.region(.5f,.5f)==swipe.region(4.5f,.5f));
    game::triggerState(sim->world()).vars["groups_on"]=Real::fromInt(1);game::triggerState(sim->world()).vars["group_0"]=Real::fromInt(1);game::triggerState(sim->world()).vars["group_2"]=Real::fromInt(1);
    const auto checksum=sim->checksum();swipe.refresh(*sim,mod(*sim),1);
    CHECK(swipe.region(.5f,.5f)==swipe.region(2.5f,.5f));CHECK(swipe.region(.5f,.5f)!=swipe.region(4.5f,.5f));
    swipe.begin({2.5f,0,.5f});swipe.move({.5f,0,.5f});CHECK(swipe.sources.size()==1);
    swipe.move({6.5f,0,.5f});CHECK(swipe.valid());int commands=0;
    swipe.release(0,[&](Command command){++commands;const auto& t=sim->world().get<Transform>(command.units[0]);CHECK(t.pos.x==Real::fromRatio(5,2));});
    CHECK(commands==1);CHECK(gs.grid.region==original);CHECK(sim->checksum()==checksum);
    game::triggerState(sim->world()).vars["group_2"]=Real::fromInt(9999);swipe.refresh(*sim,mod(*sim),1);CHECK(swipe.region(.5f,.5f)!=swipe.region(2.5f,.5f));
    game::triggerState(sim->world()).vars["group_2"]=Real::fromInt(7);swipe.refresh(*sim,mod(*sim),1);CHECK(swipe.region(2.5f,.5f)!=swipe.region(6.5f,.5f));
    game::triggerState(sim->world()).vars["groups_on"]=Real{};swipe.refresh(*sim,mod(*sim),1);CHECK(swipe.region(.5f,.5f)==swipe.region(4.5f,.5f));
}

TEST(region_preview_virtual_reserve_and_physical_ranking) {
    auto sim=makeSimJson(R"({"victory":{"mode":"survive","seconds":600},"types":{"base":{"structure":true,"tags":["zone"],"abilities":[{"id":"send","target":"point","range":100,"effects":[]}]},"soldier":{"tags":["soldier","pool"],"hp":40},"elite":{"tags":["soldier"],"hp":80}}})",
        R"({"size":[8,4],"regions":{"rows":["AABBCCDD","AABBCCDD","AABBCCDD","AABBCCDD"]},"players":[{},{}],"entities":[{"type":"base","owner":1,"pos":[0.5,0.5]},{"type":"base","owner":1,"pos":[2.5,0.5]},{"type":"base","owner":1,"pos":[4.5,0.5]},{"type":"base","owner":2,"pos":[6.5,0.5]},{"type":"soldier","owner":1,"pos":[3.5,0.5]},{"type":"soldier","owner":1,"pos":[3.5,1.5]},{"type":"soldier","owner":1,"pos":[3.5,2.5]},{"type":"soldier","owner":1,"pos":[3.5,3.5]},{"type":"elite","owner":1,"pos":[3.5,0.5]}]})",3);
    auto& gs=mod(*sim).state(*sim);gs.grid.territory.resize(32);
    for(int c=0;c<32;++c)gs.grid.territory[size_t(c)]=c%8<6?1:2;
    game::triggerState(sim->world()).vars["on"]=Real::fromInt(1);game::triggerState(sim->world()).vars["group_0"]=Real::fromInt(1);game::triggerState(sim->world()).vars["group_2"]=Real::fromInt(1);
    game::triggerState(sim->world()).vars["reserve_0"]=Real::fromInt(8);game::triggerState(sim->world()).vars["origin_0_6"]=Real::fromInt(1);
    game::RegionSwipe swipe;swipe.configure(Json::parse(R"({"controls":{"mode":"regionSwipe","anchorTag":"zone","unitTag":"soldier","orderTargetCellVariablePrefix":"order_","dispatchAbilities":["send","send","send"],"regionGroups":{"enabledVar":"on","groupPrefix":"group_","reservePrefix":"reserve_","originPrefix":"origin_","unitTag":"pool"}}})"));
    swipe.refresh(*sim,mod(*sim),1);const auto hash=sim->checksum();swipe.begin({.5f,0,.5f});swipe.move({6.5f,0,.5f});
    CHECK(swipe.valid());CHECK(swipe.count()==6);CHECK(swipe.preview().size()==4);CHECK(sim->checksum()==hash);
    const auto first=swipe.preview();for(const auto& u:first)game::triggerState(sim->world()).vars["order_"+std::to_string(u.entity.index)]=Real::fromInt(7);
    game::triggerState(sim->world()).vars["reserve_0"]=Real::fromInt(6);swipe.refresh(*sim,mod(*sim),1);
    CHECK(swipe.count()==3);CHECK(swipe.preview().empty());CHECK(swipe.accepted().size()==4);
    swipe.ratio=100;CHECK(swipe.count()==5);CHECK(swipe.preview().empty());
    // Selecting the elite's own authored zone includes it; a different pool member does not.
    game::triggerState(sim->world()).vars["reserve_0"]=Real{};swipe.refresh(*sim,mod(*sim),1);swipe.begin({2.5f,0,.5f});swipe.move({6.5f,0,.5f});
    CHECK(swipe.count()==1);CHECK(swipe.preview().size()==1);
    game::triggerState(sim->world()).vars["reserve_0"]=Real::fromInt(8);game::triggerState(sim->world()).vars["origin_0_6"]=Real::fromInt(9999);swipe.refresh(*sim,mod(*sim),1);
    CHECK(swipe.count()==0); // An unreachable pooled source cannot issue a physical-only substitute order.
}

TEST(aiverse_scripted_ai_controller) {
    auto rules = Json::parseFile(kSkirmish + "/rules.json");
    CHECK(!game::loadRules(rules).scriptedAI);
    rules.set("ai", Json::parse(R"({"controller":"builtin"})"));
    CHECK(!game::loadRules(rules).scriptedAI);
    for (const char* bad : {R"({"controller":"typo"})", R"({"controller":1})", "false"}) {
        auto invalid=rules; invalid.set("ai",Json::parse(bad)); bool rejected=false;
        try { game::loadRules(invalid); } catch (const std::exception& e) { rejected=std::string(e.what()).find("ai")!=std::string::npos; }
        CHECK(rejected);
    }
    rules.set("ai", Json::parse(R"({"controller":"scripted"})"));
    CHECK(game::loadRules(rules).scriptedAI);
    SimConfig cfg; cfg.seed=3;
    Simulation scripted(cfg,std::make_unique<game::GameCore>());
    Simulation reference(cfg,std::make_unique<game::GameCore>());
    auto map=Json::parseFile(kSkirmish + "/maps/valley.json");
    scripted.setup(rules,map); reference.setup(rules,map);
    game::ComputerPlayer ai(1,3);
    for (int i=0;i<100;++i) { ai.update(scripted); scripted.step(); reference.step(); }
    CHECK(scripted.executedCommands().empty());
    CHECK(scripted.checksum()==reference.checksum());
    CHECK(mod(scripted).state(scripted).wavePlayers.empty());
    Command train; train.player=1;train.type=game::kCmdTrain;
    train.units={findType(scripted,"townhall",1)};train.param=mod(scripted).rules().findType("peasant");
    scripted.submit(train);
    for(int i=0;i<800;++i){ai.update(scripted);scripted.step();}
    CHECK(scripted.executedCommands().size()==1);
    int workers=0;
    scripted.world().each<game::Unit,Owner>([&](Entity,game::Unit& u,Owner& o){if(o.player==1&&u.type==train.param)++workers;});
    CHECK(workers==6);
    auto builtin=makeSim(kSkirmish,"maps/valley.json",3);game::ComputerPlayer normal(1,3);
    for(int i=0;i<100;++i){normal.update(*builtin);builtin->step();}
    CHECK(!builtin->executedCommands().empty());
}

TEST(ai_map_player_presets) {   // map players[i].ai: per-slot preset + knobs (skills/ai/aiverse-bots-configure)
    for (const char* p : {"easy", "normal", "hard", "rush", "defender", "economist", "typo"}) {
        game::AIConfig c;
        CHECK(game::applyAIPreset(c, p) == game::isAIPreset(p));
    }
    auto rejects = [](const char* j) {
        try { game::parseAIPlayerRules(Json::parse(j), "map players[0].ai"); } catch (const std::exception& e) { return std::string(e.what()).find("players[0].ai") != std::string::npos; }
        return false;
    };
    CHECK(rejects(R"({"preset":"turtle"})")); CHECK(rejects(R"({"speed":3})")); CHECK(rejects(R"({"firstAttackArmy":0})"));
    CHECK(rejects(R"({"thinkTicks":0})")); CHECK(rejects(R"({"aggression":9})")); CHECK(rejects("3"));
    auto pr = game::parseAIPlayerRules(Json::parse(R"({"preset":"rush","towers":2,"thinkTicks":7,"aggression":1.5})"), "x");
    CHECK(pr.set && pr.preset == "rush" && pr.knobs.towers == 2 && pr.thinkTicks == 7 && pr.aggressionMilli == 1500);
    CHECK(!game::parseAIPlayerRules(Json::parse("true"), "x").set);   // importer marker "ai": true stays valid
    // a rush slot plays differently from the default, deterministically, and continues identically after a load
    auto map = Json::parseFile(kSkirmish + "/maps/valley.json");
    auto rules = Json::parseFile(kSkirmish + "/rules.json");
    auto rushMap = map;
    rushMap.find("players")->at(0).set("ai", Json::parse(R"({"preset":"rush","firstAttackArmy":3})"));
    auto play = [&](const Json& m, uint32_t ticks, std::string* save = nullptr, std::vector<std::string>* bots = nullptr) {
        SimConfig cfg; cfg.seed = 3;
        auto sim = std::make_unique<Simulation>(cfg, std::make_unique<game::GameCore>());
        sim->setup(rules, m);
        std::vector<game::ComputerPlayer> ai;
        for (auto& p : sim->players()) ai.emplace_back(p.slot, 3);
        for (uint32_t i = 0; i < ticks; ++i) { for (auto& b : ai) b.update(*sim); sim->step(); }
        if (save) { *save = sim->serialize(); for (auto& b : ai) bots->push_back(b.saveState(*sim)); }
        return std::make_pair(std::move(sim), std::move(ai));
    };
    auto [base, baseAi] = play(map, 2400);
    auto [rush, rushAi] = play(rushMap, 2400);
    auto [rush2, rush2Ai] = play(rushMap, 2400);
    CHECK(game::aiPlayerRules(*rush, 1) && game::aiPlayerRules(*rush, 1)->preset == "rush" && !game::aiPlayerRules(*base, 1)->set);
    CHECK(rush->checksum() == rush2->checksum());
    CHECK(rush->checksum() != base->checksum());
    std::string bytes; std::vector<std::string> botStates;
    auto [cont, contAi] = play(rushMap, 1200, &bytes, &botStates);
    SimConfig cfg; cfg.seed = 3;
    Simulation loaded(cfg, std::make_unique<game::GameCore>());
    loaded.setup(rules, rushMap);
    std::string err;
    CHECK(loaded.deserialize(bytes, &err));
    std::vector<game::ComputerPlayer> loadedAi;
    for (size_t i = 0; i < contAi.size(); ++i) { loadedAi.emplace_back(contAi[i].player(), 3); CHECK(loadedAi.back().loadState(loaded,botStates[i])); }
    for (int i = 0; i < 1200; ++i) {
        for (auto& b : contAi) b.update(*cont); cont->step();
        for (auto& b : loadedAi) b.update(loaded); loaded.step();
    }
    CHECK(loaded.checksum() == cont->checksum());
    CHECK(cont->checksum() == rush->checksum());
}

#include "apps/client/ResourceHud.h"

TEST(resource_hud_labels_from_rules) {
    const auto rules = game::loadRules(Json::parse(R"({
      "resources":{"gold":{"name":"Gold","hudLabelFormat":"{value}"},
                   "supply":{"kind":"capacity","name":"Supply","hudLabelFormat":"{name} {value}/{cap}"}},
      "types":{"scout":{"health":{"max":10}}}
    })"));
    CHECK(rules.resources.size() == 2);
    game::PlayerEconomy eco;
    eco.stock.assign(2, Real::fromInt(42));
    eco.cap.assign(2, Real::fromInt(100));
    eco.capUsed.assign(2, Real::fromInt(3));
    eco.capProvided.assign(2, Real::fromInt(8));
    for (size_t slot = 0; slot < rules.resources.size(); ++slot) {
        auto resource = rules.resources[slot];
        const bool gold = resource.id == "gold";
        CHECK(client::resourceHudLabel(resource, eco, slot) == (gold ? "42" : "Supply 3/8"));
        resource.hudLabelFormat.clear();
        CHECK(client::resourceHudLabel(resource, eco, slot) == (gold ? "Gold: 42" : "Supply: 3/8"));
    }
}

TEST(script_hud_resource_progress) {
    auto sim=makeSimJson(R"({"types":{"unit":{"hp":10}}})",R"({"size":[4,4],"players":[{},{}]})",3);
    const auto manifest=Json::parse(R"({"scriptHud":[{"items":[{"progressVar":"gold_{player}","progressMaxVar":"price_{player}"},{"progressVar":"fraction_{player}"}]}]})");
    i18n::Localization loc;
    auto progress=[&](size_t i){return game::scriptHud(manifest,game::triggerState(std::as_const(sim->world())),mod(*sim).rules(),1,loc)[0].items[i].progress;};
    game::triggerState(sim->world()).vars["gold_1"]=Real::fromRatio(101,2);game::triggerState(sim->world()).vars["price_1"]=100_fx;
    game::triggerState(sim->world()).vars["fraction_1"]=Real::fromRatio(1,4);
    const auto hash=sim->checksum();CHECK(std::abs(progress(0)-.505f)<.00001f);CHECK(progress(1)==.25f);CHECK(sim->checksum()==hash);
    game::triggerState(sim->world()).vars["gold_1"]=200_fx;CHECK(progress(0)==1.f);
    game::triggerState(sim->world()).vars["gold_1"]=-1_fx;CHECK(progress(0)==0.f);
    game::triggerState(sim->world()).vars["price_1"]=0_fx;CHECK(progress(0)==0.f);
    game::triggerState(sim->world()).vars["price_1"]=-5_fx;CHECK(progress(0)==0.f);
    CHECK(game::scriptHud(manifest,game::triggerState(std::as_const(sim->world())),mod(*sim).rules(),2,loc)[0].items[0].progress==0.f);
}
TEST(script_g4_unit_control) {   // direct control, state queries, all commands, killer, radius grid
    const char* src = R"(
        local function ok(name, v) game.set_var(name, v and 1 or 0) end
        function on_start()
          local hall = game.units{owner = 1, type = "townhall"}[1]
          local x, z = game.pos(hall)
          local f = game.spawn("footman", 1, x + 4, z)
          state.f, state.hx, state.hz = f, x, z
          ok("setpos", game.set_pos(f, x + 6, z + 6))
          local nx, nz = game.pos(f)
          ok("setpos_at", nx == x + 6 and nz == z + 6)
          ok("structure_stays", not game.set_pos(hall, x + 10, z))
          game.set_facing(f, 0, 3)
          local dx, dz = game.facing(f)
          ok("facing", dx == fx(0) and dz == fx(1))
          game.set_hp(f, 10)
          ok("hp", game.hp(f) == fx(10))
          local hp0, mx0 = game.hp(f)
          game.set_stat_base(f, "maxHp", mx0 * 2)
          local hp1, mx1 = game.hp(f)
          ok("stat_base", mx1 == mx0 * 2 and hp1 == fx(20))
          game.set_stat_base(f, "maxHp", nil)
          ok("stat_restored", select(2, game.hp(f)) == mx0)
          ok("transform", game.transform(f, "archer") and game.type_of(f) == "archer")
          ok("idle", game.idle(f))
          game.order(f, "move", x + 12, z + 12)
          local o = game.current_order(f)
          ok("order", o and o.order == "move" and o.x == x + 12 and #game.orders(f) == 1 and not game.idle(f))
          game.command(1, {type = "stop", units = {f}})
          game.command(1, {type = "stance", units = {f}, param = "defensive"})
          game.command(1, {type = "formation", units = {f}, param = "wedge"})
          game.command(1, {type = "tribute", resource = "gold", to = 2, amount = 5})
          game.command(1, {type = "end_turn"})
          local px, pz = game.pos(f)
          game.impulse(f, 2, 0)
          ok("impulse", (game.pos(f)) == px + 2)
          game.knockback(f, px, pz, 4)
          ok("knockback", (game.pos(f)) == px + 6)
          -- radius queries (grid) == the full scan, sorted by handle; sort = "dist"
          local all, same = game.units{}, true
          for _, r in ipairs({0, 3, 7, 15, 40}) do
            local want = {}
            for _, h in ipairs(all) do
              local ux, uz = game.pos(h)
              if fx.sqrt((ux - x) * (ux - x) + (uz - z) * (uz - z)) <= r then want[#want + 1] = h end
            end
            local got = game.units{x = x, z = z, radius = r}
            if #got ~= #want then same = false end
            for i = 1, #got do if got[i] ~= want[i] then same = false end end
          end
          ok("grid", same)
          local near = game.units{x = x, z = z, radius = 40, sort = "dist"}
          ok("near_first", near[1] == hall)
          local g = game.spawn("footman", 2, px + 4, pz)
          state.g = g
          ok("owner", game.set_owner(g, 1) and game.owner(g) == 1)
          game.set_owner(g, 2)
        end
        on("unit_died", function(e) if e.unit == state.g then ok("killer", e.killer == state.f) end end)
        on("captured", function(e) if e.unit == state.g then game.add_var("captured", 1) end end)
        every(1, function() if not state.hit then state.hit = true; for i = 1, 40 do game.damage(state.g, 50, state.f) end end end)
    )";
    auto a = scriptSim({{"scripts/c.lua", src}});
    auto b = scriptSim({{"scripts/c.lua", src}});
    for (int i = 0; i < 60; ++i) { a->step(); b->step(); }
    CHECK(a->checksum() == b->checksum());
    auto& vars = game::triggerState(a->world()).vars;
    for (const char* k : {"setpos", "setpos_at", "structure_stays", "facing", "hp", "stat_base", "stat_restored", "transform", "idle",
                          "order", "impulse", "knockback", "grid", "near_first", "owner", "killer"}) {
        if (vars[k] != Real::fromInt(1)) std::printf("  g4: %s failed\n", k);
        CHECK(vars[k] == Real::fromInt(1));
    }
    CHECK(vars["captured"] == Real::fromInt(2));
    for (auto& e : mod(*a).scripts()->log()) if (e.error) std::printf("  log: %s\n", e.text.c_str());
    CHECK(mod(*a).scripts()->errorCount() == 0);
    // ScriptStats is saved / restored
    std::string bytes = a->serialize(), err;
    auto c = scriptSim({{"scripts/c.lua", src}});
    CHECK(c->deserialize(bytes, &err) && c->checksum() == a->checksum());
}

// ---------------- SPATIUM path search migration (stage 45) ----------------
// Every MapGrid / AI / generator path search runs on nav::runBestFirstSearch.
// The golden values were recorded from the pre-migration code (the private
// priority_queue loops) and must never change: replays depend on these paths.
namespace {
struct PathHash {
    uint64_t h = 1469598103934665603ull;
    void add(int64_t v) { for (int i = 0; i < 8; ++i) { h ^= uint64_t(v >> (8 * i)) & 0xff; h *= 1099511628211ull; } }
    void add(Vec3 p) { add(q16(p.x)); add(q16(p.y)); add(q16(p.z)); }
};
// Pre-migration RoadGraph::path, verbatim (selection Dijkstra).
std::vector<uint16_t> legacyRoadPath(const game::RoadGraph& g, World& w, int from, int to) {
    std::vector<uint16_t> out;
    const size_t n = g.nodes.size();
    if (from < 0 || to < 0 || size_t(from) >= n || size_t(to) >= n) return out;
    std::vector<Real> dist(n, Real::fromInt(int64_t(1) << 30));
    std::vector<int> prev(n, -1);
    std::vector<char> done(n, 0);
    dist[size_t(from)] = Real{};
    for (size_t it = 0; it < n; ++it) {
        int u = -1;
        for (size_t k = 0; k < n; ++k) if (!done[k] && (u < 0 || dist[k] < dist[size_t(u)])) u = int(k);
        if (u < 0 || q16(dist[size_t(u)]) >= (int64_t(1) << 46)) break;
        done[size_t(u)] = 1;
        if (u == to) break;
        auto* tu = w.tryGet<Transform>(g.nodes[size_t(u)]);
        if (!tu) continue;
        for (uint16_t v : g.adj[size_t(u)]) {
            auto* tv = w.tryGet<Transform>(g.nodes[v]);
            if (!tv) continue;
            Real d = dist[size_t(u)] + (tv->pos - tu->pos).length();
            if (d < dist[v]) { dist[v] = d; prev[v] = u; }
        }
    }
    if (prev[size_t(to)] < 0 && from != to) return out;
    for (int c = to; c != from; c = prev[size_t(c)]) out.push_back(uint16_t(c));
    std::reverse(out.begin(), out.end());
    return out;
}
} // namespace

TEST(nav_path_search_migration_golden) {
    // Flat grids: grid A*, navmesh and hybrid modes, clearance and soft obstacles, HPA* on a big map, A* costs, flow fields.
    uint64_t flat[3] = {};
    for (int size : {60, 200}) {
        for (uint8_t mode : {uint8_t(game::MapGrid::kPathGrid), uint8_t(game::MapGrid::kPathNavMesh), uint8_t(game::MapGrid::kPathHybrid)}) {
            game::MapGrid g;
            g.init(size, size);
            flatObstacles(g, 3);
            g.hpaMinCells = 128 * 128;   // 200x200: long trips go through HPA*
            g.setPathMode(mode);
            for (int k = 0; k < size; k += 7) g.markSoft(k, (k * 13) % size);
            Random rng(9, uint64_t(size) + mode);
            PathHash ph;
            for (int q = 0; q < 160; ++q) {
                const int a = int(rng.below(uint32_t(size * size))), b = int(rng.below(uint32_t(size * size)));
                const uint8_t layer = q % 5 == 4 ? game::kLayerNaval : game::kLayerGround;
                std::vector<Vec3> path;
                const bool ok = g.findPath(g.cellCenter(a % size, a / size), g.cellCenter(b % size, b / size), layer, path, q % 3 ? 4000 : 1 << 20, q % 4 == 1 ? 2 : 0, q % 6 == 2);
                ph.add(ok); ph.add(int64_t(path.size()));
                for (auto& p : path) ph.add(p);
            }
            if (mode == game::MapGrid::kPathGrid) {
                for (int q = 0; q < 40; ++q) {
                    const int a = int(rng.below(uint32_t(size * size))), b = int(rng.below(uint32_t(size * size)));
                    std::vector<int> cells;
                    ph.add(g.astarCellCost(a, b, game::kLayerGround, &cells));
                    for (int c : cells) ph.add(c);
                }
                for (int goals = 0; goals < 2; ++goals) {
                    int gc;
                    do gc = int(rng.below(uint32_t(size * size))); while (!g.passable(gc % size, gc / size, game::kLayerGround));
                    const int fi = g.flowAcquire(g.centerOf(gc), goals, game::kLayerGround, goals, 1);
                    for (int c = 0; fi >= 0 && c < size * size; c += 3) { ph.add(int64_t(g.flowValue(fi, c))); ph.add(g.flowDir(fi, c)); }
                }
                // AI terrain routes (weighted Dijkstra) on the same grid with synthetic elevation and exposure
                game::AITerrain t;
                t.cells = size * size; t.w = size;
                t.elev.resize(size_t(t.cells)); t.pass.resize(size_t(t.cells)); t.over.resize(size_t(t.cells));
                for (int c = 0; c < t.cells; ++c) {
                    t.pass[size_t(c)] = g.passable(c % size, c / size, game::kLayerGround) ? 1 : 0;
                    t.elev[size_t(c)] = ((c % size) * 37 + (c / size) * 11) % 5 * game::AITerrain::kUnit;
                    t.over[size_t(c)] = ((c % size) * 7 + (c / size) * 29) % 3 * 64;
                }
                std::vector<uint16_t> avoid(size_t(t.cells));
                for (size_t c = 0; c < avoid.size(); ++c) avoid[c] = uint16_t((c * 2654435761u >> 20) % 40);
                for (int q = 0; q < 30; ++q) {
                    std::vector<int> route;
                    // Call-argument order is unspecified; the hashes were recorded with GCC,
                    // which drew these right to left. Draw them in that order explicitly.
                    const int goal = int(rng.below(uint32_t(t.cells))), start = int(rng.below(uint32_t(t.cells)));
                    const bool ok = t.route(g, start, goal, q % 3 * 10, q % 2 * 20, q % 4 ? &avoid : nullptr, route, q % 5 ? 1 << 22 : 300);
                    ph.add(ok);
                    for (int c : route) ph.add(c);
                }
            }
            flat[mode] ^= ph.h * uint64_t(size);
        }
    }
    // Planets: sphere A*, sphere HPA*, string-pulled paths.
    PathHash sp;
    {
        auto sim = planetSim(hpaPlanetMap(4, {53, 24}));
        auto& g = mod(*sim).state(*sim).grid;
        const game::Surface& S = *g.surf;
        Random rng(4, 3);
        for (int q = 0; q < 120; ++q) {
            const int body = q % 3 == 2 ? 1 : 0, N = S.bodies[size_t(body)].faceSize;
            const int ay = int(rng.below(uint32_t(N))), ax = int(rng.below(uint32_t(N))), af = int(rng.below(6));   // GCC order, see above
            const int a = S.gridCell(body, af, ax, ay);
            const int by = int(rng.below(uint32_t(N))), bx = int(rng.below(uint32_t(N))), bf = int(rng.below(6));   // GCC order, see above
            const int b = S.gridCell(body, bf, bx, by);
            const uint8_t layer = q % 2 ? game::kLayerNaval : game::kLayerGround;
            std::vector<int> cells;
            g.sphereHpaMinCells = 0;
            sp.add(g.sphereCellPath(a, b, layer, true, cells)); for (int c : cells) sp.add(c);
            cells.clear();
            sp.add(g.sphereCellPath(a, b, layer, false, cells, q % 4 ? 1 << 30 : 500)); for (int c : cells) sp.add(c);
            std::vector<Vec3> path;
            g.sphereHpaMinCells = q % 2 ? 0 : 1 << 30;
            sp.add(g.findPath(S.cellCenter(a), S.cellCenter(b), layer, path, 1 << 30)); for (auto& p : path) sp.add(p);
            if (body == 0 && q % 5 == 0) {
                const int fi = g.flowAcquire(S.cellCenter(b), 0, game::kLayerGround, 0, 1);
                for (int c = 0; fi >= 0 && c < g.w * g.h; c += 11) sp.add(int64_t(g.flowValue(fi, c)));
            }
        }
    }
    // Road graph: the SPATIUM search equals the former selection Dijkstra.
    int roadMismatch = 0;
    {
        World w;
        game::RoadGraph rg;
        Random rng(17, 1);
        for (int i = 0; i < 120; ++i) {
            const Entity e = w.create();
            if (i % 29 != 7) w.add<Transform>(e).pos = Vec3{Real::fromInt(int64_t(rng.below(200))), Real{}, Real::fromInt(int64_t(rng.below(200)))};
            rg.nodes.push_back(e);
        }
        rg.adj.resize(rg.nodes.size());
        for (size_t i = 0; i < rg.nodes.size(); ++i)
            for (int k = 0; k < 3; ++k) { const uint16_t j = uint16_t(rng.below(uint32_t(rg.nodes.size()))); rg.adj[i].push_back(j); rg.adj[j].push_back(uint16_t(i)); }
        for (int q = 0; q < 300; ++q) {
            const int a = int(rng.below(130)) - 5, b = int(rng.below(130)) - 5;
            if (rg.path(w, a, b) != legacyRoadPath(rg, w, a, b)) ++roadMismatch;
        }
    }
    std::printf("  path golden: grid %016llx nav %016llx hybrid %016llx sphere %016llx roads %d mismatches\n",
                (unsigned long long)flat[0], (unsigned long long)flat[1], (unsigned long long)flat[2], (unsigned long long)sp.h, roadMismatch);
    CHECK(roadMismatch == 0);
    CHECK(aiverse::test::goldenEq(flat[0], NAV_PATH_GOLD_GRID));
    CHECK(aiverse::test::goldenEq(flat[1], NAV_PATH_GOLD_NAV));
    CHECK(aiverse::test::goldenEq(flat[2], NAV_PATH_GOLD_HYBRID));
    CHECK(aiverse::test::goldenEq(sp.h, NAV_PATH_GOLD_SPHERE));
}

// ---------------- Asynchronous unit paths (rules movement.pathRequests "async": NAV path request scheduler) ----------------
namespace {
struct AsyncPathRun { uint64_t sum = 0; int maxServed = 0, waitTicks = 0, arrived = 0; bool roundTrip = true, syncNoWaits = true; };
AsyncPathRun asyncPathRun(bool async, int budget, bool saveLoad = false) {
    Json rules = Json::parseFile(kSkirmish + "/rules.json");
    Json mv = rules["movement"].isObject() ? rules["movement"] : Json::object();
    if (async) { mv.set("pathRequests", Json::string("async")); mv.set("pathBudget", Json::number(int64_t(budget))); mv.set("pathAging", Json::number(int64_t(5))); }
    rules.set("movement", mv);
    const Json map = crowdMap(96, 7);
    SimConfig cfg; cfg.seed = 7;
    auto sim = std::make_unique<Simulation>(cfg, std::make_unique<game::GameCore>());
    sim->setup(rules, map);
    auto& m = mod(*sim);
    const int ft = m.rules().findType("footman");
    auto& g = m.state(*sim).grid;
    std::vector<Entity> units;
    for (int i = 0; units.size() < 30 && i < 24 * 24; ++i) {
        const int x = 2 + (i % 20), y = 2 + i / 20;
        if (!g.passable(x, y, game::kLayerGround)) continue;
        units.push_back(m.spawn(*sim, uint16_t(ft), 1, {Real::fromInt(x) + Real::fromRatio(1, 2), Real{}, Real::fromInt(y) + Real::fromRatio(1, 2)}));
    }
    // one order per unit (no flow-field group): every unit asks for its own A* path on the same tick
    for (size_t i = 0; i < units.size(); ++i) {
        Command c; c.player = 1; c.type = game::kCmdMove; c.units = {units[i]};
        c.point = {Real::fromInt(78 + int(i % 6) * 2), Real{}, Real::fromInt(78 + int(i / 6) * 2)};
        sim->submit(c);
    }
    AsyncPathRun r;
    auto waiting = [&](Simulation& s) { int n = 0; s.world().each<game::Mobile>([&](Entity, game::Mobile& mb) { n += mb.pathWait != 0; }); return n; };
    int prev = 0;
    while (sim->tick() < 1600) {
        sim->step();
        const int now = waiting(*sim);
        if (!async && now) r.syncNoWaits = false;
        if (now) ++r.waitTicks;
        if (prev > now) r.maxServed = std::max(r.maxServed, prev - now);
        if (saveLoad && now && now < int(units.size()) && prev != now && r.roundTrip) {   // save / load with requests still waiting
            const std::string bytes = sim->serialize();
            SimConfig cb; cb.seed = 7;
            Simulation b(cb, std::make_unique<game::GameCore>());
            b.setup(rules, map);
            std::string err;
            if (bytes.empty() || !b.deserialize(bytes, &err) || waiting(b) != now) r.roundTrip = false;
            for (int i = 0; i < 60 && r.roundTrip && sim->tick() < 1600; ++i) { sim->step(); b.step(); if (sim->checksum() != b.checksum()) r.roundTrip = false; }
            if (r.roundTrip && sim->serialize() != b.serialize()) r.roundTrip = false;
            prev = waiting(*sim);
            continue;
        }
        prev = now;
    }
    for (Entity e : units) if ((sim->world().get<Transform>(e).pos - Vec3{Real::fromInt(83), Real{}, Real::fromInt(82)}).xz().length() < Real::fromInt(12)) ++r.arrived;
    r.sum = sim->checksum();
    std::printf("  async paths %d (budget %d): wait ticks %d, max served per tick %d, arrived %d\n", int(async), budget, r.waitTicks, r.maxServed, r.arrived);
    return r;
}
} // namespace

TEST(async_unit_paths_through_scheduler) {
    const AsyncPathRun s = asyncPathRun(false, 0);
    CHECK(s.syncNoWaits);          // default rules: searches run when asked, no unit ever waits
    const AsyncPathRun a = asyncPathRun(true, 4);
    CHECK(a.waitTicks >= 30 / 4 - 1);   // 30 searches at 4 per tick: spread over ticks
    CHECK(a.maxServed == 4);
    CHECK(a.arrived >= 27 && s.arrived >= 27);
    const AsyncPathRun rt = asyncPathRun(true, 4, true);
    CHECK(rt.roundTrip);           // waiting requests live in ECS: a loaded save continues bit for bit
    CHECK(rt.sum == a.sum);        // deterministic (saving changes nothing)
    CHECK(s.sum != a.sum);         // the option really changes when units start
}
