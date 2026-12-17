#pragma once
// Shared deterministic procedural PBR texture synthesis, mesh normal/tangent helpers,
// borrowed-texture image cloning, and dedicated-pool model upload utilities for Schism.

#include "engine/render/Model.h"
#include "engine/render/Renderer3D.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace aiverse::demo::anatomy_fps {

struct ProceduralPbrUtil final {
    static constexpr float kPi = 3.14159265359f;
    static constexpr float kTwoPi = 6.28318530718f;

    static uint32_t hash2(int x, int y, uint32_t seed) noexcept {
        uint32_t h = static_cast<uint32_t>(x) * 374761393u +
                     static_cast<uint32_t>(y) * 668265263u +
                     seed * 1442695041u;
        h = (h ^ (h >> 13)) * 1274126177u;
        return h ^ (h >> 16);
    }

    static float valueNoise2(float x, float y, int period, uint32_t seed) noexcept {
        const float xf = std::floor(x);
        const float yf = std::floor(y);
        const float fx = x - xf;
        const float fy = y - yf;
        const float ux = fx * fx * (3.0f - 2.0f * fx);
        const float uy = fy * fy * (3.0f - 2.0f * fy);
        auto wrap = [period](int v) noexcept -> int {
            const int r = v % period;
            return r < 0 ? r + period : r;
        };
        const int ix0 = wrap(static_cast<int>(xf));
        const int iy0 = wrap(static_cast<int>(yf));
        const int ix1 = wrap(ix0 + 1);
        const int iy1 = wrap(iy0 + 1);
        auto sample = [seed](int sx, int sy) noexcept -> float {
            return static_cast<float>(hash2(sx, sy, seed) & 0xFFFFu) / 65535.0f;
        };
        const float a = sample(ix0, iy0);
        const float b = sample(ix1, iy0);
        const float c = sample(ix0, iy1);
        const float d = sample(ix1, iy1);
        return (a + (b - a) * ux) + ((c + (d - c) * ux) - (a + (b - a) * ux)) * uy;
    }

    static float fbmTile(float u, float v, int baseFreq, uint32_t seed) noexcept {
        float sum = 0.0f;
        float amp = 0.55f;
        float norm = 0.0f;
        int freq = baseFreq;
        for (int oct = 0; oct < 4; ++oct) {
            sum += amp * valueNoise2(u * static_cast<float>(freq),
                                     v * static_cast<float>(freq),
                                     freq,
                                     seed + static_cast<uint32_t>(oct) * 97u);
            norm += amp;
            amp *= 0.5f;
            freq *= 2;
        }
        return sum / std::max(1e-4f, norm);
    }

    static float organicNoise3(render::float3 p, uint32_t seed) noexcept {
        const float s0 = static_cast<float>(seed % 97u) * 0.37f;
        const float a = std::sin(p.x * 3.4f + s0) * std::cos(p.y * 2.9f - s0 * 0.7f) +
                        std::sin(p.z * 3.8f + p.x * 1.9f + s0 * 1.3f);
        const float b = std::sin(p.x * 7.1f - p.z * 5.6f + s0 * 2.1f) *
                        std::cos(p.y * 6.4f + p.x * 2.8f);
        const float c = std::cos(p.y * 11.3f + p.z * 9.2f - s0);
        return 0.52f * a + 0.32f * b + 0.16f * c;
    }

    static render::Image buildNormalFromHeight(const std::string& name,
                                               const std::vector<float>& h,
                                               int size,
                                               float strength,
                                               bool repeat = true) {
        render::Image img;
        img.name = name;
        img.width = size;
        img.height = size;
        img.repeat = repeat;
        img.rgba.resize(static_cast<std::size_t>(size) * static_cast<std::size_t>(size) * 4u);
        auto sample = [&](int x, int y) noexcept -> float {
            const int wx = repeat ? ((x % size + size) % size) : std::clamp(x, 0, size - 1);
            const int wy = repeat ? ((y % size + size) % size) : std::clamp(y, 0, size - 1);
            return h[static_cast<std::size_t>(wy) * static_cast<std::size_t>(size) +
                     static_cast<std::size_t>(wx)];
        };
        for (int y = 0; y < size; ++y) {
            for (int x = 0; x < size; ++x) {
                const float dx = (sample(x + 1, y) - sample(x - 1, y)) * strength;
                const float dy = (sample(x, y + 1) - sample(x, y - 1)) * strength;
                const render::float3 n = render::normalize({-dx, -dy, 1.0f});
                const std::size_t idx =
                    (static_cast<std::size_t>(y) * static_cast<std::size_t>(size) +
                     static_cast<std::size_t>(x)) * 4u;
                img.rgba[idx + 0] = static_cast<uint8_t>(std::clamp((n.x * 0.5f + 0.5f) * 255.0f, 0.0f, 255.0f));
                img.rgba[idx + 1] = static_cast<uint8_t>(std::clamp((n.y * 0.5f + 0.5f) * 255.0f, 0.0f, 255.0f));
                img.rgba[idx + 2] = static_cast<uint8_t>(std::clamp((n.z * 0.5f + 0.5f) * 255.0f, 0.0f, 255.0f));
                img.rgba[idx + 3] = 255u;
            }
        }
        return img;
    }

    static render::Image makeBorrowedImage(const render::Image& owner) {
        render::Image borrowed;
        borrowed.name = owner.name;
        borrowed.width = owner.width;
        borrowed.height = owner.height;
        borrowed.repeat = owner.repeat;
        borrowed.nearest = owner.nearest;
        borrowed.tex = owner.tex;
        borrowed.borrowedTexture = true;
        return borrowed;
    }

    static void recomputeSmoothNormalsAndTangents(render::Model& model,
                                                  uint32_t firstVertex,
                                                  uint32_t vertexCount,
                                                  uint32_t firstIndex,
                                                  uint32_t indexCount) {
        using namespace render;
        for (uint32_t v = firstVertex; v < firstVertex + vertexCount; ++v) {
            model.vertices[v].nrm = {0.0f, 0.0f, 0.0f};
        }
        for (uint32_t i = firstIndex; i + 2 < firstIndex + indexCount; i += 3) {
            const uint32_t i0 = model.indices[i + 0];
            const uint32_t i1 = model.indices[i + 1];
            const uint32_t i2 = model.indices[i + 2];
            const float3 p0 = model.vertices[i0].pos;
            const float3 p1 = model.vertices[i1].pos;
            const float3 p2 = model.vertices[i2].pos;
            const float3 fn = cross(p1 - p0, p2 - p0);
            model.vertices[i0].nrm += fn;
            model.vertices[i1].nrm += fn;
            model.vertices[i2].nrm += fn;
        }
        for (uint32_t v = firstVertex; v < firstVertex + vertexCount; ++v) {
            float3 n = model.vertices[v].nrm;
            const float len = length(n);
            n = (len > 1e-5f) ? (n * (1.0f / len)) : float3{0.0f, 1.0f, 0.0f};
            model.vertices[v].nrm = n;
            const float3 upRef = std::abs(n.y) < 0.9f ? float3{0.0f, 1.0f, 0.0f} : float3{1.0f, 0.0f, 0.0f};
            const float3 t = normalize(cross(upRef, n));
            model.vertices[v].tangent = {t.x, t.y, t.z, 1.0f};
        }
    }

    static void appendBoxPrimitive(render::Model& model,
                                   std::size_t meshIdx,
                                   int materialIndex,
                                   render::float3 center,
                                   render::float3 size,
                                   float uvTile = 1.0f,
                                   uint32_t color = 0xffffffffu) {
        using namespace render;
        const float hx = size.x * 0.5f;
        const float hy = size.y * 0.5f;
        const float hz = size.z * 0.5f;
        const uint32_t firstVertex = static_cast<uint32_t>(model.vertices.size());
        const uint32_t firstIndex = static_cast<uint32_t>(model.indices.size());

        auto addFace = [&](float3 a, float3 b, float3 c, float3 d, float3 n, float3 tan, float uS, float vS) {
            const uint32_t base = static_cast<uint32_t>(model.vertices.size());
            const float3 pts[4] = {a, b, c, d};
            const float2 uvs[4] = {{0.0f, 0.0f}, {uS, 0.0f}, {uS, vS}, {0.0f, vS}};
            for (int i = 0; i < 4; ++i) {
                ModelVertex mv;
                mv.pos = center + pts[i];
                mv.nrm = n;
                mv.uv = uvs[i];
                mv.tangent = {tan.x, tan.y, tan.z, 1.0f};
                mv.color = color;
                model.vertices.push_back(mv);
            }
            model.indices.push_back(base + 0); model.indices.push_back(base + 1); model.indices.push_back(base + 2);
            model.indices.push_back(base + 0); model.indices.push_back(base + 2); model.indices.push_back(base + 3);
        };

        addFace({-hx,  hy, -hz}, {-hx,  hy,  hz}, { hx,  hy,  hz}, { hx,  hy, -hz}, {0,  1, 0}, {1, 0, 0}, size.x * uvTile, size.z * uvTile);
        addFace({-hx, -hy,  hz}, {-hx, -hy, -hz}, { hx, -hy, -hz}, { hx, -hy,  hz}, {0, -1, 0}, {1, 0, 0}, size.x * uvTile, size.z * uvTile);
        addFace({-hx, -hy,  hz}, { hx, -hy,  hz}, { hx,  hy,  hz}, {-hx,  hy,  hz}, {0,  0, 1}, {1, 0, 0}, size.x * uvTile, size.y * uvTile);
        addFace({ hx, -hy, -hz}, {-hx, -hy, -hz}, {-hx,  hy, -hz}, { hx,  hy, -hz}, {0,  0, -1}, {-1, 0, 0}, size.x * uvTile, size.y * uvTile);
        addFace({ hx, -hy,  hz}, { hx, -hy, -hz}, { hx,  hy, -hz}, { hx,  hy,  hz}, {1,  0, 0}, {0, 0, -1}, size.z * uvTile, size.y * uvTile);
        addFace({-hx, -hy, -hz}, {-hx, -hy,  hz}, {-hx,  hy,  hz}, {-hx,  hy, -hz}, {-1, 0, 0}, {0, 0, 1}, size.z * uvTile, size.y * uvTile);

        Primitive prim;
        prim.material = materialIndex;
        prim.firstVertex = firstVertex;
        prim.vertexCount = static_cast<uint32_t>(model.vertices.size()) - firstVertex;
        prim.firstIndex = firstIndex;
        prim.indexCount = static_cast<uint32_t>(model.indices.size()) - firstIndex;
        model.meshes[meshIdx].primitives.push_back(prim);
    }

    static void appendTaperedCylinder(render::Model& model,
                                      std::size_t meshIdx,
                                      int materialIndex,
                                      render::float3 p0,
                                      render::float3 p1,
                                      float r0,
                                      float r1,
                                      int segs = 10,
                                      bool caps = true,
                                      uint32_t color = 0xffffffffu) {
        using namespace render;
        const float3 delta = p1 - p0;
        const float len = length(delta);
        if (len < 1e-5f) return;
        const float3 axis = delta * (1.0f / len);
        const float3 upRef = std::abs(axis.y) < 0.9f ? float3{0.0f, 1.0f, 0.0f} : float3{1.0f, 0.0f, 0.0f};
        const float3 uAxis = normalize(cross(upRef, axis));
        const float3 vAxis = cross(axis, uAxis);

        const uint32_t firstVertex = static_cast<uint32_t>(model.vertices.size());
        const uint32_t firstIndex = static_cast<uint32_t>(model.indices.size());

        for (int ring = 0; ring <= 1; ++ring) {
            const float t = static_cast<float>(ring);
            const float rad = (ring == 0) ? r0 : r1;
            const float3 c = (ring == 0) ? p0 : p1;
            for (int s = 0; s <= segs; ++s) {
                const float uf = static_cast<float>(s) / static_cast<float>(segs);
                const float ang = uf * kTwoPi;
                const float3 radial = uAxis * std::cos(ang) + vAxis * std::sin(ang);
                ModelVertex mv;
                mv.pos = c + radial * rad;
                mv.nrm = normalize(radial);
                mv.uv = {uf, t};
                mv.color = color;
                model.vertices.push_back(mv);
            }
        }
        const int stride = segs + 1;
        for (int s = 0; s < segs; ++s) {
            const uint32_t a = firstVertex + static_cast<uint32_t>(s);
            const uint32_t b = a + static_cast<uint32_t>(stride);
            const uint32_t c = b + 1u;
            const uint32_t d = a + 1u;
            model.indices.push_back(a); model.indices.push_back(b); model.indices.push_back(d);
            model.indices.push_back(d); model.indices.push_back(b); model.indices.push_back(c);
        }
        if (caps) {
            auto addCap = [&](float3 center, float rad, float3 capN, bool flip) {
                const uint32_t cIdx = static_cast<uint32_t>(model.vertices.size());
                ModelVertex cv;
                cv.pos = center; cv.nrm = capN; cv.uv = {0.5f, 0.5f}; cv.color = color;
                cv.tangent = {uAxis.x, uAxis.y, uAxis.z, 1.0f};
                model.vertices.push_back(cv);
                for (int s = 0; s <= segs; ++s) {
                    const float ang = (static_cast<float>(s) / static_cast<float>(segs)) * kTwoPi;
                    const float3 radial = uAxis * std::cos(ang) + vAxis * std::sin(ang);
                    ModelVertex rv;
                    rv.pos = center + radial * rad;
                    rv.nrm = capN;
                    rv.uv = {0.5f + std::cos(ang) * 0.5f, 0.5f + std::sin(ang) * 0.5f};
                    rv.tangent = {uAxis.x, uAxis.y, uAxis.z, 1.0f};
                    rv.color = color;
                    model.vertices.push_back(rv);
                }
                for (int s = 0; s < segs; ++s) {
                    const uint32_t r0Idx = cIdx + 1u + static_cast<uint32_t>(s);
                    const uint32_t r1Idx = r0Idx + 1u;
                    if (flip) {
                        model.indices.push_back(cIdx); model.indices.push_back(r1Idx); model.indices.push_back(r0Idx);
                    } else {
                        model.indices.push_back(cIdx); model.indices.push_back(r0Idx); model.indices.push_back(r1Idx);
                    }
                }
            };
            addCap(p0, r0, axis * -1.0f, true);
            addCap(p1, r1, axis, false);
        }

        const uint32_t vCount = static_cast<uint32_t>(model.vertices.size()) - firstVertex;
        const uint32_t iCount = static_cast<uint32_t>(model.indices.size()) - firstIndex;
        recomputeSmoothNormalsAndTangents(model, firstVertex, vCount, firstIndex, iCount);

        Primitive prim;
        prim.material = materialIndex;
        prim.firstVertex = firstVertex;
        prim.vertexCount = vCount;
        prim.firstIndex = firstIndex;
        prim.indexCount = iCount;
        model.meshes[meshIdx].primitives.push_back(prim);
    }

    static void configureDynamicModelBatching(render::Model& model) noexcept {
        model.batching.autoLod = false;
        model.batching.mergeRigid = false;
        model.batching.geometryPoolPolicy = render::Model::Batching::GeometryPoolPolicy::Dedicated;
        model.batching.allowGeometryPool = false;
    }

    static std::unique_ptr<render::Model> finalizeSingleNodeModel(gfx::Device& device,
                                                                  std::unique_ptr<render::Model> model) {
        if (!model) return nullptr;
        configureDynamicModelBatching(*model);
        render::Node root;
        root.name = model->path;
        root.mesh = 0;
        model->nodes.push_back(root);
        model->finalize();
        if (!render::uploadModel(device, *model)) {
            return nullptr;
        }
        return model;
    }
};

} // namespace aiverse::demo::anatomy_fps
