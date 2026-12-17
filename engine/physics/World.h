#pragma once
#include "engine/data/Json.h"
#include "engine/physics/PhysicsComponents.h"
#include "engine/physics/JointJson.h"
#include <box3d/box3d.h>
#include <memory>
#include <stdexcept>
#include <utility>
#include <string>
#include <vector>

namespace aiverse::physics {
// Optional host/authoritative physics, independent of the Fixed lockstep simulation.
// Keep one owner thread per World. Do not advance it from rendering or wall-clock decisions.
struct Object {
    std::string id,shape;
    b3BodyId body{};
    b3Vec3 size{1,1,1}; // box full size; sphere/capsule: radius, half-height, unused
    b3Vec3 color{0.5f,0.6f,0.8f};
    bool dynamic=false;
};

// One fixed-manifest scene owns one ECS registry. Box3D owns integration
// and contact caches. Components bind the live backend IDs to scene entities.
using RigidBody = Object;
class World {
public:
    explicit World(const Json& scene,int workers=1);
    ~World();
    World(const World&)=delete;
    World& operator=(const World&)=delete;
    void setAccessAudit(WorldAccessAudit* audit){ecs_.setAccessAudit(audit);}
    static SystemAccess stepAccess(){
        return SystemAccess::named("physics.world.step").writeResource<Box3DBackend>().stage("physics");
    }
    void step(); // scene-defined fixed rate and substeps
    bool impulse(const std::string& id,b3Vec3 impulse);
    const Object* find(const std::string& id) const;
    // Borrow only. Use save/restore for snapshots including the native solver.
    const aiverse::World& ecs()const{return ecs_;}
    Entity bodyEntity(size_t i)const{return entityAt<RigidBody>(i);}
    // Attach immutable application metadata once. No structural access to
    // solver components, which retain their identities across seed restore.
    template<class T> void addBodyMetadata(size_t index, T value) {
        const auto e = bodyEntity(index);
        if (!e.valid() || ecs_.has<T>(e))
            throw std::invalid_argument("invalid or duplicate physics body metadata");
        ecs_.add<T>(e, std::move(value));
    }
    Entity jointEntity(size_t i)const{return entityAt<Joint>(i);}
    const std::vector<Object>& objects()const{return manifest<RigidBody>();}
    const std::vector<JointInfo>& joints()const{return manifest<JointInfo>();}
    // Current joint value from body poses: hinge radians, slider metres (the scene pose reads its "value"), distance length.
    float jointValue(size_t index)const;
    b3WorldId nativeId()const{return backend().world;}
    uint64_t tick()const{return backend().tick;}
    int tickRate()const{return backend().tickRate;}
    // Full upstream seed snapshot including contact caches/joints/sleep state, wrapped with
    // revision/configuration identity + integrity hash. Trusted local saves only, NOT network input.
    std::string save()const;
    bool restore(const std::string& bytes,std::string* error=nullptr);
    // Diagnostic only: transforms/velocities. Not a complete simulation checksum.
    uint64_t trajectoryHash()const;
private:
    void release();
    Json scene_;
    // Fixed composition, no removals and no paged snapshots. Dense pool
    // order is the original scene order for the public manifest and saves.
    template<class T> const std::vector<T>& manifest()const{
        static const std::vector<T> empty;
        const auto* pool=ecs_.readPool<T>();
        return pool ? *pool->contiguousData() : empty;
    }
    template<class T> Entity entityAt(size_t i)const{
        const auto* pool=ecs_.readPool<T>();
        return pool&&i<pool->size()?pool->entityAt(i):Entity{};
    }
    const Box3DBackend& backend()const{return *ecs_.resourceConst<Box3DBackend>();}
    aiverse::World ecs_;
    b3RecPlayer* restored_=nullptr;
    int workers_=1;
};
}
