// Composite planner: different NAV algorithms for different parts of one map (docs/nav.md "Composite planner").
//
// The map is split into regions; each region answers paths inside itself with its own algorithm (grid A*, JPS,
// Theta*, navigation mesh, circles, or any callback: flow fields, HPA*, a third-party solver). Regions are joined
// by transitions (a crossing from a point of one region to a point of the next) and by off-mesh links (jumps,
// ladders, teleports; one-way or two-way, switched at runtime). The planner searches an abstract graph whose
// nodes are the transition and link ends plus the path ends, and whose edges are region legs (computed by the
// region's algorithm on demand and cached), crossings and links; A* with the link-aware bound of GridLinks.h.
// The route is the joined legs, optionally string-pulled across regions (never across a link).
//
// Costs are integers in 1/256 world units. A leg costs max(the algorithm's cost, its polyline length rounded up),
// a crossing max(its cost, its length), so the straight-distance heuristic is admissible. Legs are taken as
// symmetric (a -> b reversed is b -> a). A region whose cells or obstacles change is marked dirty: its cached legs
// are recomputed at the next query. The abstract graph follows the graph contract of GraphSearch.h, so the GPU graph
// twin (GpuGraphSearch.h) searches it bit for bit (packGpuGraph(withLinks(search.graph, search.links))).
#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <utility>
#include <vector>
#include "engine/core/Fixed.h"
#include "engine/nav/GraphSearch.h"
#include "engine/nav/GridLineOfSight.h"
#include "engine/nav/GridLinks.h"

namespace aiverse::nav {

inline constexpr uint32_t kCompositeNone = 0xffffffffu;

// Cost of a length in 1/256 world units, rounded up (at least 1).
inline uint32_t compositeCost(Real len) { return uint32_t(std::max<int64_t>(1, (q16(len) + 255) >> 8)); }
inline Real compositeLength(const std::vector<Vec2>& pts) {
    Real s{};
    for (size_t i = 1; i < pts.size(); ++i) s = s + (pts[i] - pts[i - 1]).length();
    return s;
}

struct CompositeLeg { std::vector<Vec2> points; uint32_t cost = 0; };   // points from a to b inclusive

struct CompositeTransition { uint32_t regionA = 0, regionB = 0; Vec2 a, b; uint32_t cost = 0; };   // a in A <-> b in B
struct CompositeLink {
    Vec2 from, to;
    uint32_t regionFrom = 0, regionTo = 0;
    uint32_t cost = 0;                 // 1/256 world units, 0: straight length
    bool bidirectional = false, enabled = true;
};
struct CompositeStep {
    enum Kind : uint8_t { Leg, Cross, Link };
    Kind kind = Leg;
    uint32_t region = kCompositeNone;  // Leg: the region whose algorithm made it
    uint32_t link = kCompositeNone;    // Link: link index
    uint32_t cost = 0;
    uint32_t first = 0, last = 0;      // indices into CompositePath::points (before smoothing)
};
struct CompositePath {
    std::vector<Vec2> points;          // start .. goal (smoothed when the query has a line test)
    std::vector<CompositeStep> steps;
    uint32_t cost = 0;
    bool reached = false;
    bool abstractUnreachable = false;  // the abstract graph has no route (not a budget failure)
};
struct CompositeQuery {
    uint32_t legBudget = 1u << 16;     // per leg, passed to the region's algorithm
    uint32_t maxVisits = 1u << 20;     // abstract A* pops
    std::function<bool(Vec2, Vec2)> lineOfSight;   // optional: string pull across regions (never across a link)
    size_t pullWindow = 48;
};

// Cached legs between fixed points (copyable data; owners may keep it outside the planner).
class CompositeLegCache {
public:
    struct Entry { bool ok = false; CompositeLeg leg; };
    using Key = std::array<int64_t, 5>;
    static Key key(uint32_t region, Vec2 a, Vec2 b) { return {int64_t(region), q16(a.x), q16(a.y), q16(b.x), q16(b.y)}; }
    const Entry* find(const Key& k) const { auto it = map_.find(k); return it == map_.end() ? nullptr : &it->second; }
    const Entry& put(const Key& k, Entry e) { return map_[k] = std::move(e); }
    void markDirty(uint32_t region) {
        auto lo = map_.lower_bound({int64_t(region), INT64_MIN, INT64_MIN, INT64_MIN, INT64_MIN});
        auto hi = map_.lower_bound({int64_t(region) + 1, INT64_MIN, INT64_MIN, INT64_MIN, INT64_MIN});
        map_.erase(lo, hi);
    }
    void clear() { map_.clear(); }
    size_t size() const { return map_.size(); }
private:
    std::map<Key, Entry> map_;
};

class CompositePlanner {
public:
    using RegionOf = std::function<uint32_t(Vec2)>;   // kCompositeNone: outside every region
    CompositePlanner() = default;
    // A selector indexes algorithm data. Regions may share a selector.
    using SolveLeg = std::function<bool(uint32_t, Vec2, Vec2, uint32_t, CompositeLeg&)>;
    void build(std::vector<uint32_t> selectors, RegionOf regionOf, SolveLeg solve,
               std::vector<CompositeTransition> transitions = {}, std::vector<CompositeLink> links = {}) {
        regions_ = std::move(selectors); regionOf_ = std::move(regionOf); solve_ = std::move(solve);
        transitions_ = std::move(transitions); links_ = std::move(links);
        own_.clear();   // an external cache (useCache) belongs to its owner
    }
    void setRegion(uint32_t i, uint32_t selector) {
        if (i < regions_.size()) { regions_[i] = selector; markDirty(i); }
    }
    void setTransitions(std::vector<CompositeTransition> t) { transitions_ = std::move(t); }
    void setLinks(std::vector<CompositeLink> l) { links_ = std::move(l); }
    void setLinkEnabled(uint32_t i, bool on) { if (i < links_.size()) links_[i].enabled = on; }
    void markDirty(uint32_t region) { cache().markDirty(region); }
    void useCache(CompositeLegCache* external) { external_ = external; }   // null: the planner's own cache
    size_t regionCount() const { return regions_.size(); }
    uint32_t region(uint32_t i) const { return i < regions_.size() ? regions_[i] : kCompositeNone; }
    const std::vector<CompositeTransition>& transitions() const { return transitions_; }
    const std::vector<CompositeLink>& links() const { return links_; }
    size_t cachedLegs() const { return cache().size(); }
    mutable uint64_t legSearches = 0;   // region algorithm calls (diagnostics)

    struct Node { uint32_t region; Vec2 p; };
    // The abstract graph of one query (GraphSearch.h contract; legs on demand).
    class Graph {
    public:
        size_t size() const { return nodes.size(); }
        bool passable(uint32_t) const { return true; }
        void neighbors(uint32_t n, std::vector<GraphEdge>& out) const {
            out.clear();
            const Node& a = nodes[n];
            if (a.region < byRegion.size())
                for (uint32_t m : byRegion[a.region]) {
                    if (m == n) continue;
                    const uint32_t c = planner->legCost(nodes[n], nodes[m], *q);
                    if (c) out.push_back({m, c});
                }
            for (const auto& [to, c] : cross[n]) out.push_back({to, c});
        }
        uint32_t base(uint32_t a, uint32_t b) const { return uint32_t(q16((nodes[a].p - nodes[b].p).length()) >> 8); }
        std::vector<Node> nodes;
        std::vector<std::vector<uint32_t>> byRegion;
        std::vector<std::vector<std::pair<uint32_t, uint32_t>>> cross;   // crossing edges (to, cost), both ways
        const CompositePlanner* planner = nullptr;
        const CompositeQuery* q = nullptr;
    };
    struct Search {
        Graph graph;
        GridLinks links;
        std::vector<uint32_t> linkOfEdge;   // GridLinks link index -> CompositeLink index
        uint32_t start = kCompositeNone, goal = kCompositeNone;
    };
    // Abstract graph with the path ends (start / goal kCompositeNone when outside every region).
    Search prepare(Vec2 start, Vec2 goal, const CompositeQuery& q) const {
        Search s;
        Graph& g = s.graph;
        g.planner = this; g.q = &q;
        std::map<std::array<int64_t, 3>, uint32_t> ids;
        auto node = [&](uint32_t r, Vec2 p) {
            if (r >= regions_.size()) return kCompositeNone;
            const std::array<int64_t, 3> k{int64_t(r), q16(p.x), q16(p.y)};
            auto it = ids.find(k);
            if (it != ids.end()) return it->second;
            const uint32_t id = uint32_t(g.nodes.size());
            g.nodes.push_back({r, p});
            ids.emplace(k, id);
            return id;
        };
        std::vector<std::array<uint32_t, 3>> crossings;
        for (const auto& t : transitions_) {
            const uint32_t a = node(t.regionA, t.a), b = node(t.regionB, t.b);
            if (a == kCompositeNone || b == kCompositeNone || a == b) continue;
            crossings.push_back({a, b, std::max(t.cost, compositeCost((t.b - t.a).length()))});
        }
        std::vector<GridLink> gl;
        std::vector<std::array<uint32_t, 2>> linkEnds;
        for (const auto& l : links_) linkEnds.push_back({node(l.regionFrom, l.from), node(l.regionTo, l.to)});
        const uint32_t rs = regionOf_ ? regionOf_(start) : kCompositeNone, rg = regionOf_ ? regionOf_(goal) : kCompositeNone;
        s.start = node(rs, start);
        s.goal = node(rg, goal);
        g.byRegion.assign(regions_.size(), {});
        for (uint32_t i = 0; i < g.nodes.size(); ++i) g.byRegion[g.nodes[i].region].push_back(i);
        g.cross.assign(g.nodes.size(), {});
        for (const auto& c : crossings) { g.cross[c[0]].push_back({c[1], c[2]}); g.cross[c[1]].push_back({c[0], c[2]}); }
        for (auto& v : g.cross) std::sort(v.begin(), v.end());
        for (uint32_t i = 0; i < links_.size(); ++i) {
            const auto& l = links_[i];
            const uint32_t a = linkEnds[i][0], b = linkEnds[i][1];
            if (a == kCompositeNone || b == kCompositeNone || a == b) continue;
            GridLink x;
            x.from = a; x.to = b;
            x.cost = l.cost ? l.cost : compositeCost((l.to - l.from).length());
            x.bidirectional = l.bidirectional; x.enabled = l.enabled;
            gl.push_back(x);
            s.linkOfEdge.push_back(i);
        }
        s.links = GridLinks(uint32_t(g.nodes.size()), gl);
        return s;
    }
    CompositePath findPath(Vec2 start, Vec2 goal, const CompositeQuery& q = {}) const {
        CompositePath out;
        Search s = prepare(start, goal, q);
        if (s.start == kCompositeNone || s.goal == kCompositeNone) return out;
        const Graph& g = s.graph;
        LinkHeuristic h;
        auto base = [&](uint32_t a, uint32_t b) { return g.base(a, b); };
        h.target(&s.links, s.goal, base);
        const auto G = withLinks(g, s.links);
        const GraphRoute r = findGraphAStar(G, s.start, s.goal, q.maxVisits, [&](uint32_t v, uint32_t) { return h(v, base); });
        if (!r.reached) { out.abstractUnreachable = true; return out; }
        out.reached = true; out.cost = r.cost;
        out.points.push_back(start);
        for (size_t k = 1; k < r.nodes.size(); ++k) {
            const uint32_t a = r.nodes[k - 1], b = r.nodes[k];
            const Node &na = g.nodes[a], &nb = g.nodes[b];
            CompositeStep st;
            st.first = uint32_t(out.points.size() - 1);
            // the edge the search took: the cheapest of leg / crossing / enabled link (walk wins ties)
            uint32_t walk = 0;
            CompositeStep::Kind kind = CompositeStep::Leg;
            if (na.region == nb.region) walk = legCost(na, nb, q);
            for (const auto& [to, c] : g.cross[a]) if (to == b && (!walk || c < walk)) { walk = c; kind = CompositeStep::Cross; }
            const uint32_t e = s.links.edgeBetween(a, b, [&](uint32_t x) { return s.links.enabled(x); });
            if (e != kLinkInfinity && (!walk || s.links.edge(e).cost < walk)) {
                st.kind = CompositeStep::Link; st.link = s.linkOfEdge[s.links.edge(e).link]; st.cost = s.links.edge(e).cost;
                out.points.push_back(nb.p);
            } else if (kind == CompositeStep::Cross) {
                st.kind = CompositeStep::Cross; st.cost = walk;
                out.points.push_back(nb.p);
            } else {
                st.kind = CompositeStep::Leg; st.region = na.region; st.cost = walk;
                const CompositeLeg* leg = legPath(na, nb, q);
                if (!leg) { out = {}; return out; }
                std::vector<Vec2> pts = leg->points;
                if (legReversed(na, nb)) std::reverse(pts.begin(), pts.end());
                for (size_t i = 1; i < pts.size(); ++i) out.points.push_back(pts[i]);
                out.points.back() = nb.p;
            }
            st.last = uint32_t(out.points.size() - 1);
            out.steps.push_back(st);
        }
        if (q.lineOfSight) smooth(out, q);
        return out;
    }

private:
    CompositeLegCache& cache() const { return external_ ? *external_ : own_; }
    // canonical order: a leg is computed once from the smaller point
    static bool legReversed(const Node& a, const Node& b) {
        return std::array<int64_t, 2>{q16(a.p.x), q16(a.p.y)} > std::array<int64_t, 2>{q16(b.p.x), q16(b.p.y)};
    }
    const CompositeLeg* legPath(const Node& a, const Node& b, const CompositeQuery& q) const {
        const bool rev = legReversed(a, b);
        const Vec2 p0 = rev ? b.p : a.p, p1 = rev ? a.p : b.p;
        const auto key = CompositeLegCache::key(a.region, p0, p1);
        if (const auto* e = cache().find(key)) return e->ok ? &e->leg : nullptr;
        CompositeLegCache::Entry e;
        ++legSearches;
        const auto selector = regions_[a.region];
        if (selector != kCompositeNone && solve_ && solve_(selector, p0, p1, q.legBudget, e.leg) &&
            e.leg.points.size() >= 2) {
            e.ok = true;
            e.leg.points.front() = p0; e.leg.points.back() = p1;
            e.leg.cost = std::max(e.leg.cost, compositeCost(compositeLength(e.leg.points)));
        } else e.leg = {};
        const auto& put = cache().put(key, std::move(e));
        return put.ok ? &put.leg : nullptr;
    }
    uint32_t legCost(const Node& a, const Node& b, const CompositeQuery& q) const {
        const CompositeLeg* l = legPath(a, b, q);
        return l ? l->cost : 0;
    }
    // String pulling over runs without links; link ends stay.
    static void smooth(CompositePath& p, const CompositeQuery& q) {
        std::vector<uint8_t> keep(p.points.size(), 0);
        keep.front() = keep.back() = 1;
        for (const auto& st : p.steps) if (st.kind == CompositeStep::Link) keep[st.first] = keep[st.last] = 1;
        std::vector<Vec2> out{p.points.front()};
        size_t i = 0;
        while (i + 1 < p.points.size()) {
            size_t j = i + 1;
            while (!keep[j]) ++j;   // run [i, j] free of link steps inside
            const bool linkStep = j == i + 1 && [&] { for (const auto& st : p.steps) if (st.kind == CompositeStep::Link && st.first == i) return true; return false; }();
            if (linkStep) { out.push_back(p.points[j]); i = j; continue; }
            for (size_t k : stringPullIndices(j - i + 1, q.pullWindow, [&](size_t x, size_t y) { return q.lineOfSight(p.points[i + x], p.points[i + y]); }))
                out.push_back(p.points[i + k]);
            i = j;
        }
        p.points = std::move(out);
    }
    std::vector<uint32_t> regions_;
    SolveLeg solve_;
    RegionOf regionOf_;
    std::vector<CompositeTransition> transitions_;
    std::vector<CompositeLink> links_;
    mutable CompositeLegCache own_;
    CompositeLegCache* external_ = nullptr;
};

} // namespace aiverse::nav
