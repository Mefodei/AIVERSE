// TerraWeave far plants: a grown tree photographed from a dome of directions, on the CPU.
// The pictures come from the near mesh and its sprig atlas, so the far tree has the same height, outline and
// brightness. Frames sit on the vertices of a hemi-octahedral grid; a viewer blends the three around its own
// direction (docs/terrain/terra-plants.md has the shader). Presentation only.
#pragma once
#include "engine/world/TerraWeaveSprigAtlas.h"

namespace aiverse::terraweave {

struct PlantImpostor {
    int frames = 8;              // on each side
    float centreY = 0, radius = 0; // cm, sphere the frames show
    // colour: r brightness, g wood, b light in the crown, a opacity. normal: axes of the plant.
    // surface: r depth towards the viewer (.5 centre, +-radius), g transmission, b roughness.
    SprigAtlas pictures;
    // Straight from above, for ground that stands in for a whole forest.
    float topBrightness = 0, topLight = 0, topCover = 0, topHeight = 0; // cover: share of the crown's circle; height: mean, 0..1
    float crownRadius = 0, height = 0;
};

// Frame i,j of n -> direction from the plant to the viewer, y up, horizon at the rim of the grid.
inline SprigVec impostorDirection(int i, int j, int n) {
    const float x = float(i) / float(n - 1) * 2 - 1, z = float(j) / float(n - 1) * 2 - 1, a = (x + z) * .5f, b = (x - z) * .5f;
    return arbor_detail::normalize({a, 1 - std::abs(a) - std::abs(b), b});
}
inline void impostorAxes(SprigVec d, SprigVec& right, SprigVec& up) {
    right = std::abs(d.y) > .999f ? SprigVec{1, 0, 0} : arbor_detail::normalize(arbor_detail::cross({0, 1, 0}, d));
    up = arbor_detail::cross(d, right);
}

// barkBrightness: mean of the bark picture relative to the scale of the sprig atlas.
inline PlantImpostor bakePlantImpostor(const ArborMesh& mesh, const SprigAtlas& sprigs, int size, int frames = 8, float barkBrightness = .5f, float cutoff = .4f, int samples = 4, int firstRow = 0, int lastRow = 1 << 30) {
    using namespace sprig_detail;
    if (mesh.indices.empty() || frames < 2 || frames > 16 || size < frames * 16 || size > 8192 || size % frames || samples < 1 || samples > 8) throw std::invalid_argument("TerraWeave plant impostor");
    PlantImpostor out{frames, 0, 0, SprigAtlas(size)};
    float top = 0;
    for (const auto& v : mesh.vertices) { top = std::max(top, v.y); out.crownRadius = std::max(out.crownRadius, std::sqrt(v.x * v.x + v.z * v.z)); }
    out.height = top; out.centreY = top * .5f;
    for (const auto& v : mesh.vertices) out.radius = std::max(out.radius, std::sqrt(v.x * v.x + v.z * v.z + (v.y - out.centreY) * (v.y - out.centreY)));
    out.radius *= 1.03f;
    const int cell = size / frames, W = cell * samples;
    const float px = float(W) * .5f / out.radius;
    struct Sample { float z = -1e9f; uint32_t tri = 0; float b = 0, c = 0; };
    std::vector<Sample> buffer(size_t(W) * W);
    std::vector<V3> flatPoint(mesh.vertices.size());
    const auto texel = [&](const ArborVertex& a, const ArborVertex& b, const ArborVertex& c, const Sample& s) {
        const float wa = 1 - s.b - s.c, u = a.u * wa + b.u * s.b + c.u * s.c, v = a.v * wa + b.v * s.b + c.v * s.c;
        const int x = std::clamp(int(u * float(sprigs.size)), 0, sprigs.size - 1), y = std::clamp(int(v * float(sprigs.size)), 0, sprigs.size - 1);
        return (size_t(y) * sprigs.size + x) * 4;
    };
    const auto shoot = [&](V3 d, auto&& each) {
        V3 right, up; impostorAxes(d, right, up);
        std::fill(buffer.begin(), buffer.end(), Sample{});
        for (size_t i = 0; i < mesh.vertices.size(); ++i) {
            const auto& v = mesh.vertices[i]; const V3 p{v.x, v.y - out.centreY, v.z};
            flatPoint[i] = {dot(p, right) * px + float(W) * .5f, float(W) * .5f - dot(p, up) * px, dot(p, d)};
        }
        for (size_t i = 0; i < mesh.indices.size(); i += 3) {
            const V3 p0 = flatPoint[mesh.indices[i]], p1 = flatPoint[mesh.indices[i + 1]], p2 = flatPoint[mesh.indices[i + 2]];
            const float area = (p1.x - p0.x) * (p2.y - p0.y) - (p1.y - p0.y) * (p2.x - p0.x);
            if (std::abs(area) < 1e-6f) continue;
            const auto& a = mesh.vertices[mesh.indices[i]]; const auto& b = mesh.vertices[mesh.indices[i + 1]]; const auto& c = mesh.vertices[mesh.indices[i + 2]];
            const int x0 = std::max(0, int(std::floor(std::min({p0.x, p1.x, p2.x})))), x1 = std::min(W - 1, int(std::ceil(std::max({p0.x, p1.x, p2.x}))));
            const int y0 = std::max(0, int(std::floor(std::min({p0.y, p1.y, p2.y})))), y1 = std::min(W - 1, int(std::ceil(std::max({p0.y, p1.y, p2.y}))));
            for (int y = y0; y <= y1; ++y) for (int x = x0; x <= x1; ++x) {
                const float fx = float(x) + .5f - p0.x, fy = float(y) + .5f - p0.y;
                const Sample s{0, uint32_t(i), (fx * (p2.y - p0.y) - fy * (p2.x - p0.x)) / area, ((p1.x - p0.x) * fy - (p1.y - p0.y) * fx) / area};
                if (s.b < 0 || s.c < 0 || s.b + s.c > 1) continue;
                const float z = p0.z + (p1.z - p0.z) * s.b + (p2.z - p0.z) * s.c;
                auto& to = buffer[size_t(y) * W + x];
                if (z <= to.z || (a.material && float(sprigs.colour[texel(a, b, c, s) + 3]) < cutoff * 255)) continue;
                to = s; to.z = z;
            }
        }
        for (int y = 0; y < cell; ++y) for (int x = 0; x < cell; ++x) {
            float n = 0, shade = 0, wood = 0, light = 0, depth = 0, trans = 0, rough = 0, high = 0; V3 nor{};
            for (int q = 0; q < samples * samples; ++q) {
                const auto& s = buffer[size_t(y * samples + q / samples) * W + x * samples + q % samples];
                if (s.z < -1e8f) continue;
                const auto& a = mesh.vertices[mesh.indices[s.tri]]; const auto& b = mesh.vertices[mesh.indices[s.tri + 1]]; const auto& c = mesh.vertices[mesh.indices[s.tri + 2]];
                const float wa = 1 - s.b - s.c;
                V3 m = normalize(V3{a.nx, a.ny, a.nz} * wa + V3{b.nx, b.ny, b.nz} * s.b + V3{c.nx, c.ny, c.nz} * s.c);
                if (a.material && dot(m, d) < 0) m = m * -1.f; // a card shows both sides
                if (a.material) { const size_t t = texel(a, b, c, s); const float w = sprigs.surface[t + 2] / 255.f; shade += sprigs.colour[t] / 255.f; wood += w; trans += sprigs.surface[t] / 255.f; rough += sprigs.surface[t + 1] / 255.f; }
                else { shade += barkBrightness; wood += 1; rough += .9f; }
                n += 1; nor = nor + m; depth += s.z; high += a.y * wa + b.y * s.b + c.y * s.c;
                light += (float(a.color & 255) * wa + float(b.color & 255) * s.b + float(c.color & 255) * s.c) / 255.f;
            }
            each(x, y, n, shade, wood, light, nor, depth, trans, rough, high);
        }
    };
    const auto put = [](std::vector<uint8_t>& to, size_t at, float a, float b, float c, float d) { for (float v : {a, b, c, d}) to[at++] = uint8_t(std::clamp(v * 255.f + .5f, 0.f, 255.f)); };
    for (int j = firstRow; j < std::min(frames, lastRow); ++j) for (int i = 0; i < frames; ++i)
        shoot(impostorDirection(i, j, frames), [&](int x, int y, float n, float shade, float wood, float light, V3 nor, float depth, float trans, float rough, float) {
            const size_t at = (size_t(j * cell + y) * size + i * cell + x) * 4;
            // A clear rim keeps neighbours apart in the first mip levels.
            if (n < .5f || x < 2 || y < 2 || x > cell - 3 || y > cell - 3) { put(out.pictures.normal, at, .5f, 1, .5f, 1); put(out.pictures.surface, at, .5f, 0, .8f, 1); return; }
            const float f = 1 / n; nor = normalize(nor);
            put(out.pictures.colour, at, shade * f, wood * f, light * f, n / float(samples * samples));
            put(out.pictures.normal, at, nor.x * .5f + .5f, nor.y * .5f + .5f, nor.z * .5f + .5f, 1);
            put(out.pictures.surface, at, depth * f / out.radius * .5f + .5f, trans * f, rough * f, 1);
        });
    float cover = 0, inside = 0, shades = 0, lights = 0, heights = 0;
    shoot({0, 1, 0}, [&](int x, int y, float n, float shade, float, float light, V3, float, float, float, float high) {
        const float dx = (float(x) + .5f - float(cell) * .5f) / (float(W) / float(samples) * .5f) * out.radius, dy = (float(y) + .5f - float(cell) * .5f) / (float(cell) * .5f) * out.radius;
        if (dx * dx + dy * dy < out.crownRadius * out.crownRadius) inside += float(samples * samples);
        cover += n; shades += shade; lights += light; heights += high;
    });
    out.topCover = cover / std::max(1.f, inside); out.topBrightness = shades / std::max(1.f, cover); out.topLight = lights / std::max(1.f, cover); out.topHeight = heights / std::max(1.f, cover) / out.height;
    return out;
}

} // namespace aiverse::terraweave
