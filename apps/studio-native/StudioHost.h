#pragma once
// Portable half of the HTML5 Studio host: everything between the WebView bridge, the StudioSession and the
// native Scene / Game GPU views that does not depend on the window system. mac/Main.mm (Cocoa, WKWebView, Metal)
// and win/Main.cpp (Win32, WebView2, Vulkan) are thin shells around it: they own windows, web views, native
// views, dialogs and the timer, and forward bridge messages, input and frame ticks here.
#include "apps/studio-native/StudioSession.h"
#include "apps/studio-native/StudioPlaceGroup.h"
#include "apps/studio-native/StudioScene.h"
#include "apps/studio-native/StudioLightBakeJob.h"
#include "apps/studio-native/StudioGameSurface.h"
#include "apps/studio-native/StudioTelemetry.h"
#include "apps/studio-native/StudioMarkupReviewedDraft.h"
#include "apps/studio-native/StudioMarkupFrameDelivery.h"
#include "apps/studio-native/StudioMarkupAgentRequest.h"
#include "apps/studio-native/StudioMarkupFreshRecheck.h"
#if !defined(NDEBUG)
#include "apps/studio-native/StudioMarkupNativeIdentity.h"
#endif
#include "apps/studio-native/StudioViewportLayout.h"
#include "apps/studio-native/StudioRenderThread.h"
#include "apps/studio-native/StudioPreviewRenderer.h"
#include "apps/studio-native/StudioPreviewWebOwners.h"
#include "apps/studio-native/StudioPreviewPackageScopes.h"
#include "apps/studio-native/StudioPreviewInput.h"
#include "apps/studio-native/StudioPanelInputHost.h"
#include "apps/studio-native/StudioSceneNavigationInput.h"
#include "apps/studio-native/StudioSceneEditInput.h"
#include "apps/studio-native/StudioSceneShortcutInput.h"
#include "apps/studio-native/StudioSceneCaptureGeneration.h"
#include "engine/data/Json.h"
#include "StudioWizardDictation.h"
#include "engine/platform/Platform.h"
#include <atomic>
#include <chrono>
#include <deque>
#include <filesystem>
#include <functional>
#include <memory>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace aiverse::game { class GameLights; struct TerrainLook; }

namespace aiverse::studio {

enum class StudioSurface { Scene, Game, Fx, Material, Shader, FacialRig, Character, Appearance, AnimationGraph, AnimationRig, Attachments, LensCamera, Lighting, EffectFile, GpuEmitter, SourceModel, ImportedClip, Nature, Count };

// What a shell provides. Called on the main (UI) thread only, except runInBackground's work.
struct StudioNaturePreview;
class StudioLightBakeFiles;
class StudioHostPlatform {
public:
    virtual ~StudioHostPlatform() = default;
    // Web views. currentOnly: the web view whose message is being handled (all of them when there is none).
    virtual void evaluateScript(const std::string& js, bool currentOnly) = 0;
    // Dedicated package view: native caller supplies verified HTML body bytes
    // and a host-approved grant. No generic Studio shell bridge or broadcasts.
    virtual void openPreviewPackageWindow(const StudioPreviewPackageScopes::Grant&,const std::string&){
        throw std::runtime_error("Dedicated package preview windows unavailable on this platform");
    }
    virtual void closePreviewPackageWindows(){}
    // GPU devices for the native views (created lazily, the first time the view is shown). The Scene's device is
    // created ON THE SCENE RENDER THREAD (its GPU caches bind to that thread): use a handle captured beforehand,
    // never UI objects.
    virtual std::unique_ptr<gfx::Device> createDevice(StudioSurface surface) = 0;
    // Wraps work on the Scene render thread that draws (macOS: autorelease pool + explicit CATransaction).
    virtual void sceneThreadScope(const std::function<void()>& body) { body(); }
    // The native view is shown in a visible, not minimised window.
    virtual bool surfaceDrawable(StudioSurface surface) = 0;
    // The Game view has keyboard focus (input goes to the game).
    virtual void humanReference(StudioSurface,const Json&) {}
    virtual bool gameFocused() = 0;
    virtual bool sceneFocused() { return false; }
    virtual void captureStudioWindow(gfx::Device::CaptureFn done) = 0;
    // studio.viewportRect: move / show / hide the native view over the panel's DOM rect, in the web view that sent it.
    // Fill `out` (pixel size for the drawable). False: a stale report from a window that no longer hosts the view.
    virtual bool placeSurface(StudioSurface surface, const ViewportRect& rect, NativeViewportPlacement& out) = 0;
    // The Game device profile changed (macOS draws the phone bezel and safe area over the Game view).
    virtual void gameDeviceChanged(const Json& state) { (void)state; }
    // Threads and time.
    virtual double now() = 0; // seconds, monotonic
    virtual void runInBackground(std::function<void()> work, std::function<void()> thenOnMain) = 0;
    // Dialogs. Callbacks run on the main thread; an empty path / list means cancelled.
    virtual bool confirmDiscardChanges(const std::string& title, const std::string& message, const std::string& discardLabel) = 0;
    // Modal choice between `actions` plus Cancel: the chosen index, or -1 for Cancel. The default offers only
    // the first action (confirmDiscardChanges), so a platform without its own dialog stays safe.
    virtual int chooseAction(const std::string& title, const std::string& message, const std::vector<std::string>& actions) {
        return !actions.empty() && confirmDiscardChanges(title, message, actions.front()) ? 0 : -1;
    }
    // Ask the main window to close through the platform's normal path (which calls confirmWindowClose again).
    virtual void requestClose() {}
    virtual void chooseProject(std::function<void(std::string)> done) = 0;
    virtual void dictationStarted() {}
    virtual void chooseFolder(const std::string& message, const std::string& startDir, std::function<void(std::string)> done) = 0;
    virtual void chooseSaveFile(const std::string& startDir, const std::string& defaultName, std::function<void(std::string)> done) = 0;
    virtual void chooseImportSources(const std::string& startDir, std::function<void(std::vector<std::filesystem::path>)> done) = 0;
    using PlayerExitStatus = std::function<std::optional<int>()>;
    virtual void openProjectStudio(const std::filesystem::path& executable, const std::string& project) = 0;
    virtual std::filesystem::path placePlayer() { return {}; }
    virtual PlayerExitStatus launchPlacePlayer(const std::filesystem::path&,const std::vector<std::string>&) { return {}; }
    virtual PlayerExitStatus launchGamePlayer(const std::vector<std::string>& args) = 0;
    virtual void revealInFileManager(const std::filesystem::path& path, bool openFolder) = 0;
    // Per-user cache folder (asset thumbnails) and the last opened project (reopened on the next launch).
    virtual std::filesystem::path legacyEditorSettingsDir() { return {}; }
    virtual std::filesystem::path cacheDir() = 0;
    virtual void rememberLastProject(const std::string& dir) = 0;
    // Window requests from the UI: studio.windowOpen / windowClose / windowTitle / windowDrag / windowZoom.
    // Returns the result (throws on bad input). A shell without floating windows answers {opened:false}.
    virtual Json windowRequest(const std::string& method, const Json& params) = 0;
    // Floating panel windows are open (they follow the main window's selection through selection.changed).
    virtual bool hasFloatingWindows() { return false; }
    // Optional decoder for image formats stb_image does not read (macOS: TIFF, WebP through ImageIO).
    virtual bool decodeImage(const std::filesystem::path& file, int& width, int& height, std::vector<uint8_t>& rgba) {
        (void)file; (void)width; (void)height; (void)rgba; return false;
    }
    virtual void log(const std::string& message) = 0;
};

// Pointer / keyboard input of the Scene view in a shell-neutral form (Unity Scene view mapping, see sceneInput*).
struct StudioSceneMods { bool shift = false, ctrl = false, alt = false, command = false; }; // command: Cmd on macOS, Ctrl on Windows
enum class StudioSceneKey { Other, A, D, E, F, Q, R, S, V, W, Left, Right, Up, Down, Home, Delete, Escape, BracketLeft, BracketRight, B, C, G, H, I, J, K, L, M, N, O, P, T, U, X, Y, Z };

class StudioBuildingPanelPreview;
class StudioHost {
public:
    StudioHost(StudioHostPlatform& platform, const std::string& engineRoot, bool htmlComposite);
    ~StudioHost();
    StudioSession& session() { return *session_; }
    StudioScene* scene() { return preview_.get(); }
    // Runs fn on the Scene render thread between its frames and waits (inline when there is none yet).
    // Shells use it for Scene surface changes, e.g. resizing the drawable.
    void runOnSceneThread(const std::function<void()>& fn) { if (renderThread_) renderThread_->invoke(fn); else fn(); }
    // Trusted native host API, UI-thread calls only. No JSON bridge yet.
    // Source is the authored map or a bounded saved map in the open project.
    // No caller-supplied loader, arbitrary filesystem root, or JSON owner.
    using PreviewId=StudioPreviewRenderer::Id;
    using PreviewCamera=StudioPreviewRenderer::Camera;
    PreviewId openPreviewSession(PreviewId owner,const PreviewCamera& camera,const std::string& relativeMap={});
    // Re-read a saved alternate map explicitly; current-map sessions follow
    // authored document revisions. Neither operation changes Workspace::map.
    void reloadPreviewSession(PreviewId owner,PreviewId session);
    void updatePreviewSession(PreviewId owner,PreviewId session,const PreviewCamera& camera);
    std::optional<PreviewId> submitPreviewFrame(PreviewId owner,PreviewId session,int width,int height);
    std::vector<StudioPreviewRenderer::Output> pollPreviewFrames(PreviewId owner);
    Json pickPreviewFrame(PreviewId owner,PreviewId session,PreviewId ticket,PreviewId generation,double u,double v);
    void closePreviewSession(PreviewId owner,PreviewId session);
    void closePreviewOwner(PreviewId owner);
    // Separate dedicated FX drawable; both GPU Scenes have the same owner
    // thread, but independent devices/swapchains and camera lifetimes.
    bool humanPick(StudioSurface surface,double x,double y,double w,double h);
    void humanOrbit(StudioSurface surface,double dx,double dy);
    void humanZoom(StudioSurface surface,double amount);
    void natureClick(double x,double y,double width,double height);
    void fxPointerSample(StudioSurface surface,unsigned buttons,double dx,double dy,double wheel);
    bool projectLoading() const { return projectLoading_; }
    bool htmlComposite() const { return htmlComposite_; }

    // Frame tick (~60 Hz) from the shell's timer.
    void tick();
    // A bridge message from a trusted web view (JSON text, at most 1 MB).
    void handleMessage(const std::string& json,StudioPreviewWebOwners::View sender=0,bool senderFocused=false);
    // Shell calls before native WebView navigation, destruction or redock.
    void closePreviewWebView(StudioPreviewWebOwners::View sender);
    // Native package loader integration seam, UI thread only. Reserve before
    // exposing the dedicated view to script; grant only after installed-package
    // verification and host policy. Never register the trusted shell here.
    void reservePreviewPackageView(StudioPreviewWebOwners::View sender);
    void authorizePreviewPackageView(StudioPreviewWebOwners::View sender,StudioPreviewPackageScopes::Grant grant);
    void forgetDestroyedPreviewPackageView(StudioPreviewWebOwners::View sender);
    // Native loader entry only; not a browser or MCP method.
    void openPreviewPackageWindow(const StudioPreviewPackageScopes::Grant& grant,const std::string& verifiedBody);
    Json openInstalledPreviewPackage(const Json& params);
    void handlePackagePreviewMessage(const std::string& json,StudioPreviewWebOwners::View sender,
                                     const std::function<void(const Json&)>& reply,bool senderFocused=false);
    // The main web view finished loading: the --project / last project opens now (the UI can show the splash).
    void webReady();
    void setPendingProject(const std::string& path) { pendingProject_ = path; }
    void openProject(const std::string& path, int64_t requestId);
    // Before the main window closes or the app quits. False: keep it open.
    bool confirmClose();
    // Closing the main window or quitting: asks about a running build first (issue #372), then confirmClose().
    bool confirmWindowClose();
    void cancelWizardDictation() { wizardDictation_.cancel(); }
    void shutdown();

    // Events to every web view (window.__aiverseReceive).
    void sendEvent(const std::string& event, const std::string& message);
    void sendEventPayload(const std::string& event, const Json& payload);
    void sendReply(const Json& reply);

    // Scene view operations (coordinates in view points, origin top-left).
    void orbit(double dx, double dy);
    void zoom(double amount);
    void look(double dx, double dy);
    void pan(double dx, double dy);
    void moveCamera(double right, double up, double forward);
    void focusSelection();
    // Collaborative session (C5): publish this view, draw other participants, follow one participant's camera.
    void pumpCollabPresence();
    Json collabFollow(const Json& params);
    std::chrono::steady_clock::time_point lastCollabPresence_{};
    std::string collabPeersKey_;
    uint32_t collabFollowActor_=0;
    uint64_t collabFilesRevision_=0;
    std::string collabFollowCamera_;
    void focusLiveSelection();
    void resetView();
    void frameAll();
    void setPivotSnap(bool on);
    void setTool(int tool);
    int tool();
    bool gizmoAt(double x, double y, double w, double h);
    bool moveBegin(double x, double y, double w, double h);
    void moveUpdate(double x, double y, double w, double h, bool invertSnap);
    void moveEnd();
    void marquee(double ax, double ay, double bx, double by, double w, double h);
    void marqueeEnd(double ax, double ay, double bx, double by, double w, double h, const std::string& mode);
    void hover(double x, double y, double w, double h); // x < 0: left the view
    void select(double x, double y, double w, double h, const std::string& mode);
    void selectionAction(const std::string& method);
    bool scenePickerArmed() const { return !scenePickerToken_.empty(); }
    bool brushArmed() const;
    bool resolveBrushPoint(double x,double y,double w,double h,render::float3& at,std::string* error=nullptr,std::string* planetBody=nullptr,double* elevation=nullptr);
    bool updateBrushCursor(double x, double y, double w, double h);
    void brushAdjust(double factor, bool disarm);
    bool splineDrag(int phase, double x, double y, double w, double h);
    bool worldProcessDrag(int phase, double x, double y, double w, double h, bool symmetric = false, bool snap = false);
    bool terrainStroke(int phase, double x, double y, double w, double h, bool shift = false);
    bool placeAsset(const std::string& asset, double x, double y, double w, double h);
    bool placeType(const std::string& type, double x, double y, double w, double h);
    // Files dropped from the file manager on the Assets panel (folder: the panel's drop target).
    void importDroppedFiles(const std::vector<std::filesystem::path>& files, const std::string& folder);

    // Shell-neutral Scene input: a shell that does not map events itself (Windows) forwards them here.
    // button 0 left, 1 right, 2 middle. phase 0 press, 1 drag/move, 2 release. Deltas in points.
    void sceneMouse(int phase, int button, double x, double y, double dx, double dy, double w, double h, StudioSceneMods mods);
    void cancelScenePointer();
    void sceneTouch(const StudioNavigationTouch& touch);
    void sceneMagnify(double magnification);
    void sceneWheel(double amount);
    void sceneCameraPointer(int button,double dx,double dy,StudioSceneMods mods,bool hand=false,bool globe=false);
    // True when handled. rightHeld: flythrough (WASD/QE fly while RMB is held).
    bool sceneKey(StudioSceneKey key, bool down, StudioSceneMods mods, unsigned buttons, bool repeat=false, bool edgeOnly=false);

    // Game view.
    void gameEvent(const platform::Event& event);
    void gameSuspend() { if (game_) game_->suspend(); }
    // A native view went back to the main window (its floating window closed): hidden until the UI reports its rect.
    void surfaceDetached(StudioSurface surface);
    void startGame(const StudioGameLaunch& plan);
    Json panelInventory_;
    uint64_t uiAutomationRequest_=0; // editor_ui request counter
    Json uiAutomationReport_;         // latest editor_ui outcome, filled by the owning WebView
    Json shaderGraphReport_;          // latest shader_graph_preview outcome (shader_graph_preview_status)
    // editor_ui and the agent tools that a panel performs (fx_preview, material_preview, ...): send one
    // ui.automation request; the owning WebView reports the outcome for editor_ui_state.
    Json requestUiAutomation(Json command,const std::string& summary);
    void registerEditorToolPorts();   // tools the removed ImGui editor served (docs/agents/mcp-coverage.md)
    void stopGame();
    Json gameState(bool includeScriptErrors = false);

private:
    // The render thread owns the Scene and its GPU resources: every Scene call from the UI thread runs
    // there and waits for its result (inline before the thread exists).
    template <class F> auto onScene(F&& fn) -> decltype(fn()) {
        if (!renderThread_) return fn();
        return renderThread_->invoke(std::forward<F>(fn));
    }
    // Inputs of one map frame, snapshotted on the UI thread for the render thread.
    struct FrameInputs {
        int width = 0, height = 0;
        std::shared_ptr<const editor::MapDoc> map;
        std::shared_ptr<const StudioSceneDocument> document;
        std::shared_ptr<const StudioHierarchyFrame> hierarchy;
        std::shared_ptr<const Json> rules;
        std::shared_ptr<const game::TerrainLook> planetLook;
        bool brushArmed=false,editBaseTerrain=false;
        render::PrismaQuality postQuality=render::PrismaQuality::High;
        bool postVisible=true;
        std::shared_ptr<const Json> gamePost;
        char regionBorderLetter=0;
        int erosionHighlight=-2;
        bool fps = false;
        bool preloadOnly = false;
        std::string selected, project, hover, geometryFile;
        float levelHeight = 1.5f;
        std::set<std::string> selection, hidden, locked;
        std::shared_ptr<const StudioScene::FieldOutlines> outlines;
        std::shared_ptr<const StudioScene::HeatmapTiles> heatmap;
        std::shared_ptr<const world::NaturePresentationFrame> nature;
        StudioNatureLayers natureLayers;
        StudioWindState wind;
    };
    // Results of the last finished Scene frame, consumed by the UI thread.
    struct FrameOutputs {
        std::string error, lightingStatus;
        bool preloadOnly = false;
        StudioScene::LoadProgress load;
        StudioScene::CameraState camera;
        std::vector<std::string> thumbnails; // Assets panel model thumbnails finished since the last frame
        uint32_t drawCalls = 0;
        Json spectraStatus; // StudioScene::spectraSceneStatus(); null when the frame did not render
    };
    void tickAnimationPreview(StudioSurface surface);
    void tickCharacterPreview(StudioSurface surface);
    StudioScene* activeHumanRenderer();
    std::map<StudioSurface,StudioPreviewInput> fxInputs_;
    void fxCameraOrbit(StudioSurface surface,double dx,double dy);
    void fxCameraZoom(StudioSurface surface,double wheel);
    void tickAssetPreview(StudioSurface surface);
    void ensureScene();
    void ensurePreviewRenderer();
    bool retirePreviewRenderer();
    void schedulePreviewService();
    bool handlePreviewBridge(const Json& req,StudioPreviewWebOwners::View sender,
                             const std::function<void(const Json&)>& reply={},bool senderFocused=false);
    Json runPreviewAgent(uint64_t connection,const Json& params);
    Json dispatchPreviewOperation(PreviewId owner,PreviewId session,const std::string& action,const Json& params,bool web,bool allowInputPick=false,bool senderFocused=false);
    static PreviewId previewAgentOwner(uint64_t connection);
    void reapPreviewProjects();
    uint64_t previewProjectLifetime_=0;
    struct PreviewBinding {
        PreviewId owner;
        PreviewCamera camera;
        std::string relativeMap;
        StudioPreviewRenderer::Snapshot source;
        std::string extensionWidget;
        std::chrono::steady_clock::time_point lastWebSubmit{};
        StudioPreviewInput input{};
        bool nativePadSource=false;
    };
    StudioPreviewRenderer::Snapshot capturePreviewSnapshot(const std::string& relativeMap={});
    PreviewBinding& requirePreviewBinding(PreviewId owner,PreviewId session);
    void refreshPreviewBinding(PreviewId id,PreviewBinding& binding,bool reload=false);
    Json textureGraphGpu(editor::Workspace& ws,const Json& params);
    void tickTextureGraph(const std::string& project);
    void tickFx();                     // UI thread: independent native FX surface
    void tickScene(bool preloadOnly = false); // UI thread: snapshot inputs, kick the render thread, publish results
    void renderSceneFrame();           // render thread: one map frame
    void publishSceneFrame(const FrameOutputs& out);
    void failScene(const std::string& message);
    Json request(const char* method, Json params);
    void sendLoading(const std::string& phase, const std::string& message, int done, int total);
    void sendProjectSplash(const std::string& path);
    void sendProjectCancelled(int64_t requestId);
    void sendError(const Json& id, const std::string& message);
    void rebuildOverlay();
    void publishCamera(const StudioScene::CameraState& camera);
    void tickGame();
    void tickSceneGamepad();
    void restartGame();
    void pollScriptChanges();
    bool restartOnScriptChange_ = true;
    double nextScriptPoll_ = 0;
    std::string scriptWatchProject_;
    std::map<std::string,std::filesystem::file_time_type> scriptStamps_;
    void tickAgentScreenshot();
    void pollAgentRequests();
    Json assetThumbnail(const std::string& path);
    Json viewportInput(const Json& input);
    bool applySceneNavigation(StudioSceneNavigationInput::Sample sample);
    bool applySceneNavigationActions(const StudioSceneNavigationInput::Actions& actions);
    StudioSceneNavigationInput sceneNavigation_;
    StudioSceneEditInput sceneEditInput_;
    StudioSceneShortcutInput sceneShortcuts_;
    bool reconcileSceneCapture(); // false after invalidating an outstanding gesture
    std::string sceneEditEpoch_,sceneEditRevision_;
    std::string transformDragScope_; // native document identity and revision at capture
    std::vector<std::string> transformDragSelection_,sceneEditSelection_;
    bool transformSelectionCurrent() const;
    bool sceneCaptureActive()const{return sceneEditInput_.held()||!transformDragScope_.empty();}
    void reconcileGameInputFocus();
    bool gameInputFocused_=false;
    StudioSceneCaptureGeneration sceneInputGeneration_;
    void expireSceneInputLease();
    double scenePadTime_=0;
    int scenePadIndex_=-1;
    int studioNativePadIndex_=-1;
    double studioNativePadPolled_=-1;
    StudioNavigationPad studioNativePad_{};
    PreviewId nativePadPreview_=0;
    int nativePadPreviewIndex_=-1;
    void refreshStudioNativePad();
    StudioNavigationPad nativePreviewPad(PreviewId session,bool senderFocused,bool& resetPad);
    void releaseNativePreviewPad(PreviewId session=0);
    Json dispatchSpectraPreview(const Json& params);
    uint64_t spectraDispatchSequence_=0,spectraDispatchFailed_=0;
    uint64_t packageProjectEpoch_=0;
    Json localPlayOperation(const std::string& method, const Json& params, Json& reviewSlot);
    void clearPlayReviews();
    Json runSpectraPreview(const Json& params); // shared HTML5 / authenticated MCP bridge
    void cancelSpectraCapture(); // invalidate callback state before dropping ownership
    Json captureSpectraFrame(const Json& params); // bounded asynchronous native GPU readback
    void applyViewport(const Json& params);
    bool handleHostMethod(const Json& req,StudioPreviewWebOwners::View sender=0,bool senderFocused=false); // methods the host answers itself; false: StudioSession's
    void afterSessionReply(const Json& req, const Json& reply);
    // Image helpers (stb): read any image the platform or stb can decode, scale to fit, encode as a data URL.
    bool readImage(const std::filesystem::path& file, int& w, int& h, std::vector<uint8_t>& rgba);
    std::string imageDataUrl(const std::filesystem::path& file, int maxSide, bool jpeg);

    struct LaunchedPlayer {
        std::string project,mode;
        StudioHostPlatform::PlayerExitStatus exitStatus;
    };
    std::vector<LaunchedPlayer> launchedPlayers_;
    StudioPlaceGroup placeGroup_;
    double nextPlayerCheck_=0;
    StudioHostPlatform& platform_;
    std::string engineRoot_;
    bool htmlComposite_ = false;
    std::unique_ptr<StudioSession> session_;
    std::mutex animationEditorMutex_;
    std::array<Json,2> animationEditors_;
    // Separate GPU owner. One outstanding camera request; no main Scene
    // access and no UI-thread GPU readback during orbit.
    struct BuildingPreviewJob {Json id;uint64_t token;float yaw,pitch,zoom,panX,panY;};
    std::unique_ptr<StudioRenderThread> buildingPreviewThread_;
    std::unique_ptr<StudioBuildingPanelPreview> buildingPanelPreview_;
    std::mutex buildingPreviewMutex_;
    std::optional<BuildingPreviewJob> buildingPreviewJob_;
    std::optional<Json> buildingPreviewReply_;
    uint64_t buildingPreviewToken_=0;
    bool buildingPreviewPending_=false,buildingPreviewActive_=false;
    void retireBuildingPanelPreview();
    void renderBuildingPanelFrame();
    void publishBuildingPanelFrame();
    Json buildingPanelFrame(const BuildingPreviewJob& job);
    std::unique_ptr<StudioScene> preview_;             // created, used and destroyed on renderThread_
    struct AssetSurface {
        std::string error;
        NativeViewportPlacement placement;
        std::unique_ptr<StudioScene> renderer;
    } materialSurface_, shaderSurface_, facialRigSurface_, characterSurface_, appearanceSurface_, animationGraphSurface_, animationRigSurface_, attachmentSurface_, sourceModelSurface_, importedClipSurface_, lensSurface_, lightingSurface_, effectFileSurface_, gpuEmitterSurface_, natureSurface_;
    std::string effectFileProject_, gpuEmitterProject_;
    std::unique_ptr<game::GameLights> weatherLights_;
    double weatherStart_=0;
    PreviewDayLighting weatherDay_;
    std::string weatherEpoch_;
    std::string attachmentProject_, sourceModelProject_, importedClipProject_, lensProject_;
    AssetSurface& assetSurface(StudioSurface surface);
    std::unique_ptr<StudioScene> fxPreview_;           // separate GPU drawable + isolated camera; same owner render thread
    std::unique_ptr<StudioRenderThread> renderThread_;
    std::unique_ptr<StudioPreviewRenderer> previewRenderer_; // same render owner, no drawable
    std::atomic<bool> previewNeedsService_{false};
    std::map<PreviewId,PreviewBinding> previewBindings_; // UI thread only
    StudioPreviewWebOwners previewWebOwners_;
    StudioPreviewPackageScopes previewPackageScopes_;
    StudioPanelInputOwners panelInputOwners_; // 2D Studio Web panels, one InputFlow per viewport
    StudioMarkupPanelInput gameMarkupDrawing_,sceneMarkupDrawing_;
    bool panelInputProfileLoaded_=false;
    bool textureGraphWork_=false;
    std::string textureGraphScope_,textureGraphError_;
    std::mutex renderIoMutex_;                         // guards renderInputs_ / renderOutputs_
    StudioNatureLayers natureLayers_;
    std::optional<StudioSceneDocument> erosionHighlightDocument_;
    int erosionHighlight_=-2; // -2 none, -1 all, otherwise a document-scoped zone index
    double nextNatureSample_=0;
    std::shared_ptr<const StudioScene::FieldOutlines> outlines_;
    std::shared_ptr<const StudioScene::HeatmapTiles> heatmap_;
    std::shared_ptr<const world::NaturePresentationFrame> natureFrame_;
    FrameInputs renderInputs_;
    FrameOutputs renderOutputs_;
    bool renderOutputsFresh_ = false;
    std::shared_ptr<const editor::MapDoc> mapSnapshot_;
    std::shared_ptr<const StudioSceneDocument> mapSnapshotDocument_;
    std::shared_ptr<const Json> rulesSnapshot_;
    std::shared_ptr<const game::TerrainLook> planetLookSnapshot_;
    Json planetManifestTerrain_;
    std::string rulesSnapshotProject_;
    size_t rulesSnapshotHash_ = 0;
    double nextMapSnapshot_ = 0, nextRulesCheck_ = 0;
    std::shared_ptr<StudioNaturePreview> naturePreview_,liveNatureView_;
    bool natureShowsGame_=false;
    bool natureRendererHierarchical_=true;
    std::string natureRendererGeometry_="auto";
    uint64_t liveNatureEpoch_=0;
    const auto& displayedNature() const { return natureShowsGame_?liveNatureView_:naturePreview_; }
    render::PrismaQuality postQuality_=render::PrismaQuality::High;
    bool postInScene_=true;
    bool gamePostOverride_=false;
    std::shared_ptr<const Json> gamePostSnapshot_;
    std::unique_ptr<StudioGameSurface> game_;
    StudioTelemetry deviceTelemetry_;   // Device Telemetry window: collection server reader (StudioTelemetry.h)
    struct GameMarkupPreview {
        std::string lease,id,text,png;
        StudioMarkupInspectorGate inspectGate{};
        StudioMarkupReviewedDraft<Json> objectReview{};
        std::vector<std::string> scrubTerms{};
    };
    std::optional<GameMarkupPreview> gameMarkupPreview_;
    std::uint64_t gameMarkupPreviewSerial_=0,gameMarkupObjectReviewSerial_=0;
    StudioMarkupAgentReview markupAgentReview_,markupRecheckReview_,markupFreshArmReview_,markupRetentionReview_;
    StudioMarkupFreshRecheck markupFreshRecheck_;
    std::string saveFreshMarkupReceipt(StudioPreviewWebOwners::View sender,bool focused,const std::string& surface,
        const GameMarkupPreview& preview,markup::FrameKey key,const std::string& captureId);
    bool markupAgentConfirming_=false;
#if !defined(NDEBUG)
    std::optional<std::string> gameMarkupLaunchHash_;
    std::string gameMarkupLaunchProject_;
    std::optional<livepatch::Scope> gameMarkupScope_;
    StudioPreviewWebOwners::View gameMarkupOwner_=0;
    bool gameMarkupConfirming_=false;
    StudioMarkupFrameDelivery gameMarkupDelivery_;
    struct MarkupOutcomeArchive {
        std::string project,lease,buildSha,projectHash,feedbackId,text,png;
        markup::FrameKey before{};
        std::uint64_t tick=0;
        std::vector<std::string> scrubTerms;
        std::string finalPng{},finalReviewId{};
        markup::FrameKey finalReviewFrame{};
    };
    std::optional<MarkupOutcomeArchive> gameMarkupOutcomeArchive_;
#endif
    struct SceneMarkupSession {
        StudioSceneDocument document;
        std::string lease;
        double acquisitionDeadline=0,leaseDeadline=0;
        std::shared_ptr<SceneMarkupReadback> readback;
        std::optional<SceneMarkupFrame> frame;
        std::optional<GameMarkupPreview> preview;
        SceneMarkupSelection selection;
#if !defined(NDEBUG)
        std::optional<markup::PixelOwnership> ownership{};
#endif
    };
    std::optional<SceneMarkupSession> sceneMarkup_;
    std::uint64_t sceneMarkupSerial_=0;
    std::string sceneMarkupError_;
    void closeSceneMarkup();
    void pollSceneMarkup();
    Json sceneMarkupCommand(const Json& params,StudioPreviewWebOwners::View sender,bool senderFocused);
    Json playReview_;
    Json agentPlayReview_;
    NativeViewportPlacement placement_{}, gamePlacement_{}, fxPlacement_{};
    // Independent native FX drawable/swapchain: no Scene surface reparent,
    // no camera hijack. Both run on the existing native render owner thread.
    bool fxSurfaceVisible_=false;
    double gameFrameTime_ = 0;
    struct AgentShot { std::string png; int w = 0, h = 0; std::atomic<bool> done{false}; };
    std::shared_ptr<AgentShot> lensShot_;
    int64_t lensCameraId_ = 0;
    double lensCaptureStarted_ = 0;
    void captureLensFrame(int64_t cameraId);
    void finishLensCapture();
    double sceneShotDeadline_=0;
    std::shared_ptr<const StudioSceneDocument> renderedSceneDocument_; // render thread
    double windowShotDeadline_=0;
    double gameShotDeadline_=0;
    uint64_t gameShotEpoch_=0;
    double natureShotDeadline_=0;
    std::weak_ptr<StudioNaturePreview> natureShotSource_;
    std::shared_ptr<AgentShot> agentShot_; // agent view_screenshot capture on its way
    struct FxShot {
        uint64_t id=0;
        bool cancelled=false;
        std::mutex mutex; // capture callback may run on GPU completion thread
        bool done=false;
        int width=0,height=0;
        std::string jpeg,error;
        Json provenance=Json::object(); // immutable at native render-owner capture scheduling
    };
    std::shared_ptr<FxShot> fxShot_; // one bounded in-flight FX capture per host
    double fxShotStartedAt_=0;
    uint64_t nextFxShotId_=1;
    uint64_t wizardArtRequest_ = 0;
    StudioWizardDictation wizardDictation_;
    bool wizardCreating_ = false;
    bool portJobActive_=false;
    std::string importedProject_;
    bool readyEmitted_ = false, projectLoading_ = false, loadingShown_ = false, surfaceSnap_ = false;
    bool closeAfterBuild_ = false; // "Wait and close" (issue #372): close the window once the running build ends
    bool showSceneBake_=true;
    bool atlasPreviewBusy_=false;
    std::shared_ptr<StudioLightBakeFiles> bakeFiles_;
    StudioLightBakeJob bakeJob_;
    std::optional<bake::CapturedBake> pendingBake_;
    std::string bakeEpoch_,bakeMessage_;
    uint64_t bakeRevision_=0;
    Json natureCommand(const Json& params,bool showcase=false);
    void tickNaturePreview();
    void tickLightBake();
    bool bakeFailed_=false;
    Json lightBakeJob(const Json& params,const Json& settings = {});
    Json linkedLightBake(const std::string& name,const Json& params);
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true); // background completions after shutdown
    double nextGizmoPoll_ = 0, nextAgentPoll_ = 0, lastSceneFrame_ = 0, sceneFrameMs_ = 0;
    uint64_t sceneFrameCount_ = 0;
    struct SceneFrameSample { float cpuMs; uint32_t draws; double simulationMs; };
    std::deque<SceneFrameSample> frameHistory_;
    double simulationMsSinceSceneFrame_ = 0;
    std::vector<StudioScene::OverlayShape> extShapes_;
    uint64_t buildingGraphOverlayScene_=0;
    uint32_t buildingGraphOverlayLayers_=1;
    Json splineCache_;
    std::string splineDrag_, lastActionCaption_, hoverId_, pendingProject_;
    // Scene-only drag scratch. Source of truth remains MapDoc; commit once
    // on pointer release via the existing StudioSession Undoable RPC.
    struct WorldProcessDrag {
        bool active=false;
        std::uint8_t mode=0;
        std::string owner,component,key,targetType,previewTarget,label;
        render::float3 previewPoint{};
        float baseline=1.f,value=0.f,valueZ=0.f;
        bool symmetric=false;
        bool snap=false;
        bool neighborSnap=false;
        std::string snapTarget;
        render::float3 snapGuideA{},snapGuideB{};
        bool valid=false;
    } wpDrag_;
    // Repeated clicks at overlapping handles cycle through stable candidates.
    std::string wpHitOwner_;
    double wpHitX_=0,wpHitY_=0;
    std::size_t wpHitOrdinal_=0;
    Json wpNumericPreview_;
    void finishScenePick(Json result);
    void roadPick(double x, double y, double w, double h, bool chain);
    bool pickingRoad_ = false;
    std::string roadOrigin_;
    Json roadScope_;
    std::string scenePickerToken_;
    bool pickingArea_=false;
    Json areaScope_;
    std::optional<StudioMapCell> areaOrigin_;
    void updateAreaPick(int phase,double x,double y,double w,double h);
    Json forestPlantArm_; // one-shot, bound to project/map/revision
    StudioWorldProcessLiveOptions wpLiveOptions_;
    double wpLiveRefresh_=0;
    Json wpLiveSnapshot_;
    Json wpForestRenderSnapshot_; // native-only; never returned by browser or MCP
    std::string wpLivePlanetProject_,wpLivePlanetMapPath_;
    uint64_t wpLivePlanetRevision_=0;
    bool worldProcessPlanetMapCurrent() const;
    std::string worldProcessSceneBody();
    std::optional<StudioForestCameraFocus> worldProcessForestCamera();
    Json sampleWorldProcessLive();
    Json planetSceneBodyRequest(const Json& params);
    Json planetForestLiveRequest();
    Json sceneViewAgentRequest(const std::string& name,const Json& params);
    std::int64_t wpPreviewRevision_=-1;
    std::string wpPreviewOwner_;
    std::string wpPreviewSelection_;
    bool wpCustomPivot_=false;
    render::float3 wpGroupPivot_{};
    std::vector<std::string> wpPivotSelection_;
    unsigned lightingStatusTicks_ = 0;
    int lastLoadDone_ = -1, lastLoadTotal_ = -1;
    double lastCameraYaw_ = 0, lastCameraPitch_ = 0, lastCameraDistance_ = 0;
    bool lastCameraOrtho_ = false, cameraSent_ = false;
    // sceneMouse state (shells that use the neutral mapping)
    struct { double pressX = 0, pressY = 0; bool dragged = false, move = false, stroke = false, spline = false, worldProcess = false, forest = false, playerStart = false, marquee = false, active = false; } mouse_;
    double lastHoverTime_ = 0;
};

} // namespace aiverse::studio
