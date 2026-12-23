// TerraWeave: meshes of grown trees (TerraWeaveArborGrowth.h) covered with sprigs (TerraWeaveLeafSprig.h).
// One skeleton feeds every level: near levels keep each sprig at its real size, far ones keep an even
// selection of the same sprigs and enlarge them, so the crown holds its outline and its gaps.
// Vertex colour: r,g,b how open the place is to the sky (1 outside, dark inside the crown), a how freely it
// moves in the wind (0 at the trunk, 1 at the tips). Presentation only, centimetres.
#pragma once
#include "engine/world/TerraWeaveArborGrownTree.h"
#include "engine/world/TerraWeaveArborMesh.h"
#include <cmath>

namespace aiverse::terraweave {

struct ArborSprigPlace {
    arbor_detail::V3 at{}, along{0, 1, 0}, face{0, 0, 1}, soft{0, 1, 0};
    float open = 1;      // light that reaches it
    float scale = 1;
    uint32_t variant = 0;
    int32_t owner = 0;   // structural branch of growthSkeleton()
};

struct GrownTierSettings {
    float thinnestCm = .35f;  // wood below this radius is left to the sprigs' own stems
    float drawnCm = 0;        // no wood is drawn thinner than this radius
    uint32_t sides = 12;      // around the trunk
    uint32_t stride = 1;      // every n-th ring
    uint32_t sprigs = 0;      // 0: all of them
    float sprigCm = 43;       // size of a card at scale 1
    uint32_t cells = 2;       // cells x cells pictures in the atlas
    uint32_t bends = 1;       // card segments along the stem
    float grow = .88f;        // how much of the lost area enlarged cards give back
    float thinnestShare = 1;  // the same limit as a share of the trunk's radius; the smaller one holds
};

// shoots: how many the plant has, 0 unknown; far levels of a small bush thin out in step with those of a tree.
inline GrownTierSettings grownTier(TreeLOD tier, float sprigCm, size_t shoots = 0) {
    GrownTierSettings s;
    s.sprigCm = sprigCm;
    if (tier == TreeLOD::High) { s.thinnestCm = 2.4f; s.sides = 9; s.stride = 3; s.sprigs = 5600; }
    if (tier == TreeLOD::Medium) { s.thinnestCm = 3.6f; s.sides = 5; s.stride = 5; s.sprigs = 1500; }
    if (tier == TreeLOD::Low || tier == TreeLOD::Impostor) { s.thinnestCm = 8.f; s.sides = 3; s.stride = 9; s.sprigs = 180; s.thinnestShare = .2f; }
    if (shoots && tier != TreeLOD::High) s.sprigs = std::max(24u, std::min(s.sprigs, uint32_t(shoots * (tier == TreeLOD::Medium ? 40 : 15) / 100)));
    return s;
}
// Wood alone, for a tree that has shed its leaves.
inline GrownTierSettings bareTier(TreeLOD tier, float trunkCm) {
    GrownTierSettings s = grownTier(tier, 0);
    s.thinnestCm = trunkCm * (tier == TreeLOD::High ? .022f : tier == TreeLOD::Medium ? .045f : .10f);
    s.drawnCm = trunkCm * (tier == TreeLOD::High ? .028f : tier == TreeLOD::Medium ? .06f : .14f);
    return s;
}

namespace grown_detail {
using namespace arbor_detail;
inline float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline float length(V3 a) { return std::sqrt(dot(a, a)); }
inline V3 flat(V3 v, V3 n) { return normalize(v - n * dot(v, n)); }
inline float unit(uint64_t h, uint32_t k) { return float(detail::mix64(h + uint64_t(k) * 0x9e3779b97f4a7c15ULL) >> 40) * (1.f / 16777216.f); }
inline V3 at(const ArborGrowth& g, int32_t i) { const auto& n = g.nodes[size_t(i)]; return {n.x * .1f, n.y * .1f, n.z * .1f}; }
inline float radius(const ArborGrowth& g, int32_t i) { return float(g.nodes[size_t(i)].radiusUm) * .0001f; }
inline uint32_t rgba(float open, float sway) {
    const auto b = [](float v) { return uint32_t(std::clamp(v * 255.f + .5f, 0.f, 255.f)); };
    return b(open) * 0x010101u | b(sway) << 24;
}
} // namespace grown_detail

// Where leaves sit: along the thin outer wood, one sprig at every tip.
inline std::vector<ArborSprigPlace> growthSprigs(const ArborGrowth& g, const std::vector<int32_t>& chainOwner, uint32_t variants = 4) {
    using namespace grown_detail;
    std::vector<ArborSprigPlace> out;
    const float H = float(g.form.heightCm), R = float(g.form.crownRadiusCm);
    const float base = H * float(g.form.crownBasePermille) * .001f;
    const V3 centre{0, (H + base) * .5f, 0};
    const bool flatCrown = g.form.crown == ArborCrown::Umbrella, whorled = g.form.crown == ArborCrown::Whorled;
    for (size_t i = 1; i < g.nodes.size(); ++i) {
        const auto& n = g.nodes[i];
        if (n.load > (whorled ? 14 : 2) || n.parent < 0 || n.y < 0) continue;
        const uint64_t h = detail::mix64(g.seed ^ uint64_t(i) * 0x9e3779b97f4a7c15ULL);
        if (!whorled && n.load > 1 && n.children > 1) continue;
        ArborSprigPlace s;
        s.at = at(g, int32_t(i));
        const V3 dir = normalize(s.at - at(g, n.parent));
        const V3 away = s.at - centre;
        const V3 outward = normalize(V3{away.x / R, away.y / std::max(1.f, (H - base) * .5f) * (flatCrown ? 2.f : 1.f), away.z / R});
        const V3 loose{unit(h, 1) - .5f, unit(h, 2) - .5f, unit(h, 3) - .5f};
        const float hand = (i + g.chains[size_t(n.chain)].size()) % 2 ? -1.f : 1.f;
        const V3 across = normalize(cross(dir, V3{0, 1, 0}));
        s.along = normalize(dir + across * (n.children ? hand * .9f : 0.f) + loose * .7f + outward * .25f);
        s.face = whorled ? normalize(V3{0, 1, 0} + loose * .7f + outward * .15f) : normalize(V3{0, flatCrown ? 1.1f : .62f, 0} + outward * .6f + loose * 1.1f);
        s.face = flat(s.face, s.along);
        s.soft = normalize(s.face * .5f + outward * .7f + V3{0, .2f, 0});
        s.scale = (whorled ? 1.15f : .85f) + .3f * unit(h, 5);
        s.variant = uint32_t(unit(h, 6) * float(variants)) % std::max(1u, variants);
        s.owner = chainOwner.empty() ? 0 : chainOwner[size_t(n.chain)];
        out.push_back(s);
    }
    // Light: sprigs in a coarse grid, attenuated towards the sky and outwards.
    if (out.empty()) return out;
    const float cell = std::max(8.f, R / 14);
    const int nx = int(2 * R * 1.5f / cell) + 3, ny = int(H * 1.2f / cell) + 3;
    std::vector<float> dense(size_t(nx) * ny * nx);
    const auto index = [&](V3 p) -> int64_t {
        const int x = int(p.x / cell + nx * .5f), y = int(p.y / cell + 1), z = int(p.z / cell + nx * .5f);
        return x < 0 || y < 0 || z < 0 || x >= nx || y >= ny || z >= nx ? -1 : (int64_t(z) * ny + y) * nx + x;
    };
    for (const auto& s : out) if (const auto k = index(s.at); k >= 0) dense[size_t(k)] += 1;
    std::vector<float> filled; for (float v : dense) if (v > 0) filled.push_back(v);
    std::nth_element(filled.begin(), filled.begin() + std::ptrdiff_t(filled.size() / 2), filled.end());
    const float usual = std::max(1.f, filled[filled.size() / 2]);
    const V3 rays[] = {{0, 1, 0}, {.7f, .7f, 0}, {-.7f, .7f, 0}, {0, .7f, .7f}, {0, .7f, -.7f}, {.95f, .2f, .3f}, {-.95f, .2f, -.3f}, {.3f, .2f, -.95f}, {-.3f, .2f, .95f}, {0, -1, 0}};
    const float weight[] = {.2f, .13f, .13f, .13f, .13f, .06f, .06f, .06f, .06f, .04f};
    for (auto& s : out) {
        float light = 0;
        for (int r = 0; r < 10; ++r) {
            float depth = 0;
            for (int k = 1; k < 14; ++k) { const auto q = index(s.at + rays[r] * (cell * (float(k) - .3f))); if (q < 0) break; depth += dense[size_t(q)] / usual; }
            light += weight[r] * std::exp(-depth * .42f);
        }
        s.open = std::clamp(.14f + 1.05f * std::pow(light, .62f), 0.f, 1.f);
    }
    return out;
}

// An even selection. Of every run the best lit sprig stays: it is the one that was seen. It grows towards its
// stem, not outwards, so the crown keeps its outline;
// a cone (height and foot radius given) has less room for a card the nearer it is to the top.
inline std::vector<ArborSprigPlace> thinSprigs(const std::vector<ArborSprigPlace>& all, uint32_t count, float grow, float sprigCm, float coneCm = 0, float coneRadiusCm = 0) {
    if (!count || all.size() <= count) return all;
    // Order along a space-filling curve, then every n-th.
    std::vector<std::pair<uint64_t, uint32_t>> order;
    for (size_t i = 0; i < all.size(); ++i) {
        uint64_t key = 0; const uint32_t q[3] = {uint32_t(all[i].at.x + 8192), uint32_t(all[i].at.y + 512), uint32_t(all[i].at.z + 8192)};
        for (int b = 14; b >= 0; --b) for (uint32_t v : q) key = key << 1 | ((v >> b) & 1);
        order.push_back({key, uint32_t(i)});
    }
    std::sort(order.begin(), order.end());
    std::vector<ArborSprigPlace> out; out.reserve(count);
    const float scale = 1 + (std::sqrt(float(all.size()) / float(count)) - 1) * grow;
    for (uint32_t k = 0; k < count; ++k) {
        const size_t first = size_t(uint64_t(k) * all.size() / count), last = size_t(uint64_t(k + 1) * all.size() / count);
        uint32_t best = order[first].second;
        float light = 0;
        for (size_t i = first; i < last; ++i) { light += all[order[i].second].open; if (all[order[i].second].open > all[best].open) best = order[i].second; }
        auto q = all[best];
        q.open = q.open * .22f + light / float(last - first) * .78f; // one card stands in for the shaded ones too
        const float room = (1.45f * coneRadiusCm * std::max(0.f, 1 - q.at.y / coneCm) + 130) / (sprigCm * q.scale);
        const float own = coneCm > 0 ? std::clamp(room, 1.f, std::max(1.f, scale)) : scale;
        q.at = q.at - q.along * (sprigCm * q.scale * (own - 1));
        q.scale *= own;
        out.push_back(q);
    }
    return out;
}

inline void appendGrownWood(ArborMesh& out, const ArborGrowth& g, const std::vector<int32_t>& chainOwner, const GrownTierSettings& s) {
    using namespace grown_detail;
    const float H = float(g.form.heightCm), R = float(g.form.crownRadiusCm), trunk = float(g.form.trunkRadiusCm);
    const bool stems = g.form.crown == ArborCrown::Bush;
    const uint32_t roots = 5 + uint32_t(detail::mix64(g.seed) % 3);
    const float phase = 6.2831853f * unit(g.seed, 11);
    for (size_t ci = 0; ci < g.chains.size(); ++ci) {
        const auto& chain = g.chains[ci];
        std::vector<V3> p; std::vector<float> r;
        for (size_t k = 0; k < chain.size(); ++k) {
            const float own = radius(g, chain[k]);
            if (k > 1 && own < s.thinnestCm) break;
            if (k <= 1 && radius(g, chain[std::min<size_t>(1, chain.size() - 1)]) < s.thinnestCm) break;
            p.push_back(at(g, chain[k])); r.push_back(std::max(own, s.drawnCm));
        }
        if (p.size() < 2) continue;
        if (ci) r[0] = std::min(r[0] * .92f, r[1] * 1.25f); // the collar where a branch leaves its parent
        for (int pass = 0; pass < 2; ++pass) for (size_t k = 1; k + 1 < p.size(); ++k) { p[k] = p[k] * .5f + (p[k - 1] + p[k + 1]) * .25f; r[k] = r[k] * .5f + (r[k - 1] + r[k + 1]) * .25f; }
        // Extra rings where the foot widens.
        if (!ci && !stems && s.stride < 4) {
            std::vector<V3> q; std::vector<float> w;
            for (size_t k = 0; k < p.size(); ++k) {
                q.push_back(p[k]); w.push_back(r[k]);
                if (k + 1 < p.size() && p[k].y < trunk * 5) for (int j = 1; j < 4; ++j) { q.push_back(p[k] + (p[k + 1] - p[k]) * (j * .25f)); w.push_back(r[k] + (r[k + 1] - r[k]) * j * .25f); }
            }
            p.swap(q); r.swap(w);
        }
        std::vector<size_t> keep;
        for (size_t k = 0; k < p.size(); ++k) if (k % s.stride == 0 || k + 1 == p.size() || (!ci && p[k].y < trunk * 3 && k % 2 == 0)) keep.push_back(k);
        const uint32_t sides = std::clamp<uint32_t>(uint32_t(std::lround(float(s.sides) * (ci ? 1.f : 1.6f) * std::sqrt(r[1] / trunk))), 3, ci ? s.sides : s.sides * 2);
        const uint32_t base = uint32_t(out.vertices.size()), w = sides + 1;
        const float turns = std::max(1.f, std::round(6.2831853f * r[1] / 120.f * (r[1] < 6 ? 2.5f : 1.f)));
        V3 x{}; float along = 100.f * unit(g.seed, uint32_t(ci) + 50);
        for (size_t q = 0; q < keep.size(); ++q) {
            const size_t k = keep[q];
            const V3 d = normalize(p[keep[std::min(q + 1, keep.size() - 1)]] - p[keep[q ? q - 1 : 0]]);
            x = q ? flat(x, d) : normalize(cross(d, std::abs(d.x) < .8f ? V3{1, 0, 0} : V3{0, 0, 1}));
            const V3 y = cross(d, x);
            if (q) along += length(p[k] - p[keep[q - 1]]);
            const float foot = !ci && !stems ? std::exp(-std::max(0.f, p[k].y) / (trunk * 1.5f)) : 0.f;
            const V3 off{p[k].x / R, (p[k].y - H * .55f) / (H * .45f), p[k].z / R};
            const float inside = std::clamp(length(off), 0.f, 1.f);
            const float open = p[k].y < H * float(g.form.crownBasePermille) * .001f ? .80f - .25f * foot : .34f + .5f * inside * inside;
            const float bend = std::clamp(p[k].y / H, 0.f, 1.f), sway = std::clamp(.35f * bend * bend + .45f * std::clamp(1 - r[k] / (trunk * .12f), 0.f, 1.f), 0.f, 1.f);
            for (uint32_t a = 0; a <= sides; ++a) {
                const float t = 6.2831853f * float(a % sides) / float(sides);
                float lobes = 0;
                if (foot > .02f) for (uint32_t j = 0; j < roots; ++j)
                    lobes += (.6f + .8f * unit(g.seed, 20 + j)) * std::pow(std::max(0.f, std::cos((t - phase - 6.2831853f * (float(j) + .4f * unit(g.seed, 30 + j)) / float(roots)) * .5f)), 40.f);
                const float ridge = r[k] > 6 ? .035f * std::sin(3 * t + phase + p[k].y * .010f) + .025f * std::sin(5 * t + 1.7f * phase - p[k].y * .017f) : 0.f;
                const float rr = r[k] * (1 + ridge + .22f * foot + 1.15f * foot * foot * lobes);
                const V3 n = x * std::cos(t) + y * std::sin(t);
                ArborVertex v; const V3 pos = p[k] + n * rr - V3{0, foot * trunk * .12f * lobes, 0};
                v.x = pos.x; v.y = pos.y; v.z = pos.z;
                v.u = float(a) / float(sides) * turns; v.v = along / 120.f * (r[1] < 6 ? 2.5f : 1.f);
                v.material = 0; v.owner = chainOwner[ci]; v.color = rgba(open, sway);
                out.vertices.push_back(v);
            }
        }
        const size_t first = out.indices.size();
        for (uint32_t i = 0; i + 1 < keep.size(); ++i) for (uint32_t a = 0; a < sides; ++a) {
            const uint32_t q = base + i * w + a;
            addTriangle(out, q, q + 1, q + w); addTriangle(out, q + 1, q + w + 1, q + w);
        }
        std::vector<V3> normals(out.vertices.size() - base);
        const auto pos = [&](uint32_t i) { const auto& v = out.vertices[i]; return V3{v.x, v.y, v.z}; };
        for (size_t i = first; i < out.indices.size(); i += 3) {
            const V3 n = cross(pos(out.indices[i + 1]) - pos(out.indices[i]), pos(out.indices[i + 2]) - pos(out.indices[i]));
            for (int k = 0; k < 3; ++k) normals[out.indices[i + size_t(k)] - base] = normals[out.indices[i + size_t(k)] - base] + n;
        }
        for (size_t i = 0; i < keep.size(); ++i) { const V3 seam = normals[i * w] + normals[i * w + sides]; normals[i * w] = normals[i * w + sides] = seam; }
        for (size_t i = 0; i < normals.size(); ++i) { const V3 n = normalize(normals[i]); auto& v = out.vertices[base + i]; v.nx = n.x; v.ny = n.y; v.nz = n.z; }
    }
}

// Cards: atlas picture `variant` in a cells x cells grid, stem at the bottom edge of the cell.
inline void appendSprigCards(ArborMesh& out, const std::vector<ArborSprigPlace>& sprigs, const GrownTierSettings& s) {
    using namespace grown_detail;
    const float inset = .004f, step = 1.f / float(std::max(1u, s.cells));
    for (size_t i = 0; i < sprigs.size(); ++i) {
        const auto& q = sprigs[i];
        const float size = s.sprigCm * q.scale;
        const uint32_t variant = q.variant % (s.cells * s.cells);
        const float u0 = float(variant % s.cells) * step, v0 = float(variant / s.cells) * step;
        const bool mirror = detail::mix64(uint64_t(i) * 31 + variant) & 1;
        const V3 across = normalize(cross(q.along, q.face));
        const uint32_t base = uint32_t(out.vertices.size());
        const float sag = .16f;
        for (uint32_t k = 0; k <= s.bends; ++k) {
            const float t = float(k) / float(s.bends);
            const V3 mid = q.at + q.along * (size * (t - .02f)) + V3{0, -sag * size * t * t * (s.bends > 1 ? 1.f : .3f), 0};
            for (int side : {-1, 1}) {
                const V3 p = mid + across * (float(side) * size * .5f);
                const V3 n = normalize(q.soft + across * (float(side) * .28f) + q.along * (.3f * (t - .5f)));
                ArborVertex v; v.x = p.x; v.y = p.y; v.z = p.z; v.nx = n.x; v.ny = n.y; v.nz = n.z;
                const float su = (side > 0) != mirror ? step - inset : inset;
                v.u = u0 + su; v.v = v0 + step - inset - (step - 2 * inset) * t;
                v.material = 1; v.owner = q.owner; v.color = rgba(q.open * (.93f + .07f * t), .55f + .45f * t);
                out.vertices.push_back(v);
            }
        }
        for (uint32_t k = 0; k < s.bends; ++k) { const uint32_t a = base + 2 * k; addTriangle(out, a, a + 1, a + 3); addTriangle(out, a, a + 3, a + 2); }
    }
}

inline ArborMesh buildGrownMesh(const ArborGrowth& g, const std::vector<int32_t>& chainOwner, const std::vector<ArborSprigPlace>& sprigs, GrownTierSettings s) {
    ArborMesh out;
    // The limbs of a small tree are thin too: without them its crown stands on nothing.
    s.thinnestCm = std::min(s.thinnestCm, float(g.form.trunkRadiusCm) * s.thinnestShare);
    appendGrownWood(out, g, chainOwner, s);
    appendSprigCards(out, thinSprigs(sprigs, s.sprigs, s.grow, s.sprigCm, g.form.crown == ArborCrown::Whorled ? float(g.form.heightCm) : 0.f, float(g.form.crownRadiusCm)), s);
    return out;
}

} // namespace aiverse::terraweave
