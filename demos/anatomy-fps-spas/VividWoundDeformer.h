#pragma once
// Per-actor localized mesh wound deformer & bone-anchored PBR wound patch manager.
// Uses AIVERSE's ModelDraw::vertexOverride (immutable Storage vertex buffer) + AlphaMode::Mask
// vertex alpha cutout with canonical GPU-fenced retirement, per-zone vertex bucketing
// (VividWoundMeshBrush), and upright bone-anchored patch rendering (VividWoundOverlayRenderer).

#include "VividEnemyTypes.h"
#include "VividWoundMeshBrush.h"
#include "VividWoundOverlayRenderer.h"
#include "engine/render/AsyncResourceRetirementQueue.h"
#include "engine/render/GpuResourceRetirement.h"
#include "engine/render/ModelVertexStreamOverride.h"
#include "engine/render/Renderer3D.h"
#include <aiverselib/mechanics/anatomy/Anatomy.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace aiverse::demo::anatomy_fps {

class VividWoundDeformer final {
public:
    static constexpr std::size_t kMaxWoundPatches = 40;

    void reset(gfx::Device* device, const std::shared_ptr<VividModelBundle>& bundle) {
        retireActiveBuffer(device);
        clearCpuState();
        if (bundle && bundle->isSkinnedActor && !bundle->baseVertices.empty()) {
            deformedVertices_ = bundle->baseVertices;
            VividWoundMeshBrush::buildZoneVertexBuckets(*bundle, allWoundableVerts_, zoneWoundableVerts_);
        }
        if (device) {
            flushRetired(*device, true);
        }
    }

    void shutdown(gfx::Device& device) {
        retireActiveBuffer(&device);
        flushRetired(device, true);
        clearCpuState();
    }

    void tickRetirement(gfx::Device& device) {
        flushRetired(device, false);
    }

    void removePatchesForZone(int64_t zoneId) {
        std::erase_if(patches_, [zoneId](const ActiveWoundPatch& p) {
            return p.zoneId == zoneId;
        });
    }

    // Applies a structured library wound record (entry hole/cavity + optional exit wound)
    // onto the actor's bind-space mesh vertices and registers bone-anchored PBR wound patches.
    // Multiple hits in the same tick coalesce into one GPU upload inside attachToModelDraw().
    void applyWound(const VividModelBundle& bundle,
                    const lib::mechanics::AnatomyWoundRecord& wound,
                    int anchorNodeIdx,
                    const render::mat4& bodyToModel,
                    const std::vector<render::mat4>& nodeWorld,
                    bool enableMeshCutouts,
                    bool enableExitWounds) {
        if (!bundle.asset.head) return;
        const WoundBindContext ctx = buildWoundContext(
            bundle, wound, anchorNodeIdx, bodyToModel, nodeWorld, enableMeshCutouts);
        const std::vector<uint32_t>& scanBucket = bucketForZone(wound.zoneId);

        render::float3 entryNormalBind{};
        render::float3 entrySurfPos{};
        applyEntryWound(bundle, wound, anchorNodeIdx, ctx, scanBucket, entryNormalBind, entrySurfPos);
        if (enableExitWounds && wound.hasExit && !ctx.isArmor) {
            applyExitWound(bundle, wound, anchorNodeIdx, ctx, scanBucket, entryNormalBind, entrySurfPos);
        }
    }

    // Uploads the modified per-actor vertex stream once per frame when dirty and attaches it
    // to ModelDraw if the backend supports compute-readable vertex overrides (Vulkan / Metal).
    void attachToModelDraw(gfx::Device& device,
                           const render::Model& model,
                           render::ModelDraw& draw) {
        if (!hasDeformation_ || deformedVertices_.empty()) return;
        if (dirty_) {
            retireActiveBuffer(&device);
            gfx::BufferDesc desc{};
            desc.type = gfx::BufferType::Storage;
            desc.usage = gfx::Usage::Immutable;
            desc.size = deformedVertices_.size() * sizeof(render::ModelVertex);
            desc.data = deformedVertices_.data();
            desc.label = "anatomy_wound_vertex_override";
            activeVb_ = device.createBuffer(desc);
            activeVbBytes_ = desc.size;
            dirty_ = false;
        }
        const auto vertCount = static_cast<uint32_t>(deformedVertices_.size());
        if (activeVb_.valid() &&
            render::modelVertexOverrideGpuReady(device, model, activeVb_, vertCount)) {
            draw.vertexOverride = activeVb_;
            draw.vertexOverrideCount = vertCount;
        }
    }

    void drawWoundPatches(render::Renderer3D& renderer,
                          const VividModelBundle& bundle,
                          const lib::mechanics::AnatomyBodyState& anatomy,
                          const std::vector<render::mat4>& facePose,
                          const render::mat4& modelWorld,
                          const EnemyOverlayMeshes& overlays) const {
        VividWoundOverlayRenderer::drawAllPatches(
            renderer, patches_, bundle, anatomy, facePose, modelWorld, overlays);
    }

    std::size_t patchCount() const noexcept { return patches_.size(); }
    bool hasCutoutHoles() const noexcept { return hasCutoutHoles_; }

private:
    static constexpr float kMinModelScale = 1e-4f;
    static constexpr float kMinRadiusMeters = 0.012f;
    static constexpr float kMaxRadiusMeters = 0.085f;
    static constexpr float kMinDepthMeters = 0.003f;
    static constexpr float kMaxDepthMeters = 0.018f;
    static constexpr float kDepthMilliScale = 0.00025f;
    static constexpr int32_t kCavityRadiusMilliThreshold = 26;
    static constexpr float kExitMinSeparationMeters = 0.055f;
    static constexpr float kExitRadiusScale = 1.28f;
    static constexpr float kExitDepthScale = 0.85f;

    struct WoundBindContext final {
        render::mat4 toBind = render::mat4::identity();
        float invScale = 1.0f;
        float radiusMeters = 0.02f;
        float radiusModel = 0.02f;
        float depthModel = 0.005f;
        bool hasSkinnedVerts = false;
        bool isArmor = false;
        bool isCavity = false;
        bool carveHole = false;
    };

    template <typename FixedVec>
    static render::float3 fixedVecToFloat3(const FixedVec& v) noexcept {
        return {
            static_cast<float>(v.x.toDouble()),
            static_cast<float>(v.y.toDouble()),
            static_cast<float>(v.z.toDouble())};
    }

    void clearCpuState() {
        patches_.clear();
        deformedVertices_.clear();
        allWoundableVerts_.clear();
        for (auto& bucket : zoneWoundableVerts_) bucket.clear();
        dirty_ = false;
        hasDeformation_ = false;
        hasCutoutHoles_ = false;
    }

    const std::vector<uint32_t>& bucketForZone(int64_t zoneId) const noexcept {
        if (zoneId >= 1 && zoneId <= VividWoundMeshBrush::kMaxZoneId) {
            const auto& b = zoneWoundableVerts_[static_cast<std::size_t>(zoneId)];
            if (!b.empty()) return b;
        }
        return allWoundableVerts_;
    }

    WoundBindContext buildWoundContext(const VividModelBundle& bundle,
                                       const lib::mechanics::AnatomyWoundRecord& wound,
                                       int anchorNodeIdx,
                                       const render::mat4& bodyToModel,
                                       const std::vector<render::mat4>& nodeWorld,
                                       bool enableMeshCutouts) const noexcept {
        using namespace lib::mechanics;
        WoundBindContext ctx;
        const auto& model = *bundle.asset.head;
        ctx.hasSkinnedVerts = bundle.isSkinnedActor &&
            !deformedVertices_.empty() &&
            deformedVertices_.size() == bundle.woundableVertexMask.size();
        ctx.toBind = bodyToModel;
        if (anchorNodeIdx >= 0) {
            const auto idx = static_cast<std::size_t>(anchorNodeIdx);
            if (idx < nodeWorld.size() && idx < model.bindWorld.size()) {
                ctx.toBind = model.bindWorld[idx] * nodeWorld[idx].inverse() * bodyToModel;
            }
        }
        ctx.invScale = bundle.modelScale > kMinModelScale ? (1.0f / bundle.modelScale) : 1.0f;
        ctx.radiusMeters = std::clamp(
            static_cast<float>(wound.radiusMilli) * 0.001f, kMinRadiusMeters, kMaxRadiusMeters);
        ctx.radiusModel = ctx.radiusMeters * ctx.invScale;
        ctx.depthModel = std::clamp(
            static_cast<float>(wound.depthMilli) * kDepthMilliScale,
            kMinDepthMeters, kMaxDepthMeters) * ctx.invScale;
        ctx.isArmor = (wound.kind == AnatomyWoundKind::ArmorBreach);
        ctx.isCavity = !ctx.isArmor &&
            (wound.kind == AnatomyWoundKind::Cavity ||
             wound.kind == AnatomyWoundKind::FractureOpening ||
             wound.radiusMilli >= kCavityRadiusMilliThreshold);
        ctx.carveHole = enableMeshCutouts && ctx.isCavity;
        return ctx;
    }

    void paintSurface(const VividModelBundle& bundle,
                      const std::vector<uint32_t>& scanBucket,
                      render::float3 center,
                      render::float3 surfNrm,
                      float radiusModel,
                      float depthModel,
                      bool carveHole,
                      bool isArmor) {
        if (VividWoundMeshBrush::paintAndDeformMesh(
                bundle, scanBucket, deformedVertices_, center, surfNrm,
                radiusModel, depthModel, carveHole, isArmor, hasCutoutHoles_)) {
            dirty_ = true;
            hasDeformation_ = true;
        }
    }

    void applyEntryWound(const VividModelBundle& bundle,
                         const lib::mechanics::AnatomyWoundRecord& wound,
                         int anchorNodeIdx,
                         const WoundBindContext& ctx,
                         const std::vector<uint32_t>& scanBucket,
                         render::float3& outEntryNormalBind,
                         render::float3& outEntrySurfPos) {
        using namespace render;
        using Brush = VividWoundMeshBrush;
        const float3 entryBind = ctx.toBind.transformPoint(fixedVecToFloat3(wound.localPoint));
        float3 entryNrmBind = normalize(ctx.toBind.transformDir(fixedVecToFloat3(wound.localNormal)));
        if (length(entryNrmBind) < VividWoundOverlayRenderer::kNormalMinLen) {
            entryNrmBind = {0.0f, 0.0f, 1.0f};
        }

        float3 surfPos = entryBind;
        float3 surfNrm = entryNrmBind;
        if (ctx.hasSkinnedVerts) {
            if (!Brush::findNearestSurfaceVertex(bundle, scanBucket, entryBind, entryNrmBind, 0.22f * ctx.invScale, surfPos, surfNrm)) {
                (void)Brush::findNearestSurfaceVertex(bundle, allWoundableVerts_, entryBind, entryNrmBind, 0.24f * ctx.invScale, surfPos, surfNrm);
            }
            paintSurface(bundle, scanBucket, surfPos, surfNrm, ctx.radiusModel, ctx.depthModel, ctx.carveHole, ctx.isArmor);
        }

        ActiveWoundPatch patch;
        patch.woundId = wound.woundId;
        patch.zoneId = wound.zoneId;
        patch.anchorNodeIdx = anchorNodeIdx;
        patch.bindLocalPos = surfPos;
        patch.bindLocalNormal = surfNrm;
        patch.radiusMeters = ctx.isCavity
            ? std::clamp(ctx.radiusMeters * 1.18f, 0.026f, 0.072f)
            : std::clamp(ctx.radiusMeters * 1.50f, 0.020f, 0.042f);
        patch.isExit = false;
        patch.isCavity = ctx.carveHole;
        patch.isFracture = (wound.kind == lib::mechanics::AnatomyWoundKind::FractureOpening);
        patch.isArmor = ctx.isArmor;
        pushPatch(patch);

        outEntryNormalBind = entryNrmBind;
        outEntrySurfPos = surfPos;
    }

    void applyExitWound(const VividModelBundle& bundle,
                        const lib::mechanics::AnatomyWoundRecord& wound,
                        int anchorNodeIdx,
                        const WoundBindContext& ctx,
                        const std::vector<uint32_t>& scanBucket,
                        render::float3 entryNormalBind,
                        render::float3 entrySurfPos) {
        using namespace render;
        using Brush = VividWoundMeshBrush;
        const float3 exitBind = ctx.toBind.transformPoint(fixedVecToFloat3(wound.exitLocalPoint));
        const float3 exitNrmBind = entryNormalBind * -1.0f;
        float3 exitSurfPos = exitBind;
        float3 exitSurfNrm = exitNrmBind;
        bool foundBack = false;
        if (ctx.hasSkinnedVerts) {
            foundBack = Brush::findNearestSurfaceVertex(
                bundle, scanBucket, exitBind, exitNrmBind, 0.24f * ctx.invScale, exitSurfPos, exitSurfNrm);
            if (!foundBack) {
                foundBack = Brush::findNearestSurfaceVertex(
                    bundle, allWoundableVerts_, exitBind, exitNrmBind, 0.26f * ctx.invScale, exitSurfPos, exitSurfNrm);
            }
            if (foundBack && length(exitSurfPos - entrySurfPos) > kExitMinSeparationMeters * ctx.invScale) {
                paintSurface(bundle, scanBucket, exitSurfPos, exitSurfNrm,
                             ctx.radiusModel * kExitRadiusScale, ctx.depthModel * kExitDepthScale,
                             ctx.carveHole, false);
            }
        }
        if (ctx.hasSkinnedVerts &&
            (!foundBack || length(exitSurfPos - entrySurfPos) <= kExitMinSeparationMeters * ctx.invScale)) {
            return;
        }
        ActiveWoundPatch exitPatch;
        exitPatch.woundId = wound.woundId;
        exitPatch.zoneId = wound.zoneId;
        exitPatch.anchorNodeIdx = anchorNodeIdx;
        exitPatch.bindLocalPos = exitSurfPos;
        exitPatch.bindLocalNormal = exitSurfNrm;
        exitPatch.radiusMeters = std::clamp(ctx.radiusMeters * 1.62f, 0.024f, 0.060f);
        exitPatch.isExit = true;
        exitPatch.isCavity = ctx.carveHole;
        pushPatch(exitPatch);
    }

    void pushPatch(const ActiveWoundPatch& patch) {
        patches_.push_back(patch);
        if (patches_.size() > kMaxWoundPatches) patches_.erase(patches_.begin());
    }

    void retireActiveBuffer(gfx::Device* device) {
        if (!activeVb_.valid()) return;
        if (device && device->gpuSubmissionFence() != 0u) {
            fencedRetirement_.retire(*device, activeVb_, activeVbBytes_);
        } else {
            gfx::BufferHandle moved = activeVb_;
            activeVb_ = {};
            fallbackRetirement_.enqueueFrom(moved);
        }
        activeVbBytes_ = 0u;
    }

    void flushRetired(gfx::Device& device, bool forceIdle) {
        if (!device.gpuHealthy()) {
            fencedRetirement_.abandonDevice(device);
            return;
        }
        auto destroyFn = [&](gfx::BufferHandle& h) {
            if (h.valid()) { device.destroyBuffer(h); h = {}; }
        };
        if (forceIdle) {
            const bool idleOk = device.waitForResourceIdle();
            if (idleOk) (void)fencedRetirement_.drainAfterGpuIdle(device);
            else fencedRetirement_.abandonDevice(device);
            (void)fallbackRetirement_.drain(
                [&]() -> bool { return idleOk; },
                [&](uint64_t tok) { device.abandonRetirementTokenAfterIdle(tok); },
                destroyFn);
            return;
        }
        (void)fencedRetirement_.collect(device);
        (void)fallbackRetirement_.collect(
            [&]() -> uint64_t { return device.beginResourceRetirement(); },
            [&](uint64_t tok) -> bool { return device.resourceRetirementComplete(tok); },
            [&](uint64_t tok) { device.endResourceRetirement(tok); },
            [&]() -> bool { return device.waitForResourceIdle(); },
            destroyFn,
            [&](uint64_t tok) -> bool {
                return device.resourceRetirementStatus(tok) == gfx::ResourceRetirementStatus::Failed;
            });
    }

    std::vector<render::ModelVertex> deformedVertices_;
    std::vector<uint32_t> allWoundableVerts_;
    std::array<std::vector<uint32_t>, 15> zoneWoundableVerts_{};
    std::vector<ActiveWoundPatch> patches_;
    gfx::BufferHandle activeVb_{};
    uint64_t activeVbBytes_ = 0u;
    render::GpuResourceRetirement fencedRetirement_;
    render::AsyncResourceRetirementQueue<gfx::BufferHandle> fallbackRetirement_;
    bool dirty_ = false;
    bool hasDeformation_ = false;
    bool hasCutoutHoles_ = false;
};

} // namespace aiverse::demo::anatomy_fps
