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
#include <cstdlib>
#include <cstring>
#include <string>
#include <unordered_map>
#include <tuple>
#include "Renderer3DModelDetails.h"
#include "Renderer3DModelStrata.h"

namespace aiverse::render {
using namespace model_detail;

static_assert(sizeof(macro::AppearanceGpuParams)==gfx::gpuIcbMacroUniformBytes(1));
static_assert(sizeof(macro::AnalyticGpuParams)==gfx::gpuIcbMacroUniformBytes(2)&&
              sizeof(macro::AnalyticGpuParams)==gfx::gpuIcbMacroUniformBytes(3)&&
              sizeof(macro::AnalyticGpuParams)==gfx::gpuIcbMacroUniformBytes(4));

// Both the ordinary renderer and the optional native receiver transaction
// consume exactly the existing pass/pose/material/revision checked packet.
bool Renderer3D::canSubmitStrataGpuPacket(const ModelItem& strataItem,
        const GpuIndexedSelectionPacket& packet,int phase) const {
    if(!dev_||!packet.valid())return false;
    if(packet.spatialBatch){
#if defined(AIVERSE_STRATA_STAGING_ENABLED)
        if(phase!=1||packet.pass!=GpuIndexedPass::MainOpaque||auxiliaryModelPass_||
           quality_!=ShadowQuality::Off||!packet.selector||!strataItem.model||
           packet.allowSpotShadow||packet.allowReflection)return false;
        const uint64_t first=uint64_t(strataItem.model->gpuFirstIndex)+packet.sourceFirstIndex;
        if(first>UINT32_MAX||!packet.selector->ownsSpatialBatchIndirect(*dev_,
            packet.commands,packet.metadata,packet.commandCapacity,packet.sourcePrimitive,
            packet.instanceToken,uint32_t(first),packet.sourceIndexCount,packet.sourceBaseVertex,
            packet.selectedWorld,packet.viewProjection,packet.viewWidth,packet.viewHeight))return false;
#else
        return false;
#endif
    }
    const bool correctMain=phase==1 && geometryMainView_ &&
        !auxiliaryModelPass_ &&
        packet.matchesView(GpuIndexedPass::MainOpaque,
                           viewProj_,sceneW_,sceneH_) &&
        (quality_==ShadowQuality::Off ||
         strataItem.gpuShadowIndexed.valid());
    const bool correctSun=phase==0 &&
        !auxiliaryModelPass_ && quality_!=ShadowQuality::Off &&
        packet.matchesView(GpuIndexedPass::SunShadow,
                           lightViewProj_,shadowSize_,shadowSize_) &&
        strataItem.castShadow &&
        !(strataItem.flags&(kDrawNoCastShadow|kDrawUnlit));
    const bool correctSpot=phase==0 &&
        auxiliaryModelPass_ &&
        packet.matchesView(GpuIndexedPass::SpotShadow,
            lightViewProj_,geometryShadowSize_,geometryShadowSize_) &&
        strataItem.castShadow &&
        !(strataItem.flags&(kDrawNoCastShadow|kDrawUnlit));
    const bool correctReflection=phase==1 &&
        auxiliaryModelPass_ && !geometryMainView_ &&
        packet.matchesView(GpuIndexedPass::PlanarReflection,
            viewProj_,sceneW_,sceneH_);
    return (correctMain || correctSun ||
                         correctSpot || correctReflection) &&
        !drawCallDebug_ &&
        dev_->info().backend==gfx::Backend::Vulkan &&
        dev_->supportsMultiDrawIndirect() && dev_->gpuHealthy() &&
        dev_->frameSerial()==packet.frameSerial &&
        !gpuModelCommandsReady_ &&
        packet.sourceIndexCount>0 &&
        strataItem.model && strataItem.prim && strataItem.mat &&
        strataItem.model->vb==packet.vertex &&
        strataItem.model->ib==packet.index &&
        strataItem.model->geometryRevision==packet.geometryRevision &&
        strataItem.model->materialRevision==packet.materialRevision &&
        packet.sourceBaseVertex>=0 &&
        strataItem.model->gpuBaseVertex==uint32_t(packet.sourceBaseVertex) &&
        strataItem.firstIndex==packet.sourceFirstIndex &&
        strataItem.indexCount==packet.sourceIndexCount &&
        strataItem.model->geometryPoolPage &&
        !strataItem.model->geometry &&
        strataItem.model->meshes.size()==1 &&
        !strataItem.model->materials.empty() &&
        strataItem.model->nodes.size()==1 &&
        packet.sourceMesh==0 &&
        packet.sourcePrimitive<
            strataItem.model->meshes[0].primitives.size() &&
        strataItem.model->meshes[0].primitives.size()<=16 &&
        strataItem.prim==&strataItem.model->meshes[0].primitives[
            packet.sourcePrimitive] &&
        packet.expectedMaterial<
            strataItem.model->materials.size() &&
        strataItem.mat==&strataItem.model->materials[
            packet.expectedMaterial] &&
        strataItem.rigid && strataItem.joints<0 &&
        strataItem.morph<0 && !strataItem.baked &&
        !strataItem.mat->shaderGraph &&
        strataItem.mat->alpha==AlphaMode::Opaque &&
        !strataItem.mat->transparent &&
        strataItem.gi==0 && !strataItem.materialRole &&
        strataItem.shadowRole!=2 && !strataItem.paletteMaterials &&
        strataItem.lodThreshold>=1.f && !strataItem.lodInvert &&
        strataItem.tint.w>=.99f &&
        strataItem.dissolve<=0.f &&
        (strataItem.flags&kDrawStatic)!=0 &&
        !transparentItem(strataItem.flags) &&
        strataItem.outline.w==0.f &&
        std::memcmp(strataItem.world.m,
                    packet.selectedWorld.m,
                    sizeof(packet.selectedWorld.m))==0;
}

// A view can reuse the unused Hi-Z buffer tails for one coherent material
// page. The sparse partitions remain intact on every rejection. Sort only
// equal-state candidates here, then verify the final order at submission.
void Renderer3D::prepareOrderedLod(GpuLodRuns& runs,gfx::BufferHandle args,
                                    gfx::BufferHandle source,bool late) {
    const uint32_t sparse=uint32_t(gpuModelRecords_.size());
    if(!args.valid() || !source.valid() || gpuHiZ_.packed(0) || gpuModelLodEligible_<64 ||
       dev_->info().backend!=gfx::Backend::Metal || modelVirtualTextureResolver_ || dynamicGiAtlas_.valid())return;
    if(!late) {
        struct Bucket {const Primitive* prim;bool fade;uint32_t first,last;};
        std::array<Bucket,32> buckets{};
        std::array<const Primitive*,32> foreign{};
        size_t foreignCount=0;
        bool splitAll=false;
        const auto addForeign=[&](const Primitive* p) {
            if(foreignCount && foreign[foreignCount-1]==p)return;
            if(foreignCount==foreign.size()){splitAll=true;return;}
            foreign[foreignCount++]=p;
        };
        size_t used=0;
        auto& next=gpuIcbSourceSlotsScratch_;
        next.resize(modelItems_.size());
        const ModelItem* first=nullptr;
        for(uint32_t i=0;i<modelItems_.size();++i) {
            const auto& item=modelItems_[i];
            if(!(item.gpuLodFadeWidth>0) || gpuModelSlots_[i]==UINT32_MAX ||
               item.mat->alpha!=AlphaMode::Opaque || item.outline.w){
                addForeign(item.prim);
                continue;
            }
            if(!first){
                if(item.mat->shaderGraph || macro::fusedMacroMaterialEnabled(*item.mat))return;
                first=&item;
            }
            if(item.mat!=first->mat || item.model!=first->model || item.flags!=first->flags ||
               item.lmPage!=first->lmPage){addForeign(item.prim);continue;}
            const bool fade=item.lodThreshold<1 || item.lodInvert;
            size_t k=0;
            for(;k<used;++k)if(item.prim==buckets[k].prim && fade==buckets[k].fade)break;
            if(k==used) {
                if(used==buckets.size())return;
                buckets[used++]={item.prim,fade,i,i};
            } else {
                next[buckets[k].last]=i;
                buckets[k].last=i;
            }
            runs.slots+=item.gpuLodPart ? 1u : 2u;
        }
        if(runs.slots<64 || !GpuLodRuns::fits(sparse,runs.slots))return;
        std::sort(buckets.begin(),buckets.begin()+used,[](const Bucket& a,const Bucket& b){
            return a.prim==b.prim ? a.fade<b.fade : a.prim<b.prim;
        });
        runs.items.reserve(gpuModelLodEligible_);
        auto& rows=gpuIcbInstancesScratch_;
        // Separate material-sort boundaries on dispatch block edges. A
        // foreign item may interleave two of these ranges in the final view.
        // Prefer wider ordered scans on large pages. Keep the smaller
        // block size when alignment would exhaust the scratch tail.
        const uint32_t boundaries=splitAll ? uint32_t(used) :
            std::min(uint32_t(used),uint32_t(foreignCount)+1);
        runs.rowsPerLane=GpuLodRuns::fits(sparse,runs.slots+boundaries*255u) ? 4u : 1u;
        const uint32_t alignment=64u*runs.rowsPerLane;
        const auto maxSlots=runs.slots+uint32_t(used)*(alignment-1u);
        rows.resize(size_t(maxSlots)*36);
        float* row=rows.data();
        GpuLodRuns::Page page{};
        for(size_t k=0;k<used;++k){
            for(uint32_t i=buckets[k].first;;i=next[i]){
                const auto& item=modelItems_[i];
                runs.items.push_back(i);
                packModelInstance(item,1,{1,1,1,1},row);
                row[32]=float(gpuModelSlots_[i]);
                row+=36;
                if(!item.gpuLodPart){
                    std::memcpy(row,row-36,144);
                    row[32]+=1.f;
                    row+=36;
                }
                if(i==buckets[k].last)break;
            }
            // Join adjacent buckets unless an interleaving draw could
            // require a distinct ICB execution range. The final renderer
            // order remains authoritative even when the prediction misses.
            if(k+1<used && !splitAll){
                bool split=false;
                for(size_t j=0;j<foreignCount;++j)
                    if(foreign[j]>=buckets[k].prim && foreign[j]<=buckets[k+1].prim){split=true;break;}
                if(!split)continue;
            }
            page.end=uint32_t(runs.items.size());
            page.logical=uint32_t((row-rows.data())/36)-page.first;
            page.slots=(page.logical+alignment-1u)&~(alignment-1u);
            for(uint32_t n=page.logical;n<page.slots;++n,row+=36)row[32]=float(sparse);
            runs.pages.push_back(page);
            page.begin=page.end;
            page.first+=page.slots;
        }
        runs.slots=uint32_t((row-rows.data())/36);
        if(!GpuLodRuns::fits(sparse,runs.slots))return;
        rows.resize(size_t(runs.slots)*36);
        if(!dev_->updateStorageBufferChecked(source,rows.data(),rows.size()*sizeof(float),
                                              GpuLodRuns::sourceOffset(runs.slots)))return;
    }
    if(runs.items.empty() || !GpuLodRuns::pack(*dev_,runs.pipeline,args,source,sparse,runs.slots,runs.rowsPerLane))return;
    const auto index=modelItems_[runs.items.front()].model->ib;
    std::array<gfx::MetalOrderedRange,32> ranges;
    for(size_t i=0;i<runs.pages.size();++i)
        ranges[i]={runs.pages[i].first,runs.pages[i].slots};
    const auto ticket=gfx::prepareMetalOrderedRuns(*dev_,args,index,GpuLodRuns::firstSlot(sparse),
        runs.slots,GpuLodRuns::instanceOffset(sparse,runs.slots),std::span(ranges).first(runs.pages.size()));
    ++gpuIcbCandidates_;
    if(ticket)++gpuIcbPrepared_;
    else ++gpuIcbRejected_;
    (late ? runs.late : runs.early)=ticket;
}

bool Renderer3D::drawOrderedLod(GpuLodRuns& runs,uint32_t page,bool late) {
    const auto ticket=late ? runs.late : runs.early;
    if(!ticket || page>=runs.pages.size())return false;
    const auto& range=runs.pages[page];
    const auto items=std::span(runs.items).subspan(range.begin,range.end-range.begin);
    if(items.empty())return false;
    uint8_t mode=0;
    if(!drawModelBatch(items.data(),uint32_t(items.size()),1,false,true,false,&mode) ||
       mode || !gfx::drawMetalOrderedRuns(*dev_,ticket,range.first,range.slots)){
        currentPipe_={};lastItem_=nullptr;
        ++gpuIcbExecuteFailed_;
        return false;
    }
    ++gpuEncodedDrawCalls_;
    if(late)gpuHiZRetests_+=range.logical;
    else {
        runs.submitted=true;
        gpuHiZReplay_.push_back({items.front(),page,GpuOcclusionSpan::orderedMask});
        gpuModelDrawn_+=uint32_t(items.size());
        if(trackedModelCount_)for(const auto i:items)
            recordModelSubmission(modelItems_[i],1,ModelSubmissionKind::GpuIcb,currentPipe_);
    }
    lastItem_=&modelItems_[items.back()];
    // One API execution. GPU run lengths and active command counts remain
    // device-resident and are inspected only in the standalone test.
    ++drawCalls_;++profile_.draws[1];
    return true;
}

// Bind one uniform array for consecutive indirect draws. Sorting can change
// after compute preparation, so end a run before two owners use the same row.
// Replay may contain only a subset of the original slots and is regrouped
// independently, without changing the order of any surviving command.
size_t Renderer3D::submitGpuLodRun(std::span<const uint32_t> order,
                                    std::span<const GpuOcclusionSpan> replay,
                                    gfx::BufferHandle partition, gfx::BufferHandle original) {
    const bool late=!replay.empty();
    const size_t available=late ? replay.size() : order.size();
    if (available<2 || instanceLimit_<2 || instanceLimit_>256 || !original.valid()) return 0;
    const auto& first=modelItems_[late ? replay.front().item : order.front()];
    if (!(first.gpuLodFadeWidth>0) || first.mat->alpha!=AlphaMode::Opaque || first.outline.w) return 0;
    std::array<uint32_t,256> items;
    std::array<uint64_t,4> rows{};
    uint32_t count=0;
    for (;count<std::min<size_t>(available,instanceLimit_);++count) {
        if(late && replay[count].mask==GpuOcclusionSpan::orderedMask)break;
        const uint32_t index=late ? replay[count].item : order[count];
        const auto& item=modelItems_[index];
        if (!(item.gpuLodFadeWidth>0) || item.model!=first.model || item.mat!=first.mat ||
            item.flags!=first.flags || item.outline.w || index>=gpuModelSlots_.size() ||
            gpuModelSlots_[index]==UINT32_MAX) break;
        const uint32_t row=(gpuModelRecords_[gpuModelSlots_[index]].command.firstInstance-256u)>>6;
        const uint64_t bit=uint64_t(1)<<(row%64);
        if (rows[row/64]&bit) break;
        rows[row/64]|=bit;
        items[count]=index;
    }
    if (count<2 || !drawModelBatch(items.data(),count,1,false)) return 0;
#if defined(__APPLE__)
    if (dev_->info().backend==gfx::Backend::Metal) {
        std::array<uint32_t,512> slots;
        size_t draws=0;
        for (uint32_t n=0;n<count;++n) {
            const auto index=items[n];
            const auto slot=late ? replay[n].slot : gpuModelSlots_[index];
            const auto mask=late ? replay[n].mask : (modelItems_[index].gpuLodPart ? 1u : 3u);
            if (mask&1u) slots[draws++]=slot;
            if (mask&2u) slots[draws++]=slot+1;
        }
        // All-or-none preflight allows the ordinary sparse fallback below.
        const auto args=partition.valid() ? partition : original;
        if (gfx::drawMetalIndirectSlots(*dev_,args,slots.data(),draws)) {
            drawCalls_+=draws;
            profile_.draws[1]+=draws;
            if (late) {
                if (partition.valid()) gpuHiZRetests_+=draws;
            } else {
                for (uint32_t n=0;n<count;++n) {
                    const auto index=items[n];
                    const auto& item=modelItems_[index];
                    if (partition.valid())
                        gpuHiZReplay_.push_back({index,gpuModelSlots_[index],item.gpuLodPart ? 1u : 3u});
                    recordModelSubmission(item,1,ModelSubmissionKind::GpuIndirect,currentPipe_);
                }
                gpuModelDrawn_+=count;
            }
            lastItem_=&modelItems_[items[count-1]];
            return count;
        }
    }
#endif
    for (uint32_t n=0;n<count;++n) {
        const auto index=items[n];
        const auto& item=modelItems_[index];
        const GpuOcclusionSpan span=late ? replay[n] :
            GpuOcclusionSpan{index,gpuModelSlots_[index],item.gpuLodPart ? 1u : 3u};
        const auto result=span.submit(partition,original,[&](auto args,size_t offset) {
            return dev_->drawIndexedGpuIndirect(args,offset);
        });
        const uint32_t draws=GpuOcclusionSpan::count(result.issued);
        drawCalls_+=draws;
        profile_.draws[1]+=draws;
        if (late) gpuHiZRetests_+=GpuOcclusionSpan::count(result.partitioned);
        if (result.issued!=span.mask) {
            // CPU recovery changes the bound pipeline. Restart the next
            // run rather than issuing further commands against stale MU0.
            currentPipe_={};lastItem_=nullptr;
            drawModelBatch(&index,1,1);
            return n+1;
        }
        if (!late) {
            if (result.partitioned) gpuHiZReplay_.push_back({index,span.slot,result.partitioned});
            recordModelSubmission(item,1,ModelSubmissionKind::GpuIndirect,currentPipe_);
            ++gpuModelDrawn_;
        }
        lastItem_=&item;
    }
    return count;
}

bool Renderer3D::queueStrataMetalIcbProbe(strata::StrataMetalIcbProbe& probe,
        const strata::GpuClusterCulling& selector,const strata::GpuMetadataScene& owner,
        const std::string& sourceKey,const Model& source,const strata::ModelAsset& asset,
        const strata::GpuSceneInstance& instance,const strata::GpuPassConfig& pass,
        const strata::GpuSelectionSubmission& selection,bool selectionVerified,
        bool rasterVerified,bool costVerified){
#if defined(AIVERSE_STRATA_STAGING_ENABLED)
    if(!selectionVerified||!rasterVerified||!costVerified||!dev_||
       strataMetalIcbRequests_.size()>=strata::kMetalIcbMaxRoster||modelSubmissionMainEncoded_||
       dev_->info().backend!=gfx::Backend::Metal||!dev_->supportsGpuEncodedIcb()||
       dev_->info().executionKind!=gfx::GpuExecutionKind::Physical||
       strataDiagnosticViewFrame_!=dev_->frameSerial()||modelItems_.empty()||modelItems_.size()>strata::kMetalIcbMaxRoster||
       !asset.sourceSeamsCertified||
       asset.primitives.size()!=1||!asset.primitives[0].geometry.seamCertified||
       !selector.ownsVerifiedMetalSelection(*dev_,selection,
           owner.findCasterMetadata(sourceKey,source,asset),instance,pass))return false;
    auto q=std::make_shared<strata::StrataMetalRendererRequest>();
    q->probe=&probe;q->selector=&selector;q->owner=&owner;q->model=&source;q->asset=&asset;
    q->key=sourceKey;q->instance=instance;q->view=pass;q->selection=selection;
    // Match an unambiguous original renderer item; coincident instances
    // cannot be distinguished by a source/transform receipt alone.
    q->item=strata::uniqueMetalIcbItem(modelItems_.size(),&source,instance.objectToWorld,
        [&](uint32_t i){const auto& it=modelItems_[i];return strata::MetalIcbRosterEntry{it.model,it.world.m};});
    q->rosterSize=modelItems_.size();
    if(!strata::canQueueMetalIcbKey(q->rosterSize,strataMetalIcbRequests_.size(),
        {q->item,q->probe,instance.instanceToken},[&](size_t i){
            const auto& old=*strataMetalIcbRequests_[i];
            return strata::MetalIcbRequestKey{old.item,old.probe,old.instance.instanceToken};
        })||!strataMetalIcbItemEligible(q->item,*q))return false;
    strataMetalIcbRequests_.push_back(std::move(q));
    return true;
#else
    (void)probe;(void)selector;(void)owner;(void)sourceKey;(void)source;(void)asset;
    (void)instance;(void)pass;(void)selection;(void)selectionVerified;(void)rasterVerified;(void)costVerified;
    return false;
#endif
}

strata::StrataMetalRendererRequest* Renderer3D::findStrataMetalIcbRequest(uint32_t item)const{
#if defined(AIVERSE_STRATA_STAGING_ENABLED)
    for(const auto& q:strataMetalIcbRequests_)if(q->item==item)return q.get();
#else
    (void)item;
#endif
    return nullptr;
}

bool Renderer3D::strataMetalIcbItemEligible(uint32_t item,const strata::StrataMetalRendererRequest& q)const{
#if defined(AIVERSE_STRATA_STAGING_ENABLED)
    if(!dev_||!dev_->gpuHealthy()||
       !dev_->supportsGpuEncodedIcb()||dev_->info().backend!=gfx::Backend::Metal||
       item!=q.item||item>=modelItems_.size()||modelItems_.size()!=q.rosterSize||
       !geometryMainView_||auxiliaryModelPass_||macroReceiverMrtPass_||
       quality_!=ShadowQuality::Off||lights.reflectionsWanted()||reflectionProbesBound()||
       modelEnvironment_.valid()||dynamicGiAtlas_.valid()||modelVirtualTextureResolver_||
       drawCallDebug_||studioDebugMode_||lumaMaterialCapture_||lumaSurfaceCapture_||
       surfaceGBufferRequested_||surfaceGBufferPass_||sceneSelectionOutline_||selectionMaskPass_||
       rtReflectionsFrame_||macroSurfaceRayEnabled_||macroTemporalTracking_||macroOpaqueTilePass_||
       macroSurfaceRayMainPass_||macroSelectedCommands_.active()||
       aoReplayCapture_||aoReplayExecuting_||aoMotionRasterPass_||aoMotionDeformedRasterPass_||
       !strataDiagnosticViewFrame_||strataDiagnosticViewFrame_!=dev_->frameSerial())return false;
    const auto& it=modelItems_[item];
    return it.model&&it.model==q.model&&it.prim&&it.mat&&it.inView&&it.rigid&&
        it.nodeIndex==0&&it.meshIndex==0&&it.primitiveIndex==0&&
        it.model->meshes.size()==1&&it.model->meshes[0].primitives.size()==1&&
        it.prim==&it.model->meshes[0].primitives[0]&&it.prim->material>=0&&
        size_t(it.prim->material)<it.model->materials.size()&&
        it.mat==&it.model->materials[size_t(it.prim->material)]&&
        it.firstIndex==it.prim->firstIndex&&it.indexCount==it.prim->indexCount&&
        it.joints<0&&it.morph<0&&!it.baked&&!it.gi&&!it.paletteMaterials&&
        !it.materialRole&&!it.shadowRole&&!it.particleSide&&!it.gpuLodAvailable&&
        !it.vertexOverride.valid()&&!it.displacedVertexSource&&!it.geometry.occlusion&&
        !it.gpuIndexed.valid()&&!it.gpuShadowIndexed.valid()&&
        it.mat->shading==ShadingModel::Pbr&&it.mat->alpha==AlphaMode::Opaque&&
        !it.mat->transparent&&!it.mat->shaderGraph&&!it.mat->macroSurfaceRay&&
        !macro::fusedMacroMaterialEnabled(*it.mat)&&!subsurfaceShaderActive(*it.mat)&&
        !transparentItem(it.flags)&&!(it.flags&(kDrawUnlit|kDrawFadeDepth|kDrawActorReveal))&&
        it.tint.w>=.99f&&it.outline.w==0.f&&it.dissolve<=0.f&&
        it.lodThreshold>=1.f&&!it.lodInvert&&q.view.width==sceneW_&&q.view.height==sceneH_&&
        q.view.clipDepthZeroToOne==dev_->info().clipDepthZeroToOne&&
        !std::memcmp(q.view.viewProjection.m,viewProj_.m,sizeof(viewProj_.m))&&
        !std::memcmp(q.instance.objectToWorld,it.world.m,sizeof(it.world.m));
#else
    (void)item;(void)q;return false;
#endif
}

bool Renderer3D::prepareStrataMetalIcbProbe(){
#if defined(AIVERSE_STRATA_STAGING_ENABLED)
    bool any=false;
    for(const auto& request:strataMetalIcbRequests_){
        auto& q=*request;
        if(!strataMetalIcbItemEligible(q.item,q))continue;
        if(!q.prepared){
            packModelInstance(modelItems_[q.item],1,{1,1,1,1},q.row.data());
            q.prepared=q.probe->prepare(*dev_,*q.selector,*q.owner,q.key,*q.model,*q.asset,
                q.instance,q.view,q.selection,q.row);
            if(q.prepared)++modelStats_.strataMetalIcbPrepared;
        }
        any=any||q.prepared;
        if(!dev_->gpuHealthy())break;
    }
    return any;
#else
    return false;
#endif
}

bool Renderer3D::submitStrataMetalIcbProbe(uint32_t item,int phase){
#if defined(AIVERSE_STRATA_STAGING_ENABLED)
    if(phase!=1||!geometryMainView_||auxiliaryModelPass_)return false;
    auto* request=findStrataMetalIcbRequest(item);
    if(!request)return false;
    auto& q=*request;
    const auto previousError=modelError_;
    bool ok=false;
    if(q.prepared&&strataMetalIcbItemEligible(item,q)){
        strata::MetalIcbInstanceRow current{};
        packModelInstance(modelItems_[item],1,{1,1,1,1},current.data());
        if(q.probe->matches(*dev_,*q.owner,q.key,*q.model,*q.asset,q.instance,q.view,current)){
            // Existing PBR path binds the real pipeline, textures, samplers,
            // U1..U7 and pooled geometry. The ICB owns only instance rows
            // and selected index commands. Do not issue a CPU draw here.
            struct UniformBinding {gfx::Device& d;~UniformBinding(){d.setGpuIcbUniformBinding(false);}} binding{*dev_};
            dev_->setGpuIcbUniformBinding(true);
            currentPipe_={};lastItem_=nullptr;
            uint8_t appliedMacro=0;
            const bool bound=drawModelBatch(&item,1,phase,false,true,false,&appliedMacro,
                nullptr,0,-1,nullptr,{},0,nullptr,nullptr,false,true);
            if(bound&&!appliedMacro&&dev_->gpuHealthy())
                ok=q.probe->execute(*dev_,*q.owner,q.key,*q.model,*q.asset,q.instance,q.view,current);
        }
    }
    if(!ok){
        ++modelStats_.strataMetalIcbFallbacks;currentPipe_={};lastItem_=nullptr;
        if(dev_->gpuHealthy())modelError_=previousError;
        return false;
    }
    ++modelStats_.strataMetalIcbSubmitted;
    recordModelSubmission(modelItems_[item],phase,ModelSubmissionKind::GpuIcb,currentPipe_);
    // Native ICB may change pipeline/argument-buffer state. Force the
    // next ordinary draw to rebind rather than inherit that state.
    currentPipe_={};lastItem_=nullptr;
    ++drawCalls_;++profile_.draws[size_t(phase)];++profile_.instances[size_t(phase)];
    return true;
#else
    (void)item;(void)phase;return false;
#endif
}

void Renderer3D::prepareGpuModelDraws() {
    gpuModelCommandsReady_ = false;
    gpuModelFrame_ = 0;
    gpuModelSubmission_ = 0;
    gpuModelEligible_ = gpuModelDrawn_ = gpuModelDynamicEligible_ = gpuModelLodEligible_ = 0;
    gpuEncodedDrawCalls_ = gpuEncodedCommands_ = 0;
    gpuIcbCandidates_ = gpuIcbPrepared_ = 0;
    gpuIcbRejected_ = gpuIcbExecuteFailed_ = 0;
    gpuIcbPerCommandVtExecuted_ = gpuIcbMixedVtExecuted_ = 0;
    gpuIcbPerCommandPbrSubmitted_ = gpuIcbMixedPbrSubmitted_ = 0;
    gpuIcbGraphSubmitted_ = gpuIcbMixedGraphSubmitted_ = 0;
    gpuEncodedBatches_.clear();
    gpuEncodedCovered_.clear();
    // Invalidate previous-frame resource indices even when GPU ICB is off.
    // No table resource is owned and this never retires GPU texture handles.
    gpuMaterialResources_.beginFrame(dev_ ? dev_->frameSerial() : 0);
    gpuIcbPerCommandMaterialSubmit_ = false;
    gpuAdaptiveInstancingFallback_ = false;
    gpuPreflightGroups_ = gpuBatchCacheHits_ = gpuBatchCacheMisses_ = 0;
    gpuModelSlots_.clear();
    gpuModelRecords_.clear();
    // Keep the existing default exclusive experiment. The additional
    // mixed-generic tier is explicit, stateless and non-adaptive; no HiZ,
    // LOD fade, auxiliary or temporal receiver contract is widened here.
    const bool spatialPrepared=prepareStrataMetalIcbProbe();
    strata::MetalIcbReservations spatialReserved;
    if(spatialPrepared){
        const auto on=[](const char* name){
            const char* flag=std::getenv(name);return flag&&std::strcmp(flag,"1")==0;
        };
        if(!on("AIVERSE_SPATIUM_METAL_MIXED_GENERIC")||
           !on("AIVERSE_GPU_ENCODED_ICB")||!GpuDrawPolicy::current().explicitAuthored||
           gpuHiZEnabled_||on("AIVERSE_BATCH_AUTO")||on("AIVERSE_GPU_ICB_ADAPTIVE")||
           on("AIVERSE_ADAPTIVE_DRAW_GROUPS")||
           std::any_of(modelItems_.begin(),modelItems_.end(),[](const ModelItem& it){
               return it.gpuLodAvailable||it.gpuLodFadeWidth>0;
           }))return;
#if defined(AIVERSE_STRATA_STAGING_ENABLED)
        for(const auto& q:strataMetalIcbRequests_)spatialReserved.reserve(q->item);
#endif
    }
    if(!dev_||!dev_->gpuHealthy())return;
    // Dynamic probe GI uses the ICB argument-buffer tex13 and inherited U6.
    // Baked lightmaps/probes and deforming/graph models keep their own fallback.

    // Feedback from the previous completed pass, sampled before counters reset.
    // This is CPU submission feedback, not measured GPU busy-time.
    static const bool autoBatch = [] {
        const char* flag = std::getenv("AIVERSE_BATCH_AUTO");
        return flag && std::strcmp(flag, "1") == 0;
    }();
    if (modelEnvironment_.valid() || reflectionProbesBound() || !gpuAuthoredDrawEnabled_ ||
        !modelMultiDrawEnabled_ || !dev_ || !GpuDrawPolicy::current().available(*dev_) || !dev_->frameSerial()) return;

    // The original static-only GPU route was useful for validating Metal
    // ICB but covered very few unit objects. Rigid non-static primitives can
    // use the same code: draw records and uniforms are refreshed each frame.
    static const bool includeRigidDynamic = [] {
        const char* value = std::getenv("AIVERSE_GPU_ICB_RIGID");
        return value && std::strcmp(value, "1") == 0;
    }();
    static const bool graphIcbEnabled=[] {
        const char* flag=std::getenv("AIVERSE_EXPERIMENTAL_ICB_SHADER_GRAPH");
        return flag && std::strcmp(flag,"1")==0;
    }();
    const bool automatic=!GpuDrawPolicy::current().explicitAuthored;
    std::vector<uint32_t> eligibleIndices;
    eligibleIndices.reserve(modelItems_.size());
    const ModelItem* approvedLod=nullptr;
    for (uint32_t i = 0; i < modelItems_.size(); ++i) {
        if(spatialReserved.contains(i))continue;
        const ModelItem& it = modelItems_[i];
        // Consecutive rigid LOD owners often share immutable mesh, material
        // and flag policy. Reuse that verdict only within this scan. Visibility,
        // motion and per-owner draw restrictions remain independent.
        if (approvedLod && it.gpuLodFadeWidth>0 && it.model==approvedLod->model &&
            it.mat==approvedLod->mat && it.flags==approvedLod->flags &&
            it.inView && !it.particleSide && it.rigid && it.prim && it.indexCount &&
            !it.gpuIndexed.valid() && !it.vertexOverride.valid() &&
            it.joints<0 && it.morph<0 && !it.baked && !it.gi && !it.materialRole &&
            !it.shadowRole && !it.paletteMaterials && !it.geometry.occlusion &&
            it.tint.w>=.99f && !it.outline.w && it.dissolve<=0) {
            eligibleIndices.push_back(i);
            continue;
        }
        // This path is deliberately conservative: only opaque rigid static
        // primitives without deformation, GI or material batching.
        // Shadows/transparent/outline passes remain on the CPU renderer.
        if (it.particleSide || !it.inView || !it.rigid || !it.prim || !it.model || !it.mat ||
            it.model->hasPortableImageAlias() || it.gpuIndexed.valid() ||
            (automatic && (!(it.flags & kDrawStatic) || it.mat->alpha!=AlphaMode::Opaque ||
              it.dissolve>0 || it.outline.w || it.mat->shaderGraph || macro::fusedMacroMaterialEnabled(*it.mat))) ||
            (macro::fusedMacroMaterialEnabled(*it.mat)&&!macroGpuIcbMaterialEligible(it)) ||
            (!includeRigidDynamic && !(it.flags & kDrawStatic)) ||
            (it.flags & (kDrawTransparent | kDrawFadeDepth | kDrawActorReveal)) ||
            it.tint.w < .99f || it.mat->transparent ||
            (it.mat->shaderGraph &&
             (!graphIcbEnabled || dynamicGiAtlas_.valid() ||
              int(matQuality_)<it.mat->shaderGraph->minQuality ||
              !gpuIcbFragmentGraphEligible(*it.mat) ||
              !supportsModelGraphSourceTextures(
                  *dev_,it.mat->shaderGraph->textures.size()) ||
              (it.mat->shaderGraph->usesVirtualTexture &&
               14+int(it.mat->shaderGraph->textures.size()) >=
                   dev_->maxFragmentTextureSlots()))) ||
            it.joints >= 0 || it.morph >= 0 || it.baked || it.vertexOverride.valid() ||
            // VIVID human shading (skin/eye/hair) uses the regular U2 with eyeOptics.
            (it.mat->shading != ShadingModel::Pbr && it.mat->shading != ShadingModel::Unlit) ||
            // Subsurface rows (U2 rows 11..15) and the SUBSURFACE permutation stay on regular draws.
            subsurfaceShaderActive(*it.mat) ||
            it.gi != 0 || it.materialRole || it.shadowRole || it.paletteMaterials ||
            // Explicit CPU occlusion policy retains its existing owner
            // regardless of the optional GPU Hi-Z path.
            it.geometry.occlusion ||
            it.model->geometry ||
            ((it.lodThreshold < 1.0f || it.lodInvert) && !(it.gpuLodFadeWidth>0)) ||
            (it.gpuLodFadeWidth>0 && (it.mat->shaderGraph || macro::fusedMacroMaterialEnabled(*it.mat))) ||
            !it.model->vb.valid() || !it.model->ib.valid() || !it.indexCount)
            continue;
        // GPU PBR ICB supports opaque models and masked models whose
        // exact R8 alpha is bound at tex15 in the argument buffer.
        // Other alpha materials keep their ordinary CPU path.
        if (it.mat->alpha != AlphaMode::Opaque &&
            !(it.mat->alpha == AlphaMode::Mask && resolvedMaterialAlphaCoverage(*it.model,*it.mat).valid()))
            continue;
        eligibleIndices.push_back(i);
        if (it.gpuLodFadeWidth>0 && it.mat->alpha==AlphaMode::Opaque)approvedLod=&it;
    }
    if (eligibleIndices.empty()) return;
    // Resolve once for this scene/viewport so the preflight, cache key,
    // exact equivalence and command encoding observe the SAME VT domain.
    // Revision changes between frames invalidate GPU batch signatures.
    static const bool gpuIcb = [] {
        const char* flag = std::getenv("AIVERSE_GPU_ENCODED_ICB");
        return flag && std::strcmp(flag, "1") == 0;
    }();
    const size_t vtCount=gpuIcb || modelVirtualTextureResolver_ ? modelItems_.size() : 0;
    std::vector<ModelVirtualTextureBinding> vtBindings(vtCount);
    std::vector<uint8_t> vtEnabled(vtCount, uint8_t(0));
    size_t acceptedCount=0;
    for (uint32_t index : eligibleIndices) {
        const auto& item=modelItems_[index];
        if (vtCount && resolveModelVirtualTexture(*item.model,*item.mat,vtBindings[index])) {
            if(macro::fusedMacroMaterialEnabled(*item.mat))continue;
            // The Metal ICB material ABI carries only the legacy 16-byte VT
            // parameters. Indexed sampling needs the 48-byte U6 contract and
            // has no ICB shader permutation. Exclude it before preflight/cache
            // construction instead of attempting an unsupported draw each frame.
            if (vtBindings[index].indexedMipTable || dynamicGiAtlas_.valid()) continue;
            vtEnabled[index] = 1;
        }
        eligibleIndices[acceptedCount++]=index;
        if (!(item.flags & kDrawStatic)) ++gpuModelDynamicEligible_;
        if (item.gpuLodAvailable) ++gpuModelLodEligible_;
    }
    eligibleIndices.resize(acceptedCount);
    gpuModelEligible_=uint32_t(acceptedCount);
    if (!gpuModelEligible_) return;
    // An additional explicit opt-in allows different VT archives for the
    // same GPU-equivalent non-graph material. It requires the actual
    // per-command Metal fragment ABI, never the ordinary homogeneous ICB.
    static const bool mixedVtGroups = [] {
        const char* mixed = std::getenv("AIVERSE_EXPERIMENTAL_ICB_MIXED_VT");
        const char* perCommand =
            std::getenv("AIVERSE_EXPERIMENTAL_ICB_PER_COMMAND_VT");
        return mixed && std::strcmp(mixed,"1")==0 &&
               perCommand && std::strcmp(perCommand,"1")==0;
    }();
    // Mixed PBR is independently opt-in for ordinary opaque
    // materials. A separate VT flag remains mandatory for virtual
    // materials. Source Shader Graph/alpha blending is still excluded.
    static const bool mixedPbrGroups = [] {
        const char* mixed=std::getenv("AIVERSE_EXPERIMENTAL_ICB_MIXED_PBR");
        const char* command=std::getenv("AIVERSE_EXPERIMENTAL_ICB_PER_COMMAND_PBR");
        return mixed && std::strcmp(mixed,"1")==0 &&
               command && std::strcmp(command,"1")==0;
    }();
    static const bool pbrVtAvailable=[] {
        const char* command=std::getenv("AIVERSE_EXPERIMENTAL_ICB_PER_COMMAND_VT");
        return command && std::strcmp(command,"1")==0;
    }();
    const auto mayMixPbr = [&](uint32_t index) {
        const auto& material=*modelItems_[index].mat;
        if (!mixedPbrGroups || (vtEnabled[index] && !pbrVtAvailable)||
            macro::fusedMacroMaterialEnabled(material))
            return false;
        if (material.shaderGraph)
            return graphIcbEnabled && gpuIcbFragmentGraphEligible(material) &&
                int(matQuality_)>=material.shaderGraph->minQuality;
        return equivalentGpuIcbPbrPipelineMaterial(material,material);
    };
    const auto pipelineMaterialCompatible=[&](const Material& a,
                                               const Material& b) {
        if (a.shaderGraph || b.shaderGraph)
            return graphIcbEnabled &&
                   equivalentGpuIcbGraphPipelineMaterial(a,b);
        return equivalentGpuIcbPbrPipelineMaterial(a,b);
    };
    const auto vtCompatible = [&](uint32_t left, uint32_t right) {
        if (mixedVtGroups && vtEnabled[left] && vtEnabled[right])
            return true; // only when both commands can use per-command VT
        return compatibleModelVirtualTextureBinding(
            vtEnabled[left]!=0,vtBindings[left],
            vtEnabled[right]!=0,vtBindings[right]);
    };
    const auto materialCompatible=[&](uint32_t left,uint32_t right) {
        const auto& a=modelItems_[left];
        const auto& b=modelItems_[right];
        const bool macroA=macro::fusedMacroMaterialEnabled(*a.mat),macroB=macro::fusedMacroMaterialEnabled(*b.mat);
        if(macroA||macroB)
            return macroA&&macroB&&a.model==b.model&&
                equivalentGpuMaterial(*a.model,*a.mat,*b.model,*b.mat);
        if (vtEnabled[left] == vtEnabled[right] &&
            mayMixPbr(left) && mayMixPbr(right))
            return pipelineMaterialCompatible(*a.mat,*b.mat);
        return equivalentGpuMaterial(*a.model,*a.mat,*b.model,*b.mat);
    };
    const auto externalMaterialHash = [&](uint32_t index) {
        const auto& item=modelItems_[index];
        uint64_t hash=mayMixPbr(index) ?
            (item.mat->shaderGraph ?
                gpuIcbGraphPipelineHash(*item.mat) :
                gpuIcbPbrPipelineHash(*item.mat)) :
            gpuMaterialStateHash(*item.model,*item.mat);
        // Exact comparison below remains authoritative, even on a hash
        // collision. The special no-VT tag distinguishes the two modes.
        const uint64_t vtHash=(vtEnabled[index] && !mixedVtGroups) ?
            modelVirtualTextureBindingHash(vtBindings[index]) : 0;
        hash ^= vtHash + 0x9e3779b97f4a7c15ULL +
                (hash << 6) + (hash >> 2);
        hash ^= vtEnabled[index] ? 0x5654524849414c4FULL : 0ULL;
        return hash;
    };
    // Prototype the actual Metal per-command argument-buffer ABI without
    // broadening group equivalence yet. It is OFF by default, and
    // heterogeneous VT grouping is a separately gated feature stage.
    static const bool perCommandVt = [] {
        const char* flag = std::getenv("AIVERSE_EXPERIMENTAL_ICB_PER_COMMAND_VT");
        return flag && std::strcmp(flag,"1")==0;
    }();
    static const bool adaptiveGpuIcb = [] {
        const char* flag = std::getenv("AIVERSE_GPU_ICB_ADAPTIVE");
        return flag && std::strcmp(flag, "1") == 0;
    }() || autoBatch;
    static const uint32_t minGpuIcbCommands = [] {
        const char* raw = std::getenv("AIVERSE_GPU_ICB_MIN_COMMANDS");
        if (!raw || !*raw) return 2u;
        char* end = nullptr;
        const long value = std::strtol(raw, &end, 10);
        return end != raw && *end == '\0' && value >= 2 && value <= 256
            ? uint32_t(value) : 2u;
    }();
    const uint32_t groupCapacity = std::max(2u, instanceLimit_);
    const uint32_t effectiveMinimum = autoBatch
        ? std::max(minGpuIcbCommands, gpuIcbAutoMinimum_)
        : gpuIcbMinimumCommands(
            gpuModelEligible_, minGpuIcbCommands, adaptiveGpuIcb);
    // In auto mode avoid costly grouping/compute for small eligible workloads.
    // Existing CPU MDI / instancing still handles every item.
    if (autoBatch && gpuIcb && gpuModelEligible_ < effectiveMinimum) return;
    if (adaptiveGpuIcb && gpuIcb && modelInstancingEnabled_ &&
        dev_->supportsGpuEncodedIcb()) {
        // First eliminate impossible groups using only resource handles and
        // draw flags. This avoids hashing material data when each compatible
        // geometry pool has fewer objects than the ICB threshold.
        std::map<std::tuple<uint32_t, uint32_t, uint32_t>, uint32_t> cheapCounts;
        for (uint32_t idx : eligibleIndices) {
            const auto& x = modelItems_[idx];
            auto& count = cheapCounts[{x.model->vb.id, x.model->ib.id, x.flags}];
            if (count < groupCapacity) ++count;
        }
        bool possible = false;
        for (const auto& [key, count] : cheapCounts)
            if (count >= effectiveMinimum) { possible = true; break; }
        if (!possible) {
            gpuAdaptiveInstancingFallback_ = true;
            return;
        }
        // GPU-state hashes are also only a necessary condition. Collisions
        // cause extra grouping, never unsafe rendering, because grouping
        // still calls equivalentGpuMaterial for exact compatibility.
        std::map<std::pair<const Model*, const Material*>, uint64_t> hashes;
        std::map<std::tuple<uint32_t, uint32_t, uint32_t, uint64_t>, uint32_t> counts;
        for (uint32_t i : eligibleIndices) {
            const auto& x = modelItems_[i];
            auto [it, fresh] = hashes.try_emplace(std::make_pair(x.model, x.mat), 0);
            if (fresh) it->second = externalMaterialHash(i);
            auto& count = counts[{x.model->vb.id, x.model->ib.id, x.flags, it->second}];
            if (count < groupCapacity) ++count;
        }
        for (const auto& [key, count] : counts)
            if (count >= effectiveMinimum) ++gpuPreflightGroups_;
        if (gpuIcbShouldFallbackToInstancing(adaptiveGpuIcb, gpuPreflightGroups_)) {
            gpuAdaptiveInstancingFallback_ = true;
            return;
        }
    }
    gpuModelSlots_.assign(modelItems_.size(), UINT32_MAX);
    gpuModelRecords_.reserve(eligibleIndices.size()+size_t(gpuModelLodEligible_));
    std::vector<GpuLodLevel> lodLevels;
    std::unordered_map<const MeshDef*,uint32_t> chainBases;
    for (uint32_t i : eligibleIndices) {
        const ModelItem& it = modelItems_[i];
        gpuModelSlots_[i]=uint32_t(gpuModelRecords_.size());
        if (it.gpuLodPart==2 && i && modelItems_[i-1].gpuLodPart==1 &&
            modelItems_[i-1].drawInvocation==it.drawInvocation &&
            modelItems_[i-1].nodeIndex==it.nodeIndex && gpuModelSlots_[i-1]!=UINT32_MAX) {
            gpuModelRecords_.push_back(gpuModelRecords_[gpuModelSlots_[i-1]]);
            auto& far=gpuModelRecords_.back();
            far.lodPart=2;
            // Both halves keep the same row even when the CPU starts a fade.
            continue;
        }
        auto& record=gpuModelRecords_.emplace_back();
        std::memcpy(record.world, it.world.m, sizeof(record.world));
        if (it.gpuLodAvailable) {
            record.command = it.gpuLodNear;
            const auto& base=it.model->meshes[it.gpuLodBaseMesh];
            const auto& meshes=it.model->meshes;
            if (base.lods.size()==1) {
                const auto& far=meshes[size_t(base.lods.front().mesh)].primitives.front();
                record.lodAlternate={far.indexCount,1u,far.firstIndex+it.model->gpuFirstIndex,
                                     record.command.baseVertex,0};
            } else {
                // Both slots and all instances reference the same immutable
                // model ranges. No geometry is generated during submission.
                auto [pos,inserted]=chainBases.try_emplace(&base,uint32_t(lodLevels.size()));
                if (inserted) {
                    if (base.lods.size()>UINT32_MAX-lodLevels.size()) return;
                    for (const auto& lod:base.lods) {
                        const auto& prim=meshes[size_t(lod.mesh)].primitives.front();
                        lodLevels.push_back({prim.firstIndex+it.model->gpuFirstIndex,prim.indexCount,lod.maxPixels});
                    }
                }
                record.lodFirst=pos->second;
                record.lodCount=uint32_t(base.lods.size());
            }
            record.lodMaxPixels = it.gpuLodMaxPixels;
            record.lodError = it.gpuLodError;
            record.lodEnabled = 1;
            record.lodScale = modelLodScale_;
            record.lodShadowPixels = it.gpuLodShadowPixels;
            record.lodFadeWidth = it.gpuLodFadeWidth;
            if (record.lodFadeWidth>0) {
                record.lodPart = it.gpuLodPart ? it.gpuLodPart : 1u;
                record.command.firstInstance=256u+(((gpuModelSlots_[i]/2)%instanceLimit_)<<6u);
            }
            // Culling and projected size must use the common base-mesh bounds,
            // not the primitive bounds of the CPU-selected LOD.
            record.boundsMin[0] = it.gpuLodBoundsMin.x;
            record.boundsMin[1] = it.gpuLodBoundsMin.y;
            record.boundsMin[2] = it.gpuLodBoundsMin.z;
            record.boundsMax[0] = it.gpuLodBoundsMax.x;
            record.boundsMax[1] = it.gpuLodBoundsMax.y;
            record.boundsMax[2] = it.gpuLodBoundsMax.z;
        } else {
            record.boundsMin[0] = it.prim->boundsMin.x;
            record.boundsMin[1] = it.prim->boundsMin.y;
            record.boundsMin[2] = it.prim->boundsMin.z;
            record.boundsMax[0] = it.prim->boundsMax.x;
            record.boundsMax[1] = it.prim->boundsMax.y;
            record.boundsMax[2] = it.prim->boundsMax.z;
            record.command.indexCount = it.indexCount;
            record.command.instanceCount = 1;
            record.command.firstIndex = it.firstIndex + it.model->gpuFirstIndex;
            record.command.baseVertex = int32_t(it.model->gpuBaseVertex);
            record.command.firstInstance = 0;
        }
        record.enabled = 1;
        // A settled CPU fallback has a single item. Still submit both GPU
        // candidates, so the compute pass alone controls the transition.
        // During a CPU fade each fallback item already supplies one slot.
        if (record.lodFadeWidth>0 && !it.gpuLodPart) {
            gpuModelRecords_.push_back(record);
            gpuModelRecords_.back().lodPart=2;
        }
    }
    auto prepareGpuCommands = [&]() {
        gpuModelFrame_ = dev_->frameSerial();
        gpuModelCommandsReady_ = gpuModelCommands_.prepare(
            *dev_, gpuModelRecords_, viewProj_, gpuModelFrame_,
            &gpuModelSubmission_, uint32_t(std::max(sceneW_, 0)),
            uint32_t(std::max(sceneH_, 0)), lodLevels);
        return gpuModelCommandsReady_;
    };
    // The original single-draw experiment can still be tested separately,
    // but adaptive mode must never pay its compute cost when no ICB group
    // is large enough to justify GPU execution.
    if (!gpuIcb) {
        if (!adaptiveGpuIcb) prepareGpuCommands();
        return;
    }
    // Requesting GPU ICB without the explicit safety gate falls back
    // directly to CPU instancing/MDI, not extra GPU single-draw compute.
    if (!dev_->supportsGpuEncodedIcb()) return;
    if (!modelInstancingEnabled_) return;

    // Pooling means different Model/Material objects can share the same GPU
    // vertex/index buffers and exact material state. Group by *GPU state*,
    // not pointer identity, otherwise static scene props never reach 2 draws.
    // Hash is only a prefilter: exact equivalence is required to avoid
    // mixing samplers, textures, material params, or shader variants.
    struct Group {
        uint64_t materialHash = 0;
        std::vector<uint32_t> items;
    };
    // The stable plan stores ONLY model-item indices and GPU-state signatures.
    // Transforms/instance payloads are never cached here. A new viewport,
    // reordered scene, asset reload or material mutation invalidates the plan.
    std::vector<GpuBatchPlanItem> signature;
    signature.reserve(eligibleIndices.size());
    std::map<std::pair<const Model*, const Material*>, uint64_t> cachedMaterialHashes;
    std::vector<uint64_t> hashes(modelItems_.size(), 0);
    for (uint32_t item : eligibleIndices) {
        const auto& m = modelItems_[item];
        const auto key = std::make_pair(m.model, m.mat);
        auto [cached, fresh] = cachedMaterialHashes.try_emplace(key, 0);
        if (fresh) cached->second = externalMaterialHash(item);
        const uint64_t hash = cached->second;
        hashes[item] = hash;
        signature.push_back({m.model, m.mat, item, m.flags,
            m.model->vb.id, m.model->ib.id,
            m.model->baked.tex.id, m.model->morphTex.id, hash});
    }
    std::vector<Group> groups;
    bool cacheValid = gpuBatchPlan_.signature == signature;
    if (cacheValid) {
        // Hashes are a prefilter, not a correctness guarantee. Revalidate the
        // material equivalence of every cached group before using it.
        size_t verified = 0;
        for (const auto& members : gpuBatchPlan_.groups) {
            if (members.empty()) { cacheValid = false; break; }
            const auto& first = modelItems_[members.front()];
            for (uint32_t member : members) {
                if (member >= modelItems_.size()||spatialReserved.contains(member)) { cacheValid = false; break; }
                const auto& candidate = modelItems_[member];
                if (first.model->vb != candidate.model->vb ||
                    first.model->ib != candidate.model->ib ||
                    first.flags != candidate.flags ||
                    !vtCompatible(members.front(),member) ||
                    !materialCompatible(members.front(),member)) {
                    cacheValid = false;
                    break;
                }
                ++verified;
            }
            if (!cacheValid) break;
        }
        if (verified != eligibleIndices.size()) cacheValid = false;
    }
    if (cacheValid) {
        ++gpuBatchCacheHits_;
        groups.reserve(gpuBatchPlan_.groups.size());
        for (const auto& members : gpuBatchPlan_.groups)
            groups.push_back({hashes[members.front()], members});
    } else {
        ++gpuBatchCacheMisses_;
        groups.reserve(eligibleIndices.size() / 2 + 1);
        std::unordered_map<uint64_t, std::vector<size_t>> groupsByHash;
        groupsByHash.reserve(eligibleIndices.size() / 4 + 1);
        for (uint32_t item : eligibleIndices) {
            const auto& m = modelItems_[item];
            const uint64_t hash = hashes[item];
            bool found = false;
            auto& bucket = groupsByHash[hash];
            for (size_t groupIndex : bucket) {
                auto& group = groups[groupIndex];
                const auto& first = modelItems_[group.items.front()];
                if (first.model->vb != m.model->vb ||
                    first.model->ib != m.model->ib ||
                    first.model->baked.tex != m.model->baked.tex ||
                    first.model->morphTex != m.model->morphTex ||
                    first.flags != m.flags ||
                    !vtCompatible(group.items.front(),item) ||
                    !materialCompatible(group.items.front(),item))
                    continue;
                group.items.push_back(item);
                found = true;
                break;
            }
            if (!found) {
                bucket.push_back(groups.size());
                groups.push_back({hash, {item}});
            }
        }
        gpuBatchPlan_.signature = std::move(signature);
        gpuBatchPlan_.groups.clear();
        gpuBatchPlan_.groups.reserve(groups.size());
        for (const auto& group : groups)
            gpuBatchPlan_.groups.push_back(group.items);
    }
    gpuEncodedCovered_.assign(modelItems_.size(), 0);
    // GPU encoding has a compute-dispatch cost per batch, unlike CPU MDI.
    // Keep this threshold separately tunable; default 2 preserves the
    // previously validated path and permits a controlled 4/8/16 sweep.
    // Decide the entire GPU stage before uploading any draw-record buffers.
    // The previous implementation always ran compute even if adaptive policy
    // selected zero ICB groups, wasting work for the CPU fallback.
    static const bool groupAdaptive = [] {
        const char* flag = std::getenv("AIVERSE_ADAPTIVE_DRAW_GROUPS");
        return flag && std::strcmp(flag, "1") == 0;
    }();
    // Reuse a tiny CPU scratch array instead of allocating an unordered_set
    // for every batch. Stop as soon as the group reaches the ICB threshold.
    std::vector<const Primitive*> uniquePrimitives;
    uniquePrimitives.reserve(effectiveMinimum);
    auto gpuGroupRuns = [&](const std::vector<uint32_t>& indices,
                            size_t begin, size_t end) {
        uniquePrimitives.clear();
        for (size_t j = begin; j < end; ++j) {
            const Primitive* prim = modelItems_[indices[j]].prim;
            if (std::find(uniquePrimitives.begin(), uniquePrimitives.end(), prim) ==
                uniquePrimitives.end()) {
                uniquePrimitives.push_back(prim);
                if (uniquePrimitives.size() >= effectiveMinimum) break;
            }
        }
        return uint32_t(uniquePrimitives.size());
    };
    bool hasSuitableGroup = false;
    for (const auto& group : groups) {
        const size_t count = std::min(group.items.size(), size_t(groupCapacity));
        if (count < size_t(effectiveMinimum)) continue;
        if (groupAdaptive && !shouldUseGpuIcb(uint32_t(count),
                gpuGroupRuns(group.items, 0, count), effectiveMinimum)) continue;
        hasSuitableGroup = true;
        break;
    }
    if (gpuIcbShouldFallbackToInstancing(adaptiveGpuIcb, hasSuitableGroup ? 1u : 0u)) {
        gpuAdaptiveInstancingFallback_ = true;
        return;
    }
    if (!prepareGpuCommands()) return;
    for (auto& group : groups) {
        const auto& indices = group.items;
        for (size_t first = 0; first < indices.size();) {
            const size_t end = std::min(indices.size(), first + groupCapacity);
            // Do not spend a GPU compute dispatch for undersized groups.
            // Remaining items fall back to conventional instancing.
            if (end - first < effectiveMinimum) break;
            if (groupAdaptive && !shouldUseGpuIcb(uint32_t(end - first),
                    gpuGroupRuns(indices, first, end), effectiveMinimum)) {
                first = end; // leave these models for CPU instancing/MDI
                continue;
            }
            gpuIcbSourceSlotsScratch_.clear();
            gpuIcbSourceSlotsScratch_.reserve(end - first);
            for (size_t j = first; j < end; ++j)
                gpuIcbSourceSlotsScratch_.push_back(gpuModelSlots_[indices[j]]);
            ++gpuIcbCandidates_;
            // One contiguous GPU Instance record per command. The Metal vertex
            // shader fetches it by baseInstance, so no per-batch U0 upload is
            // necessary when binding the GPU_INSTANCE_BUFFER permutation.
            gpuIcbInstancesScratch_.resize((end - first) * 36u);
            std::fill(gpuIcbInstancesScratch_.begin(), gpuIcbInstancesScratch_.end(), 0.0f);
            // Preparation precedes PRISMA scene admission. Populate the
            // otherwise-unused lod.z lane only for bounded opt-in views;
            // ordinary non-palette GPU shaders never consume this lane.
            const char* receiverFlag=std::getenv("AIVERSE_MACRO_TEMPORAL_RECEIVERS");
            const char* mrtFlag=std::getenv("AIVERSE_MACRO_TEMPORAL_MRT");
            const bool receiverOwners=receiverFlag&&std::strcmp(receiverFlag,"1")==0&&
                mrtFlag&&std::strcmp(mrtFlag,"1")==0&&
                macro::temporalReceiverBudget(sceneW_,sceneH_,modelItems_.size());
            for (size_t j = first; j < end; ++j)
                packModelInstance(modelItems_[indices[j]], 1, {1, 1, 1, 1},
                                  gpuIcbInstancesScratch_.data() + (j - first) * 36u,
                                  receiverOwners?macro::selectedOpaqueOwner(false,indices[j]):0u);
            static_assert(macro::maxTemporalReceiverSources==gfx::maxCompactIcbReceiverOwners);
            const uint32_t receiverOwnerMask=receiverOwners?
                gfx::compactIcbReceiverOwnerMask(gpuIcbInstancesScratch_.data(),
                    gpuIcbInstancesScratch_.size()*sizeof(float),uint32_t(end-first)):0;
            // With two independent opt-ins a GPU group may contain
            // different VT archive bindings, but never different
            // source PBR materials or shader permutations. Exact per-item
            // ticket validation below remains mandatory at execution.
            const bool materialMode = perCommandVt && vtEnabled[indices[first]];
            const bool pbrMode = mayMixPbr(indices[first]) &&
                pipelineMaterialCompatible(
                    *modelItems_[indices[first]].mat,
                    *modelItems_[indices[first]].mat);
            std::vector<gfx::GpuIcbVirtualMaterial> commandMaterials;
            std::vector<gfx::GpuIcbPbrMaterial> ordinaryPbrMaterials;
            std::vector<GpuMaterialResourceTicket> commandTickets;
            bool materialSnapshotValid=true;
            if (materialMode || pbrMode) {
                commandMaterials.reserve(materialMode ? end-first : 0);
                ordinaryPbrMaterials.reserve(!materialMode ? end-first : 0);
                commandTickets.reserve(end-first);
                for (size_t j=first;j<end;++j) {
                    const uint32_t index=indices[j];
                    const auto& item=modelItems_[index];
                    const auto& binding=vtBindings[index];
                    if (vtEnabled[index] != uint8_t(materialMode) ||
                        (materialMode && !binding.valid()) ||
                        (pbrMode &&
                         !pipelineMaterialCompatible(
                             *modelItems_[indices[first]].mat,*item.mat))) {
                        materialSnapshotValid=false;
                        break;
                    }
                    gfx::GpuIcbVirtualMaterial virtualDescriptor;
                    if (materialMode) {
                        virtualDescriptor.physicalAtlas=binding.physicalAtlas;
                        virtualDescriptor.pageTable=binding.pageTable;
                        virtualDescriptor.params[0]=float(binding.layer);
                        virtualDescriptor.params[1]=binding.gutterPixels;
                        virtualDescriptor.params[2]=float(uint32_t(binding.addressU));
                        virtualDescriptor.params[3]=float(uint32_t(binding.addressV));
                        if(item.mat->alpha==AlphaMode::Mask)
                            virtualDescriptor.alphaCoverage=resolvedMaterialAlphaCoverage(*item.model,*item.mat);
                    }
                    gfx::GpuIcbPbrMaterial ordinaryDescriptor;
                    if (pbrMode) {
                        const auto textures=gpuPbrSourceTextures(
                            *item.model,*item.mat,white_,black_,flatNormal_);
                        const auto u2=packGpuPbrMaterialU2(*item.mat,resolvedLinearEmissive(*item.model,*item.mat),resolvedLinearBaseColor(*item.model,*item.mat),resolvedBc5Normal(*item.model,*item.mat));
                        std::memcpy(ordinaryDescriptor.u2.data(),&u2,sizeof(u2));
                        ordinaryDescriptor.textures=textures;
                        if (item.mat->shaderGraph) {
                            ordinaryDescriptor.graphTextureCount=uint32_t(
                                item.mat->shaderGraph->textures.size());
                            ordinaryDescriptor.graphTextures=gpuGraphSourceTextures(
                                *item.model,*item.mat,white_);
                        }
                        if (materialMode) {
                            virtualDescriptor.hasPbr=true;
                            virtualDescriptor.pbrTextures=textures;
                            virtualDescriptor.pbrU2=ordinaryDescriptor.u2;
                            virtualDescriptor.graphTextureCount=
                                ordinaryDescriptor.graphTextureCount;
                            virtualDescriptor.graphTextures=
                                ordinaryDescriptor.graphTextures;
                        }
                    }
                    GpuMaterialResourceBinding snapshot;
                    snapshot.virtualTextureEnabled=materialMode;
                    if (materialMode) {
                        snapshot.virtualTexture=binding;
                        snapshot.alphaCoverage=virtualDescriptor.alphaCoverage;
                    }
                    snapshot.pbrEnabled=pbrMode;
                    if (pbrMode) {
                        snapshot.pbrTextures=ordinaryDescriptor.textures;
                        snapshot.pbrU2=ordinaryDescriptor.u2;
                        snapshot.graphTextureCount=ordinaryDescriptor.graphTextureCount;
                        snapshot.graphTextures=ordinaryDescriptor.graphTextures;
                    }
                    const auto ticket=gpuMaterialResources_.intern(snapshot);
                    if (!ticket.valid() ||
                        (materialMode && !virtualDescriptor.valid()) ||
                        (pbrMode && !ordinaryDescriptor.valid())) {
                        materialSnapshotValid=false;
                        break;
                    }
                    if (materialMode) commandMaterials.push_back(virtualDescriptor);
                    else ordinaryPbrMaterials.push_back(ordinaryDescriptor);
                    commandTickets.push_back(ticket);
                }
            }
            if (!materialSnapshotValid) {
                ++gpuIcbRejected_;
                first=end; // preserve all items for normal CPU fallback
                continue;
            }
            const auto output=gpuModelCommands_.output(
                gpuModelFrame_,gpuModelSubmission_);
            const auto vb=modelItems_[indices[first]].model->vb;
            const auto ib=modelItems_[indices[first]].model->ib;
            const uint32_t token=materialMode ?
                dev_->prepareGpuEncodedIndexedIcbWithVirtualMaterials(
                    output,vb,ib,gpuIcbSourceSlotsScratch_.data(),uint32_t(gpuIcbSourceSlotsScratch_.size()),
                    gpuIcbInstancesScratch_.data(),gpuIcbInstancesScratch_.size()*sizeof(float),
                    commandMaterials.data()) :
                pbrMode ?
                dev_->prepareGpuEncodedIndexedIcbWithPbrMaterials(
                    output,vb,ib,gpuIcbSourceSlotsScratch_.data(),uint32_t(gpuIcbSourceSlotsScratch_.size()),
                    gpuIcbInstancesScratch_.data(),gpuIcbInstancesScratch_.size()*sizeof(float),
                    ordinaryPbrMaterials.data()) :
                dev_->prepareGpuEncodedIndexedIcb(
                    output,vb,ib,gpuIcbSourceSlotsScratch_.data(),uint32_t(gpuIcbSourceSlotsScratch_.size()),
                    gpuIcbInstancesScratch_.data(),gpuIcbInstancesScratch_.size()*sizeof(float));
            if (token) {
                GpuEncodedBatch group;
                group.items.assign(indices.begin() + first, indices.begin() + end);
                group.token = token;
                group.macroReceiverOwnerMask=receiverOwnerMask;
                group.perCommandVt = materialMode;
                group.perCommandPbr = pbrMode;
                group.shaderGraph = pbrMode &&
                    modelItems_[indices[first]].mat->shaderGraph != nullptr;
                const auto& macroLeader=modelItems_[indices[first]];
                group.fusedMacro=macro::fusedMacroMaterialEnabled(*macroLeader.mat);
                if(pbrMode||group.fusedMacro)group.pbrPipelineSnapshot=*macroLeader.mat;
                if(group.fusedMacro){
                    group.macroNormalTexture=resolvedMaterialTexture(*macroLeader.model,*macroLeader.mat,&Material::normalTex);
                    group.macroHeightTexture=macro::residentHeightReliefTexture(*dev_,*macroLeader.model,*macroLeader.mat);
                    group.macroGeometryRevision=macroLeader.model->geometryRevision;
                    group.macroMaterialRevision=macroLeader.model->materialRevision;
                }
                if (materialMode) {
                    const auto& reference=vtBindings[indices[first]];
                    for (size_t j=first+1;j<end;++j)
                        if (!(reference == vtBindings[indices[j]])) {
                            group.mixedVtResources = true;
                            break;
                        }
                }
                if (pbrMode && commandTickets.size()>1) {
                    GpuMaterialResourceBinding firstSignature;
                    gpuMaterialResources_.resolve(commandTickets.front(),firstSignature);
                    for (size_t j=1;j<commandTickets.size();++j) {
                        GpuMaterialResourceBinding candidate;
                        if (!gpuMaterialResources_.resolve(commandTickets[j],candidate) ||
                            firstSignature.pbrTextures != candidate.pbrTextures ||
                            firstSignature.pbrU2 != candidate.pbrU2 ||
                            firstSignature.graphTextureCount != candidate.graphTextureCount ||
                            firstSignature.graphTextures != candidate.graphTextures) {
                            group.mixedPbrResources=true;
                            if (firstSignature.graphTextureCount != candidate.graphTextureCount ||
                                firstSignature.graphTextures != candidate.graphTextures)
                                group.mixedGraphSources=true;
                        }
                    }
                }
                group.perCommandTickets = std::move(commandTickets);
                group.usesVirtualTexture = vtEnabled[indices[first]] != 0;
                group.virtualTexture = vtBindings[indices[first]];
                const auto& firstModel = modelItems_[indices[first]];
                if(firstModel.mat->alpha==AlphaMode::Mask)
                    group.alphaCoverage=resolvedMaterialAlphaCoverage(*firstModel.model,*firstModel.mat);
                if (materialMode || pbrMode) {
                    // First ticket is retained for legacy introspection;
                    // execution validates every per-item resource snapshot.
                    group.materialResources = group.perCommandTickets.front();
                } else {
                    GpuMaterialResourceBinding snapshot;
                    snapshot.alphaCoverage = group.alphaCoverage;
                    snapshot.virtualTextureEnabled = group.usesVirtualTexture;
                    if (group.usesVirtualTexture)
                        snapshot.virtualTexture = group.virtualTexture;
                    group.materialResources = gpuMaterialResources_.intern(snapshot);
                }
                if (!group.materialResources.valid()) {
                    // ICB was encoded but will not be submitted. A full or
                    // invalid staging table must never weaken batch checks.
                    ++gpuIcbRejected_;
                } else {
                    ++gpuIcbPrepared_;
                    gpuEncodedBatches_.push_back(std::move(group));
                }
            } else ++gpuIcbRejected_;
            first = end;
        }
    }
    // A single command-encoder end creates the compute->render dependency
    // for all groups, instead of opening/closing one encoder per ICB batch.
    dev_->finishGpuEncodedIcbPreparation();
    if (autoBatch) {
        // Hysteresis: favour the CPU for sustained failed prepares and only
        // probe GPU encoding again after workload grows. Never disable
        // ordinary draw fallback or bypass material/geometry validation.
        if (gpuIcbPrepared_ && !gpuIcbRejected_) {
            gpuIcbAutoMisses_ = 0;
            if (gpuIcbAutoMinimum_ > 64)
                gpuIcbAutoMinimum_ = std::max(64u, gpuIcbAutoMinimum_ / 2u);
        } else if (gpuIcbCandidates_) {
            if (++gpuIcbAutoMisses_ >= 3) {
                gpuIcbAutoMinimum_ = std::min(256u, gpuIcbAutoMinimum_ * 2u);
                gpuIcbAutoMisses_ = 0;
            }
        }
    }
}

void Renderer3D::prepareStrataAuxiliaryGpuPackets(
        GpuIndexedPass pass,const mat4& projection,int width,int height) {
#if defined(AIVERSE_STRATA_STAGING_ENABLED)
    if(!dev_ || !dev_->gpuHealthy() ||
       dev_->info().backend!=gfx::Backend::Vulkan ||
       !dev_->supportsCompute() || !dev_->supportsMultiDrawIndirect() ||
       !dev_->frameSerial() || width<=0 || height<=0 ||
       (pass!=GpuIndexedPass::SpotShadow &&
        pass!=GpuIndexedPass::PlanarReflection))return;
    // This is called before renderSpotShadow()/beginReflection() starts a
    // graphics pass. Compute cannot be encoded during an active Vulkan
    // render pass; all dependent draw commands remain owned by Renderer3D.
    for(auto& item:modelItems_){
        auto& destination=pass==GpuIndexedPass::SpotShadow
            ? item.gpuSpotShadowIndexed:item.gpuReflectionIndexed;
        destination={};
        const auto& source=item.gpuIndexed;
        if(!source.valid() || source.spatialBatch || !source.metadata.valid() ||
           !source.selector ||
           (pass==GpuIndexedPass::SpotShadow &&
            (!source.allowSpotShadow || !item.castShadow)) ||
           (pass==GpuIndexedPass::PlanarReflection &&
            !source.allowReflection) ||
           !item.model || !item.prim || !item.mat ||
           item.model->vb!=source.vertex ||
           item.model->ib!=source.index ||
           item.model->geometryRevision!=source.geometryRevision ||
           item.model->materialRevision!=source.materialRevision ||
           source.sourceMesh!=0 ||
           item.model->meshes.size()!=1 ||
           source.sourcePrimitive>=item.model->meshes[0].primitives.size() ||
           item.prim!=&item.model->meshes[0].primitives[
               source.sourcePrimitive] ||
           source.expectedMaterial>=item.model->materials.size() ||
           item.mat!=&item.model->materials[source.expectedMaterial] ||
           !item.rigid || item.joints>=0 || item.morph>=0 ||
           item.baked || item.mat->shaderGraph ||
           item.mat->alpha!=AlphaMode::Opaque ||
           item.mat->transparent || item.gi!=0 ||
           item.materialRole || item.paletteMaterials ||
           !(item.flags&kDrawStatic) || transparentItem(item.flags) ||
           item.dissolve>0.f || item.tint.w<.99f ||
           std::memcmp(item.world.m,source.selectedWorld.m,
                       sizeof(source.selectedWorld.m))!=0)
            continue;
        const uint64_t originalFirstIndex=
            uint64_t(item.model->gpuFirstIndex)+source.sourceFirstIndex;
        if(originalFirstIndex>UINT32_MAX || !source.sourceIndexCount)
            continue;
        strata::GpuPassConfig config{};
        config.viewProjection=projection;
        config.width=width;
        config.height=height;
        config.clipDepthZeroToOne=dev_->info().clipDepthZeroToOne;
        config.frustumCull=true;
        config.errorThresholdPixels=source.errorThresholdPixels;
        config.maxOutputClusters=source.commandCapacity;
        if(source.lodHysteresisFraction>0.f){
            config.hysteresisFraction=source.lodHysteresisFraction;
            config.temporalNodeCount=source.temporalNodeCount;
            config.temporalRevision=source.temporalRevision;
            config.temporalPassId=pass==GpuIndexedPass::SpotShadow
                ? 3u : 4u; // separate spot and mirrored-camera masks
        }
        config.baseVertex=source.sourceBaseVertex;
        config.gpuFallbackEnabled=true;
        config.gpuFallbackFirstIndex=uint32_t(originalFirstIndex);
        config.gpuFallbackIndexCount=source.sourceIndexCount;
        config.gpuFallbackBaseVertex=source.sourceBaseVertex;
        const auto instance=strata::makeGpuSceneInstance(
            item.world,source.sourcePrimitive,source.instanceToken,true);
        strata::GpuSelectionSubmission selected{};
        if(!source.selector->dispatch(*dev_,source.metadata,{instance},
                                     config,dev_->frameSerial(),selected) ||
           !selected.gpuIndirectPrepared() ||
           selected.submittedInstances!=1 ||
           selected.capacity!=source.commandCapacity ||
           selected.frameSerial!=dev_->frameSerial())
            continue;
        destination=source;
        destination.commands=selected.indirect;
        destination.pass=pass;
        destination.viewProjection=projection;
        destination.viewWidth=width;
        destination.viewHeight=height;
        if(pass==GpuIndexedPass::SpotShadow)
            ++modelStats_.strataGpuSpotShadowPrepared;
        else ++modelStats_.strataGpuReflectionPrepared;
    }
#else
    (void)pass;(void)projection;(void)width;(void)height;
#endif
}

} // namespace aiverse::render
