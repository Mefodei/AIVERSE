#pragma once
// Strata portable indexed raster path for Metal, Vulkan, GLES3 / WebGL2
// and desktop GL. CPU cluster selection is an independent correctness path;
// GPU compute selection is optional and never required for raster support.
// One original source VB; auxiliary indices live in its GlobalGeometryPool
// when available or ONE dedicated index buffer otherwise. No second VB/pool.
#include "StrataModelAdapter.h"
#include "StrataView.h"
#include "GlobalGeometryPool.h"
#include "StrataIndexResidency.h"
#include "StrataDebugView.h"
#include "SunShadowStrataLeaves.h"

// Feature test for hosts that build against several engine pins:
// PortableSource::setVertexStreaming and mesh-page archives exist.
#define AIVERSE_STRATA_MESH_PAGES 1

#include <memory>
#include <map>
#include <tuple>
#include <span>

#include <cstdint>
#include <string>
#include <vector>

namespace aiverse::render { class GeometryScene; }
namespace aiverse::render::strata {

// The owning Renderer3D draws the same prepared alias Model in main,
// sun-shadow and reflection passes. We therefore resolve ONE conservative
// cluster frontier covering all supplied passes, never a main-only cull.
struct PortablePassView {
    mat4 viewProjection{};
    int width = 0, height = 0;
    bool clipDepthZeroToOne = true;
    float errorThresholdPixels = 1.0f;
};
// Immutable auxiliary selection receipt. It owns CPU alias metadata, not
// the source or its GPU resources. The source owner must retain both through
// all consumers and the covering fence. A receipt authorizes only this view,
// transform and submission, never another camera or a VSM caster cohort.
class ResidentViewPacket final {
    friend class PortableSource;
    friend class ResidentViewPacketPool;
    Model alias_;
    const Model* sourceIdentity_=nullptr; // identity only; never dereferenced by pool
    mat4 world_{};
    std::vector<PortablePassView> passes_;
    gfx::BufferHandle sourceVertex_{},sourceIndex_{};
    uint32_t sourceFirst_=0,sourceBase_=0;
    uint64_t view_=0,fence_=0;
    bool forceFinest_=false,exactOriginal_=false,coarseCertified_=false;
    uint64_t originalTriangles_=0,selectedTriangles_=0;
    ResidentViewPacket()=default;
public:
    ResidentViewPacket(const ResidentViewPacket&)=delete;
    ResidentViewPacket& operator=(const ResidentViewPacket&)=delete;
    const Model& model()const noexcept{return alias_;}
    uint64_t view()const noexcept{return view_;}
    uint64_t fence()const noexcept{return fence_;}
    bool current(const gfx::Device& device)const noexcept;
    // A conservative first receiver route: exact original oriented leaf
    // triangles only. A coarse selection is never admitted by this receipt.
    bool matchesExactReceiver(const gfx::Device&,const Model& original,uint64_t view,
        const mat4& world,const mat4& viewProjection,int width,int height,
        bool clipDepthZeroToOne)const noexcept;
    // Separate bounded simplification receipt, not exact surface parity.
    // Requires a full original caster and independent conventional shadow
    // path; never use the selected parent triangles as caster identity.
    bool matchesCoarseReceiver(const gfx::Device&,const Model& original,uint64_t view,
        const mat4& world,const mat4& viewProjection,int width,int height,
        bool clipDepthZeroToOne)const noexcept;
    // Encode-time check for the already admitted immutable alias. Initial
    // submission must still validate original identity and world transform.
    bool matchesCoarseReceiverRaster(const gfx::Device&,const Model& alias,uint64_t view,
        const mat4& viewProjection,int width,int height,bool clipDepthZeroToOne)const noexcept;
    uint64_t originalTriangles()const noexcept{return originalTriangles_;}
    uint64_t selectedTriangles()const noexcept{return selectedTriangles_;}
    bool matches(const gfx::Device& device,uint64_t view,const mat4& world,
                 std::span<const PortablePassView> passes,bool forceFinest)const noexcept;
};
// Bounded owner-thread CPU alias retention. Renderer/cache consumers must
// detach before marking a ticket retired. A real completed GPU fence is
// also required before destruction. Source/sidecar remain externally owned;
// drain this pool before their shutdown/reload. Never reuse ticket IDs.
class ResidentViewPacketPool final {
    struct Entry {
        std::unique_ptr<const ResidentViewPacket> packet;
        size_t records=0;
        bool cpuDetached=false;
    };
    gfx::Device& device_;
    size_t maxPackets_,maxRecords_,records_=0;
    uint64_t next_=1;
    std::map<uint64_t,Entry> entries_;
public:
    static constexpr size_t kMaxPackets=128,kMaxRecords=65536;
    explicit ResidentViewPacketPool(gfx::Device& device,size_t maxPackets=kMaxPackets,
                                    size_t maxRecords=kMaxRecords);
    ResidentViewPacketPool(const ResidentViewPacketPool&)=delete;
    ResidentViewPacketPool& operator=(const ResidentViewPacketPool&)=delete;
    // Transfer only on success. A zero ticket leaves the caller's packet
    // intact for ordinary original-geometry fallback.
    uint64_t adopt(std::unique_ptr<const ResidentViewPacket>& packet);
    const ResidentViewPacket* current(uint64_t ticket)const noexcept;
    // Owner-only CPU detachment identity; not usable for rendering.
    const Model* retainedModel(uint64_t ticket)const noexcept;
    // Caller certifies ALL CPU readers and pointer-keyed caches detached.
    // Once detached, no new consumer may acquire this ticket.
    bool markCpuDetached(uint64_t ticket)noexcept;
    size_t collect()noexcept;
    bool retainsSource(const Model& source)const noexcept;
    size_t size()const noexcept{return entries_.size();}
    size_t records()const noexcept{return records_;}
    size_t packetCapacity()const noexcept{return maxPackets_;}
    bool empty()const noexcept{return entries_.empty();}
};
// Opt-in temporal history of the SELECTED LOD frontier. Its owner is ONE
// GeometryScene instance, not the shared source ModelAsset: two instances
// can have different camera distances without fighting over node state.
// A separate record is maintained for every primitive, source node and
// ordered pass slot. Never persists into another source revision/pass count.
struct PortableLodHistory {
    using Key=std::tuple<uint32_t,uint32_t,uint32_t>;
    const ModelAsset* source=nullptr; // borrowed identity, never dereferenced
    uint64_t geometryRevision=0;
    uint32_t passCount=0;
    std::map<Key,std::vector<uint8_t>> states;
    void reset() {
        source=nullptr;
        geometryRevision=0;
        passCount=0;
        states.clear();
    }
    const std::vector<uint8_t>* previous(const ModelAsset* asset,
        uint64_t revision,uint32_t passes,const Key& key,
        size_t expectedNodes) const {
        if(source!=asset || geometryRevision!=revision ||
           passCount!=passes)return nullptr;
        const auto it=states.find(key);
        return it!=states.end() && it->second.size()==expectedNodes
            ? &it->second:nullptr;
    }
};
struct PortableRenderStats {
    uint64_t drawPreparations = 0;
    uint64_t selectedClusters = 0;
    uint64_t fallbackPreparations = 0;
    bool pooledIndices = false;
    bool dedicatedIndices = false;
    bool streamingIndices = false;
    bool streamingVertices = false; // mesh pages: vertices stream with indices
    uint64_t residentIndexBytes = 0;
    uint64_t residentVertexBytes = 0;
    uint64_t hysteresisTransitions=0;
    uint32_t macroClusterCertificates=0,macroClusterFaces=0; // staged exact CPU provenance
    bool forcedFinest = false;
};

// Immutable per-source GPU index sidecar and CPU hierarchy. The caller owns
// Model/ModelAsset lifetime and must shutdown BEFORE releasing the source.
// An alias returned by prepareModel borrows GPU/texture handles and MUST
// NOT be uploaded or releaseModel()'d. Keep it alive until Renderer3D::render
// has consumed the draw; discard it after the frame completes.
// Explicit fallback: leave output untouched on failure and draw the original.
// Per-instance dynamic index stream for compacted submission. Owned by the
// host (one per drawn instance); release() with the staging device.
// CPU copy of a source's combined STRATA index stream for compacted
// submission, at about half the size: blocks of 256 indices stored as 16-bit
// offsets from the block minimum when the block's range fits, else 32-bit.
// Gathering arbitrary ranges is only needed when a selection changes.
class CompressedIndexStore {
public:
    void build(const std::vector<uint32_t>& indices);
    void gather(uint32_t first, uint32_t count, std::vector<uint32_t>& out) const;
    size_t bytes() const { return narrow_.size()*2 + wide_.size()*4 + blocks_.size()*sizeof(Block); }
    size_t size() const { return size_; }
    void clear() { blocks_.clear(); narrow_.clear(); wide_.clear(); size_=0; }
private:
    static constexpr uint32_t kBlock = 256;
    struct Block { uint32_t base = 0, offset = 0; bool wide = false; };
    std::vector<Block> blocks_;
    std::vector<uint16_t> narrow_;
    std::vector<uint32_t> wide_;
    size_t size_ = 0;
};
class PortableSource;
// Optional, bounded, synchronous copy of the exact selected index bytes.
// Not a second hierarchy or geometry owner. Only a successful preparation
// can populate it. Invalidated by subsequent prepare/residency operations.
class PortableCpuIndexCapture {
public:
    static constexpr size_t kMaxIndices=65536u*3u;
    explicit PortableCpuIndexCapture(size_t maxIndices=kMaxIndices):limit_(maxIndices){}
    bool valid()const noexcept{return owner_!=nullptr;}
    size_t indexCount()const noexcept{return count_;}
private:
    friend class PortableSource;
    struct Range {
        uint32_t first=0,count=0;
        int material=-1;
        std::vector<uint32_t> indices;
    };
    void reset(){owner_=nullptr;alias_=nullptr;count_=0;ranges_.clear();}
    size_t limit_=kMaxIndices,count_=0;
    const PortableSource* owner_=nullptr;
    const Model* alias_=nullptr;
    uint64_t epoch_=0;
    gfx::BufferHandle vb_{},ib_{};
    uint32_t baseVertex_=0,firstIndex_=0;
    mat4 world_{};
    std::vector<std::vector<Range>> ranges_;
};
struct PortableCompactBuffer {
    gfx::BufferHandle buffer;
    size_t capacityBytes=0;
    uint64_t signature=0;
    std::vector<uint32_t> scratch;
    // Only the explicit exact CPU capture route keeps these bounded bytes.
    // Never use a hash-only compacted-buffer reuse as a caster certificate.
    std::vector<uint32_t> verifiedCpuIndices;
    gfx::BufferHandle verifiedBuffer{};
    uint64_t uploads=0, reuses=0;
    // Immutable per selection: a new buffer only when the selection changes;
    // replaced buffers are destroyed after kRetireAfter further prepares,
    // when no in-flight frame can still read them.
    static constexpr uint64_t kRetireAfter=16;
    uint64_t prepares=0;
    std::vector<std::pair<gfx::BufferHandle,uint64_t>> retired;
    void collect(gfx::Device& dev){
        size_t keep=0;
        for(auto& r:retired){ if(prepares-r.second>=kRetireAfter) dev.destroyBuffer(r.first); else retired[keep++]=r; }
        retired.resize(keep);
    }
    void release(gfx::Device& dev){
        if(buffer.valid())dev.destroyBuffer(buffer);
        for(auto& r:retired)dev.destroyBuffer(r.first);
        retired.clear(); buffer={}; capacityBytes=0; signature=0;
        std::vector<uint32_t>().swap(verifiedCpuIndices);verifiedBuffer={};
    }
};
class PortableSource final {
public:
    PortableSource() = default;
    PortableSource(const PortableSource&) = delete;
    PortableSource& operator=(const PortableSource&) = delete;
    ~PortableSource() { if(imageAliasProof_)imageAliasProof_->revoke(); }
    // Native device must still be passed to shutdown explicitly.

    // indexBudgetBytes==0 preserves the fully resident Stage 14 index path.
    // Positive budgets opt in to real, root-first compact GPU index residency.
    bool stage(gfx::Device& device, const Model& source,
               const ModelAsset& asset, std::string* error = nullptr,
               size_t indexBudgetBytes = 0,
               bool preferIncremental = false,
               size_t uploadBudgetBytes = 0,
               std::shared_ptr<DiskIndexPages> diskPages = {});
    bool streamingEnabled() const { return bool(streaming_); }
    // Opt-in before stage(): stream whole mesh pages (vertex records with
    // their indices) from a mesh-page archive into a vertex arena of this
    // many bytes. The source Model then needs no vertex or index buffer:
    // uploadModel() with empty geometry still provides materials/textures,
    // and its primitives only declare firstVertex/vertexCount/indexCount.
    // Requires an index budget, incremental Metal/Vulkan and a mesh-page
    // archive; refused otherwise, so the host can stage full geometry.
    // Resident-view packets, CPU captures, compaction, MACRO and VSM leaf
    // proofs read the source buffers and are unavailable in this mode.
    void setVertexStreaming(size_t vertexBudgetBytes) { vertexBudget_=vertexBudgetBytes; }
    bool vertexStreaming() const { return meshPages_; }
    const IndexResidencyStats* residencyStats() const {
        return streaming_ ? &streaming_->stats() : nullptr;
    }
    // Called BEFORE any Renderer3D::drawModel in the new submission epoch,
    // once per source after merging demands from all its instances/passes.
    bool updateResidency(const std::vector<IndexDemand>& demands,
                         std::string* error = nullptr,
                         size_t uploadAllowanceBytes = SIZE_MAX);
    // Predict ideal clusters from immutable CPU hierarchy (NOT current GPU
    // mask). Does not submit, allocate or mutate; appends only valid demands.
    bool collectResidencyDemands(const mat4& instanceWorld,
                     const std::vector<PortablePassView>& passes,
                     bool forceFinestForUnspecifiedPass,
                     std::vector<IndexDemand>& out,
                     const PortableLodHistory* temporalHistory = nullptr,
                     float hysteresisFraction = 0.f) const;
    bool prepareModel(const mat4& instanceWorld,
                      const std::vector<PortablePassView>& passes,
                      bool forceFinestForUnspecifiedPass,
                      Model& output, std::string* error = nullptr,
                      PortableLodHistory* temporalHistory = nullptr,
                      float hysteresisFraction = 0.f,
                      PortableCompactBuffer* compact = nullptr,
                      PortableCpuIndexCapture* capture = nullptr);
    // Independent auxiliary view selection over an immutable, complete,
    // fully resident sidecar. No compact buffers, streaming, temporal state,
    // primary CPU capture invalidation, debug publication or MACRO receipts.
    // Output must be a separate host-owned alias, retained with its source
    // and sidecar until all consumers have finished. On refusal unchanged.
    // This is geometry selection, NOT a VSM colour-receiver certificate.
    bool prepareResidentViewAlias(const mat4& instanceWorld,
                      const std::vector<PortablePassView>& passes,
                      bool forceFinestForUnspecifiedPass,
                      Model& output, std::string* error = nullptr);
    // Seal a distinct immutable alias and exact view receipt for one native
    // GPU submission. No ownership of source GPU resources is transferred.
    std::unique_ptr<const ResidentViewPacket> prepareResidentViewPacket(
        uint64_t view,const mat4& world,const std::vector<PortablePassView>& passes,
        bool forceFinestForUnspecifiedPass,std::string* error=nullptr);
    // Optional exact leaf proof: call before the immutable original upload,
    // after upload preparation. Cannot replace a staged source's proof.
    void prepareSunVsmLeafProof(const Model& source,const ModelAsset& asset);
    bool validFor(const Model& source) const;
    SunVsmStrataBinding sunVsmLeafBinding(const Model& source,uint32_t mesh,uint32_t primitive)const;
    // Advisory demand merged by GeometryScene before its existing upload budget.
    void collectSunVsmResidencyDemands(const mat4& world,const SunVsmProjection& projection,
        const SunVsmFrame& frame,std::span<const SunVsmRequest> requests,
        size_t& remainingTests,size_t& remainingLeaves,size_t& remainingRecords,
        std::vector<IndexDemand>& out)const;
    // Same live staging generation, not merely the same source address.
    bool ownsAlias(const Model& alias) const noexcept {
        return imageAliasProof_&&alias.portableImageAliasProof.lock()==imageAliasProof_&&
            imageAliasProof_->source()==source_;
    }
    std::span<const ModelVertex> capturedCpuVertices(const Model& alias,
            const mat4& world,const PortableCpuIndexCapture& capture)const;
    std::span<const uint32_t> capturedCpuIndices(const Model& alias,const mat4& world,
            const PortableCpuIndexCapture& capture,size_t mesh,size_t primitive)const;
    // Read-only exact prepared alias ranges, not another frontier selection.
    // Fully resident, non-compacted, complete source only. The caller must
    // hold the source/asset/alias at the same immutable submission barrier.
    // Spans borrow the original CPU vertex/index storage; never retain them
    // past the synchronous consumer call or after any source mutation.
    std::span<const ModelVertex> preparedCpuVertices(const Model& alias)const;
    std::span<const uint32_t> preparedCpuIndices(const Model& alias,
                                                 size_t mesh,size_t primitive)const;
    // Must be called with the same live device used by stage(). A wrong
    // device is refused without destroying foreign RHI buffer handles.
    void shutdown(gfx::Device& device);
    const PortableRenderStats& stats() const { return stats_; }
    // Debug visualisation only (default OFF). When enabled, every successful
    // prepareModel publishes the exact selected frontier it wrote into the
    // alias. Failed preparations leave the previous record untouched, like
    // the alias itself. Never read back from GPU; never alters selection.
    void setDebugCaptureEnabled(bool on) {
        debugCapture_=on;
        if(!on)std::vector<SelectedCluster>().swap(debugSelection_);
    }
    bool debugCaptureEnabled() const { return debugCapture_; }
    // Draw adjacent selected clusters of one source primitive as a single
    // primitive (fewer draws; per-cluster culling becomes per-run). Off by
    // default: one primitive per selected cluster, as before.
    void setMergeAdjacentClusters(bool on) { mergeAdjacent_=on; }
    // Compacted submission (set before stage): the selected clusters of each
    // source primitive are copied into one per-instance dynamic index stream,
    // so a multi-million triangle source draws one primitive per material
    // instead of one per cluster. Re-uploaded only when the selection
    // changes. Non-streaming sources only; keeps a CPU copy of the indices.
    void setCompactSelection(bool on) { compactSelection_=on; }
    bool compactSelection() const { return compactSelection_ && cpuGather_; }
    // Bytes of the compressed CPU index copy kept for compacted submission.
    size_t cpuIndexBytes() const { return cpuIndices_.bytes(); }
    // GPU bytes of the full index stream (0 when compacted-only).
    size_t gpuIndexBytes() const { return meshTableBytes_ + (sidecarSkipped_ ? 0 : size_t(indexCount_)*4u); }
    bool mergeAdjacentClusters() const { return mergeAdjacent_; }
    const std::vector<SelectedCluster>& debugSelection() const {
        return debugSelection_;
    }
    const ModelAsset* debugAsset() const { return asset_; }
    gfx::BufferHandle indexBuffer() const { return indexBuffer_; }
    uint32_t firstIndex() const { return firstIndex_; }
    // Partial sources: materials of primitives STRATA did not stage (e.g.
    // blended glass). The host draws the original model with this mask.
    const std::vector<uint8_t>& legacyMaterialMask() const { return legacyMaterialMask_; }
    bool partial() const { return !legacyMaterialMask_.empty(); }
private:
    friend class aiverse::render::GeometryScene;
    bool prepareModelImpl(const mat4&,const std::vector<PortablePassView>&,
                          bool,Model&,std::string*,PortableLodHistory*,float,
                          PortableCompactBuffer*,PortableCpuIndexCapture*,bool isolated);
    std::shared_ptr<const uint8_t> sunVsmResidencyEpoch_;
    bool sunVsmDiskStream_=false;
    size_t sunVsmDiskReferenceBytes_=0;
    // Opt-in scene owner reserves existing immutable CPU payload; no copy.
    size_t retainSunVsmDiskReference(size_t remainingSceneBytes)noexcept;
    mutable std::map<std::pair<uint32_t,uint32_t>,
        std::shared_ptr<const std::vector<SunVsmStrataPageRange>>> sunVsmResidentRanges_;
    const Model* sunVsmProofSource_=nullptr;
    const ModelAsset* sunVsmProofAsset_=nullptr;
    uint64_t sunVsmProofRevision_=0;
    std::map<std::pair<uint32_t,uint32_t>,std::shared_ptr<const std::vector<SunVsmStrataLeaf>>> sunVsmLeafProofs_;
    bool sunVsmCoarseProofComplete_=false;
    gfx::Device* device_ = nullptr; // borrowed: index handles belong to this RHI device
    const Model* source_ = nullptr; // borrowed, never dereference after unload
    std::shared_ptr<const PortableImageAliasProof> imageAliasProof_;
    const ModelAsset* asset_ = nullptr; // borrowed immutable CPU asset
    gfx::BufferHandle indexBuffer_{};
    std::vector<gfx::BufferHandle> meshTables_;
    size_t meshTableBytes_=0;
    // Dedicated GLES3/Vulkan sidecars borrow the source VB/IB, but do not
    // own a GeometryPool lease. Snapshot the original binding to reject
    // source unload/reupload even when callers forget a revision bump.
    gfx::BufferHandle sourceVertexBuffer_{}, sourceIndexBuffer_{};
    uint32_t sourceFirstIndex_ = 0;
    GeometryPoolIndexSpan pooledIndices_;
    std::unique_ptr<IndexResidency> streaming_;
    size_t vertexBudget_ = 0; // requested before stage
    bool meshPages_ = false;  // staged with streamed vertex pages
    bool dedicated_ = false;
    uint32_t firstIndex_ = 0, indexCount_ = 0;
    uint32_t baseVertex_ = 0;
    uint64_t sourceGeometryRevision_ = 0;
    uint64_t sourceMaterialRevision_ = 0;
    std::vector<uint32_t> primitiveOffsets_;
    std::vector<uint8_t> legacyMaterialMask_;
    bool compactSelection_=false;
    bool cpuGather_=false; // compacted submission gathers from cpuIndices_
    CompressedIndexStore cpuIndices_;
    bool sidecarSkipped_=false; // compacted-only: the full index stream was not uploaded
    PortableRenderStats stats_{};
    bool debugCapture_ = false;
    bool mergeAdjacent_ = false;
    std::vector<SelectedCluster> debugSelection_;
    uint64_t captureEpoch_=0;
    void invalidateCpuCapture()noexcept{if(++captureEpoch_==0)++captureEpoch_;}
    std::map<std::pair<uint32_t,uint32_t>,std::shared_ptr<const macro::SurfaceRayTrianglePatch>> macroClusterPatches_;
    std::shared_ptr<const uint8_t> macroClusterEpoch_; // revoke all published aliases before a residency update
};

} // namespace aiverse::render::strata
