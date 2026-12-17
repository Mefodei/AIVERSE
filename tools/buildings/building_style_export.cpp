// aiverse_building_export: dress building-gen buildings in a building style and write them as one .glb
// (look at them in aiverse_modelview, hand them to an artist, or check a new style file).
//
//   aiverse_building_export --style engine/assets/building-styles/scifi.json --out house.glb
//                           [--building def.json] [--seed 7] [--yaw 0..3]
//   aiverse_building_export --style ... --out street.glb --street 8 [--seed 3] [--ground]
//   aiverse_building_export --style ... --out barracks.glb --structure barracks [--seed 7] [--ground]
//   --structure KIND: one whole structure of that kind from the style's `structures` block.
//   --street N: N buildings of seeded sizes (1..5 floors) along both sides of a street, each with its own seed.
#include "engine/buildings/BuildingGlbWriter.h"
#include <engine/toolkit/BuildingFeatureGenerator.h>
#include <engine/toolkit/BridgeGenerator.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
using namespace aiverse;using namespace aiverse::lib::systems;
namespace {
std::string readFile(const std::string& p){std::ifstream f(p,std::ios::binary);if(!f)throw std::runtime_error("cannot read "+p);std::stringstream s;s<<f.rdbuf();return s.str();}
using buildingExport::Glb;
StyledMesh ground(float x0,float z0,float x1,float z1){
    BuildingStyle s;
    StyleMaterial street{};street.id="street";street.color={0.05f,0.055f,0.06f};street.metallic=0.2f;street.roughness=0.75f;
    StyleMaterial line{};line.id="line";line.color={0.1f,0.2f,0.25f};line.metallic=0;line.roughness=0.4f;line.emissive={0.1f,0.7f,0.9f};line.emissiveStrength=2;
    s.materials={street,line};
    buildingStyleDetail::Mesher m(2);m.box(0,x0,-0.2f,z0,x1,0,z1);
    for(float x=x0+2;x+3<x1;x+=6)m.box(1,x,0,-0.08f,x+3,0.01f,0.08f);
    StyledMesh out;out.materials=s.materials;out.vertices=m.v;for(int i=0;i<2;++i)out.parts.push_back({i,m.perMaterial[size_t(i)]});
    out.boundsMin[0]=x0;out.boundsMin[1]=-0.2f;out.boundsMin[2]=z0;out.boundsMax[0]=x1;out.boundsMax[1]=0.01f;out.boundsMax[2]=z1;return out;
}
}
int main(int argc,char** argv){
    try{
        std::string style,out,def,structure,recipePath,detailArg="standard",bridgeScheme,bridgeMat="steel",winLightArg="day",signText;
        uint64_t seed=1;uint32_t yaw=0,street=0,targetTris=0,bridgeSpans=0;
        float footingDepth=0.f,waterLevel=2.2f,bridgeOpen=0.f;
        bool withGround=false,sizeProvided=false,seedProvided=false,footingProvided=false;StructureSize size{};
        auto parseRangeInt=[](const std::string& flag,const std::string& val,int64_t lo,int64_t hi)->uint32_t{
            const long long v=std::stoll(val);
            if(v<lo||v>hi)throw std::runtime_error(flag+": expected integer in "+std::to_string(lo)+".."+std::to_string(hi));
            return uint32_t(v);
        };
        for(int i=1;i<argc;++i){std::string a=argv[i];auto next=[&]{if(i+1>=argc)throw std::runtime_error(a+": value expected");return std::string(argv[++i]);};
            if(a=="--style")style=next();else if(a=="--out")out=next();else if(a=="--building")def=next();else if(a=="--seed"){seed=std::stoull(next());seedProvided=true;}
            else if(a=="--yaw")yaw=parseRangeInt(a,next(),0,3);else if(a=="--street")street=parseRangeInt(a,next(),0,1000);else if(a=="--ground")withGround=true;else if(a=="--structure")structure=next();else if(a=="--recipe")recipePath=next();
            else if(a=="--bridge")bridgeScheme=next();
            else if(a=="--bridge-material")bridgeMat=next();
            else if(a=="--bridge-spans")bridgeSpans=parseRangeInt(a,next(),0,12);
            else if(a=="--bridge-open")bridgeOpen=std::stof(next());
            else if(a=="--water-level")waterLevel=std::stof(next());
            else if(a=="--detail")detailArg=next();
            else if(a=="--target-tris")targetTris=parseRangeInt(a,next(),0,2000000);
            else if(a=="--footing"){footingDepth=std::stof(next());footingProvided=true;if(!std::isfinite(footingDepth)||footingDepth<0.f||footingDepth>10.f)throw std::runtime_error("--footing: expected finite depth in 0..10");}
            else if(a=="--window-lighting")winLightArg=next();
            else if(a=="--sign")signText=next();
            else if(a=="--size"){if(sizeProvided)throw std::runtime_error("--size specified twice");sizeProvided=true;size.width=std::stof(next());size.height=std::stof(next());size.depth=std::stof(next());}
            else throw std::runtime_error("unknown argument "+a);}
        if(style.empty()||out.empty())throw std::runtime_error("usage: aiverse_building_export --style <style.json> --out <file.glb> [--structure KIND | --recipe path.json | --bridge SCHEME --bridge-material steel|rc-prestressed|rc-precast|stone|timber --bridge-spans N --bridge-open 0..1 --water-level Y] [--size L H W] [--detail standard|lod|strata|lod1|lod2|lod3|lod-pack] [--target-tris N] [--footing M] [--window-lighting day|evening|all] [--sign TEXT]");
        WindowLightingMode winLight=WindowLightingMode::Day;
        if(winLightArg=="evening"||winLightArg=="evening-zones")winLight=WindowLightingMode::EveningZones;
        else if(winLightArg=="all"||winLightArg=="all-lit")winLight=WindowLightingMode::AllLit;
        else if(winLightArg!="day")throw std::runtime_error("--window-lighting: expected day, evening or all");
        auto parseDetail=[](const std::string& d)->BuildingDetailMode{
            if(d=="standard"||d=="lod0")return BuildingDetailMode::Standard;
            if(d=="strata")return BuildingDetailMode::Strata;
            if(d=="lod1")return BuildingDetailMode::Lod1;
            if(d=="lod2")return BuildingDetailMode::Lod2;
            if(d=="lod3")return BuildingDetailMode::Lod3;
            throw std::runtime_error("--detail: expected standard, lod, strata, lod1, lod2, lod3 or lod-pack");
        };
        auto st=readBuildingStyle(Json::parse(readFile(style)),style);
        Glb glb;size_t tris=0;
        if(!bridgeScheme.empty()){
            BridgeSpec bs;
            bs.scheme=parseBridgeScheme(bridgeScheme);
            bs.material=parseBridgeMaterial(bridgeMat);
            if(sizeProvided){bs.length=size.width;bs.deckHeight=size.height;bs.width=size.depth;}
            bs.spans=bridgeSpans;bs.openFraction=bridgeOpen;bs.waterLevel=waterLevel;
            bs.footingDepth=footingProvided?footingDepth:1.8f;
            bs.seed=seed;bs.targetTriangles=targetTris;
            bs.detail=(detailArg=="lod"||detailArg=="lod-pack")?BuildingDetailMode::Standard:parseDetail(detailArg);
            auto br=generateBridge(st,bs,{},yaw);
            if(!br)throw std::runtime_error(br.error);
            if(detailArg=="lod"||detailArg=="lod-pack"){
                generateBridgeVisualLods(st,bs,br,{},yaw);
                glb.addSemanticLods(br.structure,"bridge-"+bridgeScheme);
                std::printf("  bridge '%s' (%s) embedded LOD0=%zu",bridgeScheme.c_str(),bridgeMat.c_str(),br.structure.mesh.triangles());
                for(const auto& lv:br.structure.visualLods)std::printf(" LOD%u=%zu",lv.detailLevel,lv.mesh.triangles());
                std::printf(" tris · span=%.1fm · girder=%.2fm · piers=%zu · pontoons=%zu · passable=%d\n",
                    double(br.mainSpan),double(br.girderDepth),br.piers.size(),br.pontoons.size(),br.trafficPassable?1:0);
            }else{
                glb.add(br.structure.mesh,"bridge-"+bridgeScheme);
                std::printf("  bridge '%s' (%s) span=%.1fm girder=%.2fm piers=%zu pontoons=%zu passable=%d\n",
                    bridgeScheme.c_str(),bridgeMat.c_str(),double(br.mainSpan),double(br.girderDepth),br.piers.size(),br.pontoons.size(),br.trafficPassable?1:0);
            }
            tris+=br.structure.mesh.triangles();
        }else if(!recipePath.empty()){
            if(!structure.empty()||street||!def.empty())
                throw std::runtime_error("--recipe is mutually exclusive with --structure, --street, --building");
            auto recipe=readFunctionalBuildingRecipe(Json::parse(readFile(recipePath)),recipePath);
            if(sizeProvided){
                recipe.width=size.width;recipe.height=size.height;recipe.depth=size.depth;
            }
            if(seedProvided)recipe.seed=seed;
            if(footingDepth>0.f)recipe.footingDepth=footingDepth;
            if(!signText.empty())recipe.facadeSign=signText;
            if(detailArg=="strata"){recipe.detailMode=1;if(targetTris>0)recipe.targetTriangles=targetTris;}
            auto result=generateFunctionalBuilding(st,recipe,{},yaw);
            if(!result)throw std::runtime_error(result.error);
            if(detailArg=="lod"||detailArg=="lod-pack"){
                generateFunctionalBuildingVisualLods(st,recipe,result,{},yaw);
                glb.addSemanticLods(result.building,"building-recipe");
                std::printf("  embedded recipe LOD0=%zu",result.building.mesh.triangles());
                for(const auto& lv:result.building.visualLods)std::printf(" LOD%u=%zu(%.0fpx)",lv.detailLevel,lv.mesh.triangles(),double(lv.maxPixels));
                std::printf(" triangles\n");
            }else{
                glb.add(result.building.mesh,"building-recipe",&result.building);
            }
            tris+=result.building.mesh.triangles();
            glb.addLights(result.building.lights);
            if(withGround)glb.add(ground(-8,-8,recipe.width+8,recipe.depth+8),"ground");
        }else if(!structure.empty()){
            if(sizeProvided&&(!std::isfinite(size.width)||!std::isfinite(size.height)||!std::isfinite(size.depth)||size.width<=0||size.height<=0||size.depth<=0))throw std::runtime_error("--size expects three positive finite dimensions");
            if(detailArg=="lod"){
                // Export ONE unified .glb containing LOD0 + embedded extras.aiverseLods (shared PBR textures).
                const BuildingGenerationOptions opts{BuildingDetailMode::Standard,0,footingDepth,winLight,signText};
                auto r=dressStructure(st,structure,seed,{},yaw,size,opts);
                if(r.mesh.vertices.empty())throw std::runtime_error(r.fitError.empty()?"Unknown building preset or invalid dimensions":r.fitError);
                generateStructureVisualLods(st,structure,seed,{},yaw,size,r,opts);
                tris+=r.mesh.triangles();
                glb.addSemanticLods(r,structure);
                std::printf("  embedded LOD0=%zu",r.mesh.triangles());
                for(const auto& lv:r.visualLods)std::printf(" LOD%u=%zu(%.0fpx)",lv.detailLevel,lv.mesh.triangles(),double(lv.maxPixels));
                std::printf(" triangles\n");
                if(withGround)glb.add(ground(r.mesh.boundsMin[0]-8,r.mesh.boundsMin[2]-8,r.mesh.boundsMax[0]+8,r.mesh.boundsMax[2]+8),"ground");
            }else if(detailArg=="lod-pack"){
                // Export unified multi-LOD .glb (with extras.aiverseLods) as primary output PLUS standalone _lod0..3.glb files.
                std::string stem=out;
                if(stem.size()>4&&stem.substr(stem.size()-4)==".glb")stem=stem.substr(0,stem.size()-4);
                const BuildingGenerationOptions baseOpts{BuildingDetailMode::Standard,0,footingDepth,winLight,signText};
                auto base=dressStructure(st,structure,seed,{},yaw,size,baseOpts);
                if(base.mesh.vertices.empty())throw std::runtime_error(base.fitError.empty()?"Unknown building preset or invalid dimensions":base.fitError);
                generateStructureVisualLods(st,structure,seed,{},yaw,size,base,baseOpts);
                tris=base.mesh.triangles();
                glb.addSemanticLods(base,structure);
                if(withGround)glb.add(ground(base.mesh.boundsMin[0]-8,base.mesh.boundsMin[2]-8,base.mesh.boundsMax[0]+8,base.mesh.boundsMax[2]+8),"ground");
                const std::array<std::pair<const char*,BuildingDetailMode>,4> chain{{
                    {"lod0",BuildingDetailMode::Standard},{"lod1",BuildingDetailMode::Lod1},
                    {"lod2",BuildingDetailMode::Lod2},{"lod3",BuildingDetailMode::Lod3}
                }};
                for(const auto& [tag,mode]:chain){
                    auto r=dressStructure(st,structure,seed,{},yaw,size,BuildingGenerationOptions{mode,0,footingDepth,winLight,signText});
                    if(r.mesh.vertices.empty())throw std::runtime_error(r.fitError.empty()?"Unknown building preset or invalid dimensions":r.fitError);
                    Glb lodGlb;lodGlb.add(r.mesh,structure+"_"+tag);
                    if(withGround)lodGlb.add(ground(r.mesh.boundsMin[0]-8,r.mesh.boundsMin[2]-8,r.mesh.boundsMax[0]+8,r.mesh.boundsMax[2]+8),"ground");
                    const std::string p=stem+"_"+tag+".glb";
                    lodGlb.write(p);
                    std::printf("%s: style '%s' [%s], %zu triangles\n",p.c_str(),st.id.c_str(),tag,r.mesh.triangles());
                }
            }else{
                const BuildingGenerationOptions opts{parseDetail(detailArg),targetTris,footingDepth,winLight,signText};
                auto r=dressStructure(st,structure,seed,{},yaw,size,opts);
                if(r.mesh.vertices.empty())throw std::runtime_error(
                    r.fitError.empty()?"Unknown building preset or invalid dimensions":r.fitError);
                tris+=r.mesh.triangles();glb.add(r.mesh,structure);
                if(withGround)glb.add(ground(r.mesh.boundsMin[0]-8,r.mesh.boundsMin[2]-8,r.mesh.boundsMax[0]+8,r.mesh.boundsMax[2]+8),"ground");
            }
        }else if(!street){
            if(sizeProvided)throw std::runtime_error("--size requires --structure; enterable houses use --building");
            BuildingDef d;if(!def.empty())d=readBuildingDef(Json::parse(readFile(def)),def);else applyBuildingStyle(d,st);
            auto m=dressBuilding(d,st,seed,{},yaw);if(m.vertices.empty())throw std::runtime_error("the building does not fit its definition");
            tris+=m.triangles();glb.add(m,"building");
            if(withGround){auto w=float(d.width.toDouble()),dd=float(d.depth.toDouble());glb.add(ground(-6,-6,w+6,dd+6),"ground");}
        }else{
            if(sizeProvided)throw std::runtime_error("--size requires --structure");
            // Two rows facing a 10 m street along +X: the near row (z < -5) and the far row (z > 5).
            Random g(seed,0x57ee7);float cursor[2]={0,0};
            for(uint32_t i=0;i<street;++i){
                uint32_t row=i%2;
                for(int attempt=0;attempt<20;++attempt){
                    BuildingDef d;d.floors=1+g.below(5);d.width=Real::fromInt(int64_t(11+g.below(12)));d.depth=Real::fromInt(int64_t(10+g.below(7)));d.partition=g.below(3)!=0;applyBuildingStyle(d,st);
                    auto w=float(d.width.toDouble()),dd=float(d.depth.toDouble());uint32_t turn=g.below(2)*2;   // facades along the street: 0 or 2 quarter turns
                    float x=cursor[row],z=row?6.f:-6.f-dd;
                    auto m=dressBuilding(d,st,seed*1000+i,{Real::fromRatio(int64_t(std::lround(x*100)),100),Real{},Real::fromRatio(int64_t(std::lround(z*100)),100)},turn);
                    if(m.vertices.empty())continue;
                    tris+=m.triangles();glb.add(m,"building"+std::to_string(i));cursor[row]+=w+2.5f;break;
                }
            }
            if(withGround)glb.add(ground(-8,-26,std::max(cursor[0],cursor[1])+6,26),"ground");
        }
        glb.write(out);std::printf("%s: style '%s', %zu triangles\n",out.c_str(),st.id.c_str(),tris);
    }catch(const std::exception& e){std::fprintf(stderr,"aiverse_building_export: %s\n",e.what());return 1;}
    return 0;
}
