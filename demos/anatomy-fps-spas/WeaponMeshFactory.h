#pragma once
// Procedural multi-node PBR weapon viewmodel factory for the 5-weapon Schism Armory:
//   - [1] 5.56 Tactical Carbine | [2]/[3] SPAS-12 Combat Shotgun | [4] M67 Frag Grenade
//   - [5] Schism Plasma Plane-Cutter | plus muzzle flash, shell casings, and laser ribbon FX.

#include "WeaponPbrMaterialUtil.h"
#include <memory>
#include <string>

namespace aiverse::demo::anatomy_fps {

struct Spas12RigModel {
    std::unique_ptr<render::Model> model;
    int receiverNode = 0;
    int forendNode = 1;
    int boltNode = 2;
    int buckShellNode = 3;
    int slugShellNode = 4;
    render::float3 muzzleLocal{0.0f, 0.025f, -0.56f};
    render::float3 ejectionLocal{0.028f, 0.012f, -0.05f};
};

struct CarbineRigModel {
    std::unique_ptr<render::Model> model;
    int bodyNode = 0;
    int boltNode = 1;
    int magNode = 2;
    render::float3 muzzleLocal{0.0f, 0.018f, -0.54f};
    render::float3 ejectionLocal{0.024f, 0.016f, -0.04f};
};

struct GrenadeRigModel {
    std::unique_ptr<render::Model> model;
    int bodyNode = 0;
    int pinNode = 1;
};

struct SlicerRigModel {
    std::unique_ptr<render::Model> model;
    int chassisNode = 0;
    int emitterHeadNode = 1;
    render::float3 muzzleLocal{0.0f, 0.012f, -0.34f};
};

struct WeaponMeshFactory final {
    static constexpr float kPi = WeaponPbrMaterialUtil::kPi;

    static Spas12RigModel buildSpas12(gfx::Device& device) {
        using U = WeaponPbrMaterialUtil;
        Spas12RigModel out;
        auto m = std::make_unique<render::Model>();
        m->path = "armory/spas12-pbr";
        U::addWeaponTextureSet(*m);

        const int matPark   = U::addMat(*m, "spas.steel.parkerized", {0.065f, 0.070f, 0.078f, 1.0f}, 0.86f, 0.42f, 0, 1, 2);
        const int matBarrel = U::addMat(*m, "spas.steel.barrel",     {0.045f, 0.048f, 0.054f, 1.0f}, 0.90f, 0.34f, 0, 1, 2);
        const int matPoly   = U::addMat(*m, "spas.polymer",          {0.032f, 0.034f, 0.038f, 1.0f}, 0.05f, 0.80f, 3, 4, 5);
        const int matChrome = U::addMat(*m, "spas.bolt.chrome",      {0.46f,  0.48f,  0.52f,  1.0f}, 0.94f, 0.24f, 0, 1, 2);
        const int matSight  = U::addMat(*m, "spas.sight.tritium",    {1.0f,   0.38f,  0.08f,  1.0f}, 0.0f,  0.25f, -1, -1, -1, {1.0f, 0.32f, 0.04f}, 2.4f);
        const int matBuck   = U::addMat(*m, "spas.shell.buck",       {0.58f,  0.04f,  0.04f,  1.0f}, 0.08f, 0.45f, -1, -1, -1);
        const int matSlug   = U::addMat(*m, "spas.shell.slug",       {0.08f,  0.34f,  0.10f,  1.0f}, 0.08f, 0.45f, -1, -1, -1);
        const int matBrass  = U::addMat(*m, "spas.shell.brass",      {0.76f,  0.58f,  0.20f,  1.0f}, 0.92f, 0.26f, 0, 1, 2);

        m->meshes.push_back({"spas.receiver"});
        m->meshes.push_back({"spas.forend"});
        m->meshes.push_back({"spas.bolt"});
        m->meshes.push_back({"spas.shell.r"});
        m->meshes.push_back({"spas.shell.g"});

        // Receiver, perforated heatshield, barrel, magazine tube, grip, folded stock, sights
        U::appendBox(*m, 0, matPark,   {0.0f, 0.002f, -0.02f}, {0.046f, 0.064f, 0.245f});
        U::appendBox(*m, 0, matPark,   {0.0f, 0.036f, -0.02f}, {0.034f, 0.010f, 0.235f});
        U::appendBox(*m, 0, matBarrel, {0.022f, 0.004f, -0.042f}, {0.005f, 0.022f, 0.072f});
        U::appendBox(*m, 0, matPark,   {-0.022f, 0.026f, -0.305f}, {0.006f, 0.028f, 0.34f});
        U::appendBox(*m, 0, matPark,   { 0.022f, 0.026f, -0.305f}, {0.006f, 0.028f, 0.34f});
        U::appendBox(*m, 0, matPark,   { 0.0f,   0.040f, -0.305f}, {0.048f, 0.006f, 0.34f});
        for (int rib = 0; rib < 7; ++rib) {
            U::appendBox(*m, 0, matPark, {0.0f, 0.025f, -0.155f - float(rib) * 0.048f}, {0.050f, 0.030f, 0.013f});
        }
        U::appendCylinderZ(*m, 0, matBarrel, {0.0f,  0.024f, -0.345f}, 0.0125f, 0.43f, 16, true);
        U::appendCylinderZ(*m, 0, matPark,   {0.0f,  0.024f, -0.545f}, 0.0145f, 0.030f, 16, true);
        U::appendCylinderZ(*m, 0, matBarrel, {0.0f, -0.008f, -0.315f}, 0.0115f, 0.39f, 14, true);
        U::appendBox(*m, 0, matPark, {0.0f,  0.008f, -0.495f}, {0.022f, 0.042f, 0.018f});
        U::appendBox(*m, 0, matPoly, {0.0f, -0.068f,  0.072f}, {0.034f, 0.095f, 0.042f});
        U::appendBox(*m, 0, matPark, {0.0f, -0.042f,  0.006f}, {0.018f, 0.028f, 0.056f});
        U::appendBox(*m, 0, matPark, {-0.019f, 0.052f, -0.015f}, {0.006f, 0.009f, 0.25f});
        U::appendBox(*m, 0, matPark, { 0.019f, 0.052f, -0.015f}, {0.006f, 0.009f, 0.25f});
        U::appendBox(*m, 0, matPark, { 0.0f,   0.054f,  0.112f}, {0.044f, 0.022f, 0.018f});
        U::appendBox(*m, 0, matPark, {-0.012f, 0.049f,  0.065f}, {0.005f, 0.016f, 0.014f});
        U::appendBox(*m, 0, matPark, { 0.012f, 0.049f,  0.065f}, {0.005f, 0.016f, 0.014f});
        U::appendBox(*m, 0, matSight,{ 0.0f,   0.048f, -0.515f}, {0.006f, 0.015f, 0.010f});

        // Sliding pump forend, chrome bolt, and red/green chambered shells
        U::appendBox(*m, 1, matPoly, {0.0f, -0.011f, -0.295f}, {0.048f, 0.042f, 0.175f});
        for (int g = 0; g < 6; ++g) {
            U::appendBox(*m, 1, matPark, {0.0f, -0.011f, -0.365f + float(g) * 0.027f}, {0.052f, 0.036f, 0.007f});
        }
        U::appendBox(*m, 1, matChrome, {-0.021f, -0.008f, -0.175f}, {0.004f, 0.008f, 0.11f});
        U::appendBox(*m, 1, matChrome, { 0.021f, -0.008f, -0.175f}, {0.004f, 0.008f, 0.11f});
        U::appendBox(*m, 2, matChrome, {0.021f, 0.004f, -0.044f}, {0.008f, 0.018f, 0.062f});
        U::appendCylinderZ(*m, 3, matBuck,  {0.022f, 0.004f, -0.048f}, 0.008f, 0.044f, 10, true);
        U::appendCylinderZ(*m, 3, matBrass, {0.022f, 0.004f, -0.022f}, 0.0085f, 0.014f, 10, true);
        U::appendCylinderZ(*m, 4, matSlug,  {0.022f, 0.004f, -0.048f}, 0.008f, 0.044f, 10, true);
        U::appendCylinderZ(*m, 4, matBrass, {0.022f, 0.004f, -0.022f}, 0.0085f, 0.014f, 10, true);

        U::attachHierarchyNodes(*m, 5);
        if (U::finalizeAndUpload(device, *m)) out.model = std::move(m);
        return out;
    }

    static CarbineRigModel buildCarbine(gfx::Device& device) {
        using U = WeaponPbrMaterialUtil;
        CarbineRigModel out;
        auto m = std::make_unique<render::Model>();
        m->path = "armory/carbine-556-pbr";
        U::addWeaponTextureSet(*m);

        const int matAnod   = U::addMat(*m, "carbine.anodized", {0.055f, 0.060f, 0.068f, 1.0f}, 0.84f, 0.34f, 0, 1, 2);
        const int matBarrel = U::addMat(*m, "carbine.barrel",   {0.038f, 0.040f, 0.045f, 1.0f}, 0.90f, 0.32f, 0, 1, 2);
        const int matPoly   = U::addMat(*m, "carbine.polymer",  {0.042f, 0.046f, 0.040f, 1.0f}, 0.05f, 0.78f, 3, 4, 5);
        const int matFde    = U::addMat(*m, "carbine.fde",      {0.22f,  0.18f,  0.13f,  1.0f}, 0.38f, 0.54f, 0, 1, 2);
        const int matBolt   = U::addMat(*m, "carbine.bolt",     {0.34f,  0.36f,  0.40f,  1.0f}, 0.92f, 0.26f, 0, 1, 2);
        const int matDot    = U::addMat(*m, "carbine.reddot",   {1.0f,   0.10f,  0.08f,  1.0f}, 0.0f,  0.20f, -1, -1, -1, {1.0f, 0.08f, 0.06f}, 3.6f);

        m->meshes.push_back({"carbine.body"});
        m->meshes.push_back({"carbine.bolt"});
        m->meshes.push_back({"carbine.mag"});

        U::appendBox(*m, 0, matAnod,   {0.0f,  0.008f, -0.02f}, {0.038f, 0.056f, 0.21f});
        U::appendBox(*m, 0, matAnod,   {0.0f,  0.040f, -0.14f}, {0.024f, 0.009f, 0.44f});
        U::appendBox(*m, 0, matAnod,   {0.0f,  0.015f, -0.26f}, {0.040f, 0.044f, 0.26f});
        U::appendBox(*m, 0, matFde,    {-0.022f, 0.015f, -0.26f}, {0.005f, 0.022f, 0.21f});
        U::appendBox(*m, 0, matFde,    { 0.022f, 0.015f, -0.26f}, {0.005f, 0.022f, 0.21f});
        U::appendCylinderZ(*m, 0, matBarrel, {0.0f, 0.018f, -0.45f}, 0.0085f, 0.16f, 14, true);
        U::appendCylinderZ(*m, 0, matAnod,   {0.0f, 0.018f, -0.525f}, 0.0115f, 0.042f, 14, true);
        U::appendBox(*m, 0, matAnod,   { 0.0f,   0.049f, -0.03f}, {0.034f, 0.010f, 0.072f});
        U::appendBox(*m, 0, matAnod,   {-0.016f, 0.067f, -0.03f}, {0.005f, 0.030f, 0.068f});
        U::appendBox(*m, 0, matAnod,   { 0.016f, 0.067f, -0.03f}, {0.005f, 0.030f, 0.068f});
        U::appendBox(*m, 0, matAnod,   { 0.0f,   0.082f, -0.03f}, {0.036f, 0.005f, 0.068f});
        U::appendSphere(*m, 0, matDot, { 0.0f,   0.066f, -0.03f}, 0.0022f, 6, 8);
        U::appendBox(*m, 0, matPoly,   {0.0f, -0.062f,  0.048f}, {0.030f, 0.088f, 0.036f});
        U::appendBox(*m, 0, matPoly,   {0.0f, -0.024f, -0.255f}, {0.024f, 0.038f, 0.072f});
        U::appendCylinderZ(*m, 0, matAnod, {0.0f, 0.016f, 0.125f}, 0.014f, 0.095f, 12, true);

        U::appendBox(*m, 1, matBolt, {0.018f, 0.016f, -0.032f}, {0.007f, 0.014f, 0.056f});
        U::appendBox(*m, 2, matAnod, {0.0f, -0.074f, -0.078f}, {0.024f, 0.118f, 0.054f});
        U::appendBox(*m, 2, matFde,  {0.0f, -0.134f, -0.082f}, {0.026f, 0.014f, 0.058f});

        U::attachHierarchyNodes(*m, 3);
        if (U::finalizeAndUpload(device, *m)) out.model = std::move(m);
        return out;
    }

    static GrenadeRigModel buildGrenade(gfx::Device& device) {
        using U = WeaponPbrMaterialUtil;
        GrenadeRigModel out;
        auto m = std::make_unique<render::Model>();
        m->path = "armory/m67-grenade-pbr";
        U::addWeaponTextureSet(*m);

        const int matOlive = U::addMat(*m, "grenade.olive", {0.13f, 0.18f, 0.10f, 1.0f}, 0.34f, 0.62f, 3, 4, 5);
        const int matSteel = U::addMat(*m, "grenade.steel", {0.26f, 0.28f, 0.31f, 1.0f}, 0.86f, 0.38f, 0, 1, 2);
        const int matBrass = U::addMat(*m, "grenade.brass", {0.82f, 0.64f, 0.22f, 1.0f}, 0.92f, 0.26f, 0, 1, 2);
        const int matBand  = U::addMat(*m, "grenade.band",  {0.78f, 0.64f, 0.12f, 1.0f}, 0.15f, 0.55f, -1, -1, -1);

        m->meshes.push_back({"grenade.body"});
        m->meshes.push_back({"grenade.pin"});

        U::appendSphere(*m, 0, matOlive, {0.0f, 0.0f, 0.0f}, 0.044f, 12, 18);
        U::appendBox(*m, 0, matBand,  {0.0f, 0.039f, 0.0f}, {0.036f, 0.007f, 0.036f});
        U::appendBox(*m, 0, matSteel, {0.0f, 0.052f, 0.0f}, {0.022f, 0.024f, 0.022f});
        U::appendBox(*m, 0, matSteel, {0.032f, 0.026f, 0.0f}, {0.010f, 0.072f, 0.018f});
        U::appendBox(*m, 1, matBrass, {-0.026f, 0.056f, 0.0f}, {0.024f, 0.005f, 0.005f});
        U::appendBox(*m, 1, matBrass, {-0.038f, 0.056f, 0.012f}, {0.005f, 0.022f, 0.005f});
        U::appendBox(*m, 1, matBrass, {-0.038f, 0.056f, -0.012f}, {0.005f, 0.022f, 0.005f});
        U::appendBox(*m, 1, matBrass, {-0.038f, 0.067f, 0.0f}, {0.005f, 0.005f, 0.026f});
        U::appendBox(*m, 1, matBrass, {-0.038f, 0.045f, 0.0f}, {0.005f, 0.005f, 0.026f});

        U::attachHierarchyNodes(*m, 2);
        if (U::finalizeAndUpload(device, *m)) out.model = std::move(m);
        return out;
    }

    static SlicerRigModel buildSlicer(gfx::Device& device) {
        using U = WeaponPbrMaterialUtil;
        SlicerRigModel out;
        auto m = std::make_unique<render::Model>();
        m->path = "armory/schism-slicer-pbr";
        U::addWeaponTextureSet(*m);

        const int matTi      = U::addMat(*m, "slicer.titanium", {0.22f, 0.25f, 0.29f, 1.0f}, 0.85f, 0.34f, 0, 1, 2);
        const int matChassis = U::addMat(*m, "slicer.chassis",  {0.06f, 0.07f, 0.09f, 1.0f}, 0.55f, 0.50f, 3, 4, 5);
        const int matAmber   = U::addMat(*m, "slicer.amber",    {0.85f, 0.52f, 0.08f, 1.0f}, 0.25f, 0.45f, -1, -1, -1);
        const int matPlasma  = U::addMat(*m, "slicer.plasma",   {0.25f, 0.94f, 1.00f, 1.0f}, 0.0f,  0.12f, -1, -1, -1, {0.14f, 0.88f, 1.00f}, 4.2f);

        m->meshes.push_back({"slicer.chassis"});
        m->meshes.push_back({"slicer.head"});

        U::appendBox(*m, 0, matChassis, {0.0f, 0.002f, -0.04f}, {0.056f, 0.064f, 0.21f});
        U::appendBox(*m, 0, matTi,      {0.0f, 0.036f, -0.05f}, {0.040f, 0.012f, 0.17f});
        U::appendBox(*m, 0, matAmber,   {-0.029f, 0.010f, -0.06f}, {0.004f, 0.014f, 0.12f});
        U::appendBox(*m, 0, matAmber,   { 0.029f, 0.010f, -0.06f}, {0.004f, 0.014f, 0.12f});
        U::appendCylinderZ(*m, 0, matPlasma, {0.0f, 0.014f, -0.09f}, 0.015f, 0.09f, 12, true);
        U::appendBox(*m, 0, matChassis, {0.0f, -0.065f, 0.025f}, {0.034f, 0.090f, 0.042f});

        U::appendCylinderZ(*m, 1, matTi, {0.0f, 0.012f, -0.175f}, 0.026f, 0.055f, 16, true);
        U::appendBox(*m, 1, matTi,     {-0.058f, 0.012f, -0.255f}, {0.016f, 0.018f, 0.145f});
        U::appendBox(*m, 1, matTi,     { 0.058f, 0.012f, -0.255f}, {0.016f, 0.018f, 0.145f});
        U::appendBox(*m, 1, matAmber,  {-0.067f, 0.012f, -0.280f}, {0.004f, 0.012f, 0.065f});
        U::appendBox(*m, 1, matAmber,  { 0.067f, 0.012f, -0.280f}, {0.004f, 0.012f, 0.065f});
        U::appendBox(*m, 1, matPlasma, { 0.0f,   0.012f, -0.312f}, {0.104f, 0.0045f, 0.008f});

        U::attachHierarchyNodes(*m, 2);
        if (U::finalizeAndUpload(device, *m)) out.model = std::move(m);
        return out;
    }

    static ExternalWeaponOverride tryLoadExternalGlb(gfx::Device& device, const std::string& modelPath) {
        return WeaponPbrMaterialUtil::tryLoadExternalGlb(device, modelPath);
    }

    static render::Mesh buildMuzzleFlashMesh(gfx::Device& device) {
        using namespace render;
        MeshBuilder flash;
        flash.color(rgba(255, 244, 195, 255)).sphere({0.0f, 0.0f, -0.02f}, 0.024f, 6, 8);
        flash.color(rgba(255, 195, 72, 255)).box({0.0f, 0.0f, -0.085f}, {0.010f, 0.082f, 0.13f});
        flash.color(rgba(255, 195, 72, 255)).box({0.0f, 0.0f, -0.085f}, {0.082f, 0.010f, 0.13f});
        flash.color(rgba(255, 140, 38, 255)).transform(mat4::rotateZ(0.785398f)).box({0.0f, 0.0f, -0.072f}, {0.008f, 0.068f, 0.105f});
        flash.transform(mat4::rotateZ(-0.785398f)).box({0.0f, 0.0f, -0.072f}, {0.008f, 0.068f, 0.105f});
        return flash.upload(device);
    }

    static render::Mesh buildShellCasingMesh(gfx::Device& device) {
        render::MeshBuilder sh;
        sh.color(render::rgba(255, 255, 255, 255)).box({0.0f, 0.0f, 0.0f}, {0.014f, 0.014f, 0.048f});
        return sh.upload(device);
    }

    static render::Mesh buildSlicerLaserRibbonMesh(gfx::Device& device) {
        render::MeshBuilder beam;
        beam.color(render::rgba(70, 240, 255, 255)).box({0.0f, 0.0f, -1.65f}, {0.58f, 0.003f, 3.10f});
        beam.color(render::rgba(180, 252, 255, 255)).box({0.0f, 0.0f, -1.65f}, {0.010f, 0.005f, 3.12f});
        return beam.upload(device);
    }
};

} // namespace aiverse::demo::anatomy_fps
