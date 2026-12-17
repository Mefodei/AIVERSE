#pragma once
// anatomy-damage: thin transactional pipeline facade orchestrating AnatomyContext,
// AnatomyPasses, and AnatomyRepair over a working state copy.

#include "AnatomyContext.h"
#include "AnatomyPasses.h"
#include "AnatomyRepair.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <span>

namespace aiverse::lib::mechanics {

class AnatomyDamagePipeline final {
public:
    AnatomyDamagePipeline() noexcept
        : layerPass_(defaultPolicy_) {}

    explicit AnatomyDamagePipeline(const LayeredFleshDamagePolicy& customPolicy) noexcept
        : layerPass_(customPolicy) {}

    explicit AnatomyDamagePipeline(const LayeredFleshDamagePolicy&&) = delete;
    AnatomyDamagePipeline(const AnatomyDamagePipeline&) = delete;
    AnatomyDamagePipeline& operator=(const AnatomyDamagePipeline&) = delete;
    AnatomyDamagePipeline(AnatomyDamagePipeline&&) = delete;
    AnatomyDamagePipeline& operator=(AnatomyDamagePipeline&&) = delete;

    std::optional<AnatomyStepResult> step(
        const AnatomyProfileDef& profile,
        AnatomyBodyState& state,
        uint32_t tick,
        std::span<const AnatomyHitInput> hits,
        std::span<const AnatomyRepairCommand> repairs = {}) const {
        if (!AnatomyProfileValidator::validateState(profile, state) ||
            !policyTickOk(state.initialized, state.lastTick, tick) ||
            hits.size() > kPolicyMaxCommands ||
            repairs.size() > kPolicyMaxCommands) {
            return std::nullopt;
        }

        for (const auto& hit : hits) {
            if (!validateHitInput(profile, hit)) {
                return std::nullopt;
            }
        }
        for (const auto& cmd : repairs) {
            if (!validateRepairCommand(profile, cmd)) {
                return std::nullopt;
            }
        }

        // All inputs and state invariants passed validation above; apply in place
        // (avoids per-tick deep copies of zone maps/vectors while preserving invalid-input rollback).
        state.initialized = true;
        state.lastTick = tick;

        AnatomyStepResult result;
        AnatomyStepContext ctx(profile, state, tick, result);

        int32_t tickTraumaMilli = 0;
        AnatomyTickImpactSummary impactSummary{};
        if (hits.empty() && repairs.empty()) {
            VitalAndCapabilityPass::finalize(ctx, nullptr, 0, impactSummary);
        } else {
            const auto previousSlots = AnatomyStepContext::computeCapabilitySlots(profile, state);
            applyHits(ctx, hits, tickTraumaMilli, impactSummary);
            applyRepairs(ctx, repairs, result);
            VitalAndCapabilityPass::finalize(ctx, &previousSlots, tickTraumaMilli, impactSummary);
        }
        ctx.flushRng();

        return result;
    }

private:
    static constexpr int32_t kMaxImpulseScaleMilli = 100000;
    static constexpr int32_t kMaxCaliberRadiusMilli = 500;

    void applyHits(AnatomyStepContext& ctx,
                   std::span<const AnatomyHitInput> hits,
                   int32_t& tickTraumaMilli,
                   AnatomyTickImpactSummary& impactSummary) const {
        int64_t bestImpactScore = -1;
        for (const auto& hit : hits) {
            AnatomyHitOutcome outcome;
            layerPass_.execute(ctx, hit, outcome);
            fracturePass_.execute(ctx, hit, outcome);
            woundPass_.execute(ctx, hit, outcome);
            severPass_.execute(ctx, hit, outcome);
            if (!outcome.hitApplied) continue;
            tickTraumaMilli = static_cast<int32_t>(std::min<int64_t>(
                int64_t(tickTraumaMilli) + outcome.mitigatedTraumaMilli,
                kAnatomyMaxLayerIntegrity));
            recordStrongestImpact(hit, bestImpactScore, impactSummary);
        }
    }

    static void recordStrongestImpact(const AnatomyHitInput& hit,
                                      int64_t& bestImpactScore,
                                      AnatomyTickImpactSummary& impactSummary) noexcept {
        const int64_t score =
            int64_t(hit.amount) * std::max<int64_t>(1, hit.impulseScaleMilli);
        if (score <= bestImpactScore) return;
        bestImpactScore = score;
        impactSummary.strongestZoneId = hit.zoneId;
        impactSummary.strongestLocalPoint = hit.localPoint;
        impactSummary.strongestDirection = hit.direction.lengthSq() > Fixed{}
            ? fxNormalize(hit.direction)
            : Vec3{Fixed{}, Fixed{}, 1_fx};
        impactSummary.strongestImpulseMilli = hit.impulseScaleMilli;
    }

    static void applyRepairs(AnatomyStepContext& ctx,
                             std::span<const AnatomyRepairCommand> repairs,
                             AnatomyStepResult& result) {
        for (const auto& cmd : repairs) {
            if (AnatomyRepairService::apply(ctx, cmd)) {
                result.repairedZones.push_back(cmd.zoneId);
            } else {
                result.rejectedRepairs.push_back(cmd.zoneId);
            }
        }
    }

    static bool validateHitInput(const AnatomyProfileDef& profile,
                                 const AnatomyHitInput& hit) noexcept {
        return profile.zones.contains(hit.zoneId) &&
            isValidDamageType(hit.damageType) &&
            hit.amount > 0 && hit.amount <= kAnatomyMaxLayerIntegrity &&
            policyBounded(hit.localPoint) &&
            policyBounded(hit.direction) &&
            policyBounded(hit.cutNormal) &&
            hit.impulseScaleMilli >= 0 && hit.impulseScaleMilli <= kMaxImpulseScaleMilli &&
            hit.traumaAmountMilli >= 0 && hit.traumaAmountMilli <= kAnatomyMaxLayerIntegrity &&
            hit.caliberRadiusMilli >= 0 && hit.caliberRadiusMilli <= kMaxCaliberRadiusMilli;
    }

    static bool validateRepairCommand(const AnatomyProfileDef& profile,
                                      const AnatomyRepairCommand& cmd) noexcept {
        return profile.zones.contains(cmd.zoneId) &&
            static_cast<uint8_t>(cmd.kind) <= static_cast<uint8_t>(AnatomyRepairKind::ReattachZone) &&
            cmd.layerIndex >= -1 &&
            cmd.amount >= 0 && cmd.amount <= kAnatomyMaxLayerIntegrity;
    }

    LayeredFleshDamagePolicy defaultPolicy_;
    LayerMitigationPass layerPass_;
    FractureEvaluationPass fracturePass_;
    WoundEmissionPass woundPass_;
    SeverAndGibPass severPass_;
};

inline std::optional<AnatomyStepResult> stepAnatomy(
    const AnatomyProfileDef& profile,
    AnatomyBodyState& state,
    uint32_t tick,
    std::span<const AnatomyHitInput> hits,
    std::span<const AnatomyRepairCommand> repairs = {}) {
    AnatomyDamagePipeline pipeline;
    return pipeline.step(profile, state, tick, hits, repairs);
}

} // namespace aiverse::lib::mechanics
