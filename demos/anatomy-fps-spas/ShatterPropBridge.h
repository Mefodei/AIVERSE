#pragma once
// Thin demo adapter binding Bay B destructible props (Tempered Glass Pane & Concrete Wall)
// onto the engine's single destruction owner: SHATTER (engine/destruction/Destruction.h,
// owner contract docs/agents/destruction.md) and its Box3D debris bridge
// (engine/physics/DestructionDebris.h).
//
// SHATTER owns every Destructible, Chunk, damage inbox (applyDamage / applyAreaDamage),
// breakage/detachment event, debris island, budget, and expiry. lib_mesh_fracture provides
// the visual mesh/cap layer (pending SHATTER D6), and DestructionDebrisBridge drives Box3D
// debris bodies inside physics::Scene.

#include "SofArenaLevel.h"
#include "engine/physics/DestructionDebris.h"
#include "engine/render/Math3D.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <memory>
#include <set>
#include <unordered_map>
#include <vector>

namespace aiverse::demo::anatomy_fps {

class ShatterPropBridge final {
public:
    static constexpr float kFixedStepSec = 1.0f / 60.0f;
    static constexpr float kMaxAccumulatorSec = 0.08f;
    static constexpr int kMaxStepsPerFrame = 3;
    static constexpr float kMinChunkHalfExtent = 0.02f;
    static constexpr std::uint32_t kMaxDebrisBodies = 128u;
    static constexpr std::uint32_t kDebrisLifetimeTicks = 1800u;

    ShatterPropBridge() = default;
    ~ShatterPropBridge() { shutdown(); }
    ShatterPropBridge(const ShatterPropBridge&) = delete;
    ShatterPropBridge& operator=(const ShatterPropBridge&) = delete;

    void init(const SofArenaLevel& level) {
        shutdown();

        sim_ = std::make_unique<Simulation>(SimConfig{1, 60, 0, true}, std::make_unique<ShatterDemoModule>());
        sim_->setup(Json::object(), Json::object());

        physics::SceneConfig cfg;
        cfg.gravity = {0.0f, -9.81f, 0.0f};
        cfg.tickRate = 60;
        cfg.substeps = 4;
        cfg.workers = 1;
        scene_ = std::make_unique<physics::Scene>(cfg);

        // Static asphalt floor slab (top face at y = 0.0) and arena solids.
        physics::BodyDesc floorDesc;
        floorDesc.motion = physics::Motion::Static;
        floorDesc.shape = physics::ShapeKind::Box;
        floorDesc.size = {96.0f, 1.0f, 96.0f};
        floorDesc.position = {0.0f, -0.5f, 0.0f};
        floorDesc.friction = 0.72f;
        floorDesc.restitution = 0.12f;
        (void)scene_->create(floorDesc);

        for (const auto& box : level.solids()) {
            const render::float3 c = (box.minPt + box.maxPt) * 0.5f;
            const render::float3 full = box.maxPt - box.minPt;
            if (full.x > 0.04f && full.y > 0.04f && full.z > 0.04f) {
                physics::BodyDesc solid;
                solid.motion = physics::Motion::Static;
                solid.shape = physics::ShapeKind::Box;
                solid.size = {full.x, full.y, full.z};
                solid.position = {c.x, c.y, c.z};
                solid.friction = 0.65f;
                solid.restitution = 0.10f;
                (void)scene_->create(solid);
            }
        }

        bridge_.densityPerUnit = 1000.0f;
        bridge_.friction = 0.58f;
        bridge_.restitution = 0.14f;
        nextDamageKey_ = 1u;
        accumulator_ = 0.0f;
        pendingImpulses_.clear();
        knownBodyHandles_.clear();
        poseCache_.clear();
    }

    void shutdown() {
        pendingImpulses_.clear();
        knownBodyHandles_.clear();
        poseCache_.clear();
        bridge_ = physics::DestructionDebrisBridge{};
        scene_.reset();
        sim_.reset();
        accumulator_ = 0.0f;
    }

    bool valid() const noexcept { return sim_ != nullptr && scene_ != nullptr; }

    Entity createDestructible(std::uint64_t assetId, std::uint32_t materialId) {
        if (!sim_) return kNullEntity;
        destruction::Destructible desc;
        desc.asset = assetId;
        desc.material = materialId;
        desc.debris = destruction::DebrisMode::Gameplay;
        return destruction::createDestructible(sim_->world(), desc);
    }

    Entity addAnchoredChunk(Entity owner,
                            const render::float3& worldCenter,
                            const render::float3& halfExtents,
                            std::int64_t health,
                            std::uint32_t mass) {
        if (!sim_ || !owner.valid()) return kNullEntity;
        destruction::ChunkSpec spec;
        spec.health = std::clamp<std::int64_t>(health, 1, destruction::kMaxHealth);
        spec.armor = 0;
        spec.anchored = true;
        spec.box = makeWorldBounds(worldCenter, halfExtents);
        spec.mass = std::clamp<std::uint32_t>(mass, 1u, destruction::kMaxChunkMass);
        return destruction::addChunk(sim_->world(), owner, spec);
    }

    // Registers an unanchored chunk with SHATTER and advances one tick so SHATTER's FRACTURE
    // support graph + debrisStage spawns a real DebrisBody under SHATTER's maxBodies budget,
    // then syncs the Box3D body through DestructionDebrisBridge and applies the initial kick.
    Entity spawnDebrisChunk(Entity owner,
                            const render::float3& worldCenter,
                            const render::float3& halfExtents,
                            std::uint32_t mass,
                            const render::float3& initLinearVel,
                            const render::float3& initAngularVel) {
        if (!sim_ || !scene_ || !owner.valid()) return kNullEntity;
        destruction::ChunkSpec spec;
        spec.health = 100;
        spec.armor = 0;
        spec.anchored = false;
        spec.box = makeWorldBounds(worldCenter, halfExtents);
        spec.mass = std::clamp<std::uint32_t>(mass, 1u, destruction::kMaxChunkMass);

        const Entity chunk = destruction::addChunk(sim_->world(), owner, spec);
        if (!chunk.valid()) return kNullEntity;

        sim_->step();
        acknowledgeAllPending();

        const auto* piece = sim_->world().tryGetConst<destruction::DebrisPiece>(chunk);
        const Entity bodyEntity = (piece && sim_->world().alive(piece->body)) ? piece->body : kNullEntity;
        if (bodyEntity.valid()) {
            pendingImpulses_[bodyEntity.packed()] = PendingKick{worldCenter, initLinearVel, initAngularVel};
            syncBridgeAndApplyKicks();
        }
        return bodyEntity;
    }

    // Routes direct hit / plane-cut damage through SHATTER's DamageInbox (destruction::applyDamage).
    bool damageChunkAndCheckBroken(Entity chunk, std::int64_t amount) {
        if (!sim_ || !chunk.valid()) return false;
        destruction::DamageRequest req;
        req.key = ++nextDamageKey_;
        req.target = chunk;
        req.amount = std::clamp<std::int64_t>(amount, 1, destruction::kMaxHealth);
        if (!destruction::applyDamage(sim_->world(), req)) return false;

        sim_->step();
        bool brokeTarget = false;
        for (const auto& ev : destruction::pending(sim_->world())) {
            if (ev.kind == destruction::EventKind::Broken && ev.chunk == chunk) brokeTarget = true;
            (void)destruction::acknowledge(sim_->world(), ev);
        }
        return brokeTarget;
    }

    // Routes grenade / explosion blasts through SHATTER's Load.h area-damage inbox (applyAreaDamage).
    std::vector<Entity> applyAreaDamageAndCollectBroken(const render::float3& centerWorld,
                                                        float radiusMeters,
                                                        std::int64_t amount) {
        std::vector<Entity> broken;
        if (!sim_) return broken;
        destruction::AreaDamageRequest req;
        req.key = ++nextDamageKey_;
        req.centre = {toReal(centerWorld.x), toReal(centerWorld.y), toReal(centerWorld.z)};
        req.radius = toReal(std::clamp(radiusMeters, 0.05f, 120.0f));
        req.amount = std::clamp<std::int64_t>(amount, 1, 1000000);
        if (!destruction::applyAreaDamage(sim_->world(), req)) return broken;

        sim_->step();
        for (const auto& ev : destruction::pending(sim_->world())) {
            if (ev.kind == destruction::EventKind::Broken) broken.push_back(ev.chunk);
            (void)destruction::acknowledge(sim_->world(), ev);
        }
        return broken;
    }

    void destroyDestructible(Entity owner) {
        if (!sim_ || !owner.valid()) return;
        auto& w = sim_->world();
        const World& read = w;

        std::vector<Entity> deadChunks;
        read.eachExistingConst<destruction::Chunk>([&](Entity e, const destruction::Chunk& c) {
            if (read.alive(e) && c.owner == owner) deadChunks.push_back(e);
        });
        std::vector<Entity> deadBodies;
        read.eachExistingConst<destruction::DebrisBody>([&](Entity e, const destruction::DebrisBody& b) {
            if (read.alive(e) && b.owner == owner) deadBodies.push_back(e);
        });
        std::vector<Entity> deadBonds;
        read.eachExistingConst<fracture::Bond>([&](Entity e, const fracture::Bond& b) {
            if (!read.alive(e)) return;
            const auto* ca = read.alive(b.first) ? read.tryGetConst<destruction::Chunk>(b.first) : nullptr;
            const auto* cb = read.alive(b.second) ? read.tryGetConst<destruction::Chunk>(b.second) : nullptr;
            if ((ca && ca->owner == owner) || (cb && cb->owner == owner)) deadBonds.push_back(e);
        });

        for (Entity e : deadBonds) w.destroy(e);
        for (Entity e : deadBodies) {
            pendingImpulses_.erase(e.packed());
            knownBodyHandles_.erase(e.packed());
            poseCache_.erase(e.packed());
            w.destroy(e);
        }
        for (Entity e : deadChunks) w.destroy(e);
        if (w.alive(owner)) w.destroy(owner);
        syncBridgeAndApplyKicks();
    }

    void clearAllDebris() {
        if (!sim_) return;
        auto& w = sim_->world();
        const World& read = w;
        std::vector<Entity> deadBodies;
        read.eachExistingConst<destruction::DebrisBody>([&](Entity e, const destruction::DebrisBody&) {
            if (read.alive(e)) deadBodies.push_back(e);
        });
        std::vector<Entity> deadPieces;
        read.eachExistingConst<destruction::DebrisPiece>([&](Entity e, const destruction::DebrisPiece&) {
            if (read.alive(e)) deadPieces.push_back(e);
        });
        for (Entity e : deadPieces) w.destroy(e);
        for (Entity e : deadBodies) w.destroy(e);
        pendingImpulses_.clear();
        knownBodyHandles_.clear();
        poseCache_.clear();
        syncBridgeAndApplyKicks();
    }

    void step(float dt) {
        if (!sim_ || !scene_ || !std::isfinite(dt) || dt <= 0.0f) return;
        accumulator_ = std::min(accumulator_ + dt, kMaxAccumulatorSec);
        int sub = 0;
        while (accumulator_ >= kFixedStepSec && sub < kMaxStepsPerFrame) {
            sim_->step();
            acknowledgeAllPending();
            syncBridgeAndApplyKicks();
            scene_->step();
            if (destruction::externalDebrisAllowed()) {
                bridge_.writeBack(sim_->world(), *scene_);
            }
            refreshPoseCache();
            accumulator_ -= kFixedStepSec;
            ++sub;
        }
    }

    void applyExplosionImpulse(const render::float3& center, float radius, float impulseScale) {
        if (!scene_ || radius <= 0.01f) return;
        const auto hits = scene_->overlapSphere(
            {center.x, center.y, center.z}, radius, physics::QueryFilter{physics::kCategoryDynamic});
        for (physics::BodyHandle h : hits) {
            if (!scene_->valid(h) || scene_->motion(h) != physics::Motion::Dynamic) continue;
            const b3Vec3 p = scene_->position(h);
            const render::float3 delta{p.x - center.x, p.y - center.y, p.z - center.z};
            const float dist = render::length(delta);
            if (dist >= radius) continue;
            const render::float3 dir = (dist > 1e-4f) ? (delta * (1.0f / dist)) : render::float3{0.0f, 1.0f, 0.0f};
            const float falloff = 1.0f - (dist / radius);
            const render::float3 vel = dir * (impulseScale * falloff) + render::float3{0.0f, 2.2f * falloff, 0.0f};
            scene_->setAwake(h, true);
            scene_->setLinearVelocity(h, {vel.x, vel.y, vel.z});
        }
    }

    bool getDebrisPose(Entity debrisBody, render::float3& outPos, render::quat& outRot) const noexcept {
        if (!debrisBody.valid()) return false;
        const auto it = poseCache_.find(debrisBody.packed());
        if (it == poseCache_.end()) return false;
        outPos = {it->second.centre.x, it->second.centre.y, it->second.centre.z};
        outRot = render::quat{it->second.rotation.v.x, it->second.rotation.v.y,
                              it->second.rotation.v.z, it->second.rotation.s};
        return true;
    }

    bool isChunkBroken(Entity chunk) const noexcept {
        if (!sim_ || !chunk.valid() || !sim_->world().alive(chunk)) return false;
        const auto* m = sim_->world().tryGetConst<fracture::Member>(chunk);
        return m != nullptr && m->broken;
    }

    std::size_t debrisBodyCount() const noexcept {
        return sim_ ? destruction::stats(sim_->world()).debrisBodies : 0u;
    }

    destruction::Stats stats() const noexcept {
        return sim_ ? destruction::stats(sim_->world()) : destruction::Stats{};
    }

private:
    struct ShatterDemoModule final {
        std::string name() const { return "schism-shatter-prop-host"; }
        void setup(Simulation& sim, const Json&, const Json&) {
            destruction::install(sim);
            auto& w = sim.world();
            auto& ds = w.get<destruction::DebrisSettings>(destruction::root(w));
            ds.groundY = Real::fromInt(0);
            ds.maxBodies = kMaxDebrisBodies;
            ds.lifetime = kDebrisLifetimeTicks;
            ds.tickRate = 60;
            ds.external = true;
        }
        void applyCommand(Simulation&, const Command&) {}
        void hashState(Simulation&, Hasher&) {}
        int result(Simulation&) { return 0; }
        bool serializeState(Simulation&, Archive& ar) { return ar.ok(); }
    };

    struct PendingKick {
        render::float3 spawnCenter{};
        render::float3 linearVel{};
        render::float3 angularVel{};
    };

    static Real toReal(float v) noexcept {
        return Real::fromRatio(static_cast<std::int64_t>(std::llround(static_cast<double>(v) * 1000.0)), 1000);
    }

    static world::Bounds makeWorldBounds(const render::float3& center, const render::float3& half) noexcept {
        const float hx = std::max(kMinChunkHalfExtent, std::abs(half.x));
        const float hy = std::max(kMinChunkHalfExtent, std::abs(half.y));
        const float hz = std::max(kMinChunkHalfExtent, std::abs(half.z));
        return world::Bounds{
            {toReal(center.x - hx), toReal(center.y - hy), toReal(center.z - hz)},
            {toReal(center.x + hx), toReal(center.y + hy), toReal(center.z + hz)}
        };
    }

    void acknowledgeAllPending() {
        if (!sim_) return;
        for (const auto& ev : destruction::pending(sim_->world())) {
            (void)destruction::acknowledge(sim_->world(), ev);
        }
    }

    void syncBridgeAndApplyKicks() {
        if (!sim_ || !scene_) return;
        const World& world = sim_->world();

        std::vector<physics::DebrisBodyDesc> live;
        if (destruction::externalDebrisAllowed()) {
            bridge_.sync(world, *scene_);
            for (Entity e : destruction::externalDebris(world)) {
                const auto& b = *world.tryGetConst<destruction::DebrisBody>(e);
                live.push_back({
                    e.packed(),
                    {b.state.pos[0] / 256.0f, b.state.pos[1] / 256.0f, b.state.pos[2] / 256.0f},
                    {std::max(1, b.state.half[0]) / 256.0f, std::max(1, b.state.half[1]) / 256.0f,
                     std::max(1, b.state.half[2]) / 256.0f},
                    static_cast<float>(b.mass)
                });
            }
        } else {
            // Deterministic numeric mode: SHATTER owns DebrisBody lifecycle/budget/expiry;
            // DestructionDebrisBridge::syncBodies provides cosmetic Box3D tumbling poses.
            world.eachExistingConst<destruction::DebrisBody>([&](Entity e, const destruction::DebrisBody& b) {
                if (!world.alive(e) || (b.state.pos[3] & destruction::kDebrisExpired)) return;
                physics::DebrisBodyDesc d;
                d.id = e.packed();
                d.centre = {b.origin[0] / 256.0f, b.origin[1] / 256.0f, b.origin[2] / 256.0f};
                d.half = {std::max(1, b.state.half[0]) / 256.0f, std::max(1, b.state.half[1]) / 256.0f,
                          std::max(1, b.state.half[2]) / 256.0f};
                d.mass = static_cast<float>(b.mass);
                live.push_back(d);
            });
            std::sort(live.begin(), live.end(), [](const auto& a, const auto& b) { return a.id < b.id; });
            bridge_.syncBodies(*scene_, live);
        }

        // Prune dead handles and apply initial velocities once to newly created Box3D bodies.
        std::set<std::uint64_t> liveIds;
        for (const auto& d : live) liveIds.insert(d.id);
        for (auto it = knownBodyHandles_.begin(); it != knownBodyHandles_.end();) {
            if (!liveIds.count(it->first) || !scene_->valid(it->second)) it = knownBodyHandles_.erase(it);
            else ++it;
        }
        std::set<physics::BodyHandle> claimedHandles;
        for (const auto& [id, h] : knownBodyHandles_) claimedHandles.insert(h);

        for (const auto& d : live) {
            const auto kickIt = pendingImpulses_.find(d.id);
            if (kickIt == pendingImpulses_.end()) continue;
            const float searchR = std::max({d.half.x, d.half.y, d.half.z}) + 0.15f;
            const auto candidates = scene_->overlapSphere(d.centre, searchR, physics::QueryFilter{physics::kCategoryDynamic});
            physics::BodyHandle best = physics::kNoBody;
            float bestDistSq = 1e9f;
            for (physics::BodyHandle h : candidates) {
                if (claimedHandles.count(h) || !scene_->valid(h) || scene_->motion(h) != physics::Motion::Dynamic) continue;
                const b3Vec3 p = scene_->position(h);
                const float dx = p.x - d.centre.x, dy = p.y - d.centre.y, dz = p.z - d.centre.z;
                const float dsq = dx * dx + dy * dy + dz * dz;
                if (dsq < bestDistSq) { bestDistSq = dsq; best = h; }
            }
            if (best != physics::kNoBody) {
                const auto& k = kickIt->second;
                scene_->setAwake(best, true);
                scene_->setLinearVelocity(best, {k.linearVel.x, k.linearVel.y, k.linearVel.z});
                scene_->setAngularVelocity(best, {k.angularVel.x, k.angularVel.y, k.angularVel.z});
                knownBodyHandles_[d.id] = best;
                claimedHandles.insert(best);
                pendingImpulses_.erase(kickIt);
            }
        }
        refreshPoseCache();
    }

    void refreshPoseCache() {
        poseCache_.clear();
        if (!scene_) return;
        for (const auto& pose : bridge_.poses(*scene_)) {
            poseCache_.emplace(pose.id, pose);
        }
    }

    std::unique_ptr<Simulation> sim_;
    std::unique_ptr<physics::Scene> scene_;
    physics::DestructionDebrisBridge bridge_;
    std::uint64_t nextDamageKey_ = 1u;
    float accumulator_ = 0.0f;
    std::unordered_map<std::uint64_t, PendingKick> pendingImpulses_;
    std::unordered_map<std::uint64_t, physics::BodyHandle> knownBodyHandles_;
    std::unordered_map<std::uint64_t, physics::DebrisPose> poseCache_;
};

} // namespace aiverse::demo::anatomy_fps
