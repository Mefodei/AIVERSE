#pragma once
// Procedural 3D scene builder for the 4-Bay Schism Showcase Tactical Yard:
// ground apron, 4-bay props (delegated to SofArenaBayStructures), RuntimeBuildingGenerator
// industrial warehouses, and TerraWeaveArbor botanical trees.

#include "SofArenaBayStructures.h"
#include "engine/buildings/BuildingMaterialAssets.h"
#include "engine/render/TerraWeaveModelAdapter.h"
#include "engine/toolkit/RuntimeBuildingGenerator.h"
#include "engine/world/TerraWeaveTreePresets.h"
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

namespace aiverse::demo::anatomy_fps {

struct SofArenaBuilder final {
    static constexpr float kYardMinX = -15.4f;
    static constexpr float kYardMaxX = 15.4f;
    static constexpr float kYardMinZ = -13.6f;
    static constexpr float kYardMaxZ = 15.4f;

    static void buildAll(gfx::Device& device, const std::string& stylesDir, SofArenaSceneData& out) {
        buildGroundModel(device, out);
        SofArenaBayStructures::buildCoverAndProps(device, out);
        buildProceduralBuildings(device, stylesDir, out);
        buildTerraWeaveTrees(device, out);
    }

    static void appendBoxToModel(render::Model& model, int materialIndex,
                                 render::float3 center, render::float3 size, float uvTile = 1.0f) {
        const uint32_t firstV = static_cast<uint32_t>(model.vertices.size());
        const uint32_t firstI = static_cast<uint32_t>(model.indices.size());
        SofMaterialBoxBatcher::emitBoxGeometry(model.vertices, model.indices, center, size, uvTile);
        render::Primitive prim;
        prim.material = materialIndex;
        prim.firstVertex = firstV;
        prim.vertexCount = static_cast<uint32_t>(model.vertices.size()) - firstV;
        prim.firstIndex = firstI;
        prim.indexCount = static_cast<uint32_t>(model.indices.size()) - firstI;
        model.meshes[0].primitives.push_back(prim);
    }

private:
    static void buildGroundModel(gfx::Device& device, SofArenaSceneData& out) {
        using namespace render;
        out.groundModel = std::make_unique<Model>();
        out.groundModel->path = "sof-arena/ground";
        out.groundModel->batching.autoLod = false;
        out.groundModel->meshes.push_back({"ground"});
        out.groundModel->images.push_back(SofArenaTextures::makeAsphaltTexture(256));
        out.groundModel->images.push_back(SofArenaTextures::makeGrassTexture(128));

        Material asphalt;
        asphalt.name = "sof.asphalt"; asphalt.baseColor = {1, 1, 1, 1}; asphalt.roughness = 0.86f; asphalt.baseTex = 0;
        out.groundModel->materials.push_back(asphalt);
        Material grass;
        grass.name = "sof.grass"; grass.baseColor = {1, 1, 1, 1}; grass.roughness = 0.92f; grass.baseTex = 1;
        out.groundModel->materials.push_back(grass);

        SofMaterialBoxBatcher batcher;
        batcher.add(0, {0.0f, -0.10f, 1.0f},   {36.0f, 0.20f, 34.0f},  0.22f);
        batcher.add(1, {0.0f, -0.14f, 2.0f},   {120.0f, 0.20f, 120.0f}, 0.14f);
        batcher.add(1, {-13.5f, 0.03f, 13.5f}, {4.2f, 0.06f, 4.2f},    0.40f);
        batcher.add(1, { 13.5f, 0.03f, 13.5f}, {4.2f, 0.06f, 4.2f},    0.40f);
        batcher.add(1, {-13.8f, 0.03f, -11.2f},{3.8f, 0.06f, 4.0f},    0.40f);
        batcher.add(1, { 13.8f, 0.03f, -11.2f},{3.8f, 0.06f, 4.0f},    0.40f);
        batcher.flushToModel(*out.groundModel);

        Node root;
        root.name = "ground";
        root.mesh = 0;
        out.groundModel->nodes.push_back(root);
        for (const auto& p : out.groundModel->meshes[0].primitives) {
            generateTangents(out.groundModel->vertices, out.groundModel->indices, p.firstIndex, p.indexCount);
        }
        out.groundModel->finalize();
        (void)uploadModel(device, *out.groundModel);
    }

    static std::string readTextFile(const std::filesystem::path& path) {
        std::ifstream f(path, std::ios::binary);
        if (!f) return {};
        std::ostringstream ss;
        ss << f.rdbuf();
        return ss.str();
    }

    static std::string embeddedIndustrialStyleJson() {
        return R"({
  "id": "industrial-steel",
  "name": "Industrial Tactical Warehouse",
  "materials": {
    "hull":     {"color": [0.46, 0.50, 0.54], "metallic": 0.42, "roughness": 0.52, "surfacePattern": "corrugated", "surfaceSeed": 7101, "uvScale": [0.95, 0.95], "normalScale": 0.9, "occlusionStrength": 1},
    "steel":    {"color": [0.22, 0.25, 0.29], "metallic": 0.78, "roughness": 0.42, "surfacePattern": "metal",      "surfaceSeed": 7102, "uvScale": [1.0, 1.0],   "normalScale": 0.6, "occlusionStrength": 1},
    "concrete": {"color": [0.48, 0.48, 0.46], "metallic": 0.04, "roughness": 0.86, "surfacePattern": "concrete",   "surfaceSeed": 7104, "uvScale": [0.75, 0.75], "normalScale": 0.85,"occlusionStrength": 1},
    "trim":     {"color": [0.16, 0.18, 0.20], "metallic": 0.72, "roughness": 0.44, "surfacePattern": "metal",      "surfaceSeed": 7106, "uvScale": [2.0, 2.0],   "normalScale": 0.6, "occlusionStrength": 1},
    "deck":     {"color": [0.30, 0.34, 0.39], "metallic": 0.55, "roughness": 0.50, "surfacePattern": "corrugated", "surfaceSeed": 7108, "uvScale": [1.0, 1.0],   "normalScale": 0.9, "occlusionStrength": 1},
    "glass":    {"color": [0.14, 0.21, 0.26], "metallic": 0.18, "roughness": 0.14, "surfacePattern": "glass",      "surfaceSeed": 7109, "uvScale": [2.0, 2.0],   "normalScale": 0.4, "occlusionStrength": 1},
    "glassLit": {"color": [0.58, 0.62, 0.55], "metallic": 0.10, "roughness": 0.18, "surfacePattern": "glass",      "surfaceSeed": 7110, "uvScale": [2.0, 2.0],   "normalScale": 0.4, "occlusionStrength": 1, "emissive": [0.90, 0.86, 0.66], "emissiveStrength": 1.1}
  },
  "palette": { "shell": "hull", "roof": "deck", "trim": "trim", "accent": "steel", "base": "concrete", "glass": "glass", "glassLit": "glassLit", "door": "steel" },
  "functions": {
    "workshop":   {"size": [18, 12], "height": [7.5, 9.0], "massing": "bastion", "taper": 0, "chamfer": 0.08, "roofRise": 1.8, "bands": 2, "door": {"width": 0.22, "height": 0.55, "count": 1}, "pad": 0.4, "body": "shed",  "facadeBay": 6.0, "facadeStorey": 3.8, "glazingFraction": 0.65, "profileRoofScale": 0.75},
    "hall":       {"size": [22, 14], "height": [9.0, 11.0],"massing": "bastion", "taper": 0, "chamfer": 0.08, "roofRise": 2.4, "bands": 2, "door": {"width": 0.18, "height": 0.50, "count": 2}, "pad": 0.4, "body": "gable", "facadeBay": 6.0, "facadeStorey": 4.2, "glazingFraction": 0.70, "profileRoofScale": 0.85},
    "watchtower": {"size": [8, 8],   "height": [11.5,13.5],"massing": "bastion", "taper": 0, "chamfer": 0.08, "roofRise": 0.6, "bands": 3, "door": {"width": 0.24, "height": 0.26, "count": 1}, "pad": 0.6, "body": "flat",  "facadeBay": 4.0, "facadeStorey": 3.6, "glazingFraction": 0.60, "profileRoofScale": 0.60}
  }
})";
    }

    static void buildProceduralBuildings(gfx::Device& device, const std::string& stylesDir, SofArenaSceneData& out) {
        using namespace lib::systems;
        RuntimeBuildingGenerator gen;
        std::string err;
        std::string styleJson = stylesDir.empty() ? std::string{} : readTextFile(std::filesystem::path(stylesDir) / "industrial-steel.json");
        if (styleJson.empty() || !gen.registerStyleJson(styleJson, &err)) (void)gen.registerStyleJson(embeddedIndustrialStyleJson(), &err);

        bool hasModern = false;
        if (!stylesDir.empty()) {
            const std::string modernJson = readTextFile(std::filesystem::path(stylesDir) / "modern.json");
            if (!modernJson.empty() && gen.registerStyleJson(modernJson, &err)) hasModern = true;
        }

        BuildingSurfaceCache surfaceCache;
        struct Spec { const char* style; const char* func; uint64_t seed; StructureSize size; render::float3 pos; float yaw; };
        const Spec specs[5] = {
            {"industrial-steel", "hall",       101u, {26.0f, 9.5f, 12.0f}, {-13.0f, 0.0f, 21.0f}, 0.0f},
            {"industrial-steel", "watchtower", 202u, { 7.0f, 13.0f, 7.0f}, { 22.5f, 0.0f, 21.5f}, 0.0f},
            {hasModern ? "modern" : "industrial-steel", hasModern ? "residence" : "workshop", 303u, {11.0f, 11.5f, 22.0f}, {-33.5f, 0.0f, -10.0f}, 0.0f},
            {"industrial-steel", "workshop",   404u, {11.0f, 9.0f, 20.0f}, { 23.0f, 0.0f, -9.0f}, 0.0f},
            {hasModern ? "modern" : "industrial-steel", hasModern ? "workshop" : "hall", 505u, {28.0f, 9.5f, 10.0f}, {-14.0f, 0.0f, -29.0f}, 0.0f}
        };
        for (std::size_t i = 0; i < 5; ++i) {
            RuntimeBuildingRequest req{specs[i].style, specs[i].func, specs[i].seed, specs[i].size};
            const RuntimeBuildingResult res = gen.generate(req);
            if (!res) continue;
            std::string bindErr;
            auto model = building::runtimeTexturedBuildingModel(res.building, {}, "sof-building-" + std::to_string(i), &bindErr, &surfaceCache);
            if (!model) model = building::runtimeBuildingModel(res.building, "sof-building-" + std::to_string(i));
            if (!model) continue;
            render::generateTangents(model->vertices, model->indices, 0, static_cast<uint32_t>(model->indices.size()));
            model->finalize();
            if (render::uploadModel(device, *model)) {
                out.buildings.push_back({std::move(model), render::mat4::translate(specs[i].pos) * render::mat4::rotateY(specs[i].yaw)});
            }
        }
    }

    static void buildTerraWeaveTrees(gfx::Device& device, SofArenaSceneData& out) {
        using namespace terraweave;
        struct SpeciesCfg { const char* name; uint64_t seed; bool conifer; };
        static constexpr SpeciesCfg kSpecies[3] = {{"oak", 4101u, false}, {"pine", 4202u, true}, {"birch", 4303u, false}};
        for (std::size_t i = 0; i < 3; ++i) {
            const TreePreset* preset = findBotanicalPreset(kSpecies[i].name);
            if (!preset) continue;
            ArborMeshSettings cfg;
            cfg.radialSegments = 8; cfg.doubleSidedLeaves = true; cfg.leafPlanes = 2;
            cfg.naturalConifer = kSpecies[i].conifer; cfg.naturalBroadleaf = !kSpecies[i].conifer;
            cfg.organicBranches = true; cfg.trunkFlare = true;
            std::unique_ptr<render::Model> model;
            try { model = makeArborModel(preset->profile, kSpecies[i].seed, cfg); }
            catch (const std::exception&) {
                ArborMeshSettings fb; fb.radialSegments = 6; fb.doubleSidedLeaves = true;
                model = makeArborModel(preset->profile, kSpecies[i].seed, fb);
            }
            if (!model) continue;
            model->images.push_back(SofArenaTextures::makeBarkTexture(128));
            model->images.push_back(SofArenaTextures::makeFoliageCutoutTexture(128, kSpecies[i].conifer, 900u + uint32_t(i) * 31u));
            if (model->materials.size() >= 2) {
                model->materials[0].baseColor = {1, 1, 1, 1}; model->materials[0].baseTex = 0; model->materials[0].roughness = 0.90f;
                model->materials[1].baseColor = {1, 1, 1, 1}; model->materials[1].baseTex = 1;
                model->materials[1].alpha = render::AlphaMode::Mask; model->materials[1].alphaCutoff = 0.42f;
                model->materials[1].doubleSided = true; model->materials[1].roughness = 0.82f;
            }
            if (render::uploadModel(device, *model)) out.treeModels.push_back(std::move(model));
        }
        if (out.treeModels.empty()) return;

        struct Spot { std::size_t kind; render::float3 pos; float scale; float yaw; };
        static constexpr Spot kSpots[8] = {
            {0, {-13.4f, 0.0f,  13.2f}, 0.48f, 0.4f}, {1, { 13.4f, 0.0f,  13.2f}, 0.46f, 1.2f},
            {2, {-13.6f, 0.0f, -11.0f}, 0.48f, 2.1f}, {0, { 13.6f, 0.0f, -11.0f}, 0.46f, 0.9f},
            {1, {-22.0f, 0.0f,  21.5f}, 0.68f, 1.7f}, {2, {-22.0f, 0.0f, -19.5f}, 0.64f, 2.8f},
            {1, { 22.0f, 0.0f, -19.0f}, 0.64f, 1.5f}, {0, { -1.5f, 0.0f,  38.0f}, 0.78f, 2.4f}
        };
        for (const auto& s : kSpots) {
            out.treePlacements.push_back({
                s.kind % out.treeModels.size(),
                render::mat4::translate(s.pos) * render::mat4::rotateY(s.yaw) * render::mat4::scale({s.scale, s.scale, s.scale})
            });
            if (s.pos.x > kYardMinX && s.pos.x < kYardMaxX && s.pos.z > kYardMinZ && s.pos.z < kYardMaxZ) {
                out.solids.push_back({{s.pos.x - 0.45f, 0.0f, s.pos.z - 0.45f}, {s.pos.x + 0.45f, 3.8f, s.pos.z + 0.45f}, false});
            }
        }
    }
};

} // namespace aiverse::demo::anatomy_fps
