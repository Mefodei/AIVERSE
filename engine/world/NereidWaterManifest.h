// NEREID opt-in WorldScene JSON presentation manifest.
// This parser is not an authoritative ECS loader; native games may instead
// provide an ECS snapshot via WorldScene::setNereidSurfaces.
#pragma once
#include "engine/world/NereidWaterScene.h"
#include "engine/world/NereidContactManifest.h"
#include "engine/data/Json.h"
#include "engine/core/FixedMath.h"
#include <string>
#include <vector>
#include <algorithm>

namespace aiverse::world {
struct NereidManifest {
    std::vector<NereidSceneSurface> surfaces;
    uint32_t maxUploadsPerFrame=2;
    size_t maxEstimatedUploadBytes=8u*1024u*1024u;
    float visibilityRange=0;
    bool asyncPrepare=false;
    size_t maxStagingBytes=16u*1024u*1024u;
};

namespace nereid_manifest_detail {
inline float scalar(const Json& j,const char* field,float lo,float hi) {
    if(!j.isNumber())throw JsonError(std::string("nereidWater.")+field+": expected number");
    const float v=float(j.fx().toDouble());
    if(!std::isfinite(v)||v<lo||v>hi)
        throw JsonError(std::string("nereidWater.")+field+": outside range");
    return v;
}
inline lib::nereid::WaterSurfaceLod lod(const std::string& s) {
    using L=lib::nereid::WaterSurfaceLod;
    if(s=="near")return L::Near;
    if(s=="medium")return L::Medium;
    if(s=="far")return L::Far;
    throw JsonError("nereidWater.lod: unknown value");
}
inline void color(const Json& j,float& r,float& g,float& b) {
    if(!j.isArray()||j.size()!=3)throw JsonError("nereidWater.color: expected RGB triple");
    r=scalar(j[0],"color",0.f,1.f);
    g=scalar(j[1],"color",0.f,1.f);
    b=scalar(j[2],"color",0.f,1.f);
}
inline NereidSceneSurface surface(const Json& j) {
    using namespace lib::nereid;
    NereidSceneSurface s;
    readContact(j,s,s.mesh.grade,s.mesh.useGrade);
    if(j.has("lod"))s.mesh.lod=lod(j.getStr("lod"));
    if(j.has("autoLod")) {
        if(j["autoLod"].type()!=Json::Type::Bool)
            throw JsonError("nereidWater.autoLod: expected boolean");
        s.autoLod=j.getBool("autoLod");
    }
    if(j.has("mediumDistance"))
        s.mediumDistance=scalar(j["mediumDistance"],"mediumDistance",1.f,1000000.f);
    if(j.has("farDistance"))
        s.farDistance=scalar(j["farDistance"],"farDistance",1.f,1000000.f);
    if(j.has("lodHysteresis"))
        s.lodHysteresis=scalar(j["lodHysteresis"],"lodHysteresis",0.f,100000.f);
    if(s.farDistance<=s.mediumDistance ||
       s.lodHysteresis>=s.mediumDistance ||
       2*s.lodHysteresis>=s.farDistance-s.mediumDistance)
        throw JsonError("nereidWater: invalid LOD distances/hysteresis");
    if(j.has("oceanPatchRadius"))
        s.mesh.oceanPatchRadius=scalar(j["oceanPatchRadius"],"oceanPatchRadius",1.f,100000.f);
    if(j.has("oceanLod")) {
        const auto mode=j.getStr("oceanLod");
        if(mode=="rings")s.mesh.oceanRings=true;
        else if(mode=="patch")s.mesh.oceanRings=false;
        else throw JsonError("nereidWater.oceanLod: expected \"patch\" or \"rings\"");
    }
    if(j.has("oceanInnerCell"))
        s.mesh.oceanInnerCell=scalar(j["oceanInnerCell"],"oceanInnerCell",0.25f,10000.f);
    if(j.has("oceanInnerCells")) {
        const auto cells=worldInteger(j,"oceanInnerCells",16,4,64);
        if(cells%2)throw JsonError("nereidWater.oceanInnerCells: expected an even count");
        s.mesh.oceanInnerCells=uint16_t(cells);
    }
    if(j.has("uvScale"))s.mesh.uvScale=scalar(j["uvScale"],"uvScale",0.0001f,128.f);
    if(j.has("foamWidth"))s.mesh.foamWidth=scalar(j["foamWidth"],"foamWidth",0.f,1000.f);
    if(j.has("rippleTileGrid"))
        s.mesh.rippleTileGrid=uint8_t(worldInteger(j,"rippleTileGrid",1,1,8));
    if(j.has("maxVertices"))
        s.mesh.maxVertices=uint32_t(worldInteger(j,"maxVertices",65536,4,65536));
    if(j.has("waves")) {
        const auto& v=j["waves"];
        if(!v.isObject()||!v.has("mode")||!v["mode"].isString())
            throw JsonError("nereidWater.waves: expected object with \"mode\"");
        const std::string mode=v["mode"].str();
        if(mode=="spectral") {
            if(s.useGeometry||s.mesh.useGrade||s.body.footprint!=WaterFootprint::Infinite)
                throw JsonError("nereidWater.waves: \"spectral\" needs an infinite body without geometry or grade");
            s.waves.enabled=true;
            if(v.has("wind"))s.waves.wind=scalar(v["wind"],"waves.wind",0.f,40.f);
            if(v.has("direction"))s.waves.direction=scalar(v["direction"],"waves.direction",-360.f,360.f);
            if(v.has("swell"))s.waves.swell=scalar(v["swell"],"waves.swell",0.f,2.f);
            if(v.has("clarity"))s.waves.clarity=scalar(v["clarity"],"waves.clarity",0.f,1.f);
            if(v.has("gravity"))s.waves.gravity=scalar(v["gravity"],"waves.gravity",.1f,40.f);
            s.waves.seed=uint32_t(worldInteger(v,"seed",1,0,1000000));
        }else if(mode!="sines")throw JsonError("nereidWater.waves.mode: expected \"sines\" or \"spectral\"");
    }
    if(j.has("style")) {
        const auto& v=j["style"];
        if(!v.isObject())throw JsonError("nereidWater.style: expected object");
        if(v.has("deepColor"))color(v["deepColor"],s.style.deepR,s.style.deepG,s.style.deepB);
        if(v.has("foamColor"))color(v["foamColor"],s.style.foamR,s.style.foamG,s.style.foamB);
        if(v.has("opacity"))s.style.opacity=scalar(v["opacity"],"opacity",0.001f,0.98f);
        if(v.has("specular"))s.style.specular=scalar(v["specular"],"specular",0.85f,1.f);
        if(v.has("foamStrength"))s.style.foamStrength=scalar(v["foamStrength"],"foamStrength",0.f,1.f);
        if(v.has("refractionStrength"))s.style.refractionStrength=scalar(v["refractionStrength"],"refractionStrength",0.f,1.f);
        if(v.has("absorption"))s.style.absorption=scalar(v["absorption"],"absorption",0.f,4.f);
        if(v.has("shoreFoamDepth"))s.style.shoreFoamDepth=scalar(v["shoreFoamDepth"],"shoreFoamDepth",0.f,20.f);
        if(v.has("depthTint"))s.style.depthTint=scalar(v["depthTint"],"depthTint",0.f,1.f);
        if(v.has("underwaterDistortion"))s.style.underwaterDistortion=scalar(v["underwaterDistortion"],"underwaterDistortion",0.f,1.f);
        if(v.has("underwaterScattering"))s.style.underwaterScattering=scalar(v["underwaterScattering"],"underwaterScattering",0.f,1.f);
        if(v.has("turbidity"))s.style.turbidity=scalar(v["turbidity"],"turbidity",0.f,1.f);
        if(v.has("siltColor"))color(v["siltColor"],s.style.siltR,s.style.siltG,s.style.siltB);
        if(v.has("rapidFoamStrength"))s.style.rapidFoamStrength=scalar(v["rapidFoamStrength"],"rapidFoamStrength",0.f,1.f);
        if(v.has("rapidFlowThreshold"))s.style.rapidFlowThreshold=scalar(v["rapidFlowThreshold"],"rapidFlowThreshold",0.f,100.f);
        if(v.has("rapidNoiseScale"))s.style.rapidNoiseScale=scalar(v["rapidNoiseScale"],"rapidNoiseScale",0.1f,8.f);
        if(v.has("rapidFoamColor"))
            color(v["rapidFoamColor"],s.style.rapidFoamR,
                  s.style.rapidFoamG,s.style.rapidFoamB);
        if(v.has("rapidDetail")) {
            if(!v["rapidDetail"].isString())
                throw JsonError("nereidWater.rapidDetail: expected low, medium or high");
            const std::string quality=v["rapidDetail"].str();
            if(quality=="low")s.style.rapidDetail=WaterRapidDetail::Low;
            else if(quality=="medium")s.style.rapidDetail=WaterRapidDetail::Medium;
            else if(quality=="high")s.style.rapidDetail=WaterRapidDetail::High;
            else throw JsonError("nereidWater.rapidDetail: unknown quality");
        }
    }
    return s;
}
} // namespace nereid_manifest_detail

inline NereidManifest parseNereidWaterManifest(const Json& root) {
    NereidManifest out;
    const auto config=nereidEntityManifest(root);
    if(config.isObject()&&config.size()==0)return out;
    if(!config.isObject())throw JsonError("nereidWater: expected object");
    out.maxUploadsPerFrame=uint32_t(worldInteger(config,"maxUploadsPerFrame",2,1,16));
    if(config.has("asyncPrepare") &&
       config["asyncPrepare"].type()!=Json::Type::Bool)
        throw JsonError("nereidWater.asyncPrepare: expected boolean");
    out.asyncPrepare=config.getBool("asyncPrepare",false);
    out.maxStagingBytes=size_t(worldInteger(config,"maxStagingBytes",
        16*1024*1024,1024,64*1024*1024));
    out.maxEstimatedUploadBytes=size_t(worldInteger(config,"maxEstimatedUploadBytes",8*1024*1024,1024,64*1024*1024));
    if(config.has("visibilityRange"))out.visibilityRange=nereid_manifest_detail::scalar(config["visibilityRange"],"visibilityRange",0.f,1000000.f);
    const auto& surfaces=config["surfaces"];
    if(!surfaces.isArray()||surfaces.size()>NereidWaterScene::kMaxSurfaces)
        throw JsonError("nereidWater.surfaces: expected at most 64");
    out.surfaces.reserve(surfaces.size());
    for(const auto& j:surfaces.items())
        out.surfaces.push_back(nereid_manifest_detail::surface(j));
    if(std::count_if(out.surfaces.begin(),out.surfaces.end(),[](const NereidSceneSurface& s){return s.waves.enabled;})>1)
        throw JsonError("nereidWater.waves: one spectral sea per world");
    // Validate explicit and synthetic identifiers before constructing GPU state.
    std::vector<uint64_t> seen;
    for(size_t i=0;i<out.surfaces.size();++i) {
        const auto id=out.surfaces[i].id?out.surfaces[i].id:
            ((uint64_t(1)<<63)|(uint64_t(i)+1));
        if(std::find(seen.begin(),seen.end(),id)!=seen.end())
            throw JsonError("nereidWater: duplicate surface id");
        seen.push_back(id);
    }
    return out;
}
} // namespace aiverse::world
