// Headless runner: bot-vs-bot matches, replay recording and verification for any game project.
//   aiverse_headless --project templates/skirmish [--map maps/valley.json] --seed 7 --record m.rpl
//   aiverse_headless --replay m.rpl
//   aiverse_headless --project templates/skirmish --seed 3 --playtest out/   (agent playtest run; --playtest-report out/)
#include "engine/net/lockstep/Desync.h"
#include "engine/platform/TemplatesDir.h"
#include <algorithm>
#include "engine/data/JsonCompose.h"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "engine/core/Random.h"
#include "engine/sim/Replay.h"
#include "engine/sim/Simulation.h"
#include "engine/game/ComputerPlayer.h"
#include "engine/livepatch/LuaTwinParity.h"
#include "engine/game/GameCore.h"
#include "engine/game/Tiles.h"
#include "engine/game/Script.h"
#include "engine/game/Progression.h"
#include "engine/game/gen/MapGen.h"
#include "engine/game/PlaytestHost.h"

using namespace aiverse;
namespace fs = std::filesystem;

static std::unique_ptr<game::GameCore> makeModule(const std::string& name) {
    if (name == "game" || name == "voxel") return std::make_unique<game::GameCore>();   // voxel worlds run on GameCore (HostSystems.h)
    throw std::runtime_error("unknown module " + name);
}

// Map JSON with tile-map terrain applied (2D games: the tileset decides cell kinds/levels/fields).
static Json loadMap(const std::string& mapPath, const std::string& projectDir) {
    Json map = Json::parseFile(mapPath);
    std::string err;
    auto read = [&](const std::string& p, std::string& out) {
        std::ifstream f(projectDir + "/" + p, std::ios::binary);
        if (!f) return false;
        out.assign(std::istreambuf_iterator<char>(f), {});
        return true;
    };
    if (!game::applyTilesToMap(map, read, &err)) throw std::runtime_error(err);
    return map;
}

// rules.json with the game's scripts embedded (Script.h)
static Json loadRules(const std::string& rulesPath, const Json& map, const std::string& projectDir) {
    Json rules = readComposedJson(rulesPath, fileReader());   // + included files, extends applied
    std::string err;
    auto read = [&](const std::string& p, std::string& out) {
        std::ifstream f(projectDir + "/" + p, std::ios::binary);
        if (!f) return false;
        out.assign(std::istreambuf_iterator<char>(f), {});
        return true;
    };
    if (!game::embedScripts(rules, map, read, &err)) throw std::runtime_error(err);
    return rules;
}

// Script log lines (errors always, prints unless --quiet).
static void attachScriptLog(Simulation& sim, bool quiet) {
    auto* m = sim.module().getIf<game::GameCore>();
    if (!m || !m->scripts()) return;
    for (auto& e : m->scripts()->log()) if (e.error || !quiet) std::printf("[script%s] %s\n", e.error ? " error" : "", e.text.c_str());
    m->scripts()->onLog = [quiet](const game::ScriptLogEntry& e) {
        if (e.error || !quiet) std::printf("[script%s t=%u] %s\n", e.error ? " error" : "", e.tick, e.text.c_str());
    };
}

struct Args {
    std::string project = aiverse::platform::templatesDir(".") + "/skirmish", map, replay, record;
    std::string desyncReport, desyncDiffA, desyncDiffB; uint32_t desyncAt = UINT32_MAX; int desyncDetail = 2; bool desyncState = false;   // lockstep-module L2
    std::string generate, symmetry = "auto", genOut, genParams;   // --generate PRESET: a generated map (template = the map)
    int players = 0;
    uint64_t seed = 1;
    uint32_t maxSeconds = 1800;
    std::string saveFile, loadFile;   // save states (Simulation::serialize)
    uint32_t saveAt = 0;              // seconds
    bool verifyRestore = false;
    bool cowSnapshots = false; // opt-in COW storage during headless rollback validation
    uint32_t restoreAt = 0, restoreTicks = 100; // bounded forward interval, then both restoration paths
    int benchPaths = 0;   // >0: time that many path queries (HPA* vs plain A*) and exit
    int benchClear = 0;   // --bench-nav: clearance (cells) of the queries
    Real benchRatio;     // --bench-ratio: hybrid maze ratio for --bench-nav (default: rules)
    int benchNav = 0;     // >0: compare path modes (grid / navmesh / hybrid) on that many queries + per-tile solver report
    int benchBody = -1;
    std::string checksumLog; // --checksum-log FILE: "tick checksum" every checksum interval (tools/determinism/diff.py)
    std::string tickTimes;  // --tick-times FILE: wall time of every simulation step, "tick microseconds" per line
    bool profile = false;   // --profile: per-system wall time at the end of the match
    int benchGroup = 0;   // >0: spawn that many units of player 1, order them to one far goal, time movement (--bench-flow on|off)
    int benchFlow = -1;   // -1: rules default, 0: off, 1: on (minGroup 1)   // planets: body index for --bench-paths (default: first surface body)
    bool quiet = false;
    bool dump = false;    // print every player's objects by type at the end (data debugging)
    bool luaTwinParity = false;   // --lua-twin-parity: C++ modules against their Lua twins (LivePatch Stage 39)
    uint64_t twinTicks = 1200;    // --twin-ticks N: ticks of the parity run
    bool requireTwins = false;    // --require-twins: a module without native/**/<id>.twin.lua fails the run
    // agent playtest (docs/playtest.md): --playtest DIR plays one observed bot match into DIR; --playtest-report DIR folds DIR/runs
    std::string playtest, playtestReport;
    int difficulty = 1;
    double stuckSeconds = -1, deadEndSeconds = -1, idleSeconds = -1, frozenSeconds = -1;
    bool playtestFrames = true, playtestTwin = true;
};

static void dumpTypes(Simulation& sim) {
    auto* m = sim.module().getIf<game::GameCore>();
    if (m->systems()) { std::printf("  --dump: no unit list, voxel projects run without the grid state\n"); return; }
    for (auto& p : sim.players()) {
        std::map<std::string, int> n;
        sim.world().each<game::Unit, Owner>([&](Entity, game::Unit& u, Owner& o) { if (o.player == p.slot) n[m->rules().types[u.type].id]++; });
        std::printf("  %s:", p.name.c_str());
        for (auto& [k, v] : n) std::printf(" %s=%d", k.c_str(), v);
        std::printf("\n    income:");
        for (size_t r = 0; r < m->rules().resources.size(); ++r)
            std::printf(" %s=%.2f/s", m->rules().resources[r].id.c_str(), sideEconomy(sim.world(), p.slot).income[r].toDouble());
        std::printf("  supply %d/%d", int(sideEconomy(sim.world(), p.slot).supplyUsed.toInt()), int(sideEconomy(sim.world(), p.slot).supplyCap.toInt()));
        if (!m->state(sim).grid.foundation.empty()) {
            int paved = 0;
            for (auto f : m->state(sim).grid.foundation) if (f == p.slot) ++paved;
            std::printf("  concrete %d", paved);
        }
        std::printf("\n");
        sim.world().each<game::Unit, Owner, game::Footprint>([&](Entity, game::Unit& u, Owner& o, game::Footprint& f) {
            if (o.player == p.slot) std::printf("    %s [%d,%d %dx%d]\n", m->rules().types[u.type].id.c_str(), f.x, f.y, f.w, f.h);
        });
        sim.world().each<game::Unit, Owner, Transform, game::Orders>([&](Entity, game::Unit& u, Owner& o, Transform& t, game::Orders& ord) {
            if (o.player != p.slot || !m->rules().types[u.type].worker) return; // workers
            std::printf("    %s at (%.1f, %.1f) order=%d state=%d\n", m->rules().types[u.type].id.c_str(), t.pos.x.toDouble(), t.pos.z.toDouble(),
                        ord.queue.empty() ? -1 : int(ord.queue.front().type), ord.queue.empty() ? -1 : int(ord.queue.front().state));
        });
    }
}

static void status(Simulation& sim) {
    auto* m = sim.module().getIf<game::GameCore>();
    if (m->systems()) return;   // host systems (voxel) run without the grid state
    std::printf("  t=%4us", sim.tick() / sim.tickRate());
    for (auto& p : sim.players()) {
        int units = 0, structs = 0;
        sim.world().each<game::Unit, Owner>([&](Entity, game::Unit& u, Owner& o) {
            if (o.player != p.slot) return;
            if (m->rules().types[u.type].structure) ++structs; else ++units;
        });
        int garrison = 0;
        sim.world().each<game::Garrison, Owner>([&](Entity, game::Garrison& g, Owner& o) { if (o.player == p.slot) garrison += g.count; });
        std::printf(" | %-5s u=%3d s=%2d", p.name.c_str(), units, structs);
        if (garrison) std::printf(" g=%3d", garrison);
        for (size_t r = 0; r < m->rules().resources.size(); ++r)
            std::printf(" %s=%lld", m->rules().resources[r].id.c_str(), (long long)sideEconomy(sim.world(), p.slot).stock[r].toInt());
        if (!p.alive) std::printf(" (out)");
    }
    std::printf("\n");
}

// Path query benchmark: random start/goal pairs on passable ground cells (fixed seed), the same queries with
// the map's pathing mode (HPA* on big maps) and with plain A* (any length, node limit as in the game).
static int benchPaths(Simulation& sim, const Args& a) {
    auto* m = sim.module().getIf<game::GameCore>();
    game::MapGrid& g = m->state(sim).grid;
    const uint8_t layer = game::kLayerGround;
    Random rng(a.seed);
    std::vector<std::pair<Vec3, Vec3>> q;
    if (g.surf) {   // planets: random cell pairs on the same body (the first body with a surface unless --bench-body)
        int body = a.benchBody;
        if (body < 0) for (size_t b = 0; b < g.surf->bodies.size() && body < 0; ++b) if (g.surf->bodies[b].hasSurface()) body = int(b);
        const game::BodyDef& bd = g.surf->bodies[size_t(body)];
        const int N = bd.faceSize;
        for (int tries = 0; int(q.size()) < a.benchPaths && tries < a.benchPaths * 1000; ++tries) {
            const int c0 = g.surf->gridCell(body, int(rng.below(6)), int(rng.below(uint32_t(N))), int(rng.below(uint32_t(N))));
            const int c1 = g.surf->gridCell(body, int(rng.below(6)), int(rng.below(uint32_t(N))), int(rng.below(uint32_t(N))));
            if (g.passable(c0 % g.w, c0 / g.w, layer) && g.passable(c1 % g.w, c1 / g.w, layer)) q.push_back({g.centerOf(c0), g.centerOf(c1)});
        }
        std::printf("Body %s: faceSize %d, %d cells\n", bd.id.c_str(), N, 6 * N * N);
    }
    while (!g.surf && int(q.size()) < a.benchPaths) {
        int x0 = int(rng.below(uint32_t(g.w))), y0 = int(rng.below(uint32_t(g.h))), x1 = int(rng.below(uint32_t(g.w))), y1 = int(rng.below(uint32_t(g.h)));
        if (g.passable(x0, y0, layer) && g.passable(x1, y1, layer)) q.push_back({g.cellCenter(x0, y0), g.cellCenter(x1, y1)});
    }
    auto t0 = std::chrono::steady_clock::now();
    g.updateClearance();
    double clearMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    auto runAll = [&](const char* name, int minCells, int maxNodes = 40000) {
        g.hpaMinCells = minCells;
        g.sphereHpaMinCells = minCells;
        std::vector<Vec3> path;
        int found = 0;
        double total = 0, worst = 0;
        size_t points = 0;
        double length = 0;
        for (auto& [s, e] : q) {
            auto t = std::chrono::steady_clock::now();
            if (g.findPath(s, e, layer, path, maxNodes, 1)) ++found;
            double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
            total += ms; worst = std::max(worst, ms); points += path.size();
            Vec3 p = s;
            for (auto& wp : path) { length += (g.surf ? (wp - p).length() : (wp - p).xz().length()).toDouble(); p = wp; }
        }
        std::printf("%-6s %d queries: found=%d avg=%.2f ms max=%.2f ms waypoints=%zu length=%.0f\n", name, int(q.size()), found, total / double(q.size()), worst, points, length);
    };
    std::printf("Map %dx%d, heightfield=%d, clearance pass %.1f ms\n", g.w, g.h, int(g.hf), clearMs);
    auto t1 = std::chrono::steady_clock::now();
    runAll("hpa", 0);  // first query builds the abstract graph
    std::printf("       (graph build + queries %.0f ms, hpa=%d fallback=%d)\n",
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t1).count(), g.hpaStats[0], g.hpaStats[1]);
    runAll("hpa", 0);
    runAll("astar", 1 << 30);
    runAll("a*full", 1 << 30, g.w * g.h);   // reference: unbounded A* (which goals are reachable at all)
    return 0;
}

// Path mode comparison (docs/nav.md): the same random ground queries with grid A* / HPA*, the navmesh and the
// hybrid; then, per 16x16 tile, which solver answers paths inside the tile faster, bucketed by the tile's
// rectangles-per-cell ratio (what movement.hybrid.mazeRatio thresholds). Wall-clock numbers: diagnostics only.
static int benchNav(Simulation& sim, const Args& a) {
    using clk = std::chrono::steady_clock;
    auto ms = [](clk::time_point t) { return std::chrono::duration<double, std::milli>(clk::now() - t).count(); };
    auto* m = sim.module().getIf<game::GameCore>();
    game::MapGrid& g = m->state(sim).grid;
    if (g.surf) { std::printf("--bench-nav: flat maps only (planets keep the grid / HPA*)\n"); return 2; }
    const uint8_t layer = game::kLayerGround;
    const uint8_t keep = g.pathMode;
    if (a.benchRatio > Real{}) g.hybridMazeRatio = a.benchRatio;
    Random rng(a.seed);
    std::vector<std::pair<Vec3, Vec3>> q;
    for (int tries = 0; int(q.size()) < a.benchNav && tries < a.benchNav * 1000; ++tries) {
        int x0 = int(rng.below(uint32_t(g.w))), y0 = int(rng.below(uint32_t(g.h))), x1 = int(rng.below(uint32_t(g.w))), y1 = int(rng.below(uint32_t(g.h)));
        if (g.passable(x0, y0, layer) && g.passable(x1, y1, layer)) q.push_back({g.cellCenter(x0, y0), g.cellCenter(x1, y1)});
    }
    g.updateClearance();
    std::printf("Map %dx%d, %zu queries (ground layer)\n", g.w, g.h, q.size());
    const char* names[3] = {"grid", "navmesh", "hybrid"};
    for (uint8_t mode = 0; mode < 3; ++mode) {
        g.setPathMode(mode);
        g.navStats[0] = g.navStats[1] = 0;
        auto t = clk::now();
        g.prepareNavMesh(layer);
        const double build = ms(t);
        std::vector<Vec3> path;
        int found = 0;
        double total = 0, worst = 0, length = 0, okMs = 0;
        size_t points = 0;
        for (auto& [s, e] : q) {
            auto t1 = clk::now();
            const bool ok = g.findPath(s, e, layer, path, 40000, a.benchClear);
            const double d = ms(t1);
            if (ok) { ++found; okMs += d; }
            total += d; worst = std::max(worst, d); points += path.size();
            Vec3 p = s;
            for (auto& wp : path) { length += (wp - p).xz().length().toDouble(); p = wp; }
        }
        std::printf("%-8s build %7.1f ms  found=%d avg=%.3f ms (found %.3f, unreachable %.3f) max=%.2f ms waypoints=%zu length=%.0f  (mesh answered %d, fell back %d)\n",
                    names[mode], build, found, total / double(std::max<size_t>(1, q.size())), okMs / std::max(1, found),
                    (total - okMs) / std::max<double>(1, double(q.size()) - found), worst, points, length, g.navStats[0], g.navStats[1]);
        if (mode == game::MapGrid::kPathHybrid) {
            const nav::Mesh* mesh = g.navMeshFor(layer);
            int coarse = 0, open = 0, empty = 0;
            for (size_t i = 0; i < mesh->tileCount(); ++i) { auto ti = mesh->tileInfo(i); if (!ti.spans) ++empty; else (ti.coarse ? coarse : open)++; }
            std::printf("         tiles: %d navmesh, %d grid (maze, ratio > %.2f), %d without ground\n", open, coarse, g.hybridMazeRatio.toDouble(), empty);
        }
    }
    // per tile: grid A* vs navmesh inside the tile (no classification), by rectangles per cell
    g.setPathMode(game::MapGrid::kPathNavMesh);
    nav::Mesh tiles;
    struct GroundSource final {
        const game::MapGrid& g;
        explicit GroundSource(const game::MapGrid& grid) : g(grid) {}
        void spans(int32_t x, int32_t z, std::vector<nav::Span>& out) const { if (g.passable(x, z, game::kLayerGround)) out.push_back({}); }
        bool link(int32_t x0, int32_t z0, uint32_t, int32_t x1, int32_t z1, uint32_t) const {
            return g.canStep(x0, z0, x1, z1, game::kLayerGround) && g.canStep(x1, z1, x0, z0, game::kLayerGround);
        }
    } src(g);
    nav::Config tc; tc.width = g.w; tc.depth = g.h; tc.tile = game::HpaGraph::kC;
    tiles.build(src, tc);
    struct Bucket { int tiles = 0, queries = 0; double grid = 0, nav = 0; };
    const double edges[] = {0.05, 0.1, 0.15, 0.2, 0.25, 0.3, 0.4, 0.5, 1.01};
    Bucket buckets[9];
    std::vector<Vec3> path;
    nav::Query nq; nq.margin = Real::fromRatio(1, 2); nq.yTolerance = Real::fromInt(1 << 20); nq.maxVisits = 4 * 16 * 16;
    const size_t stride = std::max<size_t>(1, tiles.tileCount() / 512);   // big maps: a sample of the tiles
    for (size_t i = 0; i < tiles.tileCount(); i += stride) {
        const auto ti = tiles.tileInfo(i);
        if (ti.spans < 8) continue;
        const double ratio = double(ti.merged) / double(ti.spans);
        int b = 0;
        while (ratio >= edges[b] && b < 8) ++b;
        Bucket& bk = buckets[b];
        ++bk.tiles;
        std::vector<std::pair<Vec3, Vec3>> tq;   // pairs inside the tile, connected through it (grid finds them)
        for (int tries = 0; tq.size() < 12 && tries < 200; ++tries) {
            int x0 = ti.x0 + int(rng.below(uint32_t(ti.w))), y0 = ti.z0 + int(rng.below(uint32_t(ti.d)));
            int x1 = ti.x0 + int(rng.below(uint32_t(ti.w))), y1 = ti.z0 + int(rng.below(uint32_t(ti.d)));
            if (g.passable(x0, y0, layer) && g.passable(x1, y1, layer) && !g.lineWalkable(x0, y0, x1, y1, layer)) tq.push_back({g.cellCenter(x0, y0), g.cellCenter(x1, y1)});
        }
        for (auto& [s, e] : tq) {
            g.setPathMode(game::MapGrid::kPathGrid);
            auto t = clk::now();
            bool gridOk = false, navOk = false;
            for (int r = 0; r < 20; ++r) gridOk = g.findPath(s, e, layer, path, 4 * 16 * 16);
            const double gt = ms(t) / 20;
            t = clk::now();
            for (int r = 0; r < 20; ++r) navOk = tiles.findPath(s, e, nq, path);
            const double nt = ms(t) / 20;
            if (!gridOk || !navOk) continue;   // compare paths both answer within their local budgets
            bk.grid += gt; bk.nav += nt;
            ++bk.queries;
        }
    }
    g.setPathMode(keep);
    std::printf("Per 16x16 tile, paths inside the tile (blocked straight line): rectangles/cell -> avg us grid vs navmesh\n");
    double lo = 0;
    for (int b = 0; b < 9; ++b) {
        const Bucket& bk = buckets[b];
        if (bk.tiles) std::printf("  ratio %.2f-%.2f: %4d tiles, %5d queries  grid %7.2f us  navmesh %7.2f us  -> %s\n", lo, std::min(1.0, edges[b]), bk.tiles, bk.queries,
                                   bk.queries ? 1000 * bk.grid / bk.queries : 0.0, bk.queries ? 1000 * bk.nav / bk.queries : 0.0, bk.nav < bk.grid ? "navmesh" : "grid");
        lo = edges[b];
    }
    return 0;
}

static void printProfile(Simulation& sim) {
    int64_t tot = 0;
    for (size_t i = 0; i < sim.systemCount(); ++i) tot += sim.systemTime(i);
    std::printf("Profile (%u ticks, systems %.0f ms, %.3f ms/tick):\n", sim.tick(), tot / 1e6, sim.tick() ? tot / 1e6 / sim.tick() : 0.0);
    std::vector<size_t> order(sim.systemCount());
    for (size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::sort(order.begin(), order.end(), [&](size_t x, size_t y) { return sim.systemTime(x) > sim.systemTime(y); });
    for (size_t i : order)
        if (sim.systemTime(i) * 200 >= tot)
            std::printf("  %-16s %8.0f ms  %6.3f ms/tick  %5.1f%%\n", sim.systemName(i).c_str(), sim.systemTime(i) / 1e6,
                        sim.systemTime(i) / 1e6 / std::max<uint32_t>(1, sim.tick()), tot ? 100.0 * sim.systemTime(i) / tot : 0.0);
}

// Group movement benchmark: N units of the first mobile combat type of player 1 spread over a block, one move order to
// the far corner (flat) / the antipode (planet). Reports ticks/s, path ms per tick, arrivals and the field cache size.
static int benchGroup(Simulation& sim, const Args& a) {
    auto* m = sim.module().getIf<game::GameCore>();
    auto& gs = m->state(sim);
    game::MapGrid& g = gs.grid;
    int type = -1;
    for (size_t t = 0; t < m->rules().types.size() && type < 0; ++t) {
        const auto& ut = m->rules().types[t];
        if (!ut.structure && ut.speed > Real{} && !(ut.layer & game::kLayerAir) && !ut.weapons.empty() && ut.radius <= Real::fromRatio(1, 2) && !ut.worker) type = int(t);
    }
    if (type < 0) { std::printf("no unit type\n"); return 1; }
    const uint8_t layer = m->rules().types[size_t(type)].pathLayer;
    // start block and goal: flat = corners, planet = face 4 centre -> face 5 centre
    std::vector<int> cells;
    int goal = -1;
    const int side = int(std::ceil(std::sqrt(double(a.benchGroup)) * 1.6));
    if (g.surf) {
        const int body = gs.grid.surf->startBody, N = g.surf->bodies[size_t(body)].faceSize;
        for (int y = 0; y < N && int(cells.size()) < a.benchGroup * 3; ++y)
            for (int x = 0; x < N; ++x) {
                const int c = g.surf->gridCell(body, 4, (N - std::min(side, N)) / 2 + x % std::min(side, N), (N - std::min(side, N)) / 2 + y);
                if (x < std::min(side, N) && g.passable(c % g.w, c / g.w, layer)) cells.push_back(c);
            }
        for (int r = 0; r < N / 2 && goal < 0; ++r) { const int c = g.surf->gridCell(body, 5, N / 2 + r, N / 2); if (g.passable(c % g.w, c / g.w, layer)) goal = c; }
    } else {
        for (int y = 4; y < g.h && int(cells.size()) < a.benchGroup * 3; ++y)
            for (int x = 4; x < 4 + side && x < g.w; ++x) if (g.passable(x, y, layer)) cells.push_back(g.index(x, y));
        // goal well inside the map (a crowd needs room around it), the start block in the opposite corner
        for (int r = g.w / 8; r < g.w / 2 && goal < 0; ++r) if (g.passable(g.w - r, g.h - r, layer)) goal = g.index(g.w - r, g.h - r);
    }
    if (goal < 0 || int(cells.size()) < a.benchGroup) { std::printf("no room for %d units\n", a.benchGroup); return 1; }
    Command c;
    c.player = 1; c.type = game::kCmdMove;
    for (int i = 0; i < a.benchGroup; ++i) {
        const int cell = cells[size_t(i) * cells.size() / size_t(a.benchGroup)];
        c.units.push_back(m->spawn(sim, uint16_t(type), 1, g.centerOf(cell)));
    }
    c.point = g.centerOf(goal);
    const Vec3 goalPos = c.point;
    // arrived = inside the area a crowd of this size occupies (~0.8 x 0.8 units per body) plus a margin
    const Real arriveR = Real::fromRatio(int64_t(std::sqrt(double(a.benchGroup)) * 60) + 600, 100);
    sim.submit(c);
    auto clock = [] { return int64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count()); };
    g.clockNs = clock;
    const uint32_t ticks = a.maxSeconds * sim.tickRate();
    const auto t0 = std::chrono::steady_clock::now();
    size_t peakFields = 0, peakBytes = 0;
    uint32_t done = 0;
    int64_t peakPathNs = 0, movementNs = 0;
    for (uint32_t t = 0; t < ticks; ++t) {
        const int64_t before = g.pathNs, s0 = clock();
        sim.step();
        movementNs += clock() - s0;
        peakPathNs = std::max(peakPathNs, g.pathNs - before);
        peakFields = std::max(peakFields, g.flowCount()); peakBytes = std::max(peakBytes, g.flowBytes());
        if (t % 20 == 0 && a.quiet == false && t % 400 == 0) {
            Real sum{};
            int alive = 0;
            for (Entity e : c.units) if (sim.world().alive(e)) { sum += (sim.world().get<Transform>(e).pos - goalPos).length(); ++alive; }
            std::printf("  t=%3us mean distance to goal %.1f\n", t / sim.tickRate(), alive ? (sum / alive).toDouble() : 0.0);
        }
        if (t % 20 == 0) {
            int near = 0;
            for (Entity e : c.units) if (sim.world().alive(e) && (sim.world().get<Transform>(e).pos - goalPos).length() < arriveR) ++near;
            if (near >= a.benchGroup * 9 / 10 && !done) done = t;
        }
    }
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    int near = 0;
    for (Entity e : c.units) if (sim.world().alive(e) && (sim.world().get<Transform>(e).pos - goalPos).length() < arriveR) ++near;
    if (std::getenv("AIVERSE_BENCH_HIST")) {   // where the stragglers are: distance histogram, moving / stopped
        int hist[12][2] = {};
        for (Entity e : c.units) {
            if (!sim.world().alive(e)) continue;
            const int b = std::min(11, int((sim.world().get<Transform>(e).pos - goalPos).length().toInt() / 10));
            hist[b][sim.world().get<game::Mobile>(e).moving ? 1 : 0]++;
        }
        for (int b = 0; b < 12; ++b) std::printf("  dist %3d-%3d: stopped %d moving %d\n", b * 10, b * 10 + 10, hist[b][0], hist[b][1]);
    }
    (void)movementNs;
    if (a.profile) printProfile(sim);
    std::printf("Group %d x %s on %dx%d%s: %u ticks %.0f ms = %.0f ticks/s | path total %.0f ms, %.3f ms/tick, worst tick %.1f ms | arrived %d/%d (90%% at %.0f s) | fields peak %zu, %.2f MB | %016llx\n",
                a.benchGroup, m->rules().types[size_t(type)].id.c_str(), g.w, g.h, g.surf ? " planet" : "", ticks, ms, ticks / (ms / 1000.0),
                double(g.pathNs) / 1e6, double(g.pathNs) / 1e6 / ticks, double(peakPathNs) / 1e6, near, a.benchGroup, done ? double(done) / sim.tickRate() : -1.0,
                peakFields, double(peakBytes) / 1048576.0, (unsigned long long)sim.checksum());
    return 0;
}

// Snapshots include seat memory. Disk continuations also need the host sidecar.
static bool verifyRestore(Simulation& sim, const std::vector<game::ComputerPlayer>& bots,
                          const SimSnapshot& snapshot, const std::string& bytes,
                          const std::vector<std::string>& savedBots, uint64_t initialHash,
                          const std::vector<uint64_t>& expected, const SimConfig& cfg,
                          const Json& rules, const Json& map) {
    const auto commands = sim.executedCommands();
    std::vector<std::string> finalBots;
    for (const auto& bot : bots) finalBots.push_back(bot.saveState(sim));
    for (int mode=0;mode<3;++mode) {
        const char* name=mode==0 ? "snapshot" : mode==1 ? "serialized" : "fresh serialized";
        std::unique_ptr<Simulation> fresh;
        Simulation* target=&sim;
        if (mode==2) {
            fresh=std::make_unique<Simulation>(cfg,makeModule(sim.module().name()));
            fresh->setup(rules,map);attachScriptLog(*fresh,true);target=fresh.get();
        }
        if (mode==0) target->loadState(snapshot);
        else {
            std::string error;
            if (!target->deserialize(bytes,&error)) { std::printf("Restore FAILED (%s): %s\n",name,error.c_str());return false; }
            for (size_t i = 0; i < bots.size(); ++i)
                if (!bots[i].loadState(*target, savedBots[i])) {
                    std::printf("Restore FAILED (%s): bot %u state\n",name,unsigned(bots[i].player()));
                    return false;
                }
        }
        if (target->checksum()!=initialHash) { std::printf("Restore FAILED (%s): initial checksum\n",name);return false; }
        for (uint64_t checksum:expected) {
            for (auto& bot:bots) bot.update(*target);
            target->step();
            if (target->checksum()!=checksum) { std::printf("Restore DESYNC (%s) at tick %u\n",name,target->tick());return false; }
        }
        if (target->executedCommands() != commands) {
            std::printf("Restore DESYNC (%s): command stream\n",name);
            return false;
        }
        for (size_t i = 0; i < bots.size(); ++i)
            if (bots[i].saveState(*target) != finalBots[i]) {
                std::printf("Restore DESYNC (%s): bot %u state\n",name,unsigned(bots[i].player()));
                return false;
            }
        auto* rm=target->module().getIf<game::GameCore>();
        if (rm && rm->scripts() && rm->scripts()->errorCount()>0) { std::printf("Restore FAILED (%s): script errors\n",name);return false; }
        std::printf("Restore OK (%s): %zu per-tick checks, from tick %u\n",name,expected.size(),snapshot.tick);
    }
    return true;
}

// ---------------------------------------------------------------- agent playtest (docs/playtest.md)
static bool writeBytes(const fs::path& p, const std::vector<uint8_t>& bytes) {
    std::ofstream f(p, std::ios::binary);
    f.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
    return bool(f);
}

static int runPlaytest(Simulation& sim, const Args& a, const SimConfig& cfg, const std::string& module, const std::string& rulesPath,
                       const std::string& mapPath, const Json& rulesJson, const Json& mapJson) {
    const fs::path dir(a.playtest);
    fs::create_directories(dir / "frames");
    fs::create_directories(dir / "replays");
    fs::create_directories(dir / "runs");
    const std::string id = fs::path(mapPath).stem().string() + "-s" + std::to_string(a.seed);
    game::PlaytestMatchOptions o;
    o.seconds = a.maxSeconds;
    o.difficulty = a.difficulty;
    o.module = module; o.rulesPath = rulesPath; o.mapPath = mapPath;
    o.dataHash = hashGameData(rulesPath, mapPath);
    o.observer.passiveSlots = game::passiveSlotsOfMap(mapJson);
    if (a.stuckSeconds > 0) o.observer.stuckSeconds = a.stuckSeconds;
    if (a.deadEndSeconds > 0) o.observer.deadEndSeconds = a.deadEndSeconds;
    if (a.idleSeconds > 0) o.observer.idleSeconds = a.idleSeconds;
    if (a.frozenSeconds > 0) o.observer.frozenSeconds = a.frozenSeconds;
    o.observer.frames = a.playtestFrames;
    if (a.playtestTwin)
        o.makeTwin = [&]() { auto t = std::make_unique<Simulation>(cfg, makeModule(module)); t->setup(rulesJson, mapJson); return t; };
    const fs::path partial = dir / "replays" / (id + ".partial.rpl");
    o.onSecond = [&](Simulation& s, const Replay& rep) {
        // progress for the driver (tools/playtest/playtest.py): the last tick before a hard crash, and a partial replay
        std::printf("Playtest-tick: %u\n", s.tick());
        std::fflush(stdout);
        if (s.tick() % (s.tickRate() * 30) == 0) rep.save(partial.string());
    };
    auto res = game::runPlaytestMatch(sim, a.seed, o, "frames/" + id + "-");
    for (auto& f : res.frames) writeBytes(dir / "frames" / (id + "-" + f.label + ".png"), f.png);
    const fs::path replay = dir / "replays" / (id + ".rpl");
    if (res.replay.save(replay.string())) res.run.set("replay", Json::string("replays/" + id + ".rpl"));
    std::error_code ec;
    fs::remove(partial, ec);
    res.run.set("id", Json::string(id));
    res.run.set("map", Json::string(fs::relative(mapPath, a.project, ec).generic_string()));
    res.run.set("maxSeconds", Json::number(int64_t(a.maxSeconds)));
    std::string repro = "aiverse_headless --project " + a.project + (a.map.empty() ? "" : " --map " + a.map) + " --seed " + std::to_string(a.seed) +
                        " --max-seconds " + std::to_string(a.maxSeconds) + " --playtest " + a.playtest;
    res.run.set("repro", Json::string(repro));
    res.run.set("replayCommand", Json::string("aiverse_headless --replay " + (dir / "replays" / (id + ".rpl")).generic_string()));
    std::ofstream(dir / "runs" / (id + ".json")) << res.run.dump();
    // the runner's usual lines (tools/bots/sweep.py parses them)
    std::printf("Result: winner=%s  %.0f game-s  commands=%lld\n", res.run.getStr("winner").c_str(), res.run["seconds"].toDouble(), (long long)res.run.getInt("commands"));
    for (auto& p : res.run["players"].items())
        std::printf("Player: slot=%lld name=%s team=%lld alive=%d commands=%lld\n", (long long)p.getInt("slot"), p.getStr("name").c_str(), (long long)p.getInt("team"),
                    int(p.getBool("alive")), (long long)p.getInt("commands"));
    std::printf("Checksum: %s\n", res.run.getStr("checksum").c_str());
    bool failed = false;
    for (auto& i : res.run["incidents"].items()) {
        std::printf("Incident: %s t=%.1fs %s\n", i.getStr("kind").c_str(), i["second"].toDouble(), i.getStr("detail").c_str());
        failed = failed || i.getBool("failure");
    }
    std::printf("Playtest: %s class=%s incidents=%zu frames=%zu run=%s\n", id.c_str(), playtest::classify(res.run).c_str(), res.run["incidents"].size(),
                res.frames.size(), (dir / "runs" / (id + ".json")).generic_string().c_str());
    return failed ? 1 : 0;
}

static int playtestReport(const Args& a) {
    const fs::path dir(a.playtestReport);
    std::vector<fs::path> files;
    if (fs::is_directory(dir / "runs"))
        for (auto& e : fs::directory_iterator(dir / "runs")) if (e.path().extension() == ".json") files.push_back(e.path());
    std::sort(files.begin(), files.end());
    std::vector<Json> runs;
    for (auto& f : files) runs.push_back(Json::parseFile(f.string()));
    if (runs.empty()) { std::fprintf(stderr, "--playtest-report: no runs in %s/runs\n", dir.generic_string().c_str()); return 2; }
    const Json summary = playtest::summarize(runs);
    std::ofstream(dir / "summary.json") << summary.dump();
    std::ofstream(dir / "report.md") << playtest::reportMarkdown(summary, runs);
    std::ofstream(dir / "report.html") << playtest::reportHtml(summary, runs);
    std::printf("Playtest report: %s\n%s\n", (dir / "report.html").generic_string().c_str(), summary.getStr("headline").c_str());
    return summary.getBool("failed") ? 1 : 0;
}

static int play(const Args& a) {
    Json manifest = Json::parseFile(a.project + "/game.json");
    std::string rulesPath = a.project + "/" + manifest.getStr("rules", "rules.json");
    std::string mapPath = a.project + "/" + (a.map.empty() ? manifest["maps"][size_t(0)].getStr("file") : a.map);
    std::string module = manifest.getStr("module", "game");

    SimConfig cfg;
    cfg.seed = a.seed;
    Simulation sim(cfg, makeModule(module));
    if (!a.generate.empty()) {
        // the map with a "generate" block is written next to the replay (or the scratch output) so that
        // --replay regenerates exactly the same terrain from the recorded seed
        Json m = Json::parseFile(mapPath);
        Json g = Json::object();
        g.set("preset", Json::string(a.generate));
        g.set("seed", Json::string("match"));
        g.set("players", Json::number(int64_t(a.players > 0 ? a.players : std::max<int>(2, int(m["players"].size())))));
        g.set("symmetry", Json::string(a.symmetry));
        if (!a.genParams.empty()) g.set("params", Json::parse(a.genParams));
        g.set("template", Json::string(fs::relative(mapPath, a.project).generic_string()));
        m.set("generate", g);
        mapPath = (a.record.empty() ? (fs::temp_directory_path() / ("aiverse_gen_" + a.generate + "_" + std::to_string(a.seed) + "_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".json")).string() : a.record + ".map.json");
        std::ofstream(mapPath) << m.dump();
    }
    Json mapJson = loadMap(mapPath, a.project);
    const auto setupT0 = std::chrono::steady_clock::now();
    Json rulesJson = loadRules(rulesPath, mapJson, a.project);
    if (a.benchFlow >= 0) {   // benchmark switch: shared flow fields for every group order (on) or none (off)
        Json ff = Json::object();
        ff.set("minGroup", Json::number(int64_t(a.benchFlow ? 2 : 0)));
        rulesJson.member("movement").set("flowField", ff);
    }
    sim.setup(rulesJson, mapJson);
    if(a.cowSnapshots)sim.world().enableCowSnapshots(true);
    attachScriptLog(sim, a.quiet);
    if (!a.quiet && (a.benchPaths > 0 || mapJson["world"].isObject()))   // planets / benchmarks: setup cost incl. the HPA* graphs
        std::printf("Setup: %.0f ms\n", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - setupT0).count());
    if (auto* rm = sim.module().getIf<game::GameCore>(); rm && rm->generatedMap()) {
        const Json& gm = *rm->generatedMap();
        if (!a.quiet) {
            const Json& gi = gm["generated"];
            std::string size = std::to_string(gm["size"][size_t(0)].integer()) + "x" + std::to_string(gm["size"][size_t(1)].integer());
            if (gm["world"].isObject()) {   // planet maps: bodies and face sizes
                size = gi.getStr("layout");
                for (auto& b : gm["world"]["bodies"].items())
                    if (b.has("faceSize")) size += " " + b.getStr("id") + ":" + std::to_string(b.getInt("faceSize"));
            }
            std::printf("Generated: preset=%s seed=%lld players=%lld symmetry=%s size=%s objects=%zu hash=%016llx\n", gi.getStr("preset").c_str(),
                        (long long)gi.getInt("seed"), (long long)gi.getInt("players"), gi.getStr("symmetry").c_str(), size.c_str(),
                        gm["entities"].size(), (unsigned long long)gen::mapHash(gm));
            if (gi.has("paths")) std::printf("  paths %s  connected=%d\n", gi["paths"].dump(-1).c_str(), int(gi.getBool("connected")));
            for (auto& w : gi["warnings"].items()) std::printf("  warning: %s\n", w.str().c_str());
        }
        if (!a.genOut.empty()) { std::ofstream(a.genOut) << gm.dump(); if (!a.quiet) std::printf("Generated map written: %s\n", a.genOut.c_str()); }
    }
    if (a.maxSeconds == 0) return 0;   // --max-seconds 0: set up (and generate) only

    if (a.profile) sim.setProfileClock([] { return int64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count()); });
    if ((a.benchPaths > 0 || a.benchNav > 0 || a.benchGroup > 0) && sim.module().as<game::GameCore>().systems()) {
        std::fprintf(stderr, "--bench-paths/--bench-nav/--bench-group: not supported on voxel projects (no grid state)\n");
        return 2;
    }
    if (!a.playtest.empty()) return runPlaytest(sim, a, cfg, module, rulesPath, mapPath, rulesJson, mapJson);
    if (a.benchPaths > 0) return benchPaths(sim, a);
    if (a.benchNav > 0) return benchNav(sim, a);
    if (a.benchGroup > 0) return benchGroup(sim, a);
    std::vector<game::ComputerPlayer> bots;
    for (auto& p : sim.players()) bots.emplace_back(p.slot, a.seed);

    Replay rep;
    rep.module = module; rep.rulesPath = rulesPath; rep.mapPath = mapPath;
    rep.dataHash = hashGameData(rulesPath, mapPath);
    rep.seed = a.seed; rep.tickRate = cfg.tickRate; rep.inputDelay = cfg.inputDelayTicks;

    if (!a.loadFile.empty()) {
        std::ifstream f(a.loadFile, std::ios::binary);
        std::string bytes((std::istreambuf_iterator<char>(f)), {}), err;
        if (!sim.deserialize(bytes, &err)) { std::printf("Load failed: %s\n", err.c_str()); return 2; }
        if (!a.quiet) std::printf("Loaded %s: t=%us\n", a.loadFile.c_str(), sim.tick() / sim.tickRate());
        // the bots' own state (waves, routes, timers), saved next to the simulation (agent-ai-terrain)
        if (std::ifstream af(a.loadFile + ".ai", std::ios::binary); af) {
            Json st = Json::parse(std::string((std::istreambuf_iterator<char>(af)), {}));
            for (auto& b : bots) {
                const std::string hex = st.getStr(std::to_string(b.player()), "");
                std::string raw;
                if (hex.size() % 2 || hex.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos) {
                    std::printf("Load failed: bot %u encoding\n", unsigned(b.player()));
                    return 2;
                }
                for (size_t i = 0; i + 1 < hex.size(); i += 2) raw.push_back(char(std::stoi(hex.substr(i, 2), nullptr, 16)));
                if (!hex.empty() && !b.loadState(sim,raw)) { std::printf("Load failed: bot %d state\n", int(b.player())); return 2; }
            }
        }
    }
    std::map<uint16_t, int> ev;
    const uint32_t maxTicks = a.maxSeconds * sim.tickRate();
    if (a.verifyRestore && (a.restoreTicks==0 || a.restoreTicks>100000 || uint64_t(a.restoreAt)*sim.tickRate()+a.restoreTicks>maxTicks || uint64_t(a.restoreAt)*sim.tickRate()<sim.tick())) {
        std::fprintf(stderr,"restore verification requires 1..100000 ticks within the match interval\n");return 2;
    }
    SimSnapshot restoreSnapshot;
    std::vector<std::string> restoreBots;
    std::vector<uint64_t> restoreChecks;
    std::string restoreBytes;
    uint64_t restoreHash=0;
    bool restoreSaved=false,restoreVerified=false;
    std::vector<std::pair<uint32_t, int64_t>> stepTimes;   // --tick-times
    auto t0 = std::chrono::steady_clock::now();
    if (!a.quiet) std::printf("Match: %s  seed=%llu\n", mapPath.c_str(), (unsigned long long)a.seed);
    while (sim.result() == 0 && sim.tick() < maxTicks) {
        if (a.verifyRestore && !restoreSaved && sim.tick()==uint64_t(a.restoreAt)*sim.tickRate()) {
            sim.saveState(restoreSnapshot);restoreBytes=sim.serialize();restoreHash=sim.checksum();restoreSaved=true;
            for (const auto& bot : bots) restoreBots.push_back(bot.saveState(sim));
        }
        for (auto& b : bots) b.update(sim);
        if (!a.tickTimes.empty() || game::luaProfileEnabled()) {
            game::luaProfileTickBegin();
            const auto s0 = std::chrono::steady_clock::now();
            sim.step();
            const int64_t us = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - s0).count();
            game::luaProfileTickEnd(sim.tick(), us);
            if (!a.tickTimes.empty()) stepTimes.emplace_back(sim.tick(), us);
        } else sim.step();
        for (auto& e : sim.events()) ev[e.type]++;
        if (restoreSaved && !restoreVerified) {
            restoreChecks.push_back(sim.checksum());
            if (restoreChecks.size()>=a.restoreTicks || sim.result()!=0) {
                if (!verifyRestore(sim,bots,restoreSnapshot,restoreBytes,restoreBots,restoreHash,restoreChecks,cfg,rulesJson,mapJson)) return 1;
                restoreVerified=true;
            }
        }
        if (sim.tick() % rep.checksumInterval == 0) rep.checksums.emplace_back(sim.tick(), sim.checksum());
        if (!a.quiet && sim.tick() % (sim.tickRate() * 60) == 0) status(sim);
        if (a.saveAt && sim.tick() == a.saveAt * sim.tickRate() && !a.saveFile.empty()) {
            std::string bytes = sim.serialize();
            std::ofstream(a.saveFile, std::ios::binary) << bytes;
            Json st = Json::object();
            for (auto& b : bots) {
                const std::string raw = b.saveState(sim);
                std::string hex;
                static const char* d = "0123456789abcdef";
                for (unsigned char ch : raw) { hex.push_back(d[ch >> 4]); hex.push_back(d[ch & 15]); }
                st.set(std::to_string(b.player()), Json::string(hex));
            }
            std::ofstream(a.saveFile + ".ai", std::ios::binary) << st.dump();
            std::printf("Saved %s: t=%us, %zu bytes, checksum %016llx\n", a.saveFile.c_str(), a.saveAt, bytes.size(), (unsigned long long)sim.checksum());
        }
    }
    if (a.verifyRestore) {
        if (!restoreVerified) { std::fprintf(stderr,"restore verification interval was not reached\n");return 2; }
        auto* rm=sim.module().getIf<game::GameCore>();
        if (rm && rm->scripts() && rm->scripts()->errorCount()>0) { std::fprintf(stderr,"restore verification encountered script errors\n");return 1; }
    }
    double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    rep.endTick = sim.tick();
    rep.finalChecksum = sim.checksum();
    rep.commands = sim.executedCommands();
    if (!a.quiet) status(sim);
    int res = sim.result();
    std::string winner = res == 0 ? "none (time limit)" : res < 0 ? "draw" : "?";
    if (res > 0) for (auto& p : sim.players()) if (p.team == res && p.alive) { winner = p.name; break; }
    std::printf("Result: winner=%s  %.0f game-s  commands=%zu  sim=%.0f ms (%.0fx realtime)\n", winner.c_str(),
                double(sim.tick()) / sim.tickRate(), rep.commands.size(), ms, double(sim.tick()) / sim.tickRate() * 1000.0 / (ms > 0 ? ms : 1));
    {   // per-slot activity (tools/bots/sweep.py): a bot slot with commands=0 never played
        std::vector<size_t> perSlot(sim.players().size() + 1, 0);
        for (auto& c : rep.commands) if (c.player < perSlot.size()) ++perSlot[c.player];
        for (auto& p : sim.players())
            std::printf("Player: slot=%d name=%s team=%d alive=%d commands=%zu\n", int(p.slot), p.name.c_str(), int(p.team), int(p.alive), perSlot[p.slot]);
    }
    std::printf("Events: spawned=%d died=%d attacks=%d trained=%d built=%d gathered=%d captured=%d\n",
                ev[game::kEvSpawned], ev[game::kEvDied], ev[game::kEvAttack], ev[game::kEvTrainDone], ev[game::kEvBuildDone],
                ev[game::kEvGathered], ev[game::kEvCaptured]);
    if (auto* rm = sim.module().getIf<game::GameCore>(); rm && game::raidActive(sim.world()))   // extraction raids
        if (game::raidStore(sim))
            for (const auto& p : game::sidesWith<game::RaidPlayer>(static_cast<const World&>(sim.world())))
                std::printf("Raid receipt: %s\n", p.receipt.empty() ? game::raidReceiptJson(sim, *rm, p).c_str() : p.receipt.c_str());
    if (auto* rm = sim.module().getIf<game::GameCore>(); rm && game::progressionConfig(sim.world()))   // in-match progression
        if (auto* ps = game::progressionStore(sim))
            for (auto& [player, p] : ps->perks.players) {
                std::string perks;
                for (auto& o : p.mods) {
                    auto d = game::progressionRules(sim.world())->defs.perks.find(o.perk);
                    perks += (perks.empty() ? "" : ",") + (d != game::progressionRules(sim.world())->defs.perks.end() && !d->second.key.empty() ? d->second.key : std::to_string(o.perk));
                }
                uint32_t recruits = 0;
                for (auto [slot, n] : p.recruits) if (slot > 0) recruits += n;
                std::printf("Progression: player=%lld level=%u xp=%lld kills=%lld perks=[%s] recruits=%u orbs=%zu\n", (long long)player, p.level, (long long)p.xp,
                            (long long)(size_t(player) < game::sideCount<game::SideProgression>(sim.world()) ? game::sideOf<game::SideProgression>(static_cast<const World&>(sim.world()), size_t(player)).kills : 0), perks.c_str(), recruits, ps->pickups.orbs.size());
            }
    if (a.dump) dumpTypes(sim);
    if (a.profile) printProfile(sim);
    game::luaProfileWrite();
    if (!a.tickTimes.empty()) {
        std::ofstream f(a.tickTimes);
        for (auto& [t, us] : stepTimes) f << t << ' ' << us << '\n';
    }
    if (!a.checksumLog.empty()) {
        std::ofstream f(a.checksumLog);
        f << "# tickRate " << sim.tickRate() << '\n';
        char line[48];
        for (auto& [t, h] : rep.checksums) { std::snprintf(line, sizeof line, "%u %016llx\n", t, (unsigned long long)h); f << line; }
        std::snprintf(line, sizeof line, "%u %016llx\n", rep.endTick, (unsigned long long)rep.finalChecksum); f << line;
    }
    std::printf("Checksum: %016llx\n", (unsigned long long)rep.finalChecksum);
    if (!a.record.empty()) {
        if (!rep.save(a.record)) return 2;
        std::printf("Replay saved: %s\n", a.record.c_str());
    }
    return 0;
}

static std::unique_ptr<Simulation> replaySimulation(const Replay& rep) {
    SimConfig cfg;
    cfg.seed = rep.seed; cfg.tickRate = rep.tickRate; cfg.inputDelayTicks = rep.inputDelay;
    auto sim = std::make_unique<Simulation>(cfg, makeModule(rep.module));
    const std::string dir = fs::path(rep.rulesPath).parent_path().string();
    Json map = loadMap(rep.mapPath, dir);
    sim->setup(loadRules(rep.rulesPath, map, dir), map);
    return sim;
}

// --replay F --desync-report OUT [--at TICK] [--detail 1|2] [--with-state]: this machine's state sections at TICK
// (default: the end of the replay) for desync diagnosis (engine/net/lockstep/Desync.h).
static int desyncReport(const Args& a, const Replay& rep) {
    net::lockstep::DesyncReport r;
    std::string err;
    if (!net::lockstep::captureDesyncFromReplay(rep, a.desyncAt, replaySimulation, r, a.desyncDetail, a.desyncState, &err)) {
        std::fprintf(stderr, "desync report: %s\n", err.c_str()); return 2;
    }
    r.label = fs::path(a.replay).filename().string();
    if (!r.save(a.desyncReport)) { std::fprintf(stderr, "desync report: cannot write %s\n", a.desyncReport.c_str()); return 2; }
    std::printf("Desync report: tick %u, checksum %016llx, %zu sections -> %s\n", r.tick, static_cast<unsigned long long>(r.checksum),
                r.sections.entries.size(), a.desyncReport.c_str());
    return 0;
}

// --desync-diff A B: which state sections differ between two reports (exit 1 when they do).
static int desyncDiff(const Args& a) {
    net::lockstep::DesyncReport ra, rb;
    std::string err;
    if (!ra.load(a.desyncDiffA, &err) || !rb.load(a.desyncDiffB, &err)) { std::fprintf(stderr, "desync diff: %s\n", err.c_str()); return 2; }
    const auto d = net::lockstep::diffDesync(ra, rb);
    std::printf("A: %s (tick %u, %016llx)\nB: %s (tick %u, %016llx)\n%s", ra.label.c_str(), ra.tick,
                static_cast<unsigned long long>(ra.checksum), rb.label.c_str(), rb.tick, static_cast<unsigned long long>(rb.checksum),
                net::lockstep::formatDesyncDiff(d).c_str());
    if (!d.comparable) return 2;
    return d.sections.empty() && !d.checksumsDiffer ? 0 : 1;
}

static int replay(const Args& a) {
    Replay rep;
    std::string err;
    if (!rep.load(a.replay, &err)) { std::fprintf(stderr, "replay: %s\n", err.c_str()); return 2; }
    if (hashGameData(rep.rulesPath, rep.mapPath) != rep.dataHash) { std::fprintf(stderr, "replay: data files changed\n"); return 2; }
    if (!rep.playableHere(&err)) { std::fprintf(stderr, "replay: %s\n", err.c_str()); return 2; }
    if (!a.desyncReport.empty()) return desyncReport(a, rep);
    auto simPtr = replaySimulation(rep);
    Simulation& sim = *simPtr;
    for (auto& c : rep.commands) sim.submit(c);
    size_t ci = 0;
    while (sim.tick() < rep.endTick) {
        sim.step();
        if (ci < rep.checksums.size() && rep.checksums[ci].first == sim.tick()) {
            if (sim.checksum() != rep.checksums[ci].second) { std::printf("DESYNC at tick %u\n", sim.tick()); return 1; }
            ++ci;
        }
    }
    bool ok = sim.checksum() == rep.finalChecksum;
    std::printf("Replay %s: %u ticks, %zu commands, %zu checkpoints\n", ok ? "OK" : "MISMATCH", sim.tick(), rep.commands.size(), ci);
    return ok ? 0 : 1;
}

#include "ActorRunner.h"

// LivePatch Stage 39: every project module with a Lua twin (native/**/<id>.twin.lua) against its C++, same seed and
// bots on both sides; prints "LUA TWIN PARITY {json}" and exits 0 only when the state hash stayed equal every tick.
static int luaTwinParity(const Args& a) {
    Json manifest = Json::parseFile(a.project + "/game.json");
    const std::string rulesPath = a.project + "/" + manifest.getStr("rules", "rules.json");
    const std::string mapPath = a.project + "/" + (a.map.empty() ? manifest["maps"][size_t(0)].getStr("file") : a.map);
    const std::string module = manifest.getStr("module", "game");
    const Json mapJson = loadMap(mapPath, a.project);
    const Json rulesJson = loadRules(rulesPath, mapJson, a.project);
    std::vector<std::string> ids;
    for (const auto& item : rulesJson["nativeModules"].items())
        if (item.isObject() && !item.getStr("id").empty()) ids.push_back(item.getStr("id"));
    const auto twins = livepatch::findLuaTwins(a.project, ids);
    SimConfig cfg;
    cfg.seed = a.seed;
    auto make = [&] {
        auto sim = std::make_unique<Simulation>(cfg, makeModule(module));
        sim->setup(rulesJson, mapJson);
        return sim;
    };
    std::vector<game::ComputerPlayer> bots[2];
    bool botsReady[2] = {false, false};
    auto drive = [&](Simulation& sim, int side) {
        if (!botsReady[side]) {
            for (auto& p : sim.players()) bots[side].emplace_back(p.slot, a.seed);
            botsReady[side] = true;
        }
        for (auto& b : bots[side]) b.update(sim);
    };
    const auto report = livepatch::runLuaTwinParity(make, twins, a.twinTicks, drive);
    const bool ok = report.ok() && (!a.requireTwins || report.missing.empty()) && !report.twinned.empty();
    Json j = report.toJson();
    j.set("ok", Json::fromBool(ok));
    j.set("seed", Json::number(int64_t(a.seed)));
    std::printf("LUA TWIN PARITY %s\n", j.dump(-1).c_str());
    return ok ? 0 : 1;
}

int main(int argc, char** argv) {
    Args a;
    for (int i = 1; i < argc; ++i) {
        std::string k = argv[i];
        auto next = [&]() -> std::string { if (i + 1 >= argc) std::exit(2); return argv[++i]; };
        if (k == "--project") a.project = next();
        else if (k == "--map") a.map = next();
        else if (k == "--seed") a.seed = std::stoull(next());
        else if (k == "--max-seconds") a.maxSeconds = uint32_t(std::stoul(next()));
        else if (k == "--record") a.record = next();
        else if (k == "--save") a.saveFile = next();
        else if (k == "--save-at") a.saveAt = uint32_t(std::stoul(next()));
        else if (k == "--load") a.loadFile = next();
        else if (k == "--cow-snapshots") a.cowSnapshots = true;
        else if (k == "--verify-restore-at") { a.verifyRestore=true;a.restoreAt=uint32_t(std::stoul(next())); }
        else if (k == "--verify-restore-ticks") { a.verifyRestore=true;a.restoreTicks=uint32_t(std::stoul(next())); }
        else if (k == "--replay") a.replay = next();
        else if (k == "--desync-report") a.desyncReport = next();
        else if (k == "--at") a.desyncAt = uint32_t(std::stoul(next()));
        else if (k == "--detail") a.desyncDetail = std::stoi(next()) >= 2 ? 2 : 1;
        else if (k == "--with-state") a.desyncState = true;
        else if (k == "--desync-diff") { a.desyncDiffA = next(); a.desyncDiffB = next(); }
        else if (k == "--quiet") a.quiet = true;
        else if (k == "--lua-twin-parity") a.luaTwinParity = true;
        else if (k == "--twin-ticks") a.twinTicks = std::stoull(next());
        else if (k == "--require-twins") a.requireTwins = true;
        else if (k == "--profile") a.profile = true;
        else if (k == "--tick-times") a.tickTimes = next();
        else if (k == "--checksum-log") a.checksumLog = next();
        else if (k == "--dump") a.dump = true;
        else if (k == "--bench-paths") a.benchPaths = std::stoi(next());
        else if (k == "--bench-nav") a.benchNav = std::stoi(next());
        else if (k == "--bench-clear") a.benchClear = std::stoi(next());
        else if (k == "--bench-ratio") a.benchRatio = Real::parse(next());
        else if (k == "--bench-body") a.benchBody = std::stoi(next());
        else if (k == "--bench-group") a.benchGroup = std::stoi(next());
        else if (k == "--bench-flow") a.benchFlow = next() == "on" ? 1 : 0;
        else if (k == "--planet-hpa") {
#if defined(_WIN32)
            _putenv_s("AIVERSE_PLANET_HPA", next() == "off" ? "0" : "1");
#else
            setenv("AIVERSE_PLANET_HPA", next() == "off" ? "0" : "1", 1);
#endif
        }   // force planet HPA* on / off
        else if (k == "--generate") a.generate = next();
        else if (k == "--players") a.players = std::stoi(next());
        else if (k == "--symmetry") a.symmetry = next();
        else if (k == "--gen-params") a.genParams = next();
        else if (k == "--gen-out") a.genOut = next();
        else if (k == "--playtest") a.playtest = next();
        else if (k == "--playtest-report") a.playtestReport = next();
        else if (k == "--difficulty") a.difficulty = std::stoi(next());
        else if (k == "--stuck-seconds") a.stuckSeconds = std::stod(next());
        else if (k == "--dead-end-seconds") a.deadEndSeconds = std::stod(next());
        else if (k == "--idle-seconds") a.idleSeconds = std::stod(next());
        else if (k == "--frozen-seconds") a.frozenSeconds = std::stod(next());
        else if (k == "--no-frames") a.playtestFrames = false;
        else if (k == "--no-twin") a.playtestTwin = false;
        else { std::printf("usage: aiverse_headless --project DIR [--map FILE] [--seed N] [--record F] [--save F --save-at S] [--load F] [--tick-times F] [--checksum-log F] [--verify-restore-at S --verify-restore-ticks N] [--generate PRESET [--players N] [--symmetry S] [--gen-params JSON] [--gen-out F]] [--lua-twin-parity [--twin-ticks N] [--require-twins]] [--playtest DIR [--difficulty 0|1|2] [--stuck-seconds S] [--dead-end-seconds S] [--idle-seconds S] [--frozen-seconds S] [--no-frames] [--no-twin]] | --playtest-report DIR | --replay F [--desync-report OUT [--at TICK] [--detail 1|2] [--with-state]] | --desync-diff A B\n"); return 2; }
    }
    if (a.verifyRestore && (!a.replay.empty() || a.benchPaths>0 || a.benchNav>0 || a.benchGroup>0 || a.maxSeconds==0)) { std::fprintf(stderr,"restore verification requires a normal match\n");return 2; }
    if (!a.desyncDiffA.empty()) return desyncDiff(a);
    if (!a.playtestReport.empty()) { try { return playtestReport(a); } catch (const std::exception& e) { std::fprintf(stderr, "error: %s\n", e.what()); return 2; } }
    try {
        if(a.replay.empty()&&Json::parseFile(a.project+"/game.json").getStr("module","game")=="actor")return playFps(a);
        if(a.luaTwinParity)return luaTwinParity(a);
        return a.replay.empty() ? play(a) : replay(a);
    }
    catch (const std::exception& e) { std::fprintf(stderr, "error: %s\n", e.what()); return 2; }
}
