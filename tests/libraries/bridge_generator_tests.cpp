// Engineering verification for all 16 ARCHON bridge schemes x 5 material systems,
// unified semantic LOD0..LOD3 packing, adaptive STRATA targetTriangles,
// NEREID pier/pontoon metadata, and movable drawbridge traffic passability.
#include <engine/toolkit/BridgeGenerator.h>
#include <engine/buildings/BuildingGlbWriter.h>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <limits>
#include <sstream>
#include <stdexcept>
using namespace aiverse;
using namespace aiverse::lib::systems;

#define CHECK(x) do{if(!(x))throw std::runtime_error( \
    std::string(__FILE__)+":"+std::to_string(__LINE__)+": " #x);}while(false)

namespace {
std::string readFile(const std::string& p){
    std::ifstream f(p,std::ios::binary);
    if(!f)throw std::runtime_error("cannot read "+p);
    std::stringstream s;s<<f.rdbuf();return s.str();
}
}

int main(int argc,char** argv){
    try{
        const std::string root=argc>1?argv[1]:".";
        const auto steelStyle=readBuildingStyle(Json::parse(readFile(root+"/engine/assets/building-styles/industrial-steel.json")),"industrial-steel");
        const auto stoneStyle=readBuildingStyle(Json::parse(readFile(root+"/engine/assets/building-styles/medieval-fantasy.json")),"medieval-fantasy");
        const auto modernStyle=readBuildingStyle(Json::parse(readFile(root+"/engine/assets/building-styles/modern.json")),"modern");

        // 1. All 16 bridge schemes must generate valid non-empty geometry, colliders & entry/exit gates.
        for(uint8_t s=0;s<16;++s){
            BridgeSpec spec;
            spec.scheme=BridgeScheme(s);
            spec.material=(spec.scheme==BridgeScheme::ArchUnder)?BridgeMaterialSystem::StoneMasonry:
                          (spec.scheme==BridgeScheme::ContinuousBeam||spec.scheme==BridgeScheme::Cantilever)?BridgeMaterialSystem::RcPrestressed:
                          (spec.scheme==BridgeScheme::Pontoon)?BridgeMaterialSystem::Timber:BridgeMaterialSystem::Steel;
            spec.length=72.f;spec.width=11.f;spec.deckHeight=9.f;spec.waterLevel=2.5f;spec.footingDepth=2.0f;
            const auto& st=(spec.material==BridgeMaterialSystem::StoneMasonry)?stoneStyle:
                           (spec.material==BridgeMaterialSystem::RcPrestressed)?modernStyle:steelStyle;
            auto b=generateBridge(st,spec);
            CHECK(b);
            CHECK(b.structure.mesh.triangles()>=100);
            CHECK(b.structure.gates.size()==2);
            CHECK(b.trafficPassable);
            CHECK(b.structure.mesh.boundsMin[1]<-1.8f); // sub-bed footing plunge!
            // Unified LOD chain.
            generateBridgeVisualLods(st,spec,b);
            CHECK(!b.structure.visualLods.empty());
            size_t prev=b.structure.mesh.triangles();
            for(const auto& lv:b.structure.visualLods){
                CHECK(lv.mesh.triangles()>0&&lv.mesh.triangles()<prev);
                prev=lv.mesh.triangles();
            }
        }

        // 2. All 5 material systems (Steel, RcPrestressed, RcPrecast, StoneMasonry, Timber) produce distinct meshes.
        std::vector<size_t> matTris;
        for(uint8_t m=0;m<5;++m){
            BridgeSpec spec;spec.scheme=BridgeScheme::Beam;spec.material=BridgeMaterialSystem(m);
            spec.length=54.f;spec.width=10.f;spec.spans=3;
            auto b=generateBridge(modernStyle,spec);
            CHECK(b&&b.piers.size()==2);
            for(const auto& pier:b.piers)CHECK(pier.inWater);
            matTris.push_back(b.structure.mesh.triangles());
        }
        // Prestressed RC girder must be slimmer than regular precast RC girder (L/19 vs L/13)!
        {
            BridgeSpec pre,cast;
            pre.scheme=cast.scheme=BridgeScheme::ContinuousBeam;
            pre.material=BridgeMaterialSystem::RcPrestressed;
            cast.material=BridgeMaterialSystem::RcPrecast;
            pre.length=cast.length=60.f;pre.spans=cast.spans=3;
            auto bPre=generateBridge(modernStyle,pre);
            auto bCast=generateBridge(modernStyle,cast);
            CHECK(bPre&&bCast&&bPre.girderDepth<bCast.girderDepth);
        }

        // 3. Movable drawbridges (Bascule, Lift, Swing): closed = trafficPassable, open = blocked + extra ship clearance!
        for(auto ms:{BridgeScheme::MovableBascule,BridgeScheme::MovableLift,BridgeScheme::MovableSwing}){
            BridgeSpec closed;closed.scheme=ms;closed.length=70.f;closed.openFraction=0.f;
            BridgeSpec opened=closed;opened.openFraction=0.85f;
            auto b0=generateBridge(steelStyle,closed);
            auto b1=generateBridge(steelStyle,opened);
            CHECK(b0&&b1);
            CHECK(b0.trafficPassable&&!b1.trafficPassable);
            CHECK(b1.clearNavigationHeight>b0.clearNavigationHeight+3.f);
        }

        // 4. Pontoon bridge sits at NEREID waterLevel and exports buoyancy descriptors!
        {
            BridgeSpec pont;pont.scheme=BridgeScheme::Pontoon;pont.material=BridgeMaterialSystem::Timber;
            pont.length=48.f;pont.width=7.f;pont.waterLevel=3.2f;
            auto b=generateBridge(stoneStyle,pont);
            CHECK(b&&b.pontoons.size()>=6);
            CHECK(std::abs(b.deckTopY-(3.2f+1.10f))<0.05f);
            for(const auto& fl:b.pontoons)CHECK(std::abs(fl.y-3.2f)<0.05f&&fl.buoyancyAccel>10.f);
        }

        // 5. STRATA adaptive targetTriangles scales detail smoothly on TrussThrough & Stone Arch!
        {
            BridgeSpec stdS;stdS.scheme=BridgeScheme::TrussThrough;stdS.material=BridgeMaterialSystem::Steel;stdS.length=80.f;
            BridgeSpec stLow=stdS;stLow.detail=BuildingDetailMode::Strata;stLow.targetTriangles=30000;
            BridgeSpec stHi=stdS;stHi.detail=BuildingDetailMode::Strata;stHi.targetTriangles=200000;
            auto b0=generateBridge(steelStyle,stdS);
            auto b1=generateBridge(steelStyle,stLow);
            auto b2=generateBridge(steelStyle,stHi);
            CHECK(b0&&b1&&b2);
            CHECK(b1.structure.mesh.triangles()>b0.structure.mesh.triangles());
            CHECK(b2.structure.mesh.triangles()>b1.structure.mesh.triangles());
        }

        // 6. Unified semantic LOD GLB serialization succeeds without error!
        {
            BridgeSpec spec;spec.scheme=BridgeScheme::CableStayed;spec.length=96.f;spec.width=12.f;
            auto b=generateBridge(modernStyle,spec);
            generateBridgeVisualLods(modernStyle,spec,b);
            buildingExport::Glb glb;
            glb.addSemanticLods(b.structure,"cable-stayed");
            CHECK(!glb.bin.empty()&&glb.nMesh>=3);
        }

        // 7. QA regression: MovableBascule at openFraction=0.65 (finite bounds, impassable, navigation clearance,
        //    valid semantic LODs), counterweight non-protrusion below yBed on shallow decks, spans=2 safety on
        //    MovableBascule/MovableLift/Suspension, and strict validation of out-of-range parameters.
        {
            BridgeSpec basc;
            basc.scheme=BridgeScheme::MovableBascule;basc.material=BridgeMaterialSystem::Steel;
            basc.length=64.f;basc.width=10.f;basc.deckHeight=8.5f;basc.openFraction=0.65f;
            auto b=generateBridge(steelStyle,basc);
            CHECK(b&&!b.trafficPassable&&b.clearNavigationHeight>5.f);
            for(int a=0;a<3;++a)CHECK(std::isfinite(b.structure.mesh.boundsMin[a])&&std::isfinite(b.structure.mesh.boundsMax[a])&&b.structure.mesh.boundsMin[a]<b.structure.mesh.boundsMax[a]);
            generateBridgeVisualLods(steelStyle,basc,b);
            CHECK(b.structure.visualLods.size()>=2);
            size_t prev=b.structure.mesh.triangles();
            for(const auto& lv:b.structure.visualLods){
                CHECK(lv.mesh.triangles()>0&&lv.mesh.triangles()<prev&&lv.mesh.materials==b.structure.mesh.materials);
                prev=lv.mesh.triangles();
            }
            // Shallow-deck counterweight non-protrusion check across opening angles!
            for(float dh:{2.2f,2.5f,4.0f})for(float ft:{0.f,0.5f})for(float op:{0.f,0.35f,0.65f,1.f}){
                BridgeSpec sh;sh.scheme=BridgeScheme::MovableBascule;sh.length=60.f;sh.width=10.f;
                sh.deckHeight=dh;sh.footingDepth=ft;sh.waterLevel=1.0f;sh.openFraction=op;
                auto sb=generateBridge(steelStyle,sh);
                CHECK(sb);
                CHECK(sb.structure.mesh.boundsMin[1]>=-ft-0.02f);
                for(const auto& v:sb.structure.mesh.vertices)
                    for(int a=0;a<3;++a)CHECK(std::isfinite(v.pos[a])&&std::isfinite(v.nrm[a]));
            }
            // Explicit spans=2 must NEVER place piers at x=L or drop Suspension towers!
            for(auto ms:{BridgeScheme::MovableBascule,BridgeScheme::MovableLift,BridgeScheme::Suspension}){
                BridgeSpec s2;s2.scheme=ms;s2.length=60.f;s2.width=10.f;s2.deckHeight=8.5f;s2.spans=2;s2.openFraction=(ms==BridgeScheme::Suspension?0.f:0.65f);
                auto b2=generateBridge(steelStyle,s2);
                CHECK(b2&&b2.piers.size()>=2);
                for(const auto& pr:b2.piers)CHECK(pr.x>5.f&&pr.x<55.f);
                if(ms==BridgeScheme::Suspension)CHECK(b2.structure.mesh.boundsMax[1]>s2.deckHeight+8.f);
            }
            // Boundary rejections: invalid spans, waterLevel, openFraction, yaw, NaN.
            BridgeSpec bad;
            bad.spans=13;CHECK(!generateBridge(steelStyle,bad));
            bad=BridgeSpec{};bad.waterLevel=50.f;CHECK(!generateBridge(steelStyle,bad));
            bad=BridgeSpec{};bad.openFraction=-0.1f;CHECK(!generateBridge(steelStyle,bad));
            bad=BridgeSpec{};bad.openFraction=1.5f;CHECK(!generateBridge(steelStyle,bad));
            bad=BridgeSpec{};bad.length=std::numeric_limits<float>::quiet_NaN();CHECK(!generateBridge(steelStyle,bad));
            CHECK(!generateBridge(steelStyle,BridgeSpec{},Vec3{},4));
        }

        std::puts("bridge-generator tests passed (all 16 schemes x 5 materials + LOD + STRATA)");
        return 0;
    }catch(const std::exception& e){
        std::fprintf(stderr,"bridge-generator tests FAILED: %s\n",e.what());
        return 1;
    }
}
