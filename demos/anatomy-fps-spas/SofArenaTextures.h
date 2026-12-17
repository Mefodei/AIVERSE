#pragma once
// Procedural PBR surface and botanical alpha-cutout textures for SofArenaLevel.

#include "engine/render/Model.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace aiverse::demo::anatomy_fps {

struct SofArenaTextures final {
    static uint32_t hash2d(int x, int y, uint32_t seed) noexcept {
        uint32_t h = static_cast<uint32_t>(x) * 374761393u +
                     static_cast<uint32_t>(y) * 668265263u + seed * 1442695041u;
        h = (h ^ (h >> 13)) * 1274126177u;
        return h ^ (h >> 16);
    }

    static float noise2d(float x, float y, uint32_t seed) noexcept {
        const int ix = static_cast<int>(std::floor(x));
        const int iy = static_cast<int>(std::floor(y));
        const float fx = x - float(ix);
        const float fy = y - float(iy);
        const float ux = fx * fx * (3.0f - 2.0f * fx);
        const float uy = fy * fy * (3.0f - 2.0f * fy);
        auto sample = [&](int sx, int sy) -> float {
            return float(hash2d(sx, sy, seed) & 0xFFFFu) / 65535.0f;
        };
        const float a = sample(ix, iy);
        const float b = sample(ix + 1, iy);
        const float c = sample(ix, iy + 1);
        const float d = sample(ix + 1, iy + 1);
        return (a + (b - a) * ux) + ((c + (d - c) * ux) - (a + (b - a) * ux)) * uy;
    }

    static render::Image makeAsphaltTexture(int size) {
        render::Image img;
        img.name = "sof.asphalt";
        img.width = size;
        img.height = size;
        img.rgba.resize(static_cast<std::size_t>(size) * static_cast<std::size_t>(size) * 4u);
        for (int y = 0; y < size; ++y) {
            for (int x = 0; x < size; ++x) {
                const float n1 = noise2d(float(x) * 0.08f, float(y) * 0.08f, 11u);
                const float n2 = noise2d(float(x) * 0.35f, float(y) * 0.35f, 23u);
                const float grain = float(hash2d(x, y, 37u) & 255u) / 255.0f;
                float seam = 1.0f;
                if (x < 3 || y < 3) {
                    seam = 0.72f;
                }
                const float base = (0.24f + n1 * 0.09f + n2 * 0.05f + grain * 0.06f) * seam;
                const uint8_t r = static_cast<uint8_t>(std::clamp(base * 255.0f, 18.0f, 255.0f));
                const uint8_t g = static_cast<uint8_t>(std::clamp(base * 258.0f, 18.0f, 255.0f));
                const uint8_t b = static_cast<uint8_t>(std::clamp(base * 268.0f, 20.0f, 255.0f));
                const std::size_t idx = (static_cast<std::size_t>(y) * static_cast<std::size_t>(size) +
                                         static_cast<std::size_t>(x)) * 4u;
                img.rgba[idx + 0] = r;
                img.rgba[idx + 1] = g;
                img.rgba[idx + 2] = b;
                img.rgba[idx + 3] = 255u;
            }
        }
        return img;
    }

    static render::Image makeGrassTexture(int size) {
        render::Image img;
        img.name = "sof.grass";
        img.width = size;
        img.height = size;
        img.rgba.resize(static_cast<std::size_t>(size) * static_cast<std::size_t>(size) * 4u);
        for (int y = 0; y < size; ++y) {
            for (int x = 0; x < size; ++x) {
                const float n1 = noise2d(float(x) * 0.10f, float(y) * 0.10f, 101u);
                const float n2 = noise2d(float(x) * 0.45f, float(y) * 0.45f, 109u);
                const float r = 0.15f + n1 * 0.08f + n2 * 0.04f;
                const float g = 0.28f + n1 * 0.14f + n2 * 0.08f;
                const float b = 0.11f + n1 * 0.05f;
                const std::size_t idx = (static_cast<std::size_t>(y) * static_cast<std::size_t>(size) +
                                         static_cast<std::size_t>(x)) * 4u;
                img.rgba[idx + 0] = static_cast<uint8_t>(std::clamp(r * 255.0f, 0.0f, 255.0f));
                img.rgba[idx + 1] = static_cast<uint8_t>(std::clamp(g * 255.0f, 0.0f, 255.0f));
                img.rgba[idx + 2] = static_cast<uint8_t>(std::clamp(b * 255.0f, 0.0f, 255.0f));
                img.rgba[idx + 3] = 255u;
            }
        }
        return img;
    }

    static render::Image makeCrateTexture(int size) {
        render::Image img;
        img.name = "sof.crate";
        img.width = size;
        img.height = size;
        img.rgba.resize(static_cast<std::size_t>(size) * static_cast<std::size_t>(size) * 4u);
        for (int y = 0; y < size; ++y) {
            for (int x = 0; x < size; ++x) {
                const bool border = x < 10 || y < 10 || x >= size - 10 || y >= size - 10;
                const bool plankSeam = (y % (size / 5)) < 3;
                const bool brace = std::abs(x - y) < 8;
                const float wood = noise2d(float(x) * 0.06f, float(y) * 0.35f, 211u);
                float k = 0.85f + wood * 0.25f;
                if (plankSeam) k *= 0.55f;
                if (border || brace) k *= 0.78f;
                const std::size_t idx = (static_cast<std::size_t>(y) * static_cast<std::size_t>(size) +
                                         static_cast<std::size_t>(x)) * 4u;
                img.rgba[idx + 0] = static_cast<uint8_t>(std::clamp(138.0f * k, 20.0f, 255.0f));
                img.rgba[idx + 1] = static_cast<uint8_t>(std::clamp(108.0f * k, 18.0f, 255.0f));
                img.rgba[idx + 2] = static_cast<uint8_t>(std::clamp(70.0f * k, 14.0f, 255.0f));
                img.rgba[idx + 3] = 255u;
            }
        }
        return img;
    }

    static render::Image makeCorrugatedTexture(int size, uint8_t baseR, uint8_t baseG, uint8_t baseB, uint32_t seed) {
        render::Image img;
        img.name = "sof.container";
        img.width = size;
        img.height = size;
        img.rgba.resize(static_cast<std::size_t>(size) * static_cast<std::size_t>(size) * 4u);
        for (int y = 0; y < size; ++y) {
            for (int x = 0; x < size; ++x) {
                const float rib = 0.82f + 0.18f * std::sin(float(x) * 0.48f);
                const float grime = noise2d(float(x) * 0.07f, float(y) * 0.07f, seed);
                const float k = rib * (0.78f + grime * 0.30f);
                const std::size_t idx = (static_cast<std::size_t>(y) * static_cast<std::size_t>(size) +
                                         static_cast<std::size_t>(x)) * 4u;
                img.rgba[idx + 0] = static_cast<uint8_t>(std::clamp(float(baseR) * k, 10.0f, 255.0f));
                img.rgba[idx + 1] = static_cast<uint8_t>(std::clamp(float(baseG) * k, 10.0f, 255.0f));
                img.rgba[idx + 2] = static_cast<uint8_t>(std::clamp(float(baseB) * k, 10.0f, 255.0f));
                img.rgba[idx + 3] = 255u;
            }
        }
        return img;
    }

    static render::Image makeBarkTexture(int size) {
        render::Image img;
        img.name = "arbor.bark";
        img.width = size;
        img.height = size;
        img.rgba.resize(static_cast<std::size_t>(size) * static_cast<std::size_t>(size) * 4u);
        for (int y = 0; y < size; ++y) {
            for (int x = 0; x < size; ++x) {
                const float furrow = noise2d(float(x) * 0.35f, float(y) * 0.06f, 401u);
                const float detail = noise2d(float(x) * 0.70f, float(y) * 0.20f, 409u);
                const float k = 0.55f + furrow * 0.40f + detail * 0.15f;
                const std::size_t idx = (static_cast<std::size_t>(y) * static_cast<std::size_t>(size) +
                                         static_cast<std::size_t>(x)) * 4u;
                img.rgba[idx + 0] = static_cast<uint8_t>(std::clamp(92.0f * k, 15.0f, 255.0f));
                img.rgba[idx + 1] = static_cast<uint8_t>(std::clamp(68.0f * k, 12.0f, 255.0f));
                img.rgba[idx + 2] = static_cast<uint8_t>(std::clamp(48.0f * k, 10.0f, 255.0f));
                img.rgba[idx + 3] = 255u;
            }
        }
        return img;
    }

    // Procedural botanical twig + pointed leaf / needle spray alpha-cutout texture for TerraWeave Arbor.
    static render::Image makeFoliageCutoutTexture(int size, bool conifer, uint32_t seed) {
        render::Image img;
        img.name = conifer ? "arbor.needles" : "arbor.leaves";
        img.width = size;
        img.height = size;
        img.rgba.resize(static_cast<std::size_t>(size) * static_cast<std::size_t>(size) * 4u, 0u);

        struct LeafDef { float cx, cy, len, wid, angle, shade, warmth; };
        std::vector<LeafDef> leaves;
        if (!conifer) {
            const int pairs = 6;
            for (int i = 0; i < pairs; ++i) {
                const float v = 0.20f + float(i) * 0.115f;
                const float scale = 1.0f - 0.35f * std::abs(v - 0.52f);
                for (int side : {-1, 1}) {
                    const uint32_t h = hash2d(i * 2 + (side > 0 ? 1 : 0), 17, seed);
                    const float jitterA = (float(h & 255u) / 255.0f - 0.5f) * 0.25f;
                    const float angle = float(side) * (0.95f + jitterA);
                    const float len = (0.14f + float((h >> 8) & 127u) / 127.0f * 0.06f) * scale;
                    const float wid = len * 0.48f;
                    const float cx = 0.5f + std::sin(angle) * len * 0.62f;
                    const float cy = v + std::cos(angle) * len * 0.35f;
                    const float shade = 0.72f + float((h >> 16) & 255u) / 255.0f * 0.42f;
                    const float warmth = float((h >> 24) & 255u) / 255.0f;
                    leaves.push_back({cx, cy, len, wid, angle, shade, warmth});
                }
            }
            leaves.push_back({0.5f, 0.87f, 0.13f, 0.062f, 0.0f, 1.05f, 0.6f});
        } else {
            for (int i = 0; i < 42; ++i) {
                const uint32_t h = hash2d(i, 29, seed);
                const float v = 0.12f + (float(i) / 42.0f) * 0.78f;
                const float side = (i % 2 == 0) ? 1.0f : -1.0f;
                const float spread = 0.55f + (float(h & 255u) / 255.0f) * 0.75f;
                const float angle = side * spread;
                const float len = 0.13f + float((h >> 8) & 255u) / 255.0f * 0.09f;
                const float cx = 0.5f + std::sin(angle) * len * 0.55f;
                const float cy = v + std::cos(angle) * len * 0.35f;
                const float shade = 0.68f + float((h >> 16) & 255u) / 255.0f * 0.44f;
                leaves.push_back({cx, cy, len, 0.018f, angle, shade, 0.25f});
            }
        }

        for (int y = 0; y < size; ++y) {
            const float v = (float(y) + 0.5f) / float(size);
            for (int x = 0; x < size; ++x) {
                const float u = (float(x) + 0.5f) / float(size);
                bool hit = false;
                bool isTwig = false;
                float bestShade = 0.8f;
                float bestWarmth = 0.4f;
                float midrib = 0.0f;

                if (v >= 0.08f && v <= 0.85f && std::abs(u - 0.5f) < (conifer ? 0.014f : 0.011f)) {
                    hit = true;
                    isTwig = true;
                }

                for (const auto& lf : leaves) {
                    const float dx = u - lf.cx;
                    const float dy = v - lf.cy;
                    const float c = std::cos(-lf.angle);
                    const float s = std::sin(-lf.angle);
                    const float lx = dx * c - dy * s;
                    const float ly = dx * s + dy * c;
                    const float ny = ly / lf.len;
                    if (std::abs(ny) > 1.0f) {
                        continue;
                    }
                    const float widthAtY = lf.wid * std::max(0.0f, 1.0f - ny * ny) * (1.0f - 0.22f * ny);
                    if (std::abs(lx) <= widthAtY) {
                        hit = true;
                        isTwig = false;
                        bestShade = lf.shade * (0.86f + 0.22f * (1.0f - std::abs(lx) / std::max(0.001f, widthAtY)));
                        bestWarmth = lf.warmth;
                        midrib = std::exp(-std::abs(lx) * 95.0f) * 0.18f;
                    }
                }

                const std::size_t idx = (static_cast<std::size_t>(y) * static_cast<std::size_t>(size) +
                                         static_cast<std::size_t>(x)) * 4u;
                if (isTwig) {
                    img.rgba[idx + 0] = 86u;
                    img.rgba[idx + 1] = 62u;
                    img.rgba[idx + 2] = 42u;
                    img.rgba[idx + 3] = 255u;
                } else {
                    const float grain = 0.92f + 0.14f * noise2d(u * 22.0f, v * 22.0f, seed + 13u);
                    const float s = bestShade * grain;
                    const float baseR = (conifer ? 42.0f : (58.0f + bestWarmth * 26.0f)) + midrib * 45.0f;
                    const float baseG = (conifer ? 96.0f : (116.0f + bestWarmth * 24.0f)) + midrib * 38.0f;
                    const float baseB = (conifer ? 44.0f : 38.0f) + midrib * 16.0f;
                    img.rgba[idx + 0] = static_cast<uint8_t>(std::clamp(baseR * s, 12.0f, 255.0f));
                    img.rgba[idx + 1] = static_cast<uint8_t>(std::clamp(baseG * s, 22.0f, 255.0f));
                    img.rgba[idx + 2] = static_cast<uint8_t>(std::clamp(baseB * s, 10.0f, 255.0f));
                    img.rgba[idx + 3] = hit ? 255u : 0u;
                }
            }
        }
        return img;
    }
};

} // namespace aiverse::demo::anatomy_fps
