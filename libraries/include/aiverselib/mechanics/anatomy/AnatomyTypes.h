#pragma once
// anatomy-damage: deterministic data-driven layered anatomical damage, fractures,
// cascading limb severing, overkill gibbing and limb capability loss.
//
// Follows Archon structure: small, single-responsibility types and passes;
// shared simulation math only (Fixed / integer).

#include "engine/mechanics/CombatActions.h"
#include "engine/mechanics/Namespace.h"
#include "engine/mechanics/PolicyCommon.h"
#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace aiverse::lib::mechanics {

inline constexpr std::size_t kAnatomyMaxZones = 64;
inline constexpr std::size_t kAnatomyMaxLayersPerZone = 8;
inline constexpr std::size_t kAnatomyMaxCapabilitySlots = 32;
inline constexpr std::size_t kAnatomyMaxActiveFragments = 64;
inline constexpr std::size_t kAnatomyMaxGibsPerSever = 8;
inline constexpr std::size_t kAnatomyMaxPersistentWounds = 64;
inline constexpr std::size_t kAnatomyDamageTypeCount = 11;
inline constexpr int32_t kAnatomyMilliScale = 1000;
inline constexpr int32_t kAnatomyMaxMultiplierMilli = 10000;
inline constexpr int32_t kAnatomyMaxLayerIntegrity = 10000000;

// Reserved save record kinds 136..143 in docs/mechanics-packages.md.
// 136 is used by AnatomySerializer binary state envelopes; 137..138 are reserved for future
// binary ECS framing (Simulation currently persists ECS state via string keys "anatomy.body"/"anatomy.queue").
inline constexpr uint16_t kAnatomyRecordKindBody = 136;
inline constexpr uint16_t kAnatomyRecordKindEcsBody = 137;
inline constexpr uint16_t kAnatomyRecordKindEcsQueue = 138;

enum class AnatomyDamageType : uint8_t {
    Slash = 0,
    Blunt = 1,
    Pierce = 2,
    Ballistic = 3,
    Explosive = 4,
    Thermal = 5,
    Acid = 6,
    Custom0 = 7,
    Custom1 = 8,
    Custom2 = 9,
    Custom3 = 10
};

enum class AnatomyLayerKind : uint8_t {
    Armor = 0,
    Skin = 1,
    Flesh = 2,
    Bone = 3,
    Internal = 4,
    Shell = 5,
    Mechanical = 6
};

enum class AnatomyRepairKind : uint8_t {
    HealLayer = 0,
    RepairArmor = 1,
    ReattachZone = 2
};

enum class AnatomyWoundKind : uint8_t {
    BulletHole = 0,
    ExitHole = 1,
    Laceration = 2,
    Cavity = 3,
    FractureOpening = 4,
    ArmorBreach = 5,
    Burn = 6,
    Acid = 7
};

enum class AnatomySupportRole : uint8_t {
    None = 0,
    Leg = 1,
    Wheel = 2,
    Wing = 3,
    Thruster = 4,
    Arm = 5
};

enum class AnatomyCollapseReason : uint8_t {
    None = 0,
    SupportLost = 1,
    KnockdownImpulse = 2,
    VitalFailure = 3
};

enum class AnatomyFractureStyle : uint8_t {
    None = 0,
    PlaneCut = 1,
    Voronoi3D = 2,
    RadialGlass = 3
};

inline constexpr bool isValidFractureStyle(AnatomyFractureStyle style) noexcept {
    return static_cast<uint8_t>(style) <= static_cast<uint8_t>(AnatomyFractureStyle::RadialGlass);
}

inline constexpr bool isValidWoundKind(AnatomyWoundKind kind) noexcept {
    return static_cast<uint8_t>(kind) <= static_cast<uint8_t>(AnatomyWoundKind::Acid);
}

inline constexpr bool isValidSupportRole(AnatomySupportRole role) noexcept {
    return static_cast<uint8_t>(role) <= static_cast<uint8_t>(AnatomySupportRole::Arm);
}

inline constexpr bool isLocomotionSupportRole(AnatomySupportRole role) noexcept {
    return role == AnatomySupportRole::Leg ||
           role == AnatomySupportRole::Wheel ||
           role == AnatomySupportRole::Wing ||
           role == AnatomySupportRole::Thruster;
}

inline constexpr std::size_t anatomyDamageTypeIndex(AnatomyDamageType type) noexcept {
    return static_cast<std::size_t>(type);
}

inline constexpr bool isValidDamageType(AnatomyDamageType type) noexcept {
    return anatomyDamageTypeIndex(type) < kAnatomyDamageTypeCount;
}

inline constexpr bool isValidLayerKind(AnatomyLayerKind kind) noexcept {
    return static_cast<uint8_t>(kind) <= static_cast<uint8_t>(AnatomyLayerKind::Mechanical);
}

inline constexpr bool isStructuralLayer(AnatomyLayerKind kind) noexcept {
    return kind == AnatomyLayerKind::Bone || kind == AnatomyLayerKind::Mechanical;
}

struct AnatomyLayerDef {
    int32_t id = 1;
    AnatomyLayerKind kind = AnatomyLayerKind::Flesh;
    int32_t maxIntegrity = 1000;
    int32_t surfaceCueTag = 0;
    bool repairable = true;
    std::array<int32_t, kAnatomyDamageTypeCount> damageMultMilli{};
    std::array<int32_t, kAnatomyDamageTypeCount> passThroughMilli{};

    AnatomyLayerDef() noexcept {
        damageMultMilli.fill(kAnatomyMilliScale);
        passThroughMilli.fill(0);
    }

    AnatomyLayerDef& setResponse(AnatomyDamageType type,
                                 int32_t multMilli,
                                 int32_t passMilli = 0) noexcept {
        if (isValidDamageType(type)) {
            const auto idx = anatomyDamageTypeIndex(type);
            damageMultMilli[idx] = multMilli;
            passThroughMilli[idx] = passMilli;
        }
        return *this;
    }
};

struct AnatomyCapabilityContribution {
    int32_t slotId = 0;
    int32_t intactMilli = 0;
    int32_t fracturedMilli = 0;
    int32_t severedMilli = 0;
};

struct AnatomyZoneDef {
    int64_t id = 0;
    int64_t parentId = 0; // 0 marks a root zone (e.g. pelvis or vehicle chassis).
    std::string name;     // Optional semantic joint label (e.g. "head", "upperarm_l").
    int32_t visualBoneId = 0;
    int32_t stumpCapId = 0;
    int32_t massMilli = 1000;

    bool vital = false;
    bool severable = true;
    bool gibable = true;
    bool regrowable = false;

    int32_t bodyDamageScaleMilli = 1000;
    int32_t fractureBoneRatioMilli = 350;      // Bone breaks once integrity <= ratio of max.
    int32_t severIntegrityThresholdMilli = 0;  // Remaining non-armor ratio allowing clean sever.
    int32_t gibOverkillMultiplierMilli = 2000; // Overkill >= mult * structuralMax triggers gib.

    // Local axis along the limb bone; perpendicular Slash hits receive severAngleBonusMilli.
    Vec3 localBoneAxis{Fixed{}, 1_fx, Fixed{}};
    int32_t cutAngleCosMaxMilli = 450;   // |dot(dir, axis)| <= 0.45 counts as a cross-cut.
    int32_t severAngleBonusMilli = 500;  // +50% effective sever energy on a clean cross-cut.

    bool hasLocalShape = false;
    CombatShape localShape{};

    std::vector<AnatomyLayerDef> layers;
    std::vector<AnatomyCapabilityContribution> capabilities;

    // Optional wound type IDs for AnatomyWoundsBridge (0 = do not emit a wound).
    int64_t cutWoundType = 0;
    int64_t fractureWoundType = 0;
    int64_t severWoundType = 0;

    // Optional morphology-agnostic support role (Leg, Wheel, Wing, Thruster, Arm).
    AnatomySupportRole supportRole = AnatomySupportRole::None;

    // Optional deterministic presentation fracture hints (never alters sim HP/integrity).
    AnatomyFractureStyle fractureStyle = AnatomyFractureStyle::None;
    int32_t capSurfaceTag = 0;
};

struct AnatomyCapabilityRules {
    int32_t crawlSlotId = 0;               // 0 = disabled.
    int32_t crawlThresholdMilli = 450;     // Slot <= threshold sets crawling = true.
    int32_t knockdownSlotId = 0;           // 0 = disabled.
    int32_t knockdownDropMilli = 300;      // Single-tick drop >= threshold triggers knockdown.
    std::vector<int32_t> disarmSlotIds;    // Grip/mount slots monitored for disarming.
    int32_t disarmThresholdMilli = 250;    // Dropping to <= threshold emits disarmed slot.
    int32_t staggerTraumaThresholdMilli = 400;
};

struct AnatomyDamageConfig {
    bool allowDismemberment = true;
    bool allowGibbing = true;
    bool allowExitWounds = true;
    bool allowCavityWounds = true;
    int32_t severThresholdScaleMilli = kAnatomyMilliScale; // >1000 requires overkill beyond 0 HP to sever
    int32_t gibThresholdScaleMilli = kAnatomyMilliScale;   // >1000 makes overkill gibbing harder/rarer
    int32_t woundRadiusScaleMilli = kAnatomyMilliScale;    // scales emitted wound hole/cavity radii
    uint32_t maxGibChunksPerZone = 0;                      // 0 = use profile.maxGibsPerSever

    bool operator==(const AnatomyDamageConfig&) const = default;
};

struct AnatomyProfileDef {
    int64_t id = 1;
    uint32_t version = 1;
    std::map<int64_t, AnatomyZoneDef> zones;
    AnatomyCapabilityRules rules;
    uint32_t maxActiveFragments = 32;
    uint32_t maxGibsPerSever = 4;
    uint32_t maxPersistentWounds = 0; // 0 = transient result wounds only (keeps v1 save format)
    AnatomyDamageConfig damageConfig{};
};

struct AnatomyZoneState {
    bool detached = false;
    bool gibbed = false;
    bool fractured = false;
    uint8_t exposedLayerIndex = 0;
    std::vector<int32_t> layerIntegrity;
    int32_t accumulatedTraumaMilli = 0;

    bool operator==(const AnatomyZoneState&) const = default;

    bool isAlive() const noexcept {
        return !detached && !gibbed;
    }
};

struct AnatomyActiveFragment {
    uint64_t fragmentId = 0;
    int64_t rootZoneId = 0;
    uint32_t spawnTick = 0;
    bool isGib = false;

    bool operator==(const AnatomyActiveFragment&) const = default;
};

struct AnatomyWoundRecord {
    uint64_t woundId = 0;
    int64_t zoneId = 0;
    uint32_t spawnTick = 0;
    AnatomyWoundKind kind = AnatomyWoundKind::BulletHole;
    AnatomyDamageType damageType = AnatomyDamageType::Ballistic;
    AnatomyLayerKind exposedKind = AnatomyLayerKind::Flesh;
    Vec3 localPoint{};
    Vec3 localNormal{Fixed{}, Fixed{}, 1_fx};
    Vec3 exitLocalPoint{};
    bool hasExit = false;
    int32_t radiusMilli = 18;
    int32_t depthMilli = 20;
    int32_t severityMilli = 300;

    bool operator==(const AnatomyWoundRecord&) const = default;
};

struct AnatomyBodyState {
    int64_t profileId = 0;
    uint32_t profileVersion = 0;
    uint32_t lastTick = 0;
    bool initialized = false;
    bool dead = false;
    uint64_t nextFragmentId = 1;
    uint64_t rngState = 0x853c49e6748fea9bull;
    uint64_t rngInc = 0xda3e39cb94b95bdbull;
    std::map<int64_t, AnatomyZoneState> zones;
    std::vector<AnatomyActiveFragment> activeFragments;
    uint64_t nextWoundId = 1;
    std::vector<AnatomyWoundRecord> wounds;

    bool operator==(const AnatomyBodyState&) const = default;
};

struct AnatomyHitInput {
    int64_t zoneId = 0;
    AnatomyDamageType damageType = AnatomyDamageType::Ballistic;
    int32_t amount = 0;
    Vec3 localPoint{};
    Vec3 direction{Fixed{}, Fixed{}, 1_fx};
    Vec3 cutNormal{Fixed{}, 1_fx, Fixed{}}; // Cutting-plane normal: must align across localBoneAxis for Slash cross-cut bonus.
    int32_t impulseScaleMilli = 1000;
    int32_t traumaAmountMilli = 0;
    int32_t caliberRadiusMilli = 0; // Optional wound hole radius hint in mm (0 = infer from damageType & amount).
};

struct AnatomyRepairCommand {
    AnatomyRepairKind kind = AnatomyRepairKind::HealLayer;
    int64_t zoneId = 0;
    int32_t layerIndex = -1; // -1 applies across all eligible layers in the zone.
    int32_t amount = 0;
};

struct AnatomySurfaceDamageCue {
    int64_t zoneId = 0;
    uint8_t layerIndex = 0;
    AnatomyLayerKind exposedKind = AnatomyLayerKind::Flesh;
    int32_t surfaceCueTag = 0;
    AnatomyDamageType damageType = AnatomyDamageType::Ballistic;
    Vec3 localPoint{};
    Vec3 normal{};
    int32_t intensityMilli = 0;
};

struct AnatomyFractureEvent {
    int64_t zoneId = 0;
    uint8_t boneLayerIndex = 0;
};

struct AnatomyStumpCapEvent {
    int64_t parentZoneId = 0;
    int64_t detachedZoneId = 0;
    int32_t stumpCapId = 0;
    Vec3 localPoint{};
    Vec3 axis{};
    Vec3 cutOrigin{};
    Vec3 cutNormal{};
    uint64_t fractureSeed = 0;
    int32_t capSurfaceTag = 0;
};

struct AnatomySeveredFragmentEvent {
    uint64_t fragmentId = 0;
    int64_t rootZoneId = 0;
    std::vector<int64_t> includedZones;
    int32_t totalMassMilli = 0;
    Vec3 localOrigin{};
    Vec3 linearImpulse{};
    Vec3 angularImpulse{};
    bool isGib = false;
    Vec3 cutOrigin{};
    Vec3 cutNormal{};
    uint64_t fractureSeed = 0;
    AnatomyFractureStyle fractureStyle = AnatomyFractureStyle::PlaneCut;
    int32_t capSurfaceTag = 0;
};

struct AnatomyFragmentRetiredEvent {
    uint64_t fragmentId = 0;
    int64_t rootZoneId = 0;
};

struct AnatomySupportReport {
    uint32_t totalSupportZones = 0;
    uint32_t intactSupportZones = 0;
    uint32_t fracturedSupportZones = 0;
    uint32_t severedSupportZones = 0;
    Vec3 balanceShiftMilli{};
    int32_t limpFactorMilli = 0;
    AnatomyCollapseReason collapseReason = AnatomyCollapseReason::None;
    int64_t lastImpactZoneId = 0;
    Vec3 lastImpactLocalPoint{};
    Vec3 lastImpactDirection{};
    int32_t lastImpactImpulseMilli = 0;
    std::vector<int64_t> disabledSupportZoneIds;
};

struct AnatomyCapabilityReport {
    std::map<int32_t, int32_t> slotsMilli;
    bool crawling = false;
    bool knockedDown = false;
    bool staggered = false;
    bool fatal = false;
    std::vector<int32_t> disarmedSlots;
    AnatomySupportReport support;
};

struct AnatomyStepResult {
    int32_t totalBodyDamage = 0;
    bool fatal = false;
    AnatomyCapabilityReport capabilities;
    std::vector<int64_t> hiddenZoneIds;
    std::vector<AnatomySurfaceDamageCue> surfaceCues;
    std::vector<AnatomyFractureEvent> fractures;
    std::vector<AnatomyStumpCapEvent> stumpCaps;
    std::vector<AnatomySeveredFragmentEvent> severedFragments;
    std::vector<AnatomyFragmentRetiredEvent> retiredFragments;
    std::vector<int64_t> repairedZones;
    std::vector<int64_t> rejectedRepairs;
    std::vector<AnatomyWoundRecord> wounds;
    std::vector<uint64_t> retiredWoundIds;
};

} // namespace aiverse::lib::mechanics
