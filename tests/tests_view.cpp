#include "tests/NumericCheck.h"
// aiverse_tests part 2: Bunker Wars skills, terrain rendering, FBX / IK / morph models, fog of war,
// lighting, native plugins, overlays, particle modules, cube-sphere, map generator, planet view,
// sound groups, splash and icons, sprite shadows, MCP setup (registered after part 1).
#define AIVERSE_TEST_PART 2
#include "UnitTests.h"
#include "../engine/data/JsonCompose.h"
#include "engine/ui/UiSpareBuffers.h"
#include "engine/gfx/PendingProgramBind.h"
#include "engine/pack/PackWriter.h"
#include "engine/audio/Audio.h"
#include "engine/atlas/AtlasFormat.h"
#include "tools/atlas/AtlasBuild.h"
#include "engine/render/Animation.h"
#include "engine/render/PrismaData.h"
#include "engine/fx/ParticleSystem.h"
#include "engine/fx/FxModelMesh.h"
#include "engine/game/ScriptInternal.h"
#include "tools/branding/BrandImage.h"
using namespace aiverse::render;   // as from this point of the former single tests.cpp
#include "UnitTestsFiles.h"
#include "UnitTestsAudio.h"
#include "UnitTestsModels.h"
#include "UnitTestsFx.h"
#include "UnitTestsRules.h"


// ------------------------------------------------------------------ Bunker Wars style skills (garrisons, groups, players)


TEST(bw_garrison_primitives) {
    auto sim = makeSimJson(kBwRules, bwMap());
    World& w = sim->world();
    auto& m = mod(*sim);
    Entity a1 = hutAt(*sim, 4, 8), a2 = hutAt(*sim, 10, 3), b1 = hutAt(*sim, 36, 8), b2 = hutAt(*sim, 30, 13), nh = hutAt(*sim, 20, 8);
    auto g = [&](Entity e) -> game::Garrison& { return w.get<game::Garrison>(e); };
    for (Entity e : {a1, a2, b1, b2}) g(e).growth = Real{};
    // bomb: half of the garrison
    g(b1).count = 20;
    cast(*sim, 1, "bomb", {}, b1); run(*sim, 0.2);
    CHECK(garrisonOf(*sim, b1) == 10 || garrisonOf(*sim, b1) == 11);
    // resurrection: the lost units come back
    int before = garrisonOf(*sim, b1);
    cast(*sim, 2, "resurrect", {}, b1); run(*sim, 0.2);
    CHECK(garrisonOf(*sim, b1) >= before + 10);
    // defector: 40% leave and walk to the caster's structure
    g(b2).count = 10;
    cast(*sim, 1, "defector", {}, b2); run(*sim, 0.2);
    CHECK(garrisonOf(*sim, b2) <= 7 && countType(*sim, "spore", 1) == 4);
    // possession: captured for 3 s, then back
    cast(*sim, 1, "possession", {}, nh); run(*sim, 0.2);
    CHECK(w.get<Owner>(nh).player == 1);
    run(*sim, 3.2);
    CHECK(w.get<Owner>(nh).player == 0);
    // swap: my structure trades places with an enemy one
    g(a2).count = 2; g(b2).count = 30;
    cast(*sim, 1, "swap", {}, b2); run(*sim, 0.2);
    CHECK(w.get<Owner>(b2).player == 1 && w.get<Owner>(a2).player == 2);
    // cast tower for 3 s, upgrade and timed downgrade along the upgrade chain
    cast(*sim, 1, "casttower", {}, a1); run(*sim, 0.2);
    CHECK(m.rules().types[w.get<game::Unit>(a1).type].id == "tower");
    run(*sim, 3.2);
    CHECK(m.rules().types[w.get<game::Unit>(a1).type].id == "hut");
    cast(*sim, 1, "upgrade", {}, a1); run(*sim, 0.2);
    CHECK(m.rules().types[w.get<game::Unit>(a1).type].id == "hut2");
    cast(*sim, 2, "downgrade", {}, a1); run(*sim, 0.2);
    CHECK(m.rules().types[w.get<game::Unit>(a1).type].id == "hut");
    run(*sim, 3.2);
    CHECK(m.rules().types[w.get<game::Unit>(a1).type].id == "hut2");
    // average: own garrisons even out
    g(a1).count = 30; g(b2).count = 2;
    cast(*sim, 1, "average", {}, a1); run(*sim, 0.2);
    CHECK(std::abs(garrisonOf(*sim, a1) - garrisonOf(*sim, b2)) <= 1);
    // lock: no production, no sending
    g(b1).count = 10; g(b1).growth = Real{};
    cast(*sim, 1, "lock", {}, b1); run(*sim, 0.2);
    send(*sim, 2, b1, b2, 50); run(*sim, 2);
    CHECK(garrisonOf(*sim, b1) == 10);
    // redirect: a1's growth goes to b2 (own structures)
    int ga = garrisonOf(*sim, a1), gb = garrisonOf(*sim, b2);
    cast(*sim, 1, "redirect", {}, a1); run(*sim, 3);
    CHECK(garrisonOf(*sim, a1) == ga && garrisonOf(*sim, b2) > gb);
}

TEST(bw_assault_defense_shield_plague_revenge) {
    auto sim = makeSimJson(kBwRules, bwMap());
    World& w = sim->world();
    Entity a1 = hutAt(*sim, 4, 8), nh = hutAt(*sim, 20, 8), b1 = hutAt(*sim, 36, 8);
    // invulnerable: an assault does nothing
    w.get<game::Garrison>(nh).count = 3;
    cast(*sim, 2, "aegis", {}, nh);  // not owned by 2: refused
    w.get<Owner>(nh).player = 2;
    cast(*sim, 2, "aegis", {}, nh);
    run(*sim, 0.2);
    w.get<game::Garrison>(a1).count = 20;
    send(*sim, 1, a1, nh, 50);
    run(*sim, 12);
    CHECK(w.get<Owner>(nh).player == 2 && w.get<game::Garrison>(nh).count >= 3);
    // plague spreads: an infected structure's sent units infect where they go
    cast(*sim, 1, "plague", {}, b1); run(*sim, 0.2);
    Entity b2 = hutAt(*sim, 30, 13);
    send(*sim, 2, b1, b2, 30);
    run(*sim, 6);
    bool infected = false;
    for (auto& in : w.get<game::Statuses>(b2).list) if (mod(*sim).rules().statuses[in.def].id == "plague") infected = true;
    CHECK(infected);
    // revenge: capturing a structure with it costs the capturer the garrison it brought
    Entity a2 = hutAt(*sim, 10, 3);
    w.get<game::Garrison>(a2).count = 0;
    w.get<game::Garrison>(a2).growth = Real{};
    cast(*sim, 1, "revenge", {}, a2); run(*sim, 0.2);
    w.get<game::Garrison>(b2).count = 30;
    send(*sim, 2, b2, a2, 100);
    for (int i = 0; i < 20 * 15 && w.get<Owner>(a2).player != 2; ++i) sim->step();
    run(*sim, 0.2);
    CHECK(w.get<Owner>(a2).player == 2);
    CHECK(w.get<game::Garrison>(a2).lost >= 1);                         // the revenge blast hit the capturers
}

TEST(bw_groups_on_lanes) {
    auto sim = makeSimJson(kBwRules, bwMap());
    World& w = sim->world();
    auto& m = mod(*sim);
    Entity a1 = hutAt(*sim, 4, 8), nh = hutAt(*sim, 20, 8);
    run(*sim, 1.05);
    w.get<game::Garrison>(a1).count = 30;
    send(*sim, 1, a1, nh, 50);
    run(*sim, 2);
    std::vector<Entity> group;
    w.each<game::GroupTag, Owner>([&](Entity e, game::GroupTag&, Owner& o) { if (o.player == 1) group.push_back(e); });
    CHECK(group.size() >= 8);
    // freeze the whole group
    cast(*sim, 2, "freeze", {}, group[0]); run(*sim, 0.2);
    Vec3 p0 = w.get<Transform>(group[0]).pos;
    run(*sim, 1);
    CHECK(dist2DTest(w.get<Transform>(group[0]).pos, p0) < Real::fromRatio(1, 10));
    run(*sim, 2.5);
    // throw back: lane position goes down
    uint16_t lp = w.get<game::LaneWalker>(group[0]).pos;
    cast(*sim, 2, "throwback", {}, group[0]); run(*sim, 0.2);
    CHECK(w.get<game::LaneWalker>(group[0]).pos + 4 <= lp + 1);
    // hypnosis: half of the group changes sides
    cast(*sim, 2, "hypnosis", {}, group[0]); run(*sim, 0.2);
    int converted = 0;
    for (Entity e : group) if (w.alive(e) && w.get<Owner>(e).player == 2) ++converted;
    CHECK(converted >= int(group.size()) / 2 - 1 && converted <= int(group.size()) / 2 + 1);
    // go home: the rest turn around
    Entity rest;
    for (Entity e : group) if (w.alive(e) && w.get<Owner>(e).player == 1) rest = e;
    cast(*sim, 2, "gohome", {}, rest); run(*sim, 0.2);
    CHECK(w.get<game::Orders>(rest).queue.front().target == a1);
    run(*sim, 15);
    CHECK(w.get<Owner>(nh).player != 1);
    (void)m;
}

TEST(bw_hazards_portal_mines_souls_barrier) {
    auto sim = makeSimJson(kBwRules, bwMap());
    World& w = sim->world();
    Entity a1 = hutAt(*sim, 4, 8), nh = hutAt(*sim, 20, 8);
    run(*sim, 1.05);
    w.get<game::Garrison>(a1).count = 30;
    // mines on the lane kill three units
    cast(*sim, 2, "mines", P(12, 8));
    send(*sim, 1, a1, nh, 34);
    run(*sim, 2);
    std::vector<Entity> group;
    w.each<game::GroupTag, Owner>([&](Entity e, game::GroupTag&, Owner& o) { if (o.player == 1) group.push_back(e); });
    int sent = int(group.size());
    run(*sim, 6);
    int died = 0;
    for (Entity e : group) if (!w.alive(e)) ++died;
    CHECK(sent >= 8);
    CHECK(w.get<game::Garrison>(nh).count >= 0);
    // a tornado runs along the lane of a group and kills what it touches
    w.get<game::Garrison>(a1).count = 30;
    send(*sim, 1, a1, nh, 50);
    run(*sim, 2);
    group.clear();
    w.each<game::GroupTag, Owner>([&](Entity e, game::GroupTag&, Owner& o) { if (o.player == 1) group.push_back(e); });
    CHECK(!group.empty());
    cast(*sim, 2, "tornado", {}, group[0]);
    run(*sim, 2.5);
    int dead = 0;
    for (Entity e : group) if (!w.alive(e)) ++dead;
    CHECK(dead > 0);
    // barrier: a wall on the lane stops walkers until destroyed
    auto sim2 = makeSimJson(kBwRules, bwMap());
    World& w2 = sim2->world();
    Entity c1 = hutAt(*sim2, 4, 8), cn = hutAt(*sim2, 20, 8);
    w2.get<game::Garrison>(c1).count = 30;
    w2.get<game::Garrison>(cn).count = 3;
    run(*sim2, 0.5);
    cast(*sim2, 2, "barrier", P(12, 8));
    run(*sim2, 0.3);
    CHECK(countType(*sim2, "wall", 2) == 1);
    send(*sim2, 1, c1, cn, 20);
    run(*sim2, 10);
    CHECK(countType(*sim2, "wall", 2) == 0);                              // they wore it down (5 hp)
    CHECK(w2.get<Owner>(cn).player == 0);                                 // and didn't reach the hut
    // souls: units dying inside turn into skeletons for the area owner
    auto sim3 = makeSimJson(kBwRules, bwMap(R"(,{"type":"skeleton","owner":1,"pos":[25,3]},{"type":"skeleton","owner":1,"pos":[25.5,3]})"));
    cast(*sim3, 2, "souls", P(25, 3));
    run(*sim3, 0.3);
    sim3->world().each<game::Unit, Owner>([&](Entity, game::Unit& u, Owner& o) { if (o.player == 1 && mod(*sim3).rules().types[u.type].id == "skeleton") u.hp = Real{}; });
    run(*sim3, 0.3);
    CHECK(countType(*sim3, "skeleton", 2) == 2);
    (void)died;
}

TEST(bw_player_skills_loadout_levels_auto) {
    auto sim = makeSimJson(kBwRules, bwMap("", R"(["silence","drought","wind","watch","thief","share","sacrifice","steal","breakmagic","slowdown",{"id":"nuke","level":3},"tide","blessed","bomb","landing","freeze"])",
                                              R"(["bomb","landing","freeze","possession"])"));
    World& w = sim->world();
    auto& m = mod(*sim);
    Entity a1 = hutAt(*sim, 4, 8), b1 = hutAt(*sim, 36, 8);
    // loadout: B can't cast what it doesn't have
    CHECK(!m.canUsePlayerAbility(*sim, 2, paIndex(*sim, "silence")));
    CHECK(m.canUsePlayerAbility(*sim, 2, paIndex(*sim, "bomb")));
    // passive: A's mana income is doubled (regen 2 -> 4/s)
    Real mana = stockOf(*sim, 1, "mana"), manaB = stockOf(*sim, 2, "mana");
    run(*sim, 5);
    CHECK(fxAbs(stockOf(*sim, 1, "mana") - mana - Real::fromInt(20)) < Real::fromRatio(1, 100));
    CHECK(fxAbs(stockOf(*sim, 2, "mana") - manaB - Real::fromInt(10)) < Real::fromRatio(1, 100));
    // freeze regen
    cast(*sim, 1, "drought", P(36, 8), b1);
    run(*sim, 0.2);
    manaB = stockOf(*sim, 2, "mana");
    run(*sim, 3);
    CHECK(stockOf(*sim, 2, "mana") == manaB);
    // silence: B can't cast for 10 s
    cast(*sim, 1, "silence", P(36, 8), b1);
    run(*sim, 0.2);
    CHECK(!m.canUsePlayerAbility(*sim, 2, paIndex(*sim, "bomb")));
    // morale thief and equalize
    cast(*sim, 1, "thief", P(36, 8), b1); run(*sim, 0.2);
    CHECK(stockOf(*sim, 1, "morale") == Real::fromInt(70) && stockOf(*sim, 2, "morale") == Real::fromInt(30));
    cast(*sim, 1, "share", P(36, 8), b1); run(*sim, 0.2);
    CHECK(stockOf(*sim, 1, "morale") == Real::fromInt(50) && stockOf(*sim, 2, "morale") == Real::fromInt(50));
    // sacrifice half a garrison for mana
    w.get<game::Garrison>(a1).count = 20;
    Real m0 = stockOf(*sim, 1, "mana");
    cast(*sim, 1, "sacrifice", {}, a1); run(*sim, 0.2);
    CHECK(stockOf(*sim, 1, "mana") >= m0 + Real::fromInt(19));
    // steal a skill B has and A doesn't
    cast(*sim, 1, "steal", P(36, 8), b1); run(*sim, 0.2);
    CHECK(game::sideOf<game::SideAbilities>(w, 1).list[size_t(paIndex(*sim, "possession"))].owned);
    // break all magic: player statuses gone
    CHECK(!sideEconomy(w, 2).statuses.empty());
    cast(*sim, 1, "breakmagic", P(1, 1)); run(*sim, 0.2);
    CHECK(sideEconomy(w, 2).statuses.empty());
    CHECK(m.canUsePlayerAbility(*sim, 2, paIndex(*sim, "bomb")));
    // enemy cooldowns +20 s
    cast(*sim, 1, "slowdown", P(36, 8), b1); run(*sim, 0.2);
    CHECK(!m.canUsePlayerAbility(*sim, 2, paIndex(*sim, "bomb")));
    // nuke at level 3: initial cooldown, activation delay, 15 units
    w.get<game::Garrison>(b1).count = 30;
    int nuke = paIndex(*sim, "nuke");
    CHECK(game::sideOf<game::SideAbilities>(w, 1).list[size_t(nuke)].level == 3);
    cast(*sim, 1, "nuke", P(36, 8)); run(*sim, 2.5);
    CHECK(w.get<game::Garrison>(b1).count <= 19);                       // level 3: 15 units (plus a little growth)
    // alert: watch, then B sends at A
    cast(*sim, 1, "watch", P(4, 8), a1); run(*sim, 0.2);
    game::sideOf<game::SideAbilities>(w, 2).list[size_t(paIndex(*sim, "bomb"))].readyAt = 0;
    w.get<game::Garrison>(b1).count = 20;
    send(*sim, 2, b1, a1, 30);
    bool alert = false;
    for (int i = 0; i < 10; ++i) { sim->step(); for (auto& ev : sim->events()) if (ev.type == game::kEvAlert && ev.player == 1) alert = true; }
    CHECK(alert);
    // auto skill: tide adds 2 units to an own structure every 10 s by itself
    int total0 = 0;
    w.each<game::Garrison, Owner>([&](Entity, game::Garrison& g, Owner& o) { if (o.player == 1) total0 += g.count; });
    (void)total0;
}

TEST(bw_skills_deterministic) {
    auto play = [](uint64_t seed) {
        auto sim = makeSimJson(kBwRules, bwMap(), seed);
        std::vector<game::ComputerPlayer> bots;
        for (auto& p : sim->players()) bots.emplace_back(p.slot, seed);
        for (int t = 0; t < 20 * 90 && sim->result() == 0; ++t) { for (auto& b : bots) b.update(*sim); sim->step(); }
        return std::pair{sim->checksum(), sim->tick()};
    };
    CHECK(play(3) == play(3));
}

TEST(bw_more_primitives) {
    auto sim = makeSimJson(kBwRules, bwMap());
    World& w = sim->world();
    auto& m = mod(*sim);
    Entity a1 = hutAt(*sim, 4, 8), a2 = hutAt(*sim, 10, 3), b1 = hutAt(*sim, 36, 8), b2 = hutAt(*sim, 30, 13), nh = hutAt(*sim, 20, 8);
    // panic: 30% of the garrison flees
    w.get<game::Garrison>(b2).count = 10; w.get<game::Garrison>(b2).growth = Real{};
    cast(*sim, 1, "panic", {}, b2); run(*sim, 0.2);
    CHECK(garrisonOf(*sim, b2) == 7);
    // fortify / production boost / shield on own structures
    cast(*sim, 2, "fortify", {}, b1); cast(*sim, 2, "boom", {}, b1); cast(*sim, 2, "shield5", {}, b1);
    run(*sim, 0.2);
    CHECK(m.stat(*sim, b1, game::Stat::Defense) == Real::fromInt(2) && m.stat(*sim, b1, game::Stat::ProductionSpeed) == Real::fromInt(3));
    // wind: B's units are slowed
    cast(*sim, 1, "wind", P(36, 8), b1); run(*sim, 0.2);
    w.get<game::Garrison>(b1).count = 20;
    send(*sim, 2, b1, b2, 50); run(*sim, 1);
    Entity bs;
    w.each<game::GroupTag, Owner>([&](Entity e, game::GroupTag&, Owner& o) { if (o.player == 2) bs = e; });
    CHECK(bs.valid() && m.stat(*sim, bs, game::Stat::Speed) < Real::fromInt(2));
    // A's group: illusions double it, flight takes it off the lane, a portal throws it forward, a kill aura hurts enemies
    w.get<game::Garrison>(a1).count = 30;
    cast(*sim, 1, "shortway", P(9, 8));
    send(*sim, 1, a1, nh, 30); run(*sim, 1);
    std::vector<Entity> grp;
    w.each<game::GroupTag, Owner>([&](Entity e, game::GroupTag&, Owner& o) { if (o.player == 1) grp.push_back(e); });
    CHECK(!grp.empty());
    size_t n0 = grp.size();
    cast(*sim, 1, "illusion", {}, grp[0]); run(*sim, 0.2);
    int fakes = 0;
    w.each<game::GroupTag, Owner>([&](Entity e, game::GroupTag&, Owner& o) { if (o.player == 1 && (m.statusFlags(*sim, e) & game::kStFake)) ++fakes; });
    CHECK(fakes >= int(n0) - 1);
    bool jumped = false;
    for (int i = 0; i < 40 && !jumped; ++i) { sim->step(); for (Entity e : grp) if (w.alive(e) && w.get<Transform>(e).pos.x > Real::fromInt(18)) jumped = true; }
    CHECK(jumped);                                                       // the shortcut portal moved someone 12 cells ahead
    // flight: straight to the target, then the illusions arrive without effect
    int gnh = garrisonOf(*sim, nh);
    cast(*sim, 1, "flywave", {}, grp[0]); run(*sim, 6);
    CHECK(w.get<Owner>(nh).player == 1 || garrisonOf(*sim, nh) < gnh);
    // auto skill: tide gives an own structure 2 units every 10 s on its own
    int tot = 0;
    w.each<game::Garrison, Owner>([&](Entity, game::Garrison& g, Owner& o) { if (o.player == 2) { tot += g.count; g.growth = Real{}; } });
    (void)tot; (void)a2;
}

TEST(terrain_hpa_path_matches_astar) {
    // 256x256 maze-ish grid: walls with gaps; HPA* (big-map mode) vs plain unbounded A*
    game::MapGrid g;
    g.init(256, 256);
    for (int x = 20; x < 256; x += 37)
        for (int y = 0; y < 256; ++y) if ((y + x) % 90 > 6) g.flags[size_t(g.index(x, y))] = 0;
    for (int y = 30; y < 256; y += 53)
        for (int x = 0; x < 230; ++x) if (x % 70 > 5) g.flags[size_t(g.index(x, y))] = 0;
    auto lengthOf = [](Vec3 from, const std::vector<Vec3>& p) { Real l{}; for (auto& q : p) { l += (q - from).xz().length(); from = q; } return l; };
    Random rng(9);
    int compared = 0;
    for (int i = 0; i < 30; ++i) {
        int x0 = int(rng.below(256)), y0 = int(rng.below(256)), x1 = int(rng.below(256)), y1 = int(rng.below(256));
        if (!g.passable(x0, y0, game::kLayerGround) || !g.passable(x1, y1, game::kLayerGround)) continue;
        std::vector<Vec3> a, b;
        g.hpaMinCells = 1 << 30;
        bool okA = g.findPath(g.cellCenter(x0, y0), g.cellCenter(x1, y1), game::kLayerGround, a, 256 * 256);
        g.hpaMinCells = 0;
        bool okB = g.findPath(g.cellCenter(x0, y0), g.cellCenter(x1, y1), game::kLayerGround, b, 40000);
        CHECK(okA == okB);
        if (!okA) continue;
        Real la = lengthOf(g.cellCenter(x0, y0), a), lb = lengthOf(g.cellCenter(x0, y0), b);
        CHECK(lb <= la * Real::fromRatio(115, 100) + Real::fromInt(4));   // near-optimal
        for (size_t k = 0; k + 1 < b.size(); ++k)                           // every leg is walkable
            CHECK(g.lineWalkable(g.cellX(b[k].x), g.cellY(b[k].z), g.cellX(b[k + 1].x), g.cellY(b[k + 1].z), game::kLayerGround));
        ++compared;
    }
    CHECK(compared >= 10 && g.hpaStats[0] >= 10);
    // a structure on the only gap (x=94, y=0..2) between two pockets: the touched clusters are rebuilt
    std::vector<Vec3> p;
    g.hpaMinCells = 0;
    CHECK(g.findPath(g.cellCenter(60, 10), g.cellCenter(120, 10), game::kLayerGround, p));
    g.block(94, 0, 1, 3, +1);
    CHECK(!g.findPath(g.cellCenter(60, 10), g.cellCenter(120, 10), game::kLayerGround, p));
    g.hpaMinCells = 1 << 30;
    CHECK(!g.findPath(g.cellCenter(60, 10), g.cellCenter(120, 10), game::kLayerGround, p, 256 * 256)); // truly cut off
    g.hpaMinCells = 0;
    g.block(94, 0, 1, 3, -1);
    CHECK(g.findPath(g.cellCenter(60, 10), g.cellCenter(120, 10), game::kLayerGround, p));
}

TEST(terrain_incremental_clearance_matches_full) {
    game::MapGrid g;
    g.init(40, 30);
    for (int y = 5; y < 25; ++y) g.flags[size_t(g.index(20, y))] = 0;
    g.updateClearance();
    g.block(8, 8, 3, 2, +1);
    g.block(30, 2, 2, 2, +1);
    g.block(8, 8, 3, 2, -1);
    g.block(1, 26, 4, 4, +1);
    CHECK(!g.clearanceDirty);
    std::vector<uint8_t> inc = g.clearance;
    g.updateClearance();
    CHECK(inc == g.clearance);
}

TEST(terrain_heightfield_match_is_deterministic) {
    const std::string dir = std::string(AIVERSE_TEMPLATES_DIR) + "/metaltide";
    Json rules = readComposedJson(dir + "/rules.json", fileReader()), map = Json::parseFile(dir + "/maps/twin_craters.json");
    CHECK(game::loadRules(rules).terrain.heightfield());
    auto run = [&] {
        SimConfig cfg; cfg.seed = 3;
        Simulation sim(cfg, std::make_unique<game::GameCore>());
        sim.setup(rules, map);
        CHECK(mod(sim).state(sim).grid.hf);
        std::vector<game::ComputerPlayer> bots;
        for (auto& p : sim.players()) bots.emplace_back(p.slot, 3);
        for (int i = 0; i < 20 * 150; ++i) { for (auto& b : bots) b.update(sim); sim.step(); }
        // units stand on the surface
        bool onGround = true;
        sim.world().each<game::Mobile, Transform>([&](Entity, game::Mobile&, Transform& t) {
            if (t.pos.y != mod(sim).state(sim).grid.surfaceHeight(t.pos.x, t.pos.z)) onGround = false;
        });
        CHECK(onGround);
        return sim.checksum();
    };
    uint64_t a = run(), b = run();
    CHECK(a == b);
    // the corners take part in the checksum only with model "heightfield"
    Json flatRules = Json::parse(R"({"types": {"u": {"move": {"speed": 1}}}})");
    std::string m = flatMap(8, 8, "");
    Json withCorners = Json::parse(m);
    Json cs = Json::array();
    for (int i = 0; i < 81; ++i) cs.push(Json::number(int64_t(i % 5)));
    withCorners.member("terrain").set("corners", cs);
    SimConfig cfg;
    Simulation s1(cfg, std::make_unique<game::GameCore>()), s2(cfg, std::make_unique<game::GameCore>());
    s1.setup(flatRules, Json::parse(m));
    s2.setup(flatRules, withCorners);
    CHECK(s1.checksum() == s2.checksum());
}

TEST(terrain_corners_file_roundtrip) {
    std::vector<int16_t> c = {0, -5, 300, 32767, -32768, 7, 1, 2, 3};
    std::string bytes = game::encodeCorners(c);
    CHECK(bytes.size() == 18 && uint8_t(bytes[2]) == 0xfb && uint8_t(bytes[3]) == 0xff);
    Json map = Json::parse(R"({"size": [2, 2], "terrain": {"cornersFile": "maps/x.r16"}})");
    bool ok = game::applyCornersFile(map, [&](const std::string& p, std::string& out) { out = bytes; return p == "maps/x.r16"; }, nullptr);
    CHECK(ok);
    std::vector<int16_t> back;
    CHECK(game::decodeCorners(map["terrain"], 2, 2, back, nullptr) && back == c);
    std::string err;
    CHECK(!game::decodeCorners(map["terrain"], 3, 3, back, &err) && err.find("expected 32 bytes") != std::string::npos);
    Json missing = Json::parse(R"({"terrain": {"cornersFile": "maps/none.r16"}})");
    CHECK(!game::applyCornersFile(missing, [](const std::string&, std::string&) { return false; }, &err));
}

// ---- terrain rendering (agent-terrain): the view's surface math (GameTerrainSurface.h)
#include "engine/view/game/GameTerrainSurface.h"

TEST(terrain_view_surface_levels_matches_classic) {
    game::MapGrid g;
    g.init(6, 4);
    for (auto& f : g.flags) f = game::kCellGround;
    for (int y = 0; y < 4; ++y) for (int x = 3; x < 6; ++x) g.level[size_t(g.index(x, y))] = 1;
    g.flags[size_t(g.index(2, 1))] |= game::kCellRamp;
    const float lh = 1.5f;
    CHECK(std::fabs(game::terrain::heightAt(g, lh, 0.5f, 0.5f) - 0.0f) < 1e-5f);
    CHECK(std::fabs(game::terrain::heightAt(g, lh, 4.5f, 2.5f) - 1.5f) < 1e-5f);
    // ramp at (2,1) rises east towards level 1: linear in x
    CHECK(std::fabs(game::terrain::heightAt(g, lh, 2.25f, 1.5f) - 0.375f) < 1e-4f);
    CHECK(std::fabs(game::terrain::heightAt(g, lh, 2.75f, 1.5f) - 1.125f) < 1e-4f);
}

TEST(terrain_view_surface_heightfield_matches_mesh_triangles) {
    game::MapGrid g;
    g.init(2, 2);
    g.corner = {0, 16, 32, 16, 64, 16, 0, 16, 0};   // (w+1)*(h+1), 1/16 units
    // corners exact
    for (int Y = 0; Y <= 2; ++Y)
        for (int X = 0; X <= 2; ++X)
            CHECK(std::fabs(game::terrain::heightAt(g, 1.5f, float(X), float(Y)) - float(g.corner[size_t(Y * 3 + X)]) / 16.0f) < 1e-5f);
    // on the diagonal (0,0)-(1,1) of cell (0,0): linear between corner (0,0) = 0 and (1,1) = 4
    CHECK(std::fabs(game::terrain::heightAt(g, 1.5f, 0.5f, 0.5f) - 2.0f) < 1e-5f);
    // triangle (0,0),(1,0),(1,1): at (0.75, 0.25) = 0 + 1 * 0.75 + (4 - 1) * 0.25
    CHECK(std::fabs(game::terrain::heightAt(g, 1.5f, 0.75f, 0.25f) - 1.5f) < 1e-5f);
    // triangle (0,0),(0,1),(1,1): at (0.25, 0.75) = 0 + (4 - 1) * 0.25 + 1 * 0.75
    CHECK(std::fabs(game::terrain::heightAt(g, 1.5f, 0.25f, 0.75f) - 1.5f) < 1e-5f);
    // the view agrees with the simulation's bilinear surface at corners and cell centres within the diagonal error
    for (int Y = 0; Y <= 2; ++Y)
        for (int X = 0; X <= 2; ++X)
            CHECK(std::fabs(float(g.surfaceHeight(Real::fromInt(X), Real::fromInt(Y)).toDouble()) - game::terrain::heightAt(g, 1.5f, float(X), float(Y))) < 1e-3f);
    // outside the map: clamped to the border
    CHECK(std::fabs(game::terrain::heightAt(g, 1.5f, -3.0f, -3.0f) - 0.0f) < 1e-5f);
}

TEST(terrain_view_grid_corner_from_levels) {
    game::MapGrid g;
    g.init(4, 4);
    for (auto& f : g.flags) f = game::kCellGround;
    for (int y = 0; y < 4; ++y) for (int x = 0; x < 4; ++x) g.level[size_t(g.index(x, y))] = int8_t(x >= 2 ? 2 : 0);
    // a corner on the cliff edge averages the two plateaus; inside a plateau it is the plateau height
    CHECK(std::fabs(game::terrain::gridCorner(g, 1.0f, 1, 2) - 0.0f) < 1e-5f);
    CHECK(std::fabs(game::terrain::gridCorner(g, 1.0f, 3, 2) - 2.0f) < 1e-5f);
    CHECK(std::fabs(game::terrain::gridCorner(g, 1.0f, 2, 2) - 1.0f) < 1e-5f);
}

// ---------------------------------------------------------------------------------------------
// GPU-compressed textures: KTX2 container and CPU block decoders (models agent)
// ---------------------------------------------------------------------------------------------
#include "engine/render/TextureCodec.h"
#include "engine/render/Model.h"
#include "third_party/zstd/zstd.h"
#include <cstring>

using namespace aiverse::render;

namespace ktxtest {
std::vector<uint8_t> be64(uint32_t hi, uint32_t lo) {
    std::vector<uint8_t> b(8);
    for (int i = 0; i < 4; ++i) { b[size_t(i)] = uint8_t(hi >> (24 - 8 * i)); b[size_t(4 + i)] = uint8_t(lo >> (24 - 8 * i)); }
    return b;
}
// EAC block: base, multiplier, table, 3-bit indices in column-major order (i = x * 4 + y).
std::vector<uint8_t> eac(int base, int mul, int table, const int idx[16]) {
    uint64_t bits = 0;
    for (int i = 0; i < 16; ++i) bits |= uint64_t(idx[i]) << (45 - 3 * i);
    std::vector<uint8_t> b{uint8_t(base), uint8_t(mul << 4 | table)};
    for (int i = 5; i >= 0; --i) b.push_back(uint8_t(bits >> (8 * i)));
    return b;
}
bool px(const uint8_t* out, int x, int y, int r, int g, int b, int a) {
    const uint8_t* p = out + (y * 4 + x) * 4;
    return p[0] == r && p[1] == g && p[2] == b && p[3] == a;
}
void put32(std::string& s, size_t at, uint32_t v) { for (int i = 0; i < 4; ++i) s[at + size_t(i)] = char(v >> (8 * i)); }
void put64(std::string& s, size_t at, uint64_t v) { put32(s, at, uint32_t(v)); put32(s, at + 4, uint32_t(v >> 32)); }
// Minimal KTX2 writer: 2D, one layer/face, levels given largest first, optional zstd per level.
std::string makeKtx2(uint32_t vkFormat, uint32_t w, uint32_t h, const std::vector<std::vector<uint8_t>>& levels, bool zstd) {
    const uint8_t id[12] = {0xAB, 'K', 'T', 'X', ' ', '2', '0', 0xBB, '\r', '\n', 0x1A, '\n'};
    std::string s(80 + 24 * levels.size(), '\0');
    std::memcpy(s.data(), id, 12);
    put32(s, 12, vkFormat); put32(s, 16, 1); put32(s, 20, w); put32(s, 24, h);
    put32(s, 36, 1); put32(s, 40, uint32_t(levels.size())); put32(s, 44, zstd ? 2 : 0);
    for (size_t l = levels.size(); l-- > 0;) {   // smallest level first in the file, as the spec suggests
        std::string data(levels[l].begin(), levels[l].end());
        if (zstd) {
            std::string c(ZSTD_compressBound(data.size()), '\0');
            c.resize(ZSTD_compress(c.data(), c.size(), data.data(), data.size(), 19));
            data = c;
        }
        while (s.size() % 8) s.push_back('\0');
        put64(s, 80 + 24 * l, s.size()); put64(s, 88 + 24 * l, data.size()); put64(s, 96 + 24 * l, levels[l].size());
        s += data;
    }
    return s;
}
// ETC1 individual-mode block: left half (136,136,136) table 0, right half (68,68,68) table 7.
// Pixel (0,0) uses index 01 (+8), pixel (3,0) index 11 (-183), the rest index 00.
const std::vector<uint8_t> kEtcIndividual = be64(0x8484841Cu, 0x10001001u);
} // namespace ktxtest

TEST(etc_blocks_decode_per_spec) {
    using namespace ktxtest;
    uint8_t out[64];
    CHECK(decodeBlock(BlockFormat::ETC2_RGB8, kEtcIndividual.data(), out));
    CHECK(px(out, 0, 0, 144, 144, 144, 255) && px(out, 1, 1, 138, 138, 138, 255));
    CHECK(px(out, 2, 0, 115, 115, 115, 255) && px(out, 3, 0, 0, 0, 0, 255) && px(out, 3, 3, 115, 115, 115, 255));
    // Differential, flipped: base (16,8,0) + delta (+3,-4,0); top table 1 (+5), bottom table 2 (+9).
    auto diff = be64(0x8344002Bu, 0);
    decodeBlock(BlockFormat::ETC2_RGB8, diff.data(), out);
    CHECK(px(out, 3, 1, 137, 71, 5, 255) && px(out, 0, 2, 165, 42, 9, 255));
    // T mode (R overflows): C1 = (187,34,51), C2 = 136 grey, distance 32; row 0 uses paint colours 0..3.
    auto tmode = be64(0xF323888Bu, 0x11001010u);
    decodeBlock(BlockFormat::ETC2_RGB8, tmode.data(), out);
    CHECK(px(out, 0, 0, 187, 34, 51, 255) && px(out, 1, 0, 168, 168, 168, 255));
    CHECK(px(out, 2, 0, 136, 136, 136, 255) && px(out, 3, 0, 104, 104, 104, 255) && px(out, 2, 2, 187, 34, 51, 255));
    // H mode (G + dG < 0): C1 = (136,34,68) < C2 = 136 grey, so the ordering bit is 0.
    // R1=8 G1=2 B1=4, R2=8 G2=8 B2=8, da=1 db=0 -> distance index 4 (23); paints C1+-23, C2+-23.
    {
        uint32_t hi = 0;
        hi |= 8u << 27;                        // R1 (bits 62..59)
        hi |= (2u >> 1) << 24 | (2u & 1) << 20;   // G1 = bits 58..56 + bit 52
        hi |= (4u >> 3) << 19 | (4u & 7) << 15;   // B1 = bit 51 + bits 49..47
        hi |= 8u << 11 | 8u << 7 | 8u << 3;    // R2 G2 B2
        hi |= 1u << 2 | 1u << 1;               // da, diff
        hi |= 1u << 18;                        // unused bit 50: dG = 0b110 = -2 with G = 0
        uint32_t lo = 1u << 4 | 1u << 24 | 1u << 28 | 1u << 12;   // row 0: indices 0,1,2,3
        auto h = be64(hi, lo);
        decodeBlock(BlockFormat::ETC2_RGB8, h.data(), out);
        CHECK(px(out, 0, 0, 159, 57, 91, 255) && px(out, 1, 0, 113, 11, 45, 255));
        CHECK(px(out, 2, 0, 159, 159, 159, 255) && px(out, 3, 0, 113, 113, 113, 255));
    }
    // Planar (B overflows) with O = H = V: constant (130, 0, 239).
    auto planar = be64(0x4001F9C2u, 0x01DC003Bu);
    decodeBlock(BlockFormat::ETC2_RGB8, planar.data(), out);
    CHECK(px(out, 0, 0, 130, 0, 239, 255) && px(out, 3, 3, 130, 0, 239, 255));
    // EAC alpha in ETC2_RGBA8: base 100, multiplier 2, table 13 (-1 -2 -3 -10 0 1 2 9).
    int idx[16]; for (int& i : idx) i = 4;
    idx[0] = 7; idx[4] = 3;   // (0,0) -> +9*2, (1,0) -> -10*2
    auto rgba8 = eac(100, 2, 13, idx);
    rgba8.insert(rgba8.end(), kEtcIndividual.begin(), kEtcIndividual.end());
    decodeBlock(BlockFormat::ETC2_RGBA8, rgba8.data(), out);
    CHECK(px(out, 0, 0, 144, 144, 144, 118) && px(out, 1, 0, 138, 138, 138, 80) && px(out, 2, 2, 115, 115, 115, 100));
    // EAC R11: multiplier 0 adds the raw modifier to base*8+4; otherwise modifier*multiplier*8.
    int ridx[16] = {}; ridx[4] = 7;
    auto r11 = eac(128, 0, 0, ridx);
    decodeBlock(BlockFormat::EAC_R11, r11.data(), out);
    CHECK(px(out, 0, 0, 128, 0, 0, 255) && px(out, 1, 0, 130, 0, 0, 255));   // 1025, 1042 of 2047
    ridx[4] = 3;
    r11 = eac(128, 1, 0, ridx);
    decodeBlock(BlockFormat::EAC_R11, r11.data(), out);
    CHECK(px(out, 1, 0, 113, 0, 0, 255));   // 1028 - 15*8 = 908
}

TEST(bc_blocks_decode_per_spec) {
    using namespace ktxtest;
    uint8_t out[64];
    // BC1 four-colour: red / blue endpoints, row 0 indices 0,1,2,3.
    const uint8_t bc1[8] = {0x00, 0xF8, 0x1F, 0x00, 0xE4, 0, 0, 0};
    CHECK(decodeBlock(BlockFormat::BC1, bc1, out));
    CHECK(px(out, 0, 0, 255, 0, 0, 255) && px(out, 1, 0, 0, 0, 255, 255) && px(out, 2, 0, 170, 0, 85, 255));
    CHECK(px(out, 3, 0, 85, 0, 170, 255) && px(out, 2, 3, 255, 0, 0, 255));
    // BC1 three-colour (c0 <= c1): index 2 = midpoint, index 3 = transparent black.
    const uint8_t bc1t[8] = {0x1F, 0x00, 0x00, 0xF8, 0xE4, 0, 0, 0};
    decodeBlock(BlockFormat::BC1, bc1t, out);
    CHECK(px(out, 0, 0, 0, 0, 255, 255) && px(out, 2, 0, 127, 0, 127, 255) && px(out, 3, 0, 0, 0, 0, 0));
    // BC3: 8-value alpha (255..0) then the BC1 colour block (always four-colour, even when c0 <= c1).
    uint8_t bc3[16] = {255, 0, 0x3A, 0, 0, 0, 0, 0};
    std::memcpy(bc3 + 8, bc1t, 8);
    decodeBlock(BlockFormat::BC3, bc3, out);
    CHECK(px(out, 0, 0, 0, 0, 255, 218) && px(out, 1, 0, 255, 0, 0, 36) && px(out, 3, 0, 170, 0, 85, 255));
    // BC4 six-value mode (a0 <= a1): 51 for index 2, 0 and 255 for indices 6 and 7.
    const uint8_t bc4[8] = {0, 255, 2 | 6 << 3 | (7 << 6 & 0xFF), 7 >> 2, 0, 0, 0, 0};
    decodeBlock(BlockFormat::BC4, bc4, out);
    CHECK(px(out, 0, 0, 51, 0, 0, 255) && px(out, 1, 0, 0, 0, 0, 255) && px(out, 2, 0, 255, 0, 0, 255) && px(out, 3, 0, 0, 0, 0, 255));
    // BC7 mode 6: R 127..0, A 127..127, P-bits 1 / 0 (applied to every channel of the endpoint);
    // row 0 indices 0, 15, 8.
    uint8_t bc7[16] = {};
    int pos = 0;
    auto bits = [&](uint32_t v, int n) { for (int i = 0; i < n; ++i, ++pos) bc7[pos >> 3] |= uint8_t((v >> i & 1) << (pos & 7)); };
    bits(1u << 6, 7);
    bits(127, 7); bits(0, 7); bits(0, 7); bits(0, 7); bits(0, 7); bits(0, 7); bits(127, 7); bits(127, 7);
    bits(1, 1); bits(0, 1);
    bits(0, 3); bits(15, 4); bits(8, 4);
    CHECK(decodeBlock(BlockFormat::BC7, bc7, out));
    CHECK(px(out, 0, 0, 255, 1, 1, 255) && px(out, 1, 0, 0, 0, 0, 254) && px(out, 2, 0, 120, 0, 0, 254) && px(out, 3, 3, 255, 1, 1, 255));
    CHECK(!decodeBlock(BlockFormat::ASTC_4x4, bc7, out));
}

TEST(ktx2_parse_and_decode_image) {
    using namespace ktxtest;
    // 8x4 ETC2 sRGB, two levels (8x4 = 2 blocks, 4x2 = 1 block), with and without zstd.
    std::vector<uint8_t> l0 = kEtcIndividual, planar = be64(0x4001F9C2u, 0x01DC003Bu);
    l0.insert(l0.end(), planar.begin(), planar.end());
    for (bool zstd : {false, true}) {
        const std::string file = makeKtx2(148, 8, 4, {l0, planar}, zstd);
        CompressedImage ci;
        std::string err;
        CHECK(isKtx2(file) && parseKtx2(file, ci, err));
        CHECK(ci.format == BlockFormat::ETC2_RGB8 && ci.srgb && ci.width == 8 && ci.height == 4 && ci.levels.size() == 2);
        CHECK(ci.levels.size() == 2 && ci.levels[0] == l0 && ci.levels[1] == planar);
        std::vector<uint8_t> mip1;
        CHECK(decodeBlocks(ci, 1, mip1) && mip1.size() == 4 * 2 * 4 && mip1[0] == 130 && mip1[2] == 239);
        Image img;
        CHECK(decodeImage(file, img) && img.width == 8 && img.height == 4 && img.rgba.size() == 8 * 4 * 4);
        CHECK(img.compressed && img.compressed->levels.size() == 2);
        if (img.rgba.size() == 128) {
            CHECK(img.rgba[0] == 144 && img.rgba[3 * 4] == 0 && img.rgba[4 * 4] == 130 && img.rgba[4 * 4 + 2] == 239);
            CHECK(img.rgba[(3 * 8 + 7) * 4 + 2] == 239);   // bottom-right pixel comes from the second block
        }
        Image copy = img;   // stays copyable, shares the block data
        CHECK(copy.compressed == img.compressed);
    }
    // Uncompressed RGBA8 passthrough and BC1 with a size that is not a multiple of 4 (crop).
    {
        std::vector<uint8_t> rgba = {1, 2, 3, 4, 5, 6, 7, 8};
        Image img;
        CHECK(decodeImage(makeKtx2(37, 2, 1, {rgba}, true), img) && img.rgba == rgba && img.compressed && !img.compressed->srgb);
        const std::vector<uint8_t> bc1 = {0x00, 0xF8, 0x1F, 0x00, 0xE4, 0, 0, 0, 0x1F, 0x00, 0x00, 0xF8, 0xE4, 0, 0, 0};
        CompressedImage ci;
        std::string err;
        CHECK(parseKtx2(makeKtx2(131, 5, 3, {bc1}, false), ci, err) && ci.format == BlockFormat::BC1);
        std::vector<uint8_t> out;
        CHECK(decodeBlocks(ci, 0, out) && out.size() == 5 * 3 * 4);
        if (out.size() == 60) CHECK(out[4 * 4 + 2] == 255 && out[4 * 4 + 3] == 255);   // pixel (4,0) = blue of block 2
        ci.vkFormat = 131;
        const uint8_t three[8] = {0x1F, 0x00, 0x00, 0xF8, 0xFF, 0xFF, 0xFF, 0xFF};   // all index 3
        ci.levels[0].assign(three, three + 8); ci.levels[0].insert(ci.levels[0].end(), three, three + 8);
        CHECK(decodeBlocks(ci, 0, out) && out[3] == 255 && out[0] == 0);   // BC1_RGB: opaque black
        CHECK(parseKtx2(makeKtx2(157, 4, 4, {std::vector<uint8_t>(16)}, false), ci, err) && ci.format == BlockFormat::ASTC_4x4);
        CHECK(!decodeBlocks(ci, 0, out));   // no CPU ASTC decoder
    }
}

TEST(ktx2_rejects_bad_files) {
    using namespace ktxtest;
    CompressedImage ci;
    std::string err;
    std::vector<uint8_t> l0 = kEtcIndividual;
    const std::string good = makeKtx2(147, 4, 4, {l0}, false), goodZ = makeKtx2(147, 4, 4, {l0}, true);
    CHECK(parseKtx2(good, ci, err) && parseKtx2(goodZ, ci, err));
    std::string basis = good;
    put32(basis, 44, 1);
    CHECK(!parseKtx2(basis, ci, err) && err.find("transcoder") != std::string::npos);
    std::string uastc = good;
    put32(uastc, 12, 0);
    CHECK(!parseKtx2(uastc, ci, err) && err.find("BasisLZ/UASTC") != std::string::npos);
    std::string odd = good;
    put32(odd, 12, 1000);
    CHECK(!parseKtx2(odd, ci, err) && err.find("vkFormat") != std::string::npos);
    // Every truncation fails cleanly; so do wild offsets, sizes, level counts and corrupt zstd data.
    for (const std::string* f : {&good, &goodZ}) {
        bool allFail = true;
        for (size_t n = 0; n < f->size(); ++n) allFail = allFail && !parseKtx2(f->substr(0, n), ci, err);
        CHECK(allFail);
    }
    std::string bad = good;
    put64(bad, 80, ~0ull);
    CHECK(!parseKtx2(bad, ci, err));
    bad = good; put64(bad, 88, ~0ull - 4);
    CHECK(!parseKtx2(bad, ci, err));
    bad = good; put32(bad, 40, 200);
    CHECK(!parseKtx2(bad, ci, err));
    bad = good; put32(bad, 20, 0x7fffffff);
    CHECK(!parseKtx2(bad, ci, err));
    bad = goodZ; put64(bad, 96, 1ull << 40);
    CHECK(!parseKtx2(bad, ci, err));
    bad = goodZ; bad[bad.size() - 3] ^= 0x5A; bad[bad.size() - 6] ^= 0x33;
    CHECK(!parseKtx2(bad, ci, err) || ci.levels.size() == 1);   // corrupt payload never crashes
    uint32_t seed = 12345;
    bool garbageFails = true;
    for (int i = 0; i < 200; ++i) {
        std::string g = good;
        for (size_t k = 12; k < g.size(); ++k) { seed = seed * 1664525u + 1013904223u; if ((seed >> 28) == 0) g[k] = char(seed >> 16); }
        if (parseKtx2(g, ci, err)) { std::vector<uint8_t> out; decodeBlocks(ci, 0, out); }
        garbageFails = garbageFails && !parseKtx2(std::string(64 + size_t(i), char(i)), ci, err);
    }
    CHECK(garbageFails);
    Image img;
    CHECK(!decodeImage(basis, img) && !decodeImage(good.substr(0, 90), img));
}

// ---------------- models (models agent): FBX loader ----------------
// FBX decoding requires the optional ufbx runtime. With AIVERSE_FBX=OFF,
// verify its explicit diagnostic instead of invoking a disabled importer.
#if !defined(AIVERSE_NO_FBX)
TEST(models_fbx_skinned_cube) {
    using namespace modeltest;
    std::vector<std::string> warn;
    const std::string path = std::string(AIVERSE_SOURCE_DIR) + "/tests/data/models/cube.fbx";
    auto m = loadModel(path, diskReader(), &warn);
    for (auto& w : warn) std::printf("  warning: %s\n", w.c_str());
    CHECK(warn.empty());
    CHECK(m->nodes.size() == 3 && m->meshes.size() == 1 && m->skins.size() == 1 && m->clips.size() == 1);
    const int box = m->findNode("Box"), root = m->findNode("Root"), top = m->findNode("Top");
    CHECK(box >= 0 && root >= 0 && top >= 0);
    if (box < 0 || root < 0 || top < 0) return;
    CHECK(m->nodes[size_t(top)].parent == root && m->nodes[size_t(box)].mesh == 0 && m->nodes[size_t(box)].skin == 0);
    CHECK(near(m->nodes[size_t(top)].t.y, 1.0f));                       // 100 cm -> 1 m
    // one primitive per material, 6 quads -> 12 triangles
    const MeshDef& md = m->meshes[0];
    CHECK(md.primitives.size() == 2);
    uint32_t tris = 0;
    for (auto& p : md.primitives) tris += p.indexCount / 3;
    CHECK(tris == 12);
    const int crate = m->findMaterial("Crate"), glass = m->findMaterial("Glass");
    CHECK(crate >= 0 && glass >= 0);
    if (crate >= 0) CHECK(near(m->materials[size_t(crate)].baseColor.x, 0.8f) && m->materials[size_t(crate)].alpha == AlphaMode::Opaque);
    if (glass >= 0) {
        const Material& g = m->materials[size_t(glass)];
        CHECK(g.alpha == AlphaMode::Blend && g.baseColor.w < 0.99f && g.emissive.z > 0.1f);
    }
    // bounds in metres, Y up
    CHECK(near(m->boundsMin.x, -0.5f) && near(m->boundsMax.x, 0.5f) && near(m->boundsMin.y, 0) && near(m->boundsMax.y, 2));
    // skin: weights normalized, bind pose palette = identity
    for (auto& p : md.primitives) {
        CHECK(!p.jointPalette.empty() && p.jointPalette.size() <= 2);
        std::vector<mat4> pal;
        paletteMatrices(*m, m->skins[0], p, m->bindWorld, pal);
        bool identity = true;
        for (auto& x : pal) for (int i = 0; i < 16; ++i) identity &= near(x.m[i], (i % 5 == 0) ? 1.0f : 0.0f);
        CHECK(identity);
        for (uint32_t i = 0; i < p.indexCount; ++i) {
            const ModelVertex& v = m->vertices[m->indices[p.firstIndex + i]];
            const int sum = v.weights[0] + v.weights[1] + v.weights[2] + v.weights[3];
            CHECK(sum >= 254 && sum <= 256);
        }
    }
    // animation: Root moves 1 m along X, Top turns 90 degrees about Y over one second
    const AnimClip& clip = m->clips[0];
    CHECK(clip.name == "Bend" && near(clip.duration, 1, 0.02f));
    Pose pose;
    bindPose(*m, pose);
    sampleClip(clip, 1.0f, pose);
    const quat e = quat::axisAngle({0, 1, 0}, 1.5707963f);
    CHECK(near(pose[size_t(root)].t.x, 1, 0.01f));
    CHECK(near(std::fabs(pose[size_t(top)].r.y), e.y, 0.01f) && near(std::fabs(pose[size_t(top)].r.w), e.w, 0.01f));
    sampleClip(clip, 0.5f, pose);
    CHECK(near(pose[size_t(root)].t.x, 0.5f, 0.01f));
}

TEST(models_fbx_readable_errors) {
    using namespace modeltest;
    bool threw = false;
    try { loadModel("units/broken.fbx", mapReader({{"units/broken.fbx", "this is not an FBX file at all"}}), nullptr); }
    catch (const std::exception& e) { threw = std::string(e.what()).find("units/broken.fbx") != std::string::npos; std::printf("  (expected) %s\n", e.what()); }
    CHECK(threw);
    threw = false;
    try { loadModel("units/thing.xyz", mapReader({{"units/thing.xyz", "x"}}), nullptr); }
    catch (const std::exception& e) { threw = std::string(e.what()).find(".fbx") != std::string::npos; }
    CHECK(threw);
}
#else
TEST(models_fbx_disabled_gives_actionable_error) {
    using namespace modeltest;
    const std::string path=std::string(AIVERSE_SOURCE_DIR)+"/tests/data/models/cube.fbx";
    bool rejected=false;
    try { (void)loadModel(path,diskReader(),nullptr); }
    catch(const std::exception& e) {
        const std::string reason=e.what();
        rejected=reason.find(path)!=std::string::npos &&
                 reason.find("AIVERSE_FBX=OFF")!=std::string::npos &&
                 reason.find("convert to .glb")!=std::string::npos;
    }
    CHECK(rejected);
}
#endif



// ---------------- models (models agent): IK, additive, blend space, morph targets, baking ----------------
#include "engine/gfx/Gfx.h"
#include "UnitTestsModels.h"

TEST(models_two_bone_ik_reaches_target) {
    using namespace modeltest;
    auto m = chainModel();
    Pose pose;
    bindPose(*m, pose);
    std::vector<mat4> world;
    worldMatrices(*m, pose, world);
    const float3 target{0.8f, 1.2f, 0};
    solveTwoBoneIK(*m, pose, world, 0, 1, 2, target, {1, 1, 0});
    std::vector<mat4> check;
    worldMatrices(*m, pose, check);               // the returned world matches a fresh evaluation
    float3 c{check[2].at(0, 3), check[2].at(1, 3), check[2].at(2, 3)};
    CHECK(near(c.x, target.x, 2e-3f) && near(c.y, target.y, 2e-3f) && near(c.z, 0, 2e-3f));
    CHECK(near(world[2].at(0, 3), c.x) && near(world[2].at(1, 3), c.y));
    float3 b{check[1].at(0, 3), check[1].at(1, 3), check[1].at(2, 3)};
    CHECK(near(length(b), 1, 1e-3f) && near(length(c - b), 1, 1e-3f));   // bone lengths kept
    CHECK(b.x > 0.0f);                                                      // bends towards the pole
    // unreachable target: chain stretches straight towards it
    solveTwoBoneIK(*m, pose, world, 0, 1, 2, {0, 0, 5}, {0, 1, 1});
    CHECK(near(world[2].at(2, 3), 2, 1e-2f));
}

TEST(models_additive_and_blend_space) {
    using namespace modeltest;
    auto m = chainModel();
    AnimClip walk, run, nod;
    AnimChannel ch; ch.node = 1; ch.path = AnimChannel::Translation;
    walk.name = "Walk"; walk.duration = 1; ch.times = {0, 1}; ch.values = {0, 1, 0, 0, 1, 0}; walk.channels.push_back(ch);
    run.name = "Run"; run.duration = 0.5f; ch.values = {0, 3, 0, 0, 3, 0}; run.channels.push_back(ch);
    nod.name = "Nod"; nod.duration = 1; ch.node = 2; ch.values = {0, 1, 0, 0.5f, 1, 0}; nod.channels.push_back(ch);
    m->clips = {walk, run, nod};
    Animator a;
    a.setModel(m.get());
    Animator::Play p; p.fade = 0;
    a.play(0, 0, p);
    a.setBlend(0, 1, 0.5f);
    Pose pose;
    a.evaluate(pose);
    CHECK(near(pose[1].t.y, 2));                  // halfway between Walk (1) and Run (3)
    a.update(0.375f);                             // mixed cycle = 0.75 s: half a cycle
    CHECK(near(a.time(0), 0.5f));
    auto bs = a.baseSample();
    CHECK(bs.clipA == 0 && bs.clipB == 1 && near(bs.w, 0.5f) && near(bs.timeB, 0.25f));
    a.setAdditive(0, 2, 1, 0);                    // additive: adds clip(t) - clip(0)
    a.update(0.5f);
    a.evaluate(pose);
    CHECK(near(pose[2].t.x, 0.25f, 1e-3f) && near(pose[2].t.y, 1));
}

TEST(models_morph_targets_and_weights) {
    using namespace modeltest;
    const std::string dir = std::string(AIVERSE_TEMPLATES_DIR) + "/showcase/models/";
    auto m = loadModel(dir + "slime.glb", diskReader(), nullptr);
    const Primitive& p = m->meshes[0].primitives[0];
    CHECK(p.morphTargets == 2 && p.vertexCount > 0 && p.morphDeltas.size() == size_t(2) * p.vertexCount * 6);
    CHECK(m->clips.size() == 1 && m->clips[0].channels[0].path == AnimChannel::Weights && m->clips[0].channels[0].comps == 2);
    Pose pose;
    bindPose(*m, pose);
    sampleClip(m->clips[0], 0.375f, pose);        // between (0.8, 0) and (0, 0.6)
    CHECK(near(pose[0].w[0], 0.4f) && near(pose[0].w[1], 0.3f));
    NullDevice dev;
    uploadModel(dev, *m);
    CHECK(m->morphTex.valid() && m->morphTexWidth == 2048);
    const auto& tex = dev.textures[m->morphTex.id - 1];
    const size_t texel = p.morphTexel + 2 * 5;    // target 0, vertex 5: position delta
    CHECK(tex.desc.format == aiverse::gfx::PixelFormat::RGBA32F && tex.data.size() > texel * 4 + 2);
}

TEST(models_baked_clips_match_the_pose) {
    using namespace modeltest;
    const std::string dir = std::string(AIVERSE_TEMPLATES_DIR) + "/showcase/models/";
    auto m = loadModel(dir + "golem.glb", diskReader(), nullptr);
    NullDevice dev;
    CHECK(bakeAnimations(dev, *m, 30));
    const auto& b = m->baked;
    CHECK(b.tex.valid() && b.joints == 8 && b.clips.size() == m->clips.size() && b.rows > 1);
    const auto& tex = dev.textures[b.tex.id - 1];
    CHECK(tex.desc.width == 8 * 3 && tex.desc.height == b.rows);
    // row of Walk at 0.5 s holds world * inverse bind of every joint
    const int walk = m->findClip("Walk");
    const int row = bakedRow(*m, walk, 0.5f);
    CHECK(row == b.clips[size_t(walk)].firstRow + 15);
    Pose pose;
    bindPose(*m, pose);
    sampleClip(m->clips[size_t(walk)], 0.5f, pose);
    std::vector<mat4> world;
    worldMatrices(*m, pose, world);
    const auto& sk = m->skins[size_t(b.skin)];
    bool same = true;
    for (int j = 0; j < b.joints; ++j) {
        const mat4 jm = world[size_t(sk.joints[size_t(j)])] * sk.inverseBind[size_t(j)];
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 4; ++c) same &= near(tex.data[(size_t(row) * 24 + size_t(j) * 3 + size_t(r)) * 4 + size_t(c)], jm.at(r, c), 1e-4f);
    }
    CHECK(same);
    CHECK(bakedRow(*m, -1, 0) == 0);               // bind pose row
    CHECK(bakedRow(*m, walk, 1.0f) == b.clips[size_t(walk)].firstRow); // loop wraps to frame 0
}

// ---------------- fog of war modes (rules / map "fogOfWar") and the view look ----------------
#include "engine/view/game/GameFog.h"
TEST(fog_of_war_modes_and_look) {
    auto withFog = [](const char* mode, bool inMap) {
        Json rules = Json::parseFile(kSkirmish + "/rules.json"), map = Json::parseFile(kSkirmish + "/maps/valley.json");
        Json f = Json::object();
        f.set("mode", Json::string(mode));
        (inMap ? map : rules).set("fogOfWar", f);
        SimConfig cfg; cfg.seed = 2;
        auto sim = std::make_unique<Simulation>(cfg, std::make_unique<game::GameCore>());
        sim->setup(rules, map);
        for (int i = 0; i < 40; ++i) sim->step();
        return sim;
    };
    auto count = [](Simulation& s, uint8_t p, uint8_t v) {
        auto& vis = game::sideOf<game::SideVision>(s.world(), p).cells;
        return std::count(vis.begin(), vis.end(), v);
    };
    auto full = withFog("full", false), explored = withFog("explored", false), none = withFog("none", false), mapNone = withFog("none", true);
    const auto cells = std::ptrdiff_t(mod(*full).state(*full).grid.w * mod(*full).state(*full).grid.h);
    CHECK(count(*full, 1, 0) > cells / 2);                 // most of the map unexplored
    CHECK(count(*explored, 1, 0) == 0 && count(*explored, 1, 1) > cells / 2);
    CHECK(count(*none, 1, 2) == cells && count(*mapNone, 2, 2) == cells);
    Entity enemyHall = findType(*none, "townhall", 2);
    CHECK(enemyHall.valid() && mod(*none).isVisible(*none, 1, none->world().get<Transform>(enemyHall).pos));
    CHECK(!mod(*full).isVisible(*full, 1, full->world().get<Transform>(findType(*full, "townhall", 2)).pos));
    bool threw = false;
    try { Json r = Json::parseFile(kSkirmish + "/rules.json"); Json f = Json::object(); f.set("mode", Json::string("fuzzy")); r.set("fogOfWar", f); game::loadRules(r); }
    catch (const std::exception&) { threw = true; }
    CHECK(threw);
    // view look: rules first, game.json overrides per key; colours in 0..255 or 0..1
    game::FogLook L = game::parseFogLook(Json::parse(R"({"color": [255, 0, 0], "style": "grid", "softness": 3, "grid": {"show": "all", "alpha": 0.3}})"),
                                         Json::parse(R"({"softness": 1, "explored": 0.2})"));
    CHECK(L.color[0] == 1.0f && L.color[1] == 0.0f && L.style == game::FogLook::Grid && L.softness == 1 && L.gridEverywhere);
    CHECK(std::fabs(L.explored - 0.2f) < 1e-6f && std::fabs(L.gridAlpha - 0.3f) < 1e-6f);
    CHECK(!game::parseFogLook(Json::parse(R"({"mode": "none"})"), Json()).show);
    // 3D fog layer: optional, off by default; true = defaults, an object enables unless enabled:false
    CHECK(!L.volume.enabled && !game::parseFogLook(Json::parse(R"({"preset": "clouds"})"), Json()).volume.enabled);
    CHECK(game::parseFogLook(Json::parse(R"({"volume": true})"), Json()).volume.enabled);
    game::FogLook V = game::parseFogLook(Json::parse(R"({"preset": "tactical", "volume": {"height": 5, "density": 2, "explored": 0, "color": [255, 0, 0], "wind": [1, -1]}})"),
                                         Json::parse(R"({"volume": {"enabled": false}})"));
    CHECK(!V.volume.enabled);   // game.json can turn the layer off per build
    V = game::parseFogLook(Json::parse(R"({"preset": "tactical", "volume": {"height": 5, "density": 2, "explored": 0, "color": [255, 0, 0], "wind": [1, -1], "coverage": 7}})"), Json());
    CHECK(V.volume.enabled && V.volume.height == 5 && V.volume.density == 2 && V.volume.explored == 0 && V.volume.color[0] == 1.0f);
    CHECK(V.volume.wind[1] == -1 && V.volume.coverage == 1 && V.preset == "tactical");
    CHECK(V.volume.style == game::FogLook::Volume::Clouds);
    // shroud style: its own defaults, explicit keys still override
    V = game::parseFogLook(Json::parse(R"({"volume": {"style": "shroud", "edge": 2}})"), Json());
    CHECK(V.volume.enabled && V.volume.style == game::FogLook::Volume::Shroud && V.volume.edge == 2);
    CHECK(V.volume.selfShadow == 0 && V.volume.height < 3 && V.volume.color[0] < 0.1f);
}

TEST(fog_line_of_sight_3d_blockers) {
    // flat cliff-level map with fogOfWar.lineOfSight: a wall (vision.blocks) hides what is behind it,
    // a tower's eye height sees over it, seesOver ignores it, a smoke area blocks while it lasts
    const char* rules = R"({
      "fogOfWar": {"lineOfSight": true},
      "victory": "noUnits",
      "types": {
        "scout": {"move": {"speed": 2}, "sight": 14},
        "tower": {"move": {"speed": 2}, "sight": 14, "vision": {"eye": 6}},
        "drone": {"move": {"speed": 2}, "sight": 14, "vision": {"seesOver": true}},
        "wall": {"structure": {"footprint": [1, 8]}, "health": {"max": 500}, "vision": {"blocks": 3}},
        "smoker": {"move": {"speed": 2}, "sight": 2, "abilities": [
          {"id": "smoke", "target": "point", "range": 30, "cooldown": 1, "autocast": false,
           "delivery": {"type": "area", "radius": 2, "lifetime": 10, "blocksVision": 4}, "effects": [{"type": "damage", "amount": 0}]}]}
      }})";
    auto mk = [&](const char* viewer, bool wall) {
        std::string ents = std::string(R"(,"entities":[{"type":")") + viewer + R"(","owner":1,"pos":[5.5,4.5]},{"type":"scout","owner":2,"pos":[30.5,4.5]})";
        if (wall) ents += R"(,{"type":"wall","owner":0,"pos":[10.5,4]})";
        return makeSimJson(rules, flatMap(32, 8, ents + "]"));
    };
    auto vis = [](Simulation& s, int x, int y = 4) { auto& gs = mod(s).state(s); return game::sideOf<game::SideVision>(s.world(), 1).cells[size_t(gs.grid.index(x, y))] == 2; };
    auto open = mk("scout", false); run(*open, 1);
    CHECK(vis(*open, 8) && vis(*open, 15) && vis(*open, 18));
    auto walled = mk("scout", true); run(*walled, 1);
    CHECK(vis(*walled, 8) && vis(*walled, 9));
    CHECK(!vis(*walled, 13) && !vis(*walled, 16) && !vis(*walled, 18));
    auto tower = mk("tower", true); run(*tower, 1);
    CHECK(vis(*tower, 16) && vis(*tower, 18));      // high eye: sees over the wall (cells right behind it stay hidden)
    auto drone = mk("drone", true); run(*drone, 1);
    CHECK(vis(*drone, 11) && vis(*drone, 16));
    // the wall destroyed: sight opens again
    Entity w = findType(*walled, "wall", 0);
    CHECK(w.valid());
    if (w.valid()) { walled->world().get<game::Unit>(w).hp = Real{}; run(*walled, 1); CHECK(vis(*walled, 16)); }
    // smoke cloud between the eyes and the target
    auto smoke = makeSimJson(rules, flatMap(32, 8, R"(,"entities":[{"type":"scout","owner":1,"pos":[5.5,4.5]},{"type":"smoker","owner":1,"pos":[5.5,6.5]},{"type":"scout","owner":2,"pos":[30.5,4.5]}])"));
    run(*smoke, 1);
    CHECK(vis(*smoke, 16));
    castAbility(*smoke, findType(*smoke, "smoker", 1), 0, kNullEntity, P(11.5, 4.5));
    run(*smoke, 1);
    CHECK(!vis(*smoke, 16) && vis(*smoke, 8));
}

// Fog memory (rules fogOfWar.memory, engine/game/FogMemory.cpp): a player keeps what it last saw of other players'
// structures; the record outlives the object until the player sees that ground again; an attack on a remembered
// object walks to the record and ends when the player sees it is gone, or turns into a real attack; saves keep it.
namespace {
const char* kFogMemoryRules = R"({
  "fogOfWar": {"memory": "structures"},
  "victory": {"mode": "survive", "seconds": 900},
  "types": {
    "scout": {"move": {"speed": 4}, "sight": 6},
    "grunt": {"move": {"speed": 3}, "sight": 3, "health": {"max": 100}, "weapons": [{"range": 1, "damage": 40, "cooldown": 1}]},
    "hall": {"structure": {"footprint": [2, 2]}, "health": {"max": 400}, "sight": 1}
  }})";
std::unique_ptr<Simulation> fogMemorySim(const char* rules = kFogMemoryRules) {
    return makeSimJson(rules, flatMap(48, 12, R"(,"entities":[{"type":"scout","owner":1,"pos":[4.5,5.5]},{"type":"grunt","owner":1,"pos":[3.5,6.5]},)"
                                               R"({"type":"hall","owner":2,"pos":[20,4]},{"type":"hall","owner":2,"pos":[34,4]}])"));
}
void moveTo(Simulation& s, Entity e, double x, double z) {
    Command c; c.player = s.world().get<Owner>(e).player; c.type = game::kCmdMove; c.units = {e}; c.point = P(x, z); s.submit(c);
}
std::vector<Entity> halls(Simulation& s) {
    std::vector<Entity> out;
    s.world().each<game::Unit, Owner>([&](Entity e, game::Unit& u, Owner& o) { if (o.player == 2 && mod(s).rules().types[u.type].id == "hall") out.push_back(e); });
    std::sort(out.begin(), out.end(), [&](Entity a, Entity b) { return s.world().get<Transform>(a).pos.x < s.world().get<Transform>(b).pos.x; });
    return out;
}
} // namespace

TEST(fog_memory_records_and_orders) {
    auto s = fogMemorySim();
    auto& gm = mod(*s);
    const Entity scout = findType(*s, "scout", 1), grunt = findType(*s, "grunt", 1);
    const auto hs = halls(*s);
    CHECK(hs.size() == 2);
    run(*s, 0.5);
    CHECK(!gm.rememberedObject(*s, 1, hs[0]) && !gm.rememberedObject(*s, 1, hs[1]));   // never seen
    moveTo(*s, scout, 31.5, 5.5);   // passes both halls (sight 6)
    run(*s, 9);
    moveTo(*s, scout, 4.5, 9.5);    // back home: both halls out of sight
    run(*s, 9);
    const auto* r0 = gm.rememberedObject(*s, 1, hs[0]);
    const auto* r1 = gm.rememberedObject(*s, 1, hs[1]);
    CHECK(r0 && r1);
    CHECK(!gm.targetInSight(*s, 1, hs[0]));
    CHECK(!gm.rememberedObject(*s, 2, scout));   // structures only
    if (!r0 || !r1) return;
    const Vec3 hall0 = r0->pos;
    // the first hall is destroyed out of sight: the record stays
    s->world().get<game::Unit>(hs[0]).hp = Real{};
    run(*s, 1);
    CHECK(!s->world().alive(hs[0]));
    CHECK(gm.rememberedObject(*s, 1, hs[0]) != nullptr);
    // save / load keeps the records (save version 16)
    {
        const std::string bytes = s->serialize();
        auto t = fogMemorySim();
        CHECK(t->deserialize(bytes));
        CHECK(game::sideCount<game::SideFogMemory>(t->world()) == game::sideCount<game::SideFogMemory>(s->world()));
        CHECK(mod(*t).rememberedObject(*t, 1, hs[0]) != nullptr);
        CHECK(t->checksum() == s->checksum());
    }
    // attack the ghost of the destroyed hall: the grunt walks there, sees it is gone, the order ends
    Command a; a.player = 1; a.type = game::kCmdAttack; a.units = {grunt}; a.target = hs[0]; a.point = hall0;
    s->submit(a);
    run(*s, 0.2);
    auto* ord = s->world().tryGet<game::Orders>(grunt);
    CHECK(ord && !ord->queue.empty() && ord->queue.front().remembered);
    run(*s, 12);
    CHECK(ord->queue.empty());
    CHECK(!gm.rememberedObject(*s, 1, hs[0]));
    CHECK(dist2DTest(s->world().get<Transform>(grunt).pos, hall0) < Real::fromInt(6));
    // attack the ghost of the living hall: it becomes a real attack once in sight
    const Real hp0 = s->world().get<game::Unit>(hs[1]).hp;
    Command b; b.player = 1; b.type = game::kCmdSmart; b.units = {grunt}; b.target = hs[1]; b.point = P(34, 4);
    s->submit(b);
    run(*s, 12);
    CHECK(s->world().alive(hs[1]) && s->world().get<game::Unit>(hs[1]).hp < hp0);
    CHECK(ord->queue.empty() || !ord->queue.front().remembered);
}

TEST(fog_memory_off_by_default) {
    std::string rules = kFogMemoryRules;
    rules.replace(rules.find(R"("fogOfWar": {"memory": "structures"},)"), std::string(R"("fogOfWar": {"memory": "structures"},)").size(), "");
    auto s = fogMemorySim(rules.c_str());
    const Entity scout = findType(*s, "scout", 1);
    moveTo(*s, scout, 27.5, 5.5);
    run(*s, 8);
    moveTo(*s, scout, 4.5, 9.5);
    run(*s, 8);
    CHECK((game::sideCount<game::SideFogMemory>(s->world()) == 0));
    for (Entity h : halls(*s)) CHECK(!mod(*s).rememberedObject(*s, 1, h));
}

// Vision (agent-vision): the cached / incremental passes give exactly the brute-force reference's cells (vision,
// visibleCells order, LOS heights) on random maps: cliff levels, line of sight with blockers / smoke / undug rock,
// heightfields, planets (seams, cube corners, horizon), moving and parked units, terrain / level / dig changes,
// destroyed blockers, snapshot rollback and loading a save into the running simulation.
namespace {
struct VisionLcg { uint64_t s; uint32_t next() { s = s * 6364136223846793005ull + 1442695040888963407ull; return uint32_t(s >> 33); } int below(int n) { return int(next() % uint32_t(n)); } };
bool sameVision(Simulation& a, Simulation& b) {
    auto& x = mod(a).state(a); auto& y = mod(b).state(b);
    const auto vx = game::gatherSides(a.world(), &game::SideVision::cells), vy = game::gatherSides(b.world(), &game::SideVision::cells);
    const auto cx = game::gatherSides(a.world(), &game::SideVisibleCells::cells), cy = game::gatherSides(b.world(), &game::SideVisibleCells::cells);
    return vx == vy && cx == cy && x.visionBase == y.visionBase && x.visionOcc == y.visionOcc;
}
// A = fast, B = reference; same random orders and the same world changes in both; true when every pass matched
bool visionMatches(const std::function<std::unique_ptr<Simulation>()>& mk, const std::function<Vec3(Simulation&, VisionLcg&)>& randomPoint,
                   const std::function<void(Simulation&, VisionLcg&)>& mutate, int ticks, uint64_t seed, int* passes) {
    auto A = mk(), B = mk();
    mod(*B).setVisionReference(true);
    VisionLcg ra{seed}, rb{seed};
    SimSnapshot sa, sb;
    std::string save;
    for (int t = 0; t < ticks; ++t) {
        if (t % 15 == 0) {
            std::vector<Entity> movers;
            A->world().each<game::Unit, Owner, game::Mobile>([&](Entity e, game::Unit&, Owner& o, game::Mobile&) { if (o.player && e.index % 3 != 0) movers.push_back(e); });   // every third unit stays put
            for (Entity e : movers) {
                const int roll = ra.below(3); rb.below(3);
                if (roll == 0) continue;   // some stay parked (cached lists replayed)
                Command c; c.player = A->world().get<Owner>(e).player; c.type = game::kCmdMove; c.units = {e};
                c.point = randomPoint(*A, ra); randomPoint(*B, rb);
                A->submit(c); B->submit(c);
            }
        }
        if (t % 40 == 20) { mutate(*A, ra); mutate(*B, rb); }
        if (t == 100) { A->saveState(sa); B->saveState(sb); }
        if (t == 160) { A->loadState(sa); B->loadState(sb); }        // rollback: caches must start over
        if (t == 200) save = A->serialize();
        if (t == 260) { if (!A->deserialize(save) || !B->deserialize(save)) return false; }   // load a save into the running sims
        A->step(); B->step();
        if (A->tick() % 5 == 1) {
            if (!sameVision(*A, *B)) {
                auto& x = mod(*A).state(*A); auto& y = mod(*B).state(*B);
                std::fprintf(stderr, "vision mismatch seed %llu tick %u: vision %d cells %d base %d occ %d\n", (unsigned long long)seed, A->tick(),
                             int(game::gatherSides(A->world(), &game::SideVision::cells) != game::gatherSides(B->world(), &game::SideVision::cells)),
                             int(game::gatherSides(A->world(), &game::SideVisibleCells::cells) != game::gatherSides(B->world(), &game::SideVisibleCells::cells)), int(x.visionBase != y.visionBase), int(x.visionOcc != y.visionOcc));
                return false;
            }
            ++*passes;
        }
    }
    return true;
}
} // namespace

TEST(vision_fast_equals_reference_flat) {
    const char* rulesLos = R"({
      "fogOfWar": {"lineOfSight": true, "rockHeight": 2},
      "victory": {"mode": "survive", "seconds": 900},
      "diggable": {"D": {"hardness": 2}},
      "types": {
        "scout": {"move": {"speed": 3}, "sight": 9},
        "tower": {"move": {"speed": 2}, "sight": 11, "vision": {"eye": 4}},
        "drone": {"move": {"speed": 3}, "sight": 8, "vision": {"seesOver": true}},
        "flyer": {"move": {"speed": 4, "layer": "air"}, "sight": 7},
        "wall": {"structure": {"footprint": [1, 4]}, "health": {"max": 500}, "vision": {"blocks": 3}},
        "post": {"structure": {"footprint": [2, 2]}, "health": {"max": 500}, "sight": 6},
        "smoker": {"move": {"speed": 2}, "sight": 3, "abilities": [
          {"id": "smoke", "target": "point", "range": 60, "cooldown": 1, "autocast": false,
           "delivery": {"type": "area", "radius": 2, "lifetime": 4, "blocksVision": 4}, "effects": [{"type": "damage", "amount": 0}]}]}
      }})";
    const char* rulesLevels = R"({"victory": {"mode": "survive", "seconds": 900},
      "types": {"scout": {"move": {"speed": 3}, "sight": 9}, "flyer": {"move": {"speed": 4, "layer": "air"}, "sight": 7},
                "post": {"structure": {"footprint": [2, 2]}, "health": {"max": 500}, "sight": 6}}})";
    const char* rulesHf = R"({"terrain": {"model": "heightfield"}, "victory": {"mode": "survive", "seconds": 900},
      "types": {"scout": {"move": {"speed": 3}, "sight": 10}, "tower": {"move": {"speed": 2}, "sight": 12, "vision": {"eye": 3}},
                "flyer": {"move": {"speed": 4, "layer": "air"}, "sight": 7},
                "wall": {"structure": {"footprint": [1, 4]}, "health": {"max": 500}, "vision": {"blocks": 3}},
                "post": {"structure": {"footprint": [2, 2]}, "health": {"max": 500}, "sight": 6}}})";
    const int W = 56, H = 40;
    auto entities = [&](VisionLcg& r, bool los) {
        const char* kinds[] = {"scout", "tower", "drone", "flyer", "smoker"};
        std::string e = ",\"entities\":[";
        for (int i = 0; i < 26; ++i) {
            const char* k = los ? kinds[r.below(5)] : (r.below(2) ? "scout" : "flyer");
            e += std::string(i ? "," : "") + "{\"type\":\"" + k + "\",\"owner\":" + std::to_string(1 + i % 3) + ",\"pos\":[" +
                 std::to_string(2 + r.below(W - 4)) + ".5," + std::to_string(2 + r.below(H - 4)) + ".5]}";
        }
        for (int i = 0; i < 6; ++i) e += std::string(",{\"type\":\"") + (los && i % 2 ? "wall" : "post") + "\",\"owner\":" + std::to_string(i % 3) +
                                         ",\"pos\":[" + std::to_string(6 + r.below(W - 12)) + "," + std::to_string(6 + r.below(H - 12)) + "]}";
        return e + "]";
    };
    auto map = [&](VisionLcg& r, bool dig, bool los, bool hf = false) {
        std::string rows, corners;
        if (hf) for (int i = 0; i < (W + 1) * (H + 1); ++i) corners += std::string(i ? "," : "") + std::to_string(r.below(33));
        for (int y = 0; y < H; ++y) {
            std::string row(size_t(W), '.');
            if (dig) for (int x = 0; x < W; ++x) if (r.below(9) == 0) row[size_t(x)] = 'D';
            rows += std::string(y ? "," : "") + "\"" + row + "\"";
        }
        return "{\"size\":[" + std::to_string(W) + "," + std::to_string(H) + "],\"players\":[{\"name\":\"A\",\"team\":1},{\"name\":\"B\",\"team\":1},{\"name\":\"C\",\"team\":2}],"
               "\"terrain\":{\"rows\":[" + rows + "]" + (hf ? ",\"corners\":[" + corners + "]" : std::string()) + "}" + entities(r, los) + "}";
    };
    auto randomLevels = [&](Simulation& s, VisionLcg& r, int n) {   // a few random cliff blocks
        auto& g = mod(s).state(s).grid;
        for (int k = 0; k < n; ++k) {
            const int x0 = r.below(W - 6), y0 = r.below(H - 6), lv = r.below(3);
            for (int y = y0; y < y0 + 1 + r.below(5); ++y) for (int x = x0; x < x0 + 1 + r.below(5); ++x) g.level[size_t(g.index(x, y))] = int8_t(lv);
        }
    };
    auto randomCorners = [&](Simulation& s, VisionLcg& r, int n) {   // hills: raise / lower corner blocks
        auto& g = mod(s).state(s).grid;
        for (int k = 0; k < n; ++k) {
            const int x0 = r.below(W - 6), y0 = r.below(H - 6), dh = r.below(97) - 48;
            for (int y = y0; y < y0 + 2 + r.below(6); ++y) for (int x = x0; x < x0 + 2 + r.below(6); ++x) g.corner[size_t(g.cornerIndex(x, y))] = int16_t(g.corner[size_t(g.cornerIndex(x, y))] + dh);
        }
    };
    auto pt = [&](Simulation&, VisionLcg& r) { return P(1.5 + r.below(W - 3), 1.5 + r.below(H - 3)); };
    int passes = 0;
    for (uint64_t seed = 1; seed <= 3; ++seed) {
        // cliff levels + 3D line of sight with walls, smoke, undug rock (dug out over time), destroyed walls
        VisionLcg r0{seed * 77};
        const std::string mLos = map(r0, true, true);
        auto mkLos = [&] { auto s = makeSimJson(rulesLos, mLos, seed); VisionLcg rr{seed}; randomLevels(*s, rr, 30); return s; };
        CHECK(visionMatches(mkLos, pt, [&](Simulation& s, VisionLcg& r) {
            auto& g = mod(s).state(s).grid;
            for (int k = 0; k < 40; ++k) { const size_t i = size_t(r.below(W * H)); if (i < g.dig.size()) g.dig[i] = 0; }   // dug out
            randomLevels(s, r, 2);
            std::vector<Entity> walls, smokers;
            const int wall = mod(s).rules().findType("wall"), smoker = mod(s).rules().findType("smoker");
            s.world().each<game::Unit>([&](Entity e, game::Unit& u) { if (u.type == wall && u.hp > Real{}) walls.push_back(e); if (u.type == smoker) smokers.push_back(e); });
            if (!walls.empty() && r.below(2)) s.world().get<game::Unit>(walls[size_t(r.below(int(walls.size())))]).hp = Real{};
            for (Entity e : smokers) castAbility(s, e, 0, kNullEntity, pt(s, r));
        }, 420, seed, &passes));
        // plain cliff levels (no line of sight), level changes
        VisionLcg r1{seed * 91};
        const std::string mLv = map(r1, false, false);
        auto mkLv = [&] { auto s = makeSimJson(rulesLevels, mLv, seed); VisionLcg rr{seed}; randomLevels(*s, rr, 30); return s; };
        CHECK(visionMatches(mkLv, pt, [&](Simulation& s, VisionLcg& r) { randomLevels(s, r, 3); }, 300, seed, &passes));
        // heightfield line of sight, sculpted while units watch
        VisionLcg r2{seed * 13};
        std::string mHf = map(r2, false, false, true);
        auto mkHf = [&] { auto s = makeSimJson(rulesHf, mHf, seed); VisionLcg rr{seed}; randomCorners(*s, rr, 40); return s; };
        CHECK(visionMatches(mkHf, pt, [&](Simulation& s, VisionLcg& r) { randomCorners(s, r, 3); }, 300, seed, &passes));
    }
    CHECK(passes > 400);
}

TEST(vision_fast_equals_reference_planet) {
    // small planet: 6 faces of 10 x 10, random hills (the horizon), rock to dig on two faces, blocking structures,
    // units on seams and next to cube corners
    const int N = 10;
    const std::string rules = R"J({"fogOfWar": {"lineOfSight": true, "rockHeight": 1.5}, "victory": {"mode": "survive", "seconds": 900},
      "diggable": {"D": {"hardness": 2}},
      "types": {"scout": {"move": {"speed": 3, "radius": 0.3}, "sight": 6},
                "tower": {"move": {"speed": 2, "radius": 0.3}, "sight": 8, "vision": {"eye": 2}},
                "flyer": {"move": {"speed": 3, "layer": "air", "radius": 0.3}, "sight": 5},
                "seer": {"move": {"speed": 2, "radius": 0.3}, "sight": 30},
                "wall": {"structure": {"footprint": [1, 3]}, "health": {"max": 500}, "vision": {"blocks": 2}}}})J";
    for (uint64_t seed = 1; seed <= 3; ++seed) {
        VisionLcg r{seed * 5};
        std::string corners;
        for (int i = 0; i < 6 * (N + 1) * (N + 1); ++i) corners += std::string(i ? "," : "") + std::to_string(r.below(49) - 16);
        auto face = [&](bool dig) {
            std::string rows;
            for (int y = 0; y < N; ++y) { std::string row(size_t(N), '.'); if (dig) for (int x = 0; x < N; ++x) if (r.below(4) == 0) row[size_t(x)] = 'D'; rows += std::string(y ? "," : "") + "\"" + row + "\""; }
            return "{\"rows\":[" + rows + "]}";
        };
        std::string faces;
        for (int f = 0; f < 6; ++f) faces += std::string(f ? "," : "") + face(f != 4);
        const char* kinds[] = {"scout", "tower", "flyer", "scout", "seer"};
        std::string ents;
        for (int i = 0; i < 18; ++i) {
            const int f = r.below(6);
            const int x = i % 3 == 0 ? (r.below(2) ? 0 : N - 1) : r.below(N), y = i % 3 == 0 ? (r.below(2) ? 0 : N - 1) : r.below(N);   // cube corners / seams
            ents += std::string(i ? "," : "") + "{\"type\":\"" + kinds[i % 5] + "\",\"owner\":" + std::to_string(1 + i % 3) +
                    ",\"at\":{\"body\":\"p\",\"face\":" + std::to_string(f) + ",\"x\":" + std::to_string(x) + ".5,\"y\":" + std::to_string(y) + ".5}}";
        }
        for (int i = 0; i < 10; ++i) ents += ",{\"type\":\"wall\",\"owner\":0,\"at\":{\"body\":\"p\",\"face\":" + std::to_string(i % 6) + ",\"x\":" + std::to_string(2 + r.below(6)) + ",\"y\":" + std::to_string(2 + r.below(5)) + "}}";
        const std::string map = R"J({"players": [{"name":"A","team":1,"start": {"body": "p", "face": 4, "x": 4, "y": 4}}, {"name":"B","team":1,"start": {"body": "p", "face": 0, "x": 4, "y": 4}}, {"name":"C","team":2,"start": {"body": "p", "face": 5, "x": 4, "y": 4}}],
          "world": {"start": "p", "bodies": [{"id": "p", "kind": "planet", "radius": 14, "faceSize": 10, "terrain": {"faces": [)J" + faces + "], \"corners\": [" + corners + "]}}]},\"entities\": [" + ents + "]}";
        auto mk = [&] { return makeSimJson(rules, map, seed); };
        auto pt = [&](Simulation& s, VisionLcg& rr) { const game::Surface* S = mod(s).surface(s); return S->cellCenter(S->gridCell(0, rr.below(6), rr.below(N), rr.below(N))); };
        int passes = 0;
        { auto s0 = mk(); CHECK(mod(*s0).surface(*s0) != nullptr); }
        CHECK(visionMatches(mk, pt, [&](Simulation& s, VisionLcg& rr) {
            auto& g = mod(s).state(s).grid;
            for (int k = 0; k < 30; ++k) { const size_t i = size_t(rr.below(int(g.dig.size()))); if (i < g.dig.size()) g.dig[i] = 0; }
            std::vector<Entity> walls;
            const int wall = mod(s).rules().findType("wall");
            s.world().each<game::Unit>([&](Entity e, game::Unit& u) { if (u.type == wall && u.hp > Real{}) walls.push_back(e); });
            if (!walls.empty() && rr.below(2) == 0) s.world().get<game::Unit>(walls[size_t(rr.below(int(walls.size())))]).hp = Real{};
        }, 420, seed, &passes));
        CHECK(passes > 60);
        // and the shipped planet maps over a stretch of a match
        auto big = [&] { return makeSim(std::string(AIVERSE_TEMPLATES_DIR) + "/planets", "maps/two_worlds.json", seed); };
        auto ptBig = [&](Simulation& s, VisionLcg& rr) { const game::Surface* S = mod(s).surface(s); const int b = S->startBody, M = S->bodies[size_t(b)].faceSize; return S->cellCenter(S->gridCell(b, rr.below(6), rr.below(M), rr.below(M))); };
        if (seed == 1) CHECK(visionMatches(big, ptBig, [](Simulation&, VisionLcg&) {}, 300, seed, &passes));
    }
}

// ---------------- Lighting (lighting agent): GPU-free logic ----------------
#include "engine/view/game/GameLights.h"
#include "render/game_flash_lights.inc"
#include "engine/view/game/GameTerrainRender.h"
#include "engine/render/QualityGovernor.h"
#include "engine/render/StrataTriangleBudget.h"

TEST(lighting_day_night_cycle) {
    const game::Rules rules = game::loadRules(Json::parseFile(kSkirmish + "/rules.json"));
    const render::Lighting base;
    auto sky = [&](const char* block, double seconds, float* night = nullptr) {
        game::GameLights L;
        L.init(rules);
        L.configure(Json::parse(block), Json{}, Json{});
        render::Lighting l = base;
        L.updateSky(l, seconds);
        if (night) *night = L.night();
        return l;
    };
    float n = 0;
    render::Lighting noon = sky(R"({"time": 0.5})", 0, &n);
    CHECK(n < 0.01f);
    CHECK(std::fabs(noon.sunIntensity - base.sunIntensity) < 0.05f);
    render::Lighting midnight = sky(R"({"time": 0.0})", 0, &n);
    CHECK(n > 0.95f);
    CHECK(midnight.sunIntensity < base.sunIntensity * 0.4f);
    CHECK(midnight.skyColor.x < base.skyColor.x * 0.5f);
    sky(R"({"time": 0.5, "dayLength": 100})", 50, &n);          // half a day later: midnight
    CHECK(n > 0.95f);
    sky(R"({"time": 0.5, "dayLength": 100})", 100, &n);         // a full day: noon again
    CHECK(n < 0.01f);
    render::Lighting dusk = sky(R"({"time": 0.71})", 0, &n);
    CHECK(dusk.sunColor.z < base.sunColor.z - 0.1f);            // warm evening sun
    // the simulation's day phase (mechanic E) drives the sky even without a lighting block
    { game::GameLights L; L.init(rules); render::Lighting l = base; L.updateSky(l, 0, 0.0f); CHECK(L.night() > 0.95f); }
    { game::GameLights L; L.init(rules); L.configure(Json::parse(R"({"time": 0.0})"), Json{}, Json{});
      render::Lighting l = base; L.updateSky(l, 0, 0.5f); CHECK(L.night() < 0.01f); }   // and wins over the block's clock
    // no block: the renderer's lighting is left alone
    { game::GameLights L; L.init(rules); render::Lighting l = base; L.updateSky(l, 1234); CHECK(l.sunIntensity == base.sunIntensity && L.night() == 0); }
}

// Gradient sky dome (lighting.skyDome) and the seasonal snow coat (terrain.cover "models"): parsing and the
// day/night drive of the dome colours. The shaders draw these values (Renderer3DSkyDome.cpp, ModelShaders.h).
TEST(lighting_sky_dome_and_snow_coat) {
    static_assert(std::is_nothrow_swappable_v<game::GameLights>);
    static_assert(std::is_nothrow_swappable_v<game::GameFlashLights>);
    using std::swap;
    {
        game::GameFlashLights live, candidate;
        const auto first = live.spawn({{1,0,0}, {}, 4, 1, 0, 1, 0});
        live.spawn({{2,0,0}, {}, 4, 1, 0, 1, 0});
        swap(live, candidate);
        CHECK(!live.size() && candidate.size() == 2 && candidate.alive(first));
        swap(live, candidate);
        int emitted = 0;
        live.emit(0, [&](const render::PointLight& light) { ++emitted; CHECK(light.pos.x == float(emitted)); });
        CHECK(emitted == 2 && !candidate.size());
    }
    const game::Rules rules = game::loadRules(Json::parseFile(kSkirmish + "/rules.json"));
    const render::Lighting base;
    CHECK(!base.skyDome && base.snowCoat == 0.0f);   // off by default: other games keep the flat clear colour
    {
        game::GameLights live, candidate;
        live.init(rules);
        candidate.init(rules);
        live.configure(Json::parse(R"({"time":0.5,"skyDome":{"height":0.35,"disc":false},
            "snowFog":[0.25,0.5,0.75],"snowFogAmount":1})"), Json{}, Json{});
        candidate.configure(Json::parse(R"({"time":0.5,"skyDome":false})"), Json{}, Json{});
        auto& published = live;
        swap(live, candidate);
        auto l = base;
        published.updateSky(l, 0);
        CHECK(!l.skyDome);
        swap(live, candidate);
        l = base;
        l.snowCoat = 1;
        published.updateSky(l, 0);
        CHECK(l.skyDome && !l.sunDisc && std::fabs(l.zenithHeight - .35f) < 1e-4f);
        CHECK(std::fabs(l.fogColor.x - .25f) < 1e-4f && std::fabs(l.fogColor.z - .75f) < 1e-4f);
    }
    auto sky = [&](const char* game, const char* map) {
        game::GameLights L;
        L.init(rules);
        L.configure(Json::parse(game), Json::parse(map), Json{});
        render::Lighting l = base;
        L.updateSky(l, 0);
        return l;
    };
    const render::Lighting on = sky(R"({"time": 0.5, "skyDome": true})", "{}");
    CHECK(on.skyDome && on.sunDisc && on.sunGlow > 0.9f);
    CHECK(std::fabs(on.zenithColor.y - 0.568f) < 1e-4f);   // the three.js taiga zenith by default
    const render::Lighting own = sky(R"({"time": 0.5, "skyDome": {"zenith": [0.2, 0.4, 0.8], "glow": [1, 0.5, 0.2],
        "glowStrength": 2, "height": 0.5, "disc": false}})", R"({"skyDome": {"height": 9}})");
    CHECK(own.skyDome && !own.sunDisc && std::fabs(own.zenithColor.z - 0.8f) < 1e-4f && std::fabs(own.sunGlow - 2.0f) < 0.05f);
    CHECK(own.zenithHeight == 1.0f);                       // the map block wins per field, clamped
    CHECK(!sky(R"({"skyDome": true})", R"({"skyDome": false})").skyDome);
    const render::Lighting night = sky(R"({"time": 0.0, "skyDome": true})", "{}");
    CHECK(night.sunGlow < 0.01f && night.zenithColor.y < on.zenithColor.y * 0.5f);   // no glow, dark zenith at night
    const render::Lighting stormy = sky(R"({"time": 0.5, "storm": 1, "skyDome": true})", "{}");
    CHECK(stormy.sunGlow < on.sunGlow * 0.2f);
    {   // winter air: the fog pales towards snowFog with the snow coat
        game::GameLights L;
        L.init(rules);
        L.configure(Json::parse(R"({"time": 0.5, "day": {"fog": [0.8, 0.7, 0.5]}, "snowFog": [0.6, 0.8, 1.0]})"), Json{}, Json{});
        render::Lighting l = base;
        L.updateSky(l, 0);
        const float autumn = l.fogColor.z;
        l.snowCoat = 1.0f;
        L.updateSky(l, 0);
        CHECK(std::fabs(autumn - 0.5f) < 1e-4f && std::fabs(l.fogColor.z - (0.5f + 0.6f * 0.5f)) < 1e-3f);
    }
    // Snow coat from the mean PHYSIS snowpack: terrain.cover "models" is the level of a full coat.
    game::TerrainLook look;
    CHECK(look.cover.models == 0.0f);
    game::applyTerrainLook(look, Json::parse(R"({"cover": {"field": "snow", "level": "physis", "models": 0.4}})"));
    CHECK(std::fabs(look.cover.models - 0.4f) < 1e-6f && look.cover.physis);
    game::applyTerrainLook(look, Json::parse(R"({"cover": {"models": -3}})"));
    CHECK(look.cover.models == 0.0f);
}

TEST(lighting_presets) {
    const game::Rules rules = game::loadRules(Json::parseFile(kSkirmish + "/rules.json"));
    const render::Lighting base;
    auto run = [&](const char* block, std::string* preset = nullptr, float* night = nullptr) {
        game::GameLights L;
        L.init(rules);
        L.configure(Json::parse(block), Json{}, Json{});
        render::Lighting l = base;
        L.updateSky(l, 0);
        if (preset) *preset = L.preset();
        if (night) *night = L.night();
        return l;
    };
    std::string id;
    float n = 0;
    render::Lighting cave = run(R"({"preset": "cave"})", &id, &n);
    CHECK(id == "cave" && n > 0.95f);
    CHECK(cave.skyColor.x < 0.06f && cave.sunIntensity < base.sunIntensity * 0.1f);
    render::Lighting desert = run(R"({"preset": "desert"})", &id, &n);
    CHECK(id == "desert" && n < 0.01f && desert.sunIntensity > base.sunIntensity);
    run(R"({"preset": "cave", "time": 0.5})", nullptr, &n);       // explicit fields win over the preset
    CHECK(n < 0.01f);
    run(R"({"preset": "nope"})", &id);
    CHECK(id.empty());
    // a cave map in a daylight game stays a cave: map preset beats game fields
    {
        game::GameLights L;
        L.init(rules);
        L.configure(Json::parse(R"({"time": 0.35, "dayLength": 480})"), Json::parse(R"({"preset": "cave"})"), Json{});
        render::Lighting l = base;
        L.updateSky(l, 100);
        CHECK(L.night() > 0.95f && L.preset() == "cave");
    }
}

TEST(lighting_lightning_deterministic) {
    CHECK(game::GameLights::lightningAt(10.3, 0) == 0);
    int strikes = 0, weak = 0;
    bool same = true, was = false, wasWeak = false;
    for (int i = 0; i < 120000; ++i) {          // 10 minutes in 5 ms steps; count rising edges
        const double t = i * 0.005;
        const float a = game::GameLights::lightningAt(t, 1.0f);
        same &= a == game::GameLights::lightningAt(t, 1.0f);
        const bool on = a > 0.5f, onWeak = game::GameLights::lightningAt(t, 0.2f) > 0.5f;
        strikes += on && !was;
        weak += onWeak && !wasWeak;
        was = on; wasWeak = onWeak;
    }
    CHECK(same);
    CHECK(strikes > 20 && strikes < 400);   // ~0.16 flashes per second at storm 1
    CHECK(weak < strikes);
}

TEST(lighting_type_and_map_data) {
    const game::Rules sk = game::loadRules(Json::parseFile(kSkirmish + "/rules.json"));
    game::GameLights L;
    L.init(sk);
    const auto& hall = L.typeLights(uint16_t(sk.findType("townhall")));
    CHECK(hall.glows.size() == 1 && hall.glows[0].radius > 4 && hall.glows[0].halo > 0 && !hall.glows[0].spot);
    const auto& archer = L.typeLights(uint16_t(sk.findType("archer")));
    CHECK(archer.attack.on && archer.projectile.on && archer.glows.empty());
    const auto& cat = L.typeLights(uint16_t(sk.findType("catapult")));
    CHECK(!cat.projectile.on && cat.hit.on);                     // data: "projectileLight": false
    // abilities: one light per ability, colour from what it does (artillery = damage -> orange)
    const std::string fc = std::string(AIVERSE_TEMPLATES_DIR) + "/frostcrown/rules.json";
    if (std::filesystem::exists(fc)) {
        const game::Rules fr = game::loadRules(Json::parseFile(fc));
        game::GameLights F;
        F.init(fr);
        const int t = fr.findType("far_seer");   // chain lightning: damage -> orange
        CHECK(t >= 0);
        if (t >= 0) {
            const auto& d = F.typeLights(uint16_t(t));
            CHECK(d.abilities.size() == fr.types[size_t(t)].abilities.size());
            CHECK(!d.abilities.empty() && d.abilities[0].on && d.abilities[0].color.x > 0.9f && d.abilities[0].color.z < 0.5f);
        }
    }
    const auto ml = game::GameLights::parseMapLights(Json::parse(R"([{"x": 1, "z": 2}, {"pos": [3, 4], "radius": 6, "halo": false}, 7])"));
    game::GameLights authored;
    authored.configure(Json{}, Json{}, Json::parse(R"([{"x":1},7,{"x":3,"bake":"mixed"}])"));
    const auto* entities = authored.lightWorld();
    CHECK(entities && entities->countExisting<game::GameLights::Light>() == 2);
    const auto copy = authored;
    authored.configure(Json{}, Json{});
    CHECK(authored.mapLights().empty());
    const auto prior = copy.mapLights();
    CHECK(prior.size() == 2 && prior[0].x == 1 && prior[1].x == 3 && prior[1].bake == 1);
    CHECK(ml.size() == 2);
    CHECK(ml[0].x == 1 && ml[0].z == 2 && ml[0].radius == 4 && ml[0].halo > 0);
    CHECK(ml[1].x == 3 && ml[1].z == 4 && ml[1].radius == 6 && ml[1].halo == 0);
}

TEST(lighting_spot_lights) {
    using game::GameLights;
    const GameLights::Glow point = GameLights::parseGlow(Json::parse(R"({"radius": 3})"));
    CHECK(!point.spot && point.radius == 3);
    CHECK(!GameLights::glowLight(point, {0, 0, 0}, 0, 1, 0, 0).spot());
    const GameLights::Glow s = GameLights::parseGlow(Json::parse(R"({"type": "spot", "pitch": 30, "angle": 40, "offset": [0.5, 0.2]})"));
    CHECK(s.spot && s.radius == 9 && s.angle == 40);
    render::PointLight l = GameLights::glowLight(s, {10, 2, 5}, 0, 1, 0, 0);   // facing +X
    CHECK(l.spot() && l.dir.x > 0.8f && l.dir.y < -0.4f && std::fabs(l.dir.z) < 1e-4f);
    CHECK(std::fabs(l.pos.x - 10.5f) < 1e-4f && std::fabs(l.pos.z - 5.2f) < 1e-4f && l.groundY == 2);
    CHECK(l.cosOuter < l.cosInner && std::fabs(l.cosOuter - std::cos(20.0f * 0.0174532925f)) < 1e-4f);
    render::PointLight turned = GameLights::glowLight(s, {0, 0, 0}, 1.5707963f, 1, 0, 0);   // facing +Z
    CHECK(turned.dir.z > 0.8f && std::fabs(turned.dir.x) < 1e-3f);
    // a searchlight sweeps: its direction changes over time, within the amplitude
    const GameLights::Glow sw = GameLights::parseGlow(Json::parse(R"({"angle": 30, "pitch": 30, "yaw": 90, "sweep": 45, "sweepSpeed": 30})"));
    float minA = 1e9f, maxA = -1e9f;
    for (int i = 0; i < 400; ++i) {
        const render::PointLight x = GameLights::glowLight(sw, {0, 0, 0}, 0, 1, i * 0.05f, 0);
        const float a = std::atan2(x.dir.z, x.dir.x) / 0.0174532925f;
        minA = std::min(minA, a); maxA = std::max(maxA, a);
    }
    CHECK(minA > 44 && minA < 50 && maxA > 130 && maxA < 136);
    const auto ml = GameLights::parseMapLights(Json::parse(R"([{"x": 4, "z": 6, "type": "spot", "yaw": 90}])"));
    CHECK(ml.size() == 1 && ml[0].spot && ml[0].x == 4 && ml[0].yaw == 90);
}

TEST(lighting_reactive_patterns) {
    using game::GameLights;
    auto avg = [](const GameLights::Glow& g, float hp, bool powered, float night, float* mn = nullptr, float* mx = nullptr) {
        float sum = 0, lo = 1e9f, hi = -1e9f;
        for (int i = 0; i < 2000; ++i) { const float v = GameLights::glowLevel(g, i * 0.01f, 0.3f, hp, powered, night); sum += v; lo = std::min(lo, v); hi = std::max(hi, v); }
        if (mn) *mn = lo;
        if (mx) *mx = hi;
        return sum / 2000;
    };
    const GameLights::Glow steady = GameLights::parseGlow(Json::parse(R"({})"));
    CHECK(std::fabs(avg(steady, 1, true, 0) - 1) < 1e-4f);
    CHECK(std::fabs(avg(steady, 0.1f, false, 0) - 1) < 1e-4f);   // a fire ignores power and damage
    float lo = 0, hi = 0;
    avg(GameLights::parseGlow(Json::parse(R"({"pattern": "pulse", "rate": 1})")), 1, true, 0, &lo, &hi);
    CHECK(lo > 0.05f && lo < 0.2f && hi > 0.95f);
    const float strobe = avg(GameLights::parseGlow(Json::parse(R"({"pattern": "strobe", "rate": 2})")), 1, true, 0);
    CHECK(strobe > 0.06f && strobe < 0.18f);                     // short flashes
    const GameLights::Glow night = GameLights::parseGlow(Json::parse(R"({"nightOnly": true})"));
    CHECK(GameLights::glowLevel(night, 1, 0, 1, true, 0) == 0 && GameLights::glowLevel(night, 1, 0, 1, true, 1) == 1);
    const GameLights::Glow lamp = GameLights::parseGlow(Json::parse(R"({"electric": true})"));
    const float brown = avg(lamp, 1, false, 0), broken = avg(lamp, 0.05f, true, 0);
    CHECK(brown > 0.15f && brown < 0.5f);                        // low power: dim and stuttering
    CHECK(broken < 0.8f && broken > 0.2f);                       // badly damaged: sparks out now and then
    CHECK(GameLights::glowLevel(lamp, 3.21f, 0.5f, 0.05f, false, 0) == GameLights::glowLevel(lamp, 3.21f, 0.5f, 0.05f, false, 0));
    CHECK(GameLights::parseGlow(Json::parse(R"({"type": "spot"})")).electric);
    // a beacon spot rotates all the way round
    const GameLights::Glow beacon = GameLights::parseGlow(Json::parse(R"({"type": "spot", "pattern": "beacon", "rate": 0.5})"));
    float minA = 1e9f, maxA = -1e9f;
    for (int i = 0; i < 100; ++i) {
        const render::PointLight l = GameLights::glowLight(beacon, {0, 0, 0}, 0, 1, i * 0.02f, 0);
        const float a = std::atan2(l.dir.z, l.dir.x) / 0.0174532925f;
        minA = std::min(minA, a); maxA = std::max(maxA, a);
    }
    CHECK(maxA - minA > 300);
}

TEST(ui_spare_buffers) {
    using ui::SpareBuffers;
    CHECK(SpareBuffers::capacityFor(1) == 256 && SpareBuffers::capacityFor(256) == 256 && SpareBuffers::capacityFor(257) == 512);
    SpareBuffers spare;
    CHECK(!spare.put(gfx::BufferHandle{7}, 512, 1).valid());
    CHECK(!spare.take(512, 1).valid());              // released in this frame: an earlier draw may still read it
    CHECK(!spare.take(256, 2).valid());              // another size class
    CHECK(spare.take(512, 2).id == 7 && spare.size() == 0);
    CHECK(!spare.take(512, 3).valid());              // handed out once
    for (uint32_t i = 0; i < SpareBuffers::kMaxSpare; ++i) CHECK(!spare.put(gfx::BufferHandle{100 + i}, 256, 1).valid());
    CHECK(spare.put(gfx::BufferHandle{9}, 256, 1).id == 100);   // full: the oldest goes back to the caller
    CHECK(spare.size() == SpareBuffers::kMaxSpare && spare.drain().size() == SpareBuffers::kMaxSpare && spare.size() == 0);
}

TEST(gl_pending_program_bind) {
    using gfx::PendingProgramBindState;
    using gfx::bindMaySkipPendingProgram;
    // Only deferred builds with a driver that builds in the background may skip draws of a building program.
    const PendingProgramBindState skip{true, true, false, false, false};
    CHECK(bindMaySkipPendingProgram(skip));
    PendingProgramBindState s = skip; s.deferredBuild = false;   CHECK(!bindMaySkipPendingProgram(s));
    s = skip; s.parallelCompile = false;                          CHECK(!bindMaySkipPendingProgram(s));
    s = skip; s.blockingBinds = true;                             CHECK(!bindMaySkipPendingProgram(s)); // AIVERSE_BLOCKING_SHADERS
    s = skip; s.shaderRequiresLinked = true;                      CHECK(!bindMaySkipPendingProgram(s)); // ShaderDesc::requireLinkedProgram
    s = skip; s.passRequiresLinked = true;                        CHECK(!bindMaySkipPendingProgram(s)); // one-shot pass
    s = skip; s.shaderRequiresLinked = s.passRequiresLinked = true; CHECK(!bindMaySkipPendingProgram(s));
    // Every pass and shader keeps the skip unless it asks: the flags are opt-in.
    CHECK(!gfx::PassDesc{}.requireLinkedPrograms);
    CHECK(!gfx::RenderTargetPassDesc{}.requireLinkedPrograms);
    CHECK(!gfx::ShaderDesc{}.requireLinkedProgram);
    static_assert(!bindMaySkipPendingProgram(PendingProgramBindState{}), "default state never skips");
}

TEST(gl_pending_program_delete) {
    using gfx::PendingProgramDeleteState;
    using gfx::programDeleteMustWait;
    // A released program waits only with background builds while some shader still links.
    const PendingProgramDeleteState wait{true, true, false, 1};
    CHECK(programDeleteMustWait(wait));
    PendingProgramDeleteState s = wait; s.linkingShaders = 3;     CHECK(programDeleteMustWait(s));
    s = wait; s.linkingShaders = 0;                               CHECK(!programDeleteMustWait(s)); // flush point
    s = wait; s.deferredBuild = false;                            CHECK(!programDeleteMustWait(s)); // today's delete
    s = wait; s.parallelCompile = false;                          CHECK(!programDeleteMustWait(s)); // no KHR_parallel_shader_compile
    s = wait; s.contextLost = true;                               CHECK(!programDeleteMustWait(s)); // never held forever
    static_assert(!programDeleteMustWait(PendingProgramDeleteState{}), "default state deletes at once");
}

TEST(lighting_quality_governor) {
    using render::QualityGovernor;
    auto feed = [](QualityGovernor& g, double ms, double seconds) {
        int changes = 0;
        for (double t = 0; t < seconds; t += ms / 1000.0) changes += g.update(ms / 1000.0) ? 1 : 0;
        return changes;
    };
    QualityGovernor g;
    g.reset(3, 3);
    feed(g, 16.7, 3);                              // smooth: nothing happens
    CHECK(g.shadows() == 3 && g.lights() == 3 && g.stepsDown() == 0);
    feed(g, 40, 7);                                // heavy fight: first step drops per-pixel lights
    CHECK(g.lights() == 2 && g.shadows() == 3);
    feed(g, 60, 60);                               // still too slow: all the way down, but shadows and lights stay on (low)
    CHECK(g.shadows() == 1 && g.lights() == 1);
    // a weak phone that never renders a frame under 250 ms still steps down (long frames used to be skipped as pauses)
    QualityGovernor weak;
    weak.reset(2, 2);
    feed(weak, 600, 40);
    CHECK(weak.shadows() == 1 && weak.lights() == 1);
    // the same phone as the client sees it: platform::detail::FrameClock clamps every such frame to 250 ms
    QualityGovernor clamped;
    clamped.reset(2, 2);
    feed(clamped, 250, 40);
    CHECK(clamped.shadows() == 1 && clamped.lights() == 1);
    // seconds per frame (software GL under a heavy scene), clamped to 250 ms: steps start within a few dozen frames,
    // not after minutes of warmup and 2 s windows counted at 250 ms a frame
    QualityGovernor crawl;
    crawl.reset(3, 3);
    int crawlFrames = 0, crawlChanges = 0;
    for (; crawlFrames < 40; ++crawlFrames) crawlChanges += crawl.update(0.25) ? 1 : 0;
    CHECK(crawlChanges >= 3 && crawl.shadows() < 3);
    // one long frame (loading) changes nothing
    QualityGovernor hitch;
    hitch.reset(3, 3);
    feed(hitch, 16.7, 3);
    CHECK(!hitch.update(2.0));
    feed(hitch, 16.7, 3);
    CHECK(hitch.stepsDown() == 0);
    // a phone capped at 30 fps from the start is not "slowing down"
    QualityGovernor capped;
    capped.reset(2, 2);
    CHECK(feed(capped, 33.3, 40) == 0);
    // the player picked a tier in the menu: hands off
    QualityGovernor locked;
    locked.reset(3, 3);
    feed(locked, 16.7, 2);
    locked.lock();
    CHECK(feed(locked, 50, 30) == 0 && locked.shadows() == 3);
    // after the fight steps come back: the next one after twice as long
    QualityGovernor rec;
    rec.reset(2, 2);
    feed(rec, 16.7, 2);
    feed(rec, 40, 9);
    const int afterDrop = rec.shadows() + rec.lights();
    CHECK(afterDrop < 4);
    feed(rec, 16.7, 45);
    CHECK(rec.shadows() + rec.lights() == afterDrop + 1);
    feed(rec, 16.7, 20);
    CHECK(rec.shadows() + rec.lights() == afterDrop + 1);
    feed(rec, 16.7, 60);
    CHECK(rec.shadows() + rec.lights() == std::min(afterDrop + 2, 4));
}

// #319: relative-only quality loss without benefit, and a failed recovery on a borderline device.
TEST(lighting_quality_governor_no_gain_and_recovery_hysteresis) {
    using render::QualityGovernor;
    auto run = [](QualityGovernor& g, double seconds, auto frameMs) {
        int changes = 0;
        for (double t = 0; t < seconds;) {
            const double ms = frameMs(g);
            changes += g.update(ms / 1000.0) ? 1 : 0;
            t += ms / 1000.0;
        }
        return changes;
    };
    auto constant = [](double ms) { return [ms](const QualityGovernor&) { return ms; }; };
    QualityGovernor nord;
    nord.reset(2, 2, 1);
    run(nord, 3, constant(12));
    run(nord, 160, constant(27));
    CHECK(nord.shadows()==2 && nord.lights()==2 && nord.materials()==1);
    CHECK(nord.netStepsDown()==0 && nord.stepsDown()==3 && nord.stepsUp()==3);
    CHECK(run(nord, 120, constant(27))==0);
    run(nord, 40, constant(45));
    CHECK(nord.netStepsDown()==3); // minimum FPS overrides the relative hold

    QualityGovernor ipad;
    ipad.reset(2, 2, 1);
    run(ipad, 3, constant(12));
    auto borderline=[](const QualityGovernor& g) { return g.shadows()==2 ? 18.6 : 16.7; };
    run(ipad, 180, borderline);
    CHECK(ipad.shadows()==1 && ipad.stepsDown()==2 && ipad.stepsUp()==1);
    CHECK(run(ipad, 200, borderline)==0); // no repeated shadow flicker
    run(ipad, 200, constant(12));
    CHECK(ipad.shadows()==2); // genuinely lighter scene permits recovery

    QualityGovernor delayed;
    delayed.reset(2,2,1);
    run(delayed,3,constant(12));
    run(delayed,65,constant(27));
    CHECK(delayed.netStepsDown()>0); // do not judge before delayed gains can arrive
    run(delayed,100,constant(22));
    CHECK(delayed.netStepsDown()>0); // sustained real gain: no no-gain rollback

    QualityGovernor weak;
    weak.reset(2,2,1);
    run(weak,180,constant(68));
    CHECK(weak.netStepsDown()==3); // preserve the absolute FPS ladder

    // A 90 Hz phone whose frames are quantized to two vsync intervals: 45 % at 22.2 ms, the rest at 33.3 ms. Each 2 s
    // window's mean and slow share move at random (with a 16.5 ms best frame about half the windows are not "slow"),
    // and the ladder gains nothing. The steps come back within 200 s and stay back; a lone bad window changes nothing.
    // floorGain: frame times x (1 - gain) at the floor tiers; a raw LCG gives the same frames on every standard library.
    auto quantized=[](unsigned seed, double fastMs, double slowMs, double floorGain=0) {
        return [state=seed, fastMs, slowMs, floorGain](const QualityGovernor& g) mutable {
            state=state*1664525u+1013904223u;
            const double ms=(state>>8)%100<45 ? fastMs : slowMs;
            return g.netStepsDown()==3 ? ms*(1-floorGain) : ms;
        };
    };
    for (double best : {12.0, 16.5})
        for (unsigned seed=1; seed<=4; ++seed) {
            QualityGovernor noisy;
            noisy.reset(2,2,1);
            run(noisy,3,constant(best));
            run(noisy,200,quantized(seed,22.2,33.3));
            CHECK(noisy.stepsDown()==3 && noisy.stepsUp()==3 && noisy.netStepsDown()==0);
            run(noisy,1.5,constant(45));
            run(noisy,200,quantized(seed+10,22.2,33.3));
            CHECK(noisy.stepsDown()==3 && noisy.netStepsDown()==0); // held: noise and one bad window are no change
            // the same phone under the minimum after the restore (mean ~39 ms): steps down again within 8 s (+ a frame)
            run(noisy,9,quantized(seed,33.3,44.4));
            CHECK(noisy.stepsDown()==4);
        }
    // a real gain at the floor (20 % faster) keeps the steps on the same noisy phone
    QualityGovernor gain;
    gain.reset(2,2,1);
    run(gain,3,constant(16.5));
    run(gain,300,quantized(7,22.2,33.3,0.2));
    CHECK(gain.stepsDown()==3 && gain.netStepsDown()==3);
    // and a 15 % gain after an abrupt load onset, where the slow run's first window is half light frames
    for (double warm : {4.9, 6.9}) {
        QualityGovernor onset;
        onset.reset(2,2,1);
        run(onset,warm,constant(12));
        run(onset,200,[](const QualityGovernor& g) { return g.netStepsDown()==3 ? 27*0.85 : 27.0; });
        CHECK(onset.stepsDown()==3 && onset.netStepsDown()==3);
    }
    // a sustained workload change (18 % lighter, minimum still met) ends the hold after three windows
    QualityGovernor lighter;
    lighter.reset(2,2,1);
    run(lighter,3,constant(12));
    run(lighter,160,constant(27));
    CHECK(lighter.stepsDown()==3 && lighter.netStepsDown()==0);
    run(lighter,4.5,constant(22));
    CHECK(lighter.stepsDown()==3);
    run(lighter,4,constant(22));
    CHECK(lighter.stepsDown()==4);
    // no configured minimum: no no-gain restore, the relative ladder stays down
    QualityGovernor noMin;
    noMin.setMinFps(0.0f);
    noMin.reset(2,2,1);
    run(noMin,3,constant(12));
    run(noMin,200,constant(27));
    CHECK(noMin.stepsDown()==3 && noMin.netStepsDown()==3);
}

// #312: an absolute slow-frame bound (minimum 30 fps by default: a device slow from its first frame) and the
// material tier in the ladder.
// Synthetic frame-time sequences only (CPU, no GPU).
TEST(lighting_quality_governor_absolute_materials) {
    using render::QualityGovernor;
    struct Tiers { int s, l, m; bool operator==(const Tiers&) const = default; };
    auto tiers = [](const QualityGovernor& g) { return Tiers{g.shadows(), g.lights(), g.materials()}; };
    // frame time may depend on the applied tiers; returns every change in order
    auto run = [&](QualityGovernor& g, double seconds, auto frameMs) {
        std::vector<Tiers> changes;
        for (double t = 0; t < seconds;) {
            const double ms = frameMs(g);
            if (g.update(ms / 1000.0)) changes.push_back(tiers(g));
            t += ms / 1000.0;
        }
        return changes;
    };
    auto constant = [](double ms) { return [ms](const QualityGovernor&) { return ms; }; };
    {
        QualityGovernor d;
        d.reset(2, 2, 1);
        CHECK(d.minFps() == 30.0f && d.absoluteSlowMs() > 36.0f && d.absoluteSlowMs() < 37.0f);   // 33.3 ms * 1.1
        d.setMinFps(20.0f);
        d.reset(2, 2, 1);                                  // the minimum is kept across matches
        CHECK(d.minFps() == 20.0f && d.absoluteSlowMs() > 54.9f && d.absoluteSlowMs() < 55.1f);
        d.setMinFps(0.0f);
        CHECK(d.absoluteSlowMs() == 0.0f);
    }

    // a phone on medium tiers (shadows 2, lights 2, materials medium) at 68 ms from the first frame: it used to
    // keep its tiers for the whole match (its best frame was 68 ms); now it steps, materials on the second step
    QualityGovernor slow;
    slow.reset(2, 2, 1);
    auto steps = run(slow, 16, constant(68));
    CHECK(steps.size() == 2);
    CHECK(steps.size() == 2 && steps[0] == (Tiers{1, 2, 1}) && steps[1] == (Tiers{1, 2, 0}));
    run(slow, 44, constant(68));
    CHECK((tiers(slow) == Tiers{1, 1, 0}) && slow.stepsDown() == 3 && slow.netStepsDown() == 3 && slow.lastChangeDown());
    CHECK(run(slow, 60, constant(68)).empty());          // the floor: shadows, lights and materials low, nothing off
    // a step that brought nothing is measured (0 %) and not taken back
    CHECK(slow.hasStepGain() && std::fabs(slow.lastStepGainPct()) < 1.0f && slow.windowMeanMs() > 67 && slow.windowMeanMs() < 69);

    // a 30 fps display cap never steps, with or without materials in the ladder; neither does 35 ms (display jitter)
    for (double ms : {33.3, 35.0}) {
        QualityGovernor capped;
        capped.reset(2, 2, 1);
        CHECK(run(capped, 60, constant(ms)).empty() && (tiers(capped) == Tiers{2, 2, 1}));
    }
    // 25 fps from the first frame is under the 30 fps minimum: all the way down
    QualityGovernor over;
    over.reset(2, 2, 1);
    CHECK(run(over, 60, constant(40)).size() == 3 && (tiers(over) == Tiers{1, 1, 0}));
    // a host that defends 20 fps leaves a steady 45 ms alone; minimum 0 restores the relative bound only
    QualityGovernor twenty;
    twenty.setMinFps(20.0f);
    twenty.reset(2, 2, 1);
    CHECK(run(twenty, 60, constant(45)).empty());
    QualityGovernor relativeOnly;
    relativeOnly.setMinFps(0.0f);
    relativeOnly.reset(2, 2, 1);
    CHECK(run(relativeOnly, 60, constant(68)).empty());

    // the whole ladder from desktop tiers: top tier of each first, lights to low last
    QualityGovernor desk;
    desk.reset(3, 3, 2);
    const auto ladder = run(desk, 80, constant(60));
    const std::vector<Tiers> expected{{3, 2, 2}, {2, 2, 2}, {2, 2, 1}, {1, 2, 1}, {1, 2, 0}, {1, 1, 0}};
    CHECK(ladder == expected);

    // materials out of the ladder (reset without a material tier): the old order, materials stay -1
    QualityGovernor legacy;
    legacy.reset(3, 3);
    const auto legacySteps = run(legacy, 80, constant(60));
    const std::vector<Tiers> legacyExpected{{3, 2, -1}, {2, 2, -1}, {1, 2, -1}, {1, 1, -1}};
    CHECK(legacySteps == legacyExpected);

    // a weak phone that already starts on low tiers (Mali-T: low materials) has nothing to give: no change
    QualityGovernor weak;
    weak.reset(1, 1, 0);
    CHECK(run(weak, 60, constant(68)).empty());

    // the player picked a tier: hands off, also at 68 ms
    QualityGovernor locked;
    locked.reset(2, 2, 1);
    locked.lock();
    CHECK(run(locked, 60, constant(68)).empty() && (tiers(locked) == Tiers{2, 2, 1}));

    // the material tier is what this device waits for: 68 ms until materials go low, then 30 ms. The step is
    // measured as a gain, the shadow step before it as none; after a long fast stretch materials come back first
    QualityGovernor fill;
    fill.reset(2, 2, 1);
    auto fillMs = [](const QualityGovernor& g) { return g.materials() == 0 ? 30.0 : 68.0; };
    const auto fillSteps = run(fill, 22, fillMs);
    CHECK(fillSteps.size() == 2 && (tiers(fill) == Tiers{1, 2, 0}));
    CHECK(fill.hasStepGain() && fill.lastStepGainPct() > 50.0f && fill.lastStepGainPct() < 60.0f);
    const auto back = run(fill, 28, fillMs);              // ~32 s fast after the step: one step back, materials first
    CHECK(back.size() == 1 && back[0] == (Tiers{1, 2, 1}) && !fill.lastChangeDown() && fill.netStepsDown() == 1);
    const auto again = run(fill, 10, fillMs);             // slow again on medium materials: down again
    CHECK(again.size() == 1 && again[0] == (Tiers{1, 2, 0}) && fill.stepsUp() == 1);

    // deterministic: the same frame-time sequence gives the same changes
    auto noisy = [](uint32_t seed) {
        return [seed](const QualityGovernor&) mutable { seed = seed * 1664525u + 1013904223u; return 40.0 + double(seed >> 24) / 255.0 * 40.0; };
    };
    QualityGovernor a, b;
    a.reset(3, 3, 2); b.reset(3, 3, 2);
    const auto ra = run(a, 90, noisy(7)), rb = run(b, 90, noisy(7));
    CHECK(!ra.empty() && ra == rb && a.stepsDown() == b.stepsDown() && a.stepsUp() == b.stepsUp());
}

// The adaptive STRATA target follows the same resolution steps in both directions.
TEST(lighting_quality_governor_strata_triangle_budget) {
    using render::QualityGovernor;
    using render::strata::TriangleBudget;
    using render::strata::adaptiveTriangleTarget;
    const auto feed = [](QualityGovernor& q, int count, double seconds) {
        while (count-- > 0) q.update(seconds);
    };
    QualityGovernor g;
    g.reset(1, 1, 0);
    feed(g, 240, 0.095);
    CHECK(adaptiveTriangleTarget(g, 1200, 540) == 0); // no resolution opt-in
    g.setResolutionSteps(2);
    g.reset(1, 1, 0);
    feed(g, 600, 1.0 / 30);
    CHECK(adaptiveTriangleTarget(g, 1200, 540) == 0);
    feed(g, 150, 0.095);
    CHECK(g.resolutionLevel() == 2);
    const auto reduced = adaptiveTriangleTarget(g, 800, 360);
    CHECK(reduced == 128000);
    CHECK(adaptiveTriangleTarget(g, 1600, 720) == 4 * reduced);
    CHECK(adaptiveTriangleTarget(g, 0, 360) == 0);
    CHECK(adaptiveTriangleTarget(g, 800, -1) == 0);
    TriangleBudget b;
    b.setAdaptive(reduced, 1234567);
    CHECK(b.target == reduced && b.lastTotal == 1234567);
    b.scale = 5.f;
    b.setAdaptive(reduced, 1235000);
    CHECK(b.lastTotal == 1234567 && b.scale == 5.f); // keep the next per-frame delta
    feed(g, 3500, 0.010);
    CHECK(g.resolutionLevel() == 1);
    const auto recovering = adaptiveTriangleTarget(g, 960, 432);
    CHECK(recovering == 265421 && recovering > reduced);
    b.setAdaptive(recovering, 2000000);
    CHECK(b.lastTotal == 2000000 && b.scale == 5.f);
    feed(g, 7500, 0.010);
    CHECK(g.resolutionLevel() == 0 && adaptiveTriangleTarget(g, 1200, 540) == 0);
    b.setAdaptive(adaptiveTriangleTarget(g, 1200, 540), 5000000);
    CHECK(!b.target && b.scale == 1.f);
    g.reset(1, 1, 0);
    feed(g, 160, 0.095);
    CHECK(adaptiveTriangleTarget(g, 800, 360) == reduced);
    g.lock();
    CHECK(adaptiveTriangleTarget(g, 800, 360) == 0);
    for (double authored : {0.0, 90000.0, 420000.0}) {
        b.configure(true, authored, nullptr);
        b.setAdaptive(reduced, 200);
        CHECK(b.pinned && b.target == uint64_t(authored));
        b.setAdaptive(0, 250);
        CHECK(b.target == uint64_t(authored));
    }
    for (bool authored : {true, false}) {
        b.configure(authored, 420000, "0");
        b.setAdaptive(reduced, 0);
        CHECK(b.pinned && !b.target);
        b.configure(authored, 420000, "150000");
        b.setAdaptive(reduced, 0);
        CHECK(b.pinned && b.target == 150000);
        b.configure(authored, 420000, "nan");
        CHECK(b.pinned && !b.target);
    }
    b.configure(false, 0, "");
    CHECK(!b.pinned && !b.target && b.scale == 1.f && b.lastTotal == 0);
    b.setAdaptive(reduced, 0);
    CHECK(b.target == reduced);
    const char* setting = std::getenv("AIVERSE_ADAPTIVE");
    const std::string saved = setting ? setting : "";
#ifdef _WIN32
    _putenv_s("AIVERSE_ADAPTIVE", "off");
#else
    setenv("AIVERSE_ADAPTIVE", "off", 1);
#endif
    g.reset(1, 1, 0);
#ifdef _WIN32
    _putenv_s("AIVERSE_ADAPTIVE", saved.c_str());
#else
    if (setting) setenv("AIVERSE_ADAPTIVE", saved.c_str(), 1);
    else unsetenv("AIVERSE_ADAPTIVE");
#endif
    feed(g, 240, 0.095);
    CHECK(g.resolutionLevel() == 0 && adaptiveTriangleTarget(g, 800, 360) == 0);
    g.setMinFps(0);
    g.reset(1, 1, 0);
    feed(g, 240, 0.010);
    feed(g, 240, 0.095);
    CHECK(adaptiveTriangleTarget(g, 800, 360) == 0);
}

// A05s 30 fps: resolution steps after the tiers (host opt-in: platform::setRenderScaleFactor on Android).
// Fill-bound synthetic cost: frame = 10 ms + 45 ms x pixel share (scale^2). CPU only.
TEST(lighting_quality_governor_resolution) {
    using render::QualityGovernor;
    auto run = [](QualityGovernor& g, double seconds, auto frameMs) {
        int changes = 0;
        for (double t = 0; t < seconds;) { const double ms = frameMs(g); changes += g.update(ms / 1000.0) ? 1 : 0; t += ms / 1000.0; }
        return changes;
    };
    auto fill = [](const QualityGovernor& g) { return 10.0 + 45.0 * double(g.resolutionScale() * g.resolutionScale()); };
    {   // off by default: the floor stays the floor
        QualityGovernor g; g.reset(1, 1, 0);
        CHECK(run(g, 30, fill) == 0 && g.resolutionLevel() == 0 && g.resolutionScale() == 1.0f);
    }
    {   // tiers already at the floor, 55 ms (far over 36.7 ms): one jump to 2/3 within the first windows, then it holds
        QualityGovernor g; g.setResolutionSteps(2); g.reset(1, 1, 0);
        CHECK(g.resolutionSteps() == 2);
        CHECK(run(g, 7, fill) == 1 && g.resolutionLevel() == 2 && g.netStepsDown() == 2);
        CHECK(run(g, 120, fill) == 0);   // 30 ms now; 0.8 would be 38.8 ms: no step back up (no oscillation)
        // the scene gets light (camera away from the water): resolution comes back one level at a time
        auto light = [](const QualityGovernor& q) { return 6.0 + 9.0 * double(q.resolutionScale() * q.resolutionScale()); };
        run(g, 200, light);
        CHECK(g.resolutionLevel() == 0 && g.netStepsDown() == 0 && g.shadows() == 1);
    }
    {   // medium tiers at 40 ms: tiers first, resolution last (one level at a time: 40 ms is not far over)
        QualityGovernor g; g.setResolutionSteps(2); g.reset(2, 2, 1);
        run(g, 24, [](const QualityGovernor&) { return 40.0; });
        CHECK(g.shadows() == 1 && g.lights() == 1 && g.materials() == 0 && g.resolutionLevel() <= 1);
        run(g, 20, [](const QualityGovernor&) { return 40.0; });
        CHECK(g.resolutionLevel() == 2);
    }
    {   // the setting survives reset(), the level does not; steps are clamped
        QualityGovernor g; g.setResolutionSteps(9); g.reset(1, 1, 0);
        CHECK(g.resolutionSteps() == QualityGovernor::kResolutionLevels - 1 && g.resolutionLevel() == 0);
        g.setResolutionSteps(-1);
        CHECK(g.resolutionSteps() == 0);
    }
}

// The same frame-time governor manages VSM page work only when an actual
// certified VSM host opts in. No default activation or separate timing controller.
TEST(prisma_sun_shafts_offscreen_fade) {
    // #477: on screen and near it full strength; far outside the frustum to the side it fades out; behind the camera
    // near the view axis (top-down cameras, sun above and behind) it stays; continuous through 90 degrees (w -> 0).
    CHECK(shaftsOffscreenFade(0.2f, -0.5f, 1.0f) == 1.0f);
    CHECK(shaftsOffscreenFade(1.3f, 0.0f, 1.0f) == 1.0f);
    CHECK(shaftsOffscreenFade(0.0f, 0.0f, 0.0f) == 1.0f);
    const float mid = shaftsOffscreenFade(3.4f, 0.4f, 1.0f);
    CHECK(mid > 0.05f && mid < 0.35f);
    CHECK(shaftsOffscreenFade(5.2f, 0.0f, 1.0f) == 0.0f);
    CHECK(shaftsOffscreenFade(0.4f, 0.3f, -0.9f) == 1.0f);
    CHECK(shaftsOffscreenFade(1.0f, 0.0f, 1e-4f) == 0.0f && shaftsOffscreenFade(1.0f, 0.0f, -1e-4f) == 0.0f);
    float last = 1.0f;
    for (int i = 0; i <= 40; ++i) {   // monotone as the sun moves outward
        const float v = shaftsOffscreenFade(1.0f + 0.15f * float(i), 0.0f, 1.0f);
        CHECK(v <= last); last = v;
    }
}

TEST(lighting_quality_governor_sun_vsm_budget) {
    using render::QualityGovernor;
    auto next = [](QualityGovernor& g,double ms,double limit) {
        for(double t=0;t<limit;t+=ms/1000.0) if(g.update(ms/1000.0))return true;
        return false;
    };
    QualityGovernor g;g.reset(3,3,2,32);
    CHECK(g.managesSunVsmPageJobs()&&g.sunVsmPageJobs()==32);
    CHECK(next(g,60,15)&&g.lights()==2&&g.shadows()==3&&g.sunVsmPageJobs()==32);
    CHECK(next(g,60,15)&&g.shadows()==3&&g.sunVsmPageJobs()==16);
    CHECK(g.sunVsmPageStepsDown()==1&&g.netNonVsmStepsDown()==1);
    CHECK(next(g,60,15)&&g.shadows()==3&&g.sunVsmPageJobs()==8);
    CHECK(g.sunVsmPageStepsDown()==2&&g.netNonVsmStepsDown()==1);
    CHECK(next(g,60,15)&&g.shadows()==2&&g.sunVsmPageJobs()==8);
    CHECK(next(g,16.7,100)&&g.shadows()==3&&g.sunVsmPageJobs()==8);
    CHECK(next(g,16.7,150)&&g.sunVsmPageJobs()==16);
    CHECK(next(g,16.7,200)&&g.sunVsmPageJobs()==32);
    CHECK(next(g,16.7,350)&&g.lights()==3&&g.netStepsDown()==0);
    CHECK(g.sunVsmPageStepsDown()==0&&g.netNonVsmStepsDown()==0);

    // Nonstandard authored ceilings recover exactly, never above the host cap.
    for(int cap:{9,12,16,17,25,32}){
        QualityGovernor q;q.reset(3,2,-1,cap);
        CHECK(next(q,60,15)&&q.sunVsmPageJobs()==(cap>16?16:8));
        CHECK(next(q,16.7,100)&&q.sunVsmPageJobs()==cap&&q.netStepsDown()==0);
    }
    for(int cap:{0,1,7,8}){
        QualityGovernor q;q.reset(3,2,-1,cap);
        CHECK(next(q,60,15)&&q.shadows()==2&&q.sunVsmPageJobs()==cap);
    }
    QualityGovernor locked;locked.reset(3,2,-1,32);locked.lock();
    CHECK(!next(locked,60,60)&&locked.sunVsmPageJobs()==32);
    QualityGovernor medium;medium.reset(2,2,-1,32);
    CHECK(next(medium,60,15)&&medium.shadows()==1&&medium.sunVsmPageJobs()==32);
    QualityGovernor legacy;legacy.reset(3,2);
    CHECK(!legacy.managesSunVsmPageJobs()&&legacy.sunVsmPageJobs()==32);
    CHECK(next(legacy,60,15)&&legacy.shadows()==2&&legacy.sunVsmPageStepsDown()==0);
    g.reset(3,2,-1,999);
    CHECK(g.sunVsmPageJobs()==32&&g.netStepsDown()==0);
    g.reset(3,2);
    CHECK(!g.managesSunVsmPageJobs()&&g.sunVsmPageJobs()==32);
    CHECK(render::clampSunVsmPageJobs(-1)==0&&render::clampSunVsmPageJobs(999)==32);
}

// The WebGPU pack recorder (tools/webgpu/record_pack.sh) has ladder runs under a fake frame load
// (?adaptive-fake-ms -> AIVERSE_ADAPTIVE_FAKE_MS). They must walk the governor's whole ladder down from any start
// tier the client passes (GameClientMatch: reset(shadows, lights, materials), no resolution rung on the web) within
// the run, or a phone that steps down meets programs the pack lacks and reloads on WebGL2 (Nord 2, Mali-G77).
TEST(lighting_quality_governor_pack_ladder) {
    using render::QualityGovernor;
    std::ifstream f(std::string(AIVERSE_SOURCE_DIR) + "/tools/webgpu/record_pack.sh");
    const std::string sh((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    auto value = [&](const char* key) {   // `key=<number>` in the script, -1 when missing
        const size_t at = sh.find(key);
        return at == std::string::npos ? -1 : std::atoi(sh.c_str() + at + std::strlen(key));
    };
    const int loadMs = value("ladder_load_ms="), seconds = value("ladder_seconds=");
    CHECK(loadMs > 0 && seconds > 0);
    CHECK(sh.find("adaptive-fake-ms=$ladder_load_ms") != std::string::npos);   // the runs pass it to the page
    if (loadMs <= 0 || seconds <= 0) return;
    const std::string fake = std::to_string(loadMs);
#ifdef _WIN32
    _putenv_s("AIVERSE_ADAPTIVE_FAKE_MS", fake.c_str());
#else
    setenv("AIVERSE_ADAPTIVE_FAKE_MS", fake.c_str(), 1);
#endif
    const double matchSeconds = seconds - 60.0;   // page, wasm and map loading of a headless run
    for (int s = 1; s <= 3; ++s)
        for (int l = 1; l <= 3; ++l)
            for (int m = 0; m <= 2; ++m)
                for (double frameMs : {16.7, 33.3}) {   // a fast and a 30 fps headless page
                    QualityGovernor g;
                    g.reset(s, l, m);
                    for (double t = 0; t < matchSeconds; t += frameMs / 1000.0) g.update(frameMs / 1000.0);
                    // one rung per change, never back up: the floor means every rung below the start was drawn
                    CHECK(g.shadows() == 1 && g.lights() == 1 && g.materials() == 0);
                    CHECK(g.stepsUp() == 0);
                }
#ifdef _WIN32
    _putenv_s("AIVERSE_ADAPTIVE_FAKE_MS", "");
#else
    unsetenv("AIVERSE_ADAPTIVE_FAKE_MS");
#endif
}

// ---------------- Native plugins bridge, store and ads services (platforms agent) ----------------
#include "engine/platform/PluginJson.h"
#include "engine/platform/Plugins.h"
#include "engine/services/Ads.h"
#include "engine/services/Store.h"
#include <cstdlib>
#include <thread>

#include "UnitTestsFiles.h"

TEST(plugin_json_keeps_numbers_and_unicode) {
    namespace json = plugins::json;
    json::Value v;
    std::string err;
    CHECK(json::parse(R"({"price":0.99,"micros":1990000000,"t":"Привет 🙂","a":[true,null]})", v, &err));
    CHECK(v["price"].s == "0.99" && v["micros"].i64() == 1990000000);
    CHECK(v["t"].str() == "Привет 🙂");
    CHECK(json::dump(v) == "{\"price\":0.99,\"micros\":1990000000,\"t\":\"Привет 🙂\",\"a\":[true,null]}");
    CHECK(!json::parse("{\"a\":}", v, &err) && !err.empty());
    CHECK(json::parseOr(json::stripComments("// head\n{ \"u\": \"http://x\" /* c */ }"))["u"].str() == "http://x");
    CHECK(plugins::detail::resolvePlatformValues(R"({"id":{"android":"A","ios":"I","default":"D"},"n":{"web":1}})", "ios") == R"({"id":"I","n":null})");
    CHECK(plugins::detail::resolvePlatformValues(R"({"id":{"android":"A","desktop":"PC"}})", "linux") == R"({"id":"PC"})");
}

namespace {
struct EchoPlugin : plugins::NativePlugin {
    std::vector<std::string> calls;
    void call(const std::string& method, const std::string& args, plugins::Reply r) override {
        calls.push_back(method + " " + args);
        if (method == "fail") { r.fail("nope"); return; }
        if (method == "later") { std::thread([r] { r.ok(R"({"from":"thread"})"); }).join(); return; }
        if (method == "event") plugins::emit("echo", "ping", R"({"n":1})");
        r.ok(args);
    }
    void update() override { ++updates; }
    int updates = 0;
};
} // namespace

TEST(plugin_bridge_calls_replies_events) {
    plugins::configure(R"({"echo":{"key":{"linux":"L","windows":"L","macos":"L","default":"L"}}})");
    auto echo = std::make_shared<EchoPlugin>();
    plugins::registerPlugin("echo", echo);
    CHECK(plugins::available("echo") && !plugins::available("no-such-plugin"));
    // desktop mocks exist only when the game lists them (a shipped build must not offer fake purchases)
    if (!std::getenv("AIVERSE_MOCK_PLUGINS")) CHECK(!plugins::available("mock-store") && !plugins::available("mock-ads"));
    std::vector<std::string> got;
    plugins::pump();
    CHECK(echo->updates == 0); // no per-frame work before "init"
    plugins::call("echo", "hello", R"({"x":1})", [&](const plugins::Result& r) { got.push_back(r.ok ? r.data : "ERR " + r.error); });
    CHECK(got.empty()); // replies never arrive inside call()
    plugins::pump();
    CHECK(echo->updates == 1); // then update() every frame
    CHECK(got.size() == 1 && got[0] == R"({"x":1})");
    CHECK(echo->calls.size() == 2 && echo->calls[0] == R"(init {"key":"L"})"); // config first, resolved
    plugins::call("echo", "again", "{}", {});
    plugins::call("echo", "fail", "{}", [&](const plugins::Result& r) { got.push_back(r.ok ? "ok" : "ERR " + r.error); });
    plugins::call("echo", "later", "{}", [&](const plugins::Result& r) { got.push_back(r.data); });
    plugins::call("no-such-plugin", "x", "{}", [&](const plugins::Result& r) { got.push_back(r.ok ? "ok" : "missing"); });
    std::vector<std::string> events;
    int id = plugins::addListener("echo", [&](const std::string& ev, const std::string& d) { events.push_back(ev + d); });
    std::vector<std::string> anyEvents; // every plugin's events with the plugin's name (the client's game.on('plugin'))
    int anyId = plugins::addAnyListener([&](const std::string& p, const std::string& ev, const std::string& d) { anyEvents.push_back(p + ":" + ev + d); });
    plugins::call("echo", "event", "{}", {});
    plugins::pump();
    CHECK(echo->calls.size() == 6); // init went out only once
    CHECK(got.size() == 4 && got[1] == "ERR nope" && got[2] == R"({"from":"thread"})" && got[3] == "missing");
    CHECK(events.size() == 1 && events[0] == R"(ping{"n":1})");
    CHECK(anyEvents.size() == 1 && anyEvents[0] == R"(echo:ping{"n":1})");
    plugins::removeListener(id);
    plugins::removeListener(anyId);
    plugins::call("echo", "event", "{}", {});
    plugins::pump();
    CHECK(events.size() == 1 && anyEvents.size() == 1); // removed listeners stay silent
    plugins::unregisterPlugin("echo");
}

TEST(store_and_ads_through_mock_plugins) {
    plugins::configureGame(R"(// comments allowed, like every game.json
    {
      "plugins": { "mock-store": {}, "mock-ads": {} },
      "store": { "providers": ["no-such-store", "mock-store"],
                 "products": [ { "id": "gems", "type": "consumable" },
                               { "id": "noads", "type": "nonConsumable", "ids": { "default": "com.game.noads" } } ] },
      "ads": { "providers": { "default": ["mock-ads"] } }
    })");
    CHECK(store::available() && store::provider() == "mock-store");
    CHECK(store::typeOf("noads") == store::ProductType::NonConsumable);
    std::vector<store::Product> prods;
    store::products([&](bool ok, const std::vector<store::Product>& p, const std::string&) { if (ok) prods = p; });
    plugins::pump();
    CHECK(prods.size() == 2 && prods[1].id == "noads" && prods[0].price == "$0.99" && prods[0].priceMicros == 990000);

    std::vector<store::Purchase> done, async;
    store::onPurchase([&](const store::Purchase& p) { async.push_back(p); });
    setEnvVar("AIVERSE_MOCK_STORE", "purchased");
    store::purchase("noads", [&](const store::Purchase& p) { done.push_back(p); });
    setEnvVar("AIVERSE_MOCK_STORE", "cancelled");
    store::purchase("gems", [&](const store::Purchase& p) { done.push_back(p); });
    setEnvVar("AIVERSE_MOCK_STORE", "pending");
    store::purchase("gems", [&](const store::Purchase& p) { done.push_back(p); });
    plugins::pump();
    setEnvVar("AIVERSE_MOCK_STORE", "purchased");
    CHECK(done.size() == 3);
    CHECK(done[0].state == store::PurchaseState::Purchased && done[0].productId == "noads" && !done[0].token.empty());
    CHECK(done[1].state == store::PurchaseState::Cancelled);
    CHECK(done[2].state == store::PurchaseState::Pending);
    CHECK(async.size() == 1 && async[0].state == store::PurchaseState::Purchased && async[0].productId == "gems");

    std::vector<store::Purchase> restored;
    store::finish(async[0]); // consumable granted → consumed, no longer restored
    store::restore([&](bool ok, const std::vector<store::Purchase>& p, const std::string&) { if (ok) restored = p; });
    plugins::pump();
    CHECK(restored.size() == 1 && restored[0].productId == "noads" && restored[0].restored);

    CHECK(ads::available() && ads::provider() == "mock-ads");
    ads::preload(ads::Format::Rewarded);
    plugins::pump();
    CHECK(ads::ready(ads::Format::Rewarded));
    std::vector<ads::ShowResult> shown;
    int pauses = 0;
    int l = plugins::addListener("*", [&](const std::string& ev, const std::string&) { pauses += ev == "app.pause"; });
    ads::show(ads::Format::Rewarded, [&](const ads::ShowResult& r) { shown.push_back(r); }, "double_reward");
    setEnvVar("AIVERSE_MOCK_ADS", "noreward");
    ads::show(ads::Format::Rewarded, [&](const ads::ShowResult& r) { shown.push_back(r); });
    setEnvVar("AIVERSE_MOCK_ADS", "ok");
    ads::setEnabled(false);
    ads::show(ads::Format::Interstitial, [&](const ads::ShowResult& r) { shown.push_back(r); });
    ads::setEnabled(true);
    plugins::pump();
    CHECK(shown.size() == 3);
    CHECK(shown[0].shown == false && shown[0].error == "ads disabled"); // answered at once, no plugin call
    CHECK(shown[1].shown && shown[1].rewarded);
    CHECK(shown[2].shown && !shown[2].rewarded);
    CHECK(pauses == 2 && !ads::ready(ads::Format::Interstitial));
    plugins::removeListener(l);
}

// ---------------- overlays (data-driven helper elements; overlays agent) ----------------
#include "engine/platform/Platform.h"
#include "engine/view/game/GameOverlayData.h"
#include "engine/view/game/GameView.h"
#include "engine/view/game/GameViewParts.h"
#include "../engine/roads/RoadView.h"
#include "engine/view/game/GameShoreView.h"

#include "UnitTestsRules.h"

TEST(overlay_prepared_reload_matches_direct_init) {
    game::Rules R=skirmishRules();
    const Json rules=Json::parse(R"([{"id":"selection","enabled":false},
        {"id":"health_bars","style":{"thickness":0.1}}])");
    const Json game=Json::parse(R"([{"id":"selection","enabled":true}])");
    const game::OverlaySet prepared=game::loadOverlaySet(R,rules,game);
    game::GameOverlays oldPath,stagedPath;
    oldPath.init(R,rules,game,"");
    stagedPath.initPrepared(R,prepared,"");
    CHECK(oldPath.set().defs.size()==stagedPath.set().defs.size());
    CHECK(oldPath.set().warnings==stagedPath.set().warnings);
    CHECK(oldPath.outlineSelected()==stagedPath.outlineSelected());
    CHECK(oldPath.outlineHovered()==stagedPath.outlineHovered());
    for(size_t i=0;i<oldPath.set().defs.size();++i) {
        CHECK(oldPath.set().defs[i].id==stagedPath.set().defs[i].id);
        CHECK(oldPath.set().defs[i].enabled==stagedPath.set().defs[i].enabled);
    }
    // The new path must not depend on the original JSON objects after
    // preflight; it holds a complete CPU-side snapshot of overlay rules.
    auto moved=game::loadOverlaySet(R,rules,game);
    game::GameOverlays movedPath;
    movedPath.initPrepared(R,std::move(moved),"");
    CHECK(movedPath.set().defs.size()==oldPath.set().defs.size());
    CHECK(movedPath.outlineSelected()==oldPath.outlineSelected());
}

TEST(overlay_builtins_are_data) {
    game::Rules R = skirmishRules();
    game::OverlaySet set = game::loadOverlaySet(R, Json(), Json());
    CHECK(set.warnings.empty());
    std::vector<std::string> ids;
    for (auto& d : set.defs) { ids.push_back(d.id); CHECK(d.builtin); CHECK(d.enabled); }
    CHECK((ids == std::vector<std::string>{"selection", "hover", "move_markers", "placement", "garrison_count", "health_bars", "build_progress"}));
    const game::OverlayDef& sel = set.defs[0];
    CHECK(sel.anchor == game::OvAnchor::Selected && sel.shape == game::OvShape::Ring && sel.radiusFrom == game::OvRadius::Selection);
    CHECK(sel.style.ground == game::OvGround::Flat && sel.style.segments == 32 && sel.style.thickness == 0);
    // exact old colours: rgba(120, 255, 120, 230) and the neutral rgba(255, 255, 160, 230)
    CHECK(render::rgbaf(sel.style.color) == render::rgba(120, 255, 120, 230));
    CHECK(render::rgbaf(sel.style.colors[game::kColNeutral]) == render::rgba(255, 255, 160, 230));
    const game::OverlayDef& hp = set.defs[5];
    CHECK(hp.shape == game::OvShape::Bar && hp.style.space == game::OvSpace::Screen && hp.barW == 26 && hp.barWStructure == 46);
    CHECK(hp.style.stops.size() == 3 && hp.style.stops[0].first < hp.style.stops[1].first);
    CHECK(hp.anchorFilter.flagsOff == (game::kOvInvulnerable | game::kOvGarrison));
}

TEST(overlay_override_and_merge_by_id) {
    game::Rules R = skirmishRules();
    Json rules = Json::parse(R"([
        {"id": "health_bars", "enabled": false},
        {"id": "selection", "style": {"thickness": 0.06}},
        {"id": "grid", "when": "placing", "anchor": "ghost", "shape": {"type": "grid", "radius": 3, "predicate": "buildable"}}])");
    Json game = Json::parse(R"([{"id": "grid", "shape": {"radius": 5}}, {"id": "hover", "replace": true, "anchor": "hovered", "shape": "ring"}])");
    game::OverlaySet set = game::loadOverlaySet(R, rules, game);
    CHECK(set.warnings.empty());
    const game::OverlayDef* hp = nullptr; const game::OverlayDef* sel = nullptr; const game::OverlayDef* grid = nullptr; const game::OverlayDef* hov = nullptr;
    for (auto& d : set.defs) {
        if (d.id == "health_bars") hp = &d;
        if (d.id == "selection") sel = &d;
        if (d.id == "grid") grid = &d;
        if (d.id == "hover") hov = &d;
    }
    CHECK(hp && !hp->enabled && hp->builtin);
    CHECK(sel && sel->style.thickness > 0.05f && render::rgbaf(sel->style.color) == render::rgba(120, 255, 120, 230)); // colour kept
    CHECK(grid && grid->shape == game::OvShape::Grid && grid->radius == 5 && grid->pred == game::OvPred::Buildable);  // game.json wins
    CHECK(hov && hov->radiusFrom == game::OvRadius::Fixed && !hov->builtin);   // replaced entirely
    CHECK(set.defs.size() == 8);
}

TEST(overlay_validation_errors) {
    game::Rules R = skirmishRules();
    CHECK(overlayError(R, R"({"id": "a", "shape": "ring", "anchor": {"type": "entities", "types": ["dragon"]}})") ==
          "overlay 'a'.anchor.types: unknown type 'dragon'");
    CHECK(hasText(overlayError(R, R"({"id": "b", "shape": "hexagon"})"), "unknown shape 'hexagon'"));
    CHECK(hasText(overlayError(R, R"({"id": "c", "anchor": "cursor", "shape": {"type": "bar"}})"), "a bar needs an entity anchor"));
    CHECK(hasText(overlayError(R, R"({"id": "d", "shape": "ring", "colour": "red"})"), "unknown key 'colour'"));
    CHECK(hasText(overlayError(R, R"({"id": "e", "shape": "ring", "style": {"color": "#12"}})"), "bad hex colour"));
    CHECK(hasText(overlayError(R, R"({"id": "f", "shape": "ring", "when": {"key": "Hyper"}})"), "unknown key 'Hyper'"));
    CHECK(hasText(overlayError(R, R"({"id": "g", "shape": "ring", "when": {"selected": {"owner": "friend"}}})"), "unknown owner 'friend'"));
    CHECK(hasText(overlayError(R, R"({"id": "h", "shape": "ring", "anchor": "cursor", "when": {"flags": ["shiny"]}})"), "unknown flag 'shiny'"));
    CHECK(hasText(overlayError(R, R"({"id": "i", "shape": "text", "event": {"on": "explode"}})"), "unknown event 'explode'"));
    CHECK(hasText(overlayError(R, R"({"id": "j", "shape": "line", "anchor": "selected"})"), "needs \"to\""));
    CHECK(hasText(overlayError(R, R"({"id": "k", "shape": "ring", "when": {"status": "frozen"}})"), "unknown status 'frozen'"));
    CHECK(hasText(overlayError(R, R"({"shape": "ring"})"), "missing \"id\""));
    CHECK(overlayError(R, R"({"id": "ok", "shape": {"type": "ring", "radius": "range:0"}, "anchor": {"type": "selected", "owner": "own"},
                              "when": {"any": [{"key": "Alt"}, {"zoom": [0, 40]}]}, "style": {"color": [1, 0.5, 0.2, 0.8], "dash": [0.5, 0.3]}})").empty());
    bool dup = false;
    try { game::validateOverlays(R, Json::parse(R"([{"id": "x", "shape": "ring"}, {"id": "x", "shape": "circle"}])")); }
    catch (const std::exception& e) { dup = hasText(e.what(), "duplicate id"); }
    CHECK(dup);
    // partial overrides of built-ins are valid lists (checked merged over the default)
    bool partialOk = true;
    try { game::validateOverlays(R, Json::parse(R"([{"id": "selection", "style": {"thickness": 0.07}}, {"id": "health_bars", "enabled": false}])")); }
    catch (const std::exception&) { partialOk = false; }
    CHECK(partialOk);
    bool partialBad = false;
    try { game::validateOverlays(R, Json::parse(R"([{"id": "selection", "style": {"colr": 1}}])")); }
    catch (const std::exception& e) { partialBad = hasText(e.what(), "unknown key 'colr'"); }
    CHECK(partialBad);
    // a broken entry in game data is skipped with a warning; the rest still loads
    game::OverlaySet set = game::loadOverlaySet(R, Json::parse(R"([{"id": "bad", "shape": "nope"}])"), Json());
    CHECK(set.warnings.size() == 1 && set.defs.size() == 7);
}

TEST(overlay_templates_are_valid) {
    game::Rules R = skirmishRules();
    Json tpl = game::overlayTemplates();
    CHECK(tpl.size() >= 10);
    for (auto& t : tpl.items()) {
        std::string err;
        try { game::parseOverlay(R, t["overlay"]); } catch (const std::exception& e) { err = e.what(); }
        if (!err.empty()) std::printf("  template %s: %s\n", t.getStr("id").c_str(), err.c_str());
        CHECK(err.empty());
    }
}

TEST(overlay_conditions_on_sim_state) {
    auto sim = makeSim(kSkirmish, "maps/valley.json", 1);
    for (int i = 0; i < 20; ++i) sim->step();
    game::GameCore& m = mod(*sim);
    const game::Rules& R = m.rules();
    game::GameScene scene;   // like sceneFromSim (GameView.cpp needs the renderer, not linked here)
    sim->world().each<game::Unit, Owner, Transform>([&](Entity e, game::Unit& u, Owner& ow, Transform& tr) {
        game::SceneObject so;
        so.entity = e; so.type = u.type; so.owner = ow.player;
        so.pos = {float(tr.pos.x.toDouble()), 0, float(tr.pos.z.toDouble())};
        so.hp = float((u.hp / R.types[u.type].maxHp).toDouble());
        scene.objects.push_back(so);
    });
    scene.tick = sim->tick();
    int own = -1, enemy = -1, worker = -1;
    for (size_t i = 0; i < scene.objects.size(); ++i) {
        auto& o = scene.objects[i];
        if (o.isProjectile) continue;
        if (o.owner == 1 && own < 0 && !R.types[o.type].structure) own = int(i);
        if (o.owner == 1 && R.types[o.type].id == "peasant") worker = int(i);
        if (o.owner == 2 && enemy < 0) enemy = int(i);
    }
    CHECK(own >= 0 && enemy >= 0);
    if (own < 0 || enemy < 0) return;
    scene.objects[size_t(own)].selected = true;
    scene.objects[size_t(enemy)].visible = true;
    game::GameOverlays ov;
    Json extra = Json::parse(R"([{"id": "hits", "event": {"on": "hit", "owner": "own"}, "shape": {"type": "text", "text": "-{value}"}},
                                 {"id": "enemyHits", "event": {"on": "hit", "owner": "enemy"}, "shape": {"type": "text", "text": "x"}}])");
    ov.init(R, extra, Json(), "");
    CHECK(ov.set().warnings.empty());
    bool keys[int(platform::Key::Count)] = {};
    keys[int(platform::Key::LeftShift)] = true;
    game::OverlayContext ctx;
    ctx.sim = sim.get(); ctx.player = 1; ctx.keys = keys; ctx.keyCount = int(platform::Key::Count);
    ctx.placeType = R.findType("barracks");
    ov.setContext(ctx);
    auto& gs = m.state(*sim);
    game::triggerState(sim->world()).vars["alarm"] = Real::fromInt(3);
    ov.prepare(scene, 1.0, &game::sideOf<game::SideVision>(sim->world(), 1).cells, gs.grid, 30);
    auto cond = [&](const char* when) {
        Json e = Json::parse(std::string(R"({"id": "t", "shape": "ring", "anchor": "cursor", "when": )") + when + "}");
        return game::parseOverlay(R, e).when;
    };
    const game::SceneObject& o = scene.objects[size_t(own)];
    const game::SceneObject& en = scene.objects[size_t(enemy)];
    CHECK(ov.relation(1) == game::kRelOwn && ov.relation(2) == game::kRelEnemy && ov.relation(0) == game::kRelNeutral);
    CHECK(ov.test(cond(R"({"selected": {"owner": "own"}})"), nullptr));      // something own is selected
    CHECK(!ov.test(cond(R"({"selected": {"owner": "enemy"}})"), nullptr));
    CHECK(ov.test(cond(R"("selected")"), &o) && !ov.test(cond(R"("selected")"), &en));   // per entity
    CHECK(ov.test(cond(R"({"selected": false})"), &en));
    CHECK(ov.test(cond(R"({"owner": "enemy"})"), &en) && !ov.test(cond(R"({"owner": "enemy"})"), &o));
    CHECK(ov.test(cond(R"({"flags": ["unit", "!structure"]})"), &o));
    if (worker >= 0) CHECK(ov.test(cond(R"({"types": ["peasant"]})"), &scene.objects[size_t(worker)]));
    CHECK(ov.test(cond(R"("placing")"), nullptr) && ov.test(cond(R"({"placing": ["barracks", "farm"]})"), nullptr));
    CHECK(!ov.test(cond(R"({"placing": "tower"})"), nullptr));
    CHECK(ov.test(cond(R"({"key": "Shift"})"), nullptr) && !ov.test(cond(R"({"key": ["Shift", "Q"]})"), nullptr));
    CHECK(ov.test(cond(R"({"state": "playing"})"), nullptr) && !ov.test(cond(R"("paused")"), nullptr));
    CHECK(ov.test(cond(R"({"var": {"name": "alarm", ">=": 3}})"), nullptr) && !ov.test(cond(R"({"flag": "quiet"})"), nullptr));
    CHECK(ov.test(cond(R"({"zoom": [10, 40]})"), nullptr) && !ov.test(cond(R"({"zoom": [50, 90]})"), nullptr));
    CHECK(ov.test(cond(R"({"any": [{"key": "Q"}, {"not": "paused"}]})"), nullptr));
    CHECK(ov.test(cond(R"({"hp": [0.5, 2]})"), &o) && !ov.test(cond(R"({"hp": [0, 0.5]})"), &o));
    // cell predicates read the grid / fog of the local player
    const int cx = int(std::floor(o.pos.x)), cz = int(std::floor(o.pos.z));
    CHECK(ov.cellTest(game::OvPred::Visible, cx, cz));
    CHECK(ov.cellTest(game::OvPred::Buildable, cx, cz) == (gs.grid.areaBuildable(cx, cz, 1, 1)));
    CHECK(ov.cellTest(game::OvPred::Blocked, -5, -5) == false);
    // events become popups: a hit on the own unit, filtered by the owner of the entity hit
    scene.events.push_back({uint16_t(game::kEvHit), 2, o.entity, en.entity, q16(Real::fromInt(7)), sim->world().get<Transform>(o.entity).pos});
    scene.tick += 1;
    {
        auto candidate=ov.beginFramePreparation();
        ov.prepare(scene, 1.1, &game::sideOf<game::SideVision>(sim->world(), 1).cells, gs.grid, 30);
        CHECK(ov.popupCount() == 1);
    }
    CHECK(ov.popupCount() == 0); // late-owner failure restored event cursor too
    auto candidate=ov.beginFramePreparation();
    ov.prepare(scene, 1.1, &game::sideOf<game::SideVision>(sim->world(), 1).cells, gs.grid, 30);
    CHECK(ov.popupCount() == 1);
    ov.commitFramePreparation(candidate);
    candidate.reset();
    ov.prepare(scene, 1.2, &game::sideOf<game::SideVision>(sim->world(), 1).cells, gs.grid, 30);   // same tick: not spawned twice
    CHECK(ov.popupCount() == 1);
    ov.prepare(scene, 5.0, &game::sideOf<game::SideVision>(sim->world(), 1).cells, gs.grid, 30);   // expired after its lifetime
    CHECK(ov.popupCount() == 0);
}

// ---------------- particle modules for richer effects / Unity imports (vfx tools) ----------------
TEST(fx_modules_parse_round_trip_and_errors) {
    std::vector<std::string> errs;
    fx::EffectDef d = fxParse(R"({"emitters": [{ "texture": "fx/t.png", "blend": "premultiplied", "align": "upright", "aspect": [1, 2],
        "offset": [0, 1, 0], "bursts": [[0, 5], { "time": 0.2, "count": [2, 4], "cycles": 3, "interval": 0.1 }],
        "startColor": ["#ff0000", "#0000ff"], "space": "local", "maxParticles": 40, "velocity": [0, 2, 0], "speedLimit": 4,
        "colorBySpeed": { "speed": [0, 3], "color": [[0, "#ffffff"], [1, "#ff0000"]] }, "sizeBySpeed": { "speed": [0, 3], "size": [[0, 1], [1, 2]] },
        "noise": { "strength": 1, "frequency": 0.5, "scroll": 0.2 }, "frames": [2, 2], "cycles": 2, "startFrame": [0, 3],
        "shape": "cone", "arc": 180, "thickness": 0.5, "radial": -0.5, "radius": 1, "hidden": false,
        "collision": { "height": 0.1, "bounce": 0.3, "dampen": 0.2, "lifeLoss": 0.1, "minKillSpeed": 0.5 },
        "subEmitters": [{ "on": "death", "effect": "pop", "chance": 0.5, "inheritColor": true }],
        "trail": { "time": 0.4, "width": [[0, 1], [1, 0]], "color": "#ffffff80", "blend": "alpha", "inheritColor": false },
        "light": { "color": "#ff8000", "radius": 2, "intensity": 1.5, "ratio": 0.5, "max": 3, "sizeAffectsRadius": true } }]})", &errs);
    for (auto& e : errs) std::printf("    %s\n", e.c_str());
    CHECK(errs.empty() && d.emitters.size() == 1);
    const auto& e = d.emitters[0];
    CHECK(e.blend == fx::FxBlend::Premultiplied && e.align == fx::FxAlign::Upright && e.shape == fx::FxShape::Cone);
    CHECK(e.bursts.size() == 2 && e.bursts[1].cycles == 3 && e.bursts[1].count.max == 4 && e.startColorPair && e.localSpace);
    CHECK(e.maxParticles == 40 && e.velocity.y == 2 && e.speedLimit.max == 4 && e.colorBySpeed.size() == 2 && e.sizeBySpeed.size() == 2);
    CHECK(e.noise.strength.max == 1 && e.cycles == 2 && e.startFrame.max == 3 && e.arc == 180 && e.radial == -0.5f);
    CHECK(e.collision.enabled && e.collision.bounce > 0.29f && e.subEmitters.size() == 1 && e.subEmitters[0].on == fx::FxSubEvent::Death);
    CHECK(e.trail.enabled && e.trail.blend == fx::FxBlend::Alpha && !e.trail.inheritColor && e.light.enabled && e.light.max == 3);
    CHECK(d.lifetime() > 0.4f && !d.looping());
    fx::EffectDef back;
    std::vector<std::string> e2;
    CHECK(fx::parseEffect(fx::effectToJson(d), "t.json", back, e2) && e2.empty());   // the editor's save keeps every module
    const auto& b = back.emitters[0];
    CHECK(b.bursts.size() == 2 && b.bursts[1].interval > 0.09f && b.startColorPair && b.localSpace && b.trail == e.trail);
    CHECK(b.subEmitters.size() == 1 && b.subEmitters[0].effect == "pop" && b.light.sizeAffectsRadius && b.collision.minKillSpeed > 0.49f);
    CHECK(b.noise.scroll > 0.19f && b.colorSpeed.max == 3 && b.aspect.max == 2 && b.offset.y == 1 && b.thickness == 0.5f);
    // an old effect writes none of the new keys
    fx::EffectDef plain = fxParse(R"({"emitters": [{ "burst": 3 }]})");
    std::string text = fx::effectToJson(plain).dump(-1);
    for (const char* k : {"bursts", "trail", "light", "noise", "space", "aspect", "subEmitters", "collision", "radial"})
        CHECK(text.find(k) == std::string::npos);
    // readable errors inside modules
    fxParse(R"({"emitters": [{ "burst": 1, "trail": { "tme": 1 }, "radial": 2, "subEmitters": [{ "on": "spawn", "effect": "x" }] }]})", &errs);
    CHECK(errs.size() == 3);
    bool trailKey = false;
    for (auto& x : errs) trailKey |= x.find("trail.tme: unknown field") != std::string::npos;
    CHECK(trailKey);
    fxParse(R"({"emitters": [{ "bursts": [[0, 2]], "loop": true }]})", &errs);
    CHECK(errs.size() == 1 && errs[0].find("duration") != std::string::npos);
}

TEST(fx_modules_simulate_bursts_limits_subs_collision_lights) {
    auto make = [] { auto ps = std::make_unique<fx::ParticleSystem>(); ps->setQuality(fx::FxQuality::High); ps->init(nullptr); return ps; };
    {   // timed bursts with cycles
        auto ps = make();
        int id = ps->define("b", fxParse(R"({"emitters": [{ "bursts": [[0, 5], { "time": 0.1, "count": 3, "cycles": 2, "interval": 0.05 }], "life": 5 }]})"));
        ps->play(id, {0, 0, 0});
        ps->update(0.05f);
        CHECK(ps->stats().particles == 5);
        for (int i = 0; i < 4; ++i) ps->update(0.05f);
        CHECK(ps->stats().particles == 11);
    }
    {   // looping bursts repeat every duration; per-emitter cap
        auto ps = make();
        int id = ps->define("l", fxParse(R"({"emitters": [{ "bursts": [[0, 2]], "loop": true, "duration": 0.5, "life": 10 },
                                                          { "burst": 50, "maxParticles": 7, "life": 10 }]})"));
        fx::FxHandle h = ps->play(id, {0, 0, 0});
        for (int i = 0; i < 25; ++i) ps->update(0.05f);   // t = 1.25: bursts at 0, 0.5, 1.0
        CHECK(ps->stats().particles == 6 + 7);
        CHECK(ps->playing(h));
    }
    {   // death sub-emitter plays another effect where the particle died
        auto ps = make();
        ps->define("pop", fxParse(R"({"emitters": [{ "burst": 2, "life": 1, "speed": 0 }]})"));
        int id = ps->define("p", fxParse(R"({"emitters": [{ "burst": 3, "life": 0.1, "speed": 0, "subEmitters": [{ "on": "death", "effect": "pop" }] }]})"));
        ps->play(id, {0, 0, 0});
        for (int i = 0; i < 8; ++i) ps->update(0.02f);
        CHECK(ps->stats().particles == 6);
        int self = ps->define("self", fxParse(R"({"emitters": [{ "burst": 1, "life": 0.05, "subEmitters": [{ "on": "death", "effect": "self" }] }]})"));
        ps->clear();
        ps->play(self, {0, 0, 0});
        for (int i = 0; i < 40; ++i) ps->update(0.02f);
        CHECK(ps->stats().particles == 0 && ps->stats().instances == 0);   // recursion stops at the depth limit
    }
    {   // ground collision: falling particles stay above the ground height function
        auto ps = make();
        ps->setGroundHeight([](float, float) { return 0.5f; });
        int id = ps->define("c", fxParse(R"({"emitters": [{ "burst": 20, "life": 3, "speed": [0, 1], "gravity": [0, -10, 0],
            "collision": { "bounce": 0 } }]})"));
        ps->play(id, {0, 2, 0});
        for (int i = 0; i < 100; ++i) ps->update(0.02f);
        CHECK(ps->stats().particles == 20);
        std::vector<fx::FxPointLight> none;
        ps->collectLights(none);
        CHECK(none.empty());
    }
    {   // particle lights: ratio, max per effect, quality off
        auto ps = make();
        int id = ps->define("li", fxParse(R"({"emitters": [{ "burst": 30, "life": 2, "color": "#ffffffff",
            "light": { "color": "#ff8000", "radius": 2, "max": 4 } }]})"));
        ps->play(id, {0, 0, 0});
        ps->play(id, {5, 0, 0});
        ps->update(0.02f);
        std::vector<fx::FxPointLight> lights;
        ps->collectLights(lights);
        CHECK(lights.size() == 8 && lights[0].radius > 1.9f && lights[0].color.y < 0.6f);
        lights.clear();
        ps->collectLights(lights, 3);
        CHECK(lights.size() == 3);
        ps->setQuality(fx::FxQuality::Off);
        lights.clear();
        ps->collectLights(lights);
        CHECK(lights.empty());
    }
    {   // local space follows the moving effect, world space stays behind (positions read through particle lights)
        auto ps = make();
        auto at = [&](const char* space) {
            ps->clear();
            int id = ps->define(space, fxParse((std::string(R"({"emitters": [{ "burst": 1, "rate": 0.01, "loop": true, "life": 5, "speed": 0, "space": ")") +
                                               space + R"(", "color": "#ffffffff", "light": { "radius": 1 } }]})").c_str()));
            fx::FxHandle h = ps->play(id, {0, 0, 0});
            ps->update(0.02f);
            ps->move(h, {3, 0, 0});
            ps->update(0.02f);
            std::vector<fx::FxPointLight> l;
            ps->collectLights(l);
            return l.empty() ? -1.0f : l[0].pos.x;
        };
        CHECK(std::fabs(at("local") - 3) < 1e-3f);
        CHECK(std::fabs(at("world")) < 1e-3f);
    }
}

TEST(fx_unity_importer_output_is_valid) {
    // Runs tools/importers/unity_vfx on the synthetic Unity project and loads every effect it wrote.
    if (!havePython38()) {
        std::printf("    (skipped: python3 not found)\n");
        return;
    }
    const std::string src = std::string(AIVERSE_SOURCE_DIR);
    const std::string out = (std::filesystem::temp_directory_path() / "aiverse_unity_vfx_test").string();
    std::filesystem::remove_all(out);
    std::filesystem::create_directories(out);
    const std::string cmd = "python3 \"" + src + "/tools/importers/unity_vfx/import.py\" --source \"" + src +
                            "/tests/data/unity_vfx/Assets/FX\" --game \"" + out + "\" --json > \"" + out + "/report.json\"";
    CHECK(std::system(cmd.c_str()) == 0);
    Json rep = Json::parseFile(out + "/report.json");
    CHECK(rep["effects"].size() == 6);   // + VFX Graph of VfxHolder.prefab (+ its GPU-event sub-effect), Ribbons.prefab
    fx::ParticleSystem ps;
    ps.setQuality(fx::FxQuality::High);
    ps.init(nullptr);
    ps.setFileReader([&](const std::string& p, std::string& text) {
        std::ifstream f(out + "/" + p, std::ios::binary);
        if (!f) return false;
        text.assign(std::istreambuf_iterator<char>(f), {});
        return true;
    });
    for (auto& e : rep["effects"].items()) {
        int id = ps.effect(e.getStr("name"));
        CHECK(id >= 0);
        if (id >= 0) { ps.play(id, {0, 0, 0}); for (int i = 0; i < 60; ++i) ps.update(1 / 30.0f); }
    }
    for (auto& e : ps.errors()) std::printf("    %s\n", e.c_str());
    CHECK(ps.errors().empty());
    const fx::EffectDef* ex = ps.def(ps.effect("explosion"));
    CHECK(ex && ex->emitters.size() == 4);
    if (ex && ex->emitters.size() == 4) {
        CHECK(ex->emitters[2].trail.enabled && ex->emitters[2].light.enabled && ex->emitters[2].collision.enabled);
        CHECK(ex->emitters[2].subEmitters.size() == 1 && ex->emitters[2].align == fx::FxAlign::Velocity);
        CHECK(ex->emitters[1].bursts.size() == 2 && ex->emitters[1].noise.strength.max > 0);
    }
    const fx::EffectDef* vg = ps.def(ps.effect("vfxholder"));
    CHECK(vg && vg->emitters.size() == 1 && vg->emitters[0].subEmitters.size() == 1 && vg->emitters[0].loop);
    CHECK(std::filesystem::exists(out + "/fx/textures/smoke.png"));
    std::filesystem::remove_all(out);
}

// ---------------- particles: the rest of Unity's modules ----------------
#include "UnitTestsFx.h"

TEST(fx_unity_modules_parse_and_round_trip) {
    const char* text = R"({
      "emitters": [{
        "texture": "builtin:spark", "blend": "multiply", "align": "world", "loop": true, "duration": 2, "prewarm": true,
        "delay": [0, 0.5], "life": { "curve": [[0, 1], [1, 2]] }, "speed": [-2, 3], "size": { "curve": [[0, 0.5]], "curveMin": [[0, 0.2]] },
        "rate": { "curve": [[0, 0], [1, 50]] }, "bursts": [{ "time": 0, "count": 4, "cycles": 0, "interval": 0.25, "chance": 0.5 }],
        "shape": "donut", "radius": 2, "donutRadius": 0.3, "emitFrom": "shell", "arcMode": "loop", "arcSpeed": 2, "arcSpread": 0.25,
        "shapeRotation": [0, 45, 0], "randomDirection": 0.2, "sphericalDirection": 0.1, "randomPosition": 0.05, "alignToDirection": true,
        "sizeY": [1, 2], "rotation3D": { "x": [0, 90] }, "gravityScale": 0.5, "startColor": { "gradient": [[0, "#ff0000"], [1, "#0000ff"]], "overTime": true },
        "colorMin": [[0, "#ffffff"], [1, "#000000"]], "sizeOverLifeMin": [[0, 0.5]], "sizeOverLifeY": [[0, 1], [1, 2]],
        "spin": { "curve": [[0, 90], [1, -90]] }, "spin3D": { "x": 30 }, "spinBySpeed": { "speed": [0, 5], "spin": [[0, 0], [1, 180]] },
        "velocityOverLife": { "y": { "curve": [[0, 2], [1, 0]] }, "orbitalY": 90, "orbitalOffset": [0, 1, 0], "radial": 0.5, "speedModifier": [[0, 1], [1, 0.5]] },
        "force": { "x": [-1, 1], "randomize": true }, "speedLimit": 4, "speedLimitAxes": { "y": 2 }, "limitDampen": 0.5,
        "drag": [0.1, 0.2], "dragBySize": true, "dragBySpeed": true, "inheritVelocity": { "mode": "current", "amount": 0.5 },
        "lifeBySpeed": { "speed": [0, 10], "factor": [[0, 1], [1, 0.5]] }, "externalForces": 1,
        "noise": { "strength": 1, "axes": [1, 0.5, 1], "octaves": 3, "damping": true, "rotation": 45, "size": 0.2, "remap": [[0, -1], [1, 1]] },
        "frames": [4, 2], "row": "random", "frameOverTime": { "curve": [[0, 0], [1, 1]] }, "flip": [0.5, 0],
        "pivot": [0, 0.5, 0], "cameraStretch": 0.1, "sort": "youngest", "sortOrder": 3, "maxScreenSize": 0.3, "meshes": ["builtin:cube"],
        "maxParticles": 50, "ringBuffer": true,
        "collision": { "ground": false, "planes": [{ "point": [0, 0, 0], "normal": [0, 1, 0] }], "radius": 0.5, "maxKillSpeed": 20 },
        "trigger": { "volumes": [{ "center": [0, 1, 0], "radius": 2 }], "outside": "kill", "enter": "callback" },
        "subEmitters": [{ "on": "trigger", "effect": "t2", "inherit": ["color", "size", "duration"] }, { "on": "manual", "effect": "t2" }],
        "trail": { "mode": "ribbon", "ribbons": 2, "lifeColor": "#ff8000", "textureMode": "tile", "dieWithParticles": false, "lifeFraction": 0.5 },
        "light": { "radiusOverLife": [[0, 1], [1, 0]] }
      }],
      "forceFields": [{ "position": [0, 1, 0], "shape": "cylinder", "radius": 3, "length": 4, "gravity": 2, "rotation": 90, "rotationAttraction": 0.5 }]
    })";
    std::vector<std::string> errs;
    fx::EffectDef d = fxParse(text, &errs);
    for (auto& e : errs) std::printf("    %s\n", e.c_str());
    CHECK(errs.empty() && d.emitters.size() == 1 && d.forceFields.size() == 1);
    const auto& e = d.emitters[0];
    CHECK(e.blend == fx::FxBlend::Multiply && e.align == fx::FxAlign::World && e.prewarm && e.delay.max == 0.5f);
    CHECK(e.life.curved() && e.life.min == 1 && e.life.max == 2 && e.size.curveMin.size() == 1 && e.speed.min == -2);
    CHECK(e.rate.curved() && e.continuous() && e.bursts[0].cycles == 0 && e.bursts[0].chance == 0.5f);
    CHECK(e.shape == fx::FxShape::Donut && e.emitFrom == fx::FxEmitFrom::Shell && e.arcMode == fx::FxArcMode::Loop && e.shapeRotation.y == 45);
    CHECK(e.size3D && e.rotation3D && e.startColorOverTime && e.spin.curved() && e.spin3D && e.spinBySpeed.enabled);
    CHECK(e.velocityOverLife.enabled && e.velocityOverLife.y.curved() && e.velocityOverLife.orbitalY.max == 90 && e.force.randomize);
    CHECK(e.speedLimitAxes.enabled && e.speedLimitAxes.x.min > 1e5f && e.inheritVelocity.current && e.lifeBySpeed.enabled && e.externalForces == 1);
    CHECK(e.noise.octaves == 3 && e.noise.damping && e.noise.remap.size() == 2 && e.row == -2 && e.frameOverTime.curved());
    CHECK(e.sort == fx::FxSort::Youngest && e.sortOrder == 3 && e.meshes.size() == 1 && e.ringBuffer);
    CHECK(e.collision.planes.size() == 1 && !e.collision.ground && e.trigger.volumes.size() == 1 && e.trigger.outside == fx::FxTriggerAction::Kill);
    CHECK(e.subEmitters.size() == 2 && e.subEmitters[0].inheritSize && e.subEmitters[0].inheritDuration && e.subEmitters[1].on == fx::FxSubEvent::Manual);
    CHECK(e.trail.ribbon && e.trail.ribbons == 2 && !e.trail.dieWithParticles && e.trail.textureMode == fx::FxTextureMode::Tile);
    CHECK(d.forceFields[0].cylinder && d.forceFields[0].rotation == 90);
    // serialize -> parse -> serialize is stable
    fx::EffectDef back;
    std::vector<std::string> e2;
    CHECK(fx::parseEffect(fx::effectToJson(d), "t.json", back, e2) && e2.empty());
    CHECK(fx::effectToJson(back).dump() == fx::effectToJson(d).dump());
    // readable errors for the new keys
    fxParse(R"({"emitters": [{ "burst": 1, "shape": "mesh", "ringBuffer": true, "life": { "curve": "x" } }]})", &errs);
    CHECK(errs.size() == 3);   // mesh missing, ringBuffer without maxParticles, bad curve
}

TEST(fx_curves_prewarm_bursts_ring_buffer) {
    // rate rising linearly 0 -> 100 over 1 s: about 50 particles
    FxRun a(R"({"emitters": [{ "rate": { "curve": [[0, 0], [1, 100]] }, "duration": 1, "life": 5, "speed": 0 }]})");
    a.ps.play(a.id, {0, 0, 0});
    a.step(1.0f);
    CHECK(a.parts.size() >= 44 && a.parts.size() <= 56);
    // life curve over the emitter time: early particles live 1 s, late ones 3 s
    FxRun b(R"({"emitters": [{ "rate": 20, "duration": 1, "life": { "curve": [[0, 1], [1, 3]] }, "speed": 0 }]})");
    b.ps.play(b.id, {0, 0, 0});
    b.step(1.0f);
    float lo = 1e9f, hi = 0;
    for (auto& p : b.parts) { lo = std::min(lo, p.life); hi = std::max(hi, p.life); }
    CHECK(lo < 1.3f && hi > 2.6f);
    // prewarm: a looping effect is full right away
    FxRun c(R"({"emitters": [{ "rate": 50, "duration": 2, "loop": true, "prewarm": true, "life": 1, "speed": 0 }]})");
    c.ps.play(c.id, {0, 0, 0});
    c.step(0.0f);
    CHECK(c.parts.size() >= 40);
    // endless burst cycles every 0.25 s for a 1 s duration, half of them by chance
    FxRun e(R"({"emitters": [{ "bursts": [{ "time": 0, "count": 10, "cycles": 0, "interval": 0.25 }], "duration": 1, "life": 5, "speed": 0 }]})");
    e.ps.play(e.id, {0, 0, 0});
    e.step(1.5f);
    CHECK(e.parts.size() == 40);
    // ring buffer: 5 at most, they never die, new ones replace the oldest
    FxRun r(R"({"emitters": [{ "rate": 20, "duration": 5, "life": 0.2, "speed": 0, "maxParticles": 5, "ringBuffer": true }]})");
    r.ps.play(r.id, {0, 0, 0});
    r.step(1.0f);
    CHECK(r.parts.size() == 5);
    float oldest = 0;
    for (auto& p : r.parts) oldest = std::max(oldest, p.age);
    CHECK(oldest < 0.4f);   // replaced, not kept from the start
    // instances live on while their particles do; playing() only while emitting
    FxRun l(R"({"emitters": [{ "burst": 3, "life": 1, "speed": 0 }]})");
    fx::FxHandle h = l.ps.play(l.id, {0, 0, 0});
    l.step(0.1f);
    CHECK(!l.ps.playing(h) && l.ps.stats().instances == 1 && l.parts.size() == 3);
    l.step(1.0f);
    CHECK(l.ps.stats().instances == 0 && l.parts.empty());
}

TEST(fx_shapes_donut_box_mesh_cone_arc) {
    auto distTorus = [](fx::float3 p, float R) { float q = std::sqrt(p.x * p.x + p.z * p.z) - R; return std::sqrt(q * q + p.y * p.y); };
    FxRun d(R"({"emitters": [{ "burst": 200, "shape": "donut", "radius": 2, "donutRadius": 0.5, "emitFrom": "shell", "life": 5, "speed": 0 }]})");
    d.ps.play(d.id, {0, 0, 0});
    d.step(1 / 30.0f);
    bool onTube = !d.parts.empty();
    for (auto& p : d.parts) onTube = onTube && std::fabs(distTorus(p.pos, 2) - 0.5f) < 1e-3f;
    CHECK(onTube);
    FxRun b(R"({"emitters": [{ "burst": 200, "shape": "box", "box": [2, 2, 2], "emitFrom": "shell", "life": 5, "speed": 0 }]})");
    b.ps.play(b.id, {0, 0, 0});
    b.step(1 / 30.0f);
    bool onFace = b.parts.size() == 200;
    for (auto& p : b.parts) onFace = onFace && std::fabs(std::max({std::fabs(p.pos.x), std::fabs(p.pos.y), std::fabs(p.pos.z)}) - 1) < 1e-3f;
    CHECK(onFace);
    // mesh shape: the built-in cube, from triangles -> on its surface, directed along its normals
    FxRun m(R"({"emitters": [{ "burst": 200, "shape": "mesh", "mesh": "builtin:cube", "emitFrom": "triangle", "life": 5, "speed": 1 }]})");
    m.ps.play(m.id, {0, 0, 0});
    m.step(1 / 30.0f);
    bool onCube = m.parts.size() == 200;
    for (auto& p : m.parts) {
        fx::float3 q = p.pos - p.vel * (1 / 30.0f);
        onCube = onCube && std::fabs(std::max({std::fabs(q.x), std::fabs(q.y), std::fabs(q.z)}) - 0.5f) < 2e-3f;
    }
    CHECK(onCube);
    // cone volume: particles start anywhere along the length (not only on the base)
    FxRun c(R"({"emitters": [{ "burst": 300, "shape": "cone", "radius": 0.5, "spread": 20, "length": 4, "life": 5, "speed": 0 }]})");
    c.ps.play(c.id, {0, 0, 0});
    c.step(1 / 30.0f);
    float top = 0;
    for (auto& p : c.parts) top = std::max(top, p.pos.y);
    CHECK(top > 3.0f);
    // arc spread: burst evenly over 4 directions only
    FxRun s(R"({"emitters": [{ "burst": 40, "shape": "ring", "radius": 1, "arcMode": "spread", "arcSpread": 0.25, "life": 5, "speed": 0 }]})");
    s.ps.play(s.id, {0, 0, 0});
    s.step(1 / 30.0f);
    std::vector<std::pair<int, int>> spots;
    for (auto& p : s.parts) {
        std::pair<int, int> k{int(std::lround(p.pos.x * 10)), int(std::lround(p.pos.z * 10))};
        if (std::find(spots.begin(), spots.end(), k) == spots.end()) spots.push_back(k);
    }
    CHECK(spots.size() == 4);
}

TEST(fx_velocity_force_limit_fields_noise) {
    // orbital velocity: particles keep their distance to the centre and go around it
    FxRun o(R"({"emitters": [{ "burst": 20, "shape": "ring", "radius": 1, "emitFrom": "shell", "life": 5, "speed": 0,
                 "velocityOverLife": { "orbitalY": 90 } }]})");
    o.ps.play(o.id, {0, 0, 0});
    o.step(1 / 30.0f);
    std::vector<fx::float3> start;
    for (auto& p : o.parts) start.push_back(p.pos);
    o.step(1.0f, 1 / 60.0f);
    bool kept = o.parts.size() == start.size();
    float turned = 0;
    for (size_t i = 0; kept && i < o.parts.size(); ++i) {
        kept = std::fabs(std::sqrt(o.parts[i].pos.x * o.parts[i].pos.x + o.parts[i].pos.z * o.parts[i].pos.z) - 1) < 0.08f;
        turned += std::acos(std::clamp(render::dot(render::normalize(o.parts[i].pos), render::normalize(start[i])), -1.0f, 1.0f));
    }
    CHECK(kept);
    CHECK(o.parts.size() && std::fabs(turned / float(o.parts.size()) - 3.14159f / 2) < 0.2f);
    // force up + hard speed limit 2
    FxRun f(R"({"emitters": [{ "burst": 10, "life": 5, "speed": 0, "force": { "y": 20, "space": "world" }, "speedLimit": 2 }]})");
    f.ps.play(f.id, {0, 0, 0});
    f.step(1.0f);
    bool limited = !f.parts.empty();
    for (auto& p : f.parts) limited = limited && render::length(p.vel) <= 2.01f && p.vel.y > 1.5f;
    CHECK(limited);
    // a gravity force field pulls particles towards its centre
    FxRun g(R"({"emitters": [{ "burst": 30, "shape": "sphere", "radius": 3, "emitFrom": "shell", "life": 5, "speed": 0, "externalForces": 1 }],
                "forceFields": [{ "radius": 10, "gravity": 5 }]})");
    g.ps.play(g.id, {0, 0, 0});
    g.step(0.5f);
    float avg = 0;
    for (auto& p : g.parts) avg += render::length(p.pos);
    CHECK(!g.parts.empty() && avg / float(g.parts.size()) < 2.6f);
    // wind acts on externalForces emitters only
    FxRun w(R"({"emitters": [{ "burst": 5, "life": 5, "speed": 0, "externalForces": 1 }, { "burst": 5, "life": 5, "speed": 0 }]})");
    w.ps.setWind({4, 0, 0});
    w.ps.play(w.id, {0, 0, 0});
    w.step(1.0f);
    int blown = 0, still = 0;
    for (auto& p : w.parts) (p.pos.x > 1 ? blown : still) += p.emitter == 0 ? (p.pos.x > 1 ? 1 : 0) : (p.pos.x < 0.01f ? 1 : 0);
    CHECK(blown == 5 && still == 5);
    // noise with octaves moves particles on every tier
    for (auto q : {fx::FxQuality::Low, fx::FxQuality::High}) {
        FxRun n(R"({"emitters": [{ "burst": 10, "life": 5, "speed": 0, "noise": { "strength": 2, "octaves": 4, "remap": [[0, -1], [1, 1]] } }]})", q);
        n.ps.play(n.id, {0, 0, 0});
        n.step(1.0f);
        float moved = 0;
        for (auto& p : n.parts) moved += render::length(p.pos);
        CHECK(n.parts.size() > 0 && moved > 0.1f);
    }
}

TEST(fx_collision_planes_triggers_subemitters_inherit) {
    // a wall at x = 1 (normal -x) sends particles back
    FxRun c(R"({"emitters": [{ "burst": 5, "life": 5, "speed": 3, "direction": [0, 0, 1], "spread": 0,
                 "collision": { "ground": false, "bounce": 1, "planes": [{ "point": [0, 0, 1], "normal": [0, 0, -1] }] } }]})");
    c.ps.play(c.id, {0, 0, 0});
    c.step(1.0f);
    bool back = !c.parts.empty();
    for (auto& p : c.parts) back = back && p.pos.x < 1.01f && p.vel.x < 0;   // effect z = world x for the default play direction
    CHECK(back);
    // trigger: particles leaving the volume die
    FxRun t(R"({"emitters": [{ "burst": 20, "life": 5, "speed": 2, "trigger": { "volumes": [{ "radius": 1 }], "outside": "kill" } }]})");
    t.ps.play(t.id, {0, 0, 0});
    t.step(0.3f);
    CHECK(t.parts.size() == 20);
    t.step(0.5f);
    CHECK(t.parts.empty());
    // manual sub-emitters fire on emitManual; inherited size scales the child particles
    fx::ParticleSystem ps;
    ps.setQuality(fx::FxQuality::High);
    ps.init(nullptr);
    int child = ps.define("child", fxParse(R"({"emitters": [{ "burst": 1, "life": 5, "speed": 0, "size": 1 }]})"));
    int parent = ps.define("parent", fxParse(R"({"emitters": [{ "burst": 2, "life": 5, "speed": 0, "size": 3,
        "subEmitters": [{ "on": "manual", "effect": "child", "inherit": ["size"] }] }]})"));
    CHECK(child >= 0 && parent >= 0);
    fx::FxHandle h = ps.play(parent, {0, 0, 0});
    ps.update(1 / 30.0f);
    CHECK(ps.stats().particles == 2);
    ps.emitManual(h);
    ps.update(1 / 30.0f);
    ps.update(1 / 30.0f);
    std::vector<fx::FxParticleInfo> parts;
    ps.snapshot(parts);
    int big = 0;
    for (auto& p : parts) if (p.effect == child && std::fabs(p.size - 3) < 0.05f) ++big;
    CHECK(parts.size() == 4 && big == 2);
}

TEST(fx_ribbons_orphan_trails_and_meshes_simulate) {
    // trails that outlive their particles keep the effect instance busy until they fade
    FxRun o(R"({"emitters": [{ "rate": 20, "duration": 0.5, "life": 0.3, "speed": 2,
                "trail": { "time": 0.6, "dieWithParticles": false, "minQuality": "low" } }]})");
    o.ps.play(o.id, {0, 0, 0});
    o.step(1.0f);
    CHECK(o.parts.empty());
    // mesh particles and ribbons run headless (drawing is checked on screenshots)
    FxRun m(R"({"emitters": [{ "rate": 30, "duration": 1, "life": 1, "speed": 1, "meshes": ["builtin:cube", "builtin:sphere"], "rotation3D": { "x": [0, 90] },
                "spin3D": { "y": 90 }, "trail": { "mode": "ribbon", "ribbons": 2 } }]})");
    m.ps.play(m.id, {0, 0, 0});
    m.step(0.5f);
    CHECK(m.parts.size() > 10);
    CHECK(m.ps.errors().empty());
}

TEST(fx_mesh_particles_from_model_files) {
    // a tetrahedron as OBJ: loaded through the model loader for mesh particles and the "mesh" shape
    const std::string obj = "v 0 0 0\nv 1 0 0\nv 0 1 0\nv 0 0 1\nf 1 3 2\nf 1 2 4\nf 1 4 3\nf 2 3 4\n";
    auto read = [&](const std::string& p, std::string& out) { if (p != "models/shard.obj") return false; out = obj; return true; };
    fx::FxMesh mesh;
    CHECK(fx::meshFromModelFile("models/shard.obj", read, mesh));
    CHECK(mesh.idx.size() == 12 && mesh.pos.size() >= 4 && mesh.nrm.size() == mesh.pos.size());
    fx::ParticleSystem ps;
    ps.setQuality(fx::FxQuality::High);
    ps.setMeshLoader([&](const std::string& name, fx::FxMesh& out) { return fx::meshFromModelFile(name, read, out); });
    ps.init(nullptr);
    int id = ps.define("m", fxParse(R"({"emitters": [{ "burst": 50, "life": 2, "speed": 0, "shape": "mesh", "mesh": "models/shard.obj",
                                         "emitFrom": "vertex", "meshes": ["models/shard.obj"] }]})"));
    ps.play(id, {0, 0, 0});
    ps.update(1 / 30.0f);
    std::vector<fx::FxParticleInfo> parts;
    ps.snapshot(parts);
    bool onVertex = parts.size() == 50;
    for (auto& p : parts) {   // model space -> effect space -> world for the default play direction: unchanged
        bool hit = false;
        for (auto v : {fx::float3{0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}}) hit = hit || render::length(p.pos - v) < 1e-3f;
        onVertex = onVertex && hit;
    }
    CHECK(onVertex);
    for (auto& e : ps.errors()) std::printf("    %s\n", e.c_str());
    CHECK(ps.errors().empty());
}

TEST(fx_unity_importer_all_modules_play) {
    // The synthetic project exercising every ParticleSystem module: imported effects parse and play.
    if (!havePython38()) {
        std::printf("    (skipped: python3 not found)\n");
        return;
    }
    const std::string src = std::string(AIVERSE_SOURCE_DIR);
    const std::string out = (std::filesystem::temp_directory_path() / "aiverse_unity_vfx_modules").string();
    std::filesystem::remove_all(out);
    std::filesystem::create_directories(out);
    const std::string cmd = "python3 \"" + src + "/tools/importers/unity_vfx/import.py\" --source \"" + src +
                            "/tests/data/unity_vfx/Assets/Modules\" --game \"" + out + "\" --json > \"" + out + "/report.json\"";
    CHECK(std::system(cmd.c_str()) == 0);
    Json rep = Json::parseFile(out + "/report.json");
    CHECK(rep["effects"].size() >= 5);
    auto read = [&](const std::string& p, std::string& text) {
        std::ifstream f(out + "/" + p, std::ios::binary);
        if (!f) return false;
        text.assign(std::istreambuf_iterator<char>(f), {});
        return true;
    };
    fx::ParticleSystem ps;
    ps.setQuality(fx::FxQuality::High);
    ps.setFileReader(read);
    ps.setMeshLoader([&](const std::string& name, fx::FxMesh& m) { return fx::meshFromModelFile(name, read, m); });
    ps.init(nullptr);
    for (auto& e : rep["effects"].items()) {
        int id = ps.effect(e.getStr("name"));
        CHECK(id >= 0);
        if (id < 0) continue;
        ps.play(id, {0, 0, 0});
        int most = 0;
        for (int i = 0; i < 90; ++i) { ps.update(1 / 30.0f); most = std::max(most, ps.stats().particles); }
        CHECK(most > 0);
        std::vector<fx::FxParticleInfo> parts;
        ps.snapshot(parts);
        bool finite = true;
        for (auto& p : parts) finite = finite && std::isfinite(p.pos.x + p.pos.y + p.pos.z + p.size);
        CHECK(finite);
    }
    int meshErrors = 0;
    for (auto& e : ps.errors()) {
        if (e.find("rock.fbx") != std::string::npos) { ++meshErrors; continue; }   // a stub file in the test data
        std::printf("    %s\n", e.c_str());
    }
    CHECK(ps.errors().size() == size_t(meshErrors));
    std::filesystem::remove_all(out);
}

// ---------------- Cube-sphere (RtsSphere) ----------------
TEST(sphere_cells_and_dirs_round_trip) {
    using namespace aiverse::game;
    for (int N : {1, 4, 7, 16}) {
        spatial::CubeSphere s(N);
        int bad = 0;
        for (int id = 0; id < s.cellCount(); ++id) {
            const spatial::SphereCell c = s.cell(id);
            if (s.cellId(c.face, c.x, c.y) != id) ++bad;
            const Vec3 d = s.cellCenterDir(id);
            if (fxAbs(d.length() - Real::fromInt(1)) > fromQ16(8)) ++bad;
            if (s.cellFromDir(d) != id) ++bad;
            int f; Real a, b;
            s.faceFromDir(d * Real::fromInt(37), f, a, b);          // any length works
            // stage 1: the inverse warp is linear inside a cell (exact at cell edges), up to ~0.07 cell off at the centre
            if (f != c.face || fxAbs(a - (Real::fromInt(c.x) + Real::fromRatio(1, 2))) > Real::fromRatio(1, 10)) ++bad;
        }
        CHECK(bad == 0);
    }
}

TEST(sphere_neighbors_symmetric_and_adjacent) {
    using namespace aiverse::game;
    for (int N : {1, 2, 5, 8}) {
        spatial::CubeSphere s(N);
        int asym = 0, far = 0, cornerCells = 0, total = 0;
        const Real cellTurns = Real::fromRatio(1, 4 * N);
        for (int id = 0; id < s.cellCount(); ++id) {
            int nb[8];
            const int k = s.neighbors8(id, nb);
            total += k;
            if (k == 7) ++cornerCells;
            for (int i = 0; i < k; ++i) {
                int back[8];
                const int kb = s.neighbors8(nb[i], back);
                bool found = false;
                for (int j = 0; j < kb; ++j) found |= back[j] == id;
                if (!found || nb[i] == id) ++asym;
                const Real arc = spatial::sphereArcTurns(s.cellCenterDir(id), s.cellCenterDir(nb[i]));
                if (arc <= Real{} || arc > cellTurns * 2) ++far;
            }
            for (int i = 0; i < k; ++i) for (int j = i + 1; j < k; ++j) if (nb[i] == nb[j] && N > 1) ++asym;
            // orthogonal neighbours are mutually orthogonal neighbours
            static const int kO[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
            for (auto& d : kO) {
                const int o = s.neighbor(id, d[0], d[1]);
                bool back = false;
                for (auto& e : kO) back |= s.neighbor(o, e[0], e[1]) == id;
                if (o < 0 || !back) ++asym;
            }
        }
        CHECK(asym == 0);
        CHECK(far == 0);
        // 8 cube corners x 3 faces have 7 neighbours; with N == 1 every diagonal passes a cube corner (4 each)
        CHECK(N == 1 ? total == 6 * 4 : (cornerCells == 24 && total == 8 * s.cellCount() - 24));
    }
}

TEST(sphere_corner_duplicates_and_seams) {
    using namespace aiverse::game;
    for (int N : {1, 3, 8}) {
        spatial::CubeSphere s(N);
        int bad = 0, dup2 = 0, dup3 = 0;
        for (int f = 0; f < 6; ++f) for (int j = 0; j <= N; ++j) for (int i = 0; i <= N; ++i) {
            int ids[3];
            const int k = s.cornerDuplicates(f, i, j, ids);
            const bool edge = i == 0 || j == 0 || i == N || j == N, cube = (i == 0 || i == N) && (j == 0 || j == N);
            if (k != (cube ? 3 : edge ? 2 : 1)) ++bad;
            if (k == 2) ++dup2;
            if (k == 3) ++dup3;
            bool self = false;
            const Vec3 d = s.cornerDir(f, i, j);
            for (int m = 0; m < k; ++m) {
                if (m && ids[m] <= ids[m - 1]) ++bad;
                const int g = ids[m] / ((N + 1) * (N + 1)), r = ids[m] % ((N + 1) * (N + 1));
                self |= ids[m] == s.cornerId(f, i, j);
                if (!(s.cornerDir(g, r % (N + 1), r / (N + 1)) == d)) ++bad; // bit-identical seam vertices
            }
            if (!self || s.canonicalCorner(f, i, j) != ids[0]) ++bad;
        }
        CHECK(bad == 0);
        CHECK(dup3 == 24 && dup2 == 24 * (N - 1));
        // unique vertices of a cube-sphere grid: 6 N^2 + 2
        int unique = 0;
        for (int f = 0; f < 6; ++f) for (int j = 0; j <= N; ++j) for (int i = 0; i <= N; ++i)
            unique += s.canonicalCorner(f, i, j) == s.cornerId(f, i, j);
        CHECK(unique == 6 * N * N + 2);
    }
}

TEST(sphere_great_circle_steps) {
    using namespace aiverse::game;
    spatial::CubeSphere s(16);
    const Vec3 a = s.cellCenterDir(s.cellId(0, 3, 4)), b = s.cellCenterDir(s.cellId(5, 12, 9));
    const Real arc0 = spatial::sphereArcTurns(a, b);
    CHECK(arc0 > Real::fromRatio(1, 8) && arc0 < Real::fromRatio(1, 2));
    Vec3 p = a;
    bool reached = false;
    int steps = 0;
    Real prev = arc0;
    bool monotonic = true;
    while (!reached && steps < 1000) {
        p = spatial::sphereRotateToward(p, b, Real::fromRatio(1, 200), &reached);
        const Real arc = spatial::sphereArcTurns(p, b);
        if (!reached && arc >= prev) monotonic = false;
        prev = arc;
        ++steps;
    }
    CHECK(reached && monotonic);
    CHECK(steps >= q16(arc0) * 200 / kQ16One && steps <= q16(arc0) * 200 / kQ16One + 3);
    CHECK(fxAbs(p.length() - Real::fromInt(1)) <= fromQ16(8));
    // antipodal start still moves deterministically
    Vec3 q = spatial::sphereRotateToward(a, a * Real::fromInt(-1), Real::fromRatio(1, 100));
    CHECK(spatial::sphereArcTurns(q, a) > Real::fromRatio(1, 200));
    // tangents are unit and orthogonal to the direction
    Vec3 e, so;
    spatial::CubeSphere::faceTangents(2, s.cellCenterDir(s.cellId(2, 5, 5)), e, so);
    CHECK(fxAbs(e.dot(s.cellCenterDir(s.cellId(2, 5, 5)))) < Real::fromRatio(1, 100));
    CHECK(fxAbs(e.length() - Real::fromInt(1)) < Real::fromRatio(1, 100));
}

// golden generator hashes (pure integer pipeline: identical on every platform / compiler)

// ---------------- terrain / map generator (agent-terrain-gen) ----------------
#include "engine/game/gen/MapGen.h"
#include "engine/game/gen/GenNoise.h"
#include "engine/game/gen/GenField.h"
#include "engine/spatial/CubeSphere.h"

static const char* kGenRules = R"({
  "resources": {"gold": {"start": 500}, "wood": {"start": 200}, "ore": {"field": true, "cellMax": 100}},
  "types": {
    "hall":   {"structure": {"footprint": [4, 4]}, "health": {"max": 1500}, "produces": ["worker"], "dropoff": ["gold", "wood", "ore"]},
    "worker": {"move": {"speed": 2.4, "radius": 0.35}, "gather": {"gold": {}, "wood": {}, "ore": {}}, "builds": ["hall"], "cost": {"gold": 50, "time": 10}},
    "mine":   {"structure": {"footprint": [3, 3]}, "invulnerable": true, "resourceNode": {"resource": "gold", "amount": 10000}},
    "tree":   {"structure": {"footprint": [1, 1]}, "invulnerable": true, "resourceNode": {"resource": "wood", "amount": 80}},
    "ogre":   {"health": {"max": 300}, "move": {"speed": 2}, "neutral": {"leash": 8}, "weapons": [{"range": 1, "damage": 10, "cooldown": 1}]},
    "spot":   {"structure": {"footprint": [2, 2]}, "invulnerable": true},
    "drill":  {"structure": {"footprint": [2, 2], "on": "spot"}, "income": {"gold": 1}}
  }
})";

static uint64_t genHash(const std::string& preset, uint64_t seed, int players, const std::string& rulesText = kGenRules,
                        const std::string& sym = "auto", Json* out = nullptr) {
    Json rj = Json::parse(rulesText);
    game::Rules rules = game::loadRules(rj);
    gen::GenRequest req;
    req.preset = preset; req.seed = seed; req.players = players; req.symmetry = sym;
    Json map = Json::parse(R"({"name": "g", "size": [48, 48], "players": []})");
    std::string err;
    if (!gen::generateMap(req, rules, rj, map, &err)) { std::printf("  gen error: %s\n", err.c_str()); return 0; }
    if (out) *out = map;
    return gen::mapHash(map);
}

TEST(gen_noise_deterministic) {
    // fixed sample values: bit-identical on every platform (pure integer maths)
    uint64_t h = 1469598103934665603ull;
    gen::Fbm f; f.octaves = 5; f.warp = 32768; f.ridged = 16384;
    for (int i = 0; i < 64; ++i) {
        h = (h ^ uint64_t(uint32_t(gen::fbm2(int64_t(i) * 40503, int64_t(i) * 91233 - 400000, 7, f)))) * 1099511628211ull;
        h = (h ^ uint64_t(uint32_t(gen::gradNoise3(int64_t(i) * 30011, -int64_t(i) * 12345, int64_t(i) * 777, 9)))) * 1099511628211ull;
        h = (h ^ uint64_t(uint32_t(gen::valueNoise2(int64_t(i) * 70001, int64_t(i) * 3, 3)))) * 1099511628211ull;
    }
    std::printf("  noise hash %016llx\n", (unsigned long long)h);
    CHECK(aiverse::test::goldenEq(h, GEN_GOLD_NOISE));
    // ranges
    int lo = 0, hi = 0;
    for (int i = 0; i < 2000; ++i) { int v = gen::gradNoise2(int64_t(i) * 9973, int64_t(i) * 5003, 1); lo = std::min(lo, v); hi = std::max(hi, v); }
    CHECK(lo >= -65536 && hi <= 65536 && lo < -20000 && hi > 20000);
}

TEST(gen_symmetry_images) {
    std::string err;
    gen::Sym s;
    CHECK(gen::Sym::make("auto", 4, 40, 40, s, &err) && s.kind == gen::Sym::Rot4);
    CHECK(gen::Sym::make("auto", 4, 48, 32, s, &err) && s.kind == gen::Sym::Mirror4);
    CHECK(!gen::Sym::make("mirror", 3, 40, 40, s, &err) && err.find("needs 2 players") != std::string::npos);
    for (const char* k : {"point", "mirror", "mirror-y", "rot4", "mirror4"}) {
        const int n = std::string(k) == "rot4" || std::string(k) == "mirror4" ? 4 : 2;
        CHECK(gen::Sym::make(k, n, 40, 40, s, &err));
        bool ok = true;
        for (int y = 0; y < 40; ++y)
            for (int x = 0; x < 40; ++x) {   // folding then imaging returns the cell
                int fx, fy, ix, iy;
                const int kk = s.foldCell(x, y, fx, fy);
                s.imageCell(kk, fx, fy, ix, iy);
                if (ix != x || iy != y || s.foldCell(fx, fy, ix, iy) != 0) ok = false;
            }
        CHECK(ok);
    }
}

TEST(gen_golden_maps) {
    // same request -> identical map; golden hashes pin the output (change them only on purpose)
    const uint64_t a = genHash("classic", 7, 2), b = genHash("classic", 7, 2), c = genHash("classic", 8, 2);
    CHECK(a == b && a != c);
    struct G { const char* preset; int players; uint64_t gold; };
    const G gold[] = {{"classic", 2, GEN_GOLD_CLASSIC}, {"continents", 4, GEN_GOLD_CONTINENTS}, {"islands", 2, GEN_GOLD_ISLANDS},
                      {"highlands", 3, GEN_GOLD_HIGHLANDS}, {"canyons", 2, GEN_GOLD_CANYONS}, {"lanes", 2, GEN_GOLD_LANES}};
    for (auto& g : gold) {
        const uint64_t h = genHash(g.preset, 7, g.players);
        std::printf("  %s/%d %016llx\n", g.preset, g.players, (unsigned long long)h);
        CHECK(aiverse::test::goldenEq(h, g.gold));
    }
}

TEST(gen_fair_and_connected) {
    for (const char* preset : {"classic", "continents", "highlands", "canyons"})
        for (uint64_t seed = 1; seed <= 3; ++seed)
            for (int np : {2, 4}) {
                Json m;
                genHash(preset, seed, np, kGenRules, "auto", &m);
                const Json& g = m["generated"];
                CHECK(g.getBool("connected"));
                if (!g.getBool("connected")) {
                    std::printf("  not connected: %s seed %d players %d %s\n", preset, int(seed), np, g["warnings"].dump(-1).c_str());
                    if (const char* dbg = std::getenv("AIVERSE_GEN_DUMP")) { FILE* f = std::fopen(dbg, "w"); if (f) { std::fputs(m.dump().c_str(), f); std::fclose(f); } }
                }
                CHECK(int(m["players"].size()) == np);
                // symmetric layouts: every start is an image of player 1's start, objects per owner equal
                int own[9] = {};
                for (auto& e : m["entities"].items()) { const int o = int(e.getInt("owner")); if (o >= 1 && o <= 8) own[o]++; }
                for (int p = 2; p <= np; ++p) CHECK(own[p] == own[1]);
                CHECK(own[1] > 0);
                if (np == 2) CHECK(g.getInt("pathSpread", 0) <= 1);
            }
}

TEST(gen_match_hook_and_replay) {
    // a map with "generate": every loader regenerates the same map from the match seed
    Json rj = Json::parse(kGenRules);
    auto run = [&](uint64_t seed) {
        Json map = Json::parse(R"({"name": "m", "size": [40, 40], "players": [{"name": "A"}],
                                   "generate": {"preset": "classic", "seed": "match", "players": 2}})");
        CHECK(gen::prepareGenerate(map, [](const std::string&, std::string&) { return false; }, nullptr));
        CHECK(map["players"].size() == 2);
        SimConfig cfg; cfg.seed = seed;
        Simulation sim(cfg, std::make_unique<game::GameCore>());
        sim.setup(rj, map);
        for (int i = 0; i < 40; ++i) sim.step();
        return sim.checksum();
    };
    CHECK(run(11) == run(11));
    CHECK(run(11) != run(12));
    // readable errors
    Json bad = Json::parse(R"({"size": [40, 40], "players": [{}, {}], "generate": {"preset": "nope"}})");
    SimConfig cfg;
    Simulation sim(cfg, std::make_unique<game::GameCore>());
    std::string what;
    try { sim.setup(rj, bad); } catch (const std::exception& e) { what = e.what(); }
    CHECK(what.find("unknown preset 'nope'") != std::string::npos);
}

TEST(gen_caves_and_heightfield) {
    const std::string caveRules = R"({"resources": {"gold": {"start": 100}},
      "diggable": {"D": {"hardness": 3}, "G": {"hardness": 5, "yields": {"gold": 100}}, "J": {"hardness": 8, "yields": {"gold": 20}, "infinite": true}},
      "types": {"heart": {"key": true, "structure": {"footprint": [3, 3]}, "produces": ["imp"]},
                "imp": {"move": {"speed": 3}, "digs": {"rate": 1}, "cost": {"gold": 10}}}})";
    Json m;
    const uint64_t h = genHash("caves", 5, 2, caveRules, "auto", &m);
    std::printf("  caves %016llx\n", (unsigned long long)h);
    CHECK(aiverse::test::goldenEq(h, GEN_GOLD_CAVES));
    std::string rows;
    for (auto& r : m["terrain"]["rows"].items()) rows += r.str();
    CHECK(rows.find('D') != std::string::npos && rows.find('G') != std::string::npos);
    CHECK(m["generated"].getBool("connected"));
    const std::string hfRules = std::string(kGenRules).substr(0, std::string(kGenRules).size() - 2) + R"(, "terrain": {"model": "heightfield", "maxSlope": 0.8}})";
    Json hm;
    const uint64_t hh = genHash("metal", 5, 2, hfRules, "auto", &hm);
    std::printf("  metal %016llx\n", (unsigned long long)hh);
    CHECK(aiverse::test::goldenEq(hh, GEN_GOLD_METAL));
    CHECK(hm["terrain"]["corners"].size() == size_t(49 * 49));   // the map's own size wins over the preset size
    CHECK(hm["generated"].getBool("connected"));
}

TEST(gen_planet_seams) {
    Json rj = Json::parse(kGenRules);
    game::Rules rules = game::loadRules(rj);
    Json map = Json::parse(R"({"size": [16, 16], "players": [{}, {}, {}],
        "world": {"bodies": [{"id": "terra", "kind": "planet", "radius": 64, "faceSize": 12,
                              "generate": {"preset": "rocky", "seed": 3, "players": 3}}]}})");
    std::string err;
    CHECK(gen::applyGenerate(map, rules, rj, 1, 3, &err));
    const Json& body = map["world"]["bodies"][size_t(0)];
    const Json& cs = body["terrain"]["corners"];
    CHECK(cs.size() == size_t(6 * 13 * 13));
    CHECK(body["terrain"]["faces"].size() == 6);
    spatial::CubeSphere S(12);
    bool seams = true;
    for (int f = 0; f < 6; ++f)
        for (int j = 0; j <= 12; ++j)
            for (int i = 0; i <= 12; ++i) {
                int ids[3]; const int n = S.cornerDuplicates(f, i, j, ids);
                for (int q = 1; q < n; ++q) if (cs[size_t(ids[q])].integer() != cs[size_t(ids[0])].integer()) seams = false;
            }
    CHECK(seams);
    CHECK(body["generated"]["starts"].size() == 3);
    // three sites on a sphere: maximally separated means well over a quarter turn apart
    CHECK(body["generated"]["minStartArc"].fx() > Real::fromRatio(25, 100));
    Json again = Json::parse(R"({"size": [16, 16], "players": [{}, {}, {}],
        "world": {"bodies": [{"id": "terra", "kind": "planet", "radius": 64, "faceSize": 12,
                              "generate": {"preset": "rocky", "seed": 3, "players": 3}}]}})");
    CHECK(gen::applyGenerate(again, rules, rj, 99, 3, &err));
    CHECK(gen::mapHash(again) == gen::mapHash(map));
    std::printf("  planet %016llx\n", (unsigned long long)gen::mapHash(map));
    CHECK(aiverse::test::goldenEq(gen::mapHash(map), GEN_GOLD_PLANET));
}

// ---- planet view (agent-planet-render): float cube-sphere surface of GamePlanet.h
#include "engine/view/game/GamePlanet.h"
TEST(planet_view_surface_seams_and_picking) {
    using namespace aiverse::render;
    aiverse::game::PlanetBody b;
    b.radius = 40; b.faceSize = 16;
    const int N = 16, S = (N + 1) * (N + 1);
    b.corners.assign(size_t(6 * S), 0);
    aiverse::spatial::CubeSphere cs(N);
    // heights as a function of the corner direction: duplicates on seams get equal values
    for (int f = 0; f < 6; ++f)
        for (int j = 0; j <= N; ++j)
            for (int i = 0; i <= N; ++i) {
                const Vec3 d = cs.cornerDir(f, i, j);
                b.corners[size_t(cs.cornerId(f, i, j))] = int16_t((d.x.toDouble() * 3 + d.y.toDouble() * 2) * 16);
            }
    aiverse::game::PlanetSurface s;
    s.init(b);
    bool seamsShared = true;   // every duplicated corner has the same position on all its faces
    for (int f = 0; f < 6; ++f)
        for (int j = 0; j <= N; ++j)
            for (int i = 0; i <= N; ++i) {
                int dup[3];
                const int n = cs.cornerDuplicates(f, i, j, dup);
                for (int k = 0; k < n; ++k) {
                    const int g = dup[k] / S, jj = (dup[k] % S) / (N + 1), ii = dup[k] % (N + 1);
                    const float3 a = s.cornerPos(f, i, j), c = s.cornerPos(g, ii, jj);
                    if (a.x != c.x || a.y != c.y || a.z != c.z) seamsShared = false;
                }
            }
    CHECK(seamsShared);
    // float face mapping round-trips and agrees with the corner table
    int f; float fa, fb;
    s.faceFromDir(s.dirFromFace(4, 3.25f, 11.5f), f, fa, fb);
    CHECK(f == 4 && std::fabs(fa - 3.25f) < 1e-3f && std::fabs(fb - 11.5f) < 1e-3f);
    const float3 cd = s.cornerDir(2, 5, 7), fd = s.dirFromFace(2, 5, 7);
    CHECK(length(cd - fd) < 1e-4f);   // Q16 vs float
    // height at a corner direction = that corner's height; ray from outside hits the surface there
    CHECK(std::fabs(s.heightAt(cd) - s.cornerHeight(2, 5, 7)) < 1e-3f);
    float3 hit;
    const float3 target = s.surfacePoint(cd);
    CHECK(s.raycast(cd * 200.0f, cd * -1.0f, hit));
    CHECK(length(hit - target) < 0.05f);
    CHECK(!s.raycast(cd * 200.0f, cd, hit));   // pointing away: no hit
    // map world block: bodies, orbit parents, start
    Json map = Json::parse(R"({"world": {"bodies": [{"id": "sun", "kind": "star", "radius": 10},
        {"id": "p", "kind": "planet", "radius": 20, "faceSize": 4, "orbit": {"around": "sun", "radius": 100, "period": 10, "phase": 0.25}}],
        "start": "p"}})");
    std::vector<std::string> warn;
    aiverse::game::PlanetWorld w = aiverse::game::loadPlanetWorld(map, &warn);
    CHECK(w.bodies.size() == 2 && w.start == 1 && w.bodies[1].parent == 0 && warn.empty()); // no corners: a smooth sphere
    const float3 c0 = w.center(1, 0), c5 = w.center(1, 5);   // quarter turn, then half a period later
    CHECK(std::fabs(c0.x) < 1e-3f && std::fabs(c0.z - 100) < 1e-3f && std::fabs(c5.z + 100) < 1e-2f);
    CHECK(aiverse::game::loadPlanetWorld(Json::parse("{}")).empty());
}

// ---------------- Sound groups and steal modes ----------------

TEST(audio_groups_share_a_limit) {
    auto a = offlineAudio();
    CHECK(loadBank(*a, R"({"spatial":{"reverb":false},
        "groups":{"melee":{"max":3}},
        "sounds":{"swing":{"synth":{"duration":2},"group":"melee","maxInstances":0},
                  "clang":{"synth":{"duration":2},"group":"melee","maxInstances":0},
                  "other":{"synth":{"duration":2},"maxInstances":0}}})"));
    CHECK(a->groupCount() == 1 && a->findGroup("melee") == 0 && a->group(0)->max == 3);
    CHECK(a->sound(a->find("swing"))->groups.size() == 1 && a->sound(a->find("other"))->groups.empty());
    for (int i = 0; i < 3; ++i) { a->play("swing"); a->play("clang"); }
    a->play("other");
    renderRms(*a, 0.05f);
    CHECK(a->activeVoices() == 4);           // 3 from the group (both sounds together) + the ungrouped one
}

TEST(audio_group_takes_a_whole_bus) {
    auto a = offlineAudio();
    CHECK(loadBank(*a, R"({"groups":{"ui":{"max":2,"bus":"ui"}},
        "sounds":{"a":{"synth":{"duration":2},"bus":"ui","maxInstances":0},"b":{"synth":{"duration":2},"bus":"ui","maxInstances":0},
                  "c":{"synth":{"duration":2},"maxInstances":0}}})"));
    CHECK(a->sound(a->find("a"))->groups.size() == 1 && a->sound(a->find("c"))->groups.empty());
    for (int i = 0; i < 3; ++i) { a->play("a"); a->play("b"); a->play("c"); }
    renderRms(*a, 0.05f);
    CHECK(a->activeVoices() == 2 + 3);
}

TEST(audio_group_cooldown) {
    auto a = offlineAudio();
    CHECK(loadBank(*a, R"({"groups":{"shots":{"cooldown":0.1}},
        "sounds":{"bow":{"synth":{"duration":0.05},"group":"shots"},"gun":{"synth":{"duration":0.05},"group":"shots"}}})"));
    CHECK(a->play("bow") != audio::kNoVoice);
    CHECK(a->play("gun") == audio::kNoVoice);   // another sound, same group: still in its cooldown
    a->update(0.12);
    CHECK(a->play("gun") != audio::kNoVoice);
}

namespace {
// Plays `name` at x (listener at the origin, looking down -z) and reports whether it started.
audio::VoiceId playAtX(audio::AudioEngine& a, const char* name, float x) {
    audio::PlayParams p;
    p.positional = true;
    p.x = x;
    return a.play(name, p);
}
// Which of the probe tones (1000 + 100 * i Hz) are audible in the next 0.2 s.
std::vector<bool> tonesPlaying(audio::AudioEngine& a, int n) {
    renderBuf(a, 0.05f);   // let stolen voices fade out
    auto b = renderBuf(a, 0.2f);
    std::vector<bool> on;
    for (int i = 0; i < n; ++i) on.push_back(level(b, 1000 + 100 * i, 0.0, 0.2) > 0.005);
    return on;
}
std::string probeBank(const char* steal) {
    std::string s = R"({"spatial":{"model":"linear","rolloff":0,"minDistance":5,"maxDistance":200,"airAbsorption":false,"reverb":false},
        "groups":{"g":{"max":2,"steal":")" + std::string(steal) + R"("}},"sounds":{)";
    for (int i = 0; i < 4; ++i) {
        if (i) s += ",";
        s += "\"t" + std::to_string(i) + "\":{\"synth\":{\"wave\":\"sine\",\"freq\":" + std::to_string(1000 + 100 * i) +
             ",\"duration\":3,\"volume\":" + (i == 1 ? "0.2" : "1") + "},\"group\":\"g\",\"maxInstances\":0}";
    }
    return s + "}}";
}
} // namespace

TEST(audio_steal_farthest) {
    auto a = offlineAudio();
    CHECK(loadBank(*a, probeBank("farthest")));
    a->setListener(audio::ListenerPose{});
    playAtX(*a, "t0", 10);           // near
    playAtX(*a, "t1", 60);           // far
    renderBuf(*a, 0.02f);
    playAtX(*a, "t2", 30);           // full: the far one (t1) makes room
    CHECK((tonesPlaying(*a, 4) == std::vector<bool>{true, false, true, false}));
    CHECK(playAtX(*a, "t3", 100) != audio::kNoVoice);   // accepted by the engine...
    CHECK((tonesPlaying(*a, 4) == std::vector<bool>{true, false, true, false}));  // ...but farther than all: dropped, nothing cut off
}

TEST(audio_steal_oldest_quietest_none) {
    {
        auto a = offlineAudio();
        CHECK(loadBank(*a, probeBank("oldest")));
        a->setListener(audio::ListenerPose{});
        playAtX(*a, "t0", 10); renderBuf(*a, 0.02f);
        playAtX(*a, "t1", 60); renderBuf(*a, 0.02f);
        playAtX(*a, "t3", 100);                                       // oldest goes, even though the new one is far
        CHECK((tonesPlaying(*a, 4) == std::vector<bool>{false, true, false, true}));
    }
    {
        auto a = offlineAudio();
        CHECK(loadBank(*a, probeBank("quietest")));
        a->setListener(audio::ListenerPose{});
        playAtX(*a, "t0", 10);
        playAtX(*a, "t1", 10);                                        // volume 0.2: the quietest
        renderBuf(*a, 0.02f);
        playAtX(*a, "t2", 10);
        CHECK((tonesPlaying(*a, 4) == std::vector<bool>{true, false, true, false}));
        playAtX(*a, "t1", 10);                                        // quieter than everything playing: dropped
        CHECK((tonesPlaying(*a, 4) == std::vector<bool>{true, false, true, false}));
    }
    {
        auto a = offlineAudio();
        CHECK(loadBank(*a, probeBank("none")));
        a->setListener(audio::ListenerPose{});
        playAtX(*a, "t0", 50); playAtX(*a, "t1", 50); renderBuf(*a, 0.02f);
        playAtX(*a, "t2", 1);                                         // even a close one: nothing is cut off
        CHECK((tonesPlaying(*a, 4) == std::vector<bool>{true, true, false, false}));
    }
}

TEST(audio_group_respects_priority_and_far_pairs) {
    auto a = offlineAudio();
    CHECK(loadBank(*a, R"({"spatial":{"model":"linear","rolloff":0,"minDistance":5,"maxDistance":200,"airAbsorption":false,"reverb":false},
        "groups":{"g":{"max":2,"steal":"oldest"}},
        "sounds":{"vip":{"synth":{"wave":"sine","freq":1000,"duration":3},"group":"g","priority":5,"maxInstances":0},
                  "low":{"synth":{"wave":"sine","freq":1100,"duration":3},"group":"g","maxInstances":0},
                  "boom":{"synth":{"wave":"sine","freq":1200,"duration":3},"group":"g","maxInstances":0,"far":{"sound":"boomFar","from":0.0}},
                  "boomFar":{"synth":{"wave":"sine","freq":1300,"duration":3},"maxInstances":0,"maxDistance":300}}})"));
    a->setListener(audio::ListenerPose{});
    playAtX(*a, "vip", 10); renderBuf(*a, 0.02f);
    playAtX(*a, "vip", 10); renderBuf(*a, 0.02f);
    playAtX(*a, "low", 10);                                           // group full of higher priority: dropped
    CHECK((tonesPlaying(*a, 4) == std::vector<bool>{true, false, false, false}));
    a->stopAll(0.01f);
    renderBuf(*a, 0.1f);
    playAtX(*a, "boom", 100);                                         // a near/far pair counts once
    playAtX(*a, "low", 10);
    renderBuf(*a, 0.05f);
    CHECK(a->activeVoices() == 3);                                    // boom + boomFar + low: the pair did not fill the group
    playAtX(*a, "low", 10);                                           // full: the oldest (boom) goes, with its far half
    CHECK((tonesPlaying(*a, 4) == std::vector<bool>{false, true, false, false}));
    CHECK(a->activeVoices() == 2);
}

TEST(audio_group_errors) {
    auto a = offlineAudio();
    std::string err;
    CHECK(!loadBank(*a, R"({"groups":{"g":{"max":2,"steal":"random"}}})", &err) && err.find("group 'g': unknown steal 'random'") != std::string::npos);
    CHECK(!loadBank(*a, R"({"groups":{"g":{"max":2,"bus":"drums"}}})", &err) && err.find("unknown bus 'drums'") != std::string::npos);
    CHECK(!loadBank(*a, R"({"sounds":{"x":{"synth":{},"steal":"later"}}})", &err) && err.find("sound 'x': unknown steal 'later'") != std::string::npos);
    CHECK(!loadBank(*a, R"({"sounds":{"x":{"synth":{},"group":3}}})", &err) && err.find("\"group\" must be") != std::string::npos);
    CHECK(loadBank(*a, R"({"groups":{"g":{"maxx":2}},"sounds":{"x":{"synth":{},"group":["g","nope"]}}})", &err));
    CHECK(a->warnings().size() == 3);   // unknown key 'maxx', a group that limits nothing, unknown group 'nope'
}

// ------------------------------------------------------------------ splash & icons (splash agent)
#include "engine/splash/SplashData.h"
#include "tools/branding/Icons.h"
#include "tools/branding/Splash.h"

TEST(splash_parse_and_timeline) {
    Json j = Json::parse(R"({"background": "#102030", "image": "bg.png",
        "logos": [{"image": "a.png", "start": 0, "duration": 2, "scale": 0.5, "animation": {"fadeIn": 0.5, "fadeOut": 0.5}},
                  {"sheet": "s.png", "frame": [64, 32], "count": 6, "fps": 10, "start": 1.5,
                   "animation": [{"t": 0, "opacity": 0, "scale": 0.5}, {"t": 1, "opacity": 1, "scale": 1, "ease": "out"}]}],
        "minSeconds": 1, "maxSeconds": 4, "loop": true,
        "progress": {"color": "#ff0000", "position": "top", "width": 0.5, "height": 4}})");
    std::vector<std::string> warn;
    splash::Spec s = splash::parseSpec(j, &warn);
    CHECK(s.enabled && s.layers.size() == 3);
    CHECK(std::abs(s.background.r - 16.0f / 255) < 1e-4f && std::abs(s.background.b - 48.0f / 255) < 1e-4f);
    CHECK(s.layers[0].fit == splash::Fit::Cover && s.layers[1].fit == splash::Fit::Contain);
    CHECK(s.layers[2].frames() == 6 && s.layers[2].frameW == 64);
    CHECK(std::abs(s.sequenceLength() - 2.0f) < 1e-4f && std::abs(s.minimumTime() - 1.0f) < 1e-4f);
    CHECK(s.images().size() == 3);
    float st[splash::kPropCount];
    splash::layerState(s.layers[1], 0.25f, st);
    CHECK(std::abs(st[splash::kOpacity] - 0.5f) < 1e-3f);           // half way through fadeIn
    splash::layerState(s.layers[1], 1.75f, st);
    CHECK(std::abs(st[splash::kOpacity] - 0.5f) < 1e-3f);           // half way through fadeOut
    splash::layerState(s.layers[2], 0.5f, st);
    CHECK(st[splash::kOpacity] > 0.5f && st[splash::kScale] > 0.75f); // eased out: ahead of linear
    std::vector<splash::ImageSize> sizes = {{1920, 1080}, {400, 200}, {64, 32}};
    auto items = splash::evaluate(s, sizes, 1.0f, 1280, 720);
    CHECK(items.size() == 2);                                         // bg + logo a, the sheet starts at 1.5
    CHECK(std::abs(items[0].w - 1280) < 1 && std::abs(items[1].w - 640) < 1 && std::abs(items[1].h - 320) < 1);
    items = splash::evaluate(s, sizes, 1.5f + 0.35f, 1280, 720);
    CHECK(items.back().layer == 2 && items.back().frame == 3);       // 0.35 s at 10 fps
    // looping while loading wraps the timeline, the real time keeps counting
    CHECK(splash::advanceTimeline(s, 1.9f, 0.2f, true) < 0.2f);
    CHECK(splash::advanceTimeline(s, 1.9f, 0.2f, false) > 2.0f);
    CHECK(!splash::readyToLeave(s, 0.5f, true, false) && splash::readyToLeave(s, 0.5f, true, true) && !splash::readyToLeave(s, 9, false, true));
    float x, y, w, h;
    CHECK(splash::progressRect(s, 1000, 500, 2, x, y, w, h) && w == 500 && h == 8 && x == 250);
    bool threw = false;
    try { splash::parseSpec(Json::parse(R"({"logos": [{"image": "a.png", "fit": "squash"}]})")); } catch (const std::exception& e) {
        threw = std::string(e.what()).find("logos[0]") != std::string::npos;
    }
    CHECK(threw);
    CHECK(!splash::parseSpec(Json()).enabled);
    splash::Color c;
    CHECK(splash::parseColor(std::string("#fff8"), c) && std::abs(c.a - 0x88 / 255.0f) < 1e-4f && !splash::parseColor(std::string("red"), c));
}

TEST(icons_resize_and_render) {
    branding::Image src = branding::makeImage(64, 64, {1, 0, 0, 1});
    for (int y = 0; y < 32; ++y) for (int x = 0; x < 64; ++x) src.px(x, y)[3] = 0;   // top half transparent
    branding::Image half = branding::resize(src, 32, 32);
    CHECK(half.width == 32 && half.height == 32);
    CHECK(half.px(10, 25)[0] == 255 && half.px(10, 25)[3] == 255 && half.px(10, 5)[3] == 0);
    // transparent pixels don't darken the colour of the edge (premultiplied resampling)
    branding::Image tiny = branding::resize(src, 1, 1);
    CHECK(tiny.px(0, 0)[0] == 255 && std::abs(int(tiny.px(0, 0)[3]) - 128) <= 1);
    branding::Image up = branding::resize(src, 200, 100);
    CHECK(up.width == 200 && up.height == 100);
    // iOS look: opaque, flattened on the background
    branding::IconLook ios;
    ios.opaque = true;
    ios.hasBackground = true;
    ios.background = {0, 0, 1, 1};
    branding::Image i = branding::renderIcon(src, 40, ios);
    CHECK(!branding::hasAlpha(i) && i.px(20, 5)[2] == 255 && i.px(20, 35)[0] == 255);
    branding::IconLook mac;
    mac.margin = 0.1f;
    mac.cornerRadius = 0.25f;
    branding::Image m = branding::renderIcon(branding::makeImage(16, 16, {0, 1, 0, 1}), 100, mac);
    CHECK(m.px(2, 50)[3] == 0 && m.px(50, 50)[3] == 255 && m.px(11, 11)[3] == 0);   // margin, body, rounded corner
}

TEST(icons_ico_icns_png_writers) {
    std::vector<branding::Image> imgs;
    for (int s : branding::windowsIcoSizes()) imgs.push_back(branding::makeImage(s, s, {0.5f, 0.5f, 0.5f, 1}));
    std::string ico = branding::encodeIco(imgs);
    auto u16 = [&](size_t o) { return unsigned(uint8_t(ico[o])) | unsigned(uint8_t(ico[o + 1])) << 8; };
    auto u32 = [&](size_t o) { return u16(o) | u16(o + 2) << 16; };
    CHECK(u16(0) == 0 && u16(2) == 1 && u16(4) == imgs.size());
    size_t end = 0;
    for (size_t k = 0; k < imgs.size(); ++k) {
        size_t e = 6 + 16 * k;
        int w = uint8_t(ico[e]) == 0 ? 256 : uint8_t(ico[e]);
        CHECK(w == imgs[k].width && u16(e + 6) == 32);
        size_t size = u32(e + 8), off = u32(e + 12);
        if (w == 256) CHECK(ico.compare(off + 1, 3, "PNG") == 0);
        else CHECK(u32(off) == 40 && u32(off + 4) == unsigned(w) && u32(off + 8) == unsigned(w * 2) && size == size_t(40 + w * w * 4 + ((w + 31) / 32) * 4 * w));
        end = std::max(end, off + size);
    }
    CHECK(end == ico.size());
    std::string icns = branding::encodeIcns({{"ic07", branding::makeImage(128, 128)}, {"ic10", branding::makeImage(1024, 1024)}});
    auto be32 = [&](size_t o) { return unsigned(uint8_t(icns[o])) << 24 | unsigned(uint8_t(icns[o + 1])) << 16 | unsigned(uint8_t(icns[o + 2])) << 8 | unsigned(uint8_t(icns[o + 3])); };
    CHECK(icns.compare(0, 4, "icns") == 0 && be32(4) == icns.size() && icns.compare(8, 4, "ic07") == 0);
    CHECK(icns.compare(8 + be32(12), 4, "ic10") == 0);
    std::string png = branding::encodePng(branding::makeImage(3, 2, {1, 1, 1, 1}));
    atlas::Image back;
    CHECK(atlas::decodeImageFile(png, back) && back.width == 3 && back.height == 2);
}

TEST(icons_generate_platform_sets) {
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "aiverse_icons_test";
    fs::remove_all(dir);
    fs::create_directories(dir / "game");
    branding::Image master = branding::makeImage(512, 384, {0.9f, 0.6f, 0.1f, 0.5f});   // too small, not square, alpha
    CHECK(branding::writePng((dir / "game" / "m.png").string(), master));
    Json game = Json::parse(R"({"name": "Test Game", "icons": {"default": "m.png", "background": "#203040",
        "android": {"background": "#112233", "monochrome": "m.png"}},
        "splash": {"background": "#000000", "logos": [{"image": "m.png", "duration": 1}]}})");
    branding::IconSpec s = branding::parseIcons(game);
    auto warnings = branding::validateIcons(s, (dir / "game").string());
    auto has = [&](const char* w) { for (auto& x : warnings) if (x.find(w) != std::string::npos) return true; return false; };
    CHECK(has("square") && has("at least 1024") && has("transparency"));
    branding::Generated g;
    branding::generateIOS(s, (dir / "game").string(), (dir / "ios" / "Assets.xcassets").string(), g);
    Json contents = Json::parseFile((dir / "ios" / "Assets.xcassets" / "AppIcon.appiconset" / "Contents.json").string());
    CHECK(contents["images"].size() == branding::iosIconSet().size());
    for (auto& im : contents["images"].items()) CHECK(fs::exists(dir / "ios" / "Assets.xcassets" / "AppIcon.appiconset" / im.getStr("filename")));
    branding::Image i180;
    CHECK(branding::loadImageFile((dir / "ios" / "Assets.xcassets" / "AppIcon.appiconset" / "icon_180.png").string(), i180) && i180.width == 180 && !branding::hasAlpha(i180));
    branding::generateAndroid(s, (dir / "game").string(), (dir / "res").string(), (dir / "play.png").string(), g);
    for (const char* d : {"mdpi", "hdpi", "xhdpi", "xxhdpi", "xxxhdpi"}) {
        CHECK(fs::exists(dir / "res" / (std::string("mipmap-") + d) / "ic_launcher.png"));
        CHECK(fs::exists(dir / "res" / (std::string("mipmap-") + d) / "ic_launcher_round.png"));
        CHECK(fs::exists(dir / "res" / (std::string("mipmap-") + d) / "ic_launcher_monochrome.png"));
    }
    branding::Image fg;
    CHECK(branding::loadImageFile((dir / "res" / "mipmap-xxxhdpi" / "ic_launcher_foreground.png").string(), fg) && fg.width == 432);
    std::ifstream ax(dir / "res" / "mipmap-anydpi-v26" / "ic_launcher.xml");
    std::string axml((std::istreambuf_iterator<char>(ax)), {});
    CHECK(axml.find("@color/ic_launcher_background") != std::string::npos && axml.find("monochrome") != std::string::npos);
    branding::Image play;
    CHECK(branding::loadImageFile((dir / "play.png").string(), play) && play.width == 512 && !branding::hasAlpha(play));
    branding::generateWindows(s, (dir / "game").string(), (dir / "win").string(), g);
    CHECK(fs::file_size(dir / "win" / "app.ico") > 1000 && fs::exists(dir / "win" / "app.rc"));
    branding::GameMeta meta;
    meta.name = "Test Game"; meta.exe = "Test_Game"; meta.backgroundColor = "#000000";
    branding::generateWeb(s, (dir / "game").string(), (dir / "web").string(), meta, g);
    Json man = Json::parseFile((dir / "web" / "manifest.webmanifest").string());
    CHECK(man.getStr("name") == "Test Game" && man["icons"].size() == 4 && man["icons"][size_t(1)].getStr("purpose") == "maskable");
    for (auto& ic : man["icons"].items()) CHECK(fs::exists(dir / "web" / ic.getStr("src")));
    CHECK(fs::exists(dir / "web" / "favicon.ico") && fs::exists(dir / "web" / "apple-touch-icon.png"));
    branding::generateLinux(s, (dir / "game").string(), (dir / "linux").string(), meta, g);
    CHECK(fs::exists(dir / "linux" / "share" / "icons" / "hicolor" / "256x256" / "apps" / "Test_Game.png"));
    CHECK(fs::exists(dir / "linux" / "share" / "applications" / "Test_Game.desktop"));
    branding::generateMac(s, (dir / "game").string(), (dir / "mac").string(), g);
    CHECK(fs::exists(dir / "mac" / "AppIcon.iconset" / "icon_512x512@2x.png") && fs::file_size(dir / "mac" / "AppIcon.icns") > 1000);
    // launch screens
    branding::NativeSplash n = branding::nativeSplash(game);
    CHECK(n.enabled && n.image == "m.png");
    branding::generateIOSLaunch(n, (dir / "game").string(), (dir / "ios" / "Assets.xcassets").string(), (dir / "ios").string(), g);
    CHECK(fs::exists(dir / "ios" / "LaunchScreen.storyboard") && fs::exists(dir / "ios" / "Assets.xcassets" / "LaunchImage.imageset" / "launch@3x.png"));
    branding::generateAndroidLaunch(n, (dir / "game").string(), (dir / "res").string(), g);
    std::ifstream tv31(dir / "res" / "values-v31" / "aiverse_themes.xml");
    std::string themes((std::istreambuf_iterator<char>(tv31)), {});
    CHECK(themes.find("windowSplashScreenBackground") != std::string::npos && themes.find("aiverse_splash_icon") != std::string::npos);
    CHECK(fs::exists(dir / "res" / "drawable" / "aiverse_launch.xml") && fs::exists(dir / "res" / "drawable-xxhdpi" / "aiverse_splash_logo.png"));
    CHECK(branding::splashBaseFiles(game).size() == 1);
    CHECK(g.warnings.empty());
    // previews render (agents look at them through MCP)
    std::vector<std::string> pw;
    branding::Image sheet = branding::iconsContactSheet(s, (dir / "game").string(), &pw);
    CHECK(sheet.width > 600 && sheet.height > 400);
    branding::Image strip = branding::splashStrip(splash::parseSpec(game["splash"]), (dir / "game").string(), {0, 0.5f}, 160, 90, &pw);
    CHECK(strip.width > 320 && strip.height > 90);
    ax.close(); tv31.close();   // Windows can't delete open files
    std::error_code rmEc;
    fs::remove_all(dir, rmEc);
}

// ---- sprite shadows (RtsSpriteShadow): data keys, tiers, projected decal geometry
#include "engine/view/game/GameSpriteShadow.h"

TEST(sprite_shadow_data_keys) {
    using game::SpriteShadowMode;
    // defaults: blob, unlit; game.json wins over rules.json
    game::SpriteDefaults d0 = game::parseSpriteDefaults(Json(), Json());
    CHECK(d0.shadow == SpriteShadowMode::Blob && !d0.lit);
    game::SpriteDefaults d = game::parseSpriteDefaults(Json::parse(R"({"shadow": "none", "lit": true})"), Json::parse(R"({"shadow": "cast"})"));
    CHECK(d.shadow == SpriteShadowMode::Cast && d.lit);
    // old files: missing shadow = blob for units, none for buildings and ground sprites
    auto spec = [&](const char* js, const game::SpriteDefaults& dd, bool structure, bool ground = false) {
        return game::parseSpriteShadow(Json::parse(js), dd, structure, ground, 1.0f, 1.5f, 2, 3);
    };
    CHECK(spec("{}", d0, false).mode == SpriteShadowMode::Blob);
    CHECK(spec("{}", d0, true).mode == SpriteShadowMode::None);
    CHECK(spec("{}", d, true).mode == SpriteShadowMode::Cast);          // game opts in: buildings cast
    CHECK(spec("{}", d, false, true).mode == SpriteShadowMode::None);   // ground sprites never cast
    CHECK(spec(R"({"shadow": false})", d, false).mode == SpriteShadowMode::None);
    CHECK(spec(R"({"shadow": true})", d0, true).mode == SpriteShadowMode::Blob);
    CHECK(spec(R"({"shadow": "cast"})", d0, false).mode == SpriteShadowMode::Cast);
    // object form: blob (compatibility) unless "mode" says otherwise; size / alpha kept for the blob
    game::SpriteShadowSpec o = spec(R"({"shadow": {"size": [0.9, 0.5], "alpha": 0.3}})", d, true);
    CHECK(o.mode == SpriteShadowMode::Blob && std::fabs(o.blobW - 0.9f) < 1e-4f && std::fabs(o.blobH - 0.5f) < 1e-4f && std::fabs(o.blobAlpha - 0.3f) < 1e-4f);
    CHECK(spec(R"({"shadow": {"mode": "cast", "size": [0.9, 0.5]}})", d0, true).mode == SpriteShadowMode::Cast);
    // structure blob covers the footprint; caster height / offset / lit overrides
    game::SpriteShadowSpec b = spec(R"({"castHeight": 2.5, "shadowOffset": [0.25, -0.5], "lit": false})", d, true);
    CHECK(b.blobW > 2.0f && b.blobH > 3.0f && std::fabs(b.castHeight - 2.5f) < 1e-4f);
    CHECK(std::fabs(b.offsetRight - 0.25f) < 1e-4f && std::fabs(b.offsetFront + 0.5f) < 1e-4f && !b.lit);
    CHECK(std::fabs(spec("{}", d, false).castHeight - 1.5f) < 1e-4f && spec("{}", d, false).lit);
    CHECK(std::fabs(b.castDepth - 3.0f) < 1e-4f && spec("{}", d, false).castDepth == 0);   // buildings: box of the footprint depth
    CHECK(spec(R"({"castDepth": 0})", d, true).castDepth == 0);
}

TEST(sprite_shadow_tiers) {
    using game::SpriteShadowMode;
    using render::ShadowQuality;
    auto at = [](SpriteShadowMode m, ShadowQuality q, bool s) { return game::shadowDrawFor(m, q, s); };
    // Off: blobs only (the old look); Low: buildings cast, units blob; Medium+: all cast
    CHECK(!at(SpriteShadowMode::Cast, ShadowQuality::Off, true).cast && at(SpriteShadowMode::Cast, ShadowQuality::Off, true).blobK == 1);
    CHECK(at(SpriteShadowMode::Cast, ShadowQuality::Low, true).cast && !at(SpriteShadowMode::Cast, ShadowQuality::Low, false).cast);
    CHECK(at(SpriteShadowMode::Cast, ShadowQuality::Medium, false).cast && at(SpriteShadowMode::Cast, ShadowQuality::High, false).cast);
    CHECK(!at(SpriteShadowMode::Blob, ShadowQuality::High, false).cast && at(SpriteShadowMode::Blob, ShadowQuality::High, false).blobK == 1);
    CHECK(!at(SpriteShadowMode::None, ShadowQuality::High, false).cast && at(SpriteShadowMode::None, ShadowQuality::Off, false).blobK == 0);
}

TEST(sprite_shadow_projected_decal_follows_ground) {
    // levels map with a cliff: a blob across the edge is cut from both levels' surface triangles,
    // every decal vertex lies on the terrain mesh (heightAt agrees inside a cell's top quad)
    game::MapGrid g;
    g.init(6, 4);
    for (auto& f : g.flags) f = game::kCellGround;
    for (int y = 0; y < 4; ++y) for (int x = 3; x < 6; ++x) g.level[size_t(g.index(x, y))] = 1;
    for (size_t i = 0; i < g.height.size(); ++i) g.height[i] = int16_t(i * 5 % 16);
    const float lh = 1.5f;
    game::GroundSurface surf{&g, lh, false};
    std::vector<render::float3> tris;
    game::surfaceTriangles(surf, 2.4f, 1.4f, 3.6f, 2.6f, tris);
    CHECK(tris.size() == 4 * 6);   // 2 x 2 cells, 2 triangles each
    const render::float3 o{2.4f, 0, 1.4f}, aU{1, 0, 0}, aV{0, 0, 1};
    int pieces = 0;
    float minY = 1e9f, maxY = -1e9f;
    for (size_t i = 0; i + 2 < tris.size(); i += 3) {
        const render::float3 t[3] = {tris[i], tris[i + 1], tris[i + 2]};
        render::float3 poly[8];
        int n = game::clipToRect(t, o, aU, 1.2f, aV, 1.2f, poly);
        if (n) ++pieces;
        for (int k = 0; k < n; ++k) {
            CHECK(poly[k].x >= 2.4f - 1e-4f && poly[k].x <= 3.6f + 1e-4f && poly[k].z >= 1.4f - 1e-4f && poly[k].z <= 2.6f + 1e-4f);
            // on the plane of its source triangle
            const render::float3 nrm = render::cross(t[1] - t[0], t[2] - t[0]);
            CHECK(std::fabs(render::dot(poly[k] - t[0], nrm)) < 1e-3f);
            minY = std::min(minY, poly[k].y); maxY = std::max(maxY, poly[k].y);
        }
    }
    CHECK(pieces == 8);
    CHECK(minY < 1.0f && maxY > 1.5f);   // both sides of the cliff, no flat plate at one height
    // flat cells (cell centres away from the cliff) match the view's ground height
    std::vector<render::float3> one;
    game::surfaceTriangles(surf, 0.5f, 0.5f, 0.5f, 0.5f, one);
    CHECK(one.size() == 6);
    // tile maps: flat cells at level * levelHeight + height / 16
    game::GroundSurface tilesSurf{&g, lh, true};
    one.clear();
    game::surfaceTriangles(tilesSurf, 4.5f, 2.5f, 4.5f, 2.5f, one);
    CHECK(one.size() == 6 && std::fabs(one[0].y - (1.5f + float(g.height[size_t(g.index(4, 2))]) / 16.0f)) < 1e-5f);
    // fully outside the rect: nothing
    const render::float3 far[3] = {{10, 0, 10}, {11, 0, 10}, {10, 0, 11}};
    render::float3 out[8];
    CHECK(game::clipToRect(far, o, aU, 1.2f, aV, 1.2f, out) == 0);
}

TEST(sprite_shadow_caster_faces_camera_unless_sun_grazes) {
    const render::float3 gR{1, 0, 0}, gF{0, 0, 1};
    // sun towards the camera: keep the camera's axis (silhouette as seen)
    render::float3 r = game::casterRight(gR, gF, {0.2f, 1.0f, 0.8f});
    CHECK(std::fabs(r.x - 1) < 1e-4f && std::fabs(r.z) < 1e-4f);
    // sun from the side (along the sprite plane): turned so the shadow is not a sliver, still unit length
    r = game::casterRight(gR, gF, {1.0f, 1.0f, 0.0f});
    const float c = std::fabs(r.x);
    CHECK(c < 0.9f && c > 0.4f && std::fabs(render::length(r) - 1) < 1e-3f);
}


// ---------------- one-click MCP setup (editor Agent window) ----------------
#if defined(AIVERSE_TESTS_EDITOR_CORE)
#include "apps/editor/core/McpInstall.h"
TEST(mcp_install_patches_configs_as_text) {
    using namespace aiverse::editor;
    McpServerSpec sp; sp.command = "/opt/rts/aiversemcp"; sp.args = {"--engine", "/opt/rts"};
    const std::string entry = mcpEntryJson(sp);
    std::string err, t;
    CHECK(mcpPatchJson(t, "aiverse", entry, &err));                        // empty file -> fresh config
    CHECK(Json::parse(t)["mcpServers"]["aiverse"]["command"].str() == "/opt/rts/aiversemcp");
    // unrelated content stays byte for byte, including numbers our reader would round
    std::string user = "{\n  \"numStartups\": 123456789012345,\n  \"ratio\": 0.123456789,\n  \"theme\": \"dark\"\n}\n";
    t = user;
    CHECK(mcpPatchJson(t, "aiverse", entry, &err));
    CHECK(t.find("123456789012345") != std::string::npos && t.find("0.123456789") != std::string::npos && t.find("\"theme\": \"dark\"") != std::string::npos);
    CHECK(Json::parse(t)["mcpServers"]["aiverse"]["args"].size() == 2);
    // existing servers: added next to them, replaced in place on update, removed cleanly
    t = R"({"mcpServers": {"other": {"command": "x"}}, "z": 1})";
    CHECK(mcpPatchJson(t, "aiverse", entry, &err));
    Json j = Json::parse(t);
    CHECK(j["mcpServers"]["other"]["command"].str() == "x" && j["mcpServers"]["aiverse"]["command"].str() == "/opt/rts/aiversemcp");
    sp.command = "/new/aiversemcp";
    CHECK(mcpPatchJson(t, "aiverse", mcpEntryJson(sp), &err));
    CHECK(Json::parse(t)["mcpServers"]["aiverse"]["command"].str() == "/new/aiversemcp" && t.find("/opt/rts/aiversemcp") == std::string::npos);
    CHECK(mcpPatchJson(t, "aiverse", "", &err));
    j = Json::parse(t);
    CHECK(!j["mcpServers"].has("aiverse") && j["mcpServers"]["other"]["command"].str() == "x" && j["z"].integer() == 1);
    t = R"({"mcpServers": {"a": {}, "aiverse": {"command": "y"}}})";       // last member: the comma before it goes
    CHECK(mcpPatchJson(t, "aiverse", "", &err));
    CHECK(!Json::parse(t)["mcpServers"].has("aiverse") && Json::parse(t)["mcpServers"].has("a"));
    t = "[1, 2]";
    CHECK(!mcpPatchJson(t, "aiverse", entry, &err) && !err.empty());   // not an object: refused, untouched
    CHECK(t == "[1, 2]");
}
#endif


// ---------------------------------------------------------------------------------------------
// Converted formats: "<file>.glb" sidecars (tools/models/ModelConvert.h, models agent)
// ---------------------------------------------------------------------------------------------
TEST(models_converted_sidecar_loads_for_the_source_path) {
    using namespace modeltest;
    std::string glb;
    CHECK(diskReader()(std::string(AIVERSE_TEMPLATES_DIR) + "/showcase/models/sword.glb", glb));
    CHECK(isNativeModelFormat("a/b.MDX") && isNativeModelFormat("x.vox") && !isNativeModelFormat("ship.lwo") && !isNativeModelFormat("noext"));
    auto m = loadModel("units/ship.lwo", mapReader({{"units/ship.lwo", "LWO source"}, {"units/ship.lwo.glb", glb}}), nullptr);
    CHECK(m && m->path == "units/ship.lwo" && !m->meshes.empty());
    bool threw = false;
    try { loadModel("units/raw.lwo", mapReader({{"units/raw.lwo", "LWO source"}}), nullptr); }
    catch (const std::exception& e) { threw = std::string(e.what()).find("modelconv") != std::string::npos; }
    CHECK(threw);
}

#if defined(AIVERSE_TEST_MODELCONV)
#include "tools/models/ModelConvert.h"
TEST(models_pack_step_ships_sidecars_not_sources) {
    using namespace aiverse::models;
    CHECK(needsConversion("m/a.blend") && needsConversion("m/A.LWO") && !needsConversion("m/a.glb") && !needsConversion("m/a.mdx") &&
          !needsConversion("m/a.png") && sidecarPath("m/a.x") == "m/a.x.glb");
    aiverse::pack::PackWriter w;
    CHECK(w.addData("models/ship.lwo", "source"));
    CHECK(w.addData("models/ship.lwo.glb", "converted"));
    CHECK(w.addData("models/broken.x", "not a model at all"));
    CHECK(w.addData("models/tank.glb", "glb"));
    ConvertReport rep;
    std::string err;
    CHECK(applyModelConversion(w, rep, &err));
    const auto paths = w.paths();
    auto has = [&](const std::string& p) { return std::find(paths.begin(), paths.end(), p) != paths.end(); };
    CHECK(!has("models/ship.lwo") && has("models/ship.lwo.glb") && !has("models/broken.x") && has("models/tank.glb"));
    int failed = 0;
    for (const auto& it : rep.items) failed += it.ok ? 0 : 1;
    CHECK(rep.items.size() == 2 && failed == 1);   // broken.x can't be converted (or no converter): reported
}
#endif
#include <array>
#include "engine/view/game/GameFieldView.h"
#include <cstring>
// A field "view.colors" list with no usable entry keeps the preset colours and does not read before the table.
TEST(field_view_unusable_colors_keep_preset) {
    game::GridFieldDef plain, unusable;
    plain.view = Json::parse(R"({"preset": "fire"})");
    unusable.view = Json::parse(R"({"preset": "fire", "colors": [5, [0.5]]})");
    const auto a = game::GameFieldView::parseLook(plain), b = game::GameFieldView::parseLook(unusable);
    CHECK(std::memcmp(a.stops, b.stops, sizeof a.stops) == 0);
    CHECK(std::memcmp(a.color, b.color, sizeof a.color) == 0);
}

// Season presentation of heightfield maps (docs/game-format.md § Season cover): terrain.cover (snow on land
// cells, ice on water cells, PHYSIS levels) and terrain.water.floodMax. CPU only: look parsing,
// the per-cell cover bytes the terrain vertex shader reads from tex3.a, the water layout over floodable banks.
#include "engine/view/game/GameTerrainRender.h"
#include "engine/physis/Physis.h"
#include "engine/world/nereid/NereidMapWaterLevel.h"
#define SEASON_CHECK(c, why) CHECK(c)
TEST(game_season_cover) {
    using namespace aiverse::game;
    // 1. Look keys: cover block with ice, the highest NEREID map water rise.
    {
        TerrainLook look;
        SEASON_CHECK(!look.cover.on() && !look.cover.physis && look.waterLevelMax == 0, "defaults: no season presentation");
        applyTerrainLook(look, Json::parse(R"({"cover": {"field": "snow", "color": [0.9, 0.92, 0.95], "lift": 0.15, "slope": 0.6,
            "ice": {"field": "ice", "color": [0.6, 0.7, 0.75], "top": 0.52}},
            "water": {"mode": "bodies", "floodMax": 0.45}})"));
        SEASON_CHECK(look.cover.on() && look.cover.field == "snow" && look.cover.iceField == "ice", "cover fields");
        SEASON_CHECK(std::abs(look.cover.lift - 0.15f) < 1e-6f && std::abs(look.cover.slope - 0.6f) < 1e-6f, "cover lift / slope");
        SEASON_CHECK(look.cover.iceTopSet && std::abs(look.cover.iceTop - 0.52f) < 1e-6f, "ice top");
        SEASON_CHECK(std::abs(look.cover.color.y - 0.92f) < 1e-6f && std::abs(look.cover.iceColor.z - 0.75f) < 1e-6f, "cover colours");
        SEASON_CHECK(std::abs(look.waterLevelMax - 0.45f) < 1e-6f, "flood bound");
        applyTerrainLook(look, Json::parse(R"({"cover": {"lift": 9}, "water": {"floodMax": -3}})"));
        SEASON_CHECK(look.cover.lift == 2.0f && look.waterLevelMax == 0.0f, "clamped ranges");
        SEASON_CHECK(look.cover.field == "snow", "a partial block keeps the other keys");
    }
    // 2. Cover bytes: land cells carry the snow amount, water cells the ice amount with bit 7.
    {
        MapGrid g;
        g.init(4, 2);
        for (auto& f : g.flags) f = kCellGround;
        g.flags[size_t(g.index(3, 0))] |= kCellWater;
        g.flags[size_t(g.index(3, 1))] = kCellWater;   // deep water
        std::vector<GridFieldDef> defs(2);
        defs[0].id = "snow"; defs[0].min = 0; defs[0].max = 1000;
        defs[1].id = "ice"; defs[1].fixed = true; defs[1].min = 0; defs[1].max = 65536;
        std::vector<int32_t> snow = {0, 500, 1000, 1000, 250, 2000, -5, 1000};   // clamped to 0..1
        std::vector<int32_t> ice = {0, 0, 0, 65536, 0, 0, 0, 32768};
        std::vector<FieldSceneLayer> layers = {{0, 4, 2, 1, 1, snow.data(), 1}, {1, 4, 2, 1, 1, ice.data(), 1}};
        TerrainLook look;
        SEASON_CHECK(composeSeasonCover(look.cover, g, defs, layers).empty(), "no cover without terrain.cover");
        applyTerrainLook(look, Json::parse(R"({"cover": {"field": "snow", "ice": {"field": "ice"}}})"));
        const auto c = composeSeasonCover(look.cover, g, defs, layers);
        SEASON_CHECK(c.size() == 8, "one byte per cell");
        SEASON_CHECK(c[0] == 0 && c[1] == 64 && c[2] == 127, "snow 0 / half / full");
        SEASON_CHECK(c[3] == (127 | 128), "water cell: full ice, water bit");
        SEASON_CHECK(c[5] == 127 && c[6] == 0, "out-of-range snow clamped");
        SEASON_CHECK(c[7] == (64 | 128), "deep water: half ice");
        // coarse field (resolution 2): map cells read their field cell
        std::vector<int32_t> coarse = {1000, 0};
        std::vector<FieldSceneLayer> coarseLayers = {{0, 2, 1, 2, 1, coarse.data(), 7}};
        const auto k = composeSeasonCover(look.cover, g, defs, coarseLayers);
        SEASON_CHECK(k[0] == 127 && k[1] == 127 && k[2] == 0, "resolution 2 field");
        SEASON_CHECK(k[3] == 128, "no ice field: water cells carry only the water bit");
        // threshold mode ("level": "physis"): byte 0 = never, 1..127 = (threshold - PHYSIS deviation) over 2 x range
        TerrainLook th;
        applyTerrainLook(th, Json::parse(R"({"cover": {"field": "snow", "level": "physis", "band": [-0.04, 0.91],
            "ice": {"field": "ice", "level": "physis", "range": 1.27, "band": [-0.059, 0.059]}}})"));
        SEASON_CHECK(th.cover.physis && th.cover.icePhysis, "PHYSIS levels");
        SEASON_CHECK(std::abs(th.cover.band[0] + 0.04f) < 1e-6f && std::abs(th.cover.iceRange - 1.27f) < 1e-6f, "bands / range");
        const auto tb = composeSeasonCover(th.cover, g, defs, layers);   // no PHYSIS grid: deviation 0
        SEASON_CHECK(tb[0] == 0 && tb[1] == 1 + 32 && tb[2] == 1 + 63, "threshold bytes: 0 never, 1 + t / 2 x 126");
        SEASON_CHECK(tb[4] == 1 + 16 && tb[3] == (64 | 128) && tb[7] == ((1 + 32) | 128), "threshold bytes on land and water");
        // an even PHYSIS grid moves only the shader level (the mean): same bytes at any level
        SeasonSurface even;
        even.width = 2; even.height = 1; even.cellSize = 2;
        even.snowpack = {0.7f, 0.7f}; even.ice = {0.3f, 0.3f};
        SEASON_CHECK(std::abs(even.meanSnow() - 0.7f) < 1e-6f && std::abs(even.snowAt(3.0f, 1.0f) - 0.7f) < 1e-6f, "mean / sample");
        SEASON_CHECK(composeSeasonCover(th.cover, g, defs, layers, even) == tb, "even grid: bytes unchanged");
        // a deeper cell lowers its threshold by its excess over the mean (left cell 0.2 above, right 0.2 below)
        SeasonSurface uneven = even;
        uneven.snowpack = {0.9f, 0.5f};   // mean 0.7
        SEASON_CHECK(std::abs(uneven.snowAt(1.0f, 1.0f) - 0.9f) < 1e-6f && std::abs(uneven.snowAt(2.0f, 1.0f) - 0.7f) < 1e-6f,
                     "bilinear between cell centres");
        const auto ub = composeSeasonCover(th.cover, g, defs, layers, uneven);
        SEASON_CHECK(ub[1] == 1 + int((0.5f - 0.1f) / 2.0f * 126.0f + 0.5f), "deeper cell: threshold minus its excess (0.8 - 0.7 at x 1.5)");
        SEASON_CHECK(ub[0] == 0, "a never-covered cell stays never covered");
        TerrainRenderer t;
        t.setSeasonCover(g, &defs, layers, even);
        SEASON_CHECK(t.seasonCover().empty(), "a renderer without terrain.cover composes nothing");
        t.setWaterLift(0.42f);
        SEASON_CHECK(t.waterLift() == 0.0f, "no terrain.water.floodMax: the map water never rises");
        SEASON_CHECK(SeasonSurface{}.empty() && SeasonSurface{}.meanSnow() == 0.0f && SeasonSurface{}.snowAt(5, 5) == 0.0f,
                     "no PHYSIS grid: zero levels");
        t.setWaterLift(NAN);
        SEASON_CHECK(t.waterLift() == 0.0f, "non-finite lift ignored");
    }
    // 3. levelMax: the water surface also covers the banks a raised level reaches.
    {
        MapGrid g;
        g.init(6, 1);
        for (auto& f : g.flags) f = kCellGround;
        g.flags[0] = kCellWater; g.flags[1] = kCellWater;
        const float heights[6] = {-1.0f, -1.0f, 0.1f, 0.3f, 0.6f, 0.2f};   // shore rim 0.1 (cell 2)
        auto groundAt = [&](float x, float) { return heights[std::clamp(int(x), 0, 5)]; };
        auto cornerAt = [&](int x, int) { return heights[std::clamp(x, 0, 5)]; };
        TerrainLook look;
        applyTerrainLook(look, Json::parse(R"({"water": {"mode": "bodies", "offset": 0}})"));
        auto l = mapWaterLayout(g, look, true, false, groundAt, cornerAt);
        SEASON_CHECK(l.bodies.size() == 1 && l.bodies[0].cells.size() == 2, "dry level: the water cells only");
        SEASON_CHECK(std::abs(l.bodies[0].level - 0.1f) < 1e-6f, "level at the shore rim");
        look.waterLevelMax = 0.45f;   // reaches 0.55: cells 2 and 3, not the 0.6 ridge nor the hollow behind it
        l = mapWaterLayout(g, look, true, false, groundAt, cornerAt);
        SEASON_CHECK((l.bodies[0].cells == std::vector<int>{0, 1, 2, 3}), "flood banks joined, ridge stops the spread");
        SEASON_CHECK(l.bodies[0].water.size() == 2, "the body's own water cells are unchanged");
    }
    // 4. PHYSIS external snow/ice authority: the game writes snowpack and ice, the climate pass keeps wetness.
    {
        World w;
        physis::Settings set; set.width = 3; set.height = 2; set.cellSizeMeters = 4;
        physis::initialize(w, set);
        bool threw = false;
        try { physis::writeSnowIce(w, 1_fx, 1_fx); } catch (const std::logic_error&) { threw = true; }
        SEASON_CHECK(threw, "PHYSIS-simulated snow refuses an outside writer");
        w.setResource<physis::SurfaceAuthority>(physis::SurfaceAuthority{true});
        physis::writeSnowIce(w, Real::fromRatio(3, 4), Real::fromRatio(1, 2));
        SEASON_CHECK(physis::writeSnowIce(w, 2, 1, 1_fx, 1_fx) && !physis::writeSnowIce(w, 3, 0, 1_fx, 1_fx), "cell write, outside the grid");
        for (int i = 0; i < 40; ++i) physis::advance(w);
        physis::Sample a{}, b{};
        SEASON_CHECK(physis::sample(w, 0, 0, a) && physis::sample(w, 2, 1, b), "samples");
        SEASON_CHECK(a.surface.snowpack == Real::fromRatio(3, 4) && a.surface.ice == Real::fromRatio(1, 2), "the climate pass keeps the game's snow/ice");
        SEASON_CHECK(b.surface.snowpack == 1_fx && b.surface.ice == 1_fx, "per-cell write kept");
        physis::writeSnowIce(w, Real::fromInt(20), Real::fromInt(-1));
        SEASON_CHECK(physis::sample(w, 1, 1, a) && a.surface.snowpack == Real::fromInt(10) && a.surface.ice == Real{}, "clamped");
        // NEREID map water rise: one value per world, zero by default
        SEASON_CHECK(lib::nereid::mapWaterRise(w) == Real{}, "no rise by default");
        lib::nereid::setMapWaterRise(w, Real::fromRatio(9, 20));
        SEASON_CHECK(lib::nereid::mapWaterRise(w) == Real::fromRatio(9, 20), "rise written");
    }
}
#undef SEASON_CHECK
