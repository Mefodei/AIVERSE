#pragma once
// Thin IRangeTarget coordinator for VIVID 3D Humanoid operatives:
// composes VividEnemyAiLocomotion, VividEnemyOutcomeHandler, VividWoundDeformer,
// ArticulatedRagdoll, ActorHitboxSync, and skinned/procedural rendering cleanly.

#include "IRangeTarget.h"
#include "VividEnemyAiLocomotion.h"
#include "VividEnemyOutcomeHandler.h"
#include "engine/character/vivid/HumanPreviewAnimation.h"
#include "engine/render/Renderer3D.h"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace aiverse::demo::anatomy_fps {

class VividEnemyActor final : public IRangeTarget {
public:
    using OutcomeSummary = VividEnemyOutcomeSummary;

    bool init(gfx::Device& device,
              const lib::mechanics::AnatomyProfileDef& profile,
              int archetypeIndex,
              render::float3 startPos,
              float startYawRad,
              uint64_t seed,
              std::vector<std::shared_ptr<VividModelBundle>>& bundleRegistry,
              std::map<std::string, std::shared_ptr<VividModelBundle>>& bundleCache,
              const std::string& vividActorsDir = {},
              const std::string& customActorFile = {},
              const VividMocapLibrary* mocapLib = nullptr,
              uint64_t id = 0) {
        id_ = id;
        profile_ = profile;
        const auto& specs = vividEnemyArchetypes();
        archetypeIndex_ = std::clamp(archetypeIndex, 0, static_cast<int>(specs.size()) - 1);
        const auto& spec = specs[static_cast<std::size_t>(archetypeIndex_)];

        kin_.deathHeadRollSign = ((seed & 1u) == 0u) ? 1.0f : -1.0f;
        bundle_ = loadOrCreateBundle(device, spec, vividActorsDir, customActorFile, mocapLib, bundleRegistry, bundleCache);
        if (!bundle_ || !bundle_->asset.head) return false;

        initClipsAndRig(*bundle_->asset.head, static_cast<uint32_t>(101u + (seed % 2048u) * 7u));
        kin_.homePos = startPos;
        kin_.worldPos = startPos;
        kin_.yawRad = startYawRad;
        resetAnatomy(profile_, seed, &device);
        return true;
    }

    RangeTargetKind targetKind() const noexcept override { return RangeTargetKind::HumanoidVivid; }
    uint64_t targetId() const noexcept override { return id_; }

    void shutdownGpu(gfx::Device& device) override {
        ragdoll_.deactivate();
        woundDeformer_.shutdown(device);
    }

    void resetTarget(uint64_t seed, gfx::Device* device) override {
        resetAnatomy(profile_, seed, device);
    }

    void resetAnatomy(const lib::mechanics::AnatomyProfileDef& profile,
                      uint64_t seed,
                      gfx::Device* device = nullptr) {
        profile_ = profile;
        if (auto st = lib::mechanics::makeAnatomyBodyState(profile_, seed)) anatomy_ = *st;
        if (bundle_ && bundle_->asset.head) {
            VividEnemyAiLocomotion::buildNodeZoneMapping(
                *bundle_->asset.head, profile_, zoneToNodes_, zoneToName_, zoneToAnchorNode_);
            hitboxSync_.updateBaseProfile(profile_, *bundle_->asset.head, zoneToAnchorNode_);
        }
        ragdoll_.deactivate();
        woundDeformer_.reset(device, bundle_);
        stumps_.clear();
        stanceLock_.reset();
        kin_.resetCombatState(seed);
        kin_.hadChestArmor = hasIntactChestArmor(profile_);
        std::fill(nodeMaterials_.begin(), nodeMaterials_.end(), -1);
        hasNodeMaterialOverrides_ = false;
        evaluateLivePose(0.0f);
    }

    void refreshProfileConfig(const lib::mechanics::AnatomyProfileDef& profile) {
        profile_ = profile;
        if (bundle_ && bundle_->asset.head) {
            hitboxSync_.updateBaseProfile(profile_, *bundle_->asset.head, zoneToAnchorNode_);
            hitboxSync_.syncFromLivePose(modelToBodyMatrix(), nodeWorld_);
        }
    }

    bool hasIntactChestArmor(const lib::mechanics::AnatomyProfileDef& profile) const noexcept {
        const auto defIt = profile.zones.find(3);
        const auto stIt = anatomy_.zones.find(3);
        if (defIt == profile.zones.end() || stIt == anatomy_.zones.end() || !stIt->second.isAlive()) return false;
        for (std::size_t i = 0; i < defIt->second.layers.size() && i < stIt->second.layerIntegrity.size(); ++i) {
            if (defIt->second.layers[i].kind == lib::mechanics::AnatomyLayerKind::Armor &&
                stIt->second.layerIntegrity[i] > 0) return true;
        }
        return false;
    }

    render::mat4 bodyFrameMatrix() const noexcept override {
        return render::mat4::translate(kin_.worldPos) * render::mat4::rotateY(kin_.yawRad);
    }
    render::mat4 inverseBodyFrameMatrix() const noexcept override {
        return render::mat4::rotateY(-kin_.yawRad) *
               render::mat4::translate({-kin_.worldPos.x, -kin_.worldPos.y, -kin_.worldPos.z});
    }
    render::mat4 modelToBodyMatrix() const noexcept {
        return render::mat4::translate({0.0f, bundle_->modelFloorOffsetY, 0.0f}) *
               render::mat4::scale({bundle_->modelScale, bundle_->modelScale, bundle_->modelScale});
    }
    render::mat4 modelWorldMatrix() const noexcept { return bodyFrameMatrix() * modelToBodyMatrix(); }

    const lib::mechanics::AnatomyProfileDef* anatomyProfile() const noexcept override { return &profile_; }
    const lib::mechanics::AnatomyProfileDef* cachedPosedProfile() const noexcept override { return &hitboxSync_.posedProfile(); }
    lib::mechanics::AnatomyBodyState* anatomyState() noexcept override { return &anatomy_; }
    const lib::mechanics::AnatomyBodyState* anatomyState() const noexcept override { return &anatomy_; }
    const ActorHitboxSync& hitboxSync() const noexcept { return hitboxSync_; }

    render::float3 animatedZoneCenterWorld(int64_t zoneId) const override {
        return hitboxSync_.zoneCenterWorld(zoneId, bodyFrameMatrix(), {0.0f, 1.2f, 0.0f});
    }
    render::float3 animatedZoneCenterWorld(const lib::mechanics::AnatomyProfileDef&, int64_t zoneId) const {
        return animatedZoneCenterWorld(zoneId);
    }

    RangeTargetHudStatus hudStatus() const override {
        RangeTargetHudStatus st;
        st.kind = RangeTargetKind::HumanoidVivid;
        st.displayName = archetypeName();
        st.stateTag = isObliterated() ? "OBLITERATED"
            : (kin_.dead ? (isRagdollActive() ? "DEAD/RAGDOLL" : "DEAD")
                : (isRagdollActive() ? "RAGDOLL"
                    : (isFallen() ? "DOWNED" : (kin_.crawling ? "CRAWL" : "ALIVE"))));
        st.woundOrShardCount = woundDeformer_.patchCount();
        st.locomotionMilli = kin_.lastLocomotionMilli;
        st.supportActive = (VividEnemyAiLocomotion::isLegLost(anatomy_, 11, 12) ? 0 : 1) +
                           (VividEnemyAiLocomotion::isLegLost(anatomy_, 13, 14) ? 0 : 1);
        st.supportTotal = 2;
        st.gripLMilli = kin_.lastGripLMilli;
        st.gripRMilli = kin_.lastGripRMilli;
        st.isSkinned = isSkinnedActor();
        st.hasMocap = hasMocapWalk();
        st.isRagdoll = isRagdollActive();
        st.isDead = kin_.dead;
        return st;
    }

    OutcomeSummary applyAnatomyOutcome(const lib::mechanics::AnatomyProfileDef& profile,
                                       const lib::mechanics::AnatomyStepResult& result,
                                       const DemoGoreSettings& goreSettings,
                                       SchismPhysicsWorld* physWorld,
                                       const SofArenaLevel& level,
                                       ProjectedSplatterBuffer& splatters,
                                       std::vector<SeveredLimbPiece>& pieces,
                                       std::vector<BloodParticle>& particles,
                                       std::vector<BloodPool>& bloodPools,
                                       Random& visualRng,
                                       std::size_t maxPiecesBudget = 280) {
        const render::mat4 bodyW = bodyFrameMatrix();
        const render::mat4 modelW = modelWorldMatrix();
        const render::mat4 bodyToModel = modelToBodyMatrix().inverse();
        VividEnemyOutcomeContext ctx{
            profile, anatomy_, bundle_, ragdollSpecs_, zoneToNodes_, zoneToName_, zoneToAnchorNode_,
            pose_, nodeWorld_, facePose_, nodeMaterials_, bodyW, modelW, bodyToModel,
            goreSettings, physWorld, level, stanceLock_, ragdoll_, woundDeformer_,
            kin_, stumps_, splatters, pieces, particles, bloodPools, visualRng, maxPiecesBudget
        };
        const OutcomeSummary summary = VividEnemyOutcomeHandler::apply(result, ctx, hasIntactChestArmor(profile));
        updateDamageMaterials(profile);
        return summary;
    }

    template <typename SlideFn>
    void update(float dt,
                const render::float3& playerPos,
                EnemyBehaviorMode behavior,
                EnemyReactionMode reactionMode,
                SchismPhysicsWorld* physWorld,
                SlideFn&& slideOnYard,
                std::vector<BloodPool>& bloodPools,
                Random& visualRng) {
        kin_.animTime += dt;
        kin_.staggerTimer = std::max(0.0f, kin_.staggerTimer - dt);
        kin_.painTimer = std::max(0.0f, kin_.painTimer - dt);

        VividEnemyAiLocomotion::stepCollapseState(
            dt, reactionMode, physWorld, bundle_.get(), ragdollSpecs_, anatomy_,
            bodyFrameMatrix(), modelWorldMatrix(), facePose_, ragdoll_, kin_, bloodPools, visualRng);
        VividEnemyAiLocomotion::stepStandingMovement(
            dt, playerPos, behavior, bundle_.get(), kin_, std::forward<SlideFn>(slideOnYard));

        kin_.locoBlend += (kin_.movingRatio - kin_.locoBlend) * std::min(1.0f, dt * 7.5f);
        if (kin_.locoBlend < 0.01f) {
            kin_.locoBlend = 0.0f;
            stanceLock_.reset();
        }
        if (!kin_.dead && (kin_.fallState == EnemyFallState::Downed || kin_.fallState == EnemyFallState::RagdollActive)) {
            kin_.bleedDripTimer += dt;
            if (kin_.bleedDripTimer >= vivid_ai::kBleedDripIntervalSec) {
                kin_.bleedDripTimer = 0.0f;
                const render::float3 pW = ragdoll_.active()
                    ? ragdoll_.rootWorldPos(kin_.worldPos)
                    : worldPointFromBodyLocal({0.0f, 0.2f, 0.0f});
                VividGoreSpawner::spawnBloodPool(bloodPools, {pW.x, 0.018f, pW.z}, 0.30f, visualRng);
            }
        }
        evaluateLivePose(dt);
    }

    void draw(gfx::Device& device,
              render::Renderer3D& renderer,
              const lib::mechanics::AnatomyProfileDef& profile,
              const EnemyOverlayMeshes& overlays) {
        woundDeformer_.tickRetirement(device);
        if (!bundle_ || !bundle_->asset.head || isObliterated()) return;
        const render::mat4 worldTransform = modelWorldMatrix();
        if (bundle_->isSkinnedActor) drawSkinnedBody(device, renderer, worldTransform);
        else drawProceduralBody(renderer, worldTransform);
        woundDeformer_.drawWoundPatches(renderer, *bundle_, anatomy_, facePose_, worldTransform, overlays);
        drawWoundOverlays(renderer, profile, overlays, worldTransform);
    }

    void drawHitboxes(render::Renderer3D& renderer) const override {
        if (!isObliterated()) hitboxSync_.drawDebugHitboxes(renderer, anatomy_, bodyFrameMatrix());
    }
    void drawHitboxes(render::Renderer3D& renderer, const lib::mechanics::AnatomyProfileDef&) const {
        drawHitboxes(renderer);
    }

    bool isDead() const noexcept override { return kin_.dead; }
    bool isRagdollActive() const noexcept override { return ragdoll_.active(); }
    std::size_t woundPatchCount() const noexcept { return woundDeformer_.patchCount(); }
    bool isObliterated() const noexcept override {
        if (anatomy_.zones.empty()) return false;
        for (const auto& [zid, zs] : anatomy_.zones) {
            (void)zid;
            if (zs.isAlive()) return false;
        }
        return true;
    }
    bool isCrawling() const noexcept { return kin_.crawling; }
    bool isFallen() const noexcept { return kin_.fallState != EnemyFallState::Standing; }
    bool isDisarmed() const noexcept { return kin_.disarmed; }
    int32_t locomotionMilli() const noexcept { return kin_.lastLocomotionMilli; }
    int32_t gripLMilli() const noexcept { return kin_.lastGripLMilli; }
    int32_t gripRMilli() const noexcept { return kin_.lastGripRMilli; }
    render::float3 worldPos() const noexcept override {
        return ragdoll_.active() ? ragdoll_.rootWorldPos(kin_.worldPos) : kin_.worldPos;
    }
    bool isSkinnedActor() const noexcept { return bundle_ && bundle_->isSkinnedActor; }
    bool hasMocapWalk() const noexcept { return bundle_ && bundle_->hasMocapWalk; }
    const VividModelBundle* modelBundle() const noexcept { return bundle_.get(); }
    const char* sourceLabel() const noexcept { return bundle_ ? bundle_->sourceLabel.c_str() : "none"; }
    const char* archetypeName() const noexcept {
        const auto& specs = vividEnemyArchetypes();
        const int idx = std::clamp(archetypeIndex_, 0, static_cast<int>(specs.size()) - 1);
        return specs[static_cast<std::size_t>(idx)].label;
    }

private:
    std::shared_ptr<VividModelBundle> loadOrCreateBundle(
        gfx::Device& device,
        const VividArchetypeSpec& spec,
        const std::string& vividActorsDir,
        const std::string& customActorFile,
        const VividMocapLibrary* mocapLib,
        std::vector<std::shared_ptr<VividModelBundle>>& bundleRegistry,
        std::map<std::string, std::shared_ptr<VividModelBundle>>& bundleCache) const {
        std::string actorPath;
        bool isVividActorsLib = false;
        if (!customActorFile.empty()) {
            actorPath = customActorFile;
        } else if (!vividActorsDir.empty() && spec.actorRelPath && spec.actorRelPath[0] != '\0') {
            actorPath = (std::filesystem::path(vividActorsDir) / spec.actorRelPath).string();
            isVividActorsLib = true;
        }
        if (!actorPath.empty()) {
            const std::string key = actorPath + "#" + std::to_string(archetypeIndex_);
            if (auto it = bundleCache.find(key); it != bundleCache.end()) return it->second;
            if (auto b = loadRealVividActorBundle(device, actorPath, spec, isVividActorsLib, mocapLib, archetypeIndex_)) {
                bundleCache[key] = b;
                bundleRegistry.push_back(b);
                return b;
            }
        }
        const std::string procKey = "procedural#" + std::to_string(archetypeIndex_);
        if (auto it = bundleCache.find(procKey); it != bundleCache.end()) return it->second;
        auto b = buildProceduralVividBundle(device, spec, mocapLib, archetypeIndex_);
        if (b) {
            bundleCache[procKey] = b;
            bundleRegistry.push_back(b);
        }
        return b;
    }

    void initClipsAndRig(const render::Model& model, uint32_t faceSeed) {
        render::WalkCycleSettings walkCfg;
        walkCfg.duration = 1.12f;
        try { walkClip_ = vivid::humanWalkPreviewClip(model, walkCfg); } catch (const std::exception&) { walkClip_ = {}; }
        try { idleClip_ = vivid::humanPreviewClip(model, 0, true); } catch (const std::exception&) { idleClip_ = {}; }
        render::bindPose(model, pose_);
        rig_.bindFromModel(model);
        ragdollSpecs_ = ArticulatedRagdoll::buildHumanoidSpecs(rig_);
        nodeMaterials_.assign(model.nodes.size(), -1);
        hasNodeMaterialOverrides_ = false;
        liveNodeMask_.assign(model.nodes.size(), 1u);
        VividEnemyAiLocomotion::buildNodeZoneMapping(model, profile_, zoneToNodes_, zoneToName_, zoneToAnchorNode_);
        hitboxSync_.bind(profile_, model, zoneToAnchorNode_);
        idleFaceCfg_.seed = faceSeed;
        idleFaceCfg_.saccades = true;
        idleFaceCfg_.expressions = true;
        idleFaceCfg_.microMotion = 0.85f;
        idleFaceCfg_.lidRest = 0.14f;
        idleFaceCfg_.subtle = true;
    }

    void evaluateLivePose(float dt) {
        if (!bundle_) return;
        VividEnemyAiLocomotion::evaluateLivePose(
            dt, *bundle_, idleClip_, walkClip_, rig_, anatomy_, kin_,
            modelToBodyMatrix(), modelWorldMatrix(), idleFaceCfg_,
            stanceLock_, ragdoll_, hitboxSync_, face_, pose_, nodeWorld_, facePose_);
    }

    void updateDamageMaterials(const lib::mechanics::AnatomyProfileDef& profile) {
        if (bundle_->isSkinnedActor) {
            std::fill(nodeMaterials_.begin(), nodeMaterials_.end(), -1);
            hasNodeMaterialOverrides_ = false;
            return;
        }
        bool anyOverride = false;
        for (const auto& [zoneId, zs] : anatomy_.zones) {
            const auto nodesIt = zoneToNodes_.find(zoneId);
            if (nodesIt == zoneToNodes_.end()) continue;
            const auto defIt = profile.zones.find(zoneId);
            const bool armorFirst = defIt != profile.zones.end() && !defIt->second.layers.empty() &&
                                    defIt->second.layers[0].kind == lib::mechanics::AnatomyLayerKind::Armor;
            int matIdx = -1;
            if (zs.fractured) matIdx = bundle_->boneMaterialIndex;
            else if (zs.exposedLayerIndex >= (armorFirst ? 2u : 1u)) matIdx = bundle_->fleshMaterialIndex;
            if (matIdx >= 0) anyOverride = true;
            for (int ni : nodesIt->second) {
                if (ni >= 0 && static_cast<std::size_t>(ni) < nodeMaterials_.size()) {
                    nodeMaterials_[static_cast<std::size_t>(ni)] = matIdx;
                }
            }
        }
        hasNodeMaterialOverrides_ = anyOverride;
    }

    void drawSkinnedBody(gfx::Device& device, render::Renderer3D& renderer, const render::mat4& worldTransform) {
        liveNodeMask_.assign(facePose_.size(), 1u);
        for (std::size_t i = 0; i < bundle_->subChunkNodeFlags.size() && i < liveNodeMask_.size(); ++i) {
            if (bundle_->subChunkNodeFlags[i]) liveNodeMask_[i] = 0u;
        }
        for (const auto& [zoneId, zs] : anatomy_.zones) {
            if (zs.isAlive()) continue;
            if (const auto rIt = bundle_->zoneRenderNodes.find(zoneId); rIt != bundle_->zoneRenderNodes.end()) {
                for (int ni : rIt->second) {
                    if (ni >= 0 && static_cast<std::size_t>(ni) < liveNodeMask_.size()) {
                        liveNodeMask_[static_cast<std::size_t>(ni)] = 0u;
                    }
                }
            }
        }
        render::ModelDraw bodyDraw;
        bodyDraw.model = bundle_->asset.head.get();
        bodyDraw.world = worldTransform;
        bodyDraw.nodeWorld = &facePose_;
        bodyDraw.pose = &pose_;
        bodyDraw.materials = &bundle_->materials;
        bodyDraw.nodeMaterial = hasNodeMaterialOverrides_ ? &nodeMaterials_ : nullptr;
        bodyDraw.nodeMask = &liveNodeMask_;
        woundDeformer_.attachToModelDraw(device, *bundle_->asset.head, bodyDraw);
        renderer.drawModel(bodyDraw);
    }

    void drawProceduralBody(render::Renderer3D& renderer, const render::mat4& worldTransform) {
        drawNodeWorld_ = facePose_;
        bool headDetached = false;
        for (const auto& [zoneId, zs] : anatomy_.zones) {
            if (zs.isAlive()) continue;
            if (const auto zIt = zoneToName_.find(zoneId); zIt != zoneToName_.end() && zIt->second == "head") {
                headDetached = true;
            }
            if (const auto nIt = zoneToNodes_.find(zoneId); nIt != zoneToNodes_.end()) {
                for (int ni : nIt->second) {
                    if (ni >= 0 && static_cast<std::size_t>(ni) < drawNodeWorld_.size()) {
                        drawNodeWorld_[static_cast<std::size_t>(ni)] = render::mat4::scale({0.0f, 0.0f, 0.0f});
                    }
                }
            }
        }
        render::ModelDraw bodyDraw;
        bodyDraw.model = bundle_->asset.head.get();
        bodyDraw.world = worldTransform;
        bodyDraw.nodeWorld = &drawNodeWorld_;
        bodyDraw.materials = &bundle_->materials;
        bodyDraw.nodeMaterial = hasNodeMaterialOverrides_ ? &nodeMaterials_ : nullptr;
        renderer.drawModel(bodyDraw);

        if (bundle_->asset.hair && !headDetached && bundle_->headNodeIndex >= 0 &&
            static_cast<std::size_t>(bundle_->headNodeIndex) < facePose_.size()) {
            render::ModelDraw hairDraw;
            hairDraw.model = bundle_->asset.hair.get();
            hairDraw.world = worldTransform * vivid::humanRigidMatrix(facePose_[static_cast<std::size_t>(bundle_->headNodeIndex)]);
            renderer.drawModel(hairDraw);
        }
    }

    void drawWoundOverlays(render::Renderer3D& renderer,
                           const lib::mechanics::AnatomyProfileDef& profile,
                           const EnemyOverlayMeshes& overlays,
                           const render::mat4& worldTransform) const {
        using namespace render;
        const mat4 bodyFrame = bodyFrameMatrix();
        if (overlays.armorVest && hasIntactChestArmor(profile)) {
            mat4 vestWorld = bodyFrame * mat4::translate({0.0f, 1.33f, 0.0f});
            if (bundle_ && bundle_->asset.head && rig_.spine03 >= 0 &&
                static_cast<std::size_t>(rig_.spine03) < facePose_.size() &&
                static_cast<std::size_t>(rig_.spine03) < bundle_->asset.head->bindWorld.size()) {
                const mat4 m2b = modelToBodyMatrix();
                vestWorld = bodyFrame * m2b * facePose_[static_cast<std::size_t>(rig_.spine03)] *
                    bundle_->asset.head->bindWorld[static_cast<std::size_t>(rig_.spine03)].inverse() *
                    m2b.inverse() * mat4::translate({0.0f, 1.33f, 0.0f});
            }
            renderer.drawMesh(*overlays.armorVest, vestWorld, {1.0f, 1.0f, 1.0f, 1.0f}, 0, 0.48f, 0.0f);
        }
        if (!overlays.stumpFleshModel || !overlays.stumpBoneModel) return;
        for (const auto& stump : stumps_) {
            const auto pIt = anatomy_.zones.find(stump.parentZoneId);
            if (pIt == anatomy_.zones.end() || !pIt->second.isAlive()) continue;
            mat4 basis = mat4::translate(bodyFrame.transformPoint(stump.fallbackLocalOffset)) * mat4::rotateY(kin_.yawRad);
            if (stump.anchorNodeIdx >= 0 && static_cast<std::size_t>(stump.anchorNodeIdx) < facePose_.size()) {
                basis = vivid::humanRigidMatrix(worldTransform * facePose_[static_cast<std::size_t>(stump.anchorNodeIdx)]);
            }
            ModelDraw fleshDraw;
            fleshDraw.model = overlays.stumpFleshModel;
            fleshDraw.world = basis * mat4::scale({stump.radius, stump.radius * 0.72f, stump.radius});
            ModelDraw boneDraw;
            boneDraw.model = overlays.stumpBoneModel;
            boneDraw.world = basis * mat4::scale({stump.radius * 0.30f, stump.radius * 1.05f, stump.radius * 0.30f});
            renderer.drawModel(fleshDraw);
            renderer.drawModel(boneDraw);
        }
    }

    uint64_t id_ = 0;
    lib::mechanics::AnatomyProfileDef profile_;
    std::shared_ptr<VividModelBundle> bundle_;
    render::AnimClip walkClip_;
    render::AnimClip idleClip_;
    render::BvhWalkStanceLock stanceLock_;
    render::Pose pose_;
    std::vector<render::mat4> nodeWorld_;
    std::vector<render::mat4> facePose_;
    std::vector<render::mat4> drawNodeWorld_;
    std::vector<int> nodeMaterials_;
    bool hasNodeMaterialOverrides_ = false;
    std::vector<uint8_t> liveNodeMask_;
    VividRigHandles rig_;
    VividWoundDeformer woundDeformer_;
    std::vector<RagdollPartSpec> ragdollSpecs_;
    ArticulatedRagdoll ragdoll_;
    ActorHitboxSync hitboxSync_;
    vivid::FaceController face_{0.05f};
    vivid::HumanIdleFaceSettings idleFaceCfg_{};
    std::map<int64_t, std::vector<int>> zoneToNodes_;
    std::map<int64_t, std::string> zoneToName_;
    std::map<int64_t, int> zoneToAnchorNode_;
    lib::mechanics::AnatomyBodyState anatomy_;
    std::vector<ActiveStump> stumps_;
    int archetypeIndex_ = 0;
    VividEnemyKinematicsState kin_{};
};

} // namespace aiverse::demo::anatomy_fps
