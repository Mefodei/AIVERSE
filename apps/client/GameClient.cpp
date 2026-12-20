#include "engine/net/online/OnlineLua.h"
#include "engine/ui/UiLanguage.h"
#include "engine/ui/UiScreenReader.h"
#include "engine/platform/SystemSpeech.h"
#if defined(AIVERSE_NEURAL_VOICES)
#include "engine/audio/NeuralSpeechBackend.h"
#endif
#include "engine/video/VideoSystem.h"   // Indirect<VideoSystem> member
#include "ClientSplats.h"   // Indirect<ClientSplats> member
#include "engine/ui/RaceHud.h"
#include "engine/platform/WindowSettings.h"
#include "engine/platform/Haptics.h"
#include "engine/render/PrismaVolumeData.h"
#include "engine/render/PrismaDlss.h"
#include "engine/view/VisibilityVolume.h"
#include "engine/game/InitialVars.h"
#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
#include "engine/livepatch/NativeParity.h"
#include "engine/pack/Sha256.h"
#endif
#include "engine/data/JsonCompose.h"
// Generic RTS game client. Everything game-specific comes from the project's data (game.json,
// rules.json, maps): the same executable plays a Warcraft-like, a Red-Alert-like or a
// Mushroom-Wars-like game.
//
// Mouse:  left click / drag box = select (Shift adds, double click = all of that type on screen)
//         right click = smart command (move / attack / gather / return / send garrison), Shift queues
//         A = attack-move, S = stop, H = hold, P = patrol, Esc = cancel / pause
//         Ctrl+1..9 = set control group, 1..9 = recall; WASD/arrows or screen edge = scroll, wheel = zoom
//         Garrison buildings: drag from your building to a target to send troops (percent in the HUD)
// Touch:  tap = select / command, drag = scroll (or send from your garrison building), pinch = zoom
// F8:     RmlUi debugger. The UI itself is data: engine/assets/ui/*.rml (see ClientUi.cpp).
#include <fstream>
#include "engine/core/Hash.h"
#include <cstdlib>
#include <cstring>
#if defined(__ANDROID__)
#include <android/log.h>
#endif
#include <algorithm>
#include <array>
#include <cmath>
#include <chrono>
#if defined(AIVERSE_WITH_VULKAN) && !defined(__APPLE__)
#include "engine/gfx/vulkan/Vulkan.h"
#endif
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include "engine/render/TextureCache.h"
#include "engine/render/StrataTriangleBudget.h"
#include "engine/render/GlobalGeometryPool.h"
#include "ClientSplash.h"
#include "ClientPulse.h"
#include "engine/platform/DeviceVitals.h"
#include "NoticeEvents.h"
#include "GameClientMembers.h"
#if AIVERSE_NATIVE_HOT_RELOAD
#include "engine/game/NativeHotReload.h"
#endif
#include "engine/render/HybridAoSceneHost.h"
#include "engine/render/RenderLightingSettings.h"
#include "engine/render/SunShadowProjection.h"
#include "engine/render/SunShadowCasterPages.h"
#include "StartPlayers.h"
#include "engine/view/game/EncounterDecals.h"   // boss encounters: ground marks
#include "engine/platform/ContentReader.h"
#include "engine/platform/EnhancedInputConfig.h"
#include "RegionSettings.h"
#include "engine/game/Localize.h"
#include "engine/game/Tiles.h"
#include "engine/render/CameraBehavior.h"
#include "engine/view/game/GameOverlayData.h"
#include "engine/world/TerraWeaveCavernsClientVisualHost.h"
#include "engine/world/TerraWeaveCavernsArchive.h"

using namespace aiverse;
using platform::Event;
using platform::EventType;
using platform::Key;
using i18n::Args;

namespace aiverse::client {

GameClient::GameClient() = default;
GameClient::~GameClient() = default;   // online_ (OnlineHost) is complete here

// Accessors of members held through Indirect<T> (GameClient.h forward-declares their types).
bool GameClient::canShutdown() const noexcept { return !view_->modelMutationBlocked(); }
GameViewAssetResidencyStats GameClient::assetResidencyStats() const { return view_->assetResidencyStats(); }
const render::GeometryScene& GameClient::staticGeometry() const { return view_->geometryScene(); }
const render::Prisma& GameClient::prismaDiagnostics() const { return *prisma_; }
void GameClient::setHostPostQuality(render::PrismaQuality quality) {
    hostPostQuality_=quality;
    prisma_->setQuality(quality);
}
gfx::TextureHandle GameClient::lensColorTarget(uint64_t key) const {
    return lensCamerasActive_?lensCameras_->colorTarget(key):gfx::TextureHandle{};
}
gfx::TextureHandle GameClient::lensDepthTarget(uint64_t key) const {
    return lensCamerasActive_?lensCameras_->depthTarget(key):gfx::TextureHandle{};
}
bool GameClient::lensTargetInfo(uint64_t key,int& w,int& h,bool& hdr) const {
    return lensCamerasActive_&&lensCameras_->targetInfo(key,w,h,hdr);
}
std::string GameClient::lensHybridAoStatus(uint64_t cameraEntity)const{
    return lensCamerasActive_?lensCameras_->host().postFx().hybridAoStatus(Entity::fromPacked(cameraEntity)):"off";
}
bool GameClient::bindLensColorTarget(int slot,uint64_t key) const {
    return lensCamerasActive_&&dev_&&lensCameras_->bindColorTarget(*dev_,slot,key);
}
#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
markup::OpaqueMetadataReadback::Ptr GameClient::takeMarkupOpaqueCapture() { return std::exchange(markupOpaqueCapture_,{}); }
markup::PerfFrame GameClient::markupPerfSnapshot() const {
    markup::PerfFrame p;std::vector<markup::PerfEntry> cpu;
    for(const auto& s:r3d_->renderSections())cpu.push_back({markup::perfLabel(s.name),s.ms});
    p.cpu=markup::perfAggregate(cpu);p.drawCalls=r3d_->drawCalls();
    return p;
}
#endif
bool GameClient::planet() const { return view_->planetMode(); }
int GameClient::fxQuality() const { return fx_->quality(); }
void GameClient::setFxQuality(int quality) { fx_->setQuality(quality); }
void GameClient::fxStartMatch() { fx_->startMatch(*sim_, spectator_ ? 0 : human_, *view_, mod().state(*sim_).grid); }
void GameClient::fxStopMatch() { fx_->stopMatch(); }
Json GameClient::hostAnimationGraphSnapshot(uint64_t entityKey,uint64_t epoch,graph_telemetry::History* history) const {
    auto snapshot=view_->sharedAnimationGraphDiagnostic(entityKey,epoch,history);
    if(!snapshot.getBool("available")){snapshot=view_->animationGraphDiagnostic(entityKey);snapshot.set("scope",Json::string("studio-game-view"));}
    return snapshot;
}
Json GameClient::hostAnimationGraphProfile(uint64_t entityKey,uint64_t epoch,const std::string& action){
    return view_->sharedAnimationProfile(entityKey,epoch,action);
}
Json GameClient::hostParticleStats() const {
#ifdef AIVERSE_CLIENT_NO_FX
    Json result = Json::object();
    for (const char* key : {"particles", "instances", "dropped", "culled", "drawCalls"})
        result.set(key, Json::number(int64_t{0}));
    return result;
#else
    const auto& stats=fx_->particles().stats();
    Json r=Json::object();
    r.set("particles",Json::number(int64_t(stats.particles)));r.set("instances",Json::number(int64_t(stats.instances)));
    r.set("dropped",Json::number(int64_t(stats.dropped)));r.set("culled",Json::number(int64_t(stats.culled)));
    r.set("drawCalls",Json::number(int64_t(stats.drawCalls)));
    return r;
#endif
}
void GameClient::fxConfigureEntityEffects(const Json& map) { fx_->configureEntityEffects(rulesJson_, map); }

bool GameClient::updateCavernsVisual(const Json& authored) {
    if(!dev_||!sim_||!authored.isObject())return false;
    if(lastCavernsVisualJson_==authored)return true;
    auto source=std::make_shared<terraweave::caverns::CaveVolumeSnapshot>(
        terraweave::caverns::caveSnapshotFromJson(authored));
    if(!cavernsVisual_){
        cavernsVisual_=std::make_unique<
            terraweave::caverns::CaveClientVisualHost>();
        cavernsVisual_->open(std::move(source));
    } else cavernsVisual_->replaceSnapshot(std::move(source));
    lastCavernsVisualJson_=authored;
    return true;
}

// ------------------------------------------------------------------ setup

void GameClient::init(gfx::Device& dev) {
    for (int i = 0; i < kInitSteps; ++i) initStep(dev, i);
}

float GameClient::initWeight(int step) {
    static const float w[kInitSteps] = {0.15f, 0.15f, 0.35f, 0.1f, 0.1f, 0.15f};   // view: models, looks, terrain
    return step >= 0 && step < kInitSteps ? w[step] : 0.0f;
}

void GameClient::initStep(gfx::Device& dev, int step) {
    switch (step) {
    case 0: {   // manifest, rules, language
        // Never mint a second generation when hosted by the editor.
        // An external lease must match this exact device and host thread.
        if(gpuDeviceLease_.device()) {
            if(!gpuDeviceLease_.validFor(dev))
                throw std::logic_error("GameClient external GPU device lease expired");
        } else {
            ownedGpuLifetime_=std::make_unique<render::RenderDeviceLifetime>(dev);
            gpuDeviceLease_=ownedGpuLifetime_->lease();
        }
        dev_ = &dev;
        const char* route = std::getenv("AIVERSE_PULSE_ROUTE");
        const bool replayRoute = route && *route;
        if (const char* path = std::getenv("AIVERSE_PULSE_CAPTURE"); path && *path && !platform::hostedView()) {
            const char* gpu = std::getenv("AIVERSE_PULSE_GPU");
            const auto backend = dev.info().backend;
            const bool shared = backend == gfx::Backend::Metal || backend == gfx::Backend::Vulkan;
            // GL elapsed queries are exclusive. Only a deliberately isolated run can opt in.
            const bool gl = backend == gfx::Backend::GL33 || backend == gfx::Backend::GLES3;
            const bool isolated = gl && gpu && std::strcmp(gpu, "isolated") == 0;
            const char* gameplayFrames = nullptr;
#if defined(__EMSCRIPTEN__)
            if (!replayRoute) gameplayFrames = std::getenv("AIVERSE_PULSE_WEB_FRAMES");
#endif
            pulse_ = ClientPulse::start(dev, path, replayRoute ? "0" : std::getenv("AIVERSE_PULSE_THRESHOLD_MS"),
                (shared && gpu && std::strcmp(gpu, "1") == 0) || isolated, isolated, gameplayFrames);
            if (pulse_) pulse_->enableRecovery(std::getenv("AIVERSE_PULSE_RECOVERY"));
        }
        if (replayRoute && !platform::hostedView() &&
            (!pulse_ || !pulse_->route.load(route, std::getenv("AIVERSE_CAM_FLY")))) {
            std::fprintf(stderr, "[pulse] route refused; use a compatible trace, fresh capture and no camera fly-through\n");
            platform::requestQuit();
        }
        telemetry_.prepare();   // consent storage before UI Lua can ask for it
        { // settings (language, online name) are saved here; platforms do not create it
            std::error_code ec;
            std::filesystem::create_directories(platform::userDataDir(), ec);
        }
        std::string text;
        try {
            if (!platform::readContentFile("game.json", text)) {
                // Protected build whose key server could not activate it: say so instead of "missing".
                const platform::ProtectionStatus protection = platform::protectionStatus();
                throw std::runtime_error(!protection.error.empty() ? protection.error : "game.json not found in content");
            }
            manifest_ = Json::parse(text);
            if (pulse_) pulse_->projectIdentity = pulse::identity(text);
            edgeScroll_ = render::CameraEdgeScroll::fromManifest(manifest_);
            cursors_.load(manifest_["cursors"]);
            gameName_ = manifest_.getStr("name", gameName_);
            rulesJson_ = readComposedJson(manifest_.getStr("rules", "rules.json"), [](const std::string& p, std::string& o) { return platform::readContentFile(p, o); });   // + includes / extends
            langs_ = i18n::readGameLanguages(manifest_);
            applyLanguage(!forcedLanguage_.empty() ? forcedLanguage_
                                                   : i18n::chooseLanguage(langs_, i18n::readSavedLanguage(platform::userDataDir())), false);
        } catch (const std::exception& e) {
            error_ = e.what();
        }
        // Project-owned Enhanced Input asset is optional. Bad data retains the legacy default shortcut map.
        std::string actionAsset;
        if (platform::readContentFile("input/actions.json", actionAsset)) {
            try {
                platform::enhanced_config::Asset authored;
                std::string inputError;
                if (!platform::enhanced_config::readAsset(Json::parse(actionAsset), authored, &inputError) ||
                    !platform::enhanced_config::installAsset(inputShortcuts_.system(), authored, &inputError))
                    std::fprintf(stderr, "RTS Input Actions: %s\n", inputError.c_str());
            } catch (const std::exception& ex) {
                std::fprintf(stderr, "RTS Input Actions: %s\n", ex.what());
            }
        }
        if (!platform::hostedView()) platform::setTitle(gameName_);   // hosted: the editor keeps its title
        loadNetSettings();
        break;
    }
    case 1:     // renderer
        view_->setDeferredLoading(std::getenv("AIVERSE_EAGER_LOADING") == nullptr);
        view_->setStreamingTypes(initialAssetRadius_ > 0);
#ifndef __EMSCRIPTEN__
        { // Model URIs may contain ../ for shared textures. Normalize before the checked reader.
            auto reader = platform::makeContentReader(platform::contentRoot(), 512u * 1024u * 1024u);
            view_->setAsyncReader([reader](const std::string& path, std::string& out) {
                return reader(std::filesystem::path(path).lexically_normal().generic_string(), out);
            });
        }
#endif
        overlay_.init(dev, "fonts/ui.ttf", 17.0f);
        r3d_->setGpuDeviceLease(gpuDeviceLease_);
        { // GLSL defines of this host, set before any lit pipeline exists
        std::string glslPrelude;
        // GLES / WebGL: the client never sets a static light grid, so its GLSL stays out of every lit program
        // (LightShaders.h AIVERSE_NO_LIGHT_GRID). Galaxy S7 (Mali-T880): first map frame 66 s with it, 15 s
        // without; Galaxy J5 2017 lost the WebGL context during those builds. AIVERSE_LIGHT_GRID=1 keeps it.
        // Vulkan on a mobile GPU takes the same mobile GLSL path (Renderer3D::mobileGlslBackend): the Vulkan
        // backend applies this prelude too. Galaxy A05s Vulkan ran at a quarter of the GLES rate without it.
        const bool mobileGlsl = render::Renderer3D::mobileGlslBackend(dev);
        if (mobileGlsl && std::getenv("AIVERSE_LIGHT_GRID") == nullptr) {
            glslPrelude += "#define AIVERSE_NO_LIGHT_GRID 1\n";
            r3d_->lights.setStaticLightGridShaders(false);
        }
        // Touch devices on GLES: hardware PCF for the sun shadow (Shaders.h AIVERSE_HW_SHADOW), set before any
        // lit pipeline exists. Adreno 610: the manual bilinear filter cost ~6 ms a frame at 540p.
        if (platform::isTouchDevice() && mobileGlsl) {
            const char* e = std::getenv("AIVERSE_HW_SHADOW");
#if defined(__EMSCRIPTEN__)
            // WebGL: only with AIVERSE_HW_SHADOW=1. Chrome on ANGLE D3D11 draws no sun shadow with it, and
            // Chrome on Mali-G77 gets slower (8.2 against 11.2 fps in skirmish).
            const bool hw = e && *e == '1';
#else
            const bool hw = !(e && *e == '0');
#endif
            if (hw) { glslPrelude += "#define AIVERSE_HW_SHADOW 1\n"; r3d_->setHardwareShadowCompare(true); }
        }
        if (!glslPrelude.empty()) dev.setGlslPrelude(glslPrelude);
        }
        // GLES / WebGL: build each GL program when it is first drawn or warmed. Eager builds linked every
        // pipeline twice at a battle start (base + HDR variant) and waited on each link. AIVERSE_EAGER_SHADERS=1
        // restores eager builds (compile errors at creation).
        if (dev.info().backend == gfx::Backend::GLES3 && std::getenv("AIVERSE_EAGER_SHADERS") == nullptr)
            dev.setDeferredShaderBuild(true);
        if (!r3d_->init(dev)) error_ = "renderer: " + dev.lastError();
        view_->setAppearancePipelineValidator(
            [this](const render::Model& model,
                   const std::vector<render::Material>& materials) {
                return r3d_->warmModelPipelinesChecked(model,&materials);
            });
        r3d_->setShadowQuality(Renderer3D::defaultQualityFor(dev, platform::isTouchDevice()));
        r3d_->setMobileShadowFilter(platform::isTouchDevice());
        r3d_->setMaterialQuality(Renderer3D::defaultMaterialQualityFor(dev, platform::isTouchDevice()));
        r3d_->setBakedQuality(Renderer3D::defaultBakedQualityFor(dev, platform::isTouchDevice()));
        r3d_->lights.setQuality(aiverse::render::LightSystem::defaultQualityFor(dev, platform::isTouchDevice()));
        prisma_->setGpuDeviceLease(gpuDeviceLease_);
        prisma_->init(dev);
        // PRISMA "dlss" effect: NVIDIA NGX provider when this build has the DLSS SDK
        // (AIVERSE_DLSS_SDK_DIR) and runs on Vulkan; otherwise the effect reports why.
        if (render::prismaDlssCompiled() && dev.info().backend == gfx::Backend::Vulkan)
            prisma_->setExternalUpscaler(render::makePrismaDlss());
        prismaBase_ = render::Prisma::defaultQualityFor(dev, platform::isTouchDevice());
        prisma_->setQuality(hostPostQuality_.value_or(prismaBase_));
        prisma_->setImageLoader([](const std::string& path, int& w, int& h, std::vector<uint8_t>& rgba) {
            std::string bytes;
            return platform::readContentFile(path, bytes) && render::decodeImage(bytes, w, h, rgba);
        });
        // Optional texture-only cameras. The existing GameClient always owns
        // its main framebuffer and UI, so screen outputs are forbidden here.
        if(manifest_["lens"].getBool("enabled",false)) {
            std::string bytes,lensError;
            if(platform::readContentFile("cameras.json",bytes) &&
               lensCameras_->loadOffscreenAsset(bytes,&lensError) &&
               lensCameras_->init(dev,*r3d_)) {
                lensCamerasActive_=true;
            } else {
                std::fprintf(stderr,"[lens] disabled: %s\n",
                    lensError.empty()?"camera asset unavailable":lensError.c_str());
            }
        }
        viewCameraLoad();   // ECS screen camera (game.json "lens": {"screen": true})
        break;
    case 2:
        view_->setGpuDeviceLease(gpuDeviceLease_);
        view_->init(dev, rules_);
        view_->setSelectionOutline(manifest_.getBool("selectionOutline", true));
        break;     // models, textures, atlases of every type
    case 3:
        fx_->setGpuDeviceLease(gpuDeviceLease_);
        fx_->init(dev, rules_);
        break;
    case 4: initAudio(); break;
    case 5: initUi(); break;
    default: break;
    }
}

void GameClient::initAudio() {
    audio::AudioConfig ac;
    ac.maxVoices = platform::isTouchDevice() ? 24 : 32;
    if (const char* mode = std::getenv("AIVERSE_AUDIO")) { // off | null (audio thread without hardware, CI)
        ac.openDevice = std::string(mode) != "off";
        ac.nullBackend = std::string(mode) == "null";
    }
    if (const char* wav = std::getenv("AIVERSE_AUDIO_CAPTURE")) ac.capturePath = wav;
    audio_.init(ac);
    std::ifstream settings(platform::userDataDir() + "/audio.cfg");
    if (settings) audio_.loadSettings(std::string(std::istreambuf_iterator<char>(settings), {}));
    volume_ = boundVolume_ = int(std::lround(audio_.masterVolume() * 100));
    musicVolume_ = boundMusicVolume_ = int(std::lround(audio_.volume(audio::Bus::Music) * 100));
    sfxVolume_ = boundSfxVolume_ = int(std::lround(audio_.volume(audio::Bus::Sfx) * 100));
    musicOn_ = boundMusicOn_ = audio_.busEnabled(audio::Bus::Music) ? 1 : 0;
    sfxOn_ = boundSfxOn_ = audio_.busEnabled(audio::Bus::Sfx) ? 1 : 0;
    scriptSound_ = &scriptSoundImpl_;
    viewScripts_.setSound(scriptSound_);
    viewScripts_.setUiCall([this](lua_State* L) { return luaUiCall(L); });
    std::string text;
    if (platform::readContentFile(manifest_.getStr("audio", "audio.json"), text)) { // a game without audio.json is silent
        try {
            Json bank = Json::parse(text);
            if (!bank.has("speech")) bank.set("speech", Json::object());   // VOCE default voice for the screen reader
            world::addPhysisNatureSounds(bank);   // synth fallbacks unless audio.json has its own
            world::addPhysisTornadoSounds(bank);
            std::string err;
            if (!audio_.loadBank(bank, platform::readContentFile, &err) || !sound_.init(audio_, rules_, bank, &err)) error_ = err;
            else {
                scriptSoundImpl_.speech().setReader(platform::readContentFile);   // "baked" voices read <dir>/<key>.wav
                if (!scriptSoundImpl_.speech().load(bank, &err)) error_ = err;   // "speech" voices (VOCE)
#if defined(AIVERSE_NEURAL_VOICES)
                // "neural" voices (Piper / VITS through SYNAPSE): one render thread, started only when a voice uses it.
                if (scriptSoundImpl_.speech().usesNeural() && !scriptSoundImpl_.speech().hasNeural())
                    scriptSoundImpl_.speech().setNeural(audio::makeNeuralSpeechBackend(platform::readContentFile));
#endif
            }
            for (auto& w : sound_.warnings()) std::fprintf(stderr, "audio: %s\n", w.c_str());
            for (auto& w : scriptSoundImpl_.speech().warnings()) std::fprintf(stderr, "audio: %s\n", w.c_str());
            speechWarned_ = scriptSoundImpl_.speech().warnings().size();
        } catch (const std::exception& e) {
            error_ = std::string("audio.json: ") + e.what();
        }
    }
    menuMusic();
    loadHaptics();
    voice_.configure(manifest_);   // game.json "voice" (ClientVoice.h)
    clip_.configure(manifest_);    // game.json "clips" (ClientClip.h)
    cutscene_.configure(manifest_);   // game.json "intro" (ClientCutscene.h)
}

void GameClient::loadHaptics() {
    namespace hp = platform::haptics;
    hp::Config config = hp::defaultConfig();
    std::string err;
    const Json& block = manifest_["haptics"];
    if (block.isObject() && !hp::parseConfig(block, config, &err)) {
        std::fprintf(stderr, "game.json haptics: %s (built-in defaults used)\n", err.c_str());
        config = hp::defaultConfig();
    }
    hp::system().configure(config);
    hapticSimRules_.clear();
    for (size_t i = 0; i < config.rules.size(); ++i) {
        const int kind = game::script::simEventType(config.rules[i].event);
        if (kind >= 0) hapticSimRules_[uint16_t(kind)].push_back(i);
    }
    if (std::ifstream f(platform::userDataDir() + "/haptics.cfg"); f) {
        try {
            hp::Settings s;
            if (hp::parseSettings(Json::parse(std::string(std::istreambuf_iterator<char>(f), {})), s, &err)) hp::system().setSettings(s);
            else std::fprintf(stderr, "haptics.cfg: %s\n", err.c_str());
        } catch (const std::exception& e) {
            std::fprintf(stderr, "haptics.cfg: %s\n", e.what());
        }
    }
    // Device acceptance (AIVERSE_HAPTICS_PROBE=1; Android: setprop debug.aiverse.env0): list the devices the
    // backend sees and play the built-in explosion on all of them once.
    if (const char* probe = std::getenv("AIVERSE_HAPTICS_PROBE"); probe && *probe && std::string(probe) != "0") {
        auto& h = hp::system();
        const auto devices = h.devices();
        std::fprintf(stderr, "haptics: probe backend=%s devices=%zu enabled=%d strength=%.2f\n", hp::detail::backend().name,
                     devices.size(), int(h.settings().enabled), double(h.settings().strength));
        for (const auto& d : devices)
            std::fprintf(stderr, "haptics: device %d %s '%s' dual=%d amplitude=%d\n", d.index, d.kind == hp::DeviceKind::Phone ? "phone" : "gamepad",
                         d.name.c_str(), int(d.dualMotor), int(d.amplitude));
        h.play("explosion", 1, hp::Target::All);
        std::fprintf(stderr, "haptics: probe played explosion: phone patterns=%llu motor calls=%llu\n",
                     (unsigned long long)h.stats().patternCalls, (unsigned long long)h.stats().motorCalls);
    }
}

void GameClient::hapticSimEvent(const SimEvent& ev) {
    const auto it = hapticSimRules_.find(ev.type);
    if (it == hapticSimRules_.end() || !sim_ || spectator_) return;
    auto& haptics = platform::haptics::system();
    const World& w = sim_->world();
    const bool mine = ev.player == human_;
    const Owner* owner = ev.a.valid() && w.alive(ev.a) ? w.tryGetConst<Owner>(ev.a) : nullptr;   // const: no change notification
    const bool target = owner && owner->player == human_;
    for (size_t index : it->second) {
        if (index >= haptics.config().rules.size()) continue;
        const auto& r = haptics.config().rules[index];
        if (r.who == "self" ? !mine : r.who == "target" ? !target : !(mine || target || mod().isVisible(*sim_, human_, ev.pos))) continue;
        const float magnitude = r.magnitude == "value" ? float(ev.value) : r.magnitude == "fixed" ? float(double(ev.value) / 65536.0) : 1.f;
        haptics.triggerRule(index, magnitude);
    }
}

// Screen reader (VOCE S5): lines go to the "narrator" voice (default voice when audio.json defines none) as one
// speaker, so a new focus cuts the previous line. Setting: <userData>/accessibility.cfg, game.json
// "accessibility": {"screenReader": true} as the default, AIVERSE_SCREEN_READER=1 to force it on.
static constexpr uint64_t kScreenReaderSpeaker = 0x5C2EE9EADE2ull;
void GameClient::setupScreenReader() {
    ui::ScreenReader& sr = ui_.screenReader();
    sr.setNarrator([this](const std::string& text, bool interrupt) {
        const auto& set = ui_.screenReader().settings();
        if (set.systemVoice && platform::systemSpeak(text, loc_.language(), interrupt)) return;   // the player's OS voice
        audio::SpeakOrder o;
        o.speaker = kScreenReaderSpeaker;
        o.voice = scriptSoundImpl_.speech().voice("narrator") ? "narrator" : "";
        o.text = text;
        o.interrupt = interrupt;
        o.priority = 10;
        scriptSoundImpl_.speech().speak(std::move(o));
    });
    ui::ScreenReaderSettings rs;
    rs.lang = loc_.language();
    rs.enabled = manifest_["accessibility"].getBool("screenReader", false);
    rs.hover = manifest_["accessibility"].getBool("screenReaderHover", true);
    rs.systemVoice = manifest_["accessibility"].getStr("screenReaderVoice", "system") != "engine";
    std::ifstream f(platform::userDataDir() + "/accessibility.cfg");
    bool saved = false;
    for (std::string k; f >> k;) {
        int v = 0;
        if (!(f >> v)) break;
        if (k == "screenReader") { rs.enabled = v != 0; saved = true; }
        else if (k == "screenReaderHover") rs.hover = v != 0;
        else if (k == "screenReaderSystemVoice") rs.systemVoice = v != 0;
    }
    if (!saved && platform::systemScreenReaderActive()) rs.enabled = true;   // VoiceOver / Narrator runs: start reading
    if (const char* env = std::getenv("AIVERSE_SCREEN_READER")) rs.enabled = std::string(env) != "0";
    sr.setSettings(rs);
    screenReader_ = boundScreenReader_ = rs.enabled ? 1 : 0;
    screenReaderVoice_ = boundScreenReaderVoice_ = rs.systemVoice ? 1 : 0;
    screenReaderHover_ = boundScreenReaderHover_ = rs.hover ? 1 : 0;
}
void GameClient::saveScreenReader() {
    const auto& rs = ui_.screenReader().settings();
    std::ofstream f(platform::userDataDir() + "/accessibility.cfg");
    if (f) f << "screenReader " << (rs.enabled ? 1 : 0) << "\nscreenReaderHover " << (rs.hover ? 1 : 0)
             << "\nscreenReaderSystemVoice " << (rs.systemVoice ? 1 : 0) << "\n";
}
void GameClient::setScreenReader(bool on, bool save) {
    ui::ScreenReader& sr = ui_.screenReader();
    auto rs = sr.settings();
    screenReader_ = boundScreenReader_ = on ? 1 : 0;
    if (model_) model_.DirtyVariable("screenReader");
    if (rs.enabled == on) return;
    if (!on) sr.announce(loc_.language().rfind("ru", 0) == 0 ? "Экранный диктор выключен" : "Screen reader off", true);
    rs.enabled = on;
    sr.setSettings(rs);
    if (save) saveScreenReader();
}

void GameClient::saveAudioSettings() {
    std::ofstream f(platform::userDataDir() + "/audio.cfg");
    if (f) f << audio_.saveSettings();
}

void GameClient::updateAudio(double dt) {
    if (sim_) {
        if (screen_ == Screen::Playing) sound_.update(*sim_, dt);
        if (selection_ != heardSelection_) { // a newly selected own unit answers
            sound_.resetSelectionClicks();
            Entity first = selection_.empty() ? Entity{} : selection_[0];
            auto* own = first.valid() ? sim_->world().tryGet<Owner>(first) : nullptr;
            if (own && own->player == human_ && std::find(heardSelection_.begin(), heardSelection_.end(), first) == heardSelection_.end())
                sound_.onSelect(*sim_, first);
            heardSelection_ = selection_;
        }
        const float3 eye = cam_.eye();
        const float target[3] = {cam_.target.x, cam_.target.y, cam_.target.z}, eyeP[3] = {eye.x, eye.y, eye.z};
        audio_.setListener(GameAudio::cameraListener(target, eyeP));
    }
    if (volume_ != boundVolume_ || musicVolume_ != boundMusicVolume_ || sfxVolume_ != boundSfxVolume_ ||
        musicOn_ != boundMusicOn_ || sfxOn_ != boundSfxOn_) { // changed from the pause menu / settings screen
        audio_.setMasterVolume(float(std::clamp(volume_, 0, 100)) / 100);
        audio_.setVolume(audio::Bus::Music, float(std::clamp(musicVolume_, 0, 100)) / 100);
        audio_.setBusEnabled(audio::Bus::Music, musicOn_ != 0);
        for (audio::Bus b : {audio::Bus::Sfx, audio::Bus::Ui, audio::Bus::Voice, audio::Bus::Ambient}) { // "sfx": every effect bus
            audio_.setVolume(b, float(std::clamp(sfxVolume_, 0, 100)) / 100);
            audio_.setBusEnabled(b, sfxOn_ != 0);
        }
        boundVolume_ = volume_;
        boundMusicVolume_ = musicVolume_;
        boundSfxVolume_ = sfxVolume_;
        boundMusicOn_ = musicOn_;
        boundSfxOn_ = sfxOn_;
        saveAudioSettings();
    }
    audio_.update(dt);
    scriptSoundImpl_.speech().update();   // finished speech lines out, next queued speaker lines in
    for (const auto& warnings = scriptSoundImpl_.speech().warnings(); speechWarned_ < warnings.size(); ++speechWarned_)
        std::fprintf(stderr, "audio: %s\n", warnings[speechWarned_].c_str());   // later ones (neural voice fallbacks)
}

void GameClient::toMenu() {
    playback_.reset();
    pendingPings_.clear();
    pendingOrders_.clear();
    markers_.clear();
    hostPaused_ = false; pendingHostSteps_ = 0;
    hostSpeed_=0;
    hostCheckpoint_.clear();
    mapLoading_ = false; loadingTypes_.clear(); loadingSplash_.shutdown();
    sound_.detach();
    platform::haptics::system().stopAll();
    natureStop();
    fx_->stopMatch();
    audio_.stopAll(0.2f, combatBuses());
    noticeEvents_.reset();
    city_.reset(); sim_.reset();
    hybridAoFrame_={};hybridAoPolicyInvalid_=false;
    setScreen(Screen::Menu);
    menuMusic();
}


// "@font" of the game's other languages: the language picker shows each language's own name.
std::vector<std::string> GameClient::pickerFonts() const {
    auto reader = [](const std::string& path, std::string& out) { return platform::readContentFile(path, out); };
    std::vector<std::string> out;
    for (auto& l : langs_.available)
        if (l != loc_.language())
            for (auto& f : i18n::languageFonts(reader, l)) out.push_back(f);
    return out;
}

// Display copy of the rules and every data text in the chosen language. Safe at any time: a running
// simulation has its own Rules and never sees translated names.
void GameClient::applyLanguage(const std::string& tag, bool save) {
    auto reader = [](const std::string& path, std::string& out) { return platform::readContentFile(path, out); };
    try {
        i18n::loadGameLocalization(loc_, reader, langs_, tag);
    } catch (const std::exception& e) {
        error_ = e.what();
        loc_.clear();
        loc_.setLanguage(langs_.source);
    }
    if (save) i18n::saveLanguage(platform::userDataDir(), loc_.language());
    langNames_.clear();
    for (auto& l : langs_.available) langNames_.push_back(i18n::languageSelfName(reader, l));
    gameName_ = loc_.trOr("game.name", manifest_.getStr("name", "AIVERSE"));
    if (ui_.context()) { auto rs = ui_.screenReader().settings(); rs.lang = loc_.language(); ui_.screenReader().setSettings(rs); }
    if (!platform::hostedView()) platform::setTitle(gameName_);   // hosted: the editor keeps its title
    rules_ = loadRules(rulesJson_);
    localizeRules(rules_, loc_);
    configureLoading();
    maps_.clear();
    for (auto& m : manifest_["maps"].items()) {
        std::string file = m.getStr("file");
        maps_.push_back({file, loc_.trOr("map." + mapStem(file) + ".title", m.getStr("title", file))});
    }
    if (!netMaps_.empty()) describeNetMaps(); // localized titles
    if (ui_.context()) ui::applyUiLanguage(ui_, loc_, pickerFonts());   // fonts, direction, keyboard (initUi does it at start)
    luaEmit("language", Json::string(loc_.language()));
}

Json GameClient::startRuntimeTextureMaterial(size_t type,size_t choice,size_t material,
        const Json& graph,const Json& overrides,const render::texture_graph::ResidentMaterialOptions& options){
#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
    if(livePatchAppearanceActive_)throw std::runtime_error("LivePatch owns the appearance slot");
#endif
    if(!dev_||!gpuDeviceLease_.validFor(*dev_)||!inMatch()||runtimeTextureTask_)
        throw std::runtime_error("runtime texture target unavailable or request active");
    const auto current=view_->graphMaterialTarget(type,choice,material);
    if(!current)throw std::runtime_error("runtime texture material not resident");
    auto result=runtimeTextureGraph_->startResidentMaterial(graph,overrides,runtimeTextureScope_,gpuDeviceLease_,options,current->identity);
    runtimeTextureRequest_=result.getStr("request");
    runtimeTextureTask_=view::RuntimeTextureGraphTask{runtimeTextureRequest_,type,choice,current->identity};
    runtimeTextureState_="queued";runtimeTextureReason_.clear();return runtimeTextureMaterialStatus();
}
std::optional<GameView::GraphMaterialTargetInfo> GameClient::runtimeTextureMaterialTarget(size_t type,size_t choice,size_t material)const{
    if(!dev_||!gpuDeviceLease_.validFor(*dev_)||!inMatch())return {};
    return view_->graphMaterialTarget(type,choice,material);
}
render::texture_graph::NativeGraphImageRead GameClient::readRuntimeTextureMaterialImage(
        size_t type,size_t choice,const view::LiveAppearanceMaterialTarget& target,
        std::string_view output)const{
    if(!dev_||!gpuDeviceLease_.validFor(*dev_)||!inMatch()||mapLoading_||runtimeTextureTask_)return {};
    const auto state=runtimeTextureGraph_->status();
    if(state.getBool("busy")||state.getBool("gpuTextureSetReady"))return {};
    return view_->readGraphMaterialImage(type,choice,target,output);
}
render::texture_graph::GraphImageReclaimResult GameClient::collectRuntimeTextureMaterialImages(size_t type,size_t choice,size_t material,
        const view::LiveAppearanceMaterialTarget& target,const render::texture_graph::GraphImageRoots& external){
    if(!dev_||!gpuDeviceLease_.validFor(*dev_)||!inMatch()||runtimeTextureTask_)
        throw std::runtime_error("runtime texture collection requires an idle live presentation host");
    const auto graphState=runtimeTextureGraph_->status();
    if(graphState.getBool("busy")||graphState.getBool("gpuTextureSetReady"))
        throw std::runtime_error("runtime texture collection requires released graph results");
    const auto result=view_->collectGraphMaterialImages(type,choice,material,target,external,
        [this](const render::Model& model,std::vector<std::span<const render::Material>>& roots){
            return appendRuntimeGraphImageRoots(model,roots);
        });
    if(result.detached)runtimeTextureGraph_->invalidateOutputReuseReceipt();
    return result;
}
bool GameClient::appendRuntimeGraphImageRoots(const render::Model& model,
        std::vector<std::span<const render::Material>>& roots)const{
    return r3d_->appendGraphImageRoots(model,roots)&&
        (!insetR3d_||insetR3d_->appendGraphImageRoots(model,roots))&&
        lensModelSnapshot_->appendGraphImageRoots(model,roots);
}
void GameClient::setAutomaticRuntimeGraphImageCollection(GameView::GraphImageRootProvider provider,
        bool recycleSlots,bool detachCompletedReplay){
    if(!provider){view_->setAutomaticGraphImageCollection({});return;}
    view_->setAutomaticGraphImageCollection(
        [this,provider=std::move(provider),detachCompletedReplay](const render::Model& model,
                std::vector<std::span<const render::Material>>& roots){
            if(!provider(model,roots))return false;
            // Caller explicitly certified that no later CPU consumer will
            // replay the prior frame. No GPU work is destroyed here.
            if(detachCompletedReplay){
                // Both owner-thread renderers must be ready before mutating
                // either. A capture on the inset must not discard main replay.
                if(!r3d_->canDetachCompletedGraphImageReplay()||
                   (insetR3d_&&!insetR3d_->canDetachCompletedGraphImageReplay()))return false;
                if(!r3d_->detachCompletedGraphImageReplay())return false;
                if(insetR3d_&&!insetR3d_->detachCompletedGraphImageReplay())return false;
                lensModelSnapshot_->clear();
            }
            return appendRuntimeGraphImageRoots(model,roots);
        },recycleSlots);
}
Json GameClient::runtimeTextureMaterialStatus()const{
    auto r=runtimeTextureGraph_->status();
    r.set("applicationState",Json::string(runtimeTextureState_));
    r.set("applicationReason",Json::string(runtimeTextureReason_));
    r.set("applicationRequest",Json::string(runtimeTextureRequest_));
    const auto sweep=view_->automaticGraphImageCollectionStats();
    r.set("activeModelReaders",Json::string(std::to_string(view_->modelResources().activeModelReaders())));
    r.set("automaticCollectionEnabled",Json::fromBool(view_->automaticGraphImageCollectionEnabled()));
    r.set("automaticRecyclingEnabled",Json::fromBool(view_->automaticGraphImageRecyclingEnabled()));
    r.set("automaticCollectionInspected",Json::string(std::to_string(sweep.inspected)));
    r.set("automaticCollectionDetached",Json::string(std::to_string(sweep.detached)));
    r.set("automaticCollectionDeferred",Json::string(std::to_string(sweep.deferred)));
    return r;
}
bool GameClient::cancelRuntimeTextureMaterial(const std::string& request){
    if(!dev_||!gpuDeviceLease_.validFor(*dev_)||!runtimeTextureTask_||runtimeTextureTask_->request!=request)return false;
    Json p=Json::object();p.set("request",Json::string(request));
    runtimeTextureGraph_->cancel(p,runtimeTextureScope_);
    runtimeTextureTask_.reset();runtimeTextureState_="cancelled";runtimeTextureReason_="cancelled by native caller";return true;
}
void GameClient::tickRuntimeTextureMaterial(gfx::Device& dev){
    if(runtimeTextureRequest_.empty())return; // unused feature has no per-frame owner work
    // No render encoders or Model read scopes are active at this frame hook.
    // Cancel stale scene tasks before issuing more GPU work.
    bool targetCurrent=inMatch();
    if(runtimeTextureTask_&&targetCurrent){
        const auto& task=*runtimeTextureTask_;
        const auto current=view_->graphMaterialTarget(task.type,task.choice,task.target.material);
        targetCurrent=current&&current->identity.publication==task.target.publication&&current->identity.version==task.target.version;
    }
    if(runtimeTextureTask_&&!targetCurrent&&gpuDeviceLease_.validFor(dev)){
        const auto request=runtimeTextureTask_->request;
        const auto s=runtimeTextureGraph_->status();
        if(s.getStr("request")==request&&(s.getStr("state")=="queued"||s.getStr("state")=="pending"||s.getStr("state")=="ready"))
            cancelRuntimeTextureMaterial(request);
    }
    runtimeTextureGraph_->tick(dev,runtimeTextureScope_);
    if(!runtimeTextureTask_)return;
    const auto s=runtimeTextureGraph_->status();
    using Decision=view::RuntimeTextureGraphDecision;
    const auto decision=view::decideRuntimeTextureGraph(*runtimeTextureTask_,s.getStr("request"),s.getStr("state"),
        s.getBool("busy"),s.getBool("gpuTextureSetReady"),targetCurrent);
    if(decision==Decision::Wait){runtimeTextureState_="pending";return;}
    if(decision==Decision::Cancel){cancelRuntimeTextureMaterial(runtimeTextureTask_->request);return;}
    const auto task=*runtimeTextureTask_;
    runtimeTextureTask_.reset();
    if(decision==Decision::Failed){runtimeTextureState_="failed";runtimeTextureReason_=s.getStr("reason");return;}
    std::string why;
    const bool ok=view_->applyCompletedGraphMaterial(task.type,task.choice,task.target,
        *runtimeTextureGraph_,runtimeTextureScope_,task.request,&why);
    runtimeTextureState_=ok?"applied":"failed";runtimeTextureReason_=std::move(why);
    // A refused target must not leave a completed resident set holding the owner.
    if(!ok){const auto after=runtimeTextureGraph_->status();
        if(after.getStr("request")==task.request&&after.getStr("state")=="ready"&&!after.getBool("published")){
            Json p=Json::object();p.set("request",Json::string(task.request));runtimeTextureGraph_->cancel(p,runtimeTextureScope_);
        }
    }
}

void GameClient::shutdown() {
    telemetry_.flush();
    if(view_->modelMutationBlocked())
        throw std::logic_error("GameClient shutdown: live Model read or graph transaction");
    if (campaignCamera_) {
        platform::setPointerLock(false);
        campaignCamera_.reset();
    }
    cursors_.clear();
    // Preserve the MotionWeave device lease and shutdown contract.
    // The additional camera resources must retire before Renderer3D dies.
    // A failed GPU idle must not abort the rest of the shutdown (audio, net,
    // UI, renderer): log it and leak the LENS targets instead of destroying
    // textures the GPU may still use.
    if(lensCamerasActive_) {
        lensCamerasActive_=false;
        try {
            if(!dev_ || !dev_->waitForResourceIdle())
                std::fprintf(stderr,"[lens] shutdown: GPU did not reach idle; LENS render targets leaked\n");
            else
                lensCameras_->shutdownAfterGpuIdle();
        } catch(const std::exception& e) {
            std::fprintf(stderr,"[lens] shutdown failed (%s); LENS render targets leaked\n",e.what());
        }
    }
    loadingSplash_.shutdown();
    net_.reset(); // detaches from the simulation before it goes away
    stopLan();
    clip_.shutdown();   // a running clip is saved before the mixer stops
    cutscene_.shutdown(&audio_, dev_);
    videoShutdown();
    splats_->shutdown();
    fx_->shutdown();
    sound_.detach();
    audio_.shutdown();
    if (pulse_) {
        if (!pulse_->shutdown(*dev_))
            std::fprintf(stderr, "[pulse] incomplete session or unable to create capture; use a new file\n");
        pulse_.reset();
    }
    horizonFrameTiming_->detach(*dev_);
    if (cavernsVisual_) {
        // Shutdown of a GPU owner requires genuine device-idle proof.
        // If unavailable, keep that owner inert instead of destructing live
        // Model GPU references on a borrowed Editor-hosted Device.
        if (!dev_ || !cavernsVisual_->closeAfterGpuIdle(*dev_)) {
            std::fprintf(stderr,
                "[caverns] GPU cave shutdown idle proof unavailable; owner quarantined\n");
            (void)cavernsVisual_.release();
        } else cavernsVisual_.reset();
    }
    if (worldScene_) { worldScene_->shutdown(*dev_); worldScene_.reset(); }
    if(dev_&&!runtimeTextureRequest_.empty()){
        if(!dev_->waitForResourceIdle())throw std::runtime_error("runtime texture graph shutdown: GPU idle barrier failed");
        runtimeTextureGraph_->shutdownAfterIdle(*dev_);
        runtimeTextureTask_.reset();runtimeTextureState_="idle";runtimeTextureReason_.clear();runtimeTextureRequest_.clear();
    }
    ui_.setDynamicTexture("portrait",{},portraitSize_,portraitSize_);
    selectionPortrait_->shutdown();
    portraitModel_->shutdown(*dev_);
    if(!view_->finishSunVsmCheckedResidentReplay(*r3d_))
        throw std::runtime_error("LENS resident packet CPU detachment pending at shutdown");
    view_->shutdown(*dev_);
    if(hybridAoHost_&&!hybridAoHost_->shutdown(*dev_)){
        // Cannot release in-flight resources on a borrowed editor device.
        std::fprintf(stderr,"[hybrid-ao] GPU idle unavailable; owner quarantined\n");
        (void)hybridAoHost_.release();
    }
    hybridAoHost_.reset();hybridAoController_.reset();hybridAoLastStatus_.clear();
    hybridAoFrame_={};hybridAoPolicyInvalid_=false;
    fogGround_->shutdown(*dev_);
    prisma_->shutdown();
    r3d_->setBakedLighting(nullptr);
    baked_.release();
    r3d_->shutdown();
    spine_.shutdown();
    shutdownUi();
    minimap_->release(*dev_);
    overlay_.shutdown();
    // All owned render resources are gone while gfx::Device still exists.
    // Editor-hosted clients only drop their borrowed lease; the editor owns
    // the epoch and retires it after ALL of its own resource owners shutdown.
    if(ownedGpuLifetime_)ownedGpuLifetime_->retire();
    ownedGpuLifetime_.reset();
    gpuDeviceLease_={};
    dev_=nullptr;
}

auto GameClient::natureTargets() {
    world::PhysisNatureRuntime::Targets t;
#ifndef AIVERSE_CLIENT_NO_FX
    t.particles = &fx_->particles();
#endif
    t.files = [](const std::string& p, std::string& o) { return platform::readContentFile(p, o); };
    t.audio = &audio_;
    t.scene = worldScene_.get();
    t.prisma = prisma_.get();
    return t;
}

void GameClient::natureStart(const Json& map) {
    if (nature_->start(map, natureTargets()))
        std::fprintf(stderr, "[physis] nature presentation on\n");
}

void GameClient::natureUpdate(float dt) {
    if (!sim_ || !nature_->configured()) return;
    world::PhysisNatureRuntime::View v;
    v.focusX = cam_.target.x; v.focusY = cam_.target.y; v.focusZ = cam_.target.z;
    v.dt = dt;
    v.secondsPerTick = 1.0 / double(std::max<uint32_t>(1, sim_->tickRate()));
    v.sourceToken = uint64_t(uintptr_t(sim_.get()));
    const auto stats = nature_->update(sim_->world(), v, natureTargets());
    static const bool dbg = std::getenv("AIVERSE_PHYSIS_DEBUG") != nullptr;
    static int frames = 0;
    if (dbg && stats.active && ++frames % 60 == 0)
        std::fprintf(stderr, "[physis] tick %llu flames %zu smoke %zu voices %zu wind %.1f,%.1f tornadoes %zu debris %zu"
                     " fire %zu (%.2f) spray %zu (%.2f) embers %zu scars %zu\n",
                     static_cast<unsigned long long>(stats.tick), stats.flames, stats.smoke,
                     stats.voices, double(stats.meanWindX), double(stats.meanWindZ),
                     stats.tornadoes, stats.debris, stats.fireFunnels, double(stats.maxFireness),
                     stats.sprays, double(stats.maxSpray), stats.embers, stats.scars);
}

void GameClient::natureStop() { nature_->stop(natureTargets()); }

void GameClient::configureHybridAo(const Json& map) {
    // Map settings override the project default. Invalid optional
    // presentation settings do not prevent loading an otherwise valid map.
    hybridAoFrame_={};hybridAoPolicyInvalid_=false;
    render::hybrid::SceneAoPolicy policy{};
    try {
        const auto& local=map["renderLighting"];
        const auto& project=manifest_["renderLighting"];
        policy=render::sceneAoPolicy(local.has("hybridAo")?local["hybridAo"]:project["hybridAo"]);
    }catch(const std::exception& e){hybridAoPolicyInvalid_=true;std::fprintf(stderr,"[hybrid-ao] %s\n",e.what());}
    if(!hybridAoController_)hybridAoController_=std::make_unique<render::hybrid::SceneAoController>();
    hybridAoController_->configure(policy);
    if(lensCamerasActive_)lensCameras_->host().postFx().configureHybridAo(policy);
    hybridAoLastStatus_.clear();
}

render::PostProcess* GameClient::beginHybridAo(uint32_t width,uint32_t height,bool coverageReady){
    if(!hybridAoController_||!hybridAoController_->requested())return prisma_.get();
    if(!hybridAoHost_)hybridAoHost_=std::make_unique<render::LumaHost>();
    // Count before disabling the producer's early camera culling. Oversized
    // scenes keep their ordinary rendering policy instead of drawing an
    // unbounded full world merely to reject the geometry budget later.
    const auto& policy=hybridAoController_->policy();
    const auto primitiveBudget=policy.maxPrimitives;
    coverageReady=coverageReady&&scene_->objects.size()<=primitiveBudget;
    render::hybrid::HybridAoReceiverRegion region{};
    if(coverageReady&&planet()){
        // Independent, opt-in curved presentation producer. Do not warm
        // expensive leaf buffers on an uncertified or unsupported request.
        coverageReady=policy.certified&&policy.planetaryWorld&&!policy.cutout()&&
            !policy.customSourcesCertified&&!worldScene_&&!cavernsVisual_&&
            prisma_->active()&&!prisma_->wantsSpecularGBuffer()&&
            render::hybrid::hybridAoCompositeBackend(*dev_)&&
            render::hybrid::hybridAoTraceBackend(*dev_,true,false)&&
            render::hybrid::planSceneAo(policy,width,height,true,true,false).ready()&&
            view_->preparePlanetHybridAoCoverage(*scene_,
                primitiveBudget-uint32_t(scene_->objects.size()),policy.triangles);
    }else if(coverageReady&&(worldScene_||cavernsVisual_)){
        const auto remaining=primitiveBudget-uint32_t(scene_->objects.size());
        coverageReady=!cavernsVisual_&&(!worldScene_||worldScene_->completeHybridAoCoverage(remaining));
        if(!coverageReady&&policy.regionalWorld&&!policy.cutout()&&!policy.customSourcesCertified){
            const float halo=std::nextafter(float(render::hybrid::hybridAoRegionMinHalo(
                policy.radius,policy.bias,policy.epsilon,policy.distanceError,policy.boundsPadding)),1024.f);
            const float extent=float(policy.regionHalfExtent);
            if(cavernsVisual_){
                // Center the 3D receiver box on the actual cave streaming
                // lattice, not a guessed surface-plane camera altitude.
                region=cavernsVisual_->hybridAoReceiverRegion(extent,float(policy.regionHalfHeight),halo);
            }else{
                const auto target=r3d_->camera().target;
                const float x=std::floor(target.x),z=std::floor(target.z);
                region.enabled=true;region.bounds={x-extent,z-extent,x+extent,z+extent};region.halo=halo;
            }
            uint32_t worldPrimitives=0;
            coverageReady=region.enabled&&region.valid()&&
                (!worldScene_||worldScene_->completeHybridAoCoverage(remaining,region,{},1,&worldPrimitives))&&
                worldPrimitives<=remaining&&
                (!cavernsVisual_||cavernsVisual_->completeHybridAoCoverage(remaining-worldPrimitives,region));
            if(!coverageReady)region={};
        }
    }
    if(hybridAoController_->begin(*hybridAoHost_,*dev_,*r3d_,*prisma_,width,height,coverageReady,region))
        return hybridAoHost_->pipeline.get();
    return prisma_.get();
}

void GameClient::finishHybridAo(){
    HybridAoFrameDiagnostics report{};
    report.serial=++hybridAoPrimarySerial_;
    report.mapIndex=mapIndex_;report.submissionFence=dev_->gpuSubmissionFence();
    report.invalidPolicy=hybridAoPolicyInvalid_;
    report.status="off";
    if(hybridAoController_){
        auto& controller=*hybridAoController_;
        report.requested=controller.requested();
        report.temporalRequested=report.requested&&controller.policy().temporal;
        report.nativeValidationRequested=report.requested&&controller.policy().nativeValidation;
        report.nativeAssistRequested=report.requested&&controller.policy().nativeAssist&&!controller.policy().nativeValidation;
        report.admitted=controller.admitted();
        if(report.admitted&&hybridAoHost_){
            // Snapshot this exact view before finish cancels the capture
            // provider. Never borrow last-view stats for a refused/off map.
            const auto capture=r3d_->automaticOpaqueAoStats();
            report.primitives=capture.primitives;report.uniqueGeometry=capture.uniqueGeometry;
            report.published=capture.published;report.rejected=capture.rejected;
            report.staticSceneRevision=capture.staticSceneRevision;
            report.reusedStaticRevision=capture.reusedStaticRevision;
            report.reactiveHistoryRevision=capture.reactiveHistoryRevision;
            report.reactiveBoxes=capture.reactiveBoxes;
            report.reactivePoseSources=capture.reactivePoseSources;
            report.nativeOpaquePlanReady=capture.nativeOpaquePlanReady;
            report.nativeOpaqueTriangles=capture.nativeOpaqueTriangles;
            report.nativeOpaqueInstances=capture.nativeOpaqueInstances;
            const auto region=r3d_->automaticOpaqueAoReceiverRegion();
            report.regionalCoverage=region.enabled;
            report.planetaryCoverage=planet()&&capture.published&&!capture.rejected;
            report.receiverRegion=region.bounds;report.receiverYBounded=region.boundedY;
            report.receiverYBounds=region.yBounds;
            if(hybridAoHost_->pipeline){
                const auto& post=*hybridAoHost_->pipeline;
                const auto result=post.hybridNativeAoStats();
                report.encoded=result.encoded;report.consumed=result.consumed;report.fenced=result.fenced;
                report.software=result.consumed&&post.hybridAoBackend()==render::hybrid::HybridTraceBackend::SoftwareCompute;
                const auto temporal=post.hybridNativeAoTemporalStats();
                report.temporalConsumed=report.consumed&&temporal.consumed;
                report.historyAvailable=report.temporalConsumed&&temporal.historyUsed;
                report.legacyDirect=!hybridAoHost_->enabled&&!post.enabled();
                const auto validation=post.hybridAoNativeValidationReport();
                report.nativeValidationSceneReady=validation.sceneReady;report.nativeValidationSubmitted=validation.submitted;
                report.nativeValidationSubmittedView=validation.submittedView;report.nativeValidationSubmittedFence=validation.submittedFence;
                report.nativeValidationSubmittedRays=validation.submittedRays;
                const auto& c=validation.completed;
                report.nativeValidationCompleted=c.valid;report.nativeValidationGeometryValid=c.valid&&c.geometryValid;
                report.nativeValidationCompletedView=c.view;report.nativeValidationCompletedFence=c.fence;
                report.nativeValidationCompletedRevision=c.revision;
                report.nativeValidationAgreedHits=c.agreedHits;report.nativeValidationAgreedMisses=c.agreedMisses;
                report.nativeValidationConflicts=c.conflicts;report.nativeValidationUnknown=c.unknown;
                const auto assist=post.hybridAoNativeAssistReport();
                report.nativeAssistSceneReady=assist.sceneReady;report.nativeAssistEncoded=assist.encoded;
                report.nativeAssistView=assist.view;report.nativeAssistFence=assist.fence;report.nativeAssistRays=assist.rays;
                report.nativeAssistAdaptive=assist.adaptive;report.nativeAssistComparable=assist.comparable;
                report.nativeAssistSelected=assist.selected;report.nativeAssistWarmGeometry=assist.warmGeometry;
                report.nativeAssistPreferred=assist.timing.preferred;
                report.nativeAssistSoftwareTraceMs=assist.timing.softwareMs;report.nativeAssistHardwareTraceMs=assist.timing.assistMs;
                report.nativeAssistSoftwareTimingSamples=assist.timing.softwareSamples;
                report.nativeAssistHardwareTimingSamples=assist.timing.assistSamples;
                report.nativeAssistCountsSubmitted=assist.countsSubmitted;
                const auto& ac=assist.completed;
                report.nativeAssistCountsCompleted=ac.valid;report.nativeAssistCountsView=ac.view;
                report.nativeAssistCountsFence=ac.fence;report.nativeAssistCountsRevision=ac.revision;
                report.nativeAssistCountsRays=ac.rays;report.nativeAssistPrefixAccepted=ac.accepted;
                report.nativeAssistNoPrefixFallback=ac.noPrefixFallback;report.nativeAssistPrefixFallback=ac.prefixFallback;
                report.nativeAssistInvalid=ac.invalid;
            }
            const auto& plan=controller.plan();
            report.width=plan.width;report.height=plan.height;report.divisor=plan.divisor;
            controller.finish(*hybridAoHost_,*r3d_);
        }
        report.status=controller.status();
    }
    hybridAoFrame_=std::move(report);
    if(hybridAoFrame_.requested&&hybridAoFrame_.status!=hybridAoLastStatus_){
        hybridAoLastStatus_=hybridAoFrame_.status;
        std::fprintf(stderr,"[hybrid-ao] %s\n",hybridAoLastStatus_.c_str());
    }
}

void GameClient::configurePrisma(const Json& map) {
    prisma_->configure(manifest_["postfx"], map["postfx"]);
    configureHybridAo(map);
    std::vector<std::string> prismaWarnings;
    *prismaVolumes_ = render::parsePrismaVolumes(manifest_["prismaVolumes"], map["prismaVolumes"], &prismaWarnings);
    for (const auto& issue : prismaWarnings)
        std::fprintf(stderr, "[prisma] %s\n", issue.c_str());
    prisma_->setQuality(hostPostQuality_.value_or(prismaBase_));
    // Local reflection probes of the map (engine ReflectionProbes.h): baked by the renderer after load.
    try {
        r3d_->setReflectionProbes(render::reflection_probe::parse(map["reflectionProbes"]));
    } catch (const std::exception& e) {
        r3d_->setReflectionProbes({});
        std::fprintf(stderr, "[probes] %s\n", e.what());
    }
    if (!r3d_->reflectionProbeStats().error.empty())
        std::fprintf(stderr, "[probes] %s\n", r3d_->reflectionProbeStats().error.c_str());
}

// View scripts: presentation requests -> notices, particle effects, sounds (never into the sim).
void GameClient::runViewScripts(float dt) {
    if (!viewScripts_.active()) return;
    game::ViewTargeting target;
    if(screen_==Screen::Playing&&mode_==Mode::Skill&&abilityIndex_>=0&&size_t(abilityIndex_)<rules_.playerAbilities.size()){
        target.active=true;target.ability=rules_.playerAbilities[size_t(abilityIndex_)].id;
        float3 p{};target.overWorld=groundAt(mouseX_,mouseY_,p)&&(!skillDragging_||skillOverWorld_);
        target.x=p.x;target.z=p.z;
    }
    // a drag from a map-drag HUD element (mapClick games' drag-to-cast): ability "map-drag", the pointer's ground point,
    // overWorld while it is over the map (a release there taps it)
    // (the view's map-drag offset moves the ground point, e.g. above a finger; overWorld stays the pointer's own)
    if(screen_==Screen::Playing&&mapDrag_&&!target.active){
        target.active=true;target.ability="map-drag";target.touch=mapDragTouch_>=0;target.sx=mapDragX_;target.sy=mapDragY_;
        float dx=0,dy=0;viewScripts_.mapDragOffset(dx,dy);
        float3 p{};target.overWorld=groundAt(mapDragX_,mapDragY_,p)&&!mapDragOverUi_;
        if(dx!=0||dy!=0){p={};if(!groundAt(mapDragX_+dx,mapDragY_+dy,p))target.overWorld=false;}
        target.x=p.x;target.z=p.z;
    }
    if(screen_==Screen::Playing&&entityPointer_)if(const auto* source=entityActions_->source()){
        target.active=true;target.ability=source->abilityId;target.caster=source->entity.packed();
        float3 p{};target.overWorld=groundAt(mouseX_,mouseY_,p)&&!ui_.pointerOverUi();target.x=p.x;target.z=p.z;
    }
    std::vector<Entity> visibleSelection;
    for (Entity e : selection_) if (visibleSelectionUnit(e)) visibleSelection.push_back(e);
    viewScripts_.setSelection(visibleSelection);
    viewScripts_.setTargeting(target);
    {   // view.camera(): zoom in the units of game.json "camera" (ortho: visible view-plane height)
        game::ViewCamera vc;
        vc.x = cam_.target.x; vc.z = cam_.target.z;
        vc.zoom = cam_.ortho ? 2.0f * cam_.orthoHalfHeight() : cam_.distance;
        vc.pitch = cam_.pitch * 57.29578f; vc.yaw = cam_.yaw * 57.29578f;
        vc.width = int(platform::framebufferWidth()); vc.height = int(platform::framebufferHeight());
        vc.ortho = cam_.ortho;
        vc.view = cam_; vc.screenW = platform::windowWidth(); vc.screenH = platform::windowHeight();   // view.to_screen
        viewScripts_.setCamera(vc);
    }
    viewScripts_.setScreen(screen_ == Screen::Paused ? "paused" : screen_ == Screen::Over ? "over" : "playing");   // view.screen()
    // Sample after interpolation and local prediction, only while this frame is current.
    viewScripts_.setVisualPositionReader([this](uint64_t key, render::float3& p) {
        const Entity e = Entity::fromPacked(key);
        if (!sim_->world().alive(e)) return false;
        const auto* object = scene_->visibleObject(e);
        if (!object) return false;
        p = planet() ? view_->objectViewPos(*object, 0.f) : object->pos;
        return true;
    });
    viewScripts_.update(*sim_, dt);
    viewScripts_.setVisualPositionReader({});
    if (std::vector<Entity> requested; viewScripts_.takeSelectionRequest(requested)) {
        selection_.clear();
        for (Entity e : requested)
            if (visibleSelectionUnit(e) && std::find(selection_.begin(), selection_.end(), e) == selection_.end())
                selection_.push_back(e);
        cardPage_.clear();
    }
    if (static const char* pf = std::getenv("AIVERSE_VIEW_PROFILE"); pf && *pf) {   // testing: view script cost per frame
        static FILE* out = std::fopen(pf, "w");
        static size_t named = 0;
        if (out) {
            const game::ViewScriptProfile p = viewScripts_.profile();
            for (; named < p.handlers.size(); ++named) std::fprintf(out, "h %zu %s\n", named, p.handlers[named].name.c_str());
            std::fprintf(out, "f %u %lld", unsigned(sim_->tick()), (long long)p.frameLast);
            for (auto& h : p.handlers) std::fprintf(out, " %lld", h.disabled ? -1LL : (long long)h.last);
            std::fputc('\n', out); std::fflush(out);
        }
    }
    canvas_ = viewScripts_.takeDraws();   // view.draw: drawn after the overlays, under the UI
    groundCanvas_ = viewScripts_.takeGroundDraws();   // view.draw_ground: in the 3D scene
    for (const auto& [id, shown] : viewScripts_.takeControlButtons()) directControl_.setShown(id, shown);   // view.control_button
    if (game::ViewCameraRequest cr; viewScripts_.takeCameraRequest(cr)) {   // view.set_camera: presentation only
        if (std::isfinite(cr.x)) cam_.target.x = cr.x;
        if (std::isfinite(cr.z)) cam_.target.z = cr.z;
        if (std::isfinite(cr.pitch)) cam_.pitch = cr.pitch / 57.29578f;
        if (std::isfinite(cr.yaw)) cam_.yaw = cr.yaw / 57.29578f;
        if (std::isfinite(cr.zoom)) {
            const float d = cam_.ortho ? cr.zoom * 0.5f / std::tan(cam_.fovY * 0.5f) : cr.zoom;
            cam_.minDistance = std::min(cam_.minDistance, d); cam_.maxDistance = std::max(cam_.maxDistance, d);
            cam_.distance = d;
        }
    }
    issueViewCommands();
    scriptUiFrame();
    for (auto& r : viewScripts_.takeRequests()) {
        if (r.kind == game::ViewRequest::Notice) notice(r.text, r.duration, r.style);
        else if (r.kind == game::ViewRequest::Effect) fx_->playEffect(r.text, r.x, r.y, r.z);
        else if (r.kind == game::ViewRequest::ShakeCamera)
            cameraShake_.start(r.shake, float(r.shake["x"].toDouble(cam_.target.x)), float(r.shake["z"].toDouble(cam_.target.z)));
        else if (r.kind != game::ViewRequest::Sound) fx_->scriptEffect(r);
        else {
            audio::PlayParams pp;
            pp.positional = r.positioned; pp.x = r.x; pp.z = r.z;
            audio_.play(r.text, pp);
        }
    }
}

bool GameClient::hostCanControl() const {
    return !mapLoading_ && sim_ && !netMatch_ && !city_ &&
        (screen_ == Screen::Playing || screen_ == Screen::Paused);
}
bool GameClient::hostCanDebug() const {
    return (hostCanControl()&&!playback_&&sim_->hasLocalAuthority())||netLiveEditHold();
}
bool GameClient::hostPaused() const {
    return (hostCanControl() && (hostPaused_ || screen_ == Screen::Paused || directControlPaused())) ||
        (markupNetMatch() && net_->pauseReached());   // a network match held at MARKUP's stop tick (Stage 47)
}
bool GameClient::hostCanStep() const {
#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
    if(pausedPresentation_||pausedPresentationFault_||livePatchAppearanceActive_||studioObjectAuthority_.locked())return false;
#endif
    return hostCanControl() && hostPaused_ && screen_ == Screen::Playing && !directControlPaused();
}
bool GameClient::hostCheckpoint(bool restore) {
    if(!hostCanStep())return false;
    if(!restore){
        auto bytes=sim_->serialize();
        if(bytes.empty()||bytes.size()>64u*1024u*1024u)return false;
        hostCheckpoint_=std::move(bytes);return true;
    }
    if(hostCheckpoint_.empty())return false;
    std::string error;
    if(!sim_->deserialize(hostCheckpoint_,&error))return false;
    pendingHostSteps_=0;
    return true;
}
double GameClient::simulationSpeed() const {
    static const double defaultSimSpeed = [] { const char* v = std::getenv("AIVERSE_SIM_SPEED"); return v ? std::clamp(std::atof(v), 0.1, 16.0) : 1.0; }();
    return hostCanControl()&&hostSpeed_>0?hostSpeed_:defaultSimSpeed;
}
bool GameClient::setHostSpeed(double speed) {
#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
    if(studioObjectAuthority_.locked())return false;
#endif
    if(!hostCanControl()||!(speed>=0.25&&speed<=100))return false;
    hostSpeed_=speed;return true;
}
bool GameClient::setHostPaused(bool paused) {
#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
    if(!paused&&(pausedPresentation_||pausedPresentationFault_||livePatchAppearanceActive_||studioObjectAuthority_.locked()))return false;
#endif
    if (!hostCanControl()) return false;
    if (!paused) pendingHostSteps_ = 0;
    hostPaused_ = paused;
    if (!paused && screen_ == Screen::Paused) setScreen(Screen::Playing);
    return true;
}
bool GameClient::requestHostStep() {
    if (!hostCanStep() || pendingHostSteps_ == UINT32_MAX) return false;
    ++pendingHostSteps_;
    return true;
}

namespace {
// AIVERSE_CLIENT_PROFILE=1: average time of the client frame stages, printed every 120 frames
// ("[client-stages] ..."): sim, scene, ui (update), view (GameView::draw), fx, render (scene + PRISMA),
// hud (overlays, RmlUi), other. Used for the Android benchmarks (tools/perf/android-bench.sh).
struct ClientStageProfile {
    static constexpr int kStages = 8;
    const char* names[kStages] = {"sim", "scene", "ui", "view", "fx", "render", "hud", "other"};
    double total[kStages] = {};
    int frames = 0;
    bool on = false, checked = false;   // read on the first frame: Android sets the env from adb after load
    std::chrono::steady_clock::time_point last;
    void start(bool capture) {
        if (!checked) { checked = true; const char* e = std::getenv("AIVERSE_CLIENT_PROFILE"); on = e && *e == '1'; }
        if (on || capture) last = std::chrono::steady_clock::now();
    }
    void lap(int stage, pulse::Frame* sample) {
        if (!on && !sample) return;
        const auto now = std::chrono::steady_clock::now();
        const auto ms = std::chrono::duration<double, std::milli>(now - last).count();
        if (on) total[stage] += ms;
        if (sample) sample->addScope(names[stage], ms);
        last = now;
    }
    void endFrame(pulse::Frame* sample) {
        lap(kStages - 1, sample);
        if (!on) return;
        if (++frames < 120) return;
        char line[512]; int n = std::snprintf(line, sizeof line, "[client-stages] avg/%d", frames);
        double sum = 0;
        for (int i = 0; i < kStages; ++i) { n += std::snprintf(line + n, sizeof line - size_t(n), " %s=%.2f", names[i], total[i] / frames); sum += total[i]; total[i] = 0; }
        std::snprintf(line + n, sizeof line - size_t(n), " total=%.2f ms", sum / frames);
#if defined(__ANDROID__)
        __android_log_print(ANDROID_LOG_INFO, "AIVERSE", "%s", line);
#else
        std::fprintf(stderr, "%s\n", line);
#endif
        frames = 0;
    }
} g_stages;
} // namespace

std::string GameClient::cursorState() {
    if (ui_.pointerOverUi()) {
        const auto name = ui_.pointerCursor();
        return name.empty() ? "normal" : name;
    }
    if (!sim_ || screen_ != Screen::Playing) return "normal";
    if (cursorEdge_.x != 0 || cursorEdge_.y != 0) {
        std::string state = "edge";
        if (cursorEdge_.y != 0) state += cursorEdge_.y > 0 ? "North" : "South";
        if (cursorEdge_.x != 0) state += cursorEdge_.x > 0 ? "East" : "West";
        return state;
    }
    auto& w = sim_->world();
    const Entity hovered = pick(mouseX_, mouseY_);
    const Unit* target = w.alive(hovered) ? w.tryGet<Unit>(hovered) : nullptr;
    if (mode_ == Mode::Place && placeType_ >= 0) {
        return buildPreview(mouseX_, mouseY_).allowed ? "place" : "invalid";
    }
    if (mode_ == Mode::Move || mode_ == Mode::AttackMove || mode_ == Mode::Ability || mode_ == Mode::Skill || entityPointer_) {
        float3 ground;
        if (!groundAt(mouseX_, mouseY_, ground)) return "invalid";
        TargetKind kind = TargetKind::Point;
        if (mode_ == Mode::Skill && abilityIndex_ >= 0 && size_t(abilityIndex_) < rules_.playerAbilities.size())
            kind = mod().playerAbilityFor(*sim_, human_, abilityIndex_).target;
        if (mode_ == Mode::Ability) {
            for (Entity selected : selection_) {
                auto* unit = w.alive(selected) ? w.tryGet<Unit>(selected) : nullptr;
                if (!unit || abilityIndex_ < 0 || unit->type >= rules_.types.size()) continue;
                const auto& abilities = rules_.types[unit->type].abilities;
                if (size_t(abilityIndex_) < abilities.size()) { kind = mod().abilityFor(*sim_, selected, abilityIndex_).target; break; }
            }
        }
        if ((kind == TargetKind::Unit || kind == TargetKind::Structure) && !target) return "invalid";
        if (kind == TargetKind::Structure && (target->type >= rules_.types.size() || !rules_.types[target->type].structure)) return "invalid";
        return mode_ == Mode::AttackMove ? "attack" : mode_ == Mode::Move ? "normal" : "ability";
    }
    if (target) if (const auto* owner = w.tryGet<Owner>(hovered)) {
        if (mod().hostile(*sim_, human_, owner->player)) return "enemy";
        if (sim_->allied(human_, owner->player)) return "ally";
    }
    return "normal";
}
#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
bool GameClient::canRenderPausedPresentation() const {
    // Use only an already published local scene, never a replay/network
    // session, map-load or hosted target transition.
    return !pausedPresentation_&&!pausedPresentationFault_&&hostPaused()&&
        sim_&&!playback_&&!mapJustLoaded_&&!hostColor_.valid()&&pendingHostSteps_==0&&
        scene_->tick==sim_->tick()&&!std::getenv("AIVERSE_CAM_FLY");
}
bool GameClient::renderPausedPresentation(gfx::Device& dev) {
    if(!canRenderPausedPresentation()||!dev.gpuHealthy()) {
        std::fprintf(stderr,"[livepatch] paused refresh refused: presenting=%d fault=%d paused=%d playback=%d mapLoaded=%d "
                     "hostColor=%d steps=%d sceneTick=%d gpu=%d\n",int(pausedPresentation_),int(pausedPresentationFault_),
                     int(hostPaused()),int(bool(playback_)),int(mapJustLoaded_),int(hostColor_.valid()),int(pendingHostSteps_),
                     int(sim_&&scene_->tick==sim_->tick()),int(dev.gpuHealthy()));
        return false;
    }
    auto* const owner=sim_.get();
    const auto tick=owner->tick();
    constexpr std::size_t MaxCheckpointBytes=64u*1024u*1024u;
    // After an object edit the authoritative state must be exactly the expected post-edit (or restored) state.
    if(livePatchObjectExpected_&&livePatchObjectExpected_->first==tick) {
        bool same=false;
        try {same=owner->checksum()==livePatchObjectExpected_->second;} catch(...) {}
        if(!same){pausedPresentationFault_=true;
            std::fputs("[livepatch] object edit state mismatch at paused refresh\n",stderr);return false;}
    }
    std::string before;
    try {before=owner->serialize();}
    catch(...) {return false;}
    if(before.empty()||before.size()>MaxCheckpointBytes)return false;
    pendingHostSteps_=0;
    pausedPresentation_=true;
    struct Reset {bool& flag;~Reset(){flag=false;}} reset{pausedPresentation_};
    try {
        frame(dev,0.);
        // Serialization covers the authoritative command queue and RNG as
        // well as tick/world. A mismatch is a recovery fault, not a result.
        if(sim_.get()==owner&&hostPaused()&&owner->tick()==tick&&
           owner->serialize()==before&&dev.gpuHealthy())
        {
            const bool fxReady=fx_->gpuLiveAppearanceFrameReady(),prismaReady=prisma_->liveTuning().ready();
            if(!fxReady||!prismaReady)
                std::fprintf(stderr,"[livepatch] paused refresh not ready: fx=%d prisma=%d\n",int(fxReady),int(prismaReady));
            return fxReady&&prismaReady; // retryable presentation failure, rollback still allowed
        }
    } catch(...) {
        // A caller may not resume or capture a partially executed preview.
    }
    pausedPresentationFault_=true;
    std::fputs("[livepatch] paused presentation invariant failed; restart or verified recovery required\n",stderr);
    return false;
}
#endif

// Runtime compute selection: a headless device of the render backend's kind (Vulkan / Metal) runs GPU twins next to
// the render device; GL backends get none (no second context), so their algorithms stay on the CPU.
// AIVERSE_COMPUTE=auto|cpu|gpu sets the starting mode of every algorithm (default auto: by device load).
void GameClient::computeFrame(gfx::Device& dev, double cpuFrameMs) {
    if (!sim_) return;
    auto* core = sim_->module().getIf<GameCore>();
    if (!core) return;
    if (!computeRuntime_) {
        const char* env = std::getenv("AIVERSE_COMPUTE");
        const compute::ComputeMode mode = compute::parseComputeMode(env ? env : "auto");
        const gfx::Backend backend = dev.info().backend;
        compute::ComputeRuntime::DeviceFactory factory;
        if (mode != compute::ComputeMode::Cpu) {
#if defined(__APPLE__)
            if (backend == gfx::Backend::Metal) factory = [] { return gfx::createMetalDevice(nullptr); };
#elif defined(AIVERSE_WITH_VULKAN)
            if (backend == gfx::Backend::Vulkan) factory = [] { std::string e; return gfx::createVulkanDevice(gfx::VulkanWindow{}, &e); };
#endif
        }
        (void)backend;
        computeRuntime_ = std::make_unique<compute::ComputeRuntime>(std::move(factory), mode);
    }
    if (core->computeContext().policy != &computeRuntime_->policy()) {
        gfx::Device* device = computeRuntime_->device();
        if (!computeRuntime_->frames())
            std::printf("[compute] runtime CPU/GPU selection: compute device %s\n", device ? device->info().name.c_str() : "none (CPU only)");
        core->setCompute(computeRuntime_->context(), device);
        // Asynchronous twins on the window's own device (rules movement.avoidanceTiming "pipelined"; WebGPU in the web
        // game has no blocking reads, so its twins can only run this way). Opt-in with AIVERSE_ASYNC_COMPUTE=1 until
        // the ORCA kernel is checked on real browser GPUs: on SwiftShader it hangs the GPU process (docs/webgpu.md W6d).
        const char* async = std::getenv("AIVERSE_ASYNC_COMPUTE");
        const bool asyncOn = async && std::string(async) == "1";
        core->setAsyncCompute(asyncOn && dev.supportsResidentCompute() ? &dev : nullptr);   // the policy still picks the path
    }
    core->submitAsyncCompute(dev);   // inside the frame; no-op without a pipelined batch waiting
    computeRuntime_->frame(cpuFrameMs, dev.gpuFrameMs(), telemetry_.thermalThrottled());
}

#if defined(AIVERSE_AR_PROBE)
void clientArProbeFrame(double dt);   // ClientArProbe.cpp
void clientArProbeDraw(gfx::Device& dev, render::Renderer3D& r);
#endif

void GameClient::pulseAfterFrame() noexcept {
    if (!pulse_) return;
    pulse_->afterFrame(std::chrono::steady_clock::now());
#if defined(__EMSCRIPTEN__)
    // Publish once, outside the measured body and before any tab teardown.
    if (pulse_->ready() && dev_) {
        const bool saved = pulse_->shutdown(*dev_);
        pulse_.reset();
        std::fputs(saved ? "[pulse] web capture ready\n" : "[pulse] web capture unavailable\n", stderr);
    }
#endif
}

void GameClient::frame(gfx::Device& dev, double dt) {
    // CPU frame time for the compute policy, closed however this frame returns
    struct ComputeFrameGuard {
        GameClient& c; gfx::Device& d; std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();
        ~ComputeFrameGuard() {
            try { c.computeFrame(d, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count()); } catch (...) {}
            if (c.pulse_) c.pulse_->finish(std::chrono::steady_clock::now());
        }
    } computeFrameGuard{*this, dev};
    auto* pulseFrame = pulse_ ? pulse_->begin(dev, computeFrameGuard.t0, !inMatch() || mapJustLoaded_) : nullptr;
    if (pulse_ && (pulse_->route.complete() || pulse_->route.failed())) {
        // A matched screenshot may still be in the GPU queue. The platform
        // quits after readback. Ordinary replays keep the immediate exit.
        const char* capture = std::getenv("AIVERSE_SCREENSHOT");
        if (pulse_->route.failed() || !capture || !*capture || !std::getenv("AIVERSE_EXIT_AFTER_FRAMES"))
            platform::requestQuit();
    }
    std::optional<pulse::SourceScopes> sources;
    if (pulseFrame) sources.emplace(*pulseFrame, ClientPulse::publicSystems);
    const auto pulseTickBefore = pulseFrame && sim_ ? sim_->tick() : 0u;
    if (online_) online_->update(dt);   // online backend: replies to UI Lua, matchmaking poll (docs/online-backend.md)
    try { telemetry_.frame(dev, dt); } catch (...) {}   // diagnostics never stop a frame
    try { clip_.frame(dev, audio_, dt, inMatch(), clipNotice()); } catch (const std::exception& e) {   // asks for this presented frame
        std::fprintf(stderr, "[clip] %s\n", e.what());
    }
    try {   // full-screen intro / cutscenes: the client's own videos and the match's VideoFullscreen entities
        if (screen_ == Screen::Menu) cutscene_.startIntro();
        // A map without opt-in video pools must remain serializable for MARKUP
        // paused refresh. The cutscene join would otherwise create an empty
        // unregistered pool just by looking for a full-screen overlay.
        World* match = sim_ ? &sim_->world() : nullptr;
        if (match && (!match->countExisting<video::VideoFullscreen>() || !match->countExisting<video::VideoPlayback>()))
            match = nullptr;
        cutscene_.frame(dev, audio_, dt, match, &*video_, [this](const std::string& path, bool skipped) {
            Json e = Json::object();
            e.set("path", Json::string(path));
            e.set("skipped", Json::fromBool(skipped));
            luaEmit("video_ended", e);
        });
    } catch (const std::exception& e) { std::fprintf(stderr, "[video] %s\n", e.what()); }
#if defined(AIVERSE_AR_PROBE)
    try { clientArProbeFrame(dt); } catch (...) {}      // AR device check (CMake AIVERSE_AR_PROBE, ClientArProbe.cpp)
#endif
    // Retry an exceptional previous-view CPU detachment before live reload
    // or a new primary submission. Empty ticket list is a no-op.
    const bool residentReplayReady=view_->finishSunVsmCheckedResidentReplay(*r3d_);
    if(!residentReplayReady)
        std::fprintf(stderr,"[lens vsm] previous resident packet detachment pending; original replay only\n");
#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
    const bool presentationOnly=pausedPresentation_;
    if(studioObjectAuthority_.locked()&&!presentationOnly)return;
#else
    constexpr bool presentationOnly=false;
#endif
#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
    const bool markupContextRequested=markupContextRequested_;
    const auto markupContextEpoch=markupContextEpoch_;
    const auto markupOpaqueEpoch=markupContextRequested?markupContextEpoch:markupOpaqueOnlyEpoch_;
    markupOpaqueOnlyEpoch_=0;
    markupContextRequested_=false;markupContextEpoch_=0;
    if(!presentationOnly)livePatchRelaunchStep();
#endif
    if (!presentationOnly && campaignCamera_ && (screen_ != Screen::Playing || !possessedUnit().valid() || !rules_.possession.firstPerson)) {
        cam_ = *campaignCamera_;
        campaignCamera_.reset();
        platform::setPointerLock(false);
    }
    cursorEdge_ = {};
    g_stages.start(pulseFrame != nullptr);
    lensCameras_->collectRetiredTargets();
    const bool hostFrozen = presentationOnly || (hostCanControl() && hostPaused_);
    const bool singleStep = !presentationOnly && hostFrozen && hostCanStep() && pendingHostSteps_ > 0;
    if (singleStep) --pendingHostSteps_;
    else pendingHostSteps_ = 0;
    if (hostFrozen) dt = 0;
    // Even on menus/loading screens there may be previous per-view motion
    // textures awaiting the GPU completion fence from an old match.
    prisma_->collectGpuRetirements();
    r3d_->collectCompletedObjectMotion(dev.gpuCompletedFence());
    // WorldScene unloads can retain a Model after its last resident cell
    // leaves; only the real Device owner frame hook can enqueue a final GPU
    // retirement token, never a streaming worker or View draw callback.
    if(worldScene_ && worldScene_->pendingGpuRetirements()!=0)
        (void)worldScene_->collectRetired(dev);
    // Previous-frame model uploads can remain GPU-visible after their
    // TypeLooks detach. Drain only before this frame's render submissions;
    // if a backend refuses the idle barrier, retain them for the next frame.
    if(view_->pendingModelRetirements()!=0 ||
       view_->pendingRolledBackImages()!=0)
        view_->collectRetiredModels();
    if(view_->pendingPaintGpuRetirements()!=0)
        view_->collectRetiredPaintGpuResources();
    if(r3d_->pendingProgramRetirements()!=0)
        r3d_->collectRetiredPrograms();
    if(r3d_->pendingTargetRetirements()!=0)
        r3d_->collectRetiredTargets();
    // Sliced Web loading polls inside its own one-link scope below.
    if(r3d_->hasPendingModelPipelineJobs()&&!(mapLoading_&&dev.needsSlicedLoadingShaderWarmup())&&
       !(postLoadWarming_||!postLoadWarmTypes_.empty()))
        r3d_->pollPendingModelPipelineJobs();
    framePostLoadWarm(dev); // budgeted: one program link per frame
    if(inMatch()&&view_->automaticGraphImageCollectionEnabled()&&!runtimeTextureTask_
#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
       &&!livePatchAppearanceActive_
#endif
       ){
        const auto graphState=runtimeTextureGraph_->status();
        if(!graphState.getBool("busy")&&!graphState.getBool("gpuTextureSetReady")&&view_->collectAutomaticGraphImages())
            runtimeTextureGraph_->invalidateOutputReuseReceipt();
    }
    tickRuntimeTextureMaterial(dev);
    const auto frameStarted = std::chrono::steady_clock::now();
    if (mapLoading_) {
        horizonFrameTiming_->discard();
        // This frame does not render camera 3: retire stale motion/exposure
        // history from the previous scene using the GPU submission token.
        prisma_->retireUnregisteredViews({});
        r3d_->retireUnregisteredObjectMotionViews({});
        prisma_->retireUnreferencedSizeCaches();
        frameMapLoading(dev, dt);
        return;
    }
    if (!worldScene_ || !sim_ || planet()) horizonFrameTiming_->discard();
    if (!presentationOnly && mapJustLoaded_) { dt = 0; mapJustLoaded_ = false; }
    if (!presentationOnly && sim_ && screen_ == Screen::Playing)
        ClientPulse::measure(pulseFrame, "stream.background", [&] { updateBackgroundLoading(); });
    // The usual background path already observed the queue. Cover pauses and
    // early returns while a type is still preparing without a second normal scan.
    if (pulseFrame && sim_ && !pulseFrame->streaming) pulseStreaming(view_->pendingModelVariants());
    const double backgroundMs = std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-frameStarted).count();
    double worldMs = 0;
    float alpha = 0;
    if (!presentationOnly) {
    time_ += dt;
    updateGamepad(float(dt));   // pad input as mouse / key events + camera pan (ClientGamepad.cpp)
    platform::haptics::system().update(float(dt));   // haptic voices -> gamepad motors / phone (presentation only)
    inputShortcuts_.setDirectControlEnabled(screen_==Screen::Playing && directControlActive());
    inputShortcuts_.setPlanetEnabled(screen_==Screen::Playing && planet());
    inputShortcuts_.setPossessionEnabled(screen_==Screen::Playing && possessedUnit().valid());
    const bool keyboardAllowed=sim_ && screen_==Screen::Playing &&
                                !howtoOpen_ && !ui_.textInputFocused();
    if(!keyboardAllowed) {
        inputShortcuts_.reset();
        // No key-up is guaranteed when a modal or text field takes focus.
        panning_ = false;
        // Clear overlay key highlights together with InputFlow cancellation.
        std::fill_n(keys_,int(platform::Key::Count),false);
    } else {
        const auto timed=inputShortcuts_.advance(float(dt));
        if(directControlActive())directControlTimedActions(timed);
        else if(!regionSwipe_->enabled && !planet())applyRtsActions(timed);
    }
    bool netAdvanced = false;
    updateNet(dt, netAdvanced);   // online: the network session drives the sim, even behind the pause menu
    voice_.sync(net_.get(), &audio_);   // voice chat follows the online connection (lobby rooms and matches)
    voice_.update(dt);
    if (netAdvanced && sim_) {
        // updateNet advances the session clock even on frames between simulation ticks.
        alpha = float(net_->session()->renderAlpha());
        processEvents();
        if (sim_->result() != 0 && screen_ != Screen::Over) setScreen(Screen::Over);
    }
    if (sim_ && screen_ == Screen::Playing) {
        // keyboard / edge scrolling
        float speed = cam_.distance * 0.9f * float(dt);
        float fx = std::sin(cam_.yaw), fz = std::cos(cam_.yaw);
        float3 fwd{-fx, 0, -fz}, right{fz, 0, -fx};
        const auto* arrow=inputShortcuts_.system().state("CameraPan");
        const auto* idle=inputShortcuts_.system().state("IdleCameraPan");
        const float arrowX=arrow?arrow->value.x:0.0f,arrowY=arrow?arrow->value.y:0.0f;
        const float idleX=idle?idle->value.x:0.0f,idleY=idle?idle->value.y:0.0f;
        float W = platform::windowWidth(), H = platform::windowHeight();
        // edge scrolling only while the cursor is inside the window (macOS reports moves outside it too)
        const bool panAllowed = !ui_.textInputFocused() && !possessedUnit().valid() && !directControlActive();
        const bool edges = panAllowed && !regionSwipe_->enabled && !platform::isTouchDevice() &&
                           std::string(platform::name()) != "web";
        const auto edge = edgePointer_.sample(edgeScroll_, mouseX_, mouseY_, W, H, float(dt), edges);
        cursorEdge_ = edge;
        if (panAllowed) {
            const bool noSel = selection_.empty();
            auto combined = [](float controls, float pointer) {
                const float limit = std::max(1.f, std::abs(pointer));
                return std::clamp(controls + pointer, -limit, limit);
            };
            const float panY = combined(arrowY + (noSel ? idleY : 0.f) - padPanY_, edge.y);
            const float panX = combined(arrowX + (noSel ? idleX : 0.f) + padPanX_, edge.x);
            cam_.target += fwd * (speed * panY);
            cam_.target += right * (speed * panX);
        }
        auto& g = mod().state(*sim_).grid;
        if (planet()) planetCameraKeys(dt);
        else {
        cam_.target.x = std::clamp(cam_.target.x, 0.0f, float(g.w));
        cam_.target.z = std::clamp(cam_.target.z, 0.0f, float(g.h));
        }
        if (aiverse::Vec3 sc{}; !planet() && mod().screenView(*sim_, sc, screenSize_)) {
            // map "screen" / map scroller: the camera follows the centre and frames the screen
            const game::ScreenDef& screenDef = game::routesData(sim_->world()).screen;
            const float smooth = screenDef.enabled ? float(screenDef.smooth.toDouble()) : 10.0f;
            const float k = screenFramed_ ? std::min(1.0f, float(dt) * smooth) : 1.0f;   // the first frame jumps
            cam_.target.x += (float(sc.x.toDouble()) - cam_.target.x) * k;
            cam_.target.z += (float(sc.z.toDouble()) - cam_.target.z) * k;
            const float sw = float(screenSize_.x.toDouble()), sh = float(screenSize_.y.toDouble());
            const float t = std::tan(cam_.fovY * 0.5f), aspect = cam_.projectionAspect(H > 0 ? W / H : 1.0f);
            const float s = std::max(0.2f, std::sin(cam_.pitch));
            const float d = std::max(sh * s / (2 * t), sw / (2 * t * std::max(aspect, 0.1f)));   // whole screen visible
            cam_.minDistance = std::min(cam_.minDistance, d); cam_.maxDistance = std::max(cam_.maxDistance, d);
            cam_.distance += (d - cam_.distance) * k;
            screenFramed_ = true;
        }
    }

    // Results keep drawing the same 3D world after simulation ticks stop.
    // Sample that frame cost too, without advancing gameplay or sampling paused menus.
    if (sim_ && (screen_ == Screen::Playing || screen_ == Screen::Over)) {
        if (quality_.update(dt)) { // too slow for these tiers: step down (keeps the pause menu in sync)
            r3d_->setShadowQuality(ShadowQuality(quality_.shadows()));
            r3d_->lights.setQuality(aiverse::render::LightQuality(quality_.lights()));
            shadowQuality_ = boundShadowQuality_ = quality_.shadows();
            if (quality_.materials() >= 0) {   // material tier (also the terrain shader tier) is part of the ladder
                r3d_->setMaterialQuality(render::MaterialQuality(quality_.materials()));
                matQuality_ = boundMatQuality_ = quality_.materials();
            }
            if (quality_.resolutionSteps() > 0) platform::setRenderScaleFactor(quality_.resolutionScale());
            std::printf("[quality] %s: shadows %d lights %d materials %d resolution %.3f (window %.1f ms, best %.1f ms, previous step %+.0f%%) screen=%s\n",
                        quality_.lastChangeDown() ? "down" : "up", quality_.shadows(), quality_.lights(),
                        quality_.materials(), double(quality_.resolutionScale()), double(quality_.windowMeanMs()), double(quality_.bestFrameMs()),
                        quality_.hasStepGain() ? double(quality_.lastStepGainPct()) : 0.0,
                        screen_ == Screen::Over ? "results" : "playing");
            std::fflush(stdout);
            // post effects follow non-VSM quality steps (back up with them), but keep the cheap look (low)
            if (!hostPostQuality_ && prismaBase_ != render::PrismaQuality::Off)
                prisma_->setQuality(render::PrismaQuality(std::max(1, int(prismaBase_) - quality_.netNonVsmStepsDown())));
        }
    }

    if (sim_ && screen_ == Screen::Playing) {
        if (!playback_ && (!hostFrozen || singleStep)) {
            steerPossessed();
            directControlFrame(singleStep ? 1.0 / sim_->tickRate() : dt);
        }
        if (city_) alpha = cityFrame(dt);   // the city runs on a server: nothing is stepped here
        else if (playback_) {
            if (!playbackPaused_ && sim_->tick() < playback_->endTick) {
                const auto remaining = playback_->endTick - sim_->tick();
                sim_->advance(dt * playbackSpeed_,int(std::min<uint32_t>(remaining,64)));
                playbackKeys_.observe(*sim_);   // seeking (match_files.seek)
                alpha = float(sim_->alpha());
                processEvents();
            }
            if (!playbackPaused_ && sim_->tick() == playback_->endTick) {
                playbackPaused_ = true;
                if (sim_->checksum() != playback_->finalChecksum) {
                    if (pulseFrame) pulseFrame->addEvent("playback_mismatch");
                    error_ = "Replay checksum mismatch";
                }
                setScreen(Screen::Over);
            }
        }
        else if (!netMatch_ && !directControlPaused() && (!hostFrozen || singleStep)) {   // single player: the escape preview pauses the match
            for (auto& b : bots_) b.update(*sim_);
            const double simSpeed = simulationSpeed();
            const bool localDebug=hostCanDebug();
            if (singleStep) sim_->step();
            else if (simSpeed == 1.0) sim_->advance(dt,8,localDebug);
            else sim_->advance(dt * simSpeed, int(8 * simSpeed + .5),localDebug);   // testing: match time faster than real time
            // All systems/commands completed and tick advanced before this pause.
            if(localDebug&&sim_->consumeDiagnosticPause()){hostPaused_=true;pendingHostSteps_=0;}
            alpha = float(sim_->alpha());
            processEvents();
            if (sim_->result() != 0) {
                setScreen(Screen::Over);
                auto* me = sim_->player(human_);
                if (!spectator_) sound_.onMatchEnd(me && me->team == sim_->result());
            }
        }
    }
    }
    g_stages.lap(0, pulseFrame);   // sim (and everything before it)
#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
    if (presentationOnly && sim_ && livePatchObjectSceneDirty_) {
        // Stage 31: re-extract the scene read model once after an object edit; derived view inputs are kept.
        auto layers = scene_->paintLayers; auto entityFx = scene_->entityFx; auto markers = scene_->moveMarkers;
        sceneFromSim(*sim_, *scene_, alpha, spectator_ ? 0 : human_);
        view_->applyEntityLooks(*scene_);   // LivePatch entity looks (presentation only)
        scene_->paintLayers = std::move(layers); scene_->entityFx = std::move(entityFx); scene_->moveMarkers = std::move(markers);
        cleanSelection();
        for (auto& o : scene_->objects) {
            o.selected = std::find(selection_.begin(), selection_.end(), o.entity) != selection_.end();
            o.hovered = o.entity == hover_;
        }
        livePatchObjectSceneDirty_ = false;
    }
#endif
    if (!presentationOnly && sim_) {
        sceneFromSim(*sim_, *scene_, alpha, spectator_ ? 0 : human_);
        view_->applyEntityLooks(*scene_);   // LivePatch entity looks (presentation only)
        scene_->paintLayers = viewScripts_.paintLayers();
        scene_->entityFx = viewScripts_.entityFx();
        if (const auto* unit = sim_->world().tryGetConst<Unit>(hover_); unit && !rules_.types[unit->type].selectable)
            hover_ = ui_.pointerOverUi() ? kNullEntity : pick(mouseX_, mouseY_);
        cleanSelection();
        for (auto& o : scene_->objects) {
            o.selected = std::find(selection_.begin(), selection_.end(), o.entity) != selection_.end();
            o.hovered = o.entity == hover_;
        }
        scene_->moveMarkers.clear();
        for (auto& [p, until] : markers_) if (until > time_) scene_->moveMarkers.push_back(p);
        markers_.erase(std::remove_if(markers_.begin(), markers_.end(), [&](auto& m) { return m.second < time_; }), markers_.end());
        if (screen_ == Screen::Playing) { directControlPresent(dt, alpha); directControlCamera(dt); viewCameraFrame(dt); }
    }

    g_stages.lap(1, pulseFrame);   // scene
    if (!presentationOnly && sim_ && ensureLocalAssets()) {
        // Asset-loading output has no active 3D presentation camera.
        prisma_->retireUnregisteredViews({});
        r3d_->retireUnregisteredObjectMotionViews({});
        prisma_->retireUnreferencedSizeCaches();
        frameMapLoading(dev, dt);
        return;
    }

    if(!presentationOnly) {
        luaTick(dt);   // game.on("update", fn) in UI scripts
        updateAudio(dt);
    }
    overlay_.newFrame(dt);
    if(!presentationOnly) {
    drawGamepadCursor();
    regionSwipe_->configure(manifest_);
    if (sim_ && regionSwipe_->enabled) {
        if(sim_->tick()<regionTick_){regionSwipe_->ratio=loadRegionRatio();regionSwipe_->cancel();regionSwipe_->arrows.clear();}
        regionSwipe_->refresh(*sim_,mod(),human_);
        regionSwipe_->fit(cam_,float(platform::windowWidth()),float(platform::windowHeight()),sim_->tick()<regionTick_);
        regionTick_=sim_->tick();
    }
    updateUi();
    renderSelectionPortrait();
    spine_.render(float(dt));   // Spine views into their textures (outside the main pass)
    }
    g_stages.lap(2, pulseFrame);   // ui update
    gfx::PassDesc pass;
    pass.colorTarget = hostColor_;
    pass.depthTarget = hostDepth_;
    pass.clearColor[0] = 0.55f; pass.clearColor[1] = 0.66f; pass.clearColor[2] = 0.78f;
    if (static const bool flat = [] { const char* e = std::getenv("AIVERSE_GEOMETRY_ONLY"); return e && *e && *e != '0'; }(); flat) {
        pass.clearColor[0] = 0.18f; pass.clearColor[1] = 0.19f; pass.clearColor[2] = 0.21f;   // geometry-only benchmark background
    }
    render::LightSystem::PreparedFrame lensLightingSnapshot;
    std::optional<render::SunVsmWorldBounds> lensSunVsmBounds;
    uint64_t lensSunVsmEpoch=0;
    bool lensSunVsmFixedTerrain=false;
    uint64_t lensSunVsmVisualEpoch=0;
    std::weak_ptr<const render::SunVsmPagePublication> lensSunVsmPublication;
    const render::SunVsmAudience lensSunVsmPrimary{1,3,1,UINT32_MAX,0};
    if (sim_) {
        if (planet()) { // orbit camera -> view-world Camera; space is black
            if(!presentationOnly)cam_ = view_->updatePlanetCamera(scene_->seconds, float(dt), fbH());
            pass.clearColor[0] = pass.clearColor[1] = pass.clearColor[2] = 0.0f;
        }
        // Apply view.set_camera before streaming, culling and drawing so the
        // world and view.to_screen use the same camera in this frame.
        if(!presentationOnly)runViewScripts(screen_ == Screen::Playing ? float(dt) : 0.0f);
        // Publish PHYSIS wind before the world update uploads its current
        // overlays, and before any shadow source receipt is prepared.
        const bool earlyNature=!presentationOnly&&sunVsmSettings_.enabled()&&nature_->configured();
        if(earlyNature)natureUpdate(screen_ == Screen::Playing || screen_ == Screen::Over ? float(dt) : 0.0f);
        if (!presentationOnly && worldScene_ && !planet()) {   // load / unload chunks for where the camera looks (GPU uploads: before the scene pass)
            horizonFrameTiming_->begin(dev,worldScene_.get());
            const Vec3 focus{Real::fromInt(int64_t(cam_.target.x)), Real{}, Real::fromInt(int64_t(cam_.target.z))};
            const auto worldStarted=std::chrono::steady_clock::now();
            worldScene_->update(dev, {&focus, 1}, worldRadius_);
            worldMs=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-worldStarted).count();
            if (pulseFrame) pulseFrame->addScope("stream.world", worldMs);
        }
        prisma_->setViewId(3ULL);
#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
        prisma_->enableLiveTuning(3ULL);
#endif
        prisma_->applyCameraVolumes(*prismaVolumes_, cam_.eye());
        // The running game has priority over auxiliary editor previews.
        // Up to 256 MiB for two camera-owned output HDR histories.
        prisma_->setViewQualityPolicy(3ULL,{224,256});
        const auto viewAssets=view_->ownedPresentationGpuMemoryStats(dev);
        const auto fxAssets=fx_->ownedGpuMemoryStats();
        const auto streamed=worldScene_
            ? worldScene_->ownedGpuMemoryStats(dev) : render::GpuOwnedMemoryStats{};
        prisma_->setExternalPresentationAssetsGpuMemory(
            render::GpuOwnedMemoryCounter::saturatingAdd(
                render::GpuOwnedMemoryCounter::saturatingAdd(
                    viewAssets.knownBytes(),fxAssets.knownBytes()),
                streamed.knownBytes()));
        const auto rendererMemory=r3d_->residentMemoryStats();
        if (pulseFrame && pulse_->memoryDue(std::chrono::steady_clock::now())) {
            ClientPulse::measure(pulseFrame, "pulse.sample", [&] {
                auto& memory = pulseFrame->memory.emplace();
                memory.textureBytes = rendererMemory.liveTextureKnownBytes;
                memory.bufferBytes = rendererMemory.liveBufferKnownBytes;
                memory.unknownTextures = rendererMemory.unknownTextures;
                memory.unknownBuffers = rendererMemory.unknownBuffers;
                try {
                    const auto vitals = platform::memoryVitals();
                    if (vitals.rssMiB > 0) memory.processBytes = ClientPulse::bytesFromMiB(vitals.rssMiB);
                    memory.availableBytes = ClientPulse::bytesFromMiB(vitals.availMiB);
                } catch (...) {} // An unavailable OS reading must not affect gameplay.
            });
        }
        prisma_->setExternalRendererGpuMemory(
            rendererMemory.liveTextureKnownBytes+
            rendererMemory.liveBufferKnownBytes,
            rendererMemory.pendingMotionKnownBytes);
        prisma_->setExternalGeometryPoolGpuMemory(
            render::geometryPoolStats(dev).allocatedBytes);
        // Presentation-only Halton jitter: gameplay aiming, viewport picking,
        // UI and input continue to use the original unjittered cam_.
        const auto [renderW,renderH]=prisma_->renderSizeForOutput(fbW(),fbH());
        // AIVERSE_CAM_FLY="x,z,dist,pitch,yaw>x,z,dist,pitch,yaw@frames":
        // benchmark fly-through. The camera moves linearly from the first
        // pose to the second over the given number of rendered frames (by
        // frame count, so every device sees the same path), then holds.
        if (static const char* fly = std::getenv("AIVERSE_CAM_FLY"); fly && *fly) {
            static float a[5], b[5]; static int frames = 0, frame = 0;
            static const bool ok = std::sscanf(fly, "%f,%f,%f,%f,%f>%f,%f,%f,%f,%f@%d",
                &a[0], &a[1], &a[2], &a[3], &a[4], &b[0], &b[1], &b[2], &b[3], &b[4], &frames) == 11 && frames > 0;
            if (ok && sim_ && !mapLoading_) {
                const float t = std::min(1.0f, float(frame++) / float(frames));
                float v[5];
                for (int k = 0; k < 5; ++k) v[k] = a[k] + (b[k] - a[k]) * t;
                cam_.target = {v[0], 0, v[1]};
                cam_.minDistance = std::min(cam_.minDistance, v[2]);
                cam_.distance = v[2];
                cam_.pitch = v[3] / 57.2958f;
                cam_.yaw = v[4] / 57.2958f;
            }
        }
        auto shakenCam = cameraShake_.sample(cam_, screen_ == Screen::Playing || screen_ == Screen::Over ? dt : 0.);
        if (pulseFrame) {
            char region[32];
            std::snprintf(region, sizeof region, "map.%zu", mapIndex_);
            pulseFrame->region = region;
            if (!netMatch_ && !city_) {
                pulseFrame->projectIdentity = pulse_->projectIdentity;
                pulseFrame->mapIdentity = pulse_->mapIdentity;
            }
            pulse_->route.apply(*pulseFrame, shakenCam, renderW, renderH);
            pulse_->camera(*pulseFrame, shakenCam, renderW, renderH);
            pulseFrame->tick = sim_->tick();
            if (playback_) pulseFrame->addEvent("playback");
            if (hostFrozen || screen_ == Screen::Paused) pulseFrame->addEvent("paused");
            if (!backgroundTypes_.empty()) pulseFrame->addEvent("stream_pending");
            // events() describes only the last stepped tick; do not repeat it at display rate,
            // or inspect unconfirmed network events. Never copy payloads, names or chat text.
            if (!netMatch_ && !city_ && sim_->tick() > pulseTickBefore) {
                if (sim_->tick() - pulseTickBefore > 1) pulseFrame->addEvent("multi_tick");
                const auto& events = sim_->events();
                for (size_t i = 0; i < events.size() && i < 64; ++i) {
                    const char* name = game::script::simEventName(events[i].type);
                    if (name && !pulseFrame->addEvent(name)) break;
                }
            }
        }
        const render::Camera renderCam = prisma_->jitteredCamera(shakenCam,renderW,renderH);
        // SpectraFX GPU simulation is encoded before the scene pass.
        fx_->setPlanetView(planet() ? view_.get() : nullptr);
        const auto graphViewProj=renderCam.proj(float(renderW)/float(std::max(1,int(renderH))),
                                              dev.info().clipDepthZeroToOne)*renderCam.view();
        if(!presentationOnly) {
        fx_->prepareGraphGpuFrame(*sim_,*scene_,renderCam,graphViewProj,int(renderW),int(renderH),
            screen_ == Screen::Playing || screen_ == Screen::Over ? float(dt) : 0.f);
        fx_->prepareGpuFrame(screen_ == Screen::Playing || screen_ == Screen::Over
                                ? float(std::clamp(dt,0.0,0.1)) : 0.0f,shakenCam);
        } else {
            // Publish render-only per-slot texture without stepping simulation.
            fx_->prepareGpuLiveAppearanceFrame();
        }
        if (!presentationOnly && view_->strataDebugInset() && !mapLoading_) {
            if (!insetR3d_ || insetW_ != int(renderW) || insetH_ != int(renderH)) {
                if (insetColor_.valid()) dev.destroyTexture(insetColor_);
                if (insetDepth_.valid()) dev.destroyTexture(insetDepth_);
                insetColor_ = insetDepth_ = {};
                if (!insetR3d_) {
                    insetR3d_ = std::make_unique<render::Renderer3D>();
                    if (insetR3d_->init(dev)) insetR3d_->setShadowQuality(render::ShadowQuality::Off);
                    else insetR3d_.reset();
                }
                gfx::TextureDesc td;
                td.width = int(renderW); td.height = int(renderH);
                td.renderTarget = true;
                td.label = "strata debug inset";
                insetColor_ = dev.createTexture(td);
                td.format = gfx::PixelFormat::Depth;
                td.filter = gfx::Filter::Nearest;
                insetDepth_ = dev.createTexture(td);
                insetW_ = int(renderW); insetH_ = int(renderH);
            }
            if (insetR3d_ && insetColor_.valid() && insetDepth_.valid()) {
                insetR3d_->lighting = r3d_->lighting;
                insetR3d_->lighting.fogDensity = 0;
                insetR3d_->beginScene(renderCam, int(renderW), int(renderH));
                view_->drawGeometryInset(*insetR3d_);
                gfx::PassDesc ip;
                ip.colorTarget = insetColor_;
                ip.depthTarget = insetDepth_;
                ip.clearColor[0] = 0.18f; ip.clearColor[1] = 0.19f; ip.clearColor[2] = 0.21f; ip.clearColor[3] = 1.f;
                insetR3d_->render(ip);
                dev.endPass();
                view_->setStrataInsetTexture(insetColor_.id, dev.info().renderTargetFlipY);
            }
        }
        // Game and Editor Play use the SAME GameClient visual cave owner.
        // GPU preparation occurs outside the renderer pass and never runs
        // from a deterministic Simulation tick or worker thread.
        if(!presentationOnly && cavernsVisual_ && !planet()) {
            const auto eyecm=terraweave::caverns::PointCm{
                int64_t(std::llround(double(cam_.target.x)*100.)),
                cavernsVisual_->suggestedFocusYcm(),
                int64_t(std::llround(double(cam_.target.z)*100.))};
            try {cavernsVisual_->beforeRender(dev,eyecm);}
            catch(const std::exception& e) {
                std::fprintf(stderr,"[caverns] visual streaming: %s\n",e.what());
            }
        }
        // Resolve existing benchmark mode before source preflight. This
        // does not change ordinary game mode or suppress any extra draws.
        // AIVERSE_GEOMETRY_ONLY=1: clean geometry benchmark (STRATA/LOD): only
        // the static geometry scene on a flat grey background; no terrain,
        // water, sky gradient, fog, HUD; sun shadows only with
        // AIVERSE_GEOMETRY_SHADOWS=1.
        static const bool geometryOnly = [] { const char* e = std::getenv("AIVERSE_GEOMETRY_ONLY"); return e && *e && *e != '0'; }();
        static const bool geometryShadows = [] { const char* e = std::getenv("AIVERSE_GEOMETRY_SHADOWS"); return e && *e && *e != '0'; }();
        // Deliberate opt-in extension of the existing benchmark. No
        // ordinary gameplay surface or visibility policy is changed.
        static const bool geometryTerrain=[]{
            const char* e=std::getenv("AIVERSE_GEOMETRY_TERRAIN");return e&&*e&&*e!='0';
        }();
        static const bool geometrySurfaces=[]{
            const char* e=std::getenv("AIVERSE_GEOMETRY_SURFACES");return e&&*e&&*e!='0';
        }();
        static const bool geometryGround=[]{
            const char* e=std::getenv("AIVERSE_GEOMETRY_GROUNDFX");return e&&*e&&*e!='0';
        }();
        static const bool geometryActors=[]{
            const char* e=std::getenv("AIVERSE_GEOMETRY_ACTORS");return e&&*e&&*e!='0';
        }();
        view_->setGeometryActorBenchmark(geometryOnly&&geometryTerrain&&geometryActors);
        view_->setGeometryGroundBenchmark(geometryOnly&&geometryTerrain&&geometryGround);
        view_->setGeometryTerrainBenchmark(geometryOnly&&geometryTerrain);
        view_->setGeometrySurfaceBenchmark(geometryOnly&&geometryTerrain&&geometrySurfaces);
        if (geometryOnly) {
            view_->setGeometryOnly(true);
            quality_.lock(); // fixed tiers: the adaptive governor would change what is measured
            r3d_->setProfiling(true); // triangle counters for the corner panel / [strata] log
            static bool shadowsSet = false;
            if (!shadowsSet && !geometryShadows) { r3d_->setShadowQuality(render::ShadowQuality::Off); shadowsSet = true; }
        }
        if (!presentationOnly && (screen_ == Screen::Playing || screen_ == Screen::Over))
            view_->setAdaptiveStrataTriangleBudget(render::strata::adaptiveTriangleTarget(
                quality_, int(renderW), int(renderH)));
        r3d_->beginScene(renderCam,renderW,renderH);
#if defined(AIVERSE_AR_PROBE)
        try { clientArProbeDraw(dev, *r3d_); } catch (...) {}   // AR device check: camera picture behind the scene
#endif
        auto& gs = mod().state(*sim_);
        bool sunVsmSubmitted=false;
        bool fixedTerrainRequested=false;
        std::optional<render::Renderer3D::ScopedModelRenderPolicyOverride> sunVsmPolicy;
        const auto reportSunVsm=[&](const char* status){
            if(sunVsmSettings_.enabled()&&sunVsmLastStatus_!=status){
                sunVsmLastStatus_=status;
                std::fprintf(stderr,"[lighting] VSM %s: %s\n",
                    render::sunVsmModeName(sunVsmSettings_.mode),status);
            }
        };
        if(sunVsmSettings_.enabled()){
            const char* status=!spectator_?"player audience not certified; conventional":
                planet()?"planetary source not certified":
                cavernsVisual_?"cavern source not certified":
                !view_->sunVsmGeometryPublished()?"GameView authored geometry not published":
                worldScene_&&worldScene_->vegetationOwnershipPublished()?
                    "joint vegetation ownership published; composite game not certified":
                worldScene_&&worldScene_->sunVsmForestLandscapeReady()?
                    "finite forest landscape ready; composite game not certified":
                    "composite game not certified";
#if !defined(__EMSCRIPTEN__)
            // Native ordinary primary frames may include the existing
            // animated model FX owner. Unsupported FX refuse at submission.
            // Other owners still require their own finite certificates.
            const bool encounters=sim_&&game::encounterConfig(sim_->world());
            // Ordinary primary draw, without the geometry-only presentation
            // overrides. Full visibility remains required. Keep benchmark
            // behavior unchanged on the dedicated no-FX build.
            const bool production=!geometryOnly&&!lensCamerasActive_;
#if defined(AIVERSE_CLIENT_NO_FX)
            const bool benchmark=geometryOnly&&geometryShadows;
#else
            const bool benchmark=false;
#endif
            if((production||benchmark)&&spectator_&&!presentationOnly&&
               (!nature_->configured()||earlyNature)&&
               !planet()&&!cavernsVisual_&&(!lensCamerasActive_||geometryTerrain)&&mode_==Mode::Normal&&
               groundCanvas_.empty()&&pendingPings_.empty()&&pendingOrders_.empty()&&
               !encounters&&
               (!hybridAoController_||!hybridAoController_->requested())&&
               r3d_->shadowQuality()==render::ShadowQuality::High&&
               dev.supportsPersistentDepthAtlas()&&
               (dev.info().backend==gfx::Backend::Metal||dev.info().backend==gfx::Backend::Vulkan)
#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
               &&!markupContextRequested
#endif
               ){
                // Explicit native deferred-terrain benchmark only.
                // Keep default production LOD and caster admission unchanged.
                const char* fixedTerrain=std::getenv("AIVERSE_VSM_FIXED_TERRAIN");
                fixedTerrainRequested=benchmark&&geometryTerrain&&lensCamerasActive_&&
                    fixedTerrain&&std::strcmp(fixedTerrain,"1")==0&&r3d_->setSunVsmFixedTerrainBase(true);
                render::SunVsmEnvelopeBuilder proof;
                render::SunVsmWorldBounds envelope;
                const bool finiteForest=worldScene_&&worldScene_->sunVsmForestLandscapeReady();
                const bool jointVegetation=worldScene_&&worldScene_->horizonScene();
                // A Horizon owner always selects the joint proof, even while
                // its ownership/region is pending. Never retry a Forest-only
                // certificate for a world that also submits distant casters.
                const bool worldCertified=!worldScene_||(jointVegetation?
                    worldScene_->appendSunVsmForestHorizonBounds(proof,{},1,*r3d_,dev):
                    (finiteForest?worldScene_->appendSunVsmResidentBounds(proof,{},1,dev,r3d_->sceneWind()):
                        worldScene_->appendSunVsmResidentBounds(proof,{},1)));
                if(worldCertified&&
                   ((geometryTerrain||production)?view_->appendSunVsmTerrainBenchmarkBounds(proof,*scene_,*r3d_,gs.grid,time_,lensCamerasActive_,production):
                    view_->appendSunVsmStaticViewBounds(proof,*scene_,nullptr,*r3d_))&&
                   proof.finish(envelope)){
                    const auto viewRevision=view_->sunVsmGeometryRevision();
                    const auto worldRevision=worldScene_?worldScene_->lumaAuthoredGeometryRevision():0;
                    if(viewRevision!=sunVsmViewRevision_||worldRevision!=sunVsmRigidWorldRevision_){
                        ++sunVsmWorldEpoch_;sunVsmViewRevision_=viewRevision;
                        sunVsmRigidWorldRevision_=worldRevision;
                    }
                    auto policy=r3d_->modelRenderPolicyOverrides();
                    policy.multiDraw=policy.gpuAuthored=policy.lod=false;
                    sunVsmPolicy.emplace(*r3d_,policy);
                    sunVsmSubmitted=sunVsmWorldEpoch_&&
                        r3d_->setSunVsmAudience({1,3,1,UINT32_MAX,0})&&
                        r3d_->setSunVsmSourceBounds(envelope.lo,envelope.hi)&&
                        r3d_->requestSunVsmLighting(sunVsmWorldEpoch_,(finiteForest||jointVegetation)?sunVsmWorldEpoch_:0,
                            sunVsmSettings_.split(),sunVsmSettings_.pageJobs);
                    if(!sunVsmSubmitted){sunVsmPolicy.reset();status="renderer refused; conventional";}
                    else if(lensCamerasActive_){
                        // Only the already-admitted deferred terrain benchmark
                        // reaches here. Demand cannot grant caster admission.
                        render::SunVsmProjectionTracker tracker;
                        if(tracker.update(r3d_->lighting.sunDir,envelope,sunVsmWorldEpoch_,lensSunVsmPrimary))
                            r3d_->setSunVsmSecondaryDemand(lensCameras_->collectSunVsmSecondaryDemand(tracker.projection()));
                        lensSunVsmBounds=envelope;lensSunVsmEpoch=sunVsmWorldEpoch_;
                        lensSunVsmFixedTerrain=fixedTerrainRequested;
                    }
                }else status=production?"ordinary primary source incomplete; conventional":jointVegetation?"joint Forest/Horizon benchmark source incomplete; conventional":
                    (geometryTerrain?"terrain benchmark source incomplete; conventional":
                    "static benchmark source incomplete; conventional");
            }
#endif
            if(!sunVsmSubmitted){
                if(fixedTerrainRequested)r3d_->setSunVsmFixedTerrainBase(false);
                reportSunVsm(status);
            }
        }
        // WorldScene proves either all authored cells or a bounded receiver
        // column and its ray-support halo. Caverns proves a current 3D box.
        // A bounded dry planet may use its own exact six-face source proof.
        auto* mainPost=beginHybridAo(uint32_t(renderW),uint32_t(renderH),true);
        if (worldScene_ && !planet()) worldScene_->draw(*r3d_, world::Cell{0, 0, 0}, 1);
        if (cavernsVisual_ && !planet()) cavernsVisual_->draw(*r3d_);
        {   // input state for the overlays (placement footprint / build grids, held keys, modes, cursor)
            static const char* kModes[] = {"normal", "attack", "patrol", "place", "rally", "ability", "claim"};
            OverlayContext oc;
            oc.sim = sim_.get();
            oc.pings = &pendingPings_;
            oc.orders = &pendingOrders_;
            oc.player = spectator_ ? 0 : human_;
            float3 g;
            if (groundAt(mouseX_, mouseY_, g)) { oc.hasCursor = true; oc.cursor = g; }
            if (mode_ == Mode::Place && placeType_ >= 0) {
                const auto preview = buildPreview(mouseX_, mouseY_);
                if (preview.hit) {
                    const Vec3 c = preview.centre;
                    oc.placeType = placeType_;
                    oc.placeAt = {float(c.x.toDouble()), 0, float(c.z.toDouble())};
                    oc.placeOk = preview.allowed;
                }
            }
            oc.keys = keys_; oc.keyCount = int(platform::Key::Count);
            oc.mode = kModes[int(mode_)];
            oc.paused = screen_ == Screen::Paused;
            oc.over = screen_ == Screen::Over;
            view_->setOverlayContext(oc);
        }
        render::CameraModelSnapshot::CaptureGuard lensCaptureGuard;
        // Automatically clear the borrowed GameView capture pointer if
        // any rendering/animation callback throws before the normal end.
        struct PreparedCaptureReset {
            game::GameView* view=nullptr;
            ~PreparedCaptureReset() {
                if(view)view->setCameraPreparedCapture(nullptr);
            }
        } preparedCaptureReset{lensCamerasActive_?view_.get():nullptr};
        if(lensCamerasActive_) {
            lensCaptureGuard.begin(*lensModelSnapshot_,*r3d_);
            view_->setCameraPreparedCapture(lensModelSnapshot_.get());
        }
        g_stages.lap(7, pulseFrame);
#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
        const bool markupOpaqueRequested=markupOpaqueEpoch&&hostPaused()&&sim_;
        if(markupOpaqueRequested)r3d_->requestMarkupOpaqueCapture(markupOpaqueEpoch,1,fbW(),fbH());
        if(markupContextRequested&&markupContextEpoch&&hostPaused()&&sim_) {
            if(fbW()>0&&fbH()>0)
                r3d_->requestMarkupReactiveCapture({markupContextEpoch,dev.frameSerial(),std::uint32_t(fbW()),std::uint32_t(fbH())});
        }
#endif
        // REEL: decode/upload this frame's pictures and bind entity screens before the view records its draws.
        if(!presentationOnly)videoUpdate(screen_ == Screen::Playing || screen_ == Screen::Over ? float(dt) : 0.0f);
        view_->draw(*r3d_, *scene_, time_, spectator_ ? nullptr : &game::sideOf<game::SideVision>(sim_->world(), human_).cells, gs.grid);
        // 3D fog of war (optional fogOfWar.volume): PRISMA LocalFog layer shaped by the field the view just updated.
        {
            const bool fog3d = !spectator_ && !planet() && view_->fogField().look().volume.enabled;
            if (fog3d && gs.grid.hasCorners()) {   // relief maps: the layer is measured from the ground
                static thread_local std::vector<float> corners;
                corners.resize(gs.grid.corner.size());
                for (size_t i = 0; i < corners.size(); ++i) corners[i] = float(gs.grid.corner[i]) / 16.0f;
                fogGround_->update(dev, corners, gs.grid.w, gs.grid.h);
            } else if (fogGround_->valid()) fogGround_->shutdown(dev);
            view::applyFogVolume(*prisma_, view_->fogField(), fog3d, 0, fogGround_.get());
        }
#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
        if(markupContextRequested)
            captureMarkupContext(renderCam,dev.frameSerial(),float(renderW),float(renderH));
#endif
        if(!presentationOnly){pendingPings_.clear();pendingOrders_.clear();}
        g_stages.lap(3, pulseFrame);   // view
        if(!presentationOnly) {
        for (auto& fe : view_->fieldView().takeEffects()) fx_->playEffect(fe.name, fe.pos.x, fe.pos.y + 0.2f, fe.pos.z);   // grid field particles
        if(!earlyNature)natureUpdate(screen_ == Screen::Playing || screen_ == Screen::Over ? float(dt) : 0.0f);
        fx_->update(*sim_, *scene_, shakenCam, r3d_->viewProj(),renderW,renderH,
                   screen_ == Screen::Playing || screen_ == Screen::Over ? float(dt) : 0.0f);
        }
        fx_->drawModels(*r3d_);
        if (sim_) splats_->update(sim_->world(), scene_->objects, *r3d_, dev_);   // splat scans (docs/splats.md)
        fx_->drawChainBeams(*r3d_, shakenCam);
        fx_->addLights(r3d_->lights);   // particle lights ("light" module)
        if (game::encounterConfig(sim_->world())) {   // telegraph decals + status rings (EncounterDecals.h)
            auto ground = groundCanvas_;
            game::appendEncounterDecals(*sim_, mod(), *view_, spectator_ ? 0 : human_, ground);
            view_->drawGround(*r3d_, ground);
        } else view_->drawGround(*r3d_, groundCanvas_);
        if (mode_ == Mode::Place && placeType_ >= 0) { // ghost of the building to place (its footprint is the "placement" overlay)
            const auto preview = buildPreview(mouseX_, mouseY_);
            if (preview.hit) {
                const Vec3 c = preview.centre;
                const bool can = preview.allowed;
                view_->drawGhost(*r3d_, uint16_t(placeType_), {float(c.x.toDouble()), 0, float(c.z.toDouble())}, can, mod().state(*sim_).grid, time_);
            }
        }
        drawToolPreview();
        lensCaptureGuard.end();
        if(preparedCaptureReset.view) {
            preparedCaptureReset.view->setCameraPreparedCapture(nullptr);
            preparedCaptureReset.view=nullptr;
        }
        const float fogBase = r3d_->lighting.fogDensity;   // a narrow top-down lens: fog as a default lens framing it sees
        if (screen_ == Screen::Playing || screen_ == Screen::Paused || screen_ == Screen::Over)
            if (directControlActive()) r3d_->lighting.fogDensity = fogBase * directControl_.fogScale();
        if(lensCamerasActive_) lensLightingSnapshot=r3d_->lights.capturePrepared();
        g_stages.lap(4, pulseFrame);   // fx, scripts, ground, ghosts
        if (geometryOnly) {
            r3d_->lighting.skyColor = r3d_->lighting.fogColor = {0.18f, 0.19f, 0.21f};
            r3d_->lighting.fogDensity = 0;
        }
        fx_->contributeVolumes(*prisma_);
#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
        const auto markupPostView=prisma_->viewId();
        std::uint64_t markupPriorPostSequence=0;
        if(markupContextRequested)
            if(const auto* report=prisma_->effectReport(markupPostView))markupPriorPostSequence=report->sequence;
#endif
        if(sunVsmSubmitted&&(view_->sunVsmGeometryRevision()!=sunVsmViewRevision_||
           (worldScene_?worldScene_->lumaAuthoredGeometryRevision():0)!=sunVsmRigidWorldRevision_))
            r3d_->rejectSunVsmCasterSource();
        if (pulseFrame) {
            pulseFrame->lod = r3d_->modelLodScale();
            pulseFrame->textures = 1u + unsigned(r3d_->materialQuality());
            pulseFrame->shadows = unsigned(r3d_->shadowQuality());
            pulseFrame->postfx = unsigned(prisma_->quality());
        }
        ClientPulse::measure(pulseFrame, "render.scene", [&] { r3d_->render(pass, mainPost); });
#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
        // Retain the primary result before secondary views can alter renderer state.
        if(markupOpaqueRequested)markupOpaqueCapture_=r3d_->takeMarkupOpaqueCapture();
#endif
        if(sunVsmSubmitted)reportSunVsm(r3d_->sunVsmLightingStats().admitted?
            "binding ready":"pending or fallback");
        if(lensSunVsmBounds){
            const auto* owner=r3d_->sunVsmCasterPages();
            if(!owner||!owner->stats().roster.complete||
               owner->stats().refusal!=render::SunVsmCasterRefusal::None)
                lensSunVsmBounds.reset();
            else if(lensSunVsmFixedTerrain&&!worldScene_&&!cavernsVisual_&&
                r3d_->sunVsmLightingStats().admitted){
                const char* checked=std::getenv("AIVERSE_VSM_CHECKED_LENS");
                const auto epoch=view_->publishedVisualFrame().id;
                if(checked&&std::strcmp(checked,"1")==0&&
                   view_->sunVsmCheckedReplayEligible(*scene_,gs.grid,time_,epoch,sunVsmViewRevision_)&&
                   lensModelSnapshot_->canSubmitFinalizedModels(r3d_->modelRenderPolicyOverrides(),true)){
                    lensSunVsmPublication=r3d_->publishSunVsmForViews(epoch);
                    lensSunVsmVisualEpoch=epoch;
                }
            }
        }
        sunVsmPolicy.reset();
        view_->noteRenderedFrame(r3d_->profile().cameraModelTriangles, r3d_->profile().triangles[0], r3d_->drawCalls());
        ClientPulse::measure(pulseFrame, "render.fx", [&] {
            fx_->render(r3d_->lighting,r3d_.get());
            if(presentationOnly)fx_->renderPreparedGraphPool(r3d_->lighting,r3d_.get());
            // GPU billboards share this scene depth/pass; no separate pass and no
            // duplicate CPU draw of GPU-owned hybrid emitter instances.
            fx_->renderGpu(r3d_->viewProj(),shakenCam);
        });
        // PRISMA: current-frame particle alpha/depth coverage for MotionBlur.
        // Callback runs only when the HDR motion/reactive pass is active;
        // it reuses particle geometry already submitted by fx_->render().
        if (fx_->hasReactiveGeometry())
            r3d_->addMotionReactiveDraw([this](gfx::Device& gpu,
                    gfx::TextureHandle sceneDepth, int width, int height) {
                fx_->renderReactive(gpu,sceneDepth,width,height);
            });
        r3d_->lighting.fogDensity = fogBase;
        ClientPulse::measure(pulseFrame, "render.post", [&] { r3d_->resolvePrisma(); });
#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
        // Consume before any secondary camera can reset its own renderer state.
        if(markupContextRequested)markupReactiveCoverage_=r3d_->takeMarkupReactiveCapture();
        if(markupContextRequested&&markupContextEpoch&&hostPaused()&&sim_&&fbW()>0&&fbH()>0) {
            const markup::FrameKey frame{markupContextEpoch,dev.frameSerial(),std::uint32_t(fbW()),std::uint32_t(fbH())};
            const auto* report=prisma_->effectReport(markupPostView);
            if(report&&markup::postExecutionMatches(frame,markupPostView,markupPriorPostSequence,
                    report->viewId,report->sequence,report->frameSerial,report->outputWidth,report->outputHeight)) {
                markup::PostExecution p;
                p.frame=frame;p.viewId=report->viewId;p.sequence=report->sequence;
                p.sourceWidth=std::uint32_t(report->width);p.sourceHeight=std::uint32_t(report->height);
                p.quality=unsigned(report->quality);p.compositorPasses=unsigned(std::max(0,report->compositorPasses));
                p.sceneReady=report->sceneReady;p.hdr=report->hdr;p.compositeEncoded=report->compositeEncoded;
                p.toneMapping=report->toneMappingEncoded;p.manualExposure=report->manualExposureEncoded;
                p.manualEV=report->manualExposureEV;p.graphFallback=report->shaderGraphFallback;
                p.reactiveAccepted=report->reactiveInputAccepted;p.velocityAccepted=report->objectVelocityInputAccepted;
                const auto count=std::min(report->effects.size(),markup::PostExecution::MaxEffects);
                for(std::size_t i=0;i<count;++i) {
                    const auto& e=report->effects[i];
                    p.add({render::prismaType(e.type).id,e.authored,e.requested,e.pipelinePrepared,e.encoded,e.degraded});
                }
                p.truncated|=report->effects.size()>count;
                if(p.matches(frame))markupPostExecution_=std::move(p);
            }
        }
#endif
        finishHybridAo();
        g_stages.lap(5, pulseFrame);   // render
        prisma_->clearCameraVolumes();
        if (!geometryOnly) {
            view_->drawOverlays(shakenCam, *scene_, platform::windowWidth(), platform::windowHeight());
            view_->drawCanvas(canvas_);
        }
        if (static const bool hud = geometryOnly || std::getenv("AIVERSE_STRATA_DEBUG"); hud)
            view_->drawStrataHud(platform::windowWidth(), platform::windowHeight());
        directControlDraw();
        // races (rules "race" + map "race", docs/races.md): the same HUD as every other client
        if (auto* drv = game::drivingData(sim_->world()); drv && game::drivingRacing(*sim_))
            ui::drawRaceHud(loc_, game::drivingRaceView(*sim_, human_), sim_->tick(), sim_->tickRate());
    } else {
        pass.clearColor[0] = 0.10f; pass.clearColor[1] = 0.12f; pass.clearColor[2] = 0.14f;
        dev.beginPass(pass);
    }
    overlay_.render();
    ui_.setTarget(hostColor_, hostDepth_);   // linear UI blending reopens this pass
    static const bool hideUi = [] { const char* e = std::getenv("AIVERSE_GEOMETRY_ONLY"); return e && *e && *e != '0'; }();
    if (!hideUi || !sim_) {
#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
        if(markupOpaqueEpoch&&hostPaused()&&sim_&&fbW()>0&&fbH()>0)
            markupUiCoverage_=ui_.renderMarkupCoverage({markupOpaqueEpoch,dev.frameSerial(),std::uint32_t(fbW()),std::uint32_t(fbH())});
        else
#endif
            ui_.render();
    }
    if (!presentationOnly && cursors_.enabled() && !platform::isTouchDevice())
        cursors_.show(platform::pointerLocked() ? std::string{} : cursorState(), time_);
    dev.endPass();
    cutscene_.draw(dev);   // a full-screen video covers the game and its UI
    g_stages.lap(6, pulseFrame);   // hud
    g_stages.endFrame(pulseFrame);
    // A separate offscreen path after the already presented scene/UI pass.
    // Never replay GameView::draw: its animation, event and appearance updates
    // are stateful, even with MotionWeave's universal View adapter.
    if(!presentationOnly && lensCamerasActive_ && sim_ && !mapLoading_ && dev.gpuHealthy() &&
       view_->visualFrameReadyFor(mod().state(*sim_).grid,time_)) {
        // Use the actual multi-owner committed epoch, never an unrelated
        // client counter. Failed primary updates cannot be replayed by RT.
        const auto published=view_->publishedVisualFrame();
        const render::CameraVisualFrameId visualId{
            uint64_t(sim_->tick()),published.id,time_};
        // Current primary proof + the exact same published visual epoch.
        // Initial LENS AO admits only complete rigid opaque snapshots;
        // dynamic/terrain/custom/streamed/planet paths retain ordinary LENS.
        const bool secondaryAoCoverage=hybridAoController_&&hybridAoController_->policy().secondaryViews&&
            hybridAoFrame_.consumed&&hybridAoFrame_.published&&hybridAoFrame_.staticSceneRevision&&
            !hybridAoFrame_.rejected&&lensModelSnapshot_->dropped()==0&&
            !worldScene_&&!cavernsVisual_&&!planet();
        fx_->retainVolumeViews(lensCameras_->host().entities());
        std::optional<render::Renderer3D::ScopedModelRenderPolicyOverride> checkedLensPolicy;
        bool checkedLensAttempted=false,checkedLensReplaced=false;
        const auto env=[](const char* key)->std::string_view{
            const char* value=std::getenv(key);return value?std::string_view(value):std::string_view{};
        };
        bool residentReplay=residentReplayReady&&env("AIVERSE_VSM_CHECKED_LENS_STRATA")=="1";
        // Unverified native diagnostic only, never a production switch.
        // The extra experiment flag is required even with all existing
        // checked fixed-terrain benchmark flags set.
        const auto residentBenchmark=render::sunVsmResidentBenchmarkPolicy(
            lensSunVsmFixedTerrain&&env("AIVERSE_VSM_FIXED_TERRAIN")=="1",
            env("AIVERSE_VSM_CHECKED_LENS")=="1",residentReplay,
            env("AIVERSE_VSM_CHECKED_LENS_COARSE_EXPERIMENT")=="1",
            env("AIVERSE_VSM_CHECKED_LENS_COARSE"),env("AIVERSE_VSM_CHECKED_LENS_COARSE_PIXELS"));
        auto* timingPipeline=lensCameras_->host().pipeline();
        const bool timingEnabled=env("AIVERSE_VSM_CHECKED_LENS_TIMING")=="1"&&
            env("AIVERSE_VSM_CHECKED_LENS")=="1";
        if(timingPipeline){
            timingPipeline->setViewTimingEnabled(timingEnabled);
            if(timingEnabled)for(const auto& timing:timingPipeline->takeViewTimings()){
                const auto& ctx=timing.context;const auto& mem=timing.rendererMemory;
                std::fprintf(stderr,"[lens vsm timing] view=%llu frame=%llu fence=%llu mode=%u width=%d height=%d cpu_ms=%.4f gpu_valid=%d gpu_ms=%.4f geometry_revision=%llu world_epoch=%llu visual_epoch=%llu target=%llu mask=%u hdr=%d depth=%d error_px=%.1f matched=%d admitted=%d clean=%d detached=%d camera_tri=%llu shadow_tri=%llu retained_packets=%zu retained_records=%zu page_writes=%zu dynamic_page_writes=%zu memory_observed=%d renderer_texture_known_bytes=%llu renderer_buffer_known_bytes=%llu pending_motion_known_bytes=%llu unknown_textures=%zu unknown_buffers=%zu multi_version_buffers=%zu vp_bits=",
                    static_cast<unsigned long long>(timing.view),static_cast<unsigned long long>(timing.frame),
                    static_cast<unsigned long long>(timing.fence),unsigned(timing.mode),timing.width,timing.height,
                    timing.cpuMs,int(timing.gpuValid),timing.gpuMs,
                    static_cast<unsigned long long>(ctx.geometryRevision),
                    static_cast<unsigned long long>(ctx.worldEpoch),static_cast<unsigned long long>(ctx.visualEpoch),
                    static_cast<unsigned long long>(timing.targetAssetKey),unsigned(timing.visibilityMask),
                    int(timing.hdr),int(timing.depth),double(ctx.requestedErrorPixels),
                    int(ctx.matched),int(ctx.admitted),int(ctx.clean),int(timing.ownerDetached),
                    static_cast<unsigned long long>(ctx.cameraTriangles),static_cast<unsigned long long>(ctx.shadowTriangles),
                    ctx.retainedPackets,ctx.retainedRecords,ctx.pageWrites,ctx.dynamicPageWrites,
                    int(timing.memoryObserved),static_cast<unsigned long long>(mem.liveTextureKnownBytes),static_cast<unsigned long long>(mem.liveBufferKnownBytes),
                    static_cast<unsigned long long>(mem.pendingMotionKnownBytes),
                    mem.unknownTextures,mem.unknownBuffers,mem.multiVersionBuffers);
                for(const auto bits:timing.viewProjectionBits)std::fprintf(stderr,"%08x",unsigned(bits));
                std::fputc('\n',stderr);
            }
        }
        bool residentReplaySubmitted=false;
        double residentSubmitUs=0;
        auto submitLens=[&](const render::CameraModelSnapshot& snapshot,
                const render::EcsCameraView& camera,render::Renderer3D& renderer){
                checkedLensPolicy.reset();
                checkedLensAttempted=checkedLensReplaced=false;
                residentReplaySubmitted=false;residentSubmitUs=0;
                if(lensSunVsmBounds&&lensSunVsmFixedTerrain&&camera.visibilityMask==UINT32_MAX)
                    renderer.setSunVsmFixedTerrainBase(true);
                if(!lensSunVsmPublication.expired()&&lensSunVsmVisualEpoch==visualId.presentationFrame&&
                   !secondaryAoCoverage&&!camera.camera.obliqueClip&&camera.visibilityMask==UINT32_MAX&&
                   !worldScene_&&!cavernsVisual_&&spectator_&&
                   view_->sunVsmCheckedReplayEligible(*scene_,mod().state(*sim_).grid,time_,
                       visualId.presentationFrame,sunVsmViewRevision_)){
                    auto policy=renderer.modelRenderPolicyOverrides();
                    policy.lod=policy.multiDraw=policy.gpuAuthored=false;
                    if(residentReplay)policy.instancing=false;
                    if(snapshot.canSubmitFinalizedModels(policy,true)){
                        checkedLensPolicy.emplace(renderer,policy);
                        auto audience=lensSunVsmPrimary;audience.view=camera.entity.packed();
                        audience.layers=camera.visibilityMask;
                        checkedLensAttempted=renderer.requestCheckedBorrowedSunVsmLighting(lensSunVsmPublication,
                               audience,visualId.presentationFrame,lensSunVsmEpoch);
                        if(!checkedLensAttempted)checkedLensPolicy.reset();
                    }
                }
                if(worldScene_ && !planet())
                    worldScene_->draw(renderer,world::Cell{0,0,0},1);
                if(cavernsVisual_ && !planet())cavernsVisual_->draw(renderer);
                // Separate per-camera terrain culling and view projection,
                // but reuse the primary frame's already uploaded GPU state.
                if(!planet()) {
                    auto& gs=mod().state(*sim_);
                    view_->drawPreparedTerrainFog(renderer,gs.grid,
                        spectator_?nullptr:&game::sideOf<game::SideVision>(sim_->world(), human_).cells,time_,published.id);
                    view_->drawPreparedSprites(renderer,published.id);
                }
                // Renderer3D::beginScene reset the per-camera light list.
                // Reuse primary-frame particle lights without collecting FX again.
                renderer.lights.replayPrepared(lensLightingSnapshot);
                // Re-submit final pose/material/attachment packets directly.
                // GameView::draw and MotionWeave::update are NOT repeated.
                if(renderer.sunVsmCheckedBorrowing()){
                    // Fixed terrain and static scene originals are independently
                    // enumerated; selected primary STRATA aliases never replay
                    // in the checked lane. Remaining model packets replay once.
                    const auto replaceGeometry=[&](){
                        if(!snapshot.canSubmitFinalizedModels(renderer.modelRenderPolicyOverrides(),true))return false;
                        if(!residentReplay)return view_->submitSunVsmCheckedGeometryReplay(renderer,*scene_,
                            mod().state(*sim_).grid,time_,visualId.presentationFrame,sunVsmViewRevision_);
                        const auto start=std::chrono::steady_clock::now();
                        residentReplaySubmitted=view_->submitSunVsmCheckedResidentReplay(renderer,*scene_,
                            mod().state(*sim_).grid,time_,visualId.presentationFrame,sunVsmViewRevision_,
                            camera.entity.packed(),residentBenchmark.selection,residentBenchmark.errorPixels);
                        residentSubmitUs=std::chrono::duration<double,std::micro>(
                            std::chrono::steady_clock::now()-start).count();
                        return residentReplaySubmitted;
                    };
                    if(replaceGeometry()){
                        checkedLensReplaced=true;
                        snapshot.submitGeometry(renderer);
                        // The policy was checked before any scene packets were
                        // replaced. Do not retry the whole snapshot afterwards.
                        snapshot.forEachFinalizedModel(true,[&](const render::ModelDraw& d){
                            renderer.drawModel(d);
                        });
                    }else{
                        renderer.rejectSunVsmCasterSource();
                        // No owner packets have been replaced. Restore the
                        // ordinary per-camera model policy before fallback.
                        checkedLensPolicy.reset();
                        snapshot.submit(renderer,camera.entity.packed());
                    }
                }else snapshot.submit(renderer,camera.entity.packed());
            };
        auto afterLens=[&](const render::EcsCameraView& camera,
                     render::Renderer3D& renderer,int width,int height) {
                if(checkedLensAttempted&&std::getenv("AIVERSE_LENS_LOG")){
                    const auto& st=renderer.sunVsmLightingStats();
                    std::fprintf(stderr,"[lens vsm] view=%llu replaced=%d matched=%d admitted=%d result=%u records=%zu excluded=%zu compare_us=%.2f cpu_record_bytes=%zu model_triangles=%llu cached_models=%u resident_strata_draws=%llu\n",
                        static_cast<unsigned long long>(camera.entity.packed()),int(checkedLensReplaced),
                        int(st.borrowCohortMatched),int(st.admitted),unsigned(st.borrowCohortResult),
                        st.borrowCohortRecords,st.borrowCohortExclusions,st.borrowCohortCompareUs,
                        st.borrowCohortCpuBytes,
                        static_cast<unsigned long long>(renderer.profile().cameraModelTriangles),
                        unsigned(renderer.profile().cachedModels),
                        static_cast<unsigned long long>(st.residentStrataModelDraws));
                    if(residentReplaySubmitted){
                        const auto& sceneGeometry=view_->geometryScene();
                        const auto selection=sceneGeometry.sunVsmResidentReplayStats();
                        const auto& raster=renderer.modelStats().sunVsmResidentRaster;
                        using Pass=render::SunVsmResidentRasterPass;
                        const auto* owner=renderer.sunVsmCasterPages();
                        // Page-write counts are reported only with an owner.
                        // CPU submit timing excludes the render/post passes;
                        // receipt triangles are not encoded GPU triangles.
                        std::fprintf(stderr,
                            "[lens vsm resident] view=%llu mode=%s config_refused=%d error_px=%.1f submit_us=%.2f coarse_packets=%zu exact_packets=%zu original_fallbacks=%zu coarse_refusals=%zu pool_full=%zu retained_packets=%zu retained_records=%zu receipt_original_tri=%llu receipt_selected_tri=%llu camera_coarse_tri=%llu shadow_original_tri=%llu coarse_virtual_draws=%llu coarse_conventional_draws=%llu checked_draw_failures=%llu unexpected_passes=%llu atlas_owner=%d page_writes=%zu dynamic_page_writes=%zu\n",
                            static_cast<unsigned long long>(camera.entity.packed()),
                            render::sunVsmResidentSelectionName(residentBenchmark.selection),int(residentBenchmark.refused),
                            double(residentBenchmark.errorPixels),residentSubmitUs,
                            selection.coarsePackets,selection.exactPackets,selection.originalFallbacks,
                            selection.coarseRefusals,selection.poolExhaustedInstances,
                            sceneGeometry.pendingCheckedSunVsmResidentPackets(),sceneGeometry.pendingCheckedSunVsmResidentRecords(),
                            static_cast<unsigned long long>(selection.coarseOriginalTriangles),
                            static_cast<unsigned long long>(selection.coarseSelectedTriangles),
                            static_cast<unsigned long long>(raster.receiverTriangles[size_t(Pass::Camera)]),
                            static_cast<unsigned long long>(raster.originalTriangles[size_t(Pass::SunNear)]),
                            static_cast<unsigned long long>(st.coarseResidentVirtualDraws),
                            static_cast<unsigned long long>(st.coarseResidentConventionalDraws),
                            static_cast<unsigned long long>(raster.checkedDrawFailures),
                            static_cast<unsigned long long>(raster.unexpectedPasses),
                            int(owner!=nullptr),owner?size_t(owner->stats().depth.pagesRendered):size_t(0),
                            owner?size_t(owner->stats().dynamicDepth.pagesRendered):size_t(0));
                    }
                }
                if(timingEnabled&&timingPipeline){
                    const auto& st=renderer.sunVsmLightingStats();
                    // 0 ordinary/unmatched, 1 checked original, 2 exact,
                    // 3 coarse conventional, 4 coarse directional, 5 mixed.
                    uint32_t mode=0;
                    if(checkedLensReplaced&&st.admitted&&st.borrowCohortMatched){
                        mode=1;
                        if(residentReplaySubmitted){
                            const auto choice=view_->geometryScene().sunVsmResidentReplayStats();
                            const auto kinds=unsigned(choice.coarsePackets>0)+unsigned(choice.exactPackets>0)+unsigned(choice.originalFallbacks>0);
                            if(kinds>1||(st.coarseResidentVirtualDraws&&st.coarseResidentConventionalDraws))mode=5;
                            else if(st.coarseResidentVirtualDraws)mode=4;
                            else if(st.coarseResidentConventionalDraws)mode=3;
                            else if(st.residentStrataModelDraws)mode=2;
                        }
                    }
                    render::CameraRenderPipeline::ViewTimingContext context;
                    context.geometryRevision=sunVsmViewRevision_;context.worldEpoch=lensSunVsmEpoch;
                    context.visualEpoch=visualId.presentationFrame;
                    context.mode=mode;context.requestedErrorPixels=residentBenchmark.errorPixels;
                    context.matched=st.borrowCohortMatched;context.admitted=st.admitted;
                    context.cameraTriangles=renderer.profile().cameraModelTriangles;
                    context.shadowTriangles=renderer.profile().triangles[0];
                    const auto& sceneGeometry=view_->geometryScene();
                    context.retainedPackets=sceneGeometry.pendingCheckedSunVsmResidentPackets();
                    context.retainedRecords=sceneGeometry.pendingCheckedSunVsmResidentRecords();
                    const auto* owner=renderer.sunVsmCasterPages();
                    if(owner){
                        context.pageWrites=owner->stats().depth.pagesRendered;
                        context.dynamicPageWrites=owner->stats().dynamicDepth.pagesRendered;
                    }
                    const auto& raster=renderer.modelStats().sunVsmResidentRaster;
                    context.clean=mode>=1&&mode<=4&&context.matched&&context.admitted&&owner&&
                        !context.pageWrites&&!context.dynamicPageWrites&&!st.pipelineFallbacks&&
                        !raster.checkedDrawFailures&&!raster.unexpectedPasses;
                    timingPipeline->setCurrentViewTimingContext(context);
                }
                checkedLensPolicy.reset();
                // The already updated particle population is reprojected
                // into each camera's still-open draw pass. No FX tick/event.
                fx_->renderPrepared(camera.camera,renderer.viewProj(),
                                   width,height,renderer.lighting,&renderer);
                // The prepared source snapshot belongs to the primary visibility
                // audience. Only unrestricted LENS views may reuse it.
                if(camera.visibilityMask==UINT32_MAX)
                    if(auto* post=lensCameras_->host().postFx().prismaForView(camera.entity))
                        fx_->contributeVolumes(*post,camera.entity.packed());
            };
        // Only after post resolution, managed AO completion and endPass:
        // the owner may detach the finished view without revoking the atlas.
        const render::CameraCompletedView completedLens=[&](const render::EcsCameraView& camera,
                render::Renderer3D& renderer){
            if(!view_->finishSunVsmCheckedResidentReplay(renderer)){
                if(timingEnabled&&timingPipeline)timingPipeline->invalidateCurrentViewTiming();
                residentReplay=false;
                std::fprintf(stderr,"[lens vsm] view=%llu resident packet detachment refused; retaining ownership\n",
                    static_cast<unsigned long long>(camera.entity.packed()));
            }
        };
        // Independent feedback remains active even when the narrow checked
        // replay is refused. Ordinary production cameras are unchanged.
        const auto result=lensSunVsmBounds?
            lensCameras_->renderPreparedWithSunVsmFeedback(*lensModelSnapshot_,visualId,float(dt),
                lensSunVsmPrimary,*lensSunVsmBounds,lensSunVsmEpoch,submitLens,{},afterLens,secondaryAoCoverage,completedLens):
            lensCameras_->renderPrepared(*lensModelSnapshot_,visualId,float(dt),
                submitLens,{},afterLens,secondaryAoCoverage,completedLens);
        if(std::getenv("AIVERSE_LENS_LOG") && !result.diagnostics.empty())
            std::fprintf(stderr,"[lens] submitted=%zu skipped=%zu diagnostics=%zu\n",
                result.submitted,result.skipped,result.diagnostics.size());
    }else if(lensCamerasActive_)lensCameras_->invalidateSunVsmFeedback();
    if (!sim_) {
        // Menu-only output: no active camera view; avoid keeping the
        // previous match's private histories and size caches indefinitely.
        prisma_->retireUnregisteredViews({});
        r3d_->retireUnregisteredObjectMotionViews({});
        prisma_->retireUnreferencedSizeCaches();
    }
    // CPU includes full client callback work (not clamped simulation dt);
    // GPU completion is matched later through the tagged gfx query.
    if(!presentationOnly)horizonFrameTiming_->finish(worldScene_.get(),frameStarted);
    if (std::getenv("AIVERSE_STREAM_TRACE") && sim_ && !mapLoading_) {
        static auto previous = frameStarted;
        const double interval = std::chrono::duration<double,std::milli>(frameStarted-previous).count(); previous=frameStarted;
        const double cpu = std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-frameStarted).count();
        size_t missing=0;
        for(const auto& o:scene_->objects) if(!o.isProjectile && !view_->typeLoaded(o.type) && assetDistance(o)<assetRadius()-12.0f) ++missing;
        std::fprintf(stderr,"[stream-frame] tick=%u interval=%.3f cpu=%.3f x=%.3f z=%.3f pending=%zu missing=%zu stalls=%zu background=%.3f world=%.3f\n",unsigned(sim_->tick()),interval,cpu,cam_.target.x,cam_.target.z,backgroundTypes_.size(),missing,loadingStalls_,backgroundMs,worldMs);
    }
    if (!startupReported_ && !mapLoading_) {
        startupReported_ = true;
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - startupStarted_).count();
        std::printf("[loading] first %s frame in %.1f ms\n", sim_ ? "map" : "menu", ms);
        if (std::getenv("AIVERSE_BENCH_STARTUP")) platform::requestQuit();
    }
}

} // namespace aiverse::client
