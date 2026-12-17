#pragma once

// Implementation details shared only by the model passes.
#include "Renderer3D.h"
#include "SunShadowCasterPages.h"
#include "SunShadowVertexStreamSource.h"
#include "ModelHostRigidLod.h"
#include "ModelVertexStreamOverride.h"
#include <cmath>

namespace aiverse::render::model_detail {
// Shadow ALPHAMASK uses base factor * texture coverage. The ordinary
// colour shader can additionally rewrite alpha via vertex colours, team
// remapping, procedural hair and fringe. Admit only the equivalent contract.
inline bool sunVsmEquivalentCutout(const Material& mat){
    return mat.alpha==AlphaMode::Mask&&mat.shading==ShadingModel::Pbr&&
        !mat.transparent&&!mat.vertexColors&&!mat.coverageFringe&&
        (!mat.shaderGraph||mat.shaderGraph==wind::windRigGraph()||mat.shaderGraph==terraweave::canopyWindGraph())&&
        mat.team!=TeamMode::BaseAlpha&&mat.team!=TeamMode::VertexAlpha&&
        std::isfinite(mat.alphaCutoff)&&mat.alphaCutoff>=0&&mat.alphaCutoff<=1&&
        std::isfinite(mat.baseColor.w)&&mat.baseColor.w>=0&&mat.baseColor.w<=1;
}

// Same certificate for page raster and primary colour receiver. Never
// infer stream content identity from a recycled buffer handle.
inline bool sunVsmCertifiedPredeformed(const gfx::Device& dev,const ModelDraw& d){
    if(!d.model||!d.sunVsmSourceGeneration||!d.sunVsmVertexStreamRevision||
       !sunVsmVertexStreamFrameCurrent(dev,d)||
       !std::isfinite(d.sunVsmVertexStreamLocalOffset)||d.sunVsmVertexStreamLocalOffset<0||
       d.sunVsmVertexStreamLocalOffset>kSunVsmFiniteWorldLimit||
       (d.flags&kDrawStatic)||d.sunVsmStaticCaster||d.staticCache||
       d.baked||d.useVertexParameters||d.maxVertexOffsetMetres!=0||
       !modelVertexOverrideGpuReady(dev,*d.model,d.vertexOverride,d.vertexOverrideCount))return false;
    gfx::BufferInfo vb{};
    return dev.bufferInfo(d.vertexOverride,vb)&&
        uint64_t(d.vertexOverrideCount)*sizeof(ModelVertex)<=vb.logicalBytes;
}
inline bool sunVsmCertifiedShaderAnimation(const ModelDraw& d,bool windRig=false,bool combinedStream=false){
    const auto* model=d.model;
    return model&&d.sunVsmSourceGeneration&&d.sunVsmAnimationRevision&&
        SunVsmWorldBounds{d.sunVsmAnimationBoundsMin,d.sunVsmAnimationBoundsMax}.valid()&&
        ((!d.vertexOverride.valid()&&!d.vertexOverrideCount)||
         (combinedStream&&!windRig&&!d.baked&&d.nodeWorld))&&
        !(d.flags&kDrawStatic)&&!d.sunVsmStaticCaster&&!d.staticCache&&
        (windRig?(d.useVertexParameters&&!d.baked&&
            std::isfinite(d.vertexParameters.x)&&std::isfinite(d.vertexParameters.y)&&
            std::isfinite(d.vertexParameters.z)&&std::isfinite(d.vertexParameters.w)&&
            d.vertexParameters.w>=0&&d.vertexParameters.w<=1&&
            std::isfinite(d.maxVertexOffsetMetres)&&d.maxVertexOffsetMetres>=0):
            (!d.useVertexParameters&&d.maxVertexOffsetMetres==0))&&
        ((!d.hostSelectedRigidLod&&d.lodLevel<=0)||
         (windRig&&hostRigidLodDrawAdmitted(d)))&&
        !model->geometryPoolPage&&!model->gpuBaseVertex&&!model->gpuFirstIndex&&
        !model->geometry&&!model->bspVisibility&&!model->hasPortableImageAlias()&&
        !d.gpuIndexed.valid()&&d.gpuIndexedPrimitives.empty()&&d.gpuShadowPrimitives.empty()&&
        !d.geometry.clusters&&!d.geometry.shadowClusters&&
        (!d.nodeWorld||d.nodeWorld->size()==model->nodes.size())&&
        (!d.pose||d.pose->size()==model->nodes.size());
}
// The finite impostor owner has checked the exact retained alpha upload.
// Keep this route narrow and distinct from arbitrary vertex graphs.
inline bool sunVsmCertifiedImpostor(const ModelDraw& d){
    return d.sunVsmImpostorCaster&&sunVsmCertifiedShaderAnimation(d,true)&&
        !d.hostSelectedRigidLod&&d.lodLevel<=0&&!d.nodeWorld&&!d.pose&&!d.nodeMask&&
        !d.nodeMaterial&&d.variant<0&&d.model->nodes.size()==1&&
        d.model->bindWorld.size()==1&&d.model->meshes.size()==1&&
        d.model->nodes[0].mesh==0&&d.model->nodes[0].skin<0&&
        d.model->skins.empty()&&d.model->meshes[0].lods.empty()&&
        d.model->meshes[0].primitives.size()==2&&canonicalCanopyParamsValid(d.vertexParameters);
}
} // namespace aiverse::render::model_detail
