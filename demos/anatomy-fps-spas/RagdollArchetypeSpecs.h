#pragma once
// Data-driven Box3D ragdoll part specifications for Schism archetypes
// (VIVID Humanoid, Combat Mech, and 6/8-legged Spider / Quadruped).

#include "SchismPhysicsWorld.h"
#include "VividEnemyPose.h"
#include <aiverselib/mechanics/anatomy/Anatomy.h>
#include <algorithm>
#include <cstdint>
#include <initializer_list>
#include <string>
#include <vector>

namespace aiverse::demo::anatomy_fps {

enum class RagdollShapeKind : uint8_t {
    Capsule = 0,
    Box     = 1,
    Sphere  = 2
};

enum class RagdollJointKind : uint8_t {
    None      = 0,
    Spherical = 1,
    Revolute  = 2,
    Weld      = 3
};

struct RagdollPartSpec {
    int nodeIdx = -1;
    int childHintIdx = -1;
    int parentPart = -1;
    int64_t zoneId = 0;
    RagdollShapeKind shapeKind = RagdollShapeKind::Capsule;
    RagdollJointKind jointKind = RagdollJointKind::Spherical;
    float fallbackLen = 0.25f;
    float radius = 0.08f;
    render::float3 boxHalfExtents{0.15f, 0.15f, 0.15f};
    render::float3 hingeAxisLocal{1.0f, 0.0f, 0.0f};
    float coneOrUpperLimit = 0.90f;
    float twistOrLowerLimit = 0.40f;
    float massDensity = 1000.0f;
    float massOverrideKg = 0.0f;
    float linearDamping = 0.65f;
    float angularDamping = 2.60f;
    float springHertz = 1.8f;
    float springDamping = 0.85f;
    float motorMaxTorque = 0.0f;
    SchismPhysicsMaterial material = SchismPhysicsMaterial::Organic;
};

struct SpiderRagdollLegChainDesc {
    int hipNode = -1;
    int kneeNode = -1;
    int footNode = -1;
    int64_t zoneId = 0;
};

struct RagdollArchetypeSpecs final {
    static constexpr float kMinMechMassKg = 5.0f;
    static constexpr float kMaxMechMassKg = 2500.0f;
    static constexpr float kMechChassisDensity = 2400.0f;
    static constexpr float kMechStrutDensity = 2800.0f;
    static constexpr float kSpiderBodyDensity = 1350.0f;
    static constexpr float kSpiderFemurDensity = 1250.0f;
    static constexpr float kSpiderTibiaDensity = 1150.0f;

    // Canonical 12-part VIVID Humanoid ragdoll spec.
    static std::vector<RagdollPartSpec> buildHumanoid(const VividRigHandles& rig) {
        auto mk = [](int node, int child, int par, int64_t zid,
                     float len, float rad, float cone, float twist, float dens) {
            RagdollPartSpec sp;
            sp.nodeIdx = node;
            sp.childHintIdx = child;
            sp.parentPart = par;
            sp.zoneId = zid;
            sp.shapeKind = RagdollShapeKind::Capsule;
            sp.jointKind = (par < 0) ? RagdollJointKind::None : RagdollJointKind::Spherical;
            sp.fallbackLen = len;
            sp.radius = rad;
            sp.coneOrUpperLimit = cone;
            sp.twistOrLowerLimit = twist;
            sp.massDensity = dens;
            sp.material = SchismPhysicsMaterial::Organic;
            return sp;
        };
        return {
            mk(rig.pelvis,    rig.spine02,  -1, 1,  0.18f, 0.115f, 0.00f, 0.00f, 1150.0f),
            mk(rig.spine02,   rig.spine03,   0, 2,  0.18f, 0.110f, 0.42f, 0.35f, 1050.0f),
            mk(rig.spine03,   rig.neck,      1, 3,  0.22f, 0.125f, 0.45f, 0.35f, 1150.0f),
            mk(rig.head,      -1,            2, 4,  0.17f, 0.095f, 0.68f, 0.55f,  950.0f),
            mk(rig.upperArmL, rig.lowerArmL, 2, 5,  0.26f, 0.052f, 1.25f, 0.65f,  850.0f),
            mk(rig.lowerArmL, -1,            4, 6,  0.24f, 0.044f, 0.95f, 0.25f,  800.0f),
            mk(rig.upperArmR, rig.lowerArmR, 2, 8,  0.26f, 0.052f, 1.25f, 0.65f,  850.0f),
            mk(rig.lowerArmR, -1,            6, 9,  0.24f, 0.044f, 0.95f, 0.25f,  800.0f),
            mk(rig.thighL,    rig.calfL,     0, 11, 0.38f, 0.075f, 1.05f, 0.45f, 1000.0f),
            mk(rig.calfL,     rig.footL,     8, 12, 0.38f, 0.056f, 0.90f, 0.20f,  900.0f),
            mk(rig.thighR,    rig.calfR,     0, 13, 0.38f, 0.075f, 1.05f, 0.45f, 1000.0f),
            mk(rig.calfR,     rig.footR,    10, 14, 0.38f, 0.056f, 0.90f, 0.20f,  900.0f)
        };
    }

    // Heavy armored Combat Mech ragdoll spec matching combat_mech.json (6 zones + optional feet).
    static std::vector<RagdollPartSpec> buildCombatMech(
        const render::Model& model,
        const lib::mechanics::AnatomyProfileDef& profile) {
        std::vector<RagdollPartSpec> specs;
        const int chassisNode = findAnyNode(model, {"chassis", "pelvis", "root", "body"});
        if (chassisNode < 0) {
            return specs;
        }
        specs.push_back(makeMechChassisSpec(chassisNode, profile));
        appendMechCoreAndWeapons(model, profile, specs);
        appendMechStrut(model, profile, {"strut_leg_l", "leg_l", "thigh_l"}, {"foot_l", "ankle_l"}, 5, specs);
        appendMechStrut(model, profile, {"strut_leg_r", "leg_r", "thigh_r"}, {"foot_r", "ankle_r"}, 6, specs);
        return specs;
    }

    // Articulated Spider / Quadruped ragdoll spec from explicit leg chains (works for any naming).
    static std::vector<RagdollPartSpec> buildSpider(
        const render::Model& model,
        const std::vector<SpiderRagdollLegChainDesc>& legChains,
        int64_t bodyZoneId = 1) {
        std::vector<RagdollPartSpec> specs;
        int bodyNode = model.findNode("body");
        if (bodyNode < 0) bodyNode = model.findNode("cephalothorax");
        if (bodyNode < 0 && !model.nodes.empty()) bodyNode = 0;
        if (bodyNode < 0) {
            return specs;
        }

        specs.push_back(makeSpiderBodySpec(bodyNode, bodyZoneId));
        for (const auto& chain : legChains) {
            if (chain.hipNode < 0 || chain.kneeNode < 0) {
                continue;
            }
            const int femurPart = static_cast<int>(specs.size());
            specs.push_back(makeSpiderSegmentSpec(chain.hipNode, chain.kneeNode, 0, chain.zoneId, true));
            specs.push_back(makeSpiderSegmentSpec(chain.kneeNode, chain.footNode, femurPart, chain.zoneId, false));
        }
        return specs;
    }

    // Convenience overload matching spider_showcase.py hip{i}/knee{i}/foot{i} naming.
    static std::vector<RagdollPartSpec> buildSpider(
        const render::Model& model,
        const std::vector<int64_t>& legZoneIds,
        int64_t bodyZoneId = 1) {
        std::vector<SpiderRagdollLegChainDesc> chains;
        chains.reserve(legZoneIds.size());
        for (std::size_t i = 0; i < legZoneIds.size(); ++i) {
            const std::string idxStr = std::to_string(i);
            chains.push_back({
                model.findNode("hip" + idxStr),
                model.findNode("knee" + idxStr),
                model.findNode("foot" + idxStr),
                legZoneIds[i]
            });
        }
        return buildSpider(model, chains, bodyZoneId);
    }

private:
    static int findAnyNode(const render::Model& model, std::initializer_list<const char*> names) {
        for (const char* n : names) {
            const int idx = model.findNode(n);
            if (idx >= 0) return idx;
        }
        return -1;
    }

    static float findZoneMassKg(const lib::mechanics::AnatomyProfileDef& profile,
                                int64_t zid,
                                float fallbackKg) noexcept {
        const auto it = profile.zones.find(zid);
        if (it == profile.zones.end() || it->second.massMilli <= 0) {
            return fallbackKg;
        }
        return std::clamp(static_cast<float>(it->second.massMilli) * 0.001f, kMinMechMassKg, kMaxMechMassKg);
    }

    static RagdollPartSpec makeMechChassisSpec(int chassisNode,
                                               const lib::mechanics::AnatomyProfileDef& profile) noexcept {
        RagdollPartSpec sp;
        sp.nodeIdx = chassisNode;
        sp.parentPart = -1;
        sp.zoneId = 1;
        sp.shapeKind = RagdollShapeKind::Box;
        sp.jointKind = RagdollJointKind::None;
        sp.boxHalfExtents = {0.72f, 0.56f, 0.62f};
        sp.massDensity = kMechChassisDensity;
        sp.massOverrideKg = findZoneMassKg(profile, 1, 800.0f);
        sp.linearDamping = 0.22f;
        sp.angularDamping = 0.85f;
        sp.material = SchismPhysicsMaterial::Metal;
        return sp;
    }

    static void appendMechCoreAndWeapons(const render::Model& model,
                                         const lib::mechanics::AnatomyProfileDef& profile,
                                         std::vector<RagdollPartSpec>& specs) {
        if (const int coreNode = findAnyNode(model, {"reactor_core", "core"}); coreNode >= 0) {
            specs.push_back(makeMechCoreSpec(coreNode, profile));
        }
        if (const int armL = findAnyNode(model, {"cannon_arm_l", "arm_l"}); armL >= 0) {
            specs.push_back(makeMechCannonSpec(armL, profile));
        }
        if (const int podR = findAnyNode(model, {"missile_pod_r", "pod_r"}); podR >= 0) {
            specs.push_back(makeMechPodSpec(podR, profile));
        }
    }

    static RagdollPartSpec makeMechCoreSpec(int coreNode,
                                            const lib::mechanics::AnatomyProfileDef& profile) noexcept {
        RagdollPartSpec sp;
        sp.nodeIdx = coreNode;
        sp.parentPart = 0;
        sp.zoneId = 2;
        sp.shapeKind = RagdollShapeKind::Sphere;
        sp.jointKind = RagdollJointKind::Weld;
        sp.radius = 0.30f;
        sp.massDensity = kMechStrutDensity;
        sp.massOverrideKg = findZoneMassKg(profile, 2, 220.0f);
        sp.linearDamping = 0.25f;
        sp.angularDamping = 0.90f;
        sp.material = SchismPhysicsMaterial::Metal;
        return sp;
    }

    static RagdollPartSpec makeMechCannonSpec(int armL,
                                              const lib::mechanics::AnatomyProfileDef& profile) noexcept {
        RagdollPartSpec sp;
        sp.nodeIdx = armL;
        sp.parentPart = 0;
        sp.zoneId = 3;
        sp.shapeKind = RagdollShapeKind::Capsule;
        sp.jointKind = RagdollJointKind::Revolute;
        sp.fallbackLen = 0.65f;
        sp.radius = 0.20f;
        sp.hingeAxisLocal = {1.0f, 0.0f, 0.0f};
        sp.twistOrLowerLimit = -0.55f;
        sp.coneOrUpperLimit = 0.70f;
        sp.massDensity = 2600.0f;
        sp.massOverrideKg = findZoneMassKg(profile, 3, 140.0f);
        sp.linearDamping = 0.25f;
        sp.angularDamping = 1.10f;
        sp.springHertz = 3.2f;
        sp.springDamping = 0.92f;
        sp.motorMaxTorque = 180.0f;
        sp.material = SchismPhysicsMaterial::Metal;
        return sp;
    }

    static RagdollPartSpec makeMechPodSpec(int podR,
                                           const lib::mechanics::AnatomyProfileDef& profile) noexcept {
        RagdollPartSpec sp;
        sp.nodeIdx = podR;
        sp.parentPart = 0;
        sp.zoneId = 4;
        sp.shapeKind = RagdollShapeKind::Box;
        sp.jointKind = RagdollJointKind::Weld;
        sp.boxHalfExtents = {0.26f, 0.24f, 0.30f};
        sp.massDensity = kMechChassisDensity;
        sp.massOverrideKg = findZoneMassKg(profile, 4, 120.0f);
        sp.linearDamping = 0.25f;
        sp.angularDamping = 0.90f;
        sp.material = SchismPhysicsMaterial::Metal;
        return sp;
    }

    static void appendMechStrut(const render::Model& model,
                                const lib::mechanics::AnatomyProfileDef& profile,
                                std::initializer_list<const char*> hipNames,
                                std::initializer_list<const char*> footNames,
                                int64_t zid,
                                std::vector<RagdollPartSpec>& specs) {
        const int legNode = findAnyNode(model, hipNames);
        if (legNode < 0) {
            return;
        }
        RagdollPartSpec sp;
        sp.nodeIdx = legNode;
        sp.childHintIdx = findAnyNode(model, footNames);
        sp.parentPart = 0;
        sp.zoneId = zid;
        sp.shapeKind = RagdollShapeKind::Capsule;
        sp.jointKind = RagdollJointKind::Revolute;
        sp.fallbackLen = 1.05f;
        sp.radius = 0.21f;
        sp.hingeAxisLocal = {1.0f, 0.0f, 0.0f};
        sp.twistOrLowerLimit = -0.65f;
        sp.coneOrUpperLimit = 0.85f;
        sp.massDensity = kMechStrutDensity;
        sp.massOverrideKg = findZoneMassKg(profile, zid, 210.0f);
        sp.linearDamping = 0.25f;
        sp.angularDamping = 1.35f;
        sp.springHertz = 2.6f;
        sp.springDamping = 0.95f;
        sp.motorMaxTorque = 420.0f;
        sp.material = SchismPhysicsMaterial::Metal;
        specs.push_back(sp);
    }

    static RagdollPartSpec makeSpiderBodySpec(int bodyNode, int64_t bodyZoneId) noexcept {
        RagdollPartSpec sp;
        sp.nodeIdx = bodyNode;
        sp.parentPart = -1;
        sp.zoneId = bodyZoneId;
        sp.shapeKind = RagdollShapeKind::Box;
        sp.jointKind = RagdollJointKind::None;
        sp.boxHalfExtents = {0.26f, 0.16f, 0.38f};
        sp.massDensity = kSpiderBodyDensity;
        sp.linearDamping = 0.45f;
        sp.angularDamping = 1.80f;
        sp.material = SchismPhysicsMaterial::Chitin;
        return sp;
    }

    static RagdollPartSpec makeSpiderSegmentSpec(int nodeIdx,
                                                 int childHintIdx,
                                                 int parentPart,
                                                 int64_t zoneId,
                                                 bool isFemur) noexcept {
        RagdollPartSpec sp;
        sp.nodeIdx = nodeIdx;
        sp.childHintIdx = childHintIdx;
        sp.parentPart = parentPart;
        sp.zoneId = zoneId;
        sp.shapeKind = RagdollShapeKind::Capsule;
        sp.jointKind = RagdollJointKind::Spherical;
        sp.fallbackLen = isFemur ? 0.36f : 0.42f;
        sp.radius = isFemur ? 0.042f : 0.032f;
        sp.coneOrUpperLimit = isFemur ? 0.95f : 1.10f;
        sp.twistOrLowerLimit = isFemur ? 0.30f : 0.20f;
        sp.massDensity = isFemur ? kSpiderFemurDensity : kSpiderTibiaDensity;
        sp.linearDamping = 0.55f;
        sp.angularDamping = isFemur ? 2.20f : 2.40f;
        sp.springHertz = isFemur ? 2.0f : 1.6f;
        sp.springDamping = 0.90f;
        sp.material = SchismPhysicsMaterial::Chitin;
        return sp;
    }
};

} // namespace aiverse::demo::anatomy_fps
