#pragma once
// Shared range configuration, 4-bay showcase layout coordinates, anatomy profile
// set, and runtime telemetry PODs for demos/anatomy-fps-spas/.
// Keeps bay placements identical across SofArenaBuilder, RangeTargetSpawner, and SpasSmokeRunner.

#include "IRangeTarget.h"
#include "SofArenaLevel.h"
#include "SpasArmoryTypes.h"
#include "VividEnemyTypes.h"
#include <aiverselib/mechanics/anatomy/Anatomy.h>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace aiverse::demo::anatomy_fps {

// Single source of truth for the 4 painted test bays in the 30.8m x 29.0m tactical yard.
// Player spawns at {0, 0, -4.4} looking along +Z (yaw = pi).
struct RangeBayLayout {
    // Bay A: Center Primary Firing Lane (VIVID Humanoids & primary spawn pad)
    static constexpr render::float3 kPlayerStart{0.0f, 0.0f, -4.4f};
    static constexpr render::float3 kBayACenter{0.0f, 0.0f, 0.8f};
    static constexpr render::float3 kBayALeft{-2.4f, 0.0f, 2.2f};
    static constexpr render::float3 kBayARight{2.4f, 0.0f, 2.2f};

    // Bay B: Left Destructible Mesh-Split Prop Stand (Tempered Glass Rack + Concrete Wall)
    static constexpr render::float3 kBayBGlassPedestal{-4.8f, 0.0f, 1.8f};
    static constexpr render::float3 kBayBGlassCenter{-4.8f, 1.55f, 1.8f};
    static constexpr render::float3 kBayBGlassSize{1.65f, 1.40f, 0.024f};
    static constexpr render::float3 kBayBWallPedestal{-4.8f, 0.0f, 4.4f};
    static constexpr render::float3 kBayBWallCenter{-4.8f, 1.15f, 4.4f};
    static constexpr render::float3 kBayBWallSize{1.80f, 2.00f, 0.26f};

    // Bay C: Right Heavy / Mech & Spider Climbing Pad (with 0.6m concrete climb step)
    static constexpr render::float3 kBayCMechPad{4.6f, 0.0f, 2.4f};
    static constexpr render::float3 kBayCSpiderPad{4.6f, 0.0f, 4.9f};
    static constexpr render::float3 kBayCClimbBlockCenter{4.6f, 0.30f, 6.2f};
    static constexpr render::float3 kBayCClimbBlockSize{2.40f, 0.60f, 1.50f};

    // Bay D: Rear Open Patrol & Grenade Test Yard
    static constexpr std::array<render::float3, 4> kBayDPatrolSlots = {{
        {-2.6f, 0.0f, 8.2f},
        { 0.0f, 0.0f, 8.8f},
        { 2.6f, 0.0f, 8.2f},
        { 0.0f, 0.0f, 5.6f}
    }};

    // Showcase Lineup (F9): Humanoid, Mech, Spider, Glass Pane, Concrete Wall all visible cleanly.
    static constexpr render::float3 kShowcaseHumanoid{0.0f, 0.0f, 0.9f};
    static constexpr render::float3 kShowcaseMech{3.1f, 0.0f, 2.1f};
    static constexpr render::float3 kShowcaseSpider{-3.1f, 0.0f, 2.1f};
};

struct SchismProfileSet {
    lib::mechanics::AnatomyProfileDef humanoidSof;
    lib::mechanics::AnatomyProfileDef humanoidFlesh;
    lib::mechanics::AnatomyProfileDef humanoidEffective;
    lib::mechanics::AnatomyProfileDef combatMech;
    lib::mechanics::AnatomyProfileDef spiderArachnid;
    bool loadedExternalHumanoid = false;
    bool loadedExternalMech = false;
    bool loadedExternalSpider = false;
};

struct DemoWorldConfig {
    DemoGoreSettings gore{};
    ArmoryWeaponKind activeWeapon = ArmoryWeaponKind::SpasBuckshot;
    RangeTargetKind spawnTargetKind = RangeTargetKind::HumanoidVivid;
    int selectedVividArchetype = -1; // -1 = random VIVID character
    EnemyBehaviorMode enemyBehavior = EnemyBehaviorMode::StandTarget;
    YardAtmosphere atmosphere = YardAtmosphere::Daylight;
    bool infiniteAmmo = false;
    bool showHitboxes = false;
    bool slowMo = false;
    float slicerRollDeg = 0.0f;
};

struct DemoRuntimeTelemetry {
    uint32_t simTick = 0;
    uint32_t frameIndex = 0;
    int totalHits = 0;
    int totalWoundsRecorded = 0;
    int totalSevered = 0;
    int totalPropShards = 0;
    int totalGlassShatters = 0;
    int totalWallSlices = 0;
    int floorPieceHits = 0;
    std::size_t peakPieces = 0;
    bool skyEncoded = false;
    std::string lastHitSummary =
        "Click 3D viewport to shoot (1-5 Armory | F5 Spawn | F8 Cycle Target | F9 Showcase)";
};

struct DemoCliOptions {
    bool smokeMode = false;
    std::string smokeScenario = "default";
    uint32_t smokeExitFrame = 16u;
    std::string presetsDir;
    std::string stylesDir;
    std::string uiFontPath;
    std::string vividActorsDir;
    std::string customActorFile;
    std::string mocapDir;
    std::string weaponModelPath;
    EnemyBehaviorMode initialBehavior = EnemyBehaviorMode::StandTarget;
    DamageRealismPreset initialPreset = DamageRealismPreset::RealisticTactical;
    EnemyReactionMode initialReaction = EnemyReactionMode::HybridIkRagdoll;
    RangeTargetKind initialTarget = RangeTargetKind::HumanoidVivid;
    bool initialShowcaseLineup = false;
    ArmoryWeaponKind initialWeapon = ArmoryWeaponKind::SpasBuckshot;
};

} // namespace aiverse::demo::anatomy_fps
