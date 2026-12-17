#include "EvolveForestDemo.h"
#include "engine/physis/PhysisIntegration.h"
#include "engine/physis/PhysisSpatialIndex.h"
#include "engine/world/nereid/NereidQueryIndex.h"
#include "engine/world/nereid/NereidWaterSystems.h"
#include "engine/world/nereid/NereidNativeWater.h"
#include "aiverselib/world/WorldProcessesMapHydration.h"
#include <algorithm>
#include <iostream>
#include <memory>
#include <fstream>
#include <sstream>

using namespace aiverse;
namespace wp=aiverse::lib::worldprocess::authoring;
namespace demo=aiverse::examples::world_processes_native;
struct ForestDemo final {
    std::vector<Entity> entities;
    bool acceptance=false;   // --acceptance: PHYSIS wind / storm volumes for the SPATIUM index checks
    explicit ForestDemo(bool withVolumes):acceptance(withVolumes){}
    std::string name()const {return "evolve-forest-demo";}
    void setup(Simulation& sim,const Json&,const Json& map) {
        for(const auto& entry:map["entities"].items()){
            (void)entry;entities.push_back(sim.world().create());
        }
        physis::Settings weather;
        weather.originX=-2;weather.originZ=-1;
        weather.width=4;weather.height=2;weather.cellSizeMeters=32;
        physis::InstallOptions options;
        options.climate=weather;
        options.floodMode=physis::FloodMode::ExternalAuthority;
        physis::install(sim,options);
        if(acceptance){
            // Weather volumes over the forest so PHYSIS field queries go through the shared buckets.
            for(int i=0;i<6;++i){
                physis::WindZone wind;
                wind.center={Real::fromInt((i-3)*25),Real{},Real::fromInt((i%3-1)*20)};
                wind.radiusMeters=Real::fromInt(i%2?18:60);
                wind.velocity={Real::fromInt(1+i),Real{},Real::fromInt(i%2?1:-1)};
                sim.world().add<physis::WindZone>(sim.world().create(),wind);
            }
            for(int i=0;i<2;++i){
                physis::StormEvent storm;
                storm.kind=i?physis::StormKind::Hurricane:physis::StormKind::Tornado;
                storm.center={Real::fromInt(i?40:-60),Real{},Real::fromInt(i?-10:15)};
                storm.eyeRadiusMeters=Real::fromInt(6);storm.outerRadiusMeters=Real::fromInt(i?45:30);
                storm.heightMeters=Real::fromInt(120);storm.tangentialWind=Real::fromInt(8+4*i);
                storm.driftPerTick={Real::fromRatio(i?-1:1,8),Real{},Real{}};
                sim.world().add<physis::StormEvent>(sim.world().create(),storm);
            }
        }
        wp::hydrateMap(sim,map,entities);
        for(int i=0;i<3;++i){
            const auto cell=physis::cellAtPosition(sim.world(),
                Vec3{Real::fromInt((i-1)*30),Real{},Real{}});
            const auto producer=sim.world().create();
            evolve::ClimateLink link;
            link.rainEnrichment=1000;link.droughtConsumption=1000;
            link.rainPurification=500;link.warmGrowth=1000;
            std::string error;
            if(!demo::attachEvolveClimate(sim.world(),producer,entities.at(i),cell,link,&error))
                throw std::runtime_error(error);
        }
        lib::nereid::NativeWaterPipelineConfig water;
        water.probeFromTransform=false;
        lib::nereid::registerNativeWaterPipeline(sim,"nereid",water);
        lib::nereid::WaterBodyComponent lake;
        lake.center={Real::fromInt(30),Real{},Real{}};
        lake.halfExtents={Real::fromInt(6),Real::fromInt(6)};
        lake.surfaceY=Real::fromInt(10);lake.bottomY=Real::fromInt(-100);
        lib::nereid::spawnNativeWaterBodies(sim.world(),{lake});
        terraweave::TerraWeaveEcsAuthorityConfig cfg;
        cfg.immutableRecipeId="evolve-demo-v1";
        terraweave::registerTerraWeaveAuthorityResource(sim,cfg);
        terraweave::registerTerraWeaveForestEcologyPersistence(sim);
        auto state=*sim.world().resourceConst<terraweave::TerraWeaveAuthorityResource>();
        auto ground=terraweave::materializeEcsTerrain(state,cfg);
        for(int region=0;region<3;++region)
            for(int i=0;i<9;++i){
                terraweave::AnchoredPlant p;
                p.anchor.speciesId=1;p.anchor.plantKey=1+region*9+i;
                p.anchor.xCm=(region-1)*3000+(i%3-1)*500;
                p.anchor.zCm=(i/3-1)*500;
                p.anchor.roots=terraweave::defaultRootProfile(terraweave::PlantHabit::Tree);
                p.anchor.plantedHeightCm=ground.sampleHeightCm(p.anchor.xCm,p.anchor.zCm);
                state.rooted.push_back(p);
            }
        terraweave::RootSupportRegistry roots;
        roots.setSnapshot(state.rooted);
        state.rooted=roots.snapshot();
        sim.world().setResource<terraweave::TerraWeaveAuthorityResource>(std::move(state));
        terraweave::ForestEcologySpecies species;species.speciesId=1;
        demo::WorldProcessGameplayHost::addEcologyEcsSystem(sim,
            "terraweave.forest_ecology",cfg,{species});
    }
    void applyCommand(Simulation&,const Command&) {}
    void hashState(Simulation&,Hasher&) {}
    int result(Simulation&) {return 0;}
    bool serializeState(Simulation&,Archive& a) {return a.ok();}
};
// Read-only portable SVG report, independent of graphics backend.
static void writeEcologySvg(const World& world,const std::string& path){
    std::ofstream out(path);
    if(!out)throw std::runtime_error("Cannot open ecology SVG");
    out<<"<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 960 520'>"
          "<rect width='960' height='520' fill='#101820'/>"
          "<text x='30' y='32' fill='white' font-size='20'>EVOLVE forest ecology</text>";
    const auto x=[](std::int64_t cm){return 480.+double(cm)*.09;};
    const auto z=[](std::int64_t cm){return 230.+double(cm)*.09;};
    for(const auto& zone:evolve::extents(world)){
        const auto* region=world.tryGetConst<evolve::Region>(zone.region);
        if(!region||!region->enabled)continue;
        const auto fertility=(region->fertility/1000000);
        const auto pollution=(region->pollution/1000000);
        const auto left=x(zone.minXcm),top=z(zone.minZcm);
        const auto width=x(zone.maxXcm)-left,height=z(zone.maxZcm)-top;
        out<<"<rect x='"<<left<<"' y='"<<top<<"' width='"<<width
           <<"' height='"<<height<<"' fill='rgb("<<pollution*220/1000
           <<","<<fertility*200/1000<<",55)' stroke='#b0c0c0'/>";
        out<<"<text x='"<<left+8<<"' y='"<<top+18
           <<"' fill='white' font-size='12'>F "<<fertility/10
           <<"% / P "<<pollution/10<<"%</text>";
    }
    const auto* ecology=world.resourceConst<terraweave::ForestEcologyResource>();
    if(const auto* authority=world.resourceConst<terraweave::TerraWeaveAuthorityResource>())
        for(const auto& p:authority->rooted){
            bool dead=false;
            if(ecology){
                const terraweave::AnchoredPlantId id{p.anchor.speciesId,p.anchor.plantKey};
                const auto it=std::lower_bound(ecology->plants.begin(),ecology->plants.end(),id,
                    [](const auto& state,const auto& key){return state.id<key;});
                dead=it!=ecology->plants.end()&&it->id==id&&it->dead;
            }
            out<<"<circle cx='"<<x(p.anchor.xCm)<<"' cy='"<<z(p.anchor.zCm)
               <<"' r='5' fill='"<<(dead||p.fallen?"#e0a060":"#a4e8a0")
               <<"' stroke='#101820'/>";
        }
    out<<"<text x='30' y='480' fill='white' font-size='14'>Green: fertility / live tree; red: pollution; amber: dead or fallen</text></svg>";
    out.close();
    if(!out)throw std::runtime_error("Cannot write ecology SVG");
}
// SPATIUM-migrated indices against the unindexed reference queries on the live scene state (issue #490):
// EVOLVE zones (evolve::SpatialIndex vs extent scan), PHYSIS fields (FieldSpatialIndex vs physis::windAt /
// stormsAt / gravityAt), NEREID water (WaterQueryIndex vs sampleWater). Throws on the first difference.
struct SpatiumParity { std::size_t evolve=0,physis=0,nereid=0,checkpoints=0; };
static void checkSpatiumParity(const World& world,SpatiumParity& out){
    std::vector<std::pair<std::int64_t,std::int64_t>> probes;   // cm
    if(const auto* authority=world.resourceConst<terraweave::TerraWeaveAuthorityResource>())
        for(const auto& p:authority->rooted)probes.push_back({p.anchor.xCm,p.anchor.zCm});
    const auto zones=evolve::extents(world);
    for(const auto& z:zones)
        for(std::int64_t dx:{-1,0})for(std::int64_t dz:{-1,0}){
            probes.push_back({z.minXcm+dx,z.minZcm+dz});probes.push_back({z.maxXcm+dx,z.maxZcm+dz});
        }
    for(int x=-9000;x<=9000;x+=750)for(int z=-3000;z<=3000;z+=750)probes.push_back({x,z});
    const evolve::SpatialIndex zoneIndex(zones);
    for(const auto& [x,z]:probes){
        std::vector<std::uint64_t> got,want;
        zoneIndex.query(x,z,[&](const evolve::Extent& e){got.push_back(e.region.packed());});
        for(const auto& e:zones)
            if(x>=e.minXcm&&x<e.maxXcm&&z>=e.minZcm&&z<e.maxZcm)want.push_back(e.region.packed());
        std::sort(got.begin(),got.end());std::sort(want.begin(),want.end());
        if(got!=want)throw std::runtime_error("EVOLVE spatial index differs from the extent scan");
        ++out.evolve;
    }
    const physis::FieldSpatialIndex fields(world);
    const auto* state=world.resourceConst<physis::State>();
    const auto tick=state?state->tick:0;
    const lib::nereid::WaterQueryIndex water(world);
    for(const auto& [x,z]:probes){
        for(int y:{-2,0,9,30}){
            const Vec3 at{Real::fromRatio(x,100),Real::fromInt(y),Real::fromRatio(z,100)};
            const auto si=fields.stormsAt(at);
            const auto sr=physis::stormsAt(world,at,tick);
            if(!(fields.windAt(at)==physis::windAt(world,at))||!(fields.gravityAt(at)==physis::gravityAt(world,at))||
               !(si.wind==sr.wind)||!(si.precipitationBoost==sr.precipitationBoost)||!(si.pressureOffset==sr.pressureOffset))
                throw std::runtime_error("PHYSIS field index differs from the unindexed fields");
            ++out.physis;
            const auto wi=water.sample(at),wr=lib::nereid::sampleWater(world,at);
            if(wi.found!=wr.found||wi.body!=wr.body||!(wi.surfaceY==wr.surfaceY)||!(wi.bottomY==wr.bottomY)||
               !(wi.depth==wr.depth)||!(wi.flow==wr.flow)||wi.submerged!=wr.submerged||wi.priority!=wr.priority)
                throw std::runtime_error("NEREID water index differs from sampleWater");
            ++out.nereid;
        }
    }
    ++out.checkpoints;
}
int main(int argc,char** argv){
    try{
        if(argc<2){std::cerr<<"Usage: aiverse_evolve_forest_demo MAP_JSON [ticks] [--replay] [--acceptance] [--load FILE] [--save FILE] [--svg FILE]\n";return 2;}
        std::ifstream file(argv[1]);if(!file)throw std::runtime_error("Cannot open demo map");
        std::ostringstream data;data<<file.rdbuf();
        auto map=Json::parse(data.str());
        bool acceptance=false;
        for(int i=3;i<argc;++i)if(std::string(argv[i])=="--acceptance")acceptance=true;
        Simulation sim(SimConfig{12,20,0,true},std::make_unique<ForestDemo>(acceptance));
        sim.setup(Json::object(),map);
        const auto ticks=argc>2?std::stoul(argv[2]):1024ul;
        bool replay=false;
        SpatiumParity parity;
        std::string loadPath,savePath,svgPath;
        for(int i=3;i<argc;++i){
            const std::string arg=argv[i];
            if(arg=="--replay")replay=true;
            else if(arg=="--acceptance"){}
            else if((arg=="--load"||arg=="--save"||arg=="--svg")&&i+1<argc){
                (arg=="--load"?loadPath:arg=="--save"?savePath:svgPath)=argv[++i];
            }else throw std::invalid_argument("Unknown or incomplete demo option: "+arg);
        }
        if(!loadPath.empty()){
            std::ifstream input(loadPath,std::ios::binary);
            if(!input)throw std::runtime_error("Cannot open save");
            std::ostringstream bytes;bytes<<input.rdbuf();
            std::string error;
            if(!sim.deserialize(bytes.str(),&error))throw std::runtime_error(error);
        }
        SimSnapshot checkpoint;
        if(replay)sim.saveState(checkpoint);
        if(ticks>1000000)throw std::invalid_argument("Tick budget exceeded");
        for(unsigned long i=0;i<ticks;++i){
            sim.step();
            if(acceptance&&(i%128==0||i+1==ticks))checkSpatiumParity(sim.world(),parity);
        }
        if(replay){
            const auto expected=sim.checksum();
            sim.loadState(checkpoint);
            for(unsigned long i=0;i<ticks;++i)sim.step();
            if(sim.checksum()!=expected)
                throw std::runtime_error("Ecology rollback replay checksum mismatch");
            std::cout<<"rollback replay checksum matched\n";
        }
        sim.world().eachExistingConst<evolve::Region>([](Entity e,const evolve::Region& r){
            std::cout<<e.packed()<<" fertility="<<r.fertility<<" pollution="<<r.pollution<<"\n";
        });
        if(acceptance)std::cout<<"spatium parity: evolve "<<parity.evolve<<" probes, physis "<<parity.physis
                               <<" probes, nereid "<<parity.nereid<<" probes, "<<parity.checkpoints<<" checkpoints\n";
        std::cout<<"tick="<<sim.tick()<<" checksum="<<sim.checksum()<<"\n";
        if(const auto* authority=sim.world().resourceConst<terraweave::TerraWeaveAuthorityResource>()){
            std::cout<<"rooted="<<authority->rooted.size()<<" revision="<<authority->stateRevision<<"\n";
        }
        if(const auto* ecology=sim.world().resourceConst<terraweave::ForestEcologyResource>()){
            std::size_t dead=0,recruited=0;
            for(const auto& p:ecology->plants){dead+=p.dead;recruited+=p.recruited;}
            std::cout<<"tracked="<<ecology->plants.size()<<" dead="<<dead
                     <<" recruited="<<recruited<<" lastStep="<<ecology->lastStepTick<<"\n";
        }
        if(!svgPath.empty())writeEcologySvg(sim.world(),svgPath);
        if(!savePath.empty()){
            const auto bytes=sim.serialize();
            std::ofstream output(savePath,std::ios::binary|std::ios::trunc);
            output.write(bytes.data(),static_cast<std::streamsize>(bytes.size()));
            output.close();
            if(!output)throw std::runtime_error("Cannot write save");
        }
        return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
}
