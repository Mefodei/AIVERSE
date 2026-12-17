#pragma once
// Deterministic 256x256 procedural PBR texture synthesis for SchismMaterialBank.
// Generates Organic (Flesh/Bone/Cross-Section Cap) and Decal (Blood/Oil/Ichor/Wounds) maps
// and delegates Structural/Mech/Spider domain maps to SchismDomainTextures.

#include "ProceduralPbrTextureUtil.h"
#include "SchismDomainTextures.h"
#include "engine/render/Model.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace aiverse::demo::anatomy_fps {

struct SchismProceduralTextures final {
    static constexpr int kTexSize = SchismTexUtil::kTexSize;

    static void buildAll(gfx::Device& device,
                         std::vector<render::Image>& images,
                         SchismTextureSlots& slots) {
        buildFleshTextures(device, images, slots);
        buildBoneTextures(device, images, slots);
        buildOrganicCapTextures(device, images, slots);
        buildDecalTextures(device, images, slots);
        SchismDomainTextures::buildAll(device, images, slots);
    }

private:
    static void buildFleshTextures(gfx::Device& device,
                                   std::vector<render::Image>& images,
                                   SchismTextureSlots& s) {
        using U = ProceduralPbrUtil;
        using T = SchismTexUtil;
        auto alb = T::makeEmptyImage("schism.flesh.albedo");
        auto mr = T::makeEmptyImage("schism.flesh.mr");
        std::vector<float> hMap(T::kPixelCount, 0.5f);
        for (int y = 0; y < T::kTexSize; ++y) {
            const float v = static_cast<float>(y) / static_cast<float>(T::kTexSize);
            for (int x = 0; x < T::kTexSize; ++x) {
                const float u = static_cast<float>(x) / static_cast<float>(T::kTexSize);
                const float wx = U::fbmTile(u, v, 4, 17u) * 0.22f;
                const float wy = U::fbmTile(u + 0.37f, v + 0.19f, 4, 31u) * 0.22f;
                const float fiber = U::fbmTile(u * 2.0f + wx, v * 0.5f + wy, 8, 53u);
                const float chunk = U::fbmTile(u + wy, v + wx, 5, 79u);
                const float vein = std::pow(std::clamp(1.0f - std::abs(fiber - 0.5f) * 4.5f, 0.0f, 1.0f), 2.0f);
                const float fascia = std::clamp((chunk - 0.65f) * 4.2f, 0.0f, 1.0f);
                const float pocket = std::clamp((0.36f - chunk) * 3.0f, 0.0f, 1.0f);

                const float r = (0.36f + fiber * 0.24f - pocket * 0.14f + fascia * 0.28f) * (1.0f - vein * 0.34f);
                const float g = (0.032f + fiber * 0.035f - pocket * 0.015f + fascia * 0.18f) * (1.0f - vein * 0.40f);
                const float b = (0.034f + fiber * 0.030f - pocket * 0.015f + fascia * 0.15f) * (1.0f - vein * 0.40f);
                const float rough = std::clamp(0.16f + fiber * 0.14f + fascia * 0.14f - pocket * 0.05f, 0.12f, 0.46f);
                const std::size_t p = static_cast<std::size_t>(y) * T::kTexSize + static_cast<std::size_t>(x);
                hMap[p] = 0.45f * chunk + 0.40f * fiber + 0.15f * fascia - 0.22f * pocket;
                T::writeRgbMr(alb, mr, p, r, g, b, rough);
            }
        }
        s.fleshAlb = T::uploadOwnImage(device, images, std::move(alb));
        s.fleshNrm = T::uploadOwnImage(device, images, U::buildNormalFromHeight("schism.flesh.normal", hMap, T::kTexSize, 5.0f));
        s.fleshMr = T::uploadOwnImage(device, images, std::move(mr));
    }

    static void buildBoneTextures(gfx::Device& device,
                                  std::vector<render::Image>& images,
                                  SchismTextureSlots& s) {
        using U = ProceduralPbrUtil;
        using T = SchismTexUtil;
        auto alb = T::makeEmptyImage("schism.bone.albedo");
        auto mr = T::makeEmptyImage("schism.bone.mr");
        std::vector<float> hMap(T::kPixelCount, 0.5f);
        for (int y = 0; y < T::kTexSize; ++y) {
            const float v = static_cast<float>(y) / static_cast<float>(T::kTexSize);
            for (int x = 0; x < T::kTexSize; ++x) {
                const float u = static_cast<float>(x) / static_cast<float>(T::kTexSize);
                const float striation = U::fbmTile(u * 2.0f, v * 0.35f, 12, 131u);
                const float blotch = U::fbmTile(u, v, 5, 163u);
                const float blood = std::clamp((0.32f - v) * 2.3f + (blotch - 0.56f) * 1.1f, 0.0f, 1.0f);
                const float ivR = 0.88f + striation * 0.10f - blotch * 0.06f;
                const float ivG = 0.82f + striation * 0.09f - blotch * 0.08f;
                const float ivB = 0.69f + striation * 0.08f - blotch * 0.08f;
                const float rough = std::clamp(0.46f - blood * 0.22f + striation * 0.10f, 0.18f, 0.64f);
                const std::size_t p = static_cast<std::size_t>(y) * T::kTexSize + static_cast<std::size_t>(x);
                hMap[p] = striation * 0.65f + blotch * 0.35f;
                T::writeRgbMr(alb, mr, p,
                              ivR * (1.0f - blood) + 0.34f * blood,
                              ivG * (1.0f - blood) + 0.032f * blood,
                              ivB * (1.0f - blood) + 0.030f * blood, rough);
            }
        }
        s.boneAlb = T::uploadOwnImage(device, images, std::move(alb));
        s.boneNrm = T::uploadOwnImage(device, images, U::buildNormalFromHeight("schism.bone.normal", hMap, T::kTexSize, 3.4f));
        s.boneMr = T::uploadOwnImage(device, images, std::move(mr));
    }

    static void sampleOrganicCapPixel(float nx, float ny,
                                      float& r, float& g, float& b,
                                      float& rough, float& hVal) noexcept {
        using U = ProceduralPbrUtil;
        const float ang = std::atan2(ny, nx);
        const float n1 = U::fbmTile(nx * 0.5f + 0.5f, ny * 0.5f + 0.5f, 6, 241u);
        const float rad = std::hypot(nx, ny) + (n1 - 0.5f) * 0.14f + 0.04f * std::sin(ang * 5.0f);
        if (rad < 0.17f) {
            r = 0.22f + n1 * 0.10f; g = 0.018f; b = 0.020f; rough = 0.16f; hVal = 0.30f;
            return;
        }
        if (rad < 0.34f) {
            r = 0.86f + (n1 - 0.5f) * 0.10f; g = 0.79f + (n1 - 0.5f) * 0.10f; b = 0.65f + (n1 - 0.5f) * 0.08f;
            rough = 0.42f; hVal = 0.85f;
            return;
        }
        if (rad < 0.82f) {
            const float bundles = U::fbmTile(std::cos(ang) * 0.3f + 0.5f, rad * 1.4f, 8, 257u);
            const float fascia = std::clamp((bundles - 0.68f) * 4.0f, 0.0f, 1.0f);
            r = 0.38f + bundles * 0.22f + fascia * 0.30f;
            g = 0.030f + bundles * 0.032f + fascia * 0.22f;
            b = 0.032f + bundles * 0.028f + fascia * 0.18f;
            rough = 0.18f + fascia * 0.18f; hVal = 0.45f + bundles * 0.25f;
            return;
        }
        const float rim = rad - 0.82f;
        r = 0.58f - rim * 1.2f; g = 0.22f - rim * 0.6f; b = 0.14f - rim * 0.4f;
        rough = 0.30f; hVal = 0.62f;
    }

    static void buildOrganicCapTextures(gfx::Device& device,
                                        std::vector<render::Image>& images,
                                        SchismTextureSlots& s) {
        using U = ProceduralPbrUtil;
        using T = SchismTexUtil;
        auto alb = T::makeEmptyImage("schism.cap_organic.albedo", false);
        auto mr = T::makeEmptyImage("schism.cap_organic.mr", false);
        std::vector<float> hMap(T::kPixelCount, 0.5f);
        for (int y = 0; y < T::kTexSize; ++y) {
            const float ny = (static_cast<float>(y) / static_cast<float>(T::kTexSize - 1)) * 2.0f - 1.0f;
            for (int x = 0; x < T::kTexSize; ++x) {
                const float nx = (static_cast<float>(x) / static_cast<float>(T::kTexSize - 1)) * 2.0f - 1.0f;
                float r = 0.0f, g = 0.0f, b = 0.0f, rough = 0.20f, hVal = 0.50f;
                sampleOrganicCapPixel(nx, ny, r, g, b, rough, hVal);
                const std::size_t p = static_cast<std::size_t>(y) * T::kTexSize + static_cast<std::size_t>(x);
                hMap[p] = hVal;
                T::writeRgbMr(alb, mr, p, r, g, b, std::clamp(rough, 0.12f, 0.70f));
            }
        }
        s.orgCapAlb = T::uploadOwnImage(device, images, std::move(alb));
        s.orgCapNrm = T::uploadOwnImage(device, images, U::buildNormalFromHeight("schism.cap_organic.normal", hMap, T::kTexSize, 4.0f, false));
        s.orgCapMr = T::uploadOwnImage(device, images, std::move(mr));
    }

    static void buildSplatterTexture(gfx::Device& device,
                                     std::vector<render::Image>& images,
                                     const char* prefix,
                                     uint32_t seed,
                                     bool elongated,
                                     float baseR, float baseG, float baseB,
                                     int& outAlb, int& outNrm) {
        using U = ProceduralPbrUtil;
        using T = SchismTexUtil;
        struct Drop { float cx, cy, r; };
        static constexpr Drop kDrops[9] = {
            { 0.52f,  0.34f, 0.085f}, {-0.56f,  0.22f, 0.068f}, { 0.28f, -0.58f, 0.072f},
            {-0.38f, -0.48f, 0.055f}, { 0.64f, -0.18f, 0.048f}, {-0.14f,  0.65f, 0.052f},
            {-0.64f, -0.12f, 0.042f}, { 0.14f,  0.76f, 0.044f}, {-0.08f, -0.76f, 0.040f}};
        auto alb = T::makeEmptyImage((std::string(prefix) + ".albedo").c_str(), false);
        std::vector<float> hMap(T::kPixelCount, 0.0f);
        for (int y = 0; y < T::kTexSize; ++y) {
            const float ny = (static_cast<float>(y) / static_cast<float>(T::kTexSize - 1)) * 2.0f - 1.0f;
            for (int x = 0; x < T::kTexSize; ++x) {
                const float nx = (static_cast<float>(x) / static_cast<float>(T::kTexSize - 1)) * 2.0f - 1.0f;
                const float sx = elongated ? nx * 1.48f : nx;
                const float sy = elongated ? ny * 0.72f : ny;
                const float dist = std::hypot(sx, sy);
                const float ang = std::atan2(sy, sx);
                const float n1 = U::fbmTile(nx * 0.5f + 0.5f, ny * 0.5f + 0.5f, 6, seed);
                const float lobe = (elongated ? 0.52f : 0.58f) +
                                   0.13f * std::sin(ang * 3.0f + 0.6f) +
                                   0.09f * std::cos(ang * 5.0f - 1.1f) +
                                   0.07f * std::sin(ang * 7.0f + 2.2f) + (n1 - 0.5f) * 0.30f;
                float cov = std::clamp((lobe - dist) * 9.5f + 0.5f, 0.0f, 1.0f);
                for (const auto& d : kDrops) {
                    const float dx = elongated ? (nx - d.cx * 0.65f) : (nx - d.cx);
                    const float dy = elongated ? (ny - d.cy * 1.15f) : (ny - d.cy);
                    cov = std::max(cov, std::clamp((d.r + (n1 - 0.5f) * 0.03f - std::hypot(dx, dy)) * 18.0f + 0.5f, 0.0f, 1.0f));
                }
                const float inner = std::clamp(1.0f - dist / std::max(0.15f, lobe), 0.0f, 1.0f);
                const float shade = 0.78f + (1.0f - inner) * 0.32f + (n1 - 0.5f) * 0.14f;
                const std::size_t p = static_cast<std::size_t>(y) * T::kTexSize + static_cast<std::size_t>(x);
                hMap[p] = cov * (0.65f + 0.35f * inner) + n1 * 0.08f * cov;
                const std::size_t i = p * 4u;
                alb.rgba[i + 0] = T::toByte(baseR * shade, 6.0f, 245.0f);
                alb.rgba[i + 1] = T::toByte(baseG * shade, 3.0f, 245.0f);
                alb.rgba[i + 2] = T::toByte(baseB * shade, 3.0f, 245.0f);
                alb.rgba[i + 3] = T::toByte(cov, 0.0f, 255.0f);
            }
        }
        outAlb = T::uploadOwnImage(device, images, std::move(alb));
        outNrm = T::uploadOwnImage(device, images, U::buildNormalFromHeight((std::string(prefix) + ".normal").c_str(), hMap, T::kTexSize, 2.4f, false));
    }

    static void buildWoundPatchTexture(gfx::Device& device,
                                       std::vector<render::Image>& images,
                                       const char* prefix,
                                       bool isExit,
                                       uint32_t seed,
                                       int& outAlb, int& outNrm, int& outMr) {
        using U = ProceduralPbrUtil;
        using T = SchismTexUtil;
        auto alb = T::makeEmptyImage((std::string(prefix) + ".albedo").c_str(), false);
        auto mr = T::makeEmptyImage((std::string(prefix) + ".mr").c_str(), false);
        std::vector<float> hMap(T::kPixelCount, 0.5f);
        for (int y = 0; y < T::kTexSize; ++y) {
            const float ny = (static_cast<float>(y) / static_cast<float>(T::kTexSize - 1)) * 2.0f - 1.0f;
            for (int x = 0; x < T::kTexSize; ++x) {
                const float nx = (static_cast<float>(x) / static_cast<float>(T::kTexSize - 1)) * 2.0f - 1.0f;
                const float dist = std::hypot(nx, ny);
                const float ang = std::atan2(ny, nx);
                const float n1 = U::fbmTile(nx * 0.5f + 0.5f, ny * 0.5f + 0.5f, 8, seed);
                const float n2 = U::fbmTile(nx * 0.5f + 0.5f, ny * 0.5f + 0.5f, 16, seed + 41u);
                const float jag = isExit
                    ? (0.14f * std::sin(ang * 5.0f + 0.7f) + 0.10f * std::cos(ang * 7.0f - 1.1f) + (n1 - 0.5f) * 0.24f)
                    : (0.045f * std::sin(ang * 4.0f + 0.3f) + (n1 - 0.5f) * 0.11f);
                const float outerR = (isExit ? 0.80f : 0.74f) + jag;
                const float coreR = (isExit ? 0.34f : 0.28f) + jag * 0.45f;
                const float lipR = (isExit ? 0.52f : 0.44f) + jag * 0.60f;
                const float cov = std::clamp((outerR - dist) * 10.5f + 0.5f, 0.0f, 1.0f);
                const float core = std::clamp((coreR - dist) * 14.0f + 0.5f, 0.0f, 1.0f);
                const float lip = std::clamp((lipR - dist) * 10.0f + 0.5f, 0.0f, 1.0f) * (1.0f - core);
                const float halo = std::clamp((outerR - dist) / std::max(0.08f, outerR - lipR), 0.0f, 1.0f);

                float r = 0.46f * halo + 0.62f * lip + (n2 - 0.5f) * 0.07f;
                float g = 0.032f * halo + 0.16f * lip;
                float b = 0.034f * halo + 0.13f * lip;
                if (core > 0.45f) { r = 0.035f + (1.0f - core) * 0.10f; g = 0.005f; b = 0.006f; }
                const std::size_t p = static_cast<std::size_t>(y) * T::kTexSize + static_cast<std::size_t>(x);
                hMap[p] = 0.55f - 0.50f * core + 0.22f * lip + (n2 - 0.5f) * 0.08f;
                const float rough = std::clamp(0.16f + (1.0f - lip) * 0.18f + core * 0.28f, 0.14f, 0.62f);
                T::writeRgbMr(alb, mr, p, r, g, b, rough);
                alb.rgba[p * 4u + 3] = T::toByte(cov, 0.0f, 255.0f);
            }
        }
        outAlb = T::uploadOwnImage(device, images, std::move(alb));
        outNrm = T::uploadOwnImage(device, images, U::buildNormalFromHeight((std::string(prefix) + ".normal").c_str(), hMap, T::kTexSize, 4.4f, false));
        outMr = T::uploadOwnImage(device, images, std::move(mr));
    }

    static void buildDecalTextures(gfx::Device& device,
                                   std::vector<render::Image>& images,
                                   SchismTextureSlots& s) {
        buildSplatterTexture(device, images, "schism.blood_pool", 509u, false, 0.48f, 0.022f, 0.024f, s.poolAlb, s.poolNrm);
        buildSplatterTexture(device, images, "schism.wall_blood_burst", 547u, false, 0.54f, 0.024f, 0.026f, s.wallBurstAlb, s.wallBurstNrm);
        buildSplatterTexture(device, images, "schism.wall_blood_streak", 593u, true, 0.50f, 0.022f, 0.024f, s.wallStreakAlb, s.wallStreakNrm);
        buildSplatterTexture(device, images, "schism.mech_oil", 641u, false, 0.055f, 0.052f, 0.060f, s.oilAlb, s.oilNrm);
        buildSplatterTexture(device, images, "schism.spider_ichor", 683u, false, 0.36f, 0.58f, 0.08f, s.ichorSplatAlb, s.ichorSplatNrm);
        buildWoundPatchTexture(device, images, "schism.bullet_hole", false, 613u, s.holeAlb, s.holeNrm, s.holeMr);
        buildWoundPatchTexture(device, images, "schism.exit_wound", true, 911u, s.exitAlb, s.exitNrm, s.exitMr);
    }
};

} // namespace aiverse::demo::anatomy_fps
