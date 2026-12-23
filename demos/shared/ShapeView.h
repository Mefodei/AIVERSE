// Draws the solids of Shapes.h with Renderer3D, and the paved place on open ground where the small demos stand.
#pragma once
#include "demos/shared/Shapes.h"
#include "demos/shared/Stage.h"
#include <map>
#include <tuple>

namespace aiverse::demo {
class ShapeView {
public:
    void init(gfx::Device& dev, float plaza) {
        device_ = &dev;
        render::MeshBuilder b;
        const auto noise = [](int i, int j) { return float(terraweave::detail::mix64(uint64_t(i + 500) * 1009 + uint64_t(j + 500)) % 1000) * .001f; };
        b.color(render::rgbaf({.20f, .19f, .175f, 1})).cylinder({0, -.30f, 0}, plaza + .25f, .28f, 96); // bed and joints
        const int n = int(plaza) + 1; // slabs of one metre
        for (int z = -n; z < n; ++z) for (int x = -n; x < n; ++x) {
            const float cx = float(x) + .5f, cz = float(z) + .5f;
            if (std::hypot(std::abs(cx) + .5f, std::abs(cz) + .5f) > plaza) continue;
            const float v = .34f + .08f * noise(x, z), warm = .015f * noise(z, x);
            b.color(render::rgbaf({v + warm, v, v - .02f, 1})).box({cx, -.04f, cz}, {.97f, .08f + .012f * noise(x + 7, z), .97f});
        }
        plaza_ = b.upload(dev);
        render::MeshBuilder cube, rod, cone, ball, crystal, wedge;
        cube.box({0, 0, 0}, {1, 1, 1}); rod.cylinder({0, 0, 0}, 1, 1, 28); cone.cone({0, 0, 0}, 1, 1, 28); ball.sphere({0, 0, 0}, 1, 18, 28);
        crystal.cylinder({0, 0, 0}, .02f, .38f, 6, false, 1); crystal.cylinder({0, .38f, 0}, 1, .62f, 6, false, .02f);
        const float3 a{0, 0, 0}, u{1, 0, 0}, v{0, 0, 1}, down{0, -1, 0};
        const auto face = [&](float3 p, float3 q, float3 r) { // both sides: the plate may be mirrored
            const float3 normal = render::normalize(render::cross(q - p, r - p));
            for (float side : {1.f, -1.f}) {
                const uint32_t i = wedge.addVertex(p, normal * side, ~0u), j = wedge.addVertex(q, normal * side, ~0u), k = wedge.addVertex(r, normal * side, ~0u);
                side > 0 ? wedge.addTriangle(i, j, k) : wedge.addTriangle(i, k, j);
            }
        };
        face(a, v, u); face(a + down, u + down, v + down);
        const float3 corner[]{a, u, v};
        for (int i = 0; i < 3; ++i) { const float3 p = corner[i], q = corner[(i + 1) % 3]; face(p, q, q + down); face(p, q + down, p + down); }
        for (auto [solid, mesh] : {std::pair{Solid::Box, &cube}, {Solid::Cylinder, &rod}, {Solid::Cone, &cone}, {Solid::Ball, &ball}, {Solid::Crystal, &crystal}, {Solid::Wedge, &wedge}})
            meshes_[{solid, 0, 0, 0, 0}] = mesh->upload(dev);
    }
    void draw(render::Renderer3D& r, const Shapes& shapes, bool plaza = true) {
        if (plaza) r.drawMesh(plaza_, {}, {1, 1, 1, 1}, render::kDrawNoCastShadow, .12f);
        for (const bool glass : {false, true}) for (const auto& p : shapes.pieces) {
            if (glass != (p.paint.alpha < 1)) continue;
            // Display colour to light. The filmic curve deepens colours, so they enter lifted and a little greyer.
            const auto light = [&](int shift) { return std::pow(float(p.paint.rgb >> shift & 255) / 255, 1.55f); };
            const float grey = .3f * light(16) + .55f * light(8) + .15f * light(0);
            const auto c = [&](int shift) { return light(shift) * .78f + grey * .22f; };
            r.drawMesh(mesh(p), p.world, {c(16), c(8), c(0), p.paint.alpha}, glass ? render::kDrawNoCastShadow : 0, p.paint.gloss, p.paint.glow);
        }
    }

private:
    using Key = std::tuple<Solid, int, int, int, int>;
    const render::Mesh& mesh(const Piece& p) {
        const auto q = [](float v) { return int(std::lround(v * 1000)); };
        Key key{p.solid, 0, 0, 0, 0};
        if (p.solid == Solid::Rounded) key = {p.solid, q(p.size.x), q(p.size.y), q(p.size.z), q(p.detail)};
        else if (p.solid == Solid::Ring) key = {p.solid, q(p.detail), 0, 0, 0};
        const auto found = meshes_.find(key);
        if (found != meshes_.end()) return found->second;
        require(meshes_.size() < 600, "A solid of changing size needs Shapes::bar");
        return meshes_[key] = p.solid == Solid::Ring ? torus(p.detail) : rounded(p.size, p.detail);
    }
    render::Mesh torus(float tube) {
        render::MeshBuilder b;
        constexpr int n = 56, k = 12;
        for (int i = 0; i <= n; ++i) for (int j = 0; j <= k; ++j) {
            const float a = float(i) / n * 2 * kPi, t = float(j) / k * 2 * kPi;
            const float3 normal{std::cos(a) * std::cos(t), std::sin(t), std::sin(a) * std::cos(t)};
            b.addVertex(float3{std::cos(a), 0, std::sin(a)} + normal * tube, normal, ~0u);
        }
        grid(b, n, k);
        return b.upload(*device_);
    }
    // Vertices of a sphere moved to the eight corners of the box: flat sides, round edges.
    render::Mesh rounded(float3 size, float r) {
        render::MeshBuilder b;
        constexpr int k = 3, columns = 4 * (k + 1);
        for (int i = 0; i <= columns; ++i) for (int j = 0; j < 2 * (k + 1); ++j) {
            const int quarter = i / (k + 1) % 4;
            const float a = (float(quarter) + float(i % (k + 1)) / k) * kPi / 2, t = float(j <= k ? j : j - 1) * kPi / (2 * k);
            const float3 normal{std::cos(a) * std::sin(t), std::cos(t), std::sin(a) * std::sin(t)};
            const float3 side{quarter == 0 || quarter == 3 ? 1.f : -1.f, j <= k ? 1.f : -1.f, quarter < 2 ? 1.f : -1.f};
            b.addVertex(float3{side.x * (size.x / 2 - r), side.y * (size.y / 2 - r), side.z * (size.z / 2 - r)} + normal * r, normal, ~0u);
        }
        grid(b, columns, 2 * (k + 1) - 1, true);
        for (float y : {1.f, -1.f}) {
            uint32_t v[4]; int n = 0;
            for (auto [x, z] : {std::pair{1.f, 1.f}, {-1.f, 1.f}, {-1.f, -1.f}, {1.f, -1.f}}) v[n++] = b.addVertex({x * (size.x / 2 - r), y * size.y / 2, z * (size.z / 2 - r)}, {0, y, 0}, ~0u);
            if (y > 0) { b.addTriangle(v[0], v[2], v[1]); b.addTriangle(v[0], v[3], v[2]); }
            else { b.addTriangle(v[0], v[1], v[2]); b.addTriangle(v[0], v[2], v[3]); }
        }
        return b.upload(*device_);
    }
    static void grid(render::MeshBuilder& b, int n, int k, bool turned = false) {
        for (int i = 0; i < n; ++i) for (int j = 0; j < k; ++j) {
            const auto a = uint32_t(i * (k + 1) + j), c = a + uint32_t(k) + 1;
            if (turned) { b.addTriangle(a, c, a + 1); b.addTriangle(a + 1, c, c + 1); }
            else { b.addTriangle(a, a + 1, c); b.addTriangle(a + 1, c + 1, c); }
        }
    }
    gfx::Device* device_ = nullptr;
    render::Mesh plaza_;
    std::map<Key, render::Mesh> meshes_;
};
} // namespace aiverse::demo
