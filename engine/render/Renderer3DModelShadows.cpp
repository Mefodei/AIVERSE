#include "Renderer3D.h"
#include "SunShadowCasterPages.h"
#include "SunShadowBakedSource.h"
#include "SunShadowVertexStreamSource.h"
#include "ModelSamplingPolicy.h"
#include "Animation.h"
#include "ModelVisibility.h"
#include "ModelHostRigidLod.h"
#if defined(AIVERSE_STRATA_STAGING_ENABLED)
#include "StrataGpuCulling.h"
#include "StrataMetalIcbProbe.h"
#include "StrataPortableRender.h"
#endif
#include "StrataMetalIcbRoster.h"
#include "ModelVertexStreamOverride.h"
#include <cmath>
#include <cstring>
#include <limits>
#include "Renderer3DModelDetails.h"
#include "Renderer3DModelShadowChecks.h"

namespace aiverse::render {
using namespace model_detail;


bool Renderer3D::sunCasterVisible(const mat4& world, float3 mn, float3 mx) const {
    return modelBoxVisible(lightViewProj_ * world, mn, mx) ||
           (farRenderThisFrame_ && modelBoxVisible(farLightViewProj_ * world, mn, mx));
}

void Renderer3D::captureSunVsmModel(const ModelDraw& d,const strata::PortableSource* portable) {
#if !defined(AIVERSE_STRATA_STAGING_ENABLED)
    (void)portable;
#endif
    if(!sunVsmCasterCollecting_||!sunVsmCasterPages_)return;
    auto& roster=sunVsmCasterPages_->roster();
    if(roster.stats().refusal!=SunVsmCasterRefusal::None||
       !(d.layers&visibilityMask_)||(d.flags&(kDrawNoCastShadow|kDrawTransparent)))return;
    if(!std::isfinite(d.tint.w)||!std::isfinite(d.dissolve)){
        roster.refuse(SunVsmCasterRefusal::UnsupportedMaterial);return;
    }
    if((d.tint.w<.99f&&!(d.flags&kDrawKeepShadow))||d.dissolve>0)return;
    const auto* m=d.model;
    const bool predeformed=d.vertexOverride.valid()||d.vertexOverrideCount;
    const bool certifiedStream=predeformed&&sunVsmCertifiedPredeformed(*dev_,d);
    const bool certifiedAnimation=sunVsmCertifiedShaderAnimation(d,false,certifiedStream);
    const bool certifiedWind=sunVsmCertifiedShaderAnimation(d,true)&&
        windDebugView_==wind::WindDebugView::Off;
    const bool impostor=certifiedWind&&sunVsmCertifiedImpostor(d)&&!portable;
    const bool windHostLod=certifiedWind&&d.hostSelectedRigidLod&&!portable;
    if(d.sunVsmImpostorCaster&&!impostor){roster.refuse(SunVsmCasterRefusal::UnsupportedGeometry);return;}
    float4 bakedRows{};
    if(d.baked&&(!certifiedAnimation||!m||!sunVsmBakedRows(*m,*d.baked,bakedRows))){
        roster.refuse(SunVsmCasterRefusal::UnsupportedGeometry);return;
    }
    if(predeformed&&(!certifiedStream||(d.sunVsmAnimationRevision&&!certifiedAnimation))){
        roster.refuse(SunVsmCasterRefusal::UnsupportedGeometry);return;
    }
    if(!m||!m->vb.valid()||!m->ib.valid()||!m->geometryRevision||!m->materialRevision||
       m->geometry||m->bspVisibility||m->hasPortableImageAlias()||
       ((d.useVertexParameters||d.maxVertexOffsetMetres!=0)&&!certifiedWind)||
       d.gpuIndexed.valid()||!d.gpuIndexedPrimitives.empty()||!d.gpuShadowPrimitives.empty()||
       d.geometry.clusters||d.geometry.shadowClusters||
       ((d.hostSelectedRigidLod||d.lodLevel>0)&&!windHostLod)||
       (d.nodeMask&&(d.nodeMask->size()!=m->nodes.size()||d.persistentId||
                     d.staticCache||(d.flags&kDrawStatic)))||
       (d.variant<0&&!m->materialTechniques.bySource.empty())){
        roster.refuse(SunVsmCasterRefusal::UnsupportedGeometry);return;
    }
    // Original uploaded nodes and primitives, or the exact certified
    // host-selected WindRig mesh. Never camera-selected ModelItems,
    // shadow proxy batches, or a separately registered RT model.
    const auto& pose=d.nodeWorld?*d.nodeWorld:m->bindWorld;
    if(pose.size()!=m->nodes.size()||m->nodes.empty()||m->materials.empty()||
       m->order.size()!=m->nodes.size()||
       m->gpuBaseVertex>uint32_t(std::numeric_limits<int32_t>::max())){
        roster.refuse(SunVsmCasterRefusal::Incomplete);return;
    }
    gfx::BufferInfo vb{},ib{};
    if(!dev_->bufferInfo(predeformed?d.vertexOverride:m->vb,vb)||!dev_->bufferInfo(m->ib,ib)||
       (predeformed&&uint64_t(d.vertexOverrideCount)*sizeof(ModelVertex)>vb.logicalBytes)){
        roster.refuse(SunVsmCasterRefusal::InvalidRange);return;
    }
    const auto& mats=d.materials&&d.materials->size()>=m->materials.size()?*d.materials:m->materials;
    // Match ordinary rigid node/material routing including live overrides,
    // variants and masks. Masked depth additionally snapshots the resolved
    // phase-0 material bindings and explicit coverage generation.
    for(int nodeIndex:m->order){
        if(nodeIndex<0||size_t(nodeIndex)>=m->nodes.size()){
            roster.refuse(SunVsmCasterRefusal::InvalidRange);return;
        }
        const size_t n=size_t(nodeIndex);
        if(d.nodeMask&&!(*d.nodeMask)[n])continue;
        const auto& node=m->nodes[n];
        if(node.mesh<0)continue;
        if(size_t(node.mesh)>=m->meshes.size()){
            roster.refuse(SunVsmCasterRefusal::InvalidRange);return;
        }
        const int meshIndex=windHostLod?hostRigidLodMesh(*m,node,d.lodLevel):node.mesh;
        if(meshIndex<0||size_t(meshIndex)>=m->meshes.size()){
            roster.refuse(SunVsmCasterRefusal::InvalidRange);return;
        }
        const auto& mesh=m->meshes[size_t(meshIndex)];
        const mat4 world=d.world*pose[n];
        for(size_t i=0;i<mesh.primitives.size();++i){
            const auto& prim=mesh.primitives[i];
            if(!prim.indexCount||(d.primitiveMaterialFilter>=0&&prim.material!=d.primitiveMaterialFilter))continue;
            if(d.materialMask&&(prim.material<0||size_t(prim.material)>=d.materialMask->size()||
                               !(*d.materialMask)[size_t(prim.material)]))continue;
            int material=prim.material;
            if(d.variant>=0&&size_t(d.variant)<prim.variantMaterial.size()&&
               prim.variantMaterial[size_t(d.variant)]>=0)
                material=prim.variantMaterial[size_t(d.variant)];
            if(d.nodeMaterial&&n<d.nodeMaterial->size()&&(*d.nodeMaterial)[n]>=0&& &mats==d.materials)
                material=(*d.nodeMaterial)[n];
            if(material<0||size_t(material)>=mats.size()){
                roster.refuse(SunVsmCasterRefusal::InvalidRange);return;
            }
            const auto& mat=mats[size_t(material)];
            if(!mat.castShadow||mat.transparent||alphaBlended(mat.alpha))continue;
            const bool masked=mat.alpha==AlphaMode::Mask;
            const bool packedWind=mat.shaderGraph==wind::windRigGraph();
            const bool spatialCanopy=impostor&&mat.shaderGraph==terraweave::horizonSpatialWindGraph();
            const bool exactCanopy=impostor&&mat.shaderGraph==terraweave::horizonExactFieldWindGraph();
            const bool canopyCaster=impostor&&(mat.shaderGraph==terraweave::canopyWindGraph()||spatialCanopy||exactCanopy);
            const bool windCaster=packedWind||canopyCaster;
            // Horizon is a caster-only unlit canonical canopy. Do not
            // broaden PBR colour receiver admission or arbitrary graphs.
            const bool unlitCanopy=canopyCaster&&mat.shading==ShadingModel::Unlit&&
                !mat.receiveShadow&&mat.alpha==AlphaMode::Mask&&!mat.transparent&&
                !mat.vertexColors&&!mat.coverageFringe&&mat.team!=TeamMode::BaseAlpha&&
                mat.team!=TeamMode::VertexAlpha&&mat.baseTex>=0&&
                mat.baseColor.w==1.f&&mat.alphaCutoff==.5f&&
                size_t(mat.baseTex)<m->images.size()&&
                m->images[size_t(mat.baseTex)].uploadedAlphaVisibility&&
                m->images[size_t(mat.baseTex)].uploadedAlphaVisibility->texture==m->images[size_t(mat.baseTex)].tex;
            if((mat.alpha!=AlphaMode::Opaque&&(!masked||!sunVsmAlphaEpoch_))||
               (impostor&&(!masked||(!sunVsmEquivalentCutout(mat)&&!unlitCanopy)||packedWind))||
               (mat.shaderGraph&&!windCaster)||(windHostLod&&!packedWind)||
               (mat.macroParticleMix.material>=0&&mat.macroParticleMix.fraction>0)){
                roster.refuse(SunVsmCasterRefusal::UnsupportedMaterial);return;
            }
            const bool skin=node.skin>=0&&!prim.jointPalette.empty();
            const bool bakedSkin=skin&&d.baked&&node.skin==m->baked.skin;
            const bool shaderAnimation=skin||(!predeformed&&(prim.morphTargets>0||windCaster));
            if((node.skin>=0&&!skin)||(!prim.jointPalette.empty()&&!skin)||
               (predeformed&&(windCaster||(skin&&!certifiedAnimation)))||
               (!predeformed&&mesh.deformable&&!shaderAnimation)||
               (windCaster&&(!certifiedWind||skin||prim.morphTargets||mat.vertexColors||
                    (mat.shading!=ShadingModel::Pbr&&!unlitCanopy)||(packedWind&&dev_->maxFragmentTextureSlots()<15)))||
               (shaderAnimation&&((windCaster?!certifiedWind:!certifiedAnimation)||portable))||
               ((predeformed||shaderAnimation)&&masked&&!sunVsmEquivalentCutout(mat)&&!unlitCanopy)){

                roster.refuse(SunVsmCasterRefusal::UnsupportedGeometry);return;
            }
            const uint64_t first=uint64_t(m->gpuFirstIndex)+prim.firstIndex;
            const uint64_t end=first+prim.indexCount;
            const uint64_t vertexEnd=uint64_t(m->gpuBaseVertex)+prim.firstVertex+prim.vertexCount;
            if(first>std::numeric_limits<uint32_t>::max()||end>std::numeric_limits<uint32_t>::max()||
               end*sizeof(uint32_t)>ib.logicalBytes||!prim.vertexCount||
               vertexEnd*sizeof(ModelVertex)>vb.logicalBytes){
                roster.refuse(SunVsmCasterRefusal::InvalidRange);return;
            }
            SunVsmCasterDraw record;
            record.vertex=predeformed?d.vertexOverride:m->vb;record.index=m->ib;record.firstIndex=uint32_t(first);
            record.indexCount=prim.indexCount;record.baseVertex=m->gpuBaseVertex;
            record.geometryRevision=m->geometryRevision;record.materialRevision=m->materialRevision;
            record.sourceGeneration=d.sunVsmSourceGeneration;
            if(predeformed){
                record.vertexStreamRevision=d.sunVsmVertexStreamRevision;
                record.vertexStreamCount=d.vertexOverrideCount;
            }
            record.instance=d.persistentId;record.node=uint32_t(n);record.primitive=uint32_t(i);
            record.layout=SunVsmCasterLayout::Model;record.doubleSided=mat.doubleSided;
            record.staticCaster=d.sunVsmStaticCaster||(d.flags&kDrawStatic)!=0;
            if(shaderAnimation){
                if(!roster.animationCapacityAvailable()){
                    roster.refuse(SunVsmCasterRefusal::Capacity);return;
                }
                std::shared_ptr<SunVsmAnimationPacket> packet;
                try{packet=std::make_shared<SunVsmAnimationPacket>();}catch(...){
                    roster.refuse(SunVsmCasterRefusal::Capacity);return;
                }
                if(canopyCaster){
                    packet->canopyWind=true;
                    packet->canopyVariant=exactCanopy?2:(spatialCanopy?1:0);
                    packet->windParameters={d.vertexParameters.x,d.vertexParameters.y,
                        d.vertexParameters.z,d.vertexParameters.w};
                }else if(packedWind){
                    packet->windRig=true;
                    packet->windParameters={d.vertexParameters.x,d.vertexParameters.y,
                        d.vertexParameters.z,d.vertexParameters.w};
                    for(size_t slot=0;slot<2;++slot){
                        const auto texture=resolvedGraphSourceTexture(*m,mat,slot);
                        gfx::TextureInfo info{};
                        if(!texture.valid()||!dev_->textureInfo(texture,info)||
                           info.format!=gfx::PixelFormat::RGBA8||info.sampleCount!=1||
                           info.width!=wind::kTextureWidth||info.height<1){
                            roster.refuse(SunVsmCasterRefusal::InvalidRange);return;
                        }
                        packet->windTextures[slot]=texture;packet->windHeights[slot]=info.height;
                    }
                }else if(bakedSkin){
                    gfx::TextureInfo info{};
                    if(!dev_->textureInfo(m->baked.tex,info)||info.format!=gfx::PixelFormat::RGBA32F||
                       info.sampleCount!=1||info.width!=m->baked.joints*3||info.height!=m->baked.rows||
                       prim.jointPalette.size()>size_t(kMaxPaletteJoints)){
                        roster.refuse(SunVsmCasterRefusal::InvalidRange);return;
                    }
                    packet->baked=true;packet->bakedTexture=m->baked.tex;
                    packet->bakedJoints=uint32_t(m->baked.joints);packet->bakedRows=uint32_t(m->baked.rows);
                    packet->bakedPaletteCount=uint32_t(prim.jointPalette.size());
                    packet->bakedSample={bakedRows.x,bakedRows.y,bakedRows.z,0};
                    for(size_t j=0;j<prim.jointPalette.size();++j)
                        packet->bakedPalette[j]=float(prim.jointPalette[j]);
                }else if(skin){
                    if(size_t(node.skin)>=m->skins.size()||prim.jointPalette.size()>size_t(kMaxPaletteJoints)){
                        roster.refuse(SunVsmCasterRefusal::UnsupportedGeometry);return;
                    }
                    const auto& skeleton=m->skins[size_t(node.skin)];
                    for(auto joint:prim.jointPalette){
                        if(joint>=skeleton.joints.size()||joint>=skeleton.inverseBind.size()||
                           skeleton.joints[joint]<0||size_t(skeleton.joints[joint])>=pose.size()){
                            roster.refuse(SunVsmCasterRefusal::InvalidRange);return;
                        }
                    }
                    // Identical palette owner and row packing to ordinary
                    // ModelDraw. No second animation evaluation or CPU skin.
                    std::vector<mat4> palette;
                    paletteMatrices(*m,skeleton,prim,pose,palette);
                    if(palette.size()!=prim.jointPalette.size()){
                        roster.refuse(SunVsmCasterRefusal::Incomplete);return;
                    }
                    packet->skin=true;
                    for(size_t j=0;j<palette.size();++j)
                        for(int r=0;r<3;++r)for(int col=0;col<4;++col)
                            packet->joints[j*12+size_t(r)*4+size_t(col)]=palette[j].at(r,col);
                }
                if(!predeformed&&prim.morphTargets>0){
                    gfx::TextureInfo info{};
                    const uint64_t last=uint64_t(prim.morphTexel)+uint64_t(prim.vertexCount)*uint64_t(prim.morphTargets)*2;
                    if(prim.morphTargets>kMaxMorphTargets||!m->morphTex.valid()||
                       !dev_->textureInfo(m->morphTex,info)||info.format!=gfx::PixelFormat::RGBA32F||
                       info.sampleCount!=1||info.width!=m->morphTexWidth||info.width<=0||info.height<=0||
                       last>uint64_t(info.width)*uint64_t(info.height)||last>16777216u||
                       uint64_t(prim.firstVertex)+prim.vertexCount>16777216u){
                        roster.refuse(SunVsmCasterRefusal::InvalidRange);return;
                    }
                    const float* weights=d.pose?(*d.pose)[n].w:node.weights;
                    size_t active=0;
                    for(int channel=0;channel<prim.morphTargets;++channel){
                        const float w=weights[channel];
                        if(!std::isfinite(w)){roster.refuse(SunVsmCasterRefusal::InvalidRange);return;}
                        if(w==0.f)continue;
                        packet->weights[active]=w;packet->weights[kMaxMorphTargets+active]=float(channel);++active;
                    }
                    if(active){
                        packet->morph=true;packet->morphTexture=m->morphTex;
                        packet->weights[128]=float(prim.morphTexel);
                        packet->weights[129]=float(prim.firstVertex);
                        packet->weights[130]=float(prim.vertexCount);
                        packet->weights[131]=float(prim.morphTargets);
                        packet->weights[132]=float(m->morphTexWidth);
                        packet->weights[133]=float(active);
                    }
                }
                if(!packet->valid()){roster.refuse(SunVsmCasterRefusal::InvalidRange);return;}
                ModelItem item{};
                item.model=m;item.prim=&prim;item.mat=&mat;
                item.nodeIndex=uint32_t(n);item.meshIndex=uint32_t(meshIndex);
                if(predeformed){item.vertexOverride=d.vertexOverride;item.vertexOverrideCount=d.vertexOverrideCount;}
                item.joints=packet->skin?0:-1;item.morph=packet->morph?0:-1;item.baked=packet->baked;
                item.world=skin?d.world:world;item.tint=d.tint;
                const auto savedError=modelError_;
                record.animationPipeline=modelPipeline(item,0,false);
                // Optional direct instanced phase-0 permutation. The
                // single PSO remains the mandatory correctness route.
                if(record.animationPipeline.valid()&&modelInstancingEnabled_&&instanceLimit_>1&&
                   instanceLimit_<=SunVsmPageAnimationBatch::capacity&&!packet->skin&&!packet->morph&&
                   (packet->baked||packet->windRig))
                    record.animationInstancedPipeline=modelPipeline(item,0,true);
                modelError_=savedError;
                if(!record.animationPipeline.valid()){roster.refuse(SunVsmCasterRefusal::Pipeline);return;}
                record.animationRevision=d.sunVsmAnimationRevision;record.animation=std::move(packet);
            }
            if(masked){
                // Reuse ordinary phase-0 shader permutation and U2 pack.
                // No retained Model/Material pointer in either roster snapshot.
                const auto base=resolvedMaterialTexture(*m,mat,&Material::baseTex);
                const auto coverage=resolvedMaterialAlphaCoverage(*m,mat);
                const auto sampling=modelSamplingPlan(dev_->maxFragmentTextureSlots(),packedWind?2:0,windCaster,false,
                    false,false,coverage.valid(),false);
                if((windCaster&&!sampling.graph)||
                   modelUsedTextureSlots(sampling,packedWind?2:0,true,false,false)>dev_->maxFragmentTextureSlots()){
                    roster.refuse(SunVsmCasterRefusal::UnsupportedMaterial);return;
                }
                record.alphaEpoch=sunVsmAlphaEpoch_;
                record.alphaBase=base.valid()?base:white_;
                if(sampling.alphaR8)record.alphaCoverage=coverage;
                gfx::TextureInfo info{};
                // Do not certify a temporarily missing authored texture as
                // opaque white. R8 coverage must also be resident if selected.
                if((mat.baseTex>=0&&!base.valid()&&!record.alphaCoverage.valid())||
                   !dev_->textureInfo(record.alphaBase,info)||info.sampleCount!=1||info.format==gfx::PixelFormat::Depth||
                   (record.alphaCoverage.valid()&&(!dev_->textureInfo(record.alphaCoverage,info)||
                     info.sampleCount!=1||info.format!=gfx::PixelFormat::R8))||
                   !std::isfinite(mat.alphaCutoff)||mat.alphaCutoff<0||mat.alphaCutoff>1||
                   !std::isfinite(mat.baseColor.w)||mat.baseColor.w<0||mat.baseColor.w>1){
                    roster.refuse(SunVsmCasterRefusal::UnsupportedMaterial);return;
                }
                ModelItem item{};
                item.model=m;item.prim=&prim;item.mat=&mat;item.rigid=true;
                item.nodeIndex=uint32_t(n);item.meshIndex=uint32_t(meshIndex);
                item.joints=item.morph=-1;item.world=world;item.tint=d.tint;
                const auto savedError=modelError_;
                // The animation permutation already contains ALPHAMASK
                // and optional R8 coverage; never substitute a rigid PSO.
                record.alphaPipeline=record.animation?record.animationPipeline:modelPipeline(item,0,false);
                modelError_=savedError;
                if(!record.alphaPipeline.valid()){
                    roster.refuse(SunVsmCasterRefusal::Pipeline);return;
                }
                const auto mu=packModelMaterialU2(mat,resolvedLinearEmissive(*m,mat),
                    resolvedLinearBaseColor(*m,mat),resolvedBc5Normal(*m,mat));
                static_assert(sizeof(mu)==sizeof(record.alphaU2));
                std::memcpy(record.alphaU2.data(),&mu,sizeof mu);
            }
            const float offset=predeformed?d.sunVsmVertexStreamLocalOffset:0.f;
            const float3 margin{offset,offset,offset};
            if(!sunVsmSetCasterTransform(record,skin?d.world:world,
                    shaderAnimation?d.sunVsmAnimationBoundsMin:prim.boundsMin-margin,
                    shaderAnimation?d.sunVsmAnimationBoundsMax:prim.boundsMax+margin)){
                roster.refuse(SunVsmCasterRefusal::Bounds);return;
            }
#if defined(AIVERSE_STRATA_STAGING_ENABLED)
            // Exact equivalent depth geometry only. Original record remains
            // the invalidation identity and fallback for every page.
            if(portable&&!masked&&!predeformed&&!shaderAnimation)record.strataLeaves=portable->sunVsmLeafBinding(
                *m,uint32_t(node.mesh),uint32_t(i));
#endif
            if(!roster.add(std::move(record)))return;
        }
    }
}

bool Renderer3D::submitCheckedSunVsmResidentPacket(const strata::ResidentViewPacket& packet,
        const Model& original,const mat4& world,uint32_t layers){
#if defined(AIVERSE_STRATA_STAGING_ENABLED)
    if(!dev_||!sunVsmCheckedBorrowing()||!sunVsmCasterCollecting_||!sunVsmCasterPages_||
       !geometryMainView_||auxiliaryModelPass_||probeBakePass_||modelSubmissionMainEncoded_||
       sunVsmAudienceChanged_||sunVsmAudience_.layers!=visibilityMask_||
       !(layers&visibilityMask_)||modelLodEnabled_||modelMultiDrawEnabled_||
       gpuAuthoredDrawEnabled_||modelInstancingEnabled_||capture_||modelPacketTap_||
       rayTracingSceneEnabled()||automaticAoCaptureActive()||
       !packet.matchesExactReceiver(*dev_,original,sunVsmAudience_.view,world,
           viewProj_,sceneW_,sceneH_,clipDepthZeroToOne()))return false;
    ModelDraw source;source.model=&original;source.world=world;source.layers=layers;
    source.sunVsmStaticCaster=true;
    captureSunVsmModel(source);
    // The full-resolution original is the only caster identity. The alias
    // contains the exact same oriented triangles, so even if cohort or
    // shader admission fails it remains a valid conventional indexed draw.
    ModelDraw colour;colour.model=&packet.model();colour.world=world;
    colour.layers=layers;colour.flags=kDrawStatic;
    const auto first=modelItems_.size();
    drawModelImpl(colour,false);
    for(size_t i=first;i<modelItems_.size();++i)
        if(modelItems_[i].model==colour.model)modelItems_[i].sunVsmResidentPacket=&packet;
    return true;
#else
    (void)packet;(void)original;(void)world;(void)layers;return false;
#endif
}
bool Renderer3D::submitDiagnosticSunVsmCoarseResidentPacket(
        const strata::ResidentViewPacket& packet,const Model& original,
        const mat4& world,uint32_t layers,SunVsmCoarseReceiverMode mode){
#if defined(AIVERSE_STRATA_STAGING_ENABLED)
    // Keep this separate from exact admission. Refuse before any draw or
    // roster mutation if the explicit checked native experiment is unsafe.
    if((mode!=SunVsmCoarseReceiverMode::Conventional&&
        mode!=SunVsmCoarseReceiverMode::DiagnosticDirectional)||
       !dev_||!sunVsmCheckedBorrowing()||!sunVsmCasterCollecting_||!sunVsmCasterPages_||
       !geometryMainView_||auxiliaryModelPass_||probeBakePass_||modelSubmissionMainEncoded_||
       sunVsmAudienceChanged_||sunVsmAudience_.layers!=visibilityMask_||
       !(layers&visibilityMask_)||modelLodEnabled_||modelMultiDrawEnabled_||
       gpuAuthoredDrawEnabled_||modelInstancingEnabled_||capture_||modelPacketTap_||
       rayTracingSceneEnabled()||automaticAoCaptureActive()||
       macroSurfaceRayEnabled_||macroAutoDetail_||macroOpaqueTilePass_||
       original.geometry||original.bspVisibility||!original.materialTechniques.bySource.empty()||
       !packet.matchesCoarseReceiver(*dev_,original,sunVsmAudience_.view,world,
           viewProj_,sceneW_,sceneH_,clipDepthZeroToOne()))return false;
    // Keep the first native split limited to plain, opaque rigid materials.
    // Do not admit graph, relief, particle-mix or surface-ray variants.
    for(const auto& mat:original.materials)
        if(mat.transparent||mat.alpha!=AlphaMode::Opaque||mat.shaderGraph||
           macro::analyticSurfaceEnabled(mat.macro)||macro::heightReliefProfileEnabled(mat.macro)||
           mat.macroSurfaceRay||mat.macroParticleMix.material>=0)return false;

    ModelDraw source;source.model=&original;source.world=world;source.layers=layers;
    source.flags=kDrawStatic;source.sunVsmStaticCaster=true;
    const auto first=modelItems_.size();
    // Exactly one original capture, before ordinary shadow or camera culls.
    drawModelImpl(source,true);
    for(size_t i=first;i<modelItems_.size();++i){
        auto& item=modelItems_[i];
        item.sunVsmResidentRasterRole=SunVsmResidentRasterRole::OriginalShadowAndAuxiliary;
        // Suppress primary-view provenance, motion, AO and other readers
        // of the ordinary camera visibility bit. Auxiliary selection uses
        // its own frustum and the explicit role, never this bit alone.
        item.inView=false;
    }

    ModelDraw colour;colour.model=&packet.model();colour.world=world;
    colour.layers=layers;colour.flags=kDrawStatic|kDrawNoCastShadow;
    const auto receiverFirst=modelItems_.size();
    drawModelImpl(colour,false); // never add a simplified caster to the roster
    for(size_t i=receiverFirst;i<modelItems_.size();++i){
        auto& item=modelItems_[i];
        item.sunVsmResidentRasterRole=SunVsmResidentRasterRole::CameraReceiver;
        item.inShadow=false;item.castShadow=false;
        // The exact receipt is never assigned to a coarse draw.
        if(mode==SunVsmCoarseReceiverMode::DiagnosticDirectional&&item.model==colour.model)
            item.sunVsmCoarseResidentPacket=&packet;
    }
    return true;
#else
    (void)packet;(void)original;(void)world;(void)layers;(void)mode;return false;
#endif
}

} // namespace aiverse::render
