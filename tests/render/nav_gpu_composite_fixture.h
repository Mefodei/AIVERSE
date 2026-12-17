#pragma once
#include "nav_gpu_graph_fixture.h"
#include "engine/nav/CompositeRegions.h"

// Composite planner GPU twin: the abstract graph of a query (region legs by grid A*, JPS, Theta* and the navigation
// mesh, grid transitions, an off-mesh link) packed with withLinks and searched by the GPU graph twin must give the
// CPU route cost of CompositePlanner::findPath for every query (and unreachable for the same ones).
namespace aiverse::nav::test {

struct CompositeGridSource final {
    const NavGrid& g;
    explicit CompositeGridSource(const NavGrid& grid) : g(grid) {}
    void spans(int32_t x, int32_t z, std::vector<Span>& out) const { if (g.passable(x, z)) out.push_back({}); }
    bool link(int32_t, int32_t, uint32_t, int32_t x1, int32_t z1, uint32_t) const { return g.passable(x1, z1); }
};

inline void runComposite(gfx::Device& d) {
    if (!GpuGraphSearch::supported(d)) { std::cout << "NAV GPU composite SKIP\n"; return; }
    GpuGraphSearch gs;
    require(gs.initialize(d), "compile graph search kernels", d);
    uint32_t routes = 0, unreachable = 0, nodes = 0, linkRoutes = 0;
    for (uint32_t seed = 1; seed <= 3; ++seed) {
        NavGrid g(64, 48);
        Rng r(900 + seed);
        for (uint32_t i = 0; i < g.cells(); ++i) if (r.next() % 100 < 20) g.cost[i] = 0;
        for (uint32_t y = 0; y < 48; ++y) g.cost[y * 64 + 40] = 0;   // a wall only the link crosses
        const uint32_t la = 10 * 64 + 30, lb = 30 * 64 + 50;
        g.cost[la] = g.cost[lb] = 1;
        CompositeGridFrame f;
        Mesh mesh;
        Config c; c.width = 64; c.depth = 48; c.tile = 16;
        CompositeGridSource src(g);
        require(mesh.build(src, c), "composite mesh build", d);
        CompositeGridRegion r0(g, f, CompositeGridRegion::AStar, 0, 0, 32, 24), r1(g, f, CompositeGridRegion::JumpPoint, 32, 0, 64, 24),
            r2(g, f, CompositeGridRegion::ThetaStar, 0, 24, 32, 48);
        Query mq; mq.margin = Real::fromRatio(1, 4);
        CompositeMeshRegion r3(mesh, mq);
        auto regionOfCell = [](uint32_t cell) { const uint32_t x = cell % 64, y = cell / 64; return (x >= 32 ? 1u : 0u) + (y >= 24 ? 2u : 0u); };
        CompositePlanner p;
        buildComposite(p, {r0, r1, r2, r3}, [&](Vec2 v) { uint32_t cell = 0; return f.cellOf(g, v, cell) ? regionOfCell(cell) : kCompositeNone; },
                compositeGridTransitions(64, 48, f, regionOfCell, [&](uint32_t a, uint32_t b) { return g.cost[a] && g.cost[b]; }));
        p.setLinks({{f.center(la % 64, la / 64), f.center(lb % 64, lb / 64), 0, 3, 0, seed != 2, true}});
        for (int q = 0; q < 12; ++q) {
            const uint32_t a = r.next() % g.cells(), b = r.next() % g.cells();
            if (!g.cost[a] || !g.cost[b]) continue;
            const Vec2 pa = f.center(a % 64, a / 64), pb = f.center(b % 64, b / 64);
            const CompositeQuery cq;
            const auto want = p.findPath(pa, pb, cq);
            auto s = p.prepare(pa, pb, cq);
            const std::string at = "composite seed " + std::to_string(seed) + " query " + std::to_string(q);
            if (s.start == kCompositeNone || s.goal == kCompositeNone) { require(!want.reached, at + " ends", d); continue; }
            const auto pk = packGpuGraph(withLinks(s.graph, s.links), {s.goal});
            Buffers bf(d);
            GpuGraphBuffers gb{bf.upload(pk.first), bf.upload(pk.edges), bf.upload(pk.goals), bf.make(s.graph.size() * 4), bf.make(s.graph.size() * 4), bf.make(16)};
            GpuGraphParams gp{};
            gp.info = {uint32_t(s.graph.size()), uint32_t(pk.edges.size()), uint32_t(pk.goals.size()), 0};
            submit(d, [&] { return gs.encodeInit(d, gb, gp); });
            uint32_t batches = 0;
            for (; batches < 4096; ++batches) {
                submit(d, [&] { return gs.encodeSweeps(d, gb, gp, 32); });
                if (bf.read<uint32_t>(gb.counter, 1)[0] == 0) break;
            }
            require(batches < 4096, at + " GPU graph search converged", d);
            const uint32_t v = bf.read<uint32_t>(gb.values, s.graph.size())[s.start];
            require(want.reached ? v == want.cost : v == GraphFlow::kUnreachable, at + " GPU abstract route cost", d);
            nodes += uint32_t(s.graph.size());
            if (!want.reached) { ++unreachable; continue; }
            ++routes;
            for (const auto& st : want.steps) if (st.kind == CompositeStep::Link) { ++linkRoutes; break; }
        }
    }
    require(routes >= 12, "composite GPU coverage", d);
    gs.shutdown(d);
    std::cout << "NAV GPU composite parity PASS (" << routes << " routes over grid A* / JPS / Theta* / navmesh regions, " << linkRoutes
              << " through the link, " << unreachable << " unreachable, " << nodes << " abstract nodes; GPU graph field equals the CPU route cost)\n";
}

} // namespace aiverse::nav::test
