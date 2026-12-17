#include "engine/physis/PhysisProjectConfig.h"
#include "engine/world/TerraWeaveSnowBridge.h"
#include "engine/render/MacroSnowpackBridge.h"
#include <cstdio>
#include <memory>

using namespace aiverse;
using namespace aiverse::physis;
namespace {
int failures=0;
#define CHECK(c) do { if(!(c)){std::printf("PHYSIS SNOW FAIL %s:%d %s\n",__FILE__,__LINE__,#c);++failures;} } while(0)

SnowColumn oneHour(uint32_t hz) {
    SnowpackConfig c;c.tickRate=hz;c.compactMmPerHour=c.driftMmPerHour=0;
    SnowColumn column;SnowpackLayer layer;
    CHECK(validSnowpackConfig(c));
    for(uint32_t i=0;i<3600u*hz;++i)
        (void)advanceSnowColumn(column,layer,{1_fx,Real::fromInt(-5),{}},c);
    CHECK(q16(column.swe)==8*kQ16One/1000);
    CHECK(validSnowLayer(column.swe,layer,c));
    CHECK(layer.snowfallCarry==int64_t(8*kQ16One%1000)*3600*hz);
    return column;
}

void columnPhysics() {
    CHECK(oneHour(20)==oneHour(60));
    SnowpackConfig c;c.tickRate=1;c.snowfallMmPerHour=0;c.driftMmPerHour=0;
    c.compactMmPerHour=100000;c.meltMmPerHourPerC=100000;
    SnowColumn column{Real::fromRatio(1,10),{}};
    column.depth=snowDepthFor(column.swe,c.freshDensityPermille);
    SnowpackLayer layer;layer.depth=column.depth;
    const auto original=column;
    for(int i=0;i<10;++i)(void)advanceSnowColumn(column,layer,{{},Real::fromInt(-5),{}},c);
    CHECK(column.swe==original.swe&&column.depth<original.depth&&snowDensity(column)>snowDensity(original));
    CHECK(validSnowLayer(column.swe,layer,c));
    const auto before=column.swe;
    (void)advanceSnowColumn(column,layer,{{},Real::fromInt(80),{}},c);
    CHECK(column.swe==Real{}&&column.depth==Real{}&&layer.meltedSWE==before);
    CHECK(validSnowLayer(column.swe,layer,c));
    c.snowfallMmPerHour=100000;
    column={snowpackMaxSWE,snowDepthFor(snowpackMaxSWE,c.freshDensityPermille)};
    layer={};layer.depth=column.depth;
    (void)advanceSnowColumn(column,layer,{1_fx,Real::fromInt(-1),{}},c);
    CHECK(column.swe==snowpackMaxSWE&&layer.snowfallAccepted==Real{}&&layer.snowfallRejected>Real{});
    c.packedDensityPermille=c.freshDensityPermille;
    CHECK(!validSnowpackConfig(c));
}

SnowpackConfig transportConfig() {
    SnowpackConfig c;c.tickRate=1;
    c.snowfallMmPerHour=c.meltMmPerHourPerC=c.compactMmPerHour=0;
    c.driftMmPerHour=100000;
    return c;
}
void surfaceStep(World& w) {
    advanceSurface(w,[](const Cell&){return SurfaceParameters{};});
    ++w.resource<State>()->tick;
}
Real total(const World& w) {
    Real out;
    for(auto e:w.resourceConst<State>()->cells)
        if(const auto* s=w.tryGetConst<Surface>(e))out+=s->snowpack;
    return out;
}
void coldWind(World& w) {
    for(auto e:w.resourceConst<State>()->cells){
        auto& air=w.get<Atmosphere>(e);
        air.temperature=Real::fromInt(-5);air.snow={};air.wind={20_fx,Real{}};
    }
}
void gridTransportAndRollback() {
    World w;w.enableCowSnapshots();
    Settings config;config.originX=-2;config.width=3;config.height=1;config.cellSizeMeters=1;
    initialize(w,config);
    const auto first=cellAt(w,-2,0),second=cellAt(w,-1,0),third=cellAt(w,0,0);
    w.get<Surface>(first).snowpack=Real::fromRatio(1,10);
    initializeSnowpack(w,transportConfig());coldWind(w);
    const auto before=total(w);
    World snapshot=w;
    surfaceStep(w);
    CHECK(total(w)==before&&w.tryGetConst<Surface>(first)->snowpack<before);
    CHECK(w.tryGetConst<Surface>(second)->snowpack>Real{});
    CHECK(w.tryGetConst<Surface>(third)->snowpack==Real{}); // no same-tick cascade
    CHECK(total(snapshot)==before&&snapshot.tryGetConst<Surface>(second)->snowpack==Real{});
    CHECK(snapshot.resourceConst<SnowpackState>()->lastTick==0);
    World replay=snapshot;surfaceStep(replay);
    for(auto e:w.resourceConst<State>()->cells){
        CHECK(w.tryGetConst<Surface>(e)->snowpack==replay.tryGetConst<Surface>(e)->snowpack);
        CHECK(*w.tryGetConst<SnowpackLayer>(e)==*replay.tryGetConst<SnowpackLayer>(e));
    }
    const auto once=*w.tryGetConst<SnowpackLayer>(first);
    advanceSnowpack(w,[](const Cell&){return SurfaceParameters{};});
    const auto twice=*w.tryGetConst<SnowpackLayer>(first);
    advanceSnowpack(w,[](const Cell&){return SurfaceParameters{};});
    CHECK(*w.tryGetConst<SnowpackLayer>(first)==twice&&twice.lastTick==once.lastTick+1);
    ++w.resource<State>()->tick;

    terraweave::SnowTerrainSurface terrain;
    CHECK(terraweave::sampleSnowTerrainSurface(w,-150,0,-123,terrain));
    CHECK(terrain.substrateHeight==Real::fromRatio(-123,100));
    CHECK(terrain.snowTopHeight==terrain.substrateHeight+terrain.snow.depth);
    CHECK(terrain.snow.depth>terrain.snow.waterEquivalent);
    CHECK(!terraweave::sampleSnowTerrainSurface(w,-301,0,0,terrain));
    // Invalid grid geometry fails closed before converting world position.
    World malformed=w;
    malformed.resource<State>()->settings.cellSizeMeters=0;
    SnowSurfaceSample invalidSample{};
    CHECK(!snowSurfaceAt(malformed,Vec3{},invalidSample));
    bool badGrid=false;
    try{advanceSnowpack(malformed,[](const Cell&){return SurfaceParameters{};});}
    catch(const std::logic_error&){badGrid=true;}
    CHECK(badGrid);

    namespace macro=render::macro;
    auto base=macro::microstructurePreset(macro::MicrostructurePreset::Wood);
    const auto authored=base.coating;
    macro::MaterialProfile coated;
    CHECK(macro::applySnowpackCoating(base,terrain.snow,{},coated));
    CHECK(coated.coating.kind==macro::CoatingKind::Snow);
    CHECK(coated.coating.thicknessMetres<=macro::coatingMaxThickness);
    CHECK(coated.mode==base.mode&&coated.grain==base.grain);
    CHECK(base.coating==authored);
    SnowSurfaceSample empty{};empty.climateTick=terrain.snow.climateTick;
    CHECK(macro::applySnowpackCoating(base,empty,{},coated)&&coated.coating==authored);
    auto off=macro::MaterialProfile{};
    CHECK(!macro::applySnowpackCoating(off,terrain.snow,{},coated));
    auto slab=macro::microstructurePreset(macro::MicrostructurePreset::ClearGlassSlab);
    CHECK(!macro::applySnowpackCoating(slab,terrain.snow,{},coated));
}
void closedDormantBoundary() {
    World w;Settings s;s.width=8;s.height=1;s.cellSizeMeters=1;
    initialize(w,s);
    const auto donor=cellAt(w,3,0),receiver=cellAt(w,4,0);
    w.get<Surface>(donor).snowpack=Real::fromRatio(1,10);
    initializeSnowpack(w,transportConfig());coldWind(w);
    ActiveChunks mask;mask.chunkCells=4;mask.chunksX=2;mask.chunksZ=1;
    mask.all=false;mask.active={1,0};w.setResource<ActiveChunks>(mask);
    const auto before=total(w);surfaceStep(w);
    CHECK(total(w)==before&&w.tryGetConst<Surface>(donor)->snowpack==before);
    CHECK(w.tryGetConst<Surface>(receiver)->snowpack==Real{});
    SnowSurfaceSample sample;
    CHECK(snowSurfaceAt(w,receiver,sample)&&sample.layerTick==0&&sample.climateTick==1&&sample.meltedSWE==Real{});
}
class Host final {
    bool snow_;
public:
    explicit Host(bool snow):snow_(snow){}
    std::string name() const{return "physis-snowpack-test";}
    void setup(Simulation& sim,const Json&,const Json&) {
        InstallOptions options;
        options.climate.width=2;options.climate.height=1;
        options.climate.baseTemperature=Real::fromInt(-15);options.climate.baseHumidity=1_fx;
        options.enableSnowpack=snow_;
        options.snowpack.snowfallMmPerHour=100000;
        options.snowpack.compactMmPerHour=options.snowpack.driftMmPerHour=0;
        install(sim,options);
    }
    void applyCommand(Simulation&,const Command&){}
    void hashState(Simulation&,Hasher&){}
    int result(Simulation&){return 0;}
    bool serializeState(Simulation&,Archive& a){return a.ok();}
};
std::unique_ptr<Simulation> make(bool snow=true) {
    SimConfig c;c.tickRate=60;
    auto sim=std::make_unique<Simulation>(c,std::make_unique<Host>(snow));
    sim->setup(Json::object(),Json::object());return sim;
}
void nativePersistence() {
    auto legacy=make(false),a=make(),b=make();
    CHECK(!legacy->world().resourceConst<SnowpackState>());
    CHECK(a->persistentEcs().componentCount()==legacy->persistentEcs().componentCount()+1);
    CHECK(a->world().resourceConst<SnowpackState>()->config.tickRate==60);
    for(int i=0;i<60;++i){a->step();b->step();}
    CHECK(total(a->world())>Real{}&&a->checksum()==b->checksum());
    const auto save=a->serialize();
    auto restored=make();std::string error;
    CHECK(restored->deserialize(save,&error)&&restored->checksum()==a->checksum());
    SimSnapshot snapshot;restored->saveState(snapshot);
    const auto savedHash=restored->checksum();
    a->step();restored->step();CHECK(restored->checksum()==a->checksum());
    restored->loadState(snapshot);CHECK(restored->checksum()==savedHash);
    CHECK(!restored->deserialize(legacy->serialize(),&error));
    // The staged persistence validator rejects inconsistent depth/SWE.
    const auto e=cellAt(a->world(),0,0);
    a->world().get<SnowpackLayer>(e).depth=Real::fromInt(-1);
    const auto corrupt=a->serialize();
    CHECK(!restored->deserialize(corrupt,&error));
}
void authoredConfiguration() {
    const auto map=Json::parse(R"({"physis":{"grid":{"originX":-2,"originZ":0,"width":3,"height":1,"cellSizeMeters":1,"seed":44},"climate":{"baseTemperature":-15,"baseHumidity":1},"snowpack":{"topology":"plane","snowfallMmPerHour":12,"freshDensityPermille":100,"packedDensityPermille":500}}})");
    const auto options=optionsFromMap(map);
    CHECK(options&&options->enableSnowpack&&options->snowpack.snowfallMmPerHour==12);
    for(const char* v:{"{}","{\"topology\":\"planet\"}","{\"topology\":\"plane\",\"tickRate\":60}","{\"topology\":\"plane\",\"freshDensityPermille\":900}"}){
        auto bad=map;auto config=bad["physis"];config.set("snowpack",Json::parse(v));bad.set("physis",config);
        bool rejected=false;try{(void)optionsFromMap(bad);}catch(const std::exception&){rejected=true;}
        CHECK(rejected);
    }
    auto planet=map;planet.set("world",Json::parse(R"({"bodies":[{"id":"planet"}]})"));
    bool rejected=false;try{(void)optionsFromMap(planet);}catch(const std::exception&){rejected=true;}
    CHECK(rejected);
}
}
int main() {
    columnPhysics();gridTransportAndRollback();closedDormantBoundary();nativePersistence();authoredConfiguration();
    std::printf("PHYSIS snowpack: %s\n",failures?"FAIL":"PASS");return failures?1:0;
}
