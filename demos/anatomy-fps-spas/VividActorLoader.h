#pragma once
// Skinned VividActors loader, MakeHuman shoe-hem hygiene, procedural VIVID fallback,
// and CMU MotionBuilder BVH mocap retargeting for the Schism anatomy demo.
// Anatomy-zone slicing lives in VividMeshSlicer.h (included below so callers keep all symbols).

#include "VividEnemyTypes.h"
#include "VividMeshSlicer.h"
#include "engine/character/vivid/HumanAppearance.h"
#include "engine/character/vivid/HumanFaceShape.h"
#include "engine/character/vivid/HumanHairFringe.h"
#include "engine/render/BvhWalkRetarget.h"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <memory>
#include <string>
#include <vector>

namespace aiverse::demo::anatomy_fps {

namespace vivid_loader_detail {

inline bool readActorBinaryFile(const std::string& path, std::string& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    f.seekg(0, std::ios::end);
    const auto sz = f.tellg();
    if (sz < 0) return false;
    out.resize(static_cast<std::size_t>(sz));
    f.seekg(0, std::ios::beg);
    if (sz > 0) f.read(out.data(), sz);
    return static_cast<bool>(f);
}

inline bool isWoundableMaterialName(const std::string& name) noexcept {
    return name == "Skin" || name == "Outfit" || name == "Shoes";
}

inline void applyVividActorsAppearance(render::Model& model, const VividArchetypeSpec& spec) {
    using namespace render;
    vivid::addHumanHairFringes(model, [](const Material& m) {
        return m.alpha == AlphaMode::Mask &&
               (m.name == "Hair" || m.name == "Brows" || m.name == "Lashes");
    });

    if (spec.actorIdentity && spec.actorIdentity[0] != '\0') {
        vivid::HumanFaceShape shape;
        shape.meshes = {"VividHead"};
        shape.identities[spec.actorIdentity] = 1.0f;
        try {
            vivid::applyHumanFaceShape(model, shape);
        } catch (const std::exception& ex) {
            std::cerr << "[anatomy-fps-spas] applyHumanFaceShape note: " << ex.what() << "\n";
        }
    }

    vivid::HumanAppearance look;
    auto bindRole = [&](const char* matName, const char* role) {
        if (model.findMaterial(matName) >= 0) look.materials[matName] = role;
    };
    bindRole("Skin", "skin"); bindRole("Eyes", "eyes"); bindRole("Brows", "brows");
    bindRole("Lashes", "lashes"); bindRole("Teeth", "teeth"); bindRole("Tongue", "oral");
    bindRole("Hair", "hair"); bindRole("Outfit", "cloth"); bindRole("Shoes", "cloth");

    look.values["skin.roughness"] = 0.56f; look.values["skin.scatter"] = 0.85f; look.values["skin.normal"] = 1.05f;
    look.values["eyes.roughness"] = 0.36f; look.values["eyes.tearFilm"] = 0.47f; look.values["eyes.irisSize"] = 0.103f;
    look.values["eyes.pupilSize"] = 0.038f; look.values["eyes.scleraLightness"] = 0.53f; look.values["eyes.scleraDetail"] = 0.31f;
    look.values["eyes.redness"] = 0.18f; look.values["eyes.lidShadow"] = 0.69f; look.values["eyes.bakedIris"] = 1.0f;
    look.values["hair.melanin"] = spec.hairMelanin; look.values["hair.gray"] = spec.hairGray; look.values["hair.diffuseDetail"] = 0.90f;
    look.values["brows.melanin"] = std::min(1.0f, spec.hairMelanin + 0.1f); look.values["brows.gray"] = spec.hairGray;
    look.values["cloth.tintR"] = spec.clothTint[0]; look.values["cloth.tintG"] = spec.clothTint[1];
    look.values["cloth.tintB"] = spec.clothTint[2]; look.values["cloth.roughness"] = 0.86f;
    try {
        vivid::applyHumanAppearance(model, look);
        vivid::syncHumanHairFringes(model.materials, vivid::HairCardLayout::FittedQuarterAtlas);
    } catch (const std::exception& ex) {
        std::cerr << "[anatomy-fps-spas] applyHumanAppearance note: " << ex.what() << "\n";
    }
}

// Enables per-vertex alpha cutouts + blood tinting on Skin/Outfit/Shoes and snapshots CPU
// baseVertices/woundableVertexMask BEFORE uploadModel() releases CPU vertex storage.
inline void configureWoundableSurfaceMaterials(render::Model& model, VividModelBundle& bundle) {
    for (auto& mat : model.materials) {
        if (isWoundableMaterialName(mat.name)) {
            mat.alpha = render::AlphaMode::Mask;
            mat.alphaCutoff = 0.5f;
            mat.vertexColors = true;
            mat.vertexOcclusion = false;
            mat.doubleSided = true;
        }
    }

    bundle.baseVertices = model.vertices;
    for (auto& v : bundle.baseVertices) v.color = 0xffffffffu;
    for (auto& v : model.vertices) v.color = 0xffffffffu;

    bundle.woundableVertexMask.assign(bundle.baseVertices.size(), 0u);
    for (const auto& mesh : model.meshes) {
        for (const auto& prim : mesh.primitives) {
            if (prim.material < 0 || static_cast<std::size_t>(prim.material) >= model.materials.size()) continue;
            if (!isWoundableMaterialName(model.materials[static_cast<std::size_t>(prim.material)].name)) continue;
            if (prim.firstIndex + prim.indexCount > model.indices.size()) continue;
            for (uint32_t i = 0; i < prim.indexCount; ++i) {
                const uint32_t vi = model.indices[prim.firstIndex + i];
                if (vi < bundle.woundableVertexMask.size()) bundle.woundableVertexMask[vi] = 1u;
            }
        }
    }
}

inline void compileMorphRoutes(const render::Model& model, VividModelBundle& bundle) {
    const auto routes = vivid::namedMorphRoutes(model);
    if (routes.empty()) return;
    try {
        bundle.morphBinding = vivid::MorphBinding::compile(model, routes);
    } catch (const std::exception&) {
    }
}

inline constexpr float kShoeCuffStartFraction = 0.50f;
inline constexpr float kMaxShoeInsetMeters = 0.015f;
inline constexpr float kShoeInsetRadiusFactor = 0.22f;
inline constexpr uint32_t kMinTrouserAnkleVerts = 16u;

inline bool tagShoeAndOutfitVertices(const render::Model& model,
                                     std::vector<uint8_t>& isShoeVert,
                                     std::vector<uint8_t>& isOutfitVert,
                                     float& shoeMinY,
                                     float& shoeMaxY) {
    bool hasShoe = false;
    bool hasOutfit = false;
    for (const auto& mesh : model.meshes) {
        for (const auto& prim : mesh.primitives) {
            if (prim.material < 0 || static_cast<std::size_t>(prim.material) >= model.materials.size()) continue;
            const std::string& mName = model.materials[static_cast<std::size_t>(prim.material)].name;
            const bool isShoe = (mName == "Shoes");
            const bool isOutfit = (mName == "Outfit");
            if ((!isShoe && !isOutfit) || prim.firstIndex + prim.indexCount > model.indices.size()) continue;
            for (uint32_t i = 0; i < prim.indexCount; ++i) {
                const uint32_t vi = model.indices[prim.firstIndex + i];
                if (vi >= model.vertices.size()) continue;
                if (isShoe) {
                    isShoeVert[vi] = 1u;
                    shoeMinY = std::min(shoeMinY, model.vertices[vi].pos.y);
                    shoeMaxY = std::max(shoeMaxY, model.vertices[vi].pos.y);
                    hasShoe = true;
                } else {
                    isOutfitVert[vi] = 1u;
                    hasOutfit = true;
                }
            }
        }
    }
    return hasShoe && hasOutfit && (shoeMaxY - shoeMinY) >= 0.04f;
}

inline void computeTrouserAnkleCenters(const render::Model& model,
                                       const std::vector<uint8_t>& isOutfitVert,
                                       float cuffStartY,
                                       float shoeMaxY,
                                       render::float3 (&ankleCenter)[2],
                                       uint32_t (&ankleCount)[2]) noexcept {
    for (std::size_t i = 0; i < model.vertices.size(); ++i) {
        if (!isOutfitVert[i]) continue;
        const render::float3 p = model.vertices[i].pos;
        if (p.y < cuffStartY - 0.02f || p.y > shoeMaxY + 0.06f) continue;
        const int side = (p.x >= 0.0f) ? 0 : 1;
        ankleCenter[side] += p;
        ++ankleCount[side];
    }
    for (int s = 0; s < 2; ++s) {
        if (ankleCount[s] > 0u) ankleCenter[s] = ankleCenter[s] * (1.0f / static_cast<float>(ankleCount[s]));
    }
}

} // namespace vivid_loader_detail

// Prevents hidden upper shoe-lining cuffs from poking through MakeHuman trouser hems.
inline void fixShoeTrouserPokeThrough(render::Model& model) {
    using namespace vivid_loader_detail;
    if (model.vertices.empty() || model.indices.empty()) return;

    std::vector<uint8_t> isShoeVert(model.vertices.size(), 0u);
    std::vector<uint8_t> isOutfitVert(model.vertices.size(), 0u);
    float shoeMinY = std::numeric_limits<float>::max();
    float shoeMaxY = std::numeric_limits<float>::lowest();
    if (!tagShoeAndOutfitVertices(model, isShoeVert, isOutfitVert, shoeMinY, shoeMaxY)) return;

    const float cuffStartY = shoeMinY + (shoeMaxY - shoeMinY) * kShoeCuffStartFraction;
    render::float3 ankleCenter[2]{{0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}};
    uint32_t ankleCount[2]{0u, 0u};
    computeTrouserAnkleCenters(model, isOutfitVert, cuffStartY, shoeMaxY, ankleCenter, ankleCount);

    const float cuffSpan = std::max(0.02f, shoeMaxY - cuffStartY);
    for (std::size_t i = 0; i < model.vertices.size(); ++i) {
        if (!isShoeVert[i] || model.vertices[i].pos.y <= cuffStartY) continue;
        auto& v = model.vertices[i];
        const int side = (v.pos.x >= 0.0f) ? 0 : 1;
        if (ankleCount[side] < kMinTrouserAnkleVerts) continue;
        const float t = std::clamp((v.pos.y - cuffStartY) / cuffSpan, 0.0f, 1.0f);
        const float dx = v.pos.x - ankleCenter[side].x;
        const float dz = v.pos.z - ankleCenter[side].z;
        const float rad = std::hypot(dx, dz);
        if (rad > 0.015f) {
            const float inset = std::min(rad * kShoeInsetRadiusFactor, kMaxShoeInsetMeters) * t;
            v.pos.x -= (dx / rad) * inset;
            v.pos.z -= (dz / rad) * inset;
        }
    }
}

inline void retargetBundleMocap(VividModelBundle& bundle,
                                const VividMocapLibrary* mocapLib,
                                int archetypeIndex) {
    if (!mocapLib || !bundle.asset.head) return;
    const auto& model = *bundle.asset.head;
    const render::BvhMotion* walkSrc = nullptr;
    if ((archetypeIndex & 1) != 0 && mocapLib->hasWalkAlt) walkSrc = &mocapLib->walkAltMotion;
    else if (mocapLib->hasWalk) walkSrc = &mocapLib->walkMotion;
    else if (mocapLib->hasWalkAlt) walkSrc = &mocapLib->walkAltMotion;

    if (walkSrc) {
        try {
            render::BvhWalkCycleOptions opts;
            opts.name = "mocap_walk";
            bundle.mocapWalk = vivid::humanMocapWalk(model, *walkSrc, opts);
            bundle.hasMocapWalk = (bundle.mocapWalk.clip.duration > 0.1f);
        } catch (const std::exception& ex) {
            std::cerr << "[anatomy-fps-spas] Mocap walk retarget note: " << ex.what() << "\n";
            bundle.hasMocapWalk = false;
        }
    }
    if (mocapLib->hasAdvance) {
        try {
            render::BvhWalkCycleOptions opts;
            opts.name = "mocap_advance";
            opts.minCycleSeconds = 0.55f;
            opts.maxCycleSeconds = 1.6f;
            bundle.mocapAdvance = vivid::humanMocapWalk(model, mocapLib->advanceMotion, opts);
            bundle.hasMocapAdvance = (bundle.mocapAdvance.clip.duration > 0.1f);
        } catch (const std::exception&) {
            bundle.hasMocapAdvance = false;
        }
    }
}

inline void appendAnatomyDamageMaterials(VividModelBundle& bundle) {
    using namespace render;
    bundle.fleshMaterialIndex = static_cast<int>(bundle.materials.size());
    Material fleshMat;
    fleshMat.name = "anatomy.flesh_exposed";
    fleshMat.baseColor = {0.26f, 0.012f, 0.014f, 1.0f};
    fleshMat.roughness = 0.22f;
    fleshMat.metallic = 0.0f;
    bundle.materials.push_back(fleshMat);

    bundle.boneMaterialIndex = static_cast<int>(bundle.materials.size());
    Material boneMat;
    boneMat.name = "anatomy.bone_exposed";
    boneMat.baseColor = {0.36f, 0.022f, 0.020f, 1.0f};
    boneMat.roughness = 0.28f;
    boneMat.metallic = 0.0f;
    bundle.materials.push_back(boneMat);
}

inline std::shared_ptr<VividModelBundle> loadRealVividActorBundle(
    gfx::Device& device,
    const std::string& gltfPath,
    const VividArchetypeSpec& spec,
    bool isVividActorsLibrary,
    const VividMocapLibrary* mocapLib,
    int archetypeIndex) {
    using namespace render;
    using namespace vivid_loader_detail;
    std::error_code ec;
    if (!std::filesystem::is_regular_file(gltfPath, ec)) return nullptr;

    try {
        std::vector<std::string> warnings;
        auto model = loadModel(gltfPath, readActorBinaryFile, &warnings);
        if (!model || model->nodes.empty() || model->vertices.empty()) return nullptr;

        if (isVividActorsLibrary) {
            applyVividActorsAppearance(*model, spec);
        }

        auto bundle = std::make_shared<VividModelBundle>();
        bundle->isSkinnedActor = true;
        bundle->sourceLabel = isVividActorsLibrary ? "VividActors (CC0)" : "Custom VIVID GLB/glTF";

        fixShoeTrouserPokeThrough(*model);
        model->batching.autoLod = false;
        model->batching.geometryPoolPolicy = Model::Batching::GeometryPoolPolicy::Dedicated;
        model->batching.allowGeometryPool = false;

        sliceSkinnedModelByAnatomyZone(
            *model, bundle->zoneRenderNodes, bundle->zoneSubChunkNodes,
            bundle->zoneSubChunkBindCenter, bundle->subChunkNodeFlags, bundle->portraitNodeIndex);
        compileMorphRoutes(*model, *bundle);

        const float modelH = std::max(0.1f, model->boundsMax.y - model->boundsMin.y);
        bundle->modelScale = spec.heightMeters / modelH;
        bundle->modelFloorOffsetY = -model->boundsMin.y * bundle->modelScale;
        bundle->headNodeIndex = model->findNode("head");

        configureWoundableSurfaceMaterials(*model, *bundle);
        if (!uploadModel(device, *model)) return nullptr;

        bundle->asset.head = std::move(model);
        bundle->materials = bundle->asset.head->materials;
        appendAnatomyDamageMaterials(*bundle);
        retargetBundleMocap(*bundle, mocapLib, archetypeIndex);
        return bundle;
    } catch (const std::exception& ex) {
        std::cerr << "[anatomy-fps-spas] VividActors load fallback (" << ex.what() << ")\n";
        return nullptr;
    }
}

inline std::shared_ptr<VividModelBundle> buildProceduralVividBundle(
    gfx::Device& device,
    const VividArchetypeSpec& spec,
    const VividMocapLibrary* mocapLib,
    int archetypeIndex) {
    using namespace render;
    vivid::HumanDNA dna = vivid::HumanDNA::preset(spec.dnaPreset);
    dna.id = "enemy_" + std::to_string(archetypeIndex);
    dna.displayName = spec.label;
    dna.seed = static_cast<uint32_t>(101u + archetypeIndex * 53u);
    dna.anatomy.heightMeters = spec.heightMeters;
    dna.anatomy.shoulderWidth = spec.shoulderWidth;
    dna.anatomy.bodyBuild = spec.bodyBuild;
    dna.anatomy.eyeScale = 0.84f;
    dna.anatomy.cheekFullness = 0.34f;
    dna.anatomy.browHeight = 0.38f;
    dna.eyes.irisRadius = 0.68f;
    dna.eyes.pupil = 0.45f;
    dna.groom.lengthMeters = spec.hairLengthMeters;
    dna.groom.color = spec.hairColor;
    dna.groom.density = 0.84f;
    dna.groom.guideCount = 768;
    dna.groom.segments = 8;

    auto bundle = std::make_shared<VividModelBundle>();
    bundle->sourceLabel = "VIVID Procedural";
    bundle->asset = vivid::generateHumanFigure(
        dna, vivid::GroomQuality::High, vivid::HumanMaterialQuality::High, spec.outfit);
    if (!bundle->asset.head) return nullptr;

    const float modelH = std::max(0.1f, bundle->asset.head->boundsMax.y - bundle->asset.head->boundsMin.y);
    bundle->modelScale = dna.anatomy.heightMeters / modelH;
    bundle->modelFloorOffsetY = -bundle->asset.head->boundsMin.y * bundle->modelScale;
    bundle->headNodeIndex = bundle->asset.rig.head >= 0
        ? bundle->asset.rig.head
        : bundle->asset.head->findNode("head");

    vivid::GroomShape groomShape;
    groomShape.unitsPerMeter = 1.0f / bundle->modelScale;
    groomShape.drape = true;
    groomShape.cardHalfWidthMeters = 0.0105f;
    bundle->asset.groom.generate(dna, vivid::GroomQuality::High, groomShape);
    bundle->asset.hair = bundle->asset.groom.makeCardModel(dna, vivid::HumanMaterialQuality::High);

    if (!uploadModel(device, *bundle->asset.head)) {
        bundle->releaseGpu(device);
        return nullptr;
    }
    if (bundle->asset.hair && !uploadModel(device, *bundle->asset.hair)) {
        render::releaseModel(device, *bundle->asset.hair);
        bundle->asset.hair.reset();
    }

    bundle->materials = bundle->asset.head->materials;
    appendAnatomyDamageMaterials(*bundle);
    retargetBundleMocap(*bundle, mocapLib, archetypeIndex);
    return bundle;
}

} // namespace aiverse::demo::anatomy_fps
