#pragma once
// anatomy-damage: ordered deterministic damage pipeline outcome passes.
// Delegates layer mitigation strategy to AnatomyDamagePolicy.h.

#include "AnatomyDamagePolicy.h"
#include "engine/core/Hash.h"
#include <algorithm>
#include <cstdint>
#include <map>
#include <vector>

namespace aiverse::lib::mechanics {

// Pass 1: applies damage through tissue layers via LayeredFleshDamagePolicy (non-virtual, ECS-only rule).
class LayerMitigationPass final {
public:
    explicit LayerMitigationPass(const LayeredFleshDamagePolicy& policy) noexcept
        : policy_(policy) {}

    void execute(AnatomyStepContext& ctx,
                 const AnatomyHitInput& hit,
                 AnatomyHitOutcome& outcome) const {
        const auto* zoneDef = ctx.findZoneDef(hit.zoneId);
        auto* zoneState = ctx.findZoneState(hit.zoneId);
        if (!zoneDef || !zoneState || !zoneState->isAlive()) {
            return;
        }
        outcome = policy_.applyToLayers(ctx, *zoneDef, *zoneState, hit);
    }

private:
    const LayeredFleshDamagePolicy& policy_;
};

// Pass 2: evaluates structural Bone / Mechanical fracture thresholds.
class FractureEvaluationPass final {
public:
    void execute(AnatomyStepContext& ctx,
                 const AnatomyHitInput& hit,
                 AnatomyHitOutcome& outcome) const {
        if (!outcome.hitApplied) {
            return;
        }
        const auto* zoneDef = ctx.findZoneDef(hit.zoneId);
        auto* zoneState = ctx.findZoneState(hit.zoneId);
        if (!zoneDef || !zoneState || !zoneState->isAlive() ||
            zoneState->fractured || zoneDef->fractureBoneRatioMilli <= 0) {
            return;
        }

        for (std::size_t i = 0; i < zoneDef->layers.size(); ++i) {
            if (!isStructuralLayer(zoneDef->layers[i].kind)) {
                continue;
            }
            const int64_t curScaled = int64_t(zoneState->layerIntegrity[i]) * kAnatomyMilliScale;
            const int64_t threshold =
                int64_t(zoneDef->layers[i].maxIntegrity) * zoneDef->fractureBoneRatioMilli;
            if (curScaled <= threshold) {
                zoneState->fractured = true;
                ctx.result().fractures.push_back({zoneDef->id, static_cast<uint8_t>(i)});
                return;
            }
        }
    }
};

// Pass 2.5: emits local wound/hole/cavity records (including optional exit wounds).
class WoundEmissionPass final {
public:
    void execute(AnatomyStepContext& ctx,
                 const AnatomyHitInput& hit,
                 AnatomyHitOutcome& outcome) const {
        if (!outcome.hitApplied) {
            return;
        }
        const auto* zoneDef = ctx.findZoneDef(hit.zoneId);
        const auto* zoneState = ctx.findZoneState(hit.zoneId);
        if (!zoneDef || !zoneState || !zoneState->isAlive()) {
            return;
        }
        AnatomyWoundRecord rec = AnatomyWoundHelper::buildWoundRecord(
            ctx.profile(), *zoneDef, *zoneState, hit,
            outcome.appliedLayerDamage, outcome.overkillEnergy,
            outcome.reachedStructuralLayer, ctx.tick());
        ctx.registerWound(std::move(rec));
    }
};

// Pass 3: evaluates cross-cut sever bonus, cascading limb detachment, and overkill gibbing.
class SeverAndGibPass final {
public:
    void execute(AnatomyStepContext& ctx,
                 const AnatomyHitInput& hit,
                 AnatomyHitOutcome& outcome) const {
        if (!outcome.hitApplied) {
            return;
        }
        const auto* zoneDef = ctx.findZoneDef(hit.zoneId);
        auto* zoneState = ctx.findZoneState(hit.zoneId);
        if (!zoneDef || !zoneState || !zoneState->isAlive()) {
            return;
        }

        const int32_t remaining = ctx.remainingNonArmorIntegrity(zoneDef->id);
        const int32_t maxStructural = std::max<int32_t>(1, ctx.maxNonArmorIntegrity(zoneDef->id));
        const bool penetratedToStructure =
            outcome.structuralDamageApplied > 0 || outcome.reachedStructuralLayer;

        const int32_t bonusSeverThreshold = computeBonusSeverThreshold(
            *zoneDef, *zoneState, hit, maxStructural, penetratedToStructure, outcome);

        const auto& cfg = ctx.profile().damageConfig;
        if (isGibEligible(*zoneDef, cfg, remaining, maxStructural, outcome)) {
            executeGib(ctx, *zoneDef, *zoneState, hit);
            return;
        }
        if (isSeverEligible(*zoneDef, cfg, remaining, maxStructural, bonusSeverThreshold,
                            penetratedToStructure, outcome)) {
            executeCleanSever(ctx, *zoneDef, hit);
        }
    }

private:
    static constexpr uint64_t kFractureSeedTag = 0x53434849534d4652ull; // "SCHISMFR"
    static constexpr int64_t kCrossCutThresholdBonusMilli = 150;
    static constexpr int64_t kFracturedThresholdBonusMilli = 150;
    static constexpr int64_t kMaxFragmentMassMilli = 100000000;
    static constexpr int64_t kMinImpulseMassMilli = 250;
    static constexpr int32_t kMinGibChunkMassMilli = 100;
    static constexpr int32_t kGibImpulseBonusMilli = 500;

    static int32_t computeBonusSeverThreshold(const AnatomyZoneDef& zoneDef,
                                              const AnatomyZoneState& zoneState,
                                              const AnatomyHitInput& hit,
                                              int32_t maxStructural,
                                              bool penetratedToStructure,
                                              AnatomyHitOutcome& outcome) noexcept {
        int32_t threshold = static_cast<int32_t>(
            (int64_t(maxStructural) * zoneDef.severIntegrityThresholdMilli) / kAnatomyMilliScale);
        if (penetratedToStructure &&
            hit.damageType == AnatomyDamageType::Slash &&
            zoneDef.severAngleBonusMilli > 0) {
            const int32_t cosDirMilli =
                AnatomyHitResolver::evaluateCutAlignmentMilli(hit.direction, zoneDef.localBoneAxis);
            const bool planeCrossesBone = hit.cutNormal.lengthSq() <= Fixed{} ||
                AnatomyHitResolver::evaluateCutAlignmentMilli(hit.cutNormal, zoneDef.localBoneAxis) >=
                    (kAnatomyMilliScale - zoneDef.cutAngleCosMaxMilli);
            if (cosDirMilli <= zoneDef.cutAngleCosMaxMilli && planeCrossesBone) {
                const int64_t extra =
                    (int64_t(hit.amount) * zoneDef.severAngleBonusMilli) / kAnatomyMilliScale;
                outcome.effectiveSeverEnergy += static_cast<int32_t>(
                    std::min<int64_t>(extra, kAnatomyMaxLayerIntegrity));
                threshold += static_cast<int32_t>(
                    (int64_t(maxStructural) * kCrossCutThresholdBonusMilli) / kAnatomyMilliScale);
            }
        }
        if (zoneState.fractured) {
            threshold += static_cast<int32_t>(
                (int64_t(maxStructural) * kFracturedThresholdBonusMilli) / kAnatomyMilliScale);
        }
        return threshold;
    }

    static bool isGibEligible(const AnatomyZoneDef& zoneDef,
                              const AnatomyDamageConfig& cfg,
                              int32_t remaining,
                              int32_t maxStructural,
                              const AnatomyHitOutcome& outcome) noexcept {
        const int64_t effGibMultMilli =
            (int64_t(zoneDef.gibOverkillMultiplierMilli) * cfg.gibThresholdScaleMilli) /
            kAnatomyMilliScale;
        return cfg.allowGibbing &&
            zoneDef.gibable &&
            zoneDef.gibOverkillMultiplierMilli > 0 &&
            effGibMultMilli > 0 &&
            remaining == 0 &&
            (int64_t(outcome.overkillEnergy) * kAnatomyMilliScale >=
             int64_t(maxStructural) * effGibMultMilli);
    }

    static bool isSeverEligible(const AnatomyZoneDef& zoneDef,
                                const AnatomyDamageConfig& cfg,
                                int32_t remaining,
                                int32_t maxStructural,
                                int32_t bonusSeverThreshold,
                                bool penetratedToStructure,
                                const AnatomyHitOutcome& outcome) noexcept {
        if (!cfg.allowDismemberment || !zoneDef.severable || !penetratedToStructure) {
            return false;
        }
        if (cfg.severThresholdScaleMilli <= kAnatomyMilliScale) {
            const int32_t scaledBonus = cfg.severThresholdScaleMilli == kAnatomyMilliScale
                ? bonusSeverThreshold
                : static_cast<int32_t>(
                      std::min<int64_t>(
                          maxStructural,
                          (int64_t(bonusSeverThreshold) * (2 * kAnatomyMilliScale - cfg.severThresholdScaleMilli)) /
                              kAnatomyMilliScale));
            return remaining == 0 ||
                (remaining <= scaledBonus &&
                 (outcome.structuralDamageApplied > 0 || outcome.effectiveSeverEnergy > 0));
        }
        const int64_t requiredOverkill =
            (int64_t(maxStructural) * (cfg.severThresholdScaleMilli - kAnatomyMilliScale)) /
            kAnatomyMilliScale;
        return remaining == 0 && int64_t(outcome.effectiveSeverEnergy) >= requiredOverkill;
    }

    static uint64_t deriveFractureSeed(const AnatomyStepContext& ctx,
                                       int64_t zoneId,
                                       uint64_t fragmentSalt,
                                       const AnatomyHitInput& hit) noexcept {
        // Pure hash derivation: deterministic across platforms without advancing body PCG32 state,
        // preserving exact v1/v2 golden body-state hashes.
        Hasher h;
        h.u64(kFractureSeedTag);
        h.i64(ctx.profile().id);
        h.u32(ctx.profile().version);
        h.u32(ctx.tick());
        h.i64(zoneId);
        h.u64(fragmentSalt);
        h.v3(hit.localPoint);
        h.v3(hit.direction);
        const uint64_t v = h.value();
        return v ? v : 1ull;
    }

    static Vec3 resolveCutNormal(const AnatomyZoneDef& zoneDef, const AnatomyHitInput& hit) noexcept {
        return hit.cutNormal.lengthSq() > Fixed{}
            ? fxNormalize(hit.cutNormal)
            : fxNormalize(zoneDef.localBoneAxis);
    }

    static int32_t resolveCapSurfaceTag(const AnatomyZoneDef& zoneDef) noexcept {
        if (zoneDef.capSurfaceTag > 0) {
            return zoneDef.capSurfaceTag;
        }
        for (auto it = zoneDef.layers.rbegin(); it != zoneDef.layers.rend(); ++it) {
            if (isStructuralLayer(it->kind) && it->surfaceCueTag > 0) {
                return it->surfaceCueTag;
            }
        }
        return zoneDef.layers.empty() ? 0 : zoneDef.layers.back().surfaceCueTag;
    }

    static AnatomyFractureStyle resolveFractureStyle(const AnatomyZoneDef& zoneDef, bool isGib) noexcept {
        if (zoneDef.fractureStyle != AnatomyFractureStyle::None) {
            return zoneDef.fractureStyle;
        }
        return isGib ? AnatomyFractureStyle::Voronoi3D : AnatomyFractureStyle::PlaneCut;
    }

    static Vec3 computeLinearImpulse(Vec3 direction,
                                     int32_t impulseScaleMilli,
                                     int32_t massMilli) noexcept {
        const Vec3 dir = direction.lengthSq() > Fixed{}
            ? fxNormalize(direction)
            : Vec3{Fixed{}, Fixed{}, 1_fx};
        const int64_t clampedMass = std::max<int64_t>(kMinImpulseMassMilli, massMilli);
        const Fixed mag = fxClamp(
            Fixed::fromRatio(int64_t(impulseScaleMilli) * 4, clampedMass),
            Fixed::fromRatio(1, 2), Fixed::fromInt(30));
        return dir * mag + Vec3{Fixed{}, Fixed::fromRatio(3, 2), Fixed{}};
    }

    static Vec3 computeAngularImpulse(Vec3 direction, Vec3 boneAxis) noexcept {
        const Vec3 dir = direction.lengthSq() > Fixed{}
            ? fxNormalize(direction)
            : Vec3{Fixed{}, Fixed{}, 1_fx};
        const Vec3 axis = fxNormalize(boneAxis);
        return Vec3{
            dir.y * axis.z - dir.z * axis.y,
            dir.z * axis.x - dir.x * axis.z,
            dir.x * axis.y - dir.y * axis.x
        } * Fixed::fromInt(6);
    }

    static void emitStumpForParent(AnatomyStepContext& ctx,
                                   const AnatomyZoneDef& detachedZone,
                                   const AnatomyHitInput& hit,
                                   uint64_t fractureSeed) {
        if (detachedZone.parentId == 0 || !ctx.isZoneAlive(detachedZone.parentId)) {
            return;
        }
        ctx.result().stumpCaps.push_back({
            detachedZone.parentId,
            detachedZone.id,
            detachedZone.stumpCapId,
            hit.localPoint,
            fxNormalize(detachedZone.localBoneAxis),
            hit.localPoint,
            resolveCutNormal(detachedZone, hit),
            fractureSeed,
            resolveCapSurfaceTag(detachedZone)
        });
    }

    static void executeCleanSever(AnatomyStepContext& ctx,
                                  const AnatomyZoneDef& rootZone,
                                  const AnatomyHitInput& hit) {
        const auto subtree = ctx.collectAliveSubtree(rootZone.id);
        if (subtree.empty()) {
            return;
        }

        int64_t totalMass = 0;
        for (int64_t id : subtree) {
            auto* zs = ctx.findZoneState(id);
            const auto* def = ctx.findZoneDef(id);
            if (!zs || !def) continue;
            zs->detached = true;
            ctx.removeWoundsForZone(id);
            totalMass += def->massMilli;
        }

        const int32_t clampedMass = static_cast<int32_t>(std::min<int64_t>(totalMass, kMaxFragmentMassMilli));
        const uint64_t fragmentId = ctx.registerFragment(rootZone.id, false);
        const uint64_t fSeed = deriveFractureSeed(ctx, rootZone.id, fragmentId, hit);
        emitStumpForParent(ctx, rootZone, hit, fSeed);

        ctx.result().severedFragments.push_back({
            fragmentId,
            rootZone.id,
            subtree,
            clampedMass,
            hit.localPoint,
            computeLinearImpulse(hit.direction, hit.impulseScaleMilli, clampedMass),
            computeAngularImpulse(hit.direction, rootZone.localBoneAxis),
            false,
            hit.localPoint,
            resolveCutNormal(rootZone, hit),
            fSeed,
            resolveFractureStyle(rootZone, false),
            resolveCapSurfaceTag(rootZone)
        });
    }

    static void executeGib(AnatomyStepContext& ctx,
                           const AnatomyZoneDef& zoneDef,
                           AnatomyZoneState& zoneState,
                           const AnatomyHitInput& hit) {
        const auto aliveChildren = ctx.directAliveChildren(zoneDef.id);
        zoneState.detached = true;
        zoneState.gibbed = true;
        ctx.removeWoundsForZone(zoneDef.id);
        for (int32_t& val : zoneState.layerIntegrity) val = 0;

        emitStumpForParent(ctx, zoneDef, hit, deriveFractureSeed(ctx, zoneDef.id, 0ull, hit));

        const uint32_t rawGibCount = ctx.profile().damageConfig.maxGibChunksPerZone > 0
            ? ctx.profile().damageConfig.maxGibChunksPerZone
            : ctx.profile().maxGibsPerSever;
        const uint32_t gibCount = std::clamp<uint32_t>(
            rawGibCount, 1u, static_cast<uint32_t>(kAnatomyMaxGibsPerSever));
        const int32_t chunkMass = std::max<int32_t>(kMinGibChunkMassMilli, zoneDef.massMilli / static_cast<int32_t>(gibCount));
        const Vec3 baseDir = hit.direction.lengthSq() > Fixed{}
            ? fxNormalize(hit.direction)
            : Vec3{Fixed{}, 1_fx, Fixed{}};
        const Vec3 cutNorm = resolveCutNormal(zoneDef, hit);
        const int32_t capTag = resolveCapSurfaceTag(zoneDef);
        const AnatomyFractureStyle style = resolveFractureStyle(zoneDef, true);

        for (uint32_t i = 0; i < gibCount; ++i) {
            const Fixed jx = Fixed::fromRatio(int64_t(ctx.rng().below(2001)) - 1000, 1000);
            const Fixed jy = Fixed::fromRatio(int64_t(ctx.rng().below(1001)) + 200, 1000);
            const Fixed jz = Fixed::fromRatio(int64_t(ctx.rng().below(2001)) - 1000, 1000);
            const Vec3 scatterDir = fxNormalize(baseDir + Vec3{jx, jy, jz});
            const uint64_t fragId = ctx.registerFragment(zoneDef.id, true);
            const uint64_t fSeed = deriveFractureSeed(ctx, zoneDef.id, fragId, hit);
            ctx.result().severedFragments.push_back({
                fragId,
                zoneDef.id,
                {zoneDef.id},
                chunkMass,
                hit.localPoint,
                computeLinearImpulse(scatterDir, hit.impulseScaleMilli + kGibImpulseBonusMilli, chunkMass),
                Vec3{jx * 8_fx, jy * 8_fx, jz * 8_fx},
                true,
                hit.localPoint,
                cutNorm,
                fSeed,
                style,
                capTag
            });
        }

        for (int64_t childId : aliveChildren) {
            const auto* childDef = ctx.findZoneDef(childId);
            if (childDef && ctx.isZoneAlive(childId)) {
                executeCleanSever(ctx, *childDef, hit);
            }
        }
    }
};

// Pass 4: evaluates vital-zone lethality, capability loss, and hidden-zone masks.
class VitalAndCapabilityPass final {
public:
    static void finalize(AnatomyStepContext& ctx,
                         const std::map<int32_t, int32_t>* previousSlots,
                         int32_t tickTraumaMilli,
                         const AnatomyTickImpactSummary& impactSummary = {}) {
        const bool anyVitalLethal = collectHiddenZonesAndVitalFailure(ctx);
        const bool fatal = anyVitalLethal ||
            (ctx.state().dead && ctx.result().repairedZones.empty());
        ctx.state().dead = fatal;
        ctx.result().fatal = fatal;

        AnatomyCapabilityReport report;
        report.slotsMilli = AnatomyStepContext::computeCapabilitySlots(ctx.profile(), ctx.state());
        report.fatal = fatal;
        evaluateCapabilityRules(
            ctx.profile().rules,
            previousSlots ? *previousSlots : report.slotsMilli,
            tickTraumaMilli,
            report);
        report.support = AnatomySupportEvaluator::evaluate(
            ctx.profile(), ctx.state(), report, impactSummary);
        ctx.result().capabilities = std::move(report);
    }

private:
    static bool collectHiddenZonesAndVitalFailure(AnatomyStepContext& ctx) {
        bool anyVitalLethal = false;
        ctx.result().hiddenZoneIds.clear();
        const auto& pZones = ctx.profile().zones;
        const auto& sZones = ctx.state().zones;
        const bool lockstep = (pZones.size() == sZones.size());
        auto sIt = sZones.begin();
        for (const auto& [zoneId, zoneDef] : pZones) {
            const AnatomyZoneState* zs = nullptr;
            if (lockstep && sIt != sZones.end() && sIt->first == zoneId) {
                zs = &sIt->second;
                ++sIt;
            } else {
                zs = ctx.findZoneState(zoneId);
            }
            if (!zs) continue;
            if (!zs->isAlive()) {
                ctx.result().hiddenZoneIds.push_back(zoneId);
                if (zoneDef.vital) anyVitalLethal = true;
            } else if (zoneDef.vital) {
                const bool armorOnly = AnatomyStepContext::isArmorOnlyZone(zoneDef);
                int64_t sum = 0;
                for (std::size_t i = 0; i < zoneDef.layers.size() && i < zs->layerIntegrity.size(); ++i) {
                    if (armorOnly || zoneDef.layers[i].kind != AnatomyLayerKind::Armor) {
                        sum += zs->layerIntegrity[i];
                    }
                }
                if (sum == 0) anyVitalLethal = true;
            }
        }
        return anyVitalLethal;
    }

    static int32_t lookupSlot(const std::map<int32_t, int32_t>& slots, int32_t slotId) noexcept {
        const auto it = slots.find(slotId);
        return it == slots.end() ? 0 : it->second;
    }

    static void evaluateCapabilityRules(const AnatomyCapabilityRules& rules,
                                        const std::map<int32_t, int32_t>& previousSlots,
                                        int32_t tickTraumaMilli,
                                        AnatomyCapabilityReport& report) {
        if (rules.crawlSlotId > 0) {
            report.crawling = lookupSlot(report.slotsMilli, rules.crawlSlotId) <= rules.crawlThresholdMilli;
        }
        if (rules.knockdownSlotId > 0) {
            const int32_t drop = lookupSlot(previousSlots, rules.knockdownSlotId) -
                                 lookupSlot(report.slotsMilli, rules.knockdownSlotId);
            report.knockedDown = drop >= rules.knockdownDropMilli;
        }
        for (int32_t slotId : rules.disarmSlotIds) {
            if (lookupSlot(previousSlots, slotId) > rules.disarmThresholdMilli &&
                lookupSlot(report.slotsMilli, slotId) <= rules.disarmThresholdMilli) {
                report.disarmedSlots.push_back(slotId);
            }
        }
        if (rules.staggerTraumaThresholdMilli > 0 &&
            tickTraumaMilli >= rules.staggerTraumaThresholdMilli) {
            report.staggered = true;
        }
    }
};

} // namespace aiverse::lib::mechanics
