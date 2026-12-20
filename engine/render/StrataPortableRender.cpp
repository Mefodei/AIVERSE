#include <cstdint>
#include "StrataPortableRender.h"
#include "MacroSurfaceRayStrataProof.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <memory>
#include <set>
#include <utility>

namespace aiverse::render::strata {
namespace {
bool fail(std::string* error,const char* reason) {
    if(error)*error=reason;
    return false;
}
// Whole cluster hierarchy of one source (leaves + simplified parents).
// Multi-million triangle sources need ~100 MB; streaming budgets stay separate.
constexpr size_t kMaxIndexBytes=256u*1024u*1024u;
constexpr size_t kMaxSelectedPrimitives=65536;

bool safePrimitive(const Model& source,uint32_t mesh,uint32_t primitive,
                   uint32_t material){
    if(mesh>=source.meshes.size()||material>=source.materials.size()||
       primitive>=source.meshes[mesh].primitives.size())
        return false;
    const auto& m=source.meshes[mesh];
    const auto& p=m.primitives[primitive];
    const auto& mat=source.materials[material];
    // Root meshes may have normal authored/generated alternative LODs:
    // portable Strata replaces their runtime selection without changing
    // the still-available original source LOD chain for Legacy fallback.
    return !m.deformable &&
           p.material==int(material) && !p.morphTargets &&
           !p.jointPalette.size() && p.variantMaterial.empty() &&
           p.indexCount>0 && p.indexCount%3==0 &&
           mat.alpha==AlphaMode::Opaque && !mat.transparent &&
           !mat.shaderGraph;
}
bool safeSource(const Model& source,bool streamedVertices=false){
    // Existing legacy GeometryData is optional source-side acceleration
    // metadata. The portable alias deliberately does NOT borrow that data,
    // so its cluster LOD cannot be applied twice. Many GeometryScene sources
    // have prepareGeometry() enabled before portable Strata staging.
    // Streamed mesh pages: the source keeps no geometry buffers at all.
    if(source.hasPortableImageAlias()||
       (!streamedVertices&&(!source.vb.valid()||!source.ib.valid()))||
       !source.skins.empty()||!source.clips.empty()||
       !source.variants.empty()||source.morphTex.valid()||
       source.nodes.empty()||source.meshes.empty()||
       source.materials.empty()||source.bindWorld.size()!=source.nodes.size()||
       source.gpuBaseVertex>uint32_t(std::numeric_limits<int32_t>::max()))
        return false;
    for(const auto& node:source.nodes)
        if(node.skin>=0 || node.runtimeMutable) return false;
    return true;
}
// Build optional immutable node certificates from the very same asset
// index words passed to sidecar upload. Do not retain an asset/Model pin.
// Disk pages are deliberately excluded until exact uploaded bytes (not
// their checksum alone) can authorize a matching node.
macro::SurfaceRayStrataPatches buildMacroClusterPatches(const Model& source,const ModelAsset& asset)noexcept{
    macro::SurfaceRayStrataPatches out;
    const auto& c=source.macroSurfaceRayPlanarCatalog;
    if(!macro::surfaceRayStrataReplayOptIn()||!c||!macro::liveSurfaceRayStrataSource(source,*c))return out;
    try{
        uint32_t visits=0,faces=0;
        for(uint32_t i=0;i<asset.primitives.size()&&visits<macro::maxSurfaceRayClusterNodeVisits;++i){
            const auto& entry=asset.primitives[i];
            // Bound even the traversal of unmatched source primitives.
            ++visits;
            const auto found=std::find_if(c->strataSources.begin(),c->strataSources.end(),[&](const auto& p){
                return p.mesh==entry.mesh&&p.primitive==entry.primitive;
            });
            if(found==c->strataSources.end())continue;
            const auto& primitive=source.meshes[entry.mesh].primitives[entry.primitive];
            if(found->firstIndex!=primitive.firstIndex||found->indexCount!=primitive.indexCount)continue;
            macro::SurfaceRayClusterIndexLookup lookup;
            if(!macro::buildSurfaceRayStrataLookup(*found,lookup))continue;
            const auto& g=entry.geometry;
            for(uint32_t n=0;n<g.nodes.size()&&visits<macro::maxSurfaceRayClusterNodeVisits;++n){
                ++visits;
                const auto& node=g.nodes[n];
                if(!node.indexCount||node.indexCount%3u||node.indexCount/3u>macro::maxSurfaceRayClusterFaces||
                   node.indexCount/3u>macro::maxSurfaceRayClusterCertifiedFaces-faces||
                   node.firstIndex>g.indices.size()||node.indexCount>g.indices.size()-node.firstIndex)continue;
                auto patch=macro::buildSurfaceRayStrataPatch(*found,lookup,
                    std::span<const uint32_t>(g.indices.data()+node.firstIndex,node.indexCount),node.firstIndex);
                if(!patch)continue;
                faces+=uint32_t(patch->faces.size());out.emplace(std::pair{i,n},std::move(patch));
            }
        }
        return out;
    }catch(...){return {};}
}
} // namespace

void PortableSource::prepareSunVsmLeafProof(const Model& source,const ModelAsset& asset){
    if(device_||source_)return; // do not mutate a published sidecar
    sunVsmLeafProofs_.clear();sunVsmProofSource_=nullptr;sunVsmProofAsset_=nullptr;
    sunVsmProofRevision_=0;sunVsmCoarseProofComplete_=false;
    // CPU arrays must be the exact source of the forthcoming upload, not
    // optional retained picking data from an already uploaded model.
    if(source.vb.valid()||source.ib.valid()||!source.uploadPrepared)return;
    try{
        size_t remaining=kSunVsmMaxStrataProofIndices;
        size_t leafBudget=16384;
        // Bound additional parent-index inspection separately from exact
        // leaves. A refused coarse proof must not invalidate exact leaves.
        size_t parentBudget=kSunVsmMaxStrataProofIndices;
        size_t coarsePrimitives=0;
        for(const auto& entry:asset.primitives){
            if(!safePrimitive(source,entry.mesh,entry.primitive,entry.material))continue;
            const auto& p=source.meshes[entry.mesh].primitives[entry.primitive];
            if(p.firstIndex>source.indices.size()||p.indexCount>source.indices.size()-p.firstIndex||
               p.indexCount>remaining)continue;
            remaining-=p.indexCount;
            std::vector<SunVsmStrataLeaf> leaves;
            if(!sunVsmBuildStrataLeaves(entry.geometry,
                std::span<const uint32_t>(source.indices).subspan(p.firstIndex,p.indexCount),
                source.vertices,leaves)||leaves.size()>leafBudget)continue;
            leafBudget-=leaves.size();
            bool parentSafe=true;
            const auto& g=entry.geometry;
            std::vector<uint32_t> allowed(source.indices.begin()+p.firstIndex,
                source.indices.begin()+p.firstIndex+p.indexCount);
            std::sort(allowed.begin(),allowed.end());
            allowed.erase(std::unique(allowed.begin(),allowed.end()),allowed.end());
            for(size_t n=0;n<g.nodes.size()&&parentSafe;++n){
                const auto& node=g.nodes[n];
                if(!node.childCount)continue;
                if(!node.indexCount||node.indexCount%3||node.indexCount>parentBudget||
                   node.firstIndex>g.indices.size()||node.indexCount>g.indices.size()-node.firstIndex){
                    parentSafe=false;break;
                }
                parentBudget-=node.indexCount;
                const auto& b=g.bounds[n];
                const SunVsmWorldBounds box{{b.min[0],b.min[1],b.min[2]},
                                            {b.max[0],b.max[1],b.max[2]}};
                if(!box.valid()){parentSafe=false;break;}
                for(size_t k=node.firstIndex;k<size_t(node.firstIndex)+node.indexCount;++k){
                    const auto idx=g.indices[k];
                    if(idx>=source.vertices.size()||!std::binary_search(allowed.begin(),allowed.end(),idx)){
                        parentSafe=false;break;
                    }
                    const auto v=source.vertices[idx].pos;
                    if(!sunVsmFinitePoint(v)||v.x<box.lo.x||v.x>box.hi.x||
                       v.y<box.lo.y||v.y>box.hi.y||v.z<box.lo.z||v.z>box.hi.z){
                        parentSafe=false;break;
                    }
                }
            }
            if(parentSafe)++coarsePrimitives;
            sunVsmLeafProofs_.emplace(std::pair{entry.mesh,entry.primitive},
                std::make_shared<const std::vector<SunVsmStrataLeaf>>(std::move(leaves)));
        }
        sunVsmProofSource_=&source;sunVsmProofAsset_=&asset;sunVsmProofRevision_=source.geometryRevision;
        sunVsmCoarseProofComplete_=!asset.primitives.empty()&&coarsePrimitives==asset.primitives.size()&&
            sunVsmLeafProofs_.size()==asset.primitives.size();
    }catch(...){sunVsmLeafProofs_.clear();sunVsmCoarseProofComplete_=false;}
}
size_t PortableSource::retainSunVsmDiskReference(size_t remainingSceneBytes)noexcept{
    sunVsmDiskReferenceBytes_=0;
    if(!sunVsmDiskStream_||!streaming_||!asset_||sunVsmLeafProofs_.empty())return 0;
    const size_t limit=std::min(remainingSceneBytes,size_t(16)*1024*1024);
    size_t bytes=0;
    // Keep the existing immutable archive reference, rather than copying
    // individual leaf payloads. The disk owner compares every uploaded
    // page against these exact words, not only its archive checksum.
    for(const auto& part:asset_->primitives){
        const auto& indices=part.geometry.indices;
        if(indices.empty()||indices.capacity()>(limit-bytes)/sizeof(uint32_t))return 0;
        bytes+=indices.capacity()*sizeof(uint32_t);
    }
    sunVsmDiskReferenceBytes_=bytes;return bytes;
}
void PortableSource::collectSunVsmResidencyDemands(const mat4& world,
        const SunVsmProjection& projection,const SunVsmFrame& frame,
        std::span<const SunVsmRequest> requests,size_t& remainingTests,
        size_t& remainingLeaves,size_t& remainingRecords,std::vector<IndexDemand>& out)const{
    if(!streaming_||!source_||!validFor(*source_)||
       (sunVsmDiskStream_&&!sunVsmDiskReferenceBytes_)||
       sunVsmProofSource_!=source_||sunVsmProofAsset_!=asset_||
       sunVsmProofRevision_!=source_->geometryRevision||
       !projection.valid()||frame.spaceRevision!=projection.spaceRevision||
       requests.empty()||source_->bindWorld.size()!=source_->nodes.size())return;
    try{
        std::vector<SunVsmBounds> projected;
        std::vector<SunVsmStrataDemandHit> hits;
        for(size_t p=0;p<asset_->primitives.size();++p){
            if(!remainingTests||!remainingLeaves||!remainingRecords)return;
            const auto& entry=asset_->primitives[p];
            const auto proof=sunVsmLeafProofs_.find({entry.mesh,entry.primitive});
            if(proof==sunVsmLeafProofs_.end()||
               !safePrimitive(*source_,entry.mesh,entry.primitive,entry.material)||
               (sunVsmDiskStream_&&entry.geometry.indices.empty())||
               !source_->materials[entry.material].castShadow)continue;
            const auto& leaves=*proof->second;
            for(size_t n=0;n<source_->nodes.size();++n){
                if(source_->nodes[n].mesh!=int(entry.mesh))continue;
                if(!remainingTests||!remainingRecords||leaves.size()>remainingLeaves)return;
                remainingLeaves-=leaves.size();
                if(!sunVsmProjectStrataLeaves(leaves,world*source_->bindWorld[n],projection,projected))continue;
                if(!sunVsmCollectStrataDemandHits(leaves,projected,requests,frame,
                    remainingTests,remainingRecords,hits))continue;
                for(const auto& hit:hits){
                    if(!remainingRecords)return;
                    out.push_back({uint32_t(p),hit.node,hit.priority});
                    --remainingRecords;
                }
            }
        }
    }catch(...){/* Advisory hints may be omitted; ordinary demand survives. */}
}

SunVsmStrataBinding PortableSource::sunVsmLeafBinding(const Model& source,uint32_t mesh,uint32_t primitive)const{
    if(!validFor(source)||(sunVsmDiskStream_&&!sunVsmDiskReferenceBytes_)||sidecarSkipped_||!indexBuffer_.valid()||
       sunVsmProofSource_!=&source||sunVsmProofAsset_!=asset_||
       sunVsmProofRevision_!=source.geometryRevision)return {};
    const auto proof=sunVsmLeafProofs_.find({mesh,primitive});
    if(proof==sunVsmLeafProofs_.end()||primitiveOffsets_.size()!=asset_->primitives.size())return {};
    for(size_t i=0;i<asset_->primitives.size();++i){
        const auto& entry=asset_->primitives[i];
        if(entry.mesh!=mesh||entry.primitive!=primitive)continue;
        if(!safePrimitive(source,mesh,primitive,entry.material))return {};
        if(streaming_){
            if(!sunVsmResidencyEpoch_)return {};
            // Refuse if the owner subsequently discarded the reference.
            if(sunVsmDiskStream_&&entry.geometry.indices.empty())return {};
            try{
                const auto key=std::pair{mesh,primitive};
                auto cached=sunVsmResidentRanges_.find(key);
                if(cached==sunVsmResidentRanges_.end()){
                    std::vector<SunVsmStrataPageRange> ranges;
                    ranges.reserve(proof->second->size());
                    gfx::BufferInfo ib{};
                    if(!device_->bufferInfo(indexBuffer_,ib))return {};
                    for(const auto& leaf:*proof->second){
                        const auto span=streaming_->span(uint32_t(i),leaf.node);
                        const uint64_t end=uint64_t(span.firstIndex)+span.indexCount;
                        if(span.valid()&&span.indexCount==leaf.indexCount&&end<=UINT32_MAX&&
                           end*sizeof(uint32_t)<=ib.logicalBytes)
                            ranges.push_back({span.firstIndex,span.indexCount});
                        else ranges.push_back({});
                    }
                    cached=sunVsmResidentRanges_.emplace(key,
                        std::make_shared<const std::vector<SunVsmStrataPageRange>>(std::move(ranges))).first;
                }
                return {indexBuffer_,0,proof->second,cached->second,sunVsmResidencyEpoch_};
            }catch(...){return {};}
        }
        const uint64_t start=uint64_t(firstIndex_)+primitiveOffsets_[i];
        gfx::BufferInfo ib{};
        if(!device_->bufferInfo(indexBuffer_,ib)||start>UINT32_MAX)return {};
        for(const auto& leaf:*proof->second){
            const auto end=uint64_t(leaf.firstIndex)+leaf.indexCount;
            if(uint64_t(primitiveOffsets_[i])+end>indexCount_||
               start+end>UINT32_MAX||(start+end)*sizeof(uint32_t)>ib.logicalBytes)return {};
        }
        return {indexBuffer_,uint32_t(start),proof->second,{},{}};
    }
    return {};
}

bool PortableSource::validFor(const Model& source) const {
    return source_==&source && imageAliasProof_ &&
           imageAliasProof_->source(device_)==&source && device_ && device_->gpuHealthy() &&
           asset_ && (indexBuffer_.valid() || sidecarSkipped_) &&
           (!streaming_ ||
            (streaming_->valid() && streaming_->buffer()==indexBuffer_)) &&
           (!meshPages_ || (streaming_ && streaming_->meshPages())) &&
           sourceGeometryRevision_==source.geometryRevision &&
           sourceMaterialRevision_==source.materialRevision &&
           (meshPages_ || (source.vb.valid() && source.ib.valid())) &&
           source.vb==sourceVertexBuffer_ && source.ib==sourceIndexBuffer_ &&
           source.gpuBaseVertex==baseVertex_ &&
           source.gpuFirstIndex==sourceFirstIndex_ &&
           (streaming_ || sidecarSkipped_ ||
            (pooledIndices_.valid()
                ? auxiliaryGeometryIndicesValidFor(pooledIndices_,source)
                : dedicated_));
}

std::span<const ModelVertex> PortableSource::capturedCpuVertices(const Model& alias,
        const mat4& world,const PortableCpuIndexCapture& c)const {
    if(c.owner_!=this||c.alias_!=&alias||c.epoch_!=captureEpoch_||
       !source_||!validFor(*source_)||partial()||
       alias.vb!=c.vb_||alias.ib!=c.ib_||alias.gpuBaseVertex!=c.baseVertex_||
       alias.gpuFirstIndex!=c.firstIndex_||alias.geometry||
       alias.geometryRevision!=sourceGeometryRevision_||
       alias.materialRevision!=sourceMaterialRevision_||
       alias.meshes.size()!=c.ranges_.size()||alias.nodes.size()!=source_->nodes.size()||
       !std::equal(world.m,world.m+16,c.world_.m))return {};
    return source_->vertices;
}
std::span<const uint32_t> PortableSource::capturedCpuIndices(const Model& alias,const mat4& world,
        const PortableCpuIndexCapture& c,size_t mesh,size_t primitive)const {
    if(capturedCpuVertices(alias,world,c).empty()||mesh>=c.ranges_.size()||
       primitive>=c.ranges_[mesh].size()||primitive>=alias.meshes[mesh].primitives.size()||
       c.ranges_[mesh].size()!=alias.meshes[mesh].primitives.size())return {};
    const auto& p=alias.meshes[mesh].primitives[primitive];
    const auto& r=c.ranges_[mesh][primitive];
    if(p.firstIndex!=r.first||p.indexCount!=r.count||p.material!=r.material||
       r.indices.size()!=p.indexCount)return {};
    return r.indices;
}

std::span<const ModelVertex> PortableSource::preparedCpuVertices(const Model& alias)const {
    if(!source_||!validFor(*source_)||partial()||streaming_||sidecarSkipped_||
       alias.vb!=source_->vb||alias.ib!=indexBuffer_||
       alias.gpuBaseVertex!=baseVertex_||alias.gpuFirstIndex!=firstIndex_||
       alias.geometryRevision!=sourceGeometryRevision_||
       alias.materialRevision!=sourceMaterialRevision_||alias.geometry||
       alias.nodes.size()!=source_->nodes.size()||alias.meshes.size()!=source_->meshes.size())
        return {};
    return source_->vertices;
}
std::span<const uint32_t> PortableSource::preparedCpuIndices(
        const Model& alias,size_t mesh,size_t primitive)const {
    if(preparedCpuVertices(alias).empty()||mesh>=alias.meshes.size()||
       primitive>=alias.meshes[mesh].primitives.size()||
       primitiveOffsets_.size()!=asset_->primitives.size())return {};
    const auto& definition=alias.meshes[mesh];
    if(!definition.lods.empty()||definition.shadowBatch.indexCount||!definition.materialBatches.empty())
        return {};
    const auto& p=definition.primitives[primitive];
    if(!p.indexCount||p.indexCount%3||p.material<0||
       uint64_t(p.firstIndex)+p.indexCount>indexCount_)return {};
    // The alias offsets are relative to the exact combined auxiliary
    // stream. Adjacent clusters can be merged, but never across source
    // primitive entries. No GPU base offset is added to CPU array indices.
    const auto it=std::upper_bound(primitiveOffsets_.begin(),primitiveOffsets_.end(),p.firstIndex);
    if(it==primitiveOffsets_.begin())return {};
    const size_t ordinal=size_t(it-primitiveOffsets_.begin()-1);
    const auto& entry=asset_->primitives[ordinal];
    if(entry.mesh!=mesh||entry.material!=uint32_t(p.material)||
       !safePrimitive(*source_,entry.mesh,entry.primitive,entry.material))return {};
    const size_t first=size_t(p.firstIndex)-primitiveOffsets_[ordinal];
    const auto& indices=entry.geometry.indices;
    if(first>indices.size()||p.indexCount>indices.size()-first)return {};
    return std::span<const uint32_t>(indices).subspan(first,p.indexCount);
}

void CompressedIndexStore::build(const std::vector<uint32_t>& indices) {
    clear();
    size_=indices.size();
    blocks_.reserve((indices.size()+kBlock-1)/kBlock);
    for(size_t at=0;at<indices.size();at+=kBlock){
        const size_t end=std::min(indices.size(),at+kBlock);
        uint32_t lo=UINT32_MAX,hi=0;
        for(size_t k=at;k<end;++k){lo=std::min(lo,indices[k]);hi=std::max(hi,indices[k]);}
        Block b;
        b.base=lo;
        b.wide=hi-lo>0xffffu;
        b.offset=uint32_t(b.wide?wide_.size():narrow_.size());
        for(size_t k=at;k<end;++k){
            if(b.wide)wide_.push_back(indices[k]);
            else narrow_.push_back(uint16_t(indices[k]-lo));
        }
        blocks_.push_back(b);
    }
    narrow_.shrink_to_fit();wide_.shrink_to_fit();
}
void CompressedIndexStore::gather(uint32_t first,uint32_t count,std::vector<uint32_t>& out) const {
    size_t at=first;
    const size_t end=std::min<size_t>(size_,size_t(first)+count);
    while(at<end){
        const Block& b=blocks_[at/kBlock];
        const size_t blockEnd=std::min(end,(at/kBlock+1)*size_t(kBlock));
        const size_t inBlock=at%kBlock;
        if(b.wide)out.insert(out.end(),wide_.begin()+b.offset+inBlock,wide_.begin()+b.offset+inBlock+(blockEnd-at));
        else for(size_t k=0;k<blockEnd-at;++k)out.push_back(b.base+narrow_[b.offset+inBlock+k]);
        at=blockEnd;
    }
}

bool PortableSource::stage(gfx::Device& dev,const Model& source,
                           const ModelAsset& asset,std::string* error,
                           size_t indexBudgetBytes,bool preferIncremental,
                           size_t uploadBudgetBytes,
                           std::shared_ptr<DiskIndexPages> diskPages){
    if(error)error->clear();
    if(device_ || source_ || indexBuffer_.valid() || pooledIndices_.valid())
        return fail(error,"portable Strata source already staged; shutdown first");
    if((dev.info().backend!=gfx::Backend::Metal &&
        dev.info().backend!=gfx::Backend::Vulkan &&
        dev.info().backend!=gfx::Backend::GLES3 &&
        dev.info().backend!=gfx::Backend::GL33) ||
       !dev.gpuHealthy() || !safeSource(source,vertexBudget_!=0))
        return fail(error,"backend or source is not compatible with portable rigid Strata");
    if(vertexBudget_ && (!indexBudgetBytes || !preferIncremental ||
                         !diskPages || !diskPages->meshPages()))
        return fail(error,"STRATA vertex streaming needs an index budget, incremental RHI and a mesh-page archive");
    if(asset.primitives.empty())
        return fail(error,"no staged Strata primitives");
    // Partial models: unstaged primitives keep the Legacy path, selected by
    // material. A material shared by staged and unstaged primitives cannot
    // be split that way, so such a model stays entirely Legacy.
    std::set<std::pair<uint32_t,uint32_t>> skippedPrims;
    std::vector<uint8_t> legacyMask;
    if(!asset.skipped.empty()){
        legacyMask.assign(source.materials.size(),0);
        for(const auto& skip:asset.skipped){
            if(skip.mesh>=source.meshes.size() ||
               skip.primitive>=source.meshes[skip.mesh].primitives.size())
                return fail(error,"invalid skipped Strata primitive");
            const int material=source.meshes[skip.mesh].primitives[skip.primitive].material;
            if(material<0 || size_t(material)>=legacyMask.size())
                return fail(error,"skipped Strata primitive has no material");
            legacyMask[size_t(material)]=1;
            skippedPrims.insert({skip.mesh,skip.primitive});
        }
        for(const auto& entry:asset.primitives)
            if(entry.material<legacyMask.size() && legacyMask[entry.material])
                return fail(error,"partial Strata model shares a material between staged and legacy primitives");
    }

    // Whole-source opt-in only: no silent loss of primitives or materials.
    // RHI source CPU streams may have been cleared by uploadModel().
    std::set<std::pair<uint32_t,uint32_t>> covered;
    uint64_t sourceVertexCeiling=0, stagedIndices=0;
    for(size_t mesh=0;mesh<source.meshes.size();++mesh){
        const auto& m=source.meshes[mesh];
        for(const auto& p:m.primitives){
            const uint64_t end=uint64_t(p.firstVertex)+p.vertexCount;
            sourceVertexCeiling=std::max(sourceVertexCeiling,end);
        }
    }
    if(!sourceVertexCeiling || sourceVertexCeiling>uint32_t(-1))
        return fail(error,"source vertex bounds unavailable after upload");

    std::vector<uint32_t> combined;
    std::vector<uint32_t> offsets;
    offsets.reserve(asset.primitives.size());
    for(const auto& entry:asset.primitives){
        const auto key=std::pair{entry.mesh,entry.primitive};
        if(!covered.insert(key).second ||
           !safePrimitive(source,entry.mesh,entry.primitive,entry.material) ||
           !validate(entry.geometry.nodes,entry.geometry.roots) ||
           entry.geometry.bounds.size()!=entry.geometry.nodes.size())
            return fail(error,"invalid or duplicate staged rigid material primitive");
        // A streamed source (index budget given) never uploads or copies the
        // whole hierarchy; its arena budget is checked by IndexResidency.
        if(entry.geometry.indices.empty() ||
           (!indexBudgetBytes &&
            stagedIndices+entry.geometry.indices.size()>kMaxIndexBytes/sizeof(uint32_t)) ||
           stagedIndices+entry.geometry.indices.size()>uint32_t(-1))
            return fail(error,"portable Strata source index budget exceeded");
        for(uint32_t idx:entry.geometry.indices)
            if(idx>=sourceVertexCeiling)
                return fail(error,"Strata index exceeds original vertex allocation");
        // Whole-primitive coverage is essential: an importer/streamer that
        // accidentally drops one leaf must never silently erase source
        // triangles. The CPU vertex/index data can be gone after upload,
        // but the immutable original Primitive::indexCount remains known.
        const auto& g=entry.geometry;
        uint64_t leafIndices=0;
        for(size_t nodeId=0;nodeId<g.nodes.size();++nodeId){
            const auto& n=g.nodes[nodeId];
            const auto& b=g.bounds[nodeId];
            if(!n.resident || n.materialGroup!=entry.material ||
               n.firstIndex>g.indices.size() ||
               n.indexCount>g.indices.size()-n.firstIndex)
                return fail(error,"Strata primitive includes nonresident or foreign material clusters");
            for(unsigned axis=0;axis<3;++axis)
                if(!std::isfinite(b.min[axis]) ||
                   !std::isfinite(b.max[axis]) ||
                   b.min[axis]>b.max[axis])
                    return fail(error,"nonfinite or inverted Strata cluster bounds");
            if(!n.childCount){
                leafIndices+=n.indexCount;
                continue;
            }
            for(uint32_t k=0;k<n.childCount;++k){
                const size_t childId=size_t(n.firstChild)+k;
                const auto& child=g.nodes[childId];
                const auto& cb=g.bounds[childId];
                if(n.geometricError<child.geometricError)
                    return fail(error,"nonconservative Strata parent LOD error");
                for(unsigned axis=0;axis<3;++axis)
                    if(b.min[axis]>cb.min[axis] ||
                       b.max[axis]<cb.max[axis])
                        return fail(error,"Strata parent bounds omit child geometry");
            }
        }
        if(leafIndices!=source.meshes[entry.mesh].primitives[entry.primitive].indexCount)
            return fail(error,"Strata leaf frontier does not cover full source primitive");
        offsets.push_back(uint32_t(stagedIndices));
        stagedIndices+=entry.geometry.indices.size();
        if(!indexBudgetBytes)
            combined.insert(combined.end(),entry.geometry.indices.begin(),
                            entry.geometry.indices.end());
    }
    // A regular prepared Model may contain generated alternate LOD meshes
    // appended by upload preparation. They are not independent source
    // objects. Require complete coverage of only meshes actually bound
    // by original Model nodes, leaving those alternate LODs available to
    // the untouched Legacy renderer on unsupported/fallback draw.
    for(const auto& node:source.nodes){
        if(node.mesh<0)continue;
        if(size_t(node.mesh)>=source.meshes.size())
            return fail(error,"source node references invalid mesh");
        for(uint32_t primitive=0;
            primitive<source.meshes[size_t(node.mesh)].primitives.size();
            ++primitive)
            if(!covered.count({uint32_t(node.mesh),primitive}) &&
               !skippedPrims.count({uint32_t(node.mesh),primitive}))
                return fail(error,"Strata stage misses a live source primitive");
    }
    if(!stagedIndices)return fail(error,"no portable Strata indices");
    // Allocate the CPU-only proof before any native sidecar allocation.
    auto proof=std::shared_ptr<const PortableImageAliasProof>(
        new PortableImageAliasProof(source,dev,source.imageAliasEpoch.pin()));

    // Optional provenance is assembled before uploading the validated
    // sidecar. A failure only declines MACRO; ordinary STRATA stays intact.
    auto macroPatches=diskPages?macro::SurfaceRayStrataPatches{}:buildMacroClusterPatches(source,asset);
    std::shared_ptr<const uint8_t> macroEpoch;
    if(!macroPatches.empty())try{macroEpoch=std::make_shared<const uint8_t>(0);}catch(...){macroPatches.clear();}

    GeometryPoolIndexSpan pooled;
    gfx::BufferHandle buffer;
    bool dedicated=false;
    uint32_t base=0;
    // Prefer the original source's pool, even on Vulkan without compute.
    // GLES3 normally has dedicated vertex/index buffers; allocate ONLY an
    // immutable auxiliary index stream, NEVER duplicate its vertex data.
    std::unique_ptr<IndexResidency> streaming;
    sunVsmDiskStream_=bool(diskPages);
    if(indexBudgetBytes){
        streaming=std::make_unique<IndexResidency>();
        if(!streaming->initialize(dev,asset,indexBudgetBytes,error,
                                  preferIncremental,uploadBudgetBytes,
                                  std::move(diskPages),vertexBudget_))
            return false;
        buffer=streaming->buffer();
        // The residency manager owns this dedicated index-only buffer.
        // Never hand it to the pooled allocator or destroy it twice.
    }else if(compactSelection_){
        // Compacted submission draws only from per-selection buffers built
        // from the compressed CPU copy: the full index stream (every level
        // of every cluster, as large as the whole hierarchy) is never needed
        // on the GPU. No upload: saves its whole size in GPU memory.
        sidecarSkipped_=true;
    }else if(source.geometryPoolPage &&
       uploadAuxiliaryGeometryIndices(dev,source,combined.data(),
                                      combined.size(),pooled)){
        buffer=pooled.buffer;
        base=pooled.firstIndex;
    }else{
        gfx::BufferDesc desc{};
        desc.type=gfx::BufferType::Index;
        desc.usage=gfx::Usage::Immutable;
        desc.size=combined.size()*sizeof(uint32_t);
        desc.data=combined.data();
        desc.label="Strata portable GLES3/Vulkan indexed LOD sidecar";
        buffer=dev.createBuffer(desc);
        if(!buffer.valid())
            return fail(error,"portable Strata index-only GPU upload failed");
        dedicated=true;
    }

    // Streamed index pages own a strict residency budget. Never pin an
    // additional full hierarchy behind that budget.
    if (!streaming && dev.supportsMeshletTables()) {
        meshTables_.resize(asset.primitives.size());
        for (size_t i=0;i<asset.primitives.size();++i) {
            const auto& part=asset.primitives[i];
            if (part.meshWords.empty() || part.meshGroups.size()!=part.geometry.nodes.size() ||
                part.meshWords.size()>(kMaxIndexBytes-meshTableBytes_)/4) continue;
            gfx::BufferDesc table{};
            table.type=gfx::BufferType::Storage;
            table.usage=gfx::Usage::Immutable;
            table.size=part.meshWords.size()*4;
            table.data=part.meshWords.data();
            table.label="STRATA cooked mesh groups";
            meshTables_[i]=dev.createBuffer(table);
            if (meshTables_[i].valid()) meshTableBytes_+=table.size;
        }
    }
    device_=&dev;
    source_=&source;
    imageAliasProof_=std::move(proof);
    asset_=&asset;
    sourceVertexBuffer_=source.vb;
    sourceIndexBuffer_=source.ib;
    sourceFirstIndex_=source.gpuFirstIndex;
    indexBuffer_=buffer;
    firstIndex_=base;
    baseVertex_=source.gpuBaseVertex;
    indexCount_=uint32_t(stagedIndices);
    sourceGeometryRevision_=source.geometryRevision;
    sourceMaterialRevision_=source.materialRevision;
    primitiveOffsets_=std::move(offsets);
    legacyMaterialMask_=std::move(legacyMask);
    pooledIndices_=std::move(pooled);
    dedicated_=dedicated;
    streaming_=std::move(streaming);
    meshPages_=streaming_ && streaming_->meshPages();
    if(meshPages_){
        // Leaf proofs and their bindings address the source VB/IB.
        sunVsmLeafProofs_.clear();sunVsmCoarseProofComplete_=false;
        sunVsmProofSource_=nullptr;sunVsmProofAsset_=nullptr;
    }
    if(streaming_&&!sunVsmLeafProofs_.empty())
        try{sunVsmResidencyEpoch_=std::make_shared<const uint8_t>(0);}catch(...){}

    // Compacted submission gathers from a compressed copy of the combined
    // stream; the owner may then release the asset's full 32-bit indices.
    cpuGather_=compactSelection_ && !streaming_;
    if(cpuGather_)cpuIndices_.build(combined);
    stats_={};
    stats_.pooledIndices=pooledIndices_.valid();
    stats_.dedicatedIndices=dedicated || bool(streaming_);
    stats_.streamingIndices=bool(streaming_);
    stats_.streamingVertices=meshPages_;
    stats_.residentVertexBytes=meshPages_ ? streaming_->stats().activeVertexBytes : 0;
    macroClusterPatches_=std::move(macroPatches);macroClusterEpoch_=std::move(macroEpoch);
    stats_.macroClusterCertificates=uint32_t(macroClusterPatches_.size());
    for(const auto& [key,patch]:macroClusterPatches_){(void)key;stats_.macroClusterFaces+=uint32_t(patch->faces.size());}
    stats_.residentIndexBytes=streaming_ ? streaming_->stats().activeBytes
                                       : uint64_t(indexCount_)*sizeof(uint32_t);
    return true;
}

bool PortableSource::collectResidencyDemands(
        const mat4& instanceWorld,
        const std::vector<PortablePassView>& passes,
        bool forceFinestForUnspecifiedPass,
        std::vector<IndexDemand>& output,
        const PortableLodHistory* temporalHistory,
        float hysteresisFraction) const {
    if (!streaming_ || !source_ || !imageAliasProof_ || imageAliasProof_->source()!=source_ || !validFor(*source_) ||
        (!forceFinestForUnspecifiedPass && passes.empty()) ||
        passes.size()>8 || !std::isfinite(hysteresisFraction) ||
        hysteresisFraction<0.f || hysteresisFraction>.45f ||
        (hysteresisFraction>0.f && !temporalHistory))return false;
    for(float v:instanceWorld.m)if(!std::isfinite(v))return false;
    std::vector<IndexDemand> demands;
    for (size_t i=0;i<asset_->primitives.size();++i) {
        const auto& entry=asset_->primitives[i];
        const auto& g=entry.geometry;
        if(forceFinestForUnspecifiedPass){
            for(uint32_t n=0;n<g.nodes.size();++n)
                if(!g.nodes[n].childCount)
                    demands.push_back({uint32_t(i),n,3.f});
            continue;
        }
        bool used=false;
        for(size_t node=0;node<source_->nodes.size();++node) {
            if(source_->nodes[node].mesh!=int(entry.mesh))continue;
            used=true;
            for(size_t passSlot=0;passSlot<passes.size();++passSlot) {
                const auto& pass=passes[passSlot];
                ViewConfig view{};
                view.objectToClip=pass.viewProjection*instanceWorld*
                                  source_->bindWorld[node];
                view.width=pass.width;
                view.height=pass.height;
                view.clipDepthZeroToOne=pass.clipDepthZeroToOne;
                view.errorThresholdPixels=pass.errorThresholdPixels;
                if(hysteresisFraction>0.f){
                    view.hysteresisFraction=hysteresisFraction;
                    view.previousRefined=temporalHistory->previous(
                        asset_,sourceGeometryRevision_,uint32_t(passes.size()),
                        PortableLodHistory::Key{uint32_t(i),uint32_t(node),
                                                 uint32_t(passSlot)},
                        g.nodes.size());
                }
                view.frustumCull=false; // shadow/reflection keep coverage
                view.coarsenOutsideFrustum=true;
                view.trustedSource=true; // validated by stage()
                view.maxSelectedNodes=uint32_t(kMaxSelectedPrimitives);
                ViewPlan plan;
                if(!planView(g,view,plan,nullptr) || plan.budgetExceeded)
                    return false;
                for(const auto& range:plan.ranges)
                    demands.push_back({uint32_t(i),range.node,2.f});
            }
        }
        if(!used)return false;
    }
    output.insert(output.end(),demands.begin(),demands.end());
    return true;
}

bool PortableSource::updateResidency(
        const std::vector<IndexDemand>& demands,std::string* error,
        size_t uploadAllowanceBytes) {
    if(!streaming_ || !source_ || !imageAliasProof_ || imageAliasProof_->source()!=source_ || !validFor(*source_))
        return fail(error,"portable Strata index streaming is unavailable");
    // All instances of this source are preflighted before ANY drawModel()
    // submission in this epoch. Never repack a buffer mid-Renderer3D render.
    invalidateCpuCapture();
    sunVsmResidencyEpoch_.reset();sunVsmResidentRanges_.clear();
    // In-place arenas may recycle the same handle/offset. Revoke every
    // old alias even on a failed or unchanged update; issue a new token
    // only for subsequently prepared draws. Immutable face patches survive.
    macroClusterEpoch_.reset();
    const bool updated=streaming_->update(demands,error,uploadAllowanceBytes);
    if(!macroClusterPatches_.empty())try{macroClusterEpoch_=std::make_shared<const uint8_t>(0);}catch(...){}
    if(!updated)return false;
    indexBuffer_=streaming_->buffer();
    if(!sunVsmLeafProofs_.empty())
        try{sunVsmResidencyEpoch_=std::make_shared<const uint8_t>(0);}catch(...){}
    stats_.residentIndexBytes=streaming_->stats().activeBytes;
    stats_.residentVertexBytes=meshPages_ ? streaming_->stats().activeVertexBytes : 0;
    return true;
}

bool PortableSource::prepareModel(
        const mat4& instanceWorld,
        const std::vector<PortablePassView>& passes,
        bool forceFinestForUnspecifiedPass,
        Model& output,std::string* error,
        PortableLodHistory* temporalHistory,float hysteresisFraction,
        PortableCompactBuffer* compact,PortableCpuIndexCapture* capture){
    return prepareModelImpl(instanceWorld,passes,forceFinestForUnspecifiedPass,
        output,error,temporalHistory,hysteresisFraction,compact,capture,false);
}

bool PortableSource::prepareResidentViewAlias(
        const mat4& instanceWorld,const std::vector<PortablePassView>& passes,
        bool forceFinestForUnspecifiedPass,Model& output,std::string* error){
    if(error)error->clear();
    if(&output==source_||streaming_||compactSelection()||sidecarSkipped_||
       partial()||!indexBuffer_.valid())
        return fail(error,"auxiliary Strata view requires an independent alias and complete immutable resident sidecar");
    return prepareModelImpl(instanceWorld,passes,forceFinestForUnspecifiedPass,
        output,error,nullptr,0.f,nullptr,nullptr,true);
}

bool ResidentViewPacket::current(const gfx::Device& device)const noexcept{
    if(!view_||!fence_||!device.gpuHealthy()||
       device.gpuSubmissionFence()!=fence_||device.gpuCompletedFence()>=fence_)
        return false;
    const auto proof=alias_.portableImageAliasProof.lock();
    const auto* source=proof?proof->source(&device):nullptr;
    return source&&source->vb==sourceVertex_&&source->ib==sourceIndex_&&
        source->gpuFirstIndex==sourceFirst_&&source->gpuBaseVertex==sourceBase_&&
        alias_.vb==sourceVertex_&&alias_.ib.valid()&&
        alias_.geometryRevision==source->geometryRevision&&
        alias_.materialRevision==source->materialRevision;
}

bool ResidentViewPacket::matchesExactReceiver(const gfx::Device& device,
        const Model& original,uint64_t view,const mat4& world,const mat4& projection,
        int width,int height,bool zeroToOne)const noexcept{
    if(!exactOriginal_||!forceFinest_||sourceIdentity_!=&original||view_!=view||
       passes_.empty()||!current(device)||!std::equal(world.m,world.m+16,world_.m))
        return false;
    const auto& main=passes_.front();
    return main.width==width&&main.height==height&&main.clipDepthZeroToOne==zeroToOne&&
        std::equal(projection.m,projection.m+16,main.viewProjection.m);
}

bool ResidentViewPacket::matchesCoarseReceiver(const gfx::Device& device,
        const Model& original,uint64_t view,const mat4& world,const mat4& projection,
        int width,int height,bool zeroToOne)const noexcept{
    return sourceIdentity_==&original&&std::equal(world.m,world.m+16,world_.m)&&
        matchesCoarseReceiverRaster(device,alias_,view,projection,width,height,zeroToOne);
}

bool ResidentViewPacket::matchesCoarseReceiverRaster(const gfx::Device& device,
        const Model& alias,uint64_t view,const mat4& projection,int width,int height,
        bool zeroToOne)const noexcept{
    if(&alias!=&alias_||!coarseCertified_||forceFinest_||!selectedTriangles_||
       selectedTriangles_>=originalTriangles_||view_!=view||passes_.size()!=1||!current(device))
        return false;
    const auto& main=passes_.front();
    return main.width==width&&main.height==height&&main.clipDepthZeroToOne==zeroToOne&&
        std::equal(projection.m,projection.m+16,main.viewProjection.m);
}

bool ResidentViewPacket::matches(const gfx::Device& device,uint64_t view,
        const mat4& world,std::span<const PortablePassView> passes,bool forceFinest)const noexcept{
    if(view!=view_||forceFinest!=forceFinest_||passes.size()!=passes_.size()||
       !current(device)||!std::equal(world.m,world.m+16,world_.m))return false;
    for(size_t i=0;i<passes.size();++i){
        const auto& a=passes[i];const auto& b=passes_[i];
        if(a.width!=b.width||a.height!=b.height||
           a.clipDepthZeroToOne!=b.clipDepthZeroToOne||
           a.errorThresholdPixels!=b.errorThresholdPixels||
           !std::equal(a.viewProjection.m,a.viewProjection.m+16,b.viewProjection.m))return false;
    }
    return true;
}

std::unique_ptr<const ResidentViewPacket> PortableSource::prepareResidentViewPacket(
        uint64_t view,const mat4& world,const std::vector<PortablePassView>& passes,
        bool forceFinest,std::string* error){
    if(error)error->clear();
    if(!view||!device_||!device_->gpuHealthy()||!device_->gpuSubmissionFence()||
       device_->gpuCompletedFence()>=device_->gpuSubmissionFence()||passes.size()>8){
        fail(error,"auxiliary Strata packet needs a live view and submission fence");return {};
    }
    try{
        std::unique_ptr<ResidentViewPacket> packet(new ResidentViewPacket);
        if(!prepareResidentViewAlias(world,passes,forceFinest,packet->alias_,error))return {};
        packet->sourceIdentity_=source_;
        packet->world_=world;packet->passes_=passes;packet->view_=view;
        packet->fence_=device_->gpuSubmissionFence();packet->forceFinest_=forceFinest;
        packet->sourceVertex_=sourceVertexBuffer_;packet->sourceIndex_=sourceIndexBuffer_;
        packet->sourceFirst_=sourceFirstIndex_;packet->sourceBase_=baseVertex_;
        // Use the pre-upload exact triangle multiset/bounds proof, not
        // merely equal index counts or a post-upload retained CPU copy.
        if(!passes.empty()&&asset_&&source_&&
           (forceFinest||(passes.size()==1&&sunVsmCoarseProofComplete_))&&
           sunVsmProofSource_==source_&&sunVsmProofAsset_==asset_&&
           sunVsmProofRevision_==source_->geometryRevision&&
           sunVsmLeafProofs_.size()==asset_->primitives.size()){
            bool allBindings=true;
            for(const auto& entry:asset_->primitives){
                const auto binding=sunVsmLeafBinding(*source_,entry.mesh,entry.primitive);
                if(!binding.valid()||binding.residentRanges||
                   binding.index!=packet->alias_.ib){
                    allBindings=false;break;
                }
            }
            if(allBindings){
                packet->exactOriginal_=forceFinest;
                if(!forceFinest){
                    // Count actual referenced node instances, not unused
                    // meshes or authored alternative LOD mesh definitions.
                    bool countsValid=true;
                    for(const auto& node:source_->nodes){
                        if(node.mesh<0)continue;
                        const size_t mesh=size_t(node.mesh);
                        if(mesh>=source_->meshes.size()||mesh>=packet->alias_.meshes.size()){
                            countsValid=false;break;
                        }
                        for(const auto& prim:source_->meshes[mesh].primitives)
                            packet->originalTriangles_+=prim.indexCount/3;
                        for(const auto& prim:packet->alias_.meshes[mesh].primitives)
                            packet->selectedTriangles_+=prim.indexCount/3;
                    }
                    packet->coarseCertified_=countsValid&&packet->selectedTriangles_>0&&
                        packet->selectedTriangles_<packet->originalTriangles_;
                }
            }
        }
        // Only the checked indexed stream was certified, not a separately
        // cooked meshlet table. Receiver packets use indexed ranges.
        if(packet->exactOriginal_||packet->coarseCertified_)
            for(auto& mesh:packet->alias_.meshes)for(auto& prim:mesh.primitives)
                prim.meshletRange={};
        if(!packet->current(*device_)){
            fail(error,"auxiliary Strata packet source or fence changed");return {};
        }
        return packet;
    }catch(...){fail(error,"auxiliary Strata packet allocation failed");return {};}
}

ResidentViewPacketPool::ResidentViewPacketPool(gfx::Device& device,size_t maxPackets,size_t maxRecords)
    :device_(device),maxPackets_(std::min(maxPackets,kMaxPackets)),
      maxRecords_(std::min(maxRecords,kMaxRecords)){}

uint64_t ResidentViewPacketPool::adopt(std::unique_ptr<const ResidentViewPacket>& packet){
    if(!packet||!packet->current(device_)||!next_||entries_.size()>=maxPackets_)return 0;
    // Logical CPU metadata records, not an estimate of GPU bytes or exact
    // heap usage. Alias storage is bounded across all views and fences.
    const auto& m=packet->model();
    size_t count=1;
    const auto add=[&](size_t n){
        if(count>maxRecords_-records_||n>maxRecords_-records_-count)return false;
        count+=n;return true;
    };
    if(!add(m.nodes.size())||!add(m.bindWorld.size())||!add(m.order.size())||
       !add(m.meshes.size())||!add(m.materials.size())||!add(m.images.size()))return 0;
    for(const auto& mesh:m.meshes)if(!add(mesh.primitives.size()))return 0;
    try{
        const auto id=next_;
        auto [it,inserted]=entries_.try_emplace(id);
        if(!inserted)return 0;
        it->second.packet=std::move(packet);it->second.records=count;
        records_+=count;++next_;
        return id;
    }catch(...){return 0;}
}

const ResidentViewPacket* ResidentViewPacketPool::current(uint64_t ticket)const noexcept{
    const auto it=entries_.find(ticket);
    return it!=entries_.end()&&!it->second.cpuDetached&&it->second.packet->current(device_)
        ?it->second.packet.get():nullptr;
}

const Model* ResidentViewPacketPool::retainedModel(uint64_t ticket)const noexcept{
    const auto it=entries_.find(ticket);
    return it!=entries_.end()&&!it->second.cpuDetached?&it->second.packet->model():nullptr;
}

bool ResidentViewPacketPool::markCpuDetached(uint64_t ticket)noexcept{
    const auto it=entries_.find(ticket);
    if(it==entries_.end()||it->second.cpuDetached)return false;
    it->second.cpuDetached=true;return true;
}

size_t ResidentViewPacketPool::collect()noexcept{
    if(!device_.gpuHealthy())return 0;
    const auto completed=device_.gpuCompletedFence();
    if(!completed)return 0;
    size_t released=0;
    for(auto it=entries_.begin();it!=entries_.end();){
        if(it->second.cpuDetached&&it->second.packet->fence()<=completed){
            records_-=it->second.records;it=entries_.erase(it);++released;
        }else ++it;
    }
    return released;
}

bool ResidentViewPacketPool::retainsSource(const Model& source)const noexcept{
    for(const auto& [id,entry]:entries_){
        (void)id;
        if(entry.packet->sourceIdentity_==&source)return true;
    }
    return false;
}

bool PortableSource::prepareModelImpl(
        const mat4& instanceWorld,const std::vector<PortablePassView>& passes,
        bool forceFinestForUnspecifiedPass,Model& output,std::string* error,
        PortableLodHistory* temporalHistory,float hysteresisFraction,
        PortableCompactBuffer* compact,PortableCpuIndexCapture* capture,bool isolated){
    if(!isolated)invalidateCpuCapture();
    if(capture)capture->reset();
    if(error)error->clear();
    const auto reject=[&](const char* reason){
        if(!isolated)++stats_.fallbackPreparations;
        return fail(error,reason);
    };
    if(!source_ || !imageAliasProof_ || imageAliasProof_->source()!=source_ ||
       !validFor(*source_) || !safeSource(*source_,meshPages_) ||
       (!forceFinestForUnspecifiedPass && passes.empty()) ||
       passes.size()>8 ||
       !std::isfinite(hysteresisFraction) || hysteresisFraction<0.f ||
       hysteresisFraction>.45f ||
       (hysteresisFraction>0.f && !temporalHistory))
        return reject("stale Strata source or unsupported pass configuration");
    for(const auto& p:passes)
        if(p.width<=0 || p.height<=0 ||
           p.width>32768 || p.height>32768 ||
           !std::isfinite(p.errorThresholdPixels) ||
           p.errorThresholdPixels<=0)
            return reject("invalid portable Strata pass");
    for(const float x:instanceWorld.m)
        if(!std::isfinite(x))return reject("invalid instance transform");
    if(isolated)for(const auto& pass:passes)for(float x:pass.viewProjection.m)
        if(!std::isfinite(x))return reject("invalid auxiliary Strata view projection");

    // Source meshes may be referenced by multiple nodes. The alias carries
    // a single primitive layout; refine to the deepest frontier requested
    // by ANY node in ANY pass. Renderer3D then owns main/shadow/reflection
    // culling independently, preventing one pass from losing geometry.
    Model alias;
    alias.path=source_->path+"#strata-portable";
    alias.batching=source_->batching;
    alias.batching.autoLod=false;
    alias.geometryRevision=source_->geometryRevision;
    alias.materialRevision=source_->materialRevision;
    alias.nodes=source_->nodes;
    alias.order=source_->order;
    alias.bindWorld=source_->bindWorld;
    alias.meshes=source_->meshes;
    alias.materials=source_->materials;
    alias.images=source_->images;
    alias.portableImageAliasProof=imageAliasProof_;
    for(auto& img:alias.images)img.borrowedTexture=true;
    alias.boundsMin=source_->boundsMin;
    alias.boundsMax=source_->boundsMax;
    // Mesh pages carry indices already rebased onto the vertex arena.
    alias.vb=meshPages_ ? streaming_->vertexBuffer() : source_->vb;
    alias.ib=indexBuffer_;
    alias.gpuFirstIndex=firstIndex_;
    alias.gpuBaseVertex=meshPages_ ? 0 : baseVertex_;
    // A dedicated GLES3/Vulkan fallback IB is NOT a shared pool allocation,
    // even if the source VB happens to be pooled. Only an actual pooled
    // auxiliary span may inherit the page for Vulkan canonical draw indexing.
    alias.geometryPoolPage=pooledIndices_.valid()
        ? source_->geometryPoolPage : nullptr;
    for(auto& m:alias.meshes){
        m.primitives.clear();
        m.lods.clear();
        m.shadowBatch={};
        m.materialBatches.clear();
    }
    // Staged writeback only: output and hysteresis history must remain
    // unchanged if even the LAST material/primitive cannot render.
    using HistoryKey=PortableLodHistory::Key;
    std::vector<std::pair<HistoryKey,std::vector<uint8_t>>> historyUpdates;
    uint64_t selected=0;
    size_t mergeEntry=SIZE_MAX;
    std::vector<SelectedCluster> debugPicks; // published only on success
    std::vector<SelectedCluster> capturePicks;
    size_t captureCount=0;
    bool captureOk=capture&&!partial()&&!meshPages_&&!source_->vertices.empty()&&
                   capture->limit_&&capture->limit_<=PortableCpuIndexCapture::kMaxIndices;
    if(captureOk){
        try{capturePicks.reserve(std::min<size_t>(capture->limit_/3,kMaxSelectedPrimitives));}
        catch(const std::exception&){captureOk=false;}
    }
    const bool compacting=compact && compactSelection() && !streaming_;
    std::shared_ptr<macro::SurfaceRayStrataAliasCatalog> macroAlias;
    if(!isolated&&!compacting&&!mergeAdjacent_&&macro::surfaceRayStrataReplayOptIn()&&
       macroClusterEpoch_&&!macroClusterPatches_.empty()){
        try{
            macroAlias=std::shared_ptr<macro::SurfaceRayStrataAliasCatalog>(new macro::SurfaceRayStrataAliasCatalog());
            macroAlias->sourceProof_=imageAliasProof_;macroAlias->residencyEpoch_=macroClusterEpoch_;
            macroAlias->geometryRevision_=sourceGeometryRevision_;macroAlias->materialRevision_=sourceMaterialRevision_;
            macroAlias->vertex_=alias.vb;macroAlias->index_=alias.ib;
            macroAlias->gpuFirstIndex_=alias.gpuFirstIndex;macroAlias->gpuBaseVertex_=alias.gpuBaseVertex;
        }catch(...){macroAlias.reset();}
    }
    if(!compacting && sidecarSkipped_)
        return reject("compacted-only Strata source needs a compact buffer");
    auto meshRange=[&](size_t i,uint32_t n) {
        if (i>=meshTables_.size() || !meshTables_[i].valid()) return gfx::MeshletRange{};
        const auto span=asset_->primitives[i].meshGroups[n];
        return gfx::MeshletRange{meshTables_[i],span.first,span.count};
    };
    auto extendMesh=[](gfx::MeshletRange& a,gfx::MeshletRange b) {
        if (a.buffer.valid() && a.buffer==b.buffer && a.first+a.count==b.first) a.count+=b.count;
        else a={}; // disjoint selection still uses the selected index stream
    };
    struct CompactRange { uint32_t first=0, count=0; gfx::MeshletRange groups{}; };
    std::vector<std::vector<CompactRange>> compactRanges;
    std::vector<std::pair<float3,float3>> compactBounds;
    uint64_t compactSignature=1469598103934665603ull;
    if(compacting){
        compactRanges.resize(asset_->primitives.size());
        compactBounds.assign(asset_->primitives.size(),{float3{1e30f,1e30f,1e30f},float3{-1e30f,-1e30f,-1e30f}});
    }
    for(size_t i=0;i<asset_->primitives.size();++i){
        const auto& entry=asset_->primitives[i];
        if(!safePrimitive(*source_,entry.mesh,entry.primitive,entry.material))
            return reject("live material or source became incompatible");
        const auto& g=entry.geometry;
        std::vector<uint32_t> parent(g.nodes.size(),invalidNode);
        for(uint32_t n=0;n<g.nodes.size();++n)
            for(uint32_t ch=0;ch<g.nodes[n].childCount;++ch){
                const uint32_t id=g.nodes[n].firstChild+ch;
                if(id>=parent.size() || parent[id]!=invalidNode)
                    return reject("malformed cluster parent topology");
                parent[id]=n;
            }
        std::vector<uint8_t> refine(g.nodes.size(),0);
        std::vector<uint8_t> gpuMask;
        if(streaming_){
            gpuMask.resize(g.nodes.size());
            for(uint32_t n=0;n<g.nodes.size();++n)
                gpuMask[n]=streaming_->resident(uint32_t(i),n) ? 1 : 0;
        }
        if(forceFinestForUnspecifiedPass){
            // Unknown future reflection/capture views use the original
            // finest resident meshlets. Never cull by the main camera alone.
            for(uint32_t n=0;n<g.nodes.size();++n){
                const auto& candidate=g.nodes[n];
                bool allChildrenResident=candidate.childCount>0;
                for(uint32_t k=0;k<candidate.childCount;++k)
                    if(streaming_ && !gpuMask[candidate.firstChild+k])
                        allChildrenResident=false;
                if(allChildrenResident)refine[n]=1;
            }
        }else{
            bool wasUsed=false;
            for(size_t n=0;n<source_->nodes.size();++n){
                if(source_->nodes[n].mesh!=int(entry.mesh))continue;
                wasUsed=true;
                for(size_t passSlot=0;passSlot<passes.size();++passSlot){
                    const auto& pass=passes[passSlot];
                    ViewConfig view{};
                    view.objectToClip=pass.viewProjection*instanceWorld*
                                      source_->bindWorld[n];
                    view.width=pass.width;
                    view.height=pass.height;
                    view.clipDepthZeroToOne=pass.clipDepthZeroToOne;
                    view.errorThresholdPixels=pass.errorThresholdPixels;
                    if(hysteresisFraction>0.f){
                        view.hysteresisFraction=hysteresisFraction;
                        view.previousRefined=temporalHistory->previous(
                            asset_,sourceGeometryRevision_,
                            uint32_t(passes.size()),
                            HistoryKey{uint32_t(i),uint32_t(n),
                                       uint32_t(passSlot)},
                            g.nodes.size());
                    }
                    // The existing renderer independently culls the per-pass
                    // model primitives. Never select only main-camera geometry.
                    view.frustumCull=false;
                    view.coarsenOutsideFrustum=true; // off-view clusters stay coarse
                    view.trustedSource=true; // validated by stage()
                    view.maxSelectedNodes=uint32_t(kMaxSelectedPrimitives);
                    ViewPlan plan;
                    if(!planView(g,view,plan,nullptr,
                                 streaming_ ? &gpuMask : nullptr) ||
                       plan.budgetExceeded)
                        return reject("portable Strata CPU LOD plan failed");
                    if(hysteresisFraction>0.f)
                        historyUpdates.emplace_back(
                            HistoryKey{uint32_t(i),uint32_t(n),
                                       uint32_t(passSlot)},
                            std::move(plan.refinedNodes));
                    for(const auto& range:plan.ranges){
                        uint32_t ancestor=parent[range.node];
                        while(ancestor!=invalidNode){
                            refine[ancestor]=1;
                            ancestor=parent[ancestor];
                        }
                    }
                }
            }
            if(!wasUsed)return reject("staged material mesh is unused by model nodes");
        }
        mergeEntry=SIZE_MAX; // never merge across source primitives
        std::vector<uint32_t> pending(g.roots.rbegin(),g.roots.rend());
        while(!pending.empty()){
            const uint32_t n=pending.back();pending.pop_back();
            const auto& node=g.nodes[n];
            if(refine[n] && node.childCount){
                bool childrenResident=true;
                for(uint32_t child=0;child<node.childCount;++child)
                    if(!g.nodes[node.firstChild+child].resident)
                        childrenResident=false;
                if(!childrenResident)
                    return reject("no resident children for requested Strata LOD");
                for(uint32_t child=node.childCount;child>0;--child)
                    pending.push_back(node.firstChild+child-1);
                continue;
            }
            if(!node.resident || node.materialGroup!=entry.material ||
               selected>=kMaxSelectedPrimitives ||
               uint64_t(primitiveOffsets_[i])+node.firstIndex+node.indexCount>
                   uint64_t(indexCount_))
                return reject("invalid portable Strata selected index frontier");
            if(captureOk){
                if(node.indexCount>capture->limit_-captureCount)captureOk=false;
                else{
                    captureCount+=node.indexCount;
                    capturePicks.push_back({uint32_t(i),n});
                }
            }
            if(compacting){
                const uint32_t first=primitiveOffsets_[i]+node.firstIndex;
                auto& list=compactRanges[i];
                if(!list.empty() && list.back().first+list.back().count==first) {
                    list.back().count+=node.indexCount;
                    extendMesh(list.back().groups,meshRange(i,n));
                } else list.push_back({first,node.indexCount,meshRange(i,n)});
                const auto& b=g.bounds[n];
                auto& [lo,hi]=compactBounds[i];
                lo={std::min(lo.x,b.min[0]),std::min(lo.y,b.min[1]),std::min(lo.z,b.min[2])};
                hi={std::max(hi.x,b.max[0]),std::max(hi.y,b.max[1]),std::max(hi.z,b.max[2])};
                compactSignature=(compactSignature^(uint64_t(i)<<32^n))*1099511628211ull;
                if(!isolated&&debugCapture_)debugPicks.push_back({uint32_t(i),n});
                ++selected;
                continue;
            }
            Primitive prim=source_->meshes[entry.mesh].primitives[entry.primitive];
            if(streaming_){
                const auto gpu=streaming_->span(uint32_t(i),n);
                if(!gpu.valid() || gpu.indexCount!=node.indexCount)
                    return reject("selected Strata node has no GPU-resident index range");
                prim.firstIndex=gpu.firstIndex;
                if(meshPages_){
                    const auto records=streaming_->vertexSpan(uint32_t(i),n);
                    if(!records.valid())
                        return reject("selected Strata node has no GPU-resident vertex page");
                    prim.firstVertex=records.firstVertex;
                    prim.vertexCount=records.vertexCount;
                }
            }else{
                prim.firstIndex=primitiveOffsets_[i]+node.firstIndex;
            }
            prim.indexCount=node.indexCount;
            prim.meshletRange=meshRange(i,n);
            prim.shadowBatched=false;
            const auto& bounds=g.bounds[n];
            prim.boundsMin={bounds.min[0],bounds.min[1],bounds.min[2]};
            prim.boundsMax={bounds.max[0],bounds.max[1],bounds.max[2]};
            auto& out=alias.meshes[entry.mesh].primitives;
            // Clusters of the same source primitive whose index ranges are
            // adjacent draw as ONE primitive (one draw instead of many).
            if(mergeAdjacent_ && mergeEntry==i && !out.empty() &&
               out.back().firstIndex+out.back().indexCount==prim.firstIndex){
                auto& last=out.back();
                last.indexCount+=prim.indexCount;
                if(meshPages_){
                    // Conservative union of both pages' arena records.
                    const uint64_t end=std::max(uint64_t(last.firstVertex)+last.vertexCount,
                                                uint64_t(prim.firstVertex)+prim.vertexCount);
                    last.firstVertex=std::min(last.firstVertex,prim.firstVertex);
                    last.vertexCount=uint32_t(end-last.firstVertex);
                }
                extendMesh(last.meshletRange,prim.meshletRange);
                last.boundsMin={std::min(last.boundsMin.x,prim.boundsMin.x),std::min(last.boundsMin.y,prim.boundsMin.y),std::min(last.boundsMin.z,prim.boundsMin.z)};
                last.boundsMax={std::max(last.boundsMax.x,prim.boundsMax.x),std::max(last.boundsMax.y,prim.boundsMax.y),std::max(last.boundsMax.z,prim.boundsMax.z)};
            }else{
                if(macroAlias){
                    const auto found=macroClusterPatches_.find({uint32_t(i),n});
                    const auto patch=found!=macroClusterPatches_.end()&&found->second->indexCount==prim.indexCount?
                        found->second:std::shared_ptr<const macro::SurfaceRayTrianglePatch>{};
                    // Exact current selected span, even for an uncertified
                    // simplified neighbour. Only the optional patch can
                    // authorize a later paired history candidate.
                    if(macroAlias->records_.size()>=128)macroAlias.reset();
                    else try{macroAlias->records_.push_back({entry.mesh,uint32_t(out.size()),prim.firstIndex,
                        prim.indexCount,entry.material,uint32_t(i),n,patch});}catch(...){macroAlias.reset();}
                }
                out.push_back(std::move(prim));
                mergeEntry=i;
            }
            if(!isolated&&debugCapture_)debugPicks.push_back({uint32_t(i),n});
            ++selected;
        }
    }
    if(!selected)return reject("no resident selected Strata clusters");
    if(compacting){
        // One primitive per source primitive, indices gathered into the
        // instance's dynamic stream (rewritten only on a new selection).
        auto& out=compact->scratch;
        // The gathered indices live in an IMMUTABLE buffer per selection. An
        // unchanged selection (static camera, distant objects, hysteresis)
        // reuses it: no gather, no upload. A new selection gets a new buffer;
        // the old one is retired and destroyed some frames later. (Dynamic
        // buffers are versioned per frame and would need a rewrite every
        // frame: ~10 MB/frame for 20 dense objects, the main cost on phones.)
        ++compact->prepares;
        compact->collect(*device_);
        // In the explicit capture route compare actual gathered bytes, not
        // just the existing selection signature. Otherwise a hash collision
        // could certify a different GPU stream. Keep this copy bounded.
        const bool exactCapture=captureOk;
        bool sameSelection=compact->signature==compactSignature && compact->buffer.valid();
        if(exactCapture){
            out.clear();
            for(const auto& ranges:compactRanges)
                for(const auto& r:ranges)cpuIndices_.gather(r.first,r.count,out);
            if(out.size()!=captureCount)captureOk=false;
            sameSelection=compact->buffer.valid()&&compact->verifiedBuffer==compact->buffer&&
                          compact->verifiedCpuIndices==out;
        }else if(!sameSelection)out.clear();
        const bool reuse=sameSelection;
        if(reuse)++compact->reuses;
        if(!exactCapture){
            std::vector<uint32_t>().swap(compact->verifiedCpuIndices);
            compact->verifiedBuffer={};
        }
        uint32_t cursor=0;
        for(size_t i=0;i<compactRanges.size();++i){
            if(compactRanges[i].empty())continue;
            const auto& entry=asset_->primitives[i];
            Primitive prim=source_->meshes[entry.mesh].primitives[entry.primitive];
            uint32_t count=0;
            for(const auto& r:compactRanges[i]){
                if(!sameSelection&&!exactCapture)cpuIndices_.gather(r.first,r.count,out);
                if (!count) prim.meshletRange=r.groups;
                else extendMesh(prim.meshletRange,r.groups);
                count+=r.count;
            }
            prim.firstIndex=cursor;
            prim.indexCount=count;
            prim.shadowBatched=false;
            prim.boundsMin=compactBounds[i].first;
            prim.boundsMax=compactBounds[i].second;
            cursor+=count;
            alias.meshes[entry.mesh].primitives.push_back(std::move(prim));
        }
        if(!reuse){
            const size_t bytes=out.size()*sizeof(uint32_t);
            if(compact->buffer.valid())compact->retired.push_back({compact->buffer,compact->prepares});
            compact->buffer={};
            gfx::BufferDesc desc{};
            desc.type=gfx::BufferType::Index;
            desc.usage=gfx::Usage::Immutable;
            desc.size=bytes;
            desc.data=out.data();
            desc.label="Strata compacted selection";
            compact->buffer=device_->createBuffer(desc);
            compact->capacityBytes=bytes;
            if(!compact->buffer.valid()){compact->capacityBytes=0;compact->signature=0;return reject("compacted Strata index buffer allocation failed");}
            compact->signature=compactSignature;
            ++compact->uploads;
            if(exactCapture&&captureOk){
                compact->verifiedCpuIndices=std::move(out);
                compact->verifiedBuffer=compact->buffer;
            }else{
                std::vector<uint32_t>().swap(compact->verifiedCpuIndices);
                compact->verifiedBuffer={};
            }
        }
        if(exactCapture)std::vector<uint32_t>().swap(out);
        else if(!reuse)std::vector<uint32_t>().swap(out);
        alias.ib=compact->buffer;
        alias.gpuFirstIndex=0;
        alias.geometryPoolPage=nullptr;
    }
    // Publication boundary: all primitive ranges are drawable, so it is
    // finally safe to swap temporal states. A change in source/pass layout
    // discards every older per-camera record instead of reusing stale LODs.
    if(temporalHistory){
        if(forceFinestForUnspecifiedPass || hysteresisFraction==0.f){
            temporalHistory->reset();
        }else{
            if(temporalHistory->source!=asset_ ||
               temporalHistory->geometryRevision!=sourceGeometryRevision_ ||
               temporalHistory->passCount!=passes.size()){
                temporalHistory->reset();
                temporalHistory->source=asset_;
                temporalHistory->geometryRevision=sourceGeometryRevision_;
                temporalHistory->passCount=uint32_t(passes.size());
            }
            for(auto& [key,refined]:historyUpdates){
                auto& previous=temporalHistory->states[key];
                if(previous.size()==refined.size())
                    for(size_t id=0;id<refined.size();++id)
                        stats_.hysteresisTransitions+=previous[id]!=refined[id];
                previous=std::move(refined);
            }
        }
    }
    // Resolve only the selected source ranges into the actual alias layout.
    // Diagnostic failure must not change the already prepared raster route.
    // For compacted submission use exactly the bytes accepted by createBuffer
    // (or a byte-identical verified reuse), including nonadjacent clusters.
    if(captureOk){
        try{
            capture->ranges_.resize(alias.meshes.size());
            std::vector<size_t> cursor(alias.meshes.size(),0);
            for(size_t m=0;m<alias.meshes.size();++m){
                for(const auto& p:alias.meshes[m].primitives)
                    capture->ranges_[m].push_back({p.firstIndex,p.indexCount,p.material,{}});
            }
            if(compacting){
                if(compact->verifiedBuffer!=alias.ib||
                   compact->verifiedCpuIndices.size()!=captureCount)captureOk=false;
                else for(auto& ranges:capture->ranges_)for(auto& r:ranges){
                    const auto& indices=compact->verifiedCpuIndices;
                    if(size_t(r.first)>indices.size()||size_t(r.count)>indices.size()-r.first){
                        captureOk=false;break;
                    }
                    r.indices.assign(indices.begin()+r.first,indices.begin()+r.first+r.count);
                }
            }else{
                for(const auto& selected:capturePicks){
                    const auto& entry=asset_->primitives[selected.primitive];
                    const auto& node=entry.geometry.nodes[selected.node];
                    const auto& indices=entry.geometry.indices;
                    const auto actual=streaming_?streaming_->span(selected.primitive,selected.node):
                        IndexSpan{primitiveOffsets_[selected.primitive]+node.firstIndex,node.indexCount};
                    auto& m=capture->ranges_[entry.mesh];
                    auto& at=cursor[entry.mesh];
                    if(at>=m.size()||!actual.valid()||actual.indexCount!=node.indexCount||
                       size_t(node.firstIndex)>indices.size()||
                       size_t(node.indexCount)>indices.size()-node.firstIndex){captureOk=false;break;}
                    auto& r=m[at];
                    if(r.material!=int(entry.material)||r.indices.size()>r.count||
                       uint64_t(r.first)+r.indices.size()!=actual.firstIndex||
                       node.indexCount>r.count-r.indices.size()){captureOk=false;break;}
                    r.indices.insert(r.indices.end(),indices.begin()+node.firstIndex,
                                     indices.begin()+node.firstIndex+node.indexCount);
                    if(r.indices.size()==r.count)++at;
                }
            }
            size_t total=0;
            for(const auto& ranges:capture->ranges_)for(const auto& r:ranges){
                if(r.indices.size()!=r.count)captureOk=false;
                total+=r.indices.size();
            }
            if(total!=captureCount)captureOk=false;
        }catch(const std::exception&){captureOk=false;}
    }
    if(macroAlias&&!macroAlias->records_.empty())alias.macroSurfaceRayStrataAliasCatalog=std::move(macroAlias);
    output=std::move(alias); // transaction: original output untouched on error
    if(capture){
        if(captureOk){
            capture->owner_=this;capture->alias_=&output;capture->epoch_=captureEpoch_;
            capture->vb_=output.vb;capture->ib_=output.ib;
            capture->baseVertex_=output.gpuBaseVertex;capture->firstIndex_=output.gpuFirstIndex;
            capture->world_=instanceWorld;capture->count_=captureCount;
        }else capture->reset();
    }
    if(!isolated){
        if(debugCapture_)debugSelection_=std::move(debugPicks);
        ++stats_.drawPreparations;
        stats_.selectedClusters+=selected;
        stats_.forcedFinest=forceFinestForUnspecifiedPass;
    }
    return true;
}

void PortableSource::shutdown(gfx::Device& dev){
    // A buffer handle is scoped to its creating RHI device. Never destroy
    // that numeric handle on another device (which may own unrelated data).
    if(device_ && device_!=&dev)return;
    // Revoke even if a diagnostic reader temporarily holds a strong proof.
    if(imageAliasProof_)imageAliasProof_->revoke();
    imageAliasProof_.reset();
    invalidateCpuCapture();
    macroClusterEpoch_.reset();macroClusterPatches_.clear();
    if(streaming_){
        streaming_->shutdown(dev);
        streaming_.reset();
    }
    if(pooledIndices_.valid())
        releaseAuxiliaryGeometryIndices(dev,pooledIndices_);
    if(dedicated_&&indexBuffer_.valid())
        dev.destroyBuffer(indexBuffer_);
    for (auto table:meshTables_) if (table.valid()) dev.destroyBuffer(table);
    meshTables_.clear();
    meshTableBytes_=0;
    device_=nullptr;source_=nullptr;asset_=nullptr;indexBuffer_={};
    meshPages_=false;
    sourceVertexBuffer_={};sourceIndexBuffer_={};sourceFirstIndex_=0;
    pooledIndices_={};dedicated_=false;
    firstIndex_=indexCount_=baseVertex_=0;
    sourceGeometryRevision_=sourceMaterialRevision_=0;
    primitiveOffsets_.clear(); legacyMaterialMask_.clear();
    sunVsmResidencyEpoch_.reset();sunVsmResidentRanges_.clear();sunVsmDiskStream_=false;sunVsmDiskReferenceBytes_=0;
    sunVsmLeafProofs_.clear();sunVsmProofSource_=nullptr;sunVsmProofAsset_=nullptr;sunVsmProofRevision_=0;
    sunVsmCoarseProofComplete_=false;
    cpuGather_=false;
    cpuIndices_.clear();
    sidecarSkipped_=false;
    stats_={};
    std::vector<SelectedCluster>().swap(debugSelection_);
}
} // namespace aiverse::render::strata
