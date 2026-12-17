#pragma once
// anatomy-damage: Archon-style Profile Validator, Layer Factory, and Fluent Builder.
// Enforces tree acyclicity, strict bounds, and canonical state initialization.

#include "AnatomyTypes.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <string>

namespace aiverse::lib::mechanics {

class AnatomyProfileValidator final {
public:
    static bool validateLayer(const AnatomyLayerDef& layer, std::string* error = nullptr) {
        if (layer.id <= 0) {
            return fail(error, "layer id must be positive");
        }
        if (!isValidLayerKind(layer.kind)) {
            return fail(error, "layer kind out of range");
        }
        if (layer.maxIntegrity <= 0 || layer.maxIntegrity > kAnatomyMaxLayerIntegrity) {
            return fail(error, "layer maxIntegrity out of range");
        }
        for (std::size_t i = 0; i < kAnatomyDamageTypeCount; ++i) {
            if (layer.damageMultMilli[i] < 0 ||
                layer.damageMultMilli[i] > kAnatomyMaxMultiplierMilli) {
                return fail(error, "layer damageMultMilli out of range");
            }
            if (layer.passThroughMilli[i] < 0 ||
                layer.passThroughMilli[i] > kAnatomyMilliScale) {
                return fail(error, "layer passThroughMilli out of range");
            }
        }
        return true;
    }

    static bool validateZone(const AnatomyZoneDef& zone, std::string* error = nullptr) {
        if (!validateZoneScalars(zone, error)) return false;
        if (!validateZoneLayers(zone, error)) return false;
        if (!validateZoneCapabilities(zone, error)) return false;
        return validateZoneMetadata(zone, error);
    }

    static bool validate(const AnatomyProfileDef& profile, std::string* error = nullptr) {
        if (profile.id <= 0 || profile.version == 0) {
            return fail(error, "profile id and version must be positive");
        }
        if (profile.zones.empty() || profile.zones.size() > kAnatomyMaxZones) {
            return fail(error, "profile must contain 1..64 zones");
        }
        if (profile.maxActiveFragments == 0 ||
            profile.maxActiveFragments > kAnatomyMaxActiveFragments) {
            return fail(error, "profile maxActiveFragments out of range");
        }
        if (profile.maxGibsPerSever == 0 || profile.maxGibsPerSever > kAnatomyMaxGibsPerSever) {
            return fail(error, "profile maxGibsPerSever out of range");
        }
        if (profile.maxPersistentWounds > kAnatomyMaxPersistentWounds) {
            return fail(error, "profile maxPersistentWounds out of range");
        }
        if (!validateDamageConfig(profile.damageConfig, error) ||
            !validateRules(profile.rules, error)) {
            return false;
        }
        return validateHierarchy(profile, error);
    }

    static bool validateState(const AnatomyProfileDef& profile,
                              const AnatomyBodyState& state,
                              std::string* error = nullptr) {
        if (!validate(profile, error)) return false;
        if (!validateStateHeader(profile, state, error)) return false;
        if (!validateStateZones(profile, state, error)) return false;
        if (!validateStateFragments(profile, state, error)) return false;
        return validateStateWounds(profile, state, error);
    }

private:
    static constexpr int32_t kMaxZoneMassMilli = 100000000;
    static constexpr int32_t kMaxTagId = 1000000;
    static constexpr int32_t kMaxWoundDimMilli = 2000;

    static bool validateZoneScalars(const AnatomyZoneDef& zone, std::string* error) {
        if (zone.id <= 0) return fail(error, "zone id must be positive");
        if (zone.parentId < 0 || zone.parentId == zone.id) {
            return fail(error, "zone parentId invalid or self-referential");
        }
        if (zone.massMilli <= 0 || zone.massMilli > kMaxZoneMassMilli) {
            return fail(error, "zone massMilli out of range");
        }
        if (zone.bodyDamageScaleMilli < 0 || zone.bodyDamageScaleMilli > kAnatomyMaxMultiplierMilli) {
            return fail(error, "zone bodyDamageScaleMilli out of range");
        }
        if (zone.fractureBoneRatioMilli < 0 || zone.fractureBoneRatioMilli > kAnatomyMilliScale) {
            return fail(error, "zone fractureBoneRatioMilli out of range");
        }
        if (zone.severIntegrityThresholdMilli < 0 ||
            zone.severIntegrityThresholdMilli > kAnatomyMilliScale) {
            return fail(error, "zone severIntegrityThresholdMilli out of range");
        }
        if (zone.gibOverkillMultiplierMilli < 0 ||
            zone.gibOverkillMultiplierMilli > kAnatomyMaxMultiplierMilli) {
            return fail(error, "zone gibOverkillMultiplierMilli out of range");
        }
        if (zone.cutAngleCosMaxMilli < 0 || zone.cutAngleCosMaxMilli > kAnatomyMilliScale) {
            return fail(error, "zone cutAngleCosMaxMilli out of range");
        }
        if (zone.severAngleBonusMilli < 0 || zone.severAngleBonusMilli > kAnatomyMaxMultiplierMilli) {
            return fail(error, "zone severAngleBonusMilli out of range");
        }
        if (zone.localBoneAxis.lengthSq() <= Fixed{} || !policyBounded(zone.localBoneAxis)) {
            return fail(error, "zone localBoneAxis must be non-zero and bounded");
        }
        if (zone.hasLocalShape && !valid(zone.localShape)) {
            return fail(error, "zone localShape is invalid");
        }
        return true;
    }

    static bool validateZoneLayers(const AnatomyZoneDef& zone, std::string* error) {
        if (zone.layers.empty() || zone.layers.size() > kAnatomyMaxLayersPerZone) {
            return fail(error, "zone must contain 1..8 layers");
        }
        std::array<int32_t, kAnatomyMaxLayersPerZone> layerIds{};
        std::size_t seen = 0;
        for (const auto& layer : zone.layers) {
            for (std::size_t j = 0; j < seen; ++j) {
                if (layerIds[j] == layer.id) {
                    return fail(error, "duplicate layer id within zone");
                }
            }
            layerIds[seen++] = layer.id;
            if (!validateLayer(layer, error)) return false;
        }
        return true;
    }

    static bool validateZoneCapabilities(const AnatomyZoneDef& zone, std::string* error) {
        if (zone.capabilities.size() > kAnatomyMaxCapabilitySlots) {
            return fail(error, "too many capability contributions on zone");
        }
        std::array<int32_t, kAnatomyMaxCapabilitySlots> slotIds{};
        std::size_t seen = 0;
        for (const auto& cap : zone.capabilities) {
            if (cap.slotId <= 0) {
                return fail(error, "capability slotId must be positive and unique per zone");
            }
            for (std::size_t j = 0; j < seen; ++j) {
                if (slotIds[j] == cap.slotId) {
                    return fail(error, "capability slotId must be positive and unique per zone");
                }
            }
            slotIds[seen++] = cap.slotId;
            if (cap.intactMilli < 0 || cap.intactMilli > kAnatomyMilliScale ||
                cap.fracturedMilli < 0 || cap.fracturedMilli > kAnatomyMilliScale ||
                cap.severedMilli < 0 || cap.severedMilli > kAnatomyMilliScale) {
                return fail(error, "capability contribution must be within 0..1000");
            }
        }
        return true;
    }

    static bool validateZoneMetadata(const AnatomyZoneDef& zone, std::string* error) {
        if (zone.cutWoundType < 0 || zone.fractureWoundType < 0 || zone.severWoundType < 0) {
            return fail(error, "wound type ids must be non-negative");
        }
        if (!isValidSupportRole(zone.supportRole)) {
            return fail(error, "zone supportRole out of range");
        }
        if (!isValidFractureStyle(zone.fractureStyle)) {
            return fail(error, "zone fractureStyle out of range");
        }
        if (zone.capSurfaceTag < 0 || zone.capSurfaceTag > kMaxTagId) {
            return fail(error, "zone capSurfaceTag out of range");
        }
        return true;
    }

    static bool validateHierarchy(const AnatomyProfileDef& profile, std::string* error) {
        // SIMD: exempt — bounded validation follows dependent parent links in map order.
        static_assert(kAnatomyMaxZones <= 64);
        std::array<int64_t, kAnatomyMaxZones> zoneIds;
        std::array<int64_t, kAnatomyMaxZones> parentIds;
        std::size_t count = 0;
        std::size_t rootCount = 0;
        for (const auto& [key, zone] : profile.zones) {
            if (key != zone.id) return fail(error, "zone map key must match zone.id");
            if (!validateZone(zone, error)) return false;
            zoneIds[count] = zone.id;
            parentIds[count] = zone.parentId;
            ++count;
            if (zone.parentId == 0) ++rootCount;
        }
        if (rootCount == 0) {
            return fail(error, "profile anatomy tree must have at least one root zone");
        }
        // A sorted map of distinct positive IDs has no gaps precisely when its
        // span equals count - 1. In that case subtracting the first ID suffices.
        const bool dense = zoneIds[count - 1] - zoneIds[0] == static_cast<int64_t>(count - 1);
        const auto end = zoneIds.begin() + static_cast<std::ptrdiff_t>(count);
        std::array<uint8_t, kAnatomyMaxZones> parents;
        uint64_t rooted = 0;
        for (std::size_t i = 0; i < count; ++i) {
            const int64_t id = parentIds[i];
            if (id == 0) {
                rooted |= uint64_t{1} << i;
                continue;
            }
            if (id < zoneIds[0] || id > zoneIds[count - 1]) {
                return fail(error, "zone references missing parentId");
            }
            if (dense) {
                parents[i] = static_cast<uint8_t>(id - zoneIds[0]);
            } else {
                const auto it = std::lower_bound(zoneIds.begin(), end, id);
                if (it == end || *it != id) return fail(error, "zone references missing parentId");
                parents[i] = static_cast<uint8_t>(it - zoneIds.begin());
            }
        }
        // Each non-root link is visited at most once. A previously resolved
        // path can be shared by multiple children, even with forward references.
        for (std::size_t i = 0; i < count; ++i) {
            uint64_t path = 0;
            std::size_t cursor = i;
            while (!(rooted & (uint64_t{1} << cursor))) {
                const uint64_t bit = uint64_t{1} << cursor;
                if (path & bit) return fail(error, "cycle detected in anatomy zone hierarchy");
                path |= bit;
                cursor = parents[cursor];
            }
            rooted |= path;
        }
        return true;
    }

    static bool validateStateHeader(const AnatomyProfileDef& profile,
                                    const AnatomyBodyState& state,
                                    std::string* error) {
        if (state.profileId != profile.id || state.profileVersion != profile.version) {
            return fail(error, "state profile id/version mismatch");
        }
        if (state.nextFragmentId == 0 || state.nextWoundId == 0) {
            return fail(error, "nextFragmentId and nextWoundId must be positive");
        }
        if (state.zones.size() != profile.zones.size()) {
            return fail(error, "state zone count does not match profile");
        }
        if (state.activeFragments.size() > profile.maxActiveFragments) {
            return fail(error, "activeFragments exceeds profile budget");
        }
        if (state.wounds.size() > kAnatomyMaxPersistentWounds ||
            (profile.maxPersistentWounds > 0 && state.wounds.size() > profile.maxPersistentWounds) ||
            (profile.maxPersistentWounds == 0 && !state.wounds.empty())) {
            return fail(error, "wounds exceed profile persistent wound budget");
        }
        return true;
    }

    static bool validateStateZones(const AnatomyProfileDef& profile,
                                   const AnatomyBodyState& state,
                                   std::string* error) {
        std::array<int64_t, kAnatomyMaxZones> detachedIds{};
        std::size_t detachedCount = 0;
        auto pIt = profile.zones.begin();
        auto sIt = state.zones.begin();
        for (; pIt != profile.zones.end(); ++pIt, ++sIt) {
            if (sIt == state.zones.end() || sIt->first != pIt->first) {
                return fail(error, "state missing zone from profile");
            }
            const auto& zoneDef = pIt->second;
            const auto& zs = sIt->second;
            if (zs.layerIntegrity.size() != zoneDef.layers.size()) {
                return fail(error, "state zone layer count mismatch");
            }
            if (zs.exposedLayerIndex > zoneDef.layers.size()) {
                return fail(error, "state exposedLayerIndex out of range");
            }
            if (zs.accumulatedTraumaMilli < 0) {
                return fail(error, "accumulatedTraumaMilli must be non-negative");
            }
            if (zs.gibbed && !zs.detached) {
                return fail(error, "gibbed zone must also be marked detached");
            }
            for (std::size_t i = 0; i < zoneDef.layers.size(); ++i) {
                if (zs.layerIntegrity[i] < 0 || zs.layerIntegrity[i] > zoneDef.layers[i].maxIntegrity) {
                    return fail(error, "state layer integrity out of range");
                }
            }
            if (!zs.isAlive()) {
                detachedIds[detachedCount++] = pIt->first;
            }
        }
        if (detachedCount > 0) {
            const auto detEnd = detachedIds.begin() + static_cast<std::ptrdiff_t>(detachedCount);
            pIt = profile.zones.begin();
            sIt = state.zones.begin();
            for (; pIt != profile.zones.end(); ++pIt, ++sIt) {
                if (pIt->second.parentId != 0 && sIt->second.isAlive() &&
                    std::binary_search(detachedIds.begin(), detEnd, pIt->second.parentId)) {
                    return fail(error, "alive child zone under detached parent");
                }
            }
        }
        return true;
    }

    static bool validateStateFragments(const AnatomyProfileDef& profile,
                                       const AnatomyBodyState& state,
                                       std::string* error) {
        uint64_t prevFragmentId = 0;
        for (const auto& frag : state.activeFragments) {
            if (frag.fragmentId == 0 || frag.fragmentId >= state.nextFragmentId ||
                frag.fragmentId <= prevFragmentId) {
                return fail(error, "activeFragments ids must be strictly increasing and < nextFragmentId");
            }
            if (!profile.zones.contains(frag.rootZoneId)) {
                return fail(error, "activeFragment references unknown zone");
            }
            prevFragmentId = frag.fragmentId;
        }
        return true;
    }

    static bool validateStateWounds(const AnatomyProfileDef& profile,
                                    const AnatomyBodyState& state,
                                    std::string* error) {
        uint64_t prevWoundId = 0;
        for (const auto& w : state.wounds) {
            if (w.woundId == 0 || w.woundId >= state.nextWoundId || w.woundId <= prevWoundId) {
                return fail(error, "wound ids must be strictly increasing and < nextWoundId");
            }
            if (!profile.zones.contains(w.zoneId)) {
                return fail(error, "wound references unknown zone");
            }
            if (!isValidWoundKind(w.kind) || !isValidDamageType(w.damageType) ||
                !isValidLayerKind(w.exposedKind)) {
                return fail(error, "wound enum field out of range");
            }
            if (!policyBounded(w.localPoint) || !policyBounded(w.localNormal) ||
                !policyBounded(w.exitLocalPoint) ||
                w.radiusMilli <= 0 || w.radiusMilli > kMaxWoundDimMilli ||
                w.depthMilli < 0 || w.depthMilli > kMaxWoundDimMilli ||
                w.severityMilli < 0 || w.severityMilli > kAnatomyMilliScale) {
                return fail(error, "wound geometry or intensity out of range");
            }
            prevWoundId = w.woundId;
        }
        return true;
    }

    static bool validateDamageConfig(const AnatomyDamageConfig& cfg, std::string* error) {
        if (cfg.severThresholdScaleMilli < 0 || cfg.severThresholdScaleMilli > kAnatomyMaxMultiplierMilli ||
            cfg.gibThresholdScaleMilli < 0 || cfg.gibThresholdScaleMilli > kAnatomyMaxMultiplierMilli ||
            cfg.woundRadiusScaleMilli < 100 || cfg.woundRadiusScaleMilli > 5000 ||
            cfg.maxGibChunksPerZone > kAnatomyMaxGibsPerSever) {
            return fail(error, "damageConfig field out of range");
        }
        return true;
    }

    static bool validateRules(const AnatomyCapabilityRules& rules, std::string* error) {
        if (rules.crawlSlotId < 0 || rules.knockdownSlotId < 0) {
            return fail(error, "capability rule slot ids must be non-negative");
        }
        if (rules.crawlThresholdMilli < 0 || rules.crawlThresholdMilli > kAnatomyMilliScale ||
            rules.knockdownDropMilli < 0 || rules.knockdownDropMilli > kAnatomyMilliScale ||
            rules.disarmThresholdMilli < 0 || rules.disarmThresholdMilli > kAnatomyMilliScale) {
            return fail(error, "capability rule thresholds must be within 0..1000");
        }
        if (rules.staggerTraumaThresholdMilli < 0) {
            return fail(error, "staggerTraumaThresholdMilli must be non-negative");
        }
        if (rules.disarmSlotIds.size() > kAnatomyMaxCapabilitySlots) {
            return fail(error, "too many disarmSlotIds");
        }
        // SIMD: exempt — check a bounded prefix in diagnostic order without allocating a set.
        const auto& slots = rules.disarmSlotIds;
        for (auto it = slots.begin(); it != slots.end(); ++it) {
            if (*it <= 0) return fail(error, "disarmSlotIds must be positive");
            if (std::find(slots.begin(), it, *it) != it) {
                return fail(error, "duplicate slot id in disarmSlotIds");
            }
        }
        return true;
    }

    static bool fail(std::string* error, const char* message) {
        if (error) *error = message;
        return false;
    }
};

// Convenience factory for common FLESH / SoF / mechanical tissue layers.
class AnatomyLayerFactory final {
public:
    static AnatomyLayerDef makeArmor(int32_t id, int32_t integrity, int32_t cueTag = 1) noexcept {
        AnatomyLayerDef layer;
        layer.id = id;
        layer.kind = AnatomyLayerKind::Armor;
        layer.maxIntegrity = integrity;
        layer.surfaceCueTag = cueTag;
        layer.repairable = true;
        layer.setResponse(AnatomyDamageType::Slash, 350, 0)
            .setResponse(AnatomyDamageType::Blunt, 700, 300)
            .setResponse(AnatomyDamageType::Pierce, 900, 250)
            .setResponse(AnatomyDamageType::Ballistic, 1000, 200)
            .setResponse(AnatomyDamageType::Explosive, 1200, 350)
            .setResponse(AnatomyDamageType::Thermal, 400, 150)
            .setResponse(AnatomyDamageType::Acid, 1400, 100);
        return layer;
    }

    static AnatomyLayerDef makeSkin(int32_t id, int32_t integrity, int32_t cueTag = 2) noexcept {
        AnatomyLayerDef layer;
        layer.id = id;
        layer.kind = AnatomyLayerKind::Skin;
        layer.maxIntegrity = integrity;
        layer.surfaceCueTag = cueTag;
        layer.repairable = true;
        layer.setResponse(AnatomyDamageType::Slash, 1400, 150)
            .setResponse(AnatomyDamageType::Blunt, 250, 800)
            .setResponse(AnatomyDamageType::Pierce, 900, 650)
            .setResponse(AnatomyDamageType::Ballistic, 1100, 700)
            .setResponse(AnatomyDamageType::Explosive, 1300, 600)
            .setResponse(AnatomyDamageType::Thermal, 1500, 200)
            .setResponse(AnatomyDamageType::Acid, 1600, 200);
        return layer;
    }

    static AnatomyLayerDef makeFlesh(int32_t id, int32_t integrity, int32_t cueTag = 3) noexcept {
        AnatomyLayerDef layer;
        layer.id = id;
        layer.kind = AnatomyLayerKind::Flesh;
        layer.maxIntegrity = integrity;
        layer.surfaceCueTag = cueTag;
        layer.repairable = true;
        layer.setResponse(AnatomyDamageType::Slash, 1350, 250)
            .setResponse(AnatomyDamageType::Blunt, 450, 750)
            .setResponse(AnatomyDamageType::Pierce, 1050, 600)
            .setResponse(AnatomyDamageType::Ballistic, 1250, 550)
            .setResponse(AnatomyDamageType::Explosive, 1400, 550)
            .setResponse(AnatomyDamageType::Thermal, 1300, 250)
            .setResponse(AnatomyDamageType::Acid, 1450, 300);
        return layer;
    }

    static AnatomyLayerDef makeBone(int32_t id, int32_t integrity, int32_t cueTag = 4) noexcept {
        AnatomyLayerDef layer;
        layer.id = id;
        layer.kind = AnatomyLayerKind::Bone;
        layer.maxIntegrity = integrity;
        layer.surfaceCueTag = cueTag;
        layer.repairable = true;
        layer.setResponse(AnatomyDamageType::Slash, 1150, 0)
            .setResponse(AnatomyDamageType::Blunt, 1600, 0)
            .setResponse(AnatomyDamageType::Pierce, 700, 0)
            .setResponse(AnatomyDamageType::Ballistic, 1200, 0)
            .setResponse(AnatomyDamageType::Explosive, 1500, 0)
            .setResponse(AnatomyDamageType::Thermal, 600, 0)
            .setResponse(AnatomyDamageType::Acid, 1100, 0);
        return layer;
    }

    static AnatomyLayerDef makeSingleZone(int32_t id, int32_t integrity, int32_t cueTag = 3) noexcept {
        AnatomyLayerDef layer;
        layer.id = id;
        layer.kind = AnatomyLayerKind::Bone;
        layer.maxIntegrity = integrity;
        layer.surfaceCueTag = cueTag;
        layer.repairable = true;
        return layer;
    }

    static AnatomyLayerDef makeMechanical(int32_t id, int32_t integrity, int32_t cueTag = 5) noexcept {
        AnatomyLayerDef layer;
        layer.id = id;
        layer.kind = AnatomyLayerKind::Mechanical;
        layer.maxIntegrity = integrity;
        layer.surfaceCueTag = cueTag;
        layer.repairable = true;
        layer.setResponse(AnatomyDamageType::Slash, 500, 0)
            .setResponse(AnatomyDamageType::Blunt, 1100, 0)
            .setResponse(AnatomyDamageType::Pierce, 950, 0)
            .setResponse(AnatomyDamageType::Ballistic, 1000, 0)
            .setResponse(AnatomyDamageType::Explosive, 1500, 0)
            .setResponse(AnatomyDamageType::Thermal, 800, 0)
            .setResponse(AnatomyDamageType::Acid, 1200, 0);
        return layer;
    }
};

// Fluent Builder pattern (Archon BridgeBuilder equivalent) for native C++ profile authoring.
class AnatomyProfileBuilder final {
public:
    AnatomyProfileBuilder& withId(int64_t id, uint32_t version = 1) noexcept {
        profile_.id = id;
        profile_.version = version;
        return *this;
    }

    AnatomyProfileBuilder& withFragmentBudget(uint32_t maxActive, uint32_t maxGibs = 4) noexcept {
        profile_.maxActiveFragments = maxActive;
        profile_.maxGibsPerSever = maxGibs;
        return *this;
    }

    AnatomyProfileBuilder& withWoundBudget(uint32_t maxPersistentWounds) noexcept {
        profile_.maxPersistentWounds = maxPersistentWounds;
        return *this;
    }

    AnatomyProfileBuilder& withDamageConfig(AnatomyDamageConfig config) noexcept {
        profile_.damageConfig = config;
        return *this;
    }

    AnatomyProfileBuilder& withCapabilityRules(AnatomyCapabilityRules rules) {
        profile_.rules = std::move(rules);
        return *this;
    }

    AnatomyProfileBuilder& addZone(AnatomyZoneDef zone) {
        const int64_t zoneId = zone.id;
        if (profile_.zones.contains(zoneId)) {
            hasDuplicateZoneId_ = true;
            return *this;
        }
        profile_.zones.emplace(zoneId, std::move(zone));
        return *this;
    }

    std::optional<AnatomyProfileDef> build(std::string* error = nullptr) const {
        if (hasDuplicateZoneId_) {
            if (error) *error = "duplicate zone id added to AnatomyProfileBuilder";
            return std::nullopt;
        }
        if (!AnatomyProfileValidator::validate(profile_, error)) {
            return std::nullopt;
        }
        return profile_;
    }

private:
    AnatomyProfileDef profile_;
    bool hasDuplicateZoneId_ = false;
};

// Constructs a fresh deterministic runtime state from a validated profile and seed.
inline std::optional<AnatomyBodyState> makeAnatomyBodyState(const AnatomyProfileDef& profile,
                                                            uint64_t seed = 1) {
    if (!AnatomyProfileValidator::validate(profile)) {
        return std::nullopt;
    }
    Random rng(seed, 0x9e3779b97f4a7c15ull);
    AnatomyBodyState state;
    state.profileId = profile.id;
    state.profileVersion = profile.version;
    state.nextFragmentId = 1;
    state.rngState = rng.state();
    state.rngInc = rng.inc();

    for (const auto& [zoneId, zoneDef] : profile.zones) {
        AnatomyZoneState zs;
        zs.layerIntegrity.reserve(zoneDef.layers.size());
        for (const auto& layer : zoneDef.layers) {
            zs.layerIntegrity.push_back(layer.maxIntegrity);
        }
        state.zones.emplace(zoneId, std::move(zs));
    }
    return state;
}

} // namespace aiverse::lib::mechanics
