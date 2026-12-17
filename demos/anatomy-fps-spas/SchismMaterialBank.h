#pragma once
// Single-upload shared PBR texture & material bank for all Schism gore, decal,
// non-humanoid archetype (Combat Mech, 8-Legged Spider), and mesh-fracture cap assets.
// Models borrow resident GPU TextureHandles (`Image::borrowedTexture = true`), eliminating
// redundant texture uploads (~85% gore VRAM reduction) and centralizing GPU cleanup.

#include "ProceduralPbrTextureUtil.h"
#include "SchismProceduralTextures.h"
#include "engine/render/Model.h"
#include <array>
#include <cstdint>
#include <vector>

namespace aiverse::demo::anatomy_fps {

enum class SchismMaterialId : std::size_t {
    OrganicFlesh = 0,
    OrganicBone,
    OrganicMarrow,
    OrganicCrossSectionCap,
    BloodPool,
    BulletHole,
    ExitWound,
    WallBloodBurst,
    WallBloodStreak,
    ConcreteExterior,
    ConcreteRubbleCap,
    GlassExterior,
    GlassFrostedCap,
    MechArmor,
    MechFrame,
    MechShearedCap,
    MechReactorCore,
    MechArmorHole,
    MechOilSplat,
    SpiderChitin,
    SpiderJoint,
    SpiderIchorCap,
    SpiderIchorSplat,
    Count
};

class SchismMaterialBank final {
public:
    bool init(gfx::Device& device) {
        if (initialized_) return true;
        SchismProceduralTextures::buildAll(device, images_, slots_);
        registerOrganicMaterials();
        registerStructuralMaterials();
        registerMechMaterials();
        registerSpiderMaterials();
        initialized_ = true;
        return true;
    }

    void shutdown(gfx::Device& device) {
        for (auto& img : images_) {
            if (img.tex.valid() && !img.borrowedTexture) {
                device.destroyTexture(img.tex);
            }
            img.tex = {};
        }
        images_.clear();
        slots_ = {};
        initialized_ = false;
    }

    bool ready() const noexcept { return initialized_; }

    // Appends a material descriptor + its borrowed resident textures to `model` and
    // returns the material index inside `model.materials`.
    int bindMaterial(render::Model& model, SchismMaterialId id) const {
        const auto idx = static_cast<std::size_t>(id);
        if (idx >= templates_.size()) return 0;
        render::Material mat = templates_[idx];
        mat.baseTex = borrowTextureSlot(model, mat.baseTex);
        mat.normalTex = borrowTextureSlot(model, mat.normalTex);
        mat.mrTex = borrowTextureSlot(model, mat.mrTex);
        mat.emissiveTex = borrowTextureSlot(model, mat.emissiveTex);
        model.materials.push_back(std::move(mat));
        return static_cast<int>(model.materials.size() - 1);
    }

    static SchismMaterialId capMaterialForTag(uint32_t capSurfaceTag) noexcept {
        switch (capSurfaceTag) {
            case 1u: return SchismMaterialId::ConcreteRubbleCap;
            case 2u: return SchismMaterialId::GlassFrostedCap;
            case 3u: return SchismMaterialId::MechShearedCap;
            case 4u: return SchismMaterialId::SpiderIchorCap;
            default: return SchismMaterialId::OrganicCrossSectionCap;
        }
    }

private:
    render::Material& slot(SchismMaterialId id) noexcept {
        return templates_[static_cast<std::size_t>(id)];
    }

    int borrowTextureSlot(render::Model& model, int bankImgIdx) const {
        if (bankImgIdx < 0 || static_cast<std::size_t>(bankImgIdx) >= images_.size()) {
            return -1;
        }
        const auto& src = images_[static_cast<std::size_t>(bankImgIdx)];
        if (!src.tex.valid()) return -1;
        for (std::size_t i = 0; i < model.images.size(); ++i) {
            if (model.images[i].tex == src.tex) {
                return static_cast<int>(i);
            }
        }
        model.images.push_back(ProceduralPbrUtil::makeBorrowedImage(src));
        return static_cast<int>(model.images.size() - 1);
    }

    static void configureMaskedDecal(render::Material& mat, float cutoff = 0.42f) noexcept {
        mat.alpha = render::AlphaMode::Mask;
        mat.alphaCutoff = cutoff;
        mat.doubleSided = true;
        mat.castShadow = false;
        mat.receiveShadow = true;
    }

    void registerOrganicMaterials() {
        auto& flesh = slot(SchismMaterialId::OrganicFlesh);
        flesh.name = "schism.organic_flesh";
        flesh.baseTex = slots_.fleshAlb; flesh.normalTex = slots_.fleshNrm; flesh.mrTex = slots_.fleshMr;
        flesh.normalScale = 1.15f; flesh.roughness = 1.0f; flesh.metallic = 0.0f;
        flesh.sssStrength = 0.22f; flesh.sssColor = {0.60f, 0.05f, 0.04f};

        auto& bone = slot(SchismMaterialId::OrganicBone);
        bone.name = "schism.organic_bone";
        bone.baseTex = slots_.boneAlb; bone.normalTex = slots_.boneNrm; bone.mrTex = slots_.boneMr;
        bone.normalScale = 0.95f; bone.roughness = 1.0f; bone.metallic = 0.0f;

        auto& marrow = slot(SchismMaterialId::OrganicMarrow);
        marrow.name = "schism.organic_marrow";
        marrow.baseColor = {0.26f, 0.018f, 0.020f, 1.0f};
        marrow.baseTex = slots_.fleshAlb; marrow.normalTex = slots_.fleshNrm;
        marrow.roughness = 0.20f; marrow.metallic = 0.0f;

        auto& cap = slot(SchismMaterialId::OrganicCrossSectionCap);
        cap.name = "schism.organic_cap";
        cap.baseTex = slots_.orgCapAlb; cap.normalTex = slots_.orgCapNrm; cap.mrTex = slots_.orgCapMr;
        cap.normalScale = 1.10f; cap.roughness = 1.0f; cap.metallic = 0.0f;
        cap.sssStrength = 0.20f; cap.sssColor = {0.58f, 0.05f, 0.04f};

        auto& pool = slot(SchismMaterialId::BloodPool);
        pool.name = "schism.blood_pool";
        pool.baseColor = {0.55f, 0.032f, 0.036f, 1.0f};
        pool.baseTex = slots_.poolAlb; pool.normalTex = slots_.poolNrm;
        pool.roughness = 0.22f; pool.metallic = 0.0f;
        configureMaskedDecal(pool, 0.42f);

        auto& hole = slot(SchismMaterialId::BulletHole);
        hole.name = "schism.bullet_hole";
        hole.baseTex = slots_.holeAlb; hole.normalTex = slots_.holeNrm; hole.mrTex = slots_.holeMr;
        hole.normalScale = 1.30f; hole.roughness = 1.0f;
        configureMaskedDecal(hole, 0.44f);

        auto& exitW = slot(SchismMaterialId::ExitWound);
        exitW.name = "schism.exit_wound";
        exitW.baseTex = slots_.exitAlb; exitW.normalTex = slots_.exitNrm; exitW.mrTex = slots_.exitMr;
        exitW.normalScale = 1.30f; exitW.roughness = 1.0f;
        configureMaskedDecal(exitW, 0.44f);

        auto& burst = slot(SchismMaterialId::WallBloodBurst);
        burst.name = "schism.wall_blood_burst";
        burst.baseTex = slots_.wallBurstAlb; burst.normalTex = slots_.wallBurstNrm;
        burst.roughness = 0.20f;
        configureMaskedDecal(burst, 0.42f);

        auto& streak = slot(SchismMaterialId::WallBloodStreak);
        streak.name = "schism.wall_blood_streak";
        streak.baseTex = slots_.wallStreakAlb; streak.normalTex = slots_.wallStreakNrm;
        streak.roughness = 0.22f;
        configureMaskedDecal(streak, 0.42f);
    }

    void registerStructuralMaterials() {
        auto& conc = slot(SchismMaterialId::ConcreteExterior);
        conc.name = "schism.concrete_ext";
        conc.baseTex = slots_.concAlb; conc.normalTex = slots_.concNrm;
        conc.roughness = 0.86f; conc.metallic = 0.0f;

        auto& rubble = slot(SchismMaterialId::ConcreteRubbleCap);
        rubble.name = "schism.concrete_cap";
        rubble.baseTex = slots_.concCapAlb; rubble.normalTex = slots_.concCapNrm;
        rubble.normalScale = 1.35f; rubble.roughness = 0.92f; rubble.metallic = 0.0f;

        auto& glass = slot(SchismMaterialId::GlassExterior);
        glass.name = "schism.glass_ext";
        glass.baseColor = {0.72f, 0.88f, 0.95f, 0.30f};
        glass.roughness = 0.05f; glass.metallic = 0.0f;
        glass.alpha = render::AlphaMode::Blend; glass.doubleSided = true;
        glass.castShadow = false; glass.receiveShadow = true;
        glass.subsurface.mode = render::SubsurfaceMode::Thin;
        glass.subsurface.thinTransmission = 0.78f;
        glass.subsurface.ior = 1.52f;
        glass.subsurface.transmissionTint = {0.82f, 0.94f, 1.0f};

        auto& glassCap = slot(SchismMaterialId::GlassFrostedCap);
        glassCap.name = "schism.glass_cap";
        glassCap.baseColor = {0.85f, 0.95f, 0.99f, 0.76f};
        glassCap.normalTex = slots_.glassEdgeNrm; glassCap.normalScale = 1.25f;
        glassCap.roughness = 0.22f; glassCap.metallic = 0.0f;
        glassCap.alpha = render::AlphaMode::Blend; glassCap.doubleSided = true;
        glassCap.castShadow = false; glassCap.receiveShadow = true;
    }

    void registerMechMaterials() {
        auto& armor = slot(SchismMaterialId::MechArmor);
        armor.name = "schism.mech_armor";
        armor.baseTex = slots_.mechArmorAlb; armor.normalTex = slots_.mechArmorNrm; armor.mrTex = slots_.mechArmorMr;
        armor.normalScale = 1.10f; armor.roughness = 1.0f; armor.metallic = 1.0f;

        auto& frame = slot(SchismMaterialId::MechFrame);
        frame.name = "schism.mech_frame";
        frame.baseColor = {0.22f, 0.24f, 0.27f, 1.0f};
        frame.normalTex = slots_.mechShearNrm; frame.roughness = 0.34f; frame.metallic = 0.84f;

        auto& shear = slot(SchismMaterialId::MechShearedCap);
        shear.name = "schism.mech_sheared_cap";
        shear.baseTex = slots_.mechShearAlb; shear.normalTex = slots_.mechShearNrm;
        shear.normalScale = 1.25f; shear.roughness = 0.36f; shear.metallic = 0.78f;
        shear.emissive = {0.95f, 0.28f, 0.05f}; shear.emissiveStrength = 1.2f;

        auto& reactor = slot(SchismMaterialId::MechReactorCore);
        reactor.name = "schism.mech_reactor";
        reactor.baseColor = {0.16f, 0.65f, 0.95f, 1.0f};
        reactor.roughness = 0.18f; reactor.metallic = 0.25f;
        reactor.emissive = {0.22f, 1.10f, 1.65f}; reactor.emissiveStrength = 1.6f;

        auto& hole = slot(SchismMaterialId::MechArmorHole);
        hole.name = "schism.mech_armor_hole";
        hole.baseTex = slots_.mechHoleAlb; hole.normalTex = slots_.mechHoleNrm; hole.mrTex = slots_.mechHoleMr;
        hole.normalScale = 1.30f; hole.roughness = 1.0f; hole.metallic = 1.0f;
        configureMaskedDecal(hole, 0.45f);

        auto& oil = slot(SchismMaterialId::MechOilSplat);
        oil.name = "schism.mech_oil_splat";
        oil.baseTex = slots_.oilAlb; oil.normalTex = slots_.oilNrm;
        oil.roughness = 0.12f; oil.metallic = 0.18f;
        configureMaskedDecal(oil, 0.42f);
    }

    void registerSpiderMaterials() {
        auto& chitin = slot(SchismMaterialId::SpiderChitin);
        chitin.name = "schism.spider_chitin";
        chitin.baseTex = slots_.chitinAlb; chitin.normalTex = slots_.chitinNrm;
        chitin.normalScale = 1.15f; chitin.roughness = 0.26f; chitin.metallic = 0.14f;

        auto& joint = slot(SchismMaterialId::SpiderJoint);
        joint.name = "schism.spider_joint";
        joint.baseColor = {0.58f, 0.24f, 0.08f, 1.0f};
        joint.normalTex = slots_.chitinNrm; joint.roughness = 0.34f; joint.metallic = 0.08f;

        auto& cap = slot(SchismMaterialId::SpiderIchorCap);
        cap.name = "schism.spider_ichor_cap";
        cap.baseTex = slots_.ichorCapAlb; cap.normalTex = slots_.ichorCapNrm;
        cap.normalScale = 1.10f; cap.roughness = 0.16f; cap.metallic = 0.04f;
        cap.sssStrength = 0.20f; cap.sssColor = {0.42f, 0.72f, 0.10f};

        auto& splat = slot(SchismMaterialId::SpiderIchorSplat);
        splat.name = "schism.spider_ichor_splat";
        splat.baseTex = slots_.ichorSplatAlb; splat.normalTex = slots_.ichorSplatNrm;
        splat.roughness = 0.16f; splat.metallic = 0.04f;
        configureMaskedDecal(splat, 0.42f);
    }

    bool initialized_ = false;
    std::vector<render::Image> images_;
    SchismTextureSlots slots_{};
    std::array<render::Material, static_cast<std::size_t>(SchismMaterialId::Count)> templates_{};
};

} // namespace aiverse::demo::anatomy_fps
