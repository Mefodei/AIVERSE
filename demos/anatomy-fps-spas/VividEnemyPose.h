#pragma once
// Articulated biomechanical pose evaluator for VividEnemyActor:
//   - Directional impact flinch by hit zone and bullet vector (no generic nod)
//   - Procedural asymmetric limp when a leg is fractured/weakened
//   - Natural pelvis-drop + solveTwoBoneIK knee-buckle directional collapse (replaces cartoon hopping)
//   - Calm grounded wounded/incapacitated/dead poses without cyclic leg thrashing.

#include "VividEnemyTypes.h"
#include "engine/render/Animation.h"
#include <algorithm>
#include <cmath>

namespace aiverse::demo::anatomy_fps {

struct VividRigHandles {
    int root = -1;
    int pelvis = -1;
    int spine01 = -1;
    int spine02 = -1;
    int spine03 = -1;
    int neck = -1;
    int head = -1;
    int clavicleL = -1;
    int upperArmL = -1;
    int lowerArmL = -1;
    int clavicleR = -1;
    int upperArmR = -1;
    int lowerArmR = -1;
    int thighL = -1;
    int calfL = -1;
    int footL = -1;
    int thighR = -1;
    int calfR = -1;
    int footR = -1;

    void bindFromModel(const render::Model& model) {
        root = model.findNode("root");
        pelvis = model.findNode("pelvis");
        spine01 = model.findNode("spine_01");
        spine02 = model.findNode("spine_02");
        spine03 = model.findNode("spine_03");
        neck = model.findNode("neck_01");
        head = model.findNode("head");
        clavicleL = model.findNode("clavicle_l");
        upperArmL = model.findNode("upperarm_l");
        lowerArmL = model.findNode("lowerarm_l");
        clavicleR = model.findNode("clavicle_r");
        upperArmR = model.findNode("upperarm_r");
        lowerArmR = model.findNode("lowerarm_r");
        thighL = model.findNode("thigh_l");
        calfL = model.findNode("calf_l");
        footL = model.findNode("foot_l");
        thighR = model.findNode("thigh_r");
        calfR = model.findNode("calf_r");
        footR = model.findNode("foot_r");
    }
};

struct VividPoseState {
    EnemyFallState fallState = EnemyFallState::Standing;
    bool dead = false;
    float animTime = 0.0f;
    float walkTime = 0.0f;
    float locoBlend = 0.0f;
    float collapseProgress = 0.0f;    // 0..1 biomechanical drop -> ground settle
    float balanceShiftX = 1.0f;       // +1 = missing/weak left leg (+X), -1 = right leg (-X)
    float impactDirX = 0.0f;          // Body-local X of last bullet impulse
    float impactDirZ = -1.0f;         // Body-local Z of last bullet impulse (-Z = hit from front)
    int64_t impactZoneId = 0;
    float staggerTimer = 0.0f;
    float limpFactor = 0.0f;          // 0..1 from AnatomySupportReport::limpFactorMilli
    float limpSideSign = 1.0f;        // +1 = left leg injured, -1 = right leg injured
    bool lostLeftLeg = false;
    bool lostRightLeg = false;
    bool lostLeftArm = false;
    bool lostRightArm = false;
    float modelScale = 1.0f;
    float deathHeadRollSign = 1.0f;
};

struct VividEnemyPose final {
    // Applies a model-space rotation delta around a bone's bind parent frame so anatomical
    // rotations work identically across all MakeHuman/UE/VIVID rigs regardless of bone roll.
    static void applyModelSpaceJointDelta(const render::Model& model,
                                          render::Pose& pose,
                                          int nodeIdx,
                                          render::float3 axis,
                                          float angleRad) {
        using namespace render;
        if (nodeIdx < 0 || static_cast<std::size_t>(nodeIdx) >= pose.size() ||
            static_cast<std::size_t>(nodeIdx) >= model.nodes.size() ||
            std::abs(angleRad) < 1e-5f) {
            return;
        }
        const int parent = model.nodes[static_cast<std::size_t>(nodeIdx)].parent;
        const quat parentBindQ = (parent >= 0 && static_cast<std::size_t>(parent) < model.bindWorld.size())
            ? rotationOf(model.bindWorld[static_cast<std::size_t>(parent)])
            : quat{};
        const quat invParent{-parentBindQ.x, -parentBindQ.y, -parentBindQ.z, parentBindQ.w};
        const quat delta = quat::axisAngle(axis, angleRad);
        pose[static_cast<std::size_t>(nodeIdx)].r =
            qnormalize(invParent * delta * parentBindQ * pose[static_cast<std::size_t>(nodeIdx)].r);
    }

    // Applies a model-space translation offset to a bone (e.g. pelvis drop toward floor)
    // converted cleanly into the bone's bind parent frame.
    static void applyModelSpaceTranslation(const render::Model& model,
                                           render::Pose& pose,
                                           int nodeIdx,
                                           render::float3 modelDelta) {
        using namespace render;
        if (nodeIdx < 0 || static_cast<std::size_t>(nodeIdx) >= pose.size() ||
            static_cast<std::size_t>(nodeIdx) >= model.nodes.size() ||
            length(modelDelta) < 1e-6f) {
            return;
        }
        const int parent = model.nodes[static_cast<std::size_t>(nodeIdx)].parent;
        const mat4 parentBind = (parent >= 0 && static_cast<std::size_t>(parent) < model.bindWorld.size())
            ? model.bindWorld[static_cast<std::size_t>(parent)]
            : mat4::identity();
        const float3 localDelta = parentBind.inverse().transformDir(modelDelta);
        pose[static_cast<std::size_t>(nodeIdx)].t += localDelta;
    }

    static void applyCombatTraumaPose(const render::Model& model,
                                      const VividRigHandles& rig,
                                      const VividPoseState& st,
                                      render::Pose& pose) {
        using namespace render;
        const float invScale = st.modelScale > 1e-4f ? (1.0f / st.modelScale) : 1.0f;
        const float pelvisBindH = (rig.pelvis >= 0 && static_cast<std::size_t>(rig.pelvis) < model.bindWorld.size())
            ? (model.bindWorld[static_cast<std::size_t>(rig.pelvis)].m[13] - model.boundsMin.y)
            : (0.94f * invScale);

        if (!st.dead && st.fallState == EnemyFallState::Standing) {
            applyStandingLimpAndFlinch(model, rig, st, invScale, pose);
            return;
        }

        if (st.fallState == EnemyFallState::CollapsingIK ||
            st.fallState == EnemyFallState::Downed) {
            applyBiomechanicalCollapse(model, rig, st, pelvisBindH, invScale, pose);
        }
    }

private:
    static void applyStandingLimpAndFlinch(const render::Model& model,
                                           const VividRigHandles& rig,
                                           const VividPoseState& st,
                                           float invScale,
                                           render::Pose& pose) {
        using namespace render;
        // 1) Procedural asymmetric limp when a leg is fractured or weakened.
        if (st.limpFactor > 0.05f) {
            const float stridePhase = std::sin(st.walkTime * 5.2f);
            const float injuredWeight = st.locoBlend > 0.05f
                ? (0.35f + 0.65f * std::max(0.0f, stridePhase * st.limpSideSign))
                : 0.45f;
            const float l = st.limpFactor * injuredWeight;

            // Drop pelvis slightly and lean torso away from the injured leg to offload weight.
            applyModelSpaceTranslation(model, pose, rig.pelvis,
                                       {-st.limpSideSign * 0.045f * l * invScale,
                                        -0.085f * l * invScale,
                                        0.0f});
            applyModelSpaceJointDelta(model, pose, rig.pelvis, {0, 0, 1}, -st.limpSideSign * 0.14f * l);
            applyModelSpaceJointDelta(model, pose, rig.spine01, {1, 0, 0}, 0.10f * l);
            applyModelSpaceJointDelta(model, pose, rig.spine02, {0, 0, 1}, st.limpSideSign * 0.16f * l);
            if (st.limpSideSign > 0.0f) {
                applyModelSpaceJointDelta(model, pose, rig.thighL, {1, 0, 0}, -0.24f * l);
                applyModelSpaceJointDelta(model, pose, rig.calfL, {1, 0, 0}, 0.42f * l);
            } else {
                applyModelSpaceJointDelta(model, pose, rig.thighR, {1, 0, 0}, -0.24f * l);
                applyModelSpaceJointDelta(model, pose, rig.calfR, {1, 0, 0}, 0.42f * l);
            }
        }

        // 2) Directional ballistic impact flinch keyed to the struck anatomical zone.
        if (st.staggerTimer > 0.0f) {
            const float t = std::clamp(st.staggerTimer / 0.34f, 0.0f, 1.0f);
            const float k = std::sin(t * 3.14159265f) * (0.45f + 0.55f * t);
            const float pushZ = std::clamp(st.impactDirZ, -1.0f, 1.0f);

            if (st.impactZoneId == 4) {
                // Head impact: sharp whiplash along bullet direction.
                applyModelSpaceJointDelta(model, pose, rig.neck, {1, 0, 0}, pushZ * 0.48f * k);
                applyModelSpaceJointDelta(model, pose, rig.head, {1, 0, 0}, pushZ * 0.36f * k);
                applyModelSpaceJointDelta(model, pose, rig.head, {0, 1, 0}, st.impactDirX * 0.38f * k);
            } else if (st.impactZoneId >= 5 && st.impactZoneId <= 7) {
                // Left arm hit: torso twists open on the left and arm jerks back.
                applyModelSpaceJointDelta(model, pose, rig.spine02, {0, 1, 0}, -0.34f * k);
                applyModelSpaceJointDelta(model, pose, rig.spine03, {0, 1, 0}, -0.24f * k);
                applyModelSpaceJointDelta(model, pose, rig.upperArmL, {1, 0, 0}, 0.46f * k);
                applyModelSpaceJointDelta(model, pose, rig.upperArmL, {0, 0, 1}, 0.28f * k);
            } else if (st.impactZoneId >= 8 && st.impactZoneId <= 10) {
                // Right arm hit: mirror twist on the right shoulder.
                applyModelSpaceJointDelta(model, pose, rig.spine02, {0, 1, 0}, 0.34f * k);
                applyModelSpaceJointDelta(model, pose, rig.spine03, {0, 1, 0}, 0.24f * k);
                applyModelSpaceJointDelta(model, pose, rig.upperArmR, {1, 0, 0}, 0.46f * k);
                applyModelSpaceJointDelta(model, pose, rig.upperArmR, {0, 0, 1}, -0.28f * k);
            } else if (st.impactZoneId >= 11 && st.impactZoneId <= 14) {
                // Leg hit without sever: instant knee-buckle and pelvis dip!
                const bool leftLeg = (st.impactZoneId == 11 || st.impactZoneId == 12);
                applyModelSpaceTranslation(model, pose, rig.pelvis, {0.0f, -0.15f * k * invScale, 0.0f});
                applyModelSpaceJointDelta(model, pose, rig.spine01, {1, 0, 0}, 0.18f * k);
                applyModelSpaceJointDelta(model, pose, rig.spine02, {1, 0, 0}, 0.16f * k);
                if (leftLeg) {
                    applyModelSpaceJointDelta(model, pose, rig.thighL, {1, 0, 0}, -0.52f * k);
                    applyModelSpaceJointDelta(model, pose, rig.calfL, {1, 0, 0}, 0.92f * k);
                } else {
                    applyModelSpaceJointDelta(model, pose, rig.thighR, {1, 0, 0}, -0.52f * k);
                    applyModelSpaceJointDelta(model, pose, rig.calfR, {1, 0, 0}, 0.92f * k);
                }
            } else {
                // Torso/abdomen shot: crisp double-over recoil & slight recoil away from shot.
                applyModelSpaceTranslation(model, pose, rig.pelvis,
                                           {st.impactDirX * 0.04f * k * invScale,
                                            -0.06f * k * invScale,
                                            pushZ * 0.07f * k * invScale});
                applyModelSpaceJointDelta(model, pose, rig.spine01, {1, 0, 0}, 0.22f * k);
                applyModelSpaceJointDelta(model, pose, rig.spine02, {1, 0, 0}, 0.24f * k);
                applyModelSpaceJointDelta(model, pose, rig.spine03, {0, 1, 0}, -st.impactDirX * 0.26f * k);
                applyModelSpaceJointDelta(model, pose, rig.neck, {1, 0, 0}, -0.18f * k);
            }
        }
    }

    static void applyBiomechanicalCollapse(const render::Model& model,
                                           const VividRigHandles& rig,
                                           const VividPoseState& st,
                                           float pelvisBindH,
                                           float invScale,
                                           render::Pose& pose) {
        using namespace render;
        const float u = std::clamp(st.collapseProgress, 0.0f, 1.0f);
        // Phase 1 (0..0.46): rapid gravity-driven knee-buckle & pelvis drop toward ground.
        // Phase 2 (0.46..1.0): hip hits ground and torso rolls naturally onto injured hip / side-back.
        const float p1 = std::clamp(u / 0.46f, 0.0f, 1.0f);
        const float p1Ease = p1 * p1 * (2.0f - p1);
        const float p2 = std::clamp((u - 0.36f) / 0.64f, 0.0f, 1.0f);
        const float p2Ease = p2 * p2 * (3.0f - 2.0f * p2);

        const float side = st.balanceShiftX >= 0.0f ? 1.0f : -1.0f;
        const float targetPelvisGroundH = 0.095f * invScale;
        const float totalDrop = std::max(0.0f, pelvisBindH - targetPelvisGroundH);
        const float currentDrop = totalDrop * (0.48f * p1Ease + 0.52f * p2Ease);
        const float lateralSlide = side * 0.18f * invScale * p2Ease;
        const float impulseSlideZ = std::clamp(st.impactDirZ, -1.0f, 1.0f) * 0.22f * invScale * p2Ease;

        // 1) Drop the pelvis genuinely toward the asphalt instead of tipping the whole actor like a plank.
        applyModelSpaceTranslation(model, pose, rig.pelvis,
                                   {lateralSlide, -currentDrop, impulseSlideZ});

        // 2) Tilt pelvis onto the collapsed hip and roll gently onto side/back once seated.
        applyModelSpaceJointDelta(model, pose, rig.pelvis, {0, 0, 1}, side * (0.28f * p1Ease + 0.52f * p2Ease));
        applyModelSpaceJointDelta(model, pose, rig.pelvis, {1, 0, 0}, -(0.14f * p1Ease + 1.18f * p2Ease));
        applyModelSpaceJointDelta(model, pose, rig.pelvis, {0, 1, 0}, -side * 0.24f * p2Ease);

        // 3) Spine curls organically on impact instead of staying board-straight; subtle breathing if alive.
        const float breath = st.dead ? 0.0f : (0.028f * std::sin(st.animTime * 2.6f) * p2Ease);
        applyModelSpaceJointDelta(model, pose, rig.spine01, {1, 0, 0}, 0.24f * p1Ease - 0.06f * p2Ease);
        applyModelSpaceJointDelta(model, pose, rig.spine02, {1, 0, 0}, 0.26f * p1Ease - 0.08f * p2Ease + breath);
        applyModelSpaceJointDelta(model, pose, rig.spine03, {1, 0, 0}, 0.18f * p1Ease - 0.04f * p2Ease + breath);
        applyModelSpaceJointDelta(model, pose, rig.spine02, {0, 0, 1}, -side * 0.16f * p2Ease);

        // Neck & head: drop forward during buckle, then rest softly to the side on impact.
        applyModelSpaceJointDelta(model, pose, rig.neck, {1, 0, 0}, 0.30f * p1Ease - 0.14f * p2Ease);
        applyModelSpaceJointDelta(model, pose, rig.head, {0, 1, 0},
                                  (st.dead ? st.deathHeadRollSign * 0.42f : -side * 0.28f) * p2Ease);
        applyModelSpaceJointDelta(model, pose, rig.head, {0, 0, 1}, side * 0.18f * p2Ease);

        // 4) Legs: rest any severed thigh/stump down onto the asphalt (cancelling pelvis lean-back
        //    so severed stumps never stick skyward), while intact legs buckle naturally under load
        //    and use solveTwoBoneIK during Phase 1 to keep a surviving foot planted.
        auto poseCollapseLeg = [&](int thighIdx, int calfIdx, bool lostLeg, float sideSign) {
            if (lostLeg) {
                // Counter-pitch downward (+X) during ground settle so the severed thigh rests near the floor.
                applyModelSpaceJointDelta(model, pose, thighIdx, {1, 0, 0}, -0.10f * p1Ease + 0.56f * p2Ease);
                applyModelSpaceJointDelta(model, pose, thighIdx, {0, 0, 1}, sideSign * (0.08f * p1Ease + 0.20f * p2Ease));
                applyModelSpaceJointDelta(model, pose, calfIdx, {1, 0, 0}, 0.28f * p1Ease + 0.24f * p2Ease);
            } else {
                applyModelSpaceJointDelta(model, pose, thighIdx, {1, 0, 0}, -0.36f * p1Ease + 0.22f * p2Ease);
                applyModelSpaceJointDelta(model, pose, calfIdx, {1, 0, 0}, 0.84f * p1Ease + 0.22f * p2Ease);
                applyModelSpaceJointDelta(model, pose, thighIdx, {0, 0, 1}, sideSign * 0.16f * p2Ease);
            }
        };
        poseCollapseLeg(rig.thighL, rig.calfL, st.lostLeftLeg, 1.0f);
        poseCollapseLeg(rig.thighR, rig.calfR, st.lostRightLeg, -1.0f);

        // Plant the surviving foot during the initial buckle via engine solveTwoBoneIK so it bends cleanly.
        const float ikW = (1.0f - p2Ease) * 0.88f;
        if (ikW > 0.05f && !(st.lostLeftLeg && st.lostRightLeg)) {
            std::vector<mat4> tmpWorld;
            worldMatrices(model, pose, tmpWorld);
            auto pinFoot = [&](int thighIdx, int calfIdx, int footIdx, float sideSign) {
                if (thighIdx < 0 || calfIdx < 0 || footIdx < 0 ||
                    static_cast<std::size_t>(footIdx) >= model.bindWorld.size()) {
                    return;
                }
                const float3 bindFoot{
                    model.bindWorld[static_cast<std::size_t>(footIdx)].m[12],
                    model.bindWorld[static_cast<std::size_t>(footIdx)].m[13],
                    model.bindWorld[static_cast<std::size_t>(footIdx)].m[14]};
                const float3 pole = bindFoot + float3{sideSign * 0.12f * invScale, 0.45f * invScale, 0.55f * invScale};
                solveTwoBoneIK(model, pose, tmpWorld, thighIdx, calfIdx, footIdx, bindFoot, pole, ikW);
            };
            if (!st.lostRightLeg && st.lostLeftLeg) {
                pinFoot(rig.thighR, rig.calfR, rig.footR, -1.0f);
            } else if (!st.lostLeftLeg && st.lostRightLeg) {
                pinFoot(rig.thighL, rig.calfL, rig.footL, 1.0f);
            }
        }

        // 5) Arms: protective reach forward/down during buckle, then relaxed onto asphalt / across torso.
        const float reach = p1Ease * (1.0f - p2Ease);
        if (!st.lostLeftArm) {
            applyModelSpaceJointDelta(model, pose, rig.upperArmL, {0, 0, 1}, 0.32f * reach + 0.18f * p2Ease);
            applyModelSpaceJointDelta(model, pose, rig.upperArmL, {1, 0, 0}, -0.52f * reach + 0.42f * p2Ease);
            applyModelSpaceJointDelta(model, pose, rig.lowerArmL, {1, 0, 0}, -0.45f * reach - 0.55f * p2Ease);
        }
        if (!st.lostRightArm) {
            applyModelSpaceJointDelta(model, pose, rig.upperArmR, {0, 0, 1}, -0.32f * reach - 0.16f * p2Ease);
            applyModelSpaceJointDelta(model, pose, rig.upperArmR, {1, 0, 0}, -0.48f * reach + 0.34f * p2Ease);
            applyModelSpaceJointDelta(model, pose, rig.lowerArmR, {1, 0, 0}, -0.42f * reach - 0.48f * p2Ease);
        }
    }
};

} // namespace aiverse::demo::anatomy_fps
