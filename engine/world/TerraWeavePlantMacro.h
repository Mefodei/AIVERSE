// TerraWeave close-up: what a plant shows from a few metres down to two centimetres.
// The sprig on a card and the sprig here are the same LeafSprig, and both read the same few leaf skins, so
// a close-up replaces a card without a change of shape, spots or veins: it only adds.
//   sprigMacroMesh   real leaves with their outline, stems, spines, hairs
//   paintLeafSheet   the skins of a species, four leaves in a square, a tenth of a millimetre a pixel
//   paintLeafMicro   repeating skin of 8 mm: cells, stomata, feet of hairs
//   paintBarkMicro   repeating bark of 20 cm: plates, cracks, moss and lichen
// Presentation only.
#pragma once
#include "engine/world/TerraWeaveArborForms.h"
#include "engine/world/TerraWeaveSprigAtlas.h"

namespace aiverse::terraweave {

namespace macro_detail {
using namespace sprig_detail;
// Noise and cells that repeat after `period` units.
struct Period { int64_t x, y; Period(int64_t both) : x(both), y(both) {} Period(int64_t a, int64_t b) : x(a), y(b) {} };
inline float hashWrap(int64_t x, int64_t y, Period p, uint64_t seed) {
    x %= p.x; y %= p.y; return leaf_detail::hash(x < 0 ? x + p.x : x, y < 0 ? y + p.y : y, seed);
}
inline float noise(float x, float y, Period period, uint64_t seed) {
    const float fx = std::floor(x), fy = std::floor(y), u = x - fx, v = y - fy, a = u * u * (3 - 2 * u), b = v * v * (3 - 2 * v);
    const int64_t i = int64_t(fx), j = int64_t(fy);
    return (hashWrap(i, j, period, seed) * (1 - a) + hashWrap(i + 1, j, period, seed) * a) * (1 - b) + (hashWrap(i, j + 1, period, seed) * (1 - a) + hashWrap(i + 1, j + 1, period, seed) * a) * b;
}
struct Cell { float wall = 0, centre = 0, id = 0; };
inline Cell cell(float x, float y, Period period, uint64_t seed) {
    const int64_t cx = int64_t(std::floor(x)), cy = int64_t(std::floor(y)); float d1 = 9, d2 = 9; Cell out;
    for (int64_t j = -1; j <= 1; ++j) for (int64_t i = -1; i <= 1; ++i) {
        const float px = float(i) + .12f + .76f * hashWrap(cx + i, cy + j, period, seed) - (x - float(cx)), py = float(j) + .12f + .76f * hashWrap(cx + i, cy + j, period, seed ^ 77) - (y - float(cy));
        const float d = std::sqrt(px * px + py * py);
        if (d < d1) { d2 = d1; d1 = d; out.id = hashWrap(cx + i, cy + j, period, seed ^ 991); } else if (d < d2) d2 = d;
    }
    out.wall = d2 - d1; out.centre = d1;
    return out;
}
inline void put(std::vector<uint8_t>& to, size_t at, float a, float b, float c, float d = 1) { for (float v : {a, b, c, d}) to[at++] = uint8_t(std::clamp(v * 255.f + .5f, 0.f, 255.f)); }
// Heights in mm over a repeating square -> normal map.
inline void relief(std::vector<uint8_t>& to, const std::vector<float>& h, int n, float sizeMm, float strength) {
    const float step = 2 * sizeMm / float(n);
    for (int y = 0; y < n; ++y) for (int x = 0; x < n; ++x) {
        const auto at = [&](int i, int j) { return h[size_t((j + n) % n) * n + size_t((i + n) % n)]; };
        const V3 q = normalize({-(at(x + 1, y) - at(x - 1, y)) / step * strength, (at(x, y + 1) - at(x, y - 1)) / step * strength, 1}); // rows run down, +y up
        put(to, (size_t(y) * n + x) * 4, q.x * .5f + .5f, q.y * .5f + .5f, q.z * .5f + .5f);
    }
}
} // namespace macro_detail

// Material 0 twigs and spines, 1 leaves. uv of a leaf: its skin in the sheet; of a twig: metres / 0.2.
// Centimetres, the frame of the card: stem from the origin along +y, upper side to +z.
inline ArborMesh sprigMacroMesh(const LeafSprig& s) {
    using namespace macro_detail;
    SprigMesh m;
    const bool needle = s.form.kind == LeafKind::Needle;
    for (const auto& stem : s.stems) tube(m, stem.path, stem.r0, stem.r1, needle ? 6 : 8, stem.thorn ? 2 : 0, stem.thorn ? .9f : 0.f);
    for (const auto& stem : s.stems) if (!stem.thorn) { // a bud closes the shoot
        const V3 tip = stem.path.back(), d = normalize(tip - stem.path[stem.path.size() - 2]); const float r = stem.r1;
        tube(m, {tip - d * r, tip + d * (r * 1.2f), tip + d * (r * 3), tip + d * (r * 5)}, r * 1.05f, r * 1.7f, needle ? 6 : 8, 0, 1.f);
    }
    const int rows = needle ? 2 : s.form.lobes ? 64 : s.form.toothCount ? 40 : 20;
    for (size_t i = 0; i < s.blades.size(); ++i) appendBlade(m, s.form, s.blades[i], uint32_t(i), rows, 1);
    ArborMesh out; out.vertices.reserve(m.vertices.size()); out.indices = m.indices;
    for (const auto& v : m.vertices) {
        ArborVertex q; q.x = v.p.x; q.y = v.p.y; q.z = v.p.z; q.nx = v.n.x; q.ny = v.n.y; q.nz = v.n.z;
        const float free = std::clamp(v.p.y / s.sizeCm, 0.f, 1.f);
        q.color = 0x00ffffffu | uint32_t((.55f + .45f * free) * 255) << 24;
        if (v.kind == 1) {
            const uint32_t skin = s.blades[v.blade].skin;
            q.material = 1; q.u = (float(skin & 1) + .5f + v.x * .96f) * .5f; q.v = (float(skin >> 1) + 1 - .02f - v.t * .96f) * .5f;
        } else { q.material = 0; q.u = v.x * .25f; q.v = v.p.y * .05f; }
        out.vertices.push_back(q);
    }
    // Hairs on the lower half and the edge of felted leaves.
    if (s.form.hair >= .25f && s.form.kind == LeafKind::Broad) for (size_t i = 0; i < s.blades.size(); ++i) {
        const auto& b = s.blades[i]; Rng g{b.seed ^ 0x4a1};
        const V3 y = normalize(b.along), z = flat(b.up, y), x = cross(y, z);
        for (int k = 0; k < int(140 * s.form.hair); ++k) {
            const float t = g.unit(), hand = g.unit() < .5f ? -1.f : 1.f;
            const auto world = [&](V3 p) { return b.base + (x * p.x + y * (p.y + s.form.petioleCm) + z * p.z) * b.scale; };
            const V3 p = world(leafPoint(s.form, t, hand, b.seed)), d = normalize(x * hand + y * g.range(.1f, .9f) + z * g.range(-.4f, .4f)) * g.range(.05f, .11f);
            const uint32_t at = uint32_t(out.vertices.size());
            for (const V3 q : {p - y * .0016f, p + y * .0016f, p + d}) { ArborVertex v; v.x = q.x; v.y = q.y; v.z = q.z; v.nx = z.x; v.ny = z.y; v.nz = z.z; v.material = 1; v.u = (float(b.skin & 1) + .5f) * .5f; v.v = (float(b.skin >> 1) + .5f) * .5f; out.vertices.push_back(v); }
            out.indices.insert(out.indices.end(), {at, at + 1, at + 2});
        }
    }
    return out;
}

// Four skins, 2 x 2. Same channels as a sprig atlas: colour rgb brightness, a the outline; surface r transmission,
// g roughness, b 0, a dry tissue.
inline void paintLeafSheet(SprigAtlas& out, const LeafSprig& s, int firstRow = 0, int lastRow = 1 << 30) {
    using namespace macro_detail;
    const LeafForm f = sprigSkinForm(s.form); const int n = out.size;
    for (int y = firstRow; y < std::min(n, lastRow); ++y) for (int x = 0; x < n; ++x) {
        const float u = (float(x) + .5f) / float(n) * 2, v = (float(y) + .5f) / float(n) * 2; const uint32_t skin = uint32_t(u) + 2 * uint32_t(v);
        const float side = (u - std::floor(u) - .5f) / .96f, t = std::clamp((1 - (v - std::floor(v)) - .02f) / .96f, 0.f, 1.f);
        const uint64_t seed = sprigSkinSeed(s, skin); const auto l = leafSurface(f, t, side, seed);
        const float mm = f.lengthCm * 20 / float(n), dt = mm / (f.lengthCm * 10), dx = mm / (f.widthCm * 10);
        const float hy = (leafSurface(f, std::min(1.f, t + dt), side, seed).heightMm - l.heightMm) / mm, hx = (leafSurface(f, t, side + dx, seed).heightMm - l.heightMm) / mm;
        const V3 q = normalize({-hx, -hy, 1}); const size_t at = (size_t(y) * n + x) * 4;
        put(out.colour, at, l.shade, l.shade, l.shade, std::abs(side) <= leafHalfWidth(f, t) ? 1.f : 0.f);
        put(out.normal, at, q.x * .5f + .5f, q.y * .5f + .5f, q.z * .5f + .5f);
        put(out.surface, at, l.transmit, l.roughness, 0, 1 - l.dry);
    }
}

// Both repeat. colour: r brightness around .5 (multiply by twice), g and b see below; normal +y up.
inline void paintLeafMicro(SprigAtlas& out, bool blade) { // 8 mm; g opening of a stoma, b hair
    using namespace macro_detail;
    const int n = out.size; std::vector<float> h(size_t(n) * n);
    for (int y = 0; y < n; ++y) for (int x = 0; x < n; ++x) {
        const float u = (float(x) + .5f) / float(n), v = (float(y) + .5f) / float(n);
        float shade, stoma = 0, hair = 0, height;
        if (blade) { // long cells in rows, stomata in some of the rows
            const float row = u * 64, r = std::floor(row); const float shift = hashWrap(int64_t(r), 3, 64, 5);
            const float cellAt = v * 24 + shift * 7, wall = std::min(std::min(row - r, 1 - (row - r)) * 1.0f, std::min(cellAt - std::floor(cellAt), 1 - (cellAt - std::floor(cellAt))) * 2.6f);
            const float w = leaf_detail::smooth(0.f, .30f, wall); const float rib = std::cos(u * 6.2831853f * 8);
            if (int64_t(r) % 8 == 2 || int64_t(r) % 8 == 6) { const float a = (cellAt - std::floor(cellAt) - .5f) * 3.4f, b = (row - r - .5f) * 1.5f; stoma = 1 - leaf_detail::smooth(.10f, .22f, std::sqrt(a * a * .3f + b * b)); }
            height = .010f * w + .020f * rib - .012f * stoma; shade = .5f + .05f * (w - .7f) + .035f * rib - .10f * stoma + .05f * (noise(u * 48, v * 12, {48, 12}, 9) - .5f);
        } else { // jigsaw cells, stomata between them, areoles behind
            const float bx = noise(u * 160, v * 160, 160, 1) * .55f, by = noise(u * 160, v * 160, 160, 2) * .55f;
            const auto c = cell(u * 96 + bx, v * 96 + by, 96, 3); const float w = leaf_detail::smooth(0.f, .28f, c.wall);
            const auto p = cell(u * 28, v * 28, 28, 4); const float ring = std::exp(-std::pow((p.centre - .16f) * 22, 2.f)); stoma = p.id > .35f ? 1 - leaf_detail::smooth(.05f, .11f, p.centre) : 0.f;
            const auto a = cell(u * 14 + bx * .4f, v * 14 + by * .4f, 14, 6); const float vein = 1 - leaf_detail::smooth(0.f, .12f, a.wall);
            const auto foot = cell(u * 7, v * 7, 7, 8); hair = foot.id > .6f ? 1 - leaf_detail::smooth(.02f, .06f, foot.centre) : 0.f;
            height = .008f * w + .006f * ring * (p.id > .35f ? 1.f : 0.f) - .008f * stoma - .010f * vein + .02f * hair;
            shade = .5f + .045f * (w - .7f) - .10f * stoma + .07f * vein + .10f * hair + .06f * (noise(u * 20, v * 20, 20, 9) - .5f);
        }
        h[size_t(y) * n + x] = height; put(out.colour, (size_t(y) * n + x) * 4, shade, stoma, hair);
    }
    macro_detail::relief(out.normal, h, n, 8, 1.f);
}

// 20 cm; g moss, b lichen. rough 0 a smooth bark with pores (birch, young wood) .. 1 deep plates (old oak).
inline void paintBarkMicro(SprigAtlas& out, float rough, uint64_t seed = 1) {
    using namespace macro_detail; using leaf_detail::smooth;
    const int n = out.size; std::vector<float> h(size_t(n) * n);
    for (int y = 0; y < n; ++y) for (int x = 0; x < n; ++x) {
        const float u = (float(x) + .5f) / float(n), v = (float(y) + .5f) / float(n);
        const float wx = noise(u * 8, v * 8, 8, seed ^ 1) - .5f, wy = noise(u * 8, v * 8, 8, seed ^ 2) - .5f;
        // Plates are longer than wide: cells of a grid that is finer around the trunk.
        const auto plate = cell(u * 9 + wx * .8f, v * 3 + wy * .5f + .35f * std::sin(u * 6.2831853f * 3), {9, 3}, seed ^ 3);
        const float ragged = .10f * (noise(u * 60, v * 30, {60, 30}, seed ^ 21) - .5f), crack = 1 - smooth(.03f, .30f, plate.wall + ragged);
        const auto flake = cell(u * 34 + wy * 2, v * 14 + wx * 1.5f, {34, 14}, seed ^ 4); const float split = 1 - smooth(0.f, .16f, flake.wall);
        const float fibre = noise(u * 200 + wx * 10, v * 24, {200, 24}, seed ^ 5) - .5f, grain = noise(u * 220, v * 220, 220, seed ^ 6) - .5f, cloud = noise(u * 5, v * 5, 5, seed ^ 7);
        const auto pore = cell(u * 9, v * 26, {9, 26}, seed ^ 8); const float lenticel = pore.id > .6f ? 1 - smooth(.10f, .22f, pore.centre) : 0.f;
        // Moss sits in the cracks of the damp side, lichen on the plates in rosettes with a pale rim.
        const float damp = smooth(.50f, .78f, cloud * .62f + noise(u * 24, v * 24, 24, seed ^ 9) * .34f + crack * rough * .07f);
        const float tuft = .6f * noise(u * 90, v * 90, 90, seed ^ 10) + .4f * noise(u * 240, v * 240, 240, seed ^ 20), moss = damp * smooth(.25f, .55f, tuft + damp * .4f);
        const auto rosette = cell(u * 6, v * 6, 6, seed ^ 11); const float disc = .30f * rosette.id + .16f * (noise(u * 60, v * 60, 60, seed ^ 12) - .5f);
        const float lichen = rosette.id > .55f ? (1 - smooth(disc - .05f, disc, rosette.centre)) * (.55f + .45f * smooth(disc * .4f, disc, rosette.centre)) * (1 - moss) * (1 - crack * rough) : 0.f;
        const float mm = rough * (-6.f * crack * crack - .55f * split * flake.id * (1 - crack)) + (.35f * rough + .10f) * fibre * (1 - crack) + .10f * grain - (1 - rough) * .35f * lenticel + moss * (1.6f + 1.8f * tuft) + .18f * lichen;
        const float shade = .54f + rough * (-.34f * crack - .10f * split * flake.id) + .24f * fibre * (1 - crack * rough) + .10f * grain - (1 - rough) * .22f * lenticel + .10f * (plate.id - .5f) + .10f * lichen;
        h[size_t(y) * n + x] = mm; put(out.colour, (size_t(y) * n + x) * 4, shade, moss, lichen);
    }
    macro_detail::relief(out.normal, h, n, 200, .8f);
}

} // namespace aiverse::terraweave
