// GameClient LivePatch / MARKUP debug hooks (Debug builds): markup scene context, relaunch bundles,
// material / effect / PRISMA / shader / texture patch adapters. Split from GameClient.cpp (build memory).
#include <algorithm>
#include <chrono>
#include <thread>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
#include "GameClient.h"
#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
#include "ClientFx.h"
#include "engine/livepatch/NativeParity.h"
#include "engine/livepatch/UiPatch.h"
#include "engine/livepatch/LookPatch.h"
#include "engine/livepatch/ObjectPatch.h"
#include "engine/livepatch/SoundGenHost.h"
#include "engine/pack/Sha256.h"
#include "engine/data/JsonCompose.h"
#include "engine/render/Renderer3D.h"
#include "engine/render/Prisma.h"
#include "engine/view/TextureGraphGpuOwner.h"
#include "engine/view/game/GameView.h"
#include "engine/view/game/GameTerrainDetail.h"
#include "engine/platform/ContentReader.h"
#if AIVERSE_NATIVE_HOT_RELOAD
#include "engine/game/NativeHotReload.h"
#endif
#endif

using namespace aiverse;
using platform::Event;
using platform::EventType;
using platform::Key;
using i18n::Args;

namespace aiverse::client {

#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)

void GameClient::captureMarkupContext(const render::Camera& camera,std::uint64_t serial,
                                      float width,float height) {
    if(!serial || !hostPaused() || !sim_ || width<=0 || height<=0) return;
    markup::SceneContext ctx;
    ctx.serial=serial;
    const auto eye=camera.eye();
    ctx.cameraEye={eye.x,eye.y,eye.z};
    ctx.cameraTarget={camera.target.x,camera.target.y,camera.target.z};
    ctx.fovY=camera.fovY;ctx.orthographic=camera.ortho;
    const auto& world=sim_->world();
    // Bound a one-shot scan; never infer GPU-visible surfaces from these origins.
    constexpr std::size_t MaxScanned=65536;
    std::size_t scanned=0;
    for(const auto& object:scene_->objects) {
        if(++scanned>MaxScanned || ctx.candidates.size()>=markup::SceneContext::MaxCandidates) {
            ctx.truncated=true;break;
        }
        if(!object.visible || object.blip || !object.entity.valid() || !world.alive(object.entity)) continue;
        const auto pos=planet()?view_->objectViewPos(object,0.f):object.pos;
        const std::array<float,3> xyz{pos.x,pos.y,pos.z};
        if(!markup::finitePosition(xyz)) continue;
        render::float2 sp{};
        if(!camera.worldToScreen(pos,width,height,sp)) continue;
        const markup::Point p{sp.x/width,sp.y/height};
        if(!markup::validPoint(p)) continue;
        ctx.candidates.push_back({object.entity.packed(),p,xyz,object.type});
    }
    markupContext_=std::move(ctx);
}

// LivePatch Stage 36 — "Rebuild and check from the same tick" on a device that never loads code.
std::optional<std::string> GameClient::livePatchRelaunchBundle(const livepatch::Envelope& e,
                                                               const std::vector<std::uint8_t>& payload,
                                                               const std::string& buildSha,
                                                               const std::string& projectHash,std::string& why) {
    if(!hostCanDebug()||!hostPaused()||pendingHostSteps_!=0||pausedPresentation_||pausedPresentationFault_||mapLoading_) {
        why="a local paused match is required";return std::nullopt;
    }
    if(e.kind!=livepatch::Kind::Logic){why="relaunch applies to Logic proposals";return std::nullopt;}
    if(e.tick!=sim_->tick()){why="the proposal is for another tick";return std::nullopt;}
    if(!livepatch::relaunchSnapshotPortable(*sim_,&why))return std::nullopt;
    livepatch::RelaunchBundle b;
    b.patchId=e.patchId;b.buildSha=buildSha;b.projectHash=projectHash;b.tick=sim_->tick();
    b.checksum=sim_->checksum();b.stateChecksum=sim_->stateChecksum();
    // Preview parity trace from this snapshot: the data equivalent runs N ticks on the authoritative simulation,
    // then the snapshot is restored (the recorded reload is dropped, so the preview is never persisted).
    int ticks=60;
    if(const char* t=std::getenv("AIVERSE_LIVEPATCH_PARITY_TICKS");t&&*t)
        ticks=std::clamp(std::atoi(t),1,int(livepatch::kParityMaxTicks));
    std::string previewWhy;
    const std::string body(payload.begin(),payload.end());
    if(auto trace=livepatch::recordParityTrace(*sim_,uint32_t(ticks),livepatch::nativeStateProbes(*sim_),
                                               livepatch::previewReload(e.target,body),&previewWhy)) {
        const auto digest=pack::sha256(payload.data(),payload.size());
        trace->target=e.target;trace->payloadSha256=pack::toHex(digest.data(),digest.size());
        b.preview=std::move(*trace);
    } else {
        if(sim_->checksum()!=b.checksum){why="parity trace could not restore the paused state: "+previewWhy;return std::nullopt;}
        std::fprintf(stderr,"livepatch: relaunch bundle without preview trace: %s\n",previewWhy.c_str());
    }
    // The save bytes are a regular match save (the restore path is the existing save-state load).
    const std::string slot="livepatch-relaunch";
    if(!writeMatchFile(slot,false)){why=error_;return std::nullopt;}
    const auto path=std::filesystem::path(saveDir())/"matches"/(slot+MatchFiles::fileSuffix(false));
    std::ifstream in(path,std::ios::binary);
    b.save.assign(std::istreambuf_iterator<char>(in),std::istreambuf_iterator<char>());
    in.close();
    std::error_code ec;std::filesystem::remove(path,ec);
    slotsDirty_=true;
    auto bytes=livepatch::encodeRelaunch(b,&why);
    // Stage 37: also keep it in this app's own user data (Web: IndexedDB through IDBFS; Android/iOS: app data that
    // survives a reinstall of the same package), where the rebuilt build at the same origin/package restores it.
    // The bridge upload stays the authoritative copy for the agent.
    if(bytes) {
        std::error_code ec;
        const auto local=std::filesystem::path(platform::userDataDir())/"livepatch"/"relaunch.lprl";
        std::filesystem::create_directories(local.parent_path(),ec);
        std::ofstream out(local,std::ios::binary|std::ios::trunc);
        out.write(bytes->data(),std::streamsize(bytes->size()));
        out.close();
        platform::syncUserData();
    }
    return bytes;
}

void GameClient::livePatchRelaunchStep() {
    auto writeReport=[this](const Json& report) {
        const auto text=report.dump(-1);
        std::fprintf(stderr,"LIVEPATCH RELAUNCH PARITY %s\n",text.c_str());
        std::error_code ec;
        const auto out=std::filesystem::path(livePatchRelaunchPath_).parent_path()/"relaunch-parity.json";
        std::filesystem::create_directories(out.parent_path(),ec);
        std::ofstream file(out,std::ios::binary|std::ios::trunc);
        file<<text<<"\n";
        file.close();
        platform::syncUserData();
    };
    if(!livePatchRelaunchChecked_) {
        if(screen_!=Screen::Menu||mapLoading_||sim_||maps_.empty()||netMatch_||city_)return;
        livePatchRelaunchChecked_=true;
        const char* env=std::getenv("AIVERSE_LIVEPATCH_RELAUNCH");
        livePatchRelaunchPath_=env&&*env?std::string(env):platform::userDataDir()+"/livepatch/relaunch.lprl";
        std::error_code ec;
        const auto size=std::filesystem::file_size(livePatchRelaunchPath_,ec);
        if(ec)return;   // no relaunch requested
        Json report=Json::object();
        report.set("restored",Json::fromBool(false));
        // Consumed once: a crash during restore must not loop.
        auto done=livePatchRelaunchPath_+".done";
        std::filesystem::remove(done,ec);
        std::string bytes;
        if(size<=livepatch::kRelaunchMaxSave+livepatch::kRelaunchMaxHeader+16) {
            std::ifstream in(livePatchRelaunchPath_,std::ios::binary);
            bytes.assign(std::istreambuf_iterator<char>(in),std::istreambuf_iterator<char>());
        }
        std::string why;
        auto bundle=livepatch::decodeRelaunch(bytes,&why);
        // Written by this very build (restarted before the rebuild): keep it for the rebuilt build.
        if(bundle&&!livePatchBuild_.empty()&&bundle->buildSha==livePatchBuild_)return;
        std::filesystem::rename(livePatchRelaunchPath_,done,ec);
        if(!bundle){report.set("error",Json::string(why));writeReport(report);return;}
        const std::string slot="livepatch-relaunch";
        const auto dir=std::filesystem::path(saveDir())/"matches";
        std::filesystem::create_directories(dir,ec);
        {
            std::ofstream out(dir/(slot+MatchFiles::fileSuffix(false)),std::ios::binary|std::ios::trunc);
            out.write(bundle->save.data(),std::streamsize(bundle->save.size()));
        }
        livePatchRelaunchRestoring_=true;
        const bool opened=openMatchFile(slot,false);
        livePatchRelaunchRestoring_=false;
        std::filesystem::remove(dir/(slot+MatchFiles::fileSuffix(false)),ec);
        report.set("patchId",Json::string(bundle->patchId));
        report.set("tick",Json::number(int64_t(bundle->tick)));
        if(!opened||!sim_) {report.set("error",Json::string("save-state load refused: "+error_));writeReport(report);return;}
        hostPaused_=true;pendingHostSteps_=0;
        livePatchRelaunch_=std::move(*bundle);
        return;
    }
    if(!livePatchRelaunch_||mapLoading_||!sim_)return;
    hostPaused_=true;pendingHostSteps_=0;
    Json report=livepatch::relaunchParity(*sim_,*livePatchRelaunch_,livepatch::nativeStateProbes(*sim_));
    livePatchRelaunch_.reset();
    writeReport(report);
}

bool GameClient::canAcquireStudioObjectPatch() const {
    // Only the native HostedClient friend can explicitly request this
    // local Studio capability. A hosted target or network/replay is not authority.
    return platform::hostedView()&&hostCanDebug()&&hostCanStep()&&
        canRenderPausedPresentation()&&!runtimeTextureTask_&&!livePatchAppearanceActive_;
}
bool GameClient::studioObjectPatchBarrier() const {
    return sim_&&studioObjectAuthority_.permits(sim_.get(),sim_->tick(),
        platform::hostedView()&&hostCanDebug()&&hostPaused_&&screen_==Screen::Playing&&
        !directControlPaused()&&canRenderPausedPresentation()&&!runtimeTextureTask_&&!livePatchAppearanceActive_);
}
std::unique_ptr<livepatch::Adapter> GameClient::acquireStudioObjectPatch() {
    if(!canAcquireStudioObjectPatch())return {};
    auto adapter=makeObjectPatchAdapter(true);
    if(!adapter||!studioObjectAuthority_.acquire(sim_.get(),sim_->tick(),true))return {};
    return adapter;
}
bool GameClient::releaseStudioObjectPatch() {
    return studioObjectPatchBarrier()&&studioObjectAuthority_.release(sim_.get(),sim_->tick(),true);
}
std::unique_ptr<livepatch::Adapter> GameClient::makeObjectPatchAdapter(bool studioLocal) {
    auto* const owner=sim_.get();
    if(!owner||!hostCanDebug())return {};
    return std::make_unique<livepatch::ObjectPatchAdapter>(livepatch::ObjectPatchHost{owner,
        [this,owner,studioLocal]{
            if(sim_.get()!=owner)return false;
            if(studioLocal)return studioObjectPatchBarrier();
            return !platform::hostedView()&&!studioObjectAuthority_.locked()&&hostCanDebug()&&
                hostPaused()&&pendingHostSteps_==0&&!pausedPresentation_&&!pausedPresentationFault_&&!hostColor_.valid();
        },
        [this](std::uint64_t tick,std::uint64_t checksum){
            livePatchObjectExpected_.emplace(tick,checksum);livePatchObjectSceneDirty_=true;
        }});
}
std::unique_ptr<livepatch::Adapter> GameClient::makeLivePatchMaterialAdapter(livepatch::Kind kind) {
    if(!canRenderPausedPresentation()||runtimeTextureTask_||livePatchAppearanceActive_||livePatchTypesActive_||studioObjectAuthority_.locked())return {};
    if(kind==livepatch::Kind::Object) {
        // Existing Stage 31 entry remains standalone-only. Studio has a
        // separate explicit native owner lease, never an ambient permission.
        if(platform::hostedView())return {};
        return makeObjectPatchAdapter(false);
    }
    if(kind==livepatch::Kind::Logic) {
        // Stage 33: live data reload (rules tuning, native module config) at the paused barrier, same host rules
        // as object edits; the display copy of the rules follows the simulation's tuning.
        auto* const owner=sim_.get();
        if(!hostCanDebug())return {};
        // Stage 46: target "types" (new types from scratch) beside the Stage 33 owners.
        std::unique_ptr<livepatch::Adapter> types=std::make_unique<livepatch::TypesPatchAdapter>(livepatch::TypesPatchHost{
            [this](const livepatch::TypesCandidate& c,std::string* why){return prepareLivePatchTypes(c,why);}});
        // Terrain editor on pause: target "terrain" (sculpt / paint strokes through the shared brush kernel).
        auto terrain=std::make_unique<livepatch::TerrainPatchAdapter>(livepatch::TerrainPatchHost{
            [this,owner]{return sim_.get()==owner&&hostCanDebug()&&hostPaused()&&pendingHostSteps_==0&&!netMatch_&&!playback_&&
                                !pausedPresentation_&&!pausedPresentationFault_&&!hostColor_.valid();},
            [this](livepatch::TerrainState& out,std::string* why){return currentLivePatchTerrain(out,why);},
            [this](const livepatch::TerrainState& state){return installLivePatchTerrain(state);}});
        types=std::make_unique<livepatch::EitherAdapter>(std::move(types),std::move(terrain));
        return std::make_unique<livepatch::EitherAdapter>(std::move(types),
            std::make_unique<livepatch::LogicPatchAdapter>(livepatch::LogicPatchHost{owner,
            [this,owner]{return sim_.get()==owner&&hostCanDebug()&&hostPaused()&&pendingHostSteps_==0&&
                                !pausedPresentation_&&!pausedPresentationFault_&&!hostColor_.valid();},
            [this,owner](std::uint64_t tick,std::uint64_t checksum,const std::string& target){
                livePatchObjectExpected_.emplace(tick,checksum);livePatchObjectSceneDirty_=true;
                if(target=="rules"&&sim_.get()==owner)
                    game::copyRulesTuning(owner->module().as<GameCore>().rules(),rules_);
            },
            [this,owner](const std::string& target){
#if AIVERSE_NATIVE_HOT_RELOAD
                // Stage 35: offer the module libraries the developer's build placed in the host-chosen folder
                // (AIVERSE_LIVEPATCH_MODULES, default livepatch-modules under the working folder). Packets name a hash only.
                if(target.rfind("code:",0)!=0||sim_.get()!=owner)return;
                // Web dynamic flavour: MARKUP staged the side module fetched from the bridge by hash into the same folder.
                std::string why;
                (void)game::offerNativeCodeFolder(owner->module().as<GameCore>().native(),
                    game::nativeCodeFolder(),target.substr(5),&why);
#else
                (void)target;(void)owner;(void)this;
#endif
            }}));
    }
    if(kind==livepatch::Kind::Ui) {
        // Stage 38: UI documents, styles and UI Lua through the UiLayer file overlay; the simulation is untouched.
        if(!hostCanDebug()||!ui_.context())return {};
        return std::make_unique<livepatch::UiPatchAdapter>(livepatch::UiPatchHost{
            [this]{return hostCanDebug()&&hostPaused()&&ui_.context();},
            [this](const std::string& path){std::string text;return ui_.readFile(path,text);},
            [this](const std::string& path){return ui_.fileOverlay(path);},
            [this](const std::string& path,livepatch::UiPatchHost::Text text){ui_.setFileOverlay(path,std::move(text));},
            [this]{return reloadUiForPatch();}});
    }
    if(kind==livepatch::Kind::Model) {
        // Stage 32: the uploaded file replaces one authored model source through GameView's hot-reload owner.
        return std::make_unique<livepatch::ModelPatchAdapter>(livepatch::ModelPatchHost{
            [this](const livepatch::ModelAddress& a)->std::optional<std::string>{
                const int t=rules_.findType(a.type);
                if(t<0||!view_->typeLoaded(uint16_t(t)))return {};
                const auto sources=view_->modelSourcesOf(size_t(t));
                if(a.index>=sources.size())return {};
                return sources[a.index];
            },
            [](const std::string& path,const std::string& bytes){
                std::vector<std::string> warnings;
                // Only the uploaded file itself is readable: embedded resources only, no other path resolves.
                auto m=render::loadModel(path,[&](const std::string& p,std::string& out){
                    if(p!=path)return false;
                    out=bytes;return true;
                },&warnings);
                return m&&!m->meshes.empty();
            },
            [this](const std::string& path){return view_->modelSourceOverride(path);},
            [this](const std::string& path,std::shared_ptr<const std::string> bytes){
                return view_->setModelSourceOverride(path,std::move(bytes));
            },
            [this](const std::string& path)->std::size_t{return view_->reloadModelSources({path});}});
    }
    if(kind==livepatch::Kind::Sound) {
        // Stage 32: replace the clips of one loaded sound; voices already playing keep their clip.
        // Sound generation (4.1.0): sound-gen:/music-gen: render a description or synth on the device (SoundGenPatch.h).
        return std::make_unique<livepatch::EitherAdapter>(
            std::make_unique<livepatch::SoundGenAdapter>(livepatch::makeSoundGenHost(audio_)),
            std::make_unique<livepatch::SoundPatchAdapter>(livepatch::SoundPatchHost{
            [this](const std::string& name){return audio_.find(name)!=audio::kNoSound;},
            [](const std::string& encoded)->std::shared_ptr<const audio::Clip>{
                auto clip=std::make_shared<audio::Clip>();
                std::string why;
                // Bound decoded PCM (int16) to 64 MiB per clip; mono or stereo after decode.
                if(!audio::decodeClipAs(encoded,0,0,*clip,why)||clip->pcm.empty()||
                   clip->pcm.size()>32u*1024u*1024u||clip->channels<1||clip->channels>2)return nullptr;
                clip->rms=audio::measureRms(*clip);
                return clip;
            },
            [this](const std::string& name)->livepatch::SoundClips{
                const auto* d=audio_.sound(audio_.find(name));
                return d?d->clips:livepatch::SoundClips{};
            },
            [this](const std::string& name,livepatch::SoundClips clips){
                return audio_.replaceSoundClips(audio_.find(name),std::move(clips));
            }}));
    }
    if(kind==livepatch::Kind::PresentationSettings)
        return std::make_unique<livepatch::PrismaAdapter>([this](const livepatch::PrismaCandidate& candidate){
            return prepareLivePatchPrisma(candidate);
        },[this](const livepatch::PrismaOutputCandidate& candidate){return prepareLivePatchPrismaOutput(candidate);},
        [this](const livepatch::PrismaHdrCandidate& candidate){return prepareLivePatchPrismaHdr(candidate);},
        [this](const livepatch::PrismaGraphCandidate& candidate){return prepareLivePatchPrismaGraph(candidate);},
        [this](const livepatch::PrismaStackCandidate& candidate){return prepareLivePatchPrismaStack(candidate);});
    if(kind==livepatch::Kind::Texture)
        return std::make_unique<livepatch::TextureGraphAdapter>(
            [this](livepatch::MaterialAddress a,const livepatch::TextureCandidate& candidate){
                return prepareLivePatchTexture(a,candidate);
            });
    if(kind==livepatch::Kind::ShaderGraph)
        return std::make_unique<livepatch::ShaderGraphAdapter>(
            [this](livepatch::MaterialAddress a,const livepatch::ShaderCandidate& candidate){
                return prepareLivePatchShader(a,candidate);
            });
#if !defined(AIVERSE_CLIENT_NO_FX)
    if(kind==livepatch::Kind::Effect)
        return std::make_unique<livepatch::EitherAdapter>(
            std::make_unique<livepatch::EntityEffectsAdapter>([this](const livepatch::EntityEffectsCandidate& candidate){
                return prepareLivePatchEntityEffects(candidate);
            }),
            std::make_unique<livepatch::EffectAdapter>(
            [this](int id,const livepatch::EffectCandidate& candidate){
                return prepareLivePatchEffect(id,candidate);
            },[this](uint64_t publication,const livepatch::EffectCandidate& candidate){
                return prepareLivePatchEffect(publication,candidate,livepatch::EffectOwner::Gpu);
            },[this](uint64_t publication,const livepatch::EffectCandidate& candidate){
                return prepareLivePatchEffect(publication,candidate,livepatch::EffectOwner::Volume);
            },[this](uint64_t publication,const livepatch::EffectCandidate& candidate){
                return prepareLivePatchEffect(publication,candidate,livepatch::EffectOwner::VolumeParticle);
            },[this](uint64_t publication,const livepatch::EmissionCandidate& candidate){
                return prepareLivePatchEmission(publication,candidate);
            },[this](uint64_t publication,const livepatch::SpawnCandidate& candidate){
                return prepareLivePatchSpawn(publication,candidate);
            },[this](uint64_t publication,const livepatch::ProgramCandidate& candidate){
                return prepareLivePatchProgram(publication,candidate);
            },[this](uint64_t publication,const livepatch::GraphEffectCandidate& candidate){
                return prepareLivePatchGraphEffect(publication,candidate);
            }));
#endif
    if(kind!=livepatch::Kind::Material)return {};
    // Stage 40: look:<type> edits the type's view authoring block (named materials, node assignments, variant,
    // team slots, placement) through the view's appearance hot-reload; material:... stays the scalar PBR owner.
    auto look=std::make_unique<livepatch::LookPatchAdapter>(livepatch::LookPatchHost{
        [this]{return hostCanDebug()&&hostPaused()&&canRenderPausedPresentation()&&!runtimeTextureTask_;},
        [this](const std::string& id)->std::optional<Json>{
            const int t=rules_.findType(id);
            // A type nothing on the map uses yet (a producible unit, or any type after a types patch reopened the
            // match) is not loaded while MARKUP owns the frames: load it now, on the pause, before editing its look.
            if(t>=0&&!view_->typeLoaded(uint16_t(t))) {
                const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(10);
                while(!view_->prepareType(uint16_t(t))&&std::chrono::steady_clock::now()<deadline)
                    std::this_thread::sleep_for(std::chrono::milliseconds(5));
                view_->loadType(uint16_t(t));
            }
            if(t<0||!view_->typeLoaded(uint16_t(t))){std::fprintf(stderr,"[livepatch] look:%s: no loaded type\n",id.c_str());return {};}
            return rules_.types[size_t(t)].view;
        },
        [this](const std::string& id,const Json& next){
            const int t=rules_.findType(id);
            if(t<0)return false;
            Json previous=rules_.types[size_t(t)].view;
            rules_.types[size_t(t)].view=next;
            const size_t warned=view_->warnings().size();
            if(view_->reloadAppearanceTypes({size_t(t)}))return true;
            rules_.types[size_t(t)].view=std::move(previous);   // the view kept its last good look
            const auto& w=view_->warnings();
            std::fprintf(stderr,"[livepatch] look:%s refused by the appearance reload%s%s\n",id.c_str(),
                         w.size()>warned?": ":"",w.size()>warned?w.back().c_str():"");
            return false;
        },
        [this](const std::string& id,const Json& next){
            // Stage the edited authoring without publishing so GPU pipelines compile while MARKUP waits.
            const int t=rules_.findType(id);
            if(t<0)return livepatch::Preparation::Failed;
            Json previous=rules_.types[size_t(t)].view;
            rules_.types[size_t(t)].view=next;
            const auto r=view_->stageAppearanceTypes({size_t(t)});
            rules_.types[size_t(t)].view=std::move(previous);
            return r==GameView::AppearanceReadiness::Ready?livepatch::Preparation::Ready:
                   r==GameView::AppearanceReadiness::Pending?livepatch::Preparation::Pending:livepatch::Preparation::Failed;
        }});
    auto scalar=std::make_unique<livepatch::MaterialAdapter>(
        [this](livepatch::MaterialAddress a)->std::optional<livepatch::MaterialState>{
            if(!canRenderPausedPresentation()||runtimeTextureTask_)return {};
            auto state=view_->scalarPbrState(a.type,a.choice,a.material);
            if(!state)return {};
            return livepatch::MaterialState{state->identity,{state->color,state->roughness,state->metallic}};
        },
        [this](livepatch::MaterialAddress a,view::LiveAppearanceMaterialTarget id,const livepatch::PbrValues& values){
            if(!canRenderPausedPresentation()||runtimeTextureTask_)return livepatch::Mutation::Unchanged;
            return view_->publishScalarPbr(a.type,a.choice,id,values.color,values.roughness,values.metallic)
                ?livepatch::Mutation::Done:livepatch::Mutation::Unchanged;
        });
    // Stage 40: entity-look:INDEX:GEN shows one object with another type's model, a pinned model choice and a scale
    // (presentation only, the view's per-entity look table; the simulation is untouched).
    auto* const owner=sim_.get();
    auto entityLook=std::make_unique<livepatch::EntityLookAdapter>(livepatch::EntityLookHost{
        [this,owner]{return sim_.get()==owner&&owner&&hostCanDebug()&&hostPaused()&&canRenderPausedPresentation();},
        [this,owner](livepatch::EntityLookHost::Address a){
            if(sim_.get()!=owner||!owner)return false;
            const Entity e{a.first,a.second};
            return owner->world().alive(e)&&owner->world().has<Unit>(e);
        },
        [this](const std::string& id){return rules_.findType(id);},
        [this](livepatch::EntityLookHost::Address a)->std::optional<livepatch::EntityLookValue>{
            const Entity e{a.first,a.second};
            auto l=view_->entityLook(e.packed());
            if(!l)return std::nullopt;
            livepatch::EntityLookValue v;v.type=l->type;v.variant=l->variant;
            v.scale[0]=l->scale.x;v.scale[1]=l->scale.y;v.scale[2]=l->scale.z;
            v.materials=l->materials;
            return v;
        },
        [this,owner](livepatch::EntityLookHost::Address a,const std::optional<livepatch::EntityLookValue>& v){
            if(sim_.get()!=owner||!owner)return false;
            const Entity e{a.first,a.second};
            const auto* u=owner->world().tryGetConst<Unit>(e);
            if(!u)return false;
            std::optional<GameView::EntityLook> look;
            if(v){look.emplace();look->type=v->type;look->variant=v->variant;look->scale={v->scale[0],v->scale[1],v->scale[2]};look->materials=v->materials;}
            if(!view_->setEntityLook(e.packed(),u->type,look))return false;
            livePatchObjectSceneDirty_=true;   // re-extract the paused scene with the new look
            return true;
        }});
    return std::make_unique<livepatch::EitherAdapter>(std::move(look),
        std::make_unique<livepatch::EitherAdapter>(std::move(entityLook),std::move(scalar)));
}
std::unique_ptr<livepatch::PreparedPatch> GameClient::prepareLivePatchEffect(
        uint64_t id,const livepatch::EffectCandidate& candidate,livepatch::EffectOwner kind) {
#if defined(AIVERSE_CLIENT_NO_FX)
    (void)id;(void)candidate;(void)kind;return {};
#else
    using namespace livepatch;
    if(!canRenderPausedPresentation()||!dev_||!dev_->gpuHealthy()||
       !gpuDeviceLease_.validFor(*dev_)||runtimeTextureTask_||livePatchAppearanceActive_)return {};
    if(kind==EffectOwner::Cpu&&id>65535)return {};
    if(kind!=EffectOwner::Cpu&&id!=candidate.publication)return {};
    if((kind==EffectOwner::Volume||kind==EffectOwner::VolumeParticle)&&candidate.appearance.size!=1.f)return {};
    const auto old=kind==EffectOwner::VolumeParticle?fx_->volumeParticleLiveAppearanceTarget(id):
        kind==EffectOwner::Volume?fx_->volumeLiveAppearanceTarget(id):
        kind==EffectOwner::Gpu?fx_->gpuLiveAppearanceTarget(id):fx_->particles().liveAppearanceTarget(int(id));
    if(!old||(!old->particles&&!old->cells&&!old->sourceOnly)||old->publication!=candidate.publication||
       old->version!=candidate.version||old->version>UINT64_MAX-2)return {};
    auto* const owner=sim_.get();
    const auto tick=owner->tick();
    auto safe=[this,owner,tick] {
        return livePatchAppearanceActive_&&sim_.get()==owner&&sim_->tick()==tick&&
            canRenderPausedPresentation()&&dev_&&dev_->gpuHealthy()&&gpuDeviceLease_.validFor(*dev_);
    };
    auto transaction=std::make_unique<TexturePreparation>(
        [safe]{return safe()?Preparation::Ready:Preparation::Failed;},
        [this,id,candidate,safe,kind] {
            if(!safe())return Mutation::Unchanged;
            const bool ok=kind==EffectOwner::VolumeParticle?fx_->publishVolumeParticleLiveAppearance(id,candidate.version,candidate.appearance):
                kind==EffectOwner::Volume?fx_->publishVolumeLiveAppearance(id,candidate.version,candidate.appearance):
                kind==EffectOwner::Gpu?fx_->publishGpuLiveAppearance(id,candidate.version,candidate.appearance):
                fx_->particles().publishLiveAppearance(int(id),candidate.publication,candidate.version,candidate.appearance);
            return ok?Mutation::Done:Mutation::Unchanged;
        },
        [this,id,old=*old,safe,kind] {
            if(!safe())return Mutation::Unchanged;
            const bool ok=kind==EffectOwner::VolumeParticle?fx_->publishVolumeParticleLiveAppearance(id,old.version+1,old.appearance):
                kind==EffectOwner::Volume?fx_->publishVolumeLiveAppearance(id,old.version+1,old.appearance):
                kind==EffectOwner::Gpu?fx_->publishGpuLiveAppearance(id,old.version+1,old.appearance):
                fx_->particles().publishLiveAppearance(int(id),old.publication,old.version+1,old.appearance);
            return ok?Mutation::Done:Mutation::Unchanged;
        },
        [this]{livePatchAppearanceActive_=false;});
    livePatchAppearanceActive_=true;
    return transaction;
#endif
}

std::unique_ptr<livepatch::PreparedPatch> GameClient::prepareLivePatchEmission(
        uint64_t publication,const livepatch::EmissionCandidate& candidate){
#if defined(AIVERSE_CLIENT_NO_FX)
    (void)publication;(void)candidate;return {};
#else
    using namespace livepatch;
    if(!canRenderPausedPresentation()||!dev_||!dev_->gpuHealthy()||
       !gpuDeviceLease_.validFor(*dev_)||runtimeTextureTask_||livePatchAppearanceActive_||
       !publication||publication!=candidate.publication||!candidate.value.valid())return {};
    const auto old=fx_->liveEmissionTarget(publication);
    if(!old||old->version!=candidate.version||old->version>UINT64_MAX-2)return {};
    auto* const owner=sim_.get();const auto tick=owner->tick();
    auto safe=[this,owner,tick]{
        return livePatchAppearanceActive_&&sim_.get()==owner&&sim_->tick()==tick&&
            canRenderPausedPresentation()&&dev_&&dev_->gpuHealthy()&&gpuDeviceLease_.validFor(*dev_);
    };
    auto transaction=std::make_unique<TexturePreparation>(
        [safe]{return safe()?Preparation::Ready:Preparation::Failed;},
        [this,publication,candidate,safe]{
            if(!safe())return Mutation::Unchanged;
            return fx_->publishLiveEmission(publication,candidate.version,candidate.value)?Mutation::Done:Mutation::Unchanged;
        },
        [this,publication,old=*old,safe]{
            if(!safe())return Mutation::Unchanged;
            return fx_->publishLiveEmission(publication,old.version+1,old.value)?Mutation::Done:Mutation::Unchanged;
        },
        [this]{livePatchAppearanceActive_=false;});
    livePatchAppearanceActive_=true;
    return transaction;
#endif
}

std::unique_ptr<livepatch::PreparedPatch> GameClient::prepareLivePatchSpawn(
        uint64_t publication,const livepatch::SpawnCandidate& candidate){
#if defined(AIVERSE_CLIENT_NO_FX)
    (void)publication;(void)candidate;return {};
#else
    using namespace livepatch;
    if(!canRenderPausedPresentation()||!dev_||!dev_->gpuHealthy()||
       !gpuDeviceLease_.validFor(*dev_)||runtimeTextureTask_||livePatchAppearanceActive_||
       !publication||publication!=candidate.publication||!candidate.value.valid())return {};
    const auto old=fx_->liveSpawnEmissionTarget(publication);
    if(!old||old->version!=candidate.version||old->version>UINT64_MAX-2)return {};
    auto* const owner=sim_.get();const auto tick=owner->tick();
    auto safe=[this,owner,tick]{
        return livePatchAppearanceActive_&&sim_.get()==owner&&sim_->tick()==tick&&
            canRenderPausedPresentation()&&dev_&&dev_->gpuHealthy()&&gpuDeviceLease_.validFor(*dev_);
    };
    auto transaction=std::make_unique<TexturePreparation>(
        [safe]{return safe()?Preparation::Ready:Preparation::Failed;},
        [this,publication,candidate,safe]{
            if(!safe())return Mutation::Unchanged;
            return fx_->publishLiveSpawnEmission(publication,candidate.version,candidate.value)?Mutation::Done:Mutation::Unchanged;
        },
        [this,publication,old=*old,safe]{
            if(!safe())return Mutation::Unchanged;
            return fx_->publishLiveSpawnEmission(publication,old.version+1,old.value)?Mutation::Done:Mutation::Unchanged;
        },
        [this]{livePatchAppearanceActive_=false;});
    livePatchAppearanceActive_=true;
    return transaction;
#endif
}

std::unique_ptr<livepatch::PreparedPatch> GameClient::prepareLivePatchProgram(
        uint64_t publication,const livepatch::ProgramCandidate& candidate){
#if defined(AIVERSE_CLIENT_NO_FX)
    (void)publication;(void)candidate;return {};
#else
    using namespace livepatch;
    if(!canRenderPausedPresentation()||!dev_||!dev_->gpuHealthy()||
       !gpuDeviceLease_.validFor(*dev_)||runtimeTextureTask_||livePatchAppearanceActive_||
       !publication||publication!=candidate.publication)return {};
    const auto old=fx_->liveProgramTarget(publication);
    std::string reason;
    if(!old||old->version!=candidate.version||old->version>UINT64_MAX-2||
       !spectra::gpu_program::compatibleLiveProgram(old->program,candidate.program,reason))return {};
    auto* const owner=sim_.get();const auto tick=owner->tick();
    auto safe=[this,owner,tick]{
        return livePatchAppearanceActive_&&sim_.get()==owner&&sim_->tick()==tick&&
            canRenderPausedPresentation()&&dev_&&dev_->gpuHealthy()&&gpuDeviceLease_.validFor(*dev_);
    };
    auto transaction=std::make_unique<TexturePreparation>(
        [safe]{return safe()?Preparation::Ready:Preparation::Failed;},
        [this,publication,candidate,safe]{
            if(!safe())return Mutation::Unchanged;
            return fx_->publishLiveProgram(publication,candidate.version,candidate.program)?Mutation::Done:Mutation::Unchanged;
        },
        [this,publication,version=old->version,safe]{
            if(!safe())return Mutation::Unchanged;
            return fx_->rollbackLiveProgram(publication,version+1)?Mutation::Done:Mutation::Unchanged;
        },
        [this]{livePatchAppearanceActive_=false;});
    livePatchAppearanceActive_=true;
    return transaction;
#endif
}

std::unique_ptr<livepatch::PreparedPatch> GameClient::prepareLivePatchGraphEffect(
        uint64_t publication,const livepatch::GraphEffectCandidate& candidate){
#if defined(AIVERSE_CLIENT_NO_FX)
    (void)publication;(void)candidate;return {};
#else
    using namespace livepatch;
    if(!canRenderPausedPresentation()||!dev_||!dev_->gpuHealthy()||
       !gpuDeviceLease_.validFor(*dev_)||runtimeTextureTask_||livePatchAppearanceActive_||
       !publication||publication!=candidate.publication)return {};
    const auto old=fx_->liveGraphTarget(publication);
    if(!old||old->version!=candidate.version||old->version>UINT64_MAX-2)return {};
    auto* const owner=sim_.get();const auto tick=owner->tick();
    auto safe=[this,owner,tick]{
        return livePatchAppearanceActive_&&sim_.get()==owner&&sim_->tick()==tick&&
            canRenderPausedPresentation()&&dev_&&dev_->gpuHealthy()&&gpuDeviceLease_.validFor(*dev_);
    };
    auto transaction=std::make_unique<TexturePreparation>(
        [safe]{return safe()?Preparation::Ready:Preparation::Failed;},
        [this,publication,candidate,safe]{
            if(!safe())return Mutation::Unchanged;
            return fx_->publishLiveGraph(publication,candidate.version,candidate.graph,candidate.overrides)?Mutation::Done:Mutation::Unchanged;
        },
        [this,publication,version=old->version,safe]{
            if(!safe())return Mutation::Unchanged;
            return fx_->rollbackLiveProgram(publication,version+1)?Mutation::Done:Mutation::Unchanged;
        },
        [this]{livePatchAppearanceActive_=false;});
    livePatchAppearanceActive_=true;
    return transaction;
#endif
}

// Stage 49: fx-entities replaces the live "spectraFx" layer (read after the rules and the map). Presentation only:
// the simulation, its hash and every saved value stay as they were; rollback restores the previous layer.
std::unique_ptr<livepatch::PreparedPatch> GameClient::prepareLivePatchEntityEffects(
        const livepatch::EntityEffectsCandidate& candidate){
#if defined(AIVERSE_CLIENT_NO_FX)
    (void)candidate;return {};
#else
    using namespace livepatch;
    if(!canRenderPausedPresentation()||!dev_||!dev_->gpuHealthy()||!gpuDeviceLease_.validFor(*dev_)||
       runtimeTextureTask_||livePatchAppearanceActive_||!fx_->entityEffectsConfigured()||
       candidate.version!=fx_->entityEffectsLayerVersion())return {};
    // Check every name before the transaction, so a refused edit never touches the running table.
    if(!candidate.block.isNull()){
        fx::SpectraFxEntityTable probe;
        if(!probe.read(candidate.block))return {};
        for(const auto& name:probe.effectNames())
            if(!fx_->entityEffectResolves(name)){
                const auto& errors=fx_->particles().errors();
                std::fprintf(stderr,"[livepatch] fx-entities: effect '%s' resolves to no valid fx/gpu or fx file%s%s\n",
                             name.c_str(),errors.empty()?"":": ",errors.empty()?"":errors.back().c_str());
                return {};
            }
    }
    auto* const owner=sim_.get();const auto tick=owner->tick();
    auto safe=[this,owner,tick]{
        return livePatchAppearanceActive_&&sim_.get()==owner&&sim_->tick()==tick&&
            canRenderPausedPresentation()&&dev_&&dev_->gpuHealthy()&&gpuDeviceLease_.validFor(*dev_);
    };
    auto transaction=std::make_unique<TexturePreparation>(
        [safe]{return safe()?Preparation::Ready:Preparation::Failed;},
        [this,candidate,safe]{
            if(!safe())return Mutation::Unchanged;
            std::string why;
            if(fx_->setEntityEffectsLayer(candidate.block,&why))return Mutation::Done;
            std::fprintf(stderr,"[livepatch] fx-entities refused: %s\n",why.c_str());
            return Mutation::Unchanged;
        },
        [this,previous=fx_->entityEffectsLayer(),safe]{
            if(!safe())return Mutation::Unchanged;
            return fx_->setEntityEffectsLayer(previous)?Mutation::Done:Mutation::Unchanged;
        },
        [this]{livePatchAppearanceActive_=false;});
    livePatchAppearanceActive_=true;
    return transaction;
#endif
}

std::unique_ptr<livepatch::PreparedPatch> GameClient::prepareLivePatchPrisma(const livepatch::PrismaCandidate& candidate){
    using namespace livepatch;
    if(!canRenderPausedPresentation()||!dev_||!dev_->gpuHealthy()||
       !gpuDeviceLease_.validFor(*dev_)||runtimeTextureTask_||livePatchAppearanceActive_)return {};
    const auto old=prisma_->liveTuning().target(candidate.publication,candidate.type);
    if(!old||old->view!=3ULL||old->version!=candidate.version||old->version>UINT64_MAX-2||
       !render::validPrismaLiveValues(candidate.type,candidate.values))return {};
    auto* const owner=sim_.get();const auto tick=owner->tick();
    auto safe=[this,owner,tick]{
        return livePatchAppearanceActive_&&sim_.get()==owner&&sim_->tick()==tick&&
            canRenderPausedPresentation()&&dev_&&dev_->gpuHealthy()&&gpuDeviceLease_.validFor(*dev_);
    };
    auto transaction=std::make_unique<TexturePreparation>(
        [safe]{return safe()?Preparation::Ready:Preparation::Failed;},
        [this,candidate,safe]{
            if(!safe())return Mutation::Unchanged;
            return prisma_->publishLiveTuning(candidate.publication,candidate.version,candidate.type,candidate.values)?
                Mutation::Done:Mutation::Unchanged;
        },
        [this,old=*old,safe]{
            if(!safe())return Mutation::Unchanged;
            return prisma_->restoreLiveTuning(old.publication,old.version+1,old.type,old.priorOverride)?
                Mutation::Done:Mutation::Unchanged;
        },
        [this]{livePatchAppearanceActive_=false;});
    livePatchAppearanceActive_=true;
    return transaction;
}

std::unique_ptr<livepatch::PreparedPatch> GameClient::prepareLivePatchPrismaOutput(const livepatch::PrismaOutputCandidate& candidate){
    using namespace livepatch;
    if(!canRenderPausedPresentation()||!dev_||!dev_->gpuHealthy()||
       !gpuDeviceLease_.validFor(*dev_)||runtimeTextureTask_||livePatchAppearanceActive_)return {};
    const auto old=prisma_->liveTuning().outputTarget();
    if(!old||old->publication!=candidate.publication||old->version!=candidate.version||
       old->view!=3ULL||old->version>UINT64_MAX-2||!render::validPrismaOutputValues(candidate.values))return {};
    auto* const owner=sim_.get();const auto tick=owner->tick();
    auto safe=[this,owner,tick]{
        return livePatchAppearanceActive_&&sim_.get()==owner&&sim_->tick()==tick&&
            canRenderPausedPresentation()&&dev_&&dev_->gpuHealthy()&&gpuDeviceLease_.validFor(*dev_);
    };
    auto transaction=std::make_unique<TexturePreparation>(
        [safe]{return safe()?Preparation::Ready:Preparation::Failed;},
        [this,candidate,safe]{
            if(!safe())return Mutation::Unchanged;
            return prisma_->publishLiveOutput(candidate.publication,candidate.version,candidate.values)?
                Mutation::Done:Mutation::Unchanged;
        },
        [this,old=*old,safe]{
            if(!safe())return Mutation::Unchanged;
            return prisma_->restoreLiveOutput(old.publication,old.version+1,old.priorOverride)?
                Mutation::Done:Mutation::Unchanged;
        },
        [this]{livePatchAppearanceActive_=false;});
    livePatchAppearanceActive_=true;
    return transaction;
}

std::unique_ptr<livepatch::PreparedPatch> GameClient::prepareLivePatchPrismaStack(const livepatch::PrismaStackCandidate& candidate){
    using namespace livepatch;
    if(!canRenderPausedPresentation()||!dev_||!dev_->gpuHealthy()||
       !gpuDeviceLease_.validFor(*dev_)||runtimeTextureTask_||livePatchAppearanceActive_)return {};
    const auto old=prisma_->liveTuning().stackTarget();
    if(!old||old->publication!=candidate.publication||old->version!=candidate.version||
       old->view!=3ULL||old->version>UINT64_MAX-2||candidate.edit.empty())return {};
    auto* const owner=sim_.get();const auto tick=owner->tick();
    auto safe=[this,owner,tick]{
        return livePatchAppearanceActive_&&sim_.get()==owner&&sim_->tick()==tick&&
            canRenderPausedPresentation()&&dev_&&dev_->gpuHealthy()&&gpuDeviceLease_.validFor(*dev_);
    };
    auto transaction=std::make_unique<TexturePreparation>(
        [safe]{return safe()?Preparation::Ready:Preparation::Failed;},
        [this,candidate,safe]{
            if(!safe())return Mutation::Unchanged;
            return prisma_->publishLiveStack(candidate.publication,candidate.version,candidate.edit)?
                Mutation::Done:Mutation::Unchanged;
        },
        [this,old=*old,safe]{
            if(!safe())return Mutation::Unchanged;
            return prisma_->restoreLiveStack(old.publication,old.version+1,old)?Mutation::Done:Mutation::Unchanged;
        },
        [this]{livePatchAppearanceActive_=false;});
    livePatchAppearanceActive_=true;
    return transaction;
}

bool GameClient::reopenPausedWithRules(const Json& rules,const MatchFile& paused,std::string* why){
    // The display copy, the view and the effects follow the rules first: startMatch builds the scene from them.
    rulesJson_=rules;
    rules_=loadRules(rulesJson_);
    localizeRules(rules_,loc_);
    view_->init(*dev_,rules_);
#if !defined(AIVERSE_CLIENT_NO_FX)
    fx_->init(*dev_,rules_);
#endif
    livePatchRelaunchRestoring_=true;
    const bool ok=startMatch(mapIndex_,Json(),&paused,false);
    livePatchRelaunchRestoring_=false;
    if(!ok||!sim_){if(why)*why=error_.empty()?"match reopen failed":error_;return false;}
    hostPaused_=true;pendingHostSteps_=0;
    // MARKUP owns the frames while paused, so the frame-by-frame loading screen would never advance: load the
    // types now (the same calls, without the splash). Pipelines not ready yet are warmed after the first frame.
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(60);
    while(mapLoading_&&loadingCursor_<loadingTypes_.size()) {
        const auto type=loadingTypes_[loadingCursor_];
        if(!view_->prepareType(type)) {
            if(std::chrono::steady_clock::now()>deadline){if(why)*why="type assets did not load";return false;}
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
            continue;
        }
        ++loadingCursor_;
        view_->loadType(type);
        if(typeAssetLoader_)typeAssetLoader_(type);
    }
    for(const auto type:warmingTypes_)postLoadWarmTypes_.push_back(type);
    warmingTypes_.clear();
    loadingPrimed_=true;
    loadingSplash_.shutdown();
    // Not a fresh map frame: the paused refresh renders the reopened scene at the same tick.
    mapLoading_=false;mapJustLoaded_=false;
    return true;
}

// Terrain editor on pause: the live detail heights and splat (the last installed patch, else the map's files, else a
// detail surface synthesised from the cell grid the player sees, like Studio's first detail sculpt).
bool GameClient::currentLivePatchTerrain(livepatch::TerrainState& out,std::string* why){
    auto fail=[&](const char* r){if(why)*why=r;return false;};
    if(!sim_||netMatch_||city_||playback_||mapLoading_||!view_.get())return fail("a local paused match is required");
    if(view_->planetMode())return fail("terrain edits on pause work on flat maps");
    if(livePatchTerrain_){out=*livePatchTerrain_;return true;}
    const auto& grid=mod().state(*sim_).grid;
    game::terrain::DetailSurface d;std::vector<uint8_t> splat;std::string err;
    if(!game::terrain::loadMapDetail(livePatchTerrainMap_,platform::makeContentReader(platform::contentRoot()),d,splat,&err)){
        if(grid.w<=0||grid.h<=0)return fail("this map has no terrain grid");
        game::terrain::DetailParams p;p.scale=4;p.bevel=0.12f;p.wobble=0;p.noise=0;   // classic look: keep the cliffs, only sample them
        d.init(grid.w,grid.h,4);
        if(grid.hasCorners())game::terrain::synthCorners(grid,p,d);
        else game::terrain::synthLevels(grid,float(rules_.levelHeight.toDouble()),false,p,d);
        splat.clear();
    }
    out.w=d.w;out.h=d.h;out.k=d.k;out.heights=game::terrain::detailToInt16(d);out.splat=std::move(splat);
    if(!out.valid())return fail("the map's detail surface has an unexpected size");
    return true;
}
bool GameClient::installLivePatchTerrain(const livepatch::TerrainState& state){
    if(!state.valid()||!view_.get()||!dev_)return false;
    // Heightfield simulation: units stand on the corners, so a paused height edit would leave them floating or buried.
    // Material paint is presentation and always allowed; heights there are authored in Studio.
    const auto& grid=mod().state(*sim_).grid;
    if(rules_.terrain.heightfield()&&grid.hasCorners()){
        livepatch::TerrainState base;std::string why;
        if(livePatchTerrain_)base=*livePatchTerrain_;
        else if(!currentLivePatchTerrain(base,&why))return false;
        if(base.heights!=state.heights){
            std::fputs("[livepatch] terrain: heights on a heightfield-simulation map are edited in Studio; paint only on pause\n",stderr);
            return false;
        }
    }
    game::terrain::DetailSurface d;
    game::terrain::detailFromInt16(state.w,state.h,state.k,state.heights,d);
    view_->setTerrainDetail(&d,state.splat.empty()?nullptr:&state.splat);
    view_->buildTerrain(*dev_,grid);
    livePatchTerrain_=state;livePatchObjectSceneDirty_=true;
    return true;
}
std::unique_ptr<livepatch::PreparedPatch> GameClient::prepareLivePatchTypes(const livepatch::TypesCandidate& c,std::string* why){
    using namespace livepatch;
    auto fail=[&](const char* r)->std::unique_ptr<PreparedPatch>{if(why)*why=r;return {};};
    if(!sim_||netMatch_||city_||playback_||mapLoading_||mapIndex_>=maps_.size())return fail("a local paused match is required");
    if(!hostCanDebug()||!hostPaused()||pendingHostSteps_||!canRenderPausedPresentation()||runtimeTextureTask_||
       livePatchAppearanceActive_)return fail("not at the paused barrier");
    Json next;
    if(netMatch_){   // Stage 50: a types patch reopens the match, which a lockstep session cannot do on one client
        if(why)*why="new types reopen the match: not in a network match yet (edit objects, rules and modules instead)";
        return {};
    }
    if(!appendTypes(rulesJson_,c,next,why))return {};
    try{
        const Rules check=loadRules(next);
        if(check.types.size()!=rules_.types.size()+c.add.size())return fail("the rules parser did not add the types");
        for(std::size_t i=0;i<rules_.types.size();++i)
            if(check.types[i].id!=rules_.types[i].id)return fail("existing type order changed");
    }catch(const std::exception& ex){if(why)*why=ex.what();return {};}
    // The paused state, kept for the publish and the exact rollback.
    MatchFile paused;
    paused.map=maps_[mapIndex_].file;paused.setup=matchSetup_.dump();paused.contentHash=matchContentHash_;
    paused.seed=sim_->config().seed;paused.simulation=sim_->serialize();
    for(const auto& bot:bots_)paused.bots.emplace_back(bot.player(),bot.saveState(*sim_));
    if(paused.simulation.empty())return fail("this match cannot be saved");
    const auto tick=sim_->tick();
    const auto state=sim_->stateChecksum();
    auto previous=std::make_shared<Json>(rulesJson_);
    auto safe=[this,tick]{
        return livePatchTypesActive_&&sim_&&sim_->tick()==tick&&hostPaused()&&!mapLoading_&&
            canRenderPausedPresentation()&&dev_&&dev_->gpuHealthy();
    };
    auto transaction=std::make_unique<TexturePreparation>(
        [safe]{return safe()?Preparation::Ready:Preparation::Failed;},
        [this,c,next,paused,state,previous,safe]{
            if(!safe()){std::fprintf(stderr,"[livepatch] types: not at the paused barrier\n");return Mutation::Unchanged;}
            std::string why;
            if(!reopenPausedWithRules(next,paused,&why)||sim_->stateChecksum()!=state) {
                std::fprintf(stderr,"[livepatch] types: reopen refused (%s); restoring the paused match\n",
                    why.empty()?"state differs after reopen":why.c_str());
                return reopenPausedWithRules(*previous,paused,&why)?Mutation::Unchanged:Mutation::Indeterminate;
            }
            for(const auto& s:c.spawn) {
                LiveEdit e;e.op=LiveEditOp::Spawn;e.component=s.type;e.value={int64_t(s.owner)};
                e.point=Vec3{Real::fromRatio(int64_t(std::llround(s.x*256.0)),256),Real{},Real::fromRatio(int64_t(std::llround(s.z*256.0)),256)};
                Entity made=kNullEntity;
                const auto r=sim_->applyLiveEdit(e,&made);
                if(made==kNullEntity)std::fprintf(stderr,"[livepatch] types: spawn of %s refused (%d)\n",s.type.c_str(),int(r));
            }
            std::fprintf(stderr,"[livepatch] types: match reopened at tick %llu with %zu types, %zu spawned\n",
                (unsigned long long)sim_->tick(),rules_.types.size(),c.spawn.size());
            livePatchObjectExpected_.emplace(sim_->tick(),sim_->checksum());livePatchObjectSceneDirty_=true;
            return Mutation::Done;
        },
        [this,paused,previous,safe]{
            if(!safe())return Mutation::Unchanged;
            std::string why;
            if(!reopenPausedWithRules(*previous,paused,&why))return Mutation::Indeterminate;
            livePatchObjectExpected_.emplace(sim_->tick(),sim_->checksum());livePatchObjectSceneDirty_=true;
            return Mutation::Done;
        },
        [this]{livePatchTypesActive_=false;});
    livePatchTypesActive_=true;
    (void)tick;
    return transaction;
}

std::unique_ptr<livepatch::PreparedPatch> GameClient::prepareLivePatchPrismaGraph(const livepatch::PrismaGraphCandidate& candidate){
    using namespace livepatch;
    if(!canRenderPausedPresentation()||!dev_||!dev_->gpuHealthy()||
       !gpuDeviceLease_.validFor(*dev_)||runtimeTextureTask_||livePatchAppearanceActive_)return {};
    const auto old=prisma_->liveTuning().graphTarget();
    const bool compositor=bool(candidate.compositor);
    if(!old||old->publication!=candidate.publication||old->version!=candidate.version||
       old->view!=3ULL||old->version>UINT64_MAX-2||compositor==candidate.shaderGraph.has_value()||
       (compositor?!old->compositor:!old->shaderGraph))return {};
    auto* const owner=sim_.get();const auto tick=owner->tick();
    auto safe=[this,owner,tick]{
        return livePatchAppearanceActive_&&sim_.get()==owner&&sim_->tick()==tick&&
            canRenderPausedPresentation()&&dev_&&dev_->gpuHealthy()&&gpuDeviceLease_.validFor(*dev_);
    };
    auto transaction=std::make_unique<TexturePreparation>(
        [this,candidate,safe]{
            if(!safe())return Preparation::Failed;
            const Json* graph=candidate.shaderGraph?&*candidate.shaderGraph:nullptr;
            return prisma_->prepareLiveGraph(candidate.publication,candidate.version,graph,candidate.compositor)?
                Preparation::Ready:Preparation::Failed;
        },
        [this,candidate,safe]{
            if(!safe())return Mutation::Unchanged;
            const Json* graph=candidate.shaderGraph?&*candidate.shaderGraph:nullptr;
            return prisma_->publishLiveGraph(candidate.publication,candidate.version,graph,candidate.compositor)?
                Mutation::Done:Mutation::Unchanged;
        },
        [this,old=*old,compositor,safe]{
            if(!safe())return Mutation::Unchanged;
            return prisma_->restoreLiveGraph(old.publication,old.version+1,old,compositor)?Mutation::Done:Mutation::Unchanged;
        },
        [this]{livePatchAppearanceActive_=false;});
    livePatchAppearanceActive_=true;
    return transaction;
}

std::unique_ptr<livepatch::PreparedPatch> GameClient::prepareLivePatchPrismaHdr(const livepatch::PrismaHdrCandidate& candidate){
    using namespace livepatch;
    if(!canRenderPausedPresentation()||!dev_||!dev_->gpuHealthy()||
       !gpuDeviceLease_.validFor(*dev_)||runtimeTextureTask_||livePatchAppearanceActive_)return {};
    const auto old=prisma_->liveTuning().hdrTarget();
    if(!old||old->publication!=candidate.publication||old->version!=candidate.version||
       old->view!=3ULL||old->version>UINT64_MAX-2||old->mode==candidate.mode)return {};
    auto* const owner=sim_.get();const auto tick=owner->tick();
    auto safe=[this,owner,tick]{
        return livePatchAppearanceActive_&&sim_.get()==owner&&sim_->tick()==tick&&
            canRenderPausedPresentation()&&dev_&&dev_->gpuHealthy()&&gpuDeviceLease_.validFor(*dev_);
    };
    auto transaction=std::make_unique<TexturePreparation>(
        [this,candidate,safe]{
            if(!safe())return Preparation::Failed;
            return prisma_->prepareLiveHdr(candidate.publication,candidate.version,candidate.mode)?Preparation::Ready:Preparation::Failed;
        },
        [this,candidate,safe]{
            if(!safe())return Mutation::Unchanged;
            return prisma_->publishLiveHdr(candidate.publication,candidate.version,candidate.mode)?Mutation::Done:Mutation::Unchanged;
        },
        [this,old=*old,safe]{
            if(!safe())return Mutation::Unchanged;
            return prisma_->restoreLiveHdr(old.publication,old.version+1,old)?Mutation::Done:Mutation::Unchanged;
        },
        [this]{prisma_->releaseLiveHdrReserve();livePatchAppearanceActive_=false;});
    livePatchAppearanceActive_=true;
    return transaction;
}

std::unique_ptr<livepatch::PreparedPatch> GameClient::prepareLivePatchShader(
        livepatch::MaterialAddress a,const livepatch::ShaderCandidate& candidate) {
    using namespace livepatch;
    using Status=render::Renderer3D::PipelineWarmStatus;
    if(!canRenderPausedPresentation()||!dev_||!dev_->gpuHealthy()||
       !gpuDeviceLease_.validFor(*dev_)||runtimeTextureTask_||livePatchAppearanceActive_||
       !candidate.program||!compatibleLiveShader(*candidate.program))return {};
    const auto graphStatus=runtimeTextureGraph_->status();
    if(graphStatus.getBool("busy")||graphStatus.getBool("gpuTextureSetReady"))return {};
    const auto id=candidate.identity;
    auto original=view_->livePatchShaderMaterialCopy(a.type,a.choice,id);
    if(!original||(original->shaderGraph&&!compatibleLiveShader(*original->shaderGraph)))return {};
    auto replacement=*original;
    replacement.shaderGraph=candidate.program;
    replacement.graphSourcePins={};
    for(auto& index:replacement.graphTextures)index=-1;
    auto* const owner=sim_.get();
    const auto tick=owner->tick();
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(60);
    auto safe=[this,owner,tick] {
        return livePatchAppearanceActive_&&sim_.get()==owner&&sim_->tick()==tick&&
            canRenderPausedPresentation()&&dev_&&dev_->gpuHealthy()&&gpuDeviceLease_.validFor(*dev_);
    };
    auto targetCurrent=[this,a,id,safe] {
        if(!safe())return false;
        const auto current=view_->graphMaterialTarget(a.type,a.choice,a.material);
        return current&&current->identity.publication==id.publication&&current->identity.version==id.version;
    };
    // Retain original material/program and generation pins in the transaction.
    // Warm both appearances on the existing renderer before any publication.
    auto transaction=std::make_unique<TexturePreparation>(
        [this,a,id,targetCurrent,deadline,old=*original,replacement] {
            if(!targetCurrent()||std::chrono::steady_clock::now()>=deadline)return Preparation::Failed;
            if(r3d_->hasPendingModelPipelineJobs())r3d_->pollPendingModelPipelineJobs();
            const auto prior=view_->warmLivePatchShaderMaterial(a.type,a.choice,id,old);
            if(prior==Status::Failed)return Preparation::Failed;
            const auto next=view_->warmLivePatchShaderMaterial(a.type,a.choice,id,replacement);
            if(next==Status::Failed)return Preparation::Failed;
            return prior==Status::Ready&&next==Status::Ready?Preparation::Ready:Preparation::Pending;
        },
        [this,a,id,targetCurrent,replacement] {
            if(!targetCurrent())return Mutation::Unchanged;
            if(view_->warmLivePatchShaderMaterial(a.type,a.choice,id,replacement)!=Status::Ready)
                return Mutation::Unchanged;
            const bool ok=view_->restoreLivePatchMaterial(a.type,a.choice,id,replacement);
            if(ok)runtimeTextureGraph_->invalidateOutputReuseReceipt();
            return ok?Mutation::Done:Mutation::Unchanged;
        },
        [this,a,id,safe,old=std::move(*original)] {
            if(!safe())return Mutation::Unchanged;
            auto expected=id;++expected.version;
            if(r3d_->hasPendingModelPipelineJobs())r3d_->pollPendingModelPipelineJobs();
            if(view_->warmLivePatchShaderMaterial(a.type,a.choice,expected,old)!=Status::Ready)
                return Mutation::Unchanged;
            const bool ok=view_->restoreLivePatchMaterial(a.type,a.choice,expected,old);
            if(ok)runtimeTextureGraph_->invalidateOutputReuseReceipt();
            return ok?Mutation::Done:Mutation::Unchanged;
        },
        [this] {livePatchAppearanceActive_=false;});
    livePatchAppearanceActive_=true;
    return transaction;
}

std::unique_ptr<livepatch::PreparedPatch> GameClient::prepareLivePatchTexture(
        livepatch::MaterialAddress a,const livepatch::TextureCandidate& candidate) {
    using namespace livepatch;
    using namespace render::texture_graph;
    if(!canRenderPausedPresentation()||!dev_||!gpuDeviceLease_.validFor(*dev_)||
       runtimeTextureTask_||livePatchAppearanceActive_)return {};
    const auto status=runtimeTextureGraph_->status();
    if(status.getBool("busy")||status.getBool("gpuTextureSetReady"))return {};
    auto original=view_->livePatchMaterialCopy(a.type,a.choice,candidate.identity);
    if(!original)return {};
    if(candidate.imported && (original->alpha!=render::AlphaMode::Opaque || original->transparent))return {};
    // Copy retains procedural image generation pins. No Model/texture
    // pointers escape the owner; every use re-resolves publication.
    const auto id=candidate.identity;
    auto* const owner=sim_.get();
    const auto tick=owner->tick();
    if(livePatchTextureGeneration_==UINT64_MAX)return {};
    const auto generation="livepatch-cpu-"+std::to_string(id.publication)+"-"+
        std::to_string(++livePatchTextureGeneration_);
    const auto backend=dev_->info().backend;
    const auto route=candidate.imported ? (dev_->gpuHealthy()?TextureRoute::Cpu:TextureRoute::Refused) : chooseTextureRoute(dev_->gpuHealthy(),
        dev_->supportsCompute()&&(backend==gfx::Backend::Metal||backend==gfx::Backend::Vulkan),
        std::size_t(candidate.graph.getInt("size",0)),candidate.graph["nodes"].size());
    if(route==TextureRoute::Refused)return {};
    struct Work {
        TextureRoute route=TextureRoute::Refused;
        std::string request;
        bool cpuStarted=false,draining=false;
    };
    auto work=std::make_shared<Work>();work->route=route;
    auto safe=[this,owner,tick]{
        return livePatchAppearanceActive_&&sim_.get()==owner&&sim_->tick()==tick&&
            canRenderPausedPresentation()&&dev_&&dev_->gpuHealthy()&&gpuDeviceLease_.validFor(*dev_);
    };
    auto targetCurrent=[this,a,id,safe] {
        if(!safe())return false;
        const auto current=view_->graphMaterialTarget(a.type,a.choice,a.material);
        return current&&current->identity.publication==id.publication&&current->identity.version==id.version;
    };
    auto cancelGpu=[this,work]{
        if(work->request.empty())return;
        const auto s=runtimeTextureGraph_->status();
        if(s.getStr("request")==work->request&&!s.getBool("published")&&
           (s.getStr("state")=="queued"||s.getStr("state")=="pending"||s.getStr("state")=="ready")) {
            Json p=Json::object();p.set("request",Json::string(work->request));
            runtimeTextureGraph_->cancel(p,runtimeTextureScope_);
        }
    };
    // All callbacks remain on the presentation owner; CPU worker owns
    // immutable graph data only. Fallback never follows a publication.
    auto transaction=std::make_unique<TexturePreparation>(
        [this,work,targetCurrent,cancelGpu,graph=candidate.graph,imported=candidate.imported]{
            if(!targetCurrent())return Preparation::Failed;
            if(work->route==TextureRoute::Gpu) {
                runtimeTextureGraph_->tick(*dev_,runtimeTextureScope_);
                const auto s=runtimeTextureGraph_->status();
                if(s.getStr("request")!=work->request)return Preparation::Failed;
                if(s.getBool("gpuTextureSetReady"))return Preparation::Ready;
                if(s.getStr("state")!="failed"&&s.getStr("state")!="cancelled")
                    return Preparation::Pending;
                // Failed resident generation: drain owner before fallback.
                cancelGpu();work->route=TextureRoute::Cpu;work->draining=true;
            }
            if(work->draining) {
                runtimeTextureGraph_->tick(*dev_,runtimeTextureScope_);
                const auto s=runtimeTextureGraph_->status();
                if(s.getBool("busy")||s.getBool("gpuTextureSetReady"))return Preparation::Pending;
                work->draining=false;
            }
            if(!work->cpuStarted) {
                if(!(imported?livePatchCpuTexture_.startImported(imported):livePatchCpuTexture_.start(graph)))return Preparation::Failed;
                work->cpuStarted=true;
                return Preparation::Pending;
            }
            return livePatchCpuTexture_.poll();
        },
        [this,a,id,work,generation,targetCurrent]{
            if(!targetCurrent())return Mutation::Unchanged;
            if(work->route==TextureRoute::Cpu) {
                auto set=livePatchCpuTexture_.take();
                if(!set)return Mutation::Unchanged;
                const bool ok=view_->publishLivePatchCpuTextures(a.type,a.choice,id,set->program,
                    set->images,generation);
                if(ok)runtimeTextureGraph_->invalidateOutputReuseReceipt();
                return ok?Mutation::Done:Mutation::Unchanged;
            }
            const auto s=runtimeTextureGraph_->status();
            if(s.getStr("request")!=work->request||!s.getBool("gpuTextureSetReady"))return Mutation::Unchanged;
            std::string why;
            return view_->applyCompletedGraphMaterial(a.type,a.choice,id,*runtimeTextureGraph_,
                runtimeTextureScope_,work->request,&why)?Mutation::Done:Mutation::Unchanged;
        },
        [this,a,id,safe,original=std::move(*original)]{
            if(!safe())return Mutation::Unchanged;
            auto expected=id;++expected.version;
            const bool ok=view_->restoreLivePatchMaterial(a.type,a.choice,expected,original);
            if(ok)runtimeTextureGraph_->invalidateOutputReuseReceipt();
            return ok?Mutation::Done:Mutation::Unchanged;
        },
        [this,work,cancelGpu]{
            if(!livePatchAppearanceActive_)return;
            if(work->cpuStarted)livePatchCpuTexture_.cancel();
            try {cancelGpu();}
            catch(...){pausedPresentationFault_=true;}
            livePatchAppearanceActive_=false;
        });
    livePatchAppearanceActive_=true;
    if(route==TextureRoute::Gpu) {
        try {
            ResidentMaterialOptions options;
            options.acceptance=ResidentAcceptance::CpuReference;
            options.timeoutMs=30000;
            const auto result=runtimeTextureGraph_->startResidentMaterial(candidate.graph,Json::object(),
                runtimeTextureScope_,gpuDeviceLease_,options,id);
            work->request=result.getStr("request");runtimeTextureRequest_=work->request;
            if(work->request.empty())return {};
        }catch(...) {
            // Do not guess ownership if start failed after scheduling work.
            const auto s=runtimeTextureGraph_->status();
            if(s.getBool("busy")||s.getBool("gpuTextureSetReady"))return {};
            work->route=TextureRoute::Cpu;
        }
    }
    return transaction;
}
std::string GameClient::livePatchMaterialContext(const markup::Annotation& a,const markup::SceneContext* scene) const {
    if(!canRenderPausedPresentation()||runtimeTextureTask_)return {};
    std::vector<std::uint32_t> types;
    std::vector<std::uint64_t> entities;
    if(scene&&markup::validSceneContext(*scene,a.frame))for(const auto& stroke:a.strokes) {
        const auto box=markup::bounds(stroke);
        if(!box)continue;
        for(const auto& entity:scene->candidates) {
            if(entity.screen.x<box->left||entity.screen.x>box->right||
               entity.screen.y<box->top||entity.screen.y>box->bottom)continue;
            if(std::find(entities.begin(),entities.end(),entity.entity)==entities.end()&&entities.size()<8)
                entities.push_back(entity.entity);
            if(std::find(types.begin(),types.end(),entity.type)==types.end()&&types.size()<8)
                types.push_back(entity.type);
        }
    }
    std::string out="\nLivePatch Material targets (resident shared type/choice appearance, not per-entity; projected candidates only):\n";
    std::size_t count=0;
    if(const auto& t=prisma_->liveTuning().hdrTarget();t){
        Json row=Json::object();row.set("publication",Json::string(std::to_string(t->publication)));
        row.set("version",Json::string(std::to_string(t->version)));row.set("mode",Json::string(render::prismaLiveHdrName(t->mode)));
        row.set("hdr",Json::fromBool(t->hdr));row.set("width",Json::number(int64_t(t->width)));row.set("height",Json::number(int64_t(t->height)));
        out+="\nPRISMA HDR format: prisma-hdr:"+std::to_string(t->publication)+" "+row.dump(-1)+"\n";++count;
    }
    if(const auto& t=prisma_->liveTuning().graphTarget();t){
        Json row=Json::object();row.set("publication",Json::string(std::to_string(t->publication)));
        row.set("version",Json::string(std::to_string(t->version)));
        row.set("shaderGraph",Json::fromBool(t->shaderGraph));row.set("compositor",Json::fromBool(t->compositor));
        if(t->compositor){
            row.set("compositorPasses",Json::number(int64_t(t->compositorPasses)));
            Json inputs=Json::array();for(int i:t->cameraInputs)inputs.push(Json::number(int64_t(i)));
            row.set("cameraInputs",std::move(inputs));
        }
        // Current graph only when small; the authored source stays the reference.
        if(t->shaderGraph&&t->graph.dump(-1).size()<=4096)row.set("graph",t->graph);
        out+="\nPRISMA post graph: prisma-graph:"+std::to_string(t->publication)+" "+row.dump(-1)+"\n";++count;
    }
    if(const auto& t=prisma_->liveTuning().stackTarget();t){
        Json row=Json::object();row.set("publication",Json::string(std::to_string(t->publication)));
        row.set("version",Json::string(std::to_string(t->version)));row.set("active",Json::fromBool(t->active));
        Json current=Json::array();
        for(const auto& e:t->effects){
            Json fx=Json::object();fx.set("effect",Json::string(render::prismaType(e.type).id));
            fx.set("enabled",Json::fromBool(e.enabled));fx.set("encoded",Json::fromBool(e.encoded));
            current.push(std::move(fx));
        }
        row.set("effects",std::move(current));
        out+="\nPRISMA stack (add/enable/disable/remove effects; payload {publication,version,effects:{\"<id>\":true|false|null|{values}}}; "
             "order is the fixed pipeline order): prisma-stack:"+std::to_string(t->publication)+" "+row.dump(-1)+"\n";
        std::string addable;
        for(const auto& d:render::prismaCatalog())if(render::prismaStackAddable(d.type)){
            if(!addable.empty())addable+=",";addable+=d.id;
        }
        out+="PRISMA effects that can be added: "+addable+"\n";++count;
    }
    if(const auto& t=prisma_->liveTuning().outputTarget();t){
        Json row=Json::object();row.set("publication",Json::string(std::to_string(t->publication)));
        row.set("version",Json::string(std::to_string(t->version)));row.set("values",t->values);
        row.set("manualAvailable",Json::fromBool(t->manualAvailable));
        out+="\nPRISMA HDR output: prisma-output:"+std::to_string(t->publication)+" "+row.dump(-1)+"\n";++count;
    }
    const auto& postTargets=prisma_->liveTuning().targets();
    if(!postTargets.empty())out+="\nLivePatch PRISMA primary-camera resident encoded effects (absolute scalar/RGB values):\n";
    for(const auto& t:postTargets){
        Json row=Json::object();row.set("publication",Json::string(std::to_string(t.publication)));
        row.set("version",Json::string(std::to_string(t.version)));
        row.set("effect",Json::string(render::prismaType(t.type).id));
        row.set("values",t.values);row.set("hdr",Json::fromBool(t.hdr));
        out+="prisma:"+std::to_string(t.publication)+" "+row.dump(-1)+"\n";++count;
    }
    for(auto type:types)for(std::size_t choice=0;choice<4&&count<24;++choice)
        for(std::size_t material=0;material<16&&count<24;++material) {
            auto state=view_->scalarPbrState(type,choice,material);
            if(!state) {
                const auto target=view_->graphMaterialTarget(type,choice,material);
                if(!target)continue;
                auto existing=view_->livePatchShaderMaterialCopy(type,choice,target->identity);
                if(!existing||!existing->shaderGraph||!livepatch::compatibleLiveShader(*existing->shaderGraph))continue;
                Json payload=Json::object();
                payload.set("publication",Json::string(std::to_string(target->identity.publication)));
                payload.set("version",Json::string(std::to_string(target->identity.version)));
                payload.set("supportedPatch",Json::string("ShaderGraph"));
                out+="material:"+std::to_string(type)+":"+std::to_string(choice)+":"+std::to_string(material)+
                    " "+payload.dump(-1)+"\n";
                ++count;continue;
            }
            const auto& id=state->identity;
            const livepatch::PbrValues v{state->color,state->roughness,state->metallic};
            if(!livepatch::validPbr(v))continue;
            Json payload=Json::object();payload.set("publication",Json::string(std::to_string(id.publication)));
            payload.set("version",Json::string(std::to_string(id.version)));
            Json color=Json::array();for(float x:v.color)color.push(Json::number(double(x),6));
            payload.set("baseColor",std::move(color));payload.set("roughness",Json::number(double(v.roughness),6));
            payload.set("metallic",Json::number(double(v.metallic),6));
            out+="material:"+std::to_string(type)+":"+std::to_string(choice)+":"+std::to_string(material)+
                " "+payload.dump(-1)+"\n";
            ++count;
        }
#if !defined(AIVERSE_CLIENT_NO_FX)
    const auto effects=fx_->particles().liveAppearanceTargets();
    const auto gpuEffects=fx_->gpuLiveAppearanceTargets();
    const auto volumeEffects=fx_->volumeLiveAppearanceTargets();
    const auto volumeParticles=fx_->volumeParticleLiveAppearanceTargets();
    auto appendEffect=[&](const fx::LiveFxTarget& effect,livepatch::EffectOwner kind) {
        Json row=Json::object();row.set("publication",Json::string(std::to_string(effect.publication)));
        row.set("version",Json::string(std::to_string(effect.version)));
        row.set("name",Json::string(effect.name.substr(0,128)));
        if(kind==livepatch::EffectOwner::Volume)row.set("cells",Json::number(int64_t(effect.cells)));
        else if(effect.sourceOnly){row.set("particleCountKnown",Json::fromBool(false));row.set("sizeFixed",Json::fromBool(true));}
        else row.set("particles",Json::number(int64_t(effect.particles)));
        Json tint=Json::array();for(float x:effect.appearance.tint)tint.push(Json::number(double(x),6));
        row.set("tint",std::move(tint));row.set("size",Json::number(double(effect.appearance.size),6));
        const auto address=kind==livepatch::EffectOwner::VolumeParticle?"volume-particle-effect:"+std::to_string(effect.publication):
            kind==livepatch::EffectOwner::Volume?"volume-effect:"+std::to_string(effect.publication):
            kind==livepatch::EffectOwner::Gpu?"gpu-effect:"+std::to_string(effect.publication):"effect:"+std::to_string(effect.effect);
        out+=address+" "+row.dump(-1)+"\n";
        ++count;
    };
    if(!effects.empty())out+="\nLivePatch Effect targets (active CPU billboards; whole effect, not region or visibility certified):\n";
    for(const auto& effect:effects)appendEffect(effect,livepatch::EffectOwner::Cpu);
    if(!gpuEffects.empty())out+="\nLivePatch dedicated GPU/twin, shared GPU and eligible graph GPU sources (not region or visibility certified):\n";
    for(const auto& effect:gpuEffects)appendEffect(effect,livepatch::EffectOwner::Gpu);
    if(!volumeEffects.empty())out+="\nLivePatch gas volumes and eligible coupled gas/particle pairs (shared optical tint/opacity, size must equal 1; visibility not certified):\n";
    for(const auto& effect:volumeEffects)appendEffect(effect,livepatch::EffectOwner::Volume);
    if(!volumeParticles.empty())out+="\nLivePatch independent volumetric particle graphs (optical tint/opacity, size=1; particle count estimated, visibility not certified):\n";
    for(const auto& effect:volumeParticles)appendEffect(effect,livepatch::EffectOwner::VolumeParticle);
    const auto emissions=fx_->liveEmissionTargets();
    if(!emissions.empty())out+="\nLivePatch graph emission targets (future births only; paused screenshot is unchanged by design):\n";
    for(const auto& target:emissions){
        Json row=Json::object();
        row.set("publication",Json::string(std::to_string(target.publication)));
        row.set("version",Json::string(std::to_string(target.version)));
        row.set("name",Json::string(target.name.substr(0,128)));
        row.set("burstsPerSecond",Json::number(double(target.value.burstsPerSecond),9));
        row.set("particleLifetime",Json::number(double(target.value.particleLifetime),9));
        row.set("particleSpeed",Json::number(double(target.value.particleSpeed),9));
        out+="emission-effect:"+std::to_string(target.publication)+" "+row.dump(-1)+"\n";
        ++count;
    }
    const auto spawns=fx_->liveSpawnEmissionTargets();
    if(!spawns.empty())out+="\nLivePatch GPU/twin and shared arena spawn targets (particles, not bursts; future births only):\n";
    for(const auto& target:spawns){
        Json row=Json::object();
        row.set("publication",Json::string(std::to_string(target.publication)));
        row.set("version",Json::string(std::to_string(target.version)));
        row.set("name",Json::string(target.name.substr(0,128)));
        row.set("particlesPerSecond",Json::number(double(target.value.particlesPerSecond),9));
        row.set("particlesPerMeter",Json::number(double(target.value.particlesPerMeter),9));
        row.set("particleLifetime",Json::number(double(target.value.particleLifetime),9));
        row.set("particleSpeed",Json::number(double(target.value.particleSpeed),9));
        row.set("spread",Json::number(double(target.value.spread),9));
        out+="spawn-effect:"+std::to_string(target.publication)+" "+row.dump(-1)+"\n";
        ++count;
    }
    const auto programs=fx_->liveProgramTargets();
    if(!programs.empty())out+="\nLivePatch Spawn/Update program targets (new particles only; old particles retain their program):\n";
    for(const auto& target:programs){
        Json row=Json::object();row.set("publication",Json::string(std::to_string(target.publication)));
        row.set("version",Json::string(std::to_string(target.version)));
        row.set("name",Json::string(target.name.substr(0,128)));
        row.set("program",target.program);
        out+="program-effect:"+std::to_string(target.publication)+" "+row.dump(-1)+"\n";
        ++count;
    }
    if(fx_->entityEffectsConfigured()){
        // Stage 49: the live entity-effects layer (add/replace/remove effects carried by objects on this pause).
        Json row=Json::object();
        row.set("version",Json::string(std::to_string(fx_->entityEffectsLayerVersion())));
        row.set("spectraFx",fx_->entityEffectsLayer());
        Json names=Json::array();
        for(const auto& name:fx_->entityEffectNames())if(names.size()<64)names.push(Json::string(name.substr(0,128)));
        out+="\nLivePatch entity effects layer (selector rules read after rules and map; effects in use: "+names.dump(-1)+"):\n";
        out+=std::string(livepatch::kEntityEffectsTarget)+" "+row.dump(-1)+"\n";
        ++count;
    }
    const auto graphs=fx_->liveGraphTargets();
    if(!graphs.empty())out+="\nLivePatch compatible full graph replacement targets (future births only):\n";
    for(const auto& target:graphs){
        Json row=Json::object();row.set("publication",Json::string(std::to_string(target.publication)));
        row.set("version",Json::string(std::to_string(target.version)));
        row.set("name",Json::string(target.name.substr(0,128)));
        row.set("graph",target.graph);row.set("overrides",target.overrides);
        row.set("graphIsBase",Json::fromBool(target.graphIsBase));row.set("currentProgram",target.program);
        out+="graph-effect:"+std::to_string(target.publication)+" "+row.dump(-1)+"\n";
        ++count;
    }
#endif
    {
        // Stage 40: look:<type> authoring edits for the marked types; named materials come from materials.json.
        std::string rows;
        for(auto type:types){
            if(type>=rules_.types.size()||!view_->typeLoaded(uint16_t(type)))continue;
            Json row=Json::object();
            const Json& v=rules_.types[type].view;
            for(const char* key:{"materials","assign","variant","team"})if(v.has(key))row.set(key,v[key]);
            std::string dump=row.dump(-1);if(dump.size()>2048)dump=dump.substr(0,2048)+"...";
            rows+="look:"+rules_.types[type].id+" "+dump+"\n";++count;
        }
        if(!rows.empty()){
            out+="\nLivePatch Look targets (Kind Material, type appearance authoring; current materials/assign/variant/team):\n"+rows;
            const auto names=view_->materialLibraryNames();
            if(!names.empty()){
                out+="Project materials (materials.json):";
                for(size_t i=0;i<names.size()&&i<64;++i)out+=(i?", ":" ")+names[i];
                out+="\n";
            }
        }
    }
    if(sim_){
        // Stage 41: object fields and registered persistent components of the marked entities (Kind Object).
        std::string rows;
        for(auto packed:entities){
            const Entity e{std::uint32_t(packed),std::uint32_t(packed>>32)};
            if(!sim_->world().alive(e))continue;
            Json row=Json::object();
            row.set("fields",livepatch::objectFieldValues(*sim_,e));
            row.set("components",livepatch::objectComponentValues(*sim_,e));
            std::string dump=row.dump(-1);if(dump.size()>4096)dump=dump.substr(0,4096)+"...";
            rows+=livepatch::entityAddress(e)+" "+dump+"\n";++count;
        }
        if(!rows.empty()){
            out+="\nLivePatch Object targets (Kind Object; fields = registered set fields, components = persistent ECS slots):\n"+rows;
            const auto ids=sim_->persistentEcs().componentIds();
            if(!ids.empty()){
                out+="Addable persistent components:";
                for(size_t i=0;i<ids.size()&&i<96;++i)out+=(i?", ":" ")+ids[i];
                out+="\n";
            }
        }
    }
    if(ui_.context()){
        // Stage 38: UI content files the open documents read; the payload is the whole new text of one file.
        std::string rows;
        for(const char* name:{"hud.rml","menu.rml","lobby.rml","howto.rml","skin.rcss","theme.rcss","screens.rcss"}){
            std::string text;
            if(!ui_.readFile(std::string("ui/")+name,text))continue;
            rows+=std::string("ui:")+name+" {\"bytes\":"+std::to_string(text.size())+"}\n";++count;
        }
        if(!rows.empty())out+="\nLivePatch Ui targets (whole UTF-8 text of one UI file: RML, RCSS or Lua a document loads; "
            "ui:a:b.rml = ui/a/b.rml, also ui:screens:<name>.rml and ui:hud:<name>.rml):\n"+rows;
    }
    if(!count)return {};
    return out;
}
#endif

#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)   // declared with the other MARKUP hooks (GameClient.h)
std::string GameClient::livePatchLogicContext() const {
    if(!sim_)return {};
    auto* core=sim_->module().getIf<game::GameCore>();
    if(!core)return {};
    const auto ids=core->native().ids();
#if AIVERSE_NATIVE_HOT_RELOAD && defined(__EMSCRIPTEN__)
    std::string out="This web Debug build loads code (WebAssembly side modules): code:ID is available. Build the module "
                    "with the same emsdk (target aiverse_native_ID_hot -> livepatch-modules/ID.wasm), upload it with "
                    "livepatch_upload_module, then propose Logic code:ID {\"code\":\"<sha256>\"}.";
#elif AIVERSE_NATIVE_HOT_RELOAD
    std::string out="This build loads code (desktop Debug hot reload): code:ID is available.";
#else
    std::string out="This build cannot load code: logic edits use rules, native:ID or lua:ID.";
#endif
    out+=" Logic owners:";
    if(sim_->liveDataOwner("rules"))out+=" rules";
    for(const auto& id:ids) {
        out+=" "+id+"(";
        out+=sim_->liveDataOwner("native:"+id)?"native:"+id+" ":"";
        if(sim_->liveDataOwner("lua:"+id))out+=std::string("lua:")+id+(core->native().luaTwinActive(id)?" twin active":"");
        out+=")";
        if(out.size()>4000){out+=" ...";break;}
    }
    if(ids.empty())out+=" (no native modules)";
    for(const auto& id:ids) {
        std::string last;
        if(const auto n=core->native().luaTwinErrors(id,&last))
            out+="\nLua twin "+id+": "+std::to_string(n)+" runtime error(s), last: "+last.substr(0,300);
    }
    // Stage 46: new types from scratch (appended after these ids, which stay as they are).
    if(!netMatch_&&!city_&&!playback_) {
        out+="\nNew types: Kind Logic target types. Existing type ids:";
        std::size_t n=0;
        for(const auto& t:rules_.types){if(++n>64){out+=" ...";break;}out+=" "+t.id;}
    }
    // Terrain editor on pause: sculpt / paint strokes (engine/livepatch/TerrainPatch.h payload).
    if(!netMatch_&&!city_&&!playback_&&view_.get()&&!view_->planetMode()&&sim_) {
        const auto& grid=core->state(*sim_).grid;
        out+="\nTerrain: Kind Logic target terrain, {\"strokes\":[{\"tool\":\"sculpt\",\"op\":\"raise|lower|smooth|flatten|noise|set|erode|stamp\","
             "\"points\":[[x,z],...],\"radius\":R,\"strength\":S,\"hardness\":0..1},{\"tool\":\"paint\",\"layer\":0..3,...}]}; map "+
             std::to_string(grid.w)+" x "+std::to_string(grid.h)+" cells (x, z in cells)";
        if(rules_.terrain.heightfield()&&grid.hasCorners())out+="; heightfield simulation: paint only on pause, heights in Studio";
    }
    return out+"\n";
}
#endif

} // namespace aiverse::client
