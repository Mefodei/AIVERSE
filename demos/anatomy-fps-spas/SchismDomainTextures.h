#pragma once
// Shared procedural texture slot table, upload helpers, and non-organic domain PBR texture
// synthesis (Concrete, Tempered Glass Edge, Combat Mech Armor/Shear/Breach, Spider Chitin/Ichor).

#include "ProceduralPbrTextureUtil.h"
#include "engine/render/Model.h"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace aiverse::demo::anatomy_fps {

struct SchismTextureSlots final {
    int fleshAlb = -1, fleshNrm = -1, fleshMr = -1;
    int boneAlb = -1, boneNrm = -1, boneMr = -1;
    int orgCapAlb = -1, orgCapNrm = -1, orgCapMr = -1;
    int poolAlb = -1, poolNrm = -1;
    int wallBurstAlb = -1, wallBurstNrm = -1;
    int wallStreakAlb = -1, wallStreakNrm = -1;
    int holeAlb = -1, holeNrm = -1, holeMr = -1;
    int exitAlb = -1, exitNrm = -1, exitMr = -1;
    int concAlb = -1, concNrm = -1, concCapAlb = -1, concCapNrm = -1;
    int glassEdgeNrm = -1;
    int mechArmorAlb = -1, mechArmorNrm = -1, mechArmorMr = -1;
    int mechShearAlb = -1, mechShearNrm = -1;
    int mechHoleAlb = -1, mechHoleNrm = -1, mechHoleMr = -1;
    int oilAlb = -1, oilNrm = -1;
    int chitinAlb = -1, chitinNrm = -1;
    int ichorCapAlb = -1, ichorCapNrm = -1;
    int ichorSplatAlb = -1, ichorSplatNrm = -1;
};

struct SchismTexUtil final {
    static constexpr int kTexSize = 256;
    static constexpr std::size_t kPixelCount =
        static_cast<std::size_t>(kTexSize) * static_cast<std::size_t>(kTexSize);

    static uint8_t toByte(float value, float lo, float hi) noexcept {
        return static_cast<uint8_t>(std::clamp(value * 255.0f, lo, hi));
    }

    static render::Image makeEmptyImage(const char* name, bool repeat = true) {
        render::Image img;
        img.name = name;
        img.width = kTexSize;
        img.height = kTexSize;
        img.repeat = repeat;
        img.rgba.resize(kPixelCount * 4u, 255u);
        return img;
    }

    static int uploadOwnImage(gfx::Device& device,
                              std::vector<render::Image>& images,
                              render::Image img) {
        if (!render::uploadStandaloneImage(device, img)) {
            return -1;
        }
        std::vector<uint8_t>{}.swap(img.rgba);
        images.push_back(std::move(img));
        return static_cast<int>(images.size() - 1);
    }

    static void writeRgbMr(render::Image& alb,
                           render::Image& mr,
                           std::size_t pixelIdx,
                           float r, float g, float b,
                           float rough, float metal = 0.0f) noexcept {
        const std::size_t i = pixelIdx * 4u;
        alb.rgba[i + 0] = toByte(r, 4.0f, 250.0f);
        alb.rgba[i + 1] = toByte(g, 2.0f, 245.0f);
        alb.rgba[i + 2] = toByte(b, 2.0f, 235.0f);
        mr.rgba[i + 0] = 255u;
        mr.rgba[i + 1] = static_cast<uint8_t>(std::clamp(rough, 0.05f, 1.0f) * 255.0f);
        mr.rgba[i + 2] = static_cast<uint8_t>(std::clamp(metal, 0.0f, 1.0f) * 255.0f);
    }
};

struct SchismDomainTextures final {
    static void buildAll(gfx::Device& device,
                         std::vector<render::Image>& images,
                         SchismTextureSlots& slots) {
        buildConcreteTextures(device, images, slots);
        buildGlassEdgeNormal(device, images, slots);
        buildMechArmorTextures(device, images, slots);
        buildMechHoleTextures(device, images, slots);
        buildSpiderChitinTextures(device, images, slots);
    }

private:
    static void buildConcreteTextures(gfx::Device& device,
                                      std::vector<render::Image>& images,
                                      SchismTextureSlots& s) {
        using U = ProceduralPbrUtil;
        using T = SchismTexUtil;
        auto extAlb = T::makeEmptyImage("schism.concrete.albedo");
        auto capAlb = T::makeEmptyImage("schism.concrete_cap.albedo");
        std::vector<float> extH(T::kPixelCount, 0.5f);
        std::vector<float> capH(T::kPixelCount, 0.5f);
        for (int y = 0; y < T::kTexSize; ++y) {
            const float v = static_cast<float>(y) / static_cast<float>(T::kTexSize);
            for (int x = 0; x < T::kTexSize; ++x) {
                const float u = static_cast<float>(x) / static_cast<float>(T::kTexSize);
                const float base = U::fbmTile(u, v, 6, 701u);
                const float grain = U::fbmTile(u, v, 24, 733u);
                const float agg = U::fbmTile(u, v, 14, 761u);
                const std::size_t p = static_cast<std::size_t>(y) * T::kTexSize + static_cast<std::size_t>(x);
                extH[p] = base * 0.55f + grain * 0.45f;
                capH[p] = agg * 0.65f + grain * 0.35f;
                const std::size_t i = p * 4u;
                const float c = 0.44f + (base - 0.5f) * 0.14f + (grain - 0.5f) * 0.08f;
                extAlb.rgba[i + 0] = T::toByte(c, 60.0f, 200.0f);
                extAlb.rgba[i + 1] = T::toByte(c * 0.99f, 60.0f, 200.0f);
                extAlb.rgba[i + 2] = T::toByte(c * 0.96f, 60.0f, 200.0f);
                const float fleck = agg > 0.68f ? 0.18f : (agg < 0.30f ? -0.16f : 0.0f);
                const float rc = 0.52f + (grain - 0.5f) * 0.18f + fleck;
                capAlb.rgba[i + 0] = T::toByte(rc, 55.0f, 225.0f);
                capAlb.rgba[i + 1] = T::toByte(rc * 0.97f, 55.0f, 220.0f);
                capAlb.rgba[i + 2] = T::toByte(rc * 0.93f, 55.0f, 215.0f);
            }
        }
        s.concAlb = T::uploadOwnImage(device, images, std::move(extAlb));
        s.concNrm = T::uploadOwnImage(device, images, U::buildNormalFromHeight("schism.concrete.normal", extH, T::kTexSize, 2.8f));
        s.concCapAlb = T::uploadOwnImage(device, images, std::move(capAlb));
        s.concCapNrm = T::uploadOwnImage(device, images, U::buildNormalFromHeight("schism.concrete_cap.normal", capH, T::kTexSize, 6.0f));
    }

    static void buildGlassEdgeNormal(gfx::Device& device,
                                     std::vector<render::Image>& images,
                                     SchismTextureSlots& s) {
        using U = ProceduralPbrUtil;
        using T = SchismTexUtil;
        std::vector<float> hMap(T::kPixelCount, 0.5f);
        for (int y = 0; y < T::kTexSize; ++y) {
            const float v = static_cast<float>(y) / static_cast<float>(T::kTexSize);
            for (int x = 0; x < T::kTexSize; ++x) {
                const float u = static_cast<float>(x) / static_cast<float>(T::kTexSize);
                const float ripple = std::sin(u * 28.0f + U::fbmTile(u, v, 6, 809u) * 5.0f) * 0.5f + 0.5f;
                hMap[static_cast<std::size_t>(y) * T::kTexSize + static_cast<std::size_t>(x)] =
                    ripple * 0.55f + U::fbmTile(u, v, 16, 827u) * 0.45f;
            }
        }
        s.glassEdgeNrm = T::uploadOwnImage(device, images, U::buildNormalFromHeight("schism.glass_edge.normal", hMap, T::kTexSize, 4.5f));
    }

    static void buildMechArmorTextures(gfx::Device& device,
                                       std::vector<render::Image>& images,
                                       SchismTextureSlots& s) {
        using U = ProceduralPbrUtil;
        using T = SchismTexUtil;
        auto armorAlb = T::makeEmptyImage("schism.mech_armor.albedo");
        auto armorMr = T::makeEmptyImage("schism.mech_armor.mr");
        auto shearAlb = T::makeEmptyImage("schism.mech_shear.albedo");
        std::vector<float> armorH(T::kPixelCount, 0.5f);
        std::vector<float> shearH(T::kPixelCount, 0.5f);
        for (int y = 0; y < T::kTexSize; ++y) {
            const float v = static_cast<float>(y) / static_cast<float>(T::kTexSize);
            for (int x = 0; x < T::kTexSize; ++x) {
                const float u = static_cast<float>(x) / static_cast<float>(T::kTexSize);
                const float brush = U::fbmTile(u * 4.0f, v * 0.5f, 8, 907u);
                const float wear = U::fbmTile(u, v, 6, 941u);
                const bool seam = (x % 64 < 2) || (y % 64 < 2);
                const float edgeWear = (x % 64 == 2 || y % 64 == 2) ? 0.16f : 0.0f;
                const float shade = seam ? 0.42f : (0.92f + (brush - 0.5f) * 0.12f + edgeWear);
                const std::size_t p = static_cast<std::size_t>(y) * T::kTexSize + static_cast<std::size_t>(x);
                armorH[p] = seam ? 0.18f : (0.52f + brush * 0.14f);
                T::writeRgbMr(armorAlb, armorMr, p, 0.24f * shade, 0.28f * shade, 0.23f * shade,
                              std::clamp(0.38f + wear * 0.18f - edgeWear, 0.20f, 0.72f),
                              edgeWear > 0.0f ? 0.90f : 0.72f);

                const float grid = ((x / 16 + y / 16) & 1) ? 0.20f : 0.10f;
                const float sparks = U::fbmTile(u, v, 12, 971u);
                shearH[p] = grid * 2.5f + sparks * 0.4f;
                const float sc = 0.28f + grid + (sparks - 0.5f) * 0.18f;
                const std::size_t i = p * 4u;
                shearAlb.rgba[i + 0] = T::toByte(sc + 0.08f, 20.0f, 230.0f);
                shearAlb.rgba[i + 1] = T::toByte(sc, 18.0f, 215.0f);
                shearAlb.rgba[i + 2] = T::toByte(sc * 0.92f, 16.0f, 210.0f);
            }
        }
        s.mechArmorAlb = T::uploadOwnImage(device, images, std::move(armorAlb));
        s.mechArmorNrm = T::uploadOwnImage(device, images, U::buildNormalFromHeight("schism.mech_armor.normal", armorH, T::kTexSize, 3.6f));
        s.mechArmorMr = T::uploadOwnImage(device, images, std::move(armorMr));
        s.mechShearAlb = T::uploadOwnImage(device, images, std::move(shearAlb));
        s.mechShearNrm = T::uploadOwnImage(device, images, U::buildNormalFromHeight("schism.mech_shear.normal", shearH, T::kTexSize, 5.2f));
    }

    static void buildMechHoleTextures(gfx::Device& device,
                                      std::vector<render::Image>& images,
                                      SchismTextureSlots& s) {
        using U = ProceduralPbrUtil;
        using T = SchismTexUtil;
        auto alb = T::makeEmptyImage("schism.mech_hole.albedo", false);
        auto mr = T::makeEmptyImage("schism.mech_hole.mr", false);
        std::vector<float> hMap(T::kPixelCount, 0.5f);
        for (int y = 0; y < T::kTexSize; ++y) {
            const float ny = (static_cast<float>(y) / static_cast<float>(T::kTexSize - 1)) * 2.0f - 1.0f;
            for (int x = 0; x < T::kTexSize; ++x) {
                const float nx = (static_cast<float>(x) / static_cast<float>(T::kTexSize - 1)) * 2.0f - 1.0f;
                const float dist = std::hypot(nx, ny);
                const float n1 = U::fbmTile(nx * 0.5f + 0.5f, ny * 0.5f + 0.5f, 8, 997u);
                const float jag = 0.08f * std::sin(std::atan2(ny, nx) * 6.0f) + (n1 - 0.5f) * 0.16f;
                const float cov = std::clamp((0.76f + jag - dist) * 11.0f + 0.5f, 0.0f, 1.0f);
                const float core = std::clamp((0.32f + jag * 0.5f - dist) * 15.0f + 0.5f, 0.0f, 1.0f);
                const float curl = std::clamp((0.48f + jag * 0.7f - dist) * 12.0f + 0.5f, 0.0f, 1.0f) * (1.0f - core);
                const float val = core > 0.5f ? 0.04f : (curl > 0.3f ? 0.72f : 0.12f);
                const std::size_t p = static_cast<std::size_t>(y) * T::kTexSize + static_cast<std::size_t>(x);
                hMap[p] = 0.50f - 0.45f * core + 0.35f * curl;
                T::writeRgbMr(alb, mr, p, val, val * 0.96f, val * 0.90f,
                              curl > 0.3f ? 0.24f : 0.68f, curl > 0.3f ? 0.92f : 0.20f);
                alb.rgba[p * 4u + 3] = T::toByte(cov, 0.0f, 255.0f);
            }
        }
        s.mechHoleAlb = T::uploadOwnImage(device, images, std::move(alb));
        s.mechHoleNrm = T::uploadOwnImage(device, images, U::buildNormalFromHeight("schism.mech_hole.normal", hMap, T::kTexSize, 4.8f, false));
        s.mechHoleMr = T::uploadOwnImage(device, images, std::move(mr));
    }

    static void buildSpiderChitinTextures(gfx::Device& device,
                                          std::vector<render::Image>& images,
                                          SchismTextureSlots& s) {
        using U = ProceduralPbrUtil;
        using T = SchismTexUtil;
        auto chitinAlb = T::makeEmptyImage("schism.chitin.albedo");
        auto capAlb = T::makeEmptyImage("schism.ichor_cap.albedo", false);
        std::vector<float> chitinH(T::kPixelCount, 0.5f);
        std::vector<float> capH(T::kPixelCount, 0.5f);
        for (int y = 0; y < T::kTexSize; ++y) {
            const float v = static_cast<float>(y) / static_cast<float>(T::kTexSize);
            const float ny = (static_cast<float>(y) / static_cast<float>(T::kTexSize - 1)) * 2.0f - 1.0f;
            for (int x = 0; x < T::kTexSize; ++x) {
                const float u = static_cast<float>(x) / static_cast<float>(T::kTexSize);
                const float nx = (static_cast<float>(x) / static_cast<float>(T::kTexSize - 1)) * 2.0f - 1.0f;
                const float plate = U::fbmTile(u * 2.0f, v * 2.0f, 6, 1031u);
                const float ridge = std::sin(v * U::kTwoPi * 6.0f + plate * 2.2f) * 0.5f + 0.5f;
                const std::size_t p = static_cast<std::size_t>(y) * T::kTexSize + static_cast<std::size_t>(x);
                chitinH[p] = ridge * 0.45f + plate * 0.55f;
                const std::size_t i = p * 4u;
                chitinAlb.rgba[i + 0] = T::toByte(0.12f + plate * 0.14f + ridge * 0.06f, 14.0f, 140.0f);
                chitinAlb.rgba[i + 1] = T::toByte(0.10f + plate * 0.11f, 12.0f, 115.0f);
                chitinAlb.rgba[i + 2] = T::toByte(0.08f + plate * 0.07f, 10.0f, 95.0f);

                const bool rim = (std::hypot(nx, ny) + (plate - 0.5f) * 0.12f) > 0.78f;
                capH[p] = rim ? 0.78f : (0.35f + plate * 0.30f);
                capAlb.rgba[i + 0] = static_cast<uint8_t>((rim ? 0.14f : (0.38f + plate * 0.24f)) * 255.0f);
                capAlb.rgba[i + 1] = static_cast<uint8_t>((rim ? 0.11f : (0.64f + plate * 0.22f)) * 255.0f);
                capAlb.rgba[i + 2] = static_cast<uint8_t>((rim ? 0.08f : (0.09f + plate * 0.08f)) * 255.0f);
            }
        }
        s.chitinAlb = T::uploadOwnImage(device, images, std::move(chitinAlb));
        s.chitinNrm = T::uploadOwnImage(device, images, U::buildNormalFromHeight("schism.chitin.normal", chitinH, T::kTexSize, 3.8f));
        s.ichorCapAlb = T::uploadOwnImage(device, images, std::move(capAlb));
        s.ichorCapNrm = T::uploadOwnImage(device, images, U::buildNormalFromHeight("schism.ichor_cap.normal", capH, T::kTexSize, 3.6f, false));
    }
};

} // namespace aiverse::demo::anatomy_fps
