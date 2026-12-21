#pragma once
// Runtime physics scene for authoritative hosts: bodies come and go at run time behind stable
// handles. Independent of World (fixed JSON manifest + save/restore). Float state, one owner thread.
#include "engine/data/Json.h"
#include "MeshImpactLimit.h"
#include "engine/physics/PhysicsComponents.h"
#include <deque>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace aiverse::physics {
struct CharacterParams;
struct CharacterState;
struct Push;

// 0 is never a valid handle. A handle = slot index + generation, so a destroyed body's handle
// stays dead: the slot is reused only after the free list cycles and with a new generation.
using BodyHandle = uint32_t;
constexpr BodyHandle kNoBody = 0;

// Shape filter categories. Character proxies have no contacts with bodies (pushes are explicit,
// bounded impulses); they are seen by queries (kCategoryQuery) and by sensors.
enum : uint64_t {
    kCategoryStatic = 1ull << 0,
    kCategoryDynamic = 1ull << 1,
    kCategoryKinematic = 1ull << 2,
    kCategoryCharacter = 1ull << 3,
    kCategorySensor = 1ull << 4,
    kCategoryQuery = 1ull << 63,
};

enum class Motion : uint8_t { Static, Dynamic, Kinematic };
enum class ShapeKind : uint8_t { Box, Sphere, Capsule, Mesh };

struct BodyDesc {
    Motion motion = Motion::Dynamic;
    ShapeKind shape = ShapeKind::Box;
    b3Vec3 size{1, 1, 1};              // box: full extents
    float radius = 0.5f;               // sphere / capsule
    float halfHeight = 0.5f;           // capsule: half distance between the cap centres (along local Y)
    std::vector<b3Vec3> vertices;      // mesh (dynamic requires explicit mass and inertia), local space
    std::vector<int32_t> indices;      // mesh: 3 per triangle, counter-clockwise seen from outside
    b3Vec3 position{0, 0, 0};
    b3Quat rotation = b3Quat_identity;
    b3Vec3 linearVelocity{0, 0, 0}, angularVelocity{0, 0, 0};
    float density = 1000, friction = 0.5f, restitution = 0;
    float linearDamping = 0.05f, angularDamping = 0.05f, gravityScale = 1;
    bool sleep = true, bullet = false, sensor = false;
    uint64_t category = 0;             // 0: by motion (kCategoryStatic/Dynamic/Kinematic, kCategorySensor)
    uint64_t mask = ~0ull;
    uint32_t userData = 0;
    float meshMass=0, meshInertia=0; // kg, isotropic kg m² about the local origin
    bool meshCCD = false; // sweep triangles when enabled on both meshes
    bool meshPairs = false; // both surfaces must enable triangle pair contacts
    bool exactMesh = false; // reject degenerates and keep distinct vertices, including close seams
    int meshImpactLimit=kDefaultMeshImpactLimit;
    MeshImpactPolicy meshImpactPolicy=MeshImpactPolicy::Hold;
};

struct SceneConfig {
    b3Vec3 gravity{0, -9.81f, 0};
    int tickRate = 60;                 // 10..240
    int substeps = 4;                  // 1..16
    int workers = 1;                   // 1..8 (web: 1)
    uint32_t maxBodies = 16384;        // 1..65535
};

// One record per resolved mesh impact, including repeated hits of the same pair.
struct MeshImpact {
    BodyHandle a,b;
    b3Vec3 point,normal,impulse; // normal A -> B, impulse applied to B
    float fraction;              // absolute fraction of the current tick
    MeshImpactPolicy exhaustedA=MeshImpactPolicy::None,exhaustedB=MeshImpactPolicy::None;
};
struct ContactEvent { BodyHandle a = kNoBody, b = kNoBody; b3Vec3 point{0, 0, 0}, normal{0, 0, 0}; }; // normal a -> b
struct SensorEvent { BodyHandle sensor = kNoBody, visitor = kNoBody; bool begin = true; };
struct MoveEvent { BodyHandle body = kNoBody; bool fellAsleep = false; };
struct RayHit { BodyHandle body = kNoBody; b3Vec3 point{0, 0, 0}, normal{0, 0, 0}; float fraction = 1; };
struct QueryFilter {
    uint64_t mask = ~0ull;             // categories to hit
    BodyHandle ignore = kNoBody;       // e.g. the shooter's own character
    bool sensors = false;              // sensors are skipped unless asked for
};

struct SceneBody {
    b3BodyId id{};
    uint32_t user = 0;
    Motion motion = Motion::Static;
    std::string name;
};

// Triangle-mesh CCD bookkeeping for one body: a component on its Scene entity, present only when the
// body enabled meshPairs and meshCCD. For CCD, preserve the first pre-edit shape through multiple recooks.
struct MeshSweepState {
    std::vector<b3Vec3> vertices, previous, deferred;
    std::vector<int32_t> indices;
    b3WorldTransform start{};
    int meshImpactLimit=0;
    MeshImpactPolicy meshImpactPolicy=MeshImpactPolicy::None;
};

class Scene {
public:
    enum class Load { All, StaticOnly };
    explicit Scene(const SceneConfig& config = {});
    ~Scene();
    Scene(const Scene&) = delete;
    Scene& operator=(const Scene&) = delete;

    // JSON scenes in the docs/physics.md format (dynamic meshes require mass and inertia). Throws JsonError
    // with a readable message. StaticOnly keeps static bodies (and skips joints): the client copy
    // for prediction collisions.
    static SceneConfig config(const Json& scene, int workers = 1);
    static std::unique_ptr<Scene> fromJson(const Json& scene, Load load = Load::All, int workers = 1);
    static std::unique_ptr<Scene> staticCopy(const Json& scene) { return fromJson(scene, Load::StaticOnly, 1); }
    void load(const Json& scene, Load load = Load::All); // adds bodies; JSON ids resolve with find()
    BodyHandle find(const std::string& id) const;

    // Returns kNoBody for an invalid description (non-finite, out of range, invalid mesh motion) or when
    // maxBodies are alive. Never throws.
    BodyHandle create(const BodyDesc& desc);
    // Scene owner only, between steps. Preserves handle, filters, pose and material.
    bool replaceMesh(BodyHandle h, const std::vector<b3Vec3>& vertices, const std::vector<int32_t>& indices);
    bool destroy(BodyHandle h);
    bool valid(BodyHandle h) const;
    size_t bodyCount() const { return ecs_.countExisting<SceneBody>(); }
    uint32_t maxBodies() const { return maxBodies_; }
    b3BodyId native(BodyHandle h) const;          // b3_nullBodyId if dead
    static BodyHandle handleOf(b3BodyId body);    // Scene handle stored in the Box3D body user data

    Motion motion(BodyHandle h) const;
    b3Vec3 position(BodyHandle h) const;
    b3Quat rotation(BodyHandle h) const;
    b3Vec3 linearVelocity(BodyHandle h) const;
    b3Vec3 angularVelocity(BodyHandle h) const;
    bool awake(BodyHandle h) const;
    uint32_t userData(BodyHandle h) const;
    bool setUserData(BodyHandle h, uint32_t value);
    bool setTransform(BodyHandle h, b3Vec3 position, b3Quat rotation);      // teleport
    bool moveKinematic(BodyHandle h, b3Vec3 position, b3Quat rotation);     // reach it over the next step
    bool setLinearVelocity(BodyHandle h, b3Vec3 v);
    bool setAngularVelocity(BodyHandle h, b3Vec3 w);
    bool applyImpulse(BodyHandle h, b3Vec3 impulse);                        // at the centre of mass
    bool applyImpulseAt(BodyHandle h, b3Vec3 impulse, b3Vec3 point);
    bool applyForce(BodyHandle h, b3Vec3 force);                            // for the next step
    bool applyTorque(BodyHandle h, b3Vec3 torque);
    bool setAwake(BodyHandle h, bool awake);

    // One fixed tick (1 / tickRate, substeps). Events below are copied and stay valid until the next step.
    void setAccessAudit(WorldAccessAudit* audit){ecs_.setAccessAudit(audit);}
    static SystemAccess stepAccess(){
        return SystemAccess::named("physics.scene.step").read<SceneBody>().write<MeshSweepState>()
            .writeResource<Box3DBackend>().hasOrderedEffects().stage("physics");
    }
    void step();
    // Between steps. Zero from the getter means no dynamic CCD mesh.
    bool setMeshImpactLimit(BodyHandle h,int limit);
    int meshImpactLimit(BodyHandle h) const;
    bool setMeshImpactPolicy(BodyHandle h,MeshImpactPolicy policy);
    MeshImpactPolicy meshImpactPolicy(BodyHandle h) const;
    const std::vector<MeshImpact>& meshImpacts() const { return meshImpacts_; }
    const std::vector<ContactEvent>& contactBegins() const { return contactBegins_; }
    // Sensor begin / end per (sensor, visitor). Destroying either body ends its overlaps: the end events come
    // with the next step(), first in the list, with the dead handle (compare, do not query it).
    const std::vector<SensorEvent>& sensorEvents() const { return sensorEvents_; }
    const std::vector<MoveEvent>& moved() const { return moved_; }

    // Queries skip sensors unless asked; results name live handles, sorted (all hits by fraction,
    // overlaps by handle) so they do not depend on broad-phase order.
    RayHit raycast(b3Vec3 origin, b3Vec3 translation, const QueryFilter& filter = {}) const;
    // Swept sphere, native Box3D shape query; radius 0 uses raycast.
    // Initial overlaps without a valid normal are not depenetration results.
    RayHit sphereCast(b3Vec3 origin,b3Vec3 translation,float radius,const QueryFilter& filter={}) const;
    std::vector<RayHit> raycastAll(b3Vec3 origin, b3Vec3 translation, const QueryFilter& filter = {}) const;
    std::vector<BodyHandle> overlapSphere(b3Vec3 centre, float radius, const QueryFilter& filter = {}) const;
    std::vector<BodyHandle> overlapBox(b3Vec3 centre, b3Vec3 halfExtents, b3Quat rotation, const QueryFilter& filter = {}) const;
    std::vector<BodyHandle> overlapCapsule(b3Vec3 a, b3Vec3 b, float radius, const QueryFilter& filter = {}) const;

    // Character proxy: a kinematic capsule (feet at `feet`) other characters, queries and sensors see.
    // Pass its handle as `self` to stepCharacter. moveCharacter follows the state over the next step.
    BodyHandle createCharacter(const CharacterParams& params, b3Vec3 feet, uint32_t userData = 0);
    bool moveCharacter(BodyHandle h, const CharacterState& state, bool teleport = false);
    bool moveCharacterOriented(BodyHandle h,const CharacterState& state,b3Quat localToWorld,bool teleport=false);
    // Applies pushes reported by stepCharacter: impulse along the push direction that brings the body
    // to the character's speed at that point, clamped to the push's maxImpulse.
    void applyPushes(const std::vector<Push>& pushes);

    b3WorldId world() const { return ecs_.resourceConst<Box3DBackend>()->world; }
    uint64_t tick() const { return ecs_.resourceConst<Box3DBackend>()->tick; }
    int tickRate() const { return ecs_.resourceConst<Box3DBackend>()->tickRate; }
    float dt() const { return 1.0f / float(tickRate()); }

    const aiverse::World& ecs() const { return ecs_; }
    Entity entity(BodyHandle h) const;

    // Runtime-only native joint at the current relative pose. Scene::release
    // retires incident joint entities when Box3D removes either endpoint.
    Entity attachFixed(BodyHandle a, BodyHandle b) {
        if (a == b || !valid(a) || !valid(b) || motion(b) != Motion::Dynamic) return {};
        auto def = b3DefaultWeldJointDef();
        def.base.bodyIdA = native(a);
        def.base.bodyIdB = native(b);
        def.base.localFrameA = b3InvMulWorldTransforms(b3Body_GetTransform(def.base.bodyIdA),
                                                      b3Body_GetTransform(def.base.bodyIdB));
        def.base.localFrameB = b3Transform_identity;
        const auto id = b3CreateWeldJoint(world(),&def);
        if (!b3Joint_IsValid(id)) return {};
        const auto e = ecs_.create();
        ecs_.add<Joint>(e,entity(a),entity(b));
        ecs_.add<RuntimeWeld>(e,RuntimeWeld{id});
        return e;
    }
    bool releaseFixed(Entity e) {
        const auto* weld = ecs_.tryGetConst<RuntimeWeld>(e);
        if (!weld) return false;
        if (b3Joint_IsValid(weld->id)) b3DestroyJoint(weld->id,true);
        ecs_.destroy(e);
        return true;
    }

private:
    struct RuntimeWeld { b3JointId id{}; };
    // Wire handle generations and native mesh lifetime only.
    struct Slot {
        Entity entity{};
        b3MeshData* mesh = nullptr;
        uint16_t generation = 1;
    };
    const SceneBody* slot(BodyHandle h) const { return ecs_.tryGetConst<SceneBody>(entity(h)); }
    SceneBody* slot(BodyHandle h) { return ecs_.tryGet<SceneBody>(entity(h)); }
    BodyHandle bodyOfShape(b3ShapeId shape) const;
    bool acceptShape(b3ShapeId shape, const QueryFilter& filter) const;
    std::vector<BodyHandle> overlap(b3Vec3 origin, const b3Vec3* points, int count, float radius, const QueryFilter& filter) const;
    void release(Slot& s);
    void finishMeshSweeps(const std::vector<b3WorldTransform*>& traces,
                          const std::vector<b3CurveSample*>& curves,
                          const std::vector<b3WorldTransform>& starts,int intervals);

    uint32_t maxBodies_;
    aiverse::World ecs_;
    std::vector<Slot> slots_;
    std::deque<uint32_t> free_;
    std::map<std::string, BodyHandle> names_;
    std::vector<ContactEvent> contactBegins_;
    std::vector<MeshImpact> meshImpacts_;
    std::vector<SensorEvent> sensorEvents_;
    std::vector<MoveEvent> moved_;
    // Live sensor overlaps (sensor, visitor): destroy() ends them itself (Box3D drops destroyed shapes'
    // end events); those ends are delivered with the next step's events.
    std::set<std::pair<BodyHandle, BodyHandle>> sensorPairs_;
    std::vector<SensorEvent> pendingEnds_;
};
}
