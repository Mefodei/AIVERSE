#pragma once
#include <deque>
#include <chrono>
#include "apps/studio-native/StudioMarkupCapture.h"
#include "apps/studio-native/StudioMarkupInspectorGate.h"
#include "engine/markup/MarkupSession.h"
#if !defined(NDEBUG)
#include "engine/markup/MarkupOpaqueCapture.h"
#include "apps/studio-native/StudioMarkupObjectOutcome.h"
#endif
#include "StudioPhysisFieldEdit.h"
#include "apps/actor/HostedActorClient.h"
#include "apps/client/HostedClient.h"
#include "apps/studio-native/StudioGameLaunch.h"
#include "engine/data/Json.h"
#include "apps/studio-native/StudioGameDevice.h"
#include "apps/studio-native/StudioRuntimeInspect.h"
#include "apps/studio-native/StudioWorldProcessDiagnostics.h"
#include "apps/studio-native/StudioWorldProcessLiveOptions.h"
#include "apps/studio-native/StudioForestCameraFocus.h"
#include "engine/render/graph/GraphGpuProfile.h"
#include "engine/render/graph/GraphWatch.h"
#include <map>

namespace aiverse::world { struct NaturePresentationFrame; }
namespace aiverse::livepatch { struct Scope; struct Barrier; }
namespace aiverse::studio {
// Independent native surface; the authoring Scene keeps its own device/epoch.
class StudioGameSurface final {
public:
    explicit StudioGameSurface(std::unique_ptr<gfx::Device> device);
    ~StudioGameSurface();
    void start(const StudioGameLaunch& plan,const std::string& engineAssets);
    void stop();
    void setDevice(const StudioGameDevice& device);
    void control(const std::string& action);
    void setSimulationSpeed(double speed);
    void frame(int width,int height,float pointsW,float pointsH,double dt,bool focused);
    void suspend();
    void event(const platform::Event& event);
    Json animationRuntimeStatus() const;
    Json playStatus() const;
    Json playerHistory(int64_t afterTick, const std::string& epoch) const;
    Json scriptLog(bool errorsOnly) const;
    Json state(bool includeScriptErrors = false) const;
    std::function<Json(uint64_t)> buildingGraphReader();
    std::function<Json(uint64_t)> buildingModuleReader();
    Json regions() const;
    // Agent tools that the removed ImGui editor served (play_units, play_command,
    // region_ownership_diagnostics, graph_*_owner_*). Shared logic lives in
    // apps/editor/core/SimTools and the engine graph telemetry owners.
    const StudioGameDevice& device() const { return profile_; }
    Json playUnits(const Json& params);
    Json playCommand(const Json& params);
    Json regionOwnershipDiagnostics() const;
    Json graphOwnerSnapshot(const Json& params);
    Json graphOwnerProfile(const Json& params);
    Json graphOwnerWatch(const Json& params);
    Json graphGpuProfile(const Json& params,const std::string& project);
    Json profile(const std::string& action,uint32_t steps);
    // Compute Profiler: where catalogued algorithms run (CPU / GPU twin), costs, switches; actions status, mode,
    // capture, stop (engine/compute/ComputeReport.h). Changing modes needs a controllable local match.
    Json computeProfile(const std::string& action,const std::string& twin,const std::string& mode,uint32_t frames);
    Json aiDataset(const std::string& epoch,uint32_t expectedTick) const;
    Json entities(int offset,int limit,const std::string& query,const StudioRuntimeInspect::GroupQuery& group);
    std::optional<render::float3> selectedEntityPosition() const;
    size_t selectEntities(const Json& docs,const Json& refs,const std::string& epoch);
    void selectEntity(const std::string& epoch,const std::string& ref,const std::string& mode);
    Json queryWorld(const editor::Workspace& ws,const Json& params,bool list);
    Json inspect(const std::string& epoch,const std::string& ref,const std::string& traceAction={},const Json& breakpoint={});
    Json editRuntime(const Json& params);
    // Keep play changes: where each map entity is now (index into the map's entities), or removed:true.
    Json mapEntityStates();
    Json ecologyState(const StudioWorldProcessLiveOptions& options={},const std::string& focusBody={},const std::optional<StudioForestCameraFocus>& camera={},Json* forestRender=nullptr);
    Json staticGeometryReport(const editor::Workspace& ws) const;
    void setPostQuality(render::PrismaQuality quality) { if (host_) host_->setPostQuality(quality); }
    Json prismaFrameReports() const { return host_ ? host_->prismaFrameReports() : Json::array(); }
    std::shared_ptr<const world::NaturePresentationFrame> natureFrame(float x,float z,float radius);
    Json physisFieldEdit(const editor::Workspace& ws,const Json& request,bool apply);
    const World* localPhysisWorld() const;
    bool active() const { return actor_ || host_->active(); }
    size_t retiredClients() const { return host_->pendingRetiredClients(); }
    const StudioGameDevice& deviceProfile() const { return profile_; }
    // Both agent screenshots and MARKUP share this drawable capture slot.
    bool captureNextFrame(gfx::Device::CaptureFn callback);
    // Native editor-owner API. A future annotation host must call end on
    // close; the pause remains owned until then, not merely until readback.
    bool beginMarkupCapture();
    bool refreshMarkupCapture(const std::string& serial,const std::string& tick);
    bool markupRefreshAvailable() const;
    bool endMarkupCapture();
    void pollMarkupCapture();
    bool markupActive() const noexcept {return markupGate_.blocksGameplayInput();}
    const StudioMarkupFrame* markupFrame() const noexcept {return markupFrame_?&*markupFrame_:nullptr;}
    std::optional<std::string> markupOwnershipReport(const markup::Annotation& annotation) const;
    StudioMarkupInspectorGate markupInspectorCandidates(const markup::Annotation& annotation) const;
    Json markupInspect(const StudioMarkupInspectorGate& gate,const std::string& ref);
    Json markupObjectDraft(const StudioMarkupInspectorGate& gate,const Json& params);
#if !defined(NDEBUG)
    // Native trusted caller only. No WebView route or default build identity.
    bool markupObjectPreview(const livepatch::Scope& scope,const StudioMarkupInspectorGate& gate,
                             const Json& params,const Json& reviewedDraft);
    bool markupObjectAccept(const std::string& patchId,const std::string& serial);
    bool markupObjectRollback(const std::string& patchId);
    Json markupObjectStatus() const;
    const std::optional<StudioMarkupObjectOutcome>& markupObjectOutcome() const noexcept {return markupObjectOutcome_;}
#endif
    const std::string& markupCaptureError() const noexcept {return markupCaptureError_;}
    std::string markupLease() const {return markupActive()?std::to_string(markupEpoch_)+":"+std::to_string(markupLeaseSerial_):std::string{};}
    bool renewMarkupLease(const std::string& lease);
    uint64_t runtimeEpoch() const { return runtimeEpoch_; }
    std::optional<uint64_t> physisTick() const;
    Json physisFrame(const Json& params) const;
    Json planetForestState(const std::string& focusBody={},const std::optional<StudioForestCameraFocus>& camera={});
    bool planetMatch() const;
    bool launchedMapCurrent() const;
    bool planetSnapshotCurrent(const Json& snapshot) const;
    Json worldProcessDiagnostics(int cap,const std::string& focus);
    const StudioGameLaunch& launchPlan() const{return launch_;}
    bool canReview(const editor::Workspace& ws) const;
private:
    std::unique_ptr<gfx::Device> device_;
    std::unique_ptr<render::RenderDeviceLifetime> lifetime_;
    StudioPhysisFieldEdit physisFields_;
    struct PlayerSample { uint64_t tick; Json players; };
    std::deque<PlayerSample> playerSamples_;
    uint64_t playerSampleEpoch_ = 0;
    void samplePlayers();
    void drainRetiredClients();
    Simulation* liveSimulation() const;
    bool paused() const;
    bool canControl() const;
    bool canStep() const;
    std::unique_ptr<client::HostedClient> host_;
    std::unique_ptr<client::HostedActorClient> actor_;
    std::string error_, assets_;
    StudioGameLaunch launch_;
    StudioGameDevice profile_;
    float inputScale_=1;
    StudioRuntimeInspect inspector_;
    Simulation::DiagnosticReader aiTraceReader_;
    std::string aiTraceRef_,aiTraceEpoch_;
    std::vector<uint64_t> setupRefs_;
    StudioWorldProcessDiagnostics worldProcessDiagnostics_;
    struct NatureCache {
        uint64_t epoch=0,tick=0;
        float x=0,z=0,radius=0;
        std::weak_ptr<const world::NaturePresentationFrame> frame;
    } natureCache_;
    uint64_t runtimeEpoch_=0;
    std::map<std::string,Entity> playIds_;   // map entity names of the current match (play_units / play_command)
    graph_telemetry::History graphHistory_;
    graph_telemetry::Watch graphWatch_;
    graph_gpu_profile::Capture graphGpuProfile_;
    Json graphWatchSample(const std::string& domain,const std::string& entity);
    void captureGraphWatch() noexcept;
    bool matchObserved_=false;
    bool runtimeDebugEdited_=false;
    StudioCaptureSlot captureSlot_;
    markup::PauseGate markupGate_;
    std::uint64_t markupEpoch_=0,markupTick_=0;
    std::chrono::steady_clock::time_point markupDeadline_{},markupLeaseDeadline_{};
    std::uint64_t markupLeaseSerial_=0;
    bool markupVerifiedRefresh_=false;
    std::shared_ptr<StudioMarkupReadback> markupReadback_;
    std::optional<StudioMarkupFrame> markupFrame_;
#if !defined(NDEBUG)
    markup::OpaqueMetadataReadback::Ptr markupOwnersPending_;
    std::optional<markup::PixelOwnership> markupOwners_;
    std::optional<markup::UiCoverage> markupUi_;
    struct MarkupObjectRun;
    std::unique_ptr<MarkupObjectRun> markupObjectRun_;
    std::optional<StudioMarkupObjectOutcome> markupObjectOutcome_;
    livepatch::Barrier markupObjectBarrier() const;
    bool finishMarkupObject();
    bool queueMarkupObjectRefresh();
    void failMarkupObjectRefresh(const char* reason);
#endif
    std::string markupCaptureError_;
    void discardMarkupCapture() noexcept;
    void scheduleMarkupCapture(int w,int h);
};
}
