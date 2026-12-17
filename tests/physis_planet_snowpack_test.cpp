// Native canonical spatial::CubeSphere / ECS / persistence fixture.
#include "engine/world/PhysisPlanetSnowIntegration.h"
#include "engine/world/PhysisPlanetSnowContacts.h"
#include "engine/world/TerraWeavePlanetSnowBridge.h"
#include "engine/world/TerraWeavePlanetSnowSurface.h"
#include "engine/render/MacroSnowpackBridge.h"
#include "AlwaysCheck.h"
#include <cstdio>
#include <set>
using namespace aiverse;
using namespace aiverse::physis;

static std::shared_ptr<game::Surface> makeSurface(){
    auto s=std::make_shared<game::Surface>();
    game::BodyDef planet;planet.id="planet";planet.radius=100_fx;planet.faceSize=8;
    game::BodyDef moon;moon.id="moon";moon.kind=game::BodyKind::Moon;moon.radius=50_fx;moon.faceSize=4;
    game::BodyDef star;star.id="star";star.kind=game::BodyKind::Star;star.faceSize=0;
    s->bodies={planet,moon,star};s->build();return s;
}
static PlanetSnowKey keyFor(const game::Surface& s,int cell){
    int b=-1,f=-1,x=-1,y=-1;AIVERSE_TEST_CHECK(s.cellFace(cell,b,f,x,y));
    return {s.bodies[size_t(b)].id,f,x,y};
}
static Entity entityFor(const World& world,const PlanetSnowKey& key){
    Entity found=kNullEntity;
    world.eachExistingConst<PlanetSnowCell>([&](Entity e,const PlanetSnowCell& c){if(c.key==key)found=e;});
    return found;
}
static const AreaSnowColumn& column(const World& world,Entity e){
    const auto* c=world.tryGetConst<PlanetSnowCell>(e);AIVERSE_TEST_CHECK(c);return c->column;
}
static SnowpackConfig driftConfig(){
    SnowpackConfig c;c.tickRate=1;c.snowfallMmPerHour=c.meltMmPerHourPerC=c.compactMmPerHour=0;
    c.driftMmPerHour=100000;return c;
}
static void transportCase(const game::Surface& surface,int donorCell,int receiverCell){
    const auto donor=keyFor(surface,donorCell),receiver=keyFor(surface,receiverCell);
    int thirdCell=-1;
    for(int k=0;k<4;++k){const int n=surface.neighbor(receiverCell,k);if(n>=0&&n!=donorCell&&n!=receiverCell){thirdCell=n;break;}}
    AIVERSE_TEST_CHECK(thirdCell>=0);
    const auto third=keyFor(surface,thirdCell);
    const PlanetSnowKey moon{"moon",0,0,0};
    const auto cfg=driftConfig();const auto swe=Real::fromRatio(1,10);
    World world;world.enableCowSnapshots();
    std::vector<PlanetSnowSeed> seeds{{donor,{swe,snowDepthFor(swe,cfg.freshDensityPermille)}},
                                      {receiver,{}},{third,{}},{moon,{}}};
    auto dup=seeds;dup.push_back(seeds.front());AIVERSE_TEST_CHECK(!initializePlanetSnowpack(world,surface,dup,cfg));
    AIVERSE_TEST_CHECK(!world.resourceConst<PlanetSnowpackState>());
    AIVERSE_TEST_CHECK(!initializePlanetSnowpack(world,surface,{{{"star",0,0,0},{}}},cfg));
    AIVERSE_TEST_CHECK(initializePlanetSnowpack(world,surface,seeds,cfg));
    const auto d=entityFor(world,donor),r=entityFor(world,receiver),t=entityFor(world,third),m=entityFor(world,moon);
    const auto old=column(world,d);
    const World snapshot=world;
    auto weather=[&](const World&,const PlanetSnowSite& site,uint64_t tick,PlanetSnowWeather& out){
        out.key=site.key;out.climateTick=tick;out.temperature=Real::fromInt(-5);
        if(site.key==donor)out.wind=spatial::sphereTangentToward(site.up,surface.cellDir(receiverCell))*25_fx;
        if(site.key==receiver)out.wind=spatial::sphereTangentToward(site.up,surface.cellDir(thirdCell))*25_fx;
        return true;
    };
    auto bad=[&](const World& w,const PlanetSnowSite& site,uint64_t tick,PlanetSnowWeather& out){
        if(!weather(w,site,tick,out))return false;
        if(site.key==receiver)out.key=moon;
        return true;
    };
    AIVERSE_TEST_CHECK(!advancePlanetSnowpack(world,surface,1,bad));
    AIVERSE_TEST_CHECK(world.resourceConst<PlanetSnowpackState>()->lastTick==0&&column(world,d)==old&&column(world,r).water==0);
    const auto receipt=advancePlanetSnowpack(world,surface,1,weather);
    AIVERSE_TEST_CHECK(receipt&&receipt->transfers.size()==1&&receipt->transfers[0].donor==d&&receipt->transfers[0].receiver==r);
    AIVERSE_TEST_CHECK(receipt->before==old.water&&receipt->after==old.water&&receipt->moved>0);
    AIVERSE_TEST_CHECK(column(world,d).water+column(world,r).water==old.water&&column(world,r).water==receipt->moved);
    AIVERSE_TEST_CHECK(column(world,t).water==0&&column(world,m).water==0);
    AIVERSE_TEST_CHECK(!advancePlanetSnowpack(world,surface,1,weather));
    AIVERSE_TEST_CHECK(column(snapshot,d)==old&&column(snapshot,r).water==0);
    World replay=snapshot;const auto repeated=advancePlanetSnowpack(replay,surface,1,weather);
    AIVERSE_TEST_CHECK(repeated&&repeated->moved==receipt->moved&&column(replay,d)==column(world,d)&&column(replay,r)==column(world,r));
    PlanetSnowSurfaceSample snow;
    AIVERSE_TEST_CHECK(samplePlanetSnowpack(world,surface,r,snow));
    AIVERSE_TEST_CHECK(snow.water==receipt->moved&&snow.snowTop==snow.site.ground+snow.site.up*snow.snow.depth);
    terraweave::PlanetSnowTerrainSample terrain;
    AIVERSE_TEST_CHECK(terraweave::samplePlanetSnowTerrain(world,surface,r,surface.cellCenter(receiverCell),terrain));
    AIVERSE_TEST_CHECK(terrain.snowTop==terrain.substrate+terrain.up*terrain.snow.snow.depth);
    AIVERSE_TEST_CHECK(!terraweave::samplePlanetSnowTerrain(world,surface,r,surface.cellCenter(surface.gridCell(1,0,0,0)),terrain));
    auto material=render::macro::microstructurePreset(render::macro::MicrostructurePreset::Wood);
    render::macro::MaterialProfile coated;
    AIVERSE_TEST_CHECK(render::macro::applySnowpackCoating(material,snow.snow,{},coated));
    AIVERSE_TEST_CHECK(coated.coating.kind==render::macro::CoatingKind::Snow);
    auto edited=surface;
    std::fill(edited.corners.begin(),edited.corners.end(),int16_t(16));
    PlanetSnowSurfaceSample raised;
    AIVERSE_TEST_CHECK(samplePlanetSnowpack(world,edited,r,raised));
    AIVERSE_TEST_CHECK(raised.site.ground!=snow.site.ground&&raised.water==snow.water&&raised.areaCm2==snow.areaCm2);
    AIVERSE_TEST_CHECK(planetSnowReferenceArea(edited,receiver)==planetSnowReferenceArea(surface,receiver));
}
static void topology(){
    const auto s=makeSurface();
    std::set<uint64_t> areas;int seamA=-1,seamB=-1,unequalA=-1,unequalB=-1;
    for(int face=0;face<6;++face){
        int crossings=0;
        for(int y=0;y<8;++y)for(int x=0;x<8;++x){
            const auto key=PlanetSnowKey{"planet",face,x,y};const auto area=planetSnowReferenceArea(*s,key);
            AIVERSE_TEST_CHECK(area&&*area>0);areas.insert(*area);
            const int c=s->gridCell(0,face,x,y);
            for(int k=0;k<4;++k){
                const int n=s->neighbor(c,k);AIVERSE_TEST_CHECK(n>=0&&s->bodyOfCell(n)==0);
                const auto nk=keyFor(*s,n);bool reverse=false;
                for(int q=0;q<4;++q)reverse|=s->neighbor(n,q)==c;
                AIVERSE_TEST_CHECK(reverse);
                if(nk.face!=face){++crossings;if(seamA<0){seamA=c;seamB=n;}}
                else if(unequalA<0&&planetSnowReferenceArea(*s,nk)!=area){unequalA=c;unequalB=n;}
            }
        }
        AIVERSE_TEST_CHECK(crossings>0);
    }
    AIVERSE_TEST_CHECK(areas.size()>1&&seamA>=0&&unequalA>=0);
    AIVERSE_TEST_CHECK(!planetSnowReferenceArea(*s,{"star",0,0,0}));
    AIVERSE_TEST_CHECK(!planetSnowReferenceArea(*s,{"moon",0,8,0}));
    transportCase(*s,seamA,seamB);transportCase(*s,unequalA,unequalB);
}

static void derivedPlanetSnowSurface(){
    const auto source=makeSurface();
    const auto before=source->corners;
    SnowpackConfig c;c.tickRate=1;c.snowfallMmPerHour=0;
    c.meltMmPerHourPerC=100000;c.compactMmPerHour=c.driftMmPerHour=0;
    const auto swe=Real::fromRatio(1,10);
    World world;
    AIVERSE_TEST_CHECK(initializePlanetSnowpack(world,*source,{{{"planet",0,0,0},
        {swe,snowDepthFor(swe,c.freshDensityPermille)}}},c));
    auto snow=terraweave::freezePlanetSnowSurface(world,source);
    AIVERSE_TEST_CHECK(snow&&snow->geometry!=source&&snow->geometry->tab==source->tab);
    AIVERSE_TEST_CHECK(source->corners==before&&snow->snowBodies==std::set<int>{0});
    AIVERSE_TEST_CHECK(!snow->offsets16.empty());
    const auto& cube=source->cubeOf(0);
    const int n=source->bodies[0].faceSize,side=n+1,per=side*side;
    for(const auto& [corner,offset]:snow->offsets16){
        AIVERSE_TEST_CHECK(corner<size_t(6*per)&&offset>0);
        const int id=int(corner);
        int aliases[3];const int count=cube.cornerDuplicates(id/per,id%side,(id%per)/side,aliases);
        for(int i=0;i<count;++i)
            AIVERSE_TEST_CHECK(snow->geometry->corners[size_t(aliases[i])]==snow->geometry->corners[corner]);
    }
    for(size_t i=6*size_t(per);i<before.size();++i)AIVERSE_TEST_CHECK(snow->geometry->corners[i]==before[i]);
    auto same=terraweave::freezePlanetSnowSurface(world,source,snow);
    AIVERSE_TEST_CHECK(same&&same->geometry==snow->geometry);
    auto edited=std::make_shared<game::Surface>(*source);
    std::fill(edited->corners.begin(),edited->corners.end(),int16_t(16));
    auto raised=terraweave::freezePlanetSnowSurface(world,edited,snow);
    AIVERSE_TEST_CHECK(raised&&raised->offsets16==snow->offsets16&&raised->geometry!=snow->geometry);
    for(const auto& [corner,offset]:raised->offsets16)
        AIVERSE_TEST_CHECK(raised->geometry->corners[corner]==16+offset&&edited->corners[corner]==16);
    const auto melt=[](const World&,const PlanetSnowSite& site,uint64_t tick,PlanetSnowWeather& w){
        w.key=site.key;w.climateTick=tick;w.temperature=80_fx;return true;
    };
    AIVERSE_TEST_CHECK(advancePlanetSnowpack(world,*source,1,melt));
    auto dry=terraweave::freezePlanetSnowSurface(world,source,snow);
    AIVERSE_TEST_CHECK(dry&&dry->geometry==source&&dry->offsets16.empty()&&dry->snowBodies.empty());
    AIVERSE_TEST_CHECK(source->corners==before);
}

static void explicitAtmosphereMapping(){
    World w;Settings settings;settings.width=1;settings.height=1;
    initialize(w,settings);
    const auto source=cellAt(w,0,0);
    auto& air=w.get<Atmosphere>(source);air.snow=Real::fromRatio(3,4);air.temperature=Real::fromInt(-9);
    w.resource<State>()->tick=1;
    PlanetSnowSite site;site.key={"planet",0,1,1};
    PlanetSnowWeatherMapping mapping{site.key,source,{0_fx,2_fx,3_fx}};
    PlanetSnowWeather weather;
    AIVERSE_TEST_CHECK(readMappedPlanetSnowWeather(w,site,1,mapping,weather));
    AIVERSE_TEST_CHECK(weather.key==site.key&&weather.snowfall==air.snow&&weather.temperature==air.temperature&&weather.wind==mapping.bodyWind);
    AIVERSE_TEST_CHECK(!readMappedPlanetSnowWeather(w,site,2,mapping,weather));
    mapping.key.bodyId="moon";
    AIVERSE_TEST_CHECK(!readMappedPlanetSnowWeather(w,site,1,mapping,weather));
}

class SnowHost final {
    std::shared_ptr<const game::Surface> surface_=makeSurface();
public:
    std::string name() const{return "physis-planet-snow";}
    void setup(Simulation& sim,const Json&,const Json&) {
        SnowpackConfig config;config.snowfallMmPerHour=100000;config.driftMmPerHour=0;
        installPlanetSnowpack(sim,{{{"planet",0,3,3},{}},{{"moon",1,1,1},{}}},config,
            [s=surface_](const World&){return s;},
            [](const World&,const PlanetSnowSite& site,uint64_t tick,PlanetSnowWeather& w){
                w.key=site.key;w.climateTick=tick;w.temperature=Real::fromInt(-5);
                w.snowfall=site.key.bodyId=="planet"?1_fx:Real{};return true;
            });
        installPlanetSnowContacts(sim, [s=surface_](const World&){return s;});
    }
    void applyCommand(Simulation&,const Command&){}
    void hashState(Simulation&,Hasher&){}
    int result(Simulation&){return 0;}
    bool serializeState(Simulation&,Archive& a){return a.ok();}
};
static std::unique_ptr<Simulation> makeSim(){
    SimConfig cfg;cfg.tickRate=60;
    auto sim=std::make_unique<Simulation>(cfg,std::make_unique<SnowHost>());
    sim->setup(Json::object(),Json::object());
    sim->setAccessAudit(true);
    sim->setAccessDiscovery(true);
    return sim;
}
static void persistence(){
    auto a=makeSim(),b=makeSim();
    for(int i=0;i<60;++i){a->step();b->step();}
    const auto* state=a->world().resourceConst<PlanetSnowpackState>();
    AIVERSE_TEST_CHECK(state&&state->lastTick==60&&state->config.tickRate==60&&a->checksum()==b->checksum());
    const auto d=entityFor(a->world(),{"planet",0,3,3}),m=entityFor(a->world(),{"moon",1,1,1});
    AIVERSE_TEST_CHECK(column(a->world(),d).water>0&&column(a->world(),m).water==0);
    auto loaded=makeSim();std::string error;const auto bytes=a->serialize();
    AIVERSE_TEST_CHECK(!bytes.empty()&&loaded->deserialize(bytes,&error)&&loaded->checksum()==a->checksum());
    SimSnapshot snap;loaded->saveState(snap);
    const auto hash=loaded->checksum();a->step();loaded->step();
    AIVERSE_TEST_CHECK(loaded->checksum()==a->checksum());
    loaded->loadState(snap);AIVERSE_TEST_CHECK(loaded->checksum()==hash);
    AIVERSE_TEST_CHECK(a->accessViolations().empty() && b->accessViolations().empty() && loaded->accessViolations().empty());
    AIVERSE_TEST_CHECK(a->discoveredAccess().at("physis.planet_snowpack").declared);
    const auto& contacts=a->discoveredAccess().at("physis.planet_snow_contacts");
    AIVERSE_TEST_CHECK(contacts.declared && SystemAccess::contains(contacts.resourceWrites,accessId<SnowContactState>()));
    a->world().get<PlanetSnowCell>(d).column.areaCm2++;
    const auto bad=a->serialize();AIVERSE_TEST_CHECK(!bad.empty()&&!loaded->deserialize(bad,&error));
}
int main(){topology();derivedPlanetSnowSurface();explicitAtmosphereMapping();persistence();std::puts("PHYSIS planetary snowpack: PASS");}
