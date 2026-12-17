#include "RtMaterials.h"
#include "SurfaceGBuffer.h"
#include "Renderer3D.h"
#include "../gfx/GpuTier.h"
#include "../gfx/metal/MetalIndirectSlots.h"
#include "ModelMerge.h"
#include "ModelShaders.h"
#include "MacroSedimentSampling.h"
#include "MacroMicroOptics.h"
#include "MacroProjectedDetail.h"
#include "MacroUploadedRelief.h"
#include "MacroTileModelShaders.h"
#include "MacroSurfaceRayBinding.h"
#include "MacroSurfaceRayPlanarModel.h"
#include "MacroSurfaceRayStrataProof.h"
#include "MacroSurfaceRayModelShaders.h"
#include "MacroTileReplay.h"
#include "ModelVirtualTextureSampling.h"
#include "ModelSamplingPolicy.h"
#include "Animation.h"
#include "GpuIcbPolicy.h"
#include "engine/gfx/GpuIcbReceiverOwners.h"
#include "engine/gfx/GpuIcbMacroContract.h"
#include "StaticModelCachePolicy.h"
#include "StaticCrossModelBatchPolicy.h"
#if defined(AIVERSE_STRATA_STAGING_ENABLED)
#include "StrataGpuCulling.h"
#include "StrataMetalIcbProbe.h"
#include "StrataPortableRender.h"
#endif
#include "StrataMetalIcbRoster.h"
#include "GiMainCpuBridge.h"
#include "GiMainGpuBridge.h"
#include "GiTextureBudget.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <chrono>
#include "Renderer3DModelDetails.h"
#include "Renderer3DModelShadowChecks.h"

namespace aiverse::render {
using namespace model_detail;


void Renderer3D::packModelInstance(const ModelItem& x, int phase,
                                   const float4& callColour, float* d,
                                   uint32_t instanceMaterial) const {
    const bool colourDraw = drawCallDebug_ && geometryMainView_ && (phase == 1 || phase == 2);
    const bool lodColour = studioDebugMode_ == kStudioDebugLodLevels && geometryMainView_ && (phase == 1 || phase == 2);
    const float3 lodRgb = lodColour ? lodDebugColor(x.lodTintLevel) : float3{1, 1, 1};
    std::memcpy(d, x.world.m, 16 * sizeof(float));
    d[16] = colourDraw ? callColour.x : lodColour ? lodRgb.x : x.tint.x;
    d[17] = colourDraw ? callColour.y : lodColour ? lodRgb.y : x.tint.y;
    d[18] = colourDraw ? callColour.z : lodColour ? lodRgb.z : x.tint.z;
    d[19] = phase == 0 && (x.flags & kDrawKeepShadow) ? 1.f : x.tint.w;
    if (phase == 3) {
        d[20] = x.outline.x; d[21] = x.outline.y;
        d[22] = x.outline.z; d[23] = 0;
    } else {
        d[20] = x.team.x; d[21] = x.team.y;
        d[22] = x.team.z; d[23] = x.flash;
    }
    d[24] = (x.mat->receiveShadow && !(x.flags & kDrawNoReceiveShadow)) ? 1.0f : 0.0f;
    d[25] = x.dissolve;
    d[26] = selectionMaskPass_ && phase == 3 ? 0.0f : x.outline.w;
    d[27] = phase == 3 ? 0.0f : x.teamGlow;
    d[28] = x.anim.x; d[29] = x.anim.y;
    d[30] = x.anim.z; d[31] = x.anim.w;
    d[32] = x.lodThreshold;
    d[33] = x.lodInvert ? 1.0f : 0.0f;
    // Two spare floats in the existing 144-byte Inst slot (vec4 lod).
    // Per-instance palette mode uses z; normal LOD and GI keep xy/anim.
    d[34] = float(aoMotionRasterPass_&&phase==1&&x.opaqueAoMotionRow&&!x.paletteMaterials ? x.opaqueAoMotionRow : instanceMaterial);
    d[35] = float(x.flashColor); // RGB8 + 1 is exactly representable in float32.
}

bool Renderer3D::drawModelBatch(const uint32_t* items, uint32_t count,
                                int phase, bool submit, bool gpuInstances,
                                bool instancePalette,uint8_t* appliedMacro,
                                const macro::TileModelUniforms* tileUniforms,uint8_t tilePass,int forcedMacroMode,
                                uint8_t* appliedScreenDetail,
                                std::shared_ptr<const macro::SurfaceRayShaderSource> forcedSurfaceRay,
                                uint32_t selectedRayIndexBound,macro::SelectedOpaqueCommand* boundGraph,
                                macro::SurfaceRayBatchReceipt* batchGraph,bool checkedMacro,bool checkedStrataIcb) {
    if(checkedStrataIcb&&(submit||!gpuInstances||count!=1||phase!=1||tilePass||instancePalette))return false;
    if(appliedMacro)*appliedMacro=0;
    if(appliedScreenDetail)*appliedScreenDetail=macro::screenDetailAll;
    const bool nativeReceiver=tilePass==uint8_t(macro::TileModelPass::NativeReceiver);
    if(tilePass&&count&&modelItems_[items[0]].particleSide)return false;
    if(forcedSurfaceRay&&(!tilePass||nativeReceiver||submit||count!=1||forcedMacroMode!=3))return false;
    if(boundGraph){boundGraph->surfaceRay.reset();boundGraph->surfaceRaySource.reset();boundGraph->surfaceRayIndexBound=0;}
    if(batchGraph){batchGraph->clearBound();if(boundGraph||tilePass||submit||count<2||phase!=1||instancePalette)return false;}
    if(selectedRayIndexBound&&(!boundGraph||tilePass||submit||count!=1||phase!=1||gpuInstances||instancePalette))return false;
    if(tilePass&&(!tileUniforms||submit||!count||(!nativeReceiver&&count!=1)||
       (nativeReceiver&&(count>macro::maxTemporalReceiverSources||
        (count>1&&count>instanceLimit_)))||phase!=1||
       (gpuInstances&&!nativeReceiver)||instancePalette))return false;
    if(nativeReceiver)
        for(uint32_t n=0;n<count;++n)
            if(items[n]>=modelItems_.size()||items[n]>=macro::maxTemporalReceiverSources)return false;
    if(checkedMacro&&(!submit||count!=1||phase!=1||tilePass||gpuInstances||instancePalette||
       forcedMacroMode<2||forcedMacroMode>4))return false;
    const bool tracePreparation = !submit && std::getenv("AIVERSE_ICB_PROFILE") != nullptr;
    const auto prepStart = tracePreparation ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    const ModelItem& it = modelItems_[items[0]];
    const bool residentSplit=it.sunVsmResidentRasterRole!=SunVsmResidentRasterRole::Ordinary;
    // The diagnostic split is direct-only. Re-check at the final encoder
    // boundary too; no replay/indirect or unexpected pass can consume it.
    if(residentSplit&&(!submit||count!=1||gpuInstances||instancePalette||tilePass||checkedMacro||
       !sunVsmResidentRasterAllowed(it.sunVsmResidentRasterRole,phase,geometryMainView_,
           auxiliaryModelPass_,lumaMaterialCapture_||lumaSurfaceCapture_))){
        ++modelStats_.sunVsmResidentRaster.unexpectedPasses;return false;
    }
    // Renderer material batching groups GPU-equivalent source materials,
    // but an external VT resolver can assign different physical atlases.
    // Validate each batch that shares GPU parent texture bindings.
    // Direct/CPU MDI batches keep exact VT homogeneity. Only the
    // experimental per-command Metal GPU ICB has independent U6/PBR
    // bindings and can skip this check after its ticket prevalidation.
    if (count > 1 && (phase == 1 || phase == 2) &&
        modelVirtualTextureResolver_ &&
        !(phase == 1 && gpuInstances && gpuIcbPerCommandMaterialSubmit_)) {
        ModelVirtualTextureBinding first;
        const bool firstUsesVt = resolveModelVirtualTexture(
            *it.model,*it.mat,first);
        for (uint32_t n = 1; n < count; ++n) {
            const auto& next = modelItems_[items[n]];
            ModelVirtualTextureBinding candidate;
            const bool usesVt = resolveModelVirtualTexture(
                *next.model,*next.mat,candidate);
            if (!compatibleModelVirtualTextureBinding(
                    firstUsesVt, first, usesVt, candidate)) {
                if (!submit) return false;
                bool ok = true;
                for (uint32_t k = 0; k < count; ++k)
                    ok = drawModelBatch(items+k,1,phase,true,false,false)
                        && ok;
                return ok;
            }
        }
    }
    if((aoMotionDeformedRasterPass_||(aoReplayCapture_&&aoReplayDeformed_))&&phase==1&&count>1&&(it.joints>=0||it.baked||it.morph>=0)){
        if(!submit)return false;
        bool ok=true;for(uint32_t i=0;i<count;++i)ok=drawModelBatch(items+i,1,phase)&&ok;
        return ok;
    }
    const bool instanced = count > 1;
    // Scratch/native bind consumes the preflight-selected physical mode;
    // ordinary draws use the same whole-batch screen policy as native preflight.
    const bool analyticBatch=macroBatchAnalyticEligible(items,count,phase);
    const uint8_t screenDetail=(tilePass||checkedMacro)?macro::screenDetailAll:macroBatchScreenDetail(items,count,phase);
    if(appliedScreenDetail)*appliedScreenDetail=screenDetail;
    uint8_t macroApplied=0;
    bool slabApplied=false;
    gfx::PipelineHandle ph=modelPipeline(it,phase,instanced,gpuInstances,instancePalette,true,&macroApplied,analyticBatch,tilePass,forcedMacroMode,screenDetail,&slabApplied,forcedSurfaceRay,checkedMacro);
    macro::TransmissionGpuParams slabParams{};
    const bool slabReady=!slabApplied||macro::packTransmissionGpu(it.mat->macro,cam_.ortho,slabParams);
    // Resolve every depth input before changing the bound pipeline. A
    // resource or camera failure follows the same safe fallback as a shader failure.
    macro::AnalyticGpuParams macroDepthParams{};
    gfx::TextureHandle macroHeightTexture;
    bool macroDepthReady=true;
    if(ph.valid()&&macroApplied>=2){
        const auto cameraView=cam_.view();
        const float3 toward=normalize(float3{cameraView.at(2,0),cameraView.at(2,1),cameraView.at(2,2)});
        if(macroApplied>=3){
            macroHeightTexture=macro::residentHeightReliefTexture(*dev_,*it.model,*it.mat);
            macroDepthReady=macroHeightTexture.valid()&&
                (macroApplied==4?
                 macro::packCompositeReliefGpu(it.mat->macro,toward,cam_.ortho,clipDepthZeroToOne(),macroDepthParams):
                 macro::packHeightReliefGpu(it.mat->macro,toward,cam_.ortho,clipDepthZeroToOne(),macroDepthParams));
            if(macroDepthReady&&it.mat->macro.heightTex>=0){
                const auto* image=resolveMaterialImageIndex(*it.model,it.mat->macro.heightTex);
                if(image&&image->rayAlphaTexture==macroHeightTexture&&image->rayAlphaCoverage){
                    const float maxHeight=std::clamp(image->rayAlphaCoverage->baseRedMax*(2.f/255.f)-1.f+1e-6f,0.f,1.f);
                    // Negative encodes a known fraction; zero keeps the full unknown range.
                    if(macroApplied==4)macroDepthParams.pigment[3]=-1.f-maxHeight;
                    else if(macroDepthParams.grain[1]==0.f)macroDepthParams.grain[1]=-1.f-maxHeight;
                }
            }
        }else{
            macroDepthReady=macro::packAnalyticGpu(it.mat->macro,toward,cam_.ortho,clipDepthZeroToOne(),macroDepthParams);
        }
    }
    // A missing optional analytical depth shader retries colour-only, then
    // the original base route. Never lose source coverage on shader failure.
    if(tilePass||checkedMacro){
        if(!ph.valid()||!macroDepthReady||macroApplied!=forcedMacroMode)return false;
    }else{
        if(macroApplied>=2&&(!ph.valid()||!macroDepthReady))
            ph=modelPipeline(it,phase,instanced,gpuInstances,instancePalette,true,&macroApplied,false,0,-1,screenDetail);
        if((!ph.valid()&&(macroApplied||slabApplied))||!slabReady)
            ph=modelPipeline(it,phase,instanced,gpuInstances,instancePalette,false,&macroApplied,false,0,-1,screenDetail,&slabApplied);
    }
    // Native analytic route is a bounded specialization of ordinary height
    // resources. Keep the original screen-selected baked/base PSO as a
    // complete fallback; never alter another path's automatic detail mask.
    std::shared_ptr<const macro::SurfaceRayBinding> surfaceRayBinding;
    std::shared_ptr<const macro::SurfaceRayShaderSource> surfaceRaySource;
    bool surfaceRayBound=false;
    const bool strataGraphBind=boundGraph&&selectedRayIndexBound&&!submit&&
        canSubmitStrataGpuPacket(it,it.gpuIndexed,1)&&macroStrataRayBound(it,it.gpuIndexed)==selectedRayIndexBound;
    const bool icbGraphBind=batchGraph&&gpuInstances&&batchGraph->requestedIndices&&
        batchGraph->requestedIndices==macroIcbRayIndices(batchGraph->icbGroup,{items,count});
    const bool mdiGraphBind=batchGraph&&!gpuInstances&&batchGraph->icbGroup==UINT32_MAX&&batchGraph->requestedIndices;
    std::vector<std::shared_ptr<const macro::SurfaceRayBinding>> graphMembers;
    const bool graphRoute=!tilePass&&(submit||strataGraphBind||mdiGraphBind||icbGraphBind)&&
        (!macroTemporalTracking_||(!strataGraphBind&&!icbGraphBind))&&
        macroSurfaceRayMainPass_&&phase==1&&!instancePalette&&count&&count<=macro::maxSurfaceRayRasterDraws;
    bool graphCandidate=it.mat&&bool(it.mat->macroSurfaceRay);
    if(graphRoute&&!graphCandidate&&count>1){
        // Baked-equivalent sorting can place the non-graph member first.
        // Refuse the mixed batch symmetrically, independent of order.
        for(uint32_t n=1;n<count;++n){
            const auto* material=modelItems_[items[n]].mat;
            if(material&&material->macroSurfaceRay){graphCandidate=true;break;}
        }
    }
    if(graphRoute&&
       count&&count<=instanceLimit_&&count<=macro::maxSurfaceRayRasterDraws&&phase==1&&
       (!gpuInstances||icbGraphBind)&&!instancePalette&&
       macroSurfaceRayMainPass_&&geometryMainView_&&!auxiliaryModelPass_&&!modelSubmissionMainEncoded_&&
       ph.valid()&&analyticBatch&&macroDepthReady&&
       (macroApplied==3||(macroAutoDetail_&&macroApplied<2&&!(screenDetail&macro::screenDetailHeight)))&&
       it.model&&it.mat&&it.prim&&it.rigid&&graphCandidate){
        surfaceRayBinding=macro::residentSurfaceRayBinding(*dev_,*it.model,*it.mat);
        uint64_t actualIndices=0;bool visible=false,compatible=bool(surfaceRayBinding);
        if(compatible){
            graphMembers.reserve(count);
            for(uint32_t n=0;n<count&&compatible;++n){
                const auto& member=modelItems_[items[n]];
                // This first batch route is same-Model, shared PBR state.
                // Baked-equivalent materials can still contain DISTINCT
                // graphs: never specialize a mixed batch from its leader.
                compatible=member.model==it.model&&member.mat&&member.prim&&member.rigid&&
                    (!macroTemporalTracking_||(!member.gpuIndexed.valid()&&
                         (!member.model->hasPortableImageAlias()||macroPortableReceiverCandidate(member))))&&
                    (strataGraphBind||!member.gpuIndexed.valid())&&!member.gpuLodAvailable&&
                    !member.displacedVertexSource&&!member.vertexOverride.valid()&&
                    !member.materialRole&&!member.shadowRole&&!member.paletteMaterials&&
                    member.inView&&member.tint.w>=.99f&&
                    !(member.flags&(kDrawTransparent|kDrawFadeDepth|kDrawActorReveal))&&
                    member.firstIndex==member.prim->firstIndex&&member.indexCount==member.prim->indexCount&&
                    member.indexCount&&member.indexCount%3u==0&&
                    (!submit||(member.firstIndex==it.firstIndex&&member.indexCount==it.indexCount))&&
                    equivalentGpuMaterial(*it.model,*it.mat,*member.model,*member.mat);
                if(!compatible)break;
                auto pin=macro::residentSurfaceRayBinding(*dev_,*member.model,*member.mat);
                if(!pin||pin->specialization!=surfaceRayBinding->specialization){compatible=false;break;}
                const auto ppm=macro::projectedDetailPixelsPerMetre(viewProj_,member.world,
                    member.prim->boundsMin,member.prim->boundsMax,int(macroSurfaceRayWidth_),int(macroSurfaceRayHeight_));
                visible|=pin->program.potentiallyVisible(ppm);
                actualIndices+=member.indexCount;
                graphMembers.push_back(std::move(pin));
            }
        }
        if((mdiGraphBind||icbGraphBind)&&actualIndices!=batchGraph->requestedIndices)compatible=false;
        if(!compatible&&count>1)++macroSurfaceRayBudget_.stats.incompatibleBatches;
        if(compatible&&visible){
            macro::AnalyticGpuParams directParams{};
            const auto cameraView=cam_.view();
            const float3 toward=normalize(float3{cameraView.at(2,0),cameraView.at(2,1),cameraView.at(2,2)});
            const auto directHeight=macro::residentHeightReliefTexture(*dev_,*it.model,*it.mat);
            if(directHeight.valid()&&macro::packHeightReliefGpu(it.mat->macro,toward,cam_.ortho,
                   clipDepthZeroToOne(),directParams)){
                const uint64_t indices=strataGraphBind?selectedRayIndexBound:actualIndices;
                // Charge all member triangles even when the GPU may cull
                // instances. One batch does not get one member's budget.
                if(macroSurfaceRayBudget_.charge(macroSurfaceRayWidth_,macroSurfaceRayHeight_,indices,count)){
                    const auto previousError=modelError_;
                    if(!macroSurfaceRaySources_)macroSurfaceRaySources_=std::make_shared<macro::SurfaceRaySourceCache>();
                    auto source=macroSurfaceRaySources_->acquire(surfaceRayBinding->program);
                    if(source){
                        uint8_t directMode=0;
                        const uint8_t directScreen=screenDetail|macro::screenDetailHeight;
                        const auto direct=modelPipeline(it,phase,instanced,gpuInstances,false,true,&directMode,true,0,-1,directScreen,nullptr,source);
                        if(direct.valid()&&directMode==3&&dev_->setPipelineChecked(direct)){
                            ph=direct;surfaceRaySource=std::move(source);surfaceRayBound=true;
                            macroApplied=directMode;macroHeightTexture=directHeight;macroDepthParams=directParams;
                            if(appliedScreenDetail)*appliedScreenDetail=directScreen;
                        }
                    }
                    if(!surfaceRayBound){
                        ++macroSurfaceRayBudget_.stats.pipelineFallbacks;
                        modelError_=previousError;currentPipe_={};lastItem_=nullptr;
                        if(!dev_->gpuHealthy())return false;
                    }
                }
            }
        }
        if(!surfaceRayBound){surfaceRayBinding.reset();graphMembers.clear();}
    }
    // A missing MRT permutation (e.g. strict precompiled Metal archives) disables the G-buffer
    // from the next frame on instead of dropping models every frame.
    if (!ph.valid() && surfaceGBufferPass_ && phase == 1 && !warmingPending_) {
        if(aoMotionRasterPass_)aoMotionRasterBroken_=true;
        else if(indirectDiffuseGBufferPass_)indirectDiffuseGBufferBroken_=true;
        else surfaceGBufferBroken_=true;
    }
    if (!ph.valid()){if(aoReplayCapture_&&phase==1)aoReplayComplete_=false;return false;}
    const auto conventionalPipe=ph;
    bool virtualReceiver=false,localSurfaceReceiver=false;
    // Ordinary batching is not a VSM certificate. For animated instances
    // verify every member, not only the representative ModelItem. Never
    // split or reorder an already selected ordinary batch to force VSM.
    bool animatedVsmBatch=false;
    bool vsmBatchQualified=true;
    if(instanced&&submit&&phase==1&&!gpuInstances&&!instancePalette&&
       (sunVsmColourResourcesCurrent()||localVsmSurfaceModelCurrent())){
        const bool bakedBatch=it.baked&&it.sunVsmCertifiedShaderPose;
        const bool windBatch=it.sunVsmCertifiedWind;
        if(bakedBatch||windBatch){
            animatedVsmBatch=count<=instanceLimit_&&it.model&&it.prim&&it.mat&&
                it.joints<0&&it.morph<0&&!it.vertexOverride.valid()&&
                !it.model->geometryPoolPage&&!it.model->gpuBaseVertex&&!it.model->gpuFirstIndex;
            for(uint32_t k=0;k<count&&animatedVsmBatch;++k){
                const auto& member=modelItems_[items[k]];
                // Exact material and original primitive identity make all
                // shared shader state, atlas/palette and graph bindings
                // identical. Per-instance world/anim values may differ.
                animatedVsmBatch=member.model==it.model&&member.prim==it.prim&&member.mat==it.mat&&
                    member.firstIndex==it.firstIndex&&member.indexCount==it.indexCount&&
                    member.baked==it.baked&&member.sunVsmCertifiedShaderPose==it.sunVsmCertifiedShaderPose&&
                    member.sunVsmCertifiedWind==it.sunVsmCertifiedWind&&
                    member.joints<0&&member.morph<0&&!member.vertexOverride.valid()&&
                    !member.gpuIndexed.valid()&&!member.gpuLodAvailable&&!member.gi&&
                    !member.materialRole&&!member.shadowRole&&!member.particleSide&&!member.paletteMaterials&&
                    member.lodThreshold>=1.f&&!member.lodInvert&&member.gpuLodFadeWidth==0&&
                    member.tint.w>=.99f&&member.dissolve<=0&&
                    !(member.flags&(kDrawNoReceiveShadow|kDrawUnlit|kDrawActorReveal|kDrawTransparent))&&
                    std::isfinite(member.anim.x)&&std::isfinite(member.anim.y)&&
                    std::isfinite(member.anim.z)&&std::isfinite(member.anim.w);
            }
            vsmBatchQualified=animatedVsmBatch;
        }else{
            // Preserve the established rigid directional batch path,
            // but never let a rigid representative admit a mixed batch.
            for(uint32_t k=0;k<count;++k){
                const auto& member=modelItems_[items[k]];
                if(member.sunVsmCertifiedWind||member.sunVsmCertifiedShaderPose||member.baked||
                   member.joints>=0||member.morph>=0||member.vertexOverride.valid()){
                    vsmBatchQualified=false;break;
                }
            }
        }
    }
    bool exactResidentReceiver=false,coarseResidentReceiver=false;
#if defined(AIVERSE_STRATA_STAGING_ENABLED)
    if(dev_&&it.sunVsmResidentPacket&&!instanced&&sunVsmCheckedBorrowing()&&
       it.sunVsmResidentPacket->view()==sunVsmAudience_.view&&
       &it.sunVsmResidentPacket->model()==it.model&&it.sunVsmResidentPacket->current(*dev_)&&
       it.prim&&it.rigid&&it.firstIndex==it.prim->firstIndex&&it.indexCount==it.prim->indexCount&&
       !it.gpuIndexed.valid()&&!it.gpuLodAvailable)
        exactResidentReceiver=true;
    // The full caster cohort has already been compared by the ordinary
    // checked borrower path. Revalidate the selected approximate receiver
    // view/fence and actual indexed range independently from exact leaf proof.
    if(dev_&&it.sunVsmCoarseResidentPacket&&!it.sunVsmResidentPacket&&!instanced&&
       it.sunVsmResidentRasterRole==SunVsmResidentRasterRole::CameraReceiver&&
       sunVsmCheckedBorrowing()&&sunVsmBorrowMatched_&&it.model&&
       it.sunVsmCoarseResidentPacket->matchesCoarseReceiverRaster(*dev_,*it.model,
           sunVsmAudience_.view,viewProj_,sceneW_,sceneH_,clipDepthZeroToOne())&&
       it.prim&&it.rigid&&!it.castShadow&&!it.inShadow&&
       it.firstIndex==it.prim->firstIndex&&it.indexCount==it.prim->indexCount&&
       it.indexCount&&it.indexCount%3u==0&&!it.gpuIndexed.valid()&&!it.gpuLodAvailable)
        coarseResidentReceiver=true;
#endif
    const bool residentReceiver=exactResidentReceiver||coarseResidentReceiver;
    // Obtain the baseline pipeline first. Optional compiler/pipeline
    // failure never replaces a valid ordinary draw with missing geometry.
    // Ordinary main-pass MACRO appearance/relief receivers are admitted: the
    // injector rewrites their refined-position shadow call. Tile replay,
    // checked receivers, surface rays and slabs keep the conventional map.
    if(submit&&phase==1&&sunVsmColourResourcesCurrent()&&vsmBatchQualified&&!tilePass&&!checkedMacro&&
       !gpuInstances&&!instancePalette&&!surfaceRayBound&&!slabApplied&&
       it.mat&&it.model&&!(it.flags&(kDrawNoReceiveShadow|kDrawUnlit|kDrawActorReveal))&&
       (!it.model->hasPortableImageAlias()||residentReceiver)&&!it.materialRole&&!it.particleSide&&
       (it.rigid||it.sunVsmCertifiedVertexStream||it.sunVsmCertifiedShaderPose||it.sunVsmCertifiedWind)&&
       (it.mat->alpha==AlphaMode::Opaque||sunVsmEquivalentCutout(*it.mat))&&it.tint.w>=.99f&&it.dissolve<=0&&
       (!it.mat->shaderGraph||it.sunVsmCertifiedWind)&&!it.paletteMaterials){
        // No VSM-specific state leaked into an unrelated ordinary compile
        // error. The existing cache owns/polls/retire-fences optional PSOs.
        const auto savedError=modelError_;
        // Prefer the combined permutation, but keep the directional
        // receiver if the local permutation or packet cannot be consumed.
        if(!residentReceiver&&!macroApplied&&(!instanced||animatedVsmBatch)&&localVsmSurfaceModelCurrent()){
            const auto both=modelPipeline(it,phase,instanced,false,false,false,nullptr,false,
                0,-1,screenDetail,nullptr,{},false,true,true);
            if(both.valid()&&dev_->setPipelineChecked(both)&&bindSunVsmReceiverTextures()&&bindLocalVsmSurfaceModel(true)){
                ph=both;virtualReceiver=true;localSurfaceReceiver=true;
            }else{
                ++localVsmSurfaceStats_.pipelineFallbacks;
                currentPipe_={};lastItem_=nullptr;
            }
        }
        if(!virtualReceiver){
            // Same MACRO mode as the ordinary pipeline, or no VSM at all.
            uint8_t vsmMacro=0;
            const auto candidate=modelPipeline(it,phase,instanced,false,false,macroApplied!=0,&vsmMacro,analyticBatch,
                0,-1,screenDetail,nullptr,{},false,true);
            if(candidate.valid()&&vsmMacro==macroApplied&&dev_->setPipelineChecked(candidate)&&bindSunVsmReceiverTextures()){
                ph=candidate;virtualReceiver=true;
            }else{
                ++sunVsmLightingStats_.pipelineFallbacks;
                currentPipe_={};lastItem_=nullptr;
            }
        }
        modelError_=savedError;
    }
    if(submit&&phase==1&&!virtualReceiver&&localVsmSurfaceModelCurrent()&&vsmBatchQualified&&!tilePass&&!checkedMacro&&
       (!instanced||animatedVsmBatch)&&!gpuInstances&&!instancePalette&&!macroApplied&&!surfaceRayBound&&!slabApplied&&
       it.mat&&it.model&&!(it.flags&(kDrawNoReceiveShadow|kDrawUnlit|kDrawActorReveal))&&
       !it.model->hasPortableImageAlias()&&!it.materialRole&&!it.particleSide&&
       (it.rigid||it.sunVsmCertifiedVertexStream||it.sunVsmCertifiedShaderPose||it.sunVsmCertifiedWind)&&
       (it.mat->alpha==AlphaMode::Opaque||sunVsmEquivalentCutout(*it.mat))&&it.tint.w>=.99f&&it.dissolve<=0&&
       (!it.mat->shaderGraph||it.sunVsmCertifiedWind)&&!it.paletteMaterials){
        const auto savedError=modelError_;
        const auto candidate=modelPipeline(it,phase,instanced,false,false,false,nullptr,false,
            0,-1,screenDetail,nullptr,{},false,false,true);
        modelError_=savedError;
        if(candidate.valid()&&dev_->setPipelineChecked(candidate)&&bindLocalVsmSurfaceModel()){
            ph=candidate;localSurfaceReceiver=true;
        }else{
            ++localVsmSurfaceStats_.pipelineFallbacks;
            currentPipe_={};lastItem_=nullptr;
        }
    }
    if (!(ph == currentPipe_)) {
        if(tilePass||checkedMacro||checkedStrataIcb){
            if(!dev_->setPipelineChecked(ph))return false;
        }else if(!surfaceRayBound&&!virtualReceiver&&!localSurfaceReceiver)dev_->setPipeline(ph);
        currentPipe_ = ph;
        // RT reflections replace the reflections of opaque models: the light map's glossy "lit ground along the
        // reflected ray" estimate (dynLight ds) is off for them while a traced scene is published (no double count).
        if (phase != 0) { lights.bind(5, 9, -1, !(rtReflectionsFrame_ && phase == 1)); bindTrace(10); bindSceneTextures(11, 12); }
    }
    // Even if the model pipeline is already bound, another pass may have
    // changed the texture/uniform state. Always refresh this opt-in borrow.
    const Material& mt = *it.mat;
    if(phase==1&&it.particleSide==1&&it.particleTraceEligible&&(macroApplied==2||macroApplied==4)){
        particleOwnerMode_=macroApplied;
        particleOwner_.surface=macroDepthParams;
        particleOwner_.scaleOffset={mt.uvScale.x,mt.uvScale.y,mt.uvOffset.x,mt.uvOffset.y};
        particleOwner_.rotation={std::cos(mt.uvRotation),std::sin(mt.uvRotation),mt.normalScale,resolvedBc5Normal(*it.model,mt)?1.f:0.f};
        particleOwnerNormal_=resolvedMaterialTexture(*it.model,mt,&Material::normalTex);
        particleOwnerHeight_=macroHeightTexture;
    }
    if(phase==1&&it.particleSide==2&&particleOwnerMode_){
        dev_->setUniforms(4,&particleOwner_,sizeof(particleOwner_));
        if(particleOwnerMode_==4)dev_->setTexture(15,particleOwnerHeight_);
    }
    if(tilePass&&!nativeReceiver)dev_->setUniforms(7,tileUniforms,sizeof(*tileUniforms));
    if(slabApplied){
        // Phase 2 borrows the current view's immutable opaque snapshot.
        // Refresh both resources and the independent packet for every draw.
        bindSceneTextures(11,12);
        dev_->setUniforms(6,&slabParams,sizeof(slabParams));
    }else if(macroApplied>=2){
        if(macroApplied>=3)dev_->setTexture(macro::heightReliefTextureSlot,macroHeightTexture);
        dev_->setUniforms(6,&macroDepthParams,sizeof(macroDepthParams));
    }else if(macroApplied==1){
        macro::AppearanceGpuParams params;
        // UVs are the material chart; identical instances intentionally share
        // the pattern. No camera, pixel, draw ordinal or LOD triangle seed.
        if(!macro::packAppearanceGpu(mt.macro,0,params))return false;
        dev_->setUniforms(6,&params,sizeof(params));
    }
    const auto* candidateGraph=mt.shaderGraph&&int(matQuality_)>=mt.shaderGraph->minQuality?mt.shaderGraph.get():nullptr;
    const bool availableAlphaR8=mt.alpha==AlphaMode::Mask&&(phase!=3||selectionMaskPass_)&&
        resolvedMaterialAlphaCoverage(*it.model,mt).valid();
    const bool materialPalette=phase==1&&(instancePalette||it.paletteMaterials);
    const bool allowVirtual=(phase==1||phase==2)&&!materialPalette;
    const bool dynamicGi=(phase==1||phase==2)&&dynamicGiAtlas_.valid();
    ModelVirtualTextureBinding vt;
    const bool availableVirtual=allowVirtual&&resolveModelVirtualTexture(*it.model,mt,vt);
    const auto sampling=modelSamplingPlan(dev_->maxFragmentTextureSlots(),candidateGraph?candidateGraph->textures.size():0,
        candidateGraph!=nullptr,candidateGraph&&candidateGraph->usesVirtualTexture,availableVirtual,dynamicGi,availableAlphaR8,allowVirtual);
    const auto* activeGraph=sampling.graph?candidateGraph:nullptr;
    const bool drawVt=sampling.virtualTexture;
    if((phase==1||phase==2)&&modelEnvironment_.valid()){
        const float params[4]={modelEnvironmentRotation_,modelEnvironmentIntensity_,0.f,0.f};
        dev_->setUniforms(6,params,sizeof params);dev_->setTexture(13,modelEnvironment_);
    }
    if((phase==1||phase==2)&&reflectionProbesBound()){
        // Same slot rule as modelPipeline (one free slot after every other sampler of the permutation).
        const bool capture=lumaMaterialCapture_||lumaSurfaceCapture_;
        const int used=std::max(modelUsedTextureSlots(sampling,activeGraph?activeGraph->textures.size():0,false,dynamicGi,
                                             modelEnvironment_.valid()),
            modelMacroUsedTextureSlots(macroApplied,dynamicGi&&macroApplied!=0,
                macroApplied!=0&&activeGraph==wind::windRigGraph().get(),activeGraph?activeGraph->textures.size():0));
        const int slot=modelReflectionProbeSlot(used,true,false,capture);
        if(slot>=0)dev_->setTexture(slot,probeAtlas_);
    }
    const int atlasSlot=sampling.atlasSlot,tableSlot=sampling.tableSlot;
    if(dynamicGi) {
        // Match the exact active shader permutation, including fallback.
        // Never overwrite the MACRO U6/tex13 binding on a native hit route.
        const bool macroGi=macroApplied!=0;
        const bool macroWind=macroGi&&activeGraph==wind::windRigGraph().get();
        dev_->setUniforms((drawVt||macroGi)?7:6,dynamicGiUniforms_.data(),dynamicGiUniforms_.size()*sizeof(float));
        dev_->setTexture(macroGi?(macroWind?16:14):sampling.dynamicGiSlot,dynamicGiAtlas_);
    }
    const auto afterPipeBind = tracePreparation ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    // Upload the whole instance block declared by this backend's shader variant.
    const bool colourDraw = drawCallDebug_ && geometryMainView_ && (phase == 1 || phase == 2);
    const float4 callColour = colourDraw ? drawCallDebugColor(++debugMainDrawId_) : float4{1, 1, 1, 1};
    // Each indirect instance can index the PBR factors for its own material
    // without changing geometry, textures or the per-model node transform.
    // Kept separate from the existing per-vertex mesh material palettes.
    // Palette has a fixed shader ABI of 64 entries. Stack storage avoids
    // allocating and freeing one vector per indirect submission.
    std::array<const Material*, kMaxMaterialPalette> instanceMaterialSlots{};
    size_t instanceMaterialSlotCount = 0;
    if (!gpuInstances) {
        const uint32_t slots = instanced ? instanceLimit_ : 1u;
        instData_.assign(size_t(slots) * 36, 0.0f);
        for (uint32_t i = 0; i < count; ++i) {
            const auto& part = modelItems_[items[i]];
            uint32_t materialSlot = 0;
            if (instancePalette) {
                const auto last = instanceMaterialSlots.begin() + instanceMaterialSlotCount;
                const auto found = std::find(instanceMaterialSlots.begin(), last, part.mat);
                if (found == last) {
                    // The independent preflight in drawModelIndirectBatch
                    // already checked the same fixed 64-material limit.
                    if (instanceMaterialSlotCount == kMaxMaterialPalette) return false;
                    materialSlot = uint32_t(instanceMaterialSlotCount);
                    instanceMaterialSlots[instanceMaterialSlotCount++] = part.mat;
                } else {
                    materialSlot = uint32_t(found - instanceMaterialSlots.begin());
                }
            }
            // Native MRT reserves lod.z for the exact compact frame-local
            // source owner. Palette permutations are rejected above; all
            // normal and scratch replay instance blocks remain unchanged.
            if(nativeReceiver)materialSlot=macro::selectedOpaqueOwner(false,items[i]);
            // A grouped GPU LOD submission may be sorted differently from
            // preparation. Each command carries its stable row in firstInstance.
            const bool groupedLod=!submit && instanced && phase==1 && it.gpuLodFadeWidth>0 &&
                                  gpuModelCommandsReady_ && items[i]<gpuModelSlots_.size() &&
                                  gpuModelSlots_[items[i]]<gpuModelRecords_.size() &&
                                  !tilePass && !instancePalette && !batchGraph;
            const uint32_t row=groupedLod ? (gpuModelRecords_[gpuModelSlots_[items[i]]].command.firstInstance-256u)>>6 : i;
            packModelInstance(part, phase, callColour,
                              instData_.data() + size_t(row) * 36, materialSlot);
        }
    }
    const auto afterInstanceBuild = tracePreparation ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    if (!gpuInstances)
        dev_->setUniforms(0, instData_.data(), instData_.size() * sizeof(float));
    const auto afterInstanceUpload = tracePreparation ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    // GI draws rebind tex7 / tex8 (lightmap, mask or probes): restore the model's own textures after them
    const bool newModel = !lastItem_ || lastItem_->model != it.model || (phase != 0 && lastItem_->gi != 0);
    // As in a state-oriented render batch, Material* identity does not decide
    // whether to upload U2. Distinct instances of the same GPU state share
    // shader parameters; geometry/model-specific state is handled separately.
    // GI can override sampled bindings, so the texture stage below still
    // refreshes those slots after a GI draw.
    const bool materialStateChanged = !lastItem_ ||
        ((lastItem_->mat != it.mat || lastItem_->model != it.model) &&
         !equivalentGpuMaterial(*lastItem_->model, *lastItem_->mat, *it.model, mt));
    const bool actorRevealChanged = lastItem_ &&
        ((lastItem_->flags ^ it.flags) & (kDrawActorReveal | kDrawNoSnowCoat)) != 0;
    if (materialStateChanged || actorRevealChanged || it.particleSide || (lastItem_&&lastItem_->particleSide)) {
        ModelSubsurfaceUniforms mu{};
        static_cast<ModelMaterialUniforms&>(mu)=packModelMaterialU2(mt,resolvedLinearEmissive(*it.model,mt),resolvedLinearBaseColor(*it.model,mt),resolvedBc5Normal(*it.model,mt));
        if(phase==1&&it.particleSide){
            // Opaque PBR has no VIVID eye optics. These parameters need no texture or UBO slot.
            std::memcpy(mu.eyeOptics,&it.particleParams,sizeof(mu.eyeOptics));
            if(it.particleParams.z<0.f)mu.misc[3]=float(int(mu.misc[3])&~6);
        } else if (mt.shading == ShadingModel::Pbr && !it.particleSide && !(it.flags & kDrawNoSnowCoat) &&
                   lighting.snowCoat > 0.0f && std::isfinite(lighting.snowCoat)) {
            // Seasonal snow coat (Lighting::snowCoat). PBR materials have no eye optics; z = w = -2 marks this row.
            mu.eyeOptics[0] = std::min(lighting.snowCoat, 1.0f); mu.eyeOptics[1] = 1.0f;
            mu.eyeOptics[2] = -2.0f; mu.eyeOptics[3] = -2.0f;
        }
        const bool subsurfaceRows = subsurfaceShaderActive(mt);
        if (subsurfaceRows) packModelSubsurfaceRows(mu, mt);
        if (phase != 0 && geometryMainView_ && (it.flags & kDrawActorReveal) && actorReveal.w > 0) {
            mu.reveal[0]=actorReveal.x;mu.reveal[1]=actorReveal.y;mu.reveal[2]=actorReveal.z;mu.reveal[3]=actorReveal.w;
            const float3 centre{actorReveal.x,actorReveal.y,actorReveal.z};
            const float3 axis=normalize(cam_.ortho ? cam_.eye()-cam_.target : cam_.eye()-centre);
            mu.revealAxis[0]=axis.x;mu.revealAxis[1]=axis.y;mu.revealAxis[2]=axis.z;
            mu.revealAxis[3]=cam_.ortho ? 0.f : 1.f/std::max(.01f,length(cam_.eye()-centre));
        }
        dev_->setUniforms(2, &mu, subsurfaceRows ? sizeof(ModelSubsurfaceUniforms) : sizeof(ModelMaterialUniforms));
    }
    const bool windGraph=activeGraph==wind::windRigGraph().get();
    if (materialStateChanged || newModel || windGraph) {
        const int graphTextureSlot=windGraph&&macroApplied?14:sampling.graphSlot;
        auto tex = [&](int Material::* slot,gfx::TextureHandle def){
            return resolvedMaterialTexture(*it.model,mt,slot,def);
        };
        dev_->setTexture(1,tex(&Material::baseTex,white_));
        if(mt.alpha==AlphaMode::Mask&&sampling.alphaR8){
            const auto coverage=resolvedMaterialAlphaCoverage(*it.model,mt);
            if(coverage.valid())dev_->setTexture(15,coverage);
        }
        if(activeGraph)for(size_t i=0;i<activeGraph->textures.size();++i)
            dev_->setTexture(graphTextureSlot+int(i),resolvedGraphSourceTexture(*it.model,mt,i,white_));
        if(phase!=0){
            dev_->setTexture(2,tex(&Material::mrTex,white_));
            dev_->setTexture(3,tex(&Material::normalTex,flatNormal_));
            dev_->setTexture(4,subsurfaceThicknessInOcclusionSlot(mt,mt.subsurface)
                ? resolvedSubsurfaceThicknessTexture(*it.model,mt,white_) : tex(&Material::occlusionTex,white_));
            dev_->setTexture(5,tex(&Material::emissiveTex,white_));
            dev_->setTexture(6,tex(&Material::teamTex,black_));
        }
    }
    // Resolve every submission, not just on material pointer changes:
    // the scene may switch a Horizon archive generation between frames.
    // Shader variants use two spare built-in fragment slots (13/14) and
    // one U6 vec4. The original tex1 remains bound as fallback.
    if (drawVt) {
            ModelVirtualTextureUniforms params;
            params.layer = float(vt.layer);
            params.gutterPixels = vt.gutterPixels;
            params.addressU = float(uint32_t(vt.addressU));
            params.addressV = float(uint32_t(vt.addressV));
            dev_->setTexture(atlasSlot,vt.physicalAtlas);
            dev_->setTexture(tableSlot,vt.pageTable);
            if(vt.indexedMipTable) {
                ModelVirtualTextureTrilinearUniforms trilinear;
                trilinear.base=params;
                trilinear.widthPixels=vt.virtualWidthPixels;
                trilinear.heightPixels=vt.virtualHeightPixels;
                trilinear.mipLevels=float(vt.virtualMipLevels);
                trilinear.mipBias=vt.virtualMipBias;
                trilinear.anisotropyTaps=float(vt.virtualAnisotropyTaps);
                dev_->setUniforms(6,&trilinear,sizeof(trilinear));
            } else dev_->setUniforms(6,&params,sizeof(params));
    }
    if (newModel) {
        dev_->setTexture(7, it.model->baked.tex.valid() ? it.model->baked.tex : white_);
        dev_->setTexture(8, it.model->morphTex.valid() ? it.model->morphTex : white_);
    }
    if(phase==1&&it.particleSide==2&&particleOwnerMode_) dev_->setTexture(7,particleOwnerNormal_);
    if (it.gi && (phase == 1 || phase == 2)) bindBakedGI(it);
    if (instancePalette) {
        float palette[kMaxMaterialPalette * 8] = {};
        for (size_t i = 0; i < instanceMaterialSlotCount; ++i) {
            const auto& material = *instanceMaterialSlots[i];
            float* p = palette + i * 8;
            p[0] = material.baseColor.x; p[1] = material.baseColor.y;
            p[2] = material.baseColor.z; p[3] = material.baseColor.w;
            p[4] = material.metallic; p[5] = material.roughness;
        }
        dev_->setUniforms(3, palette, sizeof palette);
    } else if (phase == 1 && it.paletteMaterials) {
        float palette[kMaxMaterialPalette * 8] = {};
        for (size_t i = 0; i < it.paletteMaterials->size(); ++i) {
            const auto& m = (*it.paletteMaterials)[i];
            float* p = palette + i * 8;
            p[0] = m.baseColor.x; p[1] = m.baseColor.y; p[2] = m.baseColor.z; p[3] = m.baseColor.w;
            p[4] = m.metallic; p[5] = m.roughness;
        }
        dev_->setUniforms(3, palette, sizeof palette);
    }
    if (it.joints >= 0) dev_->setUniforms(3, jointData_.data() + it.joints, kJointFloats * sizeof(float));
    else if (it.baked && (!lastItem_ || !lastItem_->baked || lastItem_->prim != it.prim)) {
        float pal[80] = {};
        for (size_t j = 0; j < it.prim->jointPalette.size() && j < 80; ++j) pal[j] = float(it.prim->jointPalette[j]);
        dev_->setUniforms(3, pal, sizeof pal);
    }
    if (it.morph >= 0) {
        // U4 std140/MSL: 64 sparse weights, 64 source channel IDs,
        // then two vec4 metadata records (136 floats / 544 bytes).
        static_assert(kMaxMorphTargets==64,
            "Update Metal/GLSL morph palette when changing CPU capacity");
        constexpr size_t kSlots=size_t(kMaxMorphTargets);
        float mo[2*kMaxMorphTargets+8] = {};
        std::memcpy(mo,morphData_.data()+it.morph,
                    2*kSlots*sizeof(float));
        mo[2*kSlots+0]=float(it.prim->morphTexel);
        mo[2*kSlots+1]=float(it.prim->firstVertex);
        mo[2*kSlots+2]=float(it.prim->vertexCount);
        mo[2*kSlots+3]=float(it.prim->morphTargets);
        mo[2*kSlots+4]=float(it.model->morphTexWidth);
        mo[2*kSlots+5]=morphData_[size_t(it.morph)+2*kSlots];
        dev_->setUniforms(4,mo,sizeof mo);
    }
    if(aoMotionDeformedRasterPass_&&phase==1&&(it.joints>=0||it.baked||it.morph>=0)&&
       !dynamicGi&&!modelEnvironment_.valid()&&!activeGraph&&!drawVt&&!it.gi&&!materialPalette&&
       (it.mat->normalTex<0||matQuality_==MaterialQuality::Low)&&!subsurfaceShaderActive(*it.mat)){
        const auto row=it.opaqueAoMotionRow;
        const AoMotionDeformedPose* prior=row&&row<=aoMotionPreviousPoses_.size()?aoMotionPreviousPoses_[row-1].get():nullptr;
        const hybrid::HybridAoPreviousPose emptyPose{};const hybrid::HybridAoPreviousMorph emptyMorph{};
        dev_->setUniforms(6,prior?&prior->pose:&emptyPose,sizeof emptyPose);
        dev_->setUniforms(7,prior?&prior->morph:&emptyMorph,sizeof emptyMorph);
    }
    dev_->setVertexBuffer(it.vertexOverride.valid() ? it.vertexOverride : it.model->vb);
    dev_->setIndexBuffer(it.model->ib);
    if (!submit) {
        if (tracePreparation) {
            static uint32_t samples = 0;
            static double sums[4] = {};
            const auto ms = [](auto a, auto b) {
                return std::chrono::duration<double, std::milli>(b - a).count();
            };
            sums[0] += ms(prepStart, afterPipeBind);
            sums[1] += ms(afterPipeBind, afterInstanceBuild);
            sums[2] += ms(afterInstanceBuild, afterInstanceUpload);
            sums[3] += ms(afterInstanceUpload, std::chrono::steady_clock::now());
            if (++samples == 600) {
                std::fprintf(stderr,
                    "[model-prep] avg/600 pipeline=%.4f instance-build=%.4f instance-upload=%.4f material-bind=%.4f ms\n",
                    sums[0]/samples, sums[1]/samples, sums[2]/samples, sums[3]/samples);
                samples = 0;
                for (double& v : sums) v = 0.0;
            }
        }
        if(surfaceRayBound&&strataGraphBind){
            boundGraph->surfaceRay=surfaceRayBinding;boundGraph->surfaceRaySource=surfaceRaySource;
            boundGraph->surfaceRayIndexBound=selectedRayIndexBound;
        }
        if(surfaceRayBound&&(mdiGraphBind||icbGraphBind)){
            batchGraph->source=surfaceRaySource;batchGraph->members=std::move(graphMembers);
        }
        if(appliedMacro)*appliedMacro=macroApplied;
        return true; // Bind shared state for one indirect multi-draw.
    }
    // Only immutable, static pooled rigid Models use Vulkan-standard indexed
    // vertexOffset semantics, matching the indirect command path. Other
    // imported/posed/morphed RHI draws keep their legacy vertex-ID behavior.
    const bool canonicalVulkan = dev_->info().backend == gfx::Backend::Vulkan &&
        vulkanPooledMdiAddressingEnabled() && it.model->geometryPoolPage &&
        (it.flags & kDrawStatic) && it.rigid && it.joints < 0 &&
        it.morph < 0 && !it.baked && !it.mat->shaderGraph;
    if(checkedMacro){
        if(!dev_->drawIndexedChecked(it.indexCount,it.firstIndex+it.model->gpuFirstIndex,
             int32_t(it.model->gpuBaseVertex),count,canonicalVulkan)||!dev_->gpuHealthy())return false;
    }else if(virtualReceiver||localSurfaceReceiver){
        const auto failed=[&](){
            if(residentSplit)++modelStats_.sunVsmResidentRaster.checkedDrawFailures;
            return false;
        };
        if(!dev_->drawIndexedChecked(it.indexCount,it.firstIndex+it.model->gpuFirstIndex,
                int32_t(it.model->gpuBaseVertex),count,canonicalVulkan)){
            if(!dev_->gpuHealthy())return failed();
            if(localSurfaceReceiver)++localVsmSurfaceStats_.pipelineFallbacks;
            if(virtualReceiver)++sunVsmLightingStats_.pipelineFallbacks;
            virtualReceiver=false;localSurfaceReceiver=false;ph=conventionalPipe;currentPipe_={};lastItem_=nullptr;
            if(!dev_->setPipelineChecked(ph))return failed();
            currentPipe_=ph;
            if(!dev_->drawIndexedChecked(it.indexCount,it.firstIndex+it.model->gpuFirstIndex,
                    int32_t(it.model->gpuBaseVertex),count,canonicalVulkan))return failed();
        }
        if(residentSplit&&!dev_->gpuHealthy())return failed();
    }else if(residentSplit){
        // No Metal mesh shader shortcut for the certified indexed ranges.
        // Count only a checked RHI submission; a refused draw is not evidence.
        if(!dev_->drawIndexedChecked(it.indexCount,it.firstIndex+it.model->gpuFirstIndex,
                int32_t(it.model->gpuBaseVertex),count,canonicalVulkan)||!dev_->gpuHealthy()){
            ++modelStats_.sunVsmResidentRaster.checkedDrawFailures;
            currentPipe_={};lastItem_=nullptr;return false;
        }
    }else if(surfaceRayBound){
        if(!dev_->drawIndexedChecked(it.indexCount,it.firstIndex+it.model->gpuFirstIndex,
               int32_t(it.model->gpuBaseVertex),count,canonicalVulkan)){
            ++macroSurfaceRayBudget_.stats.drawFailures;
            macroSelectedCommands_.block(macro::SelectedOpaqueBlocker::InvalidCommand);
            currentPipe_={};lastItem_=nullptr;return false;
        }
        ++macroSurfaceRayBudget_.stats.directDraws;
        if(count>1){++macroSurfaceRayBudget_.stats.instancedDraws;macroSurfaceRayBudget_.stats.batchMembers+=count;}
        if(it.model->hasPortableImageAlias())++macroSurfaceRayBudget_.stats.portableDraws;
    }else {
        bool encoded=false;
        if (phase==1 && !virtualReceiver && !gpuInstances && !it.sunVsmResidentPacket &&
            it.model->hasPortableImageAlias() &&
            dev_->info().backend==gfx::Backend::Metal && (count==1 || (count>1 && (it.flags&kDrawStatic))) &&
            instData_.size()>=36) {
            struct MeshDraw { float instance[36]; mat4 view; ModelMaterialUniforms material; };
            static_assert(sizeof(MeshDraw)==368);
            MeshDraw draw{};
            std::copy_n(instData_.data(),36,draw.instance);
            draw.view=viewProj_;
            draw.material=packModelMaterialU2(mt);
            const auto groups=it.prim && it.firstIndex==it.prim->firstIndex && it.indexCount==it.prim->indexCount
                ? it.prim->meshletRange : gfx::MeshletRange{};
            const auto first=it.firstIndex+it.model->gpuFirstIndex;
            const auto base=int32_t(it.model->gpuBaseVertex);
            if (count==1)
                encoded=dev_->drawMeshTriangles(it.indexCount,first,base,&draw,sizeof(draw),groups);
#if defined(__APPLE__)
            else if (groups.buffer.valid() && groups.count && count<=instanceLimit_ &&
                     std::all_of(items,items+count,[&](uint32_t slot) {
                         const auto& member=modelItems_[slot];
                         return (member.flags&kDrawStatic) && member.model==it.model && member.prim==it.prim;
                     })) {
                if (auto* metal=dynamic_cast<gfx::MetalIndirectEncoder*>(dev_))
                    encoded=metal->drawCookedMeshInstances(it.indexCount,first,base,&draw,sizeof(draw),groups,
                                                           instData_.data(),instData_.size()*sizeof(float),count);
            }
#endif
        }
        if (!encoded && canonicalVulkan)
            dev_->drawIndexedCanonical(it.indexCount,it.firstIndex+it.model->gpuFirstIndex,
                                       int32_t(it.model->gpuBaseVertex),count);
        else if (!encoded)
            dev_->drawIndexed(it.indexCount, it.firstIndex + it.model->gpuFirstIndex,
                              int32_t(it.model->gpuBaseVertex), count);
    }
    if(residentSplit){
        const auto pass=sunVsmResidentRasterPass(phase,geometryMainView_,auxiliaryModelPass_,farShadowPass_,
            probeBakePass_,planarMirrorPass_,lumaMaterialCapture_,lumaSurfaceCapture_);
        modelStats_.sunVsmResidentRaster.record(it.sunVsmResidentRasterRole,pass,it.indexCount/3u);
        if(pass==SunVsmResidentRasterPass::Camera&&
           it.sunVsmResidentRasterRole==SunVsmResidentRasterRole::CameraReceiver){
            if(virtualReceiver&&coarseResidentReceiver)++sunVsmLightingStats_.coarseResidentVirtualDraws;
            else ++sunVsmLightingStats_.coarseResidentConventionalDraws;
        }
    }
    if(localSurfaceReceiver){
        ++localVsmSurfaceStats_.modelDraws;
        if(animatedVsmBatch){++localVsmSurfaceStats_.animatedInstancedDraws;
            localVsmSurfaceStats_.animatedInstanceMembers+=count;}
        if(virtualReceiver)++localVsmSurfaceStats_.combinedModelDraws;
        if(dynamicGi)++localVsmSurfaceStats_.dynamicGiModelDraws;
        if(modelEnvironment_.valid())++localVsmSurfaceStats_.environmentModelDraws;
        if(it.sunVsmCertifiedVertexStream)++localVsmSurfaceStats_.predeformedModelDraws;
        if(it.mat->alpha==AlphaMode::Mask)++localVsmSurfaceStats_.animatedMaskModelDraws;
        if(it.sunVsmCertifiedWind)++localVsmSurfaceStats_.windModelDraws;
        if(it.sunVsmCertifiedShaderPose){++localVsmSurfaceStats_.animatedModelDraws;
            if(it.baked)++localVsmSurfaceStats_.bakedModelDraws;}
    }
    if(sunVsmColourPass_&&phase==1){
        if(virtualReceiver){
            ++sunVsmLightingStats_.modelDraws;
            if(exactResidentReceiver)++sunVsmLightingStats_.residentStrataModelDraws;
            if(animatedVsmBatch){++sunVsmLightingStats_.animatedInstancedDraws;
                sunVsmLightingStats_.animatedInstanceMembers+=count;}
            if(it.sunVsmCertifiedVertexStream)++sunVsmLightingStats_.predeformedModelDraws;
            if(it.mat->alpha==AlphaMode::Mask)++sunVsmLightingStats_.animatedMaskModelDraws;
            if(it.sunVsmCertifiedWind)++sunVsmLightingStats_.windModelDraws;
            if(it.sunVsmCertifiedShaderPose){++sunVsmLightingStats_.animatedModelDraws;
                if(it.baked)++sunVsmLightingStats_.bakedModelDraws;}
        }
        else ++sunVsmLightingStats_.conventionalModelDraws;
    }
    // Capture the actual indexed batch and source range for exact replay.
    if(aoReplayCapture_&&phase==1)recordAoReplay(items,count);
    // Replay is a separate GPU cost, not a second visible model submission.
    // A real gfx indexed draw was encoded, not merely staged/warmed.
    if(slabApplied)++macroSlabDraws_;
    if(!aoReplayExecuting_)for(uint32_t n=0;n<count;++n){
        const auto& submittedItem=modelItems_[items[n]];
        if(macroSelectedCommands_.active()&&phase==1){
            macro::SelectedOpaqueCommand cmd;
            cmd.kind=canonicalVulkan?macro::SelectedOpaqueKind::ModelCanonical:macro::SelectedOpaqueKind::ModelDirect;
            cmd.pipeline=ph;cmd.vertex=it.vertexOverride.valid()?it.vertexOverride:it.model->vb;cmd.index=it.model->ib;
            cmd.cpu={it.indexCount,count,it.firstIndex+it.model->gpuFirstIndex,int32_t(it.model->gpuBaseVertex),0};
            cmd.instanceOrdinal=n;cmd.macroMode=macroApplied;cmd.instancePalette=instancePalette;
            if(surfaceRayBound){cmd.surfaceRay=graphMembers[n];cmd.surfaceRaySource=surfaceRaySource;}
            recordMacroSelectedModel(items[n],phase,cmd);
        }
        noteMacroTileDemand(submittedItem,phase,macroApplied,false,surfaceRayBound);
        recordModelSubmission(submittedItem,phase,
                              count==1u?ModelSubmissionKind::Direct:
                                  ModelSubmissionKind::DirectInstanced,ph);
    }
    if(appliedMacro)*appliedMacro=macroApplied;
    lastItem_ = &it;
    modelStats_.triangles += uint64_t(it.indexCount / 3) * count;
    if (count > 1) { ++modelStats_.instancedDraws; modelStats_.drawnInstances += count; }
    ++drawCalls_;
    ++profile_.draws[size_t(phase)];profile_.instances[size_t(phase)]+=count;
    profile_.triangles[size_t(phase)]+=it.indexCount/3*count;
    return true;
}


// A single command buffer submission for multiple rigid primitives that share
// ALL shader data, vertex/index buffers, transform and pipeline. The ordinary
// pipeline remains the automatic fallback on platforms lacking indirect draws.
// Shared ordered run packer for ordinary cache misses and native receiver
// MDI. No visibility decision, no rebasing, and no expanded instance draws.
uint64_t Renderer3D::packModelIndirectCommands(const uint32_t* items,uint32_t count,
        std::vector<gfx::DrawIndexedIndirectCommand>& out) const {
    uint64_t triangles=0;
    out.clear();if(out.capacity()<count)out.reserve(count);
    for(uint32_t n=0;n<count;){
        const auto& part=modelItems_[items[n]];
        uint32_t end=n+1;
        while(end<count&&modelItems_[items[end]].prim==part.prim)++end;
        out.push_back({part.indexCount,end-n,part.firstIndex+part.model->gpuFirstIndex,
            int32_t(part.model->gpuBaseVertex),n});
        triangles+=uint64_t(part.indexCount/3u)*(end-n);n=end;
    }
    return triangles;
}

bool Renderer3D::drawModelIndirectBatch(const uint32_t* items, uint32_t count, int phase,
                                        bool instancePalette) {
    if (count < 2 || !dev_->supportsMultiDrawIndirect()) return false;
    // One Metal/CPU indirect command group inherits one fragment material
    // state. Permit VT only when ALL commands use the exact same pair of
    // atlas/page-table handles, layer and gutter. Never virtualize the
    // per-instance material palette: its command layout lacks VT identity.
    if (phase == 1 && modelVirtualTextureResolver_) {
        ModelVirtualTextureBinding first;
        const auto& firstItem = modelItems_[items[0]];
        const bool firstVt = resolveModelVirtualTexture(
            *firstItem.model,*firstItem.mat,first);
        if (firstVt && instancePalette) return false;
        for (uint32_t n = 1; n < count; ++n) {
            const auto& candidate = modelItems_[items[n]];
            ModelVirtualTextureBinding binding;
            const bool vt = resolveModelVirtualTexture(
                *candidate.model,*candidate.mat,binding);
            if (!compatibleModelVirtualTextureBinding(
                    firstVt,first,vt,binding))
                return false;
        }
    }
    const bool profileMdiCpu = profiling_ && !auxiliaryModelPass_ &&
        (phase == 0 || (phase == 1 && geometryMainView_));
    auto* cpuStages = profileMdiCpu ? &modelStats_.mdiCpuStages[size_t(phase)] : nullptr;
    if (instancePalette) {
        // Fixed 64-entry shader palette: avoid transient heap allocations in
        // this preflight, and preserve its exact material-pointer semantics.
        std::array<const Material*, kMaxMaterialPalette> unique{};
        size_t uniqueCount = 0;
        for (uint32_t n = 0; n < count; ++n) {
            const Material* m = modelItems_[items[n]].mat;
            if (std::find(unique.begin(), unique.begin() + uniqueCount, m) !=
                unique.begin() + uniqueCount) continue;
            if (uniqueCount == kMaxMaterialPalette) return false;
            unique[uniqueCount++] = m;
        }
    }
    // Vulkan's ordinary direct indexed draw uses a legacy VB binding offset
    // and cannot match a nonzero indirect vertexOffset. For explicitly opted-in
    // static pooled rigid items, drawModelBatch selects drawIndexedCanonical,
    // giving both paths the same Vulkan vertex-index semantics. Other models
    // keep the old safe fallback, including all nonpooled/deformed callers.
    if (dev_->info().backend == gfx::Backend::Vulkan) {
        for (uint32_t n = 0; n < count; ++n) {
            const auto& part = modelItems_[items[n]];
            if (!part.model->gpuBaseVertex) continue;
            if (!vulkanPooledMdiAddressingEnabled() ||
                !part.model->geometryPoolPage || !part.rigid ||
                !(part.flags & kDrawStatic) || part.joints >= 0 ||
                part.morph >= 0 || part.baked || !part.mat ||
                part.mat->shaderGraph)
                return false;
        }
    }
    // Start after preflight rejection checks: pack covers exact cache
    // signature validation and building the ordered CPU indexed commands.
    const auto packStart = cpuStages
        ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    if (cpuStages) ++cpuStages->indirectAttempts;
    const bool traceIndirect = std::getenv("AIVERSE_ICB_PROFILE") != nullptr;
    const auto indirectStart = std::chrono::steady_clock::now();
    // Exact-signature validation makes this safe across changing visibility,
    // model reloads and mixed geometry pages. Static scenes reuse layouts
    // almost every frame; avoid rebuilding the command list each time.
    // Per-view policy was resolved at beginScene. Disable caching without
    // disabling CPU MDI submission or mutating previously cached layouts.
    const bool layoutCaching = mdiLayoutCacheEnabled_;
    // A signature hit can use the already retained immutable command vector
    // directly until this synchronous drawIndexedIndirect returns. It does not
    // need a second CPU-to-CPU copy into indirectCommandScratch_.
    uint64_t triangles = 0;
    bool cacheHit = false;
    IndirectLayoutEntry* cacheEntry = nullptr;
    if (layoutCaching && count <= kMaxMdiCachedItems) {
        auto& entries = indirectLayoutCache_[size_t(phase)];
        const size_t cursor = indirectLayoutCursor_[size_t(phase)]++;
        if (cursor < kMaxMdiLayoutsPerPhase) {
            if (cursor == entries.size()) entries.emplace_back();
            cacheEntry = &entries[cursor];
            cacheEntry->lastUsedScene = indirectLayoutSceneEpoch_;
        }
    }
    if (layoutCaching && !cacheEntry)
        ++modelStats_.mdiLayoutCacheBypassed;
    if (cacheEntry) {
        // Compare exact model, revision, GPU handles and primitive geometry.
        // Unloaded assets are explicitly retired before pointers can recycle.
        cacheHit = cacheEntry->signature.size() == count;
        if (cacheHit) for (uint32_t n = 0; n < count; ++n) {
            const auto& part = modelItems_[items[n]];
            const IndirectLayoutItem current{
                part.model, part.model->geometryRevision,
                part.model->vb.id, part.model->ib.id,
                part.prim, part.indexCount, part.firstIndex,
                part.model->gpuFirstIndex, uint32_t(part.model->gpuBaseVertex)};
            if (!(cacheEntry->signature[n] == current)) {
                cacheHit = false;
                break;
            }
        }
        if (cacheHit) {
            triangles = cacheEntry->triangles;
        }
        if (traceIndirect) {
            static uint64_t cacheHits = 0, cacheMisses = 0;
            if (cacheHit) ++cacheHits; else ++cacheMisses;
            if (cacheHits + cacheMisses == 600)
                std::fprintf(stderr, "[mdi-layout] hits=%llu misses=%llu hit-rate=%.1f%% /600 submissions\n",
                    (unsigned long long)cacheHits, (unsigned long long)cacheMisses,
                    100.0 * double(cacheHits) / double(cacheHits + cacheMisses));
            if (cacheHits + cacheMisses == 600) cacheHits = cacheMisses = 0;
        }
    }
    if (!cacheHit) {
        auto& scratch = indirectCommandScratch_;
        triangles=packModelIndirectCommands(items,count,scratch);
        if (cacheEntry) {
            cacheEntry->signature.clear();
            cacheEntry->signature.reserve(count);
            for (uint32_t n = 0; n < count; ++n) {
                const auto& part = modelItems_[items[n]];
                cacheEntry->signature.push_back({
                    part.model, part.model->geometryRevision,
                    part.model->vb.id, part.model->ib.id,
                    part.prim, part.indexCount, part.firstIndex,
                    part.model->gpuFirstIndex, uint32_t(part.model->gpuBaseVertex)});
            }
            cacheEntry->commands = scratch;
            cacheEntry->triangles = triangles;
        }
    }
    // Cache hits own a stable per-entry command vector; misses build only in
    // reusable scratch. Do not mutate either source during GPU submission.
    const auto& commands = cacheHit
        ? cacheEntry->commands : indirectCommandScratch_;
    // Building CPU ICB commands on Metal has a measurable setup cost.
    // Avoid switching to indirect for tiny groups where indexed draws win.
    const size_t minimumCommands = dev_->info().backend == gfx::Backend::Metal ? indirectCommandThreshold() : 4u;
    if (commands.size() < minimumCommands) {
        if (cpuStages) {
            cpuStages->commandPackingMs += std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - packStart).count();
            ++cpuStages->underThreshold;
        }
        return false;
    }
    const auto afterGrouping = std::chrono::steady_clock::now();
    if (cpuStages) {
        cpuStages->commandPackingMs += std::chrono::duration<double, std::milli>(
            afterGrouping - packStart).count();
    }
    macro::SurfaceRayBatchReceipt graphBatch;
    if(macroSurfaceRayMainPass_&&phase==1&&!instancePalette&&count<=macro::maxSurfaceRayRasterDraws&&
       std::any_of(items,items+count,[&](uint32_t slot){
           const auto* material=modelItems_[slot].mat;return material&&bool(material->macroSurfaceRay);
       })){
        uint64_t indices=0;
        bool exact=macro::surfaceRayMdiIndexCount(commands,count,indices);
        for(const auto& c:commands){
            if(!exact)break;
            for(uint32_t n=0;n<c.instanceCount;++n){
                const auto& item=modelItems_[items[c.firstInstance+n]];
                if(c.indexCount!=item.indexCount||c.firstIndex!=uint64_t(item.firstIndex)+item.model->gpuFirstIndex||
                   c.baseVertex!=int32_t(item.model->gpuBaseVertex)){exact=false;break;}
            }
        }
        if(exact)graphBatch.requestedIndices=indices;
    }
    uint8_t appliedMacro=0;
    if (!drawModelBatch(items, count, phase, false, false, instancePalette,&appliedMacro,
            nullptr,0,-1,nullptr,{},0,nullptr,graphBatch.requestedIndices?&graphBatch:nullptr)) {
        if (cpuStages) {
            cpuStages->pipelineSetupMs += std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - afterGrouping).count();
            ++cpuStages->pipelineWarmups;
        }
        return true; // pipeline warming: no fallback draw
    }
    const auto afterPipeline = std::chrono::steady_clock::now();
    if (cpuStages) {
        cpuStages->pipelineSetupMs += std::chrono::duration<double, std::milli>(
            afterPipeline - afterGrouping).count();
    }
    const bool existingIndirectBuffer = indirectCommands_.valid();
    if (!existingIndirectBuffer) {
        gfx::BufferDesc d;
        d.type = gfx::BufferType::Indirect;
        d.usage = gfx::Usage::Dynamic;
        d.snapshotUpdates = true;
        // Every call writes a complete ordered command prefix and executes
        // exactly commands.size() draws. No draw reads the previous tail.
        // Backends still create isolated in-flight snapshots/versions.
        d.discardOnUpdate = true;
        d.size = commands.size() * sizeof(commands[0]);
        d.data = commands.data();
        d.label = "model indexed indirect commands";
        indirectCommands_ = dev_->createBuffer(d);
    } else dev_->updateBuffer(indirectCommands_, commands.data(), commands.size() * sizeof(commands[0]));
    const auto afterUpload = std::chrono::steady_clock::now();
    if (cpuStages) {
        cpuStages->bufferUploadMs += std::chrono::duration<double, std::milli>(
            afterUpload - afterPipeline).count();
    }
    bool indirectSubmitted = indirectCommands_.valid() &&
        dev_->drawIndexedIndirect(indirectCommands_, 0, uint32_t(commands.size()));
    if(!indirectSubmitted&&graphBatch.source&&dev_->gpuHealthy()){
        // The RHI rejected this optional indirect permutation before an
        // encoded submission. Retry the identical ordinary MDI once, not
        // a graph/geometry re-selection or an expanded duplicate draw.
        ++macroSurfaceRayBudget_.stats.indirectFallbacks;graphBatch.clearBound();
        currentPipe_={};lastItem_=nullptr;
        indirectSubmitted=indirectCommands_.valid()&&
            drawModelBatch(items,count,phase,false,false,instancePalette,&appliedMacro)&&
            dev_->drawIndexedIndirect(indirectCommands_,0,uint32_t(commands.size()));
    }
    if (!indirectSubmitted) {
        if(graphBatch.source){++macroSurfaceRayBudget_.stats.drawFailures;graphBatch.clearBound();}
        if(!dev_->gpuHealthy()){macroSelectedCommands_.block(macro::SelectedOpaqueBlocker::InvalidCommand);return true;}
        if (cpuStages) {
            cpuStages->backendSubmitMs += std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - afterUpload).count();
            ++cpuStages->backendFallbacks;
        }
        for (uint32_t n = 0; n < count; ++n)
            drawModelBatch(items + n, 1, phase);
        return true;
    }
    if(graphBatch.source){++macroSurfaceRayBudget_.stats.cpuMdiDraws;macroSurfaceRayBudget_.stats.batchMembers+=count;}
    if(macroSelectedCommands_.active()&&phase==1&&geometryMainView_&&!auxiliaryModelPass_&&!modelSubmissionMainEncoded_){
        // Consume the ACTUAL packed command vector (including a cache hit),
        // not each item's guessed range. Every command preserves firstInstance.
        const auto& bound=modelItems_[items[0]];
        uint32_t nextInstance=0;
        for(const auto& actual:commands){
            if(actual.firstInstance!=nextInstance||actual.firstInstance>count||
               !actual.instanceCount||actual.instanceCount>count-actual.firstInstance){
                macroSelectedCommands_.block(macro::SelectedOpaqueBlocker::InvalidCommand);break;
            }
            for(uint32_t member=0;member<actual.instanceCount;++member){
                macro::SelectedOpaqueCommand cmd;
                cmd.kind=macro::SelectedOpaqueKind::CpuMdi;cmd.pipeline=currentPipe_;
                cmd.vertex=bound.vertexOverride.valid()?bound.vertexOverride:bound.model->vb;cmd.index=bound.model->ib;
                cmd.cpu=actual;cmd.instanceOrdinal=member;cmd.macroMode=appliedMacro;cmd.instancePalette=instancePalette;
                if(graphBatch.source){cmd.surfaceRay=graphBatch.members[actual.firstInstance+member];cmd.surfaceRaySource=graphBatch.source;}
                recordMacroSelectedModel(items[actual.firstInstance+member],phase,cmd);
            }
            nextInstance+=actual.instanceCount;
        }
        if(nextInstance!=count)macroSelectedCommands_.block(macro::SelectedOpaqueBlocker::InvalidCommand);
    }
    for(uint32_t n=0;n<count;++n){
        const auto& submittedItem=modelItems_[items[n]];
        noteMacroTileDemand(submittedItem,phase,appliedMacro,false,bool(graphBatch.source));
        recordModelSubmission(submittedItem,phase,
                              ModelSubmissionKind::IndexedIndirect,currentPipe_);
    }
    const auto afterSubmit = std::chrono::steady_clock::now();
    if (cpuStages) {
        cpuStages->backendSubmitMs += std::chrono::duration<double, std::milli>(
            afterSubmit - afterUpload).count();
        ++cpuStages->submitted;
    }
    modelStats_.mdiIndirectCommandBytes +=
        commands.size() * sizeof(gfx::DrawIndexedIndirectCommand);
    if (existingIndirectBuffer) ++modelStats_.mdiIndirectPrefixOverwrites;
    if (traceIndirect) {
        static uint32_t samples = 0;
        static double sums[4] = {};
        const auto ms = [](auto a, auto b) { return std::chrono::duration<double, std::milli>(b - a).count(); };
        sums[0] += ms(indirectStart, afterGrouping);
        sums[1] += ms(afterGrouping, afterPipeline);
        sums[2] += ms(afterPipeline, afterUpload);
        sums[3] += ms(afterUpload, afterSubmit);
        if (++samples == 600) {
            std::fprintf(stderr,
                "[render-indirect] avg/600 grouping=%.4f pipeline=%.4f upload=%.4f backend=%.4f ms\n",
                sums[0]/samples, sums[1]/samples, sums[2]/samples, sums[3]/samples);
            samples = 0;
            for (double& v : sums) v = 0.0;
        }
    }
    if (cacheHit) {
        // Only count genuinely submitted draws. The old warm path copied
        // this complete command vector into scratch before each upload.
        ++modelStats_.mdiLayoutZeroCopySubmissions;
        modelStats_.mdiLayoutCopyAvoidedBytes +=
            commands.size() * sizeof(gfx::DrawIndexedIndirectCommand);
    }
    // U2 / texture bindings come from items[0] for the whole indirect
    // submission. In per-instance palette mode the final command may use
    // different PBR factors, so pretending its state is still bound would
    // incorrectly skip the U2 upload for the next ordinary draw.
    lastItem_ = &modelItems_[items[instancePalette ? 0u : count - 1u]];
    modelStats_.triangles += triangles;
    for (const auto& c : commands) if (c.instanceCount > 1) {
        ++modelStats_.instancedDraws;
        modelStats_.drawnInstances += c.instanceCount;
    }
    ++modelStats_.multiDrawSubmissions;
    modelStats_.indirectCommands += commands.size();
    // Count only *successful* mixed-Model CPU MDI submissions. All models
    // must share the same GPU geometry page and retain their per-instance
    // source geometry ranges; a same-model instanced batch is not cross-model.
    if (staticCrossModelBatchesEnabled_ && phase <= 1 && count > 1) {
        const Model* anchor = modelItems_[items[0]].model;
        bool differentModels = false, compatiblePage = anchor != nullptr;
        for (uint32_t n = 0; n < count && compatiblePage; ++n) {
            const auto& part = modelItems_[items[n]];
            if (!part.model || !part.rigid ||
                !(part.flags & kDrawStatic) || !part.model->geometryPoolPage ||
                part.joints >= 0 || part.morph >= 0 || part.baked ||
                part.gi != 0 || part.materialRole || part.shadowRole ||
                part.paletteMaterials || part.lodThreshold < 1.0f ||
                part.lodInvert) {
                compatiblePage = false;
                break;
            }
            if (part.model != anchor) {
                differentModels = true;
                if (!staticCrossModelPageCompatible(*anchor, *part.model))
                    compatiblePage = false;
            }
        }
        if (differentModels && compatiblePage) {
            ++modelStats_.staticCrossModelSubmissions;
            modelStats_.staticCrossModelCommands += commands.size();
            modelStats_.staticCrossModelItems += count;
        }
    }
    if (instancePalette) {
        ++modelStats_.mdiPaletteSubmissions;
        modelStats_.mdiPaletteCommands += commands.size();
    }
    ++drawCalls_;
    ++profile_.draws[size_t(phase)];
    profile_.instances[size_t(phase)] += count;
    profile_.triangles[size_t(phase)] += uint32_t(triangles);
    return true;
}

} // namespace aiverse::render
