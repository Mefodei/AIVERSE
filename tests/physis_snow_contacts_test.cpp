#include "engine/physis/PhysisIntegration.h"
#include "engine/physis/PhysisPlanarSnowContacts.h"
#include "engine/physis/PhysisSnowContactFootprint.h"
#include "engine/world/PhysisPlanetSnowContacts.h"
#include "engine/world/TerraWeaveSnowHeightField.h"
#include "engine/world/TerraWeavePlanetSnowTrackField.h"
#include "AlwaysCheck.h"
#include <cstdio>
#include <memory>
#include <array>
using namespace aiverse;
using namespace aiverse::physis;

static void planeClimate(World& world,Real snowfall,Real temp){
    for(auto e:world.resourceConst<State>()->cells){
        auto& a=world.get<Atmosphere>(e);a.snow=snowfall;a.temperature=temp;a.wind={};
    }
    advanceSurface(world,[](const Cell&){return SurfaceParameters{};});
    ++world.resource<State>()->tick;
}
static SnowpackConfig snowConfig(uint32_t hz=1){
    SnowpackConfig c;c.tickRate=hz;c.snowfallMmPerHour=100000;
    c.meltMmPerHourPerC=100000;c.compactMmPerHour=c.driftMmPerHour=0;return c;
}
static void planar(){
    World w;w.enableCowSnapshots();Settings settings;
    settings.originX=-1;settings.width=2;settings.height=1;settings.cellSizeMeters=16;
    initialize(w,settings);
    const auto column=cellAt(w,-1,0),other=cellAt(w,0,0);
    const auto mass=Real::fromRatio(1,10);
    w.get<Surface>(column).snowpack=mass;
    initializeSnowpack(w,snowConfig());
    SnowContactConfig c;c.tickRate=1;
    AIVERSE_TEST_CHECK(initializePlanarSnowContacts(w,c));
    const auto site=locatePlanarSnowContact(w,{Real::fromInt(-8),{},8_fx});
    AIVERSE_TEST_CHECK(site&&site->column==column&&site->u==32&&site->v==32);
    const auto area=planarSnowContactArea(*w.resourceConst<State>());
    const auto bin=snowContactBinArea(area,c.subdivisions,31,31);
    SnowContactRectangle rectangle{column,31*1024,31*1024,33*1024,33*1024,uint64_t(c.fullPa)*4*bin/10};
    const auto footprint=rasterizeSnowContactRectangle(rectangle,area,1,c);
    AIVERSE_TEST_CHECK(footprint&&footprint->size()==4);
    uint64_t force=0,covered=0;
    for(const auto& l:*footprint){force+=l.normalLoadMilliN;covered+=l.coveredAreaCm2;}
    AIVERSE_TEST_CHECK(force==rectangle.normalLoadMilliN&&covered==4*bin);
    auto oversized=rectangle;oversized.u0=oversized.v0=0;oversized.u1=oversized.v1=65536;
    AIVERSE_TEST_CHECK(!rasterizeSnowContactRectangle(oversized,area,1,c));
    std::array<Entity,4> slots{};
    for(auto& e:slots){e=w.create();w.add<SnowLoadContact>(e);}
    auto bare=terraweave::freezeSnowHeightField(w);AIVERSE_TEST_CHECK(bare);
    const auto oldDepth=w.tryGetConst<SnowpackLayer>(column)->depth;
    AIVERSE_TEST_CHECK(publishSnowContactSamples(w,1,slots,*footprint));
    World snapshot=w;
    planeClimate(w,{},Real::fromInt(-5));
    AIVERSE_TEST_CHECK(!terraweave::freezeSnowHeightField(w)); // contact phase not yet committed
    AIVERSE_TEST_CHECK(advancePlanarSnowContacts(w,1));
    const auto* tracks=w.resourceConst<SnowContactState>();
    AIVERSE_TEST_CHECK(tracks&&tracks->tracks.size()==4&&tracks->lastTick==1);
    AIVERSE_TEST_CHECK(w.tryGetConst<Surface>(column)->snowpack==mass&&w.tryGetConst<Surface>(other)->snowpack==Real{});
    AIVERSE_TEST_CHECK(w.tryGetConst<SnowpackLayer>(column)->depth<oldDepth);
    auto marked=terraweave::freezeSnowHeightField(w);AIVERSE_TEST_CHECK(marked);
    AIVERSE_TEST_CHECK(marked->tracks.depressions.size()==4);
    AIVERSE_TEST_CHECK(marked->offsetCm(-800,800)<marked->SnowHeightLattice::offsetCm(-800,800));
    AIVERSE_TEST_CHECK(!marked->sameGeometry(*bare)&&terraweave::snowHeightDirty(*bare,*marked));
    AIVERSE_TEST_CHECK(!advancePlanarSnowContacts(w,1));
    World replay=snapshot;planeClimate(replay,{},Real::fromInt(-5));
    AIVERSE_TEST_CHECK(advancePlanarSnowContacts(replay,1));
    AIVERSE_TEST_CHECK(replay.resourceConst<SnowContactState>()->tracks==tracks->tracks);
    AIVERSE_TEST_CHECK(*replay.tryGetConst<SnowpackLayer>(column)==*w.tryGetConst<SnowpackLayer>(column));
    // A future sample rejects the whole contact batch. Stale samples do
    // not apply again; clearing the future sample allows the same tick.
    w.get<SnowLoadContact>(slots[0]).completedTick=3;
    planeClimate(w,{},Real::fromInt(-5));
    const auto before=w.tryGetConst<SnowpackLayer>(column)->depth;
    AIVERSE_TEST_CHECK(!advancePlanarSnowContacts(w,2));
    AIVERSE_TEST_CHECK(w.resourceConst<SnowContactState>()->lastTick==1&&w.tryGetConst<SnowpackLayer>(column)->depth==before);
    w.get<SnowLoadContact>(slots[0])=SnowLoadContact{};
    AIVERSE_TEST_CHECK(advancePlanarSnowContacts(w,2));
    AIVERSE_TEST_CHECK(w.tryGetConst<SnowpackLayer>(column)->depth==before);
    // Actual accepted fresh snow fills the trace; no separate source of mass.
    AIVERSE_TEST_CHECK(publishSnowContactSamples(w,3,slots,{}));
    planeClimate(w,1_fx,Real::fromInt(-5));
    const auto afterSnow=w.tryGetConst<Surface>(column)->snowpack;
    AIVERSE_TEST_CHECK(afterSnow>mass&&advancePlanarSnowContacts(w,3));
    AIVERSE_TEST_CHECK(w.tryGetConst<Surface>(column)->snowpack==afterSnow&&w.resourceConst<SnowContactState>()->tracks.empty());
    planeClimate(w,{},80_fx);
    AIVERSE_TEST_CHECK(advancePlanarSnowContacts(w,4)&&w.tryGetConst<Surface>(column)->snowpack==Real{});
    AIVERSE_TEST_CHECK(w.resourceConst<SnowContactState>()->remainders.empty());
}
static void planetary(){
    game::Surface surface;game::BodyDef planet,moon;
    planet.id="planet";planet.radius=100_fx;planet.faceSize=8;
    moon.id="moon";moon.kind=game::BodyKind::Moon;moon.radius=50_fx;moon.faceSize=8;
    surface.bodies={planet,moon};surface.build();
    World w;auto cfg=snowConfig();cfg.snowfallMmPerHour=0;
    const auto swe=Real::fromRatio(1,10);
    const SnowColumn initial{swe,snowDepthFor(swe,cfg.freshDensityPermille)};
    AIVERSE_TEST_CHECK(initializePlanetSnowpack(w,surface,{{{"planet",0,3,3},initial},{{"moon",0,3,3},initial}},cfg));
    SnowContactConfig c;c.tickRate=1;
    AIVERSE_TEST_CHECK(initializePlanetSnowContacts(w,surface,c));
    const auto point=game::Surface::anchor(0)+surface.facePoint(0,0,Real::fromRatio(449,128),Real::fromRatio(449,128),false);
    const auto loc=locatePlanetSnowContact(w,surface,"planet",point);
    AIVERSE_TEST_CHECK(loc&&!locatePlanetSnowContact(w,surface,"moon",point));
    const auto other=locatePlanetSnowContact(w,surface,"moon",surface.cellCenter(surface.gridCell(1,0,3,3)));
    AIVERSE_TEST_CHECK(other&&other->site.column!=loc->site.column);
    const auto before=w.tryGetConst<PlanetSnowCell>(loc->site.column)->column;
    const auto moonBefore=w.tryGetConst<PlanetSnowCell>(other->site.column)->column;
    const auto bin=snowContactBinArea(before.areaCm2,c.subdivisions,loc->site.u,loc->site.v);
    const auto sample=w.create();
    w.add<SnowLoadContact>(sample,SnowLoadContact{loc->site,1,uint64_t(c.fullPa)*bin/10,bin,true});
    const auto weather=[](const World&,const PlanetSnowSite& s,uint64_t tick,PlanetSnowWeather& weather){
        weather.key=s.key;weather.climateTick=tick;weather.temperature=Real::fromInt(-5);return true;
    };
    const auto substrate=std::make_shared<const game::Surface>(surface);
    const auto emptyField=terraweave::freezePlanetSnowTrackField(w,substrate);
    AIVERSE_TEST_CHECK(emptyField&&emptyField->bodies.empty());
    AIVERSE_TEST_CHECK(advancePlanetSnowpack(w,surface,1,weather));
    AIVERSE_TEST_CHECK(!terraweave::freezePlanetSnowTrackField(w,substrate));
    AIVERSE_TEST_CHECK(advancePlanetSnowContacts(w,surface,1));
    const auto field=terraweave::freezePlanetSnowTrackField(w,substrate);
    AIVERSE_TEST_CHECK(field&&field->climateTick==1&&!field->sameGeometry(*emptyField));
    AIVERSE_TEST_CHECK(field->bodies.size()==1&&field->bodies.contains("planet"));
    const auto& relief=field->bodies.at("planet");
    AIVERSE_TEST_CHECK(relief.depressions.size()==1&&relief.marks.contains({0,3,3}));
    const auto& [key,depth]=*relief.depressions.begin();
    const auto a=Real::fromRatio(2*key.x+1,2*relief.subdivisions);
    const auto b=Real::fromRatio(2*key.y+1,2*relief.subdivisions);
    AIVERSE_TEST_CHECK(field->chart.sample(relief.depressions,relief.faceSize,relief.subdivisions,key.face,q16(a),q16(b))==depth);
    AIVERSE_TEST_CHECK(field->residualRaw("planet",key.face,a,b)<0);
    AIVERSE_TEST_CHECK(field->residualRaw("moon",key.face,a,b)==0);
    AIVERSE_TEST_CHECK(field->snowDepth("planet",key.face,a,b,Real{})==Real{});
    AIVERSE_TEST_CHECK(terraweave::freezePlanetSnowTrackField(w,substrate)->sameGeometry(*field));
    World malformed=w;
    malformed.resource<SnowContactState>()->tracks.front().site.column=sample;
    AIVERSE_TEST_CHECK(!terraweave::freezePlanetSnowTrackField(malformed,substrate));
    const auto after=w.tryGetConst<PlanetSnowCell>(loc->site.column)->column;
    AIVERSE_TEST_CHECK(after.water==before.water&&after.bulk<before.bulk);
    AIVERSE_TEST_CHECK(w.tryGetConst<PlanetSnowCell>(other->site.column)->column==moonBefore);
    AIVERSE_TEST_CHECK(samplePlanetSnowTrackRelief(w,surface,"planet",point)>Real{});
    AIVERSE_TEST_CHECK(samplePlanetSnowTrackRelief(w,surface,"moon",point)==Real{});
    AIVERSE_TEST_CHECK(w.resourceConst<SnowContactState>()->remainders.empty());
}

class ContactHost final {
public:
    std::string name()const{return "physis-snow-contact-test";}
    void setup(Simulation& sim,const Json&,const Json&){
        InstallOptions options;options.climate.width=options.climate.height=1;
        options.climate.cellSizeMeters=16;options.climate.baseTemperature=Real::fromInt(-15);
        options.enableSnowpack=true;options.snowpack=snowConfig(sim.tickRate());
        options.snowpack.snowfallMmPerHour=options.snowpack.meltMmPerHourPerC=0;
        install(sim,options);
        auto& w=sim.world();const auto column=cellAt(w,0,0);
        const auto swe=Real::fromRatio(1,10);
        w.get<Surface>(column).snowpack=swe;
        w.get<SnowpackLayer>(column).depth=snowDepthFor(swe,options.snowpack.freshDensityPermille);
        const auto sample=w.create();w.add<SnowLoadContact>(sample);
        sim.addSystem("test.real_contact_fixture",[column,sample](Simulation& s){
            const auto* contacts=s.world().resourceConst<SnowContactState>();
            const auto area=planarSnowContactArea(*s.world().resourceConst<State>());
            const auto bin=snowContactBinArea(area,contacts->config.subdivisions,12,12);
            const uint64_t tick=uint64_t(s.tick())+1;
            const std::array<Entity,1> slots{sample};
            const std::array<SnowLoadContact,1> loads{{{{column,12,12},tick,uint64_t(contacts->config.fullPa)*bin/10,bin,true}}};
            AIVERSE_TEST_CHECK(publishSnowContactSamples(s.world(),tick,slots,loads));
        });
        installPlanarSnowContacts(sim);
    }
    void applyCommand(Simulation&,const Command&){}
    void hashState(Simulation&,Hasher&){}
    int result(Simulation&){return 0;}
    bool serializeState(Simulation&,Archive& a){return a.ok();}
};
static std::unique_ptr<Simulation> makeSim(){
    SimConfig cfg;cfg.tickRate=60;
    auto sim=std::make_unique<Simulation>(cfg,std::make_unique<ContactHost>());
    sim->setup(Json::object(),Json::object());return sim;
}
static void persistence(){
    auto a=makeSim(),b=makeSim();
    for(int i=0;i<60;++i){a->step();b->step();}
    const auto* tracks=a->world().resourceConst<SnowContactState>();
    AIVERSE_TEST_CHECK(tracks&&tracks->lastTick==60&&tracks->tracks.size()==1&&a->checksum()==b->checksum());
    const auto bytes=a->serialize();auto loaded=makeSim();std::string error;
    AIVERSE_TEST_CHECK(!bytes.empty()&&loaded->deserialize(bytes,&error)&&loaded->checksum()==a->checksum());
    SimSnapshot snap;loaded->saveState(snap);const auto hash=loaded->checksum();
    a->step();loaded->step();AIVERSE_TEST_CHECK(a->checksum()==loaded->checksum());
    loaded->loadState(snap);AIVERSE_TEST_CHECK(loaded->checksum()==hash);
    // Valid structural codec but wrong authoritative owner in the track.
    Entity nonColumn=kNullEntity;
    a->world().eachExistingConst<SnowLoadContact>([&](Entity e,const SnowLoadContact&){nonColumn=e;});
    a->world().resource<SnowContactState>()->tracks.front().site.column=nonColumn;
    const auto bad=a->serialize();AIVERSE_TEST_CHECK(!bad.empty()&&!loaded->deserialize(bad,&error));
}
int main(){planar();planetary();persistence();std::puts("PHYSIS snow contacts: PASS");}
