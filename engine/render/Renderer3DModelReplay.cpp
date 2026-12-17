#include "Renderer3D.h"
#include "../gfx/metal/MetalIndirectSlots.h"
#include "ModelShaders.h"
#include "MacroSedimentSampling.h"
#include "MacroMicroOptics.h"
#include "MacroProjectedDetail.h"
#include "MacroModelReceiverShaders.h"
#include "MacroUploadedRelief.h"
#include "MacroTileModelShaders.h"
#include "MacroSurfaceRayBinding.h"
#include "MacroSurfaceRayPlanarModel.h"
#include "MacroSurfaceRayStrataProof.h"
#include "MacroSurfaceRayModelShaders.h"
#include "MacroTileReplay.h"
#include "ModelVirtualTextureSampling.h"
#include "ModelSamplingPolicy.h"
#include "GpuIcbPolicy.h"
#include "engine/gfx/GpuIcbReceiverOwners.h"
#include "engine/gfx/GpuIcbMacroContract.h"
#if defined(AIVERSE_STRATA_STAGING_ENABLED)
#include "StrataGpuCulling.h"
#include "StrataMetalIcbProbe.h"
#include "StrataPortableRender.h"
#endif
#include "StrataMetalIcbRoster.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <string>
#include <functional>
#include "Renderer3DModelDetails.h"

namespace aiverse::render {
using namespace model_detail;


bool Renderer3D::canBindMacroTileCustom(const macro::SelectedOpaqueCommand& command)const {
    return command.kind==macro::SelectedOpaqueKind::CustomOpaque&&
        macro::validSelectedOpaqueCommand(command)&&command.sourceSlot<customOpaque_.size()&&
        bool(customOpaque_[command.sourceSlot].selected)&&bool(customOpaque_[command.sourceSlot].bind);
}

#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
bool Renderer3D::bindMarkupOpaqueModel(const macro::SelectedOpaqueCommand& command,std::uint32_t token) {
    // Reuse the native-centre PBR metadata permutation at identity crop.
    // No rerun of game/view update or independent LOD/material selection.
    if(!dev_||!macroSelectedCommands_.complete()||command.macroMode>=2||
       command.surfaceRay||!canBindMacroTileModel(command))return false;
    macro::TileModelUniforms u;
    u.crop[0]=1.f;u.crop[1]=1.f;u.screen[2]=1.f;
    u.owner[0]=float(token&65535u);u.owner[1]=float(token>>16u);
    currentPipe_={};lastItem_=nullptr;
    uint8_t applied=0;
    const auto slot=command.sourceSlot;
    if(!drawModelBatch(&slot,1,1,false,false,false,&applied,&u,
        uint8_t(macro::TileModelPass::NativeCentre),command.macroMode)||applied!=command.macroMode){
        currentPipe_={};lastItem_=nullptr;return false;
    }
    const auto seed=ssrFrameSeed_;
    uploadFrameUniforms(false);ssrFrameSeed_=seed;bindShadowMap(0);
    currentPipe_={};lastItem_=nullptr;
    return dev_->gpuHealthy();
}
#endif

bool Renderer3D::canBindMacroTileModel(const macro::SelectedOpaqueCommand& command)const {
    if(!macro::validSelectedOpaqueCommand(command)||command.kind==macro::SelectedOpaqueKind::Mesh||
       command.kind==macro::SelectedOpaqueKind::CustomOpaque||
       (command.kind==macro::SelectedOpaqueKind::GpuIcb&&!command.icbSourceReplay)||command.instancePalette||
       command.sourceSlot>=modelItems_.size())return false;
    const auto& it=modelItems_[command.sourceSlot];
    // A replay must consume the exact graph source actually encoded by
    // the native opaque draw; a later baked choice is not interchangeable.
    if(command.surfaceRay&&(!dev_||!it.model||!it.mat||
       command.surfaceRay!=macro::residentSurfaceRayBinding(*dev_,*it.model,*it.mat)||
       command.surfaceRaySource->key!=command.surfaceRay->specialization))return false;
    if(command.surfaceRay){
        if(command.kind==macro::SelectedOpaqueKind::StrataIndirect){
            const auto& packet=it.gpuIndexed;
            if(!canSubmitStrataGpuPacket(it,packet,1)||command.gpuArguments!=packet.commands||
               command.gpuDrawCount!=packet.commandCapacity||command.gpuStride!=sizeof(gfx::DrawIndexedIndirectCommand)||
               macroStrataRayBound(it,packet)!=command.surfaceRayIndexBound)return false;
        }else if(command.kind==macro::SelectedOpaqueKind::GpuIcb){
            if(!dev_||gpuModelFrame_!=dev_->frameSerial()||command.sourceSlot>=gpuModelSlots_.size()||
               command.gpuArguments!=gpuModelCommands_.output(gpuModelFrame_,gpuModelSubmission_))return false;
            const uint32_t slot=gpuModelSlots_[command.sourceSlot];
            if(slot>=gpuModelRecords_.size()||command.gpuOffset!=size_t(slot)*sizeof(gfx::DrawIndexedIndirectCommand))return false;
            const auto& record=gpuModelRecords_[slot];
            if(!record.enabled||record.lodEnabled||record.command.indexCount!=command.surfaceRayIndexBound)return false;
            const auto group=std::find_if(gpuEncodedBatches_.begin(),gpuEncodedBatches_.end(),
                [&](const auto& g){return g.token==command.icbToken;});
            if(group==gpuEncodedBatches_.end()||command.instanceOrdinal>=group->items.size()||
               group->items[command.instanceOrdinal]!=command.sourceSlot||
               !macroIcbRayIndices(uint32_t(group-gpuEncodedBatches_.begin()),group->items))return false;
        }else if(command.cpu.indexCount!=it.indexCount||
                 command.cpu.firstIndex!=uint64_t(it.firstIndex)+it.model->gpuFirstIndex||
                 command.cpu.baseVertex!=int32_t(it.model->gpuBaseVertex))return false;
    }
    // Initial production binder is deliberately limited to exact built-in
    // rigid model PBR state. A missing ordinary blocker rejects the tile.
    return it.model&&it.mat&&it.prim&&it.rigid&&it.joints<0&&!it.baked&&it.morph<0&&
       !it.displacedVertexSource&&!it.vertexOverride.valid()&&!it.paletteMaterials&&
       !it.materialRole&&it.lodThreshold>=1.f&&!it.lodInvert&&!it.gi&&
       !it.mat->shaderGraph&&!subsurfaceShaderActive(*it.mat)&&!it.mat->transparent&&it.tint.w>=.99f&&
       !alphaBlended(it.mat->alpha)&&!transparentItem(it.flags)&&!(it.flags&kDrawActorReveal)&&
       command.vertex==it.model->vb&&command.index==it.model->ib;
}

bool Renderer3D::bindMacroTileModel(const macro::TileReplayContext& ctx,
        const macro::SelectedOpaqueCommand& command) {
    if(!dev_||!macroTileActiveViewEpoch_||ctx.key.viewEpoch!=macroTileActiveViewEpoch_||
       ctx.key.fence!=dev_->gpuSubmissionFence()||!ctx.key.valid()||
       ctx.key.viewportWidth!=uint32_t(sceneW_)||ctx.key.viewportHeight!=uint32_t(sceneH_)||
       !macroSelectedCommands_.complete()||!hdrFrame_||!dev_->gpuHealthy()||
       !macro::validSelectedOpaqueCommand(command))return false;
    if(command.kind==macro::SelectedOpaqueKind::CustomOpaque) {
        if(!canBindMacroTileCustom(command))return false;
        const auto& item=customOpaque_[command.sourceSlot];
        currentPipe_={};lastItem_=nullptr;
        const bool ok=item.bind(*dev_,ctx,command);
        currentPipe_={};lastItem_=nullptr;
        return ok&&dev_->gpuHealthy();
    }
    if(!canBindMacroTileModel(command))return false;
    const auto& it=modelItems_[command.sourceSlot];
    const bool native=ctx.phase==macro::TileReplayPhase::NativeCentre;
    const bool base=ctx.phase==macro::TileReplayPhase::Base;
    if(!native&&!base&&ctx.phase!=macro::TileReplayPhase::Candidate)return false;
    if(ctx.key.samplesPerAxis!=2&&ctx.key.samplesPerAxis!=4)return false;
    const uint32_t rate=native?1u:ctx.key.samplesPerAxis;
    macro::ScreenGrid grid;
    macro::ScreenTile tile;
    macro::ScreenTileRasterView raster;
    if(!macro::makeTileScreenGrid(ctx.key.viewportWidth,ctx.key.viewportHeight,rate,clipDepthZeroToOne(),grid)||
       !macro::makeScreenTile(grid.width,grid.height,ctx.key.tileId,rate,tile)||
       !macro::makeScreenTileRasterView(grid,tile,raster)||
       ctx.raster.tile.id!=tile.id||ctx.raster.tile.samplesPerAxis!=rate||
       ctx.raster.tile.x!=tile.x||ctx.raster.tile.y!=tile.y||
       ctx.raster.rasterWidth!=raster.rasterWidth||ctx.raster.rasterHeight!=raster.rasterHeight)return false;
    const auto backend=dev_->info().backend;
    if(backend!=gfx::Backend::Metal&&backend!=gfx::Backend::Vulkan)return false;
    macro::TileModelUniforms u;
    u.crop[0]=raster.scaleBias.x;u.crop[1]=raster.scaleBias.y;
    u.crop[2]=raster.scaleBias.z;u.crop[3]=raster.scaleBias.w;
    u.screen[0]=float(tile.x);
    u.screen[1]=float(backend==gfx::Backend::Metal?tile.y:grid.height-tile.y-tile.height);
    u.screen[2]=1.f/float(rate);
    u.owner[0]=float(command.owner&65535u);u.owner[1]=float(command.owner>>16u);
    u.owner[2]=command.macroMode>=2?1.f:0.f;
    const auto pass=native?macro::TileModelPass::NativeCentre:
        base?macro::TileModelPass::Base:macro::TileModelPass::Candidate;
    const int mode=base&&command.macroMode>=2?
        (macro::appearanceEnabled(it.mat->macro)?1:0):command.macroMode;
    // The existing binder uses the original full-view U1, including
    // projection, camera, lights, material textures and shadow map.
    // The crop is a separate U7, applied only at the vertex output.
    currentPipe_={};lastItem_=nullptr;
    uint8_t applied=0;
    const uint32_t slot=command.sourceSlot;
    const std::shared_ptr<const macro::SurfaceRayShaderSource> source=base?
        std::shared_ptr<const macro::SurfaceRayShaderSource>{}:command.surfaceRaySource;
    const uint32_t indices=command.surfaceRayIndexBound?command.surfaceRayIndexBound:command.cpu.indexCount;
    if(source&&!macroSurfaceRayBudget_.charge(raster.rasterWidth,raster.rasterHeight,indices))return false;
    if(!drawModelBatch(&slot,1,1,false,false,false,&applied,&u,uint8_t(pass),mode,nullptr,source)||
       applied!=mode){currentPipe_={};lastItem_=nullptr;return false;}
    if(source)++macroSurfaceRayBudget_.stats.replayBinds;
    const auto seed=ssrFrameSeed_;
    uploadFrameUniforms(false);ssrFrameSeed_=seed;
    bindShadowMap(0);
    currentPipe_={};lastItem_=nullptr;
    return dev_->gpuHealthy();
}

uint32_t Renderer3D::macroStrataRayBound(const ModelItem& item,const GpuIndexedSelectionPacket& packet)const{
#if defined(AIVERSE_STRATA_STAGING_ENABLED)
    if(!dev_||!item.model||!packet.selector||!packet.metadata.valid()||!packet.valid())return 0;
    const uint64_t first=uint64_t(item.model->gpuFirstIndex)+packet.sourceFirstIndex;
    if(first>UINT32_MAX)return 0;
    return packet.selector->boundedRasterIndices(*dev_,packet.commands,packet.metadata,
        packet.commandCapacity,packet.sourcePrimitive,packet.instanceToken,uint32_t(first),
        packet.sourceIndexCount,packet.sourceBaseVertex);
#else
    (void)item;(void)packet;return 0;
#endif
}

// Separate opt-in for existing homogeneous GPU-authored ICB. Do not
// silently move other material/LOD/graph routes into the fused permutation.
bool Renderer3D::macroGpuIcbMaterialEligible(const ModelItem& it) const {
    const char* flag=std::getenv("AIVERSE_MACRO_GPU_ICB");
    if(!flag||std::strcmp(flag,"1")!=0||!dev_||
       dev_->info().backend!=gfx::Backend::Metal||!dev_->supportsGpuEncodedIcb()||
       dynamicGiAtlas_.valid()||modelEnvironment_.valid()||
       reflectionProbesBound()||!it.model||!it.mat||!it.prim||!it.rigid||
       it.model->geometry||it.geometry.occlusion||it.gpuIndexed.valid()||it.gpuLodAvailable||
       it.nodeIndex>=it.model->nodes.size()||it.model->nodes[it.nodeIndex].mesh!=int(it.meshIndex)||
       it.joints>=0||it.morph>=0||it.baked||it.gi||it.vertexOverride.valid()||
       it.displacedVertexSource||it.materialRole||it.shadowRole||it.paletteMaterials||
       it.lodThreshold<1.f||it.lodInvert||it.tint.w<.99f||it.dissolve>0.f||
       (it.flags&(kDrawTransparent|kDrawFadeDepth|kDrawActorReveal))||
       it.mat->shaderGraph||it.mat->alpha!=AlphaMode::Opaque||it.mat->transparent||
       it.mat->shading!=ShadingModel::Pbr||subsurfaceShaderActive(*it.mat)||
       matQuality_==MaterialQuality::Low||it.mat->normalTex<0||
       !resolvedMaterialTexture(*it.model,*it.mat,&Material::normalTex).valid()||
       !macro::fusedMacroMaterialEnabled(*it.mat))return false;
    ModelVirtualTextureBinding vt;
    if(resolveModelVirtualTexture(*it.model,*it.mat,vt))return false;
    return macro::appearanceEnabled(it.mat->macro)||macro::analyticSurfaceEnabled(it.mat->macro)||
        (dev_->maxFragmentTextureSlots()>=macro::heightReliefTextureSlots&&
         macro::residentHeightReliefTexture(*dev_,*it.model,*it.mat).valid());
}

// Conservative subset of the existing GPU ICB submission contract.
// The original group, token, resource snapshot and source records agree;
// native receiver admission also requires the bounded exact owner mask.
bool Renderer3D::canSubmitHomogeneousGpuIcbGroup(uint32_t ordinal,
        std::span<const uint32_t> members,bool requireReceiverOwners)const{
    if(!dev_||dev_->info().backend!=gfx::Backend::Metal||!dev_->gpuHealthy()||
       !dev_->supportsGpuEncodedIcb()||!gpuModelCommandsReady_||
       gpuModelFrame_!=dev_->frameSerial()||ordinal>=gpuEncodedBatches_.size()||
       members.size()<2||members.size()>instanceLimit_||
       (requireReceiverOwners&&members.size()>macro::maxTemporalReceiverSources))return false;
    const auto& group=gpuEncodedBatches_[ordinal];
    if(!group.token||(requireReceiverOwners&&!group.macroReceiverOwnerMask)||
       group.items.size()!=members.size()||
       !std::equal(group.items.begin(),group.items.end(),members.begin())||
       group.perCommandPbr||group.perCommandVt||group.usesVirtualTexture||
       group.shaderGraph||group.alphaCoverage.valid()||
       !group.materialResources.valid()||members.front()>=modelItems_.size())return false;
    const auto& first=modelItems_[members.front()];
    if(!first.model||!first.mat)return false;
    uint32_t mask=0;
    const auto arguments=gpuModelCommands_.output(gpuModelFrame_,gpuModelSubmission_);
    if(group.fusedMacro&&(first.model->geometryRevision!=group.macroGeometryRevision||
       first.model->materialRevision!=group.macroMaterialRevision))return false;
    for(uint32_t slot:members){
        if(slot>=modelItems_.size()||slot>=gpuModelSlots_.size())return false;
        if(requireReceiverOwners){
            if(slot>=macro::maxTemporalReceiverSources)return false;
            const uint32_t bit=uint32_t(1)<<slot;
            if(mask&bit)return false;mask|=bit;
        }
        const auto& item=modelItems_[slot];
        if(!item.model||!item.mat||item.model!=first.model||item.flags!=first.flags||
           !item.inView||!item.rigid||item.gpuIndexed.valid()||item.gpuLodAvailable||
           item.mat->alpha!=AlphaMode::Opaque||item.mat->transparent||item.mat->shaderGraph||
           macro::fusedMacroMaterialEnabled(*item.mat)!=group.fusedMacro||item.vertexOverride.valid()||
           item.displacedVertexSource||item.materialRole||item.shadowRole||item.paletteMaterials||
           !equivalentGpuMaterial(*first.model,*first.mat,*item.model,*item.mat))return false;
        if(group.fusedMacro&&(!macroGpuIcbMaterialEligible(item)||
           !equivalentGpuMaterial(*first.model,group.pbrPipelineSnapshot,*item.model,*item.mat)||
           resolvedMaterialTexture(*item.model,*item.mat,&Material::normalTex)!=group.macroNormalTexture||
           macro::residentHeightReliefTexture(*dev_,*item.model,*item.mat)!=group.macroHeightTexture))return false;
        ModelVirtualTextureBinding liveVt;
        if(resolveModelVirtualTexture(*item.model,*item.mat,liveVt))return false;
        GpuMaterialResourceBinding live{};
        if(!gpuMaterialResources_.matches(group.materialResources,live))return false;
        const uint32_t source=gpuModelSlots_[slot];
        if(source>=gpuModelRecords_.size())return false;
        const auto& record=gpuModelRecords_[source];
        if(!record.enabled||record.lodEnabled||
           std::memcmp(record.world,item.world.m,sizeof(record.world))!=0||
           record.command.indexCount!=item.indexCount||
           record.command.firstIndex!=item.firstIndex+item.model->gpuFirstIndex||
           record.command.baseVertex!=int32_t(item.model->gpuBaseVertex))return false;
        gfx::BufferInfo vb{},ib{},args{};
        const uint64_t byteOffset=uint64_t(source)*sizeof(gfx::DrawIndexedIndirectCommand);
        if(!dev_->bufferInfo(item.model->vb,vb)||!dev_->bufferInfo(item.model->ib,ib)||
           !dev_->bufferInfo(arguments,args)||byteOffset>args.logicalBytes||
           sizeof(gfx::DrawIndexedIndirectCommand)>args.logicalBytes-byteOffset||
           !macro::validIcbSourceCommand(record.command,ib.logicalBytes,vb.logicalBytes,sizeof(ModelVertex)))return false;
    }
    return !requireReceiverOwners||mask==group.macroReceiverOwnerMask;
}

// The pre-existing homogeneous GPU ICB contract proves fixed source
// commands and no LOD alternative. The optional graph route must also
// match the frozen leader source and bound every potentially visible member.
uint64_t Renderer3D::macroIcbRayIndices(uint32_t ordinal,std::span<const uint32_t> members)const{
    if(ordinal>=gpuEncodedBatches_.size()||members.size()>macro::maxSurfaceRayRasterDraws)return 0;
    const auto& group=gpuEncodedBatches_[ordinal];
    // Avoid re-running the homogeneous GPU contract for ordinary groups.
    if(!group.fusedMacro||!group.pbrPipelineSnapshot.macroSurfaceRay||
       !canSubmitHomogeneousGpuIcbGroup(ordinal,members,false))return 0;
    const auto& leader=modelItems_[members.front()];
    const auto first=macro::residentSurfaceRayBinding(*dev_,*leader.model,*leader.mat);
    if(!first||first!=group.pbrPipelineSnapshot.macroSurfaceRay)return 0;
    uint64_t total=0;
    for(uint32_t member:members){
        const auto& item=modelItems_[member];
        const auto binding=macro::residentSurfaceRayBinding(*dev_,*item.model,*item.mat);
        const auto& record=gpuModelRecords_[gpuModelSlots_[member]];
        if(!binding||binding->specialization!=first->specialization||
           !record.command.indexCount||record.command.indexCount%3u)return 0;
        total+=record.command.indexCount;
    }
    return total;
}

bool Renderer3D::macroPortableReceiverCandidate(const ModelItem& it) const {
    if(!dev_||!macro::surfaceRayStrataTemporalOptIn()||!it.model||!it.mat||!it.prim||
       !it.model->hasPortableImageAlias()||!it.macroReceiverPersistentId||it.motionPersistentId||
       it.gpuIndexed.valid()||it.gpuLodAvailable||!it.rigid||
       it.firstIndex!=it.prim->firstIndex||it.indexCount!=it.prim->indexCount||
       uint64_t(it.firstIndex)+it.model->gpuFirstIndex>UINT32_MAX||it.model->gpuBaseVertex>INT32_MAX)return false;
    const auto& catalog=it.model->macroSurfaceRayStrataAliasCatalog;
    return catalog&&catalog->liveDraw(*dev_,*it.model,*it.mat,it.meshIndex,it.primitiveIndex,
        it.firstIndex,it.indexCount,it.model->vb,it.model->ib,it.firstIndex+it.model->gpuFirstIndex,
        int32_t(it.model->gpuBaseVertex));
}

bool Renderer3D::makeMacroTemporalReceiverSource(const macro::SelectedOpaqueCommand& cmd,
        macro::TemporalReceiverSource& source,bool allowFrameLocal) const {
    const bool strata=cmd.kind==macro::SelectedOpaqueKind::StrataIndirect;
    const bool icb=cmd.kind==macro::SelectedOpaqueKind::GpuIcb;
    if(!macro::validSelectedOpaqueCommand(cmd)||cmd.kind==macro::SelectedOpaqueKind::Mesh||
       (cmd.gpuSelected()&&((!strata&&!icb)||!allowFrameLocal))||
       cmd.instancePalette||!canBindMacroTileModel(cmd))return false;
    const auto& it=modelItems_[cmd.sourceSlot];
    const bool portable=it.model->hasPortableImageAlias();
    const bool portableReplay=portable&&!allowFrameLocal&&!cmd.gpuSelected()&&
        macroPortableReceiverCandidate(it)&&cmd.cpu.indexCount==it.indexCount&&
        cmd.cpu.firstIndex==uint64_t(it.firstIndex)+it.model->gpuFirstIndex&&
        cmd.cpu.baseVertex==int32_t(it.model->gpuBaseVertex);
    if(portable){
        const auto proof=it.model->portableImageAliasProof.lock();
        const auto* original=proof?proof->source(dev_):nullptr;
        if((!allowFrameLocal&&!portableReplay)||!original||it.model->geometryRevision!=original->geometryRevision||
           it.model->materialRevision!=original->materialRevision||it.model->vb!=original->vb)return false;
    }
    // Only the actual certified CPU selected draw may get persistent
    // graph identity. Uncertified neighbours are exact current-only
    // occluders; MRT/ICB/GPU-selected and other aliases keep old policy.
    std::shared_ptr<const macro::SurfaceRayTrianglePatch> portablePatch;
    if(portableReplay&&cmd.surfaceRay&&macroSurfaceRayTemporal_&&macroSurfaceRayHistory_&&!cam_.obliqueClip)
        portablePatch=macro::selectedSurfaceRayStrataPatch(*dev_,*it.model,*it.mat,
            it.meshIndex,it.primitiveIndex,it.firstIndex,it.indexCount,cmd.vertex,cmd.index,
            cmd.cpu.firstIndex,cmd.cpu.baseVertex);
    const bool pairedPortable=bool(portablePatch);
    const bool frameLocal=strata||icb||(portable?!pairedPortable:!it.motionPersistentId);
    if(!it.inView||(frameLocal&&!allowFrameLocal&&!portableReplay)||it.motionNodeIndex<0||it.outline.w!=0.f||
       it.dissolve>0.f||it.mat->alpha!=AlphaMode::Opaque||
       !macro::rigidTemporalTransform(it.world))return false;
    if(strata){
        const auto& packet=it.gpuIndexed;
        if(!canSubmitStrataGpuPacket(it,packet,1)||!packet.metadata.valid()||!packet.selector||
           !packet.instanceToken||cmd.gpuArguments!=packet.commands||cmd.gpuOffset||
           cmd.gpuDrawCount!=packet.commandCapacity||
           cmd.gpuStride!=sizeof(gfx::DrawIndexedIndirectCommand))return false;
    }
    // Alias addresses, selected ordinals and physical index offsets may
    // change with neighbouring LODs. Pin the exact immutable node patch
    // in the proof; its namespace cannot be recycled while history lives.
    if(pairedPortable)source.key={it.macroReceiverPersistentId,
        uint64_t(reinterpret_cast<uintptr_t>(portablePatch.get())),uint32_t(it.motionNodeIndex),
        portablePatch->mesh,portablePatch->primitive,portablePatch->firstIndex,portablePatch->indexCount,false,true};
    else source.key={frameLocal?uint64_t(cmd.owner):it.motionPersistentId,
        uint64_t(reinterpret_cast<uintptr_t>(it.model)),uint32_t(it.motionNodeIndex),
        it.meshIndex,it.primitiveIndex,it.firstIndex,it.indexCount,frameLocal};
    source.owner=cmd.owner;source.mode=cmd.macroMode;source.world=it.world;
    source.graphCurrentOnly=bool(cmd.surfaceRay);
    source.historyEligible=!frameLocal&&!source.graphCurrentOnly;
    const float2 graphJitterUv{cam_.jitter.x*.5f,cam_.jitter.y*.5f};
    const char* graphPointFlag=std::getenv("AIVERSE_MACRO_SURFACE_RAY_POINT_HISTORY");
    const char* graphJitterFlag=std::getenv("AIVERSE_MACRO_SURFACE_RAY_JITTER_HISTORY");
    const bool nativeGraphJitter=graphPointFlag&&std::strcmp(graphPointFlag,"1")==0&&
        graphJitterFlag&&std::strcmp(graphJitterFlag,"1")==0&&
        macro::validSurfaceRayNativeJitter(graphJitterUv,macroSurfaceRayWidth_,macroSurfaceRayHeight_);
    if(source.graphCurrentOnly&&macroSurfaceRayTemporal_&&macroSurfaceRayHistory_&&!frameLocal&&
       !cmd.gpuSelected()&&!cam_.obliqueClip&&
       ((cam_.jitter.x==0.f&&cam_.jitter.y==0.f)||nativeGraphJitter)){
        // Pin the ACTUAL checked immutable program and chart generation;
        // no history may infer graph identity from a baked-material hash.
        macro::SurfaceRayHistoryProof proof;
        proof.generation=cmd.surfaceRay;proof.projection=viewProj_;
        proof.featureMetres=cmd.surfaceRay->program.minFeature();
        proof.nativeJitterGrid=nativeGraphJitter;proof.jitterUv=graphJitterUv;
        const auto cameraView=cam_.view();
        proof.ray=cam_.ortho?normalize(float3{cameraView.at(2,0),cameraView.at(2,1),cameraView.at(2,2)}):camPos_;
        proof.vertex=cmd.vertex;proof.index=cmd.index;
        proof.geometryRevision=it.model->geometryRevision;proof.materialRevision=it.model->materialRevision;
        proof.firstIndex=cmd.cpu.firstIndex;proof.indexCount=cmd.cpu.indexCount;proof.baseVertex=cmd.cpu.baseVertex;
        proof.width=macroSurfaceRayWidth_;proof.height=macroSurfaceRayHeight_;
        proof.orthographic=cam_.ortho;proof.zeroToOne=clipDepthZeroToOne();
        if(pairedPortable){
            proof.strataPairedOnly=true;proof.trianglePatch=portablePatch;
            proof.planarProgram=std::shared_ptr<const macro::SurfaceRayProgram>(cmd.surfaceRay,&cmd.surfaceRay->program);
        }
        if(macro::validSurfaceRayHistoryProof(proof)){
            if(!portable){
                proof.planarChart=macro::selectedSurfaceRayPlanarChart(*it.model,*it.mat,
                    it.meshIndex,it.primitiveIndex,it.firstIndex,it.indexCount,cmd.vertex,cmd.index,
                    cmd.cpu.firstIndex,cmd.cpu.baseVertex);
                if(!proof.planarChart)proof.trianglePatch=macro::selectedSurfaceRayTrianglePatch(*it.model,*it.mat,
                    it.meshIndex,it.primitiveIndex,it.firstIndex,it.indexCount,cmd.vertex,cmd.index,
                    cmd.cpu.firstIndex,cmd.cpu.baseVertex);
                if(proof.planarChart||proof.trianglePatch)proof.planarProgram=std::shared_ptr<const macro::SurfaceRayProgram>(
                    cmd.surfaceRay,&cmd.surfaceRay->program);
            }
            source.graphHistory=std::move(proof);
        }
    }
    // A phase or proof failure cannot publish a persistent cluster key.
    // Keep an exact native current-only blocker instead.
    if(pairedPortable&&!source.graphHistory.strataPairedOnly){
        source.key={uint64_t(cmd.owner),uint64_t(reinterpret_cast<uintptr_t>(it.model)),
            uint32_t(it.motionNodeIndex),it.meshIndex,it.primitiveIndex,it.firstIndex,it.indexCount,true};
        source.historyEligible=false;
    }
    macro::TemporalMemberHash revision;
    if(source.graphCurrentOnly)revision.add(0x5355524647524159ull);
    revision.add(it.model->geometryRevision);revision.add(it.model->materialRevision);
    revision.add(cmd.vertex.id);
    if(source.graphHistory.strataPairedOnly){
        revision.add(0x5354524154415041ull);revision.add(source.key.firstIndex);
        revision.add(source.key.indexCount);revision.add(uint64_t(int64_t(cmd.cpu.baseVertex)));
    }else{
        revision.add(cmd.index.id);
    }
    if(strata){
        const auto& packet=it.gpuIndexed;
        revision.add(packet.metadata.id);revision.add(packet.sourceFirstIndex);
        revision.add(packet.sourceIndexCount);revision.add(uint64_t(int64_t(packet.sourceBaseVertex)));
    }else if(icb){
        // Diagnostic identity only; no mapping of GPU ICB across frames.
        revision.add(cmd.gpuArguments.id);revision.add(cmd.gpuOffset);
        revision.add(cmd.icbToken);revision.add(cmd.instanceOrdinal);
    }else if(!source.graphHistory.strataPairedOnly){
        revision.add(cmd.cpu.firstIndex);revision.add(cmd.cpu.indexCount);
        revision.add(uint64_t(int64_t(cmd.cpu.baseVertex)));
    }
    revision.add(gpuMaterialStateHash(*it.model,*it.mat));
    revision.add(it.flags);revision.add(it.flashColor);
    for(float value:{it.tint.x,it.tint.y,it.tint.z,it.tint.w,it.team.x,it.team.y,it.team.z,
                     it.flash,it.teamGlow,it.anim.x,it.anim.y,it.anim.z,it.anim.w})
        revision.addFloat(value);
    if(!revision.valid)return false;
    source.revision=revision.value;return true;
}

// Replace the original GPU ICB prefix and sorted direct/instanced/MDI/
// STRATA sequence. Every group retains its actual route and member order.
// GPU packets and ICB tokens are borrowed, never rebuilt or expanded.
// On a partial encode failure,
// discard the complete scene colour/depth transaction and let the existing
// renderer draw its ordinary pass. No partial source inventory is committed.
bool Renderer3D::renderMacroReceiverMrt(const gfx::PassDesc& mainPass,int w,int h,
        std::span<const uint32_t> sorted,std::span<const MacroReceiverBatch> batches) {
    if(!dev_||!post_||!dev_->gpuHealthy()||!macroSelectedCommands_.active()||
       macroSelectedCommands_.blockers()||!macroSelectedCommands_.commands().empty()||
       !macro::temporalReceiverBudget(w,h,sorted.size())||sorted.size()!=modelItems_.size()||
       batches.empty()||batches.size()>sorted.size()||
       dynamicGiAtlas_.valid()||modelEnvironment_.valid()||reflectionProbesBound()||
       rtReflectionsFrame_||surfaceGBufferPass_||!mainPass.clearColorEnabled||
       !mainPass.clearDepthEnabled||mainPass.clearDepth!=1.f)return false;
    gfx::TextureInfo colour{};
    if(!dev_->textureInfo(mainPass.colorTarget,colour)||colour.format!=gfx::PixelFormat::RGBA16F||
       colour.width!=w||colour.height!=h)return false;
    const auto savedError=modelError_;
    struct RestoreError {std::string& error;const std::string& saved;
        ~RestoreError(){error=saved;}} restoreError{modelError_,savedError};
    std::vector<macro::SelectedOpaqueCommand> commands;commands.reserve(sorted.size());
    std::vector<macro::TemporalReceiverSource> sources;sources.reserve(sorted.size());
    std::array<bool,macro::maxTemporalReceiverSources> seen{};
    // Validate the full inventory and rigid base ranges before examining
    // batch leaders. No native encoder has been touched yet.
    for(uint32_t slot:sorted){
        if(slot>=modelItems_.size()||seen[slot])return false;
        seen[slot]=true;const auto& it=modelItems_[slot];
        if(!it.model||!it.mat||!it.prim||!it.rigid||it.model->geometry||
           it.nodeIndex>=it.model->nodes.size()||it.model->nodes[it.nodeIndex].mesh!=int(it.meshIndex)||
           it.gpuLodAvailable||it.shadowRole||it.materialRole||
           it.joints>=0||it.baked||it.morph>=0||it.vertexOverride.valid()||
           it.displacedVertexSource||it.paletteMaterials||it.gi||
           it.lodThreshold<1.f||it.lodInvert||it.dissolve>0.f||it.mat->shaderGraph||
           it.mat->alpha!=AlphaMode::Opaque||it.mat->transparent||it.tint.w<.99f||
           transparentItem(it.flags)||(it.flags&kDrawActorReveal))return false;
    }
    // Each prepared batch owns its exact CPU command list until all encoding
    // completes; the list is local to this bounded view, never a new GPU owner.
    struct PreparedBatch {
        std::vector<gfx::DrawIndexedIndirectCommand> mdiCommands;
        uint64_t triangles=0;
        bool existingIndirectBuffer=false;
    };
    std::vector<PreparedBatch> prepared;prepared.reserve(batches.size());
    const bool allowFrameLocal=std::any_of(batches.begin(),batches.end(),
        [](const MacroReceiverBatch& batch){return batch.gpuStrata||batch.gpuIcbGroup!=UINT32_MAX;})||
        std::any_of(sorted.begin(),sorted.end(),[&](uint32_t slot){
            return modelItems_[slot].model->hasPortableImageAlias();
        });
    bool analytical=false,autoMacroInventory=false,hasMdi=false,hasStrata=false,hasIcb=false;
    size_t offset=0;
    for(const auto& batch:batches){
        const uint32_t count=batch.count;const bool cpuMdi=batch.cpuMdi,gpuStrata=batch.gpuStrata;
        const bool gpuIcb=batch.gpuIcbGroup!=UINT32_MAX;
        if(!count||count>sorted.size()-offset||
           (count>1&&((!cpuMdi&&!modelInstancingEnabled_)||count>instanceLimit_))||
           (cpuMdi&&(count<2||!modelMultiDrawEnabled_||!dev_->supportsMultiDrawIndirect()))||
           (gpuStrata&&(cpuMdi||gpuIcb||count!=1))||(gpuIcb&&cpuMdi))return false;
        if(gpuIcb){
            if(!canSubmitHomogeneousGpuIcbGroup(batch.gpuIcbGroup,sorted.subspan(offset,count),true))return false;
            hasIcb=true;
        }else if(gpuModelCommandsReady_){
            for(uint32_t n=0;n<count;++n){
                const auto slot=sorted[offset+n];
                if(slot<gpuModelSlots_.size()&&gpuModelSlots_[slot]!=UINT32_MAX)return false;
            }
        }
        // Never silently absorb a valid GPU packet into a CPU batch. The
        // old ordinary route is the only authority for ambiguous selection.
        for(uint32_t n=0;n<count;++n)
            if(modelItems_[sorted[offset+n]].gpuIndexed.valid()!=gpuStrata)return false;
        if(gpuStrata){
            const auto& it=modelItems_[sorted[offset]];
            if(!canSubmitStrataGpuPacket(it,it.gpuIndexed,1))return false;
            hasStrata=true;
        }
        auto& plan=prepared.emplace_back();
        size_t mdiRun=0;
        if(cpuMdi){
            hasMdi=true;
            plan.triangles=packModelIndirectCommands(sorted.data()+offset,count,plan.mdiCommands);
            if(plan.mdiCommands.empty())return false;
            uint32_t next=0;
            for(const auto& c:plan.mdiCommands){
                if(c.firstInstance!=next||!c.instanceCount||!c.indexCount||
                   c.firstInstance>count||c.instanceCount>count-c.firstInstance)return false;
                for(uint32_t n=0;n<c.instanceCount;++n){
                    const auto& it=modelItems_[sorted[offset+c.firstInstance+n]];
                    if(it.indexCount!=c.indexCount||it.firstIndex+it.model->gpuFirstIndex!=c.firstIndex||
                       int32_t(it.model->gpuBaseVertex)!=c.baseVertex)return false;
                    if(dev_->info().backend==gfx::Backend::Vulkan&&it.model->gpuBaseVertex&&
                       (!vulkanPooledMdiAddressingEnabled()||!it.model->geometryPoolPage||
                        !(it.flags&kDrawStatic)))return false;
                }
                next+=c.instanceCount;
            }
            if(next!=count)return false;
        }
        const auto& first=modelItems_[sorted[offset]];
        // The ordinary material-equivalent grouping was already chosen by
        // renderModels. Require exact shared geometry and addressing as an
        // additional certificate; never split, merge or reorder its batch.
        for(uint32_t n=1;n<count;++n){
            const auto& it=modelItems_[sorted[offset+n]];
            if(it.model!=first.model||it.flags!=first.flags||
               !equivalentGpuMaterial(*first.model,*first.mat,*it.model,*it.mat)||
               (!cpuMdi&&!gpuIcb&&(it.prim!=first.prim||it.firstIndex!=first.firstIndex||
                 it.indexCount!=first.indexCount)))return false;
        }
        // EXACT ordinary admission: one screen mask for the original
        // batch, never for a cropped tile or only its first instance.
        const auto* members=sorted.data()+offset;
        const auto screenDetail=macroBatchScreenDetail(members,count,1);
        const bool analyticBatch=macroBatchAnalyticEligible(members,count,1);
        uint8_t mode=0;
        auto ordinary=modelPipeline(first,1,count>1,gpuIcb,false,true,&mode,analyticBatch,0,-1,screenDetail);
        if(!ordinary.valid()||(gpuIcb&&!macro::gpuIcbScreenModeAllowed(
            gpuEncodedBatches_[batch.gpuIcbGroup].fusedMacro,macroAutoDetail_,screenDetail,mode)))return false;
        // Exact resident height handle must agree for every member, not
        // merely its material hash. Other permutations need no extra image.
        if(mode>=3){
            const auto height=macro::residentHeightReliefTexture(*dev_,*first.model,*first.mat);
            if(!height.valid())return false;
            for(uint32_t n=1;n<count;++n){
                const auto& it=modelItems_[sorted[offset+n]];
                if(macro::residentHeightReliefTexture(*dev_,*it.model,*it.mat)!=height)return false;
            }
        }
        uint8_t applied=0;
        const auto mrt=modelPipeline(first,1,count>1,gpuIcb,false,true,&applied,analyticBatch,
            uint8_t(macro::TileModelPass::NativeReceiver),mode);
        if(!mrt.valid()||applied!=mode)return false;
        const bool canonical=dev_->info().backend==gfx::Backend::Vulkan&&
            vulkanPooledMdiAddressingEnabled()&&first.model->geometryPoolPage&&(first.flags&kDrawStatic);
        for(uint32_t n=0;n<count;++n){
            const uint32_t slot=sorted[offset+n];
            macro::SelectedOpaqueCommand cmd;
            cmd.kind=gpuIcb?macro::SelectedOpaqueKind::GpuIcb:
                gpuStrata?macro::SelectedOpaqueKind::StrataIndirect:
                cpuMdi?macro::SelectedOpaqueKind::CpuMdi:
                canonical?macro::SelectedOpaqueKind::ModelCanonical:macro::SelectedOpaqueKind::ModelDirect;
            cmd.sourceSlot=slot;cmd.owner=macro::selectedOpaqueOwner(false,slot);
            cmd.pipeline=ordinary;cmd.vertex=first.model->vb;cmd.index=first.model->ib;
            cmd.macroMode=mode;
            if(gpuIcb){
                const auto& encodedGroup=gpuEncodedBatches_[batch.gpuIcbGroup];
                cmd.icbToken=encodedGroup.token;cmd.instanceOrdinal=n;
                const uint32_t source=gpuModelSlots_[slot];
                // Attach exact original per-source GPU argument for
                // provenance only; native submission executes the token.
                if(!macro::attachIcbSourceReplay(*dev_,cmd,
                    gpuModelCommands_.output(gpuModelFrame_,gpuModelSubmission_),source,
                    std::span<const gfx::DrawIndexedIndirectCommand>(&gpuModelRecords_[source].command,1),
                    sizeof(ModelVertex),encodedGroup.fusedMacro))return false;
            }else if(gpuStrata){
                const auto& packet=first.gpuIndexed;
                cmd.gpuArguments=packet.commands;cmd.gpuDrawCount=packet.commandCapacity;
                cmd.gpuStride=sizeof(gfx::DrawIndexedIndirectCommand);
            }else if(cpuMdi){
                const auto& mdiCommands=plan.mdiCommands;
                while(mdiRun<mdiCommands.size()&&n>=mdiCommands[mdiRun].firstInstance+
                      mdiCommands[mdiRun].instanceCount)++mdiRun;
                if(mdiRun>=mdiCommands.size()||n<mdiCommands[mdiRun].firstInstance)return false;
                cmd.cpu=mdiCommands[mdiRun];cmd.instanceOrdinal=n-cmd.cpu.firstInstance;
            }else{
                cmd.cpu={first.indexCount,count,first.firstIndex+first.model->gpuFirstIndex,
                    int32_t(first.model->gpuBaseVertex),0};
                cmd.instanceOrdinal=n;
            }
            macro::TemporalReceiverSource source;
            if(!makeMacroTemporalReceiverSource(cmd,source,allowFrameLocal))return false;
            cmd.pipeline=mrt;
            commands.push_back(cmd);sources.push_back(source);
        }
        // A selected GPU cluster count is unknown until completion.
        if(gpuIcb){
            // Preserve the ordinary ICB counter convention: source-bound
            // triangles, not a readback of actually visible GPU commands.
            for(uint32_t n=0;n<count;++n)plan.triangles+=modelItems_[sorted[offset+n]].indexCount/3u;
        }else if(!cpuMdi&&!gpuStrata)plan.triangles=uint64_t(first.indexCount/3u)*count;
        analytical|=mode>=2;
        autoMacroInventory|=macroAutoDetail_&&macro::fusedMacroMaterialEnabled(*first.mat);
        offset+=count;
    }
    // Preserve the established fallback for MDI-enabled scenes without
    // any certified MDI group. Never pretend that those exercised MDI.
    uint64_t checkedDrawCost=0;
    // Keep an opted-in automatic view's receiver provenance through the
    // Base and colour-only retreat as well. A mode transition invalidates
    // only the changed mapping, not unrelated stable receiver history.
    if(offset!=sorted.size()||(!analytical&&!autoMacroInventory)||
       (gpuModelCommandsReady_&&!hasIcb)||
       (modelMultiDrawEnabled_&&!hasMdi&&!hasStrata&&!hasIcb)||
       !macro::validCompactReceiverTable(sources)||
       !macro::selectedOpaqueReplayCost(*dev_,commands,checkedDrawCost)||
       checkedDrawCost>macro::maxSelectedOpaqueReplayDraws)return false;
    const auto t=post_->macroReceiverNativeTargets(w,h,mainPass.depthTarget);
    if(!t.nativeMrt||!macro::validTemporalReceiverTargets(*dev_,t,mainPass.depthTarget,w,h)||
       t.metadata==mainPass.colorTarget)return false;
    // No earlier native opaque fragments exist: the caller certified an
    // empty ordinary mesh/custom/overlay inventory and a fresh clear.
    // Reuse the already cleared native attachments; only metadata clears.
    const auto seed=ssrFrameSeed_;
    auto restoreFrame=[&]{
        // Main pass already consumed one temporal seed. Encoder rebind
        // must not advance or change the original shading sequence.
        ssrFrameSeed_=seed-1;uploadFrameUniforms(false);ssrFrameSeed_=seed;
        bindShadowMap(0);
    };
    dev_->endPass();
    gfx::RenderTargetPassDesc pass;
    pass.colorCount=2;pass.colors[0].texture=mainPass.colorTarget;pass.colors[0].clear=false;
    pass.colors[1].texture=t.metadata; // zero packed tag = invalid/background
    pass.depth.texture=mainPass.depthTarget;pass.depth.clear=false;
    bool encoded=false;
    if(dev_->beginRenderTargets(pass)){
        dev_->setViewport({0,0,w,h});restoreFrame();
        dev_->pushGpuDebugGroup("MACRO native receiver MRT");
        // Unlike scratch replay, this is the original batched geometry
        // submission. The per-member inventory must not be re-expanded to
        // N single draws. Bind the original instance array once per batch.
        encoded=true;offset=0;
        for(size_t group=0;group<batches.size();++group){
            const uint32_t count=batches[group].count;
            const bool cpuMdi=batches[group].cpuMdi,gpuStrata=batches[group].gpuStrata;
            const bool gpuIcb=batches[group].gpuIcbGroup!=UINT32_MAX;
            auto& plan=prepared[group];const auto& mdiCommands=plan.mdiCommands;
            const auto& cmd=commands[offset];
            macro::TileModelUniforms u;
            u.owner[2]=cmd.macroMode>=2?1.f:0.f;
            currentPipe_={};lastItem_=nullptr;
            uint8_t applied=0;
            if(gpuIcb)dev_->setGpuIcbUniformBinding(true);
            const bool bound=drawModelBatch(sorted.data()+offset,count,1,false,gpuIcb,false,&applied,&u,
                uint8_t(macro::TileModelPass::NativeReceiver),cmd.macroMode)&&
                applied==cmd.macroMode&&currentPipe_==cmd.pipeline&&dev_->gpuHealthy();
            if(gpuIcb){
                encoded=bound&&canSubmitHomogeneousGpuIcbGroup(batches[group].gpuIcbGroup,
                    sorted.subspan(offset,count),true)&&dev_->executeGpuEncodedIndexedIcb(cmd.icbToken);
                dev_->setGpuIcbUniformBinding(false);
            }else if(!bound){encoded=false;break;}
            else if(gpuStrata){
                // Same GPU-authored guarded buffer and fixed capacity as
                // the ordinary main pass. No readback, rewrite or new cut.
                encoded=canSubmitStrataGpuPacket(modelItems_[cmd.sourceSlot],
                    modelItems_[cmd.sourceSlot].gpuIndexed,1)&&
                    dev_->drawIndexedIndirect(cmd.gpuArguments,cmd.gpuOffset,cmd.gpuDrawCount,cmd.gpuStride);
            }else if(cpuMdi){
                // Same CPU-authored ordered 20-byte command ABI and
                // snapshot-on-update lifetime as the ordinary MDI path.
                const size_t bytes=mdiCommands.size()*sizeof(mdiCommands[0]);
                plan.existingIndirectBuffer=indirectCommands_.valid();
                if(!plan.existingIndirectBuffer){
                    gfx::BufferDesc d;d.type=gfx::BufferType::Indirect;
                    d.usage=gfx::Usage::Dynamic;d.snapshotUpdates=true;d.discardOnUpdate=true;
                    d.size=bytes;d.data=mdiCommands.data();d.label="model indexed indirect commands";
                    indirectCommands_=dev_->createBuffer(d);
                }else dev_->updateBuffer(indirectCommands_,mdiCommands.data(),bytes);
                gfx::BufferInfo info{};
                encoded=indirectCommands_.valid()&&dev_->gpuHealthy()&&
                    dev_->bufferInfo(indirectCommands_,info)&&info.logicalBytes>=bytes&&
                    dev_->drawIndexedIndirect(indirectCommands_,0,uint32_t(mdiCommands.size()));
            }else encoded=dev_->drawIndexedChecked(cmd.cpu.indexCount,cmd.cpu.firstIndex,cmd.cpu.baseVertex,count,
                    cmd.kind==macro::SelectedOpaqueKind::ModelCanonical);
            if(!encoded||!dev_->gpuHealthy()){encoded=false;break;}
            offset+=count;
        }
        dev_->popGpuDebugGroup();dev_->endPass();
    }
    currentPipe_={};lastItem_=nullptr;
    auto resume=mainPass;
    if(encoded){resume.clearColorEnabled=false;resume.clearDepthEnabled=false;}
    // On any failure clear both actual native attachments, including any
    // prefix that was written. Ordinary renderModels continues unchanged.
    dev_->beginPass(resume);dev_->setViewport({0,0,w,h});restoreFrame();
    if(!encoded||!dev_->gpuHealthy())return false;
    // All checked draws succeeded; only now publish the actual inventory,
    // detail counters, provenance and metadata. No extra geometry replay.
    offset=0;
    for(size_t group=0;group<batches.size();++group){
        const uint32_t count=batches[group].count;
        const bool cpuMdi=batches[group].cpuMdi,gpuStrata=batches[group].gpuStrata;
        const bool gpuIcb=batches[group].gpuIcbGroup!=UINT32_MAX;
        const auto& plan=prepared[group];const auto& mdiCommands=plan.mdiCommands;
        for(uint32_t n=0;n<count;++n){
            const auto& cmd=commands[offset+n];
            const auto& item=modelItems_[cmd.sourceSlot];
            recordMacroSelectedModel(cmd.sourceSlot,1,cmd);
            noteMacroTileDemand(item,1,cmd.macroMode,gpuStrata||gpuIcb);
            if(!sources[offset+n].historyEligible&&macroTemporalTracking_){
                // If receiver resolve is unavailable, the global canonical
                // path must not treat a current-only source as a stable cut.
                macroTemporalStamp_.uncertain=true;
                macroTemporalIdentityStamp_.uncertain=true;
            }
            if(gpuIcb)gpuEncodedCovered_[cmd.sourceSlot]=1;
            recordModelSubmission(item,1,gpuIcb?ModelSubmissionKind::GpuIcb:
                gpuStrata?ModelSubmissionKind::GpuIndirect:
                cpuMdi?ModelSubmissionKind::IndexedIndirect:
                count==1?ModelSubmissionKind::Direct:ModelSubmissionKind::DirectInstanced,cmd.pipeline);
        }
        const uint64_t triangles=plan.triangles;
        modelStats_.triangles+=triangles;
        if(gpuIcb){
            ++gpuEncodedDrawCalls_;gpuEncodedCommands_+=count;
        }else if(gpuStrata){
            ++modelStats_.strataGpuCandidates;++modelStats_.strataGpuSubmitted;
        }else if(cpuMdi){
            ++modelStats_.multiDrawSubmissions;
            modelStats_.indirectCommands+=mdiCommands.size();
            modelStats_.mdiIndirectCommandBytes+=mdiCommands.size()*sizeof(mdiCommands[0]);
            if(plan.existingIndirectBuffer)++modelStats_.mdiIndirectPrefixOverwrites;
            for(const auto& c:mdiCommands)if(c.instanceCount>1){
                ++modelStats_.instancedDraws;modelStats_.drawnInstances+=c.instanceCount;
            }
        }else if(count>1){++modelStats_.instancedDraws;modelStats_.drawnInstances+=count;}
        ++drawCalls_;++profile_.draws[1];profile_.instances[1]+=count;
        profile_.triangles[1]+=triangles;
        offset+=count;
    }
    macroReceiverSources_=std::move(sources);
    macroReceiverFrame_={t,macroReceiverSources_,true};
    return true;
}

// Full native-centre metadata, using the existing tile shader with an
// identity crop and the exact selected commands. This first producer is
// deliberately restricted to rigid model-only opaque scenes; arbitrary
// Mesh, transparent/deformed, custom and GPU-selected paths are not proof.
void Renderer3D::replayMacroTemporalReceivers(PostProcess& post,const gfx::PassDesc& mainPass,int w,int h) {
    macroReceiverFrame_={};macroReceiverSources_.clear();
    if(!dev_||!dev_->gpuHealthy()||!dev_->supportsRenderTargetPasses()||
       !macroSelectedCommands_.complete()||dynamicGiAtlas_.valid()||modelEnvironment_.valid()||
       rtReflectionsFrame_||macroTemporalStamp_.uncertain)return;
    const auto commands=macroSelectedCommands_.commands();
    if(commands.size()!=modelItems_.size()||!macro::temporalReceiverBudget(w,h,commands.size()))return;
    std::array<bool,macro::maxTemporalReceiverSources> seen{};
    uint64_t graphIndices=0;uint32_t graphMembers=0;
    for(const auto& cmd:commands){
        if(!macro::validSelectedOpaqueCommand(cmd)||cmd.kind==macro::SelectedOpaqueKind::Mesh||
           cmd.gpuSelected()||cmd.instancePalette||cmd.sourceSlot>=modelItems_.size()||
           seen[cmd.sourceSlot]||!canBindMacroTileModel(cmd))return;
        macro::TemporalReceiverSource source;
        if(!makeMacroTemporalReceiverSource(cmd,source))return;
        if(cmd.surfaceRay){
            if(!cmd.cpu.indexCount||cmd.cpu.indexCount%3u||cmd.cpu.indexCount>UINT64_MAX-graphIndices)return;
            graphIndices+=cmd.cpu.indexCount;++graphMembers;
        }
        seen[cmd.sourceSlot]=true;
        macroReceiverSources_.push_back(source);
    }
    if(!macro::validCompactReceiverTable(macroReceiverSources_)||graphMembers!=macroTemporalStamp_.surfaceGraphMembers)return;
    if(!macroSurfaceRayBudget_.admitTemporalReceivers(uint64_t(w)*uint64_t(h),graphIndices,graphMembers))return;
    uint64_t cost=0;
    if(!macro::selectedOpaqueReplayCost(*dev_,commands,cost)||cost>macro::maxTemporalReceiverSources)return;
    const auto t=post.macroReceiverReplayTargets(w,h,mainPass.depthTarget);
    if(!macro::validTemporalReceiverTargets(*dev_,t,mainPass.depthTarget,w,h)||
       t.metadata==mainPass.colorTarget||t.scratchDepth==mainPass.colorTarget)return;
    // The main opaque encoder is open on entry. Only the borrowed replay
    // attachments are cleared. Resume scene colour/depth without clearing.
    const auto savedError=modelError_;
    dev_->endPass();
    gfx::RenderTargetPassDesc pass;
    pass.colorCount=1;pass.colors[0].texture=t.metadata;
    pass.colors[0].clearColor[0]=1.f;pass.colors[0].clearColor[3]=1.f;
    pass.depth.texture=t.scratchDepth;pass.clearDepth=1.f;
    bool encoded=false;
    if(dev_->beginRenderTargets(pass)){
        dev_->setViewport({0,0,w,h});
        macro::SelectedOpaqueReplayBudget budget{macro::maxTemporalReceiverSources,true};
        encoded=macro::replaySelectedOpaqueCommands(*dev_,commands,budget,
            [&](gfx::Device&,const macro::SelectedOpaqueCommand& cmd){
                macro::TileModelUniforms u;
                u.crop[0]=u.crop[1]=1.f;u.screen[2]=1.f;
                u.owner[0]=float(cmd.owner&65535u);u.owner[1]=float(cmd.owner>>16u);
                u.owner[2]=cmd.macroMode>=2?1.f:0.f;
                // U7.w is private to full native-centre temporal replay.
                // Tile replay leaves it zero, preserving its 1/2 metadata ABI.
                const auto* receiver=macro::temporalReceiverByOwner(macroReceiverSources_,cmd.owner);
                u.owner[3]=receiver&&receiver->graphHistory.generation?
                    (receiver->graphHistory.nativeJitterGrid?2.f:1.f):0.f;
                currentPipe_={};lastItem_=nullptr;
                uint8_t applied=0;const uint32_t slot=cmd.sourceSlot;
                if(cmd.surfaceRay&&!macroSurfaceRayBudget_.charge(uint32_t(w),uint32_t(h),cmd.cpu.indexCount))return false;
                if(!drawModelBatch(&slot,1,1,false,false,false,&applied,&u,
                        uint8_t(macro::TileModelPass::NativeCentre),cmd.macroMode,nullptr,cmd.surfaceRaySource)||
                        applied!=cmd.macroMode)return false;
                if(cmd.surfaceRay)++macroSurfaceRayBudget_.stats.temporalReceiverBinds;
                const auto seed=ssrFrameSeed_;
                uploadFrameUniforms(false);ssrFrameSeed_=seed;
                bindShadowMap(0);
                return dev_->gpuHealthy();
            });
        dev_->endPass();
    }
    currentPipe_={};lastItem_=nullptr;
    auto resume=mainPass;resume.clearColorEnabled=false;resume.clearDepthEnabled=false;
    dev_->beginPass(resume);dev_->setViewport({0,0,w,h});
    // Optional replay failure must not poison the native material route.
    // No incomplete metadata or source table may be published.
    modelError_=savedError;
    if(encoded&&dev_->gpuHealthy())
        macroReceiverFrame_={t,macroReceiverSources_,true};
}

void Renderer3D::recordMacroSelectedModel(uint32_t sourceSlot,int phase,
        macro::SelectedOpaqueCommand command) {
    if(phase!=1||!geometryMainView_||auxiliaryModelPass_||modelSubmissionMainEncoded_||
       !macroSelectedCommands_.active())return;
    if(sourceSlot>=modelItems_.size()){
        macroSelectedCommands_.block(macro::SelectedOpaqueBlocker::InvalidCommand);return;
    }
    command.sourceSlot=sourceSlot;
    command.owner=macro::selectedOpaqueOwner(false,sourceSlot);
    // Graph pins originate only from the actual checked direct draw, never
    // from a subsequent material lookup or an indirect command estimate.
    macroSelectedCommands_.append(command);
}

void Renderer3D::noteMacroTileDemand(const ModelItem& item,int phase,uint8_t appliedMacro,bool gpuSelection,bool surfaceGraph) {
    // MACRO mode 1 only refines colour; it does not demand extra geometric
    // samples. Never record warmed pipelines, auxiliary views, or a later
    // SSR replay as another main-camera submission.
    if(phase!=1||!geometryMainView_||auxiliaryModelPass_||modelSubmissionMainEncoded_||
       !item.inView||!item.prim||!item.mat)return;
    const uint32_t tier=macro::logicalScreenDetail(appliedMacro);
    if(item.mat->macro.mode!=macro::MaterialMode::Off){
        ++macroDetailDraws_[tier];
        if(item.model==macroInspectedModel_ && size_t(item.materialIndex)<macroInspectedTiers_.size())
            ++macroInspectedTiers_[size_t(item.materialIndex)][tier];
        if(item.mat->macro.mode==macro::MaterialMode::Granular)++macroGranularDetailDraws_[tier];
        if(item.mat->shaderGraph==wind::windRigGraph())++macroWindDetailDraws_[tier];
        if(subsurfaceShaderActive(*item.mat)&&effectiveSubsurface(*item.mat).mode==SubsurfaceMode::Thin)
            ++macroThinDetailDraws_[tier];
    }
    // An ordinary colour-only GPU-selected occluder can still change
    // coverage of a MACRO receiver. Keep canonical fallback conservative
    // whenever the view armed an opaque receiver/geometry inventory.
    const bool portable=item.model&&item.model->hasPortableImageAlias();
    const bool portableReplay=macroTemporalTracking_&&!gpuSelection&&portable&&
        macroSelectedCommands_.active()&&macroPortableReceiverCandidate(item);
    if(portableReplay)macroPortableReplaySeen_=true;
    if(macroTemporalTracking_&&(gpuSelection||(portable&&!portableReplay))&&macroSelectedCommands_.active()){
        macroTemporalStamp_.uncertain=true;macroTemporalIdentityStamp_.uncertain=true;
    }
    if(macroTemporalTracking_&&tier>0){
        item.macroTemporalDepthEncoded|=tier>=2;
        macro::TemporalMemberHash signature;
        const auto* model=item.model;
        // Pointer value is one process-local namespace component only; no
        // pointer retained or dereferenced across frames. Revisions, buffer
        // generations/ranges, exact GPU material state, and world pose are
        // also recorded. Camera and command order do not enter this stamp.
        signature.add(reinterpret_cast<uintptr_t>(model));
        if(model){
            signature.add(model->geometryRevision);signature.add(model->materialRevision);
            signature.add(model->vb.id);signature.add(model->ib.id);
            signature.add(model->gpuFirstIndex);signature.add(model->gpuBaseVertex);
            signature.add(gpuMaterialStateHash(*model,*item.mat));
        }
        signature.add(appliedMacro);signature.add(item.motionPersistentId);
        if(surfaceGraph)signature.add(0x5355524647524159ull);
        signature.add(item.nodeIndex);signature.add(item.meshIndex);signature.add(item.primitiveIndex);
        signature.add(item.firstIndex);signature.add(item.indexCount);
        signature.add(item.flags);signature.add(item.vertexOverride.id);
        signature.add(item.flashColor);signature.add(item.gi);
        signature.add(uint64_t(int64_t(item.lmPage)));
        for(float value:{item.tint.x,item.tint.y,item.tint.z,item.tint.w,
                         item.team.x,item.team.y,item.team.z,item.flash,item.teamGlow,
                         item.dissolve,item.lodThreshold,item.anim.x,item.anim.y,item.anim.z,item.anim.w})
            signature.addFloat(value);
        signature.add(item.lodInvert);
        // Unknown GPU-selected LOD/frontier, deformation, overrides and
        // dynamic material palettes cannot certify previous microgeometry.
        const bool uncertain=gpuSelection||!model||(portable&&!portableReplay)||!item.rigid||item.joints>=0||
            item.baked||item.morph>=0||item.vertexOverride.valid()||item.displacedVertexSource||
            item.paletteMaterials||item.mat->shaderGraph||item.lodThreshold<1.f||item.lodInvert;
        // A separate pose-free identity is usable ONLY with complete
        // exclusive source coverage proof and a valid rigid transform.
        macroTemporalIdentityStamp_.append(signature,tier>=2,uncertain,surfaceGraph);
        for(float value:item.world.m)signature.addFloat(value);
        macroTemporalStamp_.append(signature,tier>=2,uncertain,surfaceGraph);
    }
    if(tier<2||!macroTileDemandCollector_.active())return;
    const uint32_t rate=tier==3?4u:2u;
    // Actual native logical tier is a scheduling priority, not a projected
    // coverage or occlusion result. Per-site visibility remains required.
    macroTileDemandCollector_.add(viewProj_*item.world,item.prim->boundsMin,
        item.prim->boundsMax,clipDepthZeroToOne(),tier,rate);
}

bool Renderer3D::macroBatchAnalyticEligible(const uint32_t* items,uint32_t count,int phase) const {
    if(!items||!count||items[0]>=modelItems_.size())return false;
    const auto& it=modelItems_[items[0]];
    if(!it.mat)return false;
    if(phase!=1||(!macro::analyticSurfaceEnabled(it.mat->macro)&&!macro::heightReliefMaterialEnabled(*it.mat)))return true;
    for(uint32_t n=0;n<count;++n){
        if(items[n]>=modelItems_.size())return false;
        const auto& x=modelItems_[items[n]];
        if(!x.rigid||!x.model||x.nodeIndex>=x.model->nodes.size()||
           x.model->nodes[x.nodeIndex].mesh!=int(x.meshIndex)||
           x.joints>=0||x.baked||x.morph>=0||x.vertexOverride.valid()||
           x.paletteMaterials||x.lodThreshold<1||x.lodInvert||x.gi||
           x.dissolve>0||(x.flags&kDrawActorReveal))return false;
    }
    return true;
}

uint8_t Renderer3D::macroBatchScreenDetail(const uint32_t* items,uint32_t count,int phase) const {
    if(!macroAutoDetail_||phase!=1||!geometryMainView_||auxiliaryModelPass_||
       !items||!count||items[0]>=modelItems_.size())return macro::screenDetailAll;
    const auto& first=modelItems_[items[0]];
    if(!first.mat||!macro::fusedMacroMaterialEnabled(*first.mat))return macro::screenDetailAll;
    // Whole original batch selects the union of possible detail routes.
    // Fixed-range GPU ICB uses the same world bounds as CPU draws.
    // Unknown GPU-selected geometry retains the authored cap: never
    // estimate a different STRATA frontier or read back indirect commands.
    uint8_t mask=0;
    for(uint32_t n=0;n<count&&mask!=macro::screenDetailAll;++n){
        if(items[n]>=modelItems_.size())return macro::screenDetailAll;
        const auto& x=modelItems_[items[n]];
        if(!x.rigid||!x.prim||!x.model||!x.mat||x.gpuLodAvailable||
           x.gpuIndexed.commands.valid()||x.vertexOverride.valid())
            return macro::screenDetailAll;
        float3 margin{};
        // The culling flag covers the entire ModelDraw. A rigid primitive
        // sharing the model with a wind graph still has its original bounds.
        if(x.displacedVertexSource&&x.paletteMaterials)return macro::screenDetailAll;
        const auto& graph=x.mat->shaderGraph;
        if(x.displacedVertexSource&&graph&&int(matQuality_)>=graph->minQuality&&
           graph->outputs.count("vertexOffset")){
            if(graph!=wind::windRigGraph())return macro::screenDetailAll;
            // Keep the conservative wind bound in the shared screen policy.
            // GPU-selected/unknown deformed sources still retain the cap.
            const float extent=wind::windRigMaxOffsetMetres({x.anim.x,x.anim.y,x.anim.z,x.anim.w});
            if(!std::isfinite(extent)||extent>10.f)return macro::screenDetailAll;
            margin={extent,extent,extent};
        }
        const auto ppm=macro::projectedDetailPixelsPerMetre(viewProj_,x.world,
            x.prim->boundsMin-margin,x.prim->boundsMax+margin,sceneW_,sceneH_);
        const auto* height=resolveMaterialImageIndex(*x.model,macro::heightReliefImageIndex(*x.mat));
        mask|=macro::projectedDetailMask(x.mat->macro,ppm,height?height->width:0,height?height->height:0);
    }
    return mask;
}

// The checked direct path deliberately uses the renderer's actual
// selected ModelItem, not another traversal of model nodes or ECS.
bool Renderer3D::modelMacroReceiverCandidate(const ModelItem& it)noexcept{
    return it.sunVsmResidentRasterRole==SunVsmResidentRasterRole::Ordinary&&
        it.mat&&it.shadowRole!=2&&it.materialRole!=1&&
        (macro::analyticSurfaceEnabled(it.mat->macro)||macro::heightReliefProfileEnabled(it.mat->macro));
}

void Renderer3D::cancelCheckedModelMacroReceivers()noexcept{
    checkedModelMacroPlan_={};checkedModelMacroItems_.clear();
    checkedModelMacroFrame_=checkedModelMacroFence_=0;
}

bool Renderer3D::prepareCheckedModelMacroReceivers(CheckedSurfaceReceiverPlan plan,
        const std::function<bool(const Model&,const Material&)>& retainedSource){
    if(checkedModelMacroPlan_.valid()||!plan.valid()||!retainedSource||
       !checkedMacroReliefVisibilityAvailable()||!dev_->canUpdateSharedBuffers()||
       !dev_->frameSerial()||!dev_->gpuSubmissionFence()||modelSubmissionMainEncoded_||
       checkedReceiverFrame_.plan().valid()||macroOpaqueTilePass_||modelItems_.size()>65536||
       lumaMaterialCapture_||lumaSurfaceCapture_||auxiliaryModelPass_||!geometryMainView_)return false;
    const auto cameraView=cam_.view();
    const float3 toward=normalize(float3{cameraView.at(2,0),cameraView.at(2,1),cameraView.at(2,2)});
    const auto frame=dev_->frameSerial(),fence=dev_->gpuSubmissionFence();
    std::vector<CheckedModelMacroItem> next;
    // At most the existing procedural triangle budget in selected
    // primitives. Only the opted-in view pays this validation/prewarm.
    constexpr size_t maxItems=8192;
    constexpr std::array<int Material::*,6> sampled{&Material::baseTex,&Material::mrTex,&Material::normalTex,
        &Material::occlusionTex,&Material::emissiveTex,&Material::teamTex};
    struct CaptureScope{
        bool& material;bool& surface;
        ~CaptureScope(){material=false;surface=false;}
    } capture{lumaMaterialCapture_,lumaSurfaceCapture_};
    try{
        for(uint32_t i=0;i<modelItems_.size();++i){
            const auto& it=modelItems_[i];
            if(!modelMacroReceiverCandidate(it))continue;
            if(next.size()>=maxItems||!it.model||!it.prim||!it.mat||!it.rigid||!it.castShadow||
               it.displacedVertexSource||it.vertexOverride.valid()||it.joints>=0||it.baked||it.morph>=0||it.gi||
               it.paletteMaterials||it.materialRole||it.lodThreshold<1.f||it.lodInvert||it.gpuLodAvailable||
               it.gpuIndexed.valid()||it.tint.w!=1.f||it.dissolve>0.f||it.outline.w>0.f||
               (it.flags&(kDrawUnlit|kDrawActorReveal))||transparentItem(it.flags)||
               it.nodeIndex>=it.model->nodes.size()||it.meshIndex>=it.model->meshes.size()||
               it.model->nodes[it.nodeIndex].mesh!=int(it.meshIndex)||
               it.primitiveIndex>=it.model->meshes[it.meshIndex].primitives.size()||
               it.prim!=&it.model->meshes[it.meshIndex].primitives[it.primitiveIndex]||
               it.firstIndex!=it.prim->firstIndex||it.indexCount!=it.prim->indexCount||
               !it.indexCount||it.indexCount%3||!retainedSource(*it.model,*it.mat))return false;
            const auto& mat=*it.mat;
            if(mat.shading!=ShadingModel::Pbr||mat.alpha!=AlphaMode::Opaque||mat.transparent||
               mat.doubleSided||mat.coverageFringe||mat.shaderGraph||mat.team!=TeamMode::None||
               mat.baseColor.w!=1.f||subsurfaceShaderActive(mat)||mat.sssStrength!=0.f||mat.thinTransmission!=0.f)return false;
            CheckedModelMacroItem item;item.slot=i;item.selected=it;item.material=mat;
            item.geometryRevision=it.model->geometryRevision;item.materialRevision=it.model->materialRevision;
            item.vb=it.model->vb;item.ib=it.model->ib;
            item.gpuFirstIndex=it.model->gpuFirstIndex;item.gpuBaseVertex=it.model->gpuBaseVertex;
            for(size_t t=0;t<sampled.size();++t)item.textures[t]=resolvedMaterialTexture(*it.model,mat,sampled[t]);
            if(!item.textures[2].valid()||!item.vb.valid()||!item.ib.valid())return false;
            const bool grain=macro::analyticSurfaceEnabled(mat.macro);
            const bool height=macro::heightReliefMaterialEnabled(mat);
            if(height){
                const auto* image=resolveMaterialImageIndex(*it.model,macro::heightReliefImageIndex(mat));
                if(!image||!macro::uploadedMacroHeightCurrent(*dev_,*image,image->uploadedMacroHeightVisibility)||
                   macro::residentHeightReliefTexture(*dev_,*it.model,mat)!=image->tex)return false;
                item.height=image->uploadedMacroHeightVisibility;
            }else if(!grain)return false;
            item.mode=height?(grain?4u:3u):2u;
            const bool packed=item.mode==4?macro::packCompositeReliefGpu(mat.macro,toward,cam_.ortho,clipDepthZeroToOne(),item.params):
                item.mode==3?macro::packHeightReliefGpu(mat.macro,toward,cam_.ortho,clipDepthZeroToOne(),item.params):
                             macro::packAnalyticGpu(mat.macro,toward,cam_.ortho,clipDepthZeroToOne(),item.params);
            if(!packed)return false;
            if(it.inView)for(unsigned pass=0;pass<3;++pass){
                lumaMaterialCapture_=pass==1;lumaSurfaceCapture_=pass==2;
                uint8_t applied=0;
                const auto pipeline=modelPipeline(it,1,false,false,false,true,&applied,true,0,item.mode,macro::screenDetailAll,nullptr,{},true);
                const auto status=pipeline.valid()?dev_->warmPipelineColorStatus(pipeline,gfx::PixelFormat::RGBA16F):gfx::Device::PipelineColorWarmStatus::Pending;
                if(!pipeline.valid()||applied!=item.mode||status!=gfx::Device::PipelineColorWarmStatus::Ready){
                    modelError_="receiver mode="+std::to_string(item.mode)+" pass="+std::to_string(pass)+
                        " actual="+std::to_string(applied)+" pipeline="+std::to_string(pipeline.id)+" status="+std::to_string(int(status))+" last="+dev_->lastError();return false;
                }
            }
            next.push_back(std::move(item));
        }
        if(next.empty()||frame!=dev_->frameSerial()||fence!=dev_->gpuSubmissionFence()||
           !dev_->gpuHealthy())return false;
        checkedModelMacroItems_=std::move(next);checkedModelMacroPlan_=plan;
        checkedModelMacroFrame_=frame;checkedModelMacroFence_=fence;
        checkedModelMacroVP_=viewProj_;checkedModelMacroEye_=camPos_;
        checkedModelMacroToward_=toward;checkedModelMacroOrtho_=cam_.ortho;
        checkedModelMacroQuality_=int(matQuality_);
        return true;
    }catch(const std::exception&){return false;}
}

bool Renderer3D::checkedModelMacroItemCurrent(const CheckedModelMacroItem& entry)const{
    if(entry.slot>=modelItems_.size())return false;
    const auto& it=modelItems_[entry.slot];const auto& old=entry.selected;
    if(!it.model||!it.mat||!it.prim||it.model!=old.model||it.prim!=old.prim||it.mat!=old.mat||
       it.model->geometryRevision!=entry.geometryRevision||it.model->materialRevision!=entry.materialRevision||
       it.model->vb!=entry.vb||it.model->ib!=entry.ib||it.model->gpuFirstIndex!=entry.gpuFirstIndex||
       it.model->gpuBaseVertex!=entry.gpuBaseVertex||it.nodeIndex!=old.nodeIndex||
       it.meshIndex!=old.meshIndex||it.primitiveIndex!=old.primitiveIndex||it.drawInvocation!=old.drawInvocation||
       it.firstIndex!=old.firstIndex||it.indexCount!=old.indexCount||it.inView!=old.inView||
       it.castShadow!=old.castShadow||it.flags!=old.flags||it.rigid!=old.rigid||
       it.vertexOverride!=old.vertexOverride||it.displacedVertexSource!=old.displacedVertexSource||
       it.joints!=old.joints||it.baked!=old.baked||it.morph!=old.morph||it.gi!=old.gi||
       it.lodThreshold!=old.lodThreshold||it.lodInvert!=old.lodInvert||it.gpuIndexed.valid()||
       it.gpuLodAvailable||it.materialRole!=old.materialRole||it.shadowRole!=old.shadowRole||
       it.paletteMaterials!=old.paletteMaterials||it.dissolve!=old.dissolve||
       std::memcmp(it.world.m,old.world.m,sizeof it.world.m)!=0||
       std::memcmp(&it.tint,&old.tint,sizeof it.tint)!=0||
       std::memcmp(&it.team,&old.team,sizeof it.team)!=0||
       it.flash!=old.flash||it.flashColor!=old.flashColor||it.teamGlow!=old.teamGlow||
       !equivalentGpuMaterial(*it.model,*it.mat,*it.model,entry.material))return false;
    constexpr std::array<int Material::*,6> sampled{&Material::baseTex,&Material::mrTex,&Material::normalTex,
        &Material::occlusionTex,&Material::emissiveTex,&Material::teamTex};
    for(size_t i=0;i<sampled.size();++i){
        const auto handle=resolvedMaterialTexture(*it.model,*it.mat,sampled[i]);
        gfx::TextureInfo info{};
        if(handle!=entry.textures[i]||(handle.valid()&&!dev_->textureInfo(handle,info)))return false;
    }
    if(entry.height){
        const auto* image=resolveMaterialImageIndex(*it.model,macro::heightReliefImageIndex(*it.mat));
        if(!image||!macro::uploadedMacroHeightCurrent(*dev_,*image,entry.height)||
           macro::residentHeightReliefTexture(*dev_,*it.model,*it.mat)!=entry.height->texture)return false;
    }
    macro::AnalyticGpuParams params{};
    const auto& p=it.mat->macro;
    const bool packed=entry.mode==4?macro::packCompositeReliefGpu(p,checkedModelMacroToward_,cam_.ortho,clipDepthZeroToOne(),params):
        entry.mode==3?macro::packHeightReliefGpu(p,checkedModelMacroToward_,cam_.ortho,clipDepthZeroToOne(),params):
                      macro::packAnalyticGpu(p,checkedModelMacroToward_,cam_.ortho,clipDepthZeroToOne(),params);
    return packed&&std::memcmp(&params,&entry.params,sizeof params)==0;
}

bool Renderer3D::checkedModelMacroViewCurrent()const{
    if(!checkedModelMacroPlan_.valid()||checkedReceiverFrame_.plan()!=checkedModelMacroPlan_||
       !dev_||!checkedMacroReliefVisibilityAvailable()||!hdrFrame_||macroOpaqueTilePass_||post_!=checkedReceiverPost_||
       checkedModelMacroFrame_!=dev_->frameSerial()||checkedModelMacroFence_!=dev_->gpuSubmissionFence()||
       checkedModelMacroQuality_!=int(matQuality_)||checkedModelMacroOrtho_!=cam_.ortho||
       std::memcmp(checkedModelMacroVP_.m,viewProj_.m,sizeof viewProj_.m)!=0||
       std::memcmp(&checkedModelMacroEye_,&camPos_,sizeof camPos_)!=0)return false;
    const auto cameraView=cam_.view();
    const auto toward=normalize(float3{cameraView.at(2,0),cameraView.at(2,1),cameraView.at(2,2)});
    return toward.x==checkedModelMacroToward_.x&&toward.y==checkedModelMacroToward_.y&&toward.z==checkedModelMacroToward_.z;
}

bool Renderer3D::checkedModelMacroReceiversComplete()const noexcept{
    if(!checkedModelMacroPlan_.valid())return true;
    return checkedReceiverFrame_.plan()==checkedModelMacroPlan_&&
        std::all_of(checkedModelMacroItems_.begin(),checkedModelMacroItems_.end(),[](const auto& item){
            return item.seen==(item.selected.inView?7u:0u);
        });
}

bool Renderer3D::encodeCheckedModelMacroReceivers(){
    // Return false only before the first checked draw, so the ordinary
    // path may preserve scene coverage with the checked group poisoned.
    if(!checkedModelMacroViewCurrent()){
        checkedReceiverFrame_.invalidate();++modelStats_.macroReceiverRefusals;return false;
    }
    for(const auto& item:checkedModelMacroItems_)if(!checkedModelMacroItemCurrent(item)){
        checkedReceiverFrame_.invalidate();++modelStats_.macroReceiverRefusals;return false;
    }
    const uint8_t bit=lumaSurfaceCapture_?4u:lumaMaterialCapture_?2u:1u;
    currentPipe_={};lastItem_=nullptr;
    for(auto& item:checkedModelMacroItems_){
        if(!item.selected.inView)continue;
        uint8_t applied=0;
        if((item.seen&bit)||!drawModelBatch(&item.slot,1,1,true,false,false,&applied,nullptr,0,item.mode,nullptr,{},0,nullptr,nullptr,true)||
           applied!=item.mode){
            checkedReceiverFrame_.invalidate();++modelStats_.macroReceiverRefusals;
            continue; // never retry a potentially partially encoded draw
        }
        item.seen|=bit;
        if(bit==1u)++modelStats_.macroReceiverColourDraws;
        else if(bit==2u)++modelStats_.macroMaterialReceiverDraws;
        else ++modelStats_.macroSurfaceReceiverDraws;
    }
    currentPipe_={};lastItem_=nullptr;return true;
}

} // namespace aiverse::render
