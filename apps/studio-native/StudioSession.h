// UI-independent editor API for native HTML5 hosts; intentionally no ImGui.
#pragma once
#include <string>
#include <future>
#include <optional>
#include <memory>
#include <map>
#include <set>
#include <vector>
#include <filesystem>
#include <functional>
#include "apps/studio-native/StudioAssetTransfers.h"
#include "apps/studio-native/StudioFacialPreviewBinding.h"
#include "apps/editor/core/Workspace.h"
#include "apps/studio-native/StudioHierarchyFrame.h"
#include "apps/editor/core/SceneScreenshotOptions.h"
#include "apps/editor/core/WorldInspect.h"
#include "apps/studio-native/StudioWindPreview.h"
#include "apps/editor/core/Net.h"
#include "apps/editor/core/MapCollabSession.h"
#include "apps/editor/core/MapCollabPresence.h"
#include "apps/editor/core/WizardAgent.h"
#include "apps/studio-native/StudioMarkupAgentJournal.h"
#include "apps/studio-native/StudioLuaPanel.h"
#include "apps/studio-native/StudioSpectraErrorReport.h"
#include "apps/studio-native/StudioPluginOpCalls.h"
#include "apps/studio-native/StudioProjectMigration.h"
namespace aiverse::studio {
struct StudioHumanCreatorState;   // StudioHumanCreator.h
struct StudioHumanCreatorStateDeleter { void operator()(StudioHumanCreatorState*) const noexcept; };
bool sameDocumentScope(const Json& supplied, const Json& current);
class StudioSession {
public:
    void setWizardArtDir(const std::string& dir) { wizardArtDir_ = dir; }
    const std::string& wizardArtDir() const { return wizardArtDir_; }
    explicit StudioSession(const std::string& engineRoot, const std::string& project = {});
    bool listenForAgent(int port) {
        return agentServer_.listen(port) && agentServer_.tokenPublished();
    }
    Json dispatch(const Json& request);   // labels undo steps for the History panel, then dispatchImpl
    editor::Workspace& workspace() { return ws_; }
    const editor::Workspace& workspace() const { return ws_; }
    void setBuildingGraphReader(std::function<Json(uint64_t)> reader){ws_.buildingGraphDiagnosticsProvider=std::move(reader);}
    void setBuildingModuleReader(std::function<Json(uint64_t)> reader){ws_.buildingModuleProvider=std::move(reader);}
    Json buildingGraphSnapshot(uint64_t scene)const{return ws_.buildingGraphDiagnosticsProvider?ws_.buildingGraphDiagnosticsProvider(scene):Json{};}
    int selectedEntityIndex() const;
    const std::string& selectedObjectId() const { return selected_; }
    // Multi-selection (primary = selectedObjectId(), always last) and editor-only
    // Hierarchy flags: hidden entities are not drawn or picked, locked ones not picked.
    std::vector<std::string> selectedObjectIds() const;
    const std::set<std::string>& hiddenIds() const { refreshHierarchyFlags(); return hidden_; }
    const std::set<std::string>& lockedIds() const { refreshHierarchyFlags(); return locked_; }
    const std::string& previewMaterialName() const { return previewMaterialName_; }
    const std::string& previewGraphTitle() const { return previewGraphTitle_; }
    const Json& previewGraphFactors() const { return previewGraphFactors_; }
    uint64_t previewGraphRevision() const { return previewGraphRevision_; }
    const Json& previewMaterialFactors() const { return previewMaterialFactors_; }
    uint64_t previewMaterialRevision() const { return previewMaterialRevision_; }
    // «Ветер» panel: preview wind + rig debug view (session only, not saved).
    const StudioWindState& windPreview() const { return wind_; }
    void setWindSceneStats(Json stats) { windSceneStats_ = std::move(stats); }
    Json saveMapAs(const std::string& path); // trusted native Save panel only
    StudioFacialPreviewBinding& rigPreviewBinding() noexcept { return rigPreview_; }
    StudioFacialPreviewBinding& humanPreviewBinding() noexcept { return facialPreview_; }
    const StudioFacialPreviewBinding& facialPreviewBinding() const noexcept {
        return facialPreview_;
    }
    // Viewport sculpt brush (Human Creator "Sculpt" tab). While armed, a
    // viewport click on the character is a stroke, not a selection.
    // regionPick: viewport clicks only report the face point (region choice
    // for the face blend) instead of sculpting.
    struct SculptBrush { bool armed=false; float radius=.12f, strength=.012f; bool pull=false; bool symmetry=true; bool regionPick=false; };
    const SculptBrush& sculptBrush() const noexcept {return sculpt_;}
    void setFacialPreviewClips(const std::vector<std::string>& names,float baseHeight){facialPreview_.setClips(names);facialPreview_.setBaseHeight(baseHeight);}
    void setFacialPreviewGpuStatus(bool rendered,const std::string& reason) {
        facialPreview_.setGpuStatus(rendered,reason);
    }
    Json openProject(const std::string& path); // only call with path returned by a trusted native picker
    // aiversebuild used by the Build panel (resolved by the native host next to Studio).
    void setBuildTool(const std::string& path) { ws_.buildTool = path; }
    // Agent panel: aiversemcp built next to Studio (the in-editor agent reaches this session through it).
    void setMcpTool(const std::string& path) { mcpTool_ = path; }
    // Agent link (docs/mcp-agent-link.md): serves MCP tool calls from aiversemcp; call every frame.
    // True when an agent edit changed the document (the host then refreshes the Scene and panels).
    bool pollAgentLink();
    // Collaborative session (docs/collab.md): pumps the network and reconciles the map; call every frame.
    // True when someone else's edit changed the document (the host then refreshes the Scene and panels).
    bool pollCollab();
    const editor::MapCollabSession& collab() const { return collab_; }
    // Publishes this Studio's view (Scene camera + current selection) as presence; false when unchanged.
    bool publishCollabView(const float eye[3], const float target[3]);
    // Native trusted host only: a journal is correlation evidence, not execution authority.
    Json startMarkupAgent(const Json& request,const std::filesystem::path& journalDir,const std::string& feedbackId);
    void pollMarkupAgentOutcome();
    std::string markupAgentRunningId() const;
    std::string markupAgentTrackedId() const;
    // view_screenshot from the agent: the host captures the Scene's next frame and answers here
    // (png "" + error when there is nothing to capture).
    // Scene brush (Terrain / Tiles / Fields / Roads / Water panels → Scene): while armed, a Scene drag
    // edits the map. Dab kinds (terrain, paint, tiles, field, objects) apply live; path kinds (road, river)
    // collect points and apply on release. Either way the stroke is one History step.
    struct SceneBrush {
        bool armed=false; std::string kind="terrain";
        std::string op="raise"; double radius=4, strength=1;   // terrain sculpt; paint uses radius/strength + layer
        std::string terrainGrid="auto";
        bool editsBaseGrid()const {return armed && terrainGrid=="base" && (kind=="terrain" || kind=="paint");}
        double targetHeight=0; bool pickHeight=false;
        std::string sparseMode="create"; int chunkMetres=256, depthCm=50;
        std::string stamp="crater"; double angle=0, hardness=.2, stampHeight=1; uint32_t seed=1;
        int layer=0, fieldPlayer=1, fixedTile=-1; bool regionBorders=false; std::string regionLetter="A", tile, field, fieldMode="add"; double value=1;
        std::string type; int owner=0, count=1; double spread=1;
        std::string roadType; double width=6;
        std::string caveMode="carve",caveRegionId; double caveY=-5,caveDepth=2; bool caveSurface=true;
        // "scatter" (terrain editor, Vegetation & objects): terrain_scatter per dab; Shift erases the chosen types.
        std::vector<std::string> scatterTypes; double density=8, spacing=1.5, maxSlope=35, minHeight=-10000, maxHeight=10000,
            scaleMin=.85, scaleMax=1.15; bool randomYaw=true, scatterErase=false;
    };
    const SceneBrush& sceneBrush() const noexcept { return brush_; }
    // Spline editing (Roads / Water panels): "road" or "river" shows the network's handles in the Scene;
    // a handle dragged and released moves that road node / river point (one History step).
    const std::string& splineEdit() const noexcept { return splineEdit_; }
    Json splineHandles();   // {handles:[{id,x,z}], segments:[[x0,z0,x1,z1],...]}
    bool splineMove(const std::string& id, double x, double z, std::string* error);
    bool caveBrushPoint(double ox,double oy,double oz,double dx,double dy,double dz,double& x,double& y,double& z,std::string* error);
    bool strokeBegin(double x, double z, std::string* error,double y=0,bool shift=false,const std::string& body={});
    bool strokeDab(double x, double z, std::string* error,double y=0,bool shift=false,const std::string& body={});
    bool strokeEnd(std::string* error = nullptr);
    bool strokeActive() const noexcept{return stroking_;}
    bool strokeCancel();
    // Stats panel: the host reports the Scene's frame time (ms, smoothed) and its frame count.
    void setSceneFrameStats(double ms, uint64_t frames) { sceneFrameMs_=ms; sceneFrames_=frames; }
    // Scene SpectraFX status from the render thread (UI thread). New or changed
    // errors become Console lines; returns true when inspector state changed.
    bool setSpectraSceneStatus(const Json& status) {
        std::vector<StudioSpectraErrorReport::Line> lines;
        const bool changed=spectraReport_.update(status,lines);
        for(const auto& line:lines)ws_.log("spectrafx",line.text,line.error);
        return changed;
    }
    const StudioSpectraErrorReport& spectraReport() const { return spectraReport_; }
    // Scene overlay shapes from editor/extensions.lua scene_gizmos(ctx) (empty without a project or script).
    Json extensionGizmos() { return ws_.project.dir.empty() ? Json::array() : lua_.gizmos(ws_.project.dir,luaContext()); }
    std::string previewExtensionPick(const std::string& widget,const Json& event){
        return lua_.previewPick(ws_.project.dir,luaContext(),widget,event);
    }
    bool agentScreenshotPending() const { return !agentShots_.empty(); }
    bool agentNatureScreenshotPending() const { return agentScreenshotPending() && agentShots_.front().window=="physis"; }
    bool agentWindowScreenshotPending() const { return agentScreenshotPending() && agentShots_.front().window=="all"; }
    bool agentGameScreenshotPending() const { return agentScreenshotPending() && agentShots_.front().window=="game"; }
    const std::string& agentScreenshotDevice() const { return agentShots_.front().device; }
    StudioSceneDocument sceneDocument() const {
        return {ws_.project.dir,ws_.map.path,ws_.map.historyEpoch(),graphDocumentEpoch_,ws_.map.revision};
    }
    const StudioSceneDocument& agentSceneDocument() const { return agentShots_.front().document; }
    const editor::SceneScreenshotOptions& agentSceneScreenshotOptions() const { return agentShots_.front().scene; }
    void finishAgentScreenshot(const std::string& pngBase64, int width, int height, const std::string& error);
    // Host-provided material slot names of a loaded content model (the native
    // Scene owns model loading). Without it, slots come from authored overrides.
    using MaterialSlotProvider=std::function<std::vector<std::string>(const std::string& asset)>;
    void setMaterialSlotProvider(MaterialSlotProvider provider) { materialSlots_=std::move(provider); }
    using TextureGraphGpuProvider=std::function<Json(editor::Workspace&,const Json&)>;
    void setTextureGraphGpuProvider(TextureGraphGpuProvider provider) {
        Json schema=Json::object();
        for(const auto& op:ws_.ops())if(op.name=="texture_graph_gpu_preview"){schema=op.schema;break;}
        ws_.registerOp({"texture_graph_gpu_owner_preview","Native Studio GPU preview and validated bake owner",
            std::move(schema),[this,provider=std::move(provider)](const Json& p){return provider(ws_,p);},true});
    }
    using SceneViewAgentProvider=std::function<Json(const std::string&,const Json&)>;
    void setSceneViewAgentProvider(SceneViewAgentProvider provider){sceneViewAgent_=std::move(provider);}
    // JS plugin operations (Studio plugins P5): the host sends {ticket, plugin, op, args} to the Studio pages
    // ("plugin.op" event); the first page that claims the ticket runs the plugin's handler and replies.
    void setPluginOpForwarder(std::function<void(const Json&)> forward){pluginOpForward_=std::move(forward);}
    using PreviewAgentProvider=std::function<Json(uint64_t,const Json&)>;
    void setPreviewAgentProvider(PreviewAgentProvider provider,std::function<void(uint64_t)> disconnect){
        previewAgent_=std::move(provider);previewAgentDisconnect_=std::move(disconnect);
    }
    Json previewExternalAssets(const std::vector<std::filesystem::path>& files,
                               const std::string& destination); // native picker ONLY
    std::shared_ptr<const StudioHierarchyFrame> hierarchyFrame(const StudioSceneDocument& current) const {
        return hierarchyFrame_ && hierarchyFrame_->document==current ? hierarchyFrame_ : nullptr;
    }
    Json resolvePreviewRefs(const Json& refs);
    void setPreviewSelection(Json ids,Json detail) { selectedPreviewIds_=std::move(ids); previewInspector_=std::move(detail); }
    Json editWorldRegions();
    Json queryEditWorld(const Json& params,bool list);
    bool selectedRoad(const std::vector<std::string>& ids, int& a, int& b, bool& linked) const;
    Json graphDocumentScope() const;
private:
    Json snapshot() const;

    Json mapPlayer(const Json& params);
    Json mapProperties(const Json& params,bool write);
    bool prepareHierarchyPreview(const editor::WorldConfig& config,bool refresh);
    Json hierarchyGroups(const Json& params);
    std::shared_ptr<const StudioHierarchyFrame> hierarchyFrame_;
    editor::WorldPreview hierarchyPreview_;
    std::string hierarchyPreviewVersion_;
    Json selectedPreviewIds_,previewInspector_;
    uint64_t graphDocumentEpoch_=1;
    StudioProjectMigration migration_;
    std::string migrationLifetime_;
    void checkProjectFormat();
    std::string estimateProject_, estimateTarget_, estimateManifest_;
    int estimateRun_ = -1;
    Json buildRequest(const std::string& method, const Json& params);
    Json dispatchImpl(const Json& request);
    Json dispatchImplCore(const Json& request);
    // History panel: a label per MapDoc undo / redo snapshot (MapDoc keeps only snapshots).
    std::vector<std::string> undoLabels_, redoLabels_;
    std::map<uint64_t,std::string> historyLabelsById_;
    void labelNewHistory(uint64_t mark,const std::string& label);
    std::string historyVersion() const;
    static std::string historyLabel(const std::string& method, const Json& params);
    void syncHistoryLabels();
    Json historyJson() const;
    Json propertiesFor(const std::string& entityId) const;
    Json componentCatalog(const std::string& entityId) const;
    editor::DocEntity promotedAuthored(int index) const;
    Json inspectorFor(const std::string& entityId) const; // entity header + components
    Json setMeshRenderer(int index, const std::string& key, const Json& value);
    MaterialSlotProvider materialSlots_;
    SceneViewAgentProvider sceneViewAgent_;
    PreviewAgentProvider previewAgent_;
    std::function<void(const Json&)> pluginOpForward_;
    StudioPluginOpCalls pluginOps_;
    Json pluginOpRequest(const std::string& method,const Json& params);
    std::function<void(uint64_t)> previewAgentDisconnect_;
    std::map<uint64_t,int> previewAgentConnections_;
    int indexFor(const std::string& id) const;
    editor::Workspace ws_;
    editor::MapCollabSession collab_;
    Json collabRequest(const std::string& method, const Json& params);
    std::string selected_;
    std::vector<std::string> selection_;          // extra selected ids (primary kept in selected_)
    // Only the explicit flags and group predicates are authoritative. Re-project after every map edit.
    struct HierarchyGroup {
        int owner = -2; // any owner (the lowest actual owner is -1)
        std::string type; // any type when empty
        bool operator==(const HierarchyGroup&) const = default;
        auto operator<=>(const HierarchyGroup&) const = default;
    };
    struct GroupFlags { bool hidden = false, locked = false; };
    std::map<HierarchyGroup, GroupFlags> hierarchyGroupsFlags_;
    std::set<std::string> individuallyHidden_, individuallyLocked_;
    mutable std::set<std::string> hidden_, locked_;
    mutable std::optional<uint64_t> flagsRevision_;
    void refreshHierarchyFlags() const;
    void resetHierarchyFlags();
    void editHierarchy(const Json& params, bool assign);
    void selectOnly(const std::string& id) { selected_=id; selection_.clear(); }
    void clearSelection() { selected_.clear(); selection_.clear();selectedPreviewIds_=Json(); }
    bool documentHas(const std::string& id) const;
    void dropOrdinalFlags(); // positional ids shift after structural edits
    StudioFacialPreviewBinding facialPreview_, rigPreview_;
    // Human Creator facade (StudioHumanCreator.h/.cpp): every studio.human* request and the state it
    // owns (creator workbench, wardrobe cache, character build and MetaHuman jobs). Created on first use.
    std::unique_ptr<StudioHumanCreatorState, StudioHumanCreatorStateDeleter> human_;
    StudioHumanCreatorState& humanState();
    void dispatchHuman(const std::string& method, const Json& params, Json& reply);
    SculptBrush sculpt_;
    Json humanBuildResult_=Json::object();
    std::string humanBuildProject_;
    std::string previewGraphTitle_;
    Json previewGraphFactors_;
    uint64_t previewGraphRevision_=0;
    std::string previewMaterialName_;
    Json previewMaterialFactors_;
    uint64_t previewMaterialRevision_ = 0;
    void refreshMaterialPreview();
    std::optional<StudioTransferPlan> pendingAssetTransfer_;
    std::optional<StudioTransferPlan> agentAssetTransfer_;
    std::string agentAssetTransferVersion_;
    std::map<std::string,std::string> agentAssetTransferGuids_;
    editor::ProjectHistory assetHistory_;
    std::string assetHistoryPersistenceWarning_;
    void loadAssetHistory();
    void finishAssetHistoryPublication(StudioAssetHistoryPublication& publication,bool success) noexcept;
    std::string assetHistoryVersion() const;
    Json assetHistoryJson() const;
    StudioWindState wind_;
    Json windSceneStats_;
    // Agent panel (studio.agent*): link server, the Claude Code run, its transcript and change list.
    editor::net::LineServer agentServer_{editor::net::LineServer::Token::Publish};
    editor::AgentRun agentRun_;
    std::uint64_t agentLaunchSerial_=0;
    struct MarkupAgentLink {
        std::filesystem::path directory;
        std::string id;
        std::uint64_t serial=0;
    };
    std::optional<MarkupAgentLink> markupAgentLink_;
    std::string mcpTool_, agentSession_;
    std::vector<std::string> agentLines_;
    Json agentChanges_=Json::array();
    int64_t agentRunStart_=-1;
    std::vector<uint64_t> agentStartIds_,agentEditIds_;
    std::string agentHistoryProject_,agentHistoryMap_;
    bool agentHistoryUnsafe_=false;
    bool agentBatchFenced_=false;
    std::string agentBatchOwnerVersion_;
    std::string batchOwnerVersion() const;
    Json agentBatchPreview(bool redo) const;
    void applyAgentBatch(bool redo,const std::string& expectedToken);
    struct AgentShot { int client; Json id; std::string window,device; editor::SceneScreenshotOptions scene; StudioSceneDocument document; };
    std::vector<AgentShot> agentShots_;
    SceneBrush brush_;
    std::string splineEdit_;
    // Granted only by the native CLI/picker after a successful project open.
    std::filesystem::path inspectorProject_;
    uint64_t inspectorLifetime_ = 0;
    StudioLuaPanel contextMenus_;
    StudioLuaPanel lua_;   // Extensions panel (editor/extensions.lua)
    StudioLuaContext luaContext() const;
    Json sceneBrushJson() const;
    Json strokePoints_=Json::array(); int strokeDabs_=0;
    double sceneFrameMs_=0; uint64_t sceneFrames_=0;
    StudioSpectraErrorReport spectraReport_;
    std::unique_ptr<editor::MapDoc::CompoundEdit> strokeTransaction_;
    std::string strokeBody_;
    uint64_t strokeHistoryMark_=0; bool stroking_=false; double strokeX_=0, strokeY_=0, strokeHeight_=0;
    std::string wizardArtDir_;
    bool strokeDabImpl(double x,double z,std::string* error,double y,bool shift,const std::string& body);
    Json agentRequest(const std::string& method, const Json& params);
    Json agentLinkedCall(const std::string& name,const Json& args);
    Json agentHistoryLink(Json change) const;
    bool agentCanUndoAll() const;
};
Json hubTemplatesJson(const std::string& engineDir, const Json& params);
}
