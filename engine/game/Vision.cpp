// Vision / fog of war (docs/terrain.md § Vision, docs/planets.md §3). Every 5 ticks: cells lit last pass fall back
// to "explored", then every unit lights the cells it sees for its owner and the allies sharing vision.
//
// The result is defined by the brute-force reference (visionFlatRef / visionSphereRef below: every unit marches a
// line of sight to every cell of its disk, every pass). The fast path computes exactly the same cells, in the same
// order (visibleCells is saved), with derived caches that never enter the hashed / saved state:
// - per unit: the list of cells it sees, kept while its inputs stay the same (flat: cell, sight, type; planets: exact
//   position, sight, type) and no cell it read changed (16 x 16 cell tiles marked dirty when a ground / occluder /
//   cliff level / dig cell changes). Replaying a list = the reference's see() calls in the reference's order. On planets
//   the reference skips cells the owner already sees this pass before testing them; replay applies the same skip,
//   so the outcome is identical (non-visible cells never call see()). Planet units build their list on the second
//   pass at the same position (a moving unit takes the reference path: the skip makes one-off passes cheaper).
// - flat ground / occluder heights (GameState::visionBase / visionOcc) are updated incrementally from the cells whose
//   corners, levels, dig state or blockers changed instead of being rebuilt over the whole map every pass.
// - flat line-of-sight rays: per sight radius a table of the sample cell offsets (no divisions in the march).
// - planets: cell centres cached per cell, distance tests on squared lengths (exact equivalent of the sqrt compare).
// The cache is tied to a GameState by a token: a snapshot restore, a loaded save or another simulation starts it
// over (full rebuild), so rollback / load can never see stale entries.
#include "Internal.h"
#include "VisionLos.h"
#include "engine/core/FixedMath.h"
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace aiverse::game {
using namespace detail;

struct VisionCache {
    static constexpr int kTile = 16;
    uint64_t token = 0;
    int W = 0, H = 0, TW = 0, TH = 0;
    bool sphere = false;
    std::vector<uint8_t> dirty;          // per tile, this pass
    std::vector<int32_t> dirtyList;
    // inputs of the last pass (flat)
    std::vector<int16_t> corner;
    std::vector<int8_t> level;
    std::vector<uint8_t> dig;
    std::vector<std::pair<int32_t, int64_t>> raises, raisesNew;   // flat blockers: (cell, height in 1/64)
    std::vector<std::pair<int32_t, Real>> sraises, sraisesNew;   // planet blockers
    std::vector<int32_t> touch;                                    // cells to re-evaluate this pass
    // planets
    std::vector<Real> blockers, ground, groundSq;   // ground: radius of terrain + blocker (+1 raw), 0 = not yet
    std::vector<std::vector<int64_t>> warp;            // per body: spatial::CubeSphere cell-edge table (raw)
    std::vector<std::vector<Real>> stepFrac;          // per step count: Fixed::fromRatio(st, steps)
    std::vector<Vec3> center;
    std::vector<uint8_t> centerOk;
    // flat line-of-sight rays per radius: targets in the reference's order, sample offsets (sdy * W + sdx)
    struct Ray { int16_t dx, dy; int32_t k; uint32_t first; };
    struct Table { int W = 0, e2 = 1; bool built = false; std::vector<Ray> rays; std::vector<int32_t> off; };
    int e2 = 1;   // fogOfWar.ellipse squared: sight discs are ellipses dx^2 + (e dz)^2 <= r^2
    std::vector<Table> tables;
    struct Entry {
        uint8_t state = 0;               // 0 none, 1 key known (planets: seen once), 2 cells valid
        uint16_t type = 0;
        int32_t cx = 0, cy = 0, r = 0;   // flat key
        Vec3 pos{};                      // planet key
        Real sight{};
        int32_t tx0 = 0, ty0 = 0, tx1 = -1, ty1 = -1;   // flat: tiles read
        std::vector<int32_t> cells;      // cells seen, in the reference's order
        std::vector<int32_t> tiles;      // planets: tiles read (sorted, unique)
    };
    Pool<Entry> entries;                 // detached observer rows, invalidated with the cache token

    void reset(int w, int h, bool sph) {
        W = w; H = h; sphere = sph;
        TW = (w + kTile - 1) / kTile; TH = (h + kTile - 1) / kTile;
        dirty.assign(size_t(TW) * size_t(TH), 0); dirtyList.clear();
        entries.clear(); raises.clear(); sraises.clear();
        corner.clear(); level.clear(); dig.clear(); blockers.clear(); ground.clear(); groundSq.clear(); center.clear(); centerOk.clear(); warp.clear();
    }
    void clearDirty() { for (int32_t t : dirtyList) dirty[size_t(t)] = 0; dirtyList.clear(); }
    int tileOf(int c) const { return (c / W / kTile) * TW + (c % W) / kTile; }
    void markDirty(int c) { const int t = tileOf(c); if (!dirty[size_t(t)]) { dirty[size_t(t)] = 1; dirtyList.push_back(t); } }
    Entry& entry(Entity e) {
        if (entries.hasEntity(e)) return entries.get(e.index);
        entries.remove(e.index); // drop both the old handle and its cell/tile lists
        return entries.emplace(e);
    }
    template<class Invalidate>
    void invalidateDirty(const World& world, Invalidate invalidate) {
        if (dirtyList.empty()) return;
        // Walk backwards so swap removal only moves rows already checked.
        for (size_t i = entries.size(); i-- > 0;) {
            const Entity observer = entries.entityAt(i);
            if (!world.alive(observer)) { entries.remove(observer.index); continue; }
            auto& en = entries.dataAt(i);
            if (en.state == 2) invalidate(en);
        }
    }
    const Table& table(int r) {
        if (tables.size() <= size_t(r)) tables.resize(size_t(r) + 1);
        Table& t = tables[size_t(r)];
        if (t.built && t.W == W && t.e2 == e2) return t;
        t = Table{}; t.W = W; t.e2 = e2; t.built = true;
        for (int dy = -r; dy <= r; ++dy)
            for (int dx = -r; dx <= r; ++dx) {
                if (dx * dx + dy * dy * e2 > r * r) continue;
                const int k = std::max(std::abs(dx), std::abs(dy));
                t.rays.push_back({int16_t(dx), int16_t(dy), k, uint32_t(t.off.size())});
                for (int st = 1; st < k; ++st) {   // the reference's sample cells, relative to the eye
                    const int sx = (dx * st * 2 + (dx >= 0 ? k : -k)) / (2 * k), sy = (dy * st * 2 + (dy >= 0 ? k : -k)) / (2 * k);
                    t.off.push_back(sy * W + sx);
                }
            }
        return t;
    }
};

namespace {
std::atomic<uint64_t> gVisionToken{0};
int visionDebugMode() {   // AIVERSE_VISION=ref: reference only, AIVERSE_VISION=check: both, abort on a difference
    static const int m = [] { const char* v = std::getenv("AIVERSE_VISION"); return !v ? 0 : std::strcmp(v, "ref") == 0 ? 1 : std::strcmp(v, "check") == 0 ? 2 : 0; }();
    return m;
}
// fxSqrt(L) > s without the square root (exact: fxSqrt = floor(sqrt(L.raw << 16)) below 2^47)
inline bool sqrtGreater(Real L, Real s) {
    // Float numeric mode: the reference compares (a - b).length() > s, i.e. exactly this; no Q16 shortcut.
    if constexpr (!kDeterministicSimulation) return fxSqrt(L) > s;
    if (L <= Real{}) return 0 > q16(s);
    if (s < Real{}) return true;
    if (q16(L) >= (int64_t(1) << 47) || q16(s) >= (int64_t(1) << 31) - 1) return fxSqrt(L) > s;
    const int64_t s1 = q16(s) + 1;
    return (q16(L) << kQ16FracBits) >= s1 * s1;
}
// spatial::CubeSphere::cellFromDir(d) as (face, x, y), exact: same face choice and division, the binary search over the
// cell-edge table replaced by a walk from a hint (the previous sample's cell on the same face).
inline Real dotFace(Vec3 a, spatial::IVec3 b) {
    Real r{};
    if (b.x) r += b.x > 0 ? a.x : -a.x;
    if (b.y) r += b.y > 0 ? a.y : -a.y;
    if (b.z) r += b.z > 0 ? a.z : -a.z;
    return r;
}
struct DirCell { int face = -1, x = 0, y = 0; };
inline void cellOfDir(const std::vector<int64_t>& wp, int n, Vec3 d, DirCell& io) {
    const Real ax = fxAbs(d.x), ay = fxAbs(d.y), az = fxAbs(d.z);
    if (ax == Real{} && ay == Real{} && az == Real{}) { io = {0, n / 2, n / 2}; return; }
    int face;
    if (ax >= ay && ax >= az) face = d.x >= Real{} ? 0 : 1;
    else if (ay >= az) face = d.y >= Real{} ? 2 : 3;
    else face = d.z >= Real{} ? 4 : 5;
    const spatial::SphereFace& f = spatial::kSphereFaces[face];
    const Real dn = dotFace(d, f.n);
    auto cellOf = [&](Real du, int hint) {   // max i in [0, n-1] with warp[i] <= clamp(du / dn) (0 if none)
        int i = std::clamp(hint, 0, n - 1);
        constexpr int64_t kLim = int64_t(1) << 30;
        if (q16(du) > -kLim && q16(du) < kLim && dn > Real{} && q16(dn) < kLim) {
            // du / dn = trunc(x / dn), x = du.raw << 16 (Fixed division); w <= trunc(x / dn) without dividing:
            // x >= 0: w * dn <= x; x < 0 (trunc = ceil): (w - 1) * dn < x. The upper clamp never matters for
            // i <= n - 1, the lower one gives 0 like an empty walk.
            const int64_t x = q16(du) * kQ16One, D = q16(dn);
            auto le = [&](int64_t wv) { return x >= 0 ? wv * D <= x : (wv - 1) * D < x; };
            while (i + 1 <= n - 1 && le(wp[size_t(i) + 1])) ++i;
            while (i > 0 && !le(wp[size_t(i)])) --i;
            return i;
        }
        const int64_t sw = std::clamp(q16((du / dn)), wp.front(), wp.back());
        while (i + 1 <= n - 1 && wp[size_t(i) + 1] <= sw) ++i;
        while (i > 0 && wp[size_t(i)] > sw) --i;
        return i;
    };
    const bool same = io.face == face;
    io.x = cellOf(dotFace(d, f.u), same ? io.x : n / 2);
    io.y = cellOf(dotFace(d, f.v), same ? io.y : n / 2);
    io.face = face;
}
} // namespace

void GameCore::setVisionReference(bool on) { visionRef_ = on; }

// Keep the cached and reference implementations local. Both use the same
// effective sight query (tech, effects, scripts and progression).
namespace {
void visionFlatFast(Simulation& sim, const Rules& rules, const GameCore& queries);
void visionSphereFast(Simulation& sim, const Rules& rules, const GameCore& queries);
void visionFlatRef(Simulation& sim, const Rules& rules, const GameCore& queries);
void visionSphereRef(Simulation& sim, const Rules& rules, const GameCore& queries);

void visionPass(Simulation& sim, const Rules& rules, const GameCore& queries) {
    GameState& gs = *sim.world().resource<GameState>();
    if (gs.fogMode == uint8_t(FogMode::None)) return;   // everything stays visible
    const size_t np = game::sideCount<game::SideVision>(sim.world());
    // visible -> explored: only the cells lit last time (a whole-map sweep is too slow on 1024x1024 maps)
    if (sideCount<SideVisibleCells>(sim.world()) != np) {
        if (np) assignSides<SideVisibleCells>(sim.world(), SideVisibleCells{}); else clearSides<SideVisibleCells>(sim.world());
    }
    for (size_t p = 1; p < np; ++p) {
        for (int32_t i : game::sideOf<game::SideVisibleCells>(sim.world(), p).cells) game::sideOf<game::SideVision>(sim.world(), p).cells[size_t(i)] = 1;
        game::sideOf<game::SideVisibleCells>(sim.world(), p).cells.clear();
    }
    const int dbg = queries.visionReference() ? 1 : visionDebugMode();
    if (dbg == 1) { if (gs.grid.surf) visionSphereRef(sim, rules, queries); else visionFlatRef(sim, rules, queries); return; }
    if (dbg == 2) {   // check: fast, then the reference from the same start; any difference aborts
        World& vw = sim.world();
        const auto vis0 = gatherSides(vw, &SideVision::cells); const auto cells0 = gatherSides(vw, &SideVisibleCells::cells);
        const auto base0 = gs.visionBase, occ0 = gs.visionOcc;
        if (gs.grid.surf) visionSphereFast(sim, rules, queries); else visionFlatFast(sim, rules, queries);
        const auto vis1 = gatherSides(vw, &SideVision::cells); const auto cells1 = gatherSides(vw, &SideVisibleCells::cells);
        const auto base1 = gs.visionBase, occ1 = gs.visionOcc;
        const uint64_t tok = gs.visionToken;
        { auto v = vis0; auto c = cells0; scatterSides(vw, std::move(v), &SideVision::cells); scatterSides(vw, std::move(c), &SideVisibleCells::cells); }
        gs.visionBase = base0; gs.visionOcc = occ0;
        if (gs.grid.surf) visionSphereRef(sim, rules, queries); else visionFlatRef(sim, rules, queries);
        gs.visionToken = tok;
        const auto visRef = gatherSides(vw, &SideVision::cells); const auto cellsRef = gatherSides(vw, &SideVisibleCells::cells);
        if (visRef != vis1 || cellsRef != cells1 || gs.visionBase != base1 || gs.visionOcc != occ1) {
            std::fprintf(stderr, "vision check: fast != reference at tick %u (vision %d, cells %d, base %d, occ %d)\n", sim.tick(),
                         int(visRef != vis1), int(cellsRef != cells1), int(gs.visionBase != base1), int(gs.visionOcc != occ1));
            std::abort();
        }
        return;
    }
    if (gs.grid.surf) visionSphereFast(sim, rules, queries); else visionFlatFast(sim, rules, queries);
}

// ----------------------------------------------------------------- flat maps

void visionFlatFast(Simulation& sim, const Rules& rules, const GameCore& queries) {
    World& w = sim.world();
    GameState& gs = *sim.world().resource<GameState>();
    const MapGrid& g = gs.grid;
    const int W = g.w, H = g.h;
    const size_t n = size_t(W) * size_t(H);
    const size_t np = game::sideCount<game::SideVision>(w);
    std::vector<std::vector<uint8_t>> sharers(np);
    for (size_t p = 1; p < np; ++p) for (size_t q = 1; q < np; ++q) if (q == p || (rules.fog.shareAllies && sim.allied(uint8_t(p), uint8_t(q)))) sharers[p].push_back(uint8_t(q));
    const bool cliffs = rules.heights.blockVision;
    const bool los = g.hf && cliffs;
    auto sumUnits = [](Real v) { return (q16(v) * 64) >> kQ16FracBits; };
    const int64_t eyeUp = sumUnits(rules.terrain.eyeHeight), targetUp = sumUnits(rules.terrain.targetHeight);
    auto cellSum = [&](int x, int y) {
        return int64_t(g.corner[size_t(g.cornerIndex(x, y))]) + g.corner[size_t(g.cornerIndex(x + 1, y))] +
               g.corner[size_t(g.cornerIndex(x, y + 1))] + g.corner[size_t(g.cornerIndex(x + 1, y + 1))];
    };
    auto see = [&](uint8_t owner, size_t i) {
        for (uint8_t q : sharers[owner]) {
            uint8_t& v = game::sideOf<game::SideVision>(w, q).cells[i];
            if (v != 2) { v = 2; game::sideOf<game::SideVisibleCells>(w, q).cells.push_back(int32_t(i)); }
        }
    };
    const bool losAll = los || rules.fog.lineOfSight || (gridFieldsData(sim.world()) && gridFieldsData(sim.world())->blocksVision);   // grid fields can block sight
    VisionScratch* scratch = sim.world().resource<VisionScratch>();
    if (!scratch) scratch = &sim.world().setResource<VisionScratch>();
    if (!scratch->cache) scratch->cache = std::make_shared<VisionCache>();
    VisionCache& vc = *scratch->cache;
    const int e2 = rules.fog.ellipse * rules.fog.ellipse;
    vc.e2 = e2;
    std::vector<int64_t>& base = gs.visionBase;
    std::vector<int64_t>& occ = gs.visionOcc;
    const int64_t rock = sumUnits(rules.fog.rockHeight);
    const bool useDig = losAll && rock > 0 && g.dig.size() == n;
    const bool fresh = gs.visionToken == 0 || gs.visionToken != vc.token || vc.sphere || vc.W != W || vc.H != H ||
                       vc.level.size() != g.level.size() || (losAll && (base.size() != n || occ.size() != n || vc.dig.size() != (useDig ? n : 0) ||
                                                                         vc.corner.size() != (g.hf ? g.corner.size() : 0)));
    // dynamic blockers of this pass (types with vision.blocks, smoke areas): (cell, height), any order
    vc.raisesNew.clear();
    if (losAll) {
        auto raise = [&](int x, int y, int64_t h) { if (x >= 0 && y >= 0 && x < W && y < H) vc.raisesNew.push_back({y * W + x, h}); };
        w.each<Unit, Transform>([&](Entity, Unit& u, Transform& tr) {
            const UnitType& t = rules.types[u.type];
            if (t.visionBlock <= Real{} || u.hp <= Real{}) return;
            const int64_t h = sumUnits(t.visionBlock);
            if (t.structure) {
                const Real half = Real::fromRatio(1, 2);
                const int x0 = int((tr.pos.x - Real::fromInt(t.footprintW) / 2 + half).floorInt()), y0 = int((tr.pos.z - Real::fromInt(t.footprintH) / 2 + half).floorInt());
                for (int y = 0; y < t.footprintH; ++y) for (int x = 0; x < t.footprintW; ++x) raise(x0 + x, y0 + y, h);
            } else {
                raise(int(tr.pos.x.floorInt()), int(tr.pos.z.floorInt()), h);
            }
        });
        if (rules.advancedEffects)
            w.each<Area, Transform>([&](Entity, Area& a, Transform& tr) {
                if (a.effList < 0 || sim.tick() < a.fireAt) return;
                const EffectDef& ef = rules.payloads[size_t(a.effList)][size_t(a.effIndex)];
                if (ef.delivery.blocksVision <= Real{}) return;
                const int64_t h = sumUnits(ef.delivery.blocksVision);
                const int rr = int(a.radius.floorInt()), cx = int(tr.pos.x.floorInt()), cy = int(tr.pos.z.floorInt());
                for (int y = cy - rr; y <= cy + rr; ++y)
                    for (int x = cx - rr; x <= cx + rr; ++x)
                        if ((x - cx) * (x - cx) + (y - cy) * (y - cy) <= rr * rr) raise(x, y, h);
            });
        if (const GridFieldsData* gfd = gridFieldsData(sim.world()); gfd && gfd->blocksVision) gridFieldVisionBlockers(sim, raise);   // grid fields (smoke, walls of fire)
        std::sort(vc.raisesNew.begin(), vc.raisesNew.end());
    }
    auto occOf = [&](int32_t i) {   // occluder height of a cell: ground, undug rock, the highest blocker on it
        int64_t o = base[size_t(i)];
        if (useDig && g.dig[size_t(i)]) o = std::max(o, base[size_t(i)] + rock);
        auto it = std::lower_bound(vc.raisesNew.begin(), vc.raisesNew.end(), std::pair<int32_t, int64_t>{i, INT64_MIN});
        for (; it != vc.raisesNew.end() && it->first == i; ++it) o = std::max(o, base[size_t(i)] + it->second);
        return o;
    };
    if (fresh) {
        vc.reset(W, H, false);
        vc.level = g.level;
        if (losAll) {
            if (g.hf) vc.corner = g.corner;
            if (useDig) vc.dig = g.dig;
            base.assign(n, 0);
            const int64_t lv = sumUnits(rules.levelHeight);
            for (int y = 0; y < H; ++y)
                for (int x = 0; x < W; ++x)
                    base[size_t(y * W + x)] = g.hf ? cellSum(x, y) : int64_t(g.level[size_t(y * W + x)]) * lv;
            occ = base;
            if (useDig) for (size_t i = 0; i < n; ++i) if (g.dig[i]) occ[i] = std::max(occ[i], base[i] + rock);
            for (auto& [c, h] : vc.raisesNew) occ[size_t(c)] = std::max(occ[size_t(c)], base[size_t(c)] + h);
        }
    } else {
        vc.clearDirty();
        vc.touch.clear();
        // cliff levels (the level branch reads them; LOS on cliff maps derives the ground from them)
        if (std::memcmp(vc.level.data(), g.level.data(), g.level.size()) != 0) {
            const int64_t lv = sumUnits(rules.levelHeight);
            for (size_t i = 0; i < g.level.size(); ++i)
                if (vc.level[i] != g.level[i]) {
                    vc.level[i] = g.level[i];
                    vc.markDirty(int(i));
                    if (losAll && !g.hf) { base[i] = int64_t(g.level[i]) * lv; vc.touch.push_back(int32_t(i)); }
                }
        }
        if (losAll) {
            if (g.hf && std::memcmp(vc.corner.data(), g.corner.data(), g.corner.size() * sizeof(int16_t)) != 0) {
                const int CW = W + 1;
                for (size_t ci = 0; ci < g.corner.size(); ++ci) {
                    if (vc.corner[ci] == g.corner[ci]) continue;
                    vc.corner[ci] = g.corner[ci];
                    const int x = int(ci) % CW, y = int(ci) / CW;
                    for (int yy = y - 1; yy <= y; ++yy)
                        for (int xx = x - 1; xx <= x; ++xx)
                            if (xx >= 0 && yy >= 0 && xx < W && yy < H) vc.touch.push_back(yy * W + xx);
                }
                for (int32_t i : vc.touch) {
                    const int64_t b = cellSum(i % W, i / W);
                    if (b != base[size_t(i)]) { base[size_t(i)] = b; vc.markDirty(i); }
                }
            }
            if (useDig && std::memcmp(vc.dig.data(), g.dig.data(), n) != 0)
                for (size_t i = 0; i < n; ++i) if (vc.dig[i] != g.dig[i]) { vc.dig[i] = g.dig[i]; vc.touch.push_back(int32_t(i)); }
            if (vc.raises != vc.raisesNew) {
                for (auto& r : vc.raises) vc.touch.push_back(r.first);
                for (auto& r : vc.raisesNew) vc.touch.push_back(r.first);
            }
            for (int32_t i : vc.touch) {
                const int64_t o = occOf(i);
                if (o != occ[size_t(i)]) { occ[size_t(i)] = o; vc.markDirty(i); }
            }
        }
        vc.invalidateDirty(w, [&](VisionCache::Entry& en) {
            bool hit = false;
            for (int ty = en.ty0; ty <= en.ty1 && !hit; ++ty)
                for (int tx = en.tx0; tx <= en.tx1 && !hit; ++tx) hit = vc.dirty[size_t(ty * vc.TW + tx)] != 0;
            if (hit) en.state = 1;
        });
    }
    std::swap(vc.raises, vc.raisesNew);
    vc.token = gs.visionToken = ++gVisionToken;

    w.each<Unit, Owner, Transform>([&](Entity e, Unit& u, Owner& o, Transform& tr) {
        if (o.player == 0 || o.player >= np || (u.flags & kUnitOffMap)) return;
        const UnitType& t = rules.types[u.type];
        const int r = int(queries.stat(sim, e, Stat::Sight).toInt());
        int cx, cy; g.cellXY(tr.pos, cx, cy);
        VisionCache::Entry& en = vc.entry(e);
        if (!(en.state == 2 && en.cx == cx && en.cy == cy && en.r == r && en.type == u.type)) {
            en.cx = cx; en.cy = cy; en.r = r; en.type = u.type; en.state = 2;
            en.cells.clear();
            const int rr = std::max(r, 0) + 1;   // tiles of every cell read (eye, targets, samples)
            en.tx0 = std::clamp(cx - rr, 0, W - 1) / VisionCache::kTile; en.tx1 = std::clamp(cx + rr, 0, W - 1) / VisionCache::kTile;
            en.ty0 = std::clamp(cy - rr, 0, H - 1) / VisionCache::kTile; en.ty1 = std::clamp(cy + rr, 0, H - 1) / VisionCache::kTile;
            const bool air = (t.layer & kLayerAir) != 0;
            if (losAll && !air && !t.seesOver && g.inside(cx, cy)) {
                const int64_t eye = base[size_t(cy * W + cx)] + eyeUp + sumUnits(t.eyeHeight);
                const int c0 = cy * W + cx;
                if (r >= 0 && r <= 96) {
                    const VisionCache::Table& tb = vc.table(r);
                    for (const VisionCache::Ray& ry : tb.rays) {
                        const int x = cx + ry.dx, y = cy + ry.dy;
                        if (x < 0 || y < 0 || x >= W || y >= H) continue;
                        const int k = ry.k;
                        const int64_t tgt = base[size_t(y * W + x)] + targetUp;
                        const int32_t* off = tb.off.data() + ry.first;
                        bool visible = true;
                        for (int st = 1; st < k; ++st)
                            if (occ[size_t(c0 + off[st - 1])] * k > eye * (k - st) + tgt * st) { visible = false; break; }
                        if (visible) en.cells.push_back(y * W + x);
                    }
                } else {
                    for (int y = std::max(0, cy - r); y <= std::min(H - 1, cy + r); ++y)
                        for (int x = std::max(0, cx - r); x <= std::min(W - 1, cx + r); ++x) {
                            int dx = x - cx, dy = y - cy;
                            if (dx * dx + dy * dy * e2 > r * r) continue;
                            const int64_t tgt = base[size_t(y * W + x)] + targetUp;
                            if (visionFlatLineOfSight(occ.data(), W, cx, cy, x, y, eye, tgt)) en.cells.push_back(y * W + x);
                        }
                }
            } else {
                // eyes on a ramp count as the lower level; air units see over cliffs
                const int eye = air || !cliffs ? 127 : g.levelAt(cx, cy);
                for (int y = std::max(0, cy - r); y <= std::min(H - 1, cy + r); ++y)
                    for (int x = std::max(0, cx - r); x <= std::min(W - 1, cx + r); ++x) {
                        int dx = x - cx, dy = y - cy;
                        if (dx * dx + dy * dy * e2 > r * r) continue;
                        const size_t i = size_t(y * W + x);
                        if (g.level[i] > eye) continue;
                        en.cells.push_back(int32_t(i));
                    }
            }
        }
        for (int32_t i : en.cells) see(o.player, size_t(i));
    });
    if (rules.advancedEffects)  // reveal areas (spy, scouting flares)
        w.each<Area, Owner, Transform>([&](Entity, Area& a, Owner& o, Transform& tr) {
            if (o.player == 0 || o.player >= np || a.effList < 0) return;
            const EffectDef& e = rules.payloads[size_t(a.effList)][size_t(a.effIndex)];
            Real sight = e.delivery.sight > Real{} ? e.delivery.sight : e.kind == EffectKind::Reveal ? a.radius : Real{};
            if (sight <= Real{} || sim.tick() < a.fireAt) return;
            int r = int(sight.floorInt());
            int cx, cy; g.cellXY(tr.pos, cx, cy);
            for (int y = std::max(0, cy - r); y <= std::min(H - 1, cy + r); ++y)
                for (int x = std::max(0, cx - r); x <= std::min(W - 1, cx + r); ++x)
                    if ((x - cx) * (x - cx) + (y - cy) * (y - cy) <= r * r)
                        see(o.player, size_t(y * W + x));
        });
    if (gridFieldsData(sim.world()))   // grid fields with a reveal effect (creep sight, burning cells light up)
        gridFieldReveal(sim, [&](uint8_t p, size_t i) { if (p < np) see(p, i); });
}

// ----------------------------------------------------------------- planets

void visionSphereFast(Simulation& sim, const Rules& rules, const GameCore& queries) {
    World& w = sim.world();
    GameState& gs = *sim.world().resource<GameState>();
    const MapGrid& g = gs.grid;
    const Surface& S = *gs.grid.surf;
    const size_t np = game::sideCount<game::SideVision>(w);
    const size_t n = g.flags.size();
    std::vector<std::vector<uint8_t>> sharers(np);
    for (size_t p = 1; p < np; ++p) for (size_t q = 1; q < np; ++q) if (q == p || (rules.fog.shareAllies && sim.allied(uint8_t(p), uint8_t(q)))) sharers[p].push_back(uint8_t(q));
    auto see = [&](uint8_t owner, size_t i) {
        for (uint8_t q : sharers[owner]) {
            uint8_t& v = game::sideOf<game::SideVision>(w, q).cells[i];
            if (v != 2) { v = 2; game::sideOf<game::SideVisibleCells>(w, q).cells.push_back(int32_t(i)); }
        }
    };
    const bool los = (g.hf && rules.heights.blockVision) || rules.fog.lineOfSight;
    VisionScratch* scratch = sim.world().resource<VisionScratch>();
    if (!scratch) scratch = &sim.world().setResource<VisionScratch>();
    if (!scratch->cache) scratch->cache = std::make_shared<VisionCache>();
    VisionCache& vc = *scratch->cache;
    const Real rock = rules.fog.rockHeight;
    const bool useDig = los && rock > Real{};
    const bool fresh = gs.visionToken == 0 || gs.visionToken != vc.token || !vc.sphere || vc.W != g.w || vc.H != g.h ||
                       vc.center.size() != n || (los && (vc.blockers.size() != n || vc.dig.size() != (useDig ? g.dig.size() : 0)));
    // vision blockers of this pass: structures with vision.blocks over their footprint (or their cell)
    vc.sraisesNew.clear();
    if (los) {
        w.each<Unit, Transform>([&](Entity e, Unit& u, Transform& tr) {
            const UnitType& t = rules.types[u.type];
            if (t.visionBlock <= Real{} || u.hp <= Real{}) return;
            if (auto* f = w.tryGet<Footprint>(e); f && f->x >= 0) {
                for (int y = 0; y < f->h; ++y) for (int x = 0; x < f->w; ++x) vc.sraisesNew.push_back({(f->y + y) * g.w + f->x + x, t.visionBlock});
            } else if (const int c = g.cellOf(tr.pos); c >= 0) vc.sraisesNew.push_back({c, t.visionBlock});
        });
        std::sort(vc.sraisesNew.begin(), vc.sraisesNew.end(), [](auto& a, auto& b) { return a.first != b.first ? a.first < b.first : q16(a.second) < q16(b.second); });
    }
    auto blockOf = [&](int32_t i) {   // undug rock, then the highest blocker on the cell
        Real b{};
        if (useDig && size_t(i) < g.dig.size() && g.dig[size_t(i)]) b = rock;
        auto it = std::lower_bound(vc.sraisesNew.begin(), vc.sraisesNew.end(), i, [](auto& a, int32_t c) { return a.first < c; });
        for (; it != vc.sraisesNew.end() && it->first == i; ++it) b = fxMax(b, it->second);
        return b;
    };
    if (fresh) {
        vc.reset(g.w, g.h, true);
        vc.center.assign(n, Vec3{}); vc.centerOk.assign(n, 0);
        vc.warp.resize(S.bodies.size());
        for (size_t b = 0; b < S.bodies.size(); ++b) {
            const spatial::CubeSphere& cb = S.cubeOf(int(b));
            vc.warp[b].resize(size_t(cb.faceSize()) + 1);
            for (int i = 0; i <= cb.faceSize(); ++i) vc.warp[b][size_t(i)] = q16(cb.edgeWarp(i));
        }
        if (los) {
            vc.blockers.assign(n, Real{}); vc.ground.assign(n, Real{}); vc.groundSq.assign(n, Real{});
            if (useDig) { vc.dig = g.dig; for (size_t i = 0; i < g.dig.size(); ++i) if (g.dig[i]) vc.blockers[i] = rock; }
            for (auto& [c, h] : vc.sraisesNew) vc.blockers[size_t(c)] = fxMax(vc.blockers[size_t(c)], h);
        }
    } else if (los) {
        vc.clearDirty();
        vc.touch.clear();
        if (useDig && std::memcmp(vc.dig.data(), g.dig.data(), g.dig.size()) != 0)
            for (size_t i = 0; i < g.dig.size(); ++i) if (vc.dig[i] != g.dig[i]) { vc.dig[i] = g.dig[i]; vc.touch.push_back(int32_t(i)); }
        if (vc.sraises != vc.sraisesNew) {
            for (auto& r : vc.sraises) vc.touch.push_back(r.first);
            for (auto& r : vc.sraisesNew) vc.touch.push_back(r.first);
        }
        for (int32_t i : vc.touch) {
            const Real b = blockOf(i);
            if (b != vc.blockers[size_t(i)]) { vc.blockers[size_t(i)] = b; vc.ground[size_t(i)] = Real{}; vc.markDirty(i); }   // ground refilled lazily
        }
        vc.invalidateDirty(w, [&](VisionCache::Entry& en) {
            for (int32_t t : en.tiles) if (vc.dirty[size_t(t)]) { en.state = 1; break; }
        });
    }
    std::swap(vc.sraises, vc.sraisesNew);
    vc.token = gs.visionToken = ++gVisionToken;

    std::vector<int32_t> cells;
    w.each<Unit, Owner, Transform>([&](Entity e, Unit& u, Owner& o, Transform& tr) {
        if (o.player == 0 || o.player >= np || (u.flags & kUnitInHand)) return;
        const UnitType& t = rules.types[u.type];
        const Real sight = queries.stat(sim, e, Stat::Sight);
        const int body = S.bodyAt(tr.pos);
        if (!S.bodies[size_t(body)].hasSurface()) return;
        const std::vector<uint8_t>& mine = game::sideOf<game::SideVision>(w, o.player).cells;
        VisionCache::Entry& en = vc.entry(e);
        const bool same = en.state != 0 && en.type == u.type && en.sight == sight && en.pos.x == tr.pos.x && en.pos.y == tr.pos.y && en.pos.z == tr.pos.z;
        if (same && en.state == 2) {   // replay (with the reference's skip of cells already lit for the owner)
            for (int32_t c : en.cells) if (mine[size_t(c)] != 2) see(o.player, size_t(c));
            return;
        }
        // full = build the list of every visible cell (second pass at the same position), else the reference's pass
        const bool full = same;
        en.type = u.type; en.sight = sight; en.pos = tr.pos; en.state = full ? 2 : 1;
        en.cells.clear(); en.tiles.clear();
        const int c = S.cellAt(tr.pos);
        const Real cs = S.cellSize(body);
        const int k = int((sight / (cs * Real::fromRatio(8, 10))).floorInt()) + 1;
        const bool air = (t.layer & kLayerAir) != 0;
        const Vec3 o3 = Surface::anchor(body);
        const Vec3 eye = air || t.seesOver ? tr.pos : S.project(tr.pos, rules.terrain.eyeHeight + t.eyeHeight);
        const Real R = S.bodies[size_t(body)].radius;
        const spatial::CubeSphere& cube = S.cubeOf(body);
        cells.clear();
        const int M = cube.faceSize();
        if (k >= M) { for (int i = 0; i < 6 * M * M; ++i) { const spatial::SphereCell sc = cube.cell(i); cells.push_back(S.gridCell(body, sc.face, sc.x, sc.y)); } }
        else {
            int cb, cf, cx, cy;
            if (S.cellFace(c, cb, cf, cx, cy) && cx - k >= 0 && cy - k >= 0 && cx + k < M && cy + k < M) {
                // the whole square inside one face: offsets are plain grid steps (no seam folds)
                for (int dy = -k; dy <= k; ++dy)
                    for (int dx = -k; dx <= k; ++dx) cells.push_back(c + dy * g.w + dx);
            } else
                for (int dy = -k; dy <= k; ++dy)
                    for (int dx = -k; dx <= k; ++dx) {
                        int nn = S.offset(c, dx, dy);
                        if (nn < 0) { const int mid = S.offset(c, 0, dy); nn = mid < 0 ? -1 : S.offset(mid, dx, 0); }
                        if (nn >= 0) cells.push_back(nn);
                    }
        }
        const bool march = los && !air && !t.seesOver;
        const std::vector<int64_t>& wp = vc.warp[size_t(body)];
        (void)wp;   // float mode marches with cellFromDir
        const int rowBase = S.bodies[size_t(body)].rowBase;
        for (int32_t nc : cells) {
            if (!full && mine[size_t(nc)] == 2) continue;   // already lit for this owner (and its sharers) this pass
            if (!vc.centerOk[size_t(nc)]) { vc.center[size_t(nc)] = S.cellCenter(nc); vc.centerOk[size_t(nc)] = 1; }
            const Vec3 cc = vc.center[size_t(nc)];
            const Real L = (cc - tr.pos).lengthSq();
            if (sqrtGreater(L, sight)) continue;
            if (march) {
                // march the 3D sight line in radial terms: at each sample the line's distance from the centre must
                // stay above the ground radius of the cell under it (hills and the horizon)
                const Vec3 tgt = cc + S.cellDir(nc) * rules.terrain.targetHeight;
                const int steps = int((fxSqrt(L) / cs).floorInt()) + 1;   // about one sample per cell
                if (vc.stepFrac.size() <= size_t(steps)) vc.stepFrac.resize(size_t(steps) + 1);
                std::vector<Real>& fr = vc.stepFrac[size_t(steps)];
                if (fr.empty()) { fr.resize(size_t(steps)); for (int st = 1; st < steps; ++st) fr[size_t(st)] = Real::fromRatio(st, steps); }
                const Vec3 d = tgt - eye;
                bool visible = true;
                DirCell dc;
                for (int st = 1; st < steps && visible; ++st) {
                    const Vec3 p = eye + d * fr[size_t(st)];
                    const Vec3 l = p - o3;
                    if constexpr (kDeterministicSimulation) cellOfDir(wp, M, l, dc);
                    else {   // float: the reference's cellFromDir (the Q16 walk rounds du / dn differently at cell edges)
                        const spatial::SphereCell sc = cube.cell(cube.cellFromDir(l));
                        dc = {sc.face, sc.x, sc.y};
                    }
                    const int gc = (rowBase + dc.face * M + dc.y) * g.w + dc.x;
                    if (full) en.tiles.push_back(vc.tileOf(gc));
                    Real& gr = vc.ground[size_t(gc)];
                    // same association as the reference (R + (height + blockers)): float addition is not associative
                    if (gr == Real{}) { gr = R + (S.cellHeight(gc) + vc.blockers[size_t(gc)]) + fromQ16(1); vc.groundSq[size_t(gc)] = gr * gr; }
                    if (l.lengthSq() < vc.groundSq[size_t(gc)]) visible = false;
                }
                if (!visible) continue;
            }
            if (full) en.cells.push_back(nc); else see(o.player, size_t(nc));
        }
        if (full) {
            std::sort(en.tiles.begin(), en.tiles.end());
            en.tiles.erase(std::unique(en.tiles.begin(), en.tiles.end()), en.tiles.end());
            for (int32_t nc : en.cells) if (mine[size_t(nc)] != 2) see(o.player, size_t(nc));
        }
    });
}

// ----------------------------------------------------------------- reference (brute force)

// Reference (brute force, the pre-cache algorithm): every unit recomputes its whole disk every pass.
void visionFlatRef(Simulation& sim, const Rules& rules, const GameCore& queries) {
    const int e2 = rules.fog.ellipse * rules.fog.ellipse;   // fogOfWar.ellipse (1: circles)
    World& w = sim.world();
    GameState& gs = *sim.world().resource<GameState>();
    const MapGrid& g = gs.grid;
    const int W = g.w, H = g.h;
    const size_t np = game::sideCount<game::SideVision>(w);
    std::vector<std::vector<uint8_t>> sharers(np);
    for (size_t p = 1; p < np; ++p) for (size_t q = 1; q < np; ++q) if (q == p || (rules.fog.shareAllies && sim.allied(uint8_t(p), uint8_t(q)))) sharers[p].push_back(uint8_t(q));
    const bool cliffs = rules.heights.blockVision;
    const bool los = g.hf && cliffs;   // heightfield: real line of sight over the surface
    // heights in corner-sum units (4 corners of 1/16 = 1/64 units) so the ray test stays integer
    auto sumUnits = [](Real v) { return (q16(v) * 64) >> kQ16FracBits; };
    const int64_t eyeUp = sumUnits(rules.terrain.eyeHeight), targetUp = sumUnits(rules.terrain.targetHeight);
    auto cellSum = [&](int x, int y) {
        return int64_t(g.corner[size_t(g.cornerIndex(x, y))]) + g.corner[size_t(g.cornerIndex(x + 1, y))] +
               g.corner[size_t(g.cornerIndex(x, y + 1))] + g.corner[size_t(g.cornerIndex(x + 1, y + 1))];
    };
    auto see = [&](uint8_t owner, size_t i) {
        for (uint8_t q : sharers[owner]) {
            uint8_t& v = game::sideOf<game::SideVision>(w, q).cells[i];
            if (v != 2) { v = 2; game::sideOf<game::SideVisibleCells>(w, q).cells.push_back(int32_t(i)); }
        }
    };
    // 3D line of sight: ground height per cell (heightfield corners or cliff levels) and an occlusion
    // height that adds dynamic blockers (types with vision.blocks, smoke areas, undug rock).
    // Integer units of 1/64 so the ray test is exact and deterministic.
    const bool losAll = los || rules.fog.lineOfSight || (gridFieldsData(sim.world()) && gridFieldsData(sim.world())->blocksVision);   // grid fields can block sight
    std::vector<int64_t>& base = gs.visionBase;
    std::vector<int64_t>& occ = gs.visionOcc;
    if (losAll) {
        const size_t n = size_t(W) * size_t(H);
        {   // terrain can change (digging, sculpt ops): rebuilt on every vision pass, W*H additions
            base.assign(n, 0);
            const int64_t lv = sumUnits(rules.levelHeight);
            for (int y = 0; y < H; ++y)
                for (int x = 0; x < W; ++x)
                    base[size_t(y * W + x)] = g.hf ? cellSum(x, y) : int64_t(g.level[size_t(y * W + x)]) * lv;
        }
        occ = base;
        auto raise = [&](int x, int y, int64_t h) {
            if (x < 0 || y < 0 || x >= W || y >= H) return;
            int64_t& o = occ[size_t(y * W + x)];
            o = std::max(o, base[size_t(y * W + x)] + h);
        };
        const int64_t rock = sumUnits(rules.fog.rockHeight);
        if (rock > 0 && g.dig.size() == n)
            for (size_t i = 0; i < n; ++i) if (g.dig[i]) occ[i] = std::max(occ[i], base[i] + rock);
        w.each<Unit, Transform>([&](Entity, Unit& u, Transform& tr) {
            const UnitType& t = rules.types[u.type];
            if (t.visionBlock <= Real{} || u.hp <= Real{}) return;
            const int64_t h = sumUnits(t.visionBlock);
            if (t.structure) {
                const Real half = Real::fromRatio(1, 2);
                const int x0 = int((tr.pos.x - Real::fromInt(t.footprintW) / 2 + half).floorInt()), y0 = int((tr.pos.z - Real::fromInt(t.footprintH) / 2 + half).floorInt());
                for (int y = 0; y < t.footprintH; ++y) for (int x = 0; x < t.footprintW; ++x) raise(x0 + x, y0 + y, h);
            } else {
                raise(int(tr.pos.x.floorInt()), int(tr.pos.z.floorInt()), h);
            }
        });
        if (rules.advancedEffects)
            w.each<Area, Transform>([&](Entity, Area& a, Transform& tr) {
                if (a.effList < 0 || sim.tick() < a.fireAt) return;
                const EffectDef& ef = rules.payloads[size_t(a.effList)][size_t(a.effIndex)];
                if (ef.delivery.blocksVision <= Real{}) return;
                const int64_t h = sumUnits(ef.delivery.blocksVision);
                const int rr = int(a.radius.floorInt()), cx = int(tr.pos.x.floorInt()), cy = int(tr.pos.z.floorInt());
                for (int y = cy - rr; y <= cy + rr; ++y)
                    for (int x = cx - rr; x <= cx + rr; ++x)
                        if ((x - cx) * (x - cx) + (y - cy) * (y - cy) <= rr * rr) raise(x, y, h);
            });
        if (const GridFieldsData* gfd = gridFieldsData(sim.world()); gfd && gfd->blocksVision) gridFieldVisionBlockers(sim, raise);   // grid fields (smoke, walls of fire)
    }
    w.each<Unit, Owner, Transform>([&](Entity e, Unit& u, Owner& o, Transform& tr) {
        if (o.player == 0 || o.player >= np || (u.flags & kUnitOffMap)) return;
        const UnitType& t = rules.types[u.type];
        int r = int(queries.stat(sim, e, Stat::Sight).toInt());
        int cx, cy; gs.grid.cellXY(tr.pos, cx, cy);
        const bool air = (t.layer & kLayerAir) != 0;
        if (losAll && !air && !t.seesOver && g.inside(cx, cy)) {
            const int64_t eye = base[size_t(cy * W + cx)] + eyeUp + sumUnits(t.eyeHeight);
            for (int y = std::max(0, cy - r); y <= std::min(H - 1, cy + r); ++y)
                for (int x = std::max(0, cx - r); x <= std::min(W - 1, cx + r); ++x) {
                    int dx = x - cx, dy = y - cy;
                    if (dx * dx + dy * dy * e2 > r * r) continue;
                    // march the cells between eye and target: hidden if ground or a blocker rises above the sight line
                    const int64_t tgt = base[size_t(y * W + x)] + targetUp;
                    if (visionFlatLineOfSight(occ.data(), W, cx, cy, x, y, eye, tgt)) see(o.player, size_t(y * W + x));
                }
            return;
        }
        // eyes on a ramp count as the lower level; air units see over cliffs
        int eye = air || !cliffs ? 127 : g.levelAt(cx, cy);
        for (int y = std::max(0, cy - r); y <= std::min(H - 1, cy + r); ++y)
            for (int x = std::max(0, cx - r); x <= std::min(W - 1, cx + r); ++x) {
                int dx = x - cx, dy = y - cy;
                if (dx * dx + dy * dy * e2 > r * r) continue;
                size_t i = size_t(y * W + x);
                if (g.level[i] > eye) continue;
                see(o.player, i);
            }
    });
    if (rules.advancedEffects)  // reveal areas (spy, scouting flares)
        w.each<Area, Owner, Transform>([&](Entity, Area& a, Owner& o, Transform& tr) {
            if (o.player == 0 || o.player >= np || a.effList < 0) return;
            const EffectDef& e = rules.payloads[size_t(a.effList)][size_t(a.effIndex)];
            Real sight = e.delivery.sight > Real{} ? e.delivery.sight : e.kind == EffectKind::Reveal ? a.radius : Real{};
            if (sight <= Real{} || sim.tick() < a.fireAt) return;
            int r = int(sight.floorInt());
            int cx, cy; gs.grid.cellXY(tr.pos, cx, cy);
            for (int y = std::max(0, cy - r); y <= std::min(H - 1, cy + r); ++y)
                for (int x = std::max(0, cx - r); x <= std::min(W - 1, cx + r); ++x)
                    if ((x - cx) * (x - cx) + (y - cy) * (y - cy) <= r * r)
                        see(o.player, size_t(y * W + x)); // tracked in visibleCells, so it fades back to explored
        });
    if (gridFieldsData(sim.world()))   // grid fields with a reveal effect (creep sight, burning cells light up)
        gridFieldReveal(sim, [&](uint8_t p, size_t i) { if (p < np) see(p, i); });
}

// Reference on spheres (brute force, the pre-cache algorithm).
void visionSphereRef(Simulation& sim, const Rules& rules, const GameCore& queries) {
    World& w = sim.world();
    GameState& gs = *sim.world().resource<GameState>();
    const MapGrid& g = gs.grid;
    const Surface& S = *gs.grid.surf;
    const size_t np = game::sideCount<game::SideVision>(w);
    std::vector<std::vector<uint8_t>> sharers(np);
    for (size_t p = 1; p < np; ++p) for (size_t q = 1; q < np; ++q) if (q == p || (rules.fog.shareAllies && sim.allied(uint8_t(p), uint8_t(q)))) sharers[p].push_back(uint8_t(q));
    auto see = [&](uint8_t owner, size_t i) {
        for (uint8_t q : sharers[owner]) {
            uint8_t& v = game::sideOf<game::SideVision>(w, q).cells[i];
            if (v != 2) { v = 2; game::sideOf<game::SideVisibleCells>(w, q).cells.push_back(int32_t(i)); }
        }
    };
    const bool los = (g.hf && rules.heights.blockVision) || rules.fog.lineOfSight;
    std::vector<int32_t> cells;
    // ground radius per cell (lazily filled; 0 = not yet): terrain + vision blockers (structures with
    // vision.blocks over their footprint, undug rock)
    std::vector<Real> ground(los ? g.flags.size() : 0);
    std::vector<Real> blockers(los ? g.flags.size() : 0);
    if (los) {
        const Real rock = rules.fog.rockHeight;
        if (rock > Real{}) for (size_t i = 0; i < g.dig.size(); ++i) if (g.dig[i]) blockers[i] = rock;
        w.each<Unit, Transform>([&](Entity e, Unit& u, Transform& tr) {
            const UnitType& t = rules.types[u.type];
            if (t.visionBlock <= Real{} || u.hp <= Real{}) return;
            if (auto* f = w.tryGet<Footprint>(e); f && f->x >= 0) {
                for (int y = 0; y < f->h; ++y) for (int x = 0; x < f->w; ++x) { Real& b = blockers[size_t((f->y + y) * g.w + f->x + x)]; b = fxMax(b, t.visionBlock); }
            } else if (const int c = g.cellOf(tr.pos); c >= 0) blockers[size_t(c)] = fxMax(blockers[size_t(c)], t.visionBlock);
        });
    }
    auto occHeight = [&](int c) { return S.cellHeight(c) + blockers[size_t(c)]; };
    w.each<Unit, Owner, Transform>([&](Entity e, Unit& u, Owner& o, Transform& tr) {
        if (o.player == 0 || o.player >= np || (u.flags & kUnitInHand)) return;
        const UnitType& t = rules.types[u.type];
        const Real sight = queries.stat(sim, e, Stat::Sight);
        const int body = S.bodyAt(tr.pos);
        if (!S.bodies[size_t(body)].hasSurface()) return;
        const int c = S.cellAt(tr.pos);
        // cells are ~0.8 of the mean size near face corners: widen the square, then test the distance
        const Real cs = S.cellSize(body);
        const int k = int((sight / (cs * Real::fromRatio(8, 10))).floorInt()) + 1;
        const bool air = (t.layer & kLayerAir) != 0;
        const Vec3 o3 = Surface::anchor(body);
        const Vec3 eye = air || t.seesOver ? tr.pos : S.project(tr.pos, rules.terrain.eyeHeight + t.eyeHeight);
        const Real R = S.bodies[size_t(body)].radius;
        cells.clear();
        const int M = S.cubeOf(body).faceSize();
        if (k >= M) { for (int i = 0; i < 6 * M * M; ++i) { const spatial::SphereCell sc = S.cubeOf(body).cell(i); cells.push_back(S.gridCell(body, sc.face, sc.x, sc.y)); } }
        else
            for (int dy = -k; dy <= k; ++dy)
                for (int dx = -k; dx <= k; ++dx) {
                    int n = S.offset(c, dx, dy);
                    if (n < 0) { const int mid = S.offset(c, 0, dy); n = mid < 0 ? -1 : S.offset(mid, dx, 0); }
                    if (n >= 0) cells.push_back(n);
                }
        const std::vector<uint8_t>& mine = game::sideOf<game::SideVision>(w, o.player).cells;
        for (int32_t n : cells) {
            if (mine[size_t(n)] == 2) continue;   // already lit for this owner (and its sharers) this pass
            const Vec3 cc = S.cellCenter(n);
            if (dist2D(cc, tr.pos) > sight) continue;
            if (los && !air && !t.seesOver) {
                // march the 3D sight line in radial terms: at sample k the line's distance from the centre
                // must stay above the ground radius of the cell under it (hills and the horizon). The cell
                // under a sample is found with cellFromDir (table lookup, no trigonometry); ground radii are
                // cached per cell for this pass.
                const Vec3 tgt = cc + S.cellDir(n) * rules.terrain.targetHeight;
                const int steps = int((dist2D(cc, tr.pos) / cs).floorInt()) + 1;   // about one sample per cell
                bool visible = true;
                for (int st = 1; st < steps && visible; ++st) {
                    const Vec3 p = eye + (tgt - eye) * Real::fromRatio(st, steps);
                    const Vec3 l = p - o3;
                    const spatial::SphereCell sc = S.cubeOf(body).cell(S.cubeOf(body).cellFromDir(l));
                    const int gc = S.gridCell(body, sc.face, sc.x, sc.y);
                    Real& gr = ground[size_t(gc)];
                    if (gr == Real{}) gr = R + occHeight(gc) + fromQ16(1);
                    if (l.lengthSq() < gr * gr) visible = false;
                }
                if (!visible) continue;
            }
            see(o.player, size_t(n));
        }
    });
}

} // namespace

void sysVision(Simulation& sim) {
    if (sim.tick() % 5 != 0) return;
    const Rules& rules = *gameRules(sim.world());
    const GameCore& queries = hostOf(sim);
    visionPass(sim, rules, queries);
    updateFogMemory(sim, rules, queries);
}

} // namespace aiverse::game
