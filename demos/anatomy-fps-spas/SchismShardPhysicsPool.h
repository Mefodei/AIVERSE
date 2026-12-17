#pragma once
// Demo-only Box3D fragment pool for character anatomy gibs and Combat Mech armor plates.
// Structural prop destruction is NOT handled here — it belongs to SHATTER
// (engine/destruction/Destruction.h + engine/physics/DestructionDebris.h, docs/agents/destruction.md).

#include "SchismPhysicsTypes.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace aiverse::demo::anatomy_fps {

class SchismShardPhysicsPool final {
public:
    static constexpr std::size_t kDefaultMaxDynamicShards = 128u;
    static constexpr std::size_t kMinPoolCapacity = 16u;
    static constexpr int kMaxHullSamplePoints = 64;
    static constexpr int kMaxHullCookedVertices = 24;
    static constexpr float kMinShardMassKg = 0.05f;
    static constexpr float kMaxShardMassKg = 2500.0f;

    void reset(std::size_t maxDynamicShards) {
        shards_.clear();
        maxDynamicShards_ = std::max(kMinPoolCapacity, maxDynamicShards);
    }

    void clear() {
        for (const auto& s : shards_) {
            if (b3Body_IsValid(s.body)) {
                b3DestroyBody(s.body);
            }
        }
        shards_.clear();
    }

    uint32_t spawnDynamic(b3WorldId world, const DynamicShardDesc& desc) {
        if (!b3World_IsValid(world)) {
            return 0u;
        }
        evictIfFull();

        const SchismMaterialProps mp = schismMaterialProps(desc.material);
        const render::float3 half{
            std::max(SchismPhysicsUtil::kMinHalfExtent, std::abs(desc.halfExtents.x)),
            std::max(SchismPhysicsUtil::kMinHalfExtent, std::abs(desc.halfExtents.y)),
            std::max(SchismPhysicsUtil::kMinHalfExtent, std::abs(desc.halfExtents.z))
        };

        const b3BodyId body = createShardBody(world, desc, mp, half);
        if (!b3Body_IsValid(body)) {
            return 0u;
        }

        const uint32_t shardId = ++nextShardId_;
        const b3ShapeDef sd = buildShapeDef(desc, mp, shardId);
        if (!attachShardShape(body, sd, desc, half)) {
            b3DestroyBody(body);
            return 0u;
        }

        SchismPhysicsUtil::rescaleBodyMass(body, desc.massOverrideKg);
        shards_.push_back({shardId, desc.userTag, body, desc.material});
        return shardId;
    }

    uint32_t spawnFractured(b3WorldId world,
                            const geometry::fracture::ShardOutput& shard,
                            const render::mat4& propWorld,
                            render::float3 linearVelocity,
                            render::float3 angularVelocity,
                            SchismPhysicsMaterial material,
                            uint32_t userTag,
                            bool highSpeedBullet) {
        using namespace render;
        const auto frame = SchismPhysicsUtil::cookObbFrame(shard.props.obb, propWorld);

        DynamicShardDesc desc;
        desc.position = frame.worldCenter;
        desc.rotation = frame.worldRotation;
        desc.halfExtents = frame.scaledHalfExtents;
        desc.linearVelocity = linearVelocity;
        desc.angularVelocity = angularVelocity;
        desc.material = material;
        desc.highSpeedBullet = highSpeedBullet;
        desc.userTag = (userTag != 0u) ? userTag : shard.shardId;
        if (shard.props.mass > 1e-4f && std::isfinite(shard.props.mass)) {
            desc.massOverrideKg = std::clamp(shard.props.mass, kMinShardMassKg, kMaxShardMassKg);
        }

        std::vector<float3> localHull;
        if (shard.convexHull.valid()) {
            const float3 centroid{
                shard.props.centroid[0], shard.props.centroid[1], shard.props.centroid[2]};
            localHull.reserve(shard.convexHull.vertices.size());
            for (const auto& v : shard.convexHull.vertices) {
                const float3 d{v[0] - centroid.x, v[1] - centroid.y, v[2] - centroid.z};
                localHull.push_back({
                    dot(d, frame.baseR) * frame.uniformScale,
                    dot(d, frame.baseU) * frame.uniformScale,
                    dot(d, frame.baseF) * frame.uniformScale
                });
            }
            desc.position = propWorld.transformPoint(centroid);
            desc.hullPoints = localHull.data();
            desc.hullPointCount = static_cast<int>(localHull.size());
        }
        return spawnDynamic(world, desc);
    }

    bool destroy(uint32_t shardId) {
        if (shardId == 0u) return false;
        for (auto it = shards_.begin(); it != shards_.end(); ++it) {
            if (it->id == shardId) {
                if (b3Body_IsValid(it->body)) {
                    b3DestroyBody(it->body);
                }
                shards_.erase(it);
                return true;
            }
        }
        return false;
    }

    bool getTransform(uint32_t shardId,
                      render::float3& outPos,
                      render::quat& outRot,
                      bool* outAwake) const {
        const Entry* e = find(shardId);
        if (!e || !b3Body_IsValid(e->body)) return false;
        const b3WorldTransform xf = b3Body_GetTransform(e->body);
        outPos = SchismPhysicsUtil::fromB3Vec(xf.p);
        outRot = SchismPhysicsUtil::fromB3Quat(xf.q);
        if (outAwake) *outAwake = b3Body_IsAwake(e->body);
        return true;
    }

    bool applyImpulse(uint32_t shardId,
                      render::float3 worldImpulse,
                      render::float3 worldPoint) const {
        const Entry* e = find(shardId);
        if (!e || !b3Body_IsValid(e->body)) return false;
        b3Body_ApplyLinearImpulse(e->body, SchismPhysicsUtil::toB3Vec(worldImpulse),
                                  SchismPhysicsUtil::toB3Vec(worldPoint), true);
        return true;
    }

    bool applyCenterImpulse(uint32_t shardId, render::float3 worldImpulse) const {
        const Entry* e = find(shardId);
        if (!e || !b3Body_IsValid(e->body)) return false;
        b3Body_ApplyLinearImpulseToCenter(e->body, SchismPhysicsUtil::toB3Vec(worldImpulse), true);
        return true;
    }

    void wakeWithinRadius(render::float3 center, float reachSq) const {
        for (const auto& s : shards_) {
            if (!b3Body_IsValid(s.body)) continue;
            const render::float3 d = SchismPhysicsUtil::fromB3Vec(b3Body_GetPosition(s.body)) - center;
            if (render::dot(d, d) <= reachSq) {
                b3Body_SetAwake(s.body, true);
            }
        }
    }

    SchismShardRaycastHit raycast(b3WorldId world,
                                  render::float3 origin,
                                  render::float3 dir,
                                  float maxDistance,
                                  uint64_t maskBits) const {
        SchismShardRaycastHit out;
        const float dLen = render::length(dir);
        if (!b3World_IsValid(world) || maxDistance <= 0.0f || dLen < 1e-6f) {
            return out;
        }
        b3QueryFilter qf = b3DefaultQueryFilter();
        qf.maskBits = maskBits;
        const b3RayResult res = b3World_CastRayClosest(
            world,
            SchismPhysicsUtil::toB3Vec(origin),
            SchismPhysicsUtil::toB3Vec(dir * (maxDistance / dLen)),
            qf);
        if (!res.hit || !b3Shape_IsValid(res.shapeId)) {
            return out;
        }
        void* const tag = b3Shape_GetUserData(res.shapeId);
        const uint32_t id = SchismPhysicsUtil::unpackId(tag);
        if (SchismPhysicsUtil::unpackKind(tag) != SchismPhysicsUtil::kTagDynamicShard || id == 0u) {
            return out;
        }
        const Entry* e = find(id);
        out.hit = true;
        out.distance = res.fraction * maxDistance;
        out.point = SchismPhysicsUtil::fromB3Vec(res.point);
        out.normal = SchismPhysicsUtil::fromB3Vec(res.normal);
        out.shardId = id;
        out.userTag = e ? e->userTag : 0u;
        out.body = b3Shape_GetBody(res.shapeId);
        out.material = e ? e->material : static_cast<SchismPhysicsMaterial>(res.userMaterialId);
        return out;
    }

    std::size_t count() const noexcept { return shards_.size(); }
    std::size_t capacity() const noexcept { return maxDynamicShards_; }

private:
    struct Entry {
        uint32_t id = 0;
        uint32_t userTag = 0;
        b3BodyId body{};
        SchismPhysicsMaterial material = SchismPhysicsMaterial::Concrete;
    };

    static b3BodyId createShardBody(b3WorldId world,
                                    const DynamicShardDesc& desc,
                                    const SchismMaterialProps& mp,
                                    render::float3 half) {
        render::float3 safePos = desc.position;
        const float minY = std::max(SchismPhysicsUtil::kMinHalfExtent,
                                    std::min({half.x, half.y, half.z})) + 0.005f;
        safePos.y = std::max(safePos.y, minY);

        b3BodyDef bd = b3DefaultBodyDef();
        bd.type = b3_dynamicBody;
        bd.position = SchismPhysicsUtil::toB3Vec(safePos);
        bd.rotation = SchismPhysicsUtil::toB3Quat(desc.rotation);
        bd.linearVelocity = SchismPhysicsUtil::toB3Vec(desc.linearVelocity);
        bd.angularVelocity = SchismPhysicsUtil::toB3Vec(desc.angularVelocity);
        bd.linearDamping = mp.linearDamping;
        bd.angularDamping = mp.angularDamping;
        bd.enableSleep = true;
        bd.isAwake = true;
        bd.isBullet = desc.highSpeedBullet;
        return b3CreateBody(world, &bd);
    }

    static b3ShapeDef buildShapeDef(const DynamicShardDesc& desc,
                                    const SchismMaterialProps& mp,
                                    uint32_t shardId) noexcept {
        const bool isLight = desc.forceLightCategory || mp.lightShardCategory;
        b3ShapeDef sd = b3DefaultShapeDef();
        sd.density = mp.density;
        sd.baseMaterial.friction = mp.friction;
        sd.baseMaterial.restitution = mp.restitution;
        sd.baseMaterial.userMaterialId = static_cast<uint64_t>(desc.material);
        sd.enableHitEvents = true;
        sd.userData = SchismPhysicsUtil::packTag(SchismPhysicsUtil::kTagDynamicShard, shardId);
        if (isLight) {
            sd.filter.categoryBits = kCatLightShards;
            sd.filter.maskBits = kCatArenaStatic;
        } else {
            sd.filter.categoryBits = kCatHeavyDebris;
            sd.filter.maskBits = kCatArenaStatic | kCatRagdoll | kCatHeavyDebris;
        }
        return sd;
    }

    static bool cookConvexHullShape(b3BodyId body,
                                    const b3ShapeDef& sd,
                                    const render::float3* hullPoints,
                                    int hullPointCount) {
        const int maxSamples = std::min(hullPointCount, kMaxHullSamplePoints);
        std::vector<b3Vec3> pts;
        pts.reserve(static_cast<std::size_t>(maxSamples));
        const int stride = std::max(1, hullPointCount / maxSamples);
        for (int i = 0; i < hullPointCount && static_cast<int>(pts.size()) < maxSamples; i += stride) {
            const render::float3 p = hullPoints[i];
            if (std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z)) {
                pts.push_back(SchismPhysicsUtil::toB3Vec(p));
            }
        }
        if (pts.size() < 4u) return false;
        b3HullData* hull = b3CreateHull(pts.data(), static_cast<int>(pts.size()), kMaxHullCookedVertices);
        if (hull == nullptr) return false;
        const b3ShapeId sh = b3CreateHullShape(body, &sd, hull);
        b3DestroyHull(hull);
        return b3Shape_IsValid(sh);
    }

    static bool attachShardShape(b3BodyId body,
                                 const b3ShapeDef& sd,
                                 const DynamicShardDesc& desc,
                                 render::float3 half) {
        if (desc.hullPoints != nullptr && desc.hullPointCount >= 4 &&
            cookConvexHullShape(body, sd, desc.hullPoints, desc.hullPointCount)) {
            return true;
        }
        if (desc.hullPoints == nullptr && desc.capsuleRadius > 0.0f) {
            const float halfSeg = std::max(0.01f, desc.capsuleLength * 0.5f);
            b3Capsule cap{};
            cap.center1 = {0.0f, -halfSeg, 0.0f};
            cap.center2 = {0.0f,  halfSeg, 0.0f};
            cap.radius = std::max(SchismPhysicsUtil::kMinHalfExtent, desc.capsuleRadius);
            if (b3Shape_IsValid(b3CreateCapsuleShape(body, &sd, &cap))) {
                return true;
            }
        }
        // Stack-allocated b3BoxHull: NEVER pass to b3DestroyHull.
        const b3BoxHull box = b3MakeBoxHull(half.x, half.y, half.z);
        return b3Shape_IsValid(b3CreateHullShape(body, &sd, &box.base));
    }

    void evictIfFull() {
        while (shards_.size() >= maxDynamicShards_ && !shards_.empty()) {
            auto victim = shards_.begin();
            for (auto it = shards_.begin(); it != shards_.end(); ++it) {
                if (!b3Body_IsValid(it->body) || !b3Body_IsAwake(it->body)) {
                    victim = it;
                    break;
                }
            }
            if (b3Body_IsValid(victim->body)) {
                b3DestroyBody(victim->body);
            }
            shards_.erase(victim);
        }
    }

    const Entry* find(uint32_t shardId) const noexcept {
        for (const auto& s : shards_) {
            if (s.id == shardId) return &s;
        }
        return nullptr;
    }

    uint32_t nextShardId_ = 0u;
    std::size_t maxDynamicShards_ = kDefaultMaxDynamicShards;
    std::vector<Entry> shards_;
};

} // namespace aiverse::demo::anatomy_fps
