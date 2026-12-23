// TerraWeave sprigs: a shoot with its own leaves, the unit a crown is covered with.
// The same sprig is a mesh next to the camera and a picture on a card further away, so nothing changes
// its shape on approach. Centimetres, stem from the origin along +y, upper side of the leaves to +z.
// Presentation only.
#pragma once
#include "engine/world/TerraWeaveArborMesh.h"
#include "engine/world/TerraWeaveLeafForm.h"
#include <string>
#include <string_view>

namespace aiverse::terraweave {

using SprigVec = arbor_detail::V3;

struct SprigBlade {
    SprigVec base{}, along{0, 1, 0}, up{0, 0, 1};
    float scale = 1;
    uint64_t seed = 0;  // shape
    uint8_t skin = 0;   // 0..3, which of the species' leaf surfaces it wears
};
struct SprigStem {
    std::vector<SprigVec> path;
    float r0 = .2f, r1 = .08f; // cm
    bool thorn = false;
};
struct LeafSprig {
    LeafForm form;
    std::vector<SprigStem> stems;
    std::vector<SprigBlade> blades;
    uint64_t skins = 0; // surfaces of the species, the same for every sprig
    float sizeCm = 40; // square that holds the sprig, stem at the middle of its bottom edge
};

inline uint64_t sprigSkinSeed(const LeafSprig& s, uint32_t skin) { return detail::mix64(s.skins + (skin & 3)); }
// The blade that a skin shows: of a feathered leaf one leaflet.
inline LeafForm sprigSkinForm(LeafForm f) {
    if (f.kind == LeafKind::Bipinnate) { f.kind = LeafKind::Broad; f.lengthCm = .32f; f.widthCm = .10f; f.petioleCm = 0; f.veins = 3; f.shoulder = .55f; f.widest = .5f; }
    return f;
}

// One triangle soup for every use. t,x: coordinates of leafSurface; kind 0 wood, 1 blade, 2 thorn.
struct SprigVertex {
    SprigVec p{}, n{0, 0, 1};
    float t = 0, x = 0;
    uint32_t blade = 0;
    uint8_t kind = 0;
};
struct SprigMesh {
    std::vector<SprigVertex> vertices;
    std::vector<uint32_t> indices;
};

namespace sprig_detail {
using namespace arbor_detail;
struct Rng {
    uint64_t s;
    float unit() { return float(detail::mix64(s += 0x9e3779b97f4a7c15ULL) >> 40) * (1.f / 16777216.f); }
    float range(float a, float b) { return a + (b - a) * unit(); }
    float bell(float d) { return (unit() + unit() + unit() - 1.5f) * d * 1.15f; }
};
inline float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline V3 flat(V3 v, V3 n) { return normalize(v - n * dot(v, n)); }
inline V3 rotated(V3 v, V3 axis, float a) { return v * std::cos(a) + cross(axis, v) * std::sin(a) + axis * (dot(axis, v) * (1 - std::cos(a))); }
inline std::vector<V3> shoot(Rng& g, V3 at, V3 dir, float length, int n, float wander, V3 pull = {}) {
    std::vector<V3> out{at};
    dir = normalize(dir);
    for (int i = 0; i < n; ++i) {
        dir = normalize(dir + V3{g.bell(wander), g.bell(wander), g.bell(wander * .6f)} + pull * (1.f / float(n)));
        at = at + dir * (length / float(n));
        out.push_back(at);
    }
    return out;
}
inline V3 onPath(const std::vector<V3>& p, float t, V3* dir = nullptr) {
    const float s = std::clamp(t, 0.f, 1.f) * float(p.size() - 1);
    const size_t i = std::min(p.size() - 2, size_t(s));
    if (dir) *dir = normalize(p[i + 1] - p[i]);
    return p[i] + (p[i + 1] - p[i]) * (s - float(i));
}
inline void tube(SprigMesh& m, const std::vector<V3>& path, float r0, float r1, int sides, uint8_t kind, float point = 0) {
    const uint32_t base = uint32_t(m.vertices.size());
    V3 x{};
    for (size_t i = 0; i < path.size(); ++i) {
        const V3 d = normalize(path[std::min(i + 1, path.size() - 1)] - path[i ? i - 1 : 0]);
        x = i ? flat(x, d) : normalize(cross(d, std::abs(d.z) < .9f ? V3{0, 0, 1} : V3{1, 0, 0}));
        const V3 y = cross(d, x);
        const float t = float(i) / float(path.size() - 1), r = (r0 + (r1 - r0) * t) * (1 - point * t);
        for (int k = 0; k <= sides; ++k) {
            const float a = 6.2831853f * float(k) / float(sides);
            const V3 n = x * std::cos(a) + y * std::sin(a);
            m.vertices.push_back({path[i] + n * r, n, t, float(k) / float(sides), 0, kind});
        }
    }
    const uint32_t w = uint32_t(sides) + 1;
    for (uint32_t i = 0; i + 1 < path.size(); ++i) for (uint32_t k = 0; k < uint32_t(sides); ++k) {
        const uint32_t a = base + i * w + k;
        for (uint32_t q : {a, a + 1, a + w, a + 1, a + w + 1, a + w}) m.indices.push_back(q);
    }
}
} // namespace sprig_detail

// A point of the blade in the frame of the leaf: x across, y along, z out, cm at scale 1.
inline SprigVec leafPoint(const LeafForm& f, float t, float side, uint64_t seed) {
    using namespace leaf_detail;
    const float half = leafHalfWidth(f, t), x = side * half; // widths
    const float bend = f.curl * (.35f + 1.3f * hash(1, 1, seed)), twist = (hash(2, 1, seed) - .5f) * .8f;
    const float L = f.lengthCm, W = f.widthCm;
    const float forward = f.lobes ? .05f * std::abs(side) * half * 2 * W : 0.f; // lobes point to the tip
    const float wave = .035f * W * std::sin(t * 9 + 6.28f * hash(4, 1, seed)) * side * side;
    const float a = bend * t * 1.9f; // the midrib is an arc
    const float y = bend > 1e-3f ? L * std::sin(a) / (bend * 1.9f) : L * t, z = bend > 1e-3f ? -L * (1 - std::cos(a)) / (bend * 1.9f) : 0.f;
    const float lift = std::abs(x) * W * f.fold * (.5f + hash(5, 1, seed)) + wave + x * W * twist * t;
    return {x * W * (1 - .12f * f.fold), y + forward + lift * std::sin(a), z + lift * std::cos(a)};
}

// rows x (2*half columns) quads; (1,1) is a folded card, (28,6) follows every lobe.
inline void appendBlade(SprigMesh& m, const LeafForm& f, const SprigBlade& b, uint32_t id, int rows, int columns) {
    using namespace sprig_detail;
    const V3 y = normalize(b.along), z = flat(b.up, y), x = cross(y, z);
    const auto place = [&](V3 p) { return b.base + (x * p.x + y * (p.y + f.petioleCm) + z * p.z) * b.scale; };
    if (f.petioleCm > .1f && rows > 2) tube(m, {b.base, place({0, -f.petioleCm * .4f, -.02f}), place({0, .02f, 0})}, f.lengthCm * .009f * b.scale, f.lengthCm * .007f * b.scale, 4, 0);
    const auto grid = [&](auto point, int r, int c, float t0, float t1) {
        const uint32_t base = uint32_t(m.vertices.size());
        for (int i = 0; i <= r; ++i) for (int k = 0; k <= 2 * c; ++k) {
            const float t = t0 + (t1 - t0) * float(i) / float(r), s = float(k - c) / float(c), e = .004f;
            const V3 p = point(t, s), dt = point(std::min(1.f, t + e), s * .98f) - point(std::max(0.f, t - e), s * .98f), ds = point(t * .98f + .01f, std::min(1.f, s + e)) - point(t * .98f + .01f, std::max(-1.f, s - e));
            m.vertices.push_back({p, normalize(cross(ds, dt)), t, s * leafHalfWidth(f, t), id, 1});
        }
        const uint32_t w = uint32_t(2 * c + 1);
        for (uint32_t i = 0; i < uint32_t(r); ++i) for (uint32_t k = 0; k + 1 < w; ++k) {
            const uint32_t a = base + i * w + k;
            for (uint32_t q : {a, a + 1, a + w, a + 1, a + w + 1, a + w}) m.indices.push_back(q);
        }
    };
    if (f.kind != LeafKind::Bipinnate) {
        grid([&](float t, float s) { return place(leafPoint(f, t, s, b.seed)); }, rows, columns, 0, 1);
        return;
    }
    // Twice feathered: pairs of pinnae on a rachis, pairs of leaflets on each.
    Rng g{b.seed};
    const float droop = f.curl * g.range(.4f, 1.4f);
    const auto rachis = [&](float t) { return V3{0, f.lengthCm * t * (1 - .15f * droop * t), -f.lengthCm * droop * t * t}; };
    std::vector<V3> spine;
    for (int i = 0; i <= 4; ++i) spine.push_back(place(rachis(float(i) / 4)));
    tube(m, spine, .035f * b.scale, .018f * b.scale, 4, 0);
    LeafForm leaflet = f; leaflet.kind = LeafKind::Broad; leaflet.lobes = 0; leaflet.toothCount = 0; leaflet.petioleCm = 0;
    for (int i = 0; i < f.pinnae; ++i) for (int hand : {-1, 1}) {
        const float t = (float(i) + .9f) / float(f.pinnae);
        const float reach = f.widthCm * .5f * (.62f + .38f * std::sin(3.14f * std::min(1.f, .25f + .7f * t))) * g.range(.9f, 1.1f);
        const V3 at = rachis(t), dir = normalize(V3{float(hand), .42f + .35f * t, .28f});
        const V3 tip = at + dir * reach + V3{0, 0, -reach * .25f};
        tube(m, {place(at), place((at + tip) * .5f + V3{0, 0, reach * .05f}), place(tip)}, .014f * b.scale, .008f * b.scale, 3, 0);
        const float gap = reach / float(f.leaflets);
        for (int j = 0; j < f.leaflets; ++j) for (int s : {-1, 1}) {
            const float u = (float(j) + .8f) / float(f.leaflets);
            const V3 root = at + (tip - at) * u + V3{0, 0, reach * .1f * u * (1 - u) * 4};
            const V3 out = normalize(cross(dir, V3{0, 0, 1})) * float(s);
            const float len = std::clamp(gap * 2.1f, .12f, .6f) * (.7f + .5f * std::sin(3.14f * u)), wide = gap * .84f;
            const V3 along = normalize(out + dir * .35f + V3{0, 0, .25f + g.bell(.3f)}), across = normalize(cross(along, V3{0, 0, 1}));
            leaflet.lengthCm = len; leaflet.widthCm = wide; leaflet.shoulder = .55f; leaflet.widest = .5f;
            const V3 up = normalize(cross(across, along));
            const auto point = [&](float a, float w) { return place(root + along * (len * a) + across * (w * leafHalfWidth(leaflet, a) * wide) + up * (std::abs(w) * wide * .06f)); };
            grid(point, std::max(2, rows / 7), 1, 0, 1);
        }
    }
}

inline LeafSprig makeSprig(std::string_view species, uint64_t seed) {
    using namespace sprig_detail;
    LeafSprig out;
    out.form = leafForm(species);
    for (char c : species) out.skins = detail::mix64(out.skins * 257 + uint64_t(uint8_t(c)));
    Rng g{detail::mix64(seed ^ 0x51d7a3c9b2e8f064ULL)};
    const auto& f = out.form;
    uint32_t count = 0;
    const auto blade = [&](V3 at, V3 dir, V3 up, float scale) { out.blades.push_back({at, normalize(dir), normalize(up), scale, detail::mix64(seed * 131 + ++count), uint8_t(detail::mix64(seed + count * 7) & 3)}); };
    const auto faceUp = [&](float loose) { return V3{g.bell(loose), g.bell(loose) + .1f, 1}; };
    if (species == "spruce") {
        out.sizeCm = 40;
        const auto dress = [&](const std::vector<V3>& path, float length, float from) {
            const int n = int(length * 17);
            for (int i = 0; i < n; ++i) {
                const float t = from + (1 - from) * (float(i) + g.unit()) / float(n);
                V3 d; const V3 at = onPath(path, t, &d);
                const V3 x = normalize(cross(d, {0, 0, 1})), y = cross(x, d);
                const float a = float(i) * 2.39996f;
                V3 r = x * std::cos(a) + y * std::sin(a);
                if (r.z < -.35f) r.z *= .3f; // needles below turn to the light
                blade(at, normalize(r) + d * (.75f + .5f * t), cross(r, d) + r * .2f, g.range(.75f, 1.1f) * (t > .96f ? .7f : 1.f));
            }
        };
        auto main = shoot(g, {}, {g.bell(.1f), 1, 0}, 37, 10, .05f);
        out.stems.push_back({main, .28f, .10f});
        dress(main, 37, .12f);
        for (int i = 0; i < 15; ++i) {
            const float t = .10f + .80f * float(i) / 15; V3 d; const V3 at = onPath(main, t, &d);
            const float side = i % 2 ? 1.f : -1.f, len = (15.5f - 11.f * t) * g.range(.8f, 1.12f);
            auto s = shoot(g, at, {side * .92f, .72f, g.bell(.3f)}, len, 5, .07f, {0, .25f, -.12f});
            out.stems.push_back({s, .14f, .07f});
            dress(s, len, .04f);
        }
    } else if (species == "pine") {
        out.sizeCm = 42;
        const auto brush = [&](const std::vector<V3>& path, float length, float from) {
            const int n = int(length * (1 - from) * 7);
            for (int i = 0; i < n; ++i) {
                const float t = from + (1 - from) * (float(i) + g.unit()) / float(n), a = float(i) * 2.39996f;
                V3 d; const V3 at = onPath(path, t, &d);
                const V3 x = normalize(cross(d, {0, 0, 1})), y = cross(x, d), r = x * std::cos(a) + y * std::sin(a);
                for (float w : {-.09f, .09f}) blade(at, r * g.range(.5f, .8f) + d * (.6f + .9f * t) + x * w, cross(r, d), g.range(.8f, 1.15f));
            }
        };
        auto main = shoot(g, {}, {g.bell(.1f), 1, 0}, 33, 8, .07f);
        out.stems.push_back({main, .42f, .22f});
        brush(main, 33, .45f);
        for (int i = 0; i < 6; ++i) {
            const float t = .18f + .13f * float(i), side = i % 2 ? 1.f : -1.f; const V3 at = onPath(main, t);
            const float len = g.range(9, 14) * (1.1f - .4f * t);
            auto s = shoot(g, at, {side, .75f, g.bell(.5f)}, len, 5, .09f, {0, .5f, .1f});
            out.stems.push_back({s, .26f, .17f});
            brush(s, len, .25f);
        }
    } else if (species == "acacia") {
        out.sizeCm = 34;
        const auto dress = [&](const std::vector<V3>& path, float length) {
            const int n = std::max(3, int(length / 1.7f));
            for (int i = 0; i < n; ++i) {
                V3 d; const V3 at = onPath(path, (float(i) + .7f) / float(n), &d);
                const float side = i % 2 ? 1.f : -1.f; const V3 x = normalize(cross(d, {0, 0, 1})) * side;
                const bool spines = g.unit() < .55f;
                for (int k = 0, leaves = 1 + int(g.unit() * 2.8f); k < leaves; ++k)
                    blade(at, x + d * g.range(-.2f, 1.f) + V3{0, 0, g.range(-.1f, .6f)} + x * (k * .1f) - x * (k == 2 ? 1.6f : 0.f), faceUp(.6f), g.range(.62f, 1.1f));
                if (spines) for (float w : {-1.f, 1.f}) { // paired straight spines
                    const float len = g.range(1.2f, 4.2f);
                    const V3 dir = normalize(x * .9f + d * (w * .55f) + V3{0, 0, w * .45f});
                    out.stems.push_back({{at, at + dir * (len * .5f), at + dir * len}, .075f, .006f, true});
                }
            }
        };
        auto main = shoot(g, {}, {g.bell(.15f), 1, 0}, 30, 12, .16f);
        out.stems.push_back({main, .26f, .10f});
        dress(main, 30);
        for (int i = 0; i < 6; ++i) {
            const float t = .12f + .13f * float(i), side = i % 2 ? 1.f : -1.f; const V3 at = onPath(main, t);
            const float len = (15 - 9 * t) * g.range(.75f, 1.15f);
            auto s = shoot(g, at, {side, .7f, g.bell(.5f)}, len, 7, .17f, {0, .2f, 0});
            out.stems.push_back({s, .15f, .07f});
            dress(s, len);
        }
    } else {
        // Broad leaves: alternate shoots, alternate leaves, one at every tip.
        const float L = f.lengthCm + f.petioleCm;
        out.sizeCm = std::clamp(L * 3.9f, 16.f, 44.f);
        const float reach = out.sizeCm - L * .95f;
        auto main = shoot(g, {}, {g.bell(.18f), 1, 0}, reach, 9, .10f);
        out.stems.push_back({main, .010f * out.sizeCm, .0035f * out.sizeCm});
        const auto dress = [&](const std::vector<V3>& path, float length, float from, float size) {
            const int n = std::max(2, int(length / (L * .30f)));
            for (int i = 0; i < n; ++i) {
                const float t = from + (1 - from) * (float(i) + .35f) / float(n), side = i % 2 ? 1.f : -1.f;
                V3 d; const V3 at = onPath(path, t, &d); const V3 x = normalize(cross(d, {0, 0, 1})) * side;
                blade(at, x * g.range(.75f, 1.15f) + d * (.45f + .6f * t) + V3{0, 0, g.bell(.45f)}, faceUp(.65f), size * g.range(.68f, 1.08f));
            }
            V3 d; const V3 tip = onPath(path, 1, &d);
            blade(tip, d + V3{g.bell(.3f), 0, g.bell(.3f)}, faceUp(.5f), size * g.range(.85f, 1.05f));
        };
        dress(main, reach, .30f, 1.f);
        const int sides = species == "birch" || species == "shrub" || species == "apple" || species == "salvadora" ? 5 : 3;
        for (int i = 0; i < sides; ++i) {
            const float t = .10f + .62f * float(i) / float(sides), side = i % 2 ? 1.f : -1.f; const V3 at = onPath(main, t);
            const float len = reach * (.42f - .20f * t) * g.range(.8f, 1.15f);
            auto s = shoot(g, at, {side, .8f, g.bell(.6f)}, len, 5, .12f, {0, .2f, 0});
            out.stems.push_back({s, .006f * out.sizeCm, .003f * out.sizeCm});
            dress(s, len, .35f, .9f);
        }
    }
    return out;
}

// detail 0: folded cards (alpha comes from the outline), 1: follows the outline, 2: close-up.
inline SprigMesh sprigMesh(const LeafSprig& s, int detail) {
    SprigMesh m;
    const bool needle = s.form.kind == LeafKind::Needle;
    for (const auto& stem : s.stems)
        sprig_detail::tube(m, stem.path, stem.r0, stem.r1, detail > 1 ? 10 : detail ? 5 : 3, stem.thorn ? 2 : 0, stem.thorn ? .9f : 0.f);
    const int rows = needle ? (detail > 1 ? 8 : 2) : detail > 1 ? 34 : detail ? 14 : 2, columns = needle ? 1 : detail > 1 ? 7 : detail ? 2 : 1;
    for (size_t i = 0; i < s.blades.size(); ++i) appendBlade(m, s.form, s.blades[i], uint32_t(i), rows, columns);
    return m;
}

} // namespace aiverse::terraweave
