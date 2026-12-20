// Regression tests for the 2026-11-21 PHYSIS/TerraWeave review fixes:
//  - TerrainMutationCoordinator re-queues a still-resident tile whose rebuild
//    was abandoned while it was briefly not needed (stale mesh/collision);
//  - undelivered terrain dirty records survive tile unload and are coalesced;
//  - TerrainCollisionPublisher stays transactional without a SpatialWorld copy;
//  - Horizon wind overlay advances its revision only after checked writes;
//  - forest canopy index never throws on an overcrowded bucket;
//  - forest ecology cursor / first-seen tick are stable across recruitment.
#include "engine/world/TerraWeaveTerrainRuntime.h"
#include "engine/world/TerraWeaveSnowTerrainBinding.h"
#include "engine/physis/PhysisSnowContactFootprint.h"
#include "engine/world/TerraWeaveClipmapHybrid.h"
#include "engine/world/GiTerraWeaveResidentBridge.h"
#include "engine/world/TerraWeaveForestEcology.h"
#include "engine/render/TerraWeaveHorizonWindPatch.h"
#include "tests/AlwaysCheck.h"
#include <cstdio>
#include <array>
#include <set>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

using namespace aiverse;
using namespace aiverse::terraweave;

namespace {
#define CHECK(x) AIVERSE_TEST_CHECK(x)

struct Device final : gfx::Device {
    gfx::DeviceInfo inf{};
    std::string err;
    uint32_t serial=1;
    bool refuseShared=false,refuseIdle=false;
    bool waitForResourceIdle() override{return !refuseIdle;}
    size_t sharedWrites=0;
    const gfx::DeviceInfo& info() const override{return inf;}
    const std::string& lastError() const override{return err;}
    gfx::BufferHandle createBuffer(const gfx::BufferDesc&) override{return {serial++};}
    void updateBuffer(gfx::BufferHandle,const void*,size_t,size_t) override{}
    bool updateSharedBufferChecked(gfx::BufferHandle h,const void* d,
                                   size_t n,size_t o) override {
        if(refuseShared)return false;
        ++sharedWrites;
        updateBuffer(h,d,n,o);
        return true;
    }
    void destroyBuffer(gfx::BufferHandle) override{}
    gfx::TextureHandle createTexture(const gfx::TextureDesc&) override{return {serial++};}
    void updateTexture(gfx::TextureHandle,int,int,int,int,const void*,int) override{}
    void destroyTexture(gfx::TextureHandle) override{}
    gfx::ShaderHandle createShader(const gfx::ShaderDesc&) override{return {serial++};}
    void destroyShader(gfx::ShaderHandle) override{}
    gfx::PipelineHandle createPipeline(const gfx::PipelineDesc&) override{return {serial++};}
    void destroyPipeline(gfx::PipelineHandle) override{}
    void beginFrame(int,int) override{}
    void endFrame() override{}
    void beginPass(const gfx::PassDesc&) override{}
    void endPass() override{}
    void setViewport(const gfx::Rect&) override{}
    void setScissor(const gfx::Rect&) override{}
    void setPipeline(gfx::PipelineHandle) override{}
    void setVertexBuffer(gfx::BufferHandle,size_t) override{}
    void setIndexBuffer(gfx::BufferHandle,size_t) override{}
    void setTexture(int,gfx::TextureHandle) override{}
    void setUniforms(int,const void*,size_t) override{}
    void draw(uint32_t,uint32_t) override{}
    void drawIndexed(uint32_t,uint32_t,int32_t,uint32_t) override{}
};

constexpr int32_t kTileMetres=16;
uint32_t ids(world::Cell c){return 1000u+uint32_t((c.x+8)*64+(c.z+8))*16u;}

uint64_t dirtyRevision(const std::vector<TerrainPatchDirtyRegion>& all,
                       world::Cell cell) {
    uint64_t best=0;
    for(const auto& d:all)if(d.cell==cell)best=std::max(best,d.sourceRevision);
    return best;
}

void residentTileRequeuedAfterBriefAbsence() {
    EarthworksLayer earth(100,[](int64_t,int64_t){return int32_t(0);});
    TerrainMutationCoordinator terrain(earth,kTileMetres,3);
    Device device;
    world::SpatialWorld spatial;
    const world::Cell a{0,0,0},b{3,0,0},c{5,0,0};
    std::vector<world::Cell> visible{a};
    CHECK(terrain.publishVisible(device,spatial,visible,1,ids)==1);
    (void)terrain.takeTerrainDirty();
    // Dig in the middle of tile A: A becomes pending.
    EarthworkBrush brush;
    brush.centerXcm=800;brush.centerZcm=800;
    brush.radiusCm=300;brush.depthCm=150;
    const auto change=terrain.excavate(brush,10);
    CHECK(!change.earth.vertices.empty());
    CHECK(terrain.pendingTiles()==1);
    const uint64_t dug=earth.revision();
    // Camera jumps: A unneeded but stays resident (B,C not all ready).
    visible={b,c};
    CHECK(terrain.publishVisible(device,spatial,visible,1,ids)==1);
    CHECK(terrain.residentTiles()==2); // A pinned + B
    // Camera returns to A: the abandoned rebuild must be re-queued.
    visible={a};
    CHECK(terrain.pendingTiles()==1); // C only (A parked, not lost)
    const size_t published=terrain.publishVisible(device,spatial,visible,1,ids);
    CHECK(published==1);
    CHECK(terrain.pendingTiles()==0);
    const auto dirty=terrain.takeTerrainDirty();
    CHECK(dirtyRevision(dirty,a)==dug);
    // B was unloaded in the same call; its undelivered publish survives.
    CHECK(dirtyRevision(dirty,b)!=0);
    CHECK(terrain.takeTerrainDirty().empty());
    terrain.shutdown(device,spatial);
    CHECK(spatial.colliders().empty());
}

void snowTerrainPublishesChangedTiles() {
    EarthworksLayer earth(100,[](int64_t,int64_t){return int32_t(0);});
    TerrainMutationCoordinator terrain(earth,kTileMetres,3);
    Device device;world::SpatialWorld spatial;
    World climate;physis::Settings settings;settings.width=settings.height=1;
    settings.cellSizeMeters=16;physis::initialize(climate,settings);
    physis::SnowpackConfig config;config.tickRate=1;
    config.snowfallMmPerHour=config.meltMmPerHourPerC=100000;
    config.compactMmPerHour=config.driftMmPerHour=0;
    physis::initializeSnowpack(climate,config);
    const World dry=climate;
    const auto e=physis::cellAt(climate,0,0);
    SnowTerrainBinding snow;bool exclusive=true;
    const auto proof=[&](){return exclusive;};
    const world::Cell left{-1,0,0},center{0,0,0},right{1,0,0},far{4,0,0};
    const std::vector<world::Cell> pins{left,center,right,far};
    std::map<world::Cell,TerrainPatch> published;
    terrain.addPatchListener({[&](const auto&,const TerrainPatch& p){published.insert_or_assign(p.cell,p);},{}});
    CHECK(snow.reconcile(climate,terrain,proof));
    CHECK(terrain.publishVisible(device,spatial,pins,8,ids)==4);
    CHECK(snow.ready(terrain));
    const auto epoch=snow.epoch(),soil=earth.revision();
    const auto farGeneration=spatial.colliderGeneration(ids(far));
    const auto bareGeneration=spatial.colliderGeneration(ids(center));
    (void)terrain.takeTerrainDirty();
    auto step=[&](Real temperature,Real snowfall){
        auto& air=climate.get<physis::Atmosphere>(e);
        air.temperature=temperature;air.snow=snowfall;
        physis::advanceSurface(climate,[](const physis::Cell&){return physis::SurfaceParameters{};});
        ++climate.resource<physis::State>()->tick;
    };
    step(Real::fromInt(-5),1_fx);
    CHECK(snow.reconcile(climate,terrain,proof)&&snow.epoch()==epoch+1);
    CHECK(terrain.pendingTiles()==3&&!snow.ready(terrain));
    exclusive=false;bool rejected=false;
    try{(void)terrain.publishVisible(device,spatial,pins,8,ids);}
    catch(const std::logic_error&){rejected=true;}
    CHECK(rejected);exclusive=true;
    device.refuseIdle=true;
    CHECK(terrain.publishVisible(device,spatial,pins,8,ids)==0);
    CHECK(spatial.colliderGeneration(ids(center))==bareGeneration);
    device.refuseIdle=false;
    CHECK(terrain.publishVisible(device,spatial,pins,1,ids)==1&&!snow.ready(terrain));
    CHECK(terrain.publishVisible(device,spatial,pins,8,ids)==2&&snow.ready(terrain));
    CHECK(earth.revision()==soil&&earth.sampleHeightCm(800,800)==0);
    CHECK(spatial.colliderGeneration(ids(far))==farGeneration);
    const auto& a=published.at(left);const auto& b=published.at(center);const auto& c=published.at(right);
    CHECK(b.heightsCm[4]>0&&b.surfaceEpoch==snow.epoch());
    for(size_t row=0;row<3;++row){
        CHECK(a.heightsCm[row*3+2]==b.heightsCm[row*3]);
        CHECK(b.heightsCm[row*3+2]==c.heightsCm[row*3]);
    }
    const auto hit=spatial.cast({8_fx,10_fx,8_fx},{Real{},Real::fromInt(-20),Real{}});
    CHECK(hit.hit&&hit.fraction<Real::fromRatio(1,2));
    const auto dirty=terrain.takeTerrainDirty();
    CHECK(dirty.size()==3);
    for(const auto& region:dirty)CHECK(region.surfaceEpoch==snow.epoch()&&region.sourceRevision==soil);
    CHECK(snow.reconcile(climate,terrain,proof)&&terrain.pendingTiles()==0);
    step(80_fx,Real{});
    CHECK(snow.reconcile(climate,terrain,proof)&&terrain.pendingTiles()==3);
    CHECK(terrain.publishVisible(device,spatial,pins,8,ids)==3&&snow.ready(terrain));
    CHECK(published.at(center).heightsCm[4]==0&&spatial.colliderGeneration(ids(far))==farGeneration);
    CHECK(snow.reconcile(dry,terrain,proof,true)&&terrain.pendingTiles()==4);
    CHECK(terrain.publishVisible(device,spatial,pins,8,ids)==4&&snow.ready(terrain));
    terrain.shutdown(device,spatial);CHECK(spatial.colliders().empty());
}

void fineSnowContactRebuildsUnchangedCoarseHeight() {
    EarthworksLayer earth(100,[](int64_t,int64_t){return int32_t(0);});
    TerrainMutationCoordinator terrain(earth,kTileMetres,9);
    Device device;world::SpatialWorld spatial;
    World climate;physis::Settings settings;settings.width=settings.height=1;
    settings.cellSizeMeters=16;physis::initialize(climate,settings);
    const auto column=physis::cellAt(climate,0,0);
    const auto mass=Real::fromRatio(1,10);
    climate.get<physis::Surface>(column).snowpack=mass;
    physis::SnowpackConfig config;config.tickRate=1;
    config.snowfallMmPerHour=100000;
    config.meltMmPerHourPerC=config.compactMmPerHour=config.driftMmPerHour=0;
    physis::initializeSnowpack(climate,config);
    physis::SnowContactConfig contacts;contacts.tickRate=1;
    CHECK(physis::initializePlanarSnowContacts(climate,contacts));
    SnowTerrainBinding snow;const auto proof=[](){return true;};
    const std::vector<world::Cell> pins{{0,0,0}};
    const auto colliderIds=[](world::Cell){return uint32_t(1000);};
    CHECK(snow.reconcile(climate,terrain,proof));
    CHECK(terrain.publishVisible(device,spatial,pins,1,colliderIds)==1&&snow.ready(terrain));
    const auto before=snow.field();const auto epoch=snow.epoch();
    const auto ray=[&](){return spatial.cast({8_fx,10_fx,8_fx},{Real{},Real::fromInt(-20),Real{}});};
    const auto bare=ray();CHECK(bare.hit);
    const auto area=physis::planarSnowContactArea(*climate.resourceConst<physis::State>());
    const auto bin=physis::snowContactBinArea(area,contacts.subdivisions,31,31);
    const physis::SnowContactRectangle rect{column,31*1024,31*1024,33*1024,33*1024,
                                           uint64_t(contacts.fullPa)*4*bin/10};
    const auto footprint=physis::rasterizeSnowContactRectangle(rect,area,1,contacts);
    CHECK(footprint&&footprint->size()==4);
    std::vector<Entity> slots;
    for(size_t i=0;i<footprint->size();++i){auto e=climate.create();climate.add<physis::SnowLoadContact>(e);slots.push_back(e);}
    CHECK(physis::publishSnowContactSamples(climate,1,slots,*footprint));
    auto& air=climate.get<physis::Atmosphere>(column);air.temperature=Real::fromInt(-5);air.snow={};air.wind={};
    physis::advanceSurface(climate,[](const physis::Cell&){return physis::SurfaceParameters{};});
    ++climate.resource<physis::State>()->tick;
    CHECK(physis::advancePlanarSnowContacts(climate,1));
    CHECK(climate.tryGetConst<physis::Surface>(column)->snowpack==mass);
    CHECK(snow.reconcile(climate,terrain,proof)&&snow.epoch()==epoch+1);
    CHECK(snow.field()->depthsCm==before->depthsCm); // sub-centimetre mean loss
    CHECK(snow.field()->offsetCm(800,800)<before->offsetCm(800,800));
    CHECK(terrain.pendingTiles()==1&&!snow.ready(terrain));
    CHECK(terrain.publishVisible(device,spatial,pins,1,colliderIds)==1&&snow.ready(terrain));
    const auto marked=ray();CHECK(marked.hit&&marked.fraction>bare.fraction);
    CHECK(earth.sampleHeightCm(800,800)==0);
    terrain.shutdown(device,spatial);
}

void snowVisualVariantsAndBurial() {
    EarthworksLayer earth(100,[](int64_t,int64_t){return int32_t(0);});
    const auto bare=bakeEarthworksTerrainPatch(earth,{0,0,0},16,3);
    const auto snow=composeTerrainHeightOverlay(bare,1,
        [](int64_t x,int64_t){return x<800?0:x==800?1:25;},true);
    CHECK(snow.snowDepthCm.size()==9&&snow.sourceRevision==bare.sourceRevision);
    auto dry=makeEarthworksTerrainModel(bare);
    auto coated=makeEarthworksTerrainModel(snow);
    CHECK(dry&&coated&&dry->materials.size()==1&&coated->materials.size()>1&&coated->materials.size()<=6);
    CHECK(coated->indices.size()==snow.collision.size()*3&&coated->meshes.front().primitives.size()<=6);
    CHECK(earth.sampleHeightCm(1600,0)==0);
    // Actual model copy retains the active normal-mapped MACRO profile.
    render::Model source;render::Image normal;normal.tex={1};source.images.push_back(normal);
    render::Material material;material.name="ground";
    material.normalTex=0;material.macro=render::macro::microstructurePreset(render::macro::MicrostructurePreset::Stone);
    source.materials.push_back(material);
    const auto variant=terrainSnowMaterial(source,material,3);
    CHECK(variant&&variant->macro.coating.kind==render::macro::CoatingKind::Snow);
    CHECK(variant->normalTex==0&&variant->macro.coating.coverage==1.f);
    CHECK(material.macro.coating.kind==render::macro::CoatingKind::None);
    CHECK(!terrainSnowMaterial(source,material,0));
    const auto restored=makeEarthworksTerrainModel(composeTerrainHeightOverlay(bare,2,
        [](int64_t,int64_t){return 0;},true));
    CHECK(restored&&restored->materials.size()==1&&restored->indices==dry->indices);
    GrassPatch grass;grass.key=7;grass.bounds={0,0,800,800};grass.maximumBlades=64;grass.seed=19;
    GrassRenderQuality quality;quality.maxBladesPerPatch=64;quality.bladeHeightCm=20;
    const auto ground=[](int64_t,int64_t){return int32_t(0);};
    auto visible=makeGrassPatchModel(grass,ground,quality);
    CHECK(visible&&!visible->vertices.empty());
    GrassPresentationOptions look;look.snowDepth=[](int64_t,int64_t){return int32_t(200);};
    CHECK(!makeGrassPatchModel(grass,ground,quality,{},&look));
    look.snowDepth=[](int64_t,int64_t){return int32_t(0);};
    auto uncovered=makeGrassPatchModel(grass,ground,quality,{},&look);
    CHECK(uncovered&&uncovered->vertices.size()==visible->vertices.size()&&uncovered->indices==visible->indices);
    CHECK(grass.coveragePermille==1000);
}

void snowRefinementUsesPhysicalSeamAndReservations() {
    EarthworksLayer earth(100,[](int64_t x,int64_t z){return int32_t((x+z)/100);});
    TerrainMutationCoordinator terrain(earth,kTileMetres,9);
    Device device;world::SpatialWorld spatial;
    World climate;physis::Settings settings;settings.width=3;settings.height=1;
    settings.cellSizeMeters=16;physis::initialize(climate,settings);
    const auto left=physis::cellAt(climate,0,0),right=physis::cellAt(climate,1,0);
    const auto mass=Real::fromRatio(1,10);
    for(auto e:climate.resourceConst<physis::State>()->cells)
        climate.get<physis::Surface>(e).snowpack=mass;
    physis::SnowpackConfig config;config.tickRate=1;
    config.snowfallMmPerHour=config.meltMmPerHourPerC=config.compactMmPerHour=config.driftMmPerHour=0;
    physis::initializeSnowpack(climate,config);
    physis::SnowContactConfig contacts;contacts.tickRate=1;
    CHECK(physis::initializePlanarSnowContacts(climate,contacts));
    const World before=climate;
    SnowRefinementConfig refine;refine.factor=4;refine.reservedIdsPerTile=2048;
    SnowTerrainBinding snow(refine);const auto proof=[](){return true;};
    const world::Cell a{0,0,0},b{1,0,0},c{2,0,0};
    const std::vector<world::Cell> pins{a,b,c};
    const auto ids=[](world::Cell tile){return 1000u+uint32_t(tile.x)*4096u;};
    std::map<world::Cell,TerrainPatch> published;
    terrain.addPatchListener({[&](const auto&,const TerrainPatch& p){published.insert_or_assign(p.cell,p);},{}});
    CHECK(snow.reconcile(climate,terrain,proof));
    CHECK(terrain.snowColliderReservation()==2048);
    bool rejected=false;
    try{(void)terrain.publishVisible(device,spatial,pins,8,[](world::Cell){return 1000u;});}
    catch(const std::invalid_argument&){rejected=true;}
    CHECK(rejected&&spatial.colliders().empty()&&published.empty());
    CHECK(terrain.publishVisible(device,spatial,pins,8,ids)==3&&snow.ready(terrain));
    CHECK(published.at(a).resolution==9&&published.at(b).resolution==9&&published.at(c).resolution==9);
    const auto farGeneration=spatial.colliderGeneration(ids(c));
    const auto area=physis::planarSnowContactArea(*climate.resourceConst<physis::State>());
    const auto la=physis::snowContactBinArea(area,contacts.subdivisions,63,31);
    const auto ra=physis::snowContactBinArea(area,contacts.subdivisions,0,31);
    const std::array<physis::SnowLoadContact,2> samples{{
        {{left,63,31},1,uint64_t(contacts.fullPa)*la/10,la,true},
        {{right,0,31},1,uint64_t(contacts.fullPa)*ra/10,ra,true}}};
    std::array<Entity,2> slots{};
    for(auto& e:slots){e=climate.create();climate.add<physis::SnowLoadContact>(e);}
    CHECK(physis::publishSnowContactSamples(climate,1,slots,samples));
    for(auto e:climate.resourceConst<physis::State>()->cells){
        auto& air=climate.get<physis::Atmosphere>(e);air.temperature=Real::fromInt(-5);air.snow={};air.wind={};
    }
    physis::advanceSurface(climate,[](const physis::Cell&){return physis::SurfaceParameters{};});
    ++climate.resource<physis::State>()->tick;
    CHECK(physis::advancePlanarSnowContacts(climate,1));
    CHECK(climate.tryGetConst<physis::Surface>(left)->snowpack==mass&&
          climate.tryGetConst<physis::Surface>(right)->snowpack==mass);
    CHECK(snow.reconcile(climate,terrain,proof));
    CHECK(terrain.snowTileSpec(a).resolution==33&&terrain.snowTileSpec(b).resolution==33);
    CHECK(terrain.snowTileSpec(a).fineEdges==snowEdgeEast&&terrain.snowTileSpec(b).fineEdges==snowEdgeWest);
    CHECK(terrain.snowTileSpec(c).resolution==9);
    // A foreign actor in the unused part of a reserved range is caught
    // before ANY resident model or collision replacement.
    const auto foreign=ids(a)+1500;
    CHECK(spatial.add({foreign,{{0_fx,0_fx,0_fx},{1_fx,1_fx,1_fx}}}));
    const auto version=spatial.mutationVersion();
    rejected=false;
    try{(void)terrain.publishVisible(device,spatial,pins,8,ids);}
    catch(const std::invalid_argument&){rejected=true;}
    CHECK(rejected&&spatial.mutationVersion()==version&&published.at(a).resolution==9);
    spatial.remove(foreign);
    CHECK(terrain.publishVisible(device,spatial,pins,1,ids)==1&&!snow.ready(terrain));
    CHECK(terrain.publishVisible(device,spatial,pins,8,ids)==1&&snow.ready(terrain));
    CHECK(spatial.colliderGeneration(ids(c))==farGeneration);
    using Vertex=std::array<int64_t,3>;
    using Edge=std::pair<Vertex,Vertex>;
    const auto seam=[](const TerrainPatch& patch,Real x){
        std::set<Edge> out;
        const auto key=[](Vec3 v){return Vertex{q16(v.x),q16(v.y),q16(v.z)};};
        for(const auto& t:patch.collision){
            for(const auto& e:{std::pair{t.a,t.b},std::pair{t.b,t.c},std::pair{t.c,t.a}}){
                if(e.first.x!=x||e.second.x!=x)continue;
                const auto p=key(e.first),q=key(e.second);
                out.emplace(std::min(p,q),std::max(p,q));
            }
        }
        return out;
    };
    CHECK(seam(published.at(a),16_fx)==seam(published.at(b),16_fx));
    CHECK(seam(published.at(a),16_fx).size()==32);
    CHECK(seam(published.at(b),32_fx)==seam(published.at(c),32_fx));
    CHECK(seam(published.at(b),32_fx).size()==8);
    const auto model=makeEarthworksTerrainModel(published.at(a));
    CHECK(model&&model->indices.size()==published.at(a).collision.size()*3);
    CHECK(validTerrainPatchTopology(published.at(a))&&validTerrainPatchTopology(published.at(b)));
    render::GiGeometryScene gi;
    CHECK(world::GiWorldGeometryBridge::replaceTerraWeavePatch(gi,published.at(a))==
          published.at(a).collision.size());
    CHECK(gi.chunkCount()==1);
    CHECK(snow.reconcile(before,terrain,proof,true));
    CHECK(terrain.publishVisible(device,spatial,pins,8,ids)==3&&snow.ready(terrain));
    CHECK(published.at(a).resolution==9&&published.at(b).resolution==9);
    CHECK(seam(published.at(a),16_fx)==seam(published.at(b),16_fx));
    terrain.shutdown(device,spatial);CHECK(spatial.colliders().empty());
}

void dirtyRecordsCoalescedPerTile() {
    EarthworksLayer earth(100,[](int64_t,int64_t){return int32_t(0);});
    TerrainMutationCoordinator terrain(earth,kTileMetres,3);
    Device device;
    world::SpatialWorld spatial;
    const world::Cell a{0,0,0};
    std::vector<world::Cell> visible{a};
    CHECK(terrain.publishVisible(device,spatial,visible,1,ids)==1);
    for(int i=0;i<70;++i){
        EarthworkBrush brush;
        brush.centerXcm=800;brush.centerZcm=800;
        brush.radiusCm=200;brush.depthCm=1+i%3;
        brush.mode=i%2?EarthworkMode::Dig:EarthworkMode::Fill;
        (void)terrain.excavate(brush,uint64_t(20+i));
        CHECK(terrain.publishVisible(device,spatial,visible,1,ids)==1);
    }
    const auto pending=terrain.pendingTerrainNotifications();
    CHECK(pending.size()==1);
    CHECK(pending.front().sourceRevision==earth.revision());
    // Coordinator shutdown keeps the undelivered record for listeners.
    terrain.shutdown(device,spatial);
    const auto taken=terrain.takeTerrainDirty();
    CHECK(taken.size()==1 && taken.front().sourceRevision==earth.revision());
}

void collisionPublishStaysTransactional() {
    EarthworksLayer earth(100,[](int64_t,int64_t){return int32_t(0);});
    TerrainCollisionPublisher publisher;
    world::SpatialWorld spatial;
    CHECK(spatial.add({7,{{Real::fromInt(-1),{},Real::fromInt(-1)},
                          {Real::fromInt(1),Real::fromInt(1),Real::fromInt(1)}}}));
    TerrainPatch patch=bakeEarthworksTerrainPatch(earth,{0,0,0},kTileMetres,3);
    publisher.publish(spatial,patch,100);
    const auto before=spatial.colliders();
    CHECK(before.size()==1+patch.collision.size());
    TerrainPatch broken=patch;
    broken.sourceRevision=99;
    broken.collision[3].b=broken.collision[3].a;
    broken.collision[3].c=broken.collision[3].a; // degenerate
    bool threw=false;
    try{publisher.publish(spatial,broken,200);}
    catch(const std::invalid_argument&){threw=true;}
    CHECK(threw);
    CHECK(spatial.colliders().size()==before.size());
    for(const auto& [id,collider]:before)
        CHECK(spatial.colliders().contains(id) &&
              spatial.colliders().at(id).bounds.min==collider.bounds.min &&
              spatial.colliders().at(id).bounds.max==collider.bounds.max);
    CHECK(publisher.ranges().at({0,0,0}).firstId==100);
    // A valid move to another ID range replaces the old triangles.
    publisher.publish(spatial,patch,300);
    CHECK(!spatial.colliders().contains(100) && spatial.colliders().contains(300));
    CHECK(spatial.colliders().contains(7));
    CHECK(spatial.colliders().size()==before.size());
    publisher.unload(spatial,{0,0,0});
    CHECK(spatial.colliders().size()==1 && publisher.ranges().empty());
}

void windOverlayNeedsCheckedWrites() {
    Device device;
    render::Model model;
    model.vb={41};model.ib={42};
    model.batching.allowGeometryPool=false;
    render::MeshDef mesh;
    render::Primitive forest;
    forest.material=1;forest.firstVertex=0;forest.vertexCount=16;
    mesh.primitives.push_back(forest);
    model.meshes.push_back(mesh);
    HorizonForestWindOverlay overlay;
    overlay.vertices.resize(16);
    overlay.centersCm={{100,200},{-5000,7000}};
    const ForestWindState fallback{};
    device.refuseShared=true;
    auto refused=applyHorizonForestWindOverlay(
        device,model,overlay,nullptr,fallback,5,1u<<20);
    CHECK(!refused.ready && !refused.uploaded);
    CHECK(overlay.appliedRevision==0);
    device.refuseShared=false;
    auto ok=applyHorizonForestWindOverlay(
        device,model,overlay,nullptr,fallback,5,1u<<20);
    CHECK(ok.ready && ok.uploaded && device.sharedWrites>0);
    CHECK(overlay.appliedRevision==5);
}

AnchoredPlant tree(uint64_t key,int64_t x,int64_t z) {
    AnchoredPlant p;
    p.anchor.plantKey=key;p.anchor.speciesId=1;
    p.anchor.xCm=x;p.anchor.zCm=z;
    p.anchor.roots=defaultRootProfile(PlantHabit::Tree);
    return p;
}

void canopyBucketOvercrowdingDoesNotThrow() {
    std::vector<AnchoredPlant> plants;
    for(uint64_t i=0;i<2100;++i)
        plants.push_back(tree(i+1,1000+int64_t(i%40),1000+int64_t(i/40)));
    std::map<uint32_t,ForestEcologySpecies> traits;
    ForestEcologySpecies s;s.speciesId=1;
    traits.emplace(1,s);
    const ForestEcologyCanopyIndex index(plants,traits,{});
    CHECK(index.saturated(1000,1000));
    CHECK(index.occupied(1600,1600));
    CHECK(index.lightAt(plants.front(),1000)<1000);
}

void ecologyInheritance() {
    ForestEcologySpecies s;
    s.speciesId=1;s.matureTicks=100;s.lifespanTicks=10000;
    s.seedIntervalTicks=1;s.seedSpreadCm=5000;
    ForestEcologySettings cfg;
    cfg.intervalTicks=1;cfg.maxTrackedPlants=2;
    const auto soil=[](int64_t,int64_t)->std::optional<int32_t>{return 0;};
    auto founder=tree(10,0,0);
    founder.environment.matureTicks=100;
    std::vector<AnchoredPlant> roots{founder};
    ForestEcologyResource state;
    auto step=[&](uint64_t t,uint32_t water){
        return advanceForestEcology(state,roots,t,{s},soil,[water](const auto&){
            return ForestEcologyClimate{1000,0,water,1000};
        },cfg);
    };
    auto bytes=[&](){
        std::string data;Archive out(&data);out(state);CHECK(out.ok());return data;
    };
    step(0,1000);step(1,1000);
    const auto legacy=bytes();
    CHECK(state.version==1 && legacy.size()==41+54);
    Archive old(legacy);old(state);CHECK(old.ok() && !old.remaining());
    const auto start=state;
    const auto initial=roots;
    s.inheritancePermille=1000;s.variationPermille=200;
    step(2,1000);
    const auto wet=roots.front().environment.matureTicks;
    const auto parent=state.plants.front().lineage;
    CHECK(wet==96 && parent.established);
    CHECK(parent.maturityFactor==960 && parent.waterFactor==919);
    state=start;roots=initial;step(2,100);
    CHECK(roots.front().environment.matureTicks==183);
    CHECK(state.plants.front().lineage==parent);
    const auto maturity=roots.front().environment.matureTicks;
    const auto established=state;
    const auto dryPopulation=roots;
    const auto variedBirth=step(maturity,1000);
    CHECK(variedBirth.born.size()==1);
    const auto variedId=variedBirth.born.front().id;
    const auto varied=state.plants[state.plants.front().id==variedId?0:1].lineage;
    CHECK(varied.maturityFactor!=parent.maturityFactor || varied.waterFactor!=parent.waterFactor);
    state=established;roots=dryPopulation;
    const auto repeated=step(maturity,1000);
    CHECK(repeated.born.size()==1 && repeated.born.front().id==variedId);
    CHECK(state.plants[state.plants.front().id==variedId?0:1].lineage==varied);
    state=established;roots=dryPopulation;
    s.variationPermille=0;
    CHECK(step(maturity-1,1000).born.empty());
    auto birth=step(maturity,1000);
    CHECK(birth.born.size()==1 && state.version==2);
    const auto child=birth.born.front().id;
    const auto saved=bytes();
    const auto population=roots;
    Archive reader(saved);reader(state);CHECK(reader.ok() && !reader.remaining());
    CHECK(bytes()==saved);
    const auto& g=state.plants[state.plants.front().id==child?0:1].lineage;
    CHECK(g.parentKey==10 && g.generation==1 && !g.established);
    CHECK(g.waterFactor==parent.waterFactor && g.maturityFactor==parent.maturityFactor);
    step(maturity+1,1000);
    const auto replay=bytes();
    CHECK(roots[roots.front().anchor.plantKey==child.key?0:1].environment.matureTicks==wet);
    Archive restore(saved);restore(state);roots=population;step(maturity+1,1000);
    CHECK(replay==bytes());
    // Remove the founder. The child's own site has no canopy competition.
    roots.erase(std::remove_if(roots.begin(),roots.end(),[](const auto& p){
        return p.anchor.plantKey==10;
    }),roots.end());
    s.inheritancePermille=500;
    s.minSoilWaterPermille=500;
    const auto threshold=parent.waterFactor/2;
    step(maturity+2,threshold-1);
    CHECK(state.plants.size()==1 && state.plants.front().droughtStressTicks==1);
    step(maturity+3,threshold);
    CHECK(state.plants.front().droughtStressTicks==0);
    CHECK(step(maturity+wet-1,1000).born.empty());
    const auto second=step(maturity+wet,1000);
    CHECK(second.born.size()==1);
    const auto& descendant=state.plants[state.plants.front().id==child?1:0].lineage;
    CHECK(descendant.generation==2 && descendant.parentKey==child.key);
    CHECK(int(descendant.waterFactor)==1000+(int(parent.waterFactor)-1000)/2);
    CHECK(int(descendant.maturityFactor)==1000+(int(parent.maturityFactor)-1000)/2);
    state.plants[0].lineage.waterFactor=1501;
    const auto bad=bytes();Archive corrupt(bad);corrupt(state);CHECK(!corrupt.ok());
}

void ecologyFirstSeenAndCursor() {
    ForestEcologySpecies s;
    s.speciesId=1;
    s.matureTicks=10;s.lifespanTicks=100000000;
    s.seedIntervalTicks=1;
    s.shadeDeathTicks=s.floodDeathTicks=s.droughtDeathTicks=100000000;
    s.shadeTolerancePermille=0;
    s.seedSpreadCm=5000;
    ForestEcologySettings cfg;
    cfg.intervalTicks=1;cfg.maxPlantsPerStep=2;cfg.maxRecruitsPerStep=4;
    const auto soil=[](int64_t,int64_t)->std::optional<int32_t>{return 0;};
    ForestEcologyResource forest;
    std::vector<AnchoredPlant> rooted{
        tree(10,0,0),tree(20,100000,0),tree(30,200000,0),tree(40,300000,0)};
    for(auto& p:rooted)p.environment.matureTicks=10;
    (void)advanceForestEcology(forest,rooted,1000,{s},soil,{},cfg); // init
    (void)advanceForestEcology(forest,rooted,1001,{s},soil,{},cfg);
    // Every plant got a history at the first real step.
    CHECK(forest.plants.size()>=rooted.size());
    // A plant rooted later must not age from initialTick.
    AnchoredPlant late=tree(25,400000,0);
    late.environment.matureTicks=10;
    rooted.push_back(late);
    std::sort(rooted.begin(),rooted.end(),[](const auto& a,const auto& b){
        return a.anchor.plantKey<b.anchor.plantKey;});
    for(uint64_t t=1002;t<1010;++t)
        (void)advanceForestEcology(forest,rooted,t,{s},soil,{},cfg);
    const auto found=std::find_if(rooted.begin(),rooted.end(),
        [](const AnchoredPlant& p){return p.anchor.plantKey==25;});
    CHECK(found!=rooted.end());
    CHECK(found->environment.ageTicks<=10);
    // Cursor always points into the current population.
    CHECK(forest.cursor<rooted.size());
}
} // namespace

// The coordinator's patch listener feeds committed tiles into dynamic GI
// geometry (GiTerraWeaveResidentBridge -> GiGeometryScene -> a GI target):
// publish, re-publish after a dig, unload when the tile leaves residency.
struct GiTarget {
    bool refuse=false;
    std::shared_ptr<const render::GiChunkedGeometrySnapshot> scene;
    uint32_t full=0,regional=0;
    bool publishGeometry(std::shared_ptr<const render::GiChunkedGeometrySnapshot> s,uint64_t) {
        if(refuse)return false;scene=std::move(s);++full;return true;
    }
    bool publishGeometryRegion(std::shared_ptr<const render::GiChunkedGeometrySnapshot> s,uint64_t,render::GiBounds) {
        if(refuse)return false;scene=std::move(s);++regional;return true;
    }
};
void terrainTilesFeedDynamicGi() {
    EarthworksLayer earth(100,[](int64_t,int64_t){return int32_t(0);});
    TerrainMutationCoordinator terrain(earth,kTileMetres,3);
    Device device;
    world::SpatialWorld spatial;
    render::GiGeometryScene giScene;
    world::GiTerraWeaveResidentBridge gi;
    GiTarget target;
    gi.attach(terrain,giScene,target);
    const world::Cell a{0,0,0},b{3,0,0};
    std::vector<world::Cell> visible{a};
    CHECK(terrain.publishVisible(device,spatial,visible,1,ids)==1);
    CHECK(target.full==1 && target.scene && target.scene->chunkCount()==1);
    CHECK(gi.safeToBind() && gi.committedCount()==1);
    // A dig republishes the tile; GI gets a regional update.
    EarthworkBrush brush;
    brush.centerXcm=800;brush.centerZcm=800;brush.radiusCm=300;brush.depthCm=150;
    (void)terrain.excavate(brush,10);
    target.refuse=true; // GPU still busy: staged, renderer must unbind
    CHECK(terrain.publishVisible(device,spatial,visible,1,ids)==1);
    CHECK(!gi.safeToBind());
    target.refuse=false;
    CHECK(gi.retry(giScene,target).published && gi.safeToBind());
    CHECK(target.regional==1);
    // Moving away retires tile A once B is resident.
    visible={b};
    CHECK(terrain.publishVisible(device,spatial,visible,1,ids)==1);
    CHECK(terrain.residentTiles()==1 && gi.committedCount()==1);
    CHECK(target.scene->chunkCount()==1);
    CHECK(gi.listenerErrors()==0);
    terrain.shutdown(device,spatial);
    CHECK(gi.committedCount()==0 && target.scene->chunkCount()==0);
}

void clipmapRosterUsesActualResidentGeometry() {
    EarthworksLayer earth(100,[](int64_t x,int64_t z){return int32_t((x+z)/100);});
    TerrainMutationCoordinator terrain(earth,kTileMetres,3);
    SparseTerrainAuthoring occupancy(earth,kTileMetres);
    const world::Cell a{0,0,0},missing{-1,0,0};
    CHECK(occupancy.ensure(100,100));
    CHECK(occupancy.ensure(-100,100));
    Device device;
    world::SpatialWorld spatial;
    const std::vector<world::Cell> visible{a};
    CHECK(terrain.publishVisible(device,spatial,visible,1,ids)==1);
    const auto count=spatial.colliders().size();
    CHECK(terrain.canSuppressClipmapPresentation(visible,earth.revision()));
    const render::GeometryClipmapHeightStamp stamp{1,earth.revision()};
    const render::GeometryClipmapHeightWindow window{
        render::planGeometryClipmap({4,2,100},0,0),stamp};
    const auto roster=extractTerraWeaveClipmapCoverage(terrain,occupancy,window,stamp);
    CHECK(roster.has_value());
    const auto lookup=[&](world::Cell cell)->const render::GeometryClipmapCoverageTile&{
        const auto it=std::find_if(roster->begin(),roster->end(),[&](const auto& t){
            return t.key.x==cell.x&&t.key.z==cell.z;
        });
        if(it==roster->end())throw std::runtime_error("missing clipmap roster tile");
        return *it;
    };
    const auto& actual=lookup(a);
    CHECK(actual.ready&&actual.kind==render::GeometryClipmapSurfaceKind::Heightfield);
    CHECK(actual.triangles==8&&actual.edges[0].size()==3);
    CHECK(!lookup(missing).ready&&lookup(missing).kind==render::GeometryClipmapSurfaceKind::Unknown);
    const world::Cell empty{-1,0,-1};
    CHECK(lookup(empty).ready&&lookup(empty).kind==render::GeometryClipmapSurfaceKind::Empty);
    EarthworksLayer other(100,[](int64_t,int64_t){return 0;});
    SparseTerrainAuthoring foreign(other,kTileMetres);
    CHECK(!extractTerraWeaveClipmapCoverage(terrain,foreign,window,stamp));
    CHECK(spatial.colliders().size()==count);
    terrain.shutdown(device,spatial);
    CHECK(spatial.colliders().empty());
}

void maskedLumaFallbackUsesActualResidentSelection() {
    EarthworksLayer earth(100,[](int64_t x,int64_t z){return int32_t((x+z)/100);});
    TerrainMutationCoordinator terrain(earth,kTileMetres,3);
    terrain.setLumaCasterGeometryRetention(true);
    Device device;world::SpatialWorld spatial;
    const world::Cell a{0,0,0},b{1,0,0};
    const std::vector<world::Cell> visible{a,b},suppressed{a};
    CHECK(terrain.publishVisible(device,spatial,visible,2,ids)==2);
    const auto soil=terrain.soilRevision(),visual=terrain.lumaPresentationRevision();
    CHECK(terrain.lumaFallbackRosterCurrent(visible,soil,0,visual));
    CHECK(!terrain.lumaFallbackRosterCurrent(suppressed,soil,0,visual));
    render::Renderer3D renderer;renderer.setModelLodEnabled(false);
    std::vector<render::GeometryClipmapLumaSceneCaster> out;
    CHECK(terrain.appendMaskedLumaFallbackCasters(renderer,{},suppressed,soil,false,out,8));
    CHECK(out.size()==8);
    for(const auto& c:out){
        CHECK(c.fallbackHeightfieldTile.has_value());
        CHECK(c.fallbackHeightfieldTile->x==b.x&&c.fallbackHeightfieldTile->z==b.z);
        CHECK(c.triangle.a.x>=16.f&&c.triangle.b.x>=16.f&&c.triangle.c.x>=16.f);
    }
    CHECK(!terrain.appendMaskedLumaFallbackCasters(renderer,{},suppressed,soil,false,out,15)&&out.size()==8);
    const std::vector<world::Cell> duplicate{a,a};
    CHECK(!terrain.appendMaskedLumaFallbackCasters(renderer,{},duplicate,soil,false,out,16)&&out.size()==8);
    CHECK(terrain.publishVisible(device,spatial,suppressed,1,ids)==0);
    CHECK(!terrain.lumaFallbackRosterCurrent(visible,soil,0,visual));
    CHECK(terrain.lumaPresentationRevision()!=visual);
    terrain.shutdown(device,spatial);
}

int main() {
    try {
        residentTileRequeuedAfterBriefAbsence();
        snowTerrainPublishesChangedTiles();
        fineSnowContactRebuildsUnchangedCoarseHeight();
        snowVisualVariantsAndBurial();
        snowRefinementUsesPhysicalSeamAndReservations();
        dirtyRecordsCoalescedPerTile();
        collisionPublishStaysTransactional();
        windOverlayNeedsCheckedWrites();
        canopyBucketOvercrowdingDoesNotThrow();
        ecologyFirstSeenAndCursor();
        ecologyInheritance();
        terrainTilesFeedDynamicGi();
        clipmapRosterUsesActualResidentGeometry();
        maskedLumaFallbackUsesActualResidentSelection();
    } catch(const std::exception& e) {
        std::printf("TerraWeave review fixes: FAIL %s\n",e.what());
        return 1;
    }
    std::printf("TerraWeave review fixes: PASS\n");
    return 0;
}
