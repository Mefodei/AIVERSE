// Ready-made regions for the composite planner (CompositePlanner.h): grid A* / JPS / Theta* on a NavGrid, the
// navigation mesh, circles; and the transitions between regions of a cell grid.
#pragma once
#include <functional>
#include <numeric>
#include <variant>
#include "engine/nav/CircleNavigation.h"
#include "engine/nav/CompositePlanner.h"
#include "engine/nav/GridAnyAngle.h"
#include "engine/nav/GridJumpPoint.h"
#include "engine/nav/GridPathfinding.h"
#include "engine/nav/NavMesh.h"

namespace aiverse::nav {

// Cells <-> world points of a NavGrid: cell (x, y) covers origin + [x, x + 1) * cell along x (world x) and y (world z).
struct CompositeGridFrame {
    Vec2 origin;
    Real cell = Real::fromInt(1);
    Vec2 center(uint32_t x, uint32_t y) const {
        const Real h = cell * Real::fromRatio(1, 2);
        return {origin.x + cell * int64_t(x) + h, origin.y + cell * int64_t(y) + h};
    }
    bool cellOf(const NavGrid& g, Vec2 p, uint32_t& c) const {
        const int64_t x = ((p.x - origin.x) / cell).floorInt(), y = ((p.y - origin.y) / cell).floorInt();
        if (x < 0 || y < 0 || x >= int64_t(g.width) || y >= int64_t(g.height)) return false;
        c = uint32_t(y) * g.width + uint32_t(x);
        return true;
    }
};

// Grid algorithms on the cells of a rectangle [x0, x1) x [y0, y1) of a NavGrid. A* stays inside the rectangle;
// JPS and Theta* search the whole grid within the budget. Costs: grid cost (10 per straight step x cell cost)
// scaled to world units.
struct CompositeGridRegion {
    enum Algorithm : uint8_t { AStar, JumpPoint, ThetaStar };
    const NavGrid& grid;
    CompositeGridFrame frame;
    Algorithm algorithm;
    uint32_t x0, y0, x1, y1;
};
struct CompositeMeshRegion { const Mesh& mesh; Query query{}; };
struct CompositeCircleRegion { const CircleNavigation& nav; uint32_t arcSegments = 16; };
using CompositeRegion = std::variant<CompositeGridRegion, CompositeMeshRegion, CompositeCircleRegion>;

inline bool compositeLeg(const CompositeGridRegion& region, Vec2 a, Vec2 b, uint32_t budget, CompositeLeg& out) {
    const auto& [grid, frame, algorithm, x0, y0, x1, y1] = region;
    const auto contains = [&](uint32_t c) {
        const uint32_t x = c % grid.width, y = c / grid.width;
        return x >= x0 && x < x1 && y >= y0 && y < y1;
    };
    uint32_t ca = 0, cb = 0;
    if (!frame.cellOf(grid, a, ca) || !frame.cellOf(grid, b, cb) || !grid.cost[ca] || !grid.cost[cb]) return false;
    std::vector<uint32_t> cells;
    uint32_t cost = kGridInfinity;
    if (algorithm == CompositeGridRegion::AStar) {
        const auto p = gridAStar(grid, ca, cb, [&](uint32_t c) { return contains(c); });
        cells = p.cells; cost = p.cost;
    } else if (algorithm == CompositeGridRegion::JumpPoint) {
        const auto p = gridJumpPointSearch(grid, ca, cb, budget);
        cells = p.cells; cost = p.cost;
    } else {
        const auto p = gridThetaStar(grid, ca, cb, budget);
        cells = p.vertices; cost = p.cost;
    }
    if (cost == kGridInfinity || cells.empty()) return false;
    out.points.clear();
    out.points.push_back(a);
    for (size_t i = 1; i + 1 < cells.size(); ++i) out.points.push_back(frame.center(cells[i] % grid.width, cells[i] / grid.width));
    out.points.push_back(b);
    out.cost = uint32_t(std::min<int64_t>(0x7fffffff, (int64_t(cost) * q16(frame.cell) / 10) >> 8));
    return true;
}

// Navigation-mesh legs use the region query with a per-leg visit cap.
inline bool compositeLeg(const CompositeMeshRegion& region, Vec2 a, Vec2 b, uint32_t budget, CompositeLeg& out) {
    const auto& [mesh, query] = region;
    Query q = query;
    q.maxVisits = std::min<size_t>(q.maxVisits, budget);
    std::vector<Vec3> pts;
    if (!mesh.findPath({a.x, Real{}, a.y}, {b.x, Real{}, b.y}, q, pts) || pts.empty()) return false;
    out.points.clear();
    out.points.push_back(a);
    for (size_t i = 1; i + 1 < pts.size(); ++i) out.points.push_back(pts[i].xz());
    out.points.push_back(b);
    out.cost = 0;
    return true;
}

// Arcs become points every 1/arcSegments turn.
inline bool compositeLeg(const CompositeCircleRegion& region, Vec2 a, Vec2 b, uint32_t budget, CompositeLeg& out) {
    const auto& nav = region.nav;
    const uint32_t segments = region.arcSegments ? region.arcSegments : 16;
    const CircleRoute r = nav.findPath(a, b, budget);
    if (!r.reached) return false;
    out.points.assign(1, a);
    for (const auto& st : r.steps) {
        if (st.circle != kCircleNone) {
            const NavCircle& c = nav.circles()[st.circle];
            const Real a0 = fxAtan2Turns(st.from.y - c.c.y, st.from.x - c.c.x), a1 = fxAtan2Turns(st.to.y - c.c.y, st.to.x - c.c.x);
            Real d = st.ccw ? a1 - a0 : a0 - a1;
            if (d < Real{}) d = d + Real::fromInt(1);
            const int64_t n = (d * int64_t(segments)).floorInt();
            for (int64_t k = 1; k <= n; ++k) {
                const Real t = Real::fromRatio(k, int64_t(segments));
                if (t >= d) break;
                const Real ang = st.ccw ? a0 + t : a0 - t;
                out.points.push_back({c.c.x + c.r * fxCosTurns(ang), c.c.y + c.r * fxSinTurns(ang)});
            }
        }
        out.points.push_back(st.to);
    }
    out.cost = r.cost;
    return true;
}

// The records borrow grid, mesh and circle data for the lifetime of the queries.
inline void buildComposite(CompositePlanner& planner, std::vector<CompositeRegion> regions,
                           CompositePlanner::RegionOf regionOf, std::vector<CompositeTransition> transitions = {},
                           std::vector<CompositeLink> links = {}) {
    std::vector<uint32_t> selectors(regions.size());
    std::iota(selectors.begin(), selectors.end(), 0u);
    planner.build(std::move(selectors), std::move(regionOf),
        [data = std::move(regions)](uint32_t i, Vec2 a, Vec2 b, uint32_t budget, CompositeLeg& out) {
            return i < data.size() && std::visit([&](const auto& region) {
                return compositeLeg(region, a, b, budget, out);
            }, data[i]);
        }, std::move(transitions), std::move(links));
}

// Transitions between the regions of a cell grid (HPA* entrances): every maximal run of cell pairs that can step
// across a border between two regions gets one crossing at its middle, or two at its ends when it is at least
// `split` long. regionOf(cell) gives the region of a cell, step(a, b) whether a <-> b can be crossed.
inline std::vector<CompositeTransition> compositeGridTransitions(uint32_t w, uint32_t h, const CompositeGridFrame& f,
                                                                 const std::function<uint32_t(uint32_t)>& regionOf,
                                                                 const std::function<bool(uint32_t, uint32_t)>& step, uint32_t split = 6) {
    std::vector<CompositeTransition> out;
    auto emit = [&](uint32_t a, uint32_t b) {
        out.push_back({regionOf(a), regionOf(b), f.center(a % w, a / w), f.center(b % w, b / w), 0});
    };
    // east borders (a = (x, y), b = (x + 1, y)) scanned along y, then south borders scanned along x
    for (int pass = 0; pass < 2; ++pass) {
        const uint32_t outer = pass == 0 ? (w ? w - 1 : 0) : (h ? h - 1 : 0), inner = pass == 0 ? h : w;
        for (uint32_t o = 0; o < outer; ++o) {
            uint32_t runStart = 0, ra = kCompositeNone, rb = kCompositeNone;
            bool inRun = false;
            auto cellsAt = [&](uint32_t i, uint32_t& a, uint32_t& b) {
                a = pass == 0 ? i * w + o : o * w + i;
                b = pass == 0 ? a + 1 : a + w;
            };
            auto flush = [&](uint32_t end) {   // run [runStart, end)
                const uint32_t len = end - runStart;
                uint32_t a = 0, b = 0;
                if (len >= split) {
                    cellsAt(runStart, a, b); emit(a, b);
                    cellsAt(end - 1, a, b); emit(a, b);
                } else { cellsAt(runStart + (len - 1) / 2, a, b); emit(a, b); }
            };
            for (uint32_t i = 0; i <= inner; ++i) {
                uint32_t a = 0, b = 0;
                bool ok = false;
                uint32_t xa = kCompositeNone, xb = kCompositeNone;
                if (i < inner) {
                    cellsAt(i, a, b);
                    xa = regionOf(a); xb = regionOf(b);
                    ok = xa != xb && xa != kCompositeNone && xb != kCompositeNone && step(a, b);
                }
                if (inRun && (!ok || xa != ra || xb != rb)) { flush(i); inRun = false; }
                if (ok && !inRun) { inRun = true; runStart = i; ra = xa; rb = xb; }
            }
        }
    }
    return out;
}

} // namespace aiverse::nav
