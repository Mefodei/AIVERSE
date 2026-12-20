#pragma once
#include "engine/core/Archive.h"
#include "engine/data/Json.h"
#include "engine/physics/MeshImpactLimit.h"

namespace aiverse::game {
// Transform carries the position. Native handles stay with the host.
struct DeformationMotion {
    Vec3 rotation{},linear{},angular{};
    Real scalar=Real::fromInt(1);
    bool asleep=false;
    int32_t meshImpactLimitOverride=0; // zero inherits the type recipe
    physics::MeshImpactPolicy meshImpactPolicyOverride=physics::MeshImpactPolicy::None;
    bool setMeshImpactPolicy(physics::MeshImpactPolicy value){
        if(!physics::validMeshImpactPolicy(value))return false;
        meshImpactPolicyOverride=value;
        return true;
    }
    void clearMeshImpactPolicy(){meshImpactPolicyOverride=physics::MeshImpactPolicy::None;}
    bool setMeshImpactLimit(int value){
        if(!physics::validMeshImpactLimit(value))return false;
        meshImpactLimitOverride=value;
        return true;
    }
    void clearMeshImpactLimit(){meshImpactLimitOverride=0;}
    static void readV1(Archive& a,DeformationMotion& m){
        a(m.rotation,m.linear,m.angular,m.scalar,m.asleep);
        m.meshImpactLimitOverride=0;
        m.clearMeshImpactPolicy();
    }
    static void ioV2(Archive& a,DeformationMotion& m){
        a(m.rotation,m.linear,m.angular,m.scalar,m.asleep,m.meshImpactLimitOverride);
        if(m.meshImpactLimitOverride&&!physics::validMeshImpactLimit(m.meshImpactLimitOverride))a.fail();
    }
    static void readV2(Archive& a,DeformationMotion& m){
        ioV2(a,m);
        m.clearMeshImpactPolicy();
    }
    friend void io(Archive& a,DeformationMotion& m){
        ioV2(a,m);
        a(m.meshImpactPolicyOverride);
        if(m.meshImpactPolicyOverride!=physics::MeshImpactPolicy::None&&
           !physics::validMeshImpactPolicy(m.meshImpactPolicyOverride))a.fail();
    }
};
inline bool dynamicDeformationMesh(const Json& recipe){
    return recipe.getBool("box3dMesh")&&recipe.getBool("collision",true)&&recipe.getBool("box3dDynamic");
}
} // namespace aiverse::game
