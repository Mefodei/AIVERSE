// NAV composite planner: different algorithms for different parts of one map. Checks: grid quadrants solved by
// grid A*, JPS, Theta* and the navigation mesh joined by grid transitions (reachability equals a whole-grid A*,
// every segment walkable, costs between the straight distance and the grid path, abstract A* equals Dijkstra);
// a grid region next to an open field of circles; off-mesh links (teleport, disabled, one-way); a dirty region
// recomputed after an edit equals a fresh planner; string pulling across regions keeps link ends.
// Standalone (headers + Fixed.cpp, FixedMath.cpp).
#include "engine/nav/CompositeRegions.h"
#include <type_traits>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <set>

using namespace aiverse;
using namespace aiverse::nav;

static int failures = 0;
#define CHECK(cond) do{if(!(cond)){++failures;std::fprintf(stderr,"FAIL %s:%d %s\n",__FILE__,__LINE__,#cond);if(failures>30)std::exit(1);}}while(0)

namespace {
Real fx(int a, int b = 1) { return Real::fromRatio(a, b); }
struct Rng { uint64_t s; explicit Rng(uint64_t v) : s(v * 0x9e3779b97f4a7c15ull + 7) {} uint32_t next() { s ^= s << 13; s ^= s >> 7; s ^= s << 17; return uint32_t(s >> 11); } };
double D(Real f) { return f.toDouble(); }

struct GridSource final {
    const NavGrid& g;
    explicit GridSource(const NavGrid& grid) : g(grid) {}
    void spans(int32_t x, int32_t z, std::vector<Span>& out) const { if (g.passable(x, z)) out.push_back({}); }
    bool link(int32_t, int32_t, uint32_t, int32_t x1, int32_t z1, uint32_t) const { return g.passable(x1, z1); }
};
bool walkable(const NavGrid& g, Vec2 a, Vec2 b) {
    for (int s = 0; s <= 64; ++s) {
        const Vec2 p = a + (b - a) * Real::fromRatio(s, 64);
        // a point on a cell border may touch a wall: it is fine when a cell it touches is open
        const int x = int(p.x.floorInt()), y = int(p.y.floorInt());
        const bool bx = (q16(p.x) & 0xffff) == 0, by = (q16(p.y) & 0xffff) == 0;
        bool ok = false;
        for (int dx = bx ? -1 : 0; dx <= 0 && !ok; ++dx)
            for (int dy = by ? -1 : 0; dy <= 0 && !ok; ++dy) ok = g.passable(x + dx, y + dy);
        if (!ok) return false;
    }
    return true;
}

// 64 x 48 grid with random walls; quadrants: 0 grid A*, 1 JPS, 2 Theta*, 3 navmesh.
struct Quad {
    NavGrid g{64, 48};
    CompositeGridFrame f;
    Mesh mesh;
    CompositePlanner p;
    static uint32_t regionOfCell(uint32_t c) { const uint32_t x = c % 64, y = c / 64; return (x >= 32 ? 1u : 0u) + (y >= 24 ? 2u : 0u); }
    std::vector<CompositeTransition> transitions() const {
        return compositeGridTransitions(64, 48, f, regionOfCell, [&](uint32_t a, uint32_t b) { return g.cost[a] && g.cost[b]; });
    }
    explicit Quad(uint32_t seed) {
        Rng r(seed);
        for (uint32_t i = 0; i < g.cells(); ++i) if (r.next() % 100 < 18) g.cost[i] = 0;
        for (uint32_t y = 4; y < 40; ++y) g.cost[y * 64 + 20] = 0;   // a long wall in the A* quadrant
        Config c; c.width = 64; c.depth = 48; c.tile = 16;
        GridSource src(g);
        mesh.build(src, c);
        CompositeGridRegion r0{g, f, CompositeGridRegion::AStar, 0, 0, 32, 24};
        CompositeGridRegion r1{g, f, CompositeGridRegion::JumpPoint, 32, 0, 64, 24};
        CompositeGridRegion r2{g, f, CompositeGridRegion::ThetaStar, 0, 24, 32, 48};
        Query q; q.margin = Real::fromRatio(1, 4);
        CompositeMeshRegion r3{mesh, q};
        buildComposite(p, {r0, r1, r2, r3}, [&](Vec2 v) { uint32_t c2 = 0; return f.cellOf(g, v, c2) ? regionOfCell(c2) : kCompositeNone; }, transitions());
    }
};

void quadrants() {
    uint32_t routes = 0, unreach = 0, mismatch = 0;
    std::set<uint32_t> used;
    double worst = 0;
    for (uint32_t seed = 1; seed <= 6; ++seed) {
        Quad Q(seed);
        Rng r(seed + 100);
        for (int t = 0; t < 40; ++t) {
            const uint32_t a = r.next() % Q.g.cells(), b = r.next() % Q.g.cells();
            if (!Q.g.cost[a] || !Q.g.cost[b]) continue;
            const Vec2 pa = Q.f.center(a % 64, a / 64), pb = Q.f.center(b % 64, b / 64);
            CompositeQuery cq;
            const auto path = Q.p.findPath(pa, pb, cq);
            const auto ref = gridAStar(Q.g, a, b);
            if (path.reached != ref.found()) ++mismatch;
            if (!path.reached) { ++unreach; continue; }
            ++routes;
            CHECK(path.points.front() == pa && path.points.back() == pb);
            for (const auto& st : path.steps)
                for (uint32_t i = st.first + 1; i <= st.last; ++i)
                    if (!walkable(Q.g, path.points[i - 1], path.points[i])) {
                        std::fprintf(stderr, "kind %d region %u (%.3f,%.3f)-(%.3f,%.3f)\n", int(st.kind), st.region, D(path.points[i - 1].x), D(path.points[i - 1].y), D(path.points[i].x), D(path.points[i].y));
                        CHECK(false);
                    }
            uint32_t sum = 0;
            for (const auto& st : path.steps) { sum += st.cost; if (st.kind == CompositeStep::Leg) used.insert(st.region); }
            CHECK(sum == path.cost);
            const double straight = std::hypot(D(pb.x) - D(pa.x), D(pb.y) - D(pa.y)) * 256;
            CHECK(path.cost + 1 >= straight);
            if (ref.found()) worst = std::max(worst, double(path.cost) / (double(ref.cost) * 25.6 + 1));
            // abstract A* = Dijkstra over the same graph
            auto s = Q.p.prepare(pa, pb, cq);
            const auto dj = findGraphDijkstra(withLinks(s.graph, s.links), s.start, s.goal, 1u << 20);
            CHECK(dj.reached && dj.cost == path.cost);
        }
    }
    CHECK(routes > 120 && used.size() == 4 && mismatch * 50 <= routes && worst < 1.5);
    std::printf("composite quadrants PASS (%u routes, %u unreachable, %u reachability differences from whole-grid A*, %zu algorithms, worst cost / grid A* %.3f)\n",
                routes, unreach, mismatch, used.size(), worst);
}

void links() {
    Quad Q(9);
    // wall off column 40..41 fully: the JPS quadrant's east side is reachable from the west only through the link
    for (uint32_t y = 0; y < 48; ++y) { Q.g.cost[y * 64 + 40] = 0; Q.g.cost[y * 64 + 41] = 0; }
    Q.g.cost[5 * 64 + 5] = 1; Q.g.cost[5 * 64 + 50] = 1; Q.g.cost[10 * 64 + 8] = 1; Q.g.cost[10 * 64 + 55] = 1;
    { GridSource src(Q.g); Q.mesh.markDirty(0, 0, 63, 47); CHECK(Q.mesh.refresh(src)); }
    for (uint32_t i = 0; i < 4; ++i) Q.p.markDirty(i);
    Q.p.setTransitions(Q.transitions());
    const Vec2 a = Q.f.center(5, 5), b = Q.f.center(50, 5);
    CHECK(!Q.p.findPath(a, b).reached);
    Q.p.setLinks({{Q.f.center(8, 10), Q.f.center(55, 10), 0, 1, 256, false, true}});
    auto p = Q.p.findPath(a, b);
    uint32_t used = 0;
    for (const auto& st : p.steps) used += st.kind == CompositeStep::Link;
    CHECK(p.reached && used == 1);
    // smoothing keeps both link ends
    CompositeQuery sq;
    sq.lineOfSight = [&](Vec2 x, Vec2 y) { return walkable(Q.g, x, y); };
    const auto sm = Q.p.findPath(a, b, sq);
    bool from = false, to = false;
    for (auto v : sm.points) { from |= v == Q.f.center(8, 10); to |= v == Q.f.center(55, 10); }
    CHECK(sm.reached && from && to && sm.points.size() <= p.points.size());
    Q.p.setLinkEnabled(0, false);
    CHECK(!Q.p.findPath(a, b).reached);
    Q.p.setLinkEnabled(0, true);
    CHECK(!Q.p.findPath(b, a).reached);   // one-way
    std::printf("composite off-mesh links PASS (cost %u, %zu points, %zu smoothed)\n", p.cost, p.points.size(), sm.points.size());
}

void dirtyRegion() {
    Quad Q(4);
    Rng r(77);
    std::vector<std::pair<Vec2, Vec2>> qs;
    while (qs.size() < 30) {
        const uint32_t a = r.next() % Q.g.cells(), b = r.next() % Q.g.cells();
        if (Q.g.cost[a] && Q.g.cost[b]) qs.push_back({Q.f.center(a % 64, a / 64), Q.f.center(b % 64, b / 64)});
    }
    for (auto& [a, b] : qs) Q.p.findPath(a, b);   // fill the cache
    const size_t cached = Q.p.cachedLegs();
    for (uint32_t y = 2; y < 22; ++y) Q.g.cost[y * 64 + 44] = 0;   // edit inside region 1 (JPS)
    Q.p.markDirty(1);
    Q.p.setTransitions(Q.transitions());
    Quad F(4);
    for (uint32_t y = 2; y < 22; ++y) F.g.cost[y * 64 + 44] = 0;
    F.p.setTransitions(F.transitions());
    F.p.markDirty(1);
    uint32_t same = 0;
    for (auto& [a, b] : qs) {
        const auto x = Q.p.findPath(a, b), y = F.p.findPath(a, b);
        CHECK(x.reached == y.reached && x.cost == y.cost && x.points == y.points);
        same += x.cost == y.cost;
    }
    CHECK(cached > 0);
    std::printf("composite dirty region PASS (%zu cached legs before the edit, %u routes equal a fresh planner)\n", cached, same);
}

void circlesField() {
    // west: grid A* with walls (x < 24); east: an open field of circles (x >= 24); transitions every 2 units on x = 24
    NavGrid g(24, 32);
    Rng r(5);
    for (uint32_t i = 0; i < g.cells(); ++i) if (r.next() % 100 < 15) g.cost[i] = 0;
    CompositeGridFrame f;
    CompositeGridRegion west(g, f, CompositeGridRegion::AStar, 0, 0, 24, 32);
    std::vector<NavCircle> cs;
    for (int i = 0; i < 14; ++i) cs.push_back({{fx(27 + int(r.next() % 30)), fx(1 + int(r.next() % 30))}, fx(1 + int(r.next() % 3), 2)});
    CircleNavigation circ;
    CircleNavConfig cfg; cfg.agentRadius = fx(1, 4);
    CHECK(circ.build(cs, cfg));
    CompositeCircleRegion east(circ);
    std::vector<CompositeTransition> ts;
    for (int y = 0; y < 32; y += 2) {
        if (!g.passable(23, y)) continue;
        const Vec2 in = f.center(23, uint32_t(y)), out{fx(24) + fx(1, 2), in.y};
        if (circle_detail::insideAny(circ.circles(), out, cfg.skin)) continue;
        ts.push_back({0, 1, in, out, 0});
    }
    CompositePlanner p;
    buildComposite(p, {west, east}, [](Vec2 v) { return v.x < fx(0) || v.y < fx(0) || v.y >= fx(32) || v.x >= fx(60) ? kCompositeNone : v.x < fx(24) ? 0u : 1u; }, ts);
    uint32_t routes = 0, arcsSeen = 0;
    for (int t = 0; t < 60; ++t) {
        const uint32_t a = r.next() % g.cells();
        if (!g.cost[a]) continue;
        const Vec2 pa = f.center(a % 24, a / 24), pb{fx(26 + int(r.next() % 32)), fx(int(r.next() % 32)) + fx(1, 2)};
        if (circle_detail::insideAny(circ.circles(), pb, cfg.skin)) continue;
        const auto path = p.findPath(pa, pb);
        if (!path.reached) continue;
        ++routes;
        bool crossed = false;
        for (const auto& st : path.steps) crossed |= st.kind == CompositeStep::Cross;
        CHECK(crossed);
        for (size_t i = 1; i < path.points.size(); ++i) {
            const Vec2 u = path.points[i - 1], v = path.points[i];
            if (u.x < fx(24) && v.x < fx(24)) CHECK(walkable(g, u, v));
            else if (u.x >= fx(24) && v.x >= fx(24)) {
                // arc chords may cut the circle by its sagitta: test against circles shrunk by 1/16
                std::vector<NavCircle> shrunk = circ.circles();
                for (auto& c : shrunk) c.r = c.r - fx(1, 16);
                CHECK(circle_detail::segmentClear(shrunk, u, v, Real{}));
            }
        }
        for (const auto& st : path.steps) arcsSeen += st.kind == CompositeStep::Leg && st.region == 1 && st.last > st.first + 1;
    }
    CHECK(routes > 20);
    std::printf("composite grid + circles PASS (%u routes, %u circle legs with arcs/tangents)\n", routes, arcsSeen);
}
} // namespace

int main() {
    static_assert(Source<GridSource> && !std::is_polymorphic_v<GridSource>);
    static_assert(std::is_aggregate_v<CompositeGridRegion> && std::is_aggregate_v<CompositeMeshRegion> &&
                  std::is_aggregate_v<CompositeCircleRegion>);
    // Changing a selector invalidates both successful and failed cached legs.
    CompositePlanner plan;
    plan.build({0}, [](Vec2) { return 0u; },
        [](uint32_t selector, Vec2 a, Vec2 b, uint32_t, CompositeLeg& out) {
            out.points = {a,b};
            return selector == 0;
        });
    const Vec2 start{fx(1),fx(2)}, end{fx(3),fx(2)};
    CHECK(plan.findPath(start, end).reached);
    plan.setRegion(0, 1);
    CHECK(!plan.findPath(start, end).reached);
    plan.setRegion(0, 0);
    CHECK(plan.findPath(start, end).reached);
    quadrants();
    links();
    dirtyRegion();
    circlesField();
    if (failures) { std::fprintf(stderr, "nav_composite: %d failures\n", failures); return 1; }
    std::printf("nav_composite PASS\n");
    return 0;
}
