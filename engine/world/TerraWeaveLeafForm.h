// TerraWeave leaves as real blades: the outline is geometry, the surface is a function.
// One LeafForm describes a species. leafHalfWidth() gives the outline, leafSurface() the relief,
// brightness, transmission and roughness at any point down to stomata, so every level of detail (a card
// photographed from the blade, a mesh, a close-up) shows the same leaf and only adds to it.
// The brightness carries no hue: the colour of a leaf belongs to its owner (season, star, species).
// Presentation only: floats, never authoritative.
#pragma once
#include "engine/world/TerraWeave.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string_view>
#include <vector>

namespace aiverse::terraweave {

enum class LeafKind : uint8_t { Broad, Blade, Needle, Bipinnate };

struct LeafForm {
    LeafKind kind = LeafKind::Broad;
    float lengthCm = 10.5f, widthCm = 6.2f, petioleCm = .8f;
    float widest = .5f;      // where the blade is widest, 0 base .. 1 tip
    float shoulder = .85f;   // <1 full ends, >1 pointed ends
    int lobes = 0;           // rounded lobes on each side
    float lobeDepth = 0;     // 0..0.9
    float teeth = 0;         // depth of a serrated edge
    int toothCount = 0;
    int veins = 7;           // secondary veins on each side (Blade: parallel veins)
    float veinRise = .75f;   // forward run of a secondary vein per unit of width
    float fold = .25f;       // V along the midrib
    float curl = .22f;       // bend towards the tip
    float gloss = .5f;       // 0 dull, 1 waxy
    float hair = .15f;       // felt on the surface
    int pinnae = 0, leaflets = 0; // Bipinnate: pairs of each
};

struct LeafSample {
    float shade = .62f;     // brightness, mean of a blade about .62
    float heightMm = 0;     // relief of the upper side
    float transmit = .5f;   // light through the blade
    float roughness = .5f;
    float dry = 0;          // 1 dead tissue
};

inline LeafForm leafForm(std::string_view species) {
    LeafForm f;
    if (species == "oak") { f.lengthCm = 10.5f; f.widthCm = 6.4f; f.petioleCm = .6f; f.widest = .62f; f.shoulder = .72f; f.lobes = 5; f.lobeDepth = .46f; f.veins = 5; f.veinRise = .72f; f.gloss = .45f; }
    else if (species == "birch") { f.lengthCm = 5.5f; f.widthCm = 4.2f; f.petioleCm = 1.8f; f.widest = .30f; f.shoulder = 1.05f; f.teeth = .07f; f.toothCount = 22; f.veins = 7; f.gloss = .55f; }
    else if (species == "apple" || species == "shrub") { f.lengthCm = 6.5f; f.widthCm = 3.8f; f.petioleCm = 1.6f; f.widest = .45f; f.shoulder = .85f; f.teeth = .035f; f.toothCount = 30; f.veins = 7; f.hair = .3f; }
    else if (species == "willow") { f.lengthCm = 9.f; f.widthCm = 1.5f; f.petioleCm = .6f; f.widest = .4f; f.shoulder = 1.15f; f.veins = 14; f.veinRise = 1.1f; f.curl = .3f; }
    else if (species == "acacia") { f.kind = LeafKind::Bipinnate; f.lengthCm = 4.2f; f.widthCm = 2.6f; f.petioleCm = .5f; f.pinnae = 6; f.leaflets = 13; f.veins = 3; f.gloss = .3f; f.shoulder = .6f; }
    else if (species == "salvadora") { f.lengthCm = 5.f; f.widthCm = 2.3f; f.petioleCm = .7f; f.widest = .5f; f.shoulder = .7f; f.veins = 5; f.gloss = .35f; f.fold = .12f; }
    else if (species == "plantain") { f.lengthCm = 14.f; f.widthCm = 4.2f; f.petioleCm = 0; f.widest = .58f; f.shoulder = .9f; f.veins = 4; f.veinRise = 3.2f; f.hair = .3f; f.gloss = .4f; }
    else if (species == "daisy") { f.lengthCm = 7.f; f.widthCm = 1.9f; f.petioleCm = 0; f.widest = .72f; f.shoulder = .8f; f.teeth = .10f; f.toothCount = 9; f.veins = 4; f.veinRise = 1.4f; f.hair = .5f; }
    else if (species == "spruce") { f.kind = LeafKind::Needle; f.lengthCm = 1.9f; f.widthCm = .17f; f.petioleCm = .05f; f.gloss = .5f; f.shoulder = .35f; f.curl = .12f; }
    else if (species == "pine") { f.kind = LeafKind::Needle; f.lengthCm = 6.f; f.widthCm = .16f; f.petioleCm = .1f; f.gloss = .5f; f.shoulder = .3f; f.curl = .2f; }
    else if (species == "grass") { f.kind = LeafKind::Blade; f.lengthCm = 42.f; f.widthCm = .55f; f.petioleCm = 0; f.widest = .32f; f.shoulder = .55f; f.veins = 9; f.fold = .5f; f.curl = .7f; f.hair = .35f; f.gloss = .4f; }
    return f;
}

namespace leaf_detail {
inline float fract(float x) { return x - std::floor(x); }
inline float smooth(float a, float b, float x) { const float t = std::clamp((x - a) / (b - a), 0.f, 1.f); return t * t * (3 - 2 * t); }
inline float hash(int64_t x, int64_t y, uint64_t seed) { return float(detail::hash2(x, y, seed) >> 40) * (1.f / 16777216.f); }
inline float noise(float x, float y, uint64_t seed) {
    const float fx = std::floor(x), fy = std::floor(y);
    const float u = x - fx, v = y - fy, a = u * u * (3 - 2 * u), b = v * v * (3 - 2 * v);
    const int64_t i = int64_t(fx), j = int64_t(fy);
    return (hash(i, j, seed) * (1 - a) + hash(i + 1, j, seed) * a) * (1 - b) + (hash(i, j + 1, seed) * (1 - a) + hash(i + 1, j + 1, seed) * a) * b;
}
// Distance to the wall between cells: the net of the finest veins, and the outline of epidermis cells.
inline float cellWall(float x, float y, uint64_t seed, float* id = nullptr) {
    const int64_t cx = int64_t(std::floor(x)), cy = int64_t(std::floor(y));
    float d1 = 9, d2 = 9; int64_t bx = 0, by = 0;
    for (int64_t j = -1; j <= 1; ++j) for (int64_t i = -1; i <= 1; ++i) {
        const float px = float(i) + .15f + .7f * hash(cx + i, cy + j, seed) - (x - float(cx)), py = float(j) + .15f + .7f * hash(cx + i, cy + j, seed ^ 77) - (y - float(cy));
        const float d = std::sqrt(px * px + py * py);
        if (d < d1) { d2 = d1; d1 = d; bx = cx + i; by = cy + j; } else if (d < d2) d2 = d;
    }
    if (id) *id = hash(bx, by, seed ^ 991);
    return d2 - d1;
}
} // namespace leaf_detail

// Half of the blade's width against its full width at t (0 base .. 1 tip).
inline float leafHalfWidth(const LeafForm& f, float t) {
    t = std::clamp(t, 0.f, 1.f);
    const float power = std::log(.5f) / std::log(std::clamp(f.widest, .1f, .9f));
    float w = .5f * std::pow(std::max(0.f, std::sin(3.14159265f * std::pow(t, power))), f.shoulder);
    if (f.lobes > 0) {
        // Lobes widen towards the middle; the last one is the rounded tip.
        const float phase = t * (float(f.lobes) + .5f) - .28f;
        const float sinus = .5f + .5f * std::cos(6.2831853f * phase);
        w *= 1.f - f.lobeDepth * std::pow(sinus, 3.2f) * leaf_detail::smooth(.06f, .3f, t) * (1.f - leaf_detail::smooth(.86f, .97f, t));
    }
    if (f.toothCount > 0) w *= 1.f - f.teeth * leaf_detail::fract(t * float(f.toothCount)) * leaf_detail::smooth(0.f, .12f, t);
    return w;
}

// t along the blade 0..1, x across it in widths (-.5 .. .5 at the widest place), seed of this one leaf.
inline LeafSample leafSurface(const LeafForm& f, float t, float x, uint64_t seed) {
    using namespace leaf_detail;
    LeafSample out;
    const float L = f.lengthCm * 10, W = f.widthCm * 10; // mm
    const float ymm = t * L, xmm = x * W, side = std::abs(xmm);
    const float half = std::max(.02f, leafHalfWidth(f, t)) * W;
    const float edge = std::clamp(side / half, 0.f, 1.f);
    const float tone = .92f + .16f * hash(3, 5, seed);
    const float cloud = noise(xmm * .12f, ymm * .12f, seed ^ 5) - .5f, mottle = noise(xmm * .7f, ymm * .7f, seed ^ 6) - .5f;
    if (f.kind == LeafKind::Blade || f.kind == LeafKind::Needle) {
        const float ribs = float(std::max(3, f.veins)) * std::max(.45f, half * 2 / W);
        const float u = (xmm / (half * 2) + .5f) * ribs, rib = std::cos(6.2831853f * u);
        const float mid = std::exp(-side * side / (W * W * .0045f));
        const float fibre = noise(xmm * 14, ymm * .5f, seed ^ 8) - .5f, streak = noise(xmm * 5, ymm * .07f, seed ^ 9) - .5f;
        const float cells = noise(xmm * 40, ymm * 9, seed ^ 10) - .5f; // rows of long cells
        out.heightMm = W * (.010f * rib + .018f * mid + .003f * fibre + .0015f * cells);
        out.shade = tone * (.60f + .035f * rib + .10f * mid + .09f * streak + .05f * fibre + .03f * cells + .06f * cloud);
        out.transmit = .62f - .16f * std::max(0.f, rib) - .22f * mid + .08f * streak;
        if (f.kind == LeafKind::Needle) {
            // Two pale rows of stomata beside the keel.
            const float row = std::exp(-std::pow((edge - .5f) * 7, 2.f)) * (.5f + .5f * std::cos(ymm * 26));
            out.shade += .10f * row; out.transmit = .12f;
        }
        const float die = smooth(.78f, 1.f, t + .35f * (hash(9, 1, seed) - .6f) + .08f * streak);
        const float scar = smooth(.80f, .88f, noise(xmm * .5f, ymm * .10f, seed ^ 21)) * .7f;
        out.dry = std::max(die, scar);
    } else {
        // Secondary veins leave the midrib in turn on both sides and bend forward.
        const float n = float(std::max(1, f.veins));
        const float hand = xmm < 0 ? .5f : 0.f;
        const float run = side * f.veinRise * (1.f + .35f * edge * edge);
        const float wobble = .9f * (noise(side * .16f, ymm * .05f, seed ^ 11) - .5f) * 2;
        const float g = (ymm - run + wobble) / L * (n + .6f) - .35f + hand * .5f;
        const float k = std::floor(g + .5f), gap = L / (n + .6f) / std::sqrt(1 + f.veinRise * f.veinRise);
        const float d2 = std::abs(g - k) * gap;
        const float w1 = L * .0052f * (1.05f - .85f * t), w2 = L * .0024f * (1.f - .65f * edge);
        const bool real = k >= 0 && k < n + .5f;
        const float v1 = std::exp(-side * side / (w1 * w1)), v2 = real ? std::exp(-d2 * d2 / (w2 * w2)) : 0.f;
        // Rungs between the secondaries, then two nets of areoles.
        const float along = side * 1.25f + .55f * (noise(xmm * .3f, ymm * .3f, seed ^ 12) - .5f) * 6 + k * 1.7f;
        const float rungGap = L * .034f, rung = std::abs(fract(along / rungGap) - .5f) * rungGap;
        const float v3 = std::exp(-rung * rung / (.16f * .16f)) * .8f;
        const float bend = noise(xmm * .8f, ymm * .8f, seed ^ 13) * .9f;
        const float net = cellWall(xmm * .55f + bend, ymm * .55f, seed ^ 14), fine = cellWall(xmm * 1.9f, ymm * 1.9f + bend, seed ^ 15);
        const float v4 = 1 - smooth(0.f, .16f, net), v5 = 1 - smooth(0.f, .2f, fine);
        const float skin = cellWall(xmm * 16, ymm * 16, seed ^ 16);
        const float quilt = (1 - std::exp(-d2 * d2 / (gap * gap * .05f))) * (1 - v1);
        const float hairs = smooth(.72f, .95f, noise(xmm * 3 + ymm * 1.2f, ymm * 14 - xmm * 5, seed ^ 17)) * f.hair;
        out.heightMm = .34f * quilt - .30f * v1 - .20f * v2 - .055f * v3 - .035f * v4 - .012f * v5 + .004f * std::min(1.f, skin * 3) + .015f * hairs;
        out.shade = tone * (.585f + .24f * v1 + .13f * v2 + .045f * v3 + .03f * v4 + .015f * v5 + .10f * cloud + .05f * mottle - .035f * (1 - quilt) + .05f * hairs);
        out.transmit = .66f - .46f * v1 - .30f * v2 - .13f * v3 - .10f * v4 - .05f * v5 + .10f * cloud;
        // Damage: browned margin, spots with a dark ring.
        const float age = hash(9, 1, seed);
        const float margin = smooth(1.55f - .5f * age * age, 1.8f - .5f * age * age, edge + .55f * noise(xmm * .25f, ymm * .25f, seed ^ 18));
        float id = 0; cellWall(xmm * .11f, ymm * .11f, seed ^ 19, &id);
        const float px = fract(xmm * .11f) - .5f, py = fract(ymm * .11f) - .5f, r = std::sqrt(px * px + py * py) * 9.f + mottle;
        const float spot = id > .96f ? 1 - smooth(.5f + 14 * (id - .96f), .8f + 18 * (id - .96f), r) : 0.f;
        out.dry = std::max(margin, spot);
    }
    const float shineBreak = noise(xmm * 2.2f, ymm * 2.2f, seed ^ 31);
    out.roughness = .74f - .34f * f.gloss + .10f * (shineBreak - .5f) + .12f * f.hair;
    out.shade += out.dry * (.10f + .18f * mottle); out.transmit *= 1 - .55f * out.dry; out.roughness += .22f * out.dry;
    out.heightMm += out.dry * .05f * mottle * std::min(1.f, W / 20);
    out.shade = std::clamp(out.shade, .08f, .98f); out.transmit = std::clamp(out.transmit, .02f, 1.f); out.roughness = std::clamp(out.roughness, .2f, .98f);
    return out;
}

} // namespace aiverse::terraweave
