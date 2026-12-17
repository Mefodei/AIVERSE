#include "Renderer3D.h"
#include "../gfx/GpuTier.h"
#include "../gfx/metal/MetalIndirectSlots.h"
#include "ModelMerge.h"
#include "MacroSedimentSampling.h"
#include "MacroMicroOptics.h"
#include "MacroProjectedDetail.h"
#include "MacroUploadedRelief.h"
#include "MacroSurfaceRayBinding.h"
#include "MacroSurfaceRayPlanarModel.h"
#include "MacroSurfaceRayStrataProof.h"
#include "ModelVirtualTextureSampling.h"
#include "ModelSamplingPolicy.h"
#include "ModelVisibility.h"
#include "GpuIcbPolicy.h"
#include "engine/gfx/GpuIcbReceiverOwners.h"
#include "engine/gfx/GpuIcbMacroContract.h"
#include "StaticModelCachePolicy.h"
#include "StaticCrossModelBatchPolicy.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <chrono>
#include <unordered_map>
#include "Renderer3DModelDetails.h"
#include "Renderer3DModelStrata.h"

namespace aiverse::render {
using namespace model_detail;


void Renderer3D::renderModels(int phase) {
    // A batch shares the material U2 row. Only an active snow coat makes
    // the per-draw exclusion relevant; keep the usual dry batching policy.
    const uint32_t splitFlags = kDrawFadeDepth | kDrawTransparent | kDrawActorReveal |
        (lighting.snowCoat > 0.0f ? uint32_t(kDrawNoSnowCoat) : 0u);
    if (modelItems_.empty()) return;
    // Explicit test-only isolation. Leave Metal pass begin/end and all
    // non-model draws unchanged; never change production rendering by default.
    if ((phase == 0 && !(diagnosticModelPassMask_ & 1u)) ||
        (phase == 1 && geometryMainView_ && !auxiliaryModelPass_ &&
         !(diagnosticModelPassMask_ & 2u))) return;
    // Unsupported backends and unarmed Metal counters ignore this marker.
    // Marks bracket GPU commands emitted by renderModels (shadow/main only).
    const bool sampleModelGpu = !auxiliaryModelPass_ && !depthPrepass_ &&
        (phase == 0 || (phase == 1 && geometryMainView_));
    if (sampleModelGpu) (void)dev_->sampleModelGpuCounter(phase, true);
    // Capture labels have no runtime effect without explicit Metal trace.
    // Scope the pop so an early return cannot leave the render encoder
    // with an unbalanced debug group.
    if (sampleModelGpu)
        dev_->pushGpuDebugGroup(phase == 0 ? "AIVERSE Shadow Models"
                                           : "AIVERSE Opaque Models");
    struct ScopedModelGpuGroup {
        gfx::Device* device = nullptr;
        ~ScopedModelGpuGroup() { if (device) device->popGpuDebugGroup(); }
    } gpuGroup{sampleModelGpu ? dev_ : nullptr};
    // Read the same dynamic indirect-buffer handle at both boundaries.
    // Reflection and other auxiliary view replays are intentionally excluded
    // from the main-camera opaque metric; phases 2..4 are not shadow/opaque.
    // A buffer first created *during* this pass has no previous counters,
    // so its initial versions and CPU creation-time copies belong here.
    const bool sampleMdiTransfers = !auxiliaryModelPass_ &&
        (phase == 0 || (phase == 1 && geometryMainView_));
    const gfx::BufferHandle transferHandleBefore = sampleMdiTransfers
        ? indirectCommands_ : gfx::BufferHandle{};
    const gfx::BufferUpdateStats transferBefore = sampleMdiTransfers
        ? indirectBufferUpdateStats() : gfx::BufferUpdateStats{};
    // A renderModels invocation is one independent visibility/ordering epoch.
    // Reset the per-phase cache cursor, but retain validated layouts across frames.
    indirectLayoutCursor_[size_t(phase)] = 0;
    const bool traceModelPass = std::getenv("AIVERSE_MODEL_BATCH_PROFILE") != nullptr;
    const bool profileMdiCpu = profiling_ && sampleMdiTransfers;
    auto* cpuStages = profileMdiCpu ? &modelStats_.mdiCpuStages[size_t(phase)] : nullptr;
    // Stage 30 aggregates within beginScene. Snapshot before incrementing
    // pass counters so each Stage 31 ring sample is an independent invocation.
    const ModelRenderStats::CpuMdiStageProfile cpuBefore =
        cpuStages ? *cpuStages : ModelRenderStats::CpuMdiStageProfile{};
    const auto passBegin = std::chrono::steady_clock::now();
    if (cpuStages) ++cpuStages->passes;
    uint64_t mdiCandidates = 0, mdiAccepted = 0, mdiRejected = 0, mdiShort = 0;
    uint64_t submittedBatches = 0, submittedInstanced = 0, submittedItems = 0;
    double mdiScanMs = 0.0, mdiAttemptMs = 0.0, mdiAcceptedMs = 0.0, mdiRejectedMs = 0.0;
    uint64_t mdiBelowThreshold = 0;
    order_.clear();
    bool submittedParticlePair=false;
    const bool wantsCheckedMacro=phase==1&&!depthPrepass_&&geometryMainView_&&checkedModelMacroPlan_.valid()&&
        checkedReceiverFrame_.plan()==checkedModelMacroPlan_&&
        (!auxiliaryModelPass_||lumaMaterialCapture_||lumaSurfaceCapture_);
    const bool encodedCheckedMacro=wantsCheckedMacro&&encodeCheckedModelMacroReceivers();
    size_t macroCursor=0;
    auto started=profiling_?std::chrono::steady_clock::now():std::chrono::steady_clock::time_point{};
    for (uint32_t i = 0; i < modelItems_.size(); ++i) {
        const ModelItem& it = modelItems_[i];
        // Re-culling and reflection can overwrite inView/inShadow. Reject
        // a disallowed split role before those paths or any batch selection.
        if(!sunVsmResidentRasterAllowed(it.sunVsmResidentRasterRole,phase,
             geometryMainView_,auxiliaryModelPass_,lumaMaterialCapture_||lumaSurfaceCapture_))continue;
        if(wantsCheckedMacro){
            const bool prepared=macroCursor<checkedModelMacroItems_.size()&&checkedModelMacroItems_[macroCursor].slot==i;
            if(prepared){++macroCursor;if(encodedCheckedMacro)continue;}
            else if(modelMacroReceiverCandidate(it)){
                // Late unrepresented MACRO primitive (e.g. a fallback
                // owner) cannot become a checked receiver implicitly.
                checkedReceiverFrame_.invalidate();++modelStats_.macroReceiverRefusals;
            }
        }
        const bool blended = alphaBlended(it.mat->alpha) || it.tint.w < 0.99f || transparentItem(it.flags);
        bool visible = it.inView, shadow = it.inShadow;
        // The far sun cascade widens submit-time caster culling: each sun pass re-culls to its own map.
        if ((auxiliaryModelPass_ || (phase == 0 && farRenderThisFrame_)) && it.rigid && modelCullingEnabled_) {
            visible = modelBoxVisible(viewProj_ * it.world, it.prim->boundsMin, it.prim->boundsMax);
            shadow = it.castShadow && modelBoxVisible(lightViewProj_ * it.world, it.prim->boundsMin, it.prim->boundsMax);
        }
        // Receiver passes (Luma material / surface): models outside the producer's bounded light
        // volume can receive no light from it; the kernel finds no receiver there and writes none.
        if (visible && phase == 1 && !receiverBoxes_.empty() && (lumaMaterialCapture_ || lumaSurfaceCapture_)) {
            const float3 c = (it.prim->boundsMin + it.prim->boundsMax) * 0.5f;
            const float3 e = (it.prim->boundsMax - it.prim->boundsMin) * 0.5f;
            const float* m = it.world.m;
            const float3 wc = it.world.transformPoint(c);
            const float3 we{std::fabs(m[0]) * e.x + std::fabs(m[4]) * e.y + std::fabs(m[8]) * e.z,
                            std::fabs(m[1]) * e.x + std::fabs(m[5]) * e.y + std::fabs(m[9]) * e.z,
                            std::fabs(m[2]) * e.x + std::fabs(m[6]) * e.y + std::fabs(m[10]) * e.z};
            const float margin = it.rigid ? 0.0f : 1.0f;   // skinned: bind-pose bounds, keep a metre
            bool inside = false;
            for (const auto& [mn, mx] : receiverBoxes_)
                if (!(wc.x + we.x + margin < mn.x || wc.x - we.x - margin > mx.x ||
                      wc.y + we.y + margin < mn.y || wc.y - we.y - margin > mx.y ||
                      wc.z + we.z + margin < mn.z || wc.z - we.z - margin > mx.z)) { inside = true; break; }
            if (!inside) visible = false;
        }
        if (shadow && farShadowPass_) {   // far cascade: casters under ~3 far texels add cost, not shadow
            const float3 e = it.prim->boundsMax - it.prim->boundsMin;
            const float scale = length(float3{it.world.m[0], it.world.m[1], it.world.m[2]});
            if (length(e) * scale < farShadowTexelWorld_ * 3.0f) shadow = false;
        }
        bool take = phase == 0 ? shadow : phase == 3 ? visible && it.outline.w > 0 : phase == 4 ? visible && transparentItem(it.flags) :
                    visible && (phase == 2) == blended;
        if (phase != 0 && it.tint.w <= 0.f) take = false;
        if (it.shadowRole == (phase == 0 ? 1 : 2)) take = false;   // batched parts cast through their shadow batch
        if(take&&phase==0&&!it.mat->shaderGraph&&it.joints<0&&!it.baked&&it.morph<0&&!it.vertexOverride.valid())
            take=geometryBoxVisible(lightViewProj_*it.world,it.prim->boundsMin,it.prim->boundsMax);
        // Reflection has its own view, never consume main-view occlusion there.
        if (phase == 1 && !geometryMainView_) take = it.shadowRole != 2 && !blended && (it.vertexOverride.valid() || it.mat->shaderGraph || geometryBoxVisible(viewProj_ * it.world, it.prim->boundsMin, it.prim->boundsMax));
        // Reflection size cull (game.json "lod.reflectionCullPixels"): the
        // mirror is low-res and rippled, small rigid parts are not visible.
        if (take && phase == 1 && !geometryMainView_ && !planarMirrorPass_ && reflectionCullPixels_ > 0.f && it.rigid &&
            it.joints < 0 && !it.vertexOverride.valid()) {
            const float diag = length(it.prim->boundsMax - it.prim->boundsMin);
            const float px = geometryErrorPixels(viewProj_ * it.world, it.prim->boundsMin, it.prim->boundsMax, diag,
                                                 sceneW_, sceneH_, dev_->info().clipDepthZeroToOne);
            if (px < reflectionCullPixels_) take = false;
        }
        // mirrored water: ground models must not cover the mirrored city.
        // This flat city puts the rainwater at y=.045. Fully submerged primitives
        // are omitted only from the reflection, retaining normal and shadow draws.
        // Planar mirrors (any orientation) clip at their own plane instead.
        if (take && phase == 1 && !geometryMainView_ && !planarMirrorPass_) {
            const auto center=(it.prim->boundsMin+it.prim->boundsMax)*.5f;
            const auto extent=(it.prim->boundsMax-it.prim->boundsMin)*.5f;
            const float top=it.world.transformPoint(center).y + std::abs(it.world.at(1,0))*extent.x + std::abs(it.world.at(1,1))*extent.y + std::abs(it.world.at(1,2))*extent.z;
            if(top<=.055f)take=false;
        }
        if ((it.materialRole == 1 && phase == 1) || (it.materialRole == 2 && phase != 1)) take = false;
        // Probe capture: rigid geometry only (skinned / morphing / custom streams are dynamic), optionally static only.
        if (take && probeBakePass_ && (!it.rigid || it.joints >= 0 || it.morph >= 0 || it.baked || it.vertexOverride.valid() ||
                                       (probeStaticOnly_ && !(it.flags & kDrawStatic))))
            take = false;
        if (take && phase != 0 && geometryMainView_ && it.geometry.occlusion && !it.vertexOverride.valid() && !it.mat->shaderGraph && it.joints < 0 && !it.baked && it.morph < 0 && it.outline.w == 0 &&
            geometryOcclusion_.hidden(viewProj_ * it.world, it.prim->boundsMin, it.prim->boundsMax)) {
            if (phase == 1 || phase == 2) ++geometryStats_.occluded;
            take = false;
        }
        if(take&&depthPrepass_)take=phase==1&&it.mat->alpha==AlphaMode::Opaque&&!blended&&!it.particleSide&&
            (it.mat->doubleSided||subsurfaceShaderActive(*it.mat));
        if(it.particleSide==1)particleOwnerMode_=0;
        if(it.particleSide==2&&phase!=1)take=false;
        if(take&&phase==1&&it.particleSide){
            // Preserve source order for each pair. The secondary uses the exact same mesh and
            // depth at fractionally covered pixels, including the unresolved far field.
            if(!submittedParticlePair){currentPipe_={};lastItem_=nullptr;submittedParticlePair=true;}
            drawModelBatch(&i,1,phase);
        }else if (take) order_.push_back(i);
    }
    if(profiling_){auto now=std::chrono::steady_clock::now();profile_.selectMs[size_t(phase)]+=std::chrono::duration<double,std::milli>(now-started).count();started=now;}
    const auto afterSelect = std::chrono::steady_clock::now();
    if (cpuStages) {
        cpuStages->selectionMs += std::chrono::duration<double, std::milli>(
            afterSelect - passBegin).count();
    }
    if (order_.empty()) {
        if (cpuStages) {
            cpuStages->totalMs += std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - passBegin).count();
            recordCpuMdiStageSample(size_t(phase), cpuBefore);
        }
        return;
    }
    // Material identity is NOT a batching key. Editor/game code routinely
    // creates per-entity copies with identical GPU state. Each new material
    // must still pass the exact GPU-state comparison (hash is only a prefilter).
    //
    // The same immutable ModelItem material pointers are submitted to shadow,
    // opaque, reflection and outline passes within one beginScene()/render().
    // Resolve their equivalence once, then reuse group IDs across those passes.
    // This saves repeated GPU material hashes/string comparisons and map
    // allocation while retaining byte-identical grouping. Disable the cache
    // with AIVERSE_FRAME_MATERIAL_GROUP_CACHE=off for controlled A/B testing.
    static const bool frameCacheEnabled = [] {
        const char* value = std::getenv("AIVERSE_FRAME_MATERIAL_GROUP_CACHE");
        return !value || (std::strcmp(value, "off") != 0 &&
                          std::strcmp(value, "0") != 0);
    }();
    std::vector<uint32_t> localItemIds, localRepresentatives;
    std::unordered_map<MaterialStatePointer, uint32_t, MaterialStatePointerHash> localIdentities;
    std::unordered_map<uint64_t, std::vector<uint32_t>> localCandidates;
    auto& materialGroup = frameCacheEnabled ? materialItemIds_ : localItemIds;
    auto& representatives = frameCacheEnabled ? materialRepresentatives_ : localRepresentatives;
    auto& identities = frameCacheEnabled ? materialStateIds_ : localIdentities;
    auto& candidatesByHash = frameCacheEnabled ? materialHashCandidates_ : localCandidates;
    if (materialGroup.size() < modelItems_.size())
        materialGroup.resize(modelItems_.size(), UINT32_MAX);
    // retain hashtable capacity across phases and frames; reserve only
    // when the current visible set would exceed the existing bucket budget.
    const size_t identityBudget = std::min<size_t>(order_.size(), 4096);
    const size_t hashBudget = std::min<size_t>(order_.size(), 512);
    if (identities.bucket_count() < identityBudget) identities.reserve(identityBudget);
    if (candidatesByHash.bucket_count() < hashBudget) candidatesByHash.reserve(hashBudget);
    uint32_t reusedGroups = 0, resolvedGroups = 0;
    for (uint32_t i : order_) {
        if (materialGroup[i] != UINT32_MAX) {
            ++reusedGroups;
            continue; // Already resolved in an earlier pass of this scene.
        }
        const auto& item = modelItems_[i];
        const MaterialStatePointer materialKey{item.mat, item.model};
        const auto cached = identities.find(materialKey);
        if (cached != identities.end()) {
            materialGroup[i] = cached->second;
            ++reusedGroups;
            continue;
        }
        const uint64_t key = gpuMaterialStateHash(*item.model, *item.mat);
        auto& candidates = candidatesByHash[key];
        uint32_t id = uint32_t(representatives.size());
        for (uint32_t j : candidates) {
            const ModelItem& known = modelItems_[representatives[j]];
            if (equivalentGpuMaterial(*item.model, *item.mat,
                                      *known.model, *known.mat)) {
                id = j;
                break;
            }
        }
        if (id == representatives.size()) {
            representatives.push_back(i);
            candidates.push_back(id);
        }
        identities.emplace(materialKey, id);
        materialGroup[i] = id;
        ++resolvedGroups;
    }
    modelStats_.materialGroupsReused += reusedGroups;
    modelStats_.materialGroupsResolved += resolvedGroups;
    if (traceModelPass) {
        static uint64_t counts[2] = {};
        static uint32_t samples = 0;
        counts[0] += reusedGroups;
        counts[1] += resolvedGroups;
        if (++samples == 600) {
            std::fprintf(stderr,
                "[model-material-cache] enabled=%d avg/600 reused=%.1f resolved=%.1f unique-last=%zu\n",
                int(frameCacheEnabled), double(counts[0]) / samples,
                double(counts[1]) / samples, representatives.size());
            samples = 0;
            counts[0] = counts[1] = 0;
        }
    }
    // Opt-in vehicle experiment: separate node/primitive geometry stays
    // intact, while base colour + metallic + roughness are selected from
    // a shared per-command palette in the colour shader.
    // All other material state (including texture handles and emissive)
    // must still compare exactly.
    static const bool instancePaletteRequested = [] {
        const char* flag = std::getenv("AIVERSE_MDI_INSTANCE_PALETTE");
        return flag && std::strcmp(flag, "1") == 0;
    }();
    const char* paletteSafe = std::getenv("AIVERSE_RENDER_SAFE");
    const char* paletteIndirectOff = std::getenv("AIVERSE_MULTI_DRAW_INDIRECT");
    const bool paletteSort = instancePaletteRequested && phase == 1 && !aoMotionRasterPass_ && !aoReplayCapture_ &&
        modelMultiDrawEnabled_ && dev_->supportsMultiDrawIndirect() &&
        !gpuAdaptiveInstancingFallback_ &&
        !(paletteSafe && std::strcmp(paletteSafe, "1") == 0) &&
        !(paletteIndirectOff && std::strcmp(paletteIndirectOff, "off") == 0);
    std::vector<uint32_t> paletteGroup;
    if (paletteSort) {
        paletteGroup.resize(modelItems_.size(), UINT32_MAX);
        std::vector<uint32_t> byExactGroup(representatives.size(), UINT32_MAX);
        std::unordered_map<uint64_t, std::vector<uint32_t>> paletteCandidates;
        std::vector<uint32_t> paletteRepresentatives;
        for (uint32_t index : order_) {
            const uint32_t exact = materialGroup[index];
            uint32_t group = byExactGroup[exact];
            if (group == UINT32_MAX) {
                const ModelItem& item = modelItems_[index];
                const uint64_t hash = gpuPaletteStateHash(*item.model, *item.mat);
                auto& candidates = paletteCandidates[hash];
                group = uint32_t(paletteRepresentatives.size());
                for (uint32_t other : candidates) {
                    const ModelItem& known = modelItems_[paletteRepresentatives[other]];
                    if (equivalentGpuPaletteState(*item.model, *item.mat,
                                                  *known.model, *known.mat)) {
                        group = other;
                        break;
                    }
                }
                if (group == paletteRepresentatives.size()) {
                    paletteRepresentatives.push_back(index);
                    candidates.push_back(group);
                }
                byExactGroup[exact] = group;
            }
            paletteGroup[index] = group;
        }
    }
    // Sort by shared GPU buffers only when requested (or for the palette
    // experiment). It helps heterogeneous primitives on shared buffers.
    static const bool groupAdaptive = [] {
        const char* flag = std::getenv("AIVERSE_ADAPTIVE_DRAW_GROUPS");
        return flag && std::strcmp(flag, "1") == 0;
    }();
    // Keep the independent material-palette sort rules. A renderer caller
    // may opt into geometry sorting without touching process env flags.
    const bool geometrySortRequested = mdiGeometrySortRequested_;
    const bool mdiGeometrySort = modelMultiDrawEnabled_ &&
        dev_->supportsMultiDrawIndirect() &&
        (!gpuAdaptiveInstancingFallback_ || groupAdaptive) &&
        phase <= 1 && (geometrySortRequested || paletteSort);
    // Opt-in specifically for opaque/shadow static rigid primitives from
    // different source models resident in ONE GPU geometry page. Visibility,
    // sun-shadow culling and per-node LOD were already calculated before the
    // pass order is built. This only changes the safe opaque grouping order.
    const char* crossSafe = std::getenv("AIVERSE_RENDER_SAFE");
    const char* crossIndirect = std::getenv("AIVERSE_MULTI_DRAW_INDIRECT");
    bool staticCrossModelSort = staticCrossModelBatchesEnabled_ &&
        modelMultiDrawEnabled_ && dev_->supportsMultiDrawIndirect() &&
        !gpuAdaptiveInstancingFallback_ && !gpuModelCommandsReady_ &&
        geometryMainView_ && !auxiliaryModelPass_ && !drawCallDebug_ &&
        phase <= 1 && !paletteSort &&
        !(crossSafe && std::strcmp(crossSafe, "1") == 0) &&
        !(crossIndirect && std::strcmp(crossIndirect, "off") == 0);
    const auto eligibleStaticPage = [&](const ModelItem& item) {
        return item.model && item.prim && item.mat &&
            item.model->geometryPoolPage && !item.model->geometry &&
            item.model->vb.valid() && item.model->ib.valid() &&
            (item.flags & kDrawStatic) && item.rigid &&
            !(item.flags & (kDrawTransparent | kDrawFadeDepth | kDrawActorReveal)) &&
            item.tint.w >= .99f && item.dissolve <= 0 &&
            !item.baked && item.joints < 0 && item.morph < 0 &&
            item.gi == 0 && !item.materialRole && !item.shadowRole &&
            !item.paletteMaterials && !item.gpuLodAvailable &&
            item.lodThreshold >= 1.0f && !item.lodInvert &&
            item.mat->alpha == AlphaMode::Opaque && !item.mat->transparent &&
            !item.mat->shaderGraph &&
            // The optional canonical direct indexed path matches Vulkan's
            // nonzero indirect vertexOffset for immutable rigid pooled models.
            // With the opt-in OFF, retain the exact old direct fallback.
            (dev_->info().backend != gfx::Backend::Vulkan ||
             item.model->gpuBaseVertex == 0 ||
             vulkanPooledMdiAddressingEnabled());
    };
    // Page-aware preflight operates on *already visible* ModelItems. Only
    // groups with distinct source Models AND enough unique primitives to
    // meet the backend's indirect-command threshold trigger special sorting.
    // Everything else retains the original material/primitive sort order.
    // GPU-state materialGroup IDs were resolved with exact comparisons above.
    // Workspace memory and group slots persist across shadow/main passes,
    // but a beginPass epoch prevents leaking any visibility or stale pointer
    // decisions from the preceding camera or model asset revision.
    staticCrossPreflight_.clearModes();
    if (staticCrossModelSort) {
        const size_t threshold = dev_->info().backend == gfx::Backend::Metal
            ? indirectCommandThreshold() : size_t{4};
        if (order_.size() < threshold || size_t(instanceLimit_) < threshold) {
            staticCrossModelSort = false;
        } else {
            auto& workspace = staticCrossPreflight_;
            workspace.beginPass(modelItems_.size());
            // A fixed open-addressed directory and bounded vector of groups
            // replace the per-pass unordered_map/node allocations. The
            // item->group index is retained only for this render pass, so
            // the promotion scan does not repeat a material/page hash lookup.
            bool budgetExceeded = false;
            for (uint32_t itemIndex : order_) {
                const ModelItem& item = modelItems_[itemIndex];
                if (!eligibleStaticPage(item)) continue;
                const StaticCrossModelPreflightKey key{
                    item.model->geometryPoolPage.get(),
                    materialGroup[itemIndex], item.flags,
                    item.model->vb.id, item.model->ib.id};
                const uint16_t groupIndex = workspace.findOrCreate(key);
                if (groupIndex == StaticCrossModelPreflightWorkspace::kInvalidGroup) {
                    budgetExceeded = true;
                    break;
                }
                workspace.groups()[groupIndex].group.observe(
                    item.model, item.prim, threshold);
                workspace.rememberItem(itemIndex, groupIndex);
            }
            modelStats_.staticCrossModelPreflightGroups += workspace.groups().size();
            size_t readyGroupsThisPass = 0;
            if (!budgetExceeded) for (auto& record : workspace.groups()) {
                auto& group = record.group;
                group.ready = group.opportunity(threshold, instanceLimit_);
                if (group.ready) {
                    ++readyGroupsThisPass;
                    ++modelStats_.staticCrossModelPreflightReady;
                } else {
                    ++modelStats_.staticCrossModelPreflightRejected;
                }
            }
            if (budgetExceeded) {
                modelStats_.staticCrossModelPreflightRejected += workspace.groups().size();
                staticCrossModelSort = false;
            } else if (readyGroupsThisPass == 0) {
                staticCrossModelSort = false;
            } else {
                // Each live GPU page has its own shadow/opaque CPU cost.
                // One decision per page, scene epoch and pass, regardless
                // of how many material groups on that page qualified.
                size_t permittedGroups = 0;
                bool skippedThisPass = false, probedThisPass = false;
                for (auto& record : workspace.groups()) {
                    auto& group = record.group;
                    if (!group.ready) continue;
                    if (cpuMdiAdaptiveEnabled_) {
                        CpuMdiPageEntry* entry = cpuMdiPageEntry(*group.firstModel);
                        if (entry) {
                            const size_t pass = size_t(phase);
                            if (entry->decisionEpoch[pass] != cpuMdiPageEpoch_) {
                                auto& feedback = entry->byPass[pass];
                                const bool overBudget = feedback.samples >= 8 &&
                                    feedback.avgUsPerCommand >
                                        cpuMdiAdaptiveBudgetUs_;
                                entry->permitted[pass] =
                                    feedback.permit(cpuMdiAdaptiveBudgetUs_);
                                entry->decisionEpoch[pass] = cpuMdiPageEpoch_;
                                if (overBudget && entry->permitted[pass]) {
                                    ++modelStats_.staticCrossModelAdaptiveProbeGroups;
                                    probedThisPass = true;
                                }
                            }
                            group.permitted = entry->permitted[pass];
                        }
                    }
                    if (group.permitted) {
                        ++permittedGroups;
                    } else {
                        ++modelStats_.staticCrossModelAdaptiveSkippedGroups;
                        skippedThisPass = true;
                    }
                }
                if (skippedThisPass)
                    ++modelStats_.staticCrossModelAdaptiveSkippedPasses;
                if (probedThisPass)
                    ++modelStats_.staticCrossModelAdaptiveProbePasses;
                // The group index was captured during this same visibility
                // epoch. No second GPU-material/page hash lookup or redundant
                // eligibleStaticPage call is needed when assigning draw modes.
                workspace.activateModes(modelItems_.size());
                for (uint32_t itemIndex : order_) {
                    const uint16_t groupIndex = workspace.groupForItem(itemIndex);
                    if (groupIndex == StaticCrossModelPreflightWorkspace::kInvalidGroup)
                        continue;
                    const auto& group = workspace.groups()[groupIndex].group;
                    if (!group.ready) continue;
                    const uint8_t mode = group.permitted ? 1u : 2u;
                    workspace.rememberMode(itemIndex, mode);
                    if (mode == 1u)
                        ++modelStats_.staticCrossModelPreflightItems;
                }
                staticCrossModelSort = permittedGroups > 0;
                if (staticCrossModelSort)
                    modelStats_.staticCrossModelRankedGroups +=
                        workspace.prepareSortRanks();
            }
        }
    }
    if (phase == 2) { // transparent: preserve original back-to-front order
        std::sort(order_.begin(), order_.end(), [&](uint32_t a, uint32_t b) {
            return modelItems_[a].depth > modelItems_[b].depth;
        });
    } else {
        // The existing static cross-model comparator puts all admitted items
        // before ordinary items. Partition that same set once; then avoid
        // comparing a candidate to every ordinary item during a global sort.
        // mode 2 (adaptive fallback) always follows the legacy sorter.
        auto ordinaryBegin = order_.begin();
        if (staticCrossModelSort) {
            ordinaryBegin = std::partition(order_.begin(), order_.end(),
                [&](uint32_t index) {
                    return staticCrossPreflight_.modeOf(index) == 1u;
                });
            const size_t permittedCount = size_t(ordinaryBegin - order_.begin());
            const auto withinGroupLess = [&](uint32_t a, uint32_t b) {
                const ModelItem &x = modelItems_[a], &y = modelItems_[b];
                if (x.lmPage != y.lmPage) return x.lmPage < y.lmPage;
                if (x.prim != y.prim)
                    return std::less<const Primitive*>{}(x.prim, y.prim);
                return a < b;
            };
            // For small candidate sets the counting pass and bucket scratch
            // can cost more than one comparison sort; use a conservative
            // CPU-only threshold without changing GPU MDI eligibility.
            if (permittedCount >= 64u &&
                staticCrossPreflight_.bucketizePermittedPrefix(
                    order_, permittedCount, withinGroupLess)) {
                modelStats_.staticCrossModelBucketedItems += permittedCount;
                modelStats_.staticCrossModelBucketedGroups +=
                    staticCrossPreflight_.rankedGroupCount();
            } else {
                // The earlier ranked comparator is the safe fallback for
                // tiny groups or unexpected stale/missing rank records.
                std::sort(order_.begin(), ordinaryBegin,
                    [&](uint32_t a, uint32_t b) {
                        const uint16_t ra =
                            staticCrossPreflight_.sortRankForPermittedItem(a);
                        const uint16_t rb =
                            staticCrossPreflight_.sortRankForPermittedItem(b);
                        if (ra != rb) return ra < rb;
                        return withinGroupLess(a, b);
                    });
            }
        }
        // Non-admitted objects retain the exact legacy order: this includes
        // per-page adaptive instancing, nonstatic, nonpooled and GI items.
        const auto ordinaryLess = [&](uint32_t a, uint32_t b) {
            const ModelItem &x = modelItems_[a], &y = modelItems_[b];
            if ((x.joints >= 0) != (y.joints >= 0)) return x.joints < y.joints;
            if (x.baked != y.baked) return x.baked < y.baked;
            if (paletteSort && paletteGroup[a] != paletteGroup[b])
                return paletteGroup[a] < paletteGroup[b];
            if (!paletteSort && materialGroup[a] != materialGroup[b])
                return materialGroup[a] < materialGroup[b];
            if (mdiGeometrySort) {
                if (x.model->vb.id != y.model->vb.id) return x.model->vb.id < y.model->vb.id;
                if (x.model->ib.id != y.model->ib.id) return x.model->ib.id < y.model->ib.id;
                // Keep non-MDI-eligible material variants in their own runs.
                if (x.flags != y.flags) return x.flags < y.flags;
                if (x.gi != y.gi) return x.gi < y.gi;
                if (x.lmPage != y.lmPage) return x.lmPage < y.lmPage;
            }
            // Keep identical primitives together for cheap conventional
            // instancing when an indirect group is too small.
            if (paletteSort && materialGroup[a] != materialGroup[b])
                return materialGroup[a] < materialGroup[b];
            if (x.prim != y.prim) return x.prim < y.prim;
            // sameBatch splits on these: group them, or LOD-fading and
            // settled copies of one primitive alternate and every switch
            // costs a draw call.
            {
                const bool fx = x.lodThreshold < 1 || x.lodInvert, fy = y.lodThreshold < 1 || y.lodInvert;
                if (fx != fy) return fx < fy;
                const bool bx = x.tint.w < 0.99f, by = y.tint.w < 0.99f;
                if (bx != by) return bx < by;
                if ((x.flags & splitFlags) != (y.flags & splitFlags)) return (x.flags & splitFlags) < (y.flags & splitFlags);
            }
            if (x.gi != y.gi) return x.gi < y.gi;
            if (x.lmPage != y.lmPage) return x.lmPage < y.lmPage;
            return a < b;
        };
        // Large repeated rigid sets have very few distinct sort keys. Bucket
        // identical keys in source order, then sort only the representatives.
        // Fall back before touching order_ for mixed or high-cardinality sets.
        auto bucketLod=[&] {
            if (phase!=1 || staticCrossModelSort || paletteSort || !gpuModelCommandsReady_ ||
                gpuModelLodEligible_<64 || order_.size()<64) return false;
            struct Bucket {
                const Primitive* prim;
                uint32_t material, first, last;
                bool fade;
            };
            std::array<Bucket,32> buckets;
            size_t used=0;
            auto& next=gpuIcbSourceSlotsScratch_;
            next.resize(modelItems_.size());
            uint32_t previous=0;
            for (const uint32_t index:order_) {
                if (index>=gpuModelSlots_.size() || gpuModelSlots_[index]==UINT32_MAX ||
                    (used && index<=previous)) return false;
                previous=index;
                const auto& x=modelItems_[index];
                const bool fade=x.lodThreshold<1 || x.lodInvert;
                size_t n=0;
                for (;n<used;++n)
                    if (buckets[n].prim==x.prim && buckets[n].fade==fade &&
                        buckets[n].material==materialGroup[index] &&
                        !((modelItems_[buckets[n].first].flags ^ x.flags) & splitFlags)) break;
                if (n==used) {
                    if (used==buckets.size()) return false;
                    buckets[used++]={x.prim,materialGroup[index],index,index,fade};
                } else {
                    auto& bucket=buckets[n];
                    const auto& first=modelItems_[bucket.first];
                    // The GPU eligibility gate already excludes skinning,
                    // baking, transparency, GI, fade and actor reveal.
                    if (x.lmPage!=first.lmPage || (mdiGeometrySort &&
                        (x.model!=first.model || x.flags!=first.flags))) return false;
                    next[bucket.last]=index;
                    bucket.last=index;
                }
            }
            std::sort(buckets.begin(),buckets.begin()+used,[&](const Bucket& a,const Bucket& b) {
                return ordinaryLess(a.first,b.first);
            });
            auto out=order_.begin();
            for (size_t n=0;n<used;++n) {
                const auto& bucket=buckets[n];
                for (uint32_t i=bucket.first;;i=next[i]) {
                    *out++=i;
                    if (i==bucket.last) break;
                }
            }
            return true;
        };
        if (!bucketLod()) {
            // Scene submission often consists of long, already ordered runs.
            // The index tie-breaker makes their final permutation unique. Two
            // reversed, disjoint ranges need just one allocation-free rotation.
            const auto end = order_.end();
            auto split = std::is_sorted_until(ordinaryBegin, end, ordinaryLess);
            if (split != end) {
                if (ordinaryLess(*(end - 1), *ordinaryBegin) &&
                    std::is_sorted(split, end, ordinaryLess))
                    std::rotate(ordinaryBegin, split, end);
                else
                    std::sort(ordinaryBegin, end, ordinaryLess);
            }
        }
    }
    modelStats_.staticCrossModelPreflightWorkspaceBytes = std::max(
        modelStats_.staticCrossModelPreflightWorkspaceBytes,
        staticCrossPreflight_.retainedBytes());
    if(profiling_)profile_.sortMs[size_t(phase)]+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-started).count();
    const auto afterSort = std::chrono::steady_clock::now();
    if (cpuStages) {
        // Material-group resolution and preflight are included here, not
        // just the final std::sort/order_ operation.
        cpuStages->groupingSortMs += std::chrono::duration<double, std::milli>(
            afterSort - afterSelect).count();
    }
    ProfileTimer timer(profiling_?&profile_.drawMs[size_t(phase)]:nullptr);
    currentPipe_ = {};
    lastItem_ = nullptr;
    auto batchable = [&](const ModelItem& x) { return modelInstancingEnabled_ &&
        !(phase==1 && gpuModelCommandsReady_ && x.gpuLodFadeWidth>0) && !x.vertexOverride.valid() && x.joints < 0 && x.morph < 0 &&
        !((aoMotionDeformedRasterPass_||(aoReplayCapture_&&aoReplayDeformed_))&&x.baked) &&
        !(phase==2&&macroSlabCaptureReady_&&macro::transmissionEnabled(x.mat->macro)); };
    auto sameBatch = [&](uint32_t xIndex, uint32_t yIndex) {
        const ModelItem& x = modelItems_[xIndex];
        const ModelItem& y = modelItems_[yIndex];
        if((x.lodThreshold<1 || x.lodInvert)!=(y.lodThreshold<1 || y.lodInvert))return false;
        const bool bx = alphaBlended(x.mat->alpha) || x.tint.w < 0.99f, by = alphaBlended(y.mat->alpha) || y.tint.w < 0.99f;
        return x.paletteMaterials == y.paletteMaterials && x.prim == y.prim &&
               materialGroup[xIndex] == materialGroup[yIndex] && x.baked == y.baked && bx == by && x.gi == y.gi && x.lmPage == y.lmPage &&
               ((x.flags ^ y.flags) & splitFlags) == 0;
    };
    // Reserve queued originals in the actual main opaque pass only. This
    // does not change order_, source identities or any auxiliary passes.
    strata::MetalIcbReservations strataReservations;
#if defined(AIVERSE_STRATA_STAGING_ENABLED)
    if(phase==1&&geometryMainView_&&!auxiliaryModelPass_&&!aoReplayCapture_&&!aoReplayExecuting_)
        for(const auto& q:strataMetalIcbRequests_)strataReservations.reserve(q->item);
#endif
    // The mixed experiment also has an already-encoded generic prefix.
    // Coverage changes only after successful native submission. Ordinary
    // batches must not cross a covered item, even when it sorts mid-run.
    const auto coveredByMixedGeneric=[&](uint32_t item){
        return strataReservations.mask&&item<gpuEncodedCovered_.size()&&gpuEncodedCovered_[item]!=0;
    };
    // Share exact ordinary CPU instance grouping, including the original
    // sorted order and hardware instance limit, with the native MRT path.
    auto directBatchEnd=[&](size_t i){
        size_t j=i+1;
        if(!strataReservations.contains(order_[i])&&!coveredByMixedGeneric(order_[i])&&batchable(modelItems_[order_[i]]))
            while(j<order_.size()&&j-i<size_t(instanceLimit_)&&batchable(modelItems_[order_[j]])&&
                  !coveredByMixedGeneric(order_[j])&&strataReservations.canGroup(order_[i],order_[j])&&
                  sameBatch(order_[i],order_[j]))++j;
        return j;
    };
    // Invariant across all model batches in this pass. Avoid environment
    // queries and backend capability dispatch for every small group.
    const char* renderSafe = std::getenv("AIVERSE_RENDER_SAFE");
    const char* indirectToggle = std::getenv("AIVERSE_MULTI_DRAW_INDIRECT");
    // When the adaptive GPU plan cannot amortize ICB setup, choose ordinary
    // instancing for this frame (including shadow/opaque model submissions),
    // not the more expensive CPU MDI path. Existing A/B modes remain distinct.

    // AUTO is a three-path policy: when neither indirect encoder can
    // amortize setup, use the ordinary direct/instancing renderer. This
    // conservative admission gate is per pass, after visibility/culling,
    // and never affects explicit manual batching modes.
    static const bool autoBatchCpu = [] {
        const char* flag = std::getenv("AIVERSE_BATCH_AUTO");
        return flag && std::strcmp(flag, "1") == 0;
    }();
    static const size_t autoCpuMdiMinimum = [] {
        const char* raw = std::getenv("AIVERSE_BATCH_AUTO_CPU_MIN_ITEMS");
        if (!raw || !*raw) return size_t(64);
        char* end = nullptr;
        const long n = std::strtol(raw, &end, 10);
        return end != raw && *end == '\0' && n >= 16 && n <= 4096
            ? size_t(n) : size_t(64);
    }();
    // Learn only from unambiguous CPU-only passes. A successful GPU ICB
    // in the opaque pass would contaminate a Direct-vs-MDI CPU comparison.
    // Workloads below the conservative threshold keep the guaranteed direct
    // path; larger buckets independently explore both CPU alternatives.
    const bool autoCpuLearn = autoBatchCpu && phase <= 1 &&
        !auxiliaryModelPass_ && geometryMainView_ &&
        // GPU ICB covers opaque only; shadow CPU samples remain valid.
        (phase == 0 || (gpuEncodedBatches_.empty()&&!strataReservations.mask)) &&
        modelMultiDrawEnabled_ &&
        order_.size() >= autoCpuMdiMinimum;
    // Non-learning passes (auxiliary/non-main views, opaque next to GPU
    // ICB) must not lose CPU MDI; only the small-workload gate forces direct.
    const bool autoCpuPermit = autoCpuMdiPermit(autoCpuBatch_, autoBatchCpu,
        autoCpuLearn, size_t(phase), order_.size(), autoCpuMdiMinimum);
    const uint64_t cpuMdiBefore = modelStats_.multiDrawSubmissions;
    const bool allowIndirect = autoCpuPermit && modelMultiDrawEnabled_ && !aoMotionRasterPass_ && !aoReplayCapture_ &&
        (!gpuAdaptiveInstancingFallback_ || groupAdaptive) &&
        !(renderSafe && std::strcmp(renderSafe, "1") == 0) &&
        !(indirectToggle && std::strcmp(indirectToggle, "off") == 0) &&
        dev_->supportsMultiDrawIndirect() && phase <= 1;
    const size_t minIndirectCommands = dev_->info().backend == gfx::Backend::Metal ? indirectCommandThreshold() : 4u;
    // One compatibility predicate for ordinary and certified receiver
    // scans. The optional native transaction does not mutate sort order
    // or teach adaptive policies with speculative groups.
    const auto mdiFirstEligible=[&](uint32_t firstIndex){
        const auto& first=modelItems_[firstIndex];
        return !strataReservations.contains(firstIndex)&&!coveredByMixedGeneric(firstIndex)&&
                !first.vertexOverride.valid() && !first.model->geometry &&
                first.gi == 0 && !first.materialRole && !first.shadowRole &&
                !first.baked && first.joints < 0 && first.morph < 0 &&
                !first.paletteMaterials && first.tint.w >= .99f&&
            (phase==0||(first.mat->alpha==AlphaMode::Opaque&&!transparentItem(first.flags)));
    };
    const auto mdiCompatible=[&](uint32_t firstIndex,uint32_t candidateIndex,bool pooledStatic){
        const auto& first=modelItems_[firstIndex];const auto& y=modelItems_[candidateIndex];
        return strataReservations.canGroup(firstIndex,candidateIndex)&&
            !coveredByMixedGeneric(firstIndex)&&!coveredByMixedGeneric(candidateIndex)&&(!pooledStatic ||
            (staticCrossPreflight_.modeOf(candidateIndex) == 1u &&
             eligibleStaticPage(y) &&
             (first.model == y.model ||
              staticCrossModelPageCompatible(*first.model, *y.model)))) &&
            first.model->vb == y.model->vb &&
            first.model->ib == y.model->ib &&
            !first.model->geometry && !y.model->geometry &&
            first.gi == 0 && y.gi == 0 &&
            !first.materialRole && !y.materialRole &&
            !first.shadowRole && !y.shadowRole &&
            !first.baked && !y.baked &&
            !first.vertexOverride.valid() && !y.vertexOverride.valid() &&
            first.joints < 0 && y.joints < 0 &&
            first.morph < 0 && y.morph < 0 &&
            !first.paletteMaterials && !y.paletteMaterials &&
            (first.lodThreshold < 1 || first.lodInvert) ==
               (y.lodThreshold < 1 || y.lodInvert) &&
            first.flags == y.flags &&
            first.tint.w >= .99f && y.tint.w >= .99f &&
            (paletteSort ? paletteGroup[firstIndex] == paletteGroup[candidateIndex]
                         : materialGroup[firstIndex] == materialGroup[candidateIndex]);
    };
    const size_t mdiGroupLimit=diagnosticCpuMdiGroupCap_?
        std::min(size_t(instanceLimit_),size_t(diagnosticCpuMdiGroupCap_)):size_t(instanceLimit_);
    if(phase==1&&macroReceiverMrtPass_&&geometryMainView_&&!auxiliaryModelPass_){
        std::vector<MacroReceiverBatch> batches;
        std::vector<uint32_t> nativeOrder;
        std::array<bool,macro::maxTemporalReceiverSources> icbCovered{};
        bool hasMdi=false,hasStrata=false,hasIcb=false,valid=true;
        const bool stableMdi=allowIndirect&&!autoBatchCpu&&!cpuMdiAdaptiveEnabled_&&!groupAdaptive&&
            !paletteSort&&!staticCrossModelSort&&!modelVirtualTextureResolver_;
        if(macro::temporalReceiverBudget(sceneW_,sceneH_,order_.size())&&
           order_.size()==modelItems_.size()&&(!modelMultiDrawEnabled_||stableMdi)){
            if(gpuModelCommandsReady_){
                // The ordinary pass executes prepared groups BEFORE its
                // sorted CPU loop. Keep exactly that prefix/order; never
                // compact, repartition or replace an encoded GPU group.
                valid=!gpuEncodedBatches_.empty()&&gpuEncodedCovered_.size()==modelItems_.size()&&
                    std::none_of(gpuEncodedCovered_.begin(),gpuEncodedCovered_.end(),[](uint8_t v){return v!=0;});
                for(uint32_t ordinal=0;valid&&ordinal<gpuEncodedBatches_.size();++ordinal){
                    const auto& group=gpuEncodedBatches_[ordinal];
                    if(!canSubmitHomogeneousGpuIcbGroup(ordinal,group.items,true)){valid=false;break;}
                    for(uint32_t slot:group.items){
                        if(icbCovered[slot]){valid=false;break;}
                        icbCovered[slot]=true;
                    }
                    if(!valid)break;
                    nativeOrder.insert(nativeOrder.end(),group.items.begin(),group.items.end());
                    batches.push_back({uint32_t(group.items.size()),false,false,ordinal});
                    hasIcb=true;
                }
            }else if(!gpuEncodedCovered_.empty())valid=false;
            const auto append=[&](size_t begin,size_t end,MacroReceiverBatch batch){
                for(size_t k=begin;k<end;++k){
                    const uint32_t slot=order_[k];
                    // Do not change ordinary candidate boundaries to get
                    // around an already-covered or GPU-single item.
                    if(icbCovered[slot]||(gpuModelCommandsReady_&&slot<gpuModelSlots_.size()&&
                        gpuModelSlots_[slot]!=UINT32_MAX))return false;
                }
                nativeOrder.insert(nativeOrder.end(),order_.begin()+begin,order_.begin()+end);
                batches.push_back(batch);return true;
            };
            for(size_t i=0;valid&&i<order_.size();){
                const uint32_t firstIndex=order_[i];
                if(icbCovered[firstIndex]){++i;continue;}
                const auto& item=modelItems_[firstIndex];
                if(item.gpuIndexed.valid()){
                    if(!canSubmitStrataGpuPacket(item,item.gpuIndexed,1)||
                       !append(i,i+1,{1,false,true})){valid=false;break;}
                    hasStrata=true;++i;continue;
                }
                if(stableMdi&&order_.size()-i>=minIndirectCommands&&mdiFirstEligible(firstIndex)){
                    size_t end=i+1;
                    while(end<order_.size()&&end-i<mdiGroupLimit&&
                          mdiCompatible(firstIndex,order_[end],false))++end;
                    size_t runs=1;
                    for(size_t k=i+1;k<end&&runs<minIndirectCommands;++k)
                        if(modelItems_[order_[k-1]].prim!=modelItems_[order_[k]].prim)++runs;
                    if(end-i>=2&&runs>=minIndirectCommands){
                        if(!append(i,end,{uint32_t(end-i),true})){valid=false;break;}
                        hasMdi=true;i=end;continue;
                    }
                }
                const size_t j=directBatchEnd(i);
                if(!append(i,j,{uint32_t(j-i),false})){valid=false;break;}
                i=j;
            }
        }else valid=false;
        if(valid&&!batches.empty()&&nativeOrder.size()==order_.size()&&
           (!modelMultiDrawEnabled_||hasMdi||hasStrata||hasIcb)){
            // Never carry an encoder-local debug group across the optional
            // transaction's endPass/beginRenderTargets boundary.
            if(gpuGroup.device){gpuGroup.device->popGpuDebugGroup();gpuGroup.device=nullptr;}
            if(renderMacroReceiverMrt(*macroReceiverMrtPass_,sceneW_,sceneH_,nativeOrder,batches)){
                if(cpuStages){
                    cpuStages->totalMs+=std::chrono::duration<double,std::milli>(
                        std::chrono::steady_clock::now()-passBegin).count();
                    recordCpuMdiStageSample(size_t(phase),cpuBefore);
                }
                if(sampleModelGpu)(void)dev_->sampleModelGpuCounter(phase,false);
                return;
            }
            if(sampleModelGpu){dev_->pushGpuDebugGroup("AIVERSE Opaque Models");gpuGroup.device=dev_;}
        }
    }
    // Opt-in short diagnostic. Trace MDI training probes, not every object.
    // A missing candidate scan means one of the gates below rejected the
    // whole pass; no amount of command-packing optimization can fix that.
    static const bool traceAutoCpu = [] {
        const char* value = std::getenv("AIVERSE_BATCH_AUTO_TRACE");
        return value && std::strcmp(value, "1") == 0;
    }();
    if (traceAutoCpu && autoBatchCpu && autoCpuLearn && phase <= 1) {
        static uint32_t probes[2]{};
        const size_t lane = size_t(phase);
        if (autoCpuPermit && probes[lane]++ < 12) {
            std::fprintf(stderr,
                "[auto-cpu-gate] phase=%d items=%zu permit=%d allowed=%d "
                "multiDraw=%d adaptiveGpuFallback=%d groupAdaptive=%d "
                "renderSafe=%d indirectOff=%d supported=%d "
                "minCommands=%zu instanceLimit=%u gpuGroups=%zu\n",
                phase, order_.size(), int(autoCpuPermit), int(allowIndirect),
                int(modelMultiDrawEnabled_), int(gpuAdaptiveInstancingFallback_),
                int(groupAdaptive),
                int(renderSafe && std::strcmp(renderSafe, "1") == 0),
                int(indirectToggle && std::strcmp(indirectToggle, "off") == 0),
                int(dev_->supportsMultiDrawIndirect()), minIndirectCommands,
                instanceLimit_, gpuEncodedBatches_.size());
        }
    }
    if (traceModelPass) {
        // candidates=0 is otherwise ambiguous: it could mean no GPU MDI
        // support, an explicit safety toggle, or an adaptive ICB fallback.
        // Report the gating conditions rather than treating a sorting A/B
        // comparison as evidence of improved multi-draw submission.
        static unsigned gateSamples[5] = {};
        if (++gateSamples[size_t(phase)] == 120) {
            std::fprintf(stderr,
                "[model-mdi-gate] phase=%d allowed=%d supported=%d enabled=%d adaptive-fallback=%d render-safe=%d indirect-off=%d debug-drawcalls=%d geometry-sort=%d min-commands=%zu order=%zu\n",
                phase, int(allowIndirect), int(dev_->supportsMultiDrawIndirect()),
                int(modelMultiDrawEnabled_), int(gpuAdaptiveInstancingFallback_),
                int(renderSafe && std::strcmp(renderSafe, "1") == 0),
                int(indirectToggle && std::strcmp(indirectToggle, "off") == 0),
                int(drawCallDebug_), int(mdiGeometrySort), minIndirectCommands, order_.size());
            gateSamples[size_t(phase)] = 0;
        }
    }
    if (phase == 1 && geometryMainView_ && !auxiliaryModelPass_ &&
        !drawCallDebug_ && gpuModelCommandsReady_ && !surfaceGBufferPass_) {
        for (uint32_t ordinal=0;ordinal<gpuEncodedBatches_.size();++ordinal) {
            auto& group=gpuEncodedBatches_[ordinal];
            if (group.items.size() < 2) continue;
            if(group.fusedMacro&&!canSubmitHomogeneousGpuIcbGroup(ordinal,group.items,false)){
                ++gpuIcbRejected_;continue;
            }
            // A region/atlas revision may have swapped after compute
            // prepared this ICB. Never bind a new texture table to old
            // encoded command uniforms: fall back to per-item CPU draws.
            bool stable = group.materialResources.valid() &&
                (!(group.perCommandVt || group.perCommandPbr) ||
                 group.perCommandTickets.size() == group.items.size());
            for (size_t itemOrdinal=0;itemOrdinal<group.items.size();++itemOrdinal) {
                if (!stable) break;
                const uint32_t index=group.items[itemOrdinal];
                if (index >= modelItems_.size()||strataReservations.contains(index)) { stable=false; break; }
                const auto& item = modelItems_[index];
                if(macro::fusedMacroMaterialEnabled(*item.mat)!=group.fusedMacro){stable=false;break;}
                ModelVirtualTextureBinding current;
                const bool usesVt=resolveModelVirtualTexture(
                    *item.model,*item.mat,current);
                gfx::TextureHandle alpha;
                if(item.mat->alpha==AlphaMode::Mask)
                    alpha=resolvedMaterialAlphaCoverage(*item.model,*item.mat);
                GpuMaterialResourceBinding live;
                live.virtualTextureEnabled = usesVt;
                if (usesVt) live.virtualTexture = current;
                live.alphaCoverage = alpha;
                if (group.perCommandPbr) {
                    // prepareGpuModelDraws() has a local grouping lambda.
                    // Submission runs in a different method: repeat its
                    // exact pipeline-only contract here before using an
                    // encoded ICB with potentially changed materials.
                    const Material& frozen = group.pbrPipelineSnapshot;
                    const bool compatible = (frozen.shaderGraph ||
                                             item.mat->shaderGraph)
                        ? equivalentGpuIcbGraphPipelineMaterial(frozen,*item.mat)
                        : equivalentGpuIcbPbrPipelineMaterial(frozen,*item.mat);
                    if (!compatible) {
                        stable=false;
                        break;
                    }
                    live.pbrEnabled=true;
                    live.pbrTextures=gpuPbrSourceTextures(
                        *item.model,*item.mat,white_,black_,flatNormal_);
                    const auto u2=packGpuPbrMaterialU2(*item.mat,resolvedLinearEmissive(*item.model,*item.mat),resolvedLinearBaseColor(*item.model,*item.mat),resolvedBc5Normal(*item.model,*item.mat));
                    std::memcpy(live.pbrU2.data(),&u2,sizeof(u2));
                    if (item.mat->shaderGraph) {
                        live.graphTextureCount=uint32_t(
                            item.mat->shaderGraph->textures.size());
                        live.graphTextures=gpuGraphSourceTextures(
                            *item.model,*item.mat,white_);
                    }
                }
                const auto ticket = (group.perCommandVt || group.perCommandPbr) ?
                    group.perCommandTickets[itemOrdinal] : group.materialResources;
                if (!gpuMaterialResources_.matches(ticket,live) ||
                    (!group.perCommandVt &&
                     (!compatibleModelVirtualTextureBinding(
                          group.usesVirtualTexture,group.virtualTexture,usesVt,current) ||
                      !(alpha == group.alphaCoverage)))) {
                    stable = false;
                    break;
                }
            }
            if (!stable) { ++gpuIcbRejected_; continue; }
            // Force all inherited parent state to be bound from this group.
            // Previous direct draws may have used transient setBytes blocks.
            currentPipe_ = {};
            lastItem_ = nullptr;
            dev_->setGpuIcbUniformBinding(true);
            gpuIcbPerCommandMaterialSubmit_ = group.perCommandVt;
            macro::SurfaceRayBatchReceipt graphBatch;graphBatch.icbGroup=ordinal;
            if(macroSurfaceRayMainPass_)graphBatch.requestedIndices=macroIcbRayIndices(ordinal,group.items);
            uint8_t appliedMacro=0,screenDetail=macro::screenDetailAll;
            bool submitted = drawModelBatch(
                group.items.data(), uint32_t(group.items.size()), phase,
                false,true,false,&appliedMacro,nullptr,0,-1,&screenDetail,{},0,nullptr,
                graphBatch.requestedIndices?&graphBatch:nullptr);
            gpuIcbPerCommandMaterialSubmit_ = false;
            // Base is a valid fused ICB permutation ONLY for deliberate
            // screen-scale retreat, not after a detail shader failure.
            bool executed = submitted&&macro::gpuIcbScreenModeAllowed(
                group.fusedMacro,macroAutoDetail_,screenDetail,appliedMacro)&&
                dev_->executeGpuEncodedIndexedIcb(group.token);
            if(!executed&&graphBatch.source&&dev_->gpuHealthy()){
                // Metal's checked execute returns false before encoding the
                // token. The original, unconsumed homogeneous ICB may be
                // retried with its existing baked PBR argument permutation.
                ++macroSurfaceRayBudget_.stats.indirectFallbacks;graphBatch.clearBound();
                currentPipe_={};lastItem_=nullptr;
                submitted=drawModelBatch(group.items.data(),uint32_t(group.items.size()),phase,
                    false,true,false,&appliedMacro,nullptr,0,-1,&screenDetail);
                executed=submitted&&macro::gpuIcbScreenModeAllowed(group.fusedMacro,macroAutoDetail_,screenDetail,appliedMacro)&&
                    dev_->executeGpuEncodedIndexedIcb(group.token);
            }
            dev_->setGpuIcbUniformBinding(false);
            if (!executed) {
                if(graphBatch.source)++macroSurfaceRayBudget_.stats.drawFailures;
                ++gpuIcbExecuteFailed_;currentPipe_={};lastItem_=nullptr;
                if(!dev_->gpuHealthy()){macroSelectedCommands_.block(macro::SelectedOpaqueBlocker::InvalidCommand);return;}
                continue;
            }
            if(graphBatch.source){++macroSurfaceRayBudget_.stats.gpuIcbDraws;macroSurfaceRayBudget_.stats.batchMembers+=uint32_t(group.items.size());}
            for(size_t member=0;member<group.items.size();++member){
                const uint32_t idx=group.items[member];
                if(macroSelectedCommands_.active()){
                    const auto& item=modelItems_[idx];
                    macro::SelectedOpaqueCommand cmd;
                    cmd.kind=macro::SelectedOpaqueKind::GpuIcb;cmd.pipeline=currentPipe_;
                    cmd.vertex=item.vertexOverride.valid()?item.vertexOverride:item.model->vb;cmd.index=item.model->ib;
                    cmd.icbToken=group.token;cmd.instanceOrdinal=uint32_t(member);
                    cmd.sourceSlot=idx;cmd.owner=macro::selectedOpaqueOwner(false,idx);
                    cmd.macroMode=appliedMacro;
                    // The ICB itself cannot inherit a different tile PSO/U7.
                    // Ordinary homogeneous members may reuse their exact
                    // original GPU-selected command through a single draw.
                    // Do not guess coverage for unsupported material ABIs.
                    const auto& parent=modelItems_[group.items.front()];
                    if(!group.perCommandVt&&!group.perCommandPbr&&!group.usesVirtualTexture&&
                       !group.shaderGraph&&!group.alphaCoverage.valid()&&
                       !item.mat->shaderGraph&&item.mat->alpha==AlphaMode::Opaque&&
                       !item.displacedVertexSource&&
                       (!group.fusedMacro||macroGpuIcbMaterialEligible(item))&&
                       equivalentGpuMaterial(*parent.model,*parent.mat,*item.model,*item.mat)&&
                       idx<gpuModelSlots_.size()&&gpuModelFrame_==dev_->frameSerial()){
                        const uint32_t source=gpuModelSlots_[idx];
                        if(source<gpuModelRecords_.size()){
                            const auto& record=gpuModelRecords_[source];
                            const std::array<gfx::DrawIndexedIndirectCommand,2> alternatives{
                                record.command,record.lodAlternate};
                            if(record.enabled)
                                macro::attachIcbSourceReplay(*dev_,cmd,
                                    gpuModelCommands_.output(gpuModelFrame_,gpuModelSubmission_),
                                    source,std::span<const gfx::DrawIndexedIndirectCommand>(
                                        alternatives.data(),record.lodEnabled?2u:1u),sizeof(ModelVertex),group.fusedMacro);
                        }
                    }
                    if(graphBatch.source){
                        // attachIcbSourceReplay must validate the original
                        // argument BEFORE graph pins are published.
                        if(cmd.icbSourceReplay){
                            cmd.surfaceRay=graphBatch.members[member];cmd.surfaceRaySource=graphBatch.source;
                            cmd.surfaceRayIndexBound=gpuModelRecords_[gpuModelSlots_[idx]].command.indexCount;
                        }else macroSelectedCommands_.block(macro::SelectedOpaqueBlocker::InvalidCommand);
                    }
                    recordMacroSelectedModel(idx,phase,cmd);
                }
                // An ICB-selected occluder must also conservatively
                // invalidate the global canonical fallback stamp.
                noteMacroTileDemand(modelItems_[idx],phase,appliedMacro,true,bool(graphBatch.source));
                recordModelSubmission(modelItems_[idx],phase,
                                      ModelSubmissionKind::GpuIcb,
                                      currentPipe_);
            }
            lastItem_ = &modelItems_[group.items.back()];
            if (group.perCommandVt) ++gpuIcbPerCommandVtExecuted_;
            if (group.perCommandVt && group.mixedVtResources)
                ++gpuIcbMixedVtExecuted_;
            if (group.perCommandPbr) ++gpuIcbPerCommandPbrSubmitted_;
            if (group.perCommandPbr && group.mixedPbrResources)
                ++gpuIcbMixedPbrSubmitted_;
            if (group.shaderGraph) ++gpuIcbGraphSubmitted_;
            if (group.shaderGraph && group.mixedGraphSources)
                ++gpuIcbMixedGraphSubmitted_;
            ++gpuEncodedDrawCalls_;
            gpuEncodedCommands_ += uint32_t(group.items.size());
            ++drawCalls_;
            ++profile_.draws[size_t(phase)];
            profile_.instances[size_t(phase)] += uint32_t(group.items.size());
            for (uint32_t idx : group.items) {
                gpuEncodedCovered_[idx] = 1;
                const auto& item = modelItems_[idx];
                const uint32_t triangles = item.indexCount / 3;
                modelStats_.triangles += triangles;
                profile_.triangles[size_t(phase)] += triangles;
            }
        }
    }
    for (size_t i = 0; i < order_.size();) {
        if (phase == 1 && !aoReplayCapture_ && !gpuEncodedCovered_.empty() &&
            gpuEncodedCovered_[order_[i]]) { ++i; continue; }
        // STRATA Stage 16.3: the ONLY production source of Vulkan GPU
        // indexed cluster draws is Renderer3D, after its own model pipeline,
        // textures, lighting and single-world instance U0 are bound. A
        // successful indirect submission REPLACES (does not duplicate)
        // this exact original draw. No other pass is eligible.
        const ModelItem& strataItem=modelItems_[order_[i]];
        if(phase==1&&!strataMetalIcbRequests_.empty()&&geometryMainView_&&!auxiliaryModelPass_){
            if(submitStrataMetalIcbProbe(order_[i],phase)){++i;continue;}
            if(!dev_->gpuHealthy())return;
        }
        const auto& packet=phase==0
            ? (auxiliaryModelPass_ ? strataItem.gpuSpotShadowIndexed
                                   : strataItem.gpuShadowIndexed)
            : ((phase==1 && !geometryMainView_)
                ? strataItem.gpuReflectionIndexed
                : strataItem.gpuIndexed);
        if(packet.valid()&&!aoReplayCapture_){
            ++modelStats_.strataGpuCandidates;
            const bool eligible=canSubmitStrataGpuPacket(strataItem,packet,phase);
            uint8_t strataMacro=0;
            macro::SelectedOpaqueCommand cmd;
            const uint32_t graphBound=eligible&&macroSurfaceRayMainPass_&&strataItem.mat&&strataItem.mat->macroSurfaceRay?
                macroStrataRayBound(strataItem,packet):0;
            if(eligible && drawModelBatch(&order_[i],1,phase,false,false,false,&strataMacro,
                    nullptr,0,-1,nullptr,{},graphBound,&cmd)){
                if(dev_->drawIndexedIndirect(packet.commands,0,
                        packet.commandCapacity,
                        sizeof(gfx::DrawIndexedIndirectCommand))){
                    // GPU selected cluster count is unknown until completion;
                    // the source primitive bound is only a conservative demand.
                    if(cmd.surfaceRay)++macroSurfaceRayBudget_.stats.strataGpuDraws;
                    if(macroSelectedCommands_.active()){
                        cmd.kind=macro::SelectedOpaqueKind::StrataIndirect;cmd.pipeline=currentPipe_;
                        cmd.vertex=strataItem.vertexOverride.valid()?strataItem.vertexOverride:strataItem.model->vb;
                        cmd.index=strataItem.model->ib;cmd.gpuArguments=packet.commands;
                        cmd.gpuDrawCount=packet.commandCapacity;cmd.gpuStride=sizeof(gfx::DrawIndexedIndirectCommand);
                        cmd.macroMode=strataMacro;
                        recordMacroSelectedModel(order_[i],phase,cmd);
                    }
                    noteMacroTileDemand(strataItem,phase,strataMacro,true,bool(cmd.surfaceRay));
                    recordModelSubmission(strataItem,phase,ModelSubmissionKind::GpuIndirect,currentPipe_);
                    lastItem_=&strataItem;
                    ++modelStats_.strataGpuSubmitted;
                    if(packet.pass==GpuIndexedPass::SunShadow)++modelStats_.strataGpuSunShadowSubmitted;
                    if(packet.pass==GpuIndexedPass::SpotShadow)++modelStats_.strataGpuSpotShadowSubmitted;
                    if(packet.pass==GpuIndexedPass::PlanarReflection)++modelStats_.strataGpuReflectionSubmitted;
                    ++drawCalls_;
                    ++profile_.draws[size_t(phase)];
                    ++profile_.instances[size_t(phase)];
                    // GPU culling has an unknown number of triangles until
                    // completion. Do not claim a CPU triangle count here.
                    ++i;
                    continue; // exclusive: original Legacy draw skipped
                }
                if(cmd.surfaceRay){
                    ++macroSurfaceRayBudget_.stats.drawFailures;currentPipe_={};lastItem_=nullptr;
                }
            }
            ++modelStats_.strataGpuRejected;
            ++modelStats_.strataGpuFallbackDraws;
            // The original source item is still in order_ and reaches the
            // ordinary Renderer3D path below, with identical material state.
        }
        // Keep one-draw-per-primitive GPU-authoring limited to the legacy
        // static path. Dynamic rigid models only use GPU ICB in batches of 2+;
        // otherwise conventional instancing remains cheaper and preserves
        // the original fallback behavior.
        const uint32_t modelIndex = order_[i];
        // Adaptive GPU ICB is a whole-path decision: never replace
        // undersized ICB groups with GPU single draws, otherwise the supposedly
        // disabled GPU path still incurs compute+per-draw API overhead.
        static const bool adaptiveGpuIcbFallback = [] {
            const char* flag = std::getenv("AIVERSE_GPU_ICB_ADAPTIVE");
            const char* autoFlag = std::getenv("AIVERSE_BATCH_AUTO");
            return (flag && std::strcmp(flag, "1") == 0) ||
                   (autoFlag && std::strcmp(autoFlag, "1") == 0);
        }();
        const auto& lodItem=modelItems_[modelIndex];
        if (lodItem.gpuLodFadeWidth>0 && !adaptiveGpuIcbFallback && !aoMotionRasterPass_ &&
            !aoReplayCapture_ && phase==1 && geometryMainView_ && !auxiliaryModelPass_ &&
            gpuModelCommandsReady_ && !drawCallDebug_ && !macroSelectedCommands_.active() &&
            modelIndex<gpuModelSlots_.size() && gpuModelSlots_[modelIndex]!=UINT32_MAX) {
            const size_t slot=gpuModelSlots_[modelIndex];
            const size_t commands=lodItem.gpuLodPart ? 1 : 2;
            const auto args=gpuModelCommands_.output(gpuModelFrame_,gpuModelSubmission_);
            if(gpuHiZEarly_.valid()){
                auto* runs=gpuModelCommands_.lodRuns(gpuModelFrame_,gpuModelSubmission_);
                if(runs && runs->early){
                    size_t consumed=0;
                    for(uint32_t page=0;page<runs->pages.size();++page){
                        const auto& range=runs->pages[page];
                        if(runs->items[range.begin]!=modelIndex)continue;
                        const auto size=range.end-range.begin;
                        if(size<=order_.size()-i &&
                           std::equal(runs->items.begin()+range.begin,runs->items.begin()+range.end,order_.begin()+i) &&
                           drawOrderedLod(*runs,page,false))consumed=size;
                        break;
                    }
                    if(consumed){i+=consumed;continue;}
                }
            }
            if (const size_t run=submitGpuLodRun(std::span(order_).subspan(i),{},gpuHiZEarly_,args)) {
                i+=run;
                continue;
            }
            if (slot+commands<=gpuModelRecords_.size() && args.valid() &&
                drawModelBatch(&modelIndex,1,phase,false)) {
                const bool partition=lodItem.mat->alpha==AlphaMode::Opaque && !lodItem.outline.w;
                const GpuOcclusionSpan span{modelIndex,uint32_t(slot),commands==2 ? 3u : 1u};
                const auto result=span.submit(partition?gpuHiZEarly_:gfx::BufferHandle{},args,
                    [&](auto buffer,size_t offset){return dev_->drawIndexedGpuIndirect(buffer,offset);});
                const auto encoded=GpuOcclusionSpan::count(result.issued);
                drawCalls_+=encoded;
                profile_.draws[size_t(phase)]+=encoded;
                if (result.issued==span.mask) {
                    if (result.partitioned)
                        gpuHiZReplay_.push_back({modelIndex,span.slot,result.partitioned});
                    recordModelSubmission(lodItem,phase,ModelSubmissionKind::GpuIndirect,currentPipe_);
                    lastItem_=&lodItem;
                    ++gpuModelDrawn_;
                    ++i;
                    continue;
                }
                // Failed original indirect draw: rebind the CPU fallback,
                // which covers the whole settled object or this fade half.
                currentPipe_={};lastItem_=nullptr;
            }
        }
        // The compact stream has the original slot order. Only consume a
        // complete, homogeneous block when sorting retained that same order.
        constexpr uint32_t batch=GpuOcclusionSpan::batchSize;
        if(gpuHiZEarly_.valid() && phase==1 && !adaptiveGpuIcbFallback && !aoMotionRasterPass_ &&
           !aoReplayCapture_ && geometryMainView_ && !auxiliaryModelPass_ && modelMultiDrawEnabled_ &&
           !macroSelectedCommands_.active() && modelIndex<gpuModelSlots_.size() &&
           gpuHiZ_.packed(gpuModelSlots_[modelIndex]) && i+batch<=order_.size() &&
           !lodItem.mat->shaderGraph && lodItem.mat->alpha==AlphaMode::Opaque &&
           !macro::fusedMacroMaterialEnabled(*lodItem.mat)){
            const uint32_t slot=gpuModelSlots_[modelIndex];
            bool compatible=true;
            for(uint32_t k=0;k<batch;++k){
                const auto idx=order_[i+k];
                const auto& item=modelItems_[idx];
                if(idx!=modelIndex+k || gpuModelSlots_[idx]!=slot+k || item.gpuLodAvailable ||
                   item.gpuLodFadeWidth>0 || !(item.flags&kDrawStatic) || item.outline.w ||
                   item.mat!=lodItem.mat || item.model!=lodItem.model || item.prim!=lodItem.prim ||
                   item.firstIndex!=lodItem.firstIndex || item.indexCount!=lodItem.indexCount ||
                   !sameBatch(modelIndex,idx)){compatible=false;break;}
            }
            uint8_t mode=0;
            if(compatible && drawModelBatch(order_.data()+i,batch,1,false,true,false,&mode) &&
               !mode && gpuHiZ_.drawPacked(*dev_,gpuHiZEarly_,slot)){
                gpuHiZReplay_.push_back({modelIndex,slot,GpuOcclusionSpan::batchMask});
                for(uint32_t k=0;k<batch;++k){
                    const auto& item=modelItems_[modelIndex+k];
                    noteMacroTileDemand(item,phase,0,true);
                    recordModelSubmission(item,phase,ModelSubmissionKind::GpuIndirect,currentPipe_);
                }
                lastItem_=&lodItem;
                gpuModelDrawn_+=batch;
                ++drawCalls_;++profile_.draws[1];
                profile_.instances[1]+=batch;
                const auto triangles=batch*(lodItem.indexCount/3);
                profile_.triangles[1]+=triangles;modelStats_.triangles+=triangles;
                i+=batch;
                continue;
            }
        }
        uint8_t gpuIndirectMacro=0;
        if (lodItem.gpuLodFadeWidth<=0 && !adaptiveGpuIcbFallback && !aoMotionRasterPass_ && !aoReplayCapture_ &&
            phase == 1 && modelMultiDrawEnabled_ && geometryMainView_ &&
            !auxiliaryModelPass_ && gpuModelCommandsReady_ && !drawCallDebug_ &&
            modelIndex < gpuModelSlots_.size() &&
            gpuModelSlots_[modelIndex] != UINT32_MAX &&
            (modelItems_[modelIndex].flags & kDrawStatic) &&
            drawModelBatch(&modelIndex, 1, phase, false,false,false,&gpuIndirectMacro)) {
            const auto& candidate=modelItems_[modelIndex];
            const bool partition=gpuHiZEarly_.valid() && !gpuIndirectMacro &&
                !candidate.mat->shaderGraph &&
                candidate.mat->alpha==AlphaMode::Opaque && !candidate.outline.w;
            if (dev_->drawIndexedGpuIndirect(
                    partition ? gpuHiZEarly_ : gpuModelCommands_.output(gpuModelFrame_, gpuModelSubmission_),
                    size_t(gpuModelSlots_[modelIndex]) * sizeof(gfx::DrawIndexedIndirectCommand))) {
                if(partition)gpuHiZReplay_.push_back({modelIndex,gpuModelSlots_[modelIndex],1u});
                const ModelItem& item = modelItems_[modelIndex];
                if(macroSelectedCommands_.active()){
                    macro::SelectedOpaqueCommand cmd;
                    cmd.kind=macro::SelectedOpaqueKind::GpuIndirect;cmd.pipeline=currentPipe_;
                    cmd.vertex=item.vertexOverride.valid()?item.vertexOverride:item.model->vb;cmd.index=item.model->ib;
                    cmd.gpuArguments=gpuModelCommands_.output(gpuModelFrame_,gpuModelSubmission_);
                    cmd.gpuOffset=size_t(gpuModelSlots_[modelIndex])*sizeof(gfx::DrawIndexedIndirectCommand);
                    cmd.gpuDrawCount=1;cmd.gpuStride=sizeof(gfx::DrawIndexedIndirectCommand);
                    cmd.macroMode=gpuIndirectMacro;
                    recordMacroSelectedModel(modelIndex,phase,cmd);
                }
                noteMacroTileDemand(item,phase,gpuIndirectMacro,true);
                recordModelSubmission(item,phase,
                    ModelSubmissionKind::GpuIndirect,currentPipe_);
                lastItem_ = &item;
                ++gpuModelDrawn_;
                ++drawCalls_;
                ++profile_.draws[size_t(phase)];
                ++profile_.instances[size_t(phase)];
                const uint32_t triangles = item.indexCount / 3;
                profile_.triangles[size_t(phase)] += triangles;
                modelStats_.triangles += triangles;
                ++i;
                continue;
            }
        }
        // Try MDI before conventional instancing, only when every command can
        // legally inherit the SAME uniforms/textures and rigid transform.
        // Draw-call colour mode uses one colour per indirect submission.
        // Adaptive fallback only changes the static pooled subgroup. Other
        // ordinary MDI candidates (including dynamic and nonpooled models)
        // retain their existing selection logic.
        const bool preferInstancing = cpuMdiAdaptiveEnabled_ &&
            staticCrossPreflight_.modeOf(order_[i]) == 2u;
        if (allowIndirect && !preferInstancing &&
            order_.size() - i >= minIndirectCommands) {
            ++modelStats_.mdiScans;
            const auto scanBegin = std::chrono::steady_clock::now();
            bool cpuScanRecorded = false;
            if (cpuStages) ++cpuStages->candidateScans;
            ++mdiCandidates;
            const uint32_t firstIndex = order_[i];
            const auto& first = modelItems_[firstIndex];
            const bool firstEligible=mdiFirstEligible(firstIndex);
            const bool pooledStatic=staticCrossModelSort&&staticCrossPreflight_.modeOf(firstIndex)==1u;
            // Do not reorder translucent parts or geometry-cluster selections.
            if (firstEligible) {
                size_t end = i + 1;
                while (end < order_.size() && end - i < mdiGroupLimit) {
                    const uint32_t candidate = order_[end];
                    if (!mdiCompatible(firstIndex,candidate,pooledStatic)) {
                        const auto& y = modelItems_[candidate];
                        if (first.model->vb != y.model->vb ||
                            first.model->ib != y.model->ib)
                            ++modelStats_.mdiGeometryBreaks;
                        else if (paletteSort
                            ? paletteGroup[firstIndex] != paletteGroup[candidate]
                            : materialGroup[firstIndex] != materialGroup[candidate])
                            ++modelStats_.mdiMaterialBreaks;
                        else ++modelStats_.mdiStateBreaks;
                        break;
                    }
                    ++end;
                }
                if (traceModelPass)
                    mdiScanMs += std::chrono::duration<double, std::milli>(
                        std::chrono::steady_clock::now() - scanBegin).count();
                if (end - i >= 2) {
                    // Count consecutive primitive runs before allocating a command
                    // vector or preparing a pipeline. Repeated instances of one
                    // primitive are only ONE indirect command.
                    const bool measureAdaptive = cpuMdiAdaptiveEnabled_ && pooledStatic;
                    size_t runs = 1;
                    for (size_t k = i + 1;
                         k < end && (measureAdaptive || runs < minIndirectCommands);
                         ++k)
                        if (modelItems_[order_[k - 1]].prim != modelItems_[order_[k]].prim)
                            ++runs;
                    // With group-adaptive selection, reject MDI groups
                    // consisting mostly of repeated identical primitives.
                    // Instancing then avoids ICB setup and GPU command work.
                    if (runs >= minIndirectCommands &&
                        (!groupAdaptive || shouldUseCpuMultiDraw(
                            uint32_t(end - i), uint32_t(runs),
                            uint32_t(minIndirectCommands)))) {
                        // The run search and threshold decision are selection
                        // work, never part of indirect command packing time.
                        if (cpuStages) {
                            cpuStages->candidateScanMs += std::chrono::duration<double, std::milli>(
                                std::chrono::steady_clock::now() - scanBegin).count();
                            cpuScanRecorded = true;
                        }
                        const auto attemptBegin = std::chrono::steady_clock::now();
                        const uint64_t submissionsBefore =
                            measureAdaptive ? modelStats_.multiDrawSubmissions : 0;
                        const bool accepted = drawModelIndirectBatch(
                            order_.data() + i, uint32_t(end - i), phase, paletteSort);
                        if (measureAdaptive) {
                            // CPU wall-clock includes compatible-run scan,
                            // command packing, pipeline bindings and the GPU
                            // submission API, not actual GPU elapsed time.
                            // Failed submissions still teach the policy that
                            // costly attempts should be avoided on most frames.
                            const auto elapsedUs =
                                std::chrono::duration<double, std::micro>(
                                    std::chrono::steady_clock::now() - scanBegin).count();
                            const bool submitted =
                                modelStats_.multiDrawSubmissions > submissionsBefore;
                            // The pass-wide aggregate is diagnostic only.
                            // Admission is controlled by the source page's
                            // own shadow/opaque EMA, never another page.
                            cpuMdiAdaptive_[size_t(phase)].observe(
                                elapsedUs, uint32_t(runs), submitted);
                            if (CpuMdiPageEntry* entry =
                                    cpuMdiPageEntry(*first.model))
                                entry->byPass[size_t(phase)].observe(
                                    elapsedUs, uint32_t(runs), submitted);
                            ++modelStats_.staticCrossModelAdaptiveMeasuredAttempts;
                        }
                        if (traceModelPass) {
                            const double elapsed = std::chrono::duration<double, std::milli>(
                                std::chrono::steady_clock::now() - attemptBegin).count();
                            mdiAttemptMs += elapsed;
                            if (accepted) mdiAcceptedMs += elapsed;
                            else mdiRejectedMs += elapsed;
                        }
                        if (accepted) {
                            ++mdiAccepted;
                            ++submittedBatches;
                            ++submittedInstanced;
                            submittedItems += end - i;
                            i = end; continue;
                        }
                        ++mdiRejected;
                        ++modelStats_.mdiFailed;
                    } else {
                        ++mdiBelowThreshold;
                        ++modelStats_.mdiBelowThreshold;
                    }
                } else {
                    ++mdiShort;
                    ++modelStats_.mdiShort;
                }
            } else {
                ++modelStats_.mdiIneligible;
                // Exclusive attribution for the first rejected candidate
                // in this run. These count scan attempts, not unique models.
                if (first.model->geometry) ++modelStats_.mdiIneligibleGeometry;
                else if (first.gi != 0 || first.baked) ++modelStats_.mdiIneligibleLighting;
                else if (first.materialRole || first.shadowRole || first.paletteMaterials)
                    ++modelStats_.mdiIneligibleMaterial;
                else if (first.joints >= 0 || first.morph >= 0)
                    ++modelStats_.mdiIneligibleDeform;
                else ++modelStats_.mdiIneligibleAlpha;
            }
            if (cpuStages && !cpuScanRecorded) {
                cpuStages->candidateScanMs += std::chrono::duration<double, std::milli>(
                    std::chrono::steady_clock::now() - scanBegin).count();
            }
        }
        const size_t j=directBatchEnd(i);
        drawGeometryBatch(order_.data() + i, uint32_t(j - i), phase);
        ++submittedBatches;
        submittedInstanced += j - i > 1 ? 1u : 0u;
        submittedItems += j - i;
        i = j;
    }
    if (autoCpuLearn) {
        // One sample per completed phase. Only credit MDI if the backend
        // actually submitted it; otherwise fallbacks must not teach the
        // scheduler that indirect encoding was the measured path.
        const bool mdiSubmitted = modelStats_.multiDrawSubmissions > cpuMdiBefore;
        if (autoCpuPermit && !mdiSubmitted) {
            autoCpuBatch_.recordNoSubmission(size_t(phase), order_.size());
        } else {
            const double cpuMs = std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - passBegin).count();
            autoCpuBatch_.observe(size_t(phase), order_.size(),
                                  autoCpuPermit, cpuMs);
            // Explicitly opt-in cost audit: record comparable wall boundaries
            // for CPU AUTO decisions, not GPU time or actor. Existing stage
            // profiling already accounts for the same passBegin boundary.
            static const bool traceAutoCosts = [] {
                const char* flag = std::getenv("AIVERSE_BATCH_AUTO_COST_TRACE");
                return flag && std::strcmp(flag, "1") == 0;
            }();
            if (traceAutoCosts) {
                static uint32_t printed[2][2]{};
                const size_t lane = size_t(phase);
                const size_t mode = mdiSubmitted ? 1u : 0u;
                if (lane < 2 && printed[lane][mode]++ < 24) {
                    const auto& learned =
                        autoCpuBatch_.lanes[lane][AutoCpuBatchPolicy::bucket(order_.size())];
                    std::fprintf(stderr,
                        "[auto-cpu-cost] phase=%zu mode=%s items=%zu "
                        "wall_ms=%.5f "
                        "submissions=%llu direct_ewma_ms=%.5f mdi_ewma_ms=%.5f "
                        "direct_samples=%u mdi_samples=%u opportunities=%u\n",
                        lane, mdiSubmitted ? "mdi" : "direct", order_.size(),
                        cpuMs,
                        (unsigned long long)(modelStats_.multiDrawSubmissions-cpuMdiBefore),
                        learned.directMs, learned.mdiMs,
                        learned.directSamples, learned.mdiSamples, learned.opportunities);
                }
            }
        }
    }
    if (cpuStages) {
        cpuStages->totalMs += std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - passBegin).count();
        recordCpuMdiStageSample(size_t(phase), cpuBefore);
    }
    if (sampleMdiTransfers) {
        const size_t pass = size_t(phase); // only 0 (shadow) or 1 (main opaque)
        const gfx::BufferUpdateStats transferAfter = indirectBufferUpdateStats();
        // A replaced buffer cannot be compared with the previous handle's
        // lifetime stats. No GPU readback is needed for this identity guard.
        if ((!transferHandleBefore.valid() ||
             transferHandleBefore == indirectCommands_) &&
            transferAfter.available) {
            const auto delta = gfx::bufferUpdateCounterDelta(
                transferBefore, transferAfter);
            if (delta.available) {
                gfx::accumulateBufferUpdateCounters(
                    modelStats_.mdiBackendPassTransfers[pass], delta);
                ++modelStats_.mdiBackendPassSamples[pass];
            }
        }
    }
    if (traceModelPass) {
        struct Totals {
            uint32_t passes = 0;
            double select = 0, sort = 0, draw = 0, scan = 0, attempt = 0, acceptedMs = 0, rejectedMs = 0;
            uint64_t candidates = 0, accepted = 0, rejected = 0, shortGroups = 0, belowThreshold = 0;
        };
        static Totals totals[2][5] = {};
        struct SubmissionTotals {
            uint64_t batches = 0, instanced = 0, items = 0;
        };
        static SubmissionTotals submissions[2][5] = {};
        const int mode = modelMultiDrawEnabled_ ? 1 : 0;
        auto& t = totals[mode][phase];
        auto& st = submissions[mode][phase];
        st.batches += submittedBatches;
        st.instanced += submittedInstanced;
        st.items += submittedItems;
        const auto ms = [](auto a, auto b) {
            return std::chrono::duration<double, std::milli>(b - a).count();
        };
        t.select += ms(passBegin, afterSelect);
        t.sort += ms(afterSelect, afterSort);
        t.draw += ms(afterSort, std::chrono::steady_clock::now());
        t.scan += mdiScanMs;
        t.attempt += mdiAttemptMs;
        t.acceptedMs += mdiAcceptedMs;
        t.rejectedMs += mdiRejectedMs;
        t.belowThreshold += mdiBelowThreshold;
        t.candidates += mdiCandidates;
        t.accepted += mdiAccepted;
        t.rejected += mdiRejected;
        t.shortGroups += mdiShort;
        if (++t.passes == 120) {
            std::fprintf(stderr,
                "[model-batch] mode=%s phase=%d avg/120 select=%.4f sort=%.4f draw=%.4f scan=%.4f attempt=%.4f acceptedMs=%.4f rejectedMs=%.4f ms candidates=%.1f accepted=%.1f rejected=%.1f belowThreshold=%.1f short=%.1f /pass\n",
                mode ? "ON" : "OFF", phase,
                t.select / t.passes, t.sort / t.passes, t.draw / t.passes,
                t.scan / t.passes, t.attempt / t.passes,
                t.acceptedMs / t.passes, t.rejectedMs / t.passes,
                double(t.candidates) / t.passes, double(t.accepted) / t.passes,
                double(t.rejected) / t.passes, double(t.belowThreshold) / t.passes,
                double(t.shortGroups) / t.passes);
            std::fprintf(stderr,
                "[model-batch-submissions] mode=%s phase=%d avg/120 batches=%.1f instanced=%.1f items=%.1f avg-items-per-batch=%.2f\n",
                mode ? "ON" : "OFF", phase,
                double(st.batches) / t.passes, double(st.instanced) / t.passes,
                double(st.items) / t.passes,
                st.batches ? double(st.items) / double(st.batches) : 0.0);
            st = {};
            t = {};
        }
    }
    if (sampleModelGpu) (void)dev_->sampleModelGpuCounter(phase, false);
}

void Renderer3D::prepareOcclusion() {
    ProfileTimer timer(profiling_?&profile_.occlusionMs:nullptr);
    geometryOcclusion_.clear(dev_->info().clipDepthZeroToOne);
    uint32_t budget = 8192;
    for (const auto& it : modelItems_) {
        if (!budget) break;
        if (actorReveal.w > 0 && (it.flags & kDrawActorReveal)) continue; // cutaway cannot occlude the actor on CPU
        if (!it.inView || !it.geometry.occluder || !it.model->geometry || it.joints >= 0 || it.baked || it.morph >= 0 ||
            it.mat->alpha != AlphaMode::Opaque || it.mat->transparent || it.mat->shaderGraph ||
            it.tint.w < 1 || it.dissolve > 0 || transparentItem(it.flags)) continue;
        const auto clip=viewProj_*it.world;
        for (const auto& t : it.model->geometry->occluders[it.geometryPrimitive]) {
            geometryOcclusion_.triangle(clip, t, it.mat->doubleSided);
            ++geometryStats_.occluderTriangles;
            if (!--budget) break;
        }
    }
}
void Renderer3D::drawGeometryBatch(const uint32_t* items, uint32_t count, int phase) {
    auto& it = modelItems_[items[0]];
    const bool shadow=phase==0;
    const bool selected=shadow?it.geometry.shadowClusters:(phase==1&&geometryMainView_&&it.geometry.clusters);
    const bool eligible = count == 1 && !it.vertexOverride.valid() && selected && it.indexCount >= 6144 && !it.mat->shaderGraph && it.model->geometry &&
        it.joints < 0 && !it.baked && it.morph < 0 && it.outline.w == 0 && it.dissolve == 0;
    if (!eligible) { drawModelBatch(items,count,phase); return; }
    const auto& clusters = it.model->geometry->primitives[it.geometryPrimitive];
    if (clusters.empty() || clusters.size() > 8192 || geometryStats_.clustersTested + clusters.size() > 16384) { drawModelBatch(items,count,phase); return; }
    const mat4 clip = (shadow?lightViewProj_:viewProj_) * it.world;
    const auto first = it.firstIndex, indices = it.indexCount;
    auto& runs=geometryRuns_;runs.clear();
    uint32_t culled = 0, reduced = 0;
    for (const auto& c : clusters) {
        ++geometryStats_.clustersTested;
        if (!geometryBoxVisible(clip,c.min,c.max) || (!shadow && it.geometry.occlusion && geometryOcclusion_.hidden(clip,c.min,c.max))) {
            ++culled; continue;
        }
        // The occlusion buffer contains source triangles, so an occluder must render exact geometry.
        const bool coarse = (!it.geometry.occluder||shadow) && (!shadow||it.mat->alpha==AlphaMode::Opaque) && c.coarseCount <= c.indexCount &&
            geometryErrorPixels(clip,c.min,c.max,c.error,shadow?geometryShadowSize_:sceneW_,shadow?geometryShadowSize_:sceneH_,dev_->info().clipDepthZeroToOne) <= (shadow?it.geometry.shadowErrorPixels:it.geometry.errorPixels);
        if (coarse&&c.coarseCount<c.indexCount) ++reduced;
        const auto begin = coarse ? c.coarseFirst : c.firstIndex, length = coarse ? c.coarseCount : c.indexCount;
        if (!runs.empty() && runs.back().first + runs.back().second == begin) runs.back().second += length;
        else runs.push_back({begin,length});
    }
    // CPU-driven splits must save enough vertex work to pay for additional draws.
    uint64_t selectedIndices=0;for(auto run:runs)selectedIndices+=run.second;
    const uint64_t extraDrawCost=runs.empty()?0:uint64_t(runs.size()-1)*12288;
    if (runs.size()>4 || (!culled&&!reduced) || (!runs.empty()&&selectedIndices+extraDrawCost>=indices)) { drawModelBatch(items,count,phase); return; }
    geometryStats_.clustersCulled += culled; geometryStats_.coarseClusters += reduced;
    for (auto [begin,length] : runs) { it.firstIndex = begin; it.indexCount = length; drawModelBatch(items,count,phase); }
    it.firstIndex = first; it.indexCount = indices;
}

} // namespace aiverse::render
