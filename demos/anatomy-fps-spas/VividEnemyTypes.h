#pragma once
// Shared presentation types, archetype specs, mocap library, and GPU model bundle
// for the SPAS-12 anatomy demo's VIVID 3D enemies and persistent floor gore.

#include "engine/character/vivid/HumanDNA.h"
#include "engine/character/vivid/HumanPreview.h"
#include "engine/character/vivid/HumanWalkPreview.h"
#include "engine/character/vivid/MorphBinding.h"
#include "engine/render/Animation.h"
#include "engine/render/BvhWalkCycle.h"
#include "engine/render/Model.h"
#include "engine/render/Renderer3D.h"
#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace aiverse::demo::anatomy_fps {

enum class EnemyBehaviorMode : int {
    StandTarget = 0,
    PatrolYard = 1,
    AdvanceToPlayer = 2
};

enum class EnemyReactionMode : int {
    HybridIkRagdoll = 0,   // Active biomechanical IK recoil/collapse -> Box3D Ragdoll handover (Default)
    BiomechanicalIK = 1,   // Procedural pelvis drop + solveTwoBoneIK stance + directional collapse + limp
    FullBox3DRagdoll = 2,  // Immediate articulated Box3D rigidbody + joint ragdoll on collapse/death
    ClipsOnly = 3          // Animation-driven stagger/limp/kneel collapse without physics ragdoll
};

enum class DamageRealismPreset : int {
    RealisticTactical = 0, // TLOU2 / Max Payne 3 / RE2: neat bullet holes, rare heavy-caliber dismemberment
    DeepWoundsFlesh = 1,   // Left 4 Dead 2 / Dead Island 2 FLESH: deep mesh cutout cavities + layered tissue
    ArcadeSof = 2          // Soldier of Fortune: 1-layer arcade dismemberment & high-impact gibs
};

enum class DemoWeaponKind : int {
    TacticalCarbine = 0,   // 5.56mm rifle: crisp entry/exit bullet holes, fracture on repeat hits, no sudden chunks
    SpasBuckshot = 1,      // 12ga 00 buckshot: pellet cluster holes; close-range sever only
    SpasSlug = 2,          // 12ga heavy slug: deep wound cavity, bone fracture, high-energy sever
    FragGrenade = 3        // Explosive radial blast: shrapnel cavities + dismemberment/gibbing
};

struct DemoGoreSettings {
    DamageRealismPreset preset = DamageRealismPreset::RealisticTactical;
    EnemyReactionMode reactionMode = EnemyReactionMode::HybridIkRagdoll;
    DemoWeaponKind weapon = DemoWeaponKind::SpasBuckshot;
    float goreChunkIntensity = 0.25f; // 0.0 = zero extra meat chunks, 1.0 = full arcade splatter
    bool meshCutoutHoles = true;      // Real AlphaMode::Mask vertex cutout holes on deep/cavity hits
    bool exitWounds = true;           // Emit smaller/ragged exit wound on opposite side of hit zone
    bool allowDismemberment = true;   // Allow limb detachment when threshold is exceeded
    bool allowGibbing = false;        // Disabled by default in Realistic Tactical (enabled in FLESH/SoF/Grenades)
    bool chestArmorVest = false;      // Toggle tactical chest plate (off in Tactical so neat holes show on clothing)
    bool pointBlankBlast = false;     // Optional <3.5m explosive shockwave
};

enum class EnemyFallState : uint8_t {
    Standing = 0,
    CollapsingIK = 1,      // Biomechanical pelvis drop + knee buckle + directional fall
    RagdollActive = 2,     // Driven by articulated Box3D physics ragdoll
    Downed = 3             // Settled on ground (alive wounded / incapacitated / dead)
};

// Shared CMU MotionBuilder BVH library loaded once from mocap/ (outside git).
struct VividMocapLibrary {
    render::BvhMotion walkMotion;
    render::BvhMotion walkAltMotion;
    render::BvhMotion advanceMotion;
    bool hasWalk = false;
    bool hasWalkAlt = false;
    bool hasAdvance = false;

    void loadFromDir(const std::string& dir) {
        hasWalk = hasWalkAlt = hasAdvance = false;
        if (dir.empty()) {
            return;
        }
        namespace fs = std::filesystem;
        auto tryLoad = [&](const std::initializer_list<const char*>& candidates,
                           render::BvhMotion& out) -> bool {
            std::error_code ec;
            for (const char* file : candidates) {
                const fs::path p = fs::path(dir) / file;
                if (!fs::is_regular_file(p, ec)) {
                    continue;
                }
                std::ifstream in(p, std::ios::binary);
                if (!in) {
                    continue;
                }
                const std::string text(std::istreambuf_iterator<char>(in), {});
                try {
                    out = render::parseBvhMotion(text);
                    if (out.frames.size() >= 10) {
                        return true;
                    }
                } catch (const std::exception& ex) {
                    std::cerr << "[anatomy-fps-spas] BVH parse skip (" << file << "): " << ex.what() << "\n";
                }
            }
            return false;
        };

        hasWalk = tryLoad({"cmu_35_01.bvh", "walk.bvh", "cmu_16_15.bvh"}, walkMotion);
        hasWalkAlt = tryLoad({"cmu_16_15.bvh", "walk2.bvh", "walk.bvh"}, walkAltMotion);
        hasAdvance = tryLoad({"advance.bvh", "walk2.bvh", "cmu_16_15.bvh"}, advanceMotion);
    }

    bool loadedAny() const noexcept { return hasWalk || hasWalkAlt || hasAdvance; }
};

// Shared GPU-resident VIVID model bundle so severed limbs and textured character sub-chunks
// persist on the floor even if the source enemy is later removed or replaced.
struct VividModelBundle {
    vivid::HumanPreviewAsset asset;
    std::vector<render::Material> materials;
    std::vector<render::ModelVertex> baseVertices;
    std::vector<uint8_t> woundableVertexMask; // 1 = Skin/Outfit vertex eligible for localized wound staining/cutout
    int fleshMaterialIndex = -1;
    int boneMaterialIndex = -1;
    int headNodeIndex = -1;
    int portraitNodeIndex = -1;
    bool isSkinnedActor = false;
    vivid::MorphBinding morphBinding;
    std::map<int64_t, std::vector<int>> zoneRenderNodes;
    std::map<int64_t, std::array<std::vector<int>, 3>> zoneSubChunkNodes;
    std::map<int64_t, std::array<render::float3, 3>> zoneSubChunkBindCenter;
    std::vector<uint8_t> subChunkNodeFlags;
    vivid::HumanMocapWalk mocapWalk;
    vivid::HumanMocapWalk mocapAdvance;
    bool hasMocapWalk = false;
    bool hasMocapAdvance = false;
    std::string sourceLabel;
    float modelScale = 1.0f;
    float modelFloorOffsetY = 0.0f;

    void releaseGpu(gfx::Device& device) {
        if (asset.head) {
            render::releaseModel(device, *asset.head);
        }
        if (asset.hair) {
            render::releaseModel(device, *asset.hair);
        }
        asset = {};
    }
};

struct SeveredLimbPiece {
    render::float3 pos{};
    render::float3 vel{};
    render::float3 rot{};
    render::float3 angVel{};
    float restRadius = 0.09f;
    float hitRadius = 0.16f;
    float age = 0.0f;
    bool settled = false;
    bool playedImpactSound = false;
    bool spawnedPool = false;

    // 0 = whole detached VIVID limb/head
    // 1 = sculpted PBR meat+bone gib chunk
    // 2 = shattered FLESH armor plate shard
    // 3 = character-matched textured VividActors sub-chunk (shredded limb/torso piece)
    int pieceKind = 0;
    render::float3 gibScale{0.11f, 0.08f, 0.13f};
    int gibVariant = 0;

    std::shared_ptr<VividModelBundle> bundle;
    std::vector<int64_t> includedZones;
    std::map<int64_t, int> zoneAnchorNodes;
    std::vector<render::mat4> localNodeMatrices;
    std::vector<int> nodeMaterials;
    std::vector<uint8_t> nodeMask;
    render::Pose frozenPose;
    bool includeHair = false;
    render::mat4 hairLocalMatrix = render::mat4::identity();
    render::float3 cutCapLocalPos{};
    float cutCapRadius = 0.055f;
};

struct BloodParticle {
    render::float3 pos{};
    render::float3 vel{};
    float size = 0.020f;
    float age = 0.0f;
    float maxAge = 0.55f;
};

struct BloodPool {
    render::float3 pos{};
    float currentRadius = 0.08f;
    float targetRadius = 0.34f;
    float yaw = 0.0f;
};

struct ActiveStump {
    int64_t parentZoneId = 0;
    int64_t detachedZoneId = 0;
    int anchorNodeIdx = -1;
    render::float3 fallbackLocalOffset{};
    render::float3 boneAxisLocal{0.0f, 1.0f, 0.0f};
    float radius = 0.062f;
};

struct ActiveWoundPatch {
    uint64_t woundId = 0;
    int64_t zoneId = 0;
    int anchorNodeIdx = -1;
    render::float3 bindLocalPos{};    // Model-space bind position on the mesh surface
    render::float3 bindLocalNormal{0.0f, 0.0f, 1.0f};
    float radiusMeters = 0.022f;
    bool isExit = false;
    bool isCavity = false;
    bool isFracture = false;
    bool isArmor = false;
};

struct EnemyOverlayMeshes {
    const render::Model* stumpFleshModel = nullptr;
    const render::Model* stumpBoneModel = nullptr;
    const render::Model* exposedRibsModel = nullptr;
    const render::Model* bulletHoleModel = nullptr;
    const render::Model* exitWoundModel = nullptr;
    const render::Model* cavityPlugModel = nullptr;
    const render::Mesh* armorVest = nullptr;
};

struct VividArchetypeSpec {
    const char* label;
    const char* dnaPreset;
    const char* actorRelPath;   // Relative path inside VividActors/ (CC0 MakeHuman pack)
    const char* actorIdentity;  // VIVID_ID_<actorIdentity> morph target name
    float heightMeters;
    float shoulderWidth;
    float bodyBuild;
    float hairLengthMeters;
    float hairMelanin;
    float hairGray;
    std::array<float, 3> clothTint;
    std::array<float, 3> hairColor;
    vivid::HumanFigureOutfit outfit;
};

inline const std::array<VividArchetypeSpec, 6>& vividEnemyArchetypes() {
    static const std::array<VividArchetypeSpec, 6> kSpecs = {{
        {"Luca (Operative)", "neutral", "Male/luca-short.gltf", "luca", 1.79f, 0.56f, 0.54f, 0.18f, 0.52f, 0.0f,
         {0.78f, 0.86f, 0.72f}, {0.14f, 0.09f, 0.06f},
         {{0.20f, 0.24f, 0.17f}, {0.09f, 0.10f, 0.09f}, {0.04f, 0.035f, 0.03f}, 0.80f, 0.86f, 0.45f}},
        {"Omar (Mercenary)", "warm", "Male/omar-short.gltf", "omar", 1.82f, 0.62f, 0.62f, 0.19f, 0.86f, 0.08f,
         {0.68f, 0.78f, 0.92f}, {0.22f, 0.13f, 0.06f},
         {{0.15f, 0.21f, 0.30f}, {0.08f, 0.09f, 0.11f}, {0.04f, 0.04f, 0.04f}, 0.78f, 0.85f, 0.42f}},
        {"Kofi (Bruiser)", "warm", "Male/kofi-curls.gltf", "kofi", 1.85f, 0.82f, 0.84f, 0.17f, 0.96f, 0.0f,
         {0.92f, 0.66f, 0.62f}, {0.10f, 0.07f, 0.05f},
         {{0.34f, 0.15f, 0.13f}, {0.11f, 0.10f, 0.10f}, {0.04f, 0.035f, 0.03f}, 0.80f, 0.86f, 0.45f}},
        {"Mateo (Veteran)", "cool", "Male/mateo-short.gltf", "mateo", 1.80f, 0.66f, 0.60f, 0.18f, 0.60f, 0.70f,
         {0.72f, 0.75f, 0.78f}, {0.50f, 0.51f, 0.54f},
         {{0.14f, 0.18f, 0.16f}, {0.08f, 0.09f, 0.08f}, {0.04f, 0.038f, 0.035f}, 0.80f, 0.86f, 0.45f}},
        {"Iris (Specialist)", "cool", "Female/iris-waves.gltf", "iris", 1.72f, 0.50f, 0.48f, 0.20f, 0.40f, 0.0f,
         {0.82f, 0.84f, 0.90f}, {0.42f, 0.34f, 0.22f},
         {{0.26f, 0.27f, 0.29f}, {0.10f, 0.10f, 0.11f}, {0.05f, 0.045f, 0.04f}, 0.82f, 0.86f, 0.44f}},
        {"Ama (Recon)", "neutral", "Female/ama-curls.gltf", "ama", 1.74f, 0.44f, 0.38f, 0.24f, 0.95f, 0.0f,
         {0.86f, 0.80f, 0.66f}, {0.09f, 0.08f, 0.07f},
         {{0.25f, 0.22f, 0.15f}, {0.10f, 0.09f, 0.08f}, {0.045f, 0.04f, 0.035f}, 0.82f, 0.86f, 0.45f}}
    }};
    return kSpecs;
}

} // namespace aiverse::demo::anatomy_fps
