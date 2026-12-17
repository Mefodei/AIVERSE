#pragma once
// anatomy-damage: persistent local wound/hole emission and morphology-agnostic
// support/balance/impact telemetry for bipeds, quadrupeds, spiders, mechs, and vehicles.

#include "AnatomyGeometry.h"
#include <algorithm>
#include <vector>

namespace aiverse::lib::mechanics {

struct AnatomyTickImpactSummary {
    int64_t strongestZoneId = 0;
    Vec3 strongestLocalPoint{};
    Vec3 strongestDirection{};
    int32_t strongestImpulseMilli = 0;
};

class AnatomyWoundHelper final {
public:
    static Vec3 localShapeCenter(const AnatomyZoneDef& zoneDef) noexcept {
        if (!zoneDef.hasLocalShape) {
            return {};
        }
        const auto& s = zoneDef.localShape;
        return s.kind == ShapeKind::Capsule ? (s.a + s.b) * Fixed::fromRatio(1, 2) : s.a;
    }

    static Fixed estimateThroughThickness(const AnatomyZoneDef& zoneDef, Vec3 dirN) noexcept {
        if (!zoneDef.hasLocalShape) {
            return policyMilli(140);
        }
        const auto& s = zoneDef.localShape;
        if (s.kind == ShapeKind::Sphere || s.kind == ShapeKind::Capsule) {
            return fxClamp(s.radius * 2_fx, policyMilli(60), policyMilli(360));
        }
        const Fixed extent =
            fxAbs(dirN.x) * s.half.x * 2_fx +
            fxAbs(dirN.y) * s.half.y * 2_fx +
            fxAbs(dirN.z) * s.half.z * 2_fx;
        return fxClamp(extent, policyMilli(70), policyMilli(420));
    }

    static AnatomyWoundRecord buildWoundRecord(const AnatomyProfileDef& profile,
                                               const AnatomyZoneDef& zoneDef,
                                               const AnatomyZoneState& zoneState,
                                               const AnatomyHitInput& hit,
                                               int32_t appliedLayerDamage,
                                               int32_t overkillEnergy,
                                               bool reachedStructuralLayer,
                                               uint32_t tick) noexcept {
        const auto& cfg = profile.damageConfig;
        AnatomyWoundRecord rec;
        rec.zoneId = zoneDef.id;
        rec.spawnTick = tick;
        rec.damageType = hit.damageType;
        rec.localPoint = hit.localPoint;

        const Vec3 dirN = hit.direction.lengthSq() > Fixed{}
            ? fxNormalize(hit.direction)
            : Vec3{Fixed{}, Fixed{}, 1_fx};
        rec.localNormal = Vec3{-dirN.x, -dirN.y, -dirN.z};

        const std::size_t expIdx = zoneDef.layers.empty()
            ? 0u
            : std::min<std::size_t>(zoneState.exposedLayerIndex, zoneDef.layers.size() - 1u);
        rec.exposedKind = zoneDef.layers.empty()
            ? AnatomyLayerKind::Flesh
            : zoneDef.layers[expIdx].kind;
        rec.kind = classifyWoundKind(cfg, zoneState, hit, rec.exposedKind, reachedStructuralLayer);

        const int32_t baseRadiusMm = inferWoundRadiusMm(hit, rec.kind);
        const int64_t scaledRadius =
            (int64_t(baseRadiusMm) * cfg.woundRadiusScaleMilli) / kAnatomyMilliScale;
        rec.radiusMilli = static_cast<int32_t>(std::clamp<int64_t>(scaledRadius, 6, 140));

        const int64_t combinedEnergy = int64_t(appliedLayerDamage) + overkillEnergy;
        rec.depthMilli = static_cast<int32_t>(std::clamp<int64_t>(12 + combinedEnergy / 14, 8, 95));
        rec.severityMilli = static_cast<int32_t>(
            std::clamp<int64_t>((combinedEnergy * 1000) / 500, 120, kAnatomyMilliScale));

        attachExitPointIfPenetrating(cfg, zoneDef, hit, overkillEnergy, reachedStructuralLayer, dirN, rec);
        return rec;
    }

private:
    static AnatomyWoundKind classifyWoundKind(const AnatomyDamageConfig& cfg,
                                              const AnatomyZoneState& zoneState,
                                              const AnatomyHitInput& hit,
                                              AnatomyLayerKind exposedKind,
                                              bool reachedStructuralLayer) noexcept {
        const bool isHardSurface =
            exposedKind == AnatomyLayerKind::Armor ||
            exposedKind == AnatomyLayerKind::Mechanical ||
            exposedKind == AnatomyLayerKind::Shell;
        if (isHardSurface && !reachedStructuralLayer) return AnatomyWoundKind::ArmorBreach;
        if (hit.damageType == AnatomyDamageType::Thermal) return AnatomyWoundKind::Burn;
        if (hit.damageType == AnatomyDamageType::Acid) return AnatomyWoundKind::Acid;
        if (hit.damageType == AnatomyDamageType::Slash) return AnatomyWoundKind::Laceration;
        if (zoneState.fractured && reachedStructuralLayer &&
            (hit.amount >= 260 || hit.caliberRadiusMilli >= 16)) {
            return AnatomyWoundKind::FractureOpening;
        }
        if (cfg.allowCavityWounds && reachedStructuralLayer &&
            (hit.damageType == AnatomyDamageType::Explosive ||
             hit.caliberRadiusMilli >= 20 ||
             hit.amount >= 420)) {
            return AnatomyWoundKind::Cavity;
        }
        return AnatomyWoundKind::BulletHole;
    }

    static int32_t inferWoundRadiusMm(const AnatomyHitInput& hit, AnatomyWoundKind kind) noexcept {
        int32_t radiusMm = hit.caliberRadiusMilli;
        if (radiusMm <= 0) {
            switch (hit.damageType) {
                case AnatomyDamageType::Ballistic:
                    radiusMm = hit.amount <= 170 ? 10
                        : (hit.amount <= 340 ? 14 : (hit.amount <= 650 ? 22 : 30));
                    break;
                case AnatomyDamageType::Pierce:    radiusMm = 11; break;
                case AnatomyDamageType::Slash:     radiusMm = 24; break;
                case AnatomyDamageType::Explosive: radiusMm = 52; break;
                case AnatomyDamageType::Thermal:
                case AnatomyDamageType::Acid:      radiusMm = 28; break;
                default:                           radiusMm = 18; break;
            }
        }
        if (kind == AnatomyWoundKind::Cavity) return std::max<int32_t>(radiusMm, 34);
        if (kind == AnatomyWoundKind::FractureOpening) return std::max<int32_t>(radiusMm, 26);
        return radiusMm;
    }

    static void attachExitPointIfPenetrating(const AnatomyDamageConfig& cfg,
                                             const AnatomyZoneDef& zoneDef,
                                             const AnatomyHitInput& hit,
                                             int32_t overkillEnergy,
                                             bool reachedStructuralLayer,
                                             Vec3 dirN,
                                             AnatomyWoundRecord& rec) noexcept {
        const bool ballisticOrPierce =
            hit.damageType == AnatomyDamageType::Ballistic ||
            hit.damageType == AnatomyDamageType::Pierce;
        if (!cfg.allowExitWounds || !ballisticOrPierce || !reachedStructuralLayer ||
            !zoneDef.hasLocalShape || (hit.amount < 140 && overkillEnergy <= 0)) {
            return;
        }
        const Vec3 candidateExit = hit.localPoint + dirN * estimateThroughThickness(zoneDef, dirN);
        if (policyBounded(candidateExit)) {
            rec.hasExit = true;
            rec.exitLocalPoint = candidateExit;
        }
    }
};

class AnatomySupportEvaluator final {
public:
    static AnatomySupportReport evaluate(const AnatomyProfileDef& profile,
                                         const AnatomyBodyState& state,
                                         const AnatomyCapabilityReport& caps,
                                         const AnatomyTickImpactSummary& impact) {
        AnatomySupportReport rep;
        rep.lastImpactZoneId = impact.strongestZoneId;
        rep.lastImpactLocalPoint = impact.strongestLocalPoint;
        rep.lastImpactDirection = impact.strongestDirection;
        rep.lastImpactImpulseMilli = impact.strongestImpulseMilli;

        std::array<SupportZoneRef, kAnatomyMaxZones> supportZones{};
        const std::size_t supportCount = collectSupportZones(profile, state, supportZones);
        rep.totalSupportZones = static_cast<uint32_t>(supportCount);
        if (supportCount > 0) {
            evaluateSupportBalanceAndLimp(supportZones, supportCount, rep);
        }

        rep.collapseReason = resolveCollapseReason(caps, rep);
        return rep;
    }

private:
    struct SupportZoneRef {
        int64_t zoneId = 0;
        const AnatomyZoneDef* def = nullptr;
        const AnatomyZoneState* state = nullptr;
    };

    static constexpr int64_t kFracturedSupportLimpWeightMilli = 550;
    static constexpr int64_t kMinLimpFactorMilli = 250;

    static std::size_t collectSupportZones(const AnatomyProfileDef& profile,
                                           const AnatomyBodyState& state,
                                           std::array<SupportZoneRef, kAnatomyMaxZones>& out) noexcept {
        bool anyExplicitSupport = false;
        for (const auto& [zoneId, zoneDef] : profile.zones) {
            (void)zoneId;
            if (isLocomotionSupportRole(zoneDef.supportRole)) {
                anyExplicitSupport = true;
                break;
            }
        }

        std::size_t count = 0;
        const bool lockstep = (profile.zones.size() == state.zones.size());
        auto sIt = state.zones.begin();
        for (const auto& [zoneId, zoneDef] : profile.zones) {
            const AnatomyZoneState* zsPtr = nullptr;
            if (lockstep && sIt != state.zones.end() && sIt->first == zoneId) {
                zsPtr = &sIt->second;
                ++sIt;
            } else {
                const auto it = state.zones.find(zoneId);
                if (it != state.zones.end()) zsPtr = &it->second;
            }

            bool isSupport = isLocomotionSupportRole(zoneDef.supportRole);
            if (!anyExplicitSupport) {
                for (const auto& c : zoneDef.capabilities) {
                    if ((profile.rules.crawlSlotId > 0 && c.slotId == profile.rules.crawlSlotId) ||
                        (profile.rules.knockdownSlotId > 0 && c.slotId == profile.rules.knockdownSlotId)) {
                        isSupport = true;
                        break;
                    }
                }
            }
            if (isSupport && count < kAnatomyMaxZones) {
                out[count++] = SupportZoneRef{zoneId, &zoneDef, zsPtr};
            }
        }
        return count;
    }

    static void evaluateSupportBalanceAndLimp(const std::array<SupportZoneRef, kAnatomyMaxZones>& supportZones,
                                              std::size_t supportCount,
                                              AnatomySupportReport& rep) {
        std::array<Vec3, kAnatomyMaxZones> centers{};
        Vec3 meanCenter{};
        for (std::size_t i = 0; i < supportCount; ++i) {
            centers[i] = AnatomyWoundHelper::localShapeCenter(*supportZones[i].def);
            meanCenter = meanCenter + centers[i];
        }
        meanCenter = meanCenter * Fixed::fromRatio(1, static_cast<int64_t>(supportCount));

        Vec3 shiftSum{};
        for (std::size_t i = 0; i < supportCount; ++i) {
            const AnatomyZoneState* zs = supportZones[i].state;
            if (!zs) continue;
            const Vec3 rel = centers[i] - meanCenter;
            if (!zs->isAlive()) {
                ++rep.severedSupportZones;
                rep.disabledSupportZoneIds.push_back(supportZones[i].zoneId);
                shiftSum = shiftSum + rel;
            } else if (zs->fractured) {
                ++rep.fracturedSupportZones;
                shiftSum = shiftSum + (rel * Fixed::fromRatio(1, 2));
            } else {
                ++rep.intactSupportZones;
            }
        }

        if (shiftSum.lengthSq() > Fixed{}) {
            rep.balanceShiftMilli = fxNormalize(shiftSum) * Fixed::fromInt(kAnatomyMilliScale);
        }
        if (rep.severedSupportZones > 0 || rep.fracturedSupportZones > 0) {
            const int64_t score =
                int64_t(rep.severedSupportZones) * kAnatomyMilliScale +
                int64_t(rep.fracturedSupportZones) * kFracturedSupportLimpWeightMilli;
            const int64_t scaled = score / static_cast<int64_t>(rep.totalSupportZones);
            rep.limpFactorMilli = static_cast<int32_t>(
                std::clamp<int64_t>(scaled, kMinLimpFactorMilli, kAnatomyMilliScale));
        }
    }

    static AnatomyCollapseReason resolveCollapseReason(const AnatomyCapabilityReport& caps,
                                                       const AnatomySupportReport& rep) noexcept {
        if (caps.fatal) return AnatomyCollapseReason::VitalFailure;
        if (caps.crawling ||
            (rep.totalSupportZones > 0 && rep.intactSupportZones == 0 && rep.fracturedSupportZones == 0)) {
            return AnatomyCollapseReason::SupportLost;
        }
        if (caps.knockedDown) return AnatomyCollapseReason::KnockdownImpulse;
        return AnatomyCollapseReason::None;
    }
};

} // namespace aiverse::lib::mechanics
