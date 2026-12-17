#pragma once
// Data-driven articulated Box3D ragdoll supporting heterogeneous Schism archetypes
// (VIVID Humanoid, Combat Mech heavy rigid limbs, and 6/8-legged Spider / Quadruped).
// Part specs live in RagdollArchetypeSpecs.h; Box3D shape/joint builders in RagdollBox3dHelpers.h.

#include "RagdollBox3dHelpers.h"
#include "engine/animation/PhysicalPoseBlend.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace aiverse::demo::anatomy_fps {

struct DetachedRagdollPartSnapshot {
    int64_t zoneId = 0;
    int nodeIdx = -1;
    render::float3 position{};
    render::quat rotation{};
    render::float3 linearVelocity{};
    render::float3 angularVelocity{};
    float massKg = 10.0f;
};

class ArticulatedRagdoll final {
public:
    using SpiderLegChainDesc = SpiderRagdollLegChainDesc;

    ~ArticulatedRagdoll() { deactivate(); }

    bool active() const noexcept { return active_; }

    static std::vector<RagdollPartSpec> buildHumanoidSpecs(const VividRigHandles& rig) {
        return RagdollArchetypeSpecs::buildHumanoid(rig);
    }

    static std::vector<RagdollPartSpec> buildCombatMechSpecs(
        const render::Model& model,
        const lib::mechanics::AnatomyProfileDef& profile) {
        return RagdollArchetypeSpecs::buildCombatMech(model, profile);
    }

    static std::vector<RagdollPartSpec> buildSpiderSpecs(
        const render::Model& model,
        const std::vector<SpiderLegChainDesc>& legChains,
        int64_t bodyZoneId = 1) {
        return RagdollArchetypeSpecs::buildSpider(model, legChains, bodyZoneId);
    }

    static std::vector<RagdollPartSpec> buildSpiderSpecs(
        const render::Model& model,
        const std::vector<int64_t>& legZoneIds,
        int64_t bodyZoneId = 1) {
        return RagdollArchetypeSpecs::buildSpider(model, legZoneIds, bodyZoneId);
    }

    void deactivate() {
        if (!active_) return;
        for (auto& p : parts_) {
            if (b3Joint_IsValid(p.joint)) {
                b3DestroyJoint(p.joint, false);
                p.joint = {};
            }
        }
        for (auto& p : parts_) {
            if (b3Body_IsValid(p.body)) {
                b3DestroyBody(p.body);
                p.body = {};
            }
            p.alive = false;
        }
        parts_.clear();
        world_ = {};
        active_ = false;
        blendWeight_ = 0.0f;
        hydraulicTimer_ = 0.0f;
    }

    bool activate(SchismPhysicsWorld& physWorld,
                  const render::Model& model,
                  const std::vector<RagdollPartSpec>& specs,
                  const lib::mechanics::AnatomyBodyState& anatomy,
                  const render::mat4& modelWorld,
                  const std::vector<render::mat4>& liveNodeWorld,
                  bool aliveMuscleTone,
                  render::float3 initialLinearVel,
                  int64_t impactZoneId,
                  render::float3 impactWorldImpulse,
                  render::float3 toppleTorqueImpulse = {}) {
        deactivate();
        if (!physWorld.valid() || specs.empty() || liveNodeWorld.size() < model.nodes.size()) {
            return false;
        }
        world_ = physWorld.handle();
        const int groupIdx = -physWorld.allocateActorGroup();
        parts_.assign(specs.size(), RagPart{});

        std::vector<SpawnAnchor> anchors(specs.size());
        spawnBodies(specs, anatomy, modelWorld, liveNodeWorld, initialLinearVel, groupIdx, anchors);
        if (parts_.empty() || !parts_[0].alive) {
            deactivate();
            return false;
        }
        attachJoints(specs, anchors, aliveMuscleTone);
        applyInitialImpulse(impactZoneId, impactWorldImpulse, toppleTorqueImpulse);
        return true;
    }

    // Decays Combat Mech hydraulic resistance over ~1.4s so heavy limbs groan before slamming down.
    void updateHydraulicDecay(float dt) {
        if (!active_ || dt <= 0.0f) return;
        hydraulicTimer_ += dt;
        const float retain = std::clamp(1.0f - hydraulicTimer_ / kHydraulicDecayDurationSec, 0.0f, 1.0f);
        for (const auto& p : parts_) {
            if (!p.alive || !b3Joint_IsValid(p.joint) || p.jointKind != RagdollJointKind::Revolute) continue;
            if (p.baseMotorTorque > 0.0f) {
                b3RevoluteJoint_SetMaxMotorTorque(p.joint, p.baseMotorTorque * retain);
                if (retain <= kHydraulicCutoffFrac) b3RevoluteJoint_EnableMotor(p.joint, false);
            }
            if (p.baseSpringHertz > 0.0f) {
                b3RevoluteJoint_SetSpringHertz(p.joint, p.baseSpringHertz * retain);
                if (retain <= kHydraulicCutoffFrac) b3RevoluteJoint_EnableSpring(p.joint, false);
            }
        }
    }

    void setAliveMuscleTone(bool alive) {
        if (!active_) return;
        for (const auto& p : parts_) {
            if (!p.alive || !b3Joint_IsValid(p.joint)) continue;
            if (p.jointKind == RagdollJointKind::Spherical) b3SphericalJoint_EnableSpring(p.joint, alive);
            else if (p.jointKind == RagdollJointKind::Revolute) b3RevoluteJoint_EnableSpring(p.joint, alive);
        }
    }

    void applyImpactImpulse(int64_t zoneId,
                            render::float3 worldImpulse,
                            const render::float3* worldPoint = nullptr) {
        if (!active_ || render::length(worldImpulse) < kMinImpulseEps) return;
        b3BodyId target = (!parts_.empty() && parts_[0].alive) ? parts_[0].body : b3BodyId{};
        for (const auto& p : parts_) {
            if (p.alive && p.zoneId == zoneId && b3Body_IsValid(p.body)) {
                target = p.body;
                break;
            }
        }
        if (!b3Body_IsValid(target)) return;
        if (worldPoint != nullptr) {
            b3Body_ApplyLinearImpulse(target, SchismPhysicsUtil::toB3Vec(worldImpulse),
                                      SchismPhysicsUtil::toB3Vec(*worldPoint), true);
        } else {
            b3Body_ApplyLinearImpulseToCenter(target, SchismPhysicsUtil::toB3Vec(worldImpulse), true);
        }
    }

    // Breaks joints & removes bodies for a detached zone subtree; returns snapshots for shard spawn.
    std::vector<DetachedRagdollPartSnapshot> detachZone(int64_t zoneId) {
        std::vector<DetachedRagdollPartSnapshot> detached;
        if (!active_) return detached;
        for (auto& p : parts_) {
            if (!p.alive) continue;
            const bool parentDead = p.parentPart >= 0 &&
                                    static_cast<std::size_t>(p.parentPart) < parts_.size() &&
                                    !parts_[static_cast<std::size_t>(p.parentPart)].alive;
            if (p.zoneId != zoneId && !parentDead) continue;
            if (b3Body_IsValid(p.body)) detached.push_back(capturePartSnapshot(p));
            if (b3Joint_IsValid(p.joint)) { b3DestroyJoint(p.joint, true); p.joint = {}; }
            if (b3Body_IsValid(p.body))  { b3DestroyBody(p.body); p.body = {}; }
            p.alive = false;
        }
        return detached;
    }

    render::float3 rootWorldPos(render::float3 fallback) const noexcept {
        if (!active_ || parts_.empty() || !parts_[0].alive || !b3Body_IsValid(parts_[0].body)) {
            return fallback;
        }
        const b3WorldTransform t = b3Body_GetTransform(parts_[0].body);
        return SchismPhysicsUtil::fromB3Vec(t.p) +
               SchismPhysicsUtil::fromB3Quat(t.q).rotate(parts_[0].jointOffsetLocal);
    }

    // Reads Box3D bone transforms back into a skeleton Pose and blends via canonical blendPhysicalPose.
    void syncToPose(float dt,
                    const render::Model& model,
                    const render::mat4& modelWorld,
                    render::Pose& pose) {
        using namespace render;
        if (!active_ || parts_.empty() || !parts_[0].alive || pose.size() != model.nodes.size()) {
            return;
        }
        blendWeight_ = std::min(1.0f, blendWeight_ + std::max(kMinSyncStepSec, dt) * kBlendRampRate);

        Pose physPose = pose;
        std::vector<mat4> curWorld;
        worldMatrices(model, physPose, curWorld);

        const mat4 invModelWorld = modelWorld.inverse();
        const quat invModelWorldQ = SchismPhysicsUtil::qconjugate(qnormalize(rotationOf(modelWorld)));

        for (std::size_t i = 0; i < parts_.size(); ++i) {
            const auto& pt = parts_[i];
            if (!pt.alive || pt.nodeIdx < 0 ||
                static_cast<std::size_t>(pt.nodeIdx) >= physPose.size() ||
                !b3Body_IsValid(pt.body)) {
                continue;
            }
            applyPartTransformToPose(model, pt, i == 0u, invModelWorld, invModelWorldQ, physPose, curWorld);
            worldMatrices(model, physPose, curWorld);
        }
        (void)lib::animation::blendPhysicalPose(pose, physPose, {}, blendWeight_);
    }

private:
    static constexpr float kHydraulicDecayDurationSec = 1.4f;
    static constexpr float kHydraulicCutoffFrac = 0.01f;
    static constexpr float kMinImpulseEps = 1e-4f;
    static constexpr float kMinSyncStepSec = 0.016f;
    static constexpr float kBlendRampRate = 6.5f;
    static constexpr float kFloorClearanceM = 0.02f;
    static constexpr float kMinChildSegLenM = 0.04f;

    struct RagPart {
        int nodeIdx = -1;
        int parentPart = -1;
        int64_t zoneId = 0;
        RagdollJointKind jointKind = RagdollJointKind::None;
        b3BodyId body{};
        b3JointId joint{};
        render::float3 jointOffsetLocal{};
        float baseSpringHertz = 0.0f;
        float baseMotorTorque = 0.0f;
        bool alive = false;
    };

    struct SpawnAnchor {
        render::float3 jointPos{};
        render::quat jointRot{};
    };

    static bool isZoneAlive(const lib::mechanics::AnatomyBodyState& anatomy, int64_t zid) noexcept {
        if (zid <= 0) return true;
        const auto it = anatomy.zones.find(zid);
        return it == anatomy.zones.end() || it->second.isAlive();
    }

    static DetachedRagdollPartSnapshot capturePartSnapshot(const RagPart& p) noexcept {
        const b3WorldTransform xf = b3Body_GetTransform(p.body);
        return {
            p.zoneId, p.nodeIdx,
            SchismPhysicsUtil::fromB3Vec(xf.p),
            SchismPhysicsUtil::fromB3Quat(xf.q),
            SchismPhysicsUtil::fromB3Vec(b3Body_GetLinearVelocity(p.body)),
            SchismPhysicsUtil::fromB3Vec(b3Body_GetAngularVelocity(p.body)),
            b3Body_GetMass(p.body)
        };
    }

    void spawnBodies(const std::vector<RagdollPartSpec>& specs,
                     const lib::mechanics::AnatomyBodyState& anatomy,
                     const render::mat4& modelWorld,
                     const std::vector<render::mat4>& liveNodeWorld,
                     render::float3 initialLinearVel,
                     int groupIdx,
                     std::vector<SpawnAnchor>& outAnchors) {
        for (std::size_t i = 0; i < specs.size(); ++i) {
            const auto& sp = specs[i];
            auto& pt = parts_[i];
            pt.nodeIdx = sp.nodeIdx;
            pt.parentPart = sp.parentPart;
            pt.zoneId = sp.zoneId;
            pt.jointKind = sp.jointKind;
            pt.baseSpringHertz = sp.springHertz;
            pt.baseMotorTorque = sp.motorMaxTorque;

            if (sp.nodeIdx < 0 || static_cast<std::size_t>(sp.nodeIdx) >= liveNodeWorld.size() ||
                !isZoneAlive(anatomy, sp.zoneId)) {
                continue;
            }
            if (sp.parentPart >= 0 &&
                (static_cast<std::size_t>(sp.parentPart) >= parts_.size() ||
                 !parts_[static_cast<std::size_t>(sp.parentPart)].alive)) {
                continue;
            }
            spawnSingleBody(sp, modelWorld, liveNodeWorld, initialLinearVel, groupIdx, pt, outAnchors[i]);
        }
    }

    void spawnSingleBody(const RagdollPartSpec& sp,
                         const render::mat4& modelWorld,
                         const std::vector<render::mat4>& liveNodeWorld,
                         render::float3 initialLinearVel,
                         int groupIdx,
                         RagPart& pt,
                         SpawnAnchor& outAnchor) {
        using namespace render;
        const mat4 nodeW = modelWorld * liveNodeWorld[static_cast<std::size_t>(sp.nodeIdx)];
        const float3 jPos{nodeW.m[12], nodeW.m[13], nodeW.m[14]};
        const quat jRot = qnormalize(rotationOf(nodeW));
        outAnchor = {jPos, jRot};

        float3 centerWorld = jPos;
        float3 endPos = jPos + float3{0.0f, -sp.fallbackLen, 0.0f};
        if (sp.shapeKind == RagdollShapeKind::Capsule) {
            if (sp.childHintIdx >= 0 && static_cast<std::size_t>(sp.childHintIdx) < liveNodeWorld.size()) {
                const mat4 childW = modelWorld * liveNodeWorld[static_cast<std::size_t>(sp.childHintIdx)];
                const float3 cPos{childW.m[12], childW.m[13], childW.m[14]};
                if (length(cPos - jPos) > kMinChildSegLenM) endPos = cPos;
            } else if (sp.zoneId <= 4 && sp.material == SchismPhysicsMaterial::Organic) {
                endPos = jPos + float3{0.0f, sp.fallbackLen, 0.0f};
            }
            centerWorld = (jPos + endPos) * 0.5f;
        }

        const float minY = ((sp.shapeKind == RagdollShapeKind::Box)
            ? std::max(SchismPhysicsUtil::kMinHalfExtent, sp.boxHalfExtents.y)
            : std::max(SchismPhysicsUtil::kMinHalfExtent, sp.radius)) + kFloorClearanceM;

        b3BodyDef bd = b3DefaultBodyDef();
        bd.type = b3_dynamicBody;
        bd.position = SchismPhysicsUtil::toB3Vec({centerWorld.x, std::max(minY, centerWorld.y), centerWorld.z});
        bd.rotation = SchismPhysicsUtil::toB3Quat(jRot);
        bd.linearVelocity = SchismPhysicsUtil::toB3Vec(initialLinearVel);
        bd.linearDamping = sp.linearDamping;
        bd.angularDamping = sp.angularDamping;
        bd.enableSleep = true;
        bd.isAwake = true;

        pt.body = b3CreateBody(world_, &bd);
        if (!b3Body_IsValid(pt.body)) return;

        pt.jointOffsetLocal = RagdollBox3dFactory::attachPartShape(
            pt.body, sp, jPos, endPos, centerWorld, jRot, groupIdx);
        SchismPhysicsUtil::rescaleBodyMass(pt.body, sp.massOverrideKg);
        pt.alive = true;
    }

    void attachJoints(const std::vector<RagdollPartSpec>& specs,
                      const std::vector<SpawnAnchor>& anchors,
                      bool aliveMuscleTone) {
        for (std::size_t i = 0; i < specs.size(); ++i) {
            const auto& sp = specs[i];
            auto& pt = parts_[i];
            if (!pt.alive || sp.parentPart < 0 || sp.jointKind == RagdollJointKind::None) continue;
            const auto& par = parts_[static_cast<std::size_t>(sp.parentPart)];
            if (!par.alive) continue;
            pt.joint = RagdollBox3dFactory::createPartJoint(
                world_, par.body, pt.body, sp, anchors[i].jointPos, anchors[i].jointRot, aliveMuscleTone);
        }
    }

    void applyInitialImpulse(int64_t impactZoneId,
                             render::float3 impactWorldImpulse,
                             render::float3 toppleTorqueImpulse) {
        active_ = true;
        blendWeight_ = 0.0f;
        hydraulicTimer_ = 0.0f;
        applyImpactImpulse(impactZoneId, impactWorldImpulse);
        if (render::length(toppleTorqueImpulse) > kMinImpulseEps && b3Body_IsValid(parts_[0].body)) {
            b3Body_ApplyAngularImpulse(parts_[0].body,
                                       SchismPhysicsUtil::toB3Vec(toppleTorqueImpulse), true);
        }
    }

    static void applyPartTransformToPose(const render::Model& model,
                                         const RagPart& pt,
                                         bool isRootPart,
                                         const render::mat4& invModelWorld,
                                         render::quat invModelWorldQ,
                                         render::Pose& physPose,
                                         const std::vector<render::mat4>& curWorld) {
        using namespace render;
        const b3WorldTransform bt = b3Body_GetTransform(pt.body);
        const quat bodyWorldQ = SchismPhysicsUtil::fromB3Quat(bt.q);
        const float3 jointWorldP = SchismPhysicsUtil::fromB3Vec(bt.p) + bodyWorldQ.rotate(pt.jointOffsetLocal);

        const int parentNode = model.nodes[static_cast<std::size_t>(pt.nodeIdx)].parent;
        const mat4 parentModelM = (parentNode >= 0 && static_cast<std::size_t>(parentNode) < curWorld.size())
            ? curWorld[static_cast<std::size_t>(parentNode)]
            : mat4::identity();
        const quat parentModelQ = qnormalize(rotationOf(parentModelM));
        const quat desiredModelQ = qnormalize(invModelWorldQ * bodyWorldQ);
        physPose[static_cast<std::size_t>(pt.nodeIdx)].r =
            qnormalize(SchismPhysicsUtil::qconjugate(parentModelQ) * desiredModelQ);

        if (isRootPart) {
            physPose[static_cast<std::size_t>(pt.nodeIdx)].t =
                parentModelM.inverse().transformPoint(invModelWorld.transformPoint(jointWorldP));
        }
    }

    b3WorldId world_{};
    std::vector<RagPart> parts_;
    bool active_ = false;
    float blendWeight_ = 0.0f;
    float hydraulicTimer_ = 0.0f;
};

} // namespace aiverse::demo::anatomy_fps
