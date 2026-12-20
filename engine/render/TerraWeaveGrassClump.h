#pragma once
#include "engine/render/TerraWeaveGrassRender.h"

namespace aiverse::terraweave {
// GPU-TWIN: exempt — one cached prototype assembled with the existing
// patch generator on upload. The spherical anchor is the centre of the patch.
inline std::unique_ptr<render::Model> makePlanetGrassClump(){
    GrassPatch patch;
    patch.key=1;patch.seed=0x6772617373ULL;
    patch.bounds={0,0,100,100};patch.maximumBlades=64;
    GrassRenderQuality quality;
    quality.maxBladesPerPatch=64;quality.bladesPerTuft=8;
    quality.bladeSegments=3;quality.bladeHeightCm=48;
    quality.naturalBlades=true;
    auto model=makeGrassPatchModel(patch,[](int64_t,int64_t){return int32_t(0);},quality);
    if(!model)throw std::runtime_error("Missing grass clump prototype");
    model->path="terraweave/grass/planet-clump";
    for(auto& v:model->vertices){v.pos.x-=.5f;v.pos.z-=.5f;}
    model->finalize();
    return model;
}
inline render::float4 grassClumpTint(float foliage){
    const float v=std::clamp(foliage,0.f,1.f);
    return {1.f,.72f+.28f*v,.52f+.48f*v,1.f};
}
} // namespace aiverse::terraweave
