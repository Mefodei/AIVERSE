// Studio's bounded native API for procedural building Assets. Never let a WebView
// supply a filesystem path, invoke a process or write arbitrary data.
#pragma once

#include "apps/studio-native/StudioAssetCatalog.h"
#include "apps/editor/core/BrandingOps.h"
#include "apps/studio-native/StudioBuildingDependencies.h"
#include "apps/studio-native/StudioBuildingTopology.h"
#include "apps/studio-native/StudioContentDirectory.h"
#include "engine/buildings/BuildingGlbWriter.h"
#include "engine/buildings/BuildingPngEncoder.h"
#include "engine/buildings/BuildingMaterialAssets.h"
#include "engine/buildings/BuildingRoomVisibility.h"
#include "engine/render/Model.h"
#include <engine/toolkit/BridgeGenerator.h>
#include <engine/toolkit/BuildingFeatureGenerator.h>
#include "engine/data/Json.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <vector>
#include <set>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <string>
#include <system_error>

namespace aiverse::studio {
namespace buildingStudioDetail {
namespace fs = std::filesystem;
using namespace aiverse::lib::systems;

inline Json string(const std::string& v) { return Json::string(v); }
inline bool safeId(const std::string& id) {
    if(id.empty() || id.size()>48) return false;
    for(unsigned char c:id)if(!((c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='-'||c=='_'))return false;
    return true;
}
// Material IDs are catalog keys, not filesystem components. Existing styles
// include hazardY/glassLit and project libraries allow capital letters.
inline bool safeMaterialId(const std::string& id){
    if(id.empty()||id.size()>64)return false;
    for(unsigned char c:id)if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='-'||c=='_'))return false;
    return true;
}
inline fs::path stylesDirectory(const fs::path& engine) {
    if(engine.empty())throw std::runtime_error("Engine content is not configured");
    const auto dir=engine/"engine"/"assets"/"building-styles";
    std::error_code ec;
    const auto status=fs::symlink_status(dir,ec);
    if(ec||!fs::is_directory(status)||fs::is_symlink(status))
        throw std::runtime_error("Building-style assets are not installed");
    return dir;
}
inline BuildingStyle load(const fs::path& engine,const std::string& id) {
    if(!safeId(id))throw std::runtime_error("Invalid building style identifier");
    auto dir=stylesDirectory(engine),file=dir/(id+".json");
    std::error_code ec;
    const auto status=fs::symlink_status(file,ec);
    if(ec||!fs::is_regular_file(status)||fs::is_symlink(status))
        throw std::runtime_error("Style '"+id+"' was not found in the engine");
    const auto style=readBuildingStyle(Json::parseFile(file.string()),"building-styles/"+id);
    if(style.id!=id)throw std::runtime_error("Style id must match its file name");
    return style;
}
inline FunctionalRoofProfile suggestedFunctionalRoof(const BuildingStyle& style){
    const auto* kind=style.structureKind("residence");
    if(!kind)return FunctionalRoofProfile::Flat;
    switch(kind->body){
      case StructureBody::Gable:return FunctionalRoofProfile::Gable;
      case StructureBody::Spire:case StructureBody::Facet:case StructureBody::Pyramid:return FunctionalRoofProfile::Hip;
      case StructureBody::Barrel:case StructureBody::Greenhouse:return FunctionalRoofProfile::Barrel;
      case StructureBody::Dome:case StructureBody::Bulb:return FunctionalRoofProfile::Dome;
      case StructureBody::Shed:return FunctionalRoofProfile::Shed;
      case StructureBody::Ziggurat:case StructureBody::Stacked:case StructureBody::Terrace:return FunctionalRoofProfile::Terrace;
      case StructureBody::Pagoda:return FunctionalRoofProfile::Pagoda;
      default:return FunctionalRoofProfile::Flat;
    }
}
inline std::string settingId(const std::string& style) {
    // Older scifi-* and modern-* styles share the original editor family.
    // All other settings are discovered by their authored style asset ID;
    // new settings need no hardcoded Studio or genre registration.
    // Sci-Fi / Space is a separate authored architecture, not a legacy variant.
    if(style=="scifi-space")return style;
    if(style=="scifi"||style.rfind("scifi-",0)==0)return "scifi";
    if(style=="modern"||style.rfind("modern-",0)==0)return "modern";
    return style;
}

struct Request {
    std::string style,kind;
    uint64_t seed=1;
    int textureResolution=0; // zero uses authored per-material quality
    bool uniqueAtlas=false;
    bool generateVisualLods=false;
    BuildingDetailMode detailMode=BuildingDetailMode::Standard;
    uint32_t targetTriangles=0;
    float footingDepth=0.f;
    WindowLightingMode windowLighting=WindowLightingMode::Day;
    std::string facadeSign;
    bool roofParapet=true;
    StructureSize dimensions{};
    bool composeFeatures=false;
    FunctionalBuildingRecipe functionalRecipe{};
    std::map<std::string,std::string> materialBindings; // style material ID -> project library name
};
inline Request request(const Json& params) {
    if(!params.isObject())throw std::runtime_error("Building request must be an object");
    Request req;
    req.style=params.getStr("style");
    req.kind=params.getStr("function");
    req.composeFeatures=params.getStr("mode")=="features";
    if(!safeId(req.style)||(!req.composeFeatures&&!safeId(req.kind)))
        throw std::runtime_error("Choose a valid style and building function");
    const Json& seed=params["seed"];
    if(!seed.isNumber())throw std::runtime_error("Building seed must be a nonnegative integer");
    const double s=seed.toDouble(-1);
    if(!std::isfinite(s)||s<0||s>2147483647.0||std::floor(s)!=s)
        throw std::runtime_error("Building seed must be an integer from 0 to 2147483647");
    req.seed=uint64_t(s);
    if(params.has("textureResolution")){
        const auto& value=params["textureResolution"];const double n=value.toDouble(-1);
        if(!value.isNumber()||(n!=128&&n!=256&&n!=512))throw std::runtime_error("Texture resolution must be 128, 256 or 512");
        req.textureResolution=int(n);
    }
    if(params.has("uniqueAtlas")){
        if(params["uniqueAtlas"].type()!=Json::Type::Bool)throw std::runtime_error("uniqueAtlas must be boolean");
        req.uniqueAtlas=params.getBool("uniqueAtlas");
    }
    if(params.has("detailMode")){
        if(!params["detailMode"].isString())throw std::runtime_error("detailMode must be 'standard' or 'strata'");
        const auto m=params.getStr("detailMode");
        if(m=="standard")req.detailMode=BuildingDetailMode::Standard;
        else if(m=="strata")req.detailMode=BuildingDetailMode::Strata;
        else throw std::runtime_error("detailMode must be 'standard' or 'strata'");
    }
    if(params.has("targetTriangles")){
        const auto& v=params["targetTriangles"];const double n=v.toDouble(-1);
        if(!v.isNumber()||!std::isfinite(n)||n<0||n>2000000.0||std::floor(n)!=n)
            throw std::runtime_error("targetTriangles must be an integer from 0 to 2000000");
        req.targetTriangles=uint32_t(n);
    }
    if(params.has("footingDepth")){
        const auto& v=params["footingDepth"];const double n=v.toDouble(-1);
        if(!v.isNumber()||!std::isfinite(n)||n<0||n>8.0)
            throw std::runtime_error("footingDepth must be between 0 and 8 metres");
        req.footingDepth=float(n);
    }
    if(params.has("windowLighting")){
        if(!params["windowLighting"].isString())
            throw std::runtime_error("windowLighting must be 'day', 'evening' or 'all'");
        const auto wl=params.getStr("windowLighting");
        if(wl=="day")req.windowLighting=WindowLightingMode::Day;
        else if(wl=="evening")req.windowLighting=WindowLightingMode::EveningZones;
        else if(wl=="all")req.windowLighting=WindowLightingMode::AllLit;
        else throw std::runtime_error("windowLighting must be 'day', 'evening' or 'all'");
    }
    if(params.has("facadeSign")){
        if(!params["facadeSign"].isString())throw std::runtime_error("facadeSign must be a string");
        const auto sign=params.getStr("facadeSign");
        if(sign.size()>64)throw std::runtime_error("facadeSign must be at most 64 bytes");
        for(unsigned char ch:sign)if(ch<0x20)throw std::runtime_error("facadeSign contains invalid control characters");
        req.facadeSign=sign;
    }
    if(params.has("roofParapet")){
        if(params["roofParapet"].type()!=Json::Type::Bool)throw std::runtime_error("roofParapet must be boolean");
        req.roofParapet=params.getBool("roofParapet");
    }
    if(params.has("generateVisualLods")){
        if(params["generateVisualLods"].type()!=Json::Type::Bool)throw std::runtime_error("generateVisualLods must be boolean");
        req.generateVisualLods=params.getBool("generateVisualLods");
    }
    if(req.generateVisualLods&&req.uniqueAtlas)
        throw std::runtime_error("Semantic LOD requires tiled textures (disable uniqueAtlas)");
    if(req.generateVisualLods&&req.detailMode==BuildingDetailMode::Strata)
        throw std::runtime_error("STRATA mode requires a single high-poly LOD0 mesh (disable generateVisualLods)");
    const auto positive=[&](const char* field){
        const Json& v=params[field];
        if(!v.isNumber())throw std::runtime_error(std::string("Building ")+field+" must be a number in metres");
        const double n=v.toDouble(-1);
        if(!std::isfinite(n)||n<=0||n>160)
            throw std::runtime_error(std::string("Building ")+field+" is outside supported limits");
        return float(n);
    };
    req.dimensions={positive("width"),positive("height"),positive("depth")};
    if(req.composeFeatures){
        req.functionalRecipe=readFunctionalBuildingRecipe(params,"building-recipe");
        if(req.footingDepth>0.f&&req.functionalRecipe.footingDepth<=0.f)
            req.functionalRecipe.footingDepth=req.footingDepth;
        if(!req.facadeSign.empty()&&req.functionalRecipe.facadeSign.empty())
            req.functionalRecipe.facadeSign=req.facadeSign;
        if(params.has("roofParapet"))
            req.functionalRecipe.roofParapet=req.roofParapet;
        if(req.detailMode==BuildingDetailMode::Strata){
            req.functionalRecipe.detailMode=1;
            if(req.targetTriangles>0)req.functionalRecipe.targetTriangles=req.targetTriangles;
        }
    }
    if(params.has("materialBindings")){
        const Json& bindings=params["materialBindings"];
        if(!bindings.isObject()||bindings.members().size()>64)
            throw std::runtime_error("Material overrides must be an object of at most 64 slots");
        for(const auto& [slot,name]:bindings.members()){
            if(!safeMaterialId(slot)||!name.isString()||!safeMaterialId(name.str()))
                throw std::runtime_error("Invalid style material slot or project material identifier");
            req.materialBindings.emplace(slot,name.str());
        }
    }
    if(params.has("setting") && params.getStr("setting")!=settingId(req.style))
        throw std::runtime_error("Style does not belong to the selected setting");
    return req;
}

inline void applyProjectMaterials(const fs::path& project,const Request& req,
                                  StyledStructure& generated){
    if(req.materialBindings.empty())return;
    if(project.empty())throw std::runtime_error("Material overrides require an open project");
    std::error_code ec;
    const fs::path path=project/"materials.json";
    const auto status=fs::symlink_status(path,ec);
    if(ec||!fs::is_regular_file(status)||fs::is_symlink(status))
        throw std::runtime_error("Project materials.json unavailable or unsafe");
    const Json doc=Json::parseFile(path.string());
    const Json& library=doc["materials"];
    if(!library.isObject())
        throw std::runtime_error("Project materials.json lacks materials object");
    // Studio's existing material editor persists project-relative texture
    // paths after resolving GUIDs at the trust boundary. Convert those
    // paths back to stable GUIDs for the procedural GLB emitter.
    StudioAssetCatalog assetCatalog(project);
    assetCatalog.rebuild();
    std::set<std::string> used;
    for(auto& styleMaterial:generated.mesh.materials){
        auto chosen=req.materialBindings.find(styleMaterial.id);
        if(chosen==req.materialBindings.end())continue;
        used.insert(styleMaterial.id);
        const Json& material=library[chosen->second];
        if(!material.isObject())
            throw std::runtime_error("Unknown project material: "+chosen->second);
        const auto number=[&](const char* name,float& target,float min,float max){
            if(!material.has(name))return;
            const Json& value=material[name];
            if(!value.isNumber()||!std::isfinite(value.toDouble())||
               value.toDouble()<min||value.toDouble()>max)
                throw std::runtime_error("Invalid PBR "+std::string(name)+" on "+chosen->second);
            target=float(value.toDouble());
        };
        number("metallic",styleMaterial.metallic,0.f,1.f);
        number("roughness",styleMaterial.roughness,0.f,1.f);
        number("emissiveStrength",styleMaterial.emissiveStrength,0.f,100.f);
        number("normalScale",styleMaterial.normalScale,0.f,16.f);
        number("occlusionStrength",styleMaterial.occlusionStrength,0.f,1.f);
        const auto uvPair=[&](const char* key,std::array<float,2>& target){
            if(!material.has(key))return;
            const Json& value=material[key];
            if(!value.isArray()||value.size()!=2)
                throw std::runtime_error(std::string(key)+" must be [u,v]");
            for(size_t i=0;i<2;++i){
                const double n=value[i].toDouble(std::numeric_limits<double>::quiet_NaN());
                if(!value[i].isNumber()||!std::isfinite(n)||std::abs(n)>1024.)
                    throw std::runtime_error("Invalid material UV transform");
                target[i]=float(n);
            }
        };
        uvPair("uvScale",styleMaterial.uvScale);
        uvPair("uvOffset",styleMaterial.uvOffset);
        const auto color=[&](const char* name,StyleRgb& target){
            if(!material.has(name))return;
            const Json& value=material[name];
            if(!value.isArray()||value.size()<3)
                throw std::runtime_error("Invalid PBR colour array in "+chosen->second);
            for(size_t i=0;i<3;++i){
                if(!value[i].isNumber()||!std::isfinite(value[i].toDouble())||
                   value[i].toDouble()<0||value[i].toDouble()>1)
                    throw std::runtime_error("Invalid PBR colour channel in "+chosen->second);
                target[i]=float(value[i].toDouble());
            }
        };
        color("color",styleMaterial.color);
        color("emissive",styleMaterial.emissive);
        const auto guid=[&](const char* name,std::string& target){
            if(!material.has(name))return;
            if(!material[name].isString())
                throw std::runtime_error("Texture must be an Assets GUID, not a path");
            const auto value=material[name].str();
            if(value.empty()){target.clear();return;}
            if(value.size()==32&&std::all_of(value.begin(),value.end(),[](char ch){
                return (ch>='0'&&ch<='9')||(ch>='a'&&ch<='f');
            })){
                auto entry=assetCatalog.byGuid(value);
                if(!entry||entry->directory||entry->importer!="texture")
                    throw std::runtime_error("Material texture GUID not found in Assets");
                target=value;return;
            }
            // Existing material_set stores content-relative paths, not
            // GUIDs. Resolve only safely normalized catalog entries.
            const std::string prefix="content/";
            if(value.rfind(prefix,0)!=0)
                throw std::runtime_error("Material texture must be an Assets GUID or content path");
            const std::string relative=value.substr(prefix.size());
            if(relative.empty()||relative.find("..")!=std::string::npos||
               relative[0]=='/'||relative.find('\\')!=std::string::npos)
                throw std::runtime_error("Unsafe material texture reference");
            const auto entry=assetCatalog.byPath(relative);
            if(!entry||entry->directory||entry->importer!="texture")
                throw std::runtime_error("Material texture missing from Assets");
            target=entry->guid;
        };
        guid("texture",styleMaterial.textures.baseColor);
        guid("metallicRoughnessMap",styleMaterial.textures.metallicRoughness);
        guid("normalMap",styleMaterial.textures.normal);
        guid("occlusionMap",styleMaterial.textures.occlusion);
        guid("emissiveMap",styleMaterial.textures.emissive);
    }
    // Shared material library may not author rotation yet. Style-local
    // rotation remains valid and is exported via KHR_texture_transform.
    if(used.size()!=req.materialBindings.size())
        throw std::runtime_error("Material binding references a missing architecture style slot");
    for(auto& lod:generated.visualLods)lod.mesh.materials=generated.mesh.materials;
}

inline StyledStructure produce(const fs::path& engine,const Request& req) {
    const auto style=load(engine,req.style);
    StyledStructure generated;
    if(req.composeFeatures){
        auto result=generateFunctionalBuilding(style,req.functionalRecipe);
        if(!result)
            throw std::runtime_error("Functional building recipe: "+result.error);
        if(req.generateVisualLods)generateFunctionalBuildingVisualLods(style,req.functionalRecipe,result);
        generated=std::move(result.building);
    }else{
        if(!style.structureKind(req.kind))
            throw std::runtime_error("Building preset '"+req.kind+"' is not available in style '"+req.style+"'");
        const BuildingGenerationOptions opts{req.detailMode,req.targetTriangles,req.footingDepth,req.windowLighting,req.facadeSign};
        generated=dressStructure(style,req.kind,req.seed,{},0,req.dimensions,opts);
        if(generated.mesh.vertices.empty())
            throw std::runtime_error(generated.fitError.empty()
                ?"Building cannot fit the requested dimensions and physical clearances"
                :generated.fitError);
        if(req.generateVisualLods)
            generateStructureVisualLods(style,req.kind,req.seed,{},0,req.dimensions,generated,opts);
    }
    if(req.textureResolution)for(auto& material:generated.mesh.materials)material.surfaceResolution=req.textureResolution;
    for(auto& lod:generated.visualLods)lod.mesh.materials=generated.mesh.materials;
    uint64_t generatedBytes=0;
    for(const auto& material:generated.mesh.materials)if(!material.surfacePattern.empty())
        generatedBytes+=uint64_t(material.surfaceResolution)*material.surfaceResolution*4u*kBuildingSurfaceChannels.size();
    if(generatedBytes>128u*1024u*1024u)throw std::runtime_error("Generated building exceeds 128 MiB procedural texture budget");
    const size_t maxTris=(req.detailMode==BuildingDetailMode::Strata)
        ?std::clamp<size_t>(req.targetTriangles?size_t(req.targetTriangles)*2u:1000000u,250000u,2500000u)
        :150000u;
    if(generated.mesh.triangles()>maxTris)
        throw std::runtime_error("Generated building exceeds the configured triangle asset budget");
    return generated;
}
} // namespace buildingStudioDetail

// Pure CPU catalog and preview: no project mutation and no speculative GPU claims.
inline Json studioBuildingCatalog(const std::filesystem::path& engine) {
    namespace fs=std::filesystem;
    using namespace buildingStudioDetail;
    Json out=Json::object(),styles=Json::array();
    auto root=stylesDirectory(engine);
    size_t scanned=0;
    for(const auto& item:fs::directory_iterator(root)){
        if(++scanned>100)break;
        std::error_code ec;
        if(!fs::is_regular_file(item.symlink_status(ec))||ec||item.path().extension()!=".json")continue;
        const std::string id=item.path().stem().string();
        if(!safeId(id))continue;
        const auto style=load(engine,id);
        // Functional property recipes work with *any* material style, even
        // a facade-only file with no legacy preset building roles.
        Json s=Json::object(),functions=Json::array();
        s.set("id",string(style.id));s.set("name",string(style.name));s.set("setting",string(settingId(id)));
        for(const auto& k:style.structures){
            Json f=Json::object();f.set("id",string(k.id));f.set("name",string(k.id));
            f.set("width",Json::number(double(k.width)));
            f.set("height",Json::number(double((k.height.lo+k.height.hi)*0.5f)));
            f.set("depth",Json::number(double(k.depth)));
            functions.push(std::move(f));
        }
        Json slots=Json::array(),surfaces=Json::object();
        for(const auto& material:style.materials){
            slots.push(string(material.id));
            Json surface=Json::object();
            surface.set("pattern",string(material.surfacePattern));
            surface.set("seed",Json::number(int64_t(material.surfaceSeed)));
            surface.set("resolution",Json::number(int64_t(material.surfaceResolution)));
            surfaces.set(material.id,std::move(surface));
        }
        s.set("materials",std::move(slots));
        s.set("recommendedRoof",string(functionalRoofProfileName(suggestedFunctionalRoof(style))));
        s.set("surfaces",std::move(surfaces));
        s.set("functions",std::move(functions));styles.push(std::move(s));
    }
    out.set("styles",std::move(styles));
    Json bridgeSchemes=Json::array();
    constexpr std::pair<BridgeScheme,const char*> kSchemeLabels[]={
        {BridgeScheme::Beam,"Beam (simply supported)"},
        {BridgeScheme::ContinuousBeam,"Continuous beam (haunched)"},
        {BridgeScheme::Cantilever,"Cantilever (Gerber)"},
        {BridgeScheme::Frame,"Rigid frame (slanted legs)"},
        {BridgeScheme::FrameSuspended,"Frame-suspended"},
        {BridgeScheme::ArchUnder,"Arch under-deck (viaduct)"},
        {BridgeScheme::ArchThrough,"Arch through / tied-arch"},
        {BridgeScheme::TrussDeck,"Deck truss (under-deck)"},
        {BridgeScheme::TrussThrough,"Through truss (over-deck)"},
        {BridgeScheme::CableStayed,"Cable-stayed (pylons + fan)"},
        {BridgeScheme::Suspension,"Suspension (catenary cables)"},
        {BridgeScheme::Combined,"Combined (arch + truss + hangers)"},
        {BridgeScheme::MovableBascule,"Movable bascule (double-leaf)"},
        {BridgeScheme::MovableLift,"Movable vertical-lift"},
        {BridgeScheme::MovableSwing,"Movable swing (central pivot)"},
        {BridgeScheme::Pontoon,"Pontoon (floating NEREID)"}
    };
    for(const auto& [scheme,label]:kSchemeLabels){
        Json row=Json::object();
        row.set("id",string(bridgeSchemeName(scheme)));
        row.set("name",string(label));
        bridgeSchemes.push(std::move(row));
    }
    out.set("bridgeSchemes",std::move(bridgeSchemes));
    Json bridgeMaterials=Json::array();
    constexpr std::pair<BridgeMaterialSystem,const char*> kMaterialLabels[]={
        {BridgeMaterialSystem::Steel,"Structural steel"},
        {BridgeMaterialSystem::RcPrestressed,"Prestressed concrete box"},
        {BridgeMaterialSystem::RcPrecast,"Precast RC beams"},
        {BridgeMaterialSystem::StoneMasonry,"Stone masonry"},
        {BridgeMaterialSystem::Timber,"Timber trestle"}
    };
    for(const auto& [mat,label]:kMaterialLabels){
        Json row=Json::object();
        row.set("id",string(bridgeMaterialName(mat)));
        row.set("name",string(label));
        bridgeMaterials.push(std::move(row));
    }
    out.set("bridgeMaterials",std::move(bridgeMaterials));
    return out;
}
// Read-only style surface preview. One validated material, four bounded
// PNGs (128/256/512). Uses the same portable generator as native Model/GLB.
inline Json studioBuildingSurfacePreview(const std::filesystem::path& engine,const Json& params) {
    using namespace buildingStudioDetail;
    const auto id=params.getStr("style"),slot=params.getStr("slot");
    if(slot.empty()||slot.size()>64)throw std::runtime_error("Invalid building material slot");
    const auto style=load(engine,id);
    const auto it=std::find_if(style.materials.begin(),style.materials.end(),
        [&](const StyleMaterial& material){return material.id==slot;});
    if(it==style.materials.end()||it->surfacePattern.empty())
        throw std::runtime_error("Material has no procedural surface");
    int resolution=it->surfaceResolution;
    if(params.has("resolution")){
        const auto& value=params["resolution"];const double n=value.toDouble(-1);
        if(!value.isNumber()||(n!=128&&n!=256&&n!=512))throw std::runtime_error("Invalid texture preview resolution");
        resolution=int(n);
    }
    Json out=Json::object(),maps=Json::array();
    const char* keys[]={"baseColor","metallicRoughness","normal","occlusion"};
    const char* labels[]={"Base Color","Metallic / Roughness","Normal","Ambient Occlusion"};
    for(size_t i=0;i<kBuildingSurfaceChannels.size();++i){
        const auto pixels=generateBuildingSurface(it->surfacePattern,it->id,it->surfaceSeed,
            kBuildingSurfaceChannels[i],resolution);
        const auto png=building::encodeBuildingPngRgba(pixels.rgba,pixels.width,pixels.height);
        const std::string bytes(reinterpret_cast<const char*>(png.data()),png.size());
        Json map=Json::object();
        map.set("channel",string(keys[i]));map.set("label",string(labels[i]));
        map.set("url",string("data:image/png;base64,"+editor::base64Encode(bytes)));
        maps.push(std::move(map));
    }
    out.set("style",string(id));out.set("slot",string(slot));
    out.set("resolution",Json::number(int64_t(resolution)));
    out.set("maps",std::move(maps));return out;
}
// Temporary GPU preview requests use exactly the native geometry and
// project PBR material override path. No disk writes, sidecar or new GUID.
inline std::unique_ptr<render::Model> studioBuildingPreviewCpuModel(
    const std::filesystem::path& engine,const std::filesystem::path& project,
    const Json& params){
    namespace fs=std::filesystem;
    using namespace buildingStudioDetail;
    if(project.empty())throw std::runtime_error("Open a project before previewing");
    const auto req=request(params);
    auto built=produce(engine,req);
    applyProjectMaterials(project,req,built);
    if(req.uniqueAtlas)return building::runtimeAtlasBuildingModel(built,"studio/generated-building-preview");
    // No asset index write when all material maps use generated PBR.
    // An explicit imported GUID may use the existing project's catalog.
    std::unique_ptr<StudioAssetCatalog> catalog;
    const auto content=studioContentRoot(project);
    building::BuildingImageByGuid resolver=[&](
        const std::string& guid,render::Image& image,std::string& issue){
        if(!catalog)catalog=std::make_unique<StudioAssetCatalog>(project);
        const auto entry=catalog->byGuid(guid);
        if(!entry||entry->directory||entry->importer!="texture"){
            issue="Building preview texture GUID does not resolve";return false;
        }
        const fs::path relative(entry->path);
        if(relative.empty()||relative.is_absolute()){
            issue="Invalid building preview texture path";return false;
        }
        fs::path source=content;
        for(const auto& component:relative){
            if(component=="."||component==".."||component.empty()){
                issue="Unsafe preview texture reference";return false;
            }
            source/=component;
            std::error_code ec;
            if(fs::is_symlink(fs::symlink_status(source,ec))||ec){
                issue="Preview texture path must not be symlinked";return false;
            }
        }
        std::error_code ec;
        if(!fs::is_regular_file(source,ec)||ec||
           fs::file_size(source,ec)>16u*1024u*1024u||ec){
            issue="Preview texture source is missing or too large";return false;
        }
        std::ifstream input(source,std::ios::binary);
        if(!input){issue="Cannot open preview texture";return false;}
        const std::string bytes{
            std::istreambuf_iterator<char>(input),
            std::istreambuf_iterator<char>()};
        if(!(input.good()||input.eof())||
           !render::decodeImage(bytes,image)){
            issue="Cannot decode preview texture";return false;
        }
        return true;
    };
    std::string error;
    auto model=req.generateVisualLods?
        building::runtimeTexturedBuildingModel(built,resolver,"studio/generated-building-preview",&error):
        building::runtimeRoomPartitionedBuildingModel(built,resolver,"studio/generated-building-preview",&error);
    if(!model)throw std::runtime_error(error.empty()?
        "Building preview CPU Model failed":error);
    return model;
}

inline Json studioBuildingInspect(const std::filesystem::path& engine,const Json& params) {
    using namespace buildingStudioDetail;
    auto req=request(params);
    // Preview intentionally reports geometry only. Project material
    // overrides are resolved by the project-aware generate path.
    const auto model=produce(engine,req);
    Json out=Json::object();
    out.set("seed",Json::number(int64_t(req.seed)));
    out.set("triangles",Json::number(int64_t(model.mesh.triangles())));
    out.set("vertices",Json::number(int64_t(model.mesh.vertices.size())));
    out.set("materials",Json::number(int64_t(model.mesh.parts.size())));
    out.set("width",Json::number(double(model.mesh.boundsMax[0]-model.mesh.boundsMin[0]),3));
    out.set("height",Json::number(double(model.mesh.boundsMax[1]-model.mesh.boundsMin[1]),3));
    out.set("depth",Json::number(double(model.mesh.boundsMax[2]-model.mesh.boundsMin[2]),3));
    if(req.generateVisualLods){
        Json lods=Json::array();
        for(const auto& lod:model.visualLods){
            Json row=Json::object();
            row.set("detailLevel",Json::number(int64_t(lod.detailLevel)));
            row.set("maxPixels",Json::number(double(lod.maxPixels)));
            row.set("triangles",Json::number(int64_t(lod.mesh.triangles())));
            row.set("vertices",Json::number(int64_t(lod.mesh.vertices.size())));
            lods.push(std::move(row));
        }
        out.set("visualLods",std::move(lods));
    }
    if(!model.roomVisualRanges.empty()){
        Json groups=Json::array();
        for(const auto& group:buildingVisualGroups(model,model.mesh)){
            size_t triangles=0;for(const auto& [material,indices]:group.indices){(void)material;triangles+=indices.size()/3;}
            if(!triangles)continue;
            Json item=Json::object();item.set("id",string(group.name));
            item.set("triangles",Json::number(int64_t(triangles)));groups.push(std::move(item));
        }
        out.set("visualGroups",std::move(groups));
    }
    // Inspect the exact functional structure graph and generated apertures,
    // not a browser-invented approximation of door positions.
    if(req.composeFeatures){
        const auto style=load(engine,req.style);
        const auto detailed=generateFunctionalBuilding(style,req.functionalRecipe);
        if(!detailed)throw std::runtime_error(detailed.error);
        Json sockets=Json::array();
        for(const auto& a:detailed.anchors){
            Json socket=Json::object();
            socket.set("socketId",string(a.socketId));
            socket.set("kind",string(buildingFeatureName(a.kind)));
            socket.set("side",string(buildingFeatureSideName(a.side)));
            socket.set("featureIndex",Json::number(int64_t(a.featureIndex)));
            socket.set("width",Json::number(double(a.width),3));
            socket.set("height",Json::number(double(a.height),3));
            socket.set("open",Json::number(double(a.open),3));
            if(a.featureIndex<req.functionalRecipe.features.size()){
                const auto& feature=req.functionalRecipe.features[a.featureIndex];
                if(feature.kind==BuildingFeatureKind::Window||feature.kind==BuildingFeatureKind::PersonnelDoor||feature.kind==BuildingFeatureKind::LargeGate||feature.kind==BuildingFeatureKind::SmallGate)
                    socket.set("floor",Json::number(int64_t(feature.floor)));
            }
            Json point=Json::array();
            point.push(Json::number(a.outside.x.toDouble(),3));
            point.push(Json::number(a.outside.y.toDouble(),3));
            point.push(Json::number(a.outside.z.toDouble(),3));
            socket.set("outside",std::move(point));
            sockets.push(std::move(socket));
        }
        out.set("roofProfile",string(functionalRoofProfileName(req.functionalRecipe.roofProfile)));
        out.set("roofRise",Json::number(double(req.functionalRecipe.roofRise),3));
        Json roofSections=Json::array();
        for(const auto& section:detailed.graph.roofSections){
            Json row=Json::object();
            row.set("x0",Json::number(double(section.x0),3));row.set("z0",Json::number(double(section.z0),3));
            row.set("x1",Json::number(double(section.x1),3));row.set("z1",Json::number(double(section.z1),3));
            row.set("base",Json::number(double(section.base),3));row.set("rise",Json::number(double(section.rise),3));
            row.set("ridgeAlongX",Json::fromBool(section.ridgeAlongX));
            roofSections.push(std::move(row));
        }
        out.set("roofSections",std::move(roofSections));
        Json polygon=Json::array();for(const auto& p:detailed.graph.footprintPolygon){
            Json point=Json::array();for(float v:p)point.push(Json::number(double(v),3));polygon.push(std::move(point));}
        out.set("footprintPolygon",std::move(polygon));
        out.set("floors",Json::number(int64_t(req.functionalRecipe.floors)));
        out.set("roomsX",Json::number(int64_t(req.functionalRecipe.roomsX)));
        out.set("roomsZ",Json::number(int64_t(req.functionalRecipe.roomsZ)));
        Json footprint=Json::array();for(const auto& row:req.functionalRecipe.footprint)footprint.push(string(row));
        out.set("footprint",std::move(footprint));
        Json floorMasks=Json::array();for(const auto& mask:req.functionalRecipe.floorFootprints){
            Json rows=Json::array();for(const auto& row:mask)rows.push(string(row));floorMasks.push(std::move(rows));}
        out.set("floorFootprints",std::move(floorMasks));
        Json terraces=Json::array(),access=Json::array();
        for(const auto& deck:detailed.graph.terraces){
            Json row=Json::object();row.set("floor",Json::number(int64_t(deck.floor)));
            row.set("x",Json::number(int64_t(deck.x)));row.set("z",Json::number(int64_t(deck.z)));
            row.set("height",Json::number(double(deck.y),3));terraces.push(std::move(row));
        }
        for(const auto& link:detailed.graph.terraceAccess){
            Json row=Json::object();row.set("socketId",string(link.socketId));row.set("roomId",string(link.roomId));
            row.set("floor",Json::number(int64_t(link.floor)));row.set("x",Json::number(int64_t(link.x)));
            row.set("z",Json::number(int64_t(link.z)));access.push(std::move(row));
        }
        out.set("terraces",std::move(terraces));out.set("terraceAccess",std::move(access));
        Json balconies=Json::array();for(const auto& deck:detailed.graph.balconies){
            Json row=Json::object();row.set("socketId",string(deck.socketId));row.set("floor",Json::number(int64_t(deck.floor)));
            row.set("x",Json::number(int64_t(deck.x)));row.set("z",Json::number(int64_t(deck.z)));
            row.set("x0",Json::number(double(deck.x0),3));row.set("z0",Json::number(double(deck.z0),3));
            row.set("x1",Json::number(double(deck.x1),3));row.set("z1",Json::number(double(deck.z1),3));
            row.set("height",Json::number(double(deck.y),3));
            row.set("support",string(deck.support==BuildingBalconySupport::Columns?"columns":"cantilever"));
            balconies.push(std::move(row));
        }
        out.set("balconies",std::move(balconies));
        Json roomUses=Json::array(),furniture=Json::array();
        for(const auto& room:detailed.graph.roomUses){
            Json row=Json::object();row.set("roomId",string(room.roomId));row.set("use",string(buildingRoomUseName(room.use)));roomUses.push(std::move(row));
        }
        for(const auto& item:detailed.graph.furniture){
            Json row=Json::object();row.set("id",string(item.id));row.set("roomId",string(item.roomId));
            row.set("floor",Json::number(int64_t(item.floor)));row.set("kind",string(buildingFurnitureName(item.kind)));
            row.set("x0",Json::number(double(item.x0),3));row.set("z0",Json::number(double(item.z0),3));
            row.set("x1",Json::number(double(item.x1),3));row.set("z1",Json::number(double(item.z1),3));
            row.set("y0",Json::number(double(item.y0),3));row.set("y1",Json::number(double(item.y1),3));
            furniture.push(std::move(row));
        }
        out.set("roomUses",std::move(roomUses));out.set("furniture",std::move(furniture));
        Json damage=Json::array();for(const auto& item:detailed.graph.removedDamage){
            Json row=Json::object(),lo=Json::array(),hi=Json::array();
            row.set("zone",Json::number(int64_t(item.zone)));
            row.set("kind",string(buildingDamageKindName(req.functionalRecipe.damageZones[item.zone].kind)));
            for(float n:{item.solid.x0,item.solid.y0,item.solid.z0})lo.push(Json::number(double(n),3));
            for(float n:{item.solid.x1,item.solid.y1,item.solid.z1})hi.push(Json::number(double(n),3));
            row.set("minimum",std::move(lo));row.set("maximum",std::move(hi));damage.push(std::move(row));
        }
        out.set("removedDamage",std::move(damage));
        Json interactionSockets=Json::array();for(const auto& item:detailed.graph.furnitureSockets){
            Json row=Json::object();row.set("id",string(item.id));row.set("furnitureId",string(item.furnitureId));
            row.set("roomId",string(item.roomId));row.set("floor",Json::number(int64_t(item.floor)));
            row.set("action",string(buildingFurnitureActionName(item.action)));
            row.set("x",Json::number(double(item.x),3));row.set("y",Json::number(double(item.y),3));row.set("z",Json::number(double(item.z),3));
            interactionSockets.push(std::move(row));
        }
        out.set("furnitureSockets",std::move(interactionSockets));
        Json lights=Json::array(),decor=Json::array();
        for(const auto& item:detailed.graph.interiorLights){
            Json row=Json::object();row.set("id",string(item.id));row.set("roomId",string(item.roomId));row.set("floor",Json::number(int64_t(item.floor)));
            row.set("x",Json::number(double(item.x),3));row.set("z",Json::number(double(item.z),3));
            row.set("y",Json::number(double(item.y),3));
            row.set("intensity",Json::number(double(item.intensity),3));row.set("range",Json::number(double(item.range),3));lights.push(std::move(row));
        }
        for(const auto& item:detailed.graph.interiorDecor){
            Json row=Json::object();row.set("id",string(item.id));row.set("roomId",string(item.roomId));row.set("floor",Json::number(int64_t(item.floor)));
            row.set("x",Json::number(double((item.x0+item.x1)*.5f),3));row.set("z",Json::number(double((item.z0+item.z1)*.5f),3));decor.push(std::move(row));
        }
        out.set("interiorLights",std::move(lights));out.set("interiorDecor",std::move(decor));
        out.set("sockets",std::move(sockets));
        out.set("solids",Json::number(int64_t(detailed.graph.solids.size())));
        out.set("connections",Json::number(int64_t(detailed.graph.connections.size())));
        // Counts of authored geometry and generated preview AABBs only.
        // Dynamic runtime owners can omit panels/platforms from static boxes.
        Json geometry=Json::object(),parts=Json::object();
        const std::pair<BuildingGraphPart,const char*> categories[]={
            {BuildingGraphPart::Floor,"floor"},{BuildingGraphPart::Wall,"wall"},
            {BuildingGraphPart::Trim,"trim"},{BuildingGraphPart::DoorLeaf,"door-leaf"},
            {BuildingGraphPart::Roof,"roof"},{BuildingGraphPart::RoofPanel,"roof-panel"},
            {BuildingGraphPart::WindowPane,"window-pane"},{BuildingGraphPart::Partition,"partition"},
            {BuildingGraphPart::StairTread,"stair-tread"},{BuildingGraphPart::StairLanding,"stair-landing"},
            {BuildingGraphPart::ElevatorPlatform,"elevator-platform"},{BuildingGraphPart::ElevatorGuide,"elevator-guide"}
        };
        size_t movable=0;
        for(const auto& [kind,name]:categories){
            const auto count=std::count_if(detailed.graph.solids.begin(),detailed.graph.solids.end(),[&](const auto& solid){return solid.part==kind;});
            parts.set(name,Json::number(int64_t(count)));
            if(kind==BuildingGraphPart::DoorLeaf||kind==BuildingGraphPart::RoofPanel||kind==BuildingGraphPart::ElevatorPlatform)
                movable+=size_t(count);
        }
        geometry.set("version",Json::number(int64_t(1)));
        geometry.set("parts",std::move(parts));
        geometry.set("previewBoxes",Json::number(int64_t(detailed.building.boxes.size())));
        geometry.set("movableParts",Json::number(int64_t(movable)));
        geometry.set("staticParts",Json::number(int64_t(detailed.graph.solids.size()-movable)));
        out.set("geometry",std::move(geometry));
        out.set("topology",studioBuildingTopology(detailed.graph));
        if(params.has("routeQuery"))out.set("route",studioBuildingRoute(detailed.graph,params["routeQuery"]));
    }
    if(!req.composeFeatures&&params.has("routeQuery"))throw std::runtime_error("Route requires functional building");
    return out;
}
// Writes a new GLB (never overwrites another asset) inside project/content,
// then lets the existing sidecar/.meta + SQLite catalog assign its GUID.
inline Json studioBuildingGenerate(const std::filesystem::path& engine,
                                   const std::filesystem::path& project,const Json& params) {
    namespace fs=std::filesystem;
    using namespace buildingStudioDetail;
    if(project.empty())throw std::runtime_error("Open an AIVERSE project before generating buildings");
    const auto req=request(params);
    auto model=produce(engine,req);
    applyProjectMaterials(project,req,model);
    Json materialDependencies=Json::array();
    if(!req.materialBindings.empty()){
        const Json library=Json::parseFile((project/"materials.json").string())["materials"];
        std::set<std::string> uniqueNames;
        for(const auto& [slot,name]:req.materialBindings){
            (void)slot;
            if(!uniqueNames.insert(name).second)continue;
            if(!library[name].isObject())
                throw std::runtime_error("Shared material disappeared during generation: "+name);
            Json dependency=Json::object();
            dependency.set("name",Json::string(name));
            dependency.set("fingerprint",Json::string(
                studioBuildingMaterialFingerprint(library[name])));
            materialDependencies.push(std::move(dependency));
        }
    }
    const fs::path root=studioContentRoot(project);
    const fs::path folder=root/"GeneratedBuildings";
    std::error_code ec;
    const auto status=fs::symlink_status(folder,ec);
    if(ec && ec!=std::errc::no_such_file_or_directory)
        throw std::runtime_error("Cannot inspect generated building directory");
    if(fs::is_symlink(status)|| (fs::exists(status)&&!fs::is_directory(status)))
        throw std::runtime_error("GeneratedBuildings must be a real directory");
    if(!fs::exists(status)){
        ec.clear();fs::create_directory(folder,ec);
        if(ec)throw std::runtime_error("Cannot create GeneratedBuildings directory");
    }
    const std::string stem=req.style+"-"+(req.composeFeatures?std::string("custom"):req.kind)+"-"+std::to_string(req.seed);
    fs::path file;
    for(int index=0;index<=99;++index){
        const std::string suffix=index?"-"+std::to_string(index):"";
        auto candidate=folder/(stem+suffix+".glb");
        if(!fs::exists(candidate,ec)&&!fs::exists(fs::path(candidate.string()+".recipe.json"),ec)){
            file=candidate;break;
        }
        if(ec)throw std::runtime_error("Cannot inspect existing building assets");
    }
    if(file.empty())throw std::runtime_error("Too many generated assets with this seed");
    const auto temp=fs::path(file.string()+".aiverse-tmp");
    const auto recipeFile=fs::path(file.string()+".recipe.json");
    const auto recipeTemp=fs::path(recipeFile.string()+".aiverse-tmp");
    if(fs::exists(temp)||fs::exists(recipeTemp))
        throw std::runtime_error("A building export is already in progress");
    try {
        aiverse::lib::systems::buildingExport::Glb glb;
        // Record the actual content hashes of embedded textures. Consumers
        // can compare these fingerprints after Assets reimport/reindex to
        // identify generated buildings that require material regeneration.
        std::map<std::string,Json> textureDependencies;
        StudioAssetCatalog textureCatalog(project);
        textureCatalog.rebuild();
        glb.textureReader=[&](const std::string& guid,
                              std::vector<uint8_t>& bytes,std::string& issue){
            const auto entry=textureCatalog.byGuid(guid);
            if(!entry||entry->importer!="texture"||entry->directory){
                issue="GLB texture GUID missing from project Assets";return false;
            }
            const fs::path rel(entry->path);
            if(rel.empty()||rel.is_absolute())return false;
            fs::path file=root;
            for(const auto& part:rel){
                if(part=="."||part==".."||part.empty())return false;
                file/=part;
                const auto state=fs::symlink_status(file);
                if(fs::is_symlink(state))return false;
            }
            if(!fs::is_regular_file(file))return false;
            if(fs::file_size(file)>16u*1024u*1024u){
                issue="Building texture exceeds 16 MiB limit";return false;
            }
            std::ifstream in(file,std::ios::binary);
            if(!in)return false;
            bytes.assign(std::istreambuf_iterator<char>(in),
                         std::istreambuf_iterator<char>());
            if(!(in.good()||in.eof()))return false;
            uint64_t digest=14695981039346656037ULL;
            for(uint8_t byte:bytes){
                digest^=byte;
                digest*=1099511628211ULL;
            }
            Json dependency=Json::object();
            dependency.set("guid",string(guid));
            dependency.set("importer",string(entry->importer));
            dependency.set("sourceBytes",Json::number(int64_t(bytes.size())));
            dependency.set("contentFingerprint",string(std::to_string(digest)));
            dependency.set("settings",entry->settings);
            // glTF 2.0 core images are PNG/JPEG. Reuse the engine's
            // actual CPU texture decoder for supported TGA/DDS/BLP and
            // CPU-decodable KTX2; pack valid RGBA8 PNG output. Do NOT
            // relabel unsupported compressed/ASTC or HDR bytes as PNG.
            const bool png=bytes.size()>=8&&bytes[0]==137&&
                bytes[1]==80&&bytes[2]==78&&bytes[3]==71;
            const bool jpg=bytes.size()>=4&&bytes[0]==255&&
                bytes[1]==216&&bytes[bytes.size()-2]==255&&
                bytes[bytes.size()-1]==217;
            if(!png&&!jpg){
                render::Image decoded;
                const std::string source(
                    reinterpret_cast<const char*>(bytes.data()),bytes.size());
                if(!render::decodeImage(source,decoded)||decoded.rgba.empty()){
                    issue="Texture importer cannot CPU-decode this format for GLB";
                    return false;
                }
                try{
                    bytes=building::encodeBuildingPngRgba(
                        decoded.rgba,decoded.width,decoded.height);
                }catch(const std::exception& e){
                    issue=e.what();return false;
                }
                dependency.set("embeddedFormat",string("image/png"));
            }else dependency.set("embeddedFormat",string(png?"image/png":"image/jpeg"));
            textureDependencies.emplace(guid,std::move(dependency));
            return true;
        };
        if(req.uniqueAtlas){
            const auto atlas=buildUniqueBuildingAtlas(model.mesh);
            glb.addAtlas(atlas,req.composeFeatures?"building-recipe":req.kind,&model);
        }else if(req.generateVisualLods)glb.addSemanticLods(model,req.composeFeatures?"building-recipe":req.kind);
        else glb.add(model.mesh,req.composeFeatures?"building-recipe":req.kind,&model);
        glb.addLights(model.lights);
        glb.write(temp.string());
        if(!fs::is_regular_file(temp)||fs::file_size(temp)<32)
            throw std::runtime_error("Building GLB export produced an invalid file");
        // Persist a canonical generation recipe alongside the visual Asset.
        // Never copy arbitrary browser payload keys into project files.
        Json saved=Json::object();
        saved.set("schema",Json::number(int64_t(1)));
        saved.set("style",string(req.style));
        saved.set("mode",string(req.composeFeatures?"features":"preset"));
        saved.set("function",string(req.composeFeatures?"":req.kind));
        saved.set("seed",Json::number(int64_t(req.seed)));
        if(req.detailMode==BuildingDetailMode::Strata)saved.set("detailMode",string("strata"));
        if(req.targetTriangles)saved.set("targetTriangles",Json::number(int64_t(req.targetTriangles)));
        if(req.footingDepth>0.f)saved.set("footingDepth",Json::number(double(req.footingDepth),3));
        if(req.windowLighting==WindowLightingMode::EveningZones)saved.set("windowLighting",string("evening"));
        else if(req.windowLighting==WindowLightingMode::AllLit)saved.set("windowLighting",string("all"));
        const std::string savedSign=req.composeFeatures?req.functionalRecipe.facadeSign:req.facadeSign;
        if(!savedSign.empty())saved.set("facadeSign",string(savedSign));
        if(req.textureResolution)saved.set("textureResolution",Json::number(int64_t(req.textureResolution)));
        if(req.uniqueAtlas)saved.set("uniqueAtlas",Json::fromBool(true));
        if(req.generateVisualLods)saved.set("generateVisualLods",Json::fromBool(true));
        if(!req.materialBindings.empty()){
            Json bindings=Json::object();
            for(const auto& [slot,name]:req.materialBindings)
                bindings.set(slot,string(name));
            saved.set("materialBindings",std::move(bindings));
        }
        saved.set("width",Json::number(double(req.dimensions.width),3));
        saved.set("height",Json::number(double(req.dimensions.height),3));
        saved.set("depth",Json::number(double(req.dimensions.depth),3));
        if(materialDependencies.size()>0)
            saved.set("materialDependencies",std::move(materialDependencies));
        if(!textureDependencies.empty()){
            Json dependencies=Json::array();
            for(auto& [guid,dependency]:textureDependencies){
                (void)guid;
                dependencies.push(std::move(dependency));
            }
            saved.set("textureDependencies",std::move(dependencies));
        }
        if(req.composeFeatures){
            // Actual function graph sockets, not browser estimated
            // coordinates. Each closedBounds array is the authoritative
            // LOCAL generated aperture shape at origin (yaw=0). Runtime
            // scene owners transform it and allocate unique collision IDs.
            const auto style=load(engine,req.style);
            const auto geometry=generateFunctionalBuilding(
                style,req.functionalRecipe);
            if(!geometry)throw std::runtime_error(geometry.error);
            Json sockets=Json::array();
            const float W=req.functionalRecipe.width;
            const float H=req.functionalRecipe.height;
            const float D=req.functionalRecipe.depth;
            for(const auto& aperture:geometry.graph.sockets){
                if(aperture.kind==BuildingFeatureKind::Window ||
                   aperture.kind==BuildingFeatureKind::Stairs ||
                   aperture.kind==BuildingFeatureKind::Elevator ||
                   aperture.kind==BuildingFeatureKind::FireEscape ||
                   aperture.kind==BuildingFeatureKind::Ladder)continue;
                float x0=0.f,y0=0.f,z0=0.f,x1=0.f,y1=0.f,z1=0.f;
                if(aperture.kind==BuildingFeatureKind::SlidingRoof){
                    x0=aperture.x-aperture.width*.5f;
                    x1=aperture.x+aperture.width*.5f;
                    z0=aperture.z-aperture.depth*.5f;
                    z1=aperture.z+aperture.depth*.5f;
                    y0=H-.28f;y1=H;
                }else{
                    y0=aperture.openingBottom;y1=y0+aperture.height;
                    const float plane=buildingSocketWallPlane(aperture,W,D);
                    switch(aperture.side){
                        case BuildingFeatureSide::Front:
                            x0=aperture.x-aperture.width*.5f;
                            x1=aperture.x+aperture.width*.5f;
                            z0=plane;z1=plane+.36f;break;
                        case BuildingFeatureSide::Back:
                            x0=aperture.x-aperture.width*.5f;
                            x1=aperture.x+aperture.width*.5f;
                            z0=plane-.36f;z1=plane;break;
                        case BuildingFeatureSide::Left:
                            x0=plane;x1=plane+.36f;
                            z0=aperture.z-aperture.width*.5f;
                            z1=aperture.z+aperture.width*.5f;break;
                        case BuildingFeatureSide::Right:
                            x0=plane-.36f;x1=plane;
                            z0=aperture.z-aperture.width*.5f;
                            z1=aperture.z+aperture.width*.5f;break;
                    }
                }
                Json socket=Json::object(),minimum=Json::array(),
                    maximum=Json::array();
                for(float v:{x0,y0,z0})
                    minimum.push(Json::number(double(v),4));
                for(float v:{x1,y1,z1})
                    maximum.push(Json::number(double(v),4));
                socket.set("id",string(aperture.id));
                socket.set("kind",string(buildingFeatureName(aperture.kind)));
                socket.set("featureIndex",Json::number(int64_t(aperture.featureIndex)));
                socket.set("initialOpen",Json::number(double(aperture.open),4));
                socket.set("closedBoundsMin",std::move(minimum));
                socket.set("closedBoundsMax",std::move(maximum));
                sockets.push(std::move(socket));
            }
            saved.set("physicalSockets",std::move(sockets));
        }
        if(req.composeFeatures){
            saved.set("roofProfile",string(functionalRoofProfileName(req.functionalRecipe.roofProfile)));
            saved.set("roofRise",Json::number(double(req.functionalRecipe.roofRise),3));
            saved.set("floors",Json::number(int64_t(req.functionalRecipe.floors)));
            saved.set("roomsX",Json::number(int64_t(req.functionalRecipe.roomsX)));
            saved.set("roomsZ",Json::number(int64_t(req.functionalRecipe.roomsZ)));
            if(!req.functionalRecipe.damageZones.empty()){
                Json zones=Json::array();for(const auto& zone:req.functionalRecipe.damageZones){
                    Json row=Json::object(),lo=Json::array(),hi=Json::array();
                    row.set("kind",string(buildingDamageKindName(zone.kind)));
                    for(float v:zone.minimum)lo.push(Json::number(double(v),3));
                    for(float v:zone.maximum)hi.push(Json::number(double(v),3));
                    row.set("minimum",std::move(lo));row.set("maximum",std::move(hi));zones.push(std::move(row));
                }
                saved.set("damageZones",std::move(zones));
            }
            if(req.functionalRecipe.interiorProfile!=BuildingInteriorProfile::None){
                saved.set("interiorProfile",string(buildingInteriorProfileName(req.functionalRecipe.interiorProfile)));
                saved.set("furnitureDensity",Json::number(int64_t(req.functionalRecipe.furnitureDensity)));
                saved.set("interiorLighting",Json::fromBool(req.functionalRecipe.interiorLighting));saved.set("interiorDecor",Json::fromBool(req.functionalRecipe.interiorDecor));
                Json uses=Json::array();for(const auto& edit:req.functionalRecipe.roomUses){
                    Json row=Json::object();row.set("floor",Json::number(int64_t(edit.floor)));
                    row.set("x",Json::number(int64_t(edit.x)));row.set("z",Json::number(int64_t(edit.z)));
                    if(edit.overrideUse)row.set("use",string(buildingRoomUseName(edit.use)));
                    if(edit.furnitureDensity>=0)row.set("furnitureDensity",Json::number(int64_t(edit.furnitureDensity)));
                    if(edit.lighting>=0)row.set("lighting",Json::fromBool(edit.lighting!=0));
                    if(edit.decor>=0)row.set("decor",Json::fromBool(edit.decor!=0));
                    uses.push(std::move(row));
                }
                saved.set("roomUses",std::move(uses));
            }
            if(req.functionalRecipe.walkableSetbacks)saved.set("walkableSetbacks",Json::fromBool(true));
            if(std::any_of(req.functionalRecipe.cornerChamfers.begin(),req.functionalRecipe.cornerChamfers.end(),[](float c){return c>0.f;})){
                Json cuts=Json::array();for(float c:req.functionalRecipe.cornerChamfers)cuts.push(Json::number(double(c),3));
                saved.set("cornerChamfers",std::move(cuts));
            }
            if(!req.functionalRecipe.floorFootprints.empty()){
                Json masks=Json::array();for(const auto& mask:req.functionalRecipe.floorFootprints){
                    Json rows=Json::array();for(const auto& row:mask)rows.push(string(row));masks.push(std::move(rows));}
                saved.set("floorFootprints",std::move(masks));
            }
            if(!req.functionalRecipe.footprint.empty()){
                Json footprint=Json::array();for(const auto& row:req.functionalRecipe.footprint)footprint.push(string(row));
                saved.set("footprint",std::move(footprint));
            }
        }
        if(req.composeFeatures){
            if(req.functionalRecipe.pgsExterior)saved.set("pgsExterior",Json::fromBool(true));
            saved.set("roofParapet",Json::fromBool(req.functionalRecipe.roofParapet));
            Json features=Json::array();
            for(const auto& feature:req.functionalRecipe.features){
                Json spec=Json::object();
                spec.set("kind",string(buildingFeatureName(feature.kind)));
                spec.set("side",string(buildingFeatureSideName(feature.side)));
                if(feature.wallLine>=0)spec.set("wallLine",Json::number(int64_t(feature.wallLine)));
                if(feature.balconyDepth>0.f){
                    spec.set("balconyDepth",Json::number(double(feature.balconyDepth),3));
                    spec.set("balconySupport",string(feature.balconySupport==BuildingBalconySupport::Columns?"columns":"cantilever"));
                }
                if(feature.kind==BuildingFeatureKind::Stairs){
                    spec.set("stairKind",string(buildingStairKindName(feature.stairKind)));
                    spec.set("stairMaterial",string(buildingStairMaterialName(feature.stairMaterial)));
                    if(feature.landingDepth>0.f)spec.set("landingDepth",Json::number(double(feature.landingDepth),3));
                }else if(feature.kind==BuildingFeatureKind::Elevator){
                    spec.set("shaftKind",string(buildingElevatorShaftName(feature.shaftKind)));
                }else if(feature.kind==BuildingFeatureKind::FireEscape){
                    spec.set("stairMaterial",string(buildingStairMaterialName(feature.stairMaterial)));
                    spec.set("roofAccess",Json::fromBool(feature.roofAccess));
                }else if(feature.kind==BuildingFeatureKind::Ladder){
                    spec.set("stairMaterial",string(buildingStairMaterialName(feature.stairMaterial)));
                    spec.set("safetyCage",Json::fromBool(feature.safetyCage));
                    spec.set("roofAccess",Json::fromBool(feature.roofAccess));
                }
                spec.set("count",Json::number(int64_t(feature.count)));
                spec.set("width",Json::number(double(feature.width),3));
                spec.set("height",Json::number(double(feature.height),3));
                spec.set("depth",Json::number(double(feature.depth),3));
                spec.set("open",Json::number(double(feature.open),3));
                spec.set("position",Json::number(double(feature.position),3));
                spec.set("positionZ",Json::number(double(feature.positionZ),3));
                spec.set("spacing",Json::number(double(feature.spacing),3));
                spec.set("floor",Json::number(int64_t(feature.floor)));
                spec.set("sill",Json::number(double(feature.sill),3));
                if(feature.operable)spec.set("operable",Json::fromBool(true));
                features.push(std::move(spec));
            }
            saved.set("features",std::move(features));
        }
        {
            std::ofstream stream(recipeTemp,std::ios::binary|std::ios::trunc);
            if(!stream||!(stream<<saved.dump(2)<<"\n"))
                throw std::runtime_error("Cannot persist generated building recipe");
        }
        fs::rename(temp,file);
        fs::rename(recipeTemp,recipeFile);
        StudioAssetCatalog catalog(project);
        catalog.rebuild();
        const std::string relative=file.lexically_relative(root).generic_string();
        const auto entry=catalog.byPath(relative);
        if(!entry || entry->guid.empty())
            throw std::runtime_error("Building GLB was created but asset GUID registration failed");
        Json result=Json::object();
        result.set("path",string(relative));
        result.set("recipePath",string(recipeFile.lexically_relative(root).generic_string()));
        result.set("guid",string(entry->guid));
        result.set("bytes",Json::number(entry->bytes));
        result.set("triangles",Json::number(int64_t(model.mesh.triangles())));
        return result;
    }catch(...){
        ec.clear();fs::remove(temp,ec);
        ec.clear();fs::remove(recipeTemp,ec);
        throw;
    }
}

namespace bridgeStudioDetail {
namespace fs = std::filesystem;
using namespace aiverse::lib::systems;
using buildingStudioDetail::load;
using buildingStudioDetail::safeId;
using buildingStudioDetail::string;

struct BridgeRequest {
    std::string style="modern";
    BridgeSpec spec{};
    bool generateVisualLods=false;
    int textureResolution=0;
};

inline BridgeRequest parseRequest(const Json& params) {
    if(!params.isObject())throw std::runtime_error("Bridge request must be an object");
    BridgeRequest req;
    req.style=params.has("style")?params.getStr("style"):std::string("modern");
    if(!safeId(req.style))throw std::runtime_error("Invalid architectural style for bridge");
    req.spec=readBridgeSpec(params,"studio-bridge");
    if(params.has("seed")){
        const auto& s=params["seed"];const double n=s.toDouble(-1);
        if(!s.isNumber()||!std::isfinite(n)||n<0||n>2147483647.0||std::floor(n)!=n)
            throw std::runtime_error("Bridge seed must be an integer from 0 to 2147483647");
        req.spec.seed=uint64_t(n);
    }
    if(params.has("detailMode")){
        if(!params["detailMode"].isString())throw std::runtime_error("detailMode must be 'standard' or 'strata'");
        const auto m=params.getStr("detailMode");
        if(m=="standard")req.spec.detail=BuildingDetailMode::Standard;
        else if(m=="strata")req.spec.detail=BuildingDetailMode::Strata;
        else throw std::runtime_error("detailMode must be 'standard' or 'strata'");
    }
    if(params.has("textureResolution")){
        const auto& v=params["textureResolution"];const double n=v.toDouble(-1);
        if(!v.isNumber()||(n!=128&&n!=256&&n!=512))
            throw std::runtime_error("Texture resolution must be 128, 256 or 512");
        req.textureResolution=int(n);
    }
    if(params.has("generateVisualLods")){
        if(params["generateVisualLods"].type()!=Json::Type::Bool)
            throw std::runtime_error("generateVisualLods must be boolean");
        req.generateVisualLods=params.getBool("generateVisualLods");
    }
    if(req.generateVisualLods&&req.spec.detail==BuildingDetailMode::Strata)
        throw std::runtime_error("STRATA mode requires a single high-poly LOD0 mesh (disable generateVisualLods)");
    return req;
}

inline GeneratedBridge produce(const fs::path& engine,const BridgeRequest& req) {
    const auto style=load(engine,req.style);
    auto built=generateBridge(style,req.spec);
    if(!built)throw std::runtime_error("Bridge generation failed: "+built.error);
    if(req.generateVisualLods)generateBridgeVisualLods(style,req.spec,built);
    if(req.textureResolution){
        for(auto& material:built.structure.mesh.materials)material.surfaceResolution=req.textureResolution;
        for(auto& lod:built.structure.visualLods)lod.mesh.materials=built.structure.mesh.materials;
    }
    uint64_t generatedBytes=0;
    for(const auto& material:built.structure.mesh.materials)if(!material.surfacePattern.empty())
        generatedBytes+=uint64_t(material.surfaceResolution)*material.surfaceResolution*4u*kBuildingSurfaceChannels.size();
    if(generatedBytes>128u*1024u*1024u)
        throw std::runtime_error("Generated bridge exceeds 128 MiB procedural texture budget");
    const size_t maxTris=(req.spec.detail==BuildingDetailMode::Strata)
        ?std::clamp<size_t>(req.spec.targetTriangles?size_t(req.spec.targetTriangles)*2u:1000000u,250000u,2500000u)
        :250000u;
    if(built.structure.mesh.triangles()>maxTris)
        throw std::runtime_error("Generated bridge exceeds the configured triangle asset budget");
    return built;
}
} // namespace bridgeStudioDetail

inline std::unique_ptr<render::Model> studioBridgePreviewCpuModel(
    const std::filesystem::path& engine,const std::filesystem::path& project,const Json& params) {
    using namespace bridgeStudioDetail;
    if(project.empty())throw std::runtime_error("Open a project before previewing bridges");
    const auto req=parseRequest(params);
    auto built=produce(engine,req);
    building::BuildingImageByGuid resolver=[](const std::string&,render::Image&,std::string& issue){
        issue="Bridge preview uses style procedural surfaces";return false;
    };
    std::string error;
    auto model=building::runtimeTexturedBuildingModel(
        built.structure,resolver,"studio/generated-bridge-preview",&error);
    if(!model)throw std::runtime_error(error.empty()?"Bridge preview CPU Model failed":error);
    return model;
}

inline Json studioBridgeGenerate(const std::filesystem::path& engine,
                                 const std::filesystem::path& project,const Json& params) {
    namespace fs=std::filesystem;
    using namespace bridgeStudioDetail;
    if(project.empty())throw std::runtime_error("Open an AIVERSE project before generating bridges");
    const auto req=parseRequest(params);
    auto built=produce(engine,req);
    const fs::path root=studioContentRoot(project);
    const fs::path folder=root/"GeneratedBuildings";
    std::error_code ec;
    const auto status=fs::symlink_status(folder,ec);
    if(ec&&ec!=std::errc::no_such_file_or_directory)
        throw std::runtime_error("Cannot inspect generated building directory");
    if(fs::is_symlink(status)||(fs::exists(status)&&!fs::is_directory(status)))
        throw std::runtime_error("GeneratedBuildings must be a real directory");
    if(!fs::exists(status)){
        ec.clear();fs::create_directory(folder,ec);
        if(ec)throw std::runtime_error("Cannot create GeneratedBuildings directory");
    }
    const std::string stem=std::string("bridge-")+bridgeSchemeName(req.spec.scheme)+"-"+
        bridgeMaterialName(req.spec.material)+"-"+std::to_string(req.spec.seed);
    fs::path file;
    for(int index=0;index<=99;++index){
        const std::string suffix=index?"-"+std::to_string(index):"";
        auto candidate=folder/(stem+suffix+".glb");
        if(!fs::exists(candidate,ec)){file=candidate;break;}
        if(ec)throw std::runtime_error("Cannot inspect existing generated assets");
    }
    if(file.empty())throw std::runtime_error("Too many generated bridge assets with this seed");
    const auto temp=fs::path(file.string()+".aiverse-tmp");
    if(fs::exists(temp))throw std::runtime_error("A bridge export is already in progress");
    try{
        aiverse::lib::systems::buildingExport::Glb glb;
        const std::string nodeName=std::string("bridge-")+bridgeSchemeName(req.spec.scheme);
        if(req.generateVisualLods&&!built.structure.visualLods.empty())
            glb.addSemanticLods(built.structure,nodeName);
        else glb.add(built.structure.mesh,nodeName,&built.structure);
        glb.addLights(built.structure.lights);
        glb.write(temp.string());
        if(!fs::is_regular_file(temp)||fs::file_size(temp)<32)
            throw std::runtime_error("Bridge GLB export produced an invalid file");
        fs::rename(temp,file);
        StudioAssetCatalog catalog(project);
        catalog.rebuild();
        const std::string relative=file.lexically_relative(root).generic_string();
        const auto entry=catalog.byPath(relative);
        if(!entry||entry->guid.empty())
            throw std::runtime_error("Bridge GLB was created but asset GUID registration failed");
        Json result=Json::object();
        result.set("path",string(relative));
        result.set("guid",string(entry->guid));
        result.set("bytes",Json::number(entry->bytes));
        result.set("triangles",Json::number(int64_t(built.structure.mesh.triangles())));
        result.set("scheme",string(bridgeSchemeName(req.spec.scheme)));
        result.set("material",string(bridgeMaterialName(req.spec.material)));
        result.set("mainSpan",Json::number(double(built.mainSpan),2));
        result.set("girderDepth",Json::number(double(built.girderDepth),2));
        result.set("deckTopY",Json::number(double(built.deckTopY),2));
        result.set("clearNavigationHeight",Json::number(double(built.clearNavigationHeight),2));
        result.set("trafficPassable",Json::fromBool(built.trafficPassable));
        result.set("piers",Json::number(int64_t(built.piers.size())));
        result.set("pontoons",Json::number(int64_t(built.pontoons.size())));
        result.set("visualLods",Json::number(int64_t(built.structure.visualLods.size())));
        return result;
    }catch(...){
        ec.clear();fs::remove(temp,ec);
        throw;
    }
}
} // namespace aiverse::studio
