#pragma once
// Low-level Box3D shape & joint builders shared by ArticulatedRagdoll.
// Keeps ArticulatedRagdoll.h focused on high-level lifecycle and pose readback.

#include "RagdollArchetypeSpecs.h"
#include <algorithm>
#include <cmath>

namespace aiverse::demo::anatomy_fps {

struct RagdollBox3dFactory final {
    static constexpr float kLongCapsuleShrink = 0.78f;
    static constexpr float kShortCapsuleShrink = 0.45f;
    static constexpr float kPi = 3.14159265f;

    static render::quat quatAlignZToAxis(render::float3 axis) noexcept {
        using namespace render;
        const float len = length(axis);
        if (len < 1e-5f) return {};
        const float3 target = axis * (1.0f / len);
        const float3 zAxis{0.0f, 0.0f, 1.0f};
        const float d = std::clamp(dot(zAxis, target), -1.0f, 1.0f);
        if (d > 0.9999f) return {};
        if (d < -0.9999f) return quat::axisAngle({0.0f, 1.0f, 0.0f}, kPi);
        return qnormalize(quat::axisAngle(normalize(cross(zAxis, target)), std::acos(d)));
    }

    static render::float3 attachPartShape(b3BodyId body,
                                          const RagdollPartSpec& sp,
                                          render::float3 jPos,
                                          render::float3 endPos,
                                          render::float3 centerWorld,
                                          render::quat jRot,
                                          int groupIdx) {
        using namespace render;
        const SchismMaterialProps mp = schismMaterialProps(sp.material);
        b3ShapeDef sd = b3DefaultShapeDef();
        sd.density = sp.massDensity;
        sd.baseMaterial.friction = mp.friction;
        sd.baseMaterial.restitution = mp.restitution;
        sd.baseMaterial.userMaterialId = static_cast<uint64_t>(sp.material);
        sd.enableHitEvents = true;
        sd.filter.categoryBits = kCatRagdoll;
        sd.filter.maskBits = kCatArenaStatic | kCatRagdoll | kCatHeavyDebris;
        sd.filter.groupIndex = groupIdx;

        if (sp.shapeKind == RagdollShapeKind::Box) {
            const b3BoxHull hull = b3MakeBoxHull(
                std::max(SchismPhysicsUtil::kMinHalfExtent, sp.boxHalfExtents.x),
                std::max(SchismPhysicsUtil::kMinHalfExtent, sp.boxHalfExtents.y),
                std::max(SchismPhysicsUtil::kMinHalfExtent, sp.boxHalfExtents.z));
            (void)b3CreateHullShape(body, &sd, &hull.base);
            return {};
        }
        if (sp.shapeKind == RagdollShapeKind::Sphere) {
            b3Sphere sph{{0.0f, 0.0f, 0.0f}, std::max(SchismPhysicsUtil::kMinHalfExtent, sp.radius)};
            (void)b3CreateSphereShape(body, &sd, &sph);
            return {};
        }
        const quat invJ = SchismPhysicsUtil::qconjugate(jRot);
        const float3 c1Local = invJ.rotate(jPos - centerWorld);
        const float3 c2Local = invJ.rotate(endPos - centerWorld);
        const float3 mid = (c1Local + c2Local) * 0.5f;
        const float shrink = (length(c2Local - c1Local) > sp.radius * 1.4f)
            ? kLongCapsuleShrink
            : kShortCapsuleShrink;
        b3Capsule cap{};
        cap.center1 = SchismPhysicsUtil::toB3Vec(mid + (c1Local - mid) * shrink);
        cap.center2 = SchismPhysicsUtil::toB3Vec(mid + (c2Local - mid) * shrink);
        cap.radius = std::max(SchismPhysicsUtil::kMinHalfExtent, sp.radius);
        (void)b3CreateCapsuleShape(body, &sd, &cap);
        return c1Local;
    }

    static b3JointId createPartJoint(b3WorldId world,
                                     b3BodyId parentBody,
                                     b3BodyId childBody,
                                     const RagdollPartSpec& sp,
                                     render::float3 jPos,
                                     render::quat jRot,
                                     bool aliveMuscleTone) {
        using namespace render;
        const b3WorldTransform tA = b3Body_GetTransform(parentBody);
        const b3WorldTransform tB = b3Body_GetTransform(childBody);
        const quat qA = SchismPhysicsUtil::fromB3Quat(tA.q);
        const quat qB = SchismPhysicsUtil::fromB3Quat(tB.q);
        const float3 locA = SchismPhysicsUtil::qconjugate(qA).rotate(jPos - SchismPhysicsUtil::fromB3Vec(tA.p));
        const float3 locB = SchismPhysicsUtil::qconjugate(qB).rotate(jPos - SchismPhysicsUtil::fromB3Vec(tB.p));

        auto fillFrames = [&](b3JointDef& base, quat frameW) {
            base.bodyIdA = parentBody;
            base.bodyIdB = childBody;
            base.localFrameA.p = SchismPhysicsUtil::toB3Vec(locA);
            base.localFrameA.q = SchismPhysicsUtil::toB3Quat(qnormalize(SchismPhysicsUtil::qconjugate(qA) * frameW));
            base.localFrameB.p = SchismPhysicsUtil::toB3Vec(locB);
            base.localFrameB.q = SchismPhysicsUtil::toB3Quat(qnormalize(SchismPhysicsUtil::qconjugate(qB) * frameW));
        };

        if (sp.jointKind == RagdollJointKind::Weld) {
            b3WeldJointDef jd = b3DefaultWeldJointDef();
            fillFrames(jd.base, jRot);
            jd.linearHertz = 0.0f;
            jd.angularHertz = 0.0f;
            return b3CreateWeldJoint(world, &jd);
        }
        if (sp.jointKind == RagdollJointKind::Revolute) {
            b3RevoluteJointDef jd = b3DefaultRevoluteJointDef();
            fillFrames(jd.base, qnormalize(jRot * quatAlignZToAxis(sp.hingeAxisLocal)));
            jd.enableLimit = true;
            jd.lowerAngle = sp.twistOrLowerLimit;
            jd.upperAngle = sp.coneOrUpperLimit;
            jd.enableSpring = aliveMuscleTone && sp.springHertz > 0.0f;
            jd.hertz = jd.enableSpring ? sp.springHertz : 0.0f;
            jd.dampingRatio = sp.springDamping;
            jd.targetAngle = 0.0f;
            jd.enableMotor = sp.motorMaxTorque > 0.0f;
            jd.motorSpeed = 0.0f;
            jd.maxMotorTorque = sp.motorMaxTorque;
            return b3CreateRevoluteJoint(world, &jd);
        }
        b3SphericalJointDef jd = b3DefaultSphericalJointDef();
        fillFrames(jd.base, jRot);
        jd.enableConeLimit = true;
        jd.coneAngle = sp.coneOrUpperLimit;
        jd.enableTwistLimit = true;
        jd.lowerTwistAngle = -sp.twistOrLowerLimit;
        jd.upperTwistAngle = sp.twistOrLowerLimit;
        jd.enableSpring = aliveMuscleTone && sp.springHertz > 0.0f;
        jd.hertz = jd.enableSpring ? sp.springHertz : 0.0f;
        jd.dampingRatio = sp.springDamping;
        jd.targetRotation = b3Quat_identity;
        return b3CreateSphericalJoint(world, &jd);
    }
};

} // namespace aiverse::demo::anatomy_fps
