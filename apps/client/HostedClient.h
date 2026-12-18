// The shared game client hosted inside a native application surface: the same GameClient as AiverseGame (menus /
// meta screens of ui/main.lua, view scripts, script UI, mapClick input, audio, pause screen), rendered
// into the window's offscreen target. While the host calls into the client it sets
// platform::setHostedView (size / scale / safe area / content root of the device screen) and
// restores the editor's ImGui context afterwards. Events of the editor window are mapped into the
// device screen (logical points) and forwarded: pointer events inside it (or captured by a press
// inside), keys while the Game window has focus. On a touch device profile the left button is a finger.
#pragma once
#include <memory>
#include <functional>
#include <optional>
#include <vector>
#include <cstdint>
#include <string>
#include "engine/gfx/Gfx.h"
#include "engine/render/RenderDeviceLifetime.h"
#include "engine/platform/Platform.h"
#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
#include "engine/markup/MarkupUiCoverage.h"
#endif

namespace aiverse { class Simulation; class Json; struct Command; }
namespace aiverse::graph_telemetry { class History; }
namespace aiverse::client { class GameClient; }
namespace aiverse::compute { class ComputeRuntime; }
namespace aiverse::render { enum class PrismaQuality; }
namespace aiverse::game { class ViewScripts; }
namespace aiverse::markup { class OpaqueMetadataReadback; }
namespace aiverse::livepatch { class Adapter; }
namespace aiverse::studio { class StudioGameSurface; }

namespace aiverse::client {

class HostedClient {
public:
    HostedClient();
    ~HostedClient();
    // projectDir: content root; engineAssets: folder with the engine's assets ("engine/..." paths)
    void start(gfx::Device& dev, const std::string& projectDir, const std::string& engineAssets,
               render::RenderDeviceLifetime::Lease deviceLease={}, std::optional<size_t> initialMap={}, std::optional<uint8_t> localSeat={});
    void stop();
    // "Play from here": the first match camera (see GameClient::setStartCamera); call after start().
    void setStartCamera(float x, float z, float distance, float pitchDeg, float yawDeg);
    // A stopped hosted client may still own GPU handles referenced by a
    // submitted editor frame. Retire its GPU allocations only when the
    // backend confirms that frame's GPU fence. Never guess CPU frame age.
    size_t collectGpuRetirements();
    // Caller has explicitly synchronized *all* previously submitted GPU
    // work and is outside any render pass. Used at host teardown/pressure.
    size_t drainAfterGpuIdle();
    // Terminal device loss: never invoke deferred GameClient::shutdown with
    // a destroyed graphics device. Intentionally keep abandoned C++ owners
    // inert until process exit (no GPU destroy and no destructor callbacks).
    size_t abandonOnDeviceLoss();
    // Non-mutating owner-thread preflight for full host teardown.
    bool canShutdown() const noexcept;
    struct RetirementDiagnostics { size_t pending=0,busy=0,quarantined=0,staleEpoch=0; };
    RetirementDiagnostics retirementDiagnostics() const noexcept;
    size_t pendingRetiredClients() const { return retired_.size(); }
    bool active() const { return client_ != nullptr; }
    bool loading() const;
    float progress() const;   // 0..1 while loading
    // One frame into color / depth (w x h pixels) showing a screen of pointsW x pointsH logical points.
    // While loading it runs the next init step instead (the window shows the progress).
    void frame(double dt, gfx::TextureHandle color, gfx::TextureHandle depth, int w, int h, float pointsW, float pointsH,
               bool touch, const platform::Insets& safe);
    // Where the screen is in the editor window (points) and how many editor points one screen point
    // takes; focused: the Game window has keyboard focus.
    void place(float x, float y, float k, bool focused);  // emits synthetic hosted focus edges
    void event(const platform::Event& e);
    void suspendInput(); // Game tab hidden: cancel held keys/touches even without a GameWindow draw
    bool quitRequested() const { return view_.quitRequested; }
    bool capturing() const { return captured_; }
    Simulation* simulation();
    compute::ComputeRuntime* computeRuntime() const;   // the match's CPU/GPU selection (GameClient), null before
    const game::ViewScripts* viewScripts() const;
    Json assetResidencyReport() const;
    Json staticGeometryReport() const;
    Json prismaFrameReports() const;
    void setPostQuality(render::PrismaQuality quality);
    bool inMatch() const;
    // Agent tools of the editor host (Studio MCP): the local player slot, player-like commands on a
    // controllable local match, and presentation-only reads of the match's shared owners.
    uint8_t humanSlot() const;
    bool submitCommand(const Command& command);
    Json animationGraphSnapshot(uint64_t entityKey,uint64_t epoch,graph_telemetry::History* history) const;
    Json animationGraphProfile(uint64_t entityKey,uint64_t epoch,const std::string& action);
    Json particleStats() const;
    // Forward editor-authored cave SDF into the SAME GameClient used by Play.
    // Visual only; game collision and navigation are separate owners.
    bool updateCavernsVisual(const Json& authored);

    std::optional<size_t> currentMapIndex() const;
    std::string errorText() const;
    bool canControl() const;
    bool canDebug() const;
    bool uiReadsScreen() const; // keep linear UI compositing readable after a temporary capture
#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
    // Debug-only redraw through the existing serialized-state checked presentation path.
    bool canRefreshMarkupPresentation();
    bool refreshMarkupPresentation(std::uint64_t epoch,int w,int h,float pointsW,float pointsH,bool touch,const platform::Insets& safe);
    bool requestMarkupOpaque(std::uint64_t epoch);
    std::shared_ptr<markup::OpaqueMetadataReadback> takeMarkupOpaque();
    std::optional<markup::UiCoverage> takeMarkupUiCoverage();
#endif
    bool paused() const;
    bool canStep() const;
    bool setPaused(bool paused);
    double simulationSpeed() const;
    bool setSpeed(double speed);
    bool checkpoint(bool restore);
    bool stepOnce();

private:
    friend class aiverse::studio::StudioGameSurface;
#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
    bool studioObjectPatchLocked() const noexcept;
    bool studioObjectPatchBarrier();
    bool withStudioObjectPatch(const std::function<bool()>& operation);
    std::unique_ptr<livepatch::Adapter> acquireStudioObjectPatch();
    bool releaseStudioObjectPatch();
#endif
    struct Scope;
    static constexpr int kSteps = 6;   // GameClient::kInitSteps
    std::unique_ptr<client::GameClient> client_;
    struct RetiredClient {
        std::unique_ptr<client::GameClient> client;
        platform::HostedView view;
        gfx::Device* device = nullptr;
        render::RenderDeviceLifetime::Lease epoch;
        uint64_t completionToken = 0; // zero means quarantine until GPU idle
        bool initialized = false;
        // Unknown partial shutdown is not safe to retry or destroy.
        bool shutdownFailed = false;
    };
    std::vector<RetiredClient> retired_;
    platform::HostedView view_;
    gfx::Device* dev_ = nullptr;
    std::unique_ptr<render::RenderDeviceLifetime> ownedEpoch_;
    render::RenderDeviceLifetime::Lease epoch_;
    bool currentEpochValid() const noexcept;
    bool retiredEpochValid(const RetiredClient& item) const noexcept;
    int step_ = 0;
    std::optional<size_t> initialMap_;
    std::optional<uint8_t> initialSeat_;
    float x_ = 0, y_ = 0, k_ = 1;
    bool focused_ = false, captured_ = false;
    bool finger_ = false;   // touch profile: the left button is down as finger 1 (event)
};

} // namespace aiverse::client
