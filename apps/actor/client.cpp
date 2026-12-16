#include "engine/platform/TemplatesDir.h"
#include <aiverselib/net/Admission.h>
#include "engine/game/GameCore.h"
#include "engine/net/authority/Session.h"
#include "engine/actor/Project.h"
#include "engine/render/CameraBehavior.h"
#include "engine/render/CameraShoulder.h"
#include "LastStandingHud.h"
#include "HostedActorClient.h"
#include "engine/ui/RaceHud.h"
#include "engine/roads/RoadView.h"
#include "engine/net/Udp.h"
#include "engine/net/WebSocket.h"
#include "engine/platform/Platform.h"
#include "apps/client/HostBoot.h"
#include "engine/platform/InputFlow.h"
#include "engine/world/ChunkScene.h"
#include "engine/world/WorldScene.h"
#include "engine/world/TerraWeaveHorizonFrameTimingBridge.h"
#include "engine/platform/ContentReader.h"
#include "engine/render/Renderer3D.h"
#include "engine/render/BakedLighting.h"
#include "engine/render/Prisma.h"
#include "engine/bake/LightmapData.h"
#include "engine/fx/SpectraFxSceneHost.h"
#include "engine/animation/MotionWeave.h"
#include "engine/animation/TraversalPresentation.h"
#include "libraries/include/aiverselib/animation/AnimationCrowdSystems.h"
#include "engine/animation/AnimationBudgetPolicy.h"
#include "libraries/include/aiverselib/animation/AnimationBackendPolicy.h"
#include "libraries/include/aiverselib/animation/AnimationEventDispatch.h"
#include "libraries/include/aiverselib/animation/AnimationAssetLoader.h"
#include "engine/view/ActorAnimationEvents.h"
#include "libraries/include/aiverselib/animation/AnimationPhaseTransfer.h"
#include "engine/render/GeometryScene.h"
#include "engine/view/View.h"
#include "engine/view/VehicleBodyPresentation.h"
#include "engine/platform/Haptics.h"
#include "engine/platform/HapticSources.h"
#include "engine/view/AppearanceAuthoringService.h"
#include "engine/view/AppearanceAssetRegistry.h"
#include "engine/render/RenderDeviceLifetime.h"
#include "engine/render/ImGuiLayer.h"
#include "engine/i18n/Localization.h"
#include "imgui.h"
#include "engine/audio/Audio.h"
#include "engine/platform/EngineDir.h"
#include "engine/view/game/DirectControls.h"   // game::VirtualStick: touch movement
#ifdef DUNGEONREALM_RAID_VIEW
#include "RaidView.h"   // DungeonRealm raid presentation (game checkout client/, engine-migration stage 2)
#include "RaidHudUi.h"  // its HUD on RmlUi (stage 4): ui/hud.rml of the project
#include "engine/ui/UiLayer.h"
#endif
#include <fstream>
#include <unordered_map>
#include <algorithm>
#include <filesystem>
#include <iterator>
#include <chrono>
#include <optional>
#include "HostProject.h"
#include <map>
#include <memory>
#include <cstdlib>
#include <cmath>
#include <cstdio>

#if defined(__ANDROID__) || defined(__EMSCRIPTEN__)
namespace aiverse::gfx { extern uint64_t g_glSpikeDraws, g_glSpikeTriangles; }   // engine/gfx/gl/GfxGL.cpp (spike)
#endif
using namespace aiverse;
namespace ein = aiverse::lib::gameplay::inputflow;
namespace {
render::float3 visual(Vec3 v){return {float(v.x.toDouble()),float(v.y.toDouble()),float(v.z.toDouble())};}
// AIVERSE_RAID_EXTRACT's walk state: one per App, so a project opened later starts its own walk.
struct RaidExtractWalk {
    std::string target,lastMessage;int phase=-1,pause=0,bagBefore=0,logEvery=0;
    float lastX=0,lastZ=0;int still=0,sidestep=0,lootWait=-1,skillTurn=0;
};
struct App {
    Json rules,map,manifest;actor::Config config;
    RaidExtractWalk extractWalk;
    Json hapticsBlock;   // game.json "haptics" (engine/platform/HapticsData.h)
    std::string mapFile;   // the map's file in the project: its baked lighting is "<map>.bake" next to it
    render::BakedLighting baked;
    void loadMapLighting(gfx::Device& device) {
        // Map "lighting": the renderer's sun / sky / fog (indoor maps: a dim sky, no sun).
        const Json& l=map["lighting"];
        auto vec=[&](const char* key,render::float3& v){const Json& a=l[key];if(a.isArray()&&a.size()==3)v={float(a[0].toDouble(v.x)),float(a[1].toDouble(v.y)),float(a[2].toDouble(v.z))};};
        if(l.isObject()){
            vec("sunDir",renderer.lighting.sunDir);vec("sunColor",renderer.lighting.sunColor);vec("skyColor",renderer.lighting.skyColor);
            vec("groundColor",renderer.lighting.groundColor);vec("fogColor",renderer.lighting.fogColor);
            renderer.lighting.sunIntensity=float(l["sunIntensity"].toDouble(renderer.lighting.sunIntensity));
            renderer.lighting.fogDensity=float(l["fogDensity"].toDouble(renderer.lighting.fogDensity));
        }
        // Baked lightmaps / probes (engine/bake, docs/lightbake.md): "<map>.bake/" next to the map file.
        if(mapFile.empty())return;
        const std::string folder=bake::bakeFolderFor(projectPrefix()+mapFile);
        auto read=[](const std::string& p,std::string& out){return platform::readContentFile(p,out);};
        std::string probe,err;bake::LightmapData data;
        if(!read(folder+"/lightmap.json",probe))return;
        if(!bake::loadLightmapData(folder,read,data,err)){std::fprintf(stderr,"baked lighting: %s\n",err.c_str());return;}
        if(baked.upload(device,std::move(data)))renderer.setBakedLighting(&baked);
        std::fprintf(stderr,"baked lighting: %s\n",folder.c_str());
    }
    double lightClock=0;   // presentation time for flicker (not simulation state)
    static float flickerAt(double t,float seed){   // smooth irregular flame flicker in [-1, 1]
        return float(0.55*std::sin(t*7.3+seed*12.9)+0.3*std::sin(t*13.1+seed*4.1)+0.15*std::sin(t*23.7+seed*7.7));
    }
    void addMapLights(world::Cell origin) {
        // Map "lights": [{"pos":[x,y,z],"color":[r,g,b],"radius":r,"intensity":i,"halo":size}] as realtime point lights.
        // "bake": "baked" lights live only in the loaded lightmap / probes, as in the game client; their flame
        // keeps a flickering glow sprite ("halo", world size) so a baked lamp still reads as a light source.
        // Halo brightness is display-space additive. On the phone tier PRISMA runs without the HDR exposure that
        // dims it on PC, so a map can give the phone its own value ("haloAlphaMobile"); default 0.85 both.
        float haloAlpha=float(map["haloAlpha"].toDouble(0.85));
        bool mobileView=false;
#if defined(__ANDROID__) || (defined(__APPLE__) && TARGET_OS_IPHONE)
        mobileView=true;
#endif
        if(const char* m=std::getenv("AIVERSE_RAID_MOBILE_VIEW"))mobileView=*m=='1';
        if(mobileView&&map["haloAlphaMobile"].isNumber())haloAlpha=float(map["haloAlphaMobile"].toDouble(0.85));
        int index=0;
        for(const auto& l:map["lights"].items()){
            const auto p=visual(world::relativeTo(world::worldVector(l["pos"],100000_fx),origin,32));
            const Json& c=l["color"];
            const render::float3 color=c.isArray()&&c.size()==3?render::float3{float(c[0].toDouble(1)),float(c[1].toDouble(1)),float(c[2].toDouble(1))}:render::float3{1,0.6f,0.3f};
            const float halo=float(l["halo"].toDouble(0));
            ++index;
            if(renderer.bakedLighting()&&l.getStr("bake","mixed")=="baked"){
                if(halo>0)renderer.lights.addHalo(p,halo*(1.0f+0.08f*flickerAt(lightClock,float(index))),color,haloAlpha);
                continue;
            }
            render::PointLight light{p,float(l["radius"].toDouble(8)),color,float(l["intensity"].toDouble(1))};
            light.halo=halo;light.key=uint32_t(index);
            renderer.lights.add(light);
        }
    }
    // Map "lantern": the player's carried lamp, the one dynamic light of a lit raid (Art Bible D, item 9):
    // {"color":[r,g,b],"radius":m,"intensity":i,"offset":[right,up,forward],"flicker":0..1}.
    void addLantern(const render::Camera& cam,render::float3 eye) {
        const Json& l=map["lantern"];
        if(!l.isObject())return;
        auto vec=[&](const char* key,render::float3 v){const Json& a=l[key];return a.isArray()&&a.size()==3?render::float3{float(a[0].toDouble(v.x)),float(a[1].toDouble(v.y)),float(a[2].toDouble(v.z))}:v;};
        const render::float3 forward=render::normalize(cam.target-cam.eye());
        const render::float3 right=render::normalize(render::float3{forward.z,0,-forward.x});
        const auto o=vec("offset",{-0.3f,-0.25f,0.45f});
        render::PointLight light{eye+right*(-o.x)+render::float3{0,o.y,0}+render::float3{forward.x,0,forward.z}*o.z,
            float(l["radius"].toDouble(6)),vec("color",{1,0.7f,0.36f}),float(l["intensity"].toDouble(1.5))};
        light.intensity*=1.0f+float(l["flicker"].toDouble(0))*flickerAt(lightClock,0.37f);
#ifdef DUNGEONREALM_RAID_VIEW
        // "clearance": a character closer than this to the lamp would burn out white at point-blank range;
        // the lamp slides back over the hero's shoulder instead (up to "maxPull" metres).
        if(raidView){
            const float clearance=float(l["clearance"].toDouble(2.5));
            const float d=raidView->nearestCharacter(light.pos);
            if(d<clearance){const float pull=std::min(clearance-d,float(l["maxPull"].toDouble(1.2)));
                light.pos=light.pos-render::float3{forward.x,0,forward.z}*pull+render::float3{0,pull*.25f,0};
                // and dims with the square of the remaining distance, down to "closeDim" of its strength
                const float t=std::clamp(d/clearance,0.f,1.f);
                light.intensity*=std::max(float(l["closeDim"].toDouble(.45)),t*t);}
        }
#endif
        light.key=0x4c414e54u;light.rank=100;light.priority=100;   // keeps its per-pixel slot
        renderer.lights.add(light);
    }
    // Map "lampFlicker": {"count":3,"radius":5,"intensity":0.4,"range":24}: the nearest baked lamps (those with a
    // "halo") get a small realtime light whose strength follows the flame flicker, on top of their baked pool.
    void addLampFlicker(render::float3 eye,world::Cell origin) {
        const Json& f=map["lampFlicker"];
        if(!f.isObject()||!renderer.bakedLighting())return;
        const int count=int(f["count"].toDouble(3));const float range=float(f["range"].toDouble(24));
        struct Lamp{float d2;render::float3 p,c;int index;};std::vector<Lamp> lamps;int index=0;
        for(const auto& l:map["lights"].items()){
            ++index;
            if(l.getStr("bake","mixed")!="baked"||l["halo"].toDouble(0)<=0)continue;
            const auto p=visual(world::relativeTo(world::worldVector(l["pos"],100000_fx),origin,32));
            const auto d=p-eye;const float d2=d.x*d.x+d.y*d.y+d.z*d.z;
            if(d2>range*range)continue;
            const Json& c=l["color"];
            lamps.push_back({d2,p,c.isArray()&&c.size()==3?render::float3{float(c[0].toDouble(1)),float(c[1].toDouble(1)),float(c[2].toDouble(1))}:render::float3{1,0.6f,0.3f},index});
        }
        std::sort(lamps.begin(),lamps.end(),[](const Lamp& a,const Lamp& b){return a.d2<b.d2;});
        for(int i=0;i<int(lamps.size())&&i<count;++i){
            const auto& n=lamps[size_t(i)];
            render::PointLight light{n.p,float(f["radius"].toDouble(5)),n.c,
                float(f["intensity"].toDouble(0.4))*(0.5f+0.5f*flickerAt(lightClock,float(n.index)))};
            light.key=0x464c0000u+uint32_t(n.index);light.rank=float(f["intensity"].toDouble(0.4));
            renderer.lights.add(light);
        }
    }
    // Map "ambientFx": [{"effect":"lamp_fire","pos":[x,y,z],"scale":1}]: looping presentation-only particle effects
    // (fx/<name>.json, docs/particles.md) at fixed places: flames, embers, dust in lamp light. An effect runs only
    // within "ambientFxRange" metres of the camera (stopped 4 m further out), so a raid of lamps costs the nearby few.
    fx::ParticleSystem ambientFx;bool ambientFxOn=false;float ambientRange=28;
    struct AmbientFx{int effect=-1;render::float3 pos;float scale=1;fx::FxHandle h;};
    std::vector<AmbientFx> ambient;
    void initAmbientFx(gfx::Device& device) {
        const Json& list=map["ambientFx"];
        // the raid view plays its effects (bolts, hits, auras) on the same system, with or without lamps
        if((!list.isArray()||list.size()==0)&&!map["raid"].isObject())return;
        ambientFx.setFileReader([this](const std::string& p,std::string& out){return platform::readContentFile(projectPrefix()+p,out);});
        ambientFx.setQuality(fx::defaultQualityFor(device,platform::isTouchDevice()));
        if(!ambientFx.init(&device)){std::fprintf(stderr,"ambientFx: %s\n",ambientFx.lastError().c_str());return;}
        ambientRange=float(map["ambientFxRange"].toDouble(28));
        for(const auto& e:list.items()){
            AmbientFx a;a.effect=ambientFx.effect(e.getStr("effect",""));
            const Json& p=e["pos"];
            if(a.effect<0||!p.isArray()||p.size()!=3)continue;
            a.pos={float(p[0].toDouble(0)),float(p[1].toDouble(0)),float(p[2].toDouble(0))};a.scale=float(e["scale"].toDouble(1));
            ambient.push_back(a);
        }
        for(const auto& err:ambientFx.errors())std::fprintf(stderr,"ambientFx: %s\n",err.c_str());
        std::fprintf(stderr,"ambientFx: %zu placed\n",ambient.size());
        ambientFxOn=true;
    }
#ifdef DUNGEONREALM_RAID_VIEW
    // The raid view's effects of this frame (stage 2): one-shots, and loops kept under the view's key to move or stop.
    std::map<std::string,int> raidFxIds;std::map<uint64_t,fx::FxHandle> raidFxLive;
    void raidEffects() {
        std::vector<dungeonrealm::RaidFx> list;raidView->effects(list);
        if(!ambientFxOn)return;
        static const bool log=std::getenv("AIVERSE_RAID_FX_LOG")!=nullptr;
        for(const auto& f:list){
            if(f.op==dungeonrealm::RaidFx::Play){
                auto id=raidFxIds.find(f.effect);
                if(id==raidFxIds.end()){id=raidFxIds.emplace(f.effect,ambientFx.effect(f.effect)).first;
                    for(const auto& err:ambientFx.errors())std::fprintf(stderr,"raid fx %s: %s\n",f.effect.c_str(),err.c_str());
                    ambientFx.clearErrors();}
                if(id->second<0)continue;
                const auto h=ambientFx.play(id->second,f.pos,f.dir,f.scale);
                if(f.key)raidFxLive[f.key]=h;
                if(log)std::fprintf(stderr,"raid-fx play %s at %.2f %.2f %.2f\n",f.effect.c_str(),f.pos.x,f.pos.y,f.pos.z);
            } else if(auto it=raidFxLive.find(f.key);it!=raidFxLive.end()){
                if(f.op==dungeonrealm::RaidFx::Move)ambientFx.move(it->second,f.pos,f.dir);
                else {ambientFx.stop(it->second);raidFxLive.erase(it);}
            }
        }
    }
#endif
    void updateAmbientFx(const render::Camera& cam,float dt,int width,int height) {
        if(!ambientFxOn)return;
        const auto eye=cam.eye();const float on=ambientRange*ambientRange,off=(ambientRange+4)*(ambientRange+4);
        for(auto& a:ambient){
            const auto d=a.pos-eye;const float d2=d.x*d.x+d.y*d.y+d.z*d.z;
            const bool playing=ambientFx.playing(a.h);
            if(!playing&&d2<on)a.h=ambientFx.play(a.effect,a.pos,{0,1,0},a.scale);
            else if(playing&&d2>off)ambientFx.stop(a.h);
        }
        ambientFx.setLightDir(renderer.lighting.sunDir);
        ambientFx.setView(cam,renderer.viewProj(),width,height);
        ambientFx.update(std::clamp(dt,0.0f,0.1f));
    }
    // Map / game "postfx" (PRISMA, docs/prisma.md): tone curve, grade, vignette, bloom; quality by device.
    render::Prisma prisma;bool prismaOn=false;
    void initPostFx(gfx::Device& device) {
        if(!manifest.has("postfx")&&!map.has("postfx"))return;
        if(!prisma.init(device)){std::fprintf(stderr,"postfx: PRISMA init failed\n");return;}
        std::vector<std::string> issues;prisma.configure(manifest["postfx"],map["postfx"],&issues);
        for(const auto& i:issues)std::fprintf(stderr,"[prisma] %s\n",i.c_str());
        prisma.setQuality(render::Prisma::defaultQualityFor(device,platform::isTouchDevice()));
        prismaOn=true;
    }
    std::unique_ptr<net::authority::Server> server;
    std::unique_ptr<net::authority::Client> client;
#ifndef __EMSCRIPTEN__
    net::UdpListener udp;net::WsListener ws;
#endif
    struct RotatedBox{Vec3 center{},half{};Real yaw{};};
    std::vector<RotatedBox> rotatedBoxes;   // map colliders with "yaw": drawn as oriented boxes (collision holds their triangles)
    world::SpatialWorld geometry;world::ChunkScene chunks;std::unique_ptr<world::WorldScene> streamedScene;std::string projectRoot;
    // Packaged mobile / web clients read the project from the content root (projectRoot is empty there).
    std::string projectPrefix() const {return projectRoot.empty()?std::string():projectRoot+"/";}
    terraweave::HorizonFrameTimingBridge horizonFrameTiming; // optional, native stream QoS
    platform::ContentReader contentReader;
    render::GeometryScene staticGeometry;
    roads::RoadView roads;bool hasRoads=false;   // map "roadNetwork": the shared spline road view (engine/roads, docs/roads.md)
    render::Renderer3D renderer;render::ImGuiLayer gui;render::Mesh cube;
    fx::SpectraFxSceneHost fxScene;
    // Shared data-driven entity effects: rule per selector set, and the last
    // shot/hit counters per character life to turn them into cues.
    std::unordered_map<std::string,int> fxRules;
    struct FxCounters {uint32_t life=0,shots=0;int32_t health=0;};
    std::unordered_map<uint8_t,FxCounters> fxCounters;
    int fxRule(std::vector<std::string> selectors) {
        std::string key;for(const auto& s:selectors){key+=s;key+='|';}
        const auto it=fxRules.find(key);
        if(it!=fxRules.end())return it->second;
        const int rule=fxScene.entities().rule(selectors);
        fxRules.emplace(key,rule);
        return rule;
    }
    // Presents characters, vehicles and projectiles of the snapshot to the
    // shared SpectraFxEntityEffects; game code declares nothing here.
    void presentEntityEffects(float dt,const actor::CharacterSnapshot& local,world::Cell origin) {
        auto& fxe=fxScene.entities();
        if(!fxe.enabled())return;
        const auto at=[&](Vec3 p){return visual(world::relativeTo(p,origin,32));};
        const auto heading=[](Real yaw){const float a=float(yaw.toDouble())*6.28318530718f;return render::float3{std::sin(a),0,std::cos(a)};};
        fxe.beginFrame(dt);
        const auto& snap=client->snapshot();
        for(const auto& snapshotCharacter:snap.characters) {
            const auto& c=snapshotCharacter.slot==local.slot?local:snapshotCharacter;
            const uint64_t id=(uint64_t(1)<<40)|(uint64_t(c.slot)<<32)|c.life;
            const int rule=fxRule({"*","actor",c.slot==local.slot?"player:local":"player:remote",
                                   "team:"+std::to_string(c.team),"weapon:"+std::to_string(c.weaponIndex)});
            fx::SpectraFxEntityEffects::Pose pose{at(c.pos),heading(c.yaw)};
            fxe.entity(id,rule,pose,c.health>0,std::clamp(float(c.health)/100.0f,0.0f,1.0f));
            auto& counters=fxCounters[c.slot];
            if(counters.life==c.life) {
                if(c.shots>counters.shots) {
                    fx::SpectraFxEntityEffects::Pose muzzle=pose;
                    muzzle.position=muzzle.position+render::float3{0,1.5f,0};
                    fxe.cue(id,"fired",muzzle);
                    fxe.cueAt(fxRule({"weapon:"+std::to_string(c.weaponIndex)}),"fired",muzzle);
                }
                if(c.health<counters.health) fxe.cue(id,"hit",pose);   // it was hit
            }
            counters={c.life,c.shots,c.health};
        }
        for(const auto& v:snap.vehicles)
            fxe.entity((uint64_t(2)<<40)|v.id,fxRule({"*","vehicle"}),{at(v.pos),heading(v.yaw)},
                       v.health>0,std::clamp(float(v.health)/500.0f,0.0f,1.0f));
        for(const auto& p:snap.projectiles) {
            const auto velocity=visual(p.velocity);
            fxe.entity((uint64_t(3)<<40)|p.id,
                       fxRule({"*","projectile","projectile:"+std::to_string(p.kind),
                               "weapon:"+std::to_string(p.weapon)}),
                       {at(p.pos),render::length(velocity)>1e-4f?render::normalize(velocity):render::float3{0,0,1}});
        }
        fxe.endFrame();
        static const bool debug=std::getenv("AIVERSE_FX_DEBUG")!=nullptr;
        static int frames=0;
        if(debug && ++frames%60==0) {
            const auto& es=fxe.stats();
            const auto* playback=fxScene.playback();
            const auto backend=playback?playback->backendSnapshot():fx::SpectraFxHybridPlayback::BackendSnapshot{};
            std::fprintf(stderr,"[spectrafx-entities] entities=%zu attached=%zu spawned=%llu died=%llu "
                         "cues=%llu cpuPlays=%llu gpuPlays=%llu missing=%llu gpu=%zu cpuTwin=%zu\n",
                         es.entities,es.liveAttachments,(unsigned long long)es.spawned,
                         (unsigned long long)es.died,(unsigned long long)es.cues,
                         (unsigned long long)es.cpuPlays,(unsigned long long)es.gpuPlays,
                         (unsigned long long)es.missingEffects,backend.dedicatedGpu,backend.dedicatedCpuTwin);
            if(playback) {
                const auto& ps=playback->stats();
                std::fprintf(stderr,"[spectrafx-playback] played=%llu moved=%llu failed=%llu refused=%llu missing=%llu slots=%llu\n",
                    (unsigned long long)ps.played,(unsigned long long)ps.moved,(unsigned long long)ps.failed,
                    (unsigned long long)ps.refused,(unsigned long long)ps.missing,(unsigned long long)playback->usedGpuSlots());
            }
            const auto& cpuStats=fxScene.particles().stats();
            std::fprintf(stderr,"[spectrafx-cpu] particles=%d culled=%d drawn=%d\n",
                         cpuStats.particles,cpuStats.culled,cpuStats.drawn);
            for(const auto& c:snap.characters) {
                const auto p=at(c.pos);
                std::fprintf(stderr,"[spectrafx-pose] slot=%u local=%d health=%d pos=%.2f,%.2f,%.2f\n",
                             unsigned(c.slot),c.slot==local.slot?1:0,int(c.health),p.x,p.y,p.z);
            }
        }
    }
    world::Cell fxOrigin{};
    bool fxOriginValid=false;
    // One explicit generation for this FPS host/device lifetime. Do not
    // retire it until the character, scene and renderer GPU owners stop.
    std::unique_ptr<render::RenderDeviceLifetime> gpuLifetime;
    // Universal engine View receives generic renderer packets from FPS.
    // Server/net/player semantics remain entirely in this host adapter.
    ::aiverse::View genericSceneView;
    void drawSceneMesh(const render::mat4& world,render::float4 color,
                       uint32_t flags=0) {
        ::aiverse::view::MeshObject packet;
        packet.mesh=&cube;
        packet.world=world;
        packet.color=color;
        packet.flags=flags;
        genericSceneView.submitMesh(renderer,packet);
    }
    // Client-only visual ECS: never add float poses to the authoritative FPS Simulation.
    World characterPresentation;
    std::unique_ptr<render::Model> characterModel;
    std::shared_ptr<const render::AnimationGraph> characterGraph;
    ::aiverse::view::AppearanceAssetRegistry characterAppearanceRegistry;
    ::aiverse::view::AppearanceAssetRegistry::Snapshot characterAppearance;
    std::map<uint8_t,Entity> characterEntities;
    using Traversal=lib::animation::TraversalPresentation;
    Traversal localTraversal;
    uint32_t traversalLife=0;
    std::map<uint8_t,uint32_t> characterLives;
    std::map<uint8_t,actor::view::ReplicatedAnimationActions> characterActions;
    std::map<std::string,std::shared_ptr<const motionweave::MontageDefinition>> characterMontages;
    float characterScale=1.f,characterHeightOffset=0.f;
    bool characterBakedCrowd=false,characterBakeAvailable=false;
    bool characterAnimationStatsEnabled=false;
    motionweave::AnimationBackendPreference backendPreference=
        motionweave::AnimationBackendPreference::Auto;
    motionweave::AnimationBackendOptions backendOptions{};
    std::unique_ptr<motionweave::MotionWeaveScheduler> characterScheduler;
    motionweave::MotionWeaveScheduleStats lastAnimationStats{};
    std::filesystem::path characterGraphFile;
#ifdef DUNGEONREALM_RAID_VIEW
    // Map "raid": the raid library runs in the client as the offline transport; the actor simulation only
    // keeps the host's collision and streaming. Characters, camera and HUD follow the raid's snapshots.
    std::unique_ptr<dungeonrealm::RaidView> raidView;
    double raidAccumulated=0;float raidAlpha=0;
    bool raidAttackQueued=false,raidInteractQueued=false,raidSkillQueued=false;
    // Stage 4: the raid HUD is an RmlUi document over the 3D view; on a touch device it also lays out the
    // touch controls, which are hit-tested here against the document's boxes (RaidHudUi::touchButton).
    std::unique_ptr<ui::UiLayer> raidUi;
    std::unique_ptr<dungeonrealm::RaidHudUi> raidHud;
    int raidSkillSlot=0;bool raidTechniqueQueued=false,raidSwapQueued=false,raidTouchBlock=false;
    int64_t raidBlockFinger=-1;
    // Stage 4, part 2: the screens over the HUD (RaidHudUi: pause menu, map, bag, results). While one is open the
    // hero gets no commands, the pointer and every touch go to the document; offline the pause menu stops the raid.
    dungeonrealm::RaidScreen raidScreenSeen=dungeonrealm::RaidScreen::None;
    std::string raidDrop;          // the bag's drop: a carried item's id for the next command
    bool raidLeft=false;           // the hero left the raid from the pause menu (the raid is not stepped any more)
    Json raidRules;                // the map's "raid" block: "В лагерь" opens the raid again from it
    float raidBaseSensitivity=0;   // the map's look sensitivity; the settings scale it
    dungeonrealm::RaidSettings raidApplied{0,0,-1};   // fov -1: apply on the first frame
    // AIVERSE_RAID_UI="<frame>:key:<Esc|M|Tab|I>;<frame>:click:<element id>;<frame>:tap:<element id>;...": scripted
    // presses through the same event path as a player's (screenshots of every screen, the leave and drop checks).
    // "t<tick>:..." waits for that raid tick instead of a frame.
    void raidUiScript() {
        static std::vector<std::tuple<int,std::string,std::string>> steps;static std::vector<bool> fired;
        static bool parsed=false;static int frameNo=0;
        if(!parsed){parsed=true;
            if(const char* env=std::getenv("AIVERSE_RAID_UI"))
                for(std::string rest=env;!rest.empty();) {
                    const size_t semi=rest.find(';');const std::string item=rest.substr(0,semi);
                    rest=semi==std::string::npos?"":rest.substr(semi+1);
                    const size_t a=item.find(':'),b=item.find(':',a+1);
                    // a tick step is stored negative
                    if(a!=std::string::npos&&b!=std::string::npos)steps.emplace_back(item[0]=='t'?-std::atoi(item.c_str()+1):std::atoi(item.c_str()),
                        item.substr(a+1,b-a-1),item.substr(b+1));
                }
            fired.assign(steps.size(),false);}
        ++frameNo;
        if(steps.empty())return;
        const int tick=raidView->hud().tick;
        using E=platform::EventType;using K=platform::Key;
        for(size_t i=0;i<steps.size();++i) {
            const auto& [at,kind,arg]=steps[i];
            if(fired[i]||(at>=0?at!=frameNo:tick<-at))continue;
            fired[i]=true;
            std::fprintf(stderr,"raid-ui-script frame %d tick %d %s %s\n",frameNo,tick,kind.c_str(),arg.c_str());
            platform::Event e{};
            if(kind=="key") {
                e.type=E::KeyDown;e.key=arg=="Esc"?K::Escape:arg=="M"?K::M:arg=="Tab"?K::Tab:arg=="I"?K::I:K::Unknown;
                event(e);
            }else if(kind=="click"||kind=="tap") {
                float x=0,y=0,r=0;
                if(!raidHud||!raidHud->element(arg,x,y,r)){std::fprintf(stderr,"raid-ui-script: no element %s\n",arg.c_str());continue;}
                std::fprintf(stderr,"raid-ui-script element %s at %.0f %.0f r %.0f (framebuffer px)\n",arg.c_str(),x,y,r);
                const float sx=float(platform::framebufferWidth())/std::max(1.f,float(platform::windowWidth()));
                const float sy=float(platform::framebufferHeight())/std::max(1.f,float(platform::windowHeight()));
                if(kind=="click"){const float d=std::max(0.01f,platform::dpiScale());e.x=x/d;e.y=y/d;
                    e.type=E::MouseMove;event(e);e.button=0;e.type=E::MouseDown;event(e);e.type=E::MouseUp;event(e);}
                else{e.x=x/sx;e.y=y/sy;e.touchId=77;e.type=E::TouchBegin;event(e);e.type=E::TouchEnd;event(e);}
            }
        }
    }
    void raidKeyLog(const char* what){std::fprintf(stderr,"raid-key %s screen %d\n",what,int(raidHud?raidHud->screen():dungeonrealm::RaidScreen::None));}
    // Once a frame: the open screen's pointer and touches, the buttons that need the host, the settings.
    void raidScreens(gfx::Device& device) {
        using S=dungeonrealm::RaidScreen;
        const S now=raidHud->screen();
        if(now!=raidScreenSeen) {
            if(now!=S::None) {   // let go of everything held: the hero stands while a screen is open
                platform::setPointerLock(false);inputAdapter.focusLost();
                fireHeld=fireQueued=jumpQueued=aimHeld=false;input.buttons=0;
                touchMove.cancel();lookFinger=attackFinger=raidBlockFinger=-1;touchAttack=raidTouchBlock=false;
                raidHud->setPressed("attack",false);raidHud->setPressed("block",false);raidHud->setStick(false,0,0);
                raidAttackQueued=raidInteractQueued=raidSkillQueued=raidTechniqueQueued=raidSwapQueued=false;raidSkillSlot=0;
            }else if(!touchMode)platform::setPointerLock(true);
            raidScreenSeen=now;
        }
        for(std::string a=raidHud->takeAction();!a.empty();a=raidHud->takeAction()) {
            std::fprintf(stderr,"raid-action %s\n",a.c_str());
            if(a=="leave"){raidView->leave();raidLeft=true;}
            else if(a.rfind("drop:",0)==0)raidDrop=a.substr(5);
            else if(a=="camp") {   // "В лагерь": no camp yet, the raid starts again
                const std::string prefix=projectPrefix();
                raidView->release(device);raidView.reset();
                raidView=dungeonrealm::RaidView::open(device,prefix,raidRules,
                    [](const std::string& path,std::string& text){return platform::readContentFile(path,text);});
                raidHud->reset();raidLeft=false;raidAccumulated=0;raidDrop.clear();
                std::fprintf(stderr,"raid-restart %s\n",raidView?"ok":"failed");
                if(!raidView)return;
            }
        }
        if(raidBaseSensitivity<=0) {   // the map's own look: the settings start from it
            raidBaseSensitivity=look.settings.sensitivity;
            auto start=raidHud->settings();start.fov=std::round(look.settings.fovY/0.0174532925f);raidHud->setSettings(start);
        }
        const auto& set=raidHud->settings();
        if(set.look!=raidApplied.look||set.fov!=raidApplied.fov||set.volume!=raidApplied.volume||raidApplied.fov<0) {
            look.settings.sensitivity=raidBaseSensitivity*set.look;
            look.settings.fovY=set.fov*0.0174532925f;
            audio.setMasterVolume(set.volume);
            raidApplied=set;
            std::fprintf(stderr,"raid-settings look %.2f volume %.2f fov %.0f\n",set.look,set.volume,set.fov);
        }
    }
    bool raidTouch(const platform::Event& e) {
        using E=platform::EventType;using S=dungeonrealm::RaidScreen;
        if(!raidHud||!raidHud->phone())return false;
        // touch points are logical; the document works in framebuffer pixels
        const float sx=float(platform::framebufferWidth())/std::max(1.f,float(platform::windowWidth()));
        const float sy=float(platform::framebufferHeight())/std::max(1.f,float(platform::windowHeight()));
        if(raidHud->screen()!=S::None) {   // a screen is open: every touch is the document's (UiLayer scales by dpiScale)
            if(raidUi){platform::Event u=e;const float d=std::max(0.01f,platform::dpiScale());u.x=e.x*sx/d;u.y=e.y*sy/d;raidUi->handleEvent(u);}
            if(e.type==E::TouchBegin)std::fprintf(stderr,"raid-touch ui %.0f %.0f\n",e.x*sx,e.y*sy);
            return true;
        }
        auto hit=[&](const char* name){float x=0,y=0,r=0;
            const bool in=raidHud->touchButton(name,x,y,r)&&(e.x*sx-x)*(e.x*sx-x)+(e.y*sy-y)*(e.y*sy-y)<=r*r*1.1f;
            if(in)std::fprintf(stderr,"raid-touch %s\n",name);   // the emulator tap checks read these back
            return in;};
        if(e.type==E::TouchBegin) {
            if(hit("attack")){attackFinger=e.touchId;touchAttack=true;raidAttackQueued=true;raidHud->setPressed("attack",true);return true;}
            if(hit("block")){raidBlockFinger=e.touchId;raidTouchBlock=true;raidHud->setPressed("block",true);return true;}
            if(hit("skill1")){raidSkillSlot=1;return true;}
            if(hit("skill2")){raidSkillSlot=2;return true;}
            if(hit("skill3")){raidSkillSlot=3;return true;}
            if(hit("technique")){raidTechniqueQueued=true;return true;}
            if(hit("swap")){raidSwapQueued=true;return true;}
            if(hit("use")){raidInteractQueued=true;return true;}
            if(hit("menu")){raidHud->open(S::Pause);return true;}
            if(hit("bag")){raidHud->toggle(S::Bag);return true;}
            if(hit("compass")){raidHud->toggle(S::Map);return true;}
        }else if(e.type==E::TouchEnd||e.type==E::TouchCancel) {
            if(e.touchId==attackFinger){attackFinger=-1;touchAttack=false;raidHud->setPressed("attack",false);return true;}
            if(e.touchId==raidBlockFinger){raidBlockFinger=-1;raidTouchBlock=false;raidHud->setPressed("block",false);return true;}
        }
        return false;
    }
#endif
    std::filesystem::file_time_type characterGraphStamp{};
    bool characterGraphHasStamp=false;
    unsigned animationReloadFrame=0;
    i18n::Localization lang;
    ein::InputFlow actions;
    platform::InputFlowAdapter inputAdapter{actions};
    platform::inputflow_config::UserProfiles userProfiles;
    ein::InputFlow projectActions;
    bool settingsOpen=false;
    std::string rebindContext, settingsError;
    std::uint64_t rebindMapping=0;
    ein::RebindPolicy rebindPolicy=ein::RebindPolicy::Swap;
    actor::Input input;
    bool fireHeld=false,fireQueued=false,jumpQueued=false,aimHeld=false,prone=false;uint32_t buySelection=0;
    audio::AudioEngine audio;double stepSound=0,viewTime=0;uint32_t lastReload=0;
    std::map<uint8_t,std::pair<uint32_t,uint32_t>> heardShots;
    uint32_t shownShots=0,shownHits=0,shownLife=0;
    double flash=0,hitFlash=0;
    double accumulated=0;bool listen=false;
    render::CameraLook look;render::CameraChaseSettings chase;
    render::CameraShoulder shoulder;
    uint32_t shoulderLife=0;
    // Touch (phones, tablets): floating move stick on the left half, look drag on the right half,
    // attack and jump buttons in the bottom-right corner. A touch session needs no pointer lock.
    bool touchMode=platform::isTouchDevice();
    game::VirtualStick touchMove;
    int64_t lookFinger=-1,attackFinger=-1;float lookX=0,lookY=0;bool touchAttack=false;
    struct TouchButton{float x,y,r;};
    TouchButton attackButton() const {float w=float(platform::windowWidth()),h=float(platform::windowHeight());return {w-96,h-110,56};}
    TouchButton jumpButton() const {float w=float(platform::windowWidth()),h=float(platform::windowHeight());return {w-210,h-70,40};}
    static bool inside(const TouchButton& b,float x,float y){return (x-b.x)*(x-b.x)+(y-b.y)*(y-b.y)<=b.r*b.r;}
    void touchEvent(const platform::Event& e) {
        using E=platform::EventType;
        const float w=float(platform::windowWidth()),h=float(platform::windowHeight());
#ifdef DUNGEONREALM_RAID_VIEW
        if(raidTouch(e))return;
        if(raidHud&&raidHud->phone()&&e.type==E::TouchBegin) {   // the raid has its own buttons: no jump, no old attack
            if(touchMove.begin(e.touchId,e.x,e.y,w,h))return;
            if(lookFinger==-1&&e.x>=w*0.4f){lookFinger=e.touchId;lookX=e.x;lookY=e.y;}
            return;
        }
#endif
        if(e.type==E::TouchBegin) {
            if(inside(attackButton(),e.x,e.y)){attackFinger=e.touchId;touchAttack=true;fireQueued=true;return;}
            if(inside(jumpButton(),e.x,e.y)){jumpQueued=true;return;}
            if(touchMove.begin(e.touchId,e.x,e.y,w,h))return;
            if(lookFinger==-1&&e.x>=w*0.4f){lookFinger=e.touchId;lookX=e.x;lookY=e.y;}
        }else if(e.type==E::TouchMove) {
            touchMove.move(e.touchId,e.x,e.y);
            if(e.touchId==lookFinger){look.motion((e.x-lookX)*2.5f,(e.y-lookY)*2.5f,aimHeld);lookX=e.x;lookY=e.y;}   // sensitivity: raid settings
        }else{
            touchMove.end(e.touchId);
            if(e.touchId==lookFinger)lookFinger=-1;
            if(e.touchId==attackFinger){attackFinger=-1;touchAttack=false;}
        }
    }
    net::authority::Snapshot previousSnapshot,received;uint32_t lastSnapshotTick=0;double snapshotAge=0;

    // Data-driven semantic mapping: games may replace this context with their own JSON assets.
    // These defaults reproduce the reference FPS controls; the network command layout is unchanged.
    void configureInput() {
        std::string error;
        if(!platform::inputflow_config::installAsset(actions,platform::inputflow_presets::characterReference(),&error))
            throw std::runtime_error("FPS InputFlow preset: "+error);
    }

    void loadInputConfig() {
        namespace cfg=platform::inputflow_config;
        std::string text,error;
        // A project asset is a complete mapping scheme. Never store authored
        // keys inside the OS user profile.
        if(platform::readContentFile(projectPrefix()+"input/actions.json",text)){
            try{
                cfg::Asset asset;
                if(!cfg::readAsset(Json::parse(text),asset,&error) ||
                   !cfg::installAsset(actions,asset,&error))
                    std::fprintf(stderr,"InputFlow asset ignored: %s\n",error.c_str());
            }catch(const std::exception& ex){
                std::fprintf(stderr,"InputFlow asset ignored: %s\n",ex.what());
            }
        }
        projectActions=actions; // reloading player settings must preserve project defaults
        userProfiles.setScope(platform::userDataDir(),projectRoot);
        if(!userProfiles.load(0,actions,&error))
            std::fprintf(stderr,"InputFlow profile ignored: %s\n",error.c_str());
        configureHaptics();
    }
    // Haptic feedback (engine/platform/Haptics.h): project rules + the player's preference from the InputFlow
    // profile. Sources are presentation copies: the local character's health / shots and, with a local
    // authority, the driven vehicle's step telemetry. Never feeds the simulation.
    platform::haptics::PlayerTracker hapticPlayer;
    platform::haptics::VehicleTracker hapticVehicle;
    uint32_t hapticVehicleId=0,hapticVehicleTick=0;double hapticVehicleDt=0;
    void configureHaptics() {
        namespace hp=platform::haptics;
        hp::Config config=hp::defaultConfig();std::string error;
        if(hapticsBlock.isObject()&&!hp::parseConfig(hapticsBlock,config,&error)){
            std::fprintf(stderr,"game.json haptics: %s (built-in defaults used)\n",error.c_str());
            config=hp::defaultConfig();
        }
        hp::system().configure(config);
        hp::system().setSettings(userProfiles.hapticSettings(0));
    }
    void presentHaptics(double dt,const actor::CharacterSnapshot& actor) {
        namespace hp=platform::haptics;
        std::vector<hp::SourceEvent> events;
        hapticPlayer.update(actor.health,actor.shots,actor.life,events);
        const lib::mechanics::VehicleTelemetry* telemetry=nullptr;uint32_t tick=0;
        if(server&&actor.vehicle){
            const Simulation& sim=server->simulation();
            const Entity e=server->module().vehicleEntity(sim,actor.vehicle);
            if(e.valid())telemetry=server->module().vehicleTelemetry(e);
            tick=sim.tick();
        }
        if(!telemetry){hapticVehicle.reset();hapticVehicleId=0;hapticVehicleDt=0;}
        else {
            if(hapticVehicleId!=actor.vehicle){hapticVehicle.reset();hapticVehicleId=actor.vehicle;hapticVehicleDt=0;hapticVehicleTick=tick;}
            hapticVehicleDt+=dt;
            if(tick!=hapticVehicleTick){   // telemetry changes once per tick: rates over the time since the last one
                hapticVehicle.update(*telemetry,float(hapticVehicleDt),events);
                hapticVehicleTick=tick;hapticVehicleDt=0;
            }
        }
        for(const auto& e:events)hp::system().trigger(e.event,e.magnitude);
        hp::system().update(float(dt));
    }
    void drawHapticSettings() {
        namespace hp=platform::haptics;
        hp::Settings s=hp::system().settings();
        bool save=false;
        save|=ImGui::Checkbox("Vibration",&s.enabled);ImGui::SameLine();
        save|=ImGui::Checkbox("Gamepad",&s.gamepad);ImGui::SameLine();
        save|=ImGui::Checkbox("Phone",&s.phone);
        if(ImGui::SliderFloat("Vibration strength",&s.strength,0.0f,2.0f,"%.2f"))hp::system().setSettings(s);
        save|=ImGui::IsItemDeactivatedAfterEdit();
        if(save){
            hp::system().setSettings(s);
            if(userProfiles.setHaptics(0,s,&settingsError)){settingsError.clear();platform::syncUserData();}
        }
    }
    // One transactional path for both single-player FPS and future couch co-op.
    bool rebindInput(const std::string& context,std::uint64_t id,ein::Control control,
                     ein::RebindPolicy policy) {
        return userProfiles.rebind(0,actions,context,id,control,policy,&settingsError);
    }
    // Presentation-only in-game rebinding. Authored actions.json is never changed by players.
    void drawInputSettings() {
        if(!settingsOpen)return;
        ImGui::SetNextWindowSize({600,570},ImGuiCond_FirstUseEver);
        if(!ImGui::Begin("InputFlow Settings (F10)",&settingsOpen)){
            ImGui::End();return;
        }
        ImGui::TextWrapped("Click Rebind, then press a keyboard key or mouse/gamepad button. "
                           "Overrides are saved per player and project; Escape cancels capture.");
        if(ImGui::Button("Resume (click viewport to capture mouse)")){
            settingsOpen=false;rebindMapping=0;
        }
        ImGui::SameLine();
        if(ImGui::Button("Restore project defaults")){
            if(userProfiles.reset(0,actions,projectActions,&settingsError)){
                settingsError.clear();
                rebindMapping=0;
                platform::syncUserData();
            }
        }
        int policy=int(rebindPolicy);
        if(ImGui::Combo("Binding conflicts",&policy,
                        "Allow duplicate\0Reject duplicate\0Swap keys\0\0"))
            rebindPolicy=ein::RebindPolicy(policy);
        drawHapticSettings();
        if(!settingsError.empty())ImGui::TextWrapped("Input: %s",settingsError.c_str());
        const auto conflicts=actions.conflicts();
        if(!conflicts.empty() && ImGui::CollapsingHeader("Detected conflicts")) {
            for(const auto& c:conflicts) {
                ImGui::TextWrapped("%s:%s / %s:%s %s",c.higherContext.c_str(),
                    c.higherAction.c_str(),c.lowerContext.c_str(),
                    c.lowerAction.c_str(),c.shadowed?"(shadowed)":"(shared)");
            }
        }
        ImGui::Separator();
        if(ImGui::BeginChild("##bindings")) {
            for(const auto& name:actions.registeredContexts()) {
                const auto* context=actions.context(name);
                if(!context)continue;
                const std::string header=name+(actions.isContextActive(name)?" (active)":" (inactive)");
                if(!ImGui::CollapsingHeader(header.c_str(),ImGuiTreeNodeFlags_DefaultOpen))continue;
                for(const auto& mapping:context->mappings) {
                    ImGui::PushID(name.c_str());
                    ImGui::PushID(int(mapping.id)); // stable mapping id for runtime profile
                    const auto binding=platform::inputflow_config::detail::writeControl(mapping.control).dump(0);
                    ImGui::Text("%s  %s",mapping.action.c_str(),binding.c_str());
                    ImGui::SameLine();
                    if(ImGui::SmallButton("Rebind")){
                        rebindContext=name;rebindMapping=mapping.id;settingsError.clear();
                    }
                    if(rebindMapping==mapping.id&&rebindContext==name) {
                        ImGui::TextDisabled("Waiting for key / mouse / gamepad...");
                    }
                    for(const auto& sibling:context->mappings)
                        if(sibling.id!=mapping.id&&sibling.control==mapping.control)
                            ImGui::TextDisabled("Conflict: another action uses this control.");
                    ImGui::PopID();
                    ImGui::PopID();
                }
            }
        }
        ImGui::EndChild();
        ImGui::End();
        if(!settingsOpen)rebindMapping=0;
    }
    bool finishRebind(ein::Control control){
        if(!rebindMapping)return false;
        const bool ok=rebindInput(rebindContext,rebindMapping,control,rebindPolicy);
        rebindMapping=0;rebindContext.clear();
        return ok;
    }
    void init(gfx::Device& device) {
        gpuLifetime=std::make_unique<render::RenderDeviceLifetime>(device);
        configureInput();
        loadInputConfig();
        renderer.setGpuDeviceLease(gpuLifetime->lease());
        // LENS camera blocks (CameraBehavior.h, presets in CameraPresets.h): rules "camera", the map's on top.
        const auto cameraBlock=[&](const char* key){
            Json block=render::resolveCameraPreset(rules["camera"][key]);
            if(!block.isObject())block=Json::object();
            const Json mapCameraBlock=render::resolveCameraPreset(map["camera"][key]);
            for(const auto& [k,v]:mapCameraBlock.members())block.set(k,v);
            return block;};
        look.settings=render::cameraLookFrom(cameraBlock("firstPerson"));
        chase=render::cameraChaseFrom(cameraBlock("chase"));
        shoulder=render::CameraShoulder::from(cameraBlock("shoulder"));
        renderer.init(device);renderer.setShadowQuality(render::ShadowQuality::Low);
        // Map "lighting.shadows": "off" for sunless interiors whose shadows are baked (saves the sun shadow pass).
        if(const std::string q=map["lighting"].getStr("shadows","");!q.empty()){
            renderer.setShadowQuality(q=="off"?render::ShadowQuality::Off:q=="medium"?render::ShadowQuality::Medium:
                                      q=="high"?render::ShadowQuality::High:render::ShadowQuality::Low);}
        loadMapLighting(device);
        initPostFx(device);
        if(!fxScene.init(device,
             [this](const std::string& p,std::string& out) {
                 return platform::readContentFile(projectPrefix()+p,out);
             },projectPrefix())) {
            std::fprintf(stderr,"SpectraFX FPS scene: %s\n",
                         fxScene.lastError().c_str());
        }
        // Data-declared entity effects (rules/map "spectraFx", inline
        // "spectraFx" on rules fps.weapons -> selector "weapon:<index>").
        initAmbientFx(device);
        if(!fxScene.configureEntityEffects(rules,map,
               {{"weapon:",&rules["actor"]["weapons"],"id"}}))
            std::fprintf(stderr,"SpectraFX entity effects: %s\n",
                         fxScene.lastError().c_str());
        if (const auto file=map.getStr("geometryScene"); !file.empty()) {
            auto reader=[&](const std::string& path,std::string& text){return platform::readContentFile(projectPrefix()+path,text);};
            std::string text;if(!reader(file,text))throw std::runtime_error("geometryScene: file not found: "+file);
            const auto loadStart=std::chrono::steady_clock::now();
            staticGeometry.load(device,Json::parse(text),reader);
            std::fprintf(stderr,"[load] geometryScene %.2f s\n",std::chrono::duration<double>(std::chrono::steady_clock::now()-loadStart).count());
        }
        if(map["roadNetwork"].isObject()) {   // the same spline roads as every other client (rules "roadTypes": cellMeters 1 on a metre map)
            roads.init(device,rules["roadTypes"],[this](const std::string& path,std::string& text){return platform::readContentFile(projectPrefix()+path,text);});
            roads.setMap(map);hasRoads=true;
        }
        gui.init(device,"engine/assets/fonts/ui.ttf",17);
        render::MeshBuilder builder;builder.color(render::rgba(255,255,255)).box({0,0.5f,0},{1,1,1});cube=builder.upload(device);
        loadAnimatedCharacter(device);
#ifdef DUNGEONREALM_RAID_VIEW
        if(map["raid"].isObject()){
            const auto raidStart=std::chrono::steady_clock::now();
            raidRules=map["raid"];
            raidView=dungeonrealm::RaidView::open(device,projectPrefix(),map["raid"],
                [](const std::string& path,std::string& text){return platform::readContentFile(path,text);});
            std::fprintf(stderr,"[load] raid view %s %.2f s\n",raidView?"on":"off",
                std::chrono::duration<double>(std::chrono::steady_clock::now()-raidStart).count());
            const char* hudEnv=std::getenv("AIVERSE_RAID_HUD");   // "off": no HUD at all (frame-time baseline)
            if(raidView&&!(hudEnv&&std::string(hudEnv)=="off")){
                // engine/... stays an engine path; everything else is the project's (ui/hud.rml, fonts/ui.ttf)
                const std::string prefix=projectPrefix();
                auto read=[prefix](const std::string& path,std::string& out){
                    return path.rfind("engine/",0)==0?platform::readContentFile(path,out):platform::readContentFile(prefix+path,out);};
                raidUi=std::make_unique<ui::UiLayer>();
                raidHud=std::make_unique<dungeonrealm::RaidHudUi>();
                const bool phone=platform::isTouchDevice()||std::getenv("AIVERSE_RAID_PHONE_HUD")!=nullptr;
                if(!raidUi->init(device,"fonts/ui.ttf",read)||!raidHud->init(*raidUi,phone,read)){
                    std::fprintf(stderr,"raid hud off\n");raidHud.reset();if(raidUi)raidUi->shutdown();raidUi.reset();}
            }
        }
#endif
        lang.load([](const auto& path,auto& out){return platform::readContentFile(path,out);},"en",{"engine/assets/lang"});
        const auto simStart=std::chrono::steady_clock::now();
        Simulation sim({1,config.tickRate,0},std::make_unique<game::GameCore>());sim.setup(rules,map);
        std::fprintf(stderr,"[load] simulation setup %.2f s\n",std::chrono::duration<double>(std::chrono::steady_clock::now()-simStart).count());
        geometry=actor::host(sim).collision();
        rotatedBoxes.clear();
        for(const auto& b:map["colliders"].items())if(b.has("yaw"))rotatedBoxes.push_back({world::worldVector(b["center"],100000_fx),world::worldVector(b["half"],100000_fx),b["yaw"].fx()});
        if(map["world"].getBool("async"))streamedScene=std::make_unique<world::WorldScene>(map["world"],contentReader);
        else chunks.configure(map["world"]);
        audio::AudioConfig ac;
        if(const char* mode=std::getenv("AIVERSE_AUDIO")){ac.openDevice=std::string(mode)!="off";ac.nullBackend=std::string(mode)=="null";}
        if(const char* wav=std::getenv("AIVERSE_AUDIO_CAPTURE"))ac.capturePath=wav;
        audio.init(ac);std::string bank,error;
        if(platform::readContentFile(projectPrefix()+"audio.json",bank)||platform::readContentFile("engine/assets/actor_audio.json",bank))if(!audio.loadBank(Json::parse(bank),[](const auto& file,auto& out){return platform::readContentFile(file,out);},&error))std::fprintf(stderr,"FPS audio: %s\n",error.c_str());
    }

    // Source-owned resource publication; MotionWeave and the presentation
    // ECS remain the sole pose/clock authority for every remote player.
    bool publishCharacterAppearance(const render::Model& model,
                                    const Json& fallbackGraph,
                                    std::string& error) {
        ::aiverse::view::AppearanceAssetRegistry::Request request;
        request.model=&model;
        request.sourceId=1; // registry asset key; NOT an individual actor ID
        request.appearance=rules["actor"]["visual"];
        request.materialLibrary=rules["actor"]["visual"]["materialLibrary"];
        request.animationGraph=characterGraphFile.empty()
            ?fallbackGraph:Json::string(characterGraphFile.string());
        if(!model.path.empty())request.sources.push_back(model.path);
        if(!characterGraphFile.empty()) {
            request.sources.push_back(characterGraphFile.string());
            request.graphReader=[](const std::string& path,std::string& out) {
                std::ifstream stream(path,std::ios::binary);
                if(!stream)return false;
                // Bounded read: a failed oversized edit must keep last-good.
                std::string bytes(256u*1024u+1u,'\0');
                stream.read(bytes.data(),std::streamsize(bytes.size()));
                const auto count=stream.gcount();
                if(stream.bad() || count>256*1024)return false;
                bytes.resize(size_t(count));
                out=std::move(bytes);
                return true;
            };
        }
        return characterAppearanceRegistry.publish(
            "fpsCharacter",request,{},
            [](const std::string& warning) {
                std::fprintf(stderr,"FPS appearance: %s\n",warning.c_str());
            },&error);
    }

    // Opt-in model for FPS remote players. Existing box fallback remains when
    // fps.visual.model is unset or the asset fails to load.
    void loadAnimatedCharacter(gfx::Device& device) {
        if(!gpuLifetime || !gpuLifetime->lease().validFor(device))
            throw std::logic_error("FPS animated character GPU device generation expired");
        const auto& view=rules["actor"]["visual"];
        const std::string file=view.getStr("model");
        if (file.empty()) return;
        // Own partially uploaded assets until the graph and optional bake
        // have compiled successfully; otherwise release their GPU buffers.
        std::unique_ptr<render::Model> pendingModel;
        try {
            std::vector<std::string> warnings;
            auto reader=[](const std::string& path,std::string& text) {
                return platform::readContentFile(path,text);
            };
            pendingModel=render::loadModel(projectPrefix()+file,reader,&warnings);
            auto& model=pendingModel;
            if (!model || !render::uploadModel(device,*model))
                throw std::runtime_error("model upload failed");
            Json def=view["animationGraph"];
            if (!def.isObject()) {
                // Generate a useful idle/walk graph from imported clip names.
                // Projects can supply their own full graph with parameters.
                Json nodes=Json::array();
                Json bind=Json::object();
                bind.set("id",Json::string("bind"));
                bind.set("kind",Json::string("bind"));
                nodes.push(bind);
                std::string output="bind";
                const int idle=model->findClip("Idle")>=0?model->findClip("Idle"):model->findClip("Stand");
                const int move=model->findClip("Run")>=0?model->findClip("Run"):model->findClip("Walk");
                auto addClip=[&](const char* id,int index){
                    Json node=Json::object();
                    node.set("id",Json::string(id));
                    node.set("kind",Json::string("clip"));
                    node.set("clip",Json::string(model->clips[size_t(index)].name));
                    nodes.push(node);
                };
                if (idle>=0) {addClip("idle",idle);output="idle";}
                if (move>=0) {
                    addClip("move",move);
                    if (output=="bind")output="move";
                    else {
                        Json blend=Json::object();
                        blend.set("id",Json::string("locomotion"));
                        blend.set("kind",Json::string("blend"));
                        blend.set("a",Json::string("idle"));
                        blend.set("b",Json::string("move"));
                        blend.set("parameter",Json::string("moving"));
                        nodes.push(blend);
                        output="locomotion";
                    }
                }
                def=Json::object();
                def.set("nodes",nodes);
                def.set("output",Json::string(output));
                def.set("parameters",Json::parse(R"({"moving":0,"speed":0})"));
            }
            // Optional project-local hot-reloadable graph asset; file revisions
            // never affect authoritative FPS simulation or networking.
            const auto graphFile=view.getStr("graphFile");
            if(!graphFile.empty()) {
                const auto local=std::filesystem::path(graphFile).lexically_normal();
                if(local.is_absolute() || local.empty() ||
                   *local.begin()==".." ||
                   graphFile.find("..")!=std::string::npos)
                    throw std::invalid_argument("animation graphFile escapes project");
                characterGraphFile=std::filesystem::path(projectRoot)/local;
            }
            // Both the initial file and later edits use the same immutable
            // appearance transaction (materials, node overrides, graph).
            std::string appearanceError;
            if(!publishCharacterAppearance(*model,def,appearanceError))
                throw std::runtime_error("FPS appearance: "+appearanceError);
            characterAppearance=characterAppearanceRegistry.find("fpsCharacter");
            if(!characterAppearance || !characterAppearance->graph)
                throw std::runtime_error("FPS appearance has no animation graph");
            const auto compiled=characterAppearance->graph;
            if(!characterGraphFile.empty()) {
                std::error_code ec;
                characterGraphStamp=std::filesystem::last_write_time(characterGraphFile,ec);
                characterGraphHasStamp=!ec;
            }
            // Authoring uses Workspace animations/montage/*.json. Opt-in
            // cosmetic montages never drive hit, reload or damage authority.
            const auto& montagePaths=view["montages"];
            if(!montagePaths.isNull() && !montagePaths.isObject())
                throw std::invalid_argument("actor.visual.montages must be an object");
            for(const char* action:{"shot","reload","death"}) {
                const std::string file=montagePaths.getStr(action);
                if(file.empty())continue;
                try {
                    const auto relative=std::filesystem::path(file).lexically_normal();
                    if(relative.empty() || relative.is_absolute() ||
                       *relative.begin()==".." || file.find("..")!=std::string::npos)
                        throw std::invalid_argument("montage path escapes project");
                    std::string text;
                    if(!platform::readContentFile(
                        (std::filesystem::path(projectRoot)/relative).string(),text))
                        throw std::runtime_error("montage file unavailable");
                    characterMontages[action]=motionweave::compileMontageAsset(
                        *model,Json::parse(text));
                }catch(const std::exception& e){
                    std::fprintf(stderr,"FPS MotionWeave montage %s: %s\n",action,e.what());
                }
            }
            // Complex imported controllers always use palette/graph evaluation.
            // Simple clip crowds can use the existing instanced GPU baked skinning.
            // MotionWeave chooses CPU Graph for complex rig/IK/controllers and
            // GPU-baked sampling for sufficiently populated simple crowds.
            // "bakedCrowd":true remains a backwards-compatible forced GPU hint.
            const auto preference=view.getStr("animationMode",
                view.getBool("bakedCrowd",false)?"gpu":"auto");
            backendPreference=motionweave::parseAnimationBackend(preference);
            backendOptions.gpuEnterActors=size_t(std::clamp<int64_t>(
                view.getInt("gpuEnterActors",24),1,1000));
            backendOptions.gpuExitActors=size_t(std::clamp<int64_t>(
                view.getInt("gpuExitActors",12),0,999));
            characterAnimationStatsEnabled=view.getBool("animationStats",false);
            const bool custom=view["animationGraph"].isObject() ||
                !characterGraphFile.empty();
            const bool hasSimpleClips=model->findClip("Idle")>=0 ||
                model->findClip("Stand")>=0 || model->findClip("Walk")>=0 ||
                model->findClip("Run")>=0;
            backendOptions.requiresCustomGraph=custom || !characterMontages.empty();
            characterBakeAvailable=
                backendPreference!=motionweave::AnimationBackendPreference::CpuGraph &&
                !backendOptions.requiresCustomGraph && hasSimpleClips && model->skinned() &&
                render::bakeAnimations(device,*model);
            backendOptions.gpuAvailable=characterBakeAvailable;
            characterBakedCrowd=characterBakeAvailable &&
                backendPreference==motionweave::AnimationBackendPreference::GpuBaked;
            const double scale=view["scale"].toDouble(1.0);
            if (std::isfinite(scale) && scale>0.001 && scale<100)
                characterScale=float(scale);
            const double offset=view["heightOffset"].toDouble(0.0);
            if (std::isfinite(offset) && std::abs(offset)<100)
                characterHeightOffset=float(offset);
            characterGraph=compiled;
            characterModel=std::move(model);
            for (const auto& warning:warnings)
                std::fprintf(stderr,"FPS animation import: %s\n",warning.c_str());
        } catch (const std::exception& e) {
            std::fprintf(stderr,"FPS animation disabled (box fallback): %s\n",e.what());
            if(pendingModel)render::releaseModel(device,*pendingModel);
            if(characterModel)render::releaseModel(device,*characterModel);
            characterGraph.reset();
            characterAppearance.reset();
            characterAppearanceRegistry.clear();
            characterModel.reset();
            characterBakeAvailable=false;
            characterBakedCrowd=false;
            characterGraphFile.clear();
            characterMontages.clear();
        }
    }
    bool showRemoteDeathMontage(const actor::CharacterSnapshot& remote) const {
        if(characterBakedCrowd || remote.health>0 || !characterModel)return false;
        const auto death=characterMontages.find("death");
        const auto actor=characterEntities.find(remote.slot);
        if(death==characterMontages.end() || actor==characterEntities.end())return false;
        const auto* slots=characterPresentation.tryGetConst<
            motionweave::AnimationMontageSlotsComponent>(actor->second);
        if(!slots)return false;
        for(const auto& player:slots->players)
            if(player.active() && player.slot()==death->second->slot)return true;
        return false;
    }
    void updateCharacterAnimations(double dt,const actor::CharacterSnapshot& local) {
        if (!characterModel || !characterGraph) return;
        const auto& actors=client->snapshot().characters;
        size_t remoteCount=0;
        for(const auto& remote:actors)
            if(remote.slot!=local.slot && remote.health>0)++remoteCount;
        backendOptions.visibleActors=remoteCount;
        const auto oldBackend=characterBakedCrowd?
            motionweave::AnimationBackend::GpuBaked:
            motionweave::AnimationBackend::CpuGraph;
        const auto nextBackend=motionweave::selectAnimationBackend(
            backendPreference,oldBackend,backendOptions);
        std::map<uint8_t,float> phaseHandoff;
        if((nextBackend==motionweave::AnimationBackend::GpuBaked)!=
            characterBakedCrowd) {
            // Transfer clip phase before recreating presentation components.
            // More complex controller/montage graphs never enter GPU mode.
            for(const auto& remote:actors) {
                const auto found=characterEntities.find(remote.slot);
                if(found==characterEntities.end())continue;
                std::optional<float> phase;
                if(characterBakedCrowd) {
                    const auto* crowd=characterPresentation.tryGetConst<
                        motionweave::AnimationCrowdComponent>(found->second);
                    if(crowd)
                        phase=motionweave::captureBakedClipPhase(
                            crowd->animator,*characterModel);
                } else {
                    const auto* player=characterPresentation.tryGetConst<
                        motionweave::AnimationPlayerComponent>(found->second);
                    if(player && player->instance)
                        phase=motionweave::captureGraphClipPhase(
                            *player->instance,*characterModel,
                            render::length(visual(remote.velocity))>.1f);
                }
                if(phase)phaseHandoff.emplace(remote.slot,*phase);
            }
            characterBakedCrowd=
                nextBackend==motionweave::AnimationBackend::GpuBaked;
            characterPresentation=World{};
            characterEntities.clear();
            characterLives.clear();
            // Keep characterActions: confirmed snapshot event history must
            // not reset merely because a rendering backend changed.
        }
        if(!characterGraphFile.empty() && ++animationReloadFrame%30u==0u) {
            std::error_code ec;
            const auto stamp=std::filesystem::last_write_time(characterGraphFile,ec);
            if(!ec && (!characterGraphHasStamp || stamp!=characterGraphStamp)) {
                characterGraphStamp=stamp;
                characterGraphHasStamp=true;
                characterAppearanceRegistry.invalidateSources(
                    {characterGraphFile.string()});
                std::string error;
                if(publishCharacterAppearance(*characterModel,Json{},error)) {
                    characterAppearance=characterAppearanceRegistry.find("fpsCharacter");
                    const auto compiled=characterAppearance->graph;
                    if(compiled!=characterGraph) {
                        // MotionWeave owns graph rebind semantics for ANY
                        // presentation source, independent of host genre.
                        // This does not create a second player or evaluator.
                        for(const auto& [slot,entity]:characterEntities) {
                            (void)slot;
                            (void)motionweave::rebindAnimationPresentationGraph(
                                characterPresentation,entity,
                                *characterModel,compiled);
                        }
                        characterGraph=compiled;
                    }
                } else
                    std::fprintf(stderr,
                        "FPS appearance hot reload (last good retained): %s\n",
                        error.c_str());
            }
        }
        std::set<uint8_t> presentSlots;
        for (const auto& remote:actors) {
            if (remote.slot==local.slot && !shoulder.enabled) continue;
            presentSlots.insert(remote.slot);
            Entity e;
            const auto found=characterEntities.find(remote.slot);
            if (found==characterEntities.end()) {
                e=characterPresentation.create();
                characterEntities.emplace(remote.slot,e);
                characterPresentation.add<Traversal>(e);
                if(characterBakedCrowd) {
                    auto& crowd=characterPresentation.add<motionweave::AnimationCrowdComponent>(e);
                    crowd.model=characterModel.get();
                    if(const auto phase=phaseHandoff.find(remote.slot);
                       phase!=phaseHandoff.end())
                        crowd.initialNormalizedPhase=phase->second;
                    crowd.idle=characterModel->findClip("Idle");
                    if(crowd.idle<0)crowd.idle=characterModel->findClip("Stand");
                    crowd.walk=characterModel->findClip("Walk");
                    crowd.run=characterModel->findClip("Run");
                    if(crowd.walk<0)crowd.walk=crowd.run;
                    crowd.death=characterModel->findClip("Death");
                    characterPresentation.add<motionweave::AnimationCrowdSampleComponent>(e);
                } else {
                    auto& asset=characterPresentation.add<motionweave::AnimationAssetComponent>(e);
                    asset.model=characterModel.get();
                    asset.graph=characterGraph;
                    characterPresentation.add<motionweave::AnimationPlayerComponent>(e);
                    characterPresentation.add<motionweave::AnimationPoseComponent>(e);
                    if(const auto phase=phaseHandoff.find(remote.slot);
                       phase!=phaseHandoff.end())
                        characterPresentation.add<motionweave::AnimationPhaseSeedComponent>(
                            e,motionweave::AnimationPhaseSeedComponent{phase->second});
                    characterPresentation.add<motionweave::AnimationInputsComponent>(e);
                    characterPresentation.add<motionweave::AnimationGraphNotifiesComponent>(e);
                    if(!characterMontages.empty())
                        characterPresentation.add<motionweave::AnimationMontageSlotsComponent>(e);
                    characterPresentation.add<motionweave::AnimationBudgetComponent>(e);
                    characterPresentation.add<motionweave::AnimationSignificanceComponent>(e);
                }
            } else e=found->second;
            const auto knownLife=characterLives.find(remote.slot);
            const bool respawn=knownLife==characterLives.end() ||
                knownLife->second!=remote.life;
            characterLives[remote.slot]=remote.life;
            auto& traversal=characterPresentation.get<Traversal>(e);
            if(respawn || remote.health<=0 || remote.vehicle)traversal={};
            if(config.locomotion && remote.health>0 && !remote.vehicle) {
                using Pose=net::authority::TraversalPose;
                auto pose=client->snapshot().traversal[remote.slot];
                if(remote.slot==local.slot) {
                    using Mode=lib::mechanics::LocomotionMode;
                    const auto mode=client->predictedLocomotion().state.mode;
                    pose=mode==Mode::WallRun?Pose::WallRun:mode==Mode::Grapple?Pose::Grapple:Pose::None;
                }
                traversal.update(pose==Pose::WallRun?Traversal::Move::WallRun:
                                 pose==Pose::Grapple?Traversal::Move::Grapple:Traversal::Move::Normal,
                                 visual(remote.velocity),float(dt));
            }
            // These are confirmed server snapshot counters. Repeated and
            // out-of-order snapshots cannot restart cosmetic montages.
            auto triggers=characterActions[remote.slot].observe({
                client->snapshot().tick,remote.life,remote.shots,
                remote.reloadUntil,remote.health});
            const auto speed=render::length(visual(remote.velocity));
            if(characterBakedCrowd) {
                auto& crowd=characterPresentation.get<motionweave::AnimationCrowdComponent>(e);
                if(respawn){crowd.animator.setModel(nullptr);crowd.playing=-2;}
                crowd.speed=speed;
                crowd.dead=remote.health<=0;
            } else {
                auto& player=characterPresentation.get<motionweave::AnimationPlayerComponent>(e);
                if(respawn)player.restart=true;
                if(auto* slots=characterPresentation.tryGet<motionweave::AnimationMontageSlotsComponent>(e)) {
                    if(respawn)slots->players.clear();
                    for(const auto& [enabled,action] : std::initializer_list<std::pair<bool,const char*>>{
                        {triggers.death,"death"},{triggers.reload,"reload"},{triggers.fire,"shot"}}) {
                        if(!enabled)continue;
                        const auto asset=characterMontages.find(action);
                        if(asset!=characterMontages.end())
                            motionweave::playAnimationSlot(*slots,asset->second);
                    }
                }
                auto& inputs=characterPresentation.get<motionweave::AnimationInputsComponent>(e).overrides;
                inputs.values.clear();
                inputs.set("speed",speed);
                if(config.locomotion)traversal.writeParameters(inputs);
                inputs.set("moving",speed>.1f?1.f:0.f);
                inputs.set("dead",remote.health<=0?1.f:0.f);
                inputs.set("grounded",remote.grounded?1.f:0.f);
                inputs.set("reloading",remote.reloadUntil?1.f:0.f);
                auto& significance=characterPresentation.get<motionweave::AnimationSignificanceComponent>(e);
                const float distance=render::length(visual(remote.pos-local.pos));
                significance.pixels=720.f*1.8f/std::max(1.f,distance);
                significance.importance=remote.team==local.team?1.25f:1.f;
                significance.visible=remote.health>0 || showRemoteDeathMontage(remote);
            }
        }
        // Drop view entities no longer present in the replicated actor set.
        // Reused actor slots then get a fresh visual player and montage clock.
        for(auto it=characterEntities.begin();it!=characterEntities.end();) {
            if(!presentSlots.contains(it->first)) {
                characterPresentation.destroy(it->second);
                characterLives.erase(it->first);
                characterActions.erase(it->first);
                it=characterEntities.erase(it);
            } else ++it;
        }
        if(characterBakedCrowd)
            motionweave::stepAnimationCrowd(characterPresentation,
                float(std::clamp(dt,0.,.25)));
        else {
            motionweave::AnimationBudgetPolicy budget;
            budget.fullRateSlots=32;budget.mediumRateSlots=96;
            motionweave::assignAnimationBudgets(characterPresentation,budget);
            // Persistent workers are created lazily when a sufficiently
            // populated palette/graph scene actually needs CPU animation.
            if(characterEntities.size()>=16 && !characterScheduler)
                characterScheduler=std::make_unique<motionweave::MotionWeaveScheduler>();
            if(characterScheduler)
                lastAnimationStats=motionweave::MotionWeave::update(
                    characterPresentation,float(std::clamp(dt,0.,.25)),
                    *characterScheduler);
            else {
                motionweave::MotionWeave::update(characterPresentation,
                    float(std::clamp(dt,0.,.25)));
                lastAnimationStats={};
            }
            motionweave::dispatchAnimationCues(characterPresentation,
                [&](const motionweave::AnimationCue& cue) {
                    if(cue.name!="step" && cue.name!="footstep" && cue.name!="land")
                        return; // weapon hits/reloads remain server-authoritative
                    for(const auto& [slot,entity]:characterEntities)
                        if(entity==cue.entity) {
                            for(const auto& remote:client->snapshot().characters)
                                if(remote.slot==slot && remote.health>0) {
                                    audio::PlayParams params;params.positional=true;
                                    params.x=float(remote.pos.x.toDouble());
                                    params.y=float(remote.pos.y.toDouble());
                                    params.z=float(remote.pos.z.toDouble());
                                    audio.play("step",params);
                                }
                            break;
                        }
                });
        }
    }
    void event(const platform::Event& e) {
        using E=platform::EventType; using K=platform::Key;
        gui.handleEvent(e);
        if(e.type==E::TouchBegin||e.type==E::TouchMove||e.type==E::TouchEnd||e.type==E::TouchCancel){touchMode=true;touchEvent(e);return;}
        if(e.type==E::FocusLost){touchMove.cancel();lookFinger=attackFinger=-1;touchAttack=false;}
#ifdef DUNGEONREALM_RAID_VIEW
        // the raid's screens: Esc (Android Back) pause menu / back, M or Tab map, I bag; an open screen owns the mouse
        if(raidView&&raidHud&&!settingsOpen) {
            using S=dungeonrealm::RaidScreen;
            if(e.type==E::KeyDown&&!e.repeat) {
                if(e.key==K::Escape){raidKeyLog("Esc");if(raidHud->screen()==S::None)raidHud->open(S::Pause);else raidHud->back();return;}
                if(e.key==K::M||e.key==K::Tab){raidKeyLog(e.key==K::M?"M":"Tab");raidHud->toggle(S::Map);return;}
                if(e.key==K::I){raidKeyLog("I");raidHud->toggle(S::Bag);return;}
            }
            if(raidHud->screen()!=S::None) {
                if(raidUi&&(e.type==E::MouseMove||e.type==E::MouseDown||e.type==E::MouseUp||e.type==E::MouseWheel))raidUi->handleEvent(e);
                if(e.type!=E::FocusLost&&e.type!=E::KeyUp&&e.type!=E::MouseUp)return;
            }
        }
        // raid skills: Q R C (class skills), V (technique), 1 (swap weapons), as the JS client and the HUD keys
        if(raidView&&e.type==E::KeyDown&&!e.repeat&&platform::pointerLocked()&&!settingsOpen){
            if(e.key==K::Q)raidSkillSlot=1;else if(e.key==K::R)raidSkillSlot=2;else if(e.key==K::C)raidSkillSlot=3;
            else if(e.key==K::V)raidTechniqueQueued=true;else if(e.key==K::Num1)raidSwapQueued=true;
        }
#endif
        if(e.type==E::KeyDown&&e.key==K::F10&&!e.repeat){
            settingsOpen=!settingsOpen;
            rebindMapping=0;
            platform::setPointerLock(false);
            inputAdapter.focusLost();
            fireHeld=fireQueued=jumpQueued=aimHeld=false;input.buttons=0;
            return;
        }
        if(settingsOpen) {
            if(rebindMapping && e.type==E::KeyDown && !e.repeat) {
                if(e.key==K::Escape){rebindMapping=0;rebindContext.clear();}
                else if(e.key!=K::Unknown)
                    finishRebind({ein::Device::Keyboard,int(e.key)});
            }else if(rebindMapping && e.type==E::MouseDown && e.button>=0 && e.button<=4){
                finishRebind({ein::Device::MouseButton,e.button});
            }else if(e.type==E::KeyDown && e.key==K::Escape) {
                settingsOpen=false;rebindMapping=0;rebindContext.clear();
            }
            if(e.type!=E::FocusLost)return;
        }
        if(e.type==E::FocusLost){
            platform::setPointerLock(false);inputAdapter.focusLost();
            input.buttons=0;input.action=actor::Action::None;
            fireHeld=fireQueued=jumpQueued=aimHeld=false;
            return;
        }
        if(e.type==E::KeyDown&&e.key==K::Escape){
            platform::setPointerLock(false);inputAdapter.focusLost();
            input.buttons=0;input.action=actor::Action::None;
            fireHeld=fireQueued=jumpQueued=aimHeld=false;
            return;
        }
        if(e.type==E::MouseDown&&e.button==0&&!platform::pointerLocked())
            platform::setPointerLock(true);
        // Gameplay context is only fed while the viewport owns the pointer lock.
        if(platform::pointerLocked()||e.type==E::KeyUp||e.type==E::MouseUp)
            inputAdapter.onEvent(e);
    }
    // Spike measurements: every 2 s one "spike-perf" line (stderr / logcat): frame time from the frame interval,
    // GL draw calls and triangles per frame (all passes), model triangles of the main view, GPU time when available.
    struct SpikePerf{double time=0,maxDt=0;int frames=0;uint64_t draws=0,tris=0;double gpu=0,hudMs=0,hudFillMs=0,hudUpdateMs=0;uint64_t hudDraws=0;} spikePerf;
    void spikeMeasure(gfx::Device& device,double dt){
        static uint64_t lastDraws=0,lastTris=0;
        uint64_t draws=0,tris=0;
#if defined(__ANDROID__) || defined(__EMSCRIPTEN__)
        draws=gfx::g_glSpikeDraws-lastDraws;tris=gfx::g_glSpikeTriangles-lastTris;lastDraws=gfx::g_glSpikeDraws;lastTris=gfx::g_glSpikeTriangles;
#endif
        auto& p=spikePerf;p.time+=dt;p.maxDt=std::max(p.maxDt,dt);++p.frames;p.draws+=draws;p.tris+=tris;p.gpu+=device.gpuFrameMs();
        if(p.time<2.0)return;
        std::fprintf(stderr,"spike-perf fps %.1f frame %.2f ms (max %.2f) gpu %.2f ms draws/frame %.0f tris/frame %.0f modelTris %llu fb %dx%d baked %d\n",
            p.frames/p.time,1000.0*p.time/p.frames,1000.0*p.maxDt,p.gpu/p.frames,double(p.draws)/p.frames,double(p.tris)/p.frames,
            (unsigned long long)renderer.modelStats().triangles,device.framebufferWidth(),device.framebufferHeight(),renderer.bakedLighting()?1:0);
#ifdef DUNGEONREALM_RAID_VIEW
        if(raidView)std::fprintf(stderr,"spike-perf skinned %zu\n",raidView->skinnedDraws());
        if(raidHud)std::fprintf(stderr,"spike-perf hud cpu %.3f ms (fill %.3f, rml update %.3f) draws/frame %.0f\n",p.hudMs/p.frames,p.hudFillMs/p.frames,p.hudUpdateMs/p.frames,double(p.hudDraws)/p.frames);
#endif
        p=SpikePerf{};
    }
    void frame(gfx::Device& device,double dt, std::optional<unsigned> fixedSteps = {}) {
        const auto frameStarted=terraweave::HorizonFrameTimingBridge::Clock::now();
        spikeMeasure(device,dt);
        // Shader variants invalidated by quality/instance changes belong
        // to the host Device and retire only after real GPU completion.
        if(renderer.pendingProgramRetirements()!=0)
            renderer.collectRetiredPrograms();
        if(renderer.pendingTargetRetirements()!=0)
            renderer.collectRetiredTargets();
        if(renderer.hasPendingModelPipelineJobs())
            renderer.pollPendingModelPipelineJobs();
        const auto now=net::nowMs();
#ifndef __EMSCRIPTEN__
        if(listen) {
            auto admit=[&](auto connections){for(auto& conn:connections){uint8_t slot=0;for(size_t i=2;i<=map["players"].size();++i)if(!server->occupied(uint8_t(i))){slot=uint8_t(i);break;}if(slot)server->attach(slot,std::move(conn));else conn->close();}};
            admit(udp.poll(now));admit(ws.poll(now));
        }
#endif
        client->updateStreaming();client->poll(now);if(server)server->poll(now);
        const bool playing=(platform::pointerLocked()||touchMode) && !settingsOpen;
        if(settingsOpen) {
            platform::pollGamepads();
            if(rebindMapping){
                for(int pad=0;pad<platform::kMaxGamepads && rebindMapping;++pad){
                    const auto& state=platform::gamepad(pad);
                    if(!state.connected)continue;
                    for(int button=0;button<int(platform::PadButton::Count);++button){
                        if(state.pressed(platform::PadButton(button))){
                            finishRebind({ein::Device::GamepadButton,button,pad});break;
                        }
                    }
                    for(int axis=0;axis<int(platform::PadAxis::Count)&&rebindMapping;++axis)
                        if(std::abs(state.axis(platform::PadAxis(axis)))>0.8f)
                            finishRebind({ein::Device::GamepadAxis,axis,pad});
                }
            }
        }
        if(playing){
            inputAdapter.pollGamepads();
            const auto events=actions.update(float(std::min(dt,0.25)));
            for(const auto& e:events){
                if(e.phase!=ein::Phase::Triggered)continue;
                const auto& name=e.action;
                if(name=="Jump")jumpQueued=true;
#ifdef DUNGEONREALM_RAID_VIEW
                if(raidView&&(name=="Fire"||name=="Melee"))raidAttackQueued=true;
                if(raidView&&name=="Interact")raidInteractQueued=true;
                if(raidView&&(name=="Frag"||name=="Heal"))raidSkillQueued=true;
#endif
                else if(name=="Fire")fireQueued=true;
                else if(name=="Prone")prone=!prone;
                else if(name=="Frag")input.action=actor::Action::Frag;
                else if(name=="Smoke")input.action=actor::Action::Smoke;
                else if(name=="Flash")input.action=actor::Action::Flash;
                else if(name=="Heal")input.action=actor::Action::Heal;
                else if(name=="Interact")input.action=actor::Action::Interact;
                else if(name=="Drop")input.action=actor::Action::Drop;
                else if(name=="Plant")input.action=actor::Action::Plant;
                else if(name=="Vault")input.action=actor::Action::Vault;
                else if(name=="Buy"){
                    input.action=actor::Action::Buy;input.argument=buySelection;
                    input.buttons=(input.buttons&~uint32_t(actor::WeaponMask))|actor::selectWeapon(buySelection);
                }else if(name=="Weapon1"||name=="Weapon2"||name=="Weapon3"||name=="Weapon4"){
                    buySelection=uint32_t(name.back()-'1');
                    input.buttons=(input.buttons&~uint32_t(actor::WeaponMask))|actor::selectWeapon(buySelection);
                }else if(name=="Attach1"||name=="Attach2"||name=="Attach3"){
                    input.action=actor::Action::Attach;input.argument=6+uint32_t(name.back()-'1');
                }
            }
            auto held=[&](const char* name){const auto* state=actions.state(name);return state&&state->active;};
            fireHeld=held("Fire")||(touchAttack&&!config.melee.enabled);aimHeld=held("Aim");
            if(const auto* mouse=actions.state("Look");mouse&&mouse->active)
                look.motion(mouse->value.x,mouse->value.y,aimHeld);
            if(const auto* stick=actions.state("LookStick");stick&&stick->active){
                const float pxPerSecond=1400.0f;
                const float scaled=float(std::min(dt,0.25))*pxPerSecond;
                look.motion(stick->value.x*scaled,stick->value.y*scaled,aimHeld);
            }
        }else{
            inputAdapter.focusLost();
            input.buttons=0;input.action=actor::Action::None;
            fireHeld=fireQueued=jumpQueued=aimHeld=false;
        }
        if(!playing)touchAttack=false;
        auto held=[&](const char* name){const auto* state=actions.state(name);return state&&state->active;};
        if (fixedSteps) accumulated=double(*fixedSteps)/config.tickRate;
        else accumulated+=std::min(dt,0.25);
        int budget=8;
        while(accumulated>=1.0/config.tickRate&&budget--){
            const auto* move=actions.state("Move");
            input.forward=move?int32_t(std::clamp(move->value.y,-1.0f,1.0f)*1000):0;
            input.right=move?int32_t(std::clamp(move->value.x,-1.0f,1.0f)*1000):0;
            if(touchMove.active()){float sx=0,sy=0;touchMove.value(sx,sy);input.forward=int32_t(-sy*1000);input.right=int32_t(sx*1000);}
            input.buttons&=uint32_t(actor::WeaponMask);
            if(jumpQueued)input.buttons|=actor::Jump;
            if(aimHeld)input.buttons|=actor::Aim;
            if(prone)input.buttons|=actor::Prone;
            if(fireHeld||fireQueued)input.buttons|=actor::Fire;
            if(held("Crouch"))input.buttons|=actor::Crouch;
            if(held("Sprint"))input.buttons|=actor::Sprint;
            if(held("Reload"))input.buttons|=actor::Reload;
            if(config.melee.enabled){
                if(held("Melee")||touchAttack)input.buttons|=actor::Melee;
                if(held("Block"))input.buttons|=actor::Block;
                if(held("LockOn"))input.buttons|=actor::LockOn;
            }
            if(config.locomotion){
                if(held("Dash"))input.buttons|=actor::Dash;
                if(held("Grapple"))input.buttons|=actor::Grapple;
                if(held("Glide"))input.buttons|=actor::Glide;
            }
            // Testing (screenshots): AIVERSE_FPS_WATCH=1 turns the view to the nearest living remote character.
            static const bool watchRemote=std::getenv("AIVERSE_FPS_WATCH")!=nullptr;
            if(watchRemote) {
                const auto& self=client->predicted();float best=1e9f;
                for(const auto& other:client->snapshot().characters) {
                    if(other.slot==self.slot||other.health<=0)continue;
                    const auto d=visual(other.pos-self.pos);
                    const bool hidden=geometry.cast(self.pos+Vec3{{},1_fx,{}},other.pos-self.pos).hit;
                    const float dist=render::length(d)+(hidden?1000.0f:0.0f);   // prefer characters in sight
                    if(dist>0.5f&&dist<best){best=dist;look.yaw=std::atan2(d.x,d.z)/6.28318530718f;if(look.yaw<0)look.yaw+=1;look.pitch=-0.01f;}
                }
            }
            // Testing (walkthroughs): AIVERSE_ACTOR_ROUTE="x,z;x,z;..." walks the local actor through map waypoints
            // with ordinary move/look commands (the simulation decides collision, steps and falls) and logs
            // "actor-route" lines: position once per second, each reached waypoint, "stuck" and "done".
            if(static const char* routeEnv=std::getenv("AIVERSE_ACTOR_ROUTE");routeEnv&&*routeEnv){
                static std::vector<std::pair<float,float>> route;static size_t next=0;static int ticks=0,stuckTicks=0;
                static float lastX=0,lastZ=0;static bool parsed=false,done=false;
                if(!parsed){parsed=true;float x,z;const char* c=routeEnv;int n=0;
                    while(std::sscanf(c,"%f,%f%n",&x,&z,&n)==2){route.push_back({x,z});c+=n;if(*c==';')++c;else break;}}
                const auto& self=client->predicted();const auto at=visual(self.pos);
                if(!done&&next<route.size()){
                    const float dx=route[next].first-at.x,dz=route[next].second-at.z,dist=std::sqrt(dx*dx+dz*dz);
                    if(dist<0.6f){std::fprintf(stderr,"actor-route waypoint %zu reached at %.2f %.2f %.2f\n",next,at.x,at.y,at.z);++next;}
                    else{look.yaw=std::atan2(dx,dz)/6.28318530718f;if(look.yaw<0)look.yaw+=1;look.pitch=0;
                        input.forward=1000;input.right=0;}
                    if(++ticks%config.tickRate==0){
                        const float moved=std::hypot(at.x-lastX,at.z-lastZ);lastX=at.x;lastZ=at.z;
                        std::fprintf(stderr,"actor-route pos %.2f %.2f %.2f -> wp %zu (%.1f m)\n",at.x,at.y,at.z,next,dist);
                        stuckTicks=moved<0.3f?stuckTicks+1:0;
                        if(stuckTicks>=4){std::fprintf(stderr,"actor-route stuck at %.2f %.2f %.2f before wp %zu\n",at.x,at.y,at.z,next);done=true;}
                    }
                }else if(!done){done=true;std::fprintf(stderr,"actor-route done at %.2f %.2f %.2f\n",at.x,at.y,at.z);}
                if(done){input.forward=0;input.right=0;}
            }
            input.yaw=fromQ16(int64_t(look.yaw*65536));input.pitch=fromQ16(int64_t(look.pitch*65536));
            if(client->submit(input)){
                fireQueued=jumpQueued=false;
                input.action=actor::Action::None;
                input.buttons&=~uint32_t(actor::Jump|actor::WeaponMask);
            }
            if(server){server->poll(now);if(!server->step()){accumulated=0;break;}client->poll(now);}
            accumulated-=1.0/config.tickRate;
        }
#ifdef DUNGEONREALM_RAID_VIEW
        if(raidView&&raidHud){raidUiScript();raidScreens(device);}
        if(raidView){
            const double step=1.0/std::max(1,raidView->tickRate());
            // offline the pause menu stops the raid (a network raid runs on); after a leave it is not stepped
            const bool raidHold=raidLeft||(raidHud&&raidHud->pauses()&&raidView->local());
            if(raidHold)raidAccumulated=0;
            else raidAccumulated+=fixedSteps?double(*fixedSteps)/config.tickRate:std::min(dt,0.25);
            int raidBudget=6;
            while(raidAccumulated>=step&&raidBudget--){
                dungeonrealm::RaidInput in;
                in.dropItem=std::move(raidDrop);raidDrop.clear();
                if(playing&&(!raidHud||raidHud->screen()==dungeonrealm::RaidScreen::None)){
                    const auto* move=actions.state("Move");
                    in.forward=move?std::clamp(move->value.y,-1.0f,1.0f):0.f;
                    in.strafe=move?-std::clamp(move->value.x,-1.0f,1.0f):0.f;
                    if(touchMove.active()){float sx=0,sy=0;touchMove.value(sx,sy);in.forward=-sy;in.strafe=-sx;}
                    in.block=held("Block")||aimHeld||raidTouchBlock;
                    in.attack=raidAttackQueued||fireHeld||touchAttack||held("Melee");
                    in.interact=raidInteractQueued;in.skill=raidSkillQueued;
                    in.skillSlot=raidSkillSlot;in.technique=raidTechniqueQueued;in.swap=raidSwapQueued;
                }
                // Same reproducible test drivers as the actor path, in raid coordinates.
                in.yaw=look.yaw*6.28318530718f;in.pitch=look.pitch*6.28318530718f;
                if(static const char* routeEnv=std::getenv("AIVERSE_RAID_ROUTE");routeEnv&&*routeEnv){
                    static std::vector<std::pair<float,float>> route;static size_t next=0;static bool parsed=false;
                    if(!parsed){parsed=true;float x,z;const char* c=routeEnv;int n=0;
                        while(std::sscanf(c,"%f,%f%n",&x,&z,&n)==2){route.push_back({x,z});c+=n;if(*c==';')++c;else break;}}
                    render::float3 eye;float heading=0;
                    if(next<route.size()&&raidView->heroEye(1,eye,heading)){
                        const float dx=route[next].first-eye.x,dz=route[next].second-eye.z;
                        if(std::sqrt(dx*dx+dz*dz)<0.6f){std::fprintf(stderr,"raid-route waypoint %zu at %.2f %.2f\n",next,eye.x,eye.z);++next;}
                        else{look.yaw=std::atan2(dx,dz)/6.28318530718f;if(look.yaw<0)look.yaw+=1;in.yaw=std::atan2(dx,dz);in.forward=1;in.strafe=0;}
                    }
                }
                // Screenshots: AIVERSE_RAID_WATCH=1 turns the hero to the nearest living foe in sight range.
                if(std::getenv("AIVERSE_RAID_WATCH")){render::float3 eye,foe;float heading=0;
                    if(raidView->heroEye(1,eye,heading)&&raidView->nearestFoe(eye,foe)){
                        const float dx=foe.x-eye.x,dz=foe.z-eye.z,dy=foe.y+1.1f-eye.y;
                        in.yaw=std::atan2(dx,dz);look.yaw=in.yaw/6.28318530718f;if(look.yaw<0)look.yaw+=1;
                        look.pitch=std::atan2(dy,std::sqrt(dx*dx+dz*dz))/6.28318530718f;in.pitch=look.pitch*6.28318530718f;}}
                // AIVERSE_RAID_HUNT=1: walk the tile grid to the nearest foe and fight it (the raid decides the rest).
                if(std::getenv("AIVERSE_RAID_HUNT")){render::float3 eye,foe;float heading=0;
                    if(raidView->heroEye(1,eye,heading)&&raidView->nearestFoe(eye,foe)){
                        // AIVERSE_RAID_GOTO=x,z: walk the grid to that point first, hunt only once within 12 m of it.
                        static float gotoX=0,gotoZ=0;static int gotoSet=-1;
                        if(gotoSet<0){const char* g=std::getenv("AIVERSE_RAID_GOTO");gotoSet=g&&std::sscanf(g,"%f,%f",&gotoX,&gotoZ)==2?1:0;}
                        bool travelling=false;
                        if(gotoSet==1&&std::hypot(gotoX-eye.x,gotoZ-eye.z)>12.f&&std::hypot(foe.x-eye.x,foe.z-eye.z)>6.f){foe={gotoX,eye.y,gotoZ};travelling=true;}
                        const float dx=foe.x-eye.x,dz=foe.z-eye.z;
                        static int huntLog=0;
                        if(++huntLog%20==0)std::fprintf(stderr,"raid-hunt at %.2f %.2f %.2f foe %.2f %.2f %.2f\n",eye.x,eye.y,eye.z,foe.x,foe.y,foe.z);
                        if((travelling||std::sqrt(dx*dx+dz*dz)>2.0f)&&raidView->steer(eye,foe,heading)){
                            // Props (carts, crates) sit inside open tiles: when the hero stops, sidestep for half a second.
                            static float lastX=0,lastZ=0;static int still=0,sidestep=0;
                            still=std::hypot(eye.x-lastX,eye.z-lastZ)<0.02f?still+1:0;lastX=eye.x;lastZ=eye.z;
                            if(still>8){sidestep=10;still=0;}
                            if(sidestep>0){--sidestep;in.strafe=-1;}
                            in.yaw=heading;in.forward=1;look.yaw=heading/6.28318530718f;if(look.yaw<0)look.yaw+=1;look.pitch=-0.02f;in.pitch=look.pitch*6.28318530718f;
                        }else in.attack=true;}}
                // AIVERSE_RAID_MEET=1: walk the tile grid to the nearest other raider (another client in the same
                // network raid), stop 2.5 m short and face it. Logs "raid-meet ..." lines: the joint-raid check of stage 3.
                if(std::getenv("AIVERSE_RAID_MEET")){render::float3 eye,other;float heading=0;int otherId=0;static int meetLog=0,seen=-1;
                    if(raidView->heroEye(1,eye,heading)&&raidView->nearestPlayer(eye,other,otherId)){
                        const float dx=other.x-eye.x,dz=other.z-eye.z,d=std::hypot(dx,dz);
                        if(seen!=otherId){seen=otherId;std::fprintf(stderr,"raid-meet sees raider %d at %.2f %.2f, %.1f m\n",otherId,other.x,other.z,d);}
                        if(++meetLog%40==0)std::fprintf(stderr,"raid-meet at %.2f %.2f raider %d at %.2f %.2f dist %.2f tick %d\n",eye.x,eye.z,otherId,other.x,other.z,d,raidView->hud().tick);
                        // AIVERSE_RAID_MEET=fight: at the stop distance (AIVERSE_RAID_MEET_RANGE, 2.5 m) swing every 1.5 s and
                        // cast skill 1..3 in turn every 4 s (the stage 2 check: run, swing, bolt and hit seen by the other)
                        static const bool fight=std::string(std::getenv("AIVERSE_RAID_MEET"))=="fight";
                        static const float stopAt=std::getenv("AIVERSE_RAID_MEET_RANGE")?float(std::atof(std::getenv("AIVERSE_RAID_MEET_RANGE"))):2.5f;
                        const int tick=raidView->hud().tick;
                        if(fight&&d<=stopAt+.3f){static int lastTick=-1,turn=0;
                            if(tick!=lastTick){lastTick=tick;
                                if(tick%80==40){in.skillSlot=turn%3+1;in.skill=true;++turn;}else if(tick%30==0)in.attack=true;}}
                        if(d>stopAt&&raidView->steer(eye,other,heading)){
                            static float lastX=0,lastZ=0;static int still=0,sidestep=0;
                            still=std::hypot(eye.x-lastX,eye.z-lastZ)<0.02f?still+1:0;lastX=eye.x;lastZ=eye.z;
                            if(still>8){sidestep=10;still=0;}
                            if(sidestep>0){--sidestep;in.strafe=-1;}
                            in.yaw=heading;in.forward=1;look.yaw=heading/6.28318530718f;if(look.yaw<0)look.yaw+=1;look.pitch=-0.02f;in.pitch=look.pitch*6.28318530718f;
                        }else{in.yaw=std::atan2(dx,dz);look.yaw=in.yaw/6.28318530718f;if(look.yaw<0)look.yaw+=1;look.pitch=0;in.pitch=0;}
                    }else if(++meetLog%100==0)std::fprintf(stderr,"raid-meet no other raider tick %d\n",raidView->hud().tick);}
                // AIVERSE_RAID_EXTRACT=<lift|hatch>[,loot]: walk the tile grid (to the nearest loot first with ",loot",
                // picking it up), then to that exit and use it until the raid reports the hero extracted. Swings at a
                // foe in reach on the way. Logs "raid-extract ..." lines: the playthrough check of stage 3.
                if(static const char* exitEnv=std::getenv("AIVERSE_RAID_EXTRACT");exitEnv&&*exitEnv){
                    std::string& target=extractWalk.target;std::string& lastMessage=extractWalk.lastMessage;
                    int& phase=extractWalk.phase;int& pause=extractWalk.pause;int& bagBefore=extractWalk.bagBefore;int& logEvery=extractWalk.logEvery;
                    const auto hud=raidView->hud();
                    if(phase<0){const std::string spec=exitEnv;target=spec.substr(0,spec.find(','));
                        phase=spec.find(",loot")!=std::string::npos?0:1;bagBefore=hud.bag;
                        std::fprintf(stderr,"raid-extract start exit %s loot %d tick %d\n",target.c_str(),phase==0,hud.tick);}
                    render::float3 eye,goal,foe;float heading=0;
                    if(phase<2&&(hud.status=="extracted"||!hud.alive)){
                        std::fprintf(stderr,"raid-extract done status %s exit %s bag %d tick %d\n",hud.status.c_str(),hud.exit.c_str(),hud.bag,hud.tick);phase=2;}
                    if(hud.message!=lastMessage){lastMessage=hud.message;if(!hud.message.empty())std::fprintf(stderr,"raid-extract message \"%s\" tick %d\n",hud.message.c_str(),hud.tick);}
                    if(phase<2&&raidView->heroEye(1,eye,heading)){
                        if(phase==0&&(!raidView->nearestLoot(eye,goal)||std::hypot(goal.x-eye.x,goal.z-eye.z)>40.f)){
                            std::fprintf(stderr,"raid-extract no loot near, to the exit\n");phase=1;}
                        if(phase==0&&hud.bag>bagBefore){std::fprintf(stderr,"raid-extract picked up, bag %d tick %d\n",hud.bag,hud.tick);phase=1;}
                        if(phase==0)raidView->nearestLoot(eye,goal);
                        if(phase==1&&!raidView->exitPoint(target,goal)){std::fprintf(stderr,"raid-extract no exit %s\n",target.c_str());phase=2;}
                        if(phase<2){
                            const float d=std::hypot(goal.x-eye.x,goal.z-eye.z);
                            if(++logEvery%40==0)std::fprintf(stderr,"raid-extract at %.2f %.2f %.2f goal %.2f %.2f dist %.2f phase %d tick %d\n",eye.x,eye.y,eye.z,goal.x,goal.z,d,phase,hud.tick);
                            if(d>1.2f&&raidView->steer(eye,goal,heading)){
                                float& lastX=extractWalk.lastX;float& lastZ=extractWalk.lastZ;int& still=extractWalk.still;int& sidestep=extractWalk.sidestep;
                                still=std::hypot(eye.x-lastX,eye.z-lastZ)<0.02f?still+1:0;lastX=eye.x;lastZ=eye.z;
                                if(still>8){sidestep=10;still=0;}
                                if(sidestep>0){--sidestep;in.strafe=-1;}
                                in.yaw=heading;in.forward=1;look.yaw=heading/6.28318530718f;if(look.yaw<0)look.yaw+=1;look.pitch=-0.03f;in.pitch=look.pitch*6.28318530718f;
                            }else if(pause--<=0){
                                // AIVERSE_RAID_LOOT_WAIT=<ticks>: stand at the loot that long before taking it (HUD prompt shots)
                                int& lootWait=extractWalk.lootWait;
                                if(lootWait<0){const char* w=std::getenv("AIVERSE_RAID_LOOT_WAIT");lootWait=w?std::max(0,std::atoi(w)):0;}
                                if(phase==0&&lootWait>0){--lootWait;pause=0;}
                                else{in.interact=true;pause=10;}
                            }
                            if(raidView->nearestFoe(eye,foe)&&std::hypot(foe.x-eye.x,foe.z-eye.z)<2.4f){
                                in.attack=true;
                                // AIVERSE_RAID_USE_SKILLS=1: also the class skills in turn (HUD cooldown shots)
                                int& skillTurn=extractWalk.skillTurn;
                                if(std::getenv("AIVERSE_RAID_USE_SKILLS")&&hud.tick%9==0){in.attack=false;in.skillSlot=skillTurn%3+1;++skillTurn;}
                            }
                        }
                    }
                }
                if(std::getenv("AIVERSE_RAID_FIGHT"))in.attack=true;   // screenshots: the hero swings whenever ready
                if(std::getenv("AIVERSE_RAID_BLOCK")){in.block=true;in.attack=false;}   // screenshots: hold the block
                raidView->tick(in);
                raidAttackQueued=raidInteractQueued=raidSkillQueued=false;
                raidSkillSlot=0;raidTechniqueQueued=raidSwapQueued=false;
                raidAccumulated-=step;
            }
            raidAlpha=float(std::clamp(raidAccumulated*raidView->tickRate(),0.0,1.0));
        }
#endif
        // Streamed WorldScene GPU ownership is retired only at this
        // real device-frame boundary, before any new scene submissions.
        if(streamedScene && streamedScene->pendingGpuRetirements()!=0)
            (void)streamedScene->collectRetired(device);
        if(staticGeometry.pendingGpuRetirements()!=0)
            (void)staticGeometry.collectRetired(device);
        device.beginFrame(platform::framebufferWidth(),platform::framebufferHeight());
        // GPU query belongs to this FPS frame's command buffer. Unsupported
        // backends transparently use measured CPU callback time only.
        horizonFrameTiming.begin(device,streamedScene.get());
        gui.newFrame(dt);
        auto actor=client->predicted();viewTime+=dt;
        presentHaptics(std::clamp(dt,0.0,0.25),actor);
        updateCharacterAnimations(dt,actor);
        if(actor.reloadUntil&&!lastReload)audio.play("reload");
        lastReload=actor.reloadUntil;
        stepSound+=dt;
        if(actor.grounded&&actor.health>0&&!actor.prone&&!actor.vehicle&&actor.velocity.xz().lengthSq()>1_fx&&stepSound>0.38){audio.play("step");stepSound=0;}
        for(const auto& remote:client->snapshot().characters){
            auto it=heardShots.find(remote.slot);
            if(it!=heardShots.end()&&it->second.first==remote.life&&remote.shots>it->second.second){
                audio::PlayParams params;params.positional=remote.slot!=actor.slot;params.x=float(remote.pos.x.toDouble());params.y=float(remote.pos.y.toDouble());params.z=float(remote.pos.z.toDouble());
                params.volume=(remote.attachments[remote.weaponIndex]&2)?0.22f:0.7f;
                if(params.positional&&geometry.cast(actor.pos+Vec3{{},1_fx,{}},remote.pos-actor.pos).hit)params.volume*=0.25f;
                audio.play("shot"+std::to_string(remote.weaponIndex),params);
            }
            heardShots[remote.slot]={remote.life,remote.shots};
        }
        flash=std::max(0.0,flash-dt);hitFlash=std::max(0.0,hitFlash-dt);
        // Local predicted shot presentation only; never publish another
        // network or authoritative event. Four FX requests per frame max.
        const uint32_t fxLocalShots=shownLife==actor.life &&
            actor.shots>shownShots?std::min(uint32_t(actor.shots-shownShots),4u):0u;
        if(shownLife==actor.life) {
            if(actor.shots>shownShots)flash=0.09;
            if(actor.hits>shownHits)hitFlash=0.18;
        }
        shownLife=actor.life;shownShots=actor.shots;shownHits=actor.hits;
        const auto& weapon=config.weapons[std::min(size_t(actor.weaponIndex),config.weapons.size()-1)];
        snapshotAge+=dt;

        if(client->snapshot().tick!=lastSnapshotTick){previousSnapshot=received;received=client->snapshot();lastSnapshotTick=received.tick;snapshotAge=0;}
        float interpolation=float(std::min(1.0,snapshotAge*config.snapshotRate));
        // Map "floatingOrigin": false keeps the render origin at the world origin: small maps (a raid of a few hundred
        // metres) need no rebasing, and static GeometryScene draws and lightmap keys stay in absolute coordinates.
        world::Cell origin=map.getBool("floatingOrigin",true)?geometry.cell(actor.pos):world::Cell{0,0,0};
        bool fxOriginReady=true;
        if(fxOriginValid && origin!=fxOrigin) {
            if(!fxScene.resetScene()) fxOriginReady=false;
        }
        if(fxOriginReady) {
            fxOrigin=origin;
            fxOriginValid=true;
        }
        // If a reset could not safely run outside a GPU encoder, do not
        // enqueue or render VFX in mismatched floating-origin coordinates.
        // The next frame retries the reset before accepting new FX.
        Vec3 eye=actor.pos+Vec3{{},actor::stanceHeight(actor,config.motor)-Real::fromRatio(1,10),{}};
        auto localEye=visual(world::relativeTo(eye,origin,32));
        auto cameraLook=look;cameraLook.pitch+=float(actor.recoil.toDouble());
        // AIVERSE_ACTOR_POSE="x,y,z,yawDeg,pitchDeg": presentation-only camera for reproducible look screenshots
        // (absolute map metres; floatingOrigin false). Simulation and input are unchanged.
        if(static const char* pose=std::getenv("AIVERSE_ACTOR_POSE");pose&&*pose){
            float v[5]{};if(std::sscanf(pose,"%f,%f,%f,%f,%f",&v[0],&v[1],&v[2],&v[3],&v[4])==5){
                localEye={v[0],v[1],v[2]};cameraLook.yaw=std::fmod(v[3]/360.0f+1.0f,1.0f);cameraLook.pitch=v[4]/360.0f;}
        }
#ifdef DUNGEONREALM_RAID_VIEW
        if(raidView&&!std::getenv("AIVERSE_ACTOR_POSE")){render::float3 raidEye;float heading=0;if(raidView->heroEye(raidAlpha,raidEye,heading))localEye=raidEye;
            // fallen: the view's death camera over the body (no first-person look)
            float deadYaw=0,deadPitch=0;
            if(raidView->deathView(raidAlpha,raidEye,deadYaw,deadPitch)){localEye=raidEye;
                cameraLook.yaw=std::fmod(deadYaw/6.28318530718f+1.0f,1.0f);cameraLook.pitch=deadPitch/6.28318530718f;}}
#endif
        auto cam=cameraLook.camera(localEye);
        bool showLocalBody=false;
        if(actor.life!=shoulderLife || actor.vehicle || actor.health<=0)shoulder.reset();
        shoulderLife=actor.life;
        if(shoulder.enabled && !actor.vehicle && actor.health>0) {
            namespace boom=lib::gameplay::camera;
            const auto translation=Vec3{}-world::relativeTo(Vec3{},origin,32);
            const auto probe=[&](boom::V3 start,boom::V3 direction,float distance,float radius) {
                const auto fixed=[](float n){return fromQ16(int64_t(std::llround(double(n)*kQ16One)));};
                const Vec3 p{fixed(start.x),fixed(start.y),fixed(start.z)};
                const Vec3 d{fixed(direction.x*distance),fixed(direction.y*distance),fixed(direction.z*distance)};
                const auto r=fixed(radius);
                const auto hit=geometry.cast(translation+p,d,{r,r,r});
                return hit.hit?distance*float(hit.fraction.toDouble()):distance;
            };
            const auto standingHeight=shoulder.profile.height;
            shoulder.profile.height=std::min(standingHeight,float((eye.y-actor.pos.y).toDouble()));
            showLocalBody=shoulder.evaluate(visual(world::relativeTo(actor.pos,origin,32)),
                                            look.yaw,look.pitch,float(dt),probe,cam);
            shoulder.profile.height=standingHeight;
        }
        if(traversalLife!=actor.life || actor.health<=0 || actor.vehicle || !config.locomotion)
            localTraversal={};
        traversalLife=actor.life;
        if(config.locomotion && actor.health>0 && !actor.vehicle) {
            using Mode=lib::mechanics::LocomotionMode;
            const auto& predicted=client->predictedLocomotion();
            const auto mode=predicted.life==actor.life?predicted.state.mode:Mode::Ground;
            localTraversal.update(mode==Mode::WallRun?Traversal::Move::WallRun:
                                  mode==Mode::Grapple?Traversal::Move::Grapple:Traversal::Move::Normal,
                                  visual(actor.velocity),float(dt));
            localTraversal.applyCamera(cam);
        }
        // Race: chase camera behind the driven car, interpolated between the last two snapshots.
        const actor::Vehicle* ride=nullptr;const actor::Vehicle* rideBefore=nullptr;
        if(actor.vehicle&&client->snapshot().race.enabled){
            for(const auto& v:received.vehicles)if(v.id==actor.vehicle)ride=&v;
            for(const auto& v:previousSnapshot.vehicles)if(v.id==actor.vehicle)rideBefore=&v;
        }
        if(ride){
            auto at=visual(world::relativeTo(ride->pos,origin,32));float yaw=float(ride->yaw.toDouble());
            if(rideBefore){auto from=visual(world::relativeTo(rideBefore->pos,origin,32));at=from+(at-from)*interpolation;yaw=render::lerpTurns(float(rideBefore->yaw.toDouble()),yaw,interpolation);}
            cam=render::chaseCamera(at,yaw,chase);localEye=cam.eye();
        }
        if(aimHeld)cam.fovY=(weapon.range>=700_fx||(actor.attachments[actor.weaponIndex]&1))?0.28f:0.65f;
        audio::ListenerPose listener;auto globalEye=visual(eye);listener.pos[0]=globalEye.x;listener.pos[1]=globalEye.y;listener.pos[2]=globalEye.z;auto forward=render::normalize(cam.target-cam.eye());listener.forward[0]=forward.x;listener.forward[1]=forward.y;listener.forward[2]=forward.z;audio.setListener(listener);
        if(fxOriginReady && fxScene.enabled()) {
            // FPS-specific visual cue ID 1: local weapon fired; opt-in only.
            for(uint32_t i=0;i<fxLocalShots;++i) {
                fx::SpectraFxCue cue{};
                cue.id=1;
                cue.action=fx::SpectraFxCue::Action::Play;
                cue.position=localEye+forward*0.8f;
                cue.direction=forward;
                fxScene.enqueueCue(std::move(cue),true,fxScene.cueEpoch());
            }
            presentEntityEffects(float(std::clamp(dt,0.0,0.1)),actor,origin);
        }
        if(streamedScene)streamedScene->update(device,{&actor.pos,1});
        // Prepare GPU particle evolution outside render passes.
        if(fxOriginReady) fxScene.prepareGpu(float(std::clamp(dt,0.0,0.1)),cam);
        genericSceneView.beginScene(renderer,cam,
            device.framebufferWidth(),device.framebufferHeight());
        lightClock+=std::clamp(dt,0.0,0.1);
        addMapLights(origin);
        addLantern(cam,localEye);
        addLampFlicker(localEye,origin);
#ifdef DUNGEONREALM_RAID_VIEW
        if(raidView){
            std::vector<dungeonrealm::RaidLight> raidLights;raidView->lights(raidLights,raidAlpha,localEye);
            uint32_t key=0x52414400u;
            for(const auto& l:raidLights){
                if(l.halo>0)renderer.lights.addHalo(l.pos,l.halo,l.color,l.haloAlpha);
                if(l.intensity<=0)continue;
                render::PointLight light{l.pos,l.radius,l.color,l.intensity};light.key=++key;light.rank=l.intensity;renderer.lights.add(light);}
        }
#endif
        updateAmbientFx(cam,float(std::clamp(dt,0.0,0.1)),device.framebufferWidth(),device.framebufferHeight());
        if(fxOriginReady)
            fxScene.prepareCpu(float(std::clamp(dt,0.0,0.1)),cam,renderer.viewProj(),
                               device.framebufferWidth(),device.framebufferHeight());
        if(streamedScene)streamedScene->draw(renderer,origin,32);
        staticGeometry.draw(renderer);
        if(hasRoads){roads.collectRetired(device);roads.setWorldShift(visual(world::relativeTo(Vec3{},origin,32)));roads.draw(renderer,[](float,float){return 0.f;});}
        chunks.update(actor.pos,2,2,[&](const auto& file,auto& data){return platform::readContentFile(projectPrefix()+file,data);});
        for(const auto& [cell,boxes]:chunks.chunks())for(const auto& b:boxes) {
            (void)cell;
            auto base=Vec3{(b.min.x+b.max.x)/2,b.min.y,(b.min.z+b.max.z)/2};
            auto transform=render::mat4::translate(visual(world::relativeTo(base,origin,32)))*render::mat4::scale(visual(b.max-b.min));
            drawSceneMesh(transform,{0.4f,0.46f,0.5f,1});
        }
        Vec3 extent{600_fx,600_fx,600_fx};
        for(const auto& r:rotatedBoxes)if((r.center-actor.pos).xz().lengthSq()<extent.x*extent.x) {
            auto base=r.center-Vec3{{},r.half.y,{}};
            auto transform=render::mat4::translate(visual(world::relativeTo(base,origin,32)))*render::mat4::rotateY(float(r.yaw.toDouble())*6.28318530718f)*render::mat4::scale(visual(r.half*2_fx));
            drawSceneMesh(transform,{0.4f,0.46f,0.5f,1});
        }
        // Map "drawColliders": false: the map's look comes from its geometryScene models (lightmapped static meshes);
        // collider boxes stay collision only.
        if(map.getBool("drawColliders",true))for(auto id:geometry.query({actor.pos-extent,actor.pos+extent})) {
            if(chunks.enabled()&&id!=1&&id<actor::kBuildingColliderBase)continue;   // generated buildings are not in the chunk files
            if(id>=actor::kRotatedColliderBase&&!rotatedBoxes.empty())continue;      // triangles of rotated boxes: drawn above
            const auto& b=geometry.colliders().at(id).bounds;
            // Draw relative to the observer before converting coordinates to floating point.
            auto base=Vec3{(b.min.x+b.max.x)/2,b.min.y,(b.min.z+b.max.z)/2};
            auto transform=render::mat4::translate(visual(world::relativeTo(base,origin,32)))*render::mat4::scale(visual(b.max-b.min));
            drawSceneMesh(transform,id==1?render::float4{0.18f,0.23f,0.22f,1}:render::float4{0.4f,0.46f,0.5f,1});
        }
        // Stage remote character draws in one ordered View stream. Their
        // Poses are authored by characterPresentation above; the generic
        // View must never evaluate those graphs a second time.
        // Maintain prepared-packet LOD state without duplicating ECS clocks.
        genericSceneView.beginPreparedFrame();
        ::aiverse::view::ScenePacketBatch remotePackets;
        remotePackets.reserve(client->snapshot().characters.size());
        for(const auto& remote:client->snapshot().characters)
            if((remote.slot!=actor.slot || (showLocalBody && remote.life==actor.life)) &&
               (remote.health>0 || showRemoteDeathMontage(remote))) {
            auto position=visual(world::relativeTo(remote.pos,origin,32));
            for(const auto& old:previousSnapshot.characters)if(old.slot==remote.slot&&old.life==remote.life&&old.health>0) {
                auto before=visual(world::relativeTo(old.pos,origin,32));position=before+(position-before)*interpolation;break;
            }
            if(remote.slot==actor.slot)position=visual(world::relativeTo(actor.pos,origin,32));
            bool animated=false;
            if(characterModel) {
                const auto found=characterEntities.find(remote.slot);
                if(found!=characterEntities.end()) {
                    render::ModelDraw draw;
                    draw.model=characterModel.get();
                    // Snapshot owns material/node overrides for the entire
                    // ordered submit; characterModel owns the GPU resources.
                    if(characterAppearance) {
                        draw.materials=&characterAppearance->materials;
                        draw.nodeMaterial=&characterAppearance->nodeMaterial;
                        draw.variant=characterAppearance->variant;
                        draw.geometry=characterAppearance->geometry;
                    }
                    draw.persistentId=uint64_t(remote.slot);
                    const float yaw=remote.slot==actor.slot?look.yaw*6.28318530718f:
                        float(remote.yaw.toDouble()*6.283185307179586);
                    draw.world=render::mat4::translate(position+render::float3{0,characterHeightOffset,0})
                        *render::mat4::rotateY(yaw)
                        *render::mat4::scale({characterScale,characterScale,characterScale});
                    if(config.locomotion) {
                        const auto& traversal=characterPresentation.get<Traversal>(found->second);
                        if(traversal.wall>0 || traversal.pull>0)draw.world=draw.world*traversal.body();
                    }
                    draw.team=remote.team==actor.team?render::float3{.1f,.5f,.9f}:render::float3{.9f,.2f,.1f};
                    const auto submitCharacter=[&](const render::ModelDraw& packetDraw) {
                        ::aiverse::view::Object packet;
                        // The generic published Asset is the source of
                        // material, geometry and Model revision identity.
                        // The native host supplies only the current resolved
                        // pose/bake, world transform and appearance overrides.
                        const bool published=characterAppearance &&
                            characterAppearance->model==characterModel.get() &&
                            characterAppearance->packetWithBindings(
                                packetDraw.world,{},nullptr,packet);
                        if(published) {
                            packet.draw.persistentId=packetDraw.persistentId;
                            packet.draw.team=packetDraw.team;
                            packet.draw.pose=packetDraw.pose;
                            packet.draw.nodeWorld=packetDraw.nodeWorld;
                            packet.draw.baked=packetDraw.baked;
                        } else packet.draw=packetDraw; // old unbound fallback
                        packet.id=remote.slot;
                        packet.generation=remote.life;
                        packet.animationModel=characterModel.get();
                        packet.animationModelGeneration=characterAppearance
                            ?characterAppearance->modelPublicationGeneration:0;
                        // Animation was evaluated ONCE in the host's
                        // presentation World. A published Asset may contain
                        // a Graph, but prepared packets must not create a
                        // competing View-owned evaluator.
                        packet.graph.reset();
                        remotePackets.add(std::move(packet));
                    };
                    if(characterBakedCrowd) {
                        const auto* sample=characterPresentation.tryGetConst<
                            motionweave::AnimationCrowdSampleComponent>(found->second);
                        if(sample && sample->valid) {
                            draw.baked=&sample->sample;
                            submitCharacter(draw);
                            animated=true;
                        }
                    } else {
                        const auto* posed=characterPresentation.tryGetConst<
                            motionweave::AnimationPoseComponent>(found->second);
                        if(posed && posed->valid) {
                            draw.nodeWorld=&posed->matrices;
                            draw.pose=&posed->local;
                            submitCharacter(draw);
                            animated=true;
                        }
                    }
                }
            }
            if(!animated) {
                auto transform=render::mat4::translate(position)*render::mat4::scale({0.6f,float(actor::stanceHeight(remote,config.motor).toDouble()),0.6f});
                ::aiverse::view::MeshObject fallback;
                fallback.mesh=&cube;
                fallback.world=transform;
                fallback.color=remote.team==actor.team
                    ?render::float4{0.1f,0.5f,0.9f,1}
                    :render::float4{0.9f,0.2f,0.1f,1};
                remotePackets.add(std::move(fallback));
            }
        }
        // Precomputed model/mesh packets are intentionally NOT passed to
        // View::update: the client has already advanced MotionWeave once
        // and copying them into another presentation World would double
        // animate or reset montage/phase state.
#ifdef DUNGEONREALM_RAID_VIEW
        if(raidView){
            raidView->animate(raidLeft||(raidHud&&raidHud->pauses()&&raidView->local())?0.0:dt,raidAlpha,localEye);
            raidEffects();
            raidView->submit(remotePackets,raidAlpha,localEye);
            if(!std::getenv("AIVERSE_ACTOR_POSE"))
            {
                dungeonrealm::RaidView::ViewFrame vf;
                vf.worldFovY=cam.fovY;vf.dt=float(dt);
                vf.aspect=float(device.framebufferWidth())/float(std::max(1,int(device.framebufferHeight())));
#if defined(__ANDROID__) || (defined(__APPLE__) && TARGET_OS_IPHONE)
                vf.mobile=true;
#endif
                if(const char* m=std::getenv("AIVERSE_RAID_MOBILE_VIEW"))vf.mobile=*m=='1';
                raidView->submitViewModel(remotePackets,localEye,cameraLook.yaw*6.28318530718f,cameraLook.pitch*6.28318530718f,vf);
            }
        }
#endif
        genericSceneView.submitPackets(renderer,remotePackets);
        // Generic ordered View packet stream: the host creates ordinary
        // geometry draws without exposing gameplay meaning to the renderer.
        ::aiverse::view::ScenePacketBatch worldPackets;
        worldPackets.reserve(
            client->snapshot().loot.size()+client->snapshot().vehicles.size()+
            client->snapshot().projectiles.size()+
            client->snapshot().lastStanding.crates.size()+1);
        auto box=[&](Vec3 pos,render::float3 size,render::float4 color){
            ::aiverse::view::MeshObject item;
            item.mesh=&cube;
            item.world=render::mat4::translate(
                visual(world::relativeTo(pos,origin,32)))*
                render::mat4::scale(size);
            item.color=color;
            worldPackets.add(item);
        };
        for(const auto& loot:client->snapshot().loot)box(loot.pos,{0.35f,0.35f,0.35f},{0.9f,0.75f,0.15f,1});
        for(const auto& v:client->snapshot().vehicles)if(v.health>0){
            // Oriented car body; in a race each racer's car has its own colour (own car: gold).
            render::float4 color{0.2f,0.5f,0.25f,1};
            if(client->snapshot().race.enabled){static const render::float4 palette[8]={{0.85f,0.2f,0.2f,1},{0.2f,0.45f,0.9f,1},{0.25f,0.75f,0.35f,1},{0.9f,0.55f,0.15f,1},{0.65f,0.3f,0.85f,1},{0.2f,0.75f,0.8f,1},{0.85f,0.85f,0.85f,1},{0.35f,0.35f,0.4f,1}};
                color=v.driver==client->snapshot().localSlot?render::float4{0.95f,0.78f,0.2f,1}:palette[(v.driver+7)%8];}
            ::aiverse::view::MeshObject item;item.mesh=&cube;
            const render::float3 ground=visual(world::relativeTo(v.pos,origin,32));
            const float yawRad=float(v.yaw.toDouble())*6.28318530718f;
            const render::float3 forward{std::sin(yawRad),0,std::cos(yawRad)};
            // V1 suspension (VehicleBodyPresentation.h): with a local authoritative server the typed vehicle's body
            // pitches, rolls and drops, and each wheel follows its spring (kerbs included via the step telemetry).
            // A remote client's snapshot carries no body state: the body stays level there (docs/fps.md).
            ::aiverse::view::VehicleBodyPose body;const vehicles::VehicleType* bodyType=nullptr;
            if(server){
                const Simulation& sim=server->simulation();const auto& host=server->module();
                const Entity e=host.vehicleEntity(sim,v.id);
                if(const auto* drive=e.valid()?vehicles::driveOf(sim.world(),e):nullptr)
                    if((bodyType=host.vehicleType(drive->type))){
                        const auto* t=host.vehicleTelemetry(e);
                        body=t?::aiverse::view::vehicleBodyPose(bodyType->def,drive->controller,*t) : ::aiverse::view::vehicleBodyPose(bodyType->def,drive->controller);
                    }
            }
            const render::mat4 frame=::aiverse::view::vehicleBodyFrame(body,ground,forward,1);
            // suspended types: a narrower body above the wheels so the wheels show beside it; others keep the plain box
            item.world=body.active?frame*render::mat4::translate(ground)*render::mat4::rotateY(yawRad)*render::mat4::translate({0,0.45f,0})*render::mat4::scale({1.5f,0.95f,4})
                                  :render::mat4::translate(ground)*render::mat4::rotateY(yawRad)*render::mat4::scale({2,1.4f,4});
            item.color=color;worldPackets.add(item);
            if(body.active&&bodyType)for(uint8_t i=0;i<body.wheels;++i){
                // wheel: a dark box at its hub (radius above the ground, rest place + spring lift), oriented with the body
                const auto& wd=bodyType->def.wheeled.wheels[i];const float r=float(wd.radius.toDouble());
                const auto hub=::aiverse::view::vehicleWheelHub(body,i,ground,forward,1,{float(wd.offset.x.toDouble()),r,float(wd.offset.z.toDouble())});
                ::aiverse::view::MeshObject wheel;wheel.mesh=&cube;wheel.color={0.08f,0.08f,0.09f,1};
                const render::mat4 tilt=frame*render::mat4::rotateY(yawRad);
                wheel.world=render::mat4::translate(hub)*render::mat4::translate(-tilt.transformPoint({0,0,0}))*tilt*render::mat4::translate({0,-r,0})*render::mat4::scale({0.3f,2*r,2*r});
                worldPackets.add(wheel);
            }
        }
        for(const auto& projectile:client->snapshot().projectiles){
            if(projectile.kind==4){auto r=float(config.systems.smokeRadius.toDouble());box(projectile.pos-Vec3{{},config.systems.smokeRadius,{}},{r*2,r*2,r*2},{0.65f,0.68f,0.7f,1});}
            else box(projectile.pos,{0.15f,0.15f,0.15f},projectile.kind?render::float4{0.2f,0.3f,0.15f,1}:render::float4{1,0.8f,0.2f,1});
        }
        if(client->snapshot().match.planted)box(client->snapshot().match.bombPos,{0.4f,0.3f,0.3f},{1,0.2f,0.1f,1});
        genericSceneView.submitPackets(renderer,worldPackets);
        worldPackets.clear();
        // Preserve the original intermediate zone wall ordering. Its host
        // primitive adapter can migrate later without moving this pass.
        actor::view::drawZoneWall(renderer,cube,client->snapshot().lastStanding,actor.pos,origin,visual);
        for(const auto& c:client->snapshot().lastStanding.crates)box(c,{1.2f,1.2f,1.2f},{0.95f,0.6f,0.1f,1});
        genericSceneView.submitPackets(renderer,worldPackets);
        gfx::PassDesc pass;pass.clearColor[0]=0.2f;pass.clearColor[1]=0.28f;pass.clearColor[2]=0.36f;
        if(map["lighting"].isObject()){const auto f=renderer.lighting.fogColor;pass.clearColor[0]=f.x;pass.clearColor[1]=f.y;pass.clearColor[2]=f.z;}   // indoor maps: the void is the fog
        const bool post=prismaOn&&prisma.active();
        renderer.render(pass,post?&prisma:nullptr);
        if(fxOriginReady) fxScene.render(renderer.lighting,renderer.viewProj(),cam,&renderer);
        if(ambientFxOn)ambientFx.renderScene(renderer,{renderer.lighting.fogColor,renderer.lighting.fogDensity});
        if(post)renderer.resolvePrisma();
        if(prismaOn)prisma.collectGpuRetirements();
        static const bool hideUi=std::getenv("AIVERSE_HIDE_UI")!=nullptr;   // clean look screenshots
        bool offscreenHud=hideUi;
#ifdef DUNGEONREALM_RAID_VIEW
        offscreenHud=offscreenHud||raidView!=nullptr;   // the raid draws its own HUD
#endif
        ImGui::SetNextWindowPos(offscreenHud?ImVec2{-4000,-4000}:ImVec2{16,16});ImGui::SetNextWindowBgAlpha(0.65f);
        ImGui::Begin("##fps",nullptr,ImGuiWindowFlags_NoDecoration|ImGuiWindowFlags_AlwaysAutoResize|ImGuiWindowFlags_NoInputs);
        auto text=lang.tr("actor.status",i18n::Args().num("health",actor.health).num("ammo",actor.ammo).num("reserve",actor.reserve).num("tick",client->snapshot().tick));
        if(!client->snapshot().race.enabled)ImGui::TextUnformatted(text.c_str());   // a race shows its own HUD (engine/ui/RaceHud.h), no weapons
        if((streamedScene&&!streamedScene->status().complete())||(server&&server->module().streamingStatus()&&!server->module().streamingStatus()->complete()))ImGui::TextUnformatted(lang.tr("actor.worldLoading").c_str());
        if(!client->snapshot().race.enabled){
        ImGui::TextUnformatted(lang.tr(weapon.nameKey).c_str());
        if(actor.reloadUntil)ImGui::TextUnformatted(lang.tr("actor.reloading").c_str());
        else if(actor.ammo==0)ImGui::TextUnformatted(lang.tr("actor.empty").c_str());
        for(size_t i=0;i<config.weapons.size();++i) {
            auto label=lang.tr("actor.weaponSlot",i18n::Args().num("slot",int(i+1)).str("weapon",lang.tr(config.weapons[i].nameKey)));
            ImGui::TextColored(i==actor.weaponIndex?ImVec4(1,0.8f,0.3f,1):ImVec4(0.6f,0.65f,0.7f,1),"%s",label.c_str());
        }
        }   // !client->snapshot().race.enabled
        ImGui::PushTextWrapPos(580);ImGui::TextUnformatted(lang.tr(!client->ready()?"actor.connecting":client->snapshot().race.enabled?"race.controls":"actor.controls").c_str());ImGui::PopTextWrapPos();
        if(!client->connected())ImGui::TextUnformatted(lang.tr("actor.disconnected").c_str());
        if(client->snapshot().winner)ImGui::TextUnformatted(lang.tr("actor.finished").c_str());
        if(characterModel && characterAnimationStatsEnabled) {
            ImGui::Text("MotionWeave: %s (%zu visible)",
                characterBakedCrowd?"GPU baked":"CPU graph",
                backendOptions.visibleActors);
            if(!characterBakedCrowd) {
                ImGui::Text("Workers %zu | Safe %zu | Callback %zu | Jobs %zu",
                    lastAnimationStats.workerThreads,lastAnimationStats.parallelEntities,
                    lastAnimationStats.serialEntities,lastAnimationStats.batches);
                ImGui::Text("Pose %.3fms | Callback %.3fms | Est. work %zu",
                    lastAnimationStats.workerPhaseMs,lastAnimationStats.serialPhaseMs,
                    lastAnimationStats.estimatedSafeCost);
            }
        }
        if(config.systems.enabled&&!client->snapshot().race.enabled){
            auto stats=lang.tr("actor.systems.status",i18n::Args().num("armor",actor.armor).num("money",actor.money));ImGui::TextUnformatted(stats.c_str());
            if(actor.downed)ImGui::TextUnformatted(lang.tr("actor.downed").c_str());
            if(actor.health<=0)ImGui::TextUnformatted(lang.tr("actor.dead").c_str());
            if(actor.activeAction!=actor::Action::None){auto remaining=std::max(0,int(actor.actionUntil)-int(client->snapshot().tick));ImGui::TextUnformatted(lang.tr("actor.action",i18n::Args().num("seconds",(remaining+int(config.tickRate)-1)/int(config.tickRate))).c_str());}
            ImGui::PushTextWrapPos(580);ImGui::TextUnformatted(lang.tr("actor.systems.controls").c_str());ImGui::PopTextWrapPos();
            if(held("ShowInventory"))for(auto item:actor.bag)ImGui::TextUnformatted(lang.tr("actor.item",i18n::Args().str("name",lang.tr("actor.item."+std::to_string(item.type))).num("count",item.count)).c_str());
            if(config.mode=="bomb")ImGui::TextUnformatted(lang.tr("actor.round",i18n::Args().num("round",client->snapshot().round).num("a",client->snapshot().match.scoreA).num("b",client->snapshot().match.scoreB).num("bomb",client->snapshot().match.planted?std::max(0,int(client->snapshot().match.bombExplodes)-int(client->snapshot().tick))/int(config.tickRate):0)).c_str());
        }
        ImGui::End();
        drawInputSettings();
        auto* draw=ImGui::GetForegroundDrawList();float x=platform::windowWidth()/2,y=platform::windowHeight()/2;
        bool raidTouchUi=false;
#ifdef DUNGEONREALM_RAID_VIEW
        raidTouchUi=raidHud&&raidHud->phone();   // the raid HUD draws its own stick and buttons
#endif
        if(touchMode&&!raidTouchUi){
            float bx=0,by=0,kx=0,ky=0;touchMove.geometry(float(platform::windowWidth()),float(platform::windowHeight()),bx,by,kx,ky);
            draw->AddCircle({bx,by},touchMove.config().radius,IM_COL32(255,255,255,90),48,3);
            draw->AddCircleFilled({kx,ky},26,IM_COL32(255,255,255,touchMove.active()?150:70));
            const auto a=attackButton(),j=jumpButton();
            draw->AddCircleFilled({a.x,a.y},a.r,IM_COL32(200,70,50,touchAttack?220:130));
            draw->AddCircleFilled({j.x,j.y},j.r,IM_COL32(90,140,200,130));
        }
        bool raidMode=false;
#ifdef DUNGEONREALM_RAID_VIEW
        if(raidView){
            // Raid HUD: ui/hud.rml on RmlUi (stage 4), drawn after the scene and under ImGui's debug windows.
            raidMode=true;
            if(raidHud&&raidUi&&!hideUi){
                const auto hudStart=std::chrono::steady_clock::now();
#if defined(__ANDROID__) || defined(__EMSCRIPTEN__)
                const uint64_t hudDraws0=gfx::g_glSpikeDraws;
#endif
                raidHud->layout(*raidUi,device.framebufferWidth(),device.framebufferHeight());
                if(raidHud->phone()){float sx=0,sy=0;if(touchMove.active())touchMove.value(sx,sy);raidHud->setStick(touchMove.active(),sx,sy);}
                {const render::mat4 vp=renderer.viewProj();
                 raidHud->setProjector([vp](render::float3 p,float& u,float& v){
                    const float x=vp.at(0,0)*p.x+vp.at(0,1)*p.y+vp.at(0,2)*p.z+vp.at(0,3);
                    const float y=vp.at(1,0)*p.x+vp.at(1,1)*p.y+vp.at(1,2)*p.z+vp.at(1,3);
                    const float w=vp.at(3,0)*p.x+vp.at(3,1)*p.y+vp.at(3,2)*p.z+vp.at(3,3);
                    if(w<.05f)return false;
                    u=x/w*.5f+.5f;v=.5f-y/w*.5f;return true;});}
                raidHud->update(raidView->hud(),dt);
                const auto hudFilled=std::chrono::steady_clock::now();
                raidUi->update();
                const auto hudUpdated=std::chrono::steady_clock::now();
                spikePerf.hudFillMs+=std::chrono::duration<double,std::milli>(hudFilled-hudStart).count();
                spikePerf.hudUpdateMs+=std::chrono::duration<double,std::milli>(hudUpdated-hudFilled).count();
                raidUi->render();
                // CPU time of the HUD (model fill, layout, RmlUi update and draw submission) and its draw calls
                spikePerf.hudMs+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-hudStart).count();
#if defined(__ANDROID__) || defined(__EMSCRIPTEN__)
                spikePerf.hudDraws+=gfx::g_glSpikeDraws-hudDraws0;
#endif
            }
        }
#endif
        if(!ride&&!raidMode){   // no crosshair and no weapon while racing at the wheel
        draw->AddLine({x-5,y},{x+5,y},IM_COL32_WHITE,1.5f);draw->AddLine({x,y-5},{x,y+5},IM_COL32_WHITE,1.5f);
        if(hitFlash>0) {
            for(float sign:{-1.f,1.f}){draw->AddLine({x+sign*8,y+8},{x+sign*14,y+14},IM_COL32(255,100,60,255),2);draw->AddLine({x+sign*8,y-8},{x+sign*14,y-14},IM_COL32(255,100,60,255),2);}
        }
        // Procedural placeholder viewmodel: distinct silhouettes, no external art dependency.
        float w=float(platform::windowWidth()),h=float(platform::windowHeight());
        float gx=w*(aimHeld?0.5f:0.65f),gy=h*(aimHeld?0.65f:0.79f)+float(flash)*110;
        if(actor.velocity.xz().lengthSq()>1_fx)gy+=std::sin(float(viewTime)*10)*3;
        if(actor.reloadUntil)gy+=45+std::sin(float(viewTime)*8)*20;
        float barrel=weapon.pellets>1?35.f:(weapon.range>=700_fx?13.f:22.f);
        draw->AddQuadFilled({gx-38,h},{gx+70,h},{gx+35,gy+45},{gx-25,gy+45},IM_COL32(44,51,59,255));
        draw->AddRectFilled({gx-barrel,gy},{gx+barrel,gy+105},IM_COL32(80,91,103,255),4);
        draw->AddRectFilled({gx-5,gy-5},{gx+5,gy+10},IM_COL32(160,175,185,255),2);
        if(flash>0){draw->AddTriangleFilled({gx-35,gy-10},{gx+30,gy-5},{gx,gy-70},IM_COL32(255,210,70,230));draw->AddLine({gx,gy-30},{x,y},IM_COL32(255,225,140,150),1.5f);}
        if(aimHeld&&(weapon.range>=700_fx||(actor.attachments[actor.weaponIndex]&1))){
            float radius=h*0.38f;draw->AddRectFilled({0,0},{x-radius,h},IM_COL32_BLACK);draw->AddRectFilled({x+radius,0},{w,h},IM_COL32_BLACK);draw->AddRectFilled({x-radius,0},{x+radius,y-radius},IM_COL32_BLACK);draw->AddRectFilled({x-radius,y+radius},{x+radius,h},IM_COL32_BLACK);draw->AddCircle({x,y},radius,IM_COL32_BLACK,64,12);draw->AddLine({x-radius,y},{x+radius,y},IM_COL32_BLACK);draw->AddLine({x,y-radius},{x,y+radius},IM_COL32_BLACK);
        }
        for(const auto& cloud:client->snapshot().projectiles)if(cloud.kind==4&&(actor.pos-cloud.pos).lengthSq()<config.systems.smokeRadius*config.systems.smokeRadius)draw->AddRectFilled({0,0},{w,h},IM_COL32(165,170,175,250));
        if(actor.blindUntil>client->snapshot().tick){auto remain=actor.blindUntil-client->snapshot().tick;auto alpha=int(std::min(1.0,double(remain)/std::max(1u,config.systems.flashTicks))*255);draw->AddRectFilled({0,0},{w,h},IM_COL32(255,255,255,alpha));}
        }   // !ride
        actor::view::drawLastStandingHud(lang,client->snapshot(),actor,config);
        ui::drawRaceHud(lang,client->snapshot().race,client->snapshot().tick,config.tickRate);
        gui.render();device.endPass();device.endFrame();
        horizonFrameTiming.finish(streamedScene.get(),frameStarted);
    }
    void shutdown(gfx::Device& device) {
        if(!gpuLifetime || !gpuLifetime->lease().validFor(device))
            throw std::logic_error("FPS shutdown GPU device generation expired");
        horizonFrameTiming.detach(device);
        if(ambientFxOn){ambientFx.shutdown();ambientFxOn=false;}
        fxScene.shutdown();
        characterScheduler.reset();
#ifdef DUNGEONREALM_RAID_VIEW
        raidHud.reset();
        if(raidUi){raidUi->shutdown();raidUi.reset();}
                if(raidView){raidView->release(device);raidView.reset();}
#endif
        characterEntities.clear();
        characterLives.clear();
        characterActions.clear();
        characterMontages.clear();
        characterGraph.reset();
        characterAppearance.reset();
        characterAppearanceRegistry.clear();
        if(characterModel) {
            render::releaseModel(device,*characterModel);
            characterModel.reset();
        }
        if(streamedScene)streamedScene->shutdown(device);
        localTraversal={};traversalLife=0;
        server.reset();client.reset();
        staticGeometry.shutdown(device);
        if(hasRoads)roads.shutdown(device);
        platform::setPointerLock(false);
        renderer.setBakedLighting(nullptr);baked.release();
        if(prismaOn){prisma.shutdown();prismaOn=false;}
        audio.shutdown();gui.shutdown();renderer.shutdown();
        device.destroyBuffer(cube.vb);
        device.destroyBuffer(cube.ib);
        // gfx::Device is still alive: all known FPS device allocations have
        // been submitted for release before the old generation is retired.
        gpuLifetime->retire();
        gpuLifetime.reset();
    }
};
void configureProject(App& app,const std::string& project,const actor::Project& data) {
    app.projectRoot=project;
    app.contentReader=platform::makeContentReader(project);
    app.rules=data.rules;
    app.manifest=data.manifest;
    app.mapFile=data.mapFile;
    app.map=data.map;
    app.config=actor::readConfig(app.rules);
    app.hapticsBlock=data.manifest["haptics"];
}
void openLocalAuthority(App& app) {
    app.server=std::make_unique<net::authority::Server>(app.rules,app.map,1,app.contentReader);
    auto pair=net::makeLoopbackPair();
    app.server->attach(1,std::move(pair.first));
    app.client=std::make_unique<net::authority::Client>(app.rules,app.map,std::move(pair.second),app.contentReader);
}
namespace {
struct ProjectSwitch {bool pending=false,local=true;std::string next,current;size_t mapIndex=0;};
ProjectSwitch& projectSwitch() {static ProjectSwitch s;return s;}
actor::Project readActorProject(const std::string& project,size_t mapIndex) {
    return actor::readProject([&](const auto& file,auto& text){
        return platform::readContentFile((project.empty()?std::string():project+"/")+file,text);},mapIndex);
}
// The App of the open project, replaced between frames when the game asks for another project. The switch
// runs behind the next project's loading screen (game.json "splash" "mapLoading", splash::resolveMapBlock):
// the first frame draws the screen, the next closes the open App, the next opens the new one, then it fades in.
struct ActorHost {
    std::unique_ptr<App> app=std::make_unique<App>();
    bool ready=false;                      // app is initialised (shutdown must not touch a half-made one)
    std::unique_ptr<splash::Boot> loading;  // the switch in progress
    std::chrono::steady_clock::time_point started;
    void init(gfx::Device& device){app->init(device);ready=true;}
    void frame(gfx::Device& device,double dt) {
        if(!loading&&projectSwitch().pending)begin(device);
        if(!loading){app->frame(device,dt);return;}
        loading->frame(device,dt);
        if(!loading->booting()){loading.reset();}
    }
    void event(const platform::Event& e) {
        if(!loading){app->event(e);return;}
        using E=platform::EventType;
        if(loading->loading()){if(e.type==E::MouseDown||e.type==E::TouchBegin||(e.type==E::KeyDown&&!e.repeat))loading->skip();return;}
        if(ready)app->event(e);   // fading in: the new project already plays
    }
    void shutdown(gfx::Device& device) {
        if(loading){loading->shutdown();loading.reset();}
        if(ready)app->shutdown(device);
        ready=false;
    }
    void begin(gfx::Device& device) {
        auto& sw=projectSwitch();
        sw.pending=false;
        started=std::chrono::steady_clock::now();
        // Read the next project first: a missing one leaves the open project running.
        auto data=std::make_shared<actor::Project>();
        try {*data=readActorProject(sw.next,sw.mapIndex);}
        catch(const std::exception& e){std::fprintf(stderr,"[project] cannot open %s: %s\n",sw.next.c_str(),e.what());return;}
        const std::string next=sw.next;
        splash::Choice choice;
        try {choice=splash::resolveMapBlock(data->manifest["splash"]);}
        catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());choice.block=splash::defaultBlock();}
        splash::Boot::Hooks h;
        h.steps=2;
        h.weight=[](int i){return i==0?.2f:.8f;};
        h.step=[this,data,next](gfx::Device& dev,int i) {
            if(i==0) {
                dev.waitForResourceIdle();
                if(ready)app->shutdown(dev);
                ready=false;
                app=std::make_unique<App>();
                configureProject(*app,next,*data);
                openLocalAuthority(*app);
            } else {
                app->init(dev);ready=true;
                projectSwitch().current=next;
                std::fprintf(stderr,"[project] opened %s in %.2f s\n",next.c_str(),
                             std::chrono::duration<double>(std::chrono::steady_clock::now()-started).count());
            }
        };
        h.frame=[this](gfx::Device& dev,double dt){if(ready)app->frame(dev,dt);};
        h.pixelScale=[]{return platform::dpiScale();};
        auto read=[next](const std::string& path,std::string& out) {
            if(path.rfind("engine/",0)==0&&platform::readContentFile(path,out))return true;
            return platform::readContentFile(next.empty()?path:next+"/"+path,out);
        };
        loading=std::make_unique<splash::Boot>();
        loading->init(device,choice.off?Json::fromBool(false):choice.block,client::hostBootMode(),read,std::move(h));
        if(!loading->booting())loading.reset();   // no screen ("mapLoading": false): the steps ran inside init
    }
};
}
struct ActorViewScope {
    platform::HostedView* previous=platform::hostedView();
    ImGuiContext* context=ImGui::GetCurrentContext();
    explicit ActorViewScope(platform::HostedView& view){platform::setHostedView(&view);}
    ~ActorViewScope(){platform::setHostedView(previous);ImGui::SetCurrentContext(context);}
};
class StudioActorClient final : public client::HostedActorClient {
public:
    StudioActorClient(gfx::Device& device,const std::string& project,const std::string& assets,size_t mapIndex)
        :device_(device) {
        view_.contentRoot=project;
        view_.engineAssets=assets;
        ActorViewScope scope(view_);
        const auto data=actor::readProject([&](const auto& file,auto& text){
            return platform::readContentFile(project+"/"+file,text);
        },mapIndex);
        configureProject(app_,project,data);
        openLocalAuthority(app_);
    }
    ~StudioActorClient() override {
        if(initialized_) {
            ActorViewScope scope(view_);
            device_.waitForResourceIdle();
            app_.shutdown(device_);
        }
    }
    Simulation& simulation() override {return app_.server->simulation();}
    const render::GeometryScene* staticGeometry() const override {
        return initialized_ ? &app_.staticGeometry : nullptr;
    }
    unsigned localPlayerSlot() const override {
        return app_.client && app_.client->ready() ? app_.client->snapshot().localSlot : 0;
    }
    bool paused() const override {return paused_;}
    void pause(bool value) override {
        if(value && !paused_) {
            platform::Event lost{};
            lost.type=platform::EventType::FocusLost;
            event(lost);
        }
        paused_=value;
        stepPending_=false;
        app_.accumulated=0;
    }
    void step() override {if(paused_)stepPending_=true;}
    void frame(int w,int h,float pw,float ph,double dt) override {
        view_.fbWidth=w;view_.fbHeight=h;
        view_.width=pw;view_.height=ph;view_.scale=float(w)/pw;
        ActorViewScope scope(view_);
        if(!initialized_) {app_.init(device_);initialized_=true;}
        const auto before=simulation().tick();
        // No optional local: GCC -Wmaybe-uninitialized flags copying a disengaged std::optional<unsigned>.
        if(paused_) app_.frame(device_,dt,stepPending_?1u:0u);
        else app_.frame(device_,dt);
        if(simulation().tick()!=before) stepPending_=false;
    }
    void event(const platform::Event& event) override {
        if(initialized_) {ActorViewScope scope(view_);app_.event(event);}
    }
private:
    gfx::Device& device_;
    platform::HostedView view_;
    App app_;
    bool initialized_=false,paused_=false,stepPending_=false;
};
}
void client::requestProject(const std::string& project,size_t mapIndex) {
    auto& sw=projectSwitch();
    if(!sw.local){std::fprintf(stderr,"[project] %s refused: a network client keeps its project\n",project.c_str());return;}
    sw.pending=true;sw.next=project;sw.mapIndex=mapIndex;
    std::fprintf(stderr,"[project] requested %s\n",project.c_str());
}
const std::string& client::currentProject() {return projectSwitch().current;}
std::string client::siblingProject(const std::string& name) {
    const std::string& current=projectSwitch().current;
    const size_t slash=current.find_last_of("/\\");
    return slash==std::string::npos?name:current.substr(0,slash+1)+name;
}
std::unique_ptr<client::HostedActorClient> client::HostedActorClient::open(gfx::Device& device,
        const std::string& project,const std::string& assets,size_t mapIndex) {
    return std::make_unique<StudioActorClient>(device,project,assets,mapIndex);
}
// Actor projects (game.json "module": "actor") in the one game client (apps/client/main.cpp dispatches here).
int actorClientMain(int argc,char** argv) {
    try {
        ActorHost host;App& app=*host.app;
#if defined(AIVERSE_SOURCE_DIR)
        auto engineRoot=platform::resolveEngineDir(AIVERSE_SOURCE_DIR,argv[0]);
        std::string project=aiverse::platform::templatesDir(engineRoot)+"/fps_training";
#else
        // Packaged client (Android, iOS, web): the project is the content root of the package.
        std::string project;
#endif
        size_t mapIndex=0;
        std::string sessionTokenFile,connect;
        for(int i=1;i<argc;++i){std::string arg=argv[i];if(arg=="--project"&&i+1<argc)project=argv[++i];else if(arg=="--connect"&&i+1<argc)connect=argv[++i];else if(arg=="--map-index"&&i+1<argc){const std::string index=argv[++i];if(index.empty()||index.find_first_not_of("0123456789")!=std::string::npos)throw std::runtime_error("Invalid map index");mapIndex=std::stoull(index);}else if(arg=="--session-token-file"&&i+1<argc)sessionTokenFile=argv[++i];else if(arg=="--listen")app.listen=true;else throw std::runtime_error("usage: AiverseGame --project DIR [--map-index N] [--connect udp://host:27100 | --listen] [--session-token-file FILE]");}
#if defined(AIVERSE_SOURCE_DIR)
        project=std::filesystem::absolute(project).string();
        std::filesystem::current_path(engineRoot);
#endif
        if(!sessionTokenFile.empty()&&(app.listen||connect.empty()))throw std::runtime_error("session token requires --connect");
        if(app.listen&&!connect.empty())throw std::runtime_error("choose --listen or --connect");
        // A package with several projects names the first in the content root's game.json "project".
        if(project.empty()){std::string text;if(platform::readContentFile("game.json",text))project=Json::parse(text).getStr("project");}
        auto data=readActorProject(project,mapIndex);
        configureProject(app,project,data);
        projectSwitch().current=project;projectSwitch().local=connect.empty()&&!app.listen;
        if(connect.empty()) {
            openLocalAuthority(app);
#ifndef __EMSCRIPTEN__
            if(app.listen&&(!app.udp.open(27100)||!app.ws.open(27101)))throw std::runtime_error("cannot open listen server");
#endif
        } else {auto conn=net::connectTo(connect);if(!conn)throw std::runtime_error("invalid server address");if(!sessionTokenFile.empty()){std::ifstream tokenFile(sessionTokenFile);std::string token;std::getline(tokenFile,token);if(!tokenFile||!aiverse::lib::session::detail::tokenValid(token))throw std::runtime_error("invalid session token file");conn=std::make_unique<aiverse::lib::session::ClientAdmission>(std::move(conn),std::move(token));}app.client=std::make_unique<net::authority::Client>(app.rules,app.map,std::move(conn),app.contentReader);}
        platform::AppConfig cfg;cfg.title="AIVERSE FPS";cfg.width=1280;cfg.height=720;
        // AIVERSE_WINDOW_SIZE=WxH: the window size (captures in a phone's aspect, e.g. 1600x737 for 2.17:1)
        if(const char* size=std::getenv("AIVERSE_WINDOW_SIZE")){int w=0,h=0;if(std::sscanf(size,"%dx%d",&w,&h)==2&&w>0&&h>0){cfg.width=w;cfg.height=h;}}
        // The shared loading screen (game.json "splash"; apps/client/HostBoot.h) shows while the app loads.
#if defined(AIVERSE_SOURCE_DIR)
        client::useEngineAssets(engineRoot);
#endif
        platform::AppCallbacks cb;client::HostBoot boot;boot.install(cb,host,data.manifest["splash"],project);
        return platform::run(cfg,cb);
    }catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
}
