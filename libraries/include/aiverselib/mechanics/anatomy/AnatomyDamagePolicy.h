#pragma once
// anatomy-damage: strategy interface and default multi-layer tissue/armour damage policy.
// Pure deterministic simulation (Fixed / integer only).
// GPU-TWIN: exempt — authoritative fixed-point per-hit tissue mitigation with serial layer dependencies and exact integer rounding.

#include "AnatomyContext.h"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace aiverse::lib::mechanics {

// Default FLESH-compatible multi-layer mitigation policy (also handles 1-layer SoF presets).
// Non-virtual value type (ECS-only simulation rule: no virtual dispatch in simulation code).
class LayeredFleshDamagePolicy final {
public:
    AnatomyHitOutcome applyToLayers(AnatomyStepContext& ctx,
                                    const AnatomyZoneDef& zoneDef,
                                    AnatomyZoneState& zoneState,
                                    const AnatomyHitInput& hit) const {
        AnatomyHitOutcome outcome;
        outcome.zoneId = zoneDef.id;
        if (!zoneState.isAlive() || hit.amount <= 0) {
            return outcome;
        }

        LayerTraversalState traversal{};
        traversal.typeIdx = anatomyDamageTypeIndex(hit.damageType);
        traversal.armorOnly = AnatomyStepContext::isArmorOnlyZone(zoneDef);
        traversal.energy = hit.amount;
        traversal.surfaceNormal = hit.direction.lengthSq() > Fixed{}
            ? fxNormalize(Vec3{-hit.direction.x, -hit.direction.y, -hit.direction.z})
            : Vec3{Fixed{}, 1_fx, Fixed{}};

        for (std::size_t i = 0; i < zoneDef.layers.size() && traversal.energy > 0; ++i) {
            applySingleLayer(ctx, zoneDef, zoneState, hit, i, traversal);
        }

        if (traversal.totalApplied == 0 && traversal.energy == 0) {
            return outcome;
        }
        if (traversal.energy > 0) {
            traversal.reachedStructural = true;
        }
        finalizeOutcome(ctx, zoneDef, zoneState, hit, traversal, outcome);
        return outcome;
    }

private:
    static constexpr int64_t kDefaultTraumaCapMilli = 1000;

    struct LayerTraversalState {
        std::size_t typeIdx = 0;
        bool armorOnly = false;
        int64_t energy = 0;
        int64_t totalApplied = 0;
        int64_t structuralApplied = 0;
        bool reachedStructural = false;
        Vec3 surfaceNormal{};
    };

    static void applySingleLayer(AnatomyStepContext& ctx,
                                 const AnatomyZoneDef& zoneDef,
                                 AnatomyZoneState& zoneState,
                                 const AnatomyHitInput& hit,
                                 std::size_t layerIdx,
                                 LayerTraversalState& st) {
        const auto& layerDef = zoneDef.layers[layerIdx];
        int32_t& integrity = zoneState.layerIntegrity[layerIdx];
        if (integrity <= 0) {
            return;
        }

        const bool isStructuralTarget = st.armorOnly || layerDef.kind != AnatomyLayerKind::Armor;
        if (isStructuralTarget) {
            st.reachedStructural = true;
        }

        static_assert(
            int64_t(kAnatomyMaxLayerIntegrity) <= (INT64_MAX / 4) / int64_t(kAnatomyMaxMultiplierMilli),
            "anatomy damage intermediate products must stay well within int64 range");

        const int32_t mult = layerDef.damageMultMilli[st.typeIdx];
        const int32_t pass = std::clamp<int32_t>(
            layerDef.passThroughMilli[st.typeIdx], 0, kAnatomyMilliScale);
        const int64_t passEnergy = (st.energy * pass) / kAnatomyMilliScale;
        const int64_t directEnergy = st.energy - passEnergy;
        if (mult <= 0) {
            st.energy = passEnergy;
            return;
        }

        const int64_t potential = (directEnergy * mult) / kAnatomyMilliScale;
        if (potential <= 0) {
            st.energy = passEnergy;
            return;
        }

        int64_t appliedHere = 0;
        if (potential >= integrity) {
            appliedHere = integrity;
            const int64_t consumedDirect = std::min<int64_t>(
                directEnergy, (appliedHere * kAnatomyMilliScale + mult - 1) / mult);
            integrity = 0;
            st.totalApplied += appliedHere;
            st.energy = (directEnergy - consumedDirect) + passEnergy;
        } else {
            appliedHere = potential;
            integrity -= static_cast<int32_t>(potential);
            st.totalApplied += appliedHere;
            st.energy = passEnergy;
        }
        if (isStructuralTarget) {
            st.structuralApplied += appliedHere;
        }

        emitSurfaceCue(ctx, zoneDef, zoneState, hit, layerIdx, potential, st.surfaceNormal);
    }

    static void emitSurfaceCue(AnatomyStepContext& ctx,
                               const AnatomyZoneDef& zoneDef,
                               AnatomyZoneState& zoneState,
                               const AnatomyHitInput& hit,
                               std::size_t layerIdx,
                               int64_t potential,
                               const Vec3& surfaceNormal) {
        const auto& layerDef = zoneDef.layers[layerIdx];
        const uint8_t nextExposed = findFirstIntactLayer(zoneState.layerIntegrity);
        const AnatomyLayerKind cueKind = nextExposed < zoneDef.layers.size()
            ? zoneDef.layers[nextExposed].kind
            : layerDef.kind;
        const int32_t cueTag = nextExposed < zoneDef.layers.size()
            ? zoneDef.layers[nextExposed].surfaceCueTag
            : layerDef.surfaceCueTag;
        zoneState.exposedLayerIndex = nextExposed;

        const int64_t denom = std::max<int64_t>(1, layerDef.maxIntegrity);
        const int64_t clampedPotential = std::clamp<int64_t>(potential, 0, denom);
        const int32_t intensityMilli = static_cast<int32_t>(
            std::clamp<int64_t>((clampedPotential * kAnatomyMilliScale) / denom,
                                1, kAnatomyMilliScale));
        ctx.result().surfaceCues.push_back({
            zoneDef.id,
            static_cast<uint8_t>(layerIdx),
            cueKind,
            cueTag,
            hit.damageType,
            hit.localPoint,
            surfaceNormal,
            intensityMilli
        });
    }

    static void finalizeOutcome(AnatomyStepContext& ctx,
                                const AnatomyZoneDef& zoneDef,
                                AnatomyZoneState& zoneState,
                                const AnatomyHitInput& hit,
                                const LayerTraversalState& st,
                                AnatomyHitOutcome& outcome) {
        const int64_t bodyTransfer =
            ((st.totalApplied + st.energy) * zoneDef.bodyDamageScaleMilli) / kAnatomyMilliScale;
        const int64_t nextBodyDamage = int64_t(ctx.result().totalBodyDamage) +
            std::clamp<int64_t>(bodyTransfer, 0, kAnatomyMaxLayerIntegrity);
        ctx.result().totalBodyDamage = static_cast<int32_t>(
            std::min<int64_t>(nextBodyDamage, kAnatomyMaxLayerIntegrity));

        const int64_t traumaGain = hit.traumaAmountMilli > 0
            ? hit.traumaAmountMilli
            : std::min<int64_t>(st.totalApplied + st.energy, kDefaultTraumaCapMilli);
        zoneState.accumulatedTraumaMilli = static_cast<int32_t>(
            std::min<int64_t>(int64_t(zoneState.accumulatedTraumaMilli) + traumaGain,
                              kAnatomyMaxLayerIntegrity));

        outcome.appliedLayerDamage = static_cast<int32_t>(
            std::min<int64_t>(st.totalApplied, kAnatomyMaxLayerIntegrity));
        outcome.structuralDamageApplied = static_cast<int32_t>(
            std::min<int64_t>(st.structuralApplied, kAnatomyMaxLayerIntegrity));
        outcome.overkillEnergy = static_cast<int32_t>(
            std::min<int64_t>(st.energy, kAnatomyMaxLayerIntegrity));
        outcome.effectiveSeverEnergy = outcome.overkillEnergy;
        outcome.mitigatedTraumaMilli = static_cast<int32_t>(
            std::clamp<int64_t>(traumaGain, 0, kAnatomyMaxLayerIntegrity));
        outcome.reachedStructuralLayer = st.reachedStructural;
        outcome.hitApplied = true;
    }

    static uint8_t findFirstIntactLayer(const std::vector<int32_t>& integrity) noexcept {
        for (std::size_t i = 0; i < integrity.size(); ++i) {
            if (integrity[i] > 0) {
                return static_cast<uint8_t>(i);
            }
        }
        return static_cast<uint8_t>(integrity.size());
    }
};

} // namespace aiverse::lib::mechanics
