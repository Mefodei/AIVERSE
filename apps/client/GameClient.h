// Game client state shared by the client's translation units:
//   main.cpp      match flow, camera, picking, input -> Commands
//   ClientUi.cpp  RmlUi documents (menu, HUD, command card, pause) and their data model
//   Minimap.cpp   minimap image (CPU raster -> dynamic UI texture)
//   Lobby.cpp     online play: NetClient, lobby / room screens, network matches
#pragma once
#include "engine/view/game/MainCameraShake.h"
#include "engine/view/MapProjection.h"
#include "ProjectCursors.h"
#include "MatchFiles.h"
#include "engine/sim/ReplayKeyframes.h"
#ifndef __EMSCRIPTEN__
#include "engine/net/LanDiscovery.h"
#include "engine/net/server/Server.h"
#endif
#include "engine/render/CameraEdgeScroll.h"
#include "engine/render/CameraBehavior.h"
#include "UiModel.h"
#include "engine/view/game/DirectControls.h"
#include "engine/view/game/DirectControlPrediction.h"
#include <chrono>
#include "engine/splash/SplashScreen.h"
#include <array>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <RmlUi/Core/DataModelHandle.h>
#include <RmlUi/Core/EventListener.h>

#include "engine/audio/Audio.h"
#include "engine/gfx/Gfx.h"
#include "engine/i18n/GameLanguage.h"
#include "engine/net/NetClient.h"
#include "engine/platform/Platform.h"
#include "engine/render/ImGuiLayer.h"
#include "engine/render/PrismaData.h"
#include "engine/render/HybridAoScenePolicy.h"
#include "engine/render/BakedLighting.h"
#include "engine/render/QualityGovernor.h"
#include "engine/render/SunShadowCascadeSettings.h"
#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
#include "engine/markup/MarkupSession.h"
#include "engine/markup/MarkupOpaqueCapture.h"
#include "engine/markup/MarkupRepro.h"
#include "engine/markup/MarkupPerf.h"
#include "engine/markup/MarkupUiCoverage.h"
#include "engine/markup/MarkupReactiveCoverage.h"
#include "engine/markup/MarkupPostExecution.h"
#include "engine/livepatch/MaterialPatch.h"
#include "engine/livepatch/TextureAuto.h"
#include "engine/livepatch/ShaderGraphPatch.h"
#include "engine/livepatch/EffectPatch.h"
#include "engine/livepatch/EntityEffectsPatch.h"
#include "engine/livepatch/PrismaPatch.h"
#include "engine/livepatch/ObjectPatch.h"
#include "engine/livepatch/StudioObjectAuthority.h"
#include "engine/livepatch/LogicPatch.h"
#include "engine/livepatch/TypesPatch.h"
#include "engine/livepatch/TerrainPatch.h"
#include "engine/livepatch/Relaunch.h"
#include "engine/game/LiveRules.h"
#include "engine/livepatch/AssetPatch.h"
#endif
#include "engine/render/RenderDeviceLifetime.h"
#include "engine/render/graph/TextureGraphResidentOptions.h"
#include "engine/view/RuntimeTextureGraphTask.h"
#include "engine/services/Store.h"
#include "engine/sim/Simulation.h"
#include "engine/ui/UiLayer.h"
#include "engine/game/ComputerPlayer.h"
#include "engine/game/Localize.h"
#include "engine/game/GameCore.h"
#include "engine/sim/PresentationEventQueue.h"
#include "engine/audio/GameAudio.h"
#include "engine/audio/AudioScriptSound.h"
#include "engine/view/game/GameViewTypes.h"
#include "engine/core/Indirect.h"
#include "ClientSpine.h"
#include "ClientServices.h"
#include "ClientTelemetry.h"
#include "ClientGamepad.h"
#include "ClientInputRouting.h"
#include "ScreenReaderInput.h"
#include "UiDebuggerInput.h"
#include "ClientClip.h"
#include "ClientCutscene.h"
#include "ClientVoice.h"
#include "engine/view/game/GameViewScript.h"
#include "engine/compute/ComputeRuntime.h"

// Heavy members are held through Indirect<T> (engine/core/Indirect.h) and only forward-declared here, so
// the client's units that do not use them do not compile their headers (build memory: this header used
// to cost every including unit ~3 GB in clang). A unit that touches one of them includes its header.
namespace aiverse::render { class Renderer3D; class Prisma; class PrismaVolumeStack; class CameraClientAdapter;
    class CameraModelSnapshot; class GeometryScene; class PostProcess; }
namespace aiverse::render::texture_graph { class TextureGraphGpuOwner; class NativeGraphImageRead;
    struct GraphImageRoots; struct GraphImageReclaimResult; }
namespace aiverse::world { class WorldScene; class PhysisNatureRuntime; }
namespace aiverse::view { class FogGroundHeights; }
namespace aiverse::terraweave { class HorizonFrameTimingBridge; }
namespace aiverse::view { class ModelPreview; }
namespace aiverse::game { class GameView; struct GameScene; struct SceneObject; class Portrait; class RegionSwipe;
    class EntityActionControls; struct OverlayPing; }
namespace aiverse::client { class ClientFx; class Minimap; class ClientPulse; }
namespace aiverse::graph_telemetry { class History; }
namespace aiverse::online { class OnlineHost; }
namespace aiverse::video { class VideoSystem; }
namespace aiverse::client { class ClientSplats; }
namespace Rml { class ElementDocument; class Element; }
typedef struct lua_State lua_State;

namespace aiverse::terraweave::caverns {class CaveClientVisualHost;}

namespace aiverse::render {struct LumaHost; namespace hybrid {class SceneAoController;}}
namespace aiverse::client {

using namespace aiverse::render;
using namespace aiverse::game;

struct MapEntry { std::string file, title; };
struct Notice { std::string text, style; double until; };


class GameClient {
    friend class HostedClient;
    friend struct LuaApi;   // ClientScript.cpp: the `game` table for UI scripts
    struct ScriptUiApi;     // ClientScriptUi.cpp: scripthost.event / send for engine/ui/lib/scriptui.lua
    friend struct ScriptUiApi;
public:
    GameClient();
    ~GameClient(); // out-of-line: owns an optional incomplete-type Caverns GPU host
    // Embedded GameClient shares its editor's gfx::Device generation.
    // Standalone client creates an epoch automatically during initStep(0).
    void setGpuDeviceLease(render::RenderDeviceLifetime::Lease lease) {
        gpuDeviceLease_=std::move(lease);
    }
    void init(gfx::Device& dev);   // every init step at once
    // Startup in steps, one per frame, so the splash screen (ClientSplash.h) keeps animating.
    static constexpr int kInitSteps = 6;
    void initStep(gfx::Device& dev, int step);
    void drawLoadingStatus(gfx::Device& dev, double dt, float progress, const std::string& label);
    std::string initLabel(int step) const;
    bool mapLoading() const { return mapLoading_; }
    static float initWeight(int step);   // share of the loading progress bar
    void frame(gfx::Device& dev, double dt);
    void pulseAfterFrame() noexcept;
    // Runtime CPU/GPU selection of compute algorithms (engine/compute/ComputeRuntime.h); null until the first match.
    compute::ComputeRuntime* computeRuntime() const { return computeRuntime_.get(); }
    // Presentation-only native API. Invoke on the graphics owner thread;
    // graph generation is asynchronous and the exact target is rechecked at commit.
    Json startRuntimeTextureMaterial(size_t type,size_t choice,size_t material,
        const Json& graph,const Json& overrides=Json::object(),
        const render::texture_graph::ResidentMaterialOptions& options={});
    Json runtimeTextureMaterialStatus() const;
    // Provider certifies external roots (not spans into renderer/camera
    // internals). The client also inspects its own renderer and LENS roots.
    // detachCompletedReplay permits discarding old CPU scene diagnostics
    // and replay state only after the provider certifies all use is finished.
    // recycleSlots requires permanent detachment of stale raw references.
    void setAutomaticRuntimeGraphImageCollection(GameViewGraphImageRootProvider provider,
        bool recycleSlots=false,bool detachCompletedReplay=false);
    std::optional<GameViewGraphMaterialTargetInfo> runtimeTextureMaterialTarget(size_t type,size_t choice,size_t material) const;
    // Synchronous native borrow. Release before frame(), mutation or shutdown;
    // never keep the raw handle across the scope.
    render::texture_graph::NativeGraphImageRead readRuntimeTextureMaterialImage(
        size_t type,size_t choice,const view::LiveAppearanceMaterialTarget& target,
        std::string_view output)const;
    // The external certificate covers consumers outside this client; its own
    // renderer and LENS roots are always checked, without detaching replay.
    render::texture_graph::GraphImageReclaimResult collectRuntimeTextureMaterialImages(size_t type,size_t choice,size_t material,
        const view::LiveAppearanceMaterialTarget& target,const render::texture_graph::GraphImageRoots& external);
    bool cancelRuntimeTextureMaterial(const std::string& request);
    void event(const platform::Event& e);
    bool canShutdown() const noexcept;
    void shutdown();
    bool autostartPulseReplay(const std::filesystem::path& path, size_t map);
    void autostart(size_t i, std::optional<uint8_t> localSeat={}) { startMatch(i,Json(),nullptr,false,localSeat); }
    void forceLanguage(std::string tag) { forcedLanguage_ = std::move(tag); }
    void spectate() { spectator_ = true; }
    void showHowto() { howtoOpen_ = true; }
    // --ui-screen name [--ui-params json] [--ui-profile json] [--ui-lua code]: show one game screen (MCP ui_preview)
    void previewScreen(std::string luaCode) { uiPreview_ = true; uiPreviewLua_ = std::move(luaCode); }   // --howto: open "How to play" over the menu

    // called from UI event listeners
    void minimapPointer(float u, float v, bool ping = false, bool pressed = true);   // u, v in [0, 1] of the minimap image

    // Hosting (the editor's Game window, apps/editor/ClientHost.cpp): frames render into these textures
    // instead of the screen; the host also sets platform::setHostedView around every call.
    void setHostTarget(gfx::TextureHandle color, gfx::TextureHandle depth, int w, int h) { hostColor_ = color; hostDepth_ = depth; hostW_ = w; hostH_ = h; }
    GameViewAssetResidencyStats assetResidencyStats() const;
    const game::ViewScripts& viewScripts() const { return viewScripts_; }
    Simulation* simulation() { return sim_.get(); }
    // Editor Play/hosted clients: update visual cave SDF without restarting
    // the current match. This is presentation-only, never a physics ACK.
    bool updateCavernsVisual(const Json& authored);

    // Host "Play from here" (Studio): the first camera of the next match (target x, z; distance; pitch and
    // yaw in degrees) instead of the fitted one. Applied once, then cleared.
    void setStartCamera(float x, float z, float distance, float pitchDeg, float yawDeg) {
        startCamera_[0] = x; startCamera_[1] = z; startCamera_[2] = distance; startCamera_[3] = pitchDeg; startCamera_[4] = yawDeg;
        hasStartCamera_ = true;
    }
    const render::GeometryScene& staticGeometry() const;
    const render::Prisma& prismaDiagnostics() const;
    // Owner-thread, read-only snapshot of the last resolved PRIMARY scene.
    // Submission is not completion: compare submissionFence with the device's
    // completed fence before claiming a completed physical GPU result.
    // No GPU handles, ECS mutation, or secondary-view status aliasing.
    struct HybridAoFrameDiagnostics {
        uint64_t serial{},submissionFence{};
        size_t mapIndex{};
        uint32_t width{},height{},divisor{},primitives{},uniqueGeometry{};
        bool requested{},invalidPolicy{},admitted{},published{},rejected{};
        bool encoded{},consumed{},fenced{},software{},legacyDirect{true};
        uint64_t staticSceneRevision{};
        bool reusedStaticRevision{},temporalRequested{},temporalConsumed{},historyAvailable{};
        uint64_t reactiveHistoryRevision{};
        uint32_t reactiveBoxes{},reactivePoseSources{};
        bool nativeOpaquePlanReady{}; // CPU geometry preflight, not a native GPU result
        uint32_t nativeOpaqueTriangles{},nativeOpaqueInstances{};
        bool nativeValidationRequested{},nativeValidationSceneReady{},nativeValidationSubmitted{},nativeValidationCompleted{},nativeValidationGeometryValid{};
        uint64_t nativeValidationSubmittedView{},nativeValidationSubmittedFence{},nativeValidationCompletedView{},nativeValidationCompletedFence{},nativeValidationCompletedRevision{};
        uint32_t nativeValidationSubmittedRays{},nativeValidationAgreedHits{},nativeValidationAgreedMisses{},nativeValidationConflicts{},nativeValidationUnknown{};
        bool nativeAssistRequested{},nativeAssistSceneReady{},nativeAssistEncoded{};
        uint64_t nativeAssistView{},nativeAssistFence{};
        uint32_t nativeAssistRays{};
        bool nativeAssistAdaptive{},nativeAssistComparable{},nativeAssistSelected{},nativeAssistWarmGeometry{},nativeAssistPreferred{};
        double nativeAssistSoftwareTraceMs{},nativeAssistHardwareTraceMs{};
        uint32_t nativeAssistSoftwareTimingSamples{},nativeAssistHardwareTimingSamples{};
        bool nativeAssistCountsSubmitted{},nativeAssistCountsCompleted{};
        uint64_t nativeAssistCountsView{},nativeAssistCountsFence{},nativeAssistCountsRevision{};
        uint32_t nativeAssistCountsRays{},nativeAssistPrefixAccepted{},nativeAssistNoPrefixFallback{},nativeAssistPrefixFallback{},nativeAssistInvalid{};
        bool regionalCoverage{},planetaryCoverage{};
        std::array<float,4> receiverRegion{};
        bool receiverYBounded{};
        std::array<float,2> receiverYBounds{};
        std::string status{"no primary frame"};
    };
    HybridAoFrameDiagnostics hybridAoDiagnostics() const { return hybridAoFrame_; }
    void setHostPostQuality(render::PrismaQuality quality);
    bool inMatch() const { return !mapLoading_ && sim_ != nullptr && (screen_ == Screen::Playing || screen_ == Screen::Paused || screen_ == Screen::Over); }
    const std::string& errorText() const { return error_; }
    // Non-owning, frame-scoped LENS RT handles for native UI/material consumers.
    gfx::TextureHandle lensColorTarget(uint64_t key) const;
    gfx::TextureHandle lensDepthTarget(uint64_t key) const;
    bool lensTargetInfo(uint64_t key,int& w,int& h,bool& hdr) const;
    std::string lensHybridAoStatus(uint64_t cameraEntity)const;
    bool bindLensColorTarget(int slot,uint64_t key) const;
    // Editor controls affect only the existing local simulation. Network/city
    // authority must keep advancing even when a local preview is paused.
    bool hostCanControl() const;
    bool hostCanDebug() const;
    bool hostPaused() const;
    bool hostCanStep() const;
    // MARKUP's pause authority (docs/markup.md "Multiplayer"): the local pause in single player; in a network
    // match the whole match pauses for every player at one tick (Msg::MarkupPause), only the pausing client
    // resumes it. markupPaused() is true once this client stopped at that tick.
    const i18n::Localization& markupLanguage() const { return loc_; }
    bool markupCanControl() const;
    bool markupPaused() const;
    bool setMarkupPaused(bool paused);
    bool markupPauseAsync() const { return netMatch_; }
    void markupPatchAccepted() { commitNetLivePatch(); }   // MARKUP: a LivePatch edit was accepted
    // While MARKUP owns the frame the game frame does not run: keep the network session alive (pings,
    // the pause / resume messages, other players' notices). The sim stays at the stop tick.
    void markupNetKeepAlive() { if (netMatch_ && net_) { bool advanced = false; updateNet(0, advanced); } }
    size_t hostMapIndex() const{return mapIndex_;}
    // Agent tools of an editor host (HTML5 Studio): presentation-only reads of the running match's
    // shared owners. epoch is the host's match epoch; history is optional telemetry storage.
    Json hostAnimationGraphSnapshot(uint64_t entityKey,uint64_t epoch,graph_telemetry::History* history) const;
    Json hostAnimationGraphProfile(uint64_t entityKey,uint64_t epoch,const std::string& action);
    Json hostParticleStats() const;
    uint8_t hostHumanSlot() const{return spectator_?uint8_t(0):human_;}
#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
    // Debug-only, one-shot presentation frame under the existing local pause.
    bool canRenderPausedPresentation() const;
    bool renderPausedPresentation(gfx::Device& dev);
    bool pausedPresentationFault() const noexcept {return pausedPresentationFault_;}
    std::unique_ptr<livepatch::Adapter> makeLivePatchMaterialAdapter(livepatch::Kind kind);
    // Stage 36/37: identity of this build (Agent Bridge build SHA, Debug). A relaunch bundle written by this same
    // build is left in place for the rebuilt build instead of being restored here.
    void setLivePatchBuild(const char* sha){if(livePatchBuild_.empty()&&sha)livePatchBuild_=sha;}
    // LivePatch Stage 36 (devices that never load code): the relaunch bundle of a Logic proposal at the paused
    // tick, with the preview parity trace from the same snapshot (the preview is never persisted).
    std::optional<std::string> livePatchRelaunchBundle(const livepatch::Envelope&, const std::vector<std::uint8_t>& payload,
                                                       const std::string& buildSha, const std::string& projectHash,
                                                       std::string& why);
    std::string livePatchMaterialContext(const markup::Annotation&,const markup::SceneContext*) const;
    // LivePatch Stage 39: game logic targets of the running match (modules, active Lua twins, code loading).
    std::string livePatchLogicContext() const;
    bool markupUiReadsScreen() const { return ui_.linearBlending(); }
    void requestMarkupContext(std::uint64_t epoch) {
        markupContextRequested_=true;markupContextEpoch_=epoch;markupOpaqueCapture_.reset();markupContext_.reset();markupUiCoverage_.reset();markupReactiveCoverage_.reset();markupPostExecution_.reset();
    }
    // Studio needs primary opaque and conservative UI coverage, not the other Debug attachments.
    void requestMarkupOpaqueAndUi(std::uint64_t epoch) {
        markupOpaqueOnlyEpoch_=epoch;markupOpaqueCapture_.reset();markupUiCoverage_.reset();
    }
    void cancelMarkupOpaqueAndUi() noexcept {
        markupOpaqueOnlyEpoch_=0;markupOpaqueCapture_.reset();markupUiCoverage_.reset();
    }
    markup::OpaqueMetadataReadback::Ptr takeMarkupOpaqueCapture();
    std::shared_ptr<markup::ReactiveCoverage> takeMarkupReactiveCoverage() {
        return std::exchange(markupReactiveCoverage_,{});
    }
    std::optional<markup::PostExecution> takeMarkupPostExecution() {
        return std::exchange(markupPostExecution_,{});
    }
    std::optional<markup::UiCoverage> takeMarkupUiCoverage() {
        auto value=std::move(markupUiCoverage_);markupUiCoverage_.reset();return value;
    }
    // MARKUP repro bundle (Debug): the marked frame and a replay MatchFile
    // ending exactly there, written with the existing MatchFiles owner.
    std::optional<markup::ReproPoint> markupReproPoint();
    // MARKUP live camera (Debug): presentation-only moves of the top-down camera while the
    // match stays paused. The snapshot returns a restorer (Resume puts the camera back).
    bool markupCameraAvailable() const;
    std::function<bool()> markupCameraSnapshot();
    bool markupCameraNavigate(float panX,float panY,float zoom,float focusX,float focusY);
    // CPU render sections and draw calls of the frame just rendered (the
    // paused frame MARKUP captures). Existing Renderer3D statistics only.
    markup::PerfFrame markupPerfSnapshot() const;
    std::optional<Replay> writeMarkupRepro(const std::filesystem::path& dir,const markup::ReproPoint& at,std::string& error);
    std::optional<markup::SceneContext> takeMarkupContext() {
        auto value=std::move(markupContext_);markupContext_.reset();return value;
    }
#endif
    bool setHostPaused(bool paused);
    double simulationSpeed() const;
    bool setHostSpeed(double speed);
    bool hostCheckpoint(bool restore);
private:
    double hostSpeed_=0;
    std::string hostCheckpoint_;
public:
    bool requestHostStep();

private:
    bool appendRuntimeGraphImageRoots(const render::Model& model,
        std::vector<std::span<const render::Material>>& roots)const;
#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
    bool pausedPresentation_=false,pausedPresentationFault_=false;
    bool livePatchAppearanceActive_=false;
    livepatch::StudioObjectAuthority studioObjectAuthority_;
    bool canAcquireStudioObjectPatch() const;
    bool studioObjectPatchBarrier() const;
    std::unique_ptr<livepatch::Adapter> acquireStudioObjectPatch();
    bool releaseStudioObjectPatch();
    std::unique_ptr<livepatch::Adapter> makeObjectPatchAdapter(bool studioLocal);
    // Stage 31 object edits: expected authoritative checksum at that tick, and a one-shot scene re-extraction
    // for the next paused presentation frame (the edit changed the World the prepared scene was built from).
    std::optional<std::pair<std::uint64_t,std::uint64_t>> livePatchObjectExpected_;
    bool livePatchObjectSceneDirty_=false;
    // Terrain editor on pause (Kind Logic, target "terrain"; engine/livepatch/TerrainPatch.h): the view map the
    // match was built from, and the terrain state the last terrain patch installed (none = the map's own).
    Json livePatchTerrainMap_;
    std::optional<livepatch::TerrainState> livePatchTerrain_;
    bool currentLivePatchTerrain(livepatch::TerrainState& out,std::string* why);
    bool installLivePatchTerrain(const livepatch::TerrainState& state);
    // Stage 36 restore at start: <user data>/livepatch/relaunch.lprl (or AIVERSE_LIVEPATCH_RELAUNCH) is loaded once
    // through the save-state path, paused at its tick, and the parity report is written next to it.
    void livePatchRelaunchStep();
    bool livePatchRelaunchChecked_=false,livePatchRelaunchRestoring_=false;
    std::optional<livepatch::RelaunchBundle> livePatchRelaunch_;
    std::string livePatchRelaunchPath_,livePatchBuild_;
    livepatch::CpuTextureJob livePatchCpuTexture_;
    std::uint64_t livePatchTextureGeneration_=0;
    std::unique_ptr<livepatch::PreparedPatch> prepareLivePatchTexture(
        livepatch::MaterialAddress,const livepatch::TextureCandidate&);
    std::unique_ptr<livepatch::PreparedPatch> prepareLivePatchShader(
        livepatch::MaterialAddress,const livepatch::ShaderCandidate&);
    std::unique_ptr<livepatch::PreparedPatch> prepareLivePatchEffect(uint64_t,const livepatch::EffectCandidate&,livepatch::EffectOwner kind=livepatch::EffectOwner::Cpu);
    std::unique_ptr<livepatch::PreparedPatch> prepareLivePatchEmission(uint64_t,const livepatch::EmissionCandidate&);
    std::unique_ptr<livepatch::PreparedPatch> prepareLivePatchSpawn(uint64_t,const livepatch::SpawnCandidate&);
    std::unique_ptr<livepatch::PreparedPatch> prepareLivePatchProgram(uint64_t,const livepatch::ProgramCandidate&);
    std::unique_ptr<livepatch::PreparedPatch> prepareLivePatchGraphEffect(uint64_t,const livepatch::GraphEffectCandidate&);
    std::unique_ptr<livepatch::PreparedPatch> prepareLivePatchEntityEffects(const livepatch::EntityEffectsCandidate&);
    std::unique_ptr<livepatch::PreparedPatch> prepareLivePatchPrisma(const livepatch::PrismaCandidate&);
    std::unique_ptr<livepatch::PreparedPatch> prepareLivePatchPrismaOutput(const livepatch::PrismaOutputCandidate&);
    std::unique_ptr<livepatch::PreparedPatch> prepareLivePatchPrismaHdr(const livepatch::PrismaHdrCandidate&);
    std::unique_ptr<livepatch::PreparedPatch> prepareLivePatchPrismaGraph(const livepatch::PrismaGraphCandidate&);
    std::unique_ptr<livepatch::PreparedPatch> prepareLivePatchPrismaStack(const livepatch::PrismaStackCandidate&);
    // Stage 46: new types on a paused frame. Reopens the match at the same tick with `rules` (save-state path).
    std::unique_ptr<livepatch::PreparedPatch> prepareLivePatchTypes(const livepatch::TypesCandidate&,std::string* why);
    bool reopenPausedWithRules(const Json& rules,const MatchFile& paused,std::string* why);
    bool livePatchTypesActive_=false;
    bool markupContextRequested_=false;
    std::uint64_t markupContextEpoch_=0,markupOpaqueOnlyEpoch_=0;
    markup::OpaqueMetadataReadback::Ptr markupOpaqueCapture_;
    std::optional<markup::SceneContext> markupContext_;
    std::optional<markup::UiCoverage> markupUiCoverage_;
    std::shared_ptr<markup::ReactiveCoverage> markupReactiveCoverage_;
    std::optional<markup::PostExecution> markupPostExecution_;
    void captureMarkupContext(const render::Camera& camera,std::uint64_t serial,float width,float height);
#endif
    bool hostPaused_ = false;
    uint32_t pendingHostSteps_ = 0;
    enum class Screen { Menu, Lobby, Playing, Paused, Over };
    enum class Mode { Normal, Move, AttackMove, Patrol, Place, Rally, Ability, Claim, Skill, Dig, Undig, Room, Road, Unroad, Drop, ScriptCmd, Repair, Reclaim };

    bool startMatch(size_t idx, const Json& initialVars = Json(), const MatchFile* file = nullptr, bool playback = false, std::optional<uint8_t> localSeat = {});
    bool writeMatchFile(const std::string& slot, bool replay);
    bool openMatchFile(const std::string& slot, bool replay);
    bool startMatchFile(MatchFile& file, bool replay, std::optional<size_t> expectedMap = {});
    std::vector<std::string> matchFileList(bool replay) const;
    Json matchSetup_;
    uint64_t matchContentHash_ = 0;
    std::optional<Replay> playback_;
    ReplayKeyframes playbackKeys_{200, 48};   // replay seeking (engine/sim/ReplayKeyframes.h)
    bool seekPlayback(uint32_t tick);
    double playbackSpeed_ = 1;
    bool playbackPaused_ = false;
    bool slotsDirty_ = true;
    std::vector<std::string> saveSlots_, replaySlots_;
    std::function<void(uint16_t)> typeAssetLoader_;
    void configureLoading();
    void updateBackgroundLoading();
    bool ensureLocalAssets();
    float assetRadius() const;
    float assetDistance(const SceneObject& object) const;
    float initialAssetRadius_ = 0;
    std::vector<uint16_t> backgroundTypes_;
    int backgroundType_ = -1;
    size_t loadingStalls_ = 0;
    size_t backgroundRemaining_ = 0;
    void beginMapLoading();
    void frameMapLoading(gfx::Device& dev, double dt);
    void pulseStreaming(size_t pendingVariants);
    bool mapLoading_ = false, mapJustLoaded_ = false, loadingPrimed_ = false;
    bool startupReported_ = false;
    std::chrono::steady_clock::time_point startupStarted_ = std::chrono::steady_clock::now();
    splash::SplashScreen loadingSplash_;
    bool mapSplashOff_ = false;   // game.json "splash" / "splash.mapLoading": none for map loads
    std::vector<uint16_t> loadingTypes_, warmingTypes_;
    // Web without KHR_parallel_shader_compile (sliced loading): build option packaging.targets.web.shaderWarmup
    // (AIVERSE_WEB_SHADER_WARMUP; URL env.AIVERSE_SHADER_WARMUP overrides) decides which model types link before the
    // first map frame. Types left out are linked after it, one program per frame (postLoadWarmTypes_).
    enum class ShaderWarmup : uint8_t { All, Visible, AfterFirstFrame };
    ShaderWarmup shaderWarmup_ = ShaderWarmup::All;
    std::vector<bool> firstViewTypes_;
    std::vector<uint16_t> postLoadWarmTypes_;
    bool postLoadWarming_ = false;
    void queueLoadingWarm(uint16_t type);
    void framePostLoadWarm(gfx::Device& dev);
    size_t loadingCursor_ = 0;
    std::chrono::steady_clock::time_point loadingStarted_;
    void clearMatchView();
    void startMatchView(const Json& rules, const Json& map, uint8_t slot);
    void fitCamera();
    float startCamera_[5] = {};
    bool hasStartCamera_ = false;
    // planet maps (ClientPlanet.cpp): orbit camera input, picking through GameView; flat maps never get here
    bool planet() const;
    void planetCameraKeys(double dt);
    void fitPlanetCamera();
    bool planetCameraEvent(const platform::Event& e, bool uiWants,
                           const std::vector<std::string>& actions);
    bool objectScreen(const SceneObject& o, float lift, float2& sp) const;   // flat maps: worldToScreen({x, lift, z})
    static Vec3 simPoint(float3 g);   // planets: picked sim-space point -> command point (1/256 units)
    GameCore& mod() { return sim_->module().as<GameCore>(); }
    bool groundAt(float sx, float sy, float3& out) const;
    // targets: also remembered objects (fog memory ghosts), for order targets; never for selection
    Entity pick(float sx, float sy, bool targets = false) const;
    void selectBox(float x0, float y0, float x1, float y1, bool add);
    void selectSameType(Entity e);
    void command(uint16_t type, float sx, float sy, bool queue);
    void issue(Command c) {
#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
        if(pausedPresentation_||pausedPresentationFault_)return;
#endif
        c.player = human_;
        if (!c.units.empty()) sound_.onCommand(*sim_, c.units[0], c.type);
        sim_->submit(c);
        presentOrder(c);
    }
    void presentOrder(const Command& c);
    void attachNoticeEvents(bool confirmedOnly);
    void processEvents();
    std::shared_ptr<PresentationEventQueue<SimEvent>> noticeEvents_;
    void acknowledgeSelectionClick(Entity target);
    void beginBuildPlacement(uint16_t type);
    void noticeMissingResource(int64_t resource);
    void notice(const std::string& text, double duration = 2.5, std::string style = {});
    void cleanSelection();
    bool selectionHasGarrison() const;
    bool selectionBuilds() const;
    struct BuildPreview { Vec3 centre{}; bool hit = false, allowed = false; };
    BuildPreview buildPreview(float sx, float sy);
    void setScreen(Screen s);
    void toMenu();

    // audio (main.cpp)
    void initAudio();
    // Haptic feedback (engine/platform/Haptics.h): game.json "haptics" + the player's haptics.cfg; sim events by
    // name ("hit", "died", ...) reach the rules here, filtered by who / magnitude. Presentation only.
    void loadHaptics();
    void hapticSimEvent(const SimEvent& ev);
    void updateAudio(double dt);
    void menuMusic() { if (!audio_.scripted() && !audio_.playMusic("menu")) audio_.stopMusic(); }
    // Voices stopped when a match starts or ends: all, or only the sfx bus when the game's scripts own
    // music and UI sounds (audio.json "scripted": a click that leaves the match keeps ringing).
    uint32_t combatBuses() const { return audio_.scripted() ? 1u << unsigned(audio::Bus::Sfx) : ~0u; }
    void saveAudioSettings();

    // ClientUi.cpp
    void initUi();
    void shutdownUi();
    void updateUi();
    void buildTopBar(UiState& s);
    void buildCommandCard(UiState& s);
    void layoutCommandCard(UiState& s);
    std::string cardPage_;
    // ClientScriptCmd.cpp: rules "commands" (script commands) on the card, hotkeys, targeting, view.send
    const std::vector<game::ScriptCommandDef>* scriptCommands();
    bool scriptCommandFits(const game::ScriptCommandDef& d);
    void buildScriptCommands(UiState& s);
    void startScriptCommand(int index);
    void issueScriptCommand(int index, Entity target, Vec3 point, bool havePoint);
    bool scriptCommandClick(const platform::Event& e);
    bool mapClickTap(float x, float y);   // rules "mapClick": send the tap command at a screen point (ClientScriptCmd.cpp)
    void bindCommandCards();
    bool scriptCommandKey(const std::vector<std::string>& actions, bool repeat);
    std::string scriptCommandHint();
    void issueViewCommands();
    // ClientScriptUi.cpp: view scripts' ui.* -> data model "script" and ui/hud documents (scriptui.lua)
    void initScriptUi();
    void scriptUiReset();
    void scriptUiFrame();
    int scriptCmd_ = -1;
    std::vector<Entity> scriptSelection_;
    void buildOverlays(UiState& s);
    void loadDocuments();
    bool reloadUiForPatch();   // LivePatch Kind::Ui (ClientUi.cpp)
    // ClientScript.cpp: Lua for UI documents and the game's ui/*.lua
    void initLua();
    void openOnline();   // online.* (ClientScript.cpp)
    void runGameScript();
    void shutdownLua();
    void luaEmit(const char* name, const Json& data);   // game.on(name, fn) handlers
    void luaTick(double dt);
    int luaUiCall(lua_State* view);   // view.ui_call: a UI Lua global called from a view script (values copied)
    const char* screenName() const;
    std::string saveDir() const;                         // storage.*: per-game folder in the user data dir
    // ClientActions.cpp: player abilities, rect tools, hand, possession, "How to play"
    void buildTools(UiState& s);
    void buildToolCard(UiState& s);
    void buildHowto(UiState& s);
    std::string toolHint() const;
    bool rectMode() const;
    Entity possessedUnit() const;
    bool cellAt(float sx, float sy, int& x, int& y) const;
    bool toolMouseDown(const platform::Event& e);
    bool toolMouseUp(const platform::Event& e);
    void steerPossessed();
    // ClientDirectControl.cpp: directly controlled heroes (rules / game.json "topDown"): sticks, buttons, keys / mouse, follow camera
    bool directControlActive() const;
    bool directControlTouchUi() const;
    void applyRtsActions(const std::vector<std::string>& actions,bool allowOrders=true);
    void directControlTimedActions(const std::vector<std::string>& actions);
    void directControlConfigure();
    bool directControlEvent(const platform::Event& e, bool uiWants,
                      const std::vector<std::string>& actions);   // true: consumed
    void directControlFrame(double dt);    // input -> kCmdDirectControl / kCmdDirectControlAbility
    void directControlCamera(double dt);   // after the scene is built (interpolated hero position)
    // ECS view camera (game.json "lens": {"screen": true}, cameras.json): a camera entity with an output to the
    // screen drives the main view through its rig (e.g. Shoulder + CameraShoulderComponent = third-person view).
    // The client binds a rig without a target to the local hero. ClientViewCamera.cpp.
    struct ViewCameraState;
    std::shared_ptr<ViewCameraState> viewCamera_;
    void viewCameraLoad();
    bool viewCameraFrame(double dt);   // true: cam_ comes from the ECS camera this frame
    void viewCameraLook(float dx, float dy);   // InputFlow camera orbit (pixels) for the camera rig
    void directControlDraw();              // screen canvas: sticks and buttons
    void directControlPresent(double dt, float alpha);   // after sceneFromSim: local hero prediction + rollback smoothing
    bool directControlPaused() const;      // single player: the escape preview pauses the match (rules directControl.escape.pause)
    bool directControlPassable(Entity hero, float x, float z);
    game::DirectControlPrediction::Positions directControlPositions();   // heroes + squads (rollback hook)
    game::DirectControls directControl_;
    game::DirectControlPrediction tdPredict_;
    direct_control::Input tdInput_;         // the input composed this frame (prediction)
    net::RollbackSession* tdHooked_ = nullptr;
    std::vector<bool> tdAbilityKeysHeld_;
    bool tdAutoAbilityContext_=false; // authored project context is never overwritten
    // ClientCommerce.cpp: the city economy (rules "commerce"): the deals at the door in front of the hero
    struct CommerceChoice { std::string label; game::CommerceOp op; int premise; int64_t value; int career = -1; };
    int commerceDoor();
    std::vector<CommerceChoice> commerceChoices(int premise, std::string& title);
    bool commerceAction(int choice);
    void commerceTop(std::vector<UiItem>& top);
    bool comMenu_ = false;
    float tdClock_ = 0;                                  // seconds of top-down frames (aim-assist taps, lock marker)
    std::vector<game::DirectControlAimCandidate> tdTargets_; // aim assist: what the hero could shoot this frame
    void drawToolPreview();
    // localization (presentation only: rules_ is the display copy, the sim loads its own rules)
    void applyLanguage(const std::string& tag, bool save);
    std::vector<std::string> pickerFonts() const;   // "@font" of the other languages (language picker)
    std::string tr(std::string_view key, const i18n::Args& a = {}) const { return loc_.tr(key, a); }

    // Lobby.cpp
    void netAction(const std::string& what, int arg);
    void updateNet(double dt, bool& advanced);
    // game.connect(address, queue): a match an external matchmaker formed (the game's backend plugin hands it over)
    void joinServer(const std::string& address, const std::string& queueId);
    std::string pendingQueue_;
    // game.joinBattle(ticket, {name, compatKey}): a hosted battle by sealed ticket (secure transport, docs/battle-net.md);
    // false + "battleFailed" {reason} for UI Lua when it cannot start or is lost
    bool joinBattle(const std::string& ticketText, const std::string& name, const std::string& compatKey, std::string* reason);
    void battleFailed(const std::string& reason, const std::string& text = "");
    bool battle_ = false;            // net_ is a hosted battle (no lobby): back to the menu when it ends
    std::string battleCompat_;       // compatibility key this build expects (empty: unchecked)
    std::vector<std::string> startRuleSets_;   // game.start {ruleSets}: map "ruleSets" of the next local match
    Json startPlayers_, startDeck_;              // game.start {players, deck}: per-seat start data (StartPlayers.h)
    void startNetMatch();
    bool netMatchData(Json& rules, Json& map, std::string& mapText, std::string& error);
    void saveDesyncDiagnosis(uint32_t tick);   // lockstep-module: replay + desync report on a server desync
    bool desyncSaved_ = false;
    void leaveNetMatch();
    void buildLobby(UiState& s);
    std::string mapTitle(const std::string& file, const std::string& serverTitle) const;
    void describeNetMaps();
    void loadNetSettings();
    void saveNetSettings() const;
    // disabled buttons get an empty callback: clicks on them do nothing
    int addAction(std::function<void()> fn, bool enabled = true) { nextActions_.push_back(enabled ? std::move(fn) : nullptr); return int(nextActions_.size()) - 1; }

    gfx::Device* dev_ = nullptr;
    std::unique_ptr<render::RenderDeviceLifetime> ownedGpuLifetime_;
    render::RenderDeviceLifetime::Lease gpuDeviceLease_;
    // Separate presentation host from the editor Scene; never shares mutable
    // Model snapshots or request handles with that host.
    Indirect<render::texture_graph::TextureGraphGpuOwner> runtimeTextureGraph_;
    std::optional<view::RuntimeTextureGraphTask> runtimeTextureTask_;
    std::string runtimeTextureState_="idle",runtimeTextureReason_,runtimeTextureRequest_;
    inline static constexpr const char* runtimeTextureScope_="game-client";
    void tickRuntimeTextureMaterial(gfx::Device& dev);
    gfx::TextureHandle hostColor_, hostDepth_;   // setHostTarget: invalid = the screen
    int hostW_ = 0, hostH_ = 0;
    int fbW() const { return hostColor_.valid() ? hostW_ : dev_->framebufferWidth(); }
    int fbH() const { return hostColor_.valid() ? hostH_ : dev_->framebufferHeight(); }
    // AIVERSE_STRATA_DEBUG picture-in-picture: second render of the static
    // geometry with STRATA cluster colours, shown in the right corner.
    std::unique_ptr<render::Renderer3D> insetR3d_;
    gfx::TextureHandle insetColor_, insetDepth_;
    int insetW_ = 0, insetH_ = 0;
    ImGuiLayer overlay_;      // world-space overlays of GameView (health bars) still draw through ImGui
    ui::UiLayer ui_;
    Rml::DataModelHandle model_;
    Rml::ElementDocument* menuDoc_ = nullptr;
    Rml::ElementDocument* hudDoc_ = nullptr;
    Rml::ElementDocument* lobbyDoc_ = nullptr;
    Rml::ElementDocument* howtoDoc_ = nullptr;
    lua_State* lua_ = nullptr;     // UI scripts (ClientScript.cpp); closed after the UI
    std::shared_ptr<bool> luaAlive_;             // async callbacks (store, ads) check it before calling Lua
    std::unique_ptr<online::OnlineHost> online_;  // online.* for UI Lua; game.json "online" (ClientScript.cpp)
    std::map<std::string, store::Purchase> purchases_;   // by token, until the script finishes them
    Json lastResult_;                            // last match: game.lastResult(), "matchEnd" event
    bool engineMenu_ = true;                     // false: the game's screens replace menu.rml
    bool engineMenuShown_ = true;
    bool uiPreview_ = false;                     // --ui-screen: MCP preview of one screen
    std::string uiPreviewLua_;
    std::unique_ptr<Rml::EventListener> minimapListener_;
    Rml::Element* minimapEl_ = nullptr;
    UiState ui_state_, bound_;
    std::map<platform::Key, int> cardKeys_;
    std::vector<Entity> cardKeySelection_;
    std::vector<std::function<void()>> actions_, nextActions_;
    int shadowQuality_ = 0, boundShadowQuality_ = 0;
    render::QualityGovernor quality_;   // adaptive shadow/light/material tiers by frame time (lighting agent)
    int volume_ = 100, boundVolume_ = 100, musicVolume_ = 100, boundMusicVolume_ = 100;  // percent, pause menu
    // sound effects (every bus but music) in percent and the music / effects on-off switches (1 / 0)
    int sfxVolume_ = 100, boundSfxVolume_ = 100, musicOn_ = 1, boundMusicOn_ = 1, sfxOn_ = 1, boundSfxOn_ = 1;
    int matQuality_ = 2, boundMatQuality_ = 2; // pause menu: material tier (terrain splat / normal maps, models)
    int fxQuality_ = 0, boundFxQuality_ = 0;   // pause menu: particles off/low/medium/high
    bool uiOwnsPointer_ = false;
    bool skillDragging_ = false, skillOverWorld_ = false;
    float skillStartX_=0, skillStartY_=0;
    int64_t skillTouch_=-1;
    void buildMinimap(const Json& map);
    const SceneObject* shortcutUnit(int type, bool idleWorker);
    void buildSelectionShortcut(UiState& state);
    bool visibleSelectionUnit(Entity e);
    void buildSelectionData(UiState& state);
    Indirect<Minimap> minimap_;   // ClientMinimap.h
    std::vector<OverlayPing> pendingPings_;   // OverlayPing: GameOverlays.h (complete where used)
    std::vector<SimEvent> pendingOrders_;
    void pingMap(float3 point);

    Indirect<Renderer3D> r3d_;
    Indirect<render::CameraClientAdapter> lensCameras_;
    Indirect<render::CameraModelSnapshot> lensModelSnapshot_;
    bool lensCamerasActive_=false;
    // streamed static world (map "streamedWorld": {"async": true, ...}, docs/large-worlds.md): chunks around the camera
    std::unique_ptr<world::WorldScene> worldScene_;
    render::SunVsmSettings sunVsmSettings_;
    std::string sunVsmLastStatus_;
    uint64_t sunVsmWorldEpoch_=0,sunVsmViewRevision_=0,sunVsmRigidWorldRevision_=0;
    // Shared native GameClient and Editor Play visual-only cave presentation.
    // No physics or NavMesh authority is claimed by this optional owner.
    std::unique_ptr<terraweave::caverns::CaveClientVisualHost> cavernsVisual_;
    Json lastCavernsVisualJson_;
    // Stage41: ordered nonblocking CPU/GPU samples only when the streamed
    // world's Horizon adaptive presentation quality is explicitly enabled.
    Indirect<terraweave::HorizonFrameTimingBridge> horizonFrameTiming_;
    int worldRadius_ = 2;
    Indirect<view::FogGroundHeights> fogGround_;   // relief for the optional 3D fog layer (VisibilityVolume.h)
    Indirect<render::PrismaVolumeStack> prismaVolumes_; // camera-local PRISMA presentation profiles, nonauthoritative
    Indirect<render::Prisma> prisma_;             // post-processing: game.json / map "postfx" (engine/render/Prisma.h)
    std::unique_ptr<render::LumaHost> hybridAoHost_;
    std::unique_ptr<render::hybrid::SceneAoController> hybridAoController_;
    std::string hybridAoLastStatus_;
    HybridAoFrameDiagnostics hybridAoFrame_{};
    uint64_t hybridAoPrimarySerial_{};
    bool hybridAoPolicyInvalid_{};
    void configureHybridAo(const Json& map);
    render::PostProcess* beginHybridAo(uint32_t width,uint32_t height,bool coverageReady);
    void finishHybridAo();
    std::optional<render::PrismaQuality> hostPostQuality_;
    render::PrismaQuality prismaBase_ = render::PrismaQuality::Medium;   // tier before the governor stepped down
    void configurePrisma(const Json& map);
    // PHYSIS nature presentation (fire/smoke, sound, vegetation + water wind, sky)
    // for maps with a "physis" block; engine/world/PhysisNatureRuntime.h.
    auto natureTargets();   // world::PhysisNatureRuntime::Targets, defined in GameClient.cpp
    void natureStart(const Json& map);
    void natureUpdate(float dt);
    void natureStop();
    render::BakedLighting baked_;         // the map's baked lightmaps / probes, "<map>.bake" (ClientBaked.cpp, agent-lightbake)
    void configureBakedLighting(const std::string& mapFile);
    Indirect<GameView> view_;
    ClientSpine spine_;
    Indirect<game::Portrait> selectionPortrait_;
    Indirect<::aiverse::view::ModelPreview> portraitModel_;
    Entity portraitSubject_;
    int portraitSize_ = 192;
    bool showPortrait_ = false, portraitFailed_ = false, portraitBlank_ = false;
    void renderSelectionPortrait();
    ClientServices services_;
    std::unique_ptr<ClientPulse> pulse_;  // presentation-only, local opt-in diagnostic session
    ClientTelemetry telemetry_;           // opt-in device telemetry (ClientTelemetry.cpp, docs/device-telemetry.md)
    ClientGamepad gamepad_;               // pad cursor / pan / zoom / bindings (ClientGamepad.cpp)
    bool padInjecting_ = false;
    float padPanX_ = 0, padPanY_ = 0;
    void updateGamepad(float dt);
    void runPadAction(const ClientGamepad::Action& a);   // ClientGamepadHost.cpp
    void openPadLua(lua_State* L);                       // game.sendPercent (ClientGamepadHost.cpp)
    bool padAiming_ = false; float padOriginX_ = 0, padOriginY_ = 0;
    void drawGamepadCursor();             // social / push / links Lua tables (ClientServices.cpp)                   // Spine skeletons in UI documents (ClientSpine.cpp, agent-bw-client)
    Indirect<ClientFx> fx_;                   // particle effects (ClientFx.cpp)
    Indirect<video::VideoSystem> video_;      // REEL: VideoSource entities, sound and in-world screens (ClientVideo.cpp)
    void videoUpdate(float dt);               // once per frame after the view drew the scene objects
    void videoShutdown();                     // voices and textures go before audio_ and the device
    ClientClip::Notice clipNotice();          // clip messages on screen (the "clip" table of the language files)
    std::vector<uint64_t> videoScreens_;      // entities whose screen is bound in view_ (sorted)
    Indirect<ClientSplats> splats_;           // splat scans: SplatScene entities (ClientSplats.cpp, docs/splats.md)
    // fx_ through GameClient.cpp, so units that only start / stop / tune effects do not compile ClientFx.h
    int fxQuality() const;
    void setFxQuality(int quality);
    void fxStartMatch();
    void fxStopMatch();
    void fxConfigureEntityEffects(const Json& map);   // data-declared entity effects (SpectraFX)
    Indirect<world::PhysisNatureRuntime> nature_;   // PHYSIS -> SpectraFX / audio / TerraWeave / NEREID / PRISMA
    game::ViewScripts viewScripts_;       // rules "viewScripts" (docs/scripting.md): notices / effects / sounds
    std::vector<game::ViewGroundBatch> groundCanvas_;   // view.draw_ground triangles of the last view-script update
    std::vector<game::ViewDrawBatch> canvas_;   // view.draw triangles of the last view-script update
    void runViewScripts(float dt);
    audio::AudioEngine audio_;
    GameAudio sound_;
    size_t speechWarned_ = 0;   // speech warnings already printed
    game::AudioScriptSound scriptSoundImpl_{audio_};   // the Lua `sound` table of view scripts and the UI Lua
    game::ScriptSound* scriptSound_ = nullptr;          // set once the audio engine is up
    std::vector<Entity> heardSelection_;  // selection when the last select sound played
    Camera cam_;
    std::optional<Camera> campaignCamera_;
    render::CameraLook encounterLook_;
    game::MainCameraShake cameraShake_;
    std::unordered_map<uint16_t, std::vector<Json>> shakeBindings_;
    std::unordered_map<uint16_t, std::vector<size_t>> hapticSimRules_;   // sim event type -> haptics rule indices
    aiverse::Vec2 screenSize_{};        // map screen being framed (BW multiscreen)
    bool screenFramed_ = false;
    Json manifest_, rulesJson_;
    Json mapCamera_;                             // the running map's "camera" block (top-down camera override)
    std::vector<MapEntry> maps_;
    std::string gameName_ = "AIVERSE";
    Rules rules_;
    i18n::Localization loc_;
    i18n::GameLanguages langs_;
    std::vector<std::string> langNames_;
    std::string forcedLanguage_;

    // online play
    void stopLan();
#ifndef __EMSCRIPTEN__
    net::LanDiscovery lanDiscovery_;
    std::unique_ptr<net::Server> lanRelay_;
#endif
    std::vector<net::MapInfo> netMaps_;
    std::string netAddress_ = "127.0.0.1", netName_, netError_, chatInput_, roomName_;
    std::vector<std::string> chat_;
    uint64_t netKey_ = 0;
    bool netMatch_ = false, prevSpectator_ = false;
    bool markupNetMatch() const;
    // Stage 50: this client holds the network match pause at the stop tick, so its MARKUP may author live edits;
    // accepted ones go to the other players (commitNetLivePatch).
    bool netLiveEditHold() const;
    void commitNetLivePatch();
    void netPauseChanged(bool paused, const std::string& text);
    bool markupWantsNetPause_ = false;                // MARKUP on this client asked for the match pause
    size_t netPauseNotice_ = SIZE_MAX;                // the on-screen pause notice, kept until the match resumes

    Screen screen_ = Screen::Menu;
    // Before sim_: outlives the simulation whose GameCore holds buffers on its compute device.
    std::unique_ptr<compute::ComputeRuntime> computeRuntime_;
    void computeFrame(gfx::Device& dev, double cpuFrameMs);   // GameClient.cpp: attach to the match, re-decide paths
    std::unique_ptr<Simulation> sim_;
    std::unique_ptr<net::NetClient> net_;     // after sim_: destroyed first, so it never outlives the sim it drives
    ClientCutscene cutscene_;                 // full-screen intro / cutscene videos, Video.Skip (ClientCutscene.h)
    ClientClip clip_;                         // one-button clip recording (ClientClip.h); stops before audio_ goes
    ClientVoice voice_;                       // after net_: destroyed first (its session talks through net_); ClientVoice.h
    struct CityLink;                          // a persistent city on a server (ClientCity.cpp, docs/city-server.md)
    std::shared_ptr<CityLink> city_;          // after sim_ too; reset before the simulation it shows the city in
    void cityPrepare(Json& rules, Json& map);
    void cityAttach();
    float cityFrame(double dt);
    std::vector<ComputerPlayer> bots_;
    Indirect<GameScene> scene_;
    uint8_t human_ = 1;
    bool spectator_ = false;
    int difficulty_ = 1;
    size_t mapIndex_ = 0;
    double time_ = 0;
    std::string error_;
    std::vector<Notice> notices_;
    std::vector<size_t> activeNoticeIndices_;
    bool messageLogOpen_ = false;

    // input
    UiDebuggerInput debuggerInput_;
    ScreenReaderInput readerInput_;      // Ctrl+Alt+R / Ctrl+Alt+Space: screen reader on/off, read again (any screen)
    void setupScreenReader();            // narrator -> VOCE, saved setting, UI language
    void setScreenReader(bool on, bool save);
    int screenReader_ = 0, boundScreenReader_ = 0;   // pause menu "Screen reader" row (0 / 1)
    int screenReaderVoice_ = 1, boundScreenReaderVoice_ = 1, screenReaderHover_ = 1, boundScreenReaderHover_ = 1;   // main menu Accessibility
    void saveScreenReader();
    ClientInputRouting inputShortcuts_;  // presentation-only semantic Actions -> validated Commands
    std::vector<Entity> selection_;
    std::array<std::vector<Entity>, 10> groups_;
    Mode mode_ = Mode::Normal;
    Entity placeProducer_;   // sidebar placement: structure comes from this producer
    int abilityIndex_ = -1;
    bool pairFirst_ = false;      // pointPair player ability: the first point is chosen
    float pairX_ = 0, pairZ_ = 0;
    int placeType_ = -1;
    int roomIndex_ = -1;          // Mode::Room: rules.rooms index, -1 = erase
    bool rectDrag_ = false;       // rect tools: dragging from (rectX_, rectY_)
    float rectX_ = 0, rectY_ = 0;
    float steerX_ = 0, steerZ_ = 0;
    bool steerFire_ = false, steerCrouching_ = false;
    float steerYaw_ = 0;
    Entity steerTarget_;
    uint32_t lastSteerTick_ = 0;
    bool howtoOpen_ = false;
    int sendPercent_ = 50;
    Indirect<RegionSwipe> regionSwipe_;
    Indirect<game::EntityActionControls> entityActions_;
    bool entityPointer_=false;
    int64_t entityTouch_=-1;
    float entityStartX_=0,entityStartY_=0;
    bool regionEvent(const platform::Event&, bool);
    uint32_t regionTick_ = UINT32_MAX;
    bool boxing_ = false, panning_ = false, sendDrag_ = false;
    render::CameraEdgeScroll edgeScroll_;
    render::EdgeScrollPointer edgePointer_;
    render::float2 cursorEdge_{};
    ProjectCursors cursors_;
    std::string cursorState();
    float downX_ = 0, downY_ = 0, mouseX_ = -1, mouseY_ = -1;
    double lastClickTime_ = 0;
    Entity hover_;
    bool keys_[int(platform::Key::Count)] = {};
    std::map<int64_t, std::pair<float, float>> touches_;
    float pinchDist_ = 0;
    bool touchMoved_ = false;
    bool mapTapPending_ = false;   // "mapClick" games: a left press is a tap until it moves (then it pans)
    float mapTapX_ = 0, mapTapY_ = 0;
    bool mapDrag_ = false, mapDragOverUi_ = true;   // a press on a HUD element with attribute map-drag (ability discs)
    int64_t mapDragTouch_ = -1;
    float mapDragX_ = 0, mapDragY_ = 0;   // the dragging pointer (view.targeting() "map-drag" while it moves)
    void mapDragEvent(const platform::Event& e, bool uiWants);   // ClientScriptCmd.cpp
    std::vector<std::pair<float3, double>> markers_;
};

} // namespace aiverse::client
