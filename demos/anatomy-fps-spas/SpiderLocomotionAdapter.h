#pragma once
// Presentation locomotion & collapse adapter bridging deterministic AnatomySupportReport
// (disabledSupportZoneIds, limpFactorMilli, balanceShiftMilli, collapseReason)
// to AIVERSE's native engine/render/SurfaceLocomotion controller and Box3D ragdoll.
// Arena AnimationEnvironment and leg-binding discovery live in ArenaLocomotionEnv.h.

#include "ArenaLocomotionEnv.h"
#include "ArticulatedRagdoll.h"
#include "engine/data/Json.h"
#include "engine/render/AnimationGraph.h"
#include "engine/render/SurfaceLocomotion.h"
#include <aiverselib/mechanics/anatomy/Anatomy.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace aiverse::demo::anatomy_fps {

struct SpiderLocomotionConfig {
    std::string bodyBone = "body";
    float clearance = 0.48f;
    float bodyRadius = 0.20f;
    float probe = 0.85f;
    float stepDistance = 0.18f;
    float stepHeight = 0.12f;
    float stepDuration = 0.20f;
    float turnSpeed = 4.5f;
    float maxSpeed = 1.6f;
    int minSupport = 0;   // 0 = auto (half of leg count: 8->4, 6->3, 4->2)
    int maxSwing = 0;     // 0 = auto (8->2, 6->1, 4->1)
    bool followSurface = false;
};

class SpiderLocomotionAdapter final {
public:
    bool init(const render::Model& model,
              const lib::mechanics::AnatomyProfileDef& profile,
              const SofArenaLevel* level,
              const SpiderLocomotionConfig& cfg = {}) {
        shutdown();
        config_ = cfg;

        const int bodyIdx = resolveBodyNode(model, config_.bodyBone);
        if (bodyIdx < 0) return false;
        config_.bodyBone = model.nodes[static_cast<std::size_t>(bodyIdx)].name;

        legBindings_ = discoverSpiderLegBindings(model, profile, config_.bodyBone, kMaxLegs);
        const int legCount = static_cast<int>(legBindings_.size());
        if (legCount < kMinLegs || legCount > kMaxLegs) {
            legBindings_.clear();
            return false;
        }

        minSupport_ = (config_.minSupport > 0)
            ? std::clamp(config_.minSupport, 1, legCount - 1)
            : std::max(1, legCount / 2);
        maxSwing_ = (config_.maxSwing > 0)
            ? std::clamp(config_.maxSwing, 1, std::max(1, legCount - minSupport_))
            : std::clamp(legCount >= 8 ? 2 : 1, 1, std::max(1, legCount - minSupport_));

        std::vector<ArticulatedRagdoll::SpiderLegChainDesc> ragChains;
        const Json unit = buildSurfaceLocomotionJson(model, ragChains);
        controller_ = render::SurfaceLocomotion::compile(model, unit, params_);
        env_ = makeArenaLocomotionEnvironment(level, render::mat4::identity());
        params_.environment = env_;

        ragdollSpecs_ = ArticulatedRagdoll::buildSpiderSpecs(model, ragChains, resolveBodyZoneId(profile));
        aliveLegCount_ = legCount;
        reset(render::mat4::identity());
        return controller_ != nullptr;
    }

    void shutdown() {
        ragdoll_.deactivate();
        controller_.reset();
        env_.reset();
        locoState_.reset();
        legBindings_.clear();
        ragdollSpecs_.clear();
        collapsed_ = false;
        aliveLegCount_ = 0;
        limpFactor_ = 0.0f;
        targetClearanceScale_ = 1.0f;
        smoothedClearanceScale_ = 1.0f;
        targetTilt_ = {};
        smoothedTilt_ = {};
    }

    void reset(const render::mat4& modelWorld) {
        ragdoll_.deactivate();
        collapsed_ = false;
        limpFactor_ = 0.0f;
        targetClearanceScale_ = 1.0f;
        smoothedClearanceScale_ = 1.0f;
        targetTilt_ = {};
        smoothedTilt_ = {};
        aliveLegCount_ = static_cast<int>(legBindings_.size());
        resetCounter_ += 1.0f;
        params_.set("adhesion", 1.0f);
        params_.set("reset", resetCounter_);
        params_.set("clearanceScale", 1.0f);
        params_.set("bodyTilt", render::float3{0.0f, 0.0f, 0.0f});
        params_.set("velocity", render::float3{0.0f, 0.0f, 0.0f});
        for (const auto& b : legBindings_) {
            params_.set(b.enabledParam, 1.0f);
        }
        if (env_) env_->modelToWorld = modelWorld;
        locoState_.reset();
    }

    // Consumes AnatomySupportReport to disable amputated legs, drive asymmetric sag/tilt,
    // and perform zero-pop Box3D ragdoll handover upon SupportLost / VitalFailure.
    void applySupportReport(const lib::mechanics::AnatomyBodyState& anatomy,
                            const lib::mechanics::AnatomySupportReport& support,
                            bool dead,
                            SchismPhysicsWorld* physWorld,
                            const render::Model& model,
                            const render::mat4& bodyWorld,
                            const render::mat4& modelWorld,
                            const std::vector<render::mat4>& liveNodeWorld) {
        updateLegEnabledParams(anatomy, support);
        const render::float3 shiftDir = updateLimpSagAndTilt(support);
        for (int64_t zid : support.disabledSupportZoneIds) {
            (void)ragdoll_.detachZone(zid);
        }
        triggerCollapseIfNeeded(anatomy, support, dead, shiftDir, physWorld,
                                model, bodyWorld, modelWorld, liveNodeWorld);
    }

    // Evaluates either Box3D ragdoll readback (when collapsed) or native SurfaceLocomotion gait.
    void updateAndSolve(float dt,
                        const render::Model& model,
                        const render::mat4& modelWorld,
                        render::float3 desiredLocalVelocity,
                        render::Pose& pose) {
        if (collapsed_ && ragdoll_.active()) {
            ragdoll_.syncToPose(dt, model, modelWorld, pose);
            return;
        }
        if (!controller_) return;

        const float smooth = (dt > 0.0f) ? std::min(1.0f, dt * kTiltSmoothRate) : 1.0f;
        smoothedClearanceScale_ += (targetClearanceScale_ - smoothedClearanceScale_) * smooth;
        smoothedTilt_ = render::lerp(smoothedTilt_, targetTilt_, smooth);

        const float speedScale = std::max(kMinLimpSpeedScale, 1.0f - kLimpSpeedPenalty * limpFactor_);
        const render::float3 scaledVel = collapsed_ ? render::float3{} : (desiredLocalVelocity * speedScale);

        if (env_) env_->modelToWorld = modelWorld;
        params_.set("velocity", scaledVel);
        params_.set("clearanceScale", smoothedClearanceScale_);
        params_.set("bodyTilt", smoothedTilt_);
        params_.set("adhesion", collapsed_ ? 0.0f : 1.0f);

        controller_->solve(model, params_, pose, dt, locoState_, 1.0f);
    }

    bool valid() const noexcept { return controller_ != nullptr; }
    bool isCollapsed() const noexcept { return collapsed_; }
    bool isRagdollActive() const noexcept { return ragdoll_.active(); }
    int aliveLegCount() const noexcept { return aliveLegCount_; }
    int totalLegCount() const noexcept { return static_cast<int>(legBindings_.size()); }
    int minSupport() const noexcept { return minSupport_; }
    float limpFactor() const noexcept { return limpFactor_; }
    const render::SurfaceLocomotionReport& report() const noexcept { return locoState_.report; }
    const std::vector<SpiderLegBinding>& legBindings() const noexcept { return legBindings_; }
    ArticulatedRagdoll& ragdoll() noexcept { return ragdoll_; }
    const ArticulatedRagdoll& ragdoll() const noexcept { return ragdoll_; }

private:
    static constexpr int kMinLegs = 3;
    static constexpr int kMaxLegs = 16;
    static constexpr float kMaxLimpClearanceDrop = 0.28f;
    static constexpr float kMinClearanceScale = 0.55f;
    static constexpr float kMaxLimpTiltRad = 0.24f;
    static constexpr float kTiltSmoothRate = 8.0f;
    static constexpr float kMinLimpSpeedScale = 0.25f;
    static constexpr float kLimpSpeedPenalty = 0.55f;
    static constexpr float kImpactImpulseScale = 0.015f;
    static constexpr float kMinImpactImpulse = 4.0f;
    static constexpr float kMaxImpactImpulse = 28.0f;
    static constexpr float kRolloverPitchTorque = 9.5f;
    static constexpr float kRolloverRollTorque = 11.0f;

    static int resolveBodyNode(const render::Model& model, const std::string& preferred) {
        int idx = model.findNode(preferred);
        if (idx < 0) idx = model.findNode("cephalothorax");
        if (idx < 0) idx = model.findNode("root");
        return idx;
    }

    static int64_t resolveBodyZoneId(const lib::mechanics::AnatomyProfileDef& profile) noexcept {
        for (const auto& [zid, zdef] : profile.zones) {
            if (zdef.parentId == 0) return zid;
        }
        return 1;
    }

    Json buildSurfaceLocomotionJson(const render::Model& model,
                                    std::vector<ArticulatedRagdoll::SpiderLegChainDesc>& outRagChains) {
        params_ = render::AnimationParameters{};
        params_.set("velocity", render::float3{0.0f, 0.0f, 0.0f});
        params_.set("adhesion", 1.0f);
        params_.set("reset", 0.0f);
        params_.set("clearanceScale", 1.0f);
        params_.set("bodyTilt", render::float3{0.0f, 0.0f, 0.0f});

        Json legsJson = Json::array();
        outRagChains.reserve(legBindings_.size());
        for (const auto& b : legBindings_) {
            params_.set(b.enabledParam, 1.0f);
            Json leg = Json::object();
            leg.set("hip", Json::string(model.nodes[static_cast<std::size_t>(b.hipNode)].name));
            leg.set("knee", Json::string(model.nodes[static_cast<std::size_t>(b.kneeNode)].name));
            leg.set("foot", Json::string(model.nodes[static_cast<std::size_t>(b.footNode)].name));
            leg.set("enabledParameter", Json::string(b.enabledParam));
            legsJson.push(leg);
            outRagChains.push_back({b.hipNode, b.kneeNode, b.footNode, b.zoneIds.empty() ? 0 : b.zoneIds.front()});
        }

        Json unit = Json::object();
        unit.set("op", Json::string("surfaceLocomotion"));
        unit.set("bone", Json::string(config_.bodyBone));
        unit.set("velocity", Json::string("velocity"));
        unit.set("adhesion", Json::string("adhesion"));
        unit.set("resetParameter", Json::string("reset"));
        unit.set("clearanceScaleParameter", Json::string("clearanceScale"));
        unit.set("bodyTiltParameter", Json::string("bodyTilt"));
        unit.set("clearance", Json::number(static_cast<double>(config_.clearance)));
        unit.set("bodyRadius", Json::number(static_cast<double>(std::min(config_.bodyRadius, config_.clearance * 0.95f))));
        unit.set("probe", Json::number(static_cast<double>(config_.probe)));
        unit.set("stepDistance", Json::number(static_cast<double>(config_.stepDistance)));
        unit.set("stepHeight", Json::number(static_cast<double>(config_.stepHeight)));
        unit.set("stepDuration", Json::number(static_cast<double>(config_.stepDuration)));
        unit.set("turnSpeed", Json::number(static_cast<double>(config_.turnSpeed)));
        unit.set("maxSpeed", Json::number(static_cast<double>(config_.maxSpeed)));
        unit.set("minSupport", Json::number(static_cast<int64_t>(minSupport_)));
        unit.set("maxSwing", Json::number(static_cast<int64_t>(maxSwing_)));
        unit.set("followSurface", Json::fromBool(config_.followSurface));
        unit.set("world", Json::fromBool(true));
        unit.set("legs", legsJson);
        return unit;
    }

    void updateLegEnabledParams(const lib::mechanics::AnatomyBodyState& anatomy,
                                const lib::mechanics::AnatomySupportReport& support) {
        int aliveLegs = 0;
        for (const auto& b : legBindings_) {
            bool legAlive = true;
            for (int64_t zid : b.zoneIds) {
                const auto it = anatomy.zones.find(zid);
                const bool deadZone = (it != anatomy.zones.end() && !it->second.isAlive());
                const bool disabled = std::find(support.disabledSupportZoneIds.begin(),
                                                support.disabledSupportZoneIds.end(),
                                                zid) != support.disabledSupportZoneIds.end();
                if (deadZone || disabled) {
                    legAlive = false;
                    break;
                }
            }
            params_.set(b.enabledParam, legAlive ? 1.0f : 0.0f);
            if (legAlive) ++aliveLegs;
        }
        aliveLegCount_ = aliveLegs;
    }

    render::float3 updateLimpSagAndTilt(const lib::mechanics::AnatomySupportReport& support) noexcept {
        using namespace render;
        limpFactor_ = std::clamp(static_cast<float>(support.limpFactorMilli) * 0.001f, 0.0f, 1.0f);
        const float3 shiftLocal{
            static_cast<float>(support.balanceShiftMilli.x.toDouble()) * 0.001f,
            0.0f,
            static_cast<float>(support.balanceShiftMilli.z.toDouble()) * 0.001f
        };
        const float shiftLen = length(shiftLocal);
        const float3 shiftDir = (shiftLen > 1e-4f) ? (shiftLocal * (1.0f / shiftLen)) : float3{};

        targetClearanceScale_ = std::clamp(1.0f - kMaxLimpClearanceDrop * limpFactor_, kMinClearanceScale, 1.0f);
        const float maxTiltRad = kMaxLimpTiltRad * limpFactor_;
        // Right-hand rule: +X pitch tilts +Y toward +Z; -Z roll tilts +Y toward +X.
        targetTilt_ = {shiftDir.z * maxTiltRad, 0.0f, -shiftDir.x * maxTiltRad};
        return shiftDir;
    }

    void triggerCollapseIfNeeded(const lib::mechanics::AnatomyBodyState& anatomy,
                                 const lib::mechanics::AnatomySupportReport& support,
                                 bool dead,
                                 render::float3 shiftDir,
                                 SchismPhysicsWorld* physWorld,
                                 const render::Model& model,
                                 const render::mat4& bodyWorld,
                                 const render::mat4& modelWorld,
                                 const std::vector<render::mat4>& liveNodeWorld) {
        using namespace render;
        const float3 impactLocal{
            static_cast<float>(support.lastImpactDirection.x.toDouble()),
            static_cast<float>(support.lastImpactDirection.y.toDouble()),
            static_cast<float>(support.lastImpactDirection.z.toDouble())
        };
        const float3 worldImpactDir = (length(impactLocal) > 1e-4f)
            ? normalize(bodyWorld.transformDir(impactLocal))
            : bodyWorld.transformDir({0.0f, 0.0f, -1.0f});
        const float impulseMag = std::clamp(
            static_cast<float>(support.lastImpactImpulseMilli) * kImpactImpulseScale,
            kMinImpactImpulse, kMaxImpactImpulse);
        const float3 worldImpulse = worldImpactDir * impulseMag + float3{0.0f, 1.5f, 0.0f};

        if (ragdoll_.active()) {
            ragdoll_.setAliveMuscleTone(!dead);
            ragdoll_.applyImpactImpulse(support.lastImpactZoneId, worldImpulse);
            return;
        }
        const bool shouldCollapse =
            dead ||
            support.collapseReason != lib::mechanics::AnatomyCollapseReason::None ||
            aliveLegCount_ < minSupport_;
        if (!shouldCollapse) return;

        collapsed_ = true;
        params_.set("adhesion", 0.0f);
        params_.set("velocity", float3{0.0f, 0.0f, 0.0f});
        const float3 worldTorque = bodyWorld.transformDir(
            {shiftDir.z * kRolloverPitchTorque, 0.0f, -shiftDir.x * kRolloverRollTorque});
        if (physWorld != nullptr && !ragdollSpecs_.empty()) {
            (void)ragdoll_.activate(
                *physWorld, model, ragdollSpecs_, anatomy, modelWorld, liveNodeWorld,
                !dead, worldImpactDir * 1.1f, support.lastImpactZoneId, worldImpulse, worldTorque);
        }
    }

    SpiderLocomotionConfig config_{};
    std::shared_ptr<const render::SurfaceLocomotion> controller_;
    render::AnimationParameters params_;
    render::SurfaceLocomotionState locoState_;
    std::shared_ptr<render::AnimationEnvironment> env_;
    std::vector<SpiderLegBinding> legBindings_;
    std::vector<RagdollPartSpec> ragdollSpecs_;
    ArticulatedRagdoll ragdoll_;
    int minSupport_ = 4;
    int maxSwing_ = 2;
    int aliveLegCount_ = 0;
    bool collapsed_ = false;
    float resetCounter_ = 0.0f;
    float limpFactor_ = 0.0f;
    float targetClearanceScale_ = 1.0f;
    float smoothedClearanceScale_ = 1.0f;
    render::float3 targetTilt_{};
    render::float3 smoothedTilt_{};
};

} // namespace aiverse::demo::anatomy_fps
