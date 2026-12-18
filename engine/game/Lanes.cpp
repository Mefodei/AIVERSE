// Movement lanes: for every pair of garrison buildings an A* path around
// obstacles and buildings is smoothed into a fixed-point Catmull-Rom spline and sampled into a
// polyline; parallel lanes are offset left/right of it (pulled back where they would hit an
// obstacle). Units sent between buildings are spread over the lanes round-robin and follow their
// lane strictly. Lanes regenerate when buildings or obstacles change.
#include "Internal.h"
#include "engine/core/CurveKernels.h"
#include "engine/core/HashPrimitives.h"
#include <algorithm>

namespace aiverse::game {
using namespace detail;

namespace {
Vec3 catmullRom(Vec3 p0, Vec3 p1, Vec3 p2, Vec3 p3, Real t) {
    Real t2 = t * t, t3 = t2 * t;
    auto axis = [&](Real a, Real b, Real c, Real d) {
        return curveCatmullRomPoly2(a, b, c, d, t, t2, t3) / 2;
    };
    return {axis(p0.x, p1.x, p2.x, p3.x), Real{}, axis(p0.z, p1.z, p2.z, p3.z)};
}

// Planets: the same spline in 3D (body-local control points), y kept.
Vec3 catmullRom3(Vec3 p0, Vec3 p1, Vec3 p2, Vec3 p3, Real t) {
    Real t2 = t * t, t3 = t2 * t;
    auto axis = [&](Real a, Real b, Real c, Real d) {
        return curveCatmullRomPoly2(a, b, c, d, t, t2, t3) / 2;
    };
    return {axis(p0.x, p1.x, p2.x, p3.x), axis(p0.y, p1.y, p2.y, p3.y), axis(p0.z, p1.z, p2.z, p3.z)};
}

// Planets: ring cell around a footprint (a rect inside one face) closest to a point, across seams.
Vec3 exitCellSphere(const MapGrid& g, const Footprint& f, Vec3 toward) {
    Vec3 best = g.centerOf(g.index(f.x + f.w / 2, f.y + f.h / 2));
    Real bestD{};
    bool found = false;
    for (int y = f.y - 1; y <= f.y + f.h; ++y)
        for (int x = f.x - 1; x <= f.x + f.w; ++x) {
            bool edge = x == f.x - 1 || x == f.x + f.w || y == f.y - 1 || y == f.y + f.h;
            if (!edge) continue;
            const int xc = std::clamp(x, f.x, f.x + f.w - 1), yc = std::clamp(y, f.y, f.y + f.h - 1);
            const int c = g.offsetCell(g.index(xc, yc), x - xc, y - yc);
            if (c < 0 || !g.passable(c % g.w, c / g.w, kLayerGround)) continue;
            Vec3 p = g.centerOf(c);
            Real d = (p - toward).length();
            if (!found || d < bestD) { best = p; bestD = d; found = true; }
        }
    return best;
}

// Ring cell around a footprint closest to a point (deterministic: lowest index on ties).
Vec3 exitCell(const MapGrid& g, const Footprint& f, Vec3 toward) {
    if (g.surf) return exitCellSphere(g, f, toward);
    Vec3 best = g.cellCenter(f.x + f.w / 2, f.y + f.h / 2);
    Real bestD{};
    bool found = false;
    for (int y = f.y - 1; y <= f.y + f.h; ++y)
        for (int x = f.x - 1; x <= f.x + f.w; ++x) {
            bool edge = x == f.x - 1 || x == f.x + f.w || y == f.y - 1 || y == f.y + f.h;
            if (!edge || !g.passable(x, y, kLayerGround)) continue;
            Vec3 c = g.cellCenter(x, y);
            Real d = (c - toward).xz().length();
            if (!found || d < bestD) { best = c; bestD = d; found = true; }
        }
    return best;
}
} // namespace

std::vector<int> connectingLanes(const World& w, Entity a, Entity b) {
    auto* gs = w.resourceConst<GameState>();
    std::vector<int> out;
    // SIMD: exempt — endpoint matching selects indices for a stable, offset-ordered list.
    // GPU-TWIN: exempt — existing sparse lookup for an individual route query.
    for (size_t i = 0; i < laneNetwork(w).lanes.size(); ++i) {
        const Lane& l = laneNetwork(w).lanes[i];
        if ((l.a == a && l.b == b) || (l.a == b && l.b == a)) out.push_back(int(i));
    }
    std::stable_sort(out.begin(), out.end(), [&](int x, int y) { return std::abs(laneNetwork(w).lanes[size_t(x)].offset) < std::abs(laneNetwork(w).lanes[size_t(y)].offset); });
    return out;
}

std::vector<int> GameCore::lanesBetween(Simulation& sim, Entity a, Entity b) const {
    return connectingLanes(sim.world(), a, b);
}

void GameCore::rebuildLanes(Simulation& sim) {
    World& w = sim.world();
    GameState& gs = state(sim);
    MapGrid& g = gs.grid;
    laneNetwork(w).lanes.clear();
    std::vector<Entity> nodes;
    w.each<Garrison, Footprint>([&](Entity e, Garrison&, Footprint&) { nodes.push_back(e); });
    const Real spacing = rules_->lanes.spacing;
    if (g.surf) { rebuildLanesSphere(sim, nodes); return; }
    for (size_t i = 0; i < nodes.size(); ++i)
        for (size_t j = i + 1; j < nodes.size(); ++j) {
            Entity a = nodes[i], b = nodes[j];
            Vec3 ca = w.get<Transform>(a).pos, cb = w.get<Transform>(b).pos;
            Vec3 sa = exitCell(g, w.get<Footprint>(a), cb), sb = exitCell(g, w.get<Footprint>(b), ca);
            std::vector<Vec3> route;
            g.findPath(sa, sb, kLayerGround, route);
            std::vector<Vec3> ctrl{flat(ca), sa};
            for (auto& p : route) if ((p - ctrl.back()).xz().length() > Real::fromRatio(1, 4)) ctrl.push_back(flat(p));
            if ((sb - ctrl.back()).xz().length() > Real::fromRatio(1, 4)) ctrl.push_back(sb);
            ctrl.push_back(flat(cb));
            // spline through the control points, ~2 samples per cell
            std::vector<Vec3> main;
            for (size_t k = 0; k + 1 < ctrl.size(); ++k) {
                Vec3 p0 = ctrl[k ? k - 1 : 0], p1 = ctrl[k], p2 = ctrl[k + 1], p3 = ctrl[std::min(k + 2, ctrl.size() - 1)];
                int n = std::max<int>(1, int(((p2 - p1).xz().length() * 2).toInt()));
                for (int s = 0; s < n; ++s) main.push_back(catmullRom(p0, p1, p2, p3, Real::fromInt(s) / n));
            }
            main.push_back(flat(cb));
            for (int off = -rules_->lanes.left; off <= rules_->lanes.right; ++off) {
                Lane lane{a, b, off, {}};
                lane.points.reserve(main.size());
                for (size_t k = 0; k < main.size(); ++k) {
                    if (off == 0 || k == 0 || k + 1 == main.size()) { lane.points.push_back(main[k]); continue; }
                    Vec3 t = main[std::min(k + 1, main.size() - 1)] - main[k - 1];
                    Real tl = t.xz().length();
                    if (tl <= Real{}) { lane.points.push_back(main[k]); continue; }
                    Vec3 right{-t.z / tl, Real{}, t.x / tl};
                    // ease in/out near the buildings so lanes fan out from the door
                    Real ease = fxMin(kOne, fxMin(Real::fromInt(int64_t(k)), Real::fromInt(int64_t(main.size() - 1 - k))) / 4);
                    Real d = spacing * off * ease;
                    Vec3 p = main[k] + right * d;
                    for (int tries = 0; tries < 4 && !g.passable(g.cellX(p.x), g.cellY(p.z), kLayerGround); ++tries) {
                        d = d / 2;                       // pushed back towards the main lane by obstacles
                        p = main[k] + right * d;
                    }
                    lane.points.push_back(p);
                }
                laneNetwork(w).lanes.push_back(std::move(lane));
            }
        }
    laneNetwork(w).lanesDirty = true;
    sim.emit({kEvLanesChanged, 0, kNullEntity, kNullEntity, int64_t(laneNetwork(w).lanes.size()), {}});
}

// Planets: lanes between garrisons on the same body. The spline runs through body-local control points and
// is projected back onto the surface; offset lanes shift along the tangent-plane side (t x up).
void GameCore::rebuildLanesSphere(Simulation& sim, const std::vector<Entity>& nodes) {
    World& w = sim.world();
    GameState& gs = state(sim);
    MapGrid& g = gs.grid;
    const Surface& S = *g.surf;
    const Real spacing = rules_->lanes.spacing, quarter = Real::fromRatio(1, 4);
    for (size_t i = 0; i < nodes.size(); ++i)
        for (size_t j = i + 1; j < nodes.size(); ++j) {
            Entity a = nodes[i], b = nodes[j];
            Vec3 ca = w.get<Transform>(a).pos, cb = w.get<Transform>(b).pos;
            const int body = S.bodyAt(ca);
            if (S.bodyAt(cb) != body) continue;   // no lanes between bodies
            const Vec3 o = Surface::anchor(body);
            Vec3 sa = exitCell(g, w.get<Footprint>(a), cb), sb = exitCell(g, w.get<Footprint>(b), ca);
            std::vector<Vec3> route;
            g.findPath(sa, sb, kLayerGround, route);
            std::vector<Vec3> ctrl{ca - o, sa - o};
            for (auto& p : route) if ((p - o - ctrl.back()).length() > quarter) ctrl.push_back(p - o);
            if ((sb - o - ctrl.back()).length() > quarter) ctrl.push_back(sb - o);
            ctrl.push_back(cb - o);
            std::vector<Vec3> main;
            for (size_t k = 0; k + 1 < ctrl.size(); ++k) {
                Vec3 p0 = ctrl[k ? k - 1 : 0], p1 = ctrl[k], p2 = ctrl[k + 1], p3 = ctrl[std::min(k + 2, ctrl.size() - 1)];
                int n = std::max<int>(1, int(((p2 - p1).length() * 2).toInt()));
                for (int s = 0; s < n; ++s) main.push_back(S.project(o + catmullRom3(p0, p1, p2, p3, Real::fromInt(s) / n)));
            }
            main.push_back(cb);
            for (int off = -rules_->lanes.left; off <= rules_->lanes.right; ++off) {
                Lane lane{a, b, off, {}};
                lane.points.reserve(main.size());
                for (size_t k = 0; k < main.size(); ++k) {
                    if (off == 0 || k == 0 || k + 1 == main.size()) { lane.points.push_back(main[k]); continue; }
                    const Vec3 t = main[std::min(k + 1, main.size() - 1)] - main[k - 1], up = S.up(main[k]);
                    Vec3 right{t.y * up.z - t.z * up.y, t.z * up.x - t.x * up.z, t.x * up.y - t.y * up.x};   // t x up
                    const Real rl = right.length();
                    if (rl <= Real{}) { lane.points.push_back(main[k]); continue; }
                    right = right / rl;
                    Real ease = fxMin(kOne, fxMin(Real::fromInt(int64_t(k)), Real::fromInt(int64_t(main.size() - 1 - k))) / 4);
                    Real d = spacing * off * ease;
                    Vec3 p = S.project(main[k] + right * d);
                    for (int tries = 0; tries < 4 && !g.passableAt(p, kLayerGround); ++tries) {
                        d = d / 2;
                        p = S.project(main[k] + right * d);
                    }
                    lane.points.push_back(p);
                }
                laneNetwork(w).lanes.push_back(std::move(lane));
            }
        }
    laneNetwork(w).lanesDirty = true;
    sim.emit({kEvLanesChanged, 0, kNullEntity, kNullEntity, int64_t(laneNetwork(w).lanes.size()), {}});
}

void sysLanes(Simulation& sim) {
    GameCore& core = hostOf(sim);
    if (!routesData(sim.world()).defs.empty()) { sysRoutes(sim); return; }   // authored routes (Routes.cpp)
    if (sim.tick() % 20 != 0) return;
    World& w = sim.world();
    GameState& gs = *w.resource<GameState>();
    uint32_t h = kFnv32Offset;
    auto mix = [&](uint64_t v) { h = fnv1a32Le(h, v); };
    w.each<Garrison, Footprint>([&](Entity e, Garrison&, Footprint& f) { mix(e.packed()); mix(uint64_t(uint32_t(f.x)) | uint64_t(uint32_t(f.y)) << 32); });
    for (size_t i = 0; i < gs.grid.blocked.size(); ++i) if (gs.grid.blocked[i] || !(gs.grid.flags[i] & kCellGround)) mix(i);
    if (h == laneNetwork(w).laneSignature && !laneNetwork(w).lanes.empty()) return;
    laneNetwork(w).laneSignature = h;
    core.rebuildLanes(sim);
}

// Follows the lane polyline at the unit's speed; true when the end is reached.
bool GameCore::runLaneWalk(Simulation& sim, Entity e, Order&) {
    World& w = sim.world();
    GameState& gs = state(sim);
    auto* lw = w.tryGet<LaneWalker>(e);
    if (!lw || lw->lane < 0 || size_t(lw->lane) >= laneNetwork(w).lanes.size()) return true;
    const auto& pts = laneNetwork(w).lanes[size_t(lw->lane)].points;
    Transform& tr = w.get<Transform>(e);
    Unit& u = w.get<Unit>(e);
    Real step = stat(sim, e, Stat::Speed) * sim.dt();
    // authored routes: every line is walked at the progress of line 0
    if (size_t(lw->lane) < gs.routes.laneScale.size()) step = step * gs.routes.laneScale[size_t(lw->lane)];
    // route walkers (Routes.cpp): walk from the lane position, then add the random offset faded at the route ends

    struct Offset {
        RouteWalk* rw; Transform& tr; const std::vector<Vec3>& pts; Real fade;
        ~Offset() {
            if (!rw) return;
            rw->base = tr.pos;
            const Real d = fxMin(dist2D(tr.pos, pts.front()), dist2D(tr.pos, pts.back()));
            rw->alpha = fade > Real{} ? fxMin(kOne, d / fade) : kOne;
            tr.pos.x += rw->jitter * rw->alpha;
            tr.pos.z -= rw->jitter * rw->alpha;   // (r, r) with z = -y
        }
    };
    auto wit = gs.routes.walks.find(e.packed());
    RouteWalk* rw = wit == gs.routes.walks.end() ? nullptr : &wit->second;
    if (rw) { tr.pos.x = rw->base.x; tr.pos.z = rw->base.z; }
    const Offset offset{rw, tr, pts, rules_->routes.fade};
    const bool flyRoute = size_t(lw->lane) < gs.routes.laneFlying.size() && gs.routes.laneFlying[size_t(lw->lane)];
    if (rules_->advancedEffects) {
        // flying units leave the lane and go straight for the end of it (not on a flying route: that is their lane)
        if (!flyRoute && (statusFlags(sim, e) & kStFlying)) {
            Vec3 goal = pts[lw->reverse ? 0 : pts.size() - 1];
            Vec3 d = flat(goal - tr.pos);
            Real len = d.length();
            if (len > Real{}) u.facing = d / len;
            if (len <= step) { tr.pos = Surface::onSphere(goal) ? goal : Vec3{goal.x, tr.pos.y, goal.z}; lw->pos = uint16_t(pts.size()); return true; }
            tr.pos = tr.pos + d * (step / len);
            return false;
        }
        // barriers on the lane stop hostile walkers; each walker that runs into one damages it and is spent
        bool blocked = false;
        const uint8_t me = w.get<Owner>(e).player;
        gs.hash.query(tr.pos, Real::fromInt(2), [&](Entity b) {
            if (blocked || !w.has<Unit>(b)) return;
            const Unit& bu = w.get<Unit>(b);
            if (!rules_->types[bu.type].blocksLanes || bu.hp <= Real{} || !hostile(sim, me, w.get<Owner>(b).player)) return;
            if (dist2D(w.get<Transform>(b).pos, tr.pos) <= rules_->types[bu.type].radius + rules_->types[u.type].radius + Real::fromRatio(1, 5)) {
                blocked = true;
                dealDamage(sim, b, rules_->types[u.type].weapons.empty() ? kOne : rules_->types[u.type].weapons[0].damage, 0, e, me);
                u.hp = Real{}; u.flags |= kUnitSilent;
            }
        });
        if (blocked) return false;
    }
    while (step > Real{} && lw->pos < pts.size()) {
        Vec3 wp = pts[lw->reverse ? pts.size() - 1 - lw->pos : lw->pos];
        Vec3 d = flat(wp - tr.pos);
        Real len = d.length();
        if (len > Real{}) u.facing = d / len;
        if (len <= step) { tr.pos = Surface::onSphere(wp) ? wp : Vec3{wp.x, tr.pos.y, wp.z}; step -= len; ++lw->pos; }
        else { tr.pos = tr.pos + d * (step / len); step = Real{}; }
    }
    return lw->pos >= pts.size();
}

} // namespace aiverse::game
