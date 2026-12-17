// Optional Box3D-backed ragdoll runtime. Build with AIVERSE_ENABLE_PHYSICS=ON.
// The fixed-step owner controls advance; presentation reads immutable snapshots.
#pragma once
#include "RagdollAsset.h"
#include "engine/physics/World.h"
#include <stdexcept>
#include <utility>
namespace aiverse::lib::animation {
// Index into the immutable authored skeleton. No cached native IDs or poses.
struct RagdollBone { size_t binding; };

class RagdollPhysicsBridge {
public:
    explicit RagdollPhysicsBridge(RagdollAsset asset,int workers=1)
        :asset_(std::move(asset)),physics_(asset_.scene(),workers){
        const auto& objects=physics_.objects();
        for(size_t i=0;i<asset_.bindings().size();++i){
            const auto& id=asset_.bindings()[i].id;
            const auto* body=physics_.find(id);
            if(!body)throw std::runtime_error("ragdoll missing body "+id);
            physics_.addBodyMetadata(size_t(body-objects.data()),RagdollBone{i});
        }
    }
    std::string save()const{return physics_.save();}
    bool restore(const std::string& seed,std::string* error=nullptr){
        return physics_.restore(seed,error);
    }
    void setAccessAudit(WorldAccessAudit* audit){physics_.setAccessAudit(audit);}
    static SystemAccess sampleAccess(){
        return SystemAccess::named("ragdoll.sample").read<RagdollBone,physics::RigidBody>()
            .readResource<physics::Box3DBackend>().stage("presentation");
    }
    void step(){physics_.step();}
    uint64_t tick() const {return physics_.tick();}
    const physics::World& world()const{return physics_;}
    void sample(render::Pose& out) const {
        std::vector<RagdollBodyPose> bodies;
        bodies.reserve(asset_.bindings().size());
        const auto& ecs=physics_.ecs();
        ecs.eachExistingConst<RagdollBone>([&](Entity e,const RagdollBone& bone){
            const auto& binding=asset_.bindings().at(bone.binding);
            const auto* object=ecs.tryGetConst<physics::RigidBody>(e);
            if(!object||object->id!=binding.id) throw std::runtime_error("invalid ragdoll binding");
            const auto p=b3Body_GetPosition(object->body);
            const auto q=b3Body_GetRotation(object->body);
            bodies.push_back({binding.id,{p.x,p.y,p.z},
                render::quat{q.v.x,q.v.y,q.v.z,q.s}});
        });
        asset_.applyBodyPoses(bodies,out);
    }
private:
    RagdollAsset asset_;
    physics::World physics_;
};
} // namespace aiverse::lib::animation
