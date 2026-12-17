#include "CompositeMesh.h"
#include "Renderer3D.h"
#include "RtScene.h"
#include "StaticModelCachePolicy.h"
#include "SunShadowReceiverFeedback.h"
#include "VirtualShadowLocalFeedback.h"
#include "SunShadowCasterPages.h"
#include "VirtualShadowLocalCasterPages.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <limits>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

namespace aiverse::render {

namespace {
constexpr float kPi = 3.14159265358979f;

// Freeze exactly the sampled Mask state of the actual selected
// Renderer3D material, with no borrowed Material pointers in provenance.
void fillModelMaskProvenance(
        Renderer3D::ModelViewPrimitive& result,
        const Model& model,const Material& material) {
    result.maskedMaterial=material.alpha==AlphaMode::Mask;
    if(!result.maskedMaterial)return;
    result.maskBaseTexture=resolvedMaterialTexture(model,material,&Material::baseTex);
    result.maskAlpha=material.baseColor.w;
    result.maskCutoff=material.alphaCutoff;
    result.maskUvOffset=material.uvOffset;
    result.maskUvScale=material.uvScale;
    result.maskUvRotation=material.uvRotation;
    result.maskVertexColors=material.vertexColors;
}
} // namespace

// A view records the primitives it selected and the commands it actually encoded.
// Both snapshots expire with the submission queue at beginScene.
// GPU-TWIN: exempt — optional command diagnostics and sparse cache ownership.
// SIMD: exempt — per-draw metadata and resource lifetime checks.
Renderer3D::ModelViewProvenance Renderer3D::modelViewProvenance(
        const Model& source) const {
    ModelViewProvenance snapshot;
    snapshot.frameSerial=dev_?dev_->frameSerial():0;
    snapshot.complete=snapshot.frameSerial!=0;
    for(const auto& it:modelItems_) {
        if(it.model!=&source)continue;
        snapshot.hasModel=true;
        // Provenance is built from Renderer3D's own selected ModelItems,
        // after its actual per-node LOD/culling/material batching choices,
        // not from a duplicate simulation of those algorithms.
        const bool candidate=it.inView && it.tint.w>0.f &&
                             it.shadowRole!=2 && it.materialRole!=1;
        if(!candidate)continue;
        ModelViewPrimitive primitive;
        primitive.model=&source;
        primitive.nodeIndex=it.nodeIndex;
        primitive.meshIndex=it.meshIndex;
        primitive.drawInvocation=it.drawInvocation;
        primitive.primitiveIndex=it.primitiveIndex;
        primitive.firstIndex=it.firstIndex;
        primitive.indexCount=it.indexCount;
        primitive.vertexOverride=it.vertexOverride;
        primitive.vertexOverrideCount=it.vertexOverrideCount;
        primitive.visible=it.inView;
        primitive.colourCandidate=candidate;
        primitive.gpuLodConditional=it.gpuLodAvailable;
        primitive.lodFade=it.lodThreshold<1.f || it.lodInvert;
        primitive.alternativeMeshLod=
            it.nodeIndex>=source.nodes.size() ||
            source.nodes[it.nodeIndex].mesh!=int(it.meshIndex);
        primitive.batched=it.materialRole!=0 ||
                          it.primitiveIndex==UINT32_MAX;
        primitive.skinning=it.joints>=0;
        primitive.baked=it.baked;
        primitive.shaderVertexOffset=it.displacedVertexSource;
        primitive.translucent=alphaBlended(it.mat->alpha) ||
            it.mat->transparent || it.tint.w<0.99f ||
            (it.flags & kDrawTransparent) != 0;
        primitive.customGpuStream=it.vertexOverride.valid();
        fillModelMaskProvenance(primitive,*it.model,*it.mat);
        primitive.world=it.world;
        if(primitive.gpuLodConditional || primitive.lodFade ||
           primitive.alternativeMeshLod || primitive.batched ||
           primitive.shaderVertexOffset || primitive.baked ||
           primitive.translucent)
            snapshot.complete=false;
        snapshot.primitives.push_back(primitive);
    }
    if(snapshot.primitives.empty())snapshot.complete=false;
    return snapshot;
}

Renderer3D::ModelSubmissionProvenance Renderer3D::modelSubmissionProvenance(
        const Model& source) const {
    ModelSubmissionProvenance result;
    result.frameSerial=dev_?dev_->frameSerial():0;
    bool tracked=false;
    for(std::size_t i=0;i<trackedModelCount_;++i)
        tracked |= trackedModels_[i]==&source;
    if(!tracked || !result.frameSerial)return result;
    result.mainPassEncoded=modelSubmissionMainEncoded_;
    result.truncated=modelSubmissionTruncated_;
    for(const auto& command:modelSubmitted_)
        if(command.source.model==&source)
            result.commands.push_back(command);
    return result;
}

void Renderer3D::recordModelSubmission(
        const ModelItem& it,int phase,ModelSubmissionKind kind,
        gfx::PipelineHandle pipeline) {
    bool tracked=false;
    for(std::size_t i=0;i<trackedModelCount_;++i)
        tracked |= trackedModels_[i]==it.model;
    if(!tracked || !geometryMainView_ ||
       (phase!=1 && phase!=2 && phase!=4))return;
    if(modelSubmitted_.size()>=4096u) {
        modelSubmissionTruncated_=true;
        return;
    }
    ModelSubmittedPrimitive out;
    auto& p=out.source;
    p.model=it.model;
    p.nodeIndex=it.nodeIndex;
    p.meshIndex=it.meshIndex;
    p.primitiveIndex=it.primitiveIndex;
    p.drawInvocation=it.drawInvocation;
    p.firstIndex=it.firstIndex;
    p.indexCount=it.indexCount;
    p.vertexOverride=it.vertexOverride;
    p.vertexOverrideCount=it.vertexOverrideCount;
    p.visible=it.inView;
    p.colourCandidate=phase==1 && it.inView;
    p.gpuLodConditional=it.gpuLodAvailable;
    p.lodFade=it.lodThreshold<1.f || it.lodInvert;
    p.alternativeMeshLod=
        it.nodeIndex>=it.model->nodes.size() ||
        it.model->nodes[it.nodeIndex].mesh!=int(it.meshIndex);
    p.batched=it.materialRole!=0 || it.primitiveIndex==UINT32_MAX;
    p.skinning=it.joints>=0;
    p.baked=it.baked;
    p.shaderVertexOffset=it.displacedVertexSource;
    p.translucent=alphaBlended(it.mat->alpha) ||
        it.mat->transparent || it.tint.w<0.99f ||
        (it.flags & kDrawTransparent) != 0;
    p.customGpuStream=it.vertexOverride.valid();
    fillModelMaskProvenance(p,*it.model,*it.mat);
    p.world=it.world;
    out.phase=uint8_t(phase);
    out.kind=kind;
    out.pipeline=pipeline;
    modelSubmitted_.push_back(std::move(out));
}

// Cache entries and persistent GPU handles outlive a view. Only their
// existing revision, invalidation and retirement rules may release them.
void Renderer3D::recordPersistentModel(const ModelDraw& d) {
    if (!persistentSceneEnabled_ || !d.persistentId || !d.model) return;
    GpuSceneRecord record{};
    std::memcpy(record.world, d.world.m, sizeof(record.world));
    const auto& lo = d.model->boundsMin;
    const auto& hi = d.model->boundsMax;
    const float offset=std::isfinite(d.maxVertexOffsetMetres) ?
        std::clamp(d.maxVertexOffsetMetres,0.0f,10.0f) : 0.0f;
    record.boundsMin[0] = lo.x-offset; record.boundsMin[1] = lo.y-offset; record.boundsMin[2] = lo.z-offset;
    record.boundsMax[0] = hi.x+offset; record.boundsMax[1] = hi.y+offset; record.boundsMax[2] = hi.z+offset;
    record.geometry = d.model->vb.id;
    record.material = d.model->ib.id;
    record.flags = d.flags;
    auto it = persistentIds_.find(d.persistentId);
    if (it == persistentIds_.end()) {
        const auto handle = persistentScene_.insert(record);
        if (handle.valid())
            persistentIds_.emplace(d.persistentId, PersistentEntry{handle, persistentSceneEpoch_});
    } else {
        it->second.seen = persistentSceneEpoch_;
        persistentScene_.update(it->second.handle, record);
    }
}

void Renderer3D::syncPersistentModels() {
    if (!persistentSceneEnabled_ || !dev_) return;
    // Tolerate an entity being absent from an occasional Scene/Game viewport.
    // Stale handles are retired before its GPU slot is synchronized.
    for (auto it = persistentIds_.begin(); it != persistentIds_.end();) {
        if (persistentSceneEpoch_ > it->second.seen + 3) {
            persistentScene_.erase(it->second.handle);
            it = persistentIds_.erase(it);
        } else ++it;
    }
    persistentStats_.live = persistentScene_.liveCount();
    persistentStats_.ranges = persistentStats_.records = 0;
    persistentStats_.bytes = 0;
    persistentStats_.gpuFrustumDispatched = false;
    const uint64_t frame = dev_->frameSerial();
    if (!frame) return;
    if (!persistentUpload_)
        persistentUpload_ = std::make_unique<PersistentGpuSceneUpload>(*dev_);
    const auto changed = persistentUpload_->sync(persistentScene_, frame);
    persistentStats_.ranges = changed.ranges;
    persistentStats_.records = changed.records;
    persistentStats_.bytes = changed.bytes;
    static const bool gpuCull = [] {
        const char* setting = std::getenv("AIVERSE_GPU_SCENE_CULL");
        return setting && std::strcmp(setting, "1") == 0;
    }();
    if (gpuCull && persistentScene_.capacity() <= UINT32_MAX)
        persistentStats_.gpuFrustumDispatched = persistentCull_.dispatch(
            *dev_, persistentUpload_->buffer(frame),
            uint32_t(persistentScene_.capacity()), frame, viewProj_);
}

const Renderer3D::SharedMaterialEntry* Renderer3D::cachedSharedMaterialState(
    const Model& model, const ModelDraw& draw,
    const std::vector<Material>& materials) {
    if (!draw.materialOwnerKey || !draw.materialOwnerRevision ||
        !draw.staticPacketRevision || !draw.persistentId ||
        !(draw.flags & kDrawStatic) || materials.empty())
        return nullptr;
    // Large unique/streamed material sets use exact per-packet validation.
    // Cap owner count and the actual retained signature payload separately.
    constexpr size_t kMaxMaterialEntries = 4096;
    constexpr size_t kMaxMaterialBytes = 8u * 1024u * 1024u;
    constexpr size_t kMaxMaterialsPerOwner = 512;
    if (materials.size() > kMaxMaterialsPerOwner) return nullptr;
    const MaterialOwnerKey key{&model, draw.materialOwnerKey};
    auto it = staticMaterialOwners_.find(key);
    if (it != staticMaterialOwners_.end()) {
        SharedMaterialEntry& state = it->second;
        if (state.ownerRevision == draw.materialOwnerRevision &&
            state.modelMaterialRevision == model.materialRevision &&
            state.geometryRevision == model.geometryRevision &&
            state.count == materials.size()) {
            state.seen = staticMaterialOwnerEpoch_;
            ++sharedMaterialStateStats_.hits;
            return &state;
        }
    }
    ++sharedMaterialStateStats_.misses;
    const size_t newBytes = materials.size() * sizeof(uint64_t);
    const size_t replacedBytes = it == staticMaterialOwners_.end()
        ? 0 : it->second.hashes.size() * sizeof(uint64_t);
    if ((it == staticMaterialOwners_.end() &&
         staticMaterialOwners_.size() >= kMaxMaterialEntries) ||
        newBytes > kMaxMaterialBytes ||
        newBytes > kMaxMaterialBytes - (staticMaterialOwnerBytes_ - replacedBytes))
        return nullptr;
    // Every new owner revision receives a different serial, so packets
    // referencing an earlier signature can never accidentally hot-replay.
    // The cache is effectively bounded far below the 64-bit wrap interval.
    SharedMaterialEntry& state = staticMaterialOwners_[key];
    state.hashes = staticPacketMaterialHashes(model, materials);
    state.minVertexOffsetQuality = std::numeric_limits<int>::max();
    for (const Material& material : materials)
        if (material.shaderGraph &&
            material.shaderGraph->outputs.count("vertexOffset"))
            state.minVertexOffsetQuality = std::min(
                state.minVertexOffsetQuality, int(material.shaderGraph->minQuality));
    state.ownerRevision = draw.materialOwnerRevision;
    state.modelMaterialRevision = model.materialRevision;
    state.geometryRevision = model.geometryRevision;
    state.count = materials.size();
    state.seen = staticMaterialOwnerEpoch_;
    // A wrap can only occur after 2^64 signature changes; treat it as
    // a global packet invalidation rather than reusing an old serial.
    if (++staticMaterialOwnerSerial_ == 0) {
        staticRenderPackets_.clear();
        staticRenderPacketBytes_ = 0;
        staticMaterialOwnerSerial_ = 1;
    }
    state.serial = staticMaterialOwnerSerial_;
    staticMaterialOwnerBytes_ = staticMaterialOwnerBytes_ - replacedBytes + newBytes;
    return &state;
}

Renderer3D::CpuMdiPageEntry* Renderer3D::cpuMdiPageEntry(const Model& model) {
    const auto page = model.geometryPoolPage;
    if (!page || !model.vb.valid() || !model.ib.valid()) return nullptr;
    const CpuMdiPageKey key{
        page.get(), model.vb.id, model.ib.id, cpuMdiAdaptiveScope_};
    auto it = cpuMdiPages_.find(key);
    if (it != cpuMdiPages_.end()) {
        // An allocator can recycle the raw pointer and even GPU handle IDs.
        // A weak reference to the actual shared arena detects that case.
        const auto retained = it->second.lifetime.lock();
        if (retained == page) {
            ++cpuMdiPageStats_.reused;
            it->second.seen = cpuMdiPageEpoch_;
            return &it->second;
        }
        cpuMdiPages_.erase(it);
        ++cpuMdiPageStats_.evicted;
    }
    constexpr size_t kMaxTrackedPages = 256;
    if (cpuMdiPages_.size() >= kMaxTrackedPages) {
        // No tracked feedback means "allow original CPU MDI", not an unsafe
        // inferred decision or a new unbounded allocation.
        ++cpuMdiPageStats_.untracked;
        return nullptr;
    }
    CpuMdiPageEntry entry{};
    entry.lifetime = page;
    entry.seen = cpuMdiPageEpoch_;
    ++cpuMdiPageStats_.created;
    return &cpuMdiPages_.emplace(key, std::move(entry)).first->second;
}

ModelStaticEligibility Renderer3D::cachedStaticModelEligibility(const Model& source) {
    // Model* is a lookup key, not proof of identity or unchanged content.
    // Revision, GPU allocation, public cardinalities and geometry attachment
    // are checked on every hit; asset owners must invalidate before destruction.
    auto it = staticModelEligibility_.find(&source);
    if (it != staticModelEligibility_.end()) {
        const auto& entry = it->second;
        if (entry.geometryRevision == source.geometryRevision &&
            entry.vb == source.vb.id && entry.ib == source.ib.id &&
            entry.nodes == source.nodes.size() &&
            entry.meshes == source.meshes.size() &&
            entry.bindNodes == source.bindWorld.size() &&
            entry.skins == source.skins.size() &&
            entry.materials == source.materials.size() &&
            entry.geometry == source.geometry.get()) {
            it->second.seen = staticEligibilityEpoch_;
            ++staticEligibilityStats_.hits;
            return entry.eligibility;
        }
    }
    ++staticEligibilityStats_.misses;
    const ModelStaticEligibility result = classifyModelStaticEligibility(source);
    // Retain the hottest assets without unbounded growth from procedural or
    // streamed one-shot models. At capacity, unmatched models are evaluated
    // directly until the next epoch sweep or an explicit asset invalidation.
    constexpr size_t kMaximumModelEntries = 8192;
    if (it != staticModelEligibility_.end() ||
        staticModelEligibility_.size() < kMaximumModelEntries) {
        StaticEligibilityEntry entry{};
        entry.eligibility = result;
        entry.geometryRevision = source.geometryRevision;
        entry.seen = staticEligibilityEpoch_;
        entry.vb = source.vb.id;
        entry.ib = source.ib.id;
        entry.nodes = source.nodes.size();
        entry.meshes = source.meshes.size();
        entry.bindNodes = source.bindWorld.size();
        entry.skins = source.skins.size();
        entry.materials = source.materials.size();
        entry.geometry = source.geometry.get();
        staticModelEligibility_[&source] = entry;
    }
    return result;
}

void Renderer3D::clearIndirectLayoutCaches() {
    // Call between render passes, never while drawModelIndirectBatch borrows
    // entry.commands for its synchronous GPU upload/submission.
    for (size_t phase = 0; phase < 5; ++phase) {
        indirectLayoutsRetired_ += indirectLayoutCache_[phase].size();
        std::vector<IndirectLayoutEntry>().swap(indirectLayoutCache_[phase]);
        indirectLayoutCursor_[phase] = 0;
    }
}

void Renderer3D::retireIndirectLayoutsFor(const Model* model) {
    if (!model) return;
    // Compare borrowed pointer identity only: never inspect an unloaded Model.
    // A mixed-model indirect layout must be retired if ANY source unloads.
    for (size_t phase = 0; phase < 5; ++phase) {
        auto& entries = indirectLayoutCache_[phase];
        const size_t before = entries.size();
        entries.erase(std::remove_if(entries.begin(), entries.end(),
            [model](const IndirectLayoutEntry& entry) {
                return std::any_of(entry.signature.begin(), entry.signature.end(),
                    [model](const IndirectLayoutItem& item) {
                        return item.model == model;
                    });
            }), entries.end());
        indirectLayoutsRetired_ += before - entries.size();
        if (entries.size() != before) {
            indirectLayoutCursor_[phase] = 0;
            if (entries.size() * 2 < entries.capacity())
                entries.shrink_to_fit();
        }
    }
}

void Renderer3D::maintainIndirectLayoutCaches() {
    // No renderModels call is needed to age out a scene's old layouts:
    // empty scenes and changed viewports also release inactive entries.
    if (++indirectLayoutSceneEpoch_ == 0) {
        clearIndirectLayoutCaches();
        indirectLayoutSceneEpoch_ = 1;
    }
    if (indirectLayoutSceneEpoch_ <= kMdiLayoutIdleScenes) return;
    const uint64_t cutoff = indirectLayoutSceneEpoch_ - kMdiLayoutIdleScenes;
    for (size_t phase = 0; phase < 5; ++phase) {
        auto& entries = indirectLayoutCache_[phase];
        const size_t before = entries.size();
        entries.erase(std::remove_if(entries.begin(), entries.end(),
            [cutoff](const IndirectLayoutEntry& entry) {
                return entry.lastUsedScene < cutoff;
            }), entries.end());
        indirectLayoutsRetired_ += before - entries.size();
        if (entries.size() != before) {
            indirectLayoutCursor_[phase] = 0;
            if (entries.size() * 2 < entries.capacity())
                entries.shrink_to_fit();
        }
    }
}

Renderer3D::IndirectLayoutCacheStats Renderer3D::indirectLayoutCacheStats() const {
    IndirectLayoutCacheStats stats{};
    stats.retired = indirectLayoutsRetired_;
    for (const auto& entries : indirectLayoutCache_) {
        stats.entries += entries.size();
        stats.retainedBytes += entries.capacity() * sizeof(IndirectLayoutEntry);
        for (const auto& entry : entries) {
            stats.retainedBytes += entry.signature.capacity() * sizeof(IndirectLayoutItem);
            stats.retainedBytes += entry.commands.capacity() *
                sizeof(gfx::DrawIndexedIndirectCommand);
        }
    }
    return stats;
}

// Static cache entries hold borrowed Model/Primitive pointers only. Remove
// them before the owner unloads an asset or reuses a persistent draw identity.
// These methods must be called on the renderer's submission thread, between
// drawModel calls; they do not cancel items already queued this frame.
void Renderer3D::invalidateStaticModelCache(uint64_t persistentId) {
    if (!persistentId) return;
    if (staticModelCaches_.erase(persistentId))
        ++staticModelCacheStats_.evicted;
    auto it = staticRenderPackets_.find(persistentId);
    if (it != staticRenderPackets_.end()) {
        staticRenderPacketBytes_ -= staticPacketBytes(it->second);
        staticRenderPackets_.erase(it);
        ++staticRenderPacketStats_.evicted;
    }
}

void Renderer3D::invalidateSharedMaterialState(
    const Model* model, uint64_t materialOwnerKey) {
    if (!model || !materialOwnerKey) return;
    auto it = staticMaterialOwners_.find(MaterialOwnerKey{model, materialOwnerKey});
    if (it == staticMaterialOwners_.end()) return;
    staticMaterialOwnerBytes_ -= it->second.hashes.size() * sizeof(uint64_t);
    staticMaterialOwners_.erase(it);
    ++sharedMaterialStateStats_.evicted;
}

void Renderer3D::invalidateModelCachesFor(const Model* model) {
    if (!model) return;
    if (rtScene_) rtScene_->invalidateOwner(model);
    invalidateAutomaticAoModels();
    for (auto it = rtRegistered_.begin(); it != rtRegistered_.end();)
        it = it->second.model == model ? rtRegistered_.erase(it) : std::next(it);
    for(auto it=windDebugMaterials_.begin();it!=windDebugMaterials_.end();){
        if(it->first==model||it->second.model==model)it=windDebugMaterials_.erase(it);else ++it;
    }
    for (auto it = staticMaterialOwners_.begin(); it != staticMaterialOwners_.end();) {
        if (it->first.model == model) {
            staticMaterialOwnerBytes_ -= it->second.hashes.size() * sizeof(uint64_t);
            it = staticMaterialOwners_.erase(it);
            ++sharedMaterialStateStats_.evicted;
        } else ++it;
    }
    if (staticModelEligibility_.erase(model))
        ++staticEligibilityStats_.evicted;
    // Compare pointer identity only, never dereference a model being released.
    for (auto it = staticModelCaches_.begin(); it != staticModelCaches_.end();) {
        if (it->second.cache.model == model) {
            it = staticModelCaches_.erase(it);
            ++staticModelCacheStats_.evicted;
        } else ++it;
    }
    for (auto it = staticRenderPackets_.begin(); it != staticRenderPackets_.end();) {
        if (it->second.draw.model == model) {
            staticRenderPacketBytes_ -= staticPacketBytes(it->second);
            it = staticRenderPackets_.erase(it);
            ++staticRenderPacketStats_.evicted;
        } else ++it;
    }
    // A mixed-model command layout borrows every source Model pointer.
    // Asset unload must not leave any of those pointers in a layout cache.
    retireIndirectLayoutsFor(model);
}

bool Renderer3D::appendGraphImageRoots(const Model& model,std::vector<std::span<const Material>>& roots)const{
    // Capture callbacks may retain additional external roots. Do not infer
    // that they are finished merely because there are no current items.
    if(capture_||modelPacketTap_||geometryPacketTap_)return false;
    for(const auto& item:modelItems_)if(item.model==&model)return false;
    for(const auto& command:modelSubmitted_)if(command.source.model==&model)return false;
    for(const auto& image:model.images){
        if(image.proceduralGraphImage&&!image.proceduralGraphRetired&&image.tex.valid()&&
           gpuMaterialResources_.referencesTexture(image.tex))return false;
    }
    for(const auto& [id,packet]:staticRenderPackets_){(void)id;
        if(packet.draw.model==&model&&!packet.materialsSnapshot.empty())roots.emplace_back(packet.materialsSnapshot);
    }
    for(const auto& [key,entry]:windDebugMaterials_){(void)key;
        if(entry.model==&model&&!entry.materials.empty())roots.emplace_back(entry.materials);
    }
    return true;
}
bool Renderer3D::canDetachCompletedGraphImageReplay()const noexcept{
    return !capture_&&!modelPacketTap_&&!geometryPacketTap_;
}
bool Renderer3D::detachCompletedGraphImageReplay()noexcept{
    if(!canDetachCompletedGraphImageReplay())return false;
    // This discards CPU replay/diagnostic references, not submitted GPU work.
    // The existing image retirement queue still fences all previous use.
    discardSceneSubmission();
    detachSceneCpuReplayReferences();
    return true;
}

bool Renderer3D::detachCompletedSunVsmViewReplay()noexcept{
    if(!dev_||!dev_->gpuHealthy()||!canDetachCompletedGraphImageReplay()||
       !modelSubmissionMainEncoded_||post_||sunVsmColourPass_||sunVsmCasterCollecting_||
       !geometryMainView_||auxiliaryModelPass_||probeBakePass_||rayTracingSceneEnabled())return false;
    // The host certifies all external readers and post encoders are done.
    // Clear the same CPU submission roots as broad detachment without
    // suspending the page owner or revoking the primary publication.
    discardSceneCpuSubmission();
    detachSceneCpuReplayReferences();
    resetAoReplay();
    return true;
}

void Renderer3D::detachSceneCpuReplayReferences()noexcept{
    customMaterialReceiver_.clear();customSurfaceReceiver_.clear();
    modelSubmitted_.clear();trackedModels_.fill(nullptr);trackedModelCount_=0;
    modelSubmissionTruncated_=true;modelSubmissionMainEncoded_=false;
    gpuMaterialResources_.reset();gpuEncodedBatches_.clear();gpuEncodedCovered_.clear();
    gpuModelCommandsReady_=false;gpuBatchPlan_.signature.clear();gpuBatchPlan_.groups.clear();
    lastItem_=nullptr;
}

void Renderer3D::setPresentationTime(float seconds) {
    if(!std::isfinite(seconds))throw std::invalid_argument("nonfinite presentation time");
    presentationTime_=seconds;
}

void Renderer3D::beginScene(const Camera& cam, int fbW, int fbH) {
    strataMetalIcbRequests_.clear();
    sunVsmColourRequested_=sunVsmColourPass_=false;sunVsmLightingStats_={};
    sunVsmFixedTerrainBase_=false;
    localVsmFeedbackEpoch_=0;localVsmFeedbackPrepared_=false;localVsmGroundPrepared_=false;localVsmFaceBudget_=16;
    localVsmCasterRequested_=localVsmOnly_=false;localVsmLumaSources_.reset();localVsmLumaGeometryRevision_=0;
    localVsmSurfaceRequested_=false;localVsmSurfaceStats_={};
    if(localVsmCasterPages_)localVsmCasterPages_->begin();
    sunVsmFeedbackEpoch_=0;sunVsmFeedbackPrepared_=false;sunVsmSourceBounds_={};sunVsmAudience_={};sunVsmAudienceChanged_=false;
    sunVsmSecondaryDemand_.reset();
    sunVsmSecondaryFeedback_.reset();sunVsmSecondaryFeedbackBounds_={};
    sunVsmSecondaryFeedbackAudience_={};sunVsmSecondaryFeedbackEpoch_=0;sunVsmSecondaryFeedbackPrepared_=false;
    sunVsmBorrowRequested_=false;sunVsmBorrowed_.reset();sunVsmBorrowOwner_=sunVsmBorrowEpoch_=0;
    sunVsmBorrowChecked_=sunVsmBorrowMatched_=false;
    sunVsmCasterRequested_=sunVsmCasterCollecting_=false;sunVsmCasterEpoch_=sunVsmAlphaEpoch_=0;sunVsmSplitRequested_=false;sunVsmPageJobs_=kSunVsmMaxPageJobs;
    if(sunVsmCasterPages_)sunVsmCasterPages_->begin();
    rippleSchedulerLoad_={};waterGovernorBudget_={};
    customMaterialReceiver_.clear();customSurfaceReceiver_.clear();
    customSpotShadow_.clear();customPlanarMirror_.clear();customAuxiliaryStats_={};
    staticSurfaceFrame_.clear();staticSurfacePost_=nullptr;
    checkedReceiverFrame_.clear();checkedReceiverPost_=nullptr;cancelCheckedModelMacroReceivers();
    visibilityMask_ = ~0u;
    if(dev_)checkGpuDevice(*dev_);
    // Atlas identity is per VIEW, never inherited by a different camera.
    dynamicGiAtlas_={};
    // Query backend-confirmed GPU completion before allocating new targets;
    // this is nonblocking and never guesses an N-frame CPU delay.
    if (dev_) collectCompletedObjectMotion(dev_->gpuCompletedFence());
    static const bool enablePersistentScene = [] {
        const char* value = std::getenv("AIVERSE_PERSISTENT_GPU_SCENE");
        return value && std::strcmp(value, "1") == 0;
    }();
    persistentSceneEnabled_ = enablePersistentScene;
    if (persistentSceneEnabled_) ++persistentSceneEpoch_;
    static const bool enableCpuStaticCache = [] {
        const char* value = std::getenv("AIVERSE_PERSISTENT_CPU_MODEL_CACHE");
        return value && std::strcmp(value, "1") == 0;
    }();
    staticModelCacheEnabled_ = enableCpuStaticCache;
    staticModelCacheStats_ = {};
    static const bool enablePackets = [] {
        const char* value = std::getenv("AIVERSE_PERSISTENT_CPU_PACKETS");
        return value && std::strcmp(value, "1") == 0;
    }();
    staticRenderPacketsEnabled_ = enablePackets;
    // A separate opt-in for pooled static geometry sorting. It uses existing
    // CPU MDI submission and honors the global MDI disable/safety flags.
    static const bool enableStaticCrossModelBatches = [] {
        const char* value = std::getenv("AIVERSE_STATIC_CROSS_MODEL_BATCHES");
        return value && std::strcmp(value, "1") == 0;
    }();
    // Studio may explicitly opt a single Scene viewport in/out without
    // changing the process env or the Game view. Re-evaluate at each
    // beginScene (the view boundary), not during individual draw calls.
    staticCrossModelBatchesEnabled_ =
        staticCrossModelBatchMode_ == StaticCrossModelBatchMode::Enable ||
        (staticCrossModelBatchMode_ == StaticCrossModelBatchMode::Environment &&
         enableStaticCrossModelBatches);
    // Every policy is resolved at the view/scene boundary, not from the
    // inner draw loop. The defaults exactly preserve the old env semantics.
    static const bool envLayoutCacheEnabled = [] {
        const char* flag = std::getenv("AIVERSE_MDI_LAYOUT_CACHE");
        return !flag || (std::strcmp(flag, "off") != 0 &&
                         std::strcmp(flag, "0") != 0);
    }();
    static const bool envGeometrySortEnabled = [] {
        const char* flag = std::getenv("AIVERSE_MDI_GEOMETRY_SORT");
        return flag && std::strcmp(flag, "1") == 0;
    }();
    mdiLayoutCacheEnabled_ =
        mdiLayoutCacheMode_ == CpuMdiPolicyMode::Enable ||
        (mdiLayoutCacheMode_ == CpuMdiPolicyMode::Environment && envLayoutCacheEnabled);
    mdiGeometrySortRequested_ =
        mdiGeometrySortMode_ == CpuMdiPolicyMode::Enable ||
        (mdiGeometrySortMode_ == CpuMdiPolicyMode::Environment &&
         envGeometrySortEnabled);
    // Adaptive feedback affects only the Stage 17 static pooled sort, not
    // ordinary CPU MDI or the separate GPU-authored ICB path.
    static const bool enableCpuMdiAdaptive = [] {
        const char* value = std::getenv("AIVERSE_CPU_MDI_ADAPTIVE");
        return value && std::strcmp(value, "1") == 0;
    }();
    static const double cpuMdiMaxUsPerCommand = [] {
        const char* value = std::getenv("AIVERSE_CPU_MDI_MAX_US_PER_COMMAND");
        if (!value || !*value) return 25.0; // conservative, tunable experiment
        char* end = nullptr;
        const double parsed = std::strtod(value, &end);
        return end != value && *end == '\0' &&
            std::isfinite(parsed) && parsed >= 1.0 && parsed <= 1000.0
            ? parsed : 25.0;
    }();
    cpuMdiAdaptiveEnabled_ = staticCrossModelBatchesEnabled_ &&
        (cpuMdiAdaptiveMode_ == CpuMdiPolicyMode::Enable ||
         (cpuMdiAdaptiveMode_ == CpuMdiPolicyMode::Environment &&
          enableCpuMdiAdaptive));
    cpuMdiAdaptiveBudgetUs_ = cpuMdiAdaptiveBudgetOverrideUs_ > 0.0
        ? cpuMdiAdaptiveBudgetOverrideUs_ : cpuMdiMaxUsPerCommand;
    cpuMdiPageStats_ = {};
    if (cpuMdiAdaptiveEnabled_) {
        ++cpuMdiPageEpoch_;
        // Track shared pages only while their allocation is live/recent.
        // Weak lifetime prevents address-reuse from inheriting old costs.
        if (cpuMdiPageEpoch_ % 64u == 0u) {
            for (auto it = cpuMdiPages_.begin(); it != cpuMdiPages_.end();) {
                if (it->second.lifetime.expired() ||
                    (cpuMdiPageEpoch_ > it->second.seen &&
                     cpuMdiPageEpoch_ - it->second.seen > 128u)) {
                    it = cpuMdiPages_.erase(it);
                    ++cpuMdiPageStats_.evicted;
                } else ++it;
            }
        }
    }
    staticRenderPacketStats_ = {};
    staticEligibilityStats_ = {};
    sharedMaterialStateStats_ = {};
    if (staticRenderPacketsEnabled_) {
        ++staticMaterialOwnerEpoch_;
        if ((staticMaterialOwnerEpoch_ % 64u) == 0u) {
            for (auto it = staticMaterialOwners_.begin();
                 it != staticMaterialOwners_.end();) {
                if (staticMaterialOwnerEpoch_ > it->second.seen + 128u) {
                    staticMaterialOwnerBytes_ -= it->second.hashes.size() * sizeof(uint64_t);
                    it = staticMaterialOwners_.erase(it);
                    ++sharedMaterialStateStats_.evicted;
                } else ++it;
            }
        }
    }
    if (staticModelCacheEnabled_ || staticRenderPacketsEnabled_) {
        ++staticEligibilityEpoch_;
        // Memo is model-scoped, not per visible entity; keep entries alive
        // across transient Scene/Game viewports and prune abandoned assets.
        if ((staticEligibilityEpoch_ % 64u) == 0u) {
            for (auto it = staticModelEligibility_.begin();
                 it != staticModelEligibility_.end();) {
                if (staticEligibilityEpoch_ > it->second.seen + 128u) {
                    it = staticModelEligibility_.erase(it);
                    ++staticEligibilityStats_.evicted;
                } else ++it;
            }
        }
    }
    if (staticRenderPacketsEnabled_) {
        ++staticRenderPacketEpoch_;
        // Bound packet templates by retiring long-unseen object identities.
        // The grace period protects alternating Scene/Game viewports.
        if ((staticRenderPacketEpoch_ % 64u) == 0u) {
            for (auto it = staticRenderPackets_.begin(); it != staticRenderPackets_.end();) {
                if (it->second.seen + 4 < staticRenderPacketEpoch_) {
                    staticRenderPacketBytes_ -= staticPacketBytes(it->second);
                    it = staticRenderPackets_.erase(it);
                    ++staticRenderPacketStats_.evicted;
                } else ++it;
            }
        }
    }
    if (staticModelCacheEnabled_) {
        ++staticModelCacheEpoch_;
        // Bounded persistent memory. Delayed removal tolerates alternating
        // Scene/Game viewports and temporary invisibility without rebuilding.
        if ((staticModelCacheEpoch_ % 64u) == 0u) {
            for (auto it = staticModelCaches_.begin(); it != staticModelCaches_.end();) {
                if (it->second.seen + 4 < staticModelCacheEpoch_) {
                    it = staticModelCaches_.erase(it);
                    ++staticModelCacheStats_.evicted;
                } else ++it;
            }
        }
    }
    bakedLightmapped_ = bakedCountLm_; bakedProbed_ = bakedCountPr_; bakedCountLm_ = bakedCountPr_ = 0;   // agent-lightbake
    const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    if(graphEpoch_ < 0) graphEpoch_ = now;
    graphTime_ = presentationTime_>=0?presentationTime_:float(now - graphEpoch_);
    sceneW_ = fbW; sceneH_ = fbH; // viewport of the main pass (screen or an offscreen target of this size)
    float aspect = fbH > 0 ? float(fbW) / float(fbH) : 1.0f;
    viewProj_ = cam.proj(aspect, dev_->info().clipDepthZeroToOne) * cam.view();
    invViewProj_ = viewProj_.inverse();
    camPos_ = cam.eye();
    camFwd_ = normalize(cam.target - camPos_);
    cam_ = cam;
    ssrThisFrame_ = false;
    captureTransferStats_={};
    macroSlabCaptureReady_=false;macroSlabDraws_=0;
    reflectionPlaneValid_ = false;
    reflectionPlaneY_ = 0.f;
    opaqueAoGeometryProvider_={};opaqueAoGpuGeometryProvider_={};
    resetAutomaticOpaqueAoGeometry();automaticAoCaptureAllowed_=true;
    items_.clear(); meshSnapshots_.clear(); lines_.clear(); tris_.clear(); custom_.clear(); sunVsmRoadOverlayCount_=sunVsmGroundOverlayCount_=sunVsmGameplayOverlayCount_=0; customOpaque_.clear(); customShadow_.clear(); customFeedback_.clear();
    customCaptureDemand_=customCaptureTaken_=false;
    customAoReplays_.clear();customAoCertifiedOpaque_=0;customAoReplayFailed_=false;
    motionReactiveDraws_.clear();
    displayDraws_.clear(); // per-scene extensions register after beginScene
    modelItems_.clear(); jointData_.clear(); morphData_.clear(); modelStats_ = {};
    macroTileDemandCollector_.clear(); // never carry another view's demands
    const char* autoDetail=std::getenv("AIVERSE_MACRO_AUTO_DETAIL");
    macroAutoDetail_=autoDetail&&std::strcmp(autoDetail,"1")==0;
    const char* surfaceRay=std::getenv("AIVERSE_MACRO_SURFACE_RAY");
    setMacroSurfaceRay(surfaceRay&&std::strcmp(surfaceRay,"1")==0);
    const char* adaptiveRay=std::getenv("AIVERSE_MACRO_SURFACE_RAY_ADAPTIVE");
    setMacroSurfaceRayAdaptive(adaptiveRay&&std::strcmp(adaptiveRay,"1")==0);
    const char* temporalRay=std::getenv("AIVERSE_MACRO_SURFACE_RAY_TEMPORAL");
    setMacroSurfaceRayTemporal(temporalRay&&std::strcmp(temporalRay,"1")==0);
    const char* historyRay=std::getenv("AIVERSE_MACRO_SURFACE_RAY_HISTORY");
    setMacroSurfaceRayHistory(historyRay&&std::strcmp(historyRay,"1")==0);
    macroSurfaceRayMainPass_=false;macroSurfaceRayWidth_=macroSurfaceRayHeight_=0;
    std::fill(macroInspectedTiers_.begin(),macroInspectedTiers_.end(),std::array<uint64_t,4>{});
    macroRefusals_.clear();macroDetailDraws_={};macroThinDetailDraws_={};macroGranularDetailDraws_={};macroWindDetailDraws_={};macroTemporalStamp_={};macroTemporalIdentityStamp_={};macroRigidMotion_={};macroTemporalTracking_=false;macroPortableReplaySeen_=false;
    macroReceiverFrame_={};macroReceiverSources_.clear();macroReceiverMrtPass_=nullptr;
    macroSelectedCommands_.clear();macroTileActiveViewEpoch_=0;macroLocalTileStats_={};
#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
    markupOpaqueRequest_={};markupOpaqueResult_.reset();
    markupReactiveRequest_={};markupReactiveResult_.reset();
#endif
    macroOpaqueTilePass_={};macroOpaqueTileSampleBudget_=0;macroOpaqueTileMaxJobs_=0;
    macroLocalTilesRequested_=false;macroOpaqueTileOrder_=macro::ScreenTileOrder::Scanline;
    macroOpaqueTileSampleFormat_=gfx::PixelFormat::RGBA16F;
    if (rtScene_) beginRayTracingFrame();   // ray tracing sources + pose jobs of this scene (drawModel, addRayTracingSource)
    strataPreviewStats_ = {}; // diagnostic preflight never persists across scenes
    strataDiagnosticViewFrame_=dev_?dev_->frameSerial():0;
    maintainIndirectLayoutCaches(); // prune unused layouts even in empty scenes
    modelDrawInvocation_=0; // frame-scoped Renderer3D source instance IDs
    trackedModels_.fill(nullptr);
    trackedModelCount_=0;
    modelSubmitted_.clear();
    modelSubmissionTruncated_=false;
    modelSubmissionMainEncoded_=false;
    // Explicit diagnostic/native-size opt-in for existing hosts. No local
    // scene composition is enabled; never change resolution or depth here.
    if(const char* demand=std::getenv("AIVERSE_MACRO_TILE_DEMANDS");demand&&std::strcmp(demand,"1")==0)
        beginMacroTileDemandCollection();
    lodDebugSample_ = {}; // selected instance is tracked per viewport beginScene
    modelLodReport_.clear(); // per-draw LOD report is per beginScene too
    // ModelItem pointers are valid only within this scene; never reuse their
    // material identity across frames, asset reloads or another viewport.
    materialStateIds_.clear();
    materialHashCandidates_.clear();
    materialRepresentatives_.clear();
    materialItemIds_.clear();
    geometryStats_ = {}; profile_ = {}; geometryMainView_ = true;
    Camera shadowCamera = cam; shadowCamera.jitter = {};
    computeShadowMatrix(shadowCamera, aspect);
    computeFarShadowMatrix(shadowCamera);
    geometryShadowSize_=shadowSize_;
    lights.begin(cam, aspect);
    // A probe bake this frame needs the models around the probes, not only those the camera sees.
    probeCaptureKeep_ = false;
    if (reflectionProbesEnabled_ && probeBakeDelay_ <= 0 && dev_) {
        for (size_t i = 0; i < reflectionProbes_.size(); ++i) {
            if (i >= probeDirty_.size() || !probeDirty_[i] || !reflectionProbes_[i].enabled) continue;
            const ReflectionProbe& p = reflectionProbes_[i];
            const float3 e = p.boxMax - p.boxMin;
            const float m = std::max(std::max(e.x, e.y), e.z);
            const float3 lo = p.boxMin - float3{m, m, m}, hi = p.boxMax + float3{m, m, m};
            probeCaptureMin_ = probeCaptureKeep_ ? min3(probeCaptureMin_, lo) : lo;
            probeCaptureMax_ = probeCaptureKeep_ ? max3(probeCaptureMax_, hi) : hi;
            probeCaptureKeep_ = true;
        }
    }
}

void Renderer3D::discardSceneSubmission() noexcept {
    strataMetalIcbRequests_.clear();
    strataDiagnosticViewFrame_=0;
    sunVsmColourRequested_=sunVsmColourPass_=false;sunVsmLightingStats_={};
    sunVsmFixedTerrainBase_=false;
    sunVsmCasterRequested_=sunVsmCasterCollecting_=false;sunVsmCasterEpoch_=sunVsmAlphaEpoch_=0;sunVsmSplitRequested_=false;sunVsmPageJobs_=kSunVsmMaxPageJobs;
    localVsmFeedbackEpoch_=0;localVsmFeedbackPrepared_=false;localVsmGroundPrepared_=false;localVsmFaceBudget_=16;
    localVsmCasterRequested_=localVsmOnly_=false;localVsmLumaSources_.reset();localVsmLumaGeometryRevision_=0;
    localVsmSurfaceRequested_=false;localVsmSurfaceStats_={};
    if(localVsmCasterPages_)localVsmCasterPages_->suspend();
    sunVsmFeedbackEpoch_=0;sunVsmFeedbackPrepared_=false;sunVsmSourceBounds_={};sunVsmAudience_={};sunVsmAudienceChanged_=false;
    sunVsmSecondaryDemand_.reset();
    sunVsmSecondaryFeedback_.reset();sunVsmSecondaryFeedbackBounds_={};
    sunVsmSecondaryFeedbackAudience_={};sunVsmSecondaryFeedbackEpoch_=0;sunVsmSecondaryFeedbackPrepared_=false;
    sunVsmBorrowRequested_=false;sunVsmBorrowed_.reset();sunVsmBorrowOwner_=sunVsmBorrowEpoch_=0;
    sunVsmBorrowChecked_=sunVsmBorrowMatched_=false;
    if(sunVsmCasterPages_)sunVsmCasterPages_->suspend();
    discardSceneCpuSubmission();
}

void Renderer3D::discardSceneCpuSubmission() noexcept {
    opaqueAoGeometryProvider_={};opaqueAoGpuGeometryProvider_={};
    resetAutomaticOpaqueAoGeometry();
    dynamicGiAtlas_={};
    heightField_={};
    items_.clear(); meshSnapshots_.clear();lines_.clear();tris_.clear();
    custom_.clear();sunVsmRoadOverlayCount_=sunVsmGroundOverlayCount_=sunVsmGameplayOverlayCount_=0;customOpaque_.clear();customShadow_.clear();customFeedback_.clear();
    customAoReplays_.clear();customAoCertifiedOpaque_=0;customAoReplayFailed_=false;
    customMaterialReceiver_.clear();customSurfaceReceiver_.clear();
    customSpotShadow_.clear();customPlanarMirror_.clear();customAuxiliaryStats_={};
    staticSurfaceFrame_.clear();staticSurfacePost_=nullptr;
    checkedReceiverFrame_.clear();checkedReceiverPost_=nullptr;cancelCheckedModelMacroReceivers();
    motionReactiveDraws_.clear();
    displayDraws_.clear();
    modelItems_.clear();jointData_.clear();morphData_.clear();
    std::fill(macroInspectedTiers_.begin(),macroInspectedTiers_.end(),std::array<uint64_t,4>{});
    macroTileDemandCollector_.clear();macroAutoDetail_=false;macroRefusals_.clear();macroDetailDraws_={};macroThinDetailDraws_={};macroGranularDetailDraws_={};macroWindDetailDraws_={};
    macroTemporalStamp_={};macroTemporalIdentityStamp_={};macroRigidMotion_={};macroTemporalTracking_=false;macroPortableReplaySeen_=false;
    setMacroSurfaceRay(false);setMacroSurfaceRayAdaptive(false);setMacroSurfaceRayTemporal(false);setMacroSurfaceRayHistory(false);
    macroSurfaceRayMainPass_=false;macroSurfaceRayWidth_=macroSurfaceRayHeight_=0;
    macroReceiverFrame_={};macroReceiverSources_.clear();macroReceiverMrtPass_=nullptr;
    macroSelectedCommands_.clear();macroTileActiveViewEpoch_=0;macroLocalTileStats_={};
#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
    markupOpaqueRequest_={};markupOpaqueResult_.reset();
    markupReactiveRequest_={};markupReactiveResult_.reset();
#endif
    macroOpaqueTilePass_={};macroOpaqueTileSampleBudget_=0;macroOpaqueTileMaxJobs_=0;
    macroLocalTilesRequested_=false;macroOpaqueTileOrder_=macro::ScreenTileOrder::Scanline;
    macroOpaqueTileSampleFormat_=gfx::PixelFormat::RGBA16F;
    materialStateIds_.clear();materialHashCandidates_.clear();
    materialRepresentatives_.clear();materialItemIds_.clear();
    modelStats_={};geometryStats_={};
}

void Renderer3D::drawMeshSnapshot(const Mesh& mesh,const mat4& model,float4 color,
        uint32_t flags,float specular,float emissive) {
    meshSnapshots_.push_back(mesh);
    drawMesh(meshSnapshots_.back(),model,color,flags,specular,emissive);
}
void Renderer3D::drawMesh(const Mesh& m, const mat4& model, float4 color, uint32_t flags, float specular, float emissive) {
    items_.push_back({&m, model, color, flags, specular, emissive});
    // Specialized water/selection draw variants carry extra state that a
    // plain mesh packet cannot replay; skip those until their own packets exist.
    // A NEREID cascade sheet is a plain drawMesh (no ripple/wake/hydraulic
    // state), so its Mesh packet with the original flags replays exactly.
    const bool plainWater=(flags&kDrawNereidCascade)!=0;
    if(geometryPacketTap_ && !suppressGeometryTap_ &&
       (!(flags&kDrawWaterSurface) || plainWater))
        geometryPacketTap_({CameraGeometryCommand::Kind::Mesh,&m,model,
                            color,flags & ~detail::kCompositeMainView,specular,emissive});
}
void Renderer3D::drawNereidRippleMesh(const Mesh& mesh,const mat4& model,
        float4 color,float specular,float refraction,
        const std::array<float4,16>& ripples,
        uint32_t firstIndex,uint32_t indexCount,
        const std::array<float4,16>& wakeShapes,float4 wind,
        float4 hydraulics,float4 rapidColor,NereidFlowBinding flow,NereidRangeBounds bounds,NereidRippleSelectionQuery rippleSelection,float discMorph) {
    if(!flow.validForReplay())return;
    discMorph=std::isfinite(discMorph)?std::clamp(discMorph,0.f,1.f):0.f;
    if(color.w>=.99f||indexCount||firstIndex||bounds.valid)discMorph=0.f;
    if(rippleSelection.deferred&&!rippleSelection.canDefer())rippleSelection.deferred=false;
    drawMesh(mesh,model,color,kDrawNoCastShadow|kDrawWaterSurface,
             specular,refraction);
    if(geometryPacketTap_ && !suppressGeometryTap_) {
        CameraGeometryCommand packet;
        packet.kind=CameraGeometryCommand::Kind::Water;
        packet.mesh=&mesh;packet.world=model;packet.tint=color;
        packet.flags=kDrawNoCastShadow|kDrawWaterSurface;
        packet.specular=specular;packet.emissive=refraction;
        packet.ripples=ripples;packet.wakes=wakeShapes;packet.wind=wind;
        packet.hydraulics=hydraulics;packet.rapidColor=rapidColor;
        packet.waterFlow=flow;
        packet.waterBounds=bounds;
        packet.rippleSelection=rippleSelection;
        packet.waterDiscMorph=discMorph;
        packet.firstIndex=firstIndex;packet.indexCount=indexCount;
        geometryPacketTap_(packet);
    }
    if(!items_.empty()) {
        items_.back().waterRipples=ripples;
        items_.back().waterWakeShapes=wakeShapes;
        items_.back().waterWind=wind;
        items_.back().waterHydraulics=hydraulics;
        items_.back().waterRapidColor=rapidColor;
        items_.back().waterFlow=std::move(flow);
        items_.back().waterBounds=bounds;
        items_.back().rippleSelection=std::move(rippleSelection);
        items_.back().waterDiscMorph=discMorph;
        items_.back().waterFirstIndex=firstIndex;
        items_.back().waterIndexCount=indexCount;
        // Opaque draws and hosts without the optional program cannot defer.
        if(color.w>=.99f||!nereidRippleSelectionRequested())
            materializeDeferredRipplePacket(items_.back());
    }
}

void Renderer3D::line(float3 a, float3 b, uint32_t c) {
    lines_.push_back({a,c});lines_.push_back({b,c});
    if(geometryPacketTap_) {
        CameraGeometryCommand packet;
        packet.kind=CameraGeometryCommand::Kind::Line;
        packet.a=a;packet.b=b;packet.rgba=c;
        geometryPacketTap_(packet);
    }
}
void Renderer3D::triangle(float3 a, float3 b, float3 c, uint32_t col) {
    tris_.push_back({a,col});tris_.push_back({b,col});tris_.push_back({c,col});
    if(geometryPacketTap_) {
        CameraGeometryCommand packet;
        packet.kind=CameraGeometryCommand::Kind::Triangle;
        packet.a=a;packet.b=b;packet.c=c;packet.rgba=col;
        geometryPacketTap_(packet);
    }
}

void Renderer3D::quadXZ(float3 a, float3 b, float w, uint32_t c, float y) {
    float3 d = b - a; d.y = 0;
    float len = length(d);
    if (len < 1e-5f) return;
    float3 side = float3{-d.z, 0, d.x} * (w * 0.5f / len);
    a.y = b.y = y;
    triangle(a - side, b - side, b + side, c);
    triangle(a - side, b + side, a + side, c);
}

void Renderer3D::circleXZ(float3 c, float r, uint32_t col, int seg, float y) {
    for (int i = 0; i < seg; ++i) {
        float a0 = 2 * kPi * i / seg, a1 = 2 * kPi * (i + 1) / seg;
        line({c.x + std::cos(a0) * r, y, c.z + std::sin(a0) * r}, {c.x + std::cos(a1) * r, y, c.z + std::sin(a1) * r}, col);
    }
}

} // namespace aiverse::render
