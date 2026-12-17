// Navigation mesh of the NAV library (docs/nav.md): walkability source -> rectangles + portals, A* + funnel,
// tile refresh, off-mesh links. Searches run on BestFirstSearch.h.
//
// A module describes walkability as a raster of columns on the XZ plane; every column holds zero or more walkable
// spans (surfaces at a height) and the module answers whether an agent can cross between spans of orthogonal
// neighbour columns (nav::Source). The mesh merges linked spans into rectangles (never across tile borders, so a
// change rebuilds only its tiles), links rectangles through portals (with wall corners marked), searches A* over
// rectangles and pulls the corridor into an any-angle path (funnel). The map grid feeds it cells, the bots library
// feeds it spans from AABB collision; nothing here knows a game type.
//
// Deterministic: Fixed / integer math only, fixed iteration order, ties broken by ids. Pure function of the source:
// an incrementally refreshed mesh equals a mesh built from scratch (rectangles and portals are tile-local).
#pragma once
#include <algorithm>
#include <array>
#include <chrono>
#include <concepts>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>
#include "engine/core/Fixed.h"
#include "engine/core/Hash.h"
#include "engine/nav/BestFirstSearch.h"
#include "engine/spatial/IntegerCellRange.h"

namespace aiverse::nav {

struct Span {
    Real y;               // surface height
    uint16_t area = 0;     // area class: rectangles merge only equal areas; Query::areaCost scales travel cost
};

// Borrow a concrete column source only for build/refresh. Spans are appended in
// ascending height order. The link test between neighbours must be symmetric.
template<class T>
concept Source = requires(const T& source, int32_t x, int32_t z, uint32_t i, std::vector<Span>& out) {
    { source.spans(x, z, out) } -> std::same_as<void>;
    { source.link(x, z, i, x, z, i) } -> std::same_as<bool>;
};

struct Config {
    int32_t width = 0, depth = 0;      // columns along x and z
    Real originX, originZ;            // world position of the corner of column (0, 0)
    Real cell = Real::fromInt(1);    // column size in world units
    int32_t tile = 32;                 // rectangles never cross tile borders (local rebuilds)
    bool flat = true;                  // merge only spans of equal height (false: any linked spans)
    uint32_t maxSpans = 1u << 24;      // build fails beyond this (explicit, never truncated)
    // Tile classification (0: off): a tile whose merge gives more than maxRectRatio rectangles per span is "coarse" -
    // a maze where rectangles shrink to cells and buy nothing. It keeps no rectangles; callers route through it with
    // their own solver (the map grid's composite pathing: grid A*). Pure function of the tile, so classes refresh with the tile.
    Real maxRectRatio;
};

struct TileInfo { int32_t x0 = 0, z0 = 0, w = 0, d = 0; uint32_t spans = 0, merged = 0; bool coarse = false; };

struct Rect {
    int32_t x0 = 0, z0 = 0, x1 = 0, z1 = 0;   // inclusive column bounds
    Real y;                                  // height of its first span
    uint16_t area = 0;
};

struct Portal {
    uint32_t tile = 0, rect = 0;   // the rectangle on the other side (tile, index in tile)
    uint8_t side = 0;              // 0: -x, 1: +x, 2: -z, 3: +z side of the owning rectangle
    uint8_t solid = 0;             // bit 0: wall corner at lo, bit 1: wall corner at hi
    int8_t pushLo = 0, pushHi = 0; // wall beyond that end on one side only: keep off it across the portal too
                                   // (+1: toward the far side, -1: toward the near side)
    Real fixed, lo, hi;           // the portal line: x (sides 0/1) or z (sides 2/3) = fixed, the other axis lo..hi
    Real y;                       // surface height on the far side
};

struct Query {
    Real margin = Real::fromRatio(1, 2);   // distance kept from wall corners (portals shrink, at most to their middle)
    Real yTolerance = Real::fromInt(1);    // locating points among stacked spans
    size_t maxVisits = 8192;                 // rectangles expanded by A* before giving up
    const std::vector<Real>* areaCost = nullptr;   // per area id cost multiplier (missing: 1)
    // Corridor search. false (default): A* over rectangles, entering each at the point where the straight line to the
    // goal meets the portal - fast (open areas: ~3x the grid), but now and then a longer corridor (a few % on open
    // maps). true: A* over portal points (both shrunk ends + middle) - the best corridor of those points, paths a few
    // % shorter than string-pulled grid paths at about grid speed in open areas; slow in mazes (many tiny portals).
    bool bestCorridor = false;
    // Area filter: rectangles of area a < 64 are entered only when bit a is set (agent types: e.g. no water for
    // walkers). Areas >= 64 always pass. The start and goal rectangles are not filtered.
    uint64_t areaMask = ~0ull;
};

// Off-mesh link between two points on the mesh (NAV stage 2): jump, drop, ladder, door, teleport. Ends are located
// on the mesh at query time (so links survive refreshes); a link whose end is off the mesh is unused.
struct MeshLink {
    Vec3 from, to;
    Real cost;                 // added on top of walking to `from`; 0 = straight distance from -> to
    bool bidirectional = false;
    bool enabled = true;
    uint16_t area = 0;          // filtered by Query::areaMask like rectangles
    uint32_t user = 0;          // owner id (e.g. nav-links id)
};
// A route: walk legs (funnelled points, first = where the leg starts) and link legs ({takeoff, landing}).
struct RouteLeg {
    std::vector<Vec3> points;
    uint32_t link = 0xFFFFFFFFu;   // link index for link legs
    bool reverse = false;          // two-way link crossed to -> from
    bool isLink() const { return link != 0xFFFFFFFFu; }
};
inline constexpr uint32_t kRouteViaLink = 0x80000000u;   // Route::via: link step (| link index, | 1 << 30 reversed)
struct Route {
    std::vector<RouteLeg> legs;
    std::vector<uint32_t> corridor;   // rectangles in order (a link jumps between two of them)
    std::vector<uint32_t> via;        // per corridor entry: portal index in the previous rectangle's portals, or
                                      // kRouteViaLink | link (| 1 << 30 when reversed); via[0] = kNone
    Real cost;                       // search cost (walk distances x area cost + link costs)
};

struct RefreshTelemetry {
    uint64_t revision=0,elapsedNs=0;
    size_t rebuiltTiles=0,portalTiles=0,rectangles=0;
    std::vector<uint32_t> tileIds; // bounded sample, not stable polygon identities
};
// Simple stupid funnel (string pulling through a chain of gates): gates[0] is
// the start (l == r), the last gate the goal; every gate's l / r are its left
// and right ends as seen walking through it. corners receives each funnel
// corner in order as (gate index, side 0 = left end, 1 = right end). Pure
// fixed point; Mesh::funnel runs it on the portal chain and the GPU twin
// (GpuNavFunnel.h) reproduces it bit for bit.
struct FunnelGate { Vec2 l, r; };
inline Real funnelCross(Vec2 a, Vec2 b) { return a.x * b.y - a.y * b.x; }
inline void funnelCorners(const std::vector<FunnelGate>& gates, std::vector<std::pair<uint32_t, uint8_t>>& corners) {
    corners.clear();
    if (gates.empty()) return;
    Vec2 apex = gates[0].l, L = apex, R = apex;
    size_t ai = 0, li = 0, ri = 0;
    for (size_t i = 1; i < gates.size(); ++i) {
        const FunnelGate& gt = gates[i];
        // right edge
        if (funnelCross(R - apex, gt.r - apex) >= Real{}) {
            if (apex == R || funnelCross(L - apex, gt.r - apex) <= Real{}) { R = gt.r; ri = i; }
            else {
                corners.push_back({uint32_t(li), 0});
                apex = L; ai = li; R = L; ri = li;
                i = ai;
                continue;
            }
        }
        // left edge
        if (funnelCross(L - apex, gt.l - apex) <= Real{}) {
            if (apex == L || funnelCross(R - apex, gt.l - apex) >= Real{}) { L = gt.l; li = i; }
            else {
                corners.push_back({uint32_t(ri), 1});
                apex = R; ai = ri; L = R; li = ri;
                i = ai;
                continue;
            }
        }
    }
}

class Mesh {
public:
    static constexpr uint32_t kNone = 0xFFFFFFFFu;

    bool build(const Source auto& src, const Config& cfg, std::string* err = nullptr) {
        if (cfg.width <= 0 || cfg.depth <= 0 || cfg.tile <= 0 || cfg.tile > 1024 || cfg.cell <= Real{}) {
            if (err) *err = "navmesh: invalid size, tile or cell";
            return false;
        }
        lastRefresh_.reset();
        cfg_ = cfg;
        tw_ = (cfg.width + cfg.tile - 1) / cfg.tile;
        td_ = (cfg.depth + cfg.tile - 1) / cfg.tile;
        tiles_.assign(size_t(tw_) * size_t(td_), Tile{});
        for (int32_t tz = 0; tz < td_; ++tz)
            for (int32_t tx = 0; tx < tw_; ++tx) {
                Tile& t = tiles_[size_t(tz * tw_ + tx)];
                t.x0 = tx * cfg.tile; t.z0 = tz * cfg.tile;
                t.w = std::min(cfg.tile, cfg.width - t.x0); t.d = std::min(cfg.tile, cfg.depth - t.z0);
            }
        built_ = true;
        markAllDirty();
        return refresh(src, err);
    }
    bool built() const { return built_; }
    const Config& config() const { return cfg_; }

    // Columns whose spans or links may have changed (inclusive, clamped). Applied by the next refresh().
    void markDirty(int32_t x0, int32_t z0, int32_t x1, int32_t z1) {
        if (!built_) return;
        x0 = std::max(0, x0); z0 = std::max(0, z0); x1 = std::min(cfg_.width - 1, x1); z1 = std::min(cfg_.depth - 1, z1);
        if (x0 > x1 || z0 > z1) return;
        std::array<int64_t,2> lo{},hi{};
        if(!aiverse::spatial::boundedCellRange(std::array<int64_t,2>{x0,z0},
                std::array<int64_t,2>{x1,z1},cfg_.tile,tiles_.size(),lo,hi))return;
        aiverse::spatial::visitCellRange(lo,hi,[&](const auto& cell){
            tiles_[size_t(cell[1])*size_t(tw_)+size_t(cell[0])].dirty=true;
        });
        anyDirty_ = true;
    }
    void markAllDirty() { for (auto& t : tiles_) t.dirty = true; anyDirty_ = !tiles_.empty(); }
    bool dirty() const { return anyDirty_; }
    void setRefreshTelemetryEnabled(bool enabled){telemetryEnabled_=enabled;if(!enabled)lastRefresh_.reset();}
    const std::optional<RefreshTelemetry>& lastRefreshTelemetry()const noexcept{return lastRefresh_;}

    // Rebuilds dirty tiles (spans, rectangles) and the portals of every tile that can see them.
    bool refresh(const Source auto& src, std::string* err = nullptr) {
        if (!anyDirty_) return true;
        const auto started=telemetryEnabled_?std::chrono::steady_clock::now():std::chrono::steady_clock::time_point{};
        RefreshTelemetry measured;
        std::vector<uint8_t> edges(tiles_.size(), 0);
        std::vector<Span> tmp;
        for (size_t i = 0; i < tiles_.size(); ++i) {
            if (!tiles_[i].dirty) continue;
            rebuildTile(src, tiles_[i], tmp);
            if(telemetryEnabled_){++measured.rebuiltTiles;if(measured.tileIds.size()<128)measured.tileIds.push_back(uint32_t(i));}
            const int32_t tx = int32_t(i) % tw_, tz = int32_t(i) / tw_;
            // a tile's portals look one column into its 8 neighbours (corner checks): refresh all of them
            for (int32_t dz = -1; dz <= 1; ++dz)
                for (int32_t dx = -1; dx <= 1; ++dx)
                    if (tx + dx >= 0 && tz + dz >= 0 && tx + dx < tw_ && tz + dz < td_) edges[size_t((tz + dz) * tw_ + tx + dx)] = 1;
        }
        size_t spans = 0;
        for (auto& t : tiles_) spans += t.spans.size();
        if (spans > cfg_.maxSpans) {
            if (err) *err = "navmesh: span budget exceeded; use a smaller region or larger cells";
            for (auto& t : tiles_) t.dirty = true;
            return false;
        }
        for (size_t i = 0; i < tiles_.size(); ++i) {
            tiles_[i].dirty = false;
            if (edges[i]) {rebuildPortals(src, uint32_t(i));if(telemetryEnabled_)++measured.portalTiles;}
        }
        base_.assign(tiles_.size() + 1, 0);
        for (size_t i = 0; i < tiles_.size(); ++i) base_[i + 1] = base_[i] + uint32_t(tiles_[i].rects.size());
        // portal slots (dense, rectangle order) for the portal-point search
        slotBase_.assign(rectCount() + 1, 0);
        slotOwner_.clear(); slotIndex_.clear(); slotPortal_.clear(); slotTarget_.clear(); rectArea_.clear();
        for (uint32_t id = 0; id < rectCount(); ++id) {
            const auto& ps = portals(id);
            rectArea_.push_back(rect(id).area);
            slotBase_[id + 1] = slotBase_[id] + uint32_t(ps.size());
            for (uint32_t i = 0; i < ps.size(); ++i) {
                slotOwner_.push_back(id); slotIndex_.push_back(i); slotPortal_.push_back(&ps[i]); slotTarget_.push_back(idOf(ps[i].tile, ps[i].rect));
            }
        }
        anyDirty_ = false;
        ++revision_;
        if(telemetryEnabled_){
            measured.revision=revision_;measured.rectangles=rectCount();
            measured.elapsedNs=uint64_t(std::max<int64_t>(0,std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-started).count()));
            lastRefresh_=std::move(measured);
        }
        return true;
    }
    uint64_t revision() const { return revision_; }
    // Only after rebuilding the exact source at a deterministic snapshot
    // barrier; retain the saved revision used by persisted path cursors.
    bool restoreRebuiltRevision(uint64_t revision){
        if(!built_||anyDirty_||!revision)return false;
        revision_=revision;lastRefresh_.reset();return true;
    }
    size_t lastVisits() const { return lastVisits_; }   // rectangles the last rectangle search expanded (diagnostics)

    // Tiles (classification, statistics). merged: rectangles the merge produced (also for coarse tiles).
    size_t tileCount() const { return tiles_.size(); }
    int32_t tileSize() const { return cfg_.tile; }
    TileInfo tileInfo(size_t i) const {
        const Tile& t = tiles_[i];
        return {t.x0, t.z0, t.w, t.d, uint32_t(t.spans.size()), t.merged, t.coarse};
    }
    // Column (x, z) lies in a coarse tile (or outside the mesh).
    bool coarseAt(int32_t x, int32_t z) const { return !inside(x, z) || tiles_[tileIndex(x, z)].coarse; }

    // Rectangles: dense ids in tile order, stable until a refresh rebuilds tiles.
    size_t rectCount() const { return base_.empty() ? 0 : base_.back(); }
    uint32_t idOf(uint32_t tile, uint32_t local) const { return base_[tile] + local; }
    const Rect& rect(uint32_t id) const { auto [t, l] = split(id); return tiles_[t].rects[l]; }
    const std::vector<Portal>& portals(uint32_t id) const { auto [t, l] = split(id); return tiles_[t].portals[l]; }
    std::vector<uint32_t> neighbors(uint32_t id) const {
        std::vector<uint32_t> out;
        for (const auto& p : portals(id)) out.push_back(idOf(p.tile, p.rect));
        std::sort(out.begin(), out.end());
        out.erase(std::unique(out.begin(), out.end()), out.end());
        return out;
    }
    // World corners of a rectangle (x0, z0) - (x1, z1).
    Real worldX(int32_t col) const { return cfg_.originX + cfg_.cell * int64_t(col); }
    Real worldZ(int32_t row) const { return cfg_.originZ + cfg_.cell * int64_t(row); }

    // Rectangle under a point: its column, the span nearest in height within the tolerance.
    std::optional<uint32_t> locate(Vec3 p, Real yTolerance = Real::fromInt(1)) const {
        if (!built_ || anyDirty_ || base_.empty()) return {};
        int32_t cx=0,cz=0;
        if(!aiverse::spatial::boundedOriginCell(q16(p.x),q16(cfg_.originX),q16(cfg_.cell),cfg_.width,cx)||
           !aiverse::spatial::boundedOriginCell(q16(p.z),q16(cfg_.originZ),q16(cfg_.cell),cfg_.depth,cz))return {};
        const uint32_t ti = tileIndex(cx,cz);
        const Tile& t = tiles_[ti];
        const uint32_t col = uint32_t((int32_t(cz) - t.z0) * t.w + (int32_t(cx) - t.x0));
        uint32_t best = kNone;
        Real bestD = yTolerance;
        for (uint32_t s = t.colFirst[col]; s < t.colFirst[col + 1]; ++s) {
            const Real d = fxAbs(t.spans[s].y - p.y);
            if (d <= bestD && (best == kNone || d < bestD)) { best = s; bestD = d; }
        }
        if (best == kNone || t.spanRect[best] == kNone) return {};
        return idOf(ti, t.spanRect[best]);
    }

    // Any-angle path from -> to: out = from, corners..., to. corridor (optional): the rectangles crossed.
    // False: a point off the mesh, no connection, or the visit budget ran out.
    // via (optional): per corridor entry the portal index in the previous rectangle's portals (via[0] = kNone).
    bool findPath(Vec3 from, Vec3 to, const Query& q, std::vector<Vec3>& out, std::vector<uint32_t>* corridor = nullptr,
                  std::vector<uint32_t>* via = nullptr) const {
        out.clear();
        if (corridor) corridor->clear();
        if (via) via->clear();
        auto s = locate(from, q.yTolerance), g = locate(to, q.yTolerance);
        if (!s || !g) return false;
        if (*s == *g) {
            out = {from, to};
            if (corridor) corridor->push_back(*s);
            if (via) via->push_back(kNone);
            return true;
        }
        if (q.bestCorridor) return portalSearch(from, to, *s, *g, q, out, corridor, via);
        const size_t n = rectCount();
        if (gCost_.size() != n) { gCost_.assign(n, Real{}); stamp_.assign(n, 0); parent_.assign(n, kNone); via_.assign(n, kNone); entry_.assign(n, Vec2{}); closed_.assign(n, 0); }
        if (++search_ == 0) { std::fill(stamp_.begin(), stamp_.end(), 0u); search_ = 1; }
        struct Node { Real f; uint32_t id; };
        struct Worse { bool operator()(const Node& a, const Node& b) const { return a.f != b.f ? a.f > b.f : a.id > b.id; } };
        SearchFrontier<Node, Worse> heap;   // SPATIUM best-first search (BestFirstSearch.h)
        const Vec2 goal = to.xz();
        auto open = [&](uint32_t id, Real gc, Vec2 at, uint32_t par, uint32_t via) {
            stamp_[id] = search_; closed_[id] = 0; gCost_[id] = gc; entry_[id] = at; parent_[id] = par; via_[id] = via;
            heap.push({gc + (goal - at).length(), id});
        };
        open(*s, Real{}, from.xz(), kNone, kNone);
        size_t visits = q.maxVisits;
        bool found = false;
        runBestFirstSearch(heap,
            [&](const Node& cur) {
                if (closed_[cur.id]) return SearchStep::Skip;
                closed_[cur.id] = 1;
                if (cur.id == *g) { found = true; return SearchStep::Stop; }
                if (visits == 0) return SearchStep::Stop;
                --visits;
                return SearchStep::Expand;
            },
            [&](const Node& cur, auto&) {
                const Rect& r = rect(cur.id);
                const Real mul = q.areaCost && r.area < q.areaCost->size() ? (*q.areaCost)[r.area] : Real::fromInt(1);
                const auto& ps = portals(cur.id);
                for (uint32_t pi = 0; pi < ps.size(); ++pi) {
                    const Portal& p = ps[pi];
                    const uint32_t nb = idOf(p.tile, p.rect);
                    if (stamp_[nb] == search_ && closed_[nb]) continue;
                    if (!areaAllowed(q, rect(nb).area) && nb != *g) continue;
                    const Vec2 at = crossing(p, entry_[cur.id], goal, q.margin);
                    const Real gc = gCost_[cur.id] + (at - entry_[cur.id]).length() * mul;
                    if (stamp_[nb] == search_ && gc >= gCost_[nb]) continue;
                    open(nb, gc, at, cur.id, pi);
                }
            });
        lastVisits_ = q.maxVisits - visits;
        if (!found) return false;
        std::vector<const Portal*> chain;
        for (uint32_t id = *g; parent_[id] != kNone; id = parent_[id]) {
            chain.push_back(&portals(parent_[id])[via_[id]]);
            if (corridor) corridor->push_back(id);
            if (via) via->push_back(via_[id]);
        }
        if (corridor) { corridor->push_back(*s); std::reverse(corridor->begin(), corridor->end()); }
        if (via) { via->push_back(kNone); std::reverse(via->begin(), via->end()); }
        std::reverse(chain.begin(), chain.end());
        std::vector<uint32_t> ids;
        for (uint32_t id = *g;; id = parent_[id]) { ids.push_back(id); if (parent_[id] == kNone) break; }
        funnel(from, to, chain, ids, q.margin, out);
        return true;
    }

    // ---- Off-mesh links (NAV stage 2) ----
    void setLinks(std::vector<MeshLink> links) { links_ = std::move(links); }
    const std::vector<MeshLink>& links() const { return links_; }
    void setLinkEnabled(uint32_t i, bool on) { if (i < links_.size()) links_[i].enabled = on; }
    static Real linkCost(const MeshLink& l) { return l.cost > Real{} ? l.cost : (l.to - l.from).length(); }

    // Route from -> to over rectangles and off-mesh links: A* over rectangles (entry points as findPath) where a
    // rectangle holding a link's takeoff also reaches the landing rectangle (cost: walk to the takeoff x area cost +
    // link cost). The bound is the straight distance relaxed through the links (admissible with teleports). Walk legs
    // are funnelled like findPath. Without usable links it returns findPath's path as one walk leg.
    bool findRoute(Vec3 from, Vec3 to, const Query& q, Route& out) const {
        out = Route{};
        auto s = locate(from, q.yTolerance), g = locate(to, q.yTolerance);
        if (!s || !g) return false;
        struct Hop { uint32_t rect, link; bool reverse; uint32_t land; Vec3 at, dest; };
        std::vector<Hop> hops;
        for (uint32_t i = 0; i < links_.size(); ++i) {
            const MeshLink& l = links_[i];
            if (!l.enabled || !areaAllowed(q, l.area)) continue;
            auto a = locate(l.from, q.yTolerance), b = locate(l.to, q.yTolerance);
            if (!a || !b) continue;
            hops.push_back({*a, i, false, *b, l.from, l.to});
            if (l.bidirectional) hops.push_back({*b, i, true, *a, l.to, l.from});
        }
        if (hops.empty()) {
            std::vector<Vec3> pts;
            if (!findPath(from, to, q, pts, &out.corridor, &out.via)) return false;
            for (size_t i = 1; i < pts.size(); ++i) out.cost += (pts[i] - pts[i - 1]).xz().length();
            out.legs.push_back({std::move(pts)});
            return true;
        }
        std::stable_sort(hops.begin(), hops.end(), [](const Hop& a, const Hop& b) { return a.rect < b.rect; });
        // relaxed bound: W[h] = cost of hop h + bound from its landing
        const Vec2 goal = to.xz();
        std::vector<Real> W(hops.size());
        {
            std::vector<uint8_t> done(hops.size(), 0);
            for (size_t i = 0; i < hops.size(); ++i) W[i] = linkCost(links_[hops[i].link]) + (goal - hops[i].dest.xz()).length();
            for (size_t it = 0; it < hops.size(); ++it) {
                size_t u = hops.size();
                for (size_t i = 0; i < hops.size(); ++i) if (!done[i] && (u == hops.size() || W[i] < W[u])) u = i;
                if (u == hops.size()) break;
                done[u] = 1;
                for (size_t f = 0; f < hops.size(); ++f) if (!done[f]) {
                    const Real c = linkCost(links_[hops[f].link]) + (hops[u].at.xz() - hops[f].dest.xz()).length() + W[u];
                    if (c < W[f]) W[f] = c;
                }
            }
        }
        auto bound = [&](Vec2 p) {
            Real h = (goal - p).length();
            for (size_t i = 0; i < hops.size(); ++i) h = fxMin(h, (hops[i].at.xz() - p).length() + W[i]);
            return h;
        };
        const size_t n = rectCount();
        std::vector<Real> gc(n);
        std::vector<uint32_t> par(n, kNone), via(n, kNone), stamp(n, 0);
        std::vector<Vec2> entry(n);
        std::vector<Real> entryY(n);
        std::vector<uint8_t> closed(n, 0);
        struct Node { Real f; uint32_t id; };
        struct Worse { bool operator()(const Node& a, const Node& b) const { return a.f != b.f ? a.f > b.f : a.id > b.id; } };
        SearchFrontier<Node, Worse> heap;
        auto open = [&](uint32_t id, Real c, Vec2 at, Real y, uint32_t p, uint32_t v) {
            stamp[id] = 1; closed[id] = 0; gc[id] = c; entry[id] = at; entryY[id] = y; par[id] = p; via[id] = v;
            heap.push({c + bound(at), id});
        };
        open(*s, Real{}, from.xz(), from.y, kNone, kNone);
        size_t visits = q.maxVisits;
        bool found = false;
        constexpr uint32_t kHop = 0x80000000u;
        runBestFirstSearch(heap,
            [&](const Node& cur) {
                if (closed[cur.id]) return SearchStep::Skip;
                closed[cur.id] = 1;
                if (cur.id == *g) { found = true; return SearchStep::Stop; }
                if (visits == 0) return SearchStep::Stop;
                --visits;
                return SearchStep::Expand;
            },
            [&](const Node& cur, auto&) {
                const Rect& r = rect(cur.id);
                const Real mul = q.areaCost && r.area < q.areaCost->size() ? (*q.areaCost)[r.area] : Real::fromInt(1);
                const auto& ps = portals(cur.id);
                for (uint32_t pi = 0; pi < ps.size(); ++pi) {
                    const Portal& p = ps[pi];
                    const uint32_t nb = idOf(p.tile, p.rect);
                    if (stamp[nb] && closed[nb]) continue;
                    if (!areaAllowed(q, rect(nb).area) && nb != *g) continue;
                    const Vec2 at = crossing(p, entry[cur.id], goal, q.margin);
                    const Real c = gc[cur.id] + (at - entry[cur.id]).length() * mul;
                    if (stamp[nb] && c >= gc[nb]) continue;
                    open(nb, c, at, p.y, cur.id, pi);
                }
                auto it = std::lower_bound(hops.begin(), hops.end(), cur.id, [](const Hop& h, uint32_t r) { return h.rect < r; });
                for (; it != hops.end() && it->rect == cur.id; ++it) {
                    const uint32_t nb = it->land;
                    if (stamp[nb] && closed[nb]) continue;
                    const Real c = gc[cur.id] + (it->at.xz() - entry[cur.id]).length() * mul + linkCost(links_[it->link]);
                    if (stamp[nb] && c >= gc[nb]) continue;
                    open(nb, c, it->dest.xz(), it->dest.y, cur.id, kHop | uint32_t(it - hops.begin()));
                }
            });
        lastVisits_ = q.maxVisits - visits;
        if (!found) return false;
        out.cost = gc[*g] + (goal - entry[*g]).length();
        std::vector<uint32_t> ids;
        for (uint32_t id = *g;; id = par[id]) { ids.push_back(id); if (par[id] == kNone) break; }
        std::reverse(ids.begin(), ids.end());
        out.corridor = ids;
        out.via.assign(1, kNone);
        for (size_t i = 1; i < ids.size(); ++i) {
            const uint32_t v = via[ids[i]];
            out.via.push_back(v & kHop ? kRouteViaLink | hops[v & ~kHop].link | (hops[v & ~kHop].reverse ? 1u << 30 : 0u) : v);
        }
        // split at hops
        Vec3 legFrom = from;
        std::vector<const Portal*> chain;
        std::vector<uint32_t> segIds{ids[0]};
        auto flush = [&](Vec3 legTo) {
            RouteLeg leg;
            std::vector<uint32_t> rev(segIds.rbegin(), segIds.rend());
            funnel(legFrom, legTo, chain, rev, q.margin, leg.points);
            out.legs.push_back(std::move(leg));
            chain.clear();
        };
        for (size_t i = 1; i < ids.size(); ++i) {
            const uint32_t v = via[ids[i]];
            if (v & kHop) {
                const Hop& h = hops[v & ~kHop];
                flush(h.at);
                RouteLeg leg; leg.points = {h.at, h.dest}; leg.link = h.link; leg.reverse = h.reverse;
                out.legs.push_back(std::move(leg));
                legFrom = h.dest;
                segIds.assign(1, ids[i]);
            } else {
                chain.push_back(&portals(ids[i - 1])[v]);
                segIds.push_back(ids[i]);
            }
        }
        flush(to);
        return true;
    }

    // ---- Corridor helpers (NAV stage 2c, PathCorridor.h) ----
    // Closed world bounds of a rectangle: min x, min z, max x, max z.
    std::array<Real, 4> rectBounds(uint32_t id) const {
        const Rect& r = rect(id);
        return {worldX(r.x0), worldZ(r.z0), worldX(r.x1 + 1), worldZ(r.z1 + 1)};
    }
    // Surface height of rectangle `id` at p (its span in p's column; rectangle height when p is outside it).
    Real surfaceY(uint32_t id, Vec2 p) const {
        auto [ti, local] = split(id);
        const Tile& t = tiles_[ti];
        const Rect& r = t.rects[local];
        int32_t cx = 0, cz = 0;
        if (!aiverse::spatial::boundedOriginCell(q16(p.x), q16(cfg_.originX), q16(cfg_.cell), cfg_.width, cx) ||
            !aiverse::spatial::boundedOriginCell(q16(p.y), q16(cfg_.originZ), q16(cfg_.cell), cfg_.depth, cz))
            return r.y;
        cx = std::clamp(cx, r.x0, r.x1); cz = std::clamp(cz, r.z0, r.z1);
        const uint32_t col = uint32_t((cz - t.z0) * t.w + (cx - t.x0));
        for (uint32_t sp = t.colFirst[col]; sp < t.colFirst[col + 1]; ++sp)
            if (t.spanRect[sp] == local) return t.spans[sp].y;
        return r.y;
    }
    // Straight walk over the surface from `from` (inside rectangle `start`) toward `to`, crossing portals.
    // reached: no wall on the way; else t = fraction where the walk leaves the last rectangle (wall).
    // visited / via: rectangles entered (start first) and the portal index used to enter each (via[0] = kNone).
    struct RayHit { bool reached = false; Real t; uint32_t rect = kNone; uint8_t side = 0; };
    RayHit raycast(uint32_t start, Vec2 from, Vec2 to, std::vector<uint32_t>* visited = nullptr, std::vector<uint32_t>* via = nullptr,
                   uint32_t maxSteps = 256) const {
        RayHit hit;
        if (visited) visited->assign(1, start);
        if (via) via->assign(1, kNone);
        const Vec2 d = to - from;
        const Real one = Real::fromInt(1);
        uint32_t cur = start;
        for (uint32_t step = 0; step < maxSteps; ++step) {
            const auto b = rectBounds(cur);
            Real tx = one, tz = one;
            uint8_t sx = 0, sz = 2;
            if (d.x > Real{}) { tx = (b[2] - from.x) / d.x; sx = 1; } else if (d.x < Real{}) { tx = (b[0] - from.x) / d.x; sx = 0; }
            if (d.y > Real{}) { tz = (b[3] - from.y) / d.y; sz = 3; } else if (d.y < Real{}) { tz = (b[1] - from.y) / d.y; sz = 2; }
            if (d.x == Real{}) tx = one + one;
            if (d.y == Real{}) tz = one + one;
            const Real te = fxMax(Real{}, fxMin(tx, tz));
            hit.rect = cur;
            if (te >= one) { hit.reached = true; hit.t = one; return hit; }
            const Vec2 e{from.x + d.x * te, from.y + d.y * te};
            uint32_t next = kNone, pi = kNone;
            for (int pass = 0; pass < 2 && next == kNone; ++pass) {
                const bool useX = pass == 0 ? tx <= tz : tx > tz;
                if (pass == 1 && tx != tz) break;   // only a corner exit tries the other side
                const uint8_t side = useX ? sx : sz;
                // the exit point is rounded; the true one lies on this side, so clamp it to the side's extent
                const Real along = side < 2 ? fxMin(b[3], fxMax(b[1], e.y)) : fxMin(b[2], fxMax(b[0], e.x));
                const auto& ps = portals(cur);
                for (uint32_t k = 0; k < ps.size(); ++k)
                    if (ps[k].side == side && ps[k].lo <= along && along <= ps[k].hi) { next = idOf(ps[k].tile, ps[k].rect); pi = k; hit.side = side; break; }
                if (next == kNone) hit.side = side;
            }
            if (next == kNone) { hit.t = te; return hit; }
            cur = next;
            if (visited) visited->push_back(cur);
            if (via) via->push_back(pi);
        }
        hit.t = Real{};
        return hit;
    }
    // Detour-style moveAlongSurface: the reachable point nearest to `to` along the walk (slides along the wall
    // rectangle it stops in). Returns the end rectangle; visited / via as raycast.
    uint32_t moveAlongSurface(uint32_t start, Vec2 from, Vec2 to, Vec2& result, std::vector<uint32_t>* visited = nullptr,
                              std::vector<uint32_t>* via = nullptr) const {
        const RayHit h = raycast(start, from, to, visited, via);
        if (h.reached) { result = to; return h.rect; }
        const auto b = rectBounds(h.rect);
        result = {fxClamp(to.x, b[0], b[2]), fxClamp(to.y, b[1], b[3])};
        return h.rect;
    }
    // Funnel over a corridor stretch: ids[0..n) with via[i] the portal index of ids[i - 1] (findPath's corridor and
    // via, or a PathCorridor leg). Same points as findPath over that corridor.
    void corridorPoints(Vec3 from, Vec3 to, const uint32_t* ids, const uint32_t* via, size_t n, Real margin, std::vector<Vec3>& out) const {
        std::vector<const Portal*> chain;
        for (size_t i = 1; i < n; ++i) chain.push_back(&portals(ids[i - 1])[via[i]]);
        std::vector<uint32_t> rev(ids, ids + n);
        std::reverse(rev.begin(), rev.end());
        funnel(from, to, chain, rev, margin, out);
    }
    // Portal of rectangle `from` that leads back into `to` across the portal `forward` of `to` (kNone: none).
    uint32_t reversePortal(uint32_t from, uint32_t to, uint32_t forward) const {
        const Portal& f = portals(to)[forward];
        const auto& ps = portals(from);
        for (uint32_t k = 0; k < ps.size(); ++k)
            if (idOf(ps[k].tile, ps[k].rect) == to && (ps[k].side ^ 1u) == f.side && ps[k].lo <= f.hi && f.lo <= ps[k].hi) return k;
        return kNone;
    }

    // Content digest (tests: incremental refresh == fresh build, determinism).
    uint64_t digest() const {
        Hasher h;
        for (const Tile& t : tiles_) {
            h.u32(uint32_t(t.rects.size())); h.u32(t.coarse);
            for (size_t i = 0; i < t.rects.size(); ++i) {
                const Rect& r = t.rects[i];
                h.i32(r.x0); h.i32(r.z0); h.i32(r.x1); h.i32(r.z1); h.fx(r.y); h.u32(r.area);
                for (const Portal& p : t.portals[i]) { h.u32(p.tile); h.u32(p.rect); h.u32(p.side); h.u32(p.solid); h.i32(p.pushLo); h.i32(p.pushHi); h.fx(p.fixed); h.fx(p.lo); h.fx(p.hi); h.fx(p.y); }
            }
        }
        return h.value();
    }

private:
    struct Tile {
        int32_t x0 = 0, z0 = 0, w = 0, d = 0;
        bool dirty = true, coarse = false;
        uint32_t merged = 0;
        std::vector<uint32_t> colFirst;    // w * d + 1, local columns row-major
        std::vector<Span> spans;
        std::vector<uint32_t> spanRect;    // per span: rectangle index in the tile (kNone: none)
        std::vector<Rect> rects;
        std::vector<std::vector<Portal>> portals;
    };
    struct ColRef { const Tile* t = nullptr; uint32_t first = 0, count = 0, tile = 0; };

    Config cfg_;
    int32_t tw_ = 0, td_ = 0;
    bool built_ = false, anyDirty_ = false;
    uint64_t revision_ = 0;
    bool telemetryEnabled_=false;
    std::optional<RefreshTelemetry> lastRefresh_;
    std::vector<Tile> tiles_;
    std::vector<uint32_t> base_;
    std::vector<uint32_t> slotBase_, slotOwner_, slotIndex_, slotTarget_;
    std::vector<const Portal*> slotPortal_;   // valid until the next refresh
    std::vector<uint16_t> rectArea_;
    std::vector<MeshLink> links_;
    static bool areaAllowed(const Query& q, uint16_t area) { return area >= 64 || ((q.areaMask >> area) & 1u); }
    mutable std::vector<Real> pg_;
    mutable std::vector<uint32_t> pstamp_, pparent_;
    mutable std::vector<uint8_t> pclosed_;
    mutable uint32_t psearch_ = 0;

    // A* over portal points: three points per portal (both shrunk ends and the middle), costs = straight distances
    // between points of portals of one rectangle (scaled by its area cost). The corridor of the best point route then
    // goes through the funnel. Ties by node id.
    bool portalSearch(Vec3 from, Vec3 to, uint32_t s, uint32_t g, const Query& q, std::vector<Vec3>& out, std::vector<uint32_t>* corridor,
                      std::vector<uint32_t>* via = nullptr) const {
        const size_t nodes = size_t(slotOwner_.size()) * 3, T = nodes;
        if (pg_.size() != nodes + 1) { pg_.assign(nodes + 1, Real{}); pstamp_.assign(nodes + 1, 0); pparent_.assign(nodes + 1, kNone); pclosed_.assign(nodes + 1, 0); }
        if (++psearch_ == 0) { std::fill(pstamp_.begin(), pstamp_.end(), 0u); psearch_ = 1; }
        const Vec2 goal = to.xz();
        auto point = [&](uint32_t slot, int k) {
            const Portal& p = *slotPortal_[slot];
            Real lo, hi;
            interval(p, q.margin, lo, hi);
            const Real v = k == 0 ? lo : k == 1 ? (lo + hi) / 2 : hi;
            return p.side < 2 ? Vec2{p.fixed, v} : Vec2{v, p.fixed};
        };
        auto mulOf = [&](uint32_t rid) { const uint16_t a = rectArea_[rid]; return q.areaCost && a < q.areaCost->size() ? (*q.areaCost)[a] : Real::fromInt(1); };
        struct Node { Real f; uint32_t id; };
        struct Worse { bool operator()(const Node& a, const Node& b) const { return a.f != b.f ? a.f > b.f : a.id > b.id; } };
        SearchFrontier<Node, Worse> heap;   // SPATIUM best-first search (BestFirstSearch.h)
        auto relax = [&](uint32_t node, Real gc, Real h, uint32_t par) {
            if (pstamp_[node] == psearch_ && (pclosed_[node] || gc >= pg_[node])) return;
            pstamp_[node] = psearch_; pclosed_[node] = 0; pg_[node] = gc; pparent_[node] = par;
            heap.push({gc + h, uint32_t(node)});
        };
        uint32_t prevRect = kNone;
        auto expand = [&](uint32_t rid, Vec2 at, Real gc, uint32_t par) {   // from a point inside rectangle rid
            const Real mul = mulOf(rid);
            for (uint32_t slot = slotBase_[rid]; slot < slotBase_[rid + 1]; ++slot) {
                if (slotTarget_[slot] == prevRect) continue;   // never straight back through the portal just crossed
                if (!areaAllowed(q, rectArea_[slotTarget_[slot]]) && slotTarget_[slot] != g) continue;
                const Portal& p = *slotPortal_[slot];
                const int kinds = p.hi - p.lo > q.margin * 4 ? 3 : 1;   // short portals: their middle only
                for (int k = 0; k < kinds; ++k) {
                    const int kk = kinds == 1 ? 1 : k;
                    const Vec2 pt = point(slot, kk);
                    relax(slot * 3 + uint32_t(kk), gc + (pt - at).length() * mul, (goal - pt).length(), par);
                }
            }
            if (rid == g) relax(uint32_t(T), gc + (goal - at).length() * mul, Real{}, par);
        };
        expand(s, from.xz(), Real{}, kNone);
        size_t visits = q.maxVisits * 3;
        bool found = false;
        runBestFirstSearch(heap,
            [&](const Node& cur) {
                if (pclosed_[cur.id]) return SearchStep::Skip;
                pclosed_[cur.id] = 1;
                if (cur.id == T) { found = true; return SearchStep::Stop; }
                if (visits == 0) return SearchStep::Stop;
                --visits;
                return SearchStep::Expand;
            },
            [&](const Node& cur, auto&) {
                const uint32_t slot = cur.id / 3;
                prevRect = slotOwner_[slot];
                expand(slotTarget_[slot], point(slot, int(cur.id % 3)), pg_[cur.id], cur.id);
            });
        if (!found) return false;
        std::vector<const Portal*> chain;
        std::vector<uint32_t> ids{g};
        if (via) via->clear();
        for (uint32_t node = pparent_[T]; node != kNone; node = pparent_[node]) {
            const uint32_t slot = node / 3;
            chain.push_back(slotPortal_[slot]);
            ids.push_back(slotOwner_[slot]);
            if (via) via->push_back(slotIndex_[slot]);
        }
        std::reverse(chain.begin(), chain.end());
        if (corridor) { *corridor = ids; std::reverse(corridor->begin(), corridor->end()); }
        if (via) { via->push_back(kNone); std::reverse(via->begin(), via->end()); }
        funnel(from, to, chain, ids, q.margin, out);
        return true;
    }
    // search scratch (derived, never part of the result)
    mutable std::vector<Real> gCost_;
    mutable std::vector<uint32_t> stamp_, parent_, via_;
    mutable std::vector<Vec2> entry_;
    mutable std::vector<uint8_t> closed_;
    mutable uint32_t search_ = 0;
    mutable size_t lastVisits_ = 0;

    std::pair<uint32_t, uint32_t> split(uint32_t id) const {
        const uint32_t t = uint32_t(std::upper_bound(base_.begin(), base_.end(), id) - base_.begin()) - 1;
        return {t, id - base_[t]};
    }
    uint32_t tileIndex(int32_t x, int32_t z) const { return uint32_t((z / cfg_.tile) * tw_ + x / cfg_.tile); }
    bool inside(int32_t x, int32_t z) const { return x >= 0 && z >= 0 && x < cfg_.width && z < cfg_.depth; }
    ColRef column(int32_t x, int32_t z) const {
        ColRef c;
        if (!inside(x, z)) return c;
        c.tile = tileIndex(x, z);
        c.t = &tiles_[c.tile];
        const uint32_t col = uint32_t((z - c.t->z0) * c.t->w + (x - c.t->x0));
        c.first = c.t->colFirst[col];
        c.count = c.t->colFirst[col + 1] - c.first;
        return c;
    }
    bool mergeable(const Span& a, const Span& b) const { return a.area == b.area && (!cfg_.flat || a.y == b.y); }

    void rebuildTile(const Source auto& src, Tile& t, std::vector<Span>& tmp) {
        t.colFirst.assign(size_t(t.w) * size_t(t.d) + 1, 0);
        t.spans.clear();
        for (int32_t lz = 0; lz < t.d; ++lz)
            for (int32_t lx = 0; lx < t.w; ++lx) {
                tmp.clear();
                src.spans(t.x0 + lx, t.z0 + lz, tmp);
                t.colFirst[size_t(lz * t.w + lx)] = uint32_t(t.spans.size());
                t.spans.insert(t.spans.end(), tmp.begin(), tmp.end());
            }
        t.colFirst.back() = uint32_t(t.spans.size());
        t.spanRect.assign(t.spans.size(), kNone);
        t.rects.clear();
        auto col = [&](int32_t lx, int32_t lz) { return uint32_t(lz * t.w + lx); };
        auto local = [&](uint32_t span, uint32_t c) { return span - t.colFirst[c]; };
        std::vector<uint32_t> row, next;
        for (int32_t lz = 0; lz < t.d; ++lz)
            for (int32_t lx = 0; lx < t.w; ++lx) {
                const uint32_t c0 = col(lx, lz);
                for (uint32_t s = t.colFirst[c0]; s < t.colFirst[c0 + 1]; ++s) {
                    if (t.spanRect[s] != kNone) continue;
                    // grow along +x
                    row.assign(1, s);
                    for (int32_t cx = lx + 1; cx < t.w; ++cx) {
                        const uint32_t pc = col(cx - 1, lz), cc = col(cx, lz);
                        uint32_t pick = kNone;
                        for (uint32_t u = t.colFirst[cc]; u < t.colFirst[cc + 1] && pick == kNone; ++u)
                            if (t.spanRect[u] == kNone && mergeable(t.spans[s], t.spans[u]) &&
                                src.link(t.x0 + cx - 1, t.z0 + lz, local(row.back(), pc), t.x0 + cx, t.z0 + lz, local(u, cc))) pick = u;
                        if (pick == kNone) break;
                        row.push_back(pick);
                    }
                    const uint32_t id = uint32_t(t.rects.size());
                    for (uint32_t u : row) t.spanRect[u] = id;
                    int32_t lz1 = lz;
                    // grow along +z while a whole linked row exists
                    for (int32_t nz = lz + 1; nz < t.d; ++nz) {
                        next.clear();
                        bool ok = true;
                        for (size_t k = 0; k < row.size() && ok; ++k) {
                            const int32_t cx = lx + int32_t(k);
                            const uint32_t above = col(cx, nz - 1), cc = col(cx, nz);
                            uint32_t pick = kNone;
                            for (uint32_t u = t.colFirst[cc]; u < t.colFirst[cc + 1] && pick == kNone; ++u) {
                                if (t.spanRect[u] != kNone || !mergeable(t.spans[s], t.spans[u])) continue;
                                if (!src.link(t.x0 + cx, t.z0 + nz - 1, local(row[k], above), t.x0 + cx, t.z0 + nz, local(u, cc))) continue;
                                if (k > 0 && !src.link(t.x0 + cx - 1, t.z0 + nz, local(next.back(), col(cx - 1, nz)), t.x0 + cx, t.z0 + nz, local(u, cc))) continue;
                                pick = u;
                            }
                            if (pick == kNone) ok = false;
                            else next.push_back(pick);
                        }
                        if (!ok) break;
                        for (uint32_t u : next) t.spanRect[u] = id;
                        row.swap(next);
                        lz1 = nz;
                    }
                    t.rects.push_back({t.x0 + lx, t.z0 + lz, t.x0 + lx + int32_t(row.size()) - 1, t.z0 + lz1, t.spans[s].y, t.spans[s].area});
                }
            }
        t.merged = uint32_t(t.rects.size());
        t.coarse = cfg_.maxRectRatio > Real{} && !t.spans.empty() &&
                   int64_t(t.rects.size()) * kQ16One > q16(cfg_.maxRectRatio) * int64_t(t.spans.size());
        if (t.coarse) { t.rects.clear(); std::fill(t.spanRect.begin(), t.spanRect.end(), kNone); }
        t.portals.assign(t.rects.size(), {});
    }

    // Span of rectangle `rect` (tile-local index) in column (x, z) of that tile, as a column-local index.
    uint32_t spanOf(const ColRef& c, uint32_t rect) const {
        for (uint32_t i = 0; i < c.count; ++i) if (c.t->spanRect[c.first + i] == rect) return i;
        return kNone;
    }
    // The corner between (near, far) and their neighbours one step along (dx, dz): open (no wall touches it), or
    // solid with the side(s) that continue: push +1 = only the far side continues, -1 = only the near side.
    bool openCorner(const Source auto& src, int32_t nx, int32_t nz, uint32_t ni, int32_t fx, int32_t fz, uint32_t fi, int32_t dx, int32_t dz, int8_t& push) const {
        push = 0;
        const ColRef a = column(nx + dx, nz + dz), b = column(fx + dx, fz + dz);
        bool nearOpen = false, farOpen = false;
        for (uint32_t i = 0; a.t && i < a.count; ++i) {
            if (!src.link(nx, nz, ni, nx + dx, nz + dz, i)) continue;
            nearOpen = true;
            for (uint32_t j = 0; b.t && j < b.count; ++j)
                if (src.link(fx, fz, fi, fx + dx, fz + dz, j) && src.link(nx + dx, nz + dz, i, fx + dx, fz + dz, j)) return true;
        }
        for (uint32_t j = 0; b.t && j < b.count && !farOpen; ++j) farOpen = src.link(fx, fz, fi, fx + dx, fz + dz, j);
        push = int8_t(nearOpen == farOpen ? 0 : farOpen ? 1 : -1);
        return false;
    }

    void rebuildPortals(const Source auto& src, uint32_t ti) {
        Tile& t = tiles_[ti];
        for (uint32_t ri = 0; ri < t.rects.size(); ++ri) {
            const Rect r = t.rects[ri];
            auto& out = t.portals[ri];
            out.clear();
            for (uint8_t side = 0; side < 4; ++side) {
                const bool alongZ = side < 2;
                const int32_t k0 = alongZ ? r.z0 : r.x0, k1 = alongZ ? r.z1 : r.x1;
                const int32_t ax = alongZ ? 0 : 1, az = alongZ ? 1 : 0;   // step along the side
                auto nearXZ = [&](int32_t k, int32_t& x, int32_t& z) {
                    x = alongZ ? (side == 0 ? r.x0 : r.x1) : k;
                    z = alongZ ? k : (side == 2 ? r.z0 : r.z1);
                };
                const int32_t ox = side == 0 ? -1 : side == 1 ? 1 : 0, oz = side == 2 ? -1 : side == 3 ? 1 : 0;
                struct Hit { uint32_t tile = kNone, rect = kNone, ni = kNone, fi = kNone; Real y; };
                std::vector<Hit> hits(size_t(k1 - k0 + 1));
                for (int32_t k = k0; k <= k1; ++k) {
                    int32_t x, z;
                    nearXZ(k, x, z);
                    const ColRef nc = column(x, z), fc = column(x + ox, z + oz);
                    if (!fc.t) continue;
                    const uint32_t ni = spanOf(nc, ri);
                    if (ni == kNone) continue;
                    const Real ny = nc.t->spans[nc.first + ni].y;
                    Hit best;
                    Real bestD;
                    for (uint32_t j = 0; j < fc.count; ++j) {
                        const uint32_t fr = fc.t->spanRect[fc.first + j];
                        if (fr == kNone || !src.link(x, z, ni, x + ox, z + oz, j)) continue;
                        const Real d = fxAbs(fc.t->spans[fc.first + j].y - ny);
                        if (best.rect == kNone || d < bestD) { best = {fc.tile, fr, ni, j, fc.t->spans[fc.first + j].y}; bestD = d; }
                    }
                    hits[size_t(k - k0)] = best;
                }
                for (int32_t k = k0; k <= k1;) {
                    const Hit h = hits[size_t(k - k0)];
                    if (h.rect == kNone) { ++k; continue; }
                    int32_t e = k;
                    while (e + 1 <= k1 && hits[size_t(e + 1 - k0)].tile == h.tile && hits[size_t(e + 1 - k0)].rect == h.rect) ++e;
                    Portal p;
                    p.tile = h.tile; p.rect = h.rect; p.side = side; p.y = h.y;
                    if (alongZ) { p.fixed = worldX(side == 0 ? r.x0 : r.x1 + 1); p.lo = worldZ(k); p.hi = worldZ(e + 1); }
                    else { p.fixed = worldZ(side == 2 ? r.z0 : r.z1 + 1); p.lo = worldX(k); p.hi = worldX(e + 1); }
                    int32_t x, z;
                    nearXZ(k, x, z);
                    if (!openCorner(src, x, z, h.ni, x + ox, z + oz, h.fi, -ax, -az, p.pushLo)) p.solid |= 1;
                    const Hit he = hits[size_t(e - k0)];
                    nearXZ(e, x, z);
                    if (!openCorner(src, x, z, he.ni, x + ox, z + oz, he.fi, ax, az, p.pushHi)) p.solid |= 2;
                    out.push_back(p);
                    k = e + 1;
                }
            }
        }
    }

    // Shrunk portal interval (wall corners keep `margin`, never past the middle).
    static void interval(const Portal& p, Real margin, Real& lo, Real& hi) {
        const Real m = fxMin(margin, (p.hi - p.lo) / 2);
        lo = p.lo + ((p.solid & 1) ? m : Real{});
        hi = p.hi - ((p.solid & 2) ? m : Real{});
        if (lo > hi) lo = hi = (lo + hi) / 2;
    }
    // Where to cross the portal coming from `at` toward `goal`: the straight line's crossing, clamped.
    static Vec2 crossing(const Portal& p, Vec2 at, Vec2 goal, Real margin) {
        Real lo, hi;
        interval(p, margin, lo, hi);
        const bool alongZ = p.side < 2;
        const Real a = alongZ ? at.x : at.y, ga = alongZ ? goal.x : goal.y;   // across the portal
        const Real b = alongZ ? at.y : at.x, gb = alongZ ? goal.y : goal.x;   // along it
        Real v = b;
        const Real da = ga - a;
        if (da != Real{} && ((a <= p.fixed && ga >= p.fixed) || (a >= p.fixed && ga <= p.fixed)))
            v = b + (gb - b) * ((p.fixed - a) / da);
        v = fxClamp(v, lo, hi);
        return alongZ ? Vec2{p.fixed, v} : Vec2{v, p.fixed};
    }

    // Simple stupid funnel over the portal chain (left/right as seen walking through each portal). The funnel runs on
    // the portal lines. Two consecutive corners on the same portal line would run along it, over a wall stretch that
    // continues on one side of a portal end: such corners move off that wall across the portal (at most half a cell,
    // into the cell next to the portal), so paths do not scrape walls.
    // Is the segment a-b inside the union of the rectangles (closed)? Exact clipping, a few raw units of slack.
    bool covered(Vec2 a, Vec2 b, const std::vector<uint32_t>& ids) const {
        std::vector<std::pair<int64_t, int64_t>> spans;
        const Vec2 d = b - a;
        const int64_t one = kQ16One;
        for (uint32_t id : ids) {
            const Rect& r = rect(id);
            const Real lo[2] = {worldX(r.x0), worldZ(r.z0)}, hi[2] = {worldX(r.x1 + 1), worldZ(r.z1 + 1)};
            const Real p[2] = {a.x, a.y}, v[2] = {d.x, d.y};
            Real t0{}, t1 = Real::fromInt(1);
            bool ok = true;
            for (int k = 0; k < 2 && ok; ++k) {
                if (v[k] == Real{}) { ok = p[k] >= lo[k] && p[k] <= hi[k]; continue; }
                Real ta = (lo[k] - p[k]) / v[k], tb = (hi[k] - p[k]) / v[k];
                if (ta > tb) std::swap(ta, tb);
                t0 = fxMax(t0, ta); t1 = fxMin(t1, tb);
                ok = t0 <= t1;
            }
            if (ok) spans.push_back({q16(t0), q16(t1)});
        }
        std::sort(spans.begin(), spans.end());
        int64_t reach = 0;
        for (auto [s0, s1] : spans) { if (s0 > reach + 4) return false; reach = std::max(reach, s1); }
        return reach >= one - 4;
    }

    void funnel(Vec3 from, Vec3 to, const std::vector<const Portal*>& chain, const std::vector<uint32_t>& ids, Real margin, std::vector<Vec3>& out) const {
        const Real across = fxMin(margin, cfg_.cell / 2);
        struct Gate { Vec2 l, r, lOff, rOff; Real y; };
        std::vector<Gate> gates;
        gates.reserve(chain.size() + 2);
        gates.push_back({from.xz(), from.xz(), {}, {}, from.y});
        for (const Portal* p : chain) {
            Real lo, hi;
            interval(*p, margin, lo, hi);
            const bool alongZ = p->side < 2;
            const Real farSign = (p->side & 1) ? across : -across;   // offset toward the far side
            const Vec2 a = alongZ ? Vec2{p->fixed, lo} : Vec2{lo, p->fixed};
            const Vec2 b = alongZ ? Vec2{p->fixed, hi} : Vec2{hi, p->fixed};
            const Real pa = farSign * int64_t(p->pushLo), pb = farSign * int64_t(p->pushHi);
            const Vec2 oa = alongZ ? Vec2{pa, {}} : Vec2{{}, pa}, ob = alongZ ? Vec2{pb, {}} : Vec2{{}, pb};
            // walking -x or +z: lo is on the left; walking +x or -z: hi is
            const bool loLeft = p->side == 0 || p->side == 3;
            gates.push_back(loLeft ? Gate{a, b, oa, ob, p->y} : Gate{b, a, ob, oa, p->y});
        }
        gates.push_back({to.xz(), to.xz(), {}, {}, to.y});
        out.clear();
        out.push_back(from);
        std::vector<Vec2> offs{Vec2{}};
        {
            std::vector<FunnelGate> fg;
            fg.reserve(gates.size());
            for (const Gate& g : gates) fg.push_back({g.l, g.r});
            std::vector<std::pair<uint32_t, uint8_t>> corners;
            funnelCorners(fg, corners);
            for (auto [gi, side] : corners) {
                const Gate& g = gates[gi];
                const Vec2 p = side ? g.r : g.l;
                out.push_back({p.x, g.y, p.y});
                offs.push_back(side ? g.rOff : g.lOff);
            }
        }
        if (!(out.back().x == to.x && out.back().z == to.z)) { out.push_back(to); offs.push_back({}); }
        else out.back() = to;
        // corners that run along their portal line with a neighbour: move them off the wall when both segments stay in
        // the corridor, else step off it with an extra point (a short move into the cell next to the portal)
        std::vector<Vec3> res;
        res.reserve(out.size() + 4);
        res.push_back(out[0]);
        for (size_t k = 1; k < out.size(); ++k) {
            const Vec2 o = offs[k];
            const bool onX = o.x != Real{}, onZ = o.y != Real{};   // portal line x = const / z = const
            const bool prevAlong = (onX && out[k - 1].x == out[k].x) || (onZ && out[k - 1].z == out[k].z);
            const bool nextAlong = k + 1 < out.size() && ((onX && out[k + 1].x == out[k].x) || (onZ && out[k + 1].z == out[k].z));
            if (k + 1 >= out.size() || !(prevAlong || nextAlong)) { res.push_back(out[k]); continue; }
            Vec3 m = out[k];
            m.x += o.x; m.z += o.y;
            // every new segment is checked against the corridor (the next corner may still move: checked then)
            const bool inOk = covered(res.back().xz(), m.xz(), ids), outOk = covered(m.xz(), out[k + 1].xz(), ids);
            if (inOk && outOk) res.push_back(m);
            else if (prevAlong && inOk) { res.push_back(m); res.push_back(out[k]); }   // came along the line on the moved side
            else if (nextAlong && outOk) { res.push_back(out[k]); res.push_back(m); }  // leaves along it on the moved side
            else res.push_back(out[k]);
        }
        out.swap(res);
    }
};

} // namespace aiverse::nav
