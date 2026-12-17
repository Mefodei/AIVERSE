#pragma once
// AI locomotion, collapse-to-ragdoll handover, mocap/procedural pose evaluation,
// facial pain/death synthesis, and node-to-anatomy-zone mapping for VIVID humanoids.

#include "ActorHitboxSync.h"
#include "ArticulatedRagdoll.h"
#include "VividActorLoader.h"
#include "VividEnemyPose.h"
#include "VividGoreSpawner.h"
#include "engine/character/vivid/Face.h"
#include "engine/character/vivid/HumanIdleFace.h"
#include "engine/character/vivid/HumanRig.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace aiverse::demo::anatomy_fps {

namespace vivid_ai {
constexpr float kPi = 3.14159265f;
constexpr float kTwoPi = 6.2831853f;
constexpr float kCollapseSpeedPerSec = 1.72f;
constexpr float kRagdollHandoverProgress = 0.36f;
constexpr float kBleedDripIntervalSec = 2.2f;
constexpr float kActorCollisionRadius = 0.45f;
constexpr float kPatrolRadiusX = 3.4f;
constexpr float kPatrolRadiusZ = 1.8f;
constexpr float kAdvanceStopDist = 2.4f;
} // namespace vivid_ai

struct VividEnemyKinematicsState {
    render::float3 homePos{};
    render::float3 worldPos{};
    float yawRad = 0.0f;
    float animTime = 0.0f;
    float walkTime = 0.0f;
    float movingRatio = 0.0f;
    float locoBlend = 0.0f;
    bool advancingMode = false;
    float patrolPhase = 0.0f;
    EnemyFallState fallState = EnemyFallState::Standing;
    bool ragdollHandoverPending = false;
    float collapseProgress = 0.0f;
    float balanceShiftX = 1.0f;
    float limpFactor = 0.0f;
    float limpSideSign = 1.0f;
    int64_t impactZoneId = 0;
    render::float3 impactLocalDir{0.0f, 0.0f, -1.0f};
    render::float3 pendingImpactWorldImpulse{};
    float staggerTimer = 0.0f;
    float painTimer = 0.0f;
    float bleedDripTimer = 0.0f;
    float deathHeadRollSign = 1.0f;
    bool hadChestArmor = false;
    bool crawling = false;
    bool dead = false;
    bool disarmed = false;
    int32_t lastLocomotionMilli = 1000;
    int32_t lastGripLMilli = 1000;
    int32_t lastGripRMilli = 1000;

    void resetCombatState(uint64_t seed) noexcept {
        crawling = false;
        dead = false;
        disarmed = false;
        fallState = EnemyFallState::Standing;
        ragdollHandoverPending = false;
        collapseProgress = 0.0f;
        balanceShiftX = 1.0f;
        limpFactor = 0.0f;
        limpSideSign = 1.0f;
        impactZoneId = 0;
        impactLocalDir = {0.0f, 0.0f, -1.0f};
        pendingImpactWorldImpulse = {};
        staggerTimer = 0.0f;
        painTimer = 0.0f;
        bleedDripTimer = 0.0f;
        animTime = static_cast<float>(seed % 97u) * 0.04f;
        walkTime = 0.0f;
        movingRatio = 0.0f;
        locoBlend = 0.0f;
        advancingMode = false;
        patrolPhase = static_cast<float>(seed % 31u) * 0.2f;
        lastLocomotionMilli = 1000;
        lastGripLMilli = 1000;
        lastGripRMilli = 1000;
    }
};

struct VividEnemyAiLocomotion final {
    static bool isLegLost(const lib::mechanics::AnatomyBodyState& anatomy, int64_t upper, int64_t lower) noexcept {
        return (anatomy.zones.contains(upper) && !anatomy.zones.at(upper).isAlive()) ||
               (anatomy.zones.contains(lower) && !anatomy.zones.at(lower).isAlive());
    }

    static void steerYawToward(float& yawRad, float dx, float dz, float rate, float dt) noexcept {
        const float targetYaw = std::atan2(dx, dz);
        float diff = targetYaw - yawRad;
        while (diff > vivid_ai::kPi) diff -= vivid_ai::kTwoPi;
        while (diff < -vivid_ai::kPi) diff += vivid_ai::kTwoPi;
        yawRad += diff * std::min(1.0f, dt * rate);
    }

    static void stepCollapseState(float dt,
                                  EnemyReactionMode reactionMode,
                                  SchismPhysicsWorld* physWorld,
                                  const VividModelBundle* bundle,
                                  const std::vector<RagdollPartSpec>& ragdollSpecs,
                                  const lib::mechanics::AnatomyBodyState& anatomy,
                                  const render::mat4& bodyFrame,
                                  const render::mat4& modelWorld,
                                  const std::vector<render::mat4>& facePose,
                                  ArticulatedRagdoll& ragdoll,
                                  VividEnemyKinematicsState& k,
                                  std::vector<BloodPool>& bloodPools,
                                  Random& visualRng) {
        if (k.fallState == EnemyFallState::CollapsingIK) {
            k.collapseProgress = std::min(1.0f, k.collapseProgress + dt * vivid_ai::kCollapseSpeedPerSec);
            if (reactionMode == EnemyReactionMode::HybridIkRagdoll &&
                k.ragdollHandoverPending && k.collapseProgress >= vivid_ai::kRagdollHandoverProgress &&
                physWorld && bundle && bundle->asset.head) {
                k.ragdollHandoverPending = false;
                const render::float3 sideW = bodyFrame.transformDir(
                    {k.balanceShiftX * 0.65f, -1.45f, k.impactLocalDir.z * 0.55f});
                if (ragdoll.activate(*physWorld, *bundle->asset.head, ragdollSpecs, anatomy,
                                     modelWorld, facePose, !k.dead,
                                     sideW, k.impactZoneId, k.pendingImpactWorldImpulse * 0.45f)) {
                    k.fallState = EnemyFallState::RagdollActive;
                }
            } else if (k.collapseProgress >= 1.0f) {
                k.fallState = EnemyFallState::Downed;
                const render::float3 hipSpot = bodyFrame.transformPoint({k.balanceShiftX * 0.16f, 0.02f, 0.0f});
                VividGoreSpawner::spawnBloodPool(bloodPools, {hipSpot.x, 0.018f, hipSpot.z}, 0.36f, visualRng);
            }
        } else if (k.fallState == EnemyFallState::RagdollActive && ragdoll.active()) {
            if (reactionMode == EnemyReactionMode::BiomechanicalIK ||
                reactionMode == EnemyReactionMode::ClipsOnly) {
                ragdoll.deactivate();
                k.fallState = EnemyFallState::Downed;
                k.collapseProgress = 1.0f;
            }
        }
    }

    template <typename SlideFn>
    static void stepStandingMovement(float dt,
                                     const render::float3& playerPos,
                                     EnemyBehaviorMode behavior,
                                     const VividModelBundle* bundle,
                                     VividEnemyKinematicsState& k,
                                     SlideFn&& slideOnYard) {
        k.movingRatio = 0.0f;
        k.advancingMode = false;
        if (k.dead || k.fallState != EnemyFallState::Standing || behavior == EnemyBehaviorMode::StandTarget) {
            // StandTarget preserves spawn facing so rear exit wounds can be inspected cleanly.
            return;
        }
        const float speedFactor = static_cast<float>(k.lastLocomotionMilli) / 1000.0f;
        const float limpSlow = 1.0f - k.limpFactor * 0.42f;
        const float walkSpeed = (bundle && bundle->hasMocapWalk && bundle->mocapWalk.speed > 0.1f)
            ? std::clamp(bundle->mocapWalk.speed * bundle->modelScale, 0.85f, 1.85f)
            : 1.15f;
        const float advanceSpeed = (bundle && bundle->hasMocapAdvance && bundle->mocapAdvance.speed > 0.1f)
            ? std::clamp(bundle->mocapAdvance.speed * bundle->modelScale, 1.35f, 2.85f)
            : (walkSpeed * 1.45f);

        if (behavior == EnemyBehaviorMode::PatrolYard && k.staggerTimer <= 0.0f) {
            const float moveSpeed = walkSpeed * std::max(0.32f, speedFactor * limpSlow);
            k.patrolPhase += dt * 0.55f * limpSlow;
            const render::float3 target{
                k.homePos.x + std::sin(k.patrolPhase) * vivid_ai::kPatrolRadiusX,
                0.0f,
                k.homePos.z + std::cos(k.patrolPhase * 0.7f) * vivid_ai::kPatrolRadiusZ
            };
            const render::float3 delta = target - k.worldPos;
            const float dist = std::hypot(delta.x, delta.z);
            if (dist > 0.08f) {
                steerYawToward(k.yawRad, delta.x, delta.z, 5.0f, dt);
                k.worldPos.x += (delta.x / dist) * moveSpeed * dt;
                k.worldPos.z += (delta.z / dist) * moveSpeed * dt;
                k.worldPos = slideOnYard(k.worldPos, vivid_ai::kActorCollisionRadius);
                k.walkTime += dt * std::max(0.42f, speedFactor * limpSlow);
                k.movingRatio = 1.0f;
            }
        } else if (behavior == EnemyBehaviorMode::AdvanceToPlayer) {
            k.advancingMode = true;
            const render::float3 toP = playerPos - k.worldPos;
            const float dist = std::hypot(toP.x, toP.z);
            if (dist > 0.05f) steerYawToward(k.yawRad, toP.x, toP.z, 6.5f, dt);
            if (dist > vivid_ai::kAdvanceStopDist && k.staggerTimer <= 0.0f) {
                const float moveSpeed = advanceSpeed * std::max(0.32f, speedFactor * limpSlow);
                k.worldPos.x += (toP.x / dist) * moveSpeed * dt;
                k.worldPos.z += (toP.z / dist) * moveSpeed * dt;
                k.worldPos = slideOnYard(k.worldPos, vivid_ai::kActorCollisionRadius);
                k.walkTime += dt * std::max(0.45f, speedFactor * limpSlow);
                k.movingRatio = 1.0f;
            }
        }
    }

    static void evaluateFaceAndComposePose(float dt,
                                           const VividModelBundle& bundle,
                                           const VividEnemyKinematicsState& k,
                                           const vivid::HumanIdleFaceSettings& idleFaceCfg,
                                           vivid::FaceController& face,
                                           render::Pose& pose,
                                           const std::vector<render::mat4>& nodeWorld,
                                           std::vector<render::mat4>& outFacePose) {
        (void)vivid::humanIdleFace(face, k.animTime, idleFaceCfg);
        if ((k.painTimer > 0.0f || k.fallState != EnemyFallState::Standing) && !k.dead) {
            const float intensity = std::clamp(std::max(k.painTimer / 0.95f, 0.45f), 0.0f, 1.0f);
            face.setEmotion(vivid::Emotion::Surprise, 0.72f * intensity);
            face.set(vivid::Layer::Tracking, vivid::Channel::JawOpen, 0.52f * intensity);
        } else if (k.dead) {
            face.set(vivid::Layer::Tracking, vivid::Channel::EyeBlinkLeft, 1.0f);
            face.set(vivid::Layer::Tracking, vivid::Channel::EyeBlinkRight, 1.0f);
            face.set(vivid::Layer::Tracking, vivid::Channel::JawOpen, 0.14f);
        }
        if (dt <= 0.0f || dt > 0.5f) face.snap();
        else face.advance(dt);

        if (bundle.isSkinnedActor) {
            if (bundle.morphBinding.routes() > 0) {
                (void)bundle.morphBinding.apply(face.frame(), pose, 1.0f);
            }
            outFacePose = nodeWorld;
        } else {
            outFacePose.resize(nodeWorld.size());
            if (!bundle.asset.rig.compose(nodeWorld, outFacePose, face.frame())) {
                outFacePose = nodeWorld;
            }
        }
    }

    static void evaluateLivePose(float dt,
                                 const VividModelBundle& bundle,
                                 const render::AnimClip& idleClip,
                                 const render::AnimClip& walkClip,
                                 const VividRigHandles& rig,
                                 const lib::mechanics::AnatomyBodyState& anatomy,
                                 const VividEnemyKinematicsState& k,
                                 const render::mat4& modelToBody,
                                 const render::mat4& modelWorld,
                                 const vivid::HumanIdleFaceSettings& idleFaceCfg,
                                 render::BvhWalkStanceLock& stanceLock,
                                 ArticulatedRagdoll& ragdoll,
                                 ActorHitboxSync& hitboxSync,
                                 vivid::FaceController& face,
                                 render::Pose& pose,
                                 std::vector<render::mat4>& nodeWorld,
                                 std::vector<render::mat4>& facePose) {
        using namespace render;
        if (!bundle.asset.head) return;
        const auto& model = *bundle.asset.head;
        bindPose(model, pose);

        if (idleClip.duration > 0.0f) {
            const float sampleT = (!k.dead && k.fallState == EnemyFallState::Standing)
                ? std::fmod(k.animTime, idleClip.duration) : 0.0f;
            sampleClip(idleClip, sampleT, pose);
        }

        if (!k.dead && k.fallState == EnemyFallState::Standing && k.locoBlend > 0.01f) {
            const bool useAdv = k.advancingMode && bundle.hasMocapAdvance;
            if (useAdv || bundle.hasMocapWalk) {
                const auto& mocap = useAdv ? bundle.mocapAdvance : bundle.mocapWalk;
                const float ct = std::fmod(k.walkTime, mocap.clip.duration);
                sampleClip(mocap.clip, ct, pose, k.locoBlend);
                if (rig.root >= 0 && static_cast<std::size_t>(rig.root) < pose.size()) {
                    pose[static_cast<std::size_t>(rig.root)].t = model.nodes[static_cast<std::size_t>(rig.root)].t;
                }
                const std::array<float, 2> w{
                    bvhWalkStanceAt(mocap.stance, mocap.keyTime, mocap.clip.duration, 0, ct) * k.locoBlend,
                    bvhWalkStanceAt(mocap.stance, mocap.keyTime, mocap.clip.duration, 1, ct) * k.locoBlend
                };
                (void)stanceLock.apply(model, pose, modelWorld, mocap.legs, w);
            } else if (walkClip.duration > 0.0f) {
                sampleClip(walkClip, std::fmod(k.walkTime, walkClip.duration), pose, k.locoBlend);
            }
        }

        if (ragdoll.active()) {
            ragdoll.syncToPose(dt, model, modelWorld, pose);
        } else {
            const VividPoseState poseSt{
                k.fallState, k.dead, k.animTime, k.walkTime, k.locoBlend,
                k.collapseProgress, k.balanceShiftX,
                k.impactLocalDir.x, k.impactLocalDir.z, k.impactZoneId,
                k.staggerTimer, k.limpFactor, k.limpSideSign,
                isLegLost(anatomy, 11, 12), isLegLost(anatomy, 13, 14),
                isLegLost(anatomy, 5, 6), isLegLost(anatomy, 8, 9),
                bundle.modelScale, k.deathHeadRollSign
            };
            VividEnemyPose::applyCombatTraumaPose(model, rig, poseSt, pose);
        }

        worldMatrices(model, pose, nodeWorld);
        hitboxSync.syncFromLivePose(modelToBody, nodeWorld);
        evaluateFaceAndComposePose(dt, bundle, k, idleFaceCfg, face, pose, nodeWorld, facePose);
    }

    static void buildNodeZoneMapping(const render::Model& model,
                                     const lib::mechanics::AnatomyProfileDef& profile,
                                     std::map<int64_t, std::vector<int>>& zoneToNodes,
                                     std::map<int64_t, std::string>& zoneToName,
                                     std::map<int64_t, int>& zoneToAnchorNode) {
        zoneToNodes.clear();
        zoneToName.clear();
        zoneToAnchorNode.clear();
        std::map<std::string, int64_t> nameToZone;
        for (const auto& [zoneId, def] : profile.zones) {
            zoneToName[zoneId] = def.name;
            if (!def.name.empty()) nameToZone[def.name] = zoneId;
        }
        auto findZone = [&](const char* semantic) -> int64_t {
            const auto it = nameToZone.find(semantic);
            return it == nameToZone.end() ? 0 : it->second;
        };
        auto matchNode = [&](const std::string& n) -> int64_t {
            if (const auto it = nameToZone.find(n); it != nameToZone.end()) return it->second;
            if (n == "head" || n == "jaw" || n == "nose" || n == "neck" || n == "teeth" || n == "tongue" ||
                n.find("cheek") != std::string::npos || n.find("ear") != std::string::npos ||
                n.find("Lip") != std::string::npos || n.find("eye") != std::string::npos ||
                n.find("Eye") != std::string::npos || n.find("iris") != std::string::npos ||
                n.find("cornea") != std::string::npos || n.find("lid") != std::string::npos ||
                n.find("brow") != std::string::npos) return findZone("head");
            if (n == "body.deltoid.L" || n == "body.upperarm.L") return findZone("upperarm_l");
            if (n == "body.forearm.L") return findZone("lowerarm_l");
            if (n == "body.hand.L") return findZone("hand_l") ? findZone("hand_l") : findZone("lowerarm_l");
            if (n == "body.deltoid.R" || n == "body.upperarm.R") return findZone("upperarm_r");
            if (n == "body.forearm.R") return findZone("lowerarm_r");
            if (n == "body.hand.R") return findZone("hand_r") ? findZone("hand_r") : findZone("lowerarm_r");
            if (n == "body.thigh.L") return findZone("thigh_l");
            if (n == "body.shin.L" || n == "body.shoe.L") return findZone("calf_l");
            if (n == "body.thigh.R") return findZone("thigh_r");
            if (n == "body.shin.R" || n == "body.shoe.R") return findZone("calf_r");
            if (n == "body.chest" || n == "body.yoke") return findZone("spine_03");
            if (n == "body.belly") return findZone("spine_01") ? findZone("spine_01") : findZone("spine_03");
            if (n == "body.hips") return findZone("pelvis");
            return 0;
        };

        const auto& nodes = model.nodes;
        for (std::size_t i = 0; i < nodes.size(); ++i) {
            if (const auto exact = nameToZone.find(nodes[i].name); exact != nameToZone.end()) {
                zoneToAnchorNode[exact->second] = static_cast<int>(i);
            }
            int64_t zid = matchNode(nodes[i].name);
            int cur = nodes[i].parent;
            while (zid == 0 && cur >= 0 && static_cast<std::size_t>(cur) < nodes.size()) {
                zid = matchNode(nodes[static_cast<std::size_t>(cur)].name);
                cur = nodes[static_cast<std::size_t>(cur)].parent;
            }
            if (zid > 0) zoneToNodes[zid].push_back(static_cast<int>(i));
        }
    }
};

} // namespace aiverse::demo::anatomy_fps
