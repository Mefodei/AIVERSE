#pragma once
// 8-Legged Arachnid Spider IRangeTarget coordinator composing ArchetypeRigBuilders::buildArachnidSpider,
// SpiderLocomotionAdapter (native SurfaceLocomotion + leg-loss limp/collapse), bone-pair ActorHitboxSync,
// detached Box3D chitin legs, and green-amber ichor coxa stump caps & projected wall splatters.

#include "ActorHitboxSync.h"
#include "ArchetypeRigBuilders.h"
#include "IRangeTarget.h"
#include "OrganicGoreMeshes.h"
#include "SpiderLocomotionAdapter.h"
#include "VividGoreSpawner.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace aiverse::demo::anatomy_fps {

struct SpiderOutcomeSummary {
    bool anyFracture = false;
    bool anyCleanSever = false;
    bool anyGib = false;
    bool becameCollapsed = false;
    bool becameFatal = false;
    render::float3 mainImpactWorld{};
};

class SpiderArachnidActor final : public IRangeTarget {
public:
    static constexpr float kPi = 3.14159265f;
    static constexpr float kTwoPi = 6.2831853f;
    static constexpr float kCrawlBaseSpeed = 1.25f;
    static constexpr float kCollisionRadius = 0.55f;

    bool init(gfx::Device& device, const SchismMaterialBank& bank,
              const lib::mechanics::AnatomyProfileDef& profile, const SofArenaLevel* level,
              render::float3 startPos, float startYawRad, uint64_t seed, uint64_t id) {
        id_ = id;
        profile_ = profile;
        homePos_ = startPos;
        worldPos_ = startPos;
        yawRad_ = startYawRad;

        rigBundle_ = ArchetypeRigBuilders::buildArachnidSpider(device, bank);
        if (!rigBundle_.model) return false;
        render::bindPose(*rigBundle_.model, pose_);
        liveNodeMask_.assign(rigBundle_.model->nodes.size(), 1u);

        SpiderLocomotionConfig cfg;
        cfg.bodyBone = "body"; cfg.clearance = 0.48f; cfg.bodyRadius = 0.20f;
        cfg.probe = 0.90f; cfg.stepDistance = 0.18f; cfg.stepHeight = 0.12f;
        cfg.stepDuration = 0.20f; cfg.maxSpeed = 1.65f; cfg.minSupport = 4; cfg.maxSwing = 2;
        cfg.followSurface = false;
        (void)loco_.init(*rigBundle_.model, profile_, level, cfg);

        std::vector<ZoneHitboxBinding> overrides;
        overrides.reserve(rigBundle_.legChains.size());
        for (const auto& ch : rigBundle_.legChains) {
            overrides.push_back({ch.zoneId, ch.hipNode, ch.footNode, 0.015f});
        }
        hitboxSync_.bind(profile_, *rigBundle_.model, rigBundle_.zoneAnchorNode, overrides);
        resetTarget(seed, &device);
        return true;
    }

    RangeTargetKind targetKind() const noexcept override { return RangeTargetKind::SpiderArachnid; }
    uint64_t targetId() const noexcept override { return id_; }
    render::float3 worldPos() const noexcept override {
        return loco_.isRagdollActive() ? loco_.ragdoll().rootWorldPos(worldPos_) : worldPos_;
    }
    render::mat4 bodyFrameMatrix() const noexcept override {
        return render::mat4::translate(worldPos_) * render::mat4::rotateY(yawRad_);
    }
    render::mat4 inverseBodyFrameMatrix() const noexcept override {
        return render::mat4::rotateY(-yawRad_) *
               render::mat4::translate({-worldPos_.x, -worldPos_.y, -worldPos_.z});
    }

    const lib::mechanics::AnatomyProfileDef* anatomyProfile() const noexcept override { return &profile_; }
    const lib::mechanics::AnatomyProfileDef* cachedPosedProfile() const noexcept override { return &hitboxSync_.posedProfile(); }
    lib::mechanics::AnatomyBodyState* anatomyState() noexcept override { return &anatomy_; }
    const lib::mechanics::AnatomyBodyState* anatomyState() const noexcept override { return &anatomy_; }
    const ActorHitboxSync& hitboxSync() const noexcept { return hitboxSync_; }

    bool isObliterated() const noexcept override {
        for (const auto& [zid, zs] : anatomy_.zones) { (void)zid; if (zs.isAlive()) return false; }
        return !anatomy_.zones.empty();
    }
    bool isDead() const noexcept override { return dead_; }
    bool isRagdollActive() const noexcept override { return loco_.isRagdollActive(); }
    bool isCollapsed() const noexcept { return loco_.isCollapsed(); }
    int aliveLegCount() const noexcept { return loco_.aliveLegCount(); }
    float limpFactor() const noexcept { return loco_.limpFactor(); }
    const render::SurfaceLocomotionReport& locomotionReport() const noexcept { return loco_.report(); }
    const render::Model* warmupModel() const noexcept { return rigBundle_.model.get(); }

    RangeTargetHudStatus hudStatus() const override {
        RangeTargetHudStatus st;
        st.kind = RangeTargetKind::SpiderArachnid;
        st.displayName = "Arachnid Stalker (8-Leg)";
        st.stateTag = isObliterated() ? "OBLITERATED"
            : (dead_ ? (isRagdollActive() ? "DEAD/RAGDOLL" : "DEAD")
                : (loco_.isCollapsed() ? "SUPPORT LOST" : (loco_.limpFactor() > 0.05f ? "LIMPING" : "STALKING")));
        st.woundOrShardCount = severedLegs_.size() + stumps_.size();
        st.locomotionMilli = loco_.isCollapsed() ? 0
            : static_cast<int32_t>(std::round(std::max(0.25f, 1.0f - 0.55f * loco_.limpFactor()) * 1000.0f));
        st.supportActive = loco_.aliveLegCount();
        st.supportTotal = loco_.totalLegCount();
        st.isRagdoll = isRagdollActive();
        st.isDead = dead_;
        return st;
    }

    render::float3 animatedZoneCenterWorld(int64_t zoneId) const override {
        return hitboxSync_.zoneCenterWorld(zoneId, bodyFrameMatrix(), {0.0f, 0.48f, 0.0f});
    }

    void resetTarget(uint64_t seed, gfx::Device*) override {
        if (auto st = lib::mechanics::makeAnatomyBodyState(profile_, seed)) anatomy_ = *st;
        worldPos_ = homePos_;
        dead_ = false;
        patrolPhase_ = static_cast<float>(seed % 29u) * 0.23f;
        stumps_.clear();
        clearSeveredVisuals(nullptr);
        if (rigBundle_.model) {
            render::bindPose(*rigBundle_.model, pose_);
            loco_.reset(bodyFrameMatrix());
            loco_.updateAndSolve(0.016f, *rigBundle_.model, bodyFrameMatrix(), {0.0f, 0.0f, 0.0f}, pose_);
            render::worldMatrices(*rigBundle_.model, pose_, liveNodeWorld_);
            hitboxSync_.syncFromLivePose(render::mat4::identity(), liveNodeWorld_);
            rebuildNodeMask();
        }
    }

    void clearSeveredVisuals(SchismPhysicsWorld* physWorld) {
        if (physWorld) {
            for (const auto& sl : severedLegs_) (void)physWorld->destroyDynamicShard(sl.shardId);
        }
        severedLegs_.clear();
    }

    SpiderOutcomeSummary applyAnatomyOutcome(const lib::mechanics::AnatomyStepResult& result,
                                             SchismPhysicsWorld* physWorld,
                                             const SofArenaLevel& level,
                                             ProjectedSplatterBuffer& splatters,
                                             Random& rng) {
        SpiderOutcomeSummary out;
        const render::mat4 bodyW = bodyFrameMatrix();
        out.mainImpactWorld = bodyW.transformPoint({0.0f, 0.48f, 0.0f});
        const bool wasCollapsed = loco_.isCollapsed();

        if (result.fatal || anatomy_.dead) {
            if (!dead_) out.becameFatal = true;
            dead_ = true;
        }
        if (!result.fractures.empty()) out.anyFracture = true;
        if (rigBundle_.model) {
            loco_.applySupportReport(anatomy_, result.capabilities.support, dead_,
                                     physWorld, *rigBundle_.model, bodyW, bodyW, liveNodeWorld_);
        }
        out.becameCollapsed = (!wasCollapsed && loco_.isCollapsed());
        recordStumpsAndSeveredLegs(result, bodyW, physWorld, level, splatters, rng, out);
        recordSurfaceIchorCues(result, bodyW, level, splatters, rng, out);
        rebuildNodeMask();
        return out;
    }

    RangePlaneSliceResult applyPlaneSlice(const SlicerPlaneQuery& query, gfx::Device&, Random&) override {
        RangePlaneSliceResult res;
        if (isObliterated()) return res;
        const auto hits = hitboxSync_.resolveRayHits(
            anatomy_, inverseBodyFrameMatrix(),
            query.origin, query.origin + query.aimDir * query.maxRangeMeters,
            lib::mechanics::AnatomyDamageType::Slash, 1100, 1u, 100, 1100);
        if (!hits || hits->empty()) return res;
        res.hit = true;
        res.sliced = true;
        res.impactWorld = worldPointFromBodyLocal({
            static_cast<float>(hits->front().localPoint.x.toDouble()),
            static_cast<float>(hits->front().localPoint.y.toDouble()),
            static_cast<float>(hits->front().localPoint.z.toDouble())
        });
        res.summary = "Plasma slice severed Spider limb";
        return res;
    }

    template <typename SlideFn>
    void update(float dt, const render::float3& playerPos, EnemyBehaviorMode behavior,
                SchismPhysicsWorld* physWorld, SlideFn&& slideOnYard) {
        if (!rigBundle_.model) return;
        const render::float3 desiredVel = stepCrawlMovement(dt, playerPos, behavior, std::forward<SlideFn>(slideOnYard));
        render::bindPose(*rigBundle_.model, pose_);
        loco_.updateAndSolve(dt, *rigBundle_.model, bodyFrameMatrix(), desiredVel, pose_);
        render::worldMatrices(*rigBundle_.model, pose_, liveNodeWorld_);
        hitboxSync_.syncFromLivePose(render::mat4::identity(), liveNodeWorld_);
        syncSeveredLegBodies(physWorld);
    }

    void draw(render::Renderer3D& renderer, const OrganicGoreMeshSet& overlays) const {
        if (!rigBundle_.model || isObliterated()) return;
        const render::mat4 bodyW = bodyFrameMatrix();
        render::ModelDraw md;
        md.model = rigBundle_.model.get();
        md.world = bodyW;
        md.nodeWorld = &liveNodeWorld_;
        md.nodeMask = &liveNodeMask_;
        renderer.drawModel(md);
        drawStumpsAndSeveredLegs(renderer, bodyW, overlays);
    }

    void drawHitboxes(render::Renderer3D& renderer) const override {
        if (!isObliterated()) hitboxSync_.drawDebugHitboxes(renderer, anatomy_, bodyFrameMatrix());
    }

    void shutdownGpu(gfx::Device& device) override {
        loco_.shutdown();
        rigBundle_.releaseGpu(device);
    }

private:
    struct StumpAnchor {
        int64_t parentZoneId = 0;
        int anchorNode = -1;
        render::float3 localPos{};
        float radius = 0.05f;
    };

    struct SeveredLegVisual {
        int64_t zoneId = 0;
        uint32_t shardId = 0;
        render::mat4 invAnchorBind = render::mat4::identity();
        render::mat4 worldXf = render::mat4::identity();
        std::vector<render::mat4> frozenNodeWorld;
        std::vector<uint8_t> nodeMask;
        bool validTransform = false;
    };

    void steerYaw(float dx, float dz, float rate, float dt) noexcept {
        float diff = std::atan2(dx, dz) - yawRad_;
        while (diff > kPi) diff -= kTwoPi;
        while (diff < -kPi) diff += kTwoPi;
        yawRad_ += diff * std::min(1.0f, dt * rate);
    }

    template <typename SlideFn>
    render::float3 stepCrawlMovement(float dt, const render::float3& playerPos,
                                     EnemyBehaviorMode behavior, SlideFn&& slideOnYard) {
        if (dead_ || loco_.isCollapsed()) return {};
        const float scale = std::max(0.25f, 1.0f - 0.55f * loco_.limpFactor());
        const float speed = kCrawlBaseSpeed * scale;
        if (behavior == EnemyBehaviorMode::StandTarget) {
            const render::float3 toP = playerPos - worldPos_;
            if (std::hypot(toP.x, toP.z) > 0.1f) steerYaw(toP.x, toP.z, 4.0f, dt);
            return (loco_.limpFactor() > 0.05f) ? render::float3{0.0f, 0.0f, 0.22f} : render::float3{};
        }
        if (behavior == EnemyBehaviorMode::PatrolYard) {
            patrolPhase_ += dt * 0.65f * scale;
            const render::float3 d{homePos_.x + std::sin(patrolPhase_) * 1.8f - worldPos_.x, 0.0f,
                                   homePos_.z + std::cos(patrolPhase_ * 0.8f) * 1.5f - worldPos_.z};
            const float dist = std::hypot(d.x, d.z);
            if (dist > 0.10f) {
                steerYaw(d.x, d.z, 4.2f, dt);
                worldPos_ = slideOnYard({worldPos_.x + (d.x / dist) * speed * dt, 0.0f,
                                         worldPos_.z + (d.z / dist) * speed * dt}, kCollisionRadius);
                return {0.0f, 0.0f, speed};
            }
        } else if (behavior == EnemyBehaviorMode::AdvanceToPlayer) {
            const render::float3 toP = playerPos - worldPos_;
            const float dist = std::hypot(toP.x, toP.z);
            if (dist > 0.1f) steerYaw(toP.x, toP.z, 5.0f, dt);
            if (dist > 2.2f) {
                worldPos_ = slideOnYard({worldPos_.x + (toP.x / dist) * speed * dt, 0.0f,
                                         worldPos_.z + (toP.z / dist) * speed * dt}, kCollisionRadius);
                return {0.0f, 0.0f, speed};
            }
        }
        return {};
    }

    void recordStumpsAndSeveredLegs(const lib::mechanics::AnatomyStepResult& result,
                                    const render::mat4& bodyW, SchismPhysicsWorld* physWorld,
                                    const SofArenaLevel& level, ProjectedSplatterBuffer& splatters,
                                    Random& rng, SpiderOutcomeSummary& out) {
        for (const auto& st : result.stumpCaps) {
            const int anchor = rigBundle_.zoneAnchorNode.contains(st.detachedZoneId)
                ? rigBundle_.zoneAnchorNode.at(st.detachedZoneId) : rigBundle_.bodyNode;
            stumps_.push_back({
                st.parentZoneId, anchor,
                {static_cast<float>(st.localPoint.x.toDouble()),
                 static_cast<float>(st.localPoint.y.toDouble()),
                 static_cast<float>(st.localPoint.z.toDouble())},
                st.detachedZoneId == 2 ? 0.14f : 0.048f
            });
        }
        for (const auto& frag : result.severedFragments) {
            if (frag.isGib) out.anyGib = true; else out.anyCleanSever = true;
            const render::float3 hitW = bodyW.transformPoint({
                static_cast<float>(frag.localOrigin.x.toDouble()),
                static_cast<float>(frag.localOrigin.y.toDouble()),
                static_cast<float>(frag.localOrigin.z.toDouble())
            });
            out.mainImpactWorld = hitW;
            splatters.projectExitSplatter(level, hitW, {0.0f, -1.0f, 0.0f}, TargetVisualStyle::SpiderIchor, rng, 2, 0u);
            if (physWorld && rigBundle_.model) spawnSeveredPartBody(frag.rootZoneId, hitW, bodyW, physWorld, rng);
        }
    }

    void recordSurfaceIchorCues(const lib::mechanics::AnatomyStepResult& result,
                                const render::mat4& bodyW, const SofArenaLevel& level,
                                ProjectedSplatterBuffer& splatters, Random& rng, SpiderOutcomeSummary& out) {
        for (const auto& cue : result.surfaceCues) {
            const render::float3 hitW = bodyW.transformPoint({
                static_cast<float>(cue.localPoint.x.toDouble()),
                static_cast<float>(cue.localPoint.y.toDouble()),
                static_cast<float>(cue.localPoint.z.toDouble())
            });
            const render::float3 nrmW = render::normalize(bodyW.transformDir({
                static_cast<float>(cue.normal.x.toDouble()),
                static_cast<float>(cue.normal.y.toDouble()),
                static_cast<float>(cue.normal.z.toDouble())
            }));
            out.mainImpactWorld = hitW;
            splatters.projectExitSplatter(level, hitW, nrmW * -1.0f, TargetVisualStyle::SpiderIchor, rng, 1, 0u);
        }
    }

    void syncSeveredLegBodies(SchismPhysicsWorld* physWorld) {
        if (!physWorld) return;
        for (auto& sl : severedLegs_) {
            render::float3 p{};
            render::quat q{};
            if (physWorld->getShardTransform(sl.shardId, p, q)) {
                sl.worldXf = render::mat4::translate(p) * render::mat4::rotate(q) * sl.invAnchorBind;
                sl.validTransform = true;
            }
        }
    }

    void drawStumpsAndSeveredLegs(render::Renderer3D& renderer, const render::mat4& bodyW,
                                  const OrganicGoreMeshSet& overlays) const {
        if (overlays.spiderIchorStumpModel) {
            for (const auto& st : stumps_) {
                const auto pIt = anatomy_.zones.find(st.parentZoneId);
                if (pIt == anatomy_.zones.end() || !pIt->second.isAlive()) continue;
                render::mat4 w = bodyW * render::mat4::translate(st.localPos);
                if (st.anchorNode >= 0 && static_cast<std::size_t>(st.anchorNode) < liveNodeWorld_.size()) {
                    const render::mat4& nm = liveNodeWorld_[static_cast<std::size_t>(st.anchorNode)];
                    w = bodyW * render::mat4::translate({nm.m[12], nm.m[13], nm.m[14]});
                }
                render::ModelDraw cd;
                cd.model = overlays.spiderIchorStumpModel.get();
                cd.world = w * render::mat4::scale({st.radius, st.radius, st.radius});
                renderer.drawModel(cd);
            }
        }
        for (const auto& sl : severedLegs_) {
            if (!sl.validTransform) continue;
            render::ModelDraw dd;
            dd.model = rigBundle_.model.get();
            dd.world = sl.worldXf;
            dd.nodeWorld = &sl.frozenNodeWorld;
            dd.nodeMask = &sl.nodeMask;
            renderer.drawModel(dd);
        }
    }

    void rebuildNodeMask() {
        if (!rigBundle_.model) return;
        liveNodeMask_.assign(rigBundle_.model->nodes.size(), 1u);
        for (const auto& [zid, zs] : anatomy_.zones) {
            if (zs.isAlive()) continue;
            if (const auto it = rigBundle_.zoneRenderNodes.find(zid); it != rigBundle_.zoneRenderNodes.end()) {
                for (int ni : it->second) {
                    if (ni >= 0 && static_cast<std::size_t>(ni) < liveNodeMask_.size()) {
                        liveNodeMask_[static_cast<std::size_t>(ni)] = 0u;
                    }
                }
            }
        }
    }

    void spawnSeveredPartBody(int64_t zoneId, render::float3 hitWorld, const render::mat4& bodyW,
                              SchismPhysicsWorld* physWorld, Random& rng) {
        const auto rIt = rigBundle_.zoneRenderNodes.find(zoneId);
        if (rIt == rigBundle_.zoneRenderNodes.end() || rIt->second.empty()) return;
        DynamicShardDesc sd;
        sd.material = SchismPhysicsMaterial::Chitin;
        sd.position = hitWorld + render::float3{0.0f, 0.06f, 0.0f};
        sd.halfExtents = (zoneId == 2) ? render::float3{0.22f, 0.18f, 0.24f} : render::float3{0.18f, 0.05f, 0.05f};
        sd.linearVelocity = {(static_cast<float>(rng.below(2001)) - 1000.0f) * 0.0025f,
                             1.4f + static_cast<float>(rng.below(1000)) * 0.0012f,
                             (static_cast<float>(rng.below(2001)) - 1000.0f) * 0.0025f};
        sd.angularVelocity = {(static_cast<float>(rng.below(2001)) - 1000.0f) * 0.009f,
                              (static_cast<float>(rng.below(2001)) - 1000.0f) * 0.009f,
                              (static_cast<float>(rng.below(2001)) - 1000.0f) * 0.009f};
        sd.userTag = static_cast<uint32_t>(zoneId);

        const int anchor = rigBundle_.zoneAnchorNode.contains(zoneId) ? rigBundle_.zoneAnchorNode.at(zoneId) : -1;
        render::mat4 invAnchor = render::mat4::identity();
        if (anchor >= 0 && static_cast<std::size_t>(anchor) < liveNodeWorld_.size()) {
            const render::mat4 nw = bodyW * liveNodeWorld_[static_cast<std::size_t>(anchor)];
            sd.position = {nw.m[12], nw.m[13], nw.m[14]};
            sd.rotation = render::qnormalize(render::rotationOf(nw));
            invAnchor = liveNodeWorld_[static_cast<std::size_t>(anchor)].inverse();
        }
        const uint32_t sid = physWorld->spawnDynamicShard(sd);
        if (sid == 0u) return;

        SeveredLegVisual sv;
        sv.zoneId = zoneId; sv.shardId = sid; sv.invAnchorBind = invAnchor; sv.frozenNodeWorld = liveNodeWorld_;
        sv.nodeMask.assign(rigBundle_.model->nodes.size(), 0u);
        for (int ni : rIt->second) {
            if (ni >= 0 && static_cast<std::size_t>(ni) < sv.nodeMask.size()) sv.nodeMask[static_cast<std::size_t>(ni)] = 1u;
        }
        severedLegs_.push_back(std::move(sv));
    }

    uint64_t id_ = 0;
    lib::mechanics::AnatomyProfileDef profile_;
    lib::mechanics::AnatomyBodyState anatomy_;
    SpiderRigBundle rigBundle_;
    render::Pose pose_;
    std::vector<render::mat4> liveNodeWorld_;
    std::vector<uint8_t> liveNodeMask_;
    SpiderLocomotionAdapter loco_;
    ActorHitboxSync hitboxSync_;
    render::float3 homePos_{};
    render::float3 worldPos_{};
    float yawRad_ = 0.0f;
    float patrolPhase_ = 0.0f;
    bool dead_ = false;
    std::vector<StumpAnchor> stumps_;
    std::vector<SeveredLegVisual> severedLegs_;
};

} // namespace aiverse::demo::anatomy_fps
