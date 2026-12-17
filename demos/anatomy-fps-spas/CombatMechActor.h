#pragma once
// Combat Mech IRangeTarget coordinator composing ArchetypeRigBuilders::buildCombatMech,
// MechPoseController, ActorHitboxSync, and MechArmorFractureHelper (Voronoi armor shatter,
// detached Box3D limbs, charred armor holes, sheared-conduit stumps, and reactor core flare).

#include "ActorHitboxSync.h"
#include "IRangeTarget.h"
#include "MechArmorFractureHelper.h"
#include "VividGoreSpawner.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <set>
#include <string>
#include <vector>

namespace aiverse::demo::anatomy_fps {

struct MechOutcomeSummary {
    bool anyFracture = false;
    bool anyCleanSever = false;
    bool anyGib = false;
    bool anyArmorBroken = false;
    bool hitArmorOnly = false;
    bool becameFatal = false;
    render::float3 mainImpactWorld{};
};

class CombatMechActor final : public IRangeTarget {
public:
    static constexpr float kPi = 3.14159265f;
    static constexpr float kTwoPi = 6.2831853f;
    static constexpr float kBaseMoveSpeed = 1.35f;
    static constexpr float kCollisionRadius = 0.95f;

    bool init(gfx::Device& device,
              const SchismMaterialBank& bank,
              const lib::mechanics::AnatomyProfileDef& profile,
              render::float3 startPos,
              float startYawRad,
              uint64_t seed,
              uint64_t id) {
        id_ = id;
        profile_ = profile;
        homePos_ = startPos;
        worldPos_ = startPos;
        yawRad_ = startYawRad;

        rigBundle_ = ArchetypeRigBuilders::buildCombatMech(device, bank);
        if (!rigBundle_.model) return false;
        materials_ = rigBundle_.model->materials;
        render::bindPose(*rigBundle_.model, pose_);
        liveNodeMask_.assign(rigBundle_.model->nodes.size(), 1u);

        poseCtrl_.init(*rigBundle_.model, profile_);
        hitboxSync_.bind(profile_, *rigBundle_.model, rigBundle_.zoneAnchorNode);
        resetTarget(seed, &device);
        return true;
    }

    RangeTargetKind targetKind() const noexcept override { return RangeTargetKind::CombatMech; }
    uint64_t targetId() const noexcept override { return id_; }
    render::float3 worldPos() const noexcept override {
        return poseCtrl_.isRagdollActive() ? poseCtrl_.ragdoll().rootWorldPos(worldPos_) : worldPos_;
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
    bool isRagdollActive() const noexcept override { return poseCtrl_.isRagdollActive(); }
    bool isToppling() const noexcept { return poseCtrl_.isToppling(); }
    std::size_t detachedPartCount() const noexcept { return debris_.detachedPartCount(); }
    std::size_t armorPlateShardCount() const noexcept { return debris_.armorPlateShardCount(); }
    const render::Model* warmupModel() const noexcept { return rigBundle_.model.get(); }

    RangeTargetHudStatus hudStatus() const override {
        RangeTargetHudStatus st;
        st.kind = RangeTargetKind::CombatMech;
        st.displayName = "Combat Mech (Mk-IV)";
        st.stateTag = isObliterated() ? "WRECKED"
            : (dead_ ? (isRagdollActive() ? "DESTROYED/TOPPL" : "DESTROYED")
                : (isRagdollActive() ? "TOPPLED" : (poseCtrl_.speedMultiplier() < 0.9f ? "LIMPING" : "OPERATIONAL")));
        st.woundOrShardCount = debris_.armorHoleCount() + debris_.detachedPartCount();
        st.locomotionMilli = static_cast<int32_t>(std::round(poseCtrl_.speedMultiplier() * 1000.0f));
        st.supportActive = (anatomy_.zones.contains(5) && anatomy_.zones.at(5).isAlive() ? 1 : 0) +
                           (anatomy_.zones.contains(6) && anatomy_.zones.at(6).isAlive() ? 1 : 0);
        st.supportTotal = 2;
        st.isRagdoll = isRagdollActive();
        st.isDead = dead_;
        return st;
    }

    render::float3 animatedZoneCenterWorld(int64_t zoneId) const override {
        return hitboxSync_.zoneCenterWorld(zoneId, bodyFrameMatrix(), {0.0f, 1.8f, 0.0f});
    }

    void resetTarget(uint64_t seed, gfx::Device* device) override {
        (void)device;
        if (auto st = lib::mechanics::makeAnatomyBodyState(profile_, seed)) anatomy_ = *st;
        worldPos_ = homePos_;
        dead_ = false;
        reactorFlare_ = 0.0f;
        patrolPhase_ = static_cast<float>(seed % 37u) * 0.19f;
        armorBrokenZones_.clear();
        debris_.clearOverlays();
        debris_.clearDetached(nullptr, nullptr);
        poseCtrl_.reset();
        if (rigBundle_.model) {
            materials_ = rigBundle_.model->materials;
            render::bindPose(*rigBundle_.model, pose_);
            render::worldMatrices(*rigBundle_.model, pose_, liveNodeWorld_);
            hitboxSync_.syncFromLivePose(render::mat4::identity(), liveNodeWorld_);
            rebuildNodeMask();
        }
    }

    void clearDetachedVisuals(SchismPhysicsWorld* physWorld,
                              SchismGpuRetirementManager* retireMgr,
                              gfx::Device* device = nullptr,
                              render::Renderer3D* renderer = nullptr) {
        debris_.clearDetached(physWorld, retireMgr, device, renderer);
    }

    MechOutcomeSummary applyAnatomyOutcome(const lib::mechanics::AnatomyStepResult& result,
                                           gfx::Device& device,
                                           const SchismMaterialBank& bank,
                                           SchismPhysicsWorld* physWorld,
                                           SchismGpuRetirementManager* retireMgr,
                                           const SofArenaLevel& level,
                                           ProjectedSplatterBuffer& splatters,
                                           Random& rng) {
        MechOutcomeSummary out;
        const render::mat4 bodyW = bodyFrameMatrix();
        out.mainImpactWorld = bodyW.transformPoint({0.0f, 1.8f, 0.0f});
        if (result.fatal || anatomy_.dead) {
            if (!dead_) out.becameFatal = true;
            dead_ = true;
        }
        if (!result.fractures.empty()) out.anyFracture = true;

        processDetachedPartsAndOil(result, bodyW, physWorld, level, splatters, rng, out);
        checkBrokenArmorPlates(device, bank, physWorld, retireMgr, rng, out);
        recordStumpsAndSurfaceHoles(result, bodyW, level, splatters, rng, out);
        updateReactorFlareMaterial();
        rebuildNodeMask();
        return out;
    }

    RangePlaneSliceResult applyPlaneSlice(const SlicerPlaneQuery& query, gfx::Device&, Random&) override {
        RangePlaneSliceResult res;
        if (isObliterated()) return res;
        const auto hits = hitboxSync_.resolveRayHits(
            anatomy_, inverseBodyFrameMatrix(),
            query.origin, query.origin + query.aimDir * query.maxRangeMeters,
            lib::mechanics::AnatomyDamageType::Slash, 2400, 1u, 100, 1600);
        if (!hits || hits->empty()) return res;
        res.hit = true;
        res.sliced = true;
        res.impactWorld = worldPointFromBodyLocal({
            static_cast<float>(hits->front().localPoint.x.toDouble()),
            static_cast<float>(hits->front().localPoint.y.toDouble()),
            static_cast<float>(hits->front().localPoint.z.toDouble())
        });
        res.summary = "Plasma slice cut Combat Mech zone";
        return res;
    }

    template <typename SlideFn>
    void update(float dt, const render::float3& playerPos, EnemyBehaviorMode behavior,
                SchismPhysicsWorld* physWorld, SlideFn&& slideOnYard) {
        if (!rigBundle_.model) return;
        const float moveRatio = stepMovement(dt, playerPos, behavior, std::forward<SlideFn>(slideOnYard));
        render::bindPose(*rigBundle_.model, pose_);
        poseCtrl_.evaluatePose(dt, *rigBundle_.model, bodyFrameMatrix(), moveRatio, pose_);
        render::worldMatrices(*rigBundle_.model, pose_, liveNodeWorld_);
        hitboxSync_.syncFromLivePose(render::mat4::identity(), liveNodeWorld_);
        debris_.syncPhysics(physWorld);
    }

    void draw(render::Renderer3D& renderer, const OrganicGoreMeshSet& overlays) const {
        if (!rigBundle_.model || isObliterated()) return;
        const render::mat4 bodyW = bodyFrameMatrix();
        render::ModelDraw md;
        md.model = rigBundle_.model.get();
        md.world = bodyW;
        md.nodeWorld = &liveNodeWorld_;
        md.nodeMask = &liveNodeMask_;
        md.materials = (reactorFlare_ > 0.01f) ? &materials_ : nullptr;
        renderer.drawModel(md);
        debris_.drawOverlaysAndDebris(renderer, *rigBundle_.model, anatomy_, bodyW, liveNodeWorld_, overlays);
    }

    void drawHitboxes(render::Renderer3D& renderer) const override {
        if (!isObliterated()) hitboxSync_.drawDebugHitboxes(renderer, anatomy_, bodyFrameMatrix());
    }

    void shutdownGpu(gfx::Device& device) override {
        poseCtrl_.ragdoll().deactivate();
        debris_.shutdownGpu(device);
        rigBundle_.releaseGpu(device);
    }

private:
    void steerYaw(float dx, float dz, float rate, float dt) noexcept {
        float diff = std::atan2(dx, dz) - yawRad_;
        while (diff > kPi) diff -= kTwoPi;
        while (diff < -kPi) diff += kTwoPi;
        yawRad_ += diff * std::min(1.0f, dt * rate);
    }

    template <typename SlideFn>
    float stepMovement(float dt, const render::float3& playerPos, EnemyBehaviorMode behavior, SlideFn&& slideOnYard) {
        if (dead_ || poseCtrl_.isToppling()) return 0.0f;
        const float speed = kBaseMoveSpeed * poseCtrl_.speedMultiplier();
        if (behavior == EnemyBehaviorMode::StandTarget) {
            const render::float3 toP = playerPos - worldPos_;
            if (std::hypot(toP.x, toP.z) > 0.1f) steerYaw(toP.x, toP.z, 2.8f, dt);
            return 0.0f;
        }
        if (behavior == EnemyBehaviorMode::PatrolYard && speed > 0.1f) {
            patrolPhase_ += dt * 0.42f * poseCtrl_.speedMultiplier();
            const render::float3 d{homePos_.x + std::sin(patrolPhase_) * 2.2f - worldPos_.x, 0.0f,
                                   homePos_.z + std::cos(patrolPhase_ * 0.7f) * 1.4f - worldPos_.z};
            const float dist = std::hypot(d.x, d.z);
            if (dist > 0.12f) {
                steerYaw(d.x, d.z, 2.5f, dt);
                worldPos_ = slideOnYard({worldPos_.x + (d.x / dist) * speed * dt, 0.0f,
                                         worldPos_.z + (d.z / dist) * speed * dt}, kCollisionRadius);
                return 1.0f;
            }
        } else if (behavior == EnemyBehaviorMode::AdvanceToPlayer && speed > 0.1f) {
            const render::float3 toP = playerPos - worldPos_;
            const float dist = std::hypot(toP.x, toP.z);
            if (dist > 0.1f) steerYaw(toP.x, toP.z, 3.0f, dt);
            if (dist > 3.2f) {
                worldPos_ = slideOnYard({worldPos_.x + (toP.x / dist) * speed * dt, 0.0f,
                                         worldPos_.z + (toP.z / dist) * speed * dt}, kCollisionRadius);
                return 1.0f;
            }
        }
        return 0.0f;
    }

    void processDetachedPartsAndOil(const lib::mechanics::AnatomyStepResult& result,
                                    const render::mat4& bodyW,
                                    SchismPhysicsWorld* physWorld,
                                    const SofArenaLevel& level,
                                    ProjectedSplatterBuffer& splatters,
                                    Random& rng,
                                    MechOutcomeSummary& out) {
        std::vector<MechDetachedPartBody> newlyDetached;
        if (rigBundle_.model) {
            poseCtrl_.applyAnatomyOutcome(
                profile_, anatomy_, result, physWorld, *rigBundle_.model, bodyW, bodyW, liveNodeWorld_, &newlyDetached);
        }
        for (const auto& nb : newlyDetached) debris_.registerDetachedPart(rigBundle_, liveNodeWorld_, nb);
        for (const auto& frag : result.severedFragments) {
            if (frag.isGib) out.anyGib = true; else out.anyCleanSever = true;
            out.mainImpactWorld = bodyW.transformPoint({
                static_cast<float>(frag.localOrigin.x.toDouble()),
                static_cast<float>(frag.localOrigin.y.toDouble()),
                static_cast<float>(frag.localOrigin.z.toDouble())
            });
            splatters.projectExitSplatter(level, out.mainImpactWorld, {0.0f, -1.0f, 0.0f},
                                          TargetVisualStyle::MechOilSparks, rng, 2, 0u);
        }
    }

    void checkBrokenArmorPlates(gfx::Device& device, const SchismMaterialBank& bank,
                                SchismPhysicsWorld* physWorld, SchismGpuRetirementManager* retireMgr,
                                Random& rng, MechOutcomeSummary& out) {
        for (const auto& [zid, zdef] : profile_.zones) {
            if (armorBrokenZones_.contains(zid)) continue;
            const auto stIt = anatomy_.zones.find(zid);
            if (stIt == anatomy_.zones.end() || zdef.layers.empty() || stIt->second.layerIntegrity.empty()) continue;
            if (zdef.layers[0].kind == lib::mechanics::AnatomyLayerKind::Armor && stIt->second.layerIntegrity[0] <= 0) {
                armorBrokenZones_.insert(zid);
                out.anyArmorBroken = true;
                debris_.spawnArmorPlateShatter(zid, animatedZoneCenterWorld(zid), yawRad_,
                                               device, bank, physWorld, retireMgr, rng);
            }
        }
    }

    void recordStumpsAndSurfaceHoles(const lib::mechanics::AnatomyStepResult& result,
                                     const render::mat4& bodyW, const SofArenaLevel& level,
                                     ProjectedSplatterBuffer& splatters, Random& rng, MechOutcomeSummary& out) {
        for (const auto& st : result.stumpCaps) {
            const int anchor = rigBundle_.zoneAnchorNode.contains(st.parentZoneId) ? rigBundle_.zoneAnchorNode.at(st.parentZoneId) : -1;
            debris_.addStump(st.parentZoneId, anchor,
                {static_cast<float>(st.localPoint.x.toDouble()),
                 static_cast<float>(st.localPoint.y.toDouble()),
                 static_cast<float>(st.localPoint.z.toDouble())},
                st.detachedZoneId >= 5 ? 0.16f : 0.13f);
        }
        bool sawAny = false, allArmor = true;
        for (const auto& cue : result.surfaceCues) {
            sawAny = true;
            const render::float3 hitL{static_cast<float>(cue.localPoint.x.toDouble()),
                                      static_cast<float>(cue.localPoint.y.toDouble()),
                                      static_cast<float>(cue.localPoint.z.toDouble())};
            const render::float3 nrmL = render::normalize({static_cast<float>(cue.normal.x.toDouble()),
                                                           static_cast<float>(cue.normal.y.toDouble()),
                                                           static_cast<float>(cue.normal.z.toDouble())});
            out.mainImpactWorld = bodyW.transformPoint(hitL);
            if (cue.exposedKind != lib::mechanics::AnatomyLayerKind::Armor) {
                allArmor = false;
                splatters.projectExitSplatter(level, out.mainImpactWorld, bodyW.transformDir(nrmL * -1.0f),
                                              TargetVisualStyle::MechOilSparks, rng, 1, 0u);
            }
            const int anchor = rigBundle_.zoneAnchorNode.contains(cue.zoneId) ? rigBundle_.zoneAnchorNode.at(cue.zoneId) : -1;
            debris_.addArmorHole(cue.zoneId, anchor, liveNodeWorld_, hitL, nrmL);
        }
        out.hitArmorOnly = sawAny && allArmor && !out.anyFracture && !out.anyCleanSever &&
                           !out.anyGib && !out.anyArmorBroken;
    }

    void updateReactorFlareMaterial() {
        const auto rIt = anatomy_.zones.find(2);
        if (rIt == anatomy_.zones.end() || rigBundle_.reactorMaterialIndex < 0 ||
            static_cast<std::size_t>(rigBundle_.reactorMaterialIndex) >= materials_.size()) return;
        int32_t cur = 0;
        for (int32_t v : rIt->second.layerIntegrity) cur += v;
        reactorFlare_ = 1.0f - std::clamp(static_cast<float>(cur) / 1900.0f, 0.0f, 1.0f);
        auto& mat = materials_[static_cast<std::size_t>(rigBundle_.reactorMaterialIndex)];
        mat.emissive = {0.08f + reactorFlare_ * 0.92f, 0.78f - reactorFlare_ * 0.42f, 1.00f - reactorFlare_ * 0.90f};
        mat.emissiveStrength = 2.6f + reactorFlare_ * 4.2f;
    }

    void rebuildNodeMask() {
        if (!rigBundle_.model) return;
        liveNodeMask_.assign(rigBundle_.model->nodes.size(), 1u);
        auto hideList = [&](const std::map<int64_t, std::vector<int>>& map, int64_t zid) {
            if (const auto it = map.find(zid); it != map.end()) {
                for (int ni : it->second) {
                    if (ni >= 0 && static_cast<std::size_t>(ni) < liveNodeMask_.size()) {
                        liveNodeMask_[static_cast<std::size_t>(ni)] = 0u;
                    }
                }
            }
        };
        for (const auto& [zid, zs] : anatomy_.zones) {
            if (!zs.isAlive()) hideList(rigBundle_.zoneRenderNodes, zid);
            else if (armorBrokenZones_.contains(zid)) hideList(rigBundle_.zoneArmorNodes, zid);
        }
    }

    uint64_t id_ = 0;
    lib::mechanics::AnatomyProfileDef profile_;
    lib::mechanics::AnatomyBodyState anatomy_;
    MechRigBundle rigBundle_;
    std::vector<render::Material> materials_;
    render::Pose pose_;
    std::vector<render::mat4> liveNodeWorld_;
    std::vector<uint8_t> liveNodeMask_;
    MechPoseController poseCtrl_;
    ActorHitboxSync hitboxSync_;
    MechArmorFractureHelper debris_;

    render::float3 homePos_{};
    render::float3 worldPos_{};
    float yawRad_ = 0.0f;
    float patrolPhase_ = 0.0f;
    float reactorFlare_ = 0.0f;
    bool dead_ = false;
    std::set<int64_t> armorBrokenZones_;
};

} // namespace aiverse::demo::anatomy_fps
