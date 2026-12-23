// TerraWeave tufts: grass, sedge and meadow flowers as geometry, no cut-out pictures.
// A tuft is a list of blades, stems and heads that depends on the seed alone. A level of detail takes the
// first part of that list and more or fewer cross sections, so a blade keeps its place and shape on approach.
// Every blade maps to its own opaque strip of the grass atlas (paintGrassAtlas): x across, y root to tip.
// Vertex colour: r light that reaches the place, g dry tissue, a freedom in the wind. Material 1 is grass
// (multiply by the leaf colour, mix to straw by g), material 0 petals (g = 1 the disc in the middle).
// Presentation only: floats, never authoritative.
#pragma once
#include "engine/world/TerraWeaveLeafSprig.h"
#include "engine/world/TerraWeaveSprigAtlas.h"
#include <array>
#include <string_view>

namespace aiverse::terraweave {

enum class TuftHead : uint8_t { None, Panicle, Spike, Fan, Daisy };

struct GrassTuftForm {
    std::string_view name;
    float heightCm = 40, spreadCm = 6;   // leaves; radius of the root collar
    int blades = 120;
    float widthCm = .45f, lean = .35f, bend = 1.1f, fold = .45f, twist = .8f; // radians
    float straw = .1f;                   // share of dead blades
    float dryTip = .5f;
    float greenBase = 0;                 // straw blades stay green up to here (0..1)
    int culms = 6;                       // flowering stems
    float culmCm = 60, headCm = 9;
    TuftHead head = TuftHead::Panicle;
    float ripe = .8f;                    // how dry the head is
    std::string_view broadLeaf = {};     // rosette of broad leaves instead of blades
    float petalCm = 0;
};

struct GrassTuftTier {
    int rows = 6, columns = 1;           // of a blade, columns on each side of the midrib
    float share = 1, widen = 1;          // part of the blades, and how much wider they get for it
    int stemSides = 4, stemRows = 6;
    float headShare = 1;                 // part of the spikelets
    int seedSides = 4, seedRings = 3;    // 0 sides: one diamond
    bool hairs = false;
};

// -2 close-up with hairs, -1 offline film, 0..2 the levels of a game.
inline GrassTuftTier grassTuftTier(int level) {
    switch (level) {
    case -2: return {18, 1, 1, 1, 6, 14, .6f, 4, 3, true};
    case -1: return {11, 1, 1, 1, 5, 10, .7f, 4, 3, false};
    case 0: return {6, 1, .55f, 1.25f, 3, 6, .34f, 0, 0, false};
    case 1: return {3, 0, .22f, 1.9f, 2, 3, .10f, 0, 0, false};
    default: return {2, 0, .07f, 3.4f, 0, 2, .025f, 0, 0, false};
    }
}

inline constexpr std::array<GrassTuftForm, 9> kGrassTufts{{
    {.name = "savanna-tussock", .heightCm = 42, .spreadCm = 7, .blades = 330, .widthCm = .36f, .lean = .34f, .bend = 1.25f, .straw = .74f, .dryTip = .9f, .greenBase = .34f, .culms = 17, .culmCm = 60, .headCm = 11, .head = TuftHead::Fan, .ripe = 1},
    {.name = "savanna-plume", .heightCm = 34, .spreadCm = 5, .blades = 240, .widthCm = .28f, .lean = .30f, .bend = .95f, .straw = .66f, .dryTip = .9f, .greenBase = .4f, .culms = 22, .culmCm = 54, .headCm = 15, .head = TuftHead::Panicle, .ripe = 1},
    {.name = "savanna-lawn", .heightCm = 11, .spreadCm = 9, .blades = 260, .widthCm = .30f, .lean = .62f, .bend = 1.0f, .straw = .42f, .dryTip = .9f, .greenBase = .3f, .culms = 5, .culmCm = 14, .headCm = 3.2f, .head = TuftHead::Spike, .ripe = .9f},
    {.name = "fescue", .heightCm = 34, .spreadCm = 5, .blades = 230, .widthCm = .24f, .lean = .34f, .bend = 1.15f, .fold = .7f, .straw = .09f, .dryTip = .5f, .culms = 9, .culmCm = 54, .headCm = 10, .head = TuftHead::Panicle, .ripe = .65f},
    {.name = "timothy", .heightCm = 38, .spreadCm = 5, .blades = 130, .widthCm = .62f, .lean = .32f, .bend = 1.35f, .straw = .07f, .dryTip = .6f, .culms = 8, .culmCm = 62, .headCm = 7, .head = TuftHead::Spike, .ripe = .35f},
    {.name = "sedge", .heightCm = 36, .spreadCm = 6, .blades = 120, .widthCm = .70f, .lean = .42f, .bend = 1.7f, .fold = .75f, .twist = .3f, .straw = .08f, .dryTip = .8f, .culms = 5, .culmCm = 38, .headCm = 6, .head = TuftHead::Spike, .ripe = .8f},
    {.name = "plantain", .heightCm = 14, .spreadCm = 1.4f, .blades = 13, .lean = .85f, .bend = .5f, .straw = .06f, .dryTip = .3f, .culms = 4, .culmCm = 27, .headCm = 4.5f, .head = TuftHead::Spike, .ripe = .6f, .broadLeaf = "plantain"},
    {.name = "daisy", .heightCm = 7, .spreadCm = 1.6f, .blades = 17, .lean = 1.0f, .bend = .4f, .straw = .04f, .dryTip = .3f, .culms = 5, .culmCm = 15, .headCm = 1, .head = TuftHead::Daisy, .broadLeaf = "daisy", .petalCm = 1.0f},
    {.name = "meadow-flower", .heightCm = 26, .spreadCm = 2.4f, .blades = 34, .widthCm = .5f, .lean = .5f, .bend = 1.1f, .straw = .04f, .dryTip = .4f, .culms = 6, .culmCm = 40, .headCm = 1, .head = TuftHead::Daisy, .petalCm = 1.5f},
}};
inline const GrassTuftForm* findGrassTuft(std::string_view name) {
    for (const auto& f : kGrassTufts) if (f.name == name) return &f;
    return nullptr;
}

// Sixteen columns: eight blades, stem, glume, petal, disc, one broad leaf four columns wide.
namespace grass_strip {
inline constexpr int kUnits = 16, kBlades = 8, kStem = 8, kGlume = 9, kPetal = 10, kDisc = 11, kBroad = 12;
inline float u(int strip, float side) { // side -1..1; two pixels of a 1024 atlas stay outside
    const float w = strip == kBroad ? 4.f : 1.f;
    return (float(strip) + w * .5f + side * (w * .5f - .035f)) / float(kUnits);
}
} // namespace grass_strip

namespace grass_detail {
using namespace sprig_detail;
inline uint32_t paint(float open, float dry, float sway) {
    const auto b = [](float v) { return uint32_t(std::clamp(v, 0.f, 1.f) * 255.f + .5f); };
    return b(open) | b(dry) << 8 | b(open) << 16 | b(sway) << 24;
}
struct Builder {
    ArborMesh& out;
    float height, spread;
    uint32_t add(V3 p, V3 n, float u, float v, float dry, uint8_t material = 1, float shade = 1) {
        const float up = std::clamp(p.y / height, 0.f, 1.f), r = std::min(1.f, std::sqrt(p.x * p.x + p.z * p.z) / (spread * 2 + height * .35f));
        const float open = (.20f + .80f * leaf_detail::smooth(-.05f, .72f, up + .28f * r)) * shade;
        out.vertices.push_back({p.x, p.y, p.z, n.x, n.y, n.z, u, v, material, -1, paint(open, dry, std::pow(up, 1.4f))});
        return uint32_t(out.vertices.size() - 1);
    }
    void tri(uint32_t a, uint32_t b, uint32_t c) { out.indices.insert(out.indices.end(), {a, b, c}); }
};
// Width of a grass blade against its widest place.
inline float taper(float t) { return (.62f + .38f * leaf_detail::smooth(0.f, .22f, t)) * std::pow(std::max(0.f, 1 - std::pow(t, 2.4f)), .85f); }

struct Ribbon { std::vector<V3> at, along, up; };
// From the root outwards: the angle grows along the blade, a broken one folds at `kink`.
inline Ribbon ribbon(V3 root, float azimuth, float lean, float bend, float length, float twist, float kink, int rows) {
    Ribbon out;
    const V3 side{std::cos(azimuth), 0, std::sin(azimuth)}, top{0, 1, 0};
    // Integrated finely, then sampled: every level sees the same curve.
    const int fine = 24;
    std::vector<V3> line{root};
    const auto angle = [&](float t) { return std::min(2.9f, lean + bend * std::pow(t, 1.45f) + (t > kink ? 1.5f * leaf_detail::smooth(kink, kink + .06f, t) : 0.f)); };
    for (int i = 0; i < fine; ++i) {
        const float a = angle((float(i) + .5f) / fine);
        V3 p = line.back() + (side * std::sin(a) + top * std::cos(a)) * (length / fine);
        p.y = std::max(p.y, .25f + .02f * float(i % 3));
        line.push_back(p);
    }
    for (int i = 0; i <= rows; ++i) {
        const float t = float(i) / float(rows), s = t * fine; const int k = std::min(fine - 1, int(s));
        const V3 d = normalize(line[size_t(std::min(fine, k + 1))] - line[size_t(std::max(0, k - (s - float(k) < .5f ? 1 : 0)))]);
        const V3 level = normalize(cross(V3{-side.z, 0, side.x}, d)); // upper side: inwards at the root, up where the blade arches
        out.at.push_back(line[size_t(k)] + (line[size_t(k + 1)] - line[size_t(k)]) * (s - float(k)));
        out.along.push_back(d);
        out.up.push_back(rotated(level, d, twist * t));
    }
    return out;
}
inline void sheet(Builder& b, const Ribbon& r, int columns, float width, float fold, int strip, uint8_t material, const auto& profile, const auto& dry, float shade = 1) {
    const int rows = int(r.at.size()) - 1, w = columns ? 2 * columns + 1 : 2;
    uint32_t before = 0;
    for (int i = 0; i <= rows; ++i) {
        const float t = float(i) / float(rows), half = profile(t) * width * .5f;
        const V3 across = cross(r.along[size_t(i)], r.up[size_t(i)]);
        const uint32_t first = uint32_t(b.out.vertices.size());
        if (i == rows && half < width * .04f) { // one point at the tip
            b.add(r.at[size_t(i)], r.up[size_t(i)], grass_strip::u(strip, 0), 1 - t * .996f - .002f, dry(t), material, shade);
            for (int k = 0; k + 1 < w; ++k) b.tri(before + uint32_t(k), before + uint32_t(k) + 1, first);
            return;
        }
        for (int k = 0; k < w; ++k) {
            const float s = columns ? float(k - columns) / float(columns) : float(k * 2 - 1);
            const V3 n = normalize(r.up[size_t(i)] - across * (s * fold * .9f));
            b.add(r.at[size_t(i)] + across * (s * half) + r.up[size_t(i)] * ((std::abs(s) - .5f) * half * fold), n, grass_strip::u(strip, s), 1 - t * .996f - .002f, dry(t), material, shade);
        }
        if (i) for (int k = 0; k + 1 < w; ++k) {
            const uint32_t a = before + uint32_t(k), c = first + uint32_t(k);
            b.tri(a, a + 1, c); b.tri(a + 1, c + 1, c);
        }
        before = first;
    }
}
inline void stem(Builder& b, const std::vector<V3>& path, float r0, float r1, int sides, float dry, float v0 = 0, float v1 = 1) {
    if (sides < 3) { // a ribbon that faces outwards
        Ribbon r;
        for (size_t i = 0; i < path.size(); ++i) {
            const V3 d = normalize(path[std::min(i + 1, path.size() - 1)] - path[i ? i - 1 : 0]);
            r.at.push_back(path[i]); r.along.push_back(d); r.up.push_back(normalize(cross(d, cross(V3{path.back().x + .01f, 0, path.back().z}, d))));
        }
        sheet(b, r, 0, (r0 + r1) * 1.6f, 0, grass_strip::kStem, 1, [](float) { return 1.f; }, [&](float) { return dry; });
        return;
    }
    V3 x{}; uint32_t before = 0;
    for (size_t i = 0; i < path.size(); ++i) {
        const V3 d = normalize(path[std::min(i + 1, path.size() - 1)] - path[i ? i - 1 : 0]);
        x = i ? flat(x, d) : normalize(cross(d, std::abs(d.z) < .9f ? V3{0, 0, 1} : V3{1, 0, 0}));
        const V3 y = cross(d, x); const float t = float(i) / float(path.size() - 1), r = r0 + (r1 - r0) * t;
        const uint32_t first = uint32_t(b.out.vertices.size());
        for (int k = 0; k <= sides; ++k) {
            const float a = 6.2831853f * float(k) / float(sides); const V3 n = x * std::cos(a) + y * std::sin(a);
            b.add(path[i] + n * r, n, grass_strip::u(grass_strip::kStem, float(k) / float(sides) * 2 - 1), 1 - (v0 + (v1 - v0) * t) * .996f - .002f, dry);
        }
        if (i) for (uint32_t k = 0; k < uint32_t(sides); ++k) { b.tri(before + k, before + k + 1, first + k); b.tri(before + k + 1, first + k + 1, first + k); }
        before = first;
    }
}
// A spikelet: two pressed husks, longer than wide, with an awn if asked.
inline void seed(Builder& b, V3 at, V3 dir, float length, float wide, const GrassTuftTier& tier, float dry, float awn, Rng& g) {
    dir = normalize(dir);
    const V3 x = rotated(normalize(cross(dir, std::abs(dir.y) < .9f ? V3{0, 1, 0} : V3{1, 0, 0})), dir, g.unit() * 6.28f), y = cross(dir, x);
    const int strip = grass_strip::kGlume;
    if (tier.seedSides < 3) {
        const float k = wide * .62f;
        const V3 n = normalize(y + V3{0, .4f, 0});
        const uint32_t a = b.add(at, n, grass_strip::u(strip, 0), .99f, dry), c = b.add(at + dir * (length * .42f) + x * k, n, grass_strip::u(strip, .95f), .58f, dry);
        const uint32_t d = b.add(at + dir * (length * .42f) - x * k, n, grass_strip::u(strip, -.95f), .58f, dry), e = b.add(at + dir * (length + awn * .5f), n, grass_strip::u(strip, 0), .01f, dry);
        b.tri(a, c, d); b.tri(d, c, e);
        return;
    }
    uint32_t before = 0;
    for (int i = 0; i <= tier.seedRings; ++i) {
        const float t = float(i) / float(tier.seedRings), r = std::max(.02f, std::pow(std::sin(3.14159f * std::pow(t, .75f)), .8f)) * wide * .5f;
        const uint32_t first = uint32_t(b.out.vertices.size());
        for (int k = 0; k <= tier.seedSides; ++k) {
            const float a = 6.2831853f * float(k) / float(tier.seedSides); const V3 n = x * std::cos(a) + y * (std::sin(a) * .62f);
            b.add(at + dir * (length * t) + n * r, normalize(x * (std::cos(a) * .62f) + y * std::sin(a) + dir * (t - .4f)), grass_strip::u(strip, float(k) / float(tier.seedSides) * 2 - 1), 1 - t * .98f - .01f, dry);
        }
        if (i) for (uint32_t k = 0; k < uint32_t(tier.seedSides); ++k) { b.tri(before + k, before + k + 1, first + k); b.tri(before + k + 1, first + k + 1, first + k); }
        before = first;
    }
    if (awn > 0) stem(b, {at + dir * (length * .8f), at + dir * (length + awn * .45f), at + dir * (length + awn) + V3{g.bell(.3f), g.bell(.2f), g.bell(.3f)} * awn}, .014f, .004f, 3, 1);
}
} // namespace grass_detail

inline ArborMesh buildGrassTuft(const GrassTuftForm& f, uint64_t seedValue, const GrassTuftTier& tier) {
    using namespace grass_detail;
    ArborMesh mesh;
    Builder b{mesh, std::max(f.heightCm, f.culmCm * .8f), f.spreadCm};
    const auto child = [&](uint64_t kind, int i) { return Rng{detail::mix64(seedValue * 0x9e3779b97f4a7c15ULL ^ (kind << 40) ^ uint64_t(i) * 7919)}; };
    const bool broad = !f.broadLeaf.empty();
    // ---- leaves
    const int count = std::max(broad ? 5 : 3, int(float(f.blades) * (broad ? std::min(1.f, tier.share * 1.8f) : tier.share)));
    for (int i = 0; i < std::min(count, f.blades); ++i) {
        Rng g = child(1, i);
        const float az = broad ? float(i) * 2.39996f + g.bell(.3f) : g.unit() * 6.2831853f, out = std::sqrt(g.unit());
        const V3 root{std::cos(az + g.bell(.7f)) * f.spreadCm * out, 0, std::sin(az + g.bell(.7f)) * f.spreadCm * out};
        const bool dead = g.unit() < f.straw;
        const float length = f.heightCm * (broad ? 1.f : 1.18f) * std::clamp(g.range(.42f, 1.12f) + (1 - out) * .18f, .3f, 1.25f);
        const float lean = std::max(.02f, f.lean * (.25f + 1.05f * out) + g.bell(.16f) + (dead ? .12f : 0.f));
        const float bend = f.bend * g.range(.45f, 1.45f), twist = g.bell(f.twist);
        const float kink = g.unit() < (dead ? .24f : .05f) ? g.range(.35f, .8f) : 2.f;
        const float drySeed = g.unit(), shade = g.range(.86f, 1.06f);
        const auto dry = [&](float t) {
            const float tip = f.dryTip * leaf_detail::smooth(.97f - .5f * drySeed * drySeed, 1.02f, t);
            return dead ? std::max(tip, leaf_detail::smooth(f.greenBase * (.3f + drySeed), f.greenBase * (1.f + 1.2f * drySeed) + .01f, t) * (.8f + .2f * drySeed)) : tip;
        };
        if (broad) {
            const LeafForm leaf = leafForm(f.broadLeaf);
            const auto r = ribbon(root, az, lean, bend, length, twist * .3f, 2.f, std::max(3, tier.rows));
            sheet(b, r, std::max(1, tier.columns * 2 - 1), length * leaf.widthCm / leaf.lengthCm, .35f, grass_strip::kBroad, 1,
                [&](float t) { return std::max(t < .3f ? .16f : 0.f, 2 * leafHalfWidth(leaf, t)); }, dry, shade);
            continue;
        }
        const float width = f.widthCm * g.range(.65f, 1.25f) * tier.widen;
        const auto r = ribbon(root, az, lean, bend, length, twist, kink, tier.rows);
        const int strip = int(drySeed * 7.99f);
        sheet(b, r, tier.columns, width, f.fold * (dead ? 1.5f : 1.f), strip, 1, taper, dry, shade);
        if (tier.hairs && !dead) // margin hairs, a third of a millimetre
            for (int k = 0, n = int(length * 1.4f); k < n; ++k) {
                const float t = .04f + .9f * g.unit(), s = float(r.at.size() - 1) * t; const size_t q = std::min(r.at.size() - 2, size_t(s)); const float m = s - float(q);
                const float hand = g.unit() < .5f ? -1.f : 1.f, len = g.range(.02f, .05f);
                const V3 d = r.along[q], up = r.up[q], ac = cross(d, up) * hand;
                const float half = (taper(float(q) / float(tier.rows)) * (1 - m) + taper(float(q + 1) / float(tier.rows)) * m) * width * .5f;
                const V3 p = r.at[q] + (r.at[q + 1] - r.at[q]) * m + ac * half + up * (half * f.fold * .5f);
                const uint32_t a = b.add(p - d * .0015f, up, grass_strip::u(strip, .5f), 1 - t, 0), c = b.add(p + d * .0015f, up, grass_strip::u(strip, .5f), 1 - t, 0);
                b.tri(a, c, b.add(p + (ac + d * .8f + up * .3f) * len, up, grass_strip::u(strip, .5f), 1 - t, 0));
            }
    }
    // ---- stems with heads
    const int culms = f.culms ? std::max(1, int(float(f.culms) * std::min(1.f, tier.share * 1.7f) + .5f)) : 0;
    for (int i = 0; i < std::min(culms, f.culms); ++i) {
        Rng g = child(2, i);
        const float az = g.unit() * 6.2831853f, out = std::sqrt(g.unit()) * .7f;
        const V3 root{std::cos(az) * f.spreadCm * out, 0, std::sin(az) * f.spreadCm * out};
        const bool flower = f.head == TuftHead::Daisy;
        const float length = f.culmCm * g.range(.72f, 1.12f), lean = std::max(.01f, (flower ? .12f : .10f) + .24f * out + g.bell(.07f));
        const auto r = ribbon(root, az, lean, f.head == TuftHead::Spike || flower ? .22f : g.range(.25f, .75f), length, 0, 2.f, std::max(2, tier.stemRows));
        const float dry = f.straw > .3f ? .9f : .18f * f.ripe, wide = .0022f * f.culmCm + .02f;
        stem(b, r.at, wide * tier.widen, wide * (flower ? .75f : .45f) * tier.widen, tier.stemSides, dry);
        const V3 tip = r.at.back(), dir = r.along.back();
        // One or two leaves on the stem.
        if (!broad && tier.columns) for (int k = 0; k < 2; ++k) {
            const size_t q = size_t(float(r.at.size() - 1) * (.22f + .26f * float(k)));
            const float a = az + 2.f + float(k) * 3.1f + g.bell(.4f), s = f.heightCm * g.range(.3f, .55f);
            sheet(b, ribbon(r.at[q], a, .35f, 1.5f, s, g.bell(.5f), 2.f, tier.rows), tier.columns, f.widthCm * .9f, f.fold, k, 1, taper, [&](float t) { return std::max(dry * .9f, f.dryTip * leaf_detail::smooth(.8f, 1.f, t)); });
        }
        const auto along = [&](float back) { // a point `back` cm below the tip
            const float s = float(r.at.size() - 1) * std::clamp(1 - back / length, 0.f, 1.f); const size_t q = std::min(r.at.size() - 2, size_t(s));
            return r.at[q] + (r.at[q + 1] - r.at[q]) * (s - float(q));
        };
        const float grow = 1 / std::sqrt(std::max(.02f, tier.headShare));
        if (f.head == TuftHead::Spike) {
            const int n = std::max(6, int(f.headCm * 34 * tier.headShare));
            const float body = f.headCm * .042f + .06f;
            for (int k = 0; k < n; ++k) {
                const float t = (float(k) + .5f) / float(n), a = float(k) * 2.39996f;
                const V3 x = normalize(cross(dir, {1, 0, .3f})), y = cross(dir, x), q = x * std::cos(a) + y * std::sin(a);
                const float round = std::pow(std::sin(3.14159f * std::clamp(t * .94f + .04f, 0.f, 1.f)), .35f);
                seed(b, along(f.headCm * (1 - t)) + q * (body * .45f * round), q * .75f + dir, .34f * (.8f + .4f * g.unit()) * std::min(2.4f, grow), .13f * grow, tier, f.ripe * g.range(.75f, 1.f), tier.seedSides > 3 ? .12f : 0.f, g);
            }
        } else if (f.head == TuftHead::Panicle) {
            const int whorls = std::max(3, int(f.headCm * .8f));
            for (int w = 0; w < whorls; ++w) for (int k = 0; k < 3; ++k) {
                const float t = float(w) / float(whorls), a = float(w) * 1.1f + float(k) * 2.09f + g.bell(.5f), len = f.headCm * (.40f - .30f * t) * g.range(.6f, 1.15f);
                Rng h{g.s ^ 5}; g.unit();
                if (h.unit() > .25f + tier.headShare * 1.2f) continue;
                const V3 at = along(f.headCm * (1 - t)), side{std::cos(a), 0, std::sin(a)};
                const V3 mid = at + (side * .75f + V3{0, .75f, 0}) * (len * .5f), end = mid + (side * .85f + V3{0, .12f, 0}) * (len * .5f);
                if (tier.stemSides) stem(b, {at, mid, end}, .018f * tier.widen, .010f * tier.widen, tier.stemSides > 4 ? 4 : 2, f.ripe);
                const int n = std::max(1, int(len * 5.2f * tier.headShare));
                for (int q = 0; q < n; ++q) {
                    const float s = n == 1 ? .8f : .3f + .7f * float(q) / float(n - 1);
                    const V3 on = s < .5f ? at + (mid - at) * (s * 2) : mid + (end - mid) * (s * 2 - 1);
                    const V3 way = side * .6f + V3{g.bell(.7f), .15f - .3f * g.unit(), g.bell(.7f)};
                    seed(b, on + way * .16f, way, .42f * g.range(.75f, 1.2f) * std::min(2.2f, grow), .14f * grow, tier, f.ripe * g.range(.8f, 1.f), 0, g);
                }
            }
        } else if (f.head == TuftHead::Fan) { // hanging clusters with long awns
            const int clusters = std::max(2, int(f.headCm * .55f));
            for (int w = 0; w < clusters; ++w) {
                const float t = float(w) / float(clusters), a = az + (w % 2 ? 1.2f : -1.2f) + g.bell(.6f);
                const V3 at = along(f.headCm * (1 - t)), side{std::cos(a), 0, std::sin(a)};
                const V3 end = at + side * g.range(.8f, 1.6f) + V3{0, g.range(-1.4f, .2f), 0};
                if (tier.stemSides) stem(b, {at, at + side * .6f + V3{0, .4f, 0}, end}, .02f * tier.widen, .014f * tier.widen, tier.stemSides > 4 ? 4 : 2, 1);
                const int n = std::max(1, int(11 * tier.headShare));
                for (int q = 0; q < n; ++q)
                    seed(b, end + V3{g.bell(.35f), g.bell(.35f), g.bell(.35f)}, side * .6f + V3{g.bell(.9f), -.55f + g.bell(.5f), g.bell(.9f)}, g.range(.6f, 1.0f) * std::min(2.f, grow), .17f * grow, tier, 1, g.range(1.4f, 3.2f), g);
                // The bract of the cluster.
                if (tier.columns) sheet(b, ribbon(at, a, .5f, 1.1f, g.range(2.5f, 5.f), 0, 2.f, std::min(6, tier.rows)), tier.columns, .3f, .5f, 2, 1, taper, [](float) { return 1.f; });
            }
        } else if (flower) {
            const V3 axis = normalize(dir + V3{g.bell(.35f), .5f, g.bell(.35f)}), x = normalize(cross(axis, {1, 0, .2f})), y = cross(axis, x);
            const bool simple = f.petalCm > 1.2f; const int petals = simple ? 5 : tier.columns ? 21 : 7;
            const float disc = f.petalCm * (simple ? .22f : .36f);
            for (int k = 0; k < petals; ++k) {
                const float a = 6.2831853f * (float(k) + g.bell(.2f)) / float(petals); const V3 q = x * std::cos(a) + y * std::sin(a);
                const float len = f.petalCm * g.range(.88f, 1.08f), up = (simple ? .45f : .10f) + g.bell(.12f);
                Ribbon rr; const int rows = tier.columns ? std::clamp(tier.rows, 4, 10) : 2; V3 p = tip + q * (disc * .7f) + axis * .05f;
                for (int s = 0; s <= rows; ++s) {
                    const float t = float(s) / float(rows), e = up * (1.f - 1.5f * t); const V3 d = normalize(q + axis * e);
                    rr.at.push_back(p); rr.along.push_back(d); rr.up.push_back(flat(axis, d)); p = p + d * (len / float(rows));
                }
                const float width = simple ? len * 1.05f : 6.2831853f * (disc + len * .5f) / float(petals) * 1.25f;
                sheet(b, rr, std::max(tier.columns, tier.columns ? 1 : 0), width, simple ? .45f : .2f, grass_strip::kPetal, 0,
                    [&](float t) { return simple ? std::pow(std::sin(3.14159f * std::clamp(.06f + .80f * std::pow(t, 1.5f), 0.f, 1.f)), .75f) : (.45f + .55f * leaf_detail::smooth(0.f, .5f, t)) * std::sqrt(std::max(.03f, 1 - std::pow(t, 9.f))); }, [](float) { return 0.f; });
            }
            // Disc: a dome, and close up each floret on it.
            const int sides = tier.columns ? std::max(6, tier.stemSides * 2) : 4;
            const uint32_t top = b.add(tip + axis * (disc * .55f), axis, grass_strip::u(grass_strip::kDisc, 0), .5f, 1, 0);
            const uint32_t ring = uint32_t(mesh.vertices.size());
            for (int k = 0; k <= sides; ++k) { const float a = 6.2831853f * float(k) / float(sides); const V3 q = x * std::cos(a) + y * std::sin(a); b.add(tip + q * disc + axis * .03f, normalize(q + axis * .6f), grass_strip::u(grass_strip::kDisc, std::cos(a)), .5f + .03f * std::sin(a), 1, 0); }
            for (uint32_t k = 0; k < uint32_t(sides); ++k) b.tri(top, ring + k, ring + k + 1);
            if (tier.hairs) for (int k = 0; k < (simple ? 40 : 130); ++k) {
                const float t = std::sqrt((float(k) + .5f) / (simple ? 40.f : 130.f)), a = float(k) * 2.39996f; const V3 q = (x * std::cos(a) + y * std::sin(a)) * t;
                const uint32_t from = uint32_t(mesh.vertices.size());
                seed(b, tip + q * disc + axis * (disc * .5f * (1 - t * t)), axis + q * .6f, disc * (simple ? .9f : .30f), disc * .14f, tier, 1, 0, g);
                for (size_t v = from; v < mesh.vertices.size(); ++v) { mesh.vertices[v].material = 0; mesh.vertices[v].u = grass_strip::u(grass_strip::kDisc, 0); }
            }
            // Green cup under it.
            if (tier.columns) for (int k = 0; k < 8; ++k) {
                const float a = 6.2831853f * float(k) / 8; const V3 q = x * std::cos(a) + y * std::sin(a);
                Ribbon rr; V3 p = tip - axis * (disc * .35f);
                for (int s = 0; s <= 3; ++s) { const V3 d = normalize(q * (s < 2 ? 1.f : .7f) + axis * (.3f + .35f * float(s))); rr.at.push_back(p); rr.along.push_back(d); rr.up.push_back(flat(axis, d)); p = p + d * (disc * .42f); }
                sheet(b, rr, 1, disc * .8f, .2f, k, 1, [](float t) { return .8f * std::sqrt(std::max(0.f, 1 - t * t)) + .1f; }, [](float) { return 0.f; });
            }
        }
    }
    return mesh;
}

// Opaque strips, brightness without hue. surface: r transmission, g roughness, b wood, a dry tissue.
inline void paintGrassAtlas(SprigAtlas& atlas, std::string_view broadLeaf, uint64_t seed, int samples = 2, int firstRow = 0, int lastRow = 1 << 30) {
    using namespace leaf_detail;
    const int n = atlas.size;
    const auto put = [](std::vector<uint8_t>& to, size_t at, float a, float b, float c) {
        for (float v : {a, b, c}) to[at++] = uint8_t(std::clamp(v * 255.f + .5f, 0.f, 255.f));
        to[at] = 255;
    };
    LeafForm blade = leafForm("grass"); blade.lengthCm = 30; blade.widthCm = .5f;
    const LeafForm wide = leafForm(broadLeaf.empty() ? "plantain" : broadLeaf);
    const auto look = [&](int strip, float t, float s) { // s -1..1 inside the strip
        LeafSample out;
        if (strip < grass_strip::kBlades) {
            LeafForm f = blade; f.veins = 7 + strip % 3 * 2;
            out = leafSurface(f, .06f + .84f * t, s * leafHalfWidth(f, .06f + .84f * t), seed + uint64_t(strip) * 31);
        } else if (strip == grass_strip::kStem) {
            const float rib = std::cos(s * 3.14159f * 9), node = std::exp(-std::pow((fract(t * 3.2f) - .5f) * 60, 2.f));
            out.shade = .60f + .04f * rib + .10f * (noise(s * 12, t * 40, seed) - .5f) - .16f * node; out.heightMm = .012f * rib + .12f * node; out.transmit = .18f; out.roughness = .55f;
        } else if (strip == grass_strip::kGlume) {
            const float rib = std::cos(s * 3.14159f * 5), edge = smooth(.55f, 1.f, std::abs(s));
            out.shade = .56f + .06f * rib + .16f * edge - .12f * smooth(.6f, 1.f, t) + .12f * (noise(s * 7, t * 24, seed ^ 3) - .5f); out.heightMm = .02f * rib; out.transmit = .35f + .3f * edge; out.roughness = .6f;
        } else if (strip == grass_strip::kPetal) {
            const float vein = std::exp(-std::pow(std::sin(s * 3.14159f * 4.5f + .5f * std::sin(t * 9)) * 3, 2.f)), cells = noise(s * 60, t * 220, seed ^ 4) - .5f;
            out.shade = .84f - .07f * vein * (1 - t * .5f) + .05f * cells - .10f * (1 - smooth(0.f, .3f, t)); out.heightMm = -.015f * vein + .004f * cells; out.transmit = .7f - .2f * vein; out.roughness = .52f;
        } else if (strip == grass_strip::kDisc) {
            const float w = cellWall(s * 5, t * 90, seed ^ 5); out.shade = .45f + .4f * std::min(1.f, w * 2); out.heightMm = .05f * std::min(1.f, w * 3); out.transmit = .2f; out.roughness = .7f;
        } else out = leafSurface(wide, .02f + .96f * t, s * leafHalfWidth(wide, .02f + .96f * t), seed ^ 0xb40ad);
        return out;
    };
    for (int y = firstRow; y < std::min(n, lastRow); ++y) for (int x = 0; x < n; ++x) {
        float shade = 0, trans = 0, rough = 0, hx = 0, hy = 0;
        for (int k = 0; k < samples * samples; ++k) {
            const float u = (float(x) + (float(k % samples) + .5f) / float(samples)) / float(n) * grass_strip::kUnits, t = 1 - (float(y) + (float(k / samples) + .5f) / float(samples)) / float(n);
            const int strip = std::min(int(u), grass_strip::kBroad); const float w = strip == grass_strip::kBroad ? 4.f : 1.f;
            const float s = std::clamp((u - float(strip) - w * .5f) / (w * .5f - .035f), -1.f, 1.f);
            const auto l = look(strip, t, s);
            const float wideMm = strip == grass_strip::kBroad ? wide.widthCm * 10 : 5.f, longMm = strip == grass_strip::kBroad ? wide.lengthCm * 10 : strip < 9 ? 300.f : 8.f;
            const float ds = 2.f / float(n) * grass_strip::kUnits / w, dt = 1.f / float(n);
            hx += (look(strip, t, std::min(1.f, s + ds)).heightMm - l.heightMm) / (ds * .5f * wideMm); hy += (look(strip, std::min(1.f, t + dt), s).heightMm - l.heightMm) / (dt * longMm);
            shade += l.shade; trans += l.transmit; rough += l.roughness;
        }
        const float f = 1.f / float(samples * samples); const size_t at = (size_t(y) * n + x) * 4;
        const auto q = arbor_detail::normalize(SprigVec{-hx * f, -hy * f, 1});
        put(atlas.colour, at, shade * f, shade * f, shade * f);
        put(atlas.normal, at, q.x * .5f + .5f, q.y * .5f + .5f, q.z * .5f + .5f);
        put(atlas.surface, at, trans * f, rough * f, 0);
    }
}

} // namespace aiverse::terraweave
