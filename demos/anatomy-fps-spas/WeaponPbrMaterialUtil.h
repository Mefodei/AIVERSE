#pragma once
// Procedural PBR weapon textures/materials (brushed parkerized steel + stippled matte polymer),
// box/cylinder/sphere mesh builders, and PBR-corrected external GLB weapon loader.

#include "engine/render/Model.h"
#include "engine/render/Renderer3D.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <memory>
#include <string>
#include <vector>

namespace aiverse::demo::anatomy_fps {

struct ExternalWeaponOverride {
    std::unique_ptr<render::Model> model;
    render::mat4 normalizeXf = render::mat4::identity();
    render::float3 muzzleLocal{0.0f, 0.03f, -0.42f};
};

struct WeaponPbrMaterialUtil final {
    static constexpr float kPi = 3.14159265359f;
    static constexpr int kTexSize = 128;

    static uint32_t hash2(int x, int y, uint32_t seed) noexcept {
        uint32_t h = static_cast<uint32_t>(x) * 374761393u +
                     static_cast<uint32_t>(y) * 668265263u + seed * 1442695041u;
        h = (h ^ (h >> 13)) * 1274126177u;
        return h ^ (h >> 16);
    }

    static float noise2(float x, float y, uint32_t seed) noexcept {
        const int ix = static_cast<int>(std::floor(x));
        const int iy = static_cast<int>(std::floor(y));
        const float fx = x - float(ix), fy = y - float(iy);
        const float ux = fx * fx * (3.0f - 2.0f * fx), uy = fy * fy * (3.0f - 2.0f * fy);
        auto s = [&](int sx, int sy) { return float(hash2(sx, sy, seed) & 0xFFFFu) / 65535.0f; };
        const float a = s(ix, iy), b = s(ix + 1, iy), c = s(ix, iy + 1), d = s(ix + 1, iy + 1);
        return (a + (b - a) * ux) + ((c + (d - c) * ux) - (a + (b - a) * ux)) * uy;
    }

    static void bakeNormalMap(const std::vector<float>& height, float strength, render::Image& dst) {
        for (int y = 0; y < kTexSize; ++y) {
            const int ym = (y + kTexSize - 1) % kTexSize, yp = (y + 1) % kTexSize;
            for (int x = 0; x < kTexSize; ++x) {
                const int xm = (x + kTexSize - 1) % kTexSize, xp = (x + 1) % kTexSize;
                const float dx = (height[static_cast<std::size_t>(y * kTexSize + xp)] -
                                  height[static_cast<std::size_t>(y * kTexSize + xm)]) * strength;
                const float dy = (height[static_cast<std::size_t>(yp * kTexSize + x)] -
                                  height[static_cast<std::size_t>(ym * kTexSize + x)]) * strength;
                const render::float3 n = render::normalize({-dx, -dy, 1.0f});
                const std::size_t idx = static_cast<std::size_t>(y * kTexSize + x) * 4u;
                dst.rgba[idx + 0] = static_cast<uint8_t>(std::clamp((n.x * 0.5f + 0.5f) * 255.0f, 0.0f, 255.0f));
                dst.rgba[idx + 1] = static_cast<uint8_t>(std::clamp((n.y * 0.5f + 0.5f) * 255.0f, 0.0f, 255.0f));
                dst.rgba[idx + 2] = static_cast<uint8_t>(std::clamp((n.z * 0.5f + 0.5f) * 255.0f, 0.0f, 255.0f));
            }
        }
    }

    static void addWeaponTextureSet(render::Model& model) {
        auto makeImg = [](const char* name) {
            render::Image img;
            img.name = name;
            img.width = kTexSize;
            img.height = kTexSize;
            img.rgba.resize(static_cast<std::size_t>(kTexSize * kTexSize) * 4u, 255u);
            return img;
        };
        render::Image steelAlb = makeImg("armory.steel.albedo"), steelMr = makeImg("armory.steel.mr"), steelNrm = makeImg("armory.steel.nrm");
        render::Image polyAlb = makeImg("armory.poly.albedo"), polyMr = makeImg("armory.poly.mr"), polyNrm = makeImg("armory.poly.nrm");
        std::vector<float> steelH(static_cast<std::size_t>(kTexSize * kTexSize), 0.5f);
        std::vector<float> polyH(static_cast<std::size_t>(kTexSize * kTexSize), 0.5f);

        for (int y = 0; y < kTexSize; ++y) {
            for (int x = 0; x < kTexSize; ++x) {
                const std::size_t p = static_cast<std::size_t>(y * kTexSize + x), idx = p * 4u;
                const float brush = noise2(float(x) * 0.12f, float(y) * 0.65f, 301u);
                const float wear = noise2(float(x) * 0.08f, float(y) * 0.08f, 307u);
                const float micro = float(hash2(x, y, 311u) & 255u) / 255.0f;
                const float sVal = 0.78f + brush * 0.16f + wear * 0.10f + micro * 0.04f;
                steelH[p] = 0.5f + (brush - 0.5f) * 0.35f + (micro - 0.5f) * 0.12f;
                steelAlb.rgba[idx + 0] = static_cast<uint8_t>(std::clamp(sVal * 222.0f, 120.0f, 255.0f));
                steelAlb.rgba[idx + 1] = static_cast<uint8_t>(std::clamp(sVal * 228.0f, 125.0f, 255.0f));
                steelAlb.rgba[idx + 2] = static_cast<uint8_t>(std::clamp(sVal * 238.0f, 130.0f, 255.0f));
                steelMr.rgba[idx + 0] = 255u;
                steelMr.rgba[idx + 1] = static_cast<uint8_t>(std::clamp((0.32f + (1.0f - wear) * 0.18f) * 255.0f, 45.0f, 175.0f));
                steelMr.rgba[idx + 2] = static_cast<uint8_t>(std::clamp((0.82f + wear * 0.14f) * 255.0f, 170.0f, 250.0f));

                const float stipple = noise2(float(x) * 0.72f, float(y) * 0.72f, 401u);
                const float grime = noise2(float(x) * 0.10f, float(y) * 0.10f, 409u);
                const float pVal = 0.74f + stipple * 0.18f + grime * 0.10f;
                polyH[p] = stipple * 0.7f + grime * 0.3f;
                polyAlb.rgba[idx + 0] = static_cast<uint8_t>(std::clamp(pVal * 215.0f, 110.0f, 245.0f));
                polyAlb.rgba[idx + 1] = static_cast<uint8_t>(std::clamp(pVal * 218.0f, 112.0f, 248.0f));
                polyAlb.rgba[idx + 2] = static_cast<uint8_t>(std::clamp(pVal * 224.0f, 116.0f, 252.0f));
                polyMr.rgba[idx + 0] = 255u;
                polyMr.rgba[idx + 1] = static_cast<uint8_t>(std::clamp((0.72f + (1.0f - stipple) * 0.20f) * 255.0f, 155.0f, 245.0f));
                polyMr.rgba[idx + 2] = 16u;
            }
        }
        bakeNormalMap(steelH, 1.6f, steelNrm);
        bakeNormalMap(polyH, 2.4f, polyNrm);
        model.images.push_back(std::move(steelAlb));
        model.images.push_back(std::move(steelMr));
        model.images.push_back(std::move(steelNrm));
        model.images.push_back(std::move(polyAlb));
        model.images.push_back(std::move(polyMr));
        model.images.push_back(std::move(polyNrm));
    }

    static int addMat(render::Model& model, const char* name, render::float4 baseColor,
                      float metallic, float roughness, int baseTex, int mrTex, int normalTex,
                      render::float3 emissive = {0.0f, 0.0f, 0.0f}, float emissiveStrength = 1.0f) {
        render::Material m;
        m.name = name;
        m.baseColor = baseColor;
        m.metallic = metallic;
        m.roughness = roughness;
        m.baseTex = baseTex;
        m.mrTex = mrTex;
        m.normalTex = normalTex;
        m.normalScale = 0.85f;
        m.emissive = emissive;
        m.emissiveStrength = emissiveStrength;
        m.castShadow = false;
        m.receiveShadow = true;
        model.materials.push_back(m);
        return static_cast<int>(model.materials.size()) - 1;
    }

    static void pushPrimitive(render::Model& model, int meshIdx, int matIdx, uint32_t firstV, uint32_t firstI) {
        render::Primitive prim;
        prim.material = matIdx;
        prim.firstVertex = firstV;
        prim.vertexCount = static_cast<uint32_t>(model.vertices.size()) - firstV;
        prim.firstIndex = firstI;
        prim.indexCount = static_cast<uint32_t>(model.indices.size()) - firstI;
        model.meshes[static_cast<std::size_t>(meshIdx)].primitives.push_back(prim);
    }

    static void appendBox(render::Model& model, int meshIdx, int matIdx,
                          render::float3 center, render::float3 size, float uvTile = 6.0f) {
        using namespace render;
        const float hx = size.x * 0.5f, hy = size.y * 0.5f, hz = size.z * 0.5f;
        const uint32_t firstV = static_cast<uint32_t>(model.vertices.size());
        const uint32_t firstI = static_cast<uint32_t>(model.indices.size());
        auto face = [&](float3 a, float3 b, float3 c, float3 d, float3 n, float su, float sv) {
            const uint32_t base = static_cast<uint32_t>(model.vertices.size());
            const float3 pts[4] = {a, b, c, d};
            const float2 uvs[4] = {{0, 0}, {su, 0}, {su, sv}, {0, sv}};
            for (int i = 0; i < 4; ++i) {
                ModelVertex v;
                v.pos = center + pts[i];
                v.nrm = n;
                v.uv = uvs[i];
                v.color = 0xffffffffu;
                model.vertices.push_back(v);
            }
            const uint32_t quad[6] = {0, 1, 2, 0, 2, 3};
            for (uint32_t q : quad) model.indices.push_back(base + q);
        };
        face({-hx,  hy, -hz}, {-hx,  hy,  hz}, { hx,  hy,  hz}, { hx,  hy, -hz}, {0,  1, 0}, size.x * uvTile, size.z * uvTile);
        face({-hx, -hy,  hz}, {-hx, -hy, -hz}, { hx, -hy, -hz}, { hx, -hy,  hz}, {0, -1, 0}, size.x * uvTile, size.z * uvTile);
        face({-hx, -hy,  hz}, { hx, -hy,  hz}, { hx,  hy,  hz}, {-hx,  hy,  hz}, {0, 0,  1}, size.x * uvTile, size.y * uvTile);
        face({ hx, -hy, -hz}, {-hx, -hy, -hz}, {-hx,  hy, -hz}, { hx,  hy, -hz}, {0, 0, -1}, size.x * uvTile, size.y * uvTile);
        face({ hx, -hy,  hz}, { hx, -hy, -hz}, { hx,  hy, -hz}, { hx,  hy,  hz}, { 1, 0, 0}, size.z * uvTile, size.y * uvTile);
        face({-hx, -hy, -hz}, {-hx, -hy,  hz}, {-hx,  hy,  hz}, {-hx,  hy, -hz}, {-1, 0, 0}, size.z * uvTile, size.y * uvTile);
        pushPrimitive(model, meshIdx, matIdx, firstV, firstI);
    }

    static void appendCylinderZ(render::Model& model, int meshIdx, int matIdx,
                                render::float3 center, float radius, float lengthZ,
                                int segs = 16, bool capEnds = true) {
        using namespace render;
        const float z0 = center.z - lengthZ * 0.5f, z1 = center.z + lengthZ * 0.5f;
        const uint32_t firstV = static_cast<uint32_t>(model.vertices.size());
        const uint32_t firstI = static_cast<uint32_t>(model.indices.size());
        for (int i = 0; i <= segs; ++i) {
            const float u = float(i) / float(segs), a = u * 2.0f * kPi;
            const float ca = std::cos(a), sa = std::sin(a);
            ModelVertex v0{{center.x + ca * radius, center.y + sa * radius, z0}, {ca, sa, 0.0f}, {u * 2.0f, 0.0f}};
            ModelVertex v1{{center.x + ca * radius, center.y + sa * radius, z1}, {ca, sa, 0.0f}, {u * 2.0f, lengthZ * 6.0f}};
            model.vertices.push_back(v0);
            model.vertices.push_back(v1);
        }
        for (int i = 0; i < segs; ++i) {
            const uint32_t b0 = firstV + static_cast<uint32_t>(i * 2), b1 = b0 + 2u;
            const uint32_t tris[6] = {b0, b1, b1 + 1u, b0, b1 + 1u, b0 + 1u};
            for (uint32_t t : tris) model.indices.push_back(t);
        }
        if (capEnds) {
            auto addCap = [&](float z, float nz) {
                const uint32_t cIdx = static_cast<uint32_t>(model.vertices.size());
                model.vertices.push_back(ModelVertex{{center.x, center.y, z}, {0.0f, 0.0f, nz}, {0.5f, 0.5f}});
                for (int i = 0; i <= segs; ++i) {
                    const float a = (float(i) / float(segs)) * 2.0f * kPi;
                    const float ca = std::cos(a), sa = std::sin(a);
                    model.vertices.push_back(ModelVertex{
                        {center.x + ca * radius, center.y + sa * radius, z}, {0.0f, 0.0f, nz}, {0.5f + ca * 0.5f, 0.5f + sa * 0.5f}});
                }
                for (int i = 0; i < segs; ++i) {
                    const uint32_t r0 = cIdx + 1u + static_cast<uint32_t>(i);
                    model.indices.push_back(cIdx);
                    model.indices.push_back(nz > 0.0f ? r0 : (r0 + 1u));
                    model.indices.push_back(nz > 0.0f ? (r0 + 1u) : r0);
                }
            };
            addCap(z0, -1.0f);
            addCap(z1, 1.0f);
        }
        pushPrimitive(model, meshIdx, matIdx, firstV, firstI);
    }

    static void appendSphere(render::Model& model, int meshIdx, int matIdx,
                             render::float3 center, float radius, int rings = 10, int segs = 16) {
        using namespace render;
        const uint32_t firstV = static_cast<uint32_t>(model.vertices.size());
        const uint32_t firstI = static_cast<uint32_t>(model.indices.size());
        for (int i = 0; i <= rings; ++i) {
            const float v = float(i) / float(rings), phi = v * kPi;
            const float sp = std::sin(phi), cp = std::cos(phi);
            for (int j = 0; j <= segs; ++j) {
                const float u = float(j) / float(segs), th = u * 2.0f * kPi;
                const float3 n{sp * std::cos(th), cp, sp * std::sin(th)};
                model.vertices.push_back(ModelVertex{center + n * radius, n, {u * 2.0f, v * 2.0f}});
            }
        }
        const uint32_t stride = static_cast<uint32_t>(segs + 1);
        for (int i = 0; i < rings; ++i) {
            for (int j = 0; j < segs; ++j) {
                const uint32_t a = firstV + static_cast<uint32_t>(i) * stride + static_cast<uint32_t>(j);
                const uint32_t tris[6] = {a, a + 1u, a + stride + 1u, a, a + stride + 1u, a + stride};
                for (uint32_t t : tris) model.indices.push_back(t);
            }
        }
        pushPrimitive(model, meshIdx, matIdx, firstV, firstI);
    }

    static void attachHierarchyNodes(render::Model& model, int count) {
        for (int ni = 0; ni < count; ++ni) {
            render::Node n;
            n.name = model.meshes[static_cast<std::size_t>(ni)].name;
            n.mesh = ni;
            n.parent = (ni == 0) ? -1 : 0;
            n.runtimeMutable = true;
            model.nodes.push_back(n);
            if (ni > 0) model.nodes[0].children.push_back(ni);
        }
    }

    static bool finalizeAndUpload(gfx::Device& device, render::Model& model) {
        model.batching.autoLod = false;
        model.batching.mergeRigid = false;
        model.batching.allowGeometryPool = false;
        model.batching.geometryPoolPolicy = render::Model::Batching::GeometryPoolPolicy::Dedicated;
        for (const auto& mesh : model.meshes) {
            for (const auto& prim : mesh.primitives) {
                if (prim.indexCount >= 3u) {
                    render::generateTangents(model.vertices, model.indices, prim.firstIndex, prim.indexCount);
                }
            }
        }
        model.finalize();
        return render::uploadModel(device, model);
    }

    static ExternalWeaponOverride tryLoadExternalGlb(gfx::Device& device, const std::string& modelPath) {
        using namespace render;
        ExternalWeaponOverride out;
        std::error_code ec;
        if (modelPath.empty() || !std::filesystem::is_regular_file(modelPath, ec)) return out;
        auto readFile = [](const std::string& path, std::string& buf) -> bool {
            std::ifstream f(path, std::ios::binary);
            if (!f) return false;
            f.seekg(0, std::ios::end);
            const auto sz = f.tellg();
            if (sz < 0) return false;
            buf.resize(static_cast<std::size_t>(sz));
            f.seekg(0, std::ios::beg);
            if (sz > 0) f.read(buf.data(), sz);
            return static_cast<bool>(f);
        };
        try {
            std::vector<std::string> warnings;
            auto model = loadModel(modelPath, readFile, &warnings);
            if (!model || model->vertices.empty() || model->meshes.empty()) return out;
            for (auto& mat : model->materials) {
                mat.castShadow = false;
                mat.baseColor = {mat.baseColor.x * 0.28f, mat.baseColor.y * 0.29f, mat.baseColor.z * 0.32f, mat.baseColor.w};
                mat.metallic = std::clamp(std::max(mat.metallic, 0.72f), 0.65f, 0.92f);
                mat.roughness = std::clamp(mat.roughness, 0.36f, 0.56f);
            }
            model->batching.autoLod = false;
            model->batching.mergeRigid = false;
            model->batching.allowGeometryPool = false;
            if (!uploadModel(device, *model)) return out;
            computeExternalNormalize(*model, out);
            out.model = std::move(model);
        } catch (const std::exception& ex) {
            std::cerr << "[anatomy-fps-spas] External weapon GLB fallback (" << ex.what() << ")\n";
            out.model.reset();
        }
        return out;
    }

private:
    static void computeExternalNormalize(const render::Model& model, ExternalWeaponOverride& out) noexcept {
        using namespace render;
        const float3 bmin = model.boundsMin, bmax = model.boundsMax;
        const float xSpan = std::max(0.01f, bmax.x - bmin.x);
        const float ySpan = std::max(0.01f, bmax.y - bmin.y);
        const float zSpan = std::max(0.01f, bmax.z - bmin.z);
        const bool alongX = xSpan > zSpan * 1.2f;
        const float mainSpan = alongX ? xSpan : zSpan;
        constexpr float kTargetLength = 0.66f;
        const float scale = kTargetLength / mainSpan;

        float negMinY = std::numeric_limits<float>::max(), negMaxY = std::numeric_limits<float>::lowest(), negSumY = 0.0f;
        float posMinY = std::numeric_limits<float>::max(), posMaxY = std::numeric_limits<float>::lowest(), posSumY = 0.0f;
        int negCount = 0, posCount = 0;
        const float mainMin = alongX ? bmin.x : bmin.z, mainMax = alongX ? bmax.x : bmax.z;
        for (const auto& v : model.vertices) {
            const float coord = alongX ? v.pos.x : v.pos.z;
            if (coord < mainMin + mainSpan * 0.14f) {
                negMinY = std::min(negMinY, v.pos.y); negMaxY = std::max(negMaxY, v.pos.y); negSumY += v.pos.y; ++negCount;
            } else if (coord > mainMax - mainSpan * 0.14f) {
                posMinY = std::min(posMinY, v.pos.y); posMaxY = std::max(posMaxY, v.pos.y); posSumY += v.pos.y; ++posCount;
            }
        }
        const float negH = negCount > 0 ? (negMaxY - negMinY) : ySpan;
        const float posH = posCount > 0 ? (posMaxY - posMinY) : ySpan;
        const bool muzzleAtPos = (posCount > 0 && posH < negH * 0.85f);
        const float muzzleRawY = muzzleAtPos
            ? (posCount > 0 ? posSumY / float(posCount) : (bmin.y + bmax.y) * 0.5f)
            : (negCount > 0 ? negSumY / float(negCount) : (bmin.y + bmax.y) * 0.5f);

        const float3 center{(bmin.x + bmax.x) * 0.5f, bmin.y + ySpan * 0.52f, (bmin.z + bmax.z) * 0.5f};
        const float yawOrient = alongX ? (muzzleAtPos ? 1.5707963f : -1.5707963f) : (muzzleAtPos ? kPi : 0.0f);
        out.normalizeXf = mat4::rotateY(yawOrient) * mat4::scale({scale, scale, scale}) *
                          mat4::translate({-center.x, -center.y, -center.z});
        out.muzzleLocal = {0.0f, (muzzleRawY - center.y) * scale + 0.006f, -kTargetLength * 0.52f};
    }
};

} // namespace aiverse::demo::anatomy_fps
