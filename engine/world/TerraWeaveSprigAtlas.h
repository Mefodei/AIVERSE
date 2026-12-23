// TerraWeave sprig atlas: pictures of the real sprig geometry for leaf cards.
// Orthographic, unlit: brightness without hue, opacity, normal, transmission, roughness and where wood is.
// CPU only, no image files needed: every leaf comes from leafSurface().
#pragma once
#include "engine/world/TerraWeaveLeafSprig.h"
#include <stdexcept>

namespace aiverse::terraweave {

struct SprigAtlas {
    int size = 0;
    // Row 0 at the top. colour: rgb brightness (display), a opacity. normal: x right, y up, z to the viewer.
    // surface: r transmission, g roughness, b wood, a dry tissue.
    std::vector<uint8_t> colour, normal, surface;
    explicit SprigAtlas(int n) : size(n), colour(size_t(n) * n * 4), normal(size_t(n) * n * 4), surface(size_t(n) * n * 4) {}
};
struct SprigCell { int x = 0, y = 0, width = 0, height = 0; }; // pixels

inline void paintSprig(SprigAtlas& atlas, const LeafSprig& sprig, SprigCell cell, float widthCm, int samples = 3) {
    using namespace sprig_detail;
    if (cell.width < 8 || cell.height < 8 || cell.x < 0 || cell.y < 0 || cell.x + cell.width > atlas.size || cell.y + cell.height > atlas.size || samples < 1 || samples > 8)
        throw std::invalid_argument("TerraWeave sprig atlas cell");
    const SprigMesh mesh = sprigMesh(sprig, sprig.form.kind == LeafKind::Needle ? 1 : 2);
    const int W = cell.width * samples, H = cell.height * samples;
    const float px = float(W) / widthCm;
    const float pad = 3.f * float(samples);
    struct Sample { float z = -1e9f; uint32_t tri = 0; float b = 0, c = 0; };
    std::vector<Sample> buffer(size_t(W) * H);
    for (size_t i = 0; i < mesh.indices.size(); i += 3) {
        V3 p[3];
        for (int k = 0; k < 3; ++k) { const V3 q = mesh.vertices[mesh.indices[i + k]].p; p[k] = {q.x * px + float(W) * .5f, float(H) - pad - q.y * px, q.z}; }
        const float area = (p[1].x - p[0].x) * (p[2].y - p[0].y) - (p[1].y - p[0].y) * (p[2].x - p[0].x);
        if (std::abs(area) < 1e-9f) continue;
        const int x0 = std::max(0, int(std::floor(std::min({p[0].x, p[1].x, p[2].x})))), x1 = std::min(W - 1, int(std::ceil(std::max({p[0].x, p[1].x, p[2].x}))));
        const int y0 = std::max(0, int(std::floor(std::min({p[0].y, p[1].y, p[2].y})))), y1 = std::min(H - 1, int(std::ceil(std::max({p[0].y, p[1].y, p[2].y}))));
        for (int y = y0; y <= y1; ++y) for (int x = x0; x <= x1; ++x) {
            const float fx = float(x) + .5f, fy = float(y) + .5f;
            const float b = ((fx - p[0].x) * (p[2].y - p[0].y) - (fy - p[0].y) * (p[2].x - p[0].x)) / area;
            const float c = ((p[1].x - p[0].x) * (fy - p[0].y) - (p[1].y - p[0].y) * (fx - p[0].x)) / area;
            if (b < 0 || c < 0 || b + c > 1) continue;
            const float z = p[0].z + (p[1].z - p[0].z) * b + (p[2].z - p[0].z) * c;
            auto& s = buffer[size_t(y) * W + x];
            if (z > s.z) s = {z, uint32_t(i), b, c};
        }
    }
    const bool compound = sprig.form.kind == LeafKind::Bipinnate;
    const LeafForm surface = sprigSkinForm(sprig.form);
    const auto put = [](std::vector<uint8_t>& to, size_t at, float a, float b, float c, float d) {
        for (float v : {a, b, c, d}) to[at++] = uint8_t(std::clamp(v * 255.f + .5f, 0.f, 255.f)); };
    for (int cy = 0; cy < cell.height; ++cy) for (int cx = 0; cx < cell.width; ++cx) {
        float n = 0, shade = 0, trans = 0, rough = 0, wood = 0, dry = 0; V3 nor{};
        for (int sy = 0; sy < samples; ++sy) for (int sx = 0; sx < samples; ++sx) {
            const auto& s = buffer[size_t(cy * samples + sy) * W + cx * samples + sx];
            if (s.z < -1e8f) continue;
            const auto& a = mesh.vertices[mesh.indices[s.tri]]; const auto& b = mesh.vertices[mesh.indices[s.tri + 1]]; const auto& c = mesh.vertices[mesh.indices[s.tri + 2]];
            const float wa = 1 - s.b - s.c, t = a.t * wa + b.t * s.b + c.t * s.c, x = a.x * wa + b.x * s.b + c.x * s.c;
            V3 q = normalize(a.n * wa + b.n * s.b + c.n * s.c);
            if (q.z < 0) q = q * -1.f;
            n += 1;
            if (a.kind != 1) {
                const float grain = leaf_detail::noise(x * 9, t * 60, 3) - .5f;
                shade += a.kind == 2 ? .86f : .46f + .16f * grain; rough += .8f; wood += 1;
            } else {
                const uint64_t seed = sprigSkinSeed(sprig, compound ? uint32_t(detail::mix64(sprig.blades[a.blade].seed ^ (s.tri / 24))) : sprig.blades[a.blade].skin);
                const LeafSample l = leafSurface(surface, t, x, seed);
                const float dt = .06f / (surface.lengthCm), dx = .06f / surface.widthCm; // .6 mm: what a card can show
                const float ht = (leafSurface(surface, std::min(1.f, t + dt), x, seed).heightMm - l.heightMm) / .6f, hx = (leafSurface(surface, t, x + dx, seed).heightMm - l.heightMm) / .6f;
                const V3 y = normalize(sprig.blades[a.blade].along), across = normalize(cross(y, q));
                q = normalize(q - (y * ht + across * hx) * .8f);
                if (q.z < .05f) q.z = .05f;
                shade += l.shade; trans += l.transmit; rough += l.roughness; dry += l.dry;
            }
            nor = nor + q;
        }
        const size_t at = (size_t(cell.y + cy) * atlas.size + cell.x + cx) * 4;
        if (n < .5f) { put(atlas.colour, at, 0, 0, 0, 0); put(atlas.normal, at, .5f, .5f, 1, 1); put(atlas.surface, at, 0, 0, 0, 0); continue; }
        const float f = 1 / n; nor = normalize(nor);
        put(atlas.colour, at, shade * f, shade * f, shade * f, n / float(samples * samples));
        put(atlas.normal, at, nor.x * .5f + .5f, nor.y * .5f + .5f, nor.z * .5f + .5f, 1);
        put(atlas.surface, at, trans * f, rough * f, wood * f, dry * f);
    }
}

// Colours under transparent pixels: pushed out from the leaves, so mip levels have no dark rims.
inline void bleedSprigAtlas(SprigAtlas& atlas) {
    struct Level { int n; std::vector<float> v; };
    std::vector<Level> levels;
    const auto source = [&](size_t i, int k) -> float { return k < 3 ? atlas.colour[i * 4 + k] : k < 6 ? atlas.normal[i * 4 + k - 3] : atlas.surface[i * 4 + k - 6]; };
    levels.push_back({atlas.size, std::vector<float>(size_t(atlas.size) * atlas.size * 11)});
    for (size_t i = 0; i < size_t(atlas.size) * atlas.size; ++i) {
        const float a = atlas.colour[i * 4 + 3] / 255.f;
        for (int k = 0; k < 10; ++k) levels[0].v[i * 11 + k] = source(i, k) * a;
        levels[0].v[i * 11 + 10] = a;
    }
    while (levels.back().n > 1) {
        const auto& up = levels.back(); Level next{(up.n + 1) / 2, {}}; next.v.assign(size_t(next.n) * next.n * 11, 0);
        for (int y = 0; y < up.n; ++y) for (int x = 0; x < up.n; ++x) for (int k = 0; k < 11; ++k) next.v[(size_t(y / 2) * next.n + x / 2) * 11 + k] += up.v[(size_t(y) * up.n + x) * 11 + k];
        levels.push_back(std::move(next));
    }
    for (int y = 0; y < atlas.size; ++y) for (int x = 0; x < atlas.size; ++x) {
        const size_t i = size_t(y) * atlas.size + x;
        if (atlas.colour[i * 4 + 3] > 250) continue;
        for (size_t l = 0; l < levels.size(); ++l) {
            const float* v = &levels[l].v[(size_t(y >> l) * levels[l].n + (x >> l)) * 11];
            if (v[10] < .02f) continue;
            for (int k = 0; k < 10; ++k) { const auto b = uint8_t(std::clamp(v[k] / v[10] + .5f, 0.f, 255.f)); (k < 3 ? atlas.colour[i * 4 + k] : k < 6 ? atlas.normal[i * 4 + k - 3] : atlas.surface[i * 4 + k - 6]) = b; }
            break;
        }
    }
}

} // namespace aiverse::terraweave
