#include "apps/editor/core/SimTools.h"
#include "apps/editor/core/MaterialOps.h"
#include "engine/compute/ComputeReport.h"
#include "StudioMapBlocks.h"
#include "apps/editor/core/StudioPlugin.h"
#include "apps/editor/core/StudioInstalledPreviewPackage.h"
#include "engine/pack/Sha256.h"
#include "StudioHierarchyGroups.h"
#include "StudioOverlayPlan.h"
#include "engine/game/Tiles.h"
#include "StudioPlacementGhost.h"
#include "StudioModelingPreview.h"
#include "apps/editor/core/LightBakeOps.h"
#include "apps/editor/core/LightBakeCapture.h"
#include "apps/editor/core/GeometryOps.h"
#include "StudioDocumentIds.h"
#include "engine/view/game/GameLights.h"
#include "StudioActorLightingDocument.h"
#include "apps/editor/core/LegacyCameraBookmarks.h"
#include "StudioNetworkPlay.h"
#include "apps/editor/core/NativeBuildOps.h"
#include "StudioGameWizard.h"
#include "apps/editor/core/PortOps.h"
#include "apps/editor/core/WizardOps.h"
#include "engine/game/Script.h"
#include "apps/editor/core/StudioPlayTools.h"
#include "apps/studio-native/StudioHost.h"
#include "apps/studio-native/StudioProjectAssetPath.h"
#include "engine/platform/EnhancedInputProfileIO.h"
#if defined(AIVERSE_WITH_VULKAN)
#include "engine/gfx/vulkan/Vulkan.h"
#endif
#include "engine/sim/SimulationStepTiming.h"
#include "StudioLightBakeFiles.h"
#include "apps/editor/core/AnimationPreviewSession.h"
#include "apps/studio-native/StudioSpectraPackageImport.h"
#include "apps/studio-native/StudioWorldProcessesGizmos.h"
#include "apps/studio-native/StudioWorldProcessesEditing.h"
#include "apps/studio-native/StudioHumanLookDocument.h"
#include "apps/studio-native/StudioGameInput.h"
#include "apps/studio-native/StudioMarkupDraft.h"
#include "apps/studio-native/StudioMarkupHistory.h"
#if !defined(NDEBUG) && __has_include("StudioMarkupBuildIdentity.generated.h")
#include "StudioMarkupBuildIdentity.generated.h"
#endif
#include "apps/studio-native/StudioBuildingGeneration.h"
#include "apps/studio-native/StudioBuildingPanelPreview.h"
#include "apps/studio-native/StudioTerrainGeometry.h"
#include "apps/editor/core/BrandingOps.h"
#include "apps/editor/core/GraphAssetTransaction.h"
#include <chrono>
#include "apps/editor/core/BuildTool.h"
#include "apps/editor/core/Projects.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <map>
#include <regex>
#include <set>

#include "apps/studio-native/StudioStbCodecs.h"

#include "StudioNaturePreview.h"
#include "StudioPhysisRemoteFields.h"
#include "apps/editor/core/PhysisNatureCommandSchema.h"

namespace aiverse::studio {
// Old ImGui/HTML panel ids still accepted by editor_window and editor_ui.
static std::string currentPanelId(const std::string& id) {
    static const std::map<std::string,std::string> migratedPanels{
        {"animation_assets","anim_assets"}, {"animation_graph","anim_graph"},
        {"animation_rig","anim_rig"}, {"animation_attachments","attachments"},
        {"animation_authoring","animation"}, {"studio_asset_audit","asset_audit"},
        {"lens_cameras","actor"}, {"studio_camera_bookmarks","scene"}, {"tools","scene"},
        {"FpsWindow","actor"}, {"ModelingWindow","modeling"}, {"AnimationWindow","model_anim"},
        {"spectrafx_gpu_assets","fx_functions"}, {"spectrafx_graph","fx_graph"},
        {"spectrafx_vfx_graph","fx_graph"}, {"static-geometry","static_geometry"}, {"studio_extensions","extensions"},
        {"studio_frame_capture","frame_capture"}, {"studio_snapshot_diff","snapshot_diff"}
    };
    const auto migrated=migratedPanels.find(id);
    return migrated==migratedPanels.end()?id:migrated->second;
}
namespace fs = std::filesystem;

namespace {
std::vector<StudioPreviewInput::Sample> readPreviewInput(const Json& p);
fs::path localMarkupDirectory(const std::string& project) {
    // The local path is used only to derive a private namespace; never returned
    // or persisted as feedback metadata. Manifest edits do not change history.
    if(project.empty())throw std::runtime_error("Open a project before using MARKUP history");
    std::error_code ec;
    const auto canonical=fs::canonical(project,ec);
    if(ec||!fs::is_directory(canonical,ec)||ec)throw std::runtime_error("MARKUP project unavailable");
    const auto root=platform::userDataDir();
    if(root.empty())throw std::runtime_error("MARKUP local storage unavailable");
    auto folder=fs::path(root)/"studio-markup-history";
    fs::create_directories(folder,ec);
    if(ec||!platform::plainDirectory(folder))throw std::runtime_error("MARKUP history folder unavailable");
    folder/=StudioMarkupHistory::digest(canonical.generic_string());
    fs::create_directory(folder,ec);
    if(ec||!platform::plainDirectory(folder))throw std::runtime_error("MARKUP project history unavailable");
    return folder;
}
StudioMarkupHistory localMarkupHistory(const std::string& project) {
    return StudioMarkupHistory(localMarkupDirectory(project));
}
fs::path localMarkupAgentDirectory(const std::string& project) {
    auto folder=localMarkupDirectory(project)/"agent-runs";
    std::error_code ec;
    fs::create_directory(folder,ec);
    if(ec||!platform::plainDirectory(folder))throw std::runtime_error("MARKUP agent journal unavailable");
    return folder;
}
Json markupAgentRows(const std::vector<StudioMarkupAgentJournal::Run>& runs,const std::string& running) {
    Json rows=Json::array();
    for(const auto& run:runs){
        Json row=Json::object();
        row.set("id",Json::string(run.id));row.set("client",Json::string(run.client));
        row.set("feedbackId",Json::string(run.feedback));
        row.set("state",Json::string(StudioMarkupAgentJournal::stateName(run.state)));
        row.set("running",Json::fromBool(run.id==running));
        if(run.state==StudioMarkupAgentJournal::State::Exited)row.set("exitCode",Json::number(int64_t(run.exitCode)));
        Json references=Json::array();
        for(const auto& url:run.references){
            Json ref=Json::object();
            ref.set("url",Json::string(url));
            ref.set("kind",Json::string(std::string(StudioMarkupAgentJournal::referenceKind(url))));
            ref.set("provenance",Json::string(std::string(StudioMarkupAgentJournal::ReferenceProvenance)));
            references.push(std::move(ref));
        }
        row.set("references",std::move(references));
        Json rechecks=Json::array();
        for(const auto& check:run.rechecks){
            Json entry=Json::object();
            entry.set("captureId",Json::string(check.captureId));
            entry.set("verdict",Json::string(std::string(StudioMarkupAgentJournal::verdictName(check.verdict))));
            entry.set("provenance",Json::string(check.nativeFresh?"user-confirmed-native-fresh":"user-confirmed-archive"));
            rechecks.push(std::move(entry));
        }
        row.set("rechecks",std::move(rechecks));
        Json fresh=Json::array();
        for(const auto& capture:run.freshCaptures){
            Json entry=Json::object();
            entry.set("captureId",Json::string(capture.captureId));
            entry.set("frame",Json::string(StudioMarkupAgentJournal::frameStamp(capture.frame)));
            fresh.push(std::move(entry));
        }
        row.set("freshCaptures",std::move(fresh));
        rows.push(std::move(row));
    }
    return rows;
}
Json markupAgentRuns(const std::string& project,const std::string& feedback,const std::string& running) {
    return markupAgentRows(StudioMarkupAgentJournal(localMarkupAgentDirectory(project)).list(feedback),running);
}
Json markupOrphanRuns(const std::string& project,const std::string& running) {
    const auto archive=localMarkupHistory(project).list();
    auto all=StudioMarkupAgentJournal(localMarkupAgentDirectory(project)).listAll();
    all.erase(std::remove_if(all.begin(),all.end(),[&](const auto& run){
        return std::any_of(archive.begin(),archive.end(),[&](const auto& row){return row.id==run.feedback&&row.surface!="invalid";});
    }),all.end());
    return markupAgentRows(all,running);
}
void requireUnlinkedMarkupArchive(const std::string& project,const std::string& id) {
    const auto dependents=StudioMarkupAgentJournal(localMarkupAgentDirectory(project)).dependentRuns(id);
    if(!dependents.empty())
        throw std::runtime_error("MARKUP archive is linked to "+std::to_string(dependents.size())+
            " agent run(s), including source or visual evidence. Remove the dependent run, receipt or verdict in MARKUP History first.");
}
Json markupHistoryRead(const std::string& project,const Json& params) {
    auto history=localMarkupHistory(project);
    Json result=Json::object();
    const auto action=params.getStr("action");
    if(action=="historyList") {
        Json rows=Json::array();
        for(const auto& entry:history.list()){
            Json row=Json::object();row.set("id",Json::string(entry.id));
            row.set("surface",Json::string(entry.surface));row.set("summary",Json::string(entry.summary));
            row.set("comparison",Json::fromBool(entry.comparison));
            rows.push(std::move(row));
        }
        result.set("history",std::move(rows));
    }else{
        if(!params["historyId"].isString())throw std::runtime_error("MARKUP record ID required");
        const auto id=params.getStr("historyId");
        if(action=="historyOpen"){
            const auto record=history.load(id);
            result.set("historyId",Json::string(id));
            result.set("historySurface",Json::string(record.surface));
            result.set("text",Json::string(record.text));
            result.set("image",Json::string("data:image/png;base64,"+editor::base64Encode(record.png)));
            if(!record.finalPng.empty())
                result.set("finalImage",Json::string("data:image/png;base64,"+editor::base64Encode(record.finalPng)));
        }else throw std::runtime_error("Unknown MARKUP history operation");
    }
    return result;
}
fs::path previewInputProfilePath(){
    // Editor-only user preferences, never a project/gameplay asset.
    const auto root=platform::userDataDir();
    if(root.empty())throw std::runtime_error("Studio input settings unavailable");
    return fs::path(root)/"studio-preview-input.json";
}
bool loadPreviewInputProfile(StudioPreviewInput& input){
    try{
        const auto path=previewInputProfilePath();
        std::error_code ec;
        const bool exists=fs::exists(path,ec);
        if(ec)return false;
        if(!exists)return true;
        const auto size=fs::file_size(path,ec);
        if(ec||size>64*1024)return false;
        StudioPreviewInput::Profile profile;
        return platform::enhanced_config::loadProfileFile(path,profile)&&input.applyNavigationProfile(profile);
    }catch(const std::exception&){return false;}
}
Json navigationInputSettings(const std::array<platform::Key,7>& keys,const StudioNavigationDevices& devices,bool invalid=false){
    Json result=Json::object(),bindings=Json::array();
    for(size_t i=0;i<keys.size();++i){
        Json row=Json::object();
        row.set("id",Json::number(int64_t(StudioPreviewInput::keyboardIds[i])));
        row.set("label",Json::string(StudioPreviewInput::keyboardLabels[i]));
        row.set("key",Json::string(std::string(1,char('A'+int(keys[i])-int(platform::Key::A)))));
        bindings.push(std::move(row));
    }
    result.set("bindings",std::move(bindings));
    result.set("invalidProfile",Json::fromBool(invalid));
    Json dev=Json::object(),buttons=Json::array();
    dev.set("swapMouse",Json::fromBool(devices.swapMouse));
    dev.set("swapSticks",Json::fromBool(devices.swapSticks));
    dev.set("swapTriggers",Json::fromBool(devices.swapTriggers));
    for(int button:devices.padButtons)buttons.push(Json::number(int64_t(button)));
    dev.set("padButtons",std::move(buttons));result.set("devices",std::move(dev));
    return result;
}
fs::path panelInputProfilePath(){
    const auto root=platform::userDataDir();
    if(root.empty())throw std::runtime_error("Studio input settings unavailable");
    return fs::path(root)/"studio-panel-input.json";
}
// Missing file: defaults. Damaged or invalid file: defaults and false.
bool loadPanelInputProfile(StudioPanelInputOwners& owners){
    try{
        const auto path=panelInputProfilePath();
        std::error_code ec;
        const bool exists=fs::exists(path,ec);
        if(ec)return false;
        if(!exists)return true;
        const auto size=fs::file_size(path,ec);
        if(ec||size>64*1024)return false;
        StudioPanelInput::Profile profile;
        return platform::enhanced_config::loadProfileFile(path,profile)&&owners.applyProfile(profile);
    }catch(const std::exception&){return false;}
}
Json panelInputSettings(const std::array<platform::Key,7>& keys,bool invalid=false){
    Json result=Json::object(),bindings=Json::array();
    for(size_t i=0;i<keys.size();++i){
        Json row=Json::object();
        row.set("id",Json::number(int64_t(StudioPanelInput::keyboardIds[i])));
        row.set("label",Json::string(StudioPanelInput::keyboardLabels[i]));
        row.set("key",Json::string(StudioPanelInputOwners::domCode(keys[i])));
        bindings.push(std::move(row));
    }
    result.set("bindings",std::move(bindings));
    result.set("invalidProfile",Json::fromBool(invalid));
    return result;
}
Json previewInputSettings(const StudioPreviewInput& input,bool invalid=false){return navigationInputSettings(input.keyboardBindings(),input.deviceBindings(),invalid);}
void appendBytes(void* context, void* data, int size) {
    auto* out = static_cast<std::string*>(context);
    out->append(static_cast<const char*>(data), size_t(size));
}
// Box-filtered downscale to fit maxSide (never upscales). RGBA8.
std::vector<uint8_t> fitImage(const std::vector<uint8_t>& rgba, int w, int h, int maxSide, int& ow, int& oh) {
    const double k = std::min(1.0, double(maxSide) / double(std::max(w, h)));
    ow = std::max(1, int(w * k)); oh = std::max(1, int(h * k));
    if (ow == w && oh == h) return rgba;
    std::vector<uint8_t> out(size_t(ow) * size_t(oh) * 4);
    for (int y = 0; y < oh; ++y) {
        const int y0 = int(int64_t(y) * h / oh), y1 = std::max(y0 + 1, int(int64_t(y + 1) * h / oh));
        for (int x = 0; x < ow; ++x) {
            const int x0 = int(int64_t(x) * w / ow), x1 = std::max(x0 + 1, int(int64_t(x + 1) * w / ow));
            uint32_t sum[4] = {0, 0, 0, 0}, n = 0;
            for (int sy = y0; sy < y1; ++sy) for (int sx = x0; sx < x1; ++sx, ++n) {
                const uint8_t* p = &rgba[(size_t(sy) * size_t(w) + size_t(sx)) * 4];
                for (int c = 0; c < 4; ++c) sum[c] += p[c];
            }
            uint8_t* q = &out[(size_t(y) * size_t(ow) + size_t(x)) * 4];
            for (int c = 0; c < 4; ++c) q[c] = uint8_t(sum[c] / n);
        }
    }
    return out;
}
std::string encodePng(const std::vector<uint8_t>& rgba, int w, int h) {
    std::string out;
    stbi_write_png_to_func(appendBytes, &out, w, h, 4, rgba.data(), w * 4);
    return out;
}
std::string encodeJpeg(const std::vector<uint8_t>& rgba, int w, int h, int quality) {
    std::vector<uint8_t> rgb(size_t(w) * size_t(h) * 3);
    for (size_t i = 0, n = size_t(w) * size_t(h); i < n; ++i) { rgb[i*3] = rgba[i*4]; rgb[i*3+1] = rgba[i*4+1]; rgb[i*3+2] = rgba[i*4+2]; }
    std::string out;
    stbi_write_jpg_to_func(appendBytes, &out, w, h, 3, rgb.data(), quality);
    return out;
}
std::string lowerExt(const fs::path& p) {
    std::string ext = p.extension().string();
    for (auto& c : ext) c = char(std::tolower(static_cast<unsigned char>(c)));
    return ext;
}
bool finite(std::initializer_list<double> values) {
    for (double v : values) if (!std::isfinite(v)) return false;
    return true;
}
const std::set<std::string>& documentChangingMethods() {
    static const std::set<std::string> methods = {
        "studio.openMap", "studio.newMap", "studio.entityCreate", "studio.entityDelete", "studio.entityDuplicate",
        "studio.mapPropertiesSet", "studio.mapPlayer", "studio.mapArea", "studio.mapRegionName", "studio.setProperty", "studio.save", "studio.undo", "studio.redo", "studio.nereidFlowSet",
        "studio.planetForestPlant", "studio.planetForestMove", "studio.planetForestSet", "studio.renderLightingSet", "studio.lightingSet", "studio.lightAdd", "studio.lightUpdate", "studio.lightDelete",
        "studio.materialPatch", "studio.materialCreate", "studio.buildingPublishMaterial", "studio.setProperties", "studio.componentAdd",
        "studio.componentRemove", "studio.entityMove", "studio.entitiesAssign", "studio.entitiesDelete", "studio.entitiesDuplicate",
        "studio.assetPlace", "studio.worldProcessAreaSet", "studio.worldProcessAreaBatchMove", "studio.worldProcessAreaBatchResize", "studio.entityFlags", "studio.rulesSet", "studio.rulesDocumentSave", "studio.entitiesAlign", "studio.historyJump",
        "studio.projectHistoryStep", "studio.assetMetaPatch", "studio.assetHistoryStep", "studio.assetTransferCommit", "studio.assetDelete", "studio.assetFolderCreate", "studio.assetTrashApply", "studio.assetHistoryResetApply", "studio.agentHistoryStep", "studio.agentUndoAll", "studio.agentBatchApply"};
    return methods;
}
} // namespace

StudioHost::StudioHost(StudioHostPlatform& platform, const std::string& engineRoot, bool htmlComposite)
    : platform_(platform), engineRoot_(engineRoot), htmlComposite_(htmlComposite) {
    // Snapshot the shared local navigation profile for this Studio process.
    StudioPreviewInput navigationDefaults;
    if(!loadPreviewInputProfile(navigationDefaults))platform_.log("Invalid Studio navigation profile; using defaults");
    if(!sceneNavigation_.applyNavigationBindings(navigationDefaults.keyboardBindings(),navigationDefaults.deviceBindings()))
        throw std::logic_error("Invalid Scene navigation defaults");
    for(auto surface:{StudioSurface::EffectFile,StudioSurface::GpuEmitter,StudioSurface::Fx,StudioSurface::Nature}){
        if(!fxInputs_[surface].applyKeyboardProfile(StudioPreviewInput::keyboardProfile(navigationDefaults.keyboardBindings())))
            throw std::logic_error("Invalid effect navigation defaults");
    }
    // The project opens asynchronously after the UI loads (splash and progress).
    session_ = std::make_unique<StudioSession>(engineRoot, std::string());
    session_->workspace().registerOp({"view_wind","Control forest and nature in the private PHYSIS viewport.",
        Json::parse(editor::windShowcaseSchema),[this](const Json& params){return natureCommand(params,true);},true});
    session_->workspace().registerOp({"physis_nature_preview","Control the PHYSIS panel's private nature simulation.",
        Json::parse(editor::physisNatureCommandSchema),[this](const Json& params){return natureCommand(params);},true});
    session_->workspace().registerOp({"play_start","Launch a play-test in the Game window.",
        Json::parse(R"({"properties":{"speed":{"type":"number"},"human":{"type":"integer"},"device":{"type":"string"},"client":{"type":"boolean"}}})"),
        [this](const Json& params){
            if (params.has("client") && params["client"].type()!=Json::Type::Bool)
                throw std::invalid_argument("client must be boolean");
            const bool menu=params.getBool("client");
            std::optional<uint8_t> seat;
            if (!menu && (!session_->workspace().project.actorSession() || params.has("human"))) {
                const auto human=params["human"].toDouble(0);
                if ((params.has("human") && !params["human"].isNumber()) || !std::isfinite(human) ||
                    human<0 || human>255 || std::floor(human)!=human)
                    throw std::invalid_argument("Invalid human player slot");
                seat=static_cast<uint8_t>(human);
            }
            auto plan=studioGameLaunch(session_->workspace(),!menu,seat);
            if (!menu && params.has("speed")) {
                const auto speed=params["speed"].toDouble();
                if (!params["speed"].isNumber() || !(speed>=.25 && speed<=16) || (plan.actorSession && speed!=1))
                    throw std::invalid_argument("Unsupported play-test speed");
                plan.startSpeed=speed;
            }
            std::optional<StudioGameDevice> device;
            if (params.has("device")) {
                if (!params["device"].isString()) throw std::invalid_argument("Invalid device ID");
                device.emplace();
                device->id=params.getStr("device");
                (void)device->profile();
            }
            startGame(plan);
            if (device) {game_->setDevice(*device);platform_.gameDeviceChanged(gameState());}
            sendEvent("game.open","");
            return Json::parse(R"({"ok":true,"summary":"Игра запущена"})");
        },true});
    session_->workspace().registerOp({"play_stop","Stop the Game window play-test.",
        Json::object(),[this](const Json&){
            stopGame();
            return Json::parse(R"({"ok":true,"summary":"Тест остановлен"})");
        },true});
    session_->workspace().registerOp({"world_regions_status","Read region ownership in the current preview or match.",Json::object(),[this](const Json&){
        if(!game_ || !gameState().getBool("inMatch"))return session_->editWorldRegions();
        auto result=game_->regions();
        if(!result.getBool("available"))throw std::runtime_error(result.getStr("reason"));
        result.set("mode",Json::string("play"));
        return result;
    },true});
    session_->workspace().registerOp({"world_entities","List and group filtered objects in the edit or play world.",Json::parse(R"({"properties":{"filter":{"type":"string"},"group":{"type":"array","items":{"type":"string"}},"limit":{"type":"integer"}}})"),[this](const Json& params){
        if(game_ && gameState().getBool("inMatch"))return game_->queryWorld(session_->workspace(),params,true);
        return session_->queryEditWorld(params,true);
    },true});
    session_->workspace().registerOp({"world_entity","Inspect a world object by reference or map index.",Json::parse(R"({"properties":{"ref":{"type":"integer","minimum":1},"doc":{"type":"integer","minimum":0}}})"),[this](const Json& params){
        if(game_ && gameState().getBool("inMatch"))return game_->queryWorld(session_->workspace(),params,false);
        return session_->queryEditWorld(params,false);
    },true});
    session_->workspace().registerOp({"editor_select","Select map entities by docs with optional focus, inspect a project rule by key, the map, a named area, a region letter, a zero-based entity or a one-based player, or clear selection.",
        Json::parse(R"({"properties":{"docs":{"type":"array","items":{"type":"integer","minimum":0}},"refs":{"type":"array","items":{"type":["integer","string"]}},"epoch":{"type":"string"},"focus":{"type":"boolean"},"kind":{"type":"string","enum":["entity","player","area","region","body","wave","trigger","road","block","type","resource","tech","faction","map","none"]},"key":{"type":"string"},"index":{"type":"integer","minimum":0}}})"),[this](const Json& input){
            const auto kind=input.getStr("kind");
            const auto& map=session_->workspace().map;
            Json selection=Json::object();
            if (!input.has("kind") || input.has("docs") || input.has("refs")) {
                if (input.has("kind")) throw std::runtime_error("Choose either kind or a selection list");
                if (input.has("refs") && (!input["refs"].isArray() || input["refs"].size()>100000))
                    throw std::runtime_error("Expected an array of world references");
                const auto& docs=input["docs"];
                if (input.has("docs") && (!docs.isArray() || docs.size()>100000))
                    throw std::runtime_error("Expected an array of map entity indices");
                if(game_ && game_->active() && gameState().getBool("inMatch")){
                    const auto epoch=input.getStr("epoch",std::to_string(game_->runtimeEpoch()));
                    const auto count=game_->selectEntities(docs,input["refs"],epoch);
                    if(input.getBool("focus") && count) focusLiveSelection();
                    Json result=Json::object();
                    result.set("selected",Json::number(int64_t(count)));
                    return result;
                }
                if(input.has("epoch"))throw std::runtime_error("No inspectable game is running");
                Json ids=Json::array();
                std::string first;
                for (const auto& value:docs.items()) {
                    const double index=value.toDouble(-1);
                    if (!value.isNumber() || !(index>=0 && index<map.data.entities.size() && std::floor(index)==index))
                        throw std::runtime_error("Unknown map entity index");
                    auto id=studioDocumentId(map,editor::DocumentEntityRef::mapEntity(size_t(index)));
                    if (first.empty()) first=id;
                    ids.push(Json::string(id));
                }
                Json generated=Json::array(), primary;
                if(input["refs"].size()){
                    const auto rows=session_->resolvePreviewRefs(input["refs"]);
                    if(first.empty() && rows.size())primary=rows[0];
                    for(const auto& row:rows.items()){
                        if(row.getInt("doc",-1)>=0)ids.push(row["id"]);
                        else generated.push(row["id"]);
                    }
                }
                Json detail;
                if(primary.getInt("doc",0)<0)detail=session_->queryEditWorld(primary,false);
                selection.set("ids",std::move(ids));
                const auto reply=request("studio.select",selection);
                if (reply.has("error")) throw std::runtime_error(reply.getStr("error","Selection failed"));
                const auto generatedCount=generated.size();
                session_->setPreviewSelection(std::move(generated),std::move(detail));
                if(input.getBool("focus") && primary.has("x") && preview_ && !projectLoading_)
                    onScene([&]{const auto camera=preview_->cameraState();preview_->tweenCamera(
                        {float(primary["x"].toDouble()),float(primary["y"].toDouble()),float(primary["z"].toDouble())},18.f,camera.yaw,camera.pitch);});
                if (input.getBool("focus") && !first.empty() && preview_ && !projectLoading_)
                    onScene([&]{preview_->focusSelected(map,map.data.worldSpace,first);});
                sendEventPayload("inspector.selection",Json::object());
                sendEvent("selection.changed","");
                Json result=Json::object();
                result.set("selected",Json::number(int64_t(session_->selectedObjectIds().size()+generatedCount)));
                return result;
            }
            if (kind=="type" || kind=="resource" || kind=="tech" || kind=="faction") {
                const auto group=kind+"s", key=input.getStr("key");
                const auto& project=session_->workspace().project;
                if (project.dir.empty() || key.empty() || !project.rulesJson[group].has(key))
                    throw std::runtime_error("Unknown project rule: "+group+"/"+key);
                Json target=Json::object();
                target.set("group",Json::string(group));
                target.set("key",Json::string(key));
                sendEventPayload("project.selection",target);
                sendEventPayload("ui.showPanel",Json::parse(R"({"panel":"project"})"));
                target.set("ok",Json::fromBool(true));
                target.set("kind",Json::string(kind));
                return target;
            }
            if (kind=="entity") {
                const double index=input["index"].toDouble(-1);
                if (!(index>=0 && index<map.data.entities.size() && std::floor(index)==index))
                    throw std::runtime_error("Unknown map entity index");
                selection.set("id",Json::string(studioDocumentId(map,editor::DocumentEntityRef::mapEntity(size_t(index)))));
            } else if(kind=="block"){
                const auto key=input.getStr("key");
                if(!inspectableMapBlock(map.data,key))throw std::runtime_error("Unknown map block");
                const auto& index=input["index"];
                if(input.has("index") && (!index.isNumber() || index.toDouble()!=index.integer() || index.integer()<0 ||
                    size_t(index.integer())>=mapBlockEntryCount(map.data.extra[key])))throw std::runtime_error("Unknown map block entry");
            } else if (kind=="road") {
                const auto& index=input["index"];
                if(!index.isNumber() || index.toDouble()!=index.integer() || index.integer()<0 ||
                   size_t(index.integer())>=map.data.roads.size()) throw std::runtime_error("Unknown map road");
                const auto [a,b]=map.data.roads[size_t(index.integer())];
                Json ids=Json::array();
                for(const int endpoint:{a,b}){
                    if(endpoint<0 || size_t(endpoint)>=map.data.entities.size())throw std::runtime_error("Invalid road endpoint");
                    ids.push(Json::string(studioDocumentId(map,editor::DocumentEntityRef::mapEntity(size_t(endpoint)))));
                }
                selection.set("ids",std::move(ids));
            } else if (kind=="wave" || kind=="trigger") {
                const auto& rows=map.data.extra[kind=="wave"?"waves":"triggers"];
                const auto& index=input["index"];
                if(map.data.worldSpace || !rows.isArray() || !index.isNumber() || index.toDouble()!=index.integer() ||
                   index.integer()<0 || size_t(index.integer())>=rows.size())throw std::runtime_error("Unknown map scenario record");
            } else if (kind=="body") {
                if (!map.data.planet() || input.getStr("key").empty() || map.data.findBody(input.getStr("key"))<0)
                    throw std::runtime_error("Unknown celestial body");
            } else if (kind=="region") {
                const auto key=input.getStr("key");
                if (session_->workspace().project.dir.empty() || map.data.worldSpace || map.data.planet() ||
                    key.size()!=1 || key[0]<'A' || key[0]>'Z') throw std::runtime_error("Expected a flat map region A-Z");
            } else if (kind=="area") {
                const auto key=input.getStr("key");
                if (map.data.worldSpace || key.empty() || !map.data.extra["areas"].has(key))
                    throw std::runtime_error("Unknown map area");
            } else if (kind=="player") {
                const double slot=input["index"].toDouble(-1);
                if (map.data.worldSpace || !(slot>=1 && slot<=map.data.players.size() && std::floor(slot)==slot))
                    throw std::runtime_error("Unknown map player slot");
            } else if (kind=="map") {
                if (session_->workspace().project.dir.empty()) throw std::runtime_error("Open a project first");
            } else if (kind!="none") throw std::runtime_error("Unknown selection kind");
            const auto reply=request("studio.select",selection);
            if (reply.has("error")) throw std::runtime_error(reply.getStr("error","Selection failed"));
            sendEventPayload("inspector.selection",input);
            if (kind=="entity") focusSelection();
            if (kind!="none") {
                sendEventPayload("ui.showPanel",Json::parse(R"({"panel":"inspector"})"));
            }
            sendEvent("selection.changed","");
            selection.set("ok",Json::fromBool(true));
            selection.set("kind",Json::string(kind));
            return selection;
        },true});
    session_->workspace().registerOp({"geometry_stats","Read the last Scene geometry counters and completed GPU timings.",
        Json::object(),[this](const Json&){
            if (!preview_ || !sceneFrameCount_) throw std::runtime_error("Scene has no rendered frame");
            auto report=onScene([&]{return preview_->geometryStats();});
            report.set("frameIntervalMs",Json::number(sceneFrameMs_));
            return report;
        },true});
    session_->workspace().registerOp({"editor_theme","Set Studio theme and accent.",
        Json::parse(R"({"properties":{"mode":{"type":"string","enum":["dark","light"]},"accent":{"type":"string","enum":["blue","violet","teal","orange"]}}})"),[this](const Json& params){
            const auto mode=params.getStr("mode"),accent=params.getStr("accent");
            if (params.has("mode") && mode!="light" && mode!="dark") throw std::runtime_error("unknown theme mode");
            if (params.has("accent") && accent!="blue" && accent!="violet" && accent!="teal" && accent!="orange")
                throw std::runtime_error("unknown theme accent");
            sendEventPayload("appearance.command",params);
            return Json::parse(R"({"ok":true,"summary":"Theme requested"})");
        },true});
    session_->workspace().registerOp({"editor_window","Open or close a panel, switch workspace or restore the layout.",
        Json::parse(R"({"properties":{"id":{"type":"string"},"open":{"type":"boolean"},"resetLayout":{"type":"boolean"},"workspace":{"type":"string","enum":["scene","world","look","animate","character","logic","publish"]}}})"),[this](const Json& params){
            if (!panelInventory_.isObject()) throw std::runtime_error("Studio layout is loading");
            Json command = params;
            if(command.has("id"))command.set("id",Json::string(currentPanelId(command.getStr("id"))));
            if (!params.getBool("resetLayout",false)) {
                if (params.has("workspace")) {
                    const auto name=params.getStr("workspace");
                    if (name!="scene" && name!="world" && name!="look" && name!="animate" &&
                        name!="character" && name!="logic" && name!="publish") throw std::runtime_error("unknown workspace");
                } else {
                    const auto id=command.getStr("id");
                    bool found=false;
                    for (const auto& panel:panelInventory_["windows"].items())
                        if (panel.getStr("id")==id) {found=true;break;}
                    if (!found) throw std::runtime_error("unknown window (see editor_windows)");
                }
            }
            sendEventPayload("layout.command",command);
            return Json::parse(R"({"ok":true,"summary":"Layout change requested"})");
        },true});
    session_->workspace().registerOp({"editor_windows","List HTML Studio panels and their open state.",
        Json::object(),[this](const Json&){
            if (!panelInventory_.isObject()) throw std::runtime_error("Studio layout is loading");
            return panelInventory_;
        },true});
    // editor_ui / editor_ui_state: background UI checks without pointer focus (docs/agents/contracts/build-testing.md).
    session_->workspace().registerOp({"editor_ui","Open a Studio panel, press a view toggle in it and choose dropdown options, without the pointer or window focus. "
        "Returns a request number; read the outcome and the panel's dropdowns and views with editor_ui_state.",
        Json::parse(R"({"properties":{"panel":{"type":"string"},"view":{"type":"string"},"model":{"type":"string"},"choose":{"type":"array","maxItems":16,"items":{"type":"object","properties":{"label":{"type":"string"},"value":{"type":"string"}},"required":["label","value"]}}}})"),[this](const Json& params){
            if (!panelInventory_.isObject()) throw std::runtime_error("Studio layout is loading");
            Json command=Json::object();
            if (params.has("panel")) {
                const auto id=currentPanelId(params.getStr("panel"));
                bool found=false;
                for (const auto& panel:panelInventory_["windows"].items())
                    if (panel.getStr("id")==id) {found=true;break;}
                if (!found) throw std::runtime_error("unknown window (see editor_windows)");
                command.set("panel",Json::string(id));
            }
            for (const char* key:{"view","model"}) if (params.has(key)) {
                const auto value=params.getStr(key);
                if (value.empty() || value.size()>200) throw std::runtime_error(std::string("invalid ")+key);
                command.set(key,Json::string(value));
            }
            if (params.has("choose")) {
                const auto& rows=params["choose"];
                if (!rows.isArray() || rows.size()>16) throw std::runtime_error("choose takes at most 16 {label,value} rows");
                for (const auto& row:rows.items())
                    if (row.getStr("label").empty() || row.getStr("label").size()>200 || !row.has("value") || row.getStr("value").size()>200)
                        throw std::runtime_error("each choose row needs a label and a value");
                command.set("choose",rows);
            }
            if (!command.has("panel") && !command.has("view") && !command.has("model") && !command.has("choose"))
                throw std::runtime_error("give panel, view, model or choose");
            return requestUiAutomation(std::move(command),"UI change requested; poll editor_ui_state until done");
        },true});
    session_->workspace().registerOp({"editor_ui_state","Outcome of the last editor_ui request: done, ok or error, the window and the panel's dropdowns (label, value, options) and views (label, pressed).",
        Json::object(),[this](const Json&){
            if (!uiAutomationRequest_) throw std::runtime_error("No editor_ui request yet");
            return uiAutomationReport_;
        },true});
    session_->workspace().registerOp({"play_status","Read the running Game window match.",
        Json::object(),[this](const Json&){return game_?game_->playStatus():Json::parse(R"({"playing":false})");},true});
    registerEditorToolPorts();
    auto& workspace=session_->workspace();
    for (const auto& registered:workspace.ops()) {
        if (registered.name!="view_postfx") continue;
        auto op=registered;
        op.fn=[this](const Json& params) {
            auto quality=postQuality_;
            if (params.has("quality") && !render::parsePrismaQuality(params.getStr("quality"),quality))
                throw std::runtime_error("Choose off, low, medium or high for preview quality.");
            if (params.has("scene") && params["scene"].type()!=Json::Type::Bool)
                throw std::runtime_error("Scene visibility must be a boolean.");
            if (params.has("quality")) gamePostOverride_=true;
            postQuality_=quality;
            postInScene_=params.getBool("scene",postInScene_);
            Json out=Json::object();
            out.set("ok",Json::fromBool(true));
            out.set("quality",Json::string(render::prismaQualityName(quality)));
            out.set("scene",Json::fromBool(postInScene_));
            out.set("gameOverride",Json::fromBool(gamePostOverride_));
            if (params.has("quality") || params.has("scene")) sendEventPayload("postfx.preview",out);
            return out;
        };
        workspace.registerOp(std::move(op));
        break;
    }
    for (const auto* name : {"modeling_preview", "animation_preview"}) {
        auto& ws = session_->workspace();
        for (auto op : ws.ops()) {
            if (op.name != name) continue;
            op.fn = [this](const Json& params) {
                auto state = session_->workspace().call("modeling_get", params);
                if (state.has("error")) return state;
                if (params.has("expectedRevision") && params.getInt("expectedRevision") != state.getInt("revision"))
                    throw std::runtime_error("preview revision conflict");
                StudioModelingPreview preview;
                auto pixels = preview.frame(state["document"], params);
                auto png = encodePng(pixels, preview.Side, preview.Side);
                if (png.empty()) throw std::runtime_error("Modeling preview PNG encoding failed");
                Json result = Json::object();
                result.set("revision", state["revision"]);
                result.set("png_base64", Json::string(editor::base64Encode(png)));
                result.set("width", Json::number(int64_t(preview.Side)));
                result.set("height", Json::number(int64_t(preview.Side)));
                return result;
            };
            ws.registerOp(std::move(op));
            break;
        }
    }
    for(const bool rig:{false,true}){
        session_->workspace().registerOp({rig?"rig_runtime_status":"animation_runtime_status",
            "Read animation contact and climbing diagnostics from the current play-test.",Json::object(),
            [this](const Json&){
                if(!game_ || game_->launchPlan().project!=session_->workspace().project.dir)return Json::array();
                return game_->animationRuntimeStatus();
            },true});
        session_->workspace().registerOp({rig?"rig_editor_open":"animation_editor_open",
            "Open a saved or inline animation graph; refuses replacement of unsaved edits.",
            Json::parse(R"({"type":"object","properties":{"name":{"type":"string"},"graph":{"type":"object"}}})"),
            [this,rig](const Json& params){
                auto& ws=session_->workspace();
                if(ws.project.dir.empty())throw std::runtime_error("Open a project first");
                {
                    std::lock_guard lock(animationEditorMutex_);
                    const auto& state=animationEditors_[rig?1:0];
                    if(state.getStr("project")==ws.project.dir && state.getStr("lifetime")==std::to_string(ws.projectLifetime()) &&
                       state.getBool("dirty"))throw std::runtime_error("Save or discard current edits");
                }
                const auto name=params.getStr("name","untitled");
                if(name.empty() || name.size()>64 || name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-")!=std::string::npos)
                    throw std::runtime_error("Invalid animation asset name");
                const bool supplied=!params["graph"].isNull();
                Json request=Json::object();
                request.set("name",Json::string(name));
                Json graph=params["graph"];
                bool exists=!supplied;
                if(supplied){
                    if(!graph.isObject() || graph.dump().size()>256*1024)throw std::runtime_error("Invalid animation graph");
                    const auto list=ws.call("animation_graph_list",Json::object());
                    if(list.has("error"))return list;
                    for(const auto& entry:list["graphs"].items())if(entry.str()==name){exists=true;break;}
                }
                if(exists){
                    const auto asset=ws.call("animation_graph_get",request);
                    if(asset.has("error"))return asset;
                    request.set("revision",asset["revision"]);
                    if(!supplied)graph=asset["graph"];
                }
                editor::animation::sort(graph);
                request.set("graph",std::move(graph));
                request.set("inline",Json::fromBool(supplied));
                request.set("project",Json::string(ws.project.dir));
                request.set("panel",Json::string(rig?"anim_rig":"anim_graph"));
                sendEventPayload("animation.graphOpen",request);
                Json result=Json::object();result.set("ok",Json::fromBool(true));return result;
            },true});
        session_->workspace().registerOp({rig?"rig_editor_status":"animation_editor_status",
            "Read the HTML editor draft, evaluated local pose and contact diagnostics.",Json::object(),
            [this,rig](const Json&){
                const auto& ws=session_->workspace();
                std::lock_guard lock(animationEditorMutex_);
                const auto& state=animationEditors_[rig?1:0];
                const bool current=state.getStr("project")==ws.project.dir &&
                    state.getStr("lifetime")==std::to_string(ws.projectLifetime());
                auto result=ws.animationPreviews->editorStatus(ws.project.dir,rig,current?state.getInt("token",-1):-1);
                result.set("graph",current?state["graph"]:Json{});
                result.set("dirty",Json::fromBool(current && state.getBool("dirty")));
                result.set("error",Json::string(current?state.getStr("error"):""));
                return result;
            },true});
    }
    session_->workspace().registerOp({"animation_editor","Open an authoring model's clips or embedded graph in HTML Studio.",
        Json::parse(R"({"type":"object","properties":{"name":{"type":"string","default":"robot"},"tab":{"enum":["clips","graph"],"type":"string"}}})"),
        [this](const Json& params){
            const auto tab=params.getStr("tab","clips");
            if(tab!="clips"&&tab!="graph")throw std::runtime_error("Choose clips or graph");
            Json args=Json::object();args.set("name",Json::string(params.getStr("name","robot")));
            auto state=session_->workspace().call("modeling_get",args);
            if(state.has("error"))return state;
            args.set("project",Json::string(session_->workspace().project.dir));
            args.set("tab",Json::string(tab));
            sendEventPayload("animation.authoringOpen",args);
            return state;
        },true});
    registerStudioOverlayPlan(*session_, encodePng, [this](const Json& state, bool reveal) {
        sendEventPayload("overlay.preview", state);
        if (reveal) sendEventPayload("ui.showPanel", Json::parse(R"({"panel":"overlays"})"));
    });
    session_->setSceneViewAgentProvider([this](const std::string& name,const Json& args){return sceneViewAgentRequest(name,args);});
    // JS plugin operations called by an agent: every Studio page hears it, the first to claim runs it (P5).
    session_->setPluginOpForwarder([this](const Json& call){sendEventPayload("plugin.op",call);});
    session_->setPreviewAgentProvider([this](uint64_t connection,const Json& args){return runPreviewAgent(connection,args);},
        [this](uint64_t connection){closePreviewOwner(previewAgentOwner(connection));});
    session_->setMaterialSlotProvider([this](const std::string& asset) {
        return preview_ ? onScene([&] { return preview_->modelMaterialSlots(asset); }) : std::vector<std::string>{};
    });
    session_->setTextureGraphGpuProvider([this](editor::Workspace& ws,const Json& p){return textureGraphGpu(ws,p);});
    // Workspace::toolList is the common aiversemcp discovery surface.
    // Authenticated agent calls and HTML5 buttons use the same runtime
    // commands, compiled graph validation and render-thread ownership.
    editor::registerStudioPlayTools(session_->workspace(), [this](const std::string& method, const Json& params) {
        return localPlayOperation(method, params, agentPlayReview_);
    });
    editor::registerLightBakeRuntimeOps(session_->workspace(),[this](const std::string& name,const Json& params){
        return linkedLightBake(name,params);
    });
    session_->workspace().setSpectraPreviewHandler([this](const Json& p) {
        return runSpectraPreview(p);
    });
}
StudioHost::~StudioHost() { shutdown(); }
void StudioHost::cancelSpectraCapture() {
    auto shot=std::move(fxShot_);
    if(shot){std::lock_guard<std::mutex> lock(shot->mutex);shot->cancelled=true;}
}
void StudioHost::ensurePreviewRenderer(){
    if(!*alive_||projectLoading_||session_->workspace().project.dir.empty())
        throw std::runtime_error("Preview requires an open project");
    if(!renderThread_){
        const char* threaded=std::getenv("AIVERSE_STUDIO_RENDER_THREAD");
        renderThread_=std::make_unique<StudioRenderThread>(
            [this]{renderSceneFrame();},!(threaded&&std::string(threaded)=="0"));
    }
    onScene([&]{platform_.sceneThreadScope([&]{
        if(!previewRenderer_)previewRenderer_=std::make_unique<StudioPreviewRenderer>([]()->std::unique_ptr<gfx::Device>{
#if defined(__APPLE__)
            return gfx::createMetalDevice(nullptr);
#elif defined(AIVERSE_WITH_VULKAN)
            std::string error;
            auto device=gfx::createVulkanDevice(gfx::VulkanWindow{},&error);
            if(!device)throw std::runtime_error("Studio preview offscreen Vulkan: "+error);
            return device;
#else
            throw std::runtime_error("Studio preview offscreen backend unavailable");
#endif
        });
    });});
}
StudioPreviewRenderer::Snapshot StudioHost::capturePreviewSnapshot(const std::string& relativeMap){
    if(!*alive_||projectLoading_)throw std::runtime_error("Preview project unavailable");
    const auto& ws=session_->workspace();
    auto document=session_->sceneDocument();
    if(document.project.empty()||document.project!=ws.project.dir||!ws.project.rulesError.empty())
        throw std::runtime_error("Preview requires valid project rules");
    std::shared_ptr<const editor::MapDoc> map;
    if(relativeMap.empty()){
        if(document.path.empty()||document.historyEpoch.empty()||document.path!=ws.map.path||document.revision!=ws.map.revision)
            throw std::runtime_error("Preview requires a current map document");
        auto copy=std::make_shared<editor::MapDoc>();
        copy->data=ws.map.data;copy->path=ws.map.path;copy->revision=ws.map.revision;
        map=std::move(copy);
    }else{
        std::string issue;
        map=editor::MapDoc::loadPreview(ws.project.dir,relativeMap,&issue);
        if(!map)throw std::runtime_error("Preview map: "+issue);
        document.path=map->path;document.historyEpoch=map->historyEpoch();document.revision=map->revision;
    }
    const bool worldSpace=map->data.worldSpace;
    return {document,std::move(map),ws.project.rulesJson,ws.project.manifest["postfx"],
            worldSpace,float(ws.project.rules.levelHeight.toDouble())};
}
StudioHost::PreviewBinding& StudioHost::requirePreviewBinding(PreviewId owner,PreviewId id){
    auto it=previewBindings_.find(id);
    if(!owner||it==previewBindings_.end()||it->second.owner!=owner)
        throw std::invalid_argument("Unknown preview session");
    return it->second;
}
void StudioHost::refreshPreviewBinding(PreviewId id,PreviewBinding& binding,bool reload){
    if(!*alive_||projectLoading_)throw std::runtime_error("Preview project unavailable");
    const auto& ws=session_->workspace();
    if(previewProjectLifetime_!=ws.projectLifetime()||binding.source.document.project!=ws.project.dir||!ws.project.rulesError.empty())
        throw std::runtime_error("Preview project or rules unavailable");
    auto next=binding.source;
    if(reload||(binding.relativeMap.empty()&&next.document!=session_->sceneDocument()))
        next=capturePreviewSnapshot(binding.relativeMap);
    else{
        next.rules=ws.project.rulesJson;
        next.gamePost=ws.project.manifest["postfx"];
        next.levelHeight=float(ws.project.rules.levelHeight.toDouble());
    }
    const bool settingsChanged=next.rules!=binding.source.rules||next.gamePost!=binding.source.gamePost||
        next.levelHeight!=binding.source.levelHeight;
    onScene([&]{
        previewRenderer_->update(binding.owner,id,next.document,binding.camera);
        if(settingsChanged)previewRenderer_->invalidate(binding.owner,id);
        previewNeedsService_.store(previewRenderer_->needsService());
    });
    binding.source=std::move(next);
}
StudioHost::PreviewId StudioHost::openPreviewSession(PreviewId owner,const PreviewCamera& camera,const std::string& relativeMap){
    if(!*alive_||projectLoading_)throw std::runtime_error("Preview project unavailable");
    reapPreviewProjects();
    previewProjectLifetime_=session_->workspace().projectLifetime();
    if(!owner||previewBindings_.size()>=StudioPreviewSessions::maxSessions)
        throw std::invalid_argument("Invalid or exhausted preview owner");
    ensurePreviewRenderer();
    auto source=capturePreviewSnapshot(relativeMap);
    const auto id=onScene([&]{return previewRenderer_->open(owner,source.document,camera);});
    try{
        PreviewBinding binding{owner,camera,relativeMap,std::move(source),{}, {}};
        if(!loadPreviewInputProfile(binding.input))platform_.log("Invalid Studio preview input profile; using defaults");
        previewBindings_.emplace(id,std::move(binding));
    }
    catch(...){onScene([&]{previewRenderer_->close(owner,id);});throw;}
    return id;
}
void StudioHost::reloadPreviewSession(PreviewId owner,PreviewId session){
    auto& binding=requirePreviewBinding(owner,session);
    refreshPreviewBinding(session,binding,true);
}
void StudioHost::updatePreviewSession(PreviewId owner,PreviewId session,const PreviewCamera& camera){
    auto& binding=requirePreviewBinding(owner,session);
    const auto previous=binding.camera;
    binding.camera=camera;
    try{refreshPreviewBinding(session,binding);}
    catch(...){binding.camera=previous;throw;}
}
std::optional<StudioHost::PreviewId> StudioHost::submitPreviewFrame(PreviewId owner,PreviewId session,int width,int height){
    auto& binding=requirePreviewBinding(owner,session);
    refreshPreviewBinding(session,binding);
    auto source=binding.source;
    return onScene([&]{
        std::optional<PreviewId> ticket;
        platform_.sceneThreadScope([&]{ticket=previewRenderer_->submit(owner,session,width,height,std::move(source));});
        previewNeedsService_.store(previewRenderer_->needsService());
        return ticket;
    });
}
void StudioHost::schedulePreviewService(){
    if(!renderThread_||!previewNeedsService_.load())return;
    renderThread_->kickAux([this]{
        if(!previewRenderer_){previewNeedsService_.store(false);return;}
        platform_.sceneThreadScope([&]{previewRenderer_->service();});
        previewNeedsService_.store(previewRenderer_->needsService());
    });
}
std::vector<StudioPreviewRenderer::Output> StudioHost::pollPreviewFrames(PreviewId owner){
    if(!previewRenderer_||projectLoading_||!*alive_)return {};
    // Refresh before delivery so a rules-only change or authored map edit
    // cannot publish a result for the previous source generation.
    for(auto& [id,binding]:previewBindings_)
        if(binding.owner==owner)refreshPreviewBinding(id,binding);
    return onScene([&]{return previewRenderer_->take(owner);});
}
Json StudioHost::pickPreviewFrame(PreviewId owner,PreviewId session,PreviewId ticket,PreviewId generation,double u,double v){
    auto& binding=requirePreviewBinding(owner,session);
    refreshPreviewBinding(session,binding);
    auto result=onScene([&]{return previewRenderer_->select(owner,session,ticket,generation,u,v);});
    if(result.getBool("available")&&!binding.extensionWidget.empty()){
        try{
            const auto status=session_->previewExtensionPick(binding.extensionWidget,result);
            if(!status.empty())result.set("extensionStatus",Json::string(status));
        }catch(const std::exception& e){result.set("extensionError",Json::string(e.what()));}
    }
    return result;
}
void StudioHost::closePreviewSession(PreviewId owner,PreviewId session){
    requirePreviewBinding(owner,session);
    onScene([&]{platform_.sceneThreadScope([&]{previewRenderer_->close(owner,session);});
        previewNeedsService_.store(previewRenderer_->needsService());});
    releaseNativePreviewPad(session);
    previewBindings_.erase(session);
}
void StudioHost::closePreviewOwner(PreviewId owner){
    if(previewRenderer_)onScene([&]{platform_.sceneThreadScope([&]{previewRenderer_->closeOwner(owner);});
        previewNeedsService_.store(previewRenderer_->needsService());});
    if(auto it=previewBindings_.find(nativePadPreview_);it!=previewBindings_.end()&&it->second.owner==owner)releaseNativePreviewPad();
    std::erase_if(previewBindings_,[&](const auto& item){return item.second.owner==owner;});
}
bool StudioHost::retirePreviewRenderer(){
    previewPackageScopes_.revokeAll();
    platform_.closePreviewPackageWindows();
    previewWebOwners_.clear();
    releaseNativePreviewPad();studioNativePad_={};studioNativePadIndex_=-1;studioNativePadPolled_=-1;
    previewBindings_.clear();
    if(!previewRenderer_)return true;
    return onScene([&]{
        bool safe=false;
        platform_.sceneThreadScope([&]{
            safe=previewRenderer_->shutdown();
            previewNeedsService_.store(false);
            if(safe)previewRenderer_.reset();
        });
        return safe;
    });
}
void StudioHost::shutdown() {
    placeGroup_.shutdown();
    wizardDictation_.cancel();
    *alive_ = false;
    previewPackageScopes_.revokeAll();
    platform_.closePreviewPackageWindows();
    retireBuildingPanelPreview();
    cancelSpectraCapture();
    if(session_) {
        session_->setPreviewAgentProvider({},{});
        session_->setPluginOpForwarder({});
        editor::registerLightBakeRuntimeOps(session_->workspace());
        session_->workspace().setSpectraPreviewHandler({});
        editor::registerStudioPlayTools(session_->workspace());
    }
    // Release editor-only EVOLVE scratch even if the webview never sends pagehide.
    wpNumericPreview_=Json();
    wpPreviewOwner_.clear();
    wpPreviewSelection_.clear();
    wpPreviewRevision_=-1;
    wpPivotSelection_.clear();
    wpCustomPivot_=false;
    wpDrag_={};
    game_.reset(); // hosted client and its device retire before the native surface
    if(previewRenderer_){
        // Normal close/project switch has already proved retirement.
        // Forced shutdown is the last resort; destructor quarantines unsafe
        // slots on the owner rather than freeing their GPU resources.
        bool safe=false;
        try{safe=retirePreviewRenderer();}catch(const std::exception& e){platform_.log(e.what());}
        if(!safe){
            platform_.log("Studio preview GPU retirement failed during forced shutdown");
            try{onScene([&]{platform_.sceneThreadScope([&]{previewRenderer_.reset();});});}
            catch(...){(void)previewRenderer_.release();}
        }
    }
    if (renderThread_) {
        // The Scene and its GPU resources are released on their owner thread, then the thread stops.
        try { renderThread_->invoke([&] { natureSurface_.renderer.reset(); gpuEmitterSurface_.renderer.reset(); effectFileSurface_.renderer.reset(); lightingSurface_.renderer.reset(); lensSurface_.renderer.reset(); attachmentSurface_.renderer.reset(); sourceModelSurface_.renderer.reset(); importedClipSurface_.renderer.reset(); animationGraphSurface_.renderer.reset(); animationRigSurface_.renderer.reset(); appearanceSurface_.renderer.reset(); characterSurface_.renderer.reset(); facialRigSurface_.renderer.reset(); materialSurface_.renderer.reset(); shaderSurface_.renderer.reset(); fxPreview_.reset(); preview_.reset(); }); } catch (const std::exception&) {}
        renderThread_->stop();
        renderThread_.reset();
    }
    fxPreview_.reset();
    preview_.reset(); // GPU resources before the native view
}

// ---------------------------------------------------------------- events
void StudioHost::sendEventPayload(const std::string& event, const Json& payload) {
    Json packet = Json::object();
    packet.set("event", Json::string(event));
    packet.set("payload", payload);
    platform_.evaluateScript("window.__aiverseReceive && window.__aiverseReceive(" + packet.dump(-1) + ");", false);
}
void StudioHost::sendEvent(const std::string& event, const std::string& message) {
    Json payload = Json::object();
    payload.set("message", Json::string(message));
    sendEventPayload(event, payload);
}
void StudioHost::sendReply(const Json& reply) {
    platform_.evaluateScript("window.__aiverseReceive && window.__aiverseReceive(" + reply.dump(-1) + ");", true);
}
void StudioHost::sendError(const Json& id, const std::string& message) {
    Json r = Json::object();
    r.set("id", id);
    r.set("error", Json::string(message));
    sendReply(r);
}
Json StudioHost::request(const char* method, Json params) {
    Json r = Json::object();
    r.set("id", Json::number(int64_t(0)));
    r.set("method", Json::string(method));
    r.set("params", std::move(params));
    return session_->dispatch(r);
}
void StudioHost::sendLoading(const std::string& phase, const std::string& message, int done, int total) {
    Json payload = Json::object();
    payload.set("phase", Json::string(phase));
    payload.set("message", Json::string(message));
    payload.set("done", Json::number(int64_t(done)));
    payload.set("total", Json::number(int64_t(total)));
    payload.set("active", Json::fromBool(phase != "done"));
    sendEventPayload("project.loading", payload);
}
void StudioHost::sendProjectCancelled(int64_t requestId) {
    Json reply = Json::object();
    reply.set("id", Json::number(requestId));
    Json payload = Json::object();
    payload.set("cancelled", Json::fromBool(true));
    payload.set("snapshot", Json());
    reply.set("result", std::move(payload));
    sendReply(reply);
}

// ---------------------------------------------------------------- images
bool StudioHost::readImage(const fs::path& file, int& w, int& h, std::vector<uint8_t>& rgba) {
    std::error_code ec;
    if (!fs::is_regular_file(file, ec) || fs::file_size(file, ec) > 64ull * 1024 * 1024) return false;
    std::ifstream in(file, std::ios::binary);
    const std::string bytes((std::istreambuf_iterator<char>(in)), {});
    int n = 0;
    if (stbi_uc* px = stbi_load_from_memory(reinterpret_cast<const stbi_uc*>(bytes.data()), int(bytes.size()), &w, &h, &n, 4)) {
        rgba.assign(px, px + size_t(w) * size_t(h) * 4);
        stbi_image_free(px);
        return w > 0 && h > 0;
    }
    return platform_.decodeImage(file, w, h, rgba) && w > 0 && h > 0 && rgba.size() >= size_t(w) * size_t(h) * 4;
}
std::string StudioHost::imageDataUrl(const fs::path& file, int maxSide, bool jpeg) {
    int w = 0, h = 0, ow = 0, oh = 0;
    std::vector<uint8_t> rgba;
    if (!readImage(file, w, h, rgba)) return {};
    const auto fitted = fitImage(rgba, w, h, maxSide, ow, oh);
    const std::string data = jpeg ? encodeJpeg(fitted, ow, oh, 80) : encodePng(fitted, ow, oh);
    if (data.empty()) return {};
    return std::string(jpeg ? "data:image/jpeg;base64," : "data:image/png;base64,") + editor::base64Encode(data);
}

// ---------------------------------------------------------------- project
// Splash while a project opens: the game's own name, splash art (game.json "splash": background, image, first
// logo) or icon, read straight from game.json before the project loads. Images go as small data URLs.
void StudioHost::sendProjectSplash(const std::string& path) {
    Json payload = Json::object();
    std::error_code ec;
    fs::path dir = fs::path(path);
    if (fs::is_regular_file(dir, ec)) dir = dir.parent_path();
    payload.set("path", Json::string(dir.string()));
    payload.set("name", Json::string(dir.filename().string()));
    auto image = [&](const std::string& rel, int maxSide, bool jpeg) -> std::string {
        if (rel.empty() || rel.find("..") != std::string::npos) return {};
        return imageDataUrl(dir / fs::path(rel), maxSide, jpeg);
    };
    try {
        const Json m = Json::parseFile((dir / "game.json").string());
        if (!m.getStr("name").empty()) payload.set("name", Json::string(m.getStr("name")));
        payload.set("module", Json::string(m.getStr("genre", m.getStr("module", "game"))));
        payload.set("maps", Json::number(int64_t(m["maps"].isArray() ? m["maps"].size() : 0)));
        const Json& sp = m["splash"];
        if (sp.isObject()) {
            if (sp["background"].isString()) payload.set("background", Json::string(sp.getStr("background")));
            const std::string art = image(sp.getStr("image"), 1280, true);
            if (!art.empty()) payload.set("art", Json::string(art));
            if (sp["logos"].isArray()) for (const auto& l : sp["logos"].items()) {
                const std::string logo = image(l.getStr("image"), 512, false);
                if (!logo.empty()) { payload.set("logo", Json::string(logo)); break; }
            }
        }
        if (!payload.has("logo")) {
            const std::string icon = image(m.getStr("icon"), 256, false);
            if (!icon.empty()) payload.set("logo", Json::string(icon));
        }
    } catch (const std::exception&) {}
    // Automation: keep the finished splash up for N seconds (screenshots of the splash design).
    if (const char* hold = std::getenv("AIVERSE_STUDIO_SPLASH_HOLD")) payload.set("holdMs", Json::number(std::atof(hold) * 1000.0));
    sendEventPayload("project.splash", payload);
}
void StudioHost::webReady() {
    if (pendingProject_.empty()) return;
    const std::string project = pendingProject_;
    pendingProject_.clear();
    openProject(project, -1);
}
// Opens a project on a background thread (the UI shows the splash), then resumes the Scene, which streams
// models in with a per-frame budget. requestId < 0: --project / last project.
void StudioHost::openProject(const std::string& path, int64_t requestId) {
    wizardDictation_.cancel();
    if (projectLoading_) return;
    if(preview_&&!textureGraphScope_.empty()){
        try{onScene([&]{preview_->invalidateTextureGraphProject();});}catch(const std::exception& e){if(requestId>=0)sendError(Json::number(requestId),e.what());return;}
        textureGraphWork_=true;textureGraphScope_.clear();
    }
    cancelScenePointer();
    // A temporary building Model belongs to the previous project's
    // renderer epoch. Retire it BEFORE the Workspace changes, even
    // when the generator panel is not mounted and cannot send Stop.
    if(preview_){
        std::string issue;
        const bool retired=onScene([&]{
            return preview_->setBuildingPreview({},&issue);
        });
        if(!retired){
            if(requestId>=0)
                sendError(Json::number(requestId),issue);
            else platform_.log("Building preview retirement blocks project switch: "+issue);
            return;
        }
    }
    retireBuildingPanelPreview();
    buildingGraphOverlayScene_=0;rebuildOverlay();
    session_->setBuildingGraphReader({});session_->setBuildingModuleReader({});
    if(!session_->workspace().project.dir.empty() && session_->workspace().project.dir!=path) {
        auto& remote=editor::physis_remote::link();
        if(remote.attached() || remote.authenticating())remote.disconnect();
    }
    try{
        if(!retirePreviewRenderer())throw std::runtime_error("Preview GPU retirement blocks project switch; retry");
    }catch(const std::exception& e){
        if(requestId>=0)sendError(Json::number(requestId),e.what());
        else platform_.log(e.what());
        return;
    }
    sceneNavigation_.cancelMotion();scenePadIndex_=-1;scenePadTime_=0;
    markupFreshRecheck_.clear();markupFreshArmReview_.clear();markupRecheckReview_.clear();markupRetentionReview_.clear();
    gameMarkupDrawing_.clear();sceneMarkupDrawing_.clear();
    projectLoading_ = true;
    ++packageProjectEpoch_;
    cancelSpectraCapture(); // invalidate old project callbacks before opening
    if (game_) game_->stop();
    wpLiveSnapshot_=Json();wpLivePlanetProject_.clear();wpLivePlanetMapPath_.clear();wpLivePlanetRevision_=0;wpLiveRefresh_=0;
    rebuildOverlay();
    clearPlayReviews();
    sendProjectSplash(path);
    sendLoading("project", "Opening " + fs::path(path).filename().string(), 0, 0);
    StudioSession* session = session_.get();
    auto snapshot = std::make_shared<Json>();
    auto error = std::make_shared<std::string>();
    auto alive = alive_;
    platform_.runInBackground(
        [session, path, snapshot, error] {
            try { *snapshot = session->openProject(path); }
            catch (const std::exception& e) { *error = e.what(); }
        },
        [this, alive, requestId, snapshot, error] {
            if (!*alive) return;
            // Reopening the same directory is a new preview lifetime too.
            // Invalidate on successful project open before accepting commands.
            if(error->empty()&&fxPreview_)onScene([&]{fxPreview_.reset();});
            projectLoading_ = false;
            if (preview_) onScene([&] { preview_->resetCamera(); });
            mapSnapshot_.reset(); rulesSnapshot_.reset();
            lastLoadDone_ = lastLoadTotal_ = -1;
            if (requestId >= 0) {
                Json reply = Json::object();
                reply.set("id", Json::number(requestId));
                if (!error->empty()) reply.set("error", Json::string(*error));
                else {
                    Json payload = Json::object();
                    payload.set("cancelled", Json::fromBool(false));
                    payload.set("snapshot", *snapshot);
                    reply.set("result", payload);
                }
                sendReply(reply);
            }
            if (!error->empty()) {
                platform_.log("AIVERSE open project failed: " + *error);
                sendLoading("error", *error, 0, 0);
            } else {
                frameHistory_.clear();
                simulationMsSinceSceneFrame_ = 0;
                lastSceneFrame_ = 0;
                sceneFrameMs_ = 0;
                platform_.rememberLastProject(session_->workspace().project.dir);
                // Scene models stream in next; the tick reports their progress.
                sendLoading("scene", "Preparing scene", 0, 0);
                loadingShown_ = true;
            }
            sendEvent("workspace.changed", "");
        });
}
bool StudioHost::confirmWindowClose() {
    auto& ws = session_->workspace();
    if (ws.building()) {
        const int choice = platform_.chooseAction("A build is running",
            "Closing Studio ends the build. Wait for it to finish, or stop it now.",
            {"Wait and Close", "Stop Build and Close"});
        if (choice == 0) { closeAfterBuild_ = true; platform_.log("Studio closes when the build ends"); return false; }
        if (choice != 1) return false;
        closeAfterBuild_ = false;
        ws.cancelBuild(); // same path as the Build panel's Cancel; ~Workspace joins the build thread
    }
    if (!confirmClose()) { closeAfterBuild_ = false; return false; }
    return true;
}
bool StudioHost::confirmClose() {
    const auto& ws = session_->workspace();
    if ((ws.map.dirty||ws.project.rulesDirty||ws.project.manifestDirty)&&
        !platform_.confirmDiscardChanges("Discard unsaved changes?", "Save the current document first to keep your changes.", "Discard Changes"))
        return false;
    try{
        if(retirePreviewRenderer())return true;
        platform_.log("Preview GPU retirement blocks window close; retry");
    }catch(const std::exception& e){platform_.log(e.what());}
    return false;
}

// ---------------------------------------------------------------- tick
void StudioHost::startGame(const StudioGameLaunch& plan) {
    if (!game_) game_=std::make_unique<StudioGameSurface>(platform_.createDevice(StudioSurface::Game));
    wpLiveSnapshot_=Json();wpLivePlanetProject_.clear();wpLivePlanetMapPath_.clear();wpLivePlanetRevision_=0;wpLiveRefresh_=0;
    buildingGraphOverlayScene_=0;rebuildOverlay();
    session_->setBuildingGraphReader({});session_->setBuildingModuleReader({});
    clearPlayReviews();
    gameMarkupDrawing_.clear();
    markupFreshRecheck_.cancelCapture("game");
    gameMarkupPreview_.reset();
#if !defined(NDEBUG)
    gameMarkupScope_.reset();
    gameMarkupLaunchProject_=plan.project;
    gameMarkupLaunchHash_=markupProjectHash(plan.project);
#endif
    game_->start(plan, engineRoot_ + "/engine/assets");
#if !defined(NDEBUG)
    if(gameMarkupLaunchHash_!=markupProjectHash(plan.project))gameMarkupLaunchHash_.reset();
#endif
    if(plan.map){
        wpLivePlanetProject_=plan.project;
        wpLivePlanetMapPath_=session_->workspace().map.path;
        wpLivePlanetRevision_=session_->workspace().map.revision;
    }
    rebuildOverlay();
    gameFrameTime_ = 0;
}
void StudioHost::stopGame() {
    gameMarkupDrawing_.clear();
    markupFreshRecheck_.cancelCapture("game");
    gameMarkupPreview_.reset();
#if !defined(NDEBUG)
    gameMarkupScope_.reset();
    gameMarkupLaunchHash_.reset();
    gameMarkupOutcomeArchive_.reset();
    gameMarkupLaunchProject_.clear();
#endif
    if (!game_) return;
    buildingGraphOverlayScene_=0;
    session_->setBuildingGraphReader({});session_->setBuildingModuleReader({});
    clearPlayReviews();
    game_->stop();
    wpLiveSnapshot_=Json();
    wpLivePlanetMapPath_.clear();
    rebuildOverlay();
}
Json StudioHost::gameState(bool includeScriptErrors) {
    if (game_) {auto out=game_->state(includeScriptErrors);out.set("canReviewPlayChanges",Json::fromBool(game_->canReview(session_->workspace())));return out;}
    auto out = Json::parse(R"({"paused":false,"canControl":false,"canStep":false,"active":false,"loading":false,"progress":0,"inMatch":false,"tick":0,"error":""})");
    out.set("device", StudioGameDevice{}.json());
    return out;
}
void StudioHost::reconcileGameInputFocus(){
    const bool focused=game_&&platform_.gameFocused();
    if(focused&&!gameInputFocused_){
        cancelScenePointer();
        releaseNativePreviewPad();
        sceneInputGeneration_.retire();
    }
    gameInputFocused_=focused;
}
void StudioHost::gameEvent(const platform::Event& event) {
    reconcileGameInputFocus();
    if (game_ && platform_.surfaceDrawable(StudioSurface::Game)) game_->event(event);
}
void StudioHost::surfaceDetached(StudioSurface surface) {
    if (surface == StudioSurface::Scene) { closeSceneMarkup();cancelScenePointer();scenePadIndex_=-1;scenePadTime_=0;placement_ = {}; readyEmitted_ = false; }
    else if(surface>=StudioSurface::Material) {
        auto& asset=assetSurface(surface);
        asset.placement={};
        if(asset.renderer)onScene([&]{asset.renderer.reset();});
    }
    else if(surface == StudioSurface::Fx) {
        fxPlacement_={};fxSurfaceVisible_=false;
        cancelSpectraCapture();
        if(fxPreview_)onScene([&]{fxPreview_.reset();});
    }
    else { gamePlacement_ = {}; if (game_) game_->suspend(); }
}
void StudioHost::restartGame() {
    clearPlayReviews();
    if(!game_->state().getBool("active"))throw std::runtime_error("Start a game before restarting");
    buildingGraphOverlayScene_=0;session_->setBuildingGraphReader({});session_->setBuildingModuleReader({});rebuildOverlay();
    const auto old=game_->launchPlan();
    if (old.localSeat && old.sourceMap!=session_->workspace().map.path)
        throw std::runtime_error("Select a player on the current map before restarting");
    auto plan=studioGameLaunch(session_->workspace(),old.map.has_value(),old.localSeat);
    plan.camera=old.camera;
    gameMarkupDrawing_.clear();
    markupFreshRecheck_.cancelCapture("game");
    gameMarkupPreview_.reset();
#if !defined(NDEBUG)
    gameMarkupScope_.reset();
    gameMarkupLaunchProject_=plan.project;
    gameMarkupLaunchHash_=markupProjectHash(plan.project);
#endif
    game_->start(plan,engineRoot_+"/engine/assets");gameFrameTime_=0;
#if !defined(NDEBUG)
    if(gameMarkupLaunchHash_!=markupProjectHash(plan.project))gameMarkupLaunchHash_.reset();
#endif
    wpLivePlanetProject_=plan.project;
    wpLivePlanetMapPath_=plan.map?session_->workspace().map.path:std::string{};
    wpLivePlanetRevision_=plan.map?session_->workspace().map.revision:0;
    wpLiveSnapshot_=Json();wpLiveRefresh_=0;rebuildOverlay();
}

void StudioHost::pollScriptChanges() {
    auto& ws = session_->workspace();
    const auto& project = ws.project.dir;
    const double now = platform_.now();
    const bool baseline = project != scriptWatchProject_;
    if (!baseline && now < nextScriptPoll_) return;
    nextScriptPoll_ = now + 1.0;
    std::map<std::string,fs::file_time_type> stamps;
    std::error_code ec;
    const auto root = fs::path(project) / "scripts";
    if (!project.empty() && fs::exists(root,ec) && !fs::is_symlink(root,ec)) {
        for (fs::recursive_directory_iterator it(root,ec), end; !ec && it!=end; it.increment(ec)) {
            const auto& file = *it;
            if (file.path().extension() != ".lua" || file.is_symlink(ec) || !file.is_regular_file(ec)) continue;
            const auto stamp = file.last_write_time(ec);
            if (ec) break;
            stamps.emplace(file.path().lexically_relative(project).generic_string(),stamp);
        }
    }
    if (ec) return;
    if (baseline) { scriptWatchProject_=project; scriptStamps_=std::move(stamps); return; }
    if (stamps == scriptStamps_) return;
    for (const auto& [path,stamp] : stamps) {
        const auto previous=scriptStamps_.find(path);
        if (previous!=scriptStamps_.end() && previous->second==stamp) continue;
        std::ifstream in(fs::path(project)/path,std::ios::binary);
        if (!in) {ws.log("script","Cannot read "+path,true);continue;}
        std::string text((std::istreambuf_iterator<char>(in)),{});
        const auto error=game::checkScriptSyntax(path,text,path.rfind("scripts/view/",0)!=0);
        ws.log("script",error.empty()?"Changed "+path:error,!error.empty());
    }
    for (const auto& [path,stamp] : scriptStamps_)
        if (!stamps.count(path)) ws.log("script","Removed "+path);
    scriptStamps_=std::move(stamps);
    if (restartOnScriptChange_ && game_ && game_->launchPlan().project==project && game_->state().getBool("active")) {
        try { restartGame();ws.log("script","Restarted play-test after Lua changes"); }
        catch (const std::exception& error) {ws.log("script",error.what(),true);}
    }
    sendEvent("document.changed","");
}

void StudioHost::tickGame() {
    const double now = platform_.now(), dt = gameFrameTime_ > 0 ? now - gameFrameTime_ : 0;
    gameFrameTime_ = now;
    if (!game_) {gameMarkupPreview_.reset();session_->setBuildingGraphReader({});session_->setBuildingModuleReader({});return;}
    game_->pollMarkupCapture();
    if(!game_->markupActive()){gameMarkupDrawing_.clear();markupFreshRecheck_.cancelCapture("game");}
#if !defined(NDEBUG)
    if(!game_->markupActive()||(gameMarkupScope_&&gameMarkupScope_->runtimeEpoch!=game_->runtimeEpoch()))
        gameMarkupScope_.reset();
    if(gameMarkupOutcomeArchive_&&(!game_->markupActive()||
       gameMarkupOutcomeArchive_->lease!=game_->markupLease()||
       gameMarkupOutcomeArchive_->project!=session_->workspace().project.dir))
        gameMarkupOutcomeArchive_.reset();
#endif
    if(gameMarkupPreview_&&gameMarkupPreview_->lease!=game_->markupLease())gameMarkupPreview_.reset();
    const auto invalidate=[&]{
        if(!wpLiveSnapshot_.getBool("active"))return;
        const bool planet=wpLiveSnapshot_.getStr("topology")=="planet";
        if(planet?(!game_->planetSnapshotCurrent(wpLiveSnapshot_)||!worldProcessPlanetMapCurrent()):!game_->state().getBool("inMatch")){
            wpLiveSnapshot_=Json();wpLiveRefresh_=0;rebuildOverlay();
        }
    };
    invalidate();
    if (!gamePlacement_.visible || !platform_.surfaceDrawable(StudioSurface::Game)) { game_->suspend(); return; }
    if (gamePostOverride_) game_->setPostQuality(postQuality_);
    {
        SimulationStepTiming timing(simulationMsSinceSceneFrame_);
        game_->frame(gamePlacement_.pixelsW, gamePlacement_.pixelsH, float(gamePlacement_.width), float(gamePlacement_.height),
                     dt, platform_.gameFocused());
    }
    invalidate();
    if(wpLiveOptions_.live && now-wpLiveRefresh_>=.25){
        wpLiveRefresh_=now;
        wpLiveSnapshot_=sampleWorldProcessLive();
        rebuildOverlay();
    }
    session_->setBuildingGraphReader(game_->buildingGraphReader());
    session_->setBuildingModuleReader(game_->buildingModuleReader());
}
void StudioHost::captureLensFrame(int64_t cameraId) {
    if (!lensSurface_.renderer || lensCameraId_!=cameraId || !lensSurface_.placement.visible)
        throw std::runtime_error("Open this camera preview to capture a frame");
    if (lensShot_) throw std::runtime_error("A camera capture is already pending");
    auto shot = std::make_shared<AgentShot>();
    onScene([&] { lensSurface_.renderer->captureNextFrame([shot](int w,int h,std::vector<uint8_t> pixels) {
        try {
            if (w>0 && h>0 && int64_t(w)*h<=16*1024*1024 && size_t(w)*size_t(h)*4==pixels.size()) {
                for (size_t i=3;i<pixels.size();i+=4) pixels[i]=255;
                shot->png=encodePng(pixels,w,h);
            }
        } catch (const std::exception&) {}
        shot->done.store(true);
    }); });
    lensShot_=std::move(shot);
    lensCaptureStarted_=platform_.now();
}
void StudioHost::finishLensCapture() {
    if (!lensShot_) return;
    if (lensProject_!=session_->workspace().project.dir) {lensShot_.reset();return;}
    if (!lensShot_->done.load() && platform_.now()-lensCaptureStarted_<12) return;
    auto shot=std::move(lensShot_);
    Json status=Json::object();
    status.set("id",Json::number(lensCameraId_));
    status.set("project",Json::string(lensProject_));
    try {
        if (!shot->done.load() || shot->png.empty()) throw std::runtime_error("Camera frame readback failed");
        const auto stamp=std::chrono::system_clock::now().time_since_epoch().count();
        const auto relative=fs::path("captures")/"lens"/("camera-"+std::to_string(lensCameraId_)+"-"+std::to_string(stamp)+".png");
        const auto file=fs::path(lensProject_)/relative;
        editor::graph_asset::Transaction transaction(file,lensProject_);
        if(fs::exists(transaction.target()))throw std::runtime_error("Capture file already exists");
        transaction.replace(shot->png,80*1024*1024);
        status.set("path",Json::string(relative.generic_string()));
    }catch(const std::exception& e){status.set("error",Json::string(e.what()));}
    sendEventPayload("lens.capture",status);
}
void StudioHost::tickAgentScreenshot() {
    const bool nature=session_->agentNatureScreenshotPending();
    const bool game=session_->agentGameScreenshotPending();
    const bool window=session_->agentWindowScreenshotPending();
    const bool scene=session_->agentScreenshotPending() && !window && !game && !nature;
    if(scene&&sceneMarkup_&&!agentShot_) {
        session_->finishAgentScreenshot("",0,0,"Close Scene MARKUP before requesting a Scene screenshot.");
        return;
    }
    if(scene && (session_->agentSceneDocument()!=session_->sceneDocument() ||
        (agentShot_ && (!preview_ || !placement_.visible || !platform_.surfaceDrawable(StudioSurface::Scene) || platform_.now()>=sceneShotDeadline_)))){
        if(preview_)onScene([&]{preview_->cancelMapCapture();});
        session_->finishAgentScreenshot("",0,0,"Scene changed, closed or capture expired. Retry with the current map.");
        agentShot_.reset();
        return;
    }
    if (window && agentShot_ && !agentShot_->done.load() && platform_.now()>=windowShotDeadline_) {
        session_->finishAgentScreenshot("",0,0,"Studio window capture timed out.");
        agentShot_.reset();
        return;
    }
    if (game) {
        const auto fail=[&](const std::string& message){
            session_->finishAgentScreenshot("",0,0,message);
            gameShotDeadline_=0;
            agentShot_.reset();
        };
        if (!game_ || !game_->active() || !gamePlacement_.visible || !platform_.surfaceDrawable(StudioSurface::Game)) {
            fail("Start a play-test and show the Game viewport to capture its frame.");
            return;
        }
        if(game_->markupActive()&&!agentShot_) {fail("Close MARKUP before requesting an agent Game screenshot.");return;}
        const auto& device=session_->agentScreenshotDevice();
        if (!gameShotDeadline_) {
            gameShotEpoch_=game_->runtimeEpoch();
            gameShotDeadline_=platform_.now()+5;
            if (!device.empty() && game_->deviceProfile().id!=device) {
                auto profile=game_->deviceProfile();profile.id=device;
                try {game_->setDevice(profile);}
                catch (const std::exception& e) {fail(e.what());return;}
                platform_.gameDeviceChanged(gameState());
                return;
            }
        }
        if (gameShotEpoch_!=game_->runtimeEpoch() || platform_.now()>=gameShotDeadline_ ||
            (!device.empty() && game_->deviceProfile().id!=device)) {
            fail("Game viewport changed or capture expired. Retry with the current play-test.");
            return;
        }
        if (!device.empty() && device!="none") {
            const auto [width,height]=game_->deviceProfile().size(0,0);
            if (std::abs(gamePlacement_.width*height-gamePlacement_.height*width)>2*std::max(width,height)) return;
        }
    }
    if (nature) {
        if (!natureShotDeadline_) {
            natureShotDeadline_=platform_.now()+4;
            natureShotSource_=displayedNature();
        }
        const auto& shown=displayedNature();
        if (!shown || natureShotSource_.lock()!=shown || !shown->preview.settings.enabled ||
            shown->epoch!=session_->graphDocumentScope().getStr("epoch") ||
            shown->revision!=session_->workspace().map.revision || platform_.now()>=natureShotDeadline_) {
            session_->finishAgentScreenshot("",0,0,"Open the current map's PHYSIS 3D nature viewport and retry.");
            natureShotDeadline_=0;agentShot_.reset();
            return;
        }
    }
    if (agentShot_) {
        // The capture callback may run on a GPU completion thread; it encodes there and flags done.
        if (!agentShot_->done.load()) return;
        if (agentShot_->png.empty()) session_->finishAgentScreenshot("", 0, 0, window?"Studio window capture unavailable":game?"Game capture failed":nature?"PHYSIS capture failed":"Scene capture failed");
        else session_->finishAgentScreenshot(editor::base64Encode(agentShot_->png), agentShot_->w, agentShot_->h, "");
        natureShotDeadline_=0;gameShotDeadline_=0;agentShot_.reset();
        return;
    }
    if (!session_->agentScreenshotPending()) return;
    auto* renderer=nature?natureSurface_.renderer.get():preview_.get();
    if (nature && (!renderer || !natureSurface_.placement.visible || !platform_.surfaceDrawable(StudioSurface::Nature))) return;
    if (!window && !game && !nature && (!renderer || !placement_.visible || !platform_.surfaceDrawable(StudioSurface::Scene))) {
        session_->finishAgentScreenshot("", 0, 0, "The Scene panel is not visible in Studio; ask the user to show it");
        return;
    }
    auto shot = std::make_shared<AgentShot>();
    agentShot_ = shot;

    auto capture=[shot,scene](int w, int h, std::vector<uint8_t> rgba) {
        if (w > 0 && h > 0 && rgba.size() >= size_t(w) * size_t(h) * 4) {
            if(scene){
                for(size_t i=3;i<rgba.size();i+=4)rgba[i]=255;
                shot->png=encodePng(rgba,w,h);
                shot->w=w;shot->h=h;
                shot->done.store(true);
                return;
            }
            const int ow = std::min(w, 1280), oh = std::max(1, int(int64_t(h) * ow / w));
            std::vector<uint8_t> out(size_t(ow) * size_t(oh) * 4);
            for (int y = 0; y < oh; ++y) for (int x = 0; x < ow; ++x) {
                const size_t sx = size_t(x) * size_t(w) / size_t(ow), sy = size_t(y) * size_t(h) / size_t(oh);
                const uint8_t* p = &rgba[(sy * size_t(w) + sx) * 4];
                uint8_t* q = &out[(size_t(y) * size_t(ow) + size_t(x)) * 4];
                q[0] = p[0]; q[1] = p[1]; q[2] = p[2]; q[3] = 255;
            }
            shot->png = encodePng(out, ow, oh);
            shot->w = ow; shot->h = oh;
        }
        shot->done.store(true);
    };
    if (window) {
        windowShotDeadline_=platform_.now()+8;
        platform_.captureStudioWindow(std::move(capture));
    } else if (game) {
        if(!game_->captureNextFrame(std::move(capture))) {
            session_->finishAgentScreenshot("",0,0,"Game drawable capture is busy. Retry when the previous capture completes.");
            agentShot_.reset();gameShotDeadline_=0;
        }
    }
    else if(scene){
        sceneShotDeadline_=platform_.now()+12;
        const auto document=session_->agentSceneDocument();
        const auto options=session_->agentSceneScreenshotOptions();
        onScene([&]{renderer->requestMapCapture(document,options,std::move(capture));});
    }
    else onScene([&]{renderer->captureNextFrame(std::move(capture));});
}
// Agent snapshot handshake (MCP studio_character_snapshot): the tool writes
// <project>/.aiverse/agent-requests/character-snapshot.json {id, view}; the
// next shown character frame is saved as .aiverse/agent-snapshots/<id>.png.
void StudioHost::pollAgentRequests() {
    const double now = platform_.now();
    if (now < nextAgentPoll_) return;
    nextAgentPoll_ = now + 0.4;
    const fs::path root = fs::path(session_->workspace().project.dir);
    const fs::path req = root / ".aiverse" / "agent-requests" / "character-snapshot.json";
    std::error_code ec;
    if (!fs::is_regular_file(req, ec) || fs::file_size(req, ec) > 4096) return;
    std::string bytes;
    { std::ifstream in(req, std::ios::binary); bytes.assign(std::istreambuf_iterator<char>(in), {}); }
    fs::remove(req, ec);
    try {
        const auto r = Json::parse(bytes);
        const std::string id = r.getStr("id");
        if (id.empty() || id.size() > 40 || id.find_first_not_of("0123456789abcdefghijklmnopqrstuvwxyz-") != std::string::npos) return;
        const fs::path out = root / ".aiverse" / "agent-snapshots";
        fs::create_directories(out, ec);
        if (!activeHumanRenderer() || !session_->facialPreviewBinding().bound()) {
            std::ofstream err(out / (id + ".error"));
            err << "Покажите персонажа во вьюпорте Character Creator";
            return;
        }
        const std::string view = r.getStr("view");
        if (view == "face" || view == "torso" || view == "full") {
            Json p = Json::object();
            p.set("view", Json::string(view));
            (void)request("studio.humanCamera", p);
        }
        if(r.getBool("sequence")) {
            const auto* fixture=std::getenv("AIVERSE_VIVID_SEQUENCE_FIXTURE");
            if(!fixture || root!=fs::path(fixture) || root.filename()!="fixture")return;
            onScene([&] { activeHumanRenderer()->capturePortraitSequence((out/id).string()); });
            return;
        }
        onScene([&] { activeHumanRenderer()->captureFacialThumbnail((out / (id + ".png")).string(), false); });
    } catch (const std::exception&) {}
}
StudioHost::AssetSurface& StudioHost::assetSurface(StudioSurface surface) {
    switch(surface){
    case StudioSurface::Nature:return natureSurface_;
    case StudioSurface::GpuEmitter:return gpuEmitterSurface_;
    case StudioSurface::EffectFile:return effectFileSurface_;
    case StudioSurface::Lighting:return lightingSurface_;
    case StudioSurface::LensCamera:return lensSurface_;
    case StudioSurface::Attachments:return attachmentSurface_;
    case StudioSurface::ImportedClip:return importedClipSurface_;
    case StudioSurface::SourceModel:return sourceModelSurface_;
    case StudioSurface::AnimationGraph:return animationGraphSurface_;
    case StudioSurface::AnimationRig:return animationRigSurface_;
    case StudioSurface::Material:return materialSurface_;
    case StudioSurface::Shader:return shaderSurface_;
    case StudioSurface::FacialRig:return facialRigSurface_;
    case StudioSurface::Character:return characterSurface_;
    case StudioSurface::Appearance:return appearanceSurface_;
    default:throw std::invalid_argument("Invalid asset viewport");
    }
}
StudioScene* StudioHost::activeHumanRenderer(){
    if(characterSurface_.placement.visible&&characterSurface_.renderer)return characterSurface_.renderer.get();
    return appearanceSurface_.placement.visible?appearanceSurface_.renderer.get():nullptr;
}
Json StudioHost::requestUiAutomation(Json command,const std::string& summary) {
    if (!panelInventory_.isObject()) throw std::runtime_error("Studio layout is loading");
    command.set("request",Json::number(int64_t(++uiAutomationRequest_)));
    uiAutomationReport_=Json::object();
    uiAutomationReport_.set("request",command["request"]);
    uiAutomationReport_.set("done",Json::fromBool(false));
    sendEventPayload("ui.automation",command);
    Json out=Json::object();
    out.set("ok",Json::fromBool(true));
    out.set("request",command["request"]);
    out.set("summary",Json::string(summary));
    return out;
}
// MCP tools that only the removed ImGui editor served. Logic stays with its owners: SimTools (play
// tools), Devices.h (device frames), the Game window's hosted client (graph owners), and the panels
// that already preview effects, materials, shader graphs and weather (reached through editor_ui).
void StudioHost::registerEditorToolPorts() {
    auto& ws=session_->workspace();
    auto replace=[&ws](const std::string& name,editor::Workspace::OpFn fn){
        for (auto op:ws.ops()) {
            if (op.name!=name) continue;
            op.fn=std::move(fn);op.guiOnly=true;op.studioLinkOnly=false;
            ws.registerOp(std::move(op));return;
        }
        throw std::logic_error("Missing core registration for "+name);
    };
    auto panelAction=[this](const std::string& panel,const std::string& tool,const Json& args,const std::string& summary){
        Json action=Json::object();action.set("tool",Json::string(tool));action.set("args",args);
        Json command=Json::object();command.set("panel",Json::string(currentPanelId(panel)));command.set("action",std::move(action));
        return requestUiAutomation(std::move(command),summary+"; poll editor_ui_state until done");
    };
    auto requireProject=[this]{if(session_->workspace().project.dir.empty())throw std::runtime_error("Open a project first");};
    replace("device_set",[this](const Json& p){
        if (!game_) game_=std::make_unique<StudioGameSurface>(platform_.createDevice(StudioSurface::Game));
        auto device=game_->device();
        if (p.has("device")) {
            if (!p["device"].isString()) throw std::runtime_error("device must be a preset id (device_list) or 'none'");
            device.id=p.getStr("device");
            if (!editor::findDevice(device.id)) throw std::runtime_error("unknown device (see device_list)");
        }
        if (p.has("orientation")) {
            const auto orientation=p.getStr("orientation");
            if (orientation!="portrait" && orientation!="landscape") throw std::runtime_error("orientation: portrait or landscape");
            device.landscape=orientation=="landscape";
        }
        if (p.has("safeArea")) {
            if (p["safeArea"].type()!=Json::Type::Bool) throw std::runtime_error("safeArea must be boolean");
            device.safeArea=p["safeArea"].boolean();
        }
        game_->setDevice(device);
        platform_.gameDeviceChanged(gameState());
        Json out=Json::object();
        out.set("ok",Json::fromBool(true));
        out.set("device",device.json());
        out.set("summary",Json::string("Game device: "+device.id+(device.safeArea?", safe area shown":"")));
        return out;
    });
    replace("play_units",[this](const Json& p){
        if (!game_) throw std::runtime_error("no play-test running (play_start)");
        return game_->playUnits(p);
    });
    replace("play_command",[this](const Json& p){
        if (!game_) throw std::runtime_error("no play-test running (play_start)");
        return game_->playCommand(p);
    });
    replace("region_ownership_diagnostics",[this](const Json&){
        if (!game_) return editor::regionOwnershipJson(nullptr);
        return game_->regionOwnershipDiagnostics();
    });
    replace("animation_assets_open",[this](const Json&){
        Json command=Json::object();command.set("panel",Json::string(currentPanelId("animation_assets")));
        return requestUiAutomation(std::move(command),"Animation Assets opening; poll editor_ui_state until done");
    });
    replace("view_lighting",[this,panelAction,requireProject](const Json& p){
        requireProject();
        Json args=Json::object();
        if (p.getBool("off")) args.set("off",Json::fromBool(true));
        else for (const char* key:{"time","clouds","storm"}) if (p.has(key)) {
            const double v=p[key].toDouble(-1);
            if (!p[key].isNumber() || !(v>=0 && v<=1)) throw std::runtime_error(std::string(key)+" must be between 0 and 1");
            args.set(key,Json::number(v));
        }
        return panelAction("lighting","view_lighting",args,p.getBool("off")?"Weather preview closing":"Weather preview in Lighting");
    });
    replace("fx_preview",[this,panelAction,requireProject](const Json& p){
        requireProject();
        Json args=Json::object();
        if (p.getBool("stop")) {args.set("stop",Json::fromBool(true));return panelAction("effects","fx_preview",args,"Effect preview closing");}
        const auto effect=p.getStr("effect");
        if (effect.empty() || effect=="fx") throw std::runtime_error("'effect' must be an effect name (fx_list)");
        Json read=Json::object();read.set("name",Json::string(effect));
        const auto file=session_->workspace().call("fx_get",read);
        if (file.has("error")) throw std::runtime_error(file.getStr("error"));
        if (file.has("parseError")) throw std::runtime_error("fx/"+effect+".json: "+file.getStr("parseError"));
        args.set("effect",Json::string(effect));
        for (const char* key:{"loop","moving"}) if (p.has(key)) {
            if (p[key].type()!=Json::Type::Bool) throw std::runtime_error(std::string(key)+" must be boolean");
            args.set(key,p[key]);
        }
        if (p.has("speed")) {
            const double v=p["speed"].toDouble(-1);
            if (!p["speed"].isNumber() || !(v>=.1 && v<=2)) throw std::runtime_error("speed must be between 0.1 and 2");
            args.set("speed",Json::number(v));
        }
        if (p.has("quality")) {
            const auto q=p.getStr("quality");
            if (q!="off" && q!="low" && q!="medium" && q!="high") throw std::runtime_error("quality: off, low, medium or high");
            args.set("quality",Json::string(q));
        }
        for (const char* legacy:{"x","y","z","scale","color","advance","freeze","pitch","distance"})
            if (p.has(legacy)) throw std::runtime_error(std::string("'")+legacy+"' was an ImGui editor option; the Studio Effects preview plays at its own origin (loop, moving, speed, quality)");
        return panelAction("effects","fx_preview",args,"Effect "+effect+" playing in Effects");
    });
    replace("material_preview",[this,panelAction,requireProject](const Json& p){
        requireProject();
        Json args=Json::object();
        if (p.has("material")) {
            if (!p["material"].isString()) throw std::runtime_error("material must be a library material name; save inline materials with material_set first");
            const auto name=p.getStr("material");
            if (!editor::loadMaterialLibrary(session_->workspace())[name].isObject()) throw std::runtime_error("unknown material (material_list)");
            args.set("material",Json::string(name));
        }
        if (p.has("shape")) throw std::runtime_error("'shape' was an ImGui editor option; the Studio Materials preview uses its own mesh");
        return panelAction("materials","material_preview",args,"Material preview in Materials");
    });
    replace("shader_graph_preview",[this,panelAction,requireProject](const Json& p){
        requireProject();
        auto& ws=session_->workspace();
        Json args=Json::object();
        if (p.has("graph")) {
            if (!p["graph"].isObject()) throw std::runtime_error("graph must be an object");
            Json check=Json::object();check.set("graph",p["graph"]);
            const auto valid=ws.call("shader_graph_validate",check);
            if (valid.has("error")) throw std::runtime_error(valid.getStr("error"));
            if (valid.has("ok") && !valid.getBool("ok")) throw std::runtime_error("invalid shader graph: "+valid.dump(-1));
            args.set("graph",p["graph"]);
        } else {
            const auto name=p.getStr("name");
            if (name.empty()) throw std::runtime_error("give name (shader_graph_list) or graph");
            Json read=Json::object();read.set("name",Json::string(name));
            const auto asset=ws.call("shader_graph_get",read);
            if (asset.has("error")) throw std::runtime_error(asset.getStr("error"));
        }
        if (p.has("name")) args.set("name",Json::string(p.getStr("name")));
        shaderGraphReport_=Json();
        return panelAction("shader_graph","shader_graph_preview",args,"Shader graph opening in Shader Graph");
    });
    replace("shader_graph_preview_status",[this](const Json&){
        Json out=Json::object();
        const bool current=shaderGraphReport_.isObject();
        out.set("panel",current?shaderGraphReport_:Json());
        out.set("previewGraph",Json::string(session_->previewGraphTitle()));
        out.set("diagnostic",Json::string(shaderSurface_.error));
        out.set("ready",Json::fromBool(current && shaderGraphReport_.getBool("ok") && !session_->previewGraphTitle().empty() &&
                                       shaderSurface_.error.empty()));
        return out;
    });
    // Graph owner hooks: graph_live_snapshot / graph_live_watch / graph_live_profile / graph_gpu_profile
    // (apps/editor/core/GraphOps.h) dispatch to these when a live owner exists.
    auto owner=[&ws](const char* name,const char* desc,const char* schema,editor::Workspace::OpFn fn){
        ws.registerOp({name,desc,Json::parse(schema),std::move(fn),true});
    };
    owner("graph_live_owner_snapshot","Read-only snapshot from the Studio Game window presentation owner; no gameplay mutation.",
        R"({"type":"object","properties":{"domain":{"type":"string","enum":["motionweave","spectrafx"]},"entity":{"type":"string","description":"Exact unsigned decimal packed entity ID"},"captureHistory":{"type":"boolean"}},"required":["domain"]})",
        [this](const Json& p){
            if (!game_) {Json r=Json::object();r.set("available",Json::fromBool(false));r.set("domain",p["domain"]);r.set("reason",Json::string("No running play-test"));return r;}
            return game_->graphOwnerSnapshot(p);
        });
    owner("graph_live_owner_profile","Opt-in CPU profiling of one current common presentation instance in the Studio Game window; no gameplay controls.",
        R"({"type":"object","properties":{"action":{"type":"string","enum":["enable","read","reset","disable"]},"entity":{"type":"string"}},"required":["action","entity"]})",
        [this](const Json& p){
            if (!game_) {Json r=Json::object();r.set("available",Json::fromBool(false));r.set("reason",Json::string("Live entity unavailable"));return r;}
            return game_->graphOwnerProfile(p);
        });
    owner("graph_live_owner_watch","Subscribe to one current published Studio Game window instance. CPU diagnostics only.",
        R"({"type":"object","properties":{"action":{"type":"string","enum":["start","status","stop"]},"domain":{"type":"string","enum":["motionweave","spectrafx"]},"entity":{"type":"string"}},"required":["action"]})",
        [this](const Json& p){
            if (!game_) {
                if (p.getStr("action")=="start") throw std::invalid_argument("current published instance unavailable");
                Json r=Json::object();r.set("available",Json::fromBool(true));r.set("running",Json::fromBool(false));r.set("reason",Json::string("not-started"));return r;
            }
            return game_->graphOwnerWatch(p);
        });
    owner("graph_gpu_owner_profile","Start, read or stop optional native RHI scope capture of the Studio Game window.",
        R"({"type":"object","properties":{"action":{"type":"string","enum":["start","read","stop"]},"textureGroupDetail":{"type":"boolean"}},"required":["action"]})",
        [this](const Json& p){
            if (!game_) {Json r=Json::object();r.set("available",Json::fromBool(false));r.set("reason",Json::string("Studio Game window graphics owner unavailable"));return r;}
            return game_->graphGpuProfile(p,session_->workspace().project.dir);
        });
}
Json StudioHost::natureCommand(const Json& p,bool showcase) {
    const auto& ws=session_->workspace();
    const auto epoch=session_->graphDocumentScope().getStr("epoch");
    if (projectLoading_ || ws.project.dir.empty() || epoch.empty()) throw std::runtime_error("Open a project first.");
    if (naturePreview_ && (naturePreview_->epoch!=epoch || naturePreview_->revision!=ws.map.revision))
        naturePreview_.reset();
    const auto live=!showcase && game_ && game_->launchPlan().project==ws.project.dir?game_->physisTick():std::nullopt;
    if (live && liveNatureView_ && (liveNatureEpoch_!=game_->runtimeEpoch() ||
        liveNatureView_->epoch!=epoch || liveNatureView_->revision!=ws.map.revision))liveNatureView_.reset();
    auto& target=live?liveNatureView_:naturePreview_;
    auto settings=target?target->preview.settings:editor::PhysisNaturePreviewSettings{};
    const bool wasEnabled=settings.enabled;
    for (const char* key:{"enabled","playing","grass","flames","sound","reset"})
        if (p.has(key) && p[key].type()!=Json::Type::Bool) throw std::invalid_argument(std::string("Expected boolean: ")+key);
    auto number=[&](const char* key,double initial,double lo,double hi,bool integer=false){
        if (!p.has(key)) return initial;
        const double v=p[key].toDouble();
        if (!p[key].isNumber() || !std::isfinite(v) || (integer && v!=std::floor(v)))
            throw std::invalid_argument(std::string("Invalid nature setting: ")+key);
        if (showcase && (v<lo || v>hi)) throw std::invalid_argument(std::string("Out of range: ")+key);
        return std::clamp(v,lo,hi);
    };
    Json displayPatch=Json::object();
    bool showNature=target?target->showNature && settings.enabled:false;
    if (showcase) {
        for (const char* key:{"forest","hierarchical","horizon","nature"})
            if (p.has(key) && p[key].type()!=Json::Type::Bool) throw std::invalid_argument(std::string("Expected boolean: ")+key);
        for (const char* key:{"forest","hierarchical","horizon","treeGeometry","lodScale"})
            if (p.has(key)) displayPatch.set(key,p[key]);
        if (p.has("debug")) displayPatch.set("forestMask",p["debug"]);
        if (p.has("grassQuality")) displayPatch.set("quality",p["grassQuality"]);
        // Validate the full display patch before replacing a simulation or changing playback.
        StudioNaturePreview validation(epoch,ws.map,0,settings,false);
        validation.setDisplay(displayPatch);
        if (p.has("grassMeadow")) {
            const auto& value=p["grassMeadow"];
            if (!value.isString() && !value.isObject()) throw std::invalid_argument("Expected grass meadow preset or object");
            auto meadow=value.isString()?value.str():value.dump(0);
            if (meadow.empty()) meadow="auto";
            if (meadow!="auto") (void)terraweave::parseGrassMeadow(meadow.front()=='{'?Json::parse(meadow):Json::string(meadow),"grassMeadow");
            settings.grassMeadow=meadow;
        }
        showNature=p.getBool("nature",showNature);
        settings.enabled=showNature || p.getBool("forest",target && target->forestEnabled);
    } else settings.enabled=p.getBool("enabled",settings.enabled);
    settings.playing=p.getBool("playing",settings.playing);
    settings.grass=p.getBool("grass",settings.grass);
    settings.flames=p.getBool("flames",settings.flames);
    settings.sound=p.getBool("sound",settings.sound);
    settings.speed=float(number("speed",settings.speed,0,8));
    settings.volume=float(number("volume",settings.volume,0,1));
    settings.windSpeed=float(number("windSpeed",settings.windSpeed,0,60));
    settings.windDirectionDeg=float(number("windDirection",settings.windDirectionDeg,-360,360));
    settings.previewCellMeters=int(number("cellMeters",settings.previewCellMeters,0,64,true));
    settings.humidity=float(number("humidity",settings.humidity,0,1));
    settings.shoreSandMeters=float(number("shoreSand",settings.shoreSandMeters,0,40));
    const int steps=int(number("advanceTicks",0,0,600,true));
    const auto& at=p["ignite"];
    if (p.has("ignite") && (!at["x"].isNumber() || !at["z"].isNumber() ||
        std::abs(at["x"].toDouble())>1e9 || std::abs(at["z"].toDouble())>1e9))
        throw std::invalid_argument("Ignition requires world coordinates x and z.");
    if (p.has("ignite") || steps) {
        if (live) throw std::runtime_error("The running game's PHYSIS is read-only.");
        if (!settings.enabled) throw std::runtime_error("Enable the nature preview first.");
    }
    Json out=Json::object();
    if (p.size()) {
        if (ws.map.data.planet()) throw std::runtime_error("Nature preview requires a terrain map.");
        if (live && (!game_->launchedMapCurrent() || !studioPlaySourceMatches(game_->launchPlan(),ws)))
            throw std::runtime_error("Open the saved map used by the current play-test.");
        const bool rebuild=!target || (!live && ((!wasEnabled && settings.enabled) || p.getBool("reset") ||
            p.has("cellMeters") || p.has("humidity") || p.has("shoreSand")));
        const bool wasPlaying=target && target->commandPlaying;
        if (rebuild) {
            auto next=std::make_shared<StudioNaturePreview>(epoch,ws.map,float(ws.project.rules.levelHeight.toDouble()),settings,!live);
            if (natureShowsGame_==bool(live) && natureSurface_.renderer) onScene([&]{natureSurface_.renderer.reset();});
            target=std::move(next);
            if (live)liveNatureEpoch_=game_->runtimeEpoch();
        }
        auto& state=*target;
        state.preview.settings=settings;
        if (showcase) state.setDisplay(displayPatch);
        state.showNature=showcase?showNature:true;
        if (!live) {
            const bool playing=settings.enabled && (p.has("playing") || !wasEnabled?settings.playing:wasPlaying);
            if (rebuild || playing!=wasPlaying) state.commandTime=std::chrono::steady_clock::now();
            state.commandPlaying=playing;
            if (p.has("windSpeed") || p.has("windDirection")) {
                state.preview.applyWindSettings();
                state.overlay.dirty=true;
            }
            if (p.has("ignite")) {
                std::string reason;
                const bool ok=state.preview.ignite(float(at["x"].toDouble()),float(at["z"].toDouble()),&reason);
                out.set("ignited",Json::fromBool(ok));
                if (ok) ++state.ignitionRevision;
                else out.set("igniteError",Json::string(reason));
            }
            if (steps) out.set("advanced",Json::number(int64_t(state.preview.advance(steps))));
        }
        if (!settings.enabled)state.presentation=Json::object();
        Json event=Json::object();event.set("epoch",Json::string(epoch));
        if (p.has("enabled")) event.set("enabled",Json::fromBool(settings.enabled));
        if (p.getBool("enabled") || (showcase && settings.enabled)) event.set("openSource",Json::string(live?"game":"map"));
        sendEventPayload("nature.command",event);
    }
    const auto frame=!live && target?target->read(Json::object()):Json{};
    const auto display=target && settings.enabled?target->presentation:Json{};
    out.set("ok",Json::fromBool(true));out.set("enabled",Json::fromBool(settings.enabled));
    out.set("source",Json::string(live?"live (read-only)":"preview"));
    out.set("tick",Json::number(live?int64_t(*live):frame.getInt("tick")));
    for (const char* key:{"flames","smoke","voices","burningAreaM2"}) out.set(key,display.has(key)?display[key]:Json::number(int64_t(0)));
    out.set("grassPatches",Json::number(display.getInt("patches")));
    if (showcase) {
        out.set("forest",Json::fromBool(target && target->forestEnabled));
        out.set("hierarchical",Json::fromBool(!target || target->hierarchical));
        out.set("forestTrunkInSight",Json::fromBool(display.getBool("forestTrunkInSight",false)));
        for (const auto* key : {"forestTiles", "forestTrunks"})
            out.set(key,Json::number(display.getInt(key)));
        out.set("forestInstances",Json::number(display.getInt("forestInstances")));
        out.set("horizon",Json::fromBool(target && target->forestHorizon));
        out.set("nature",Json::fromBool(showNature));
        out.set("grassMeadow",Json::string(settings.grassMeadow));
        out.set("summary",Json::string("Ветер: "+std::to_string(int(settings.windSpeed))+" м/с"));
    }
    if (settings.enabled) out.set("next",Json::string(R"(view_screenshot {"window":"physis"})"));
    return out;
}

void StudioHost::tickNaturePreview() {
    auto& surface=natureSurface_;
    if (naturePreview_ && naturePreview_->commandPlaying) {
        const auto now=std::chrono::steady_clock::now();
        if ((!game_ || !game_->physisTick()) && naturePreview_->epoch==session_->graphDocumentScope().getStr("epoch") &&
            naturePreview_->revision==session_->workspace().map.revision)
            naturePreview_->preview.advanceElapsed(std::chrono::duration<float>(now-naturePreview_->commandTime).count());
        naturePreview_->commandTime=now;
    }
    if (!surface.placement.visible || !platform_.surfaceDrawable(StudioSurface::Nature)) return;
    const auto& ws=session_->workspace();
    const auto epoch=session_->graphDocumentScope().getStr("epoch");
    const World* source=nullptr;
    if (natureShowsGame_) {
        if (game_ && !ws.map.data.planet() && game_->launchedMapCurrent() && studioPlaySourceMatches(game_->launchPlan(),ws))
            source=game_->localPhysisWorld();
        if (source && (!liveNatureView_ || liveNatureView_->epoch!=epoch || liveNatureView_->revision!=ws.map.revision || liveNatureEpoch_!=game_->runtimeEpoch())) {
            if (surface.renderer) onScene([&]{surface.renderer.reset();});
            liveNatureView_=std::make_shared<StudioNaturePreview>(epoch,ws.map,float(ws.project.rules.levelHeight.toDouble()),
                naturePreview_ && naturePreview_->epoch==epoch && naturePreview_->revision==ws.map.revision?
                    naturePreview_->preview.settings:editor::PhysisNaturePreviewSettings{},false);
            liveNatureEpoch_=game_->runtimeEpoch();
        }
        if (!source) liveNatureView_.reset();
    } else if (naturePreview_) source=naturePreview_->preview.previewWorld();
    const auto& shown=displayedNature();
    if (!source || !shown || !shown->preview.settings.enabled || shown->epoch!=epoch || shown->revision!=ws.map.revision) {
        if (surface.renderer) onScene([&]{surface.renderer.reset();});
        return;
    }
    try {
        if (!renderThread_) {
            const char* threaded=std::getenv("AIVERSE_STUDIO_RENDER_THREAD");
            renderThread_=std::make_unique<StudioRenderThread>([this]{renderSceneFrame();},!(threaded&&std::string(threaded)=="0"));
        }
        const auto capture=agentShot_ && session_->agentNatureScreenshotPending() && natureShotSource_.lock()==shown
            ?session_->agentSceneScreenshotOptions():editor::SceneScreenshotOptions{};
        onScene([&]{platform_.sceneThreadScope([&]{
            if (natureRendererGeometry_!=shown->treeGeometry || natureRendererHierarchical_!=shown->hierarchical) {
                surface.renderer.reset();
                natureRendererGeometry_=shown->treeGeometry;
                natureRendererHierarchical_=shown->hierarchical;
            }
            if (!surface.renderer) surface.renderer=std::make_unique<StudioScene>(platform_.createDevice(StudioSurface::Nature));
            shown->presentation=surface.renderer->drawNature(surface.placement.pixelsW,surface.placement.pixelsH,
                *shown,*source,ws.map,ws.project.dir,float(ws.project.rules.levelHeight.toDouble()),capture);
        });});
    } catch (const std::exception& e) {
        platform_.log(std::string("PHYSIS preview: ")+e.what());
        sendEvent("nature.previewError",e.what());surfaceDetached(StudioSurface::Nature);
    }
}
void StudioHost::tickAnimationPreview(StudioSurface surface) {
    auto& asset=assetSurface(surface);
    if(!asset.placement.visible||!platform_.surfaceDrawable(surface))return;
    try {
        const auto& ws=session_->workspace();
        const auto frame=ws.animationPreviews->drawFrame(ws.project.dir,surface==StudioSurface::AnimationRig);
        if(!renderThread_){
            const char* threaded=std::getenv("AIVERSE_STUDIO_RENDER_THREAD");
            renderThread_=std::make_unique<StudioRenderThread>([this]{renderSceneFrame();},!(threaded&&std::string(threaded)=="0"));
        }
        onScene([&]{platform_.sceneThreadScope([&]{
            if(!asset.renderer)asset.renderer=std::make_unique<StudioScene>(platform_.createDevice(surface));
            asset.renderer->drawAnimationPose(asset.placement.pixelsW,asset.placement.pixelsH,frame.source,frame.pose,frame.yaw);
        });});
    }catch(const std::exception& e){platform_.log(std::string("Studio animation preview: ")+e.what());surfaceDetached(surface);}
}
void StudioHost::tickCharacterPreview(StudioSurface surface) {
    auto& asset=assetSurface(surface);
    const bool rig=surface==StudioSurface::FacialRig;
    auto& binding=rig?session_->rigPreviewBinding():session_->humanPreviewBinding();
    if(!binding.bound()||!asset.placement.visible||!platform_.surfaceDrawable(surface))return;
    try {
        if(!renderThread_){
            const char* threaded=std::getenv("AIVERSE_STUDIO_RENDER_THREAD");
            renderThread_=std::make_unique<StudioRenderThread>([this]{renderSceneFrame();},!(threaded&&std::string(threaded)=="0"));
        }
        onScene([&]{platform_.sceneThreadScope([&]{
            if(!asset.renderer)asset.renderer=std::make_unique<StudioScene>(platform_.createDevice(surface));
            const auto& ws=session_->workspace();
            asset.renderer->frame(asset.placement.pixelsW,asset.placement.pixelsH,ws.map,false,"","",Json(),0,
                float(ws.project.rules.levelHeight.toDouble()),ws.project.dir,ws.project.rulesJson,&binding);
            if(!rig)session_->setFacialPreviewClips(asset.renderer->facialClips(),asset.renderer->facialBaseHeight());
            binding.setGpuStatus(asset.renderer->facialReady(),asset.renderer->facialError());
        });});
    }catch(const std::exception& e){
        binding.setGpuStatus(false,e.what());
        platform_.log(std::string("Studio facial rig preview: ")+e.what());
        surfaceDetached(surface);
    }
}
void StudioHost::tickAssetPreview(StudioSurface surface) {
    const bool shader=surface==StudioSurface::Shader;
    auto& asset=shader?shaderSurface_:materialSurface_;
    const auto& title=shader?session_->previewGraphTitle():session_->previewMaterialName();
    if(!asset.placement.visible || title.empty() || !platform_.surfaceDrawable(surface))return;
    std::string error;
    try {
        if(!renderThread_) {
            const char* threaded=std::getenv("AIVERSE_STUDIO_RENDER_THREAD");
            renderThread_=std::make_unique<StudioRenderThread>([this]{renderSceneFrame();},!(threaded&&std::string(threaded)=="0"));
        }
        onScene([&]{
            platform_.sceneThreadScope([&]{
                if(!asset.renderer)asset.renderer=std::make_unique<StudioScene>(platform_.createDevice(surface));
                const auto& ws=session_->workspace();
                asset.renderer->frame(asset.placement.pixelsW,asset.placement.pixelsH,ws.map,false,"",title,
                    shader?session_->previewGraphFactors():session_->previewMaterialFactors(),
                    shader?session_->previewGraphRevision():session_->previewMaterialRevision(),
                    float(ws.project.rules.levelHeight.toDouble()),ws.project.dir);
                error=asset.renderer->shaderPreviewError();
            });
        });
    }catch(const std::exception& e){
        error=e.what();platform_.log("Studio asset preview: "+error);
        surfaceDetached(surface);
    }
    if(asset.error!=error){
        asset.error=error;
        sendEvent(shader?"shader.previewError":"material.previewError",error);
    }
}
void StudioHost::ensureScene() {
    if (!renderThread_) {
        // The Scene renders on its own thread (Unreal-style render thread);
        // AIVERSE_STUDIO_RENDER_THREAD=0 runs it on the UI thread instead.
        const char* threaded = std::getenv("AIVERSE_STUDIO_RENDER_THREAD");
        renderThread_ = std::make_unique<StudioRenderThread>([this] { renderSceneFrame(); }, !(threaded && std::string(threaded) == "0"));
    }
    if (!preview_) {
        const char* continuous = std::getenv("AIVERSE_STUDIO_CONTINUOUS_REDRAW");
        const bool always = continuous && std::string(continuous) == "1";
        const bool composite = htmlComposite_;
        renderThread_->invoke([&] {
            // Created on its owner thread: GPU resource caches bind to it.
            auto created = std::make_unique<StudioScene>(platform_.createDevice(StudioSurface::Scene));
            // Default host: the native view covers HTML, so the renderer draws the
            // orientation gizmo itself; composite mode uses the HTML gizmo.
            created->setBakedSceneEnabled(showSceneBake_);
            created->setOrientationGizmo(!composite);
            // Interactive viewport: redraw on change only, debounce lighting rebuilds.
            // AIVERSE_STUDIO_CONTINUOUS_REDRAW=1 restores drawing every tick.
            created->setContinuousRedraw(always);
            preview_ = std::move(created);
        });
    }

}
Json StudioHost::textureGraphGpu(editor::Workspace& ws,const Json& p) {
    const auto action=p.getStr("action");
    if(action=="capabilities"){
        try{
            if(projectLoading_||ws.project.dir.empty())throw std::runtime_error("Open a project first");
            if(!textureGraphError_.empty())throw std::runtime_error(textureGraphError_);
            ensureScene();
            return onScene([&]{return preview_->textureGraphCapabilities();});
        }catch(const std::exception& e){
            Json r=Json::object();r.set("ok",Json::fromBool(true));r.set("available",Json::fromBool(false));
            r.set("residentApply",Json::fromBool(false));r.set("reason",Json::string(e.what()));return r;
        }
    }
    if(projectLoading_||ws.project.dir.empty())throw std::runtime_error("Open a project first");
    if(!textureGraphError_.empty())throw std::runtime_error(textureGraphError_);
    if(action=="start"||action=="enqueue"||action=="studioModelTargets"||action=="studioPbrPrepare")ensureScene();
    if(!preview_)throw std::runtime_error("Start a Studio GPU preview first");
    Json result;
    onScene([&]{platform_.sceneThreadScope([&]{result=preview_->textureGraphOperation(ws,p);});});
    textureGraphScope_=ws.project.dir;
    textureGraphWork_=true;
    return result;
}
void StudioHost::tickTextureGraph(const std::string& project) {
    if(!preview_||(!textureGraphWork_&&textureGraphScope_==project))return;
    if(!textureGraphWork_&&textureGraphScope_.empty())return;
    try{
        bool pending=false;
        onScene([&]{platform_.sceneThreadScope([&]{pending=preview_->serviceTextureGraph(project);});});
        textureGraphWork_=pending;textureGraphScope_=project;
    }catch(const std::exception& e){
        textureGraphWork_=false;textureGraphScope_=project;
        textureGraphError_=e.what();
        platform_.log("Studio Texture Graph: "+textureGraphError_);
    }
}
Json StudioHost::buildingPanelFrame(const BuildingPreviewJob& job){
    // Only the Building render worker accesses its device/model.
    if(!buildingPanelPreview_)throw std::runtime_error("No active Building panel preview");
    std::vector<uint8_t> pixels;
    platform_.sceneThreadScope([&]{pixels=buildingPanelPreview_->frame(job.yaw,job.pitch,job.zoom,job.panX,job.panY);});
    const auto bytes=encodeJpeg(pixels,StudioBuildingPanelPreview::Side,StudioBuildingPanelPreview::Side,90);
    if(bytes.empty())throw std::runtime_error("Building preview JPEG encoding failed");
    Json result=Json::object();
    result.set("active",Json::fromBool(true));
    result.set("token",Json::string(std::to_string(job.token)));
    result.set("url",Json::string("data:image/jpeg;base64,"+editor::base64Encode(bytes)));
    return result;
}
void StudioHost::renderBuildingPanelFrame(){
    std::optional<BuildingPreviewJob> job;
    {std::lock_guard<std::mutex> lock(buildingPreviewMutex_);job=std::move(buildingPreviewJob_);buildingPreviewJob_.reset();}
    if(!job)return;
    Json reply=Json::object();reply.set("id",job->id);
    try{reply.set("result",buildingPanelFrame(*job));}
    catch(const std::exception& e){reply.set("error",Json::string(e.what()));}
    catch(...){reply.set("error",Json::string("Unknown Building preview error"));}
    {std::lock_guard<std::mutex> lock(buildingPreviewMutex_);buildingPreviewReply_=std::move(reply);}
}
void StudioHost::publishBuildingPanelFrame(){
    std::optional<Json> reply;
    {std::lock_guard<std::mutex> lock(buildingPreviewMutex_);reply=std::move(buildingPreviewReply_);buildingPreviewReply_.reset();}
    if(!reply)return;
    buildingPreviewPending_=false;
    // A delayed reply is no longer inside its initiating WebView callback.
    // Bridge request IDs are window-scoped; broadcast the addressed reply.
    if(*alive_)platform_.evaluateScript("window.__aiverseReceive && window.__aiverseReceive("+reply->dump(-1)+");",false);
}
void StudioHost::retireBuildingPanelPreview(){
    buildingPreviewActive_=false;
    if(buildingPreviewThread_){
        buildingPreviewThread_->flush();
        buildingPreviewThread_->invoke([&]{platform_.sceneThreadScope([&]{buildingPanelPreview_.reset();});});
        buildingPreviewThread_->stop();buildingPreviewThread_.reset();
    }
    publishBuildingPanelFrame();
    buildingPreviewPending_=false;
    ++buildingPreviewToken_;
}
void StudioHost::tickFx() {
    if(!fxPlacement_.visible || !platform_.surfaceDrawable(StudioSurface::Fx))return;
    try {
        if(!renderThread_) {
            const char* threaded=std::getenv("AIVERSE_STUDIO_RENDER_THREAD");
            renderThread_=std::make_unique<StudioRenderThread>(
                [this]{renderSceneFrame();},!(threaded&&std::string(threaded)=="0"));
        }
        if(!fxPreview_) {
            onScene([&] {
                auto created=std::make_unique<StudioScene>(
                    platform_.createDevice(StudioSurface::Fx));
                created->setOrientationGizmo(false);
                created->setContinuousRedraw(true);
                created->setSpectraDockMode(true);
                created->setSpectraEngineAssetRoot(engineRoot_+"/engine/assets/");
                fxPreview_=std::move(created);
            });
        }
        const auto& ws=session_->workspace();
        const auto width=fxPlacement_.pixelsW,height=fxPlacement_.pixelsH;
        // Only one native render owner; the independent FX drawable does not
        // advance, block or copy Scene's simulation, selection or GPU device.
        onScene([&] {
            platform_.sceneThreadScope([&] {
                fxPreview_->frame(width,height,ws.map,ws.map.data.worldSpace,
                    "","",Json::object(),0,
                    float(ws.project.rules.levelHeight.toDouble()),
                    ws.project.dir,ws.project.rulesJson);
            });
        });
    } catch(const std::exception& ex) {
        platform_.log(std::string("AIVERSE independent FX GPU view: ")+ex.what());
        ViewportRect hidden;NativeViewportPlacement none;
        (void)platform_.placeSurface(StudioSurface::Fx,hidden,none);
        fxPlacement_={};fxSurfaceVisible_=false;
        cancelSpectraCapture();
        try{onScene([&]{fxPreview_.reset();});}catch(const std::exception&){}
    }
}
void StudioHost::natureClick(double x,double y,double width,double height) {
    if (natureShowsGame_ || !finite({x,y,width,height}) || width<=1 || height<=1 || projectLoading_ || !naturePreview_ ||
        !naturePreview_->preview.settings.igniteOnClick || !natureSurface_.placement.visible || !natureSurface_.renderer ||
        naturePreview_->epoch!=session_->graphDocumentScope().getStr("epoch") ||
        naturePreview_->revision!=session_->workspace().map.revision)return;
    const auto hit=onScene([&]{return natureSurface_.renderer->natureGroundPoint(float(x),float(y),float(width),float(height));});
    if(!hit)return;
    std::string reason;
    if(!naturePreview_->preview.ignite(hit->x,hit->z,&reason)){
        sendEvent("nature.ignition",reason);return;
    }
    ++naturePreview_->ignitionRevision;
    const auto* state=naturePreview_->preview.previewWorld()->resourceConst<physis::State>();
    const float meters=float(state->settings.cellSizeMeters);
    Json picked=Json::object();
    picked.set("epoch",Json::string(naturePreview_->epoch));
    picked.set("cellX",Json::number(int64_t(std::floor(hit->x/meters))));
    picked.set("cellZ",Json::number(int64_t(std::floor(hit->z/meters))));
    sendEventPayload("nature.ignition",picked);
}
void StudioHost::fxPointerSample(StudioSurface surface,unsigned buttons,double dx,double dy,double wheel) {
    if(projectLoading_||!finite({dx,dy,wheel})||std::abs(dx)>250||std::abs(dy)>250||
       std::abs(wheel)>250||buttons>7)return;
    StudioPreviewInput::Sample sample;
    sample.buttons=buttons;sample.dx=dx;sample.dy=dy;sample.wheel=wheel;
    const auto owner=fxInputs_.find(surface);
    if(owner==fxInputs_.end())return;
    const auto step=owner->second.orbitStep(sample);
    if(step.x||step.y)fxCameraOrbit(surface,step.x,step.y);
    if(step.zoom)fxCameraZoom(surface,step.zoom);
}
void StudioHost::fxCameraOrbit(StudioSurface surface,double dx,double dy) {
    if(!finite({dx,dy})||std::abs(dx)>250||std::abs(dy)>250)return;
    if(surface==StudioSurface::Nature){
        if(!projectLoading_ && displayedNature() && natureSurface_.placement.visible){
            displayedNature()->yaw=std::remainder(displayedNature()->yaw-float(dx)*.01f,6.2831853f);
            displayedNature()->pitch=std::clamp(displayedNature()->pitch+float(dy)*.01f,.08f,1.5f);
        }
        return;
    }
    if(surface==StudioSurface::EffectFile || surface==StudioSurface::GpuEmitter){
        auto& asset=assetSurface(surface);
        if(projectLoading_||!asset.renderer||!asset.placement.visible)return;
        Json input=Json::object();
        input.set("orbitX",Json::number(dx));input.set("orbitY",Json::number(dy));
        onScene([&]{if(surface==StudioSurface::GpuEmitter)asset.renderer->gpuEmitterCommand(gpuEmitterProject_,input);
            else asset.renderer->effectFileCommand(effectFileProject_,input);});
        return;
    }
    if(surface!=StudioSurface::Fx||!fxPreview_ || !fxPlacement_.visible)return;
    onScene([&]{
        if(!fxPreview_->spectraPreviewCommand(Json::parse(R"({"action":"status"})"),session_->workspace().project.dir).getBool("replayPending"))
            fxPreview_->orbit(float(dx),float(dy));
    });
}
void StudioHost::fxCameraZoom(StudioSurface surface,double wheel) {
    if(!std::isfinite(wheel)||std::abs(wheel)>250)return;
    if(surface==StudioSurface::Nature){
        if(!projectLoading_ && displayedNature() && natureSurface_.placement.visible)
            displayedNature()->distance=std::clamp(displayedNature()->distance*float(std::pow(.9,wheel)),2.f,400.f);
        return;
    }
    if(surface==StudioSurface::EffectFile || surface==StudioSurface::GpuEmitter){
        auto& asset=assetSurface(surface);
        if(projectLoading_||!asset.renderer||!asset.placement.visible)return;
        Json input=Json::object();
        input.set("zoom",Json::number(wheel));
        onScene([&]{if(surface==StudioSurface::GpuEmitter)asset.renderer->gpuEmitterCommand(gpuEmitterProject_,input);
            else asset.renderer->effectFileCommand(effectFileProject_,input);});
        return;
    }
    if(surface!=StudioSurface::Fx||!fxPreview_ || !fxPlacement_.visible)return;
    onScene([&]{
        if(!fxPreview_->spectraPreviewCommand(Json::parse(R"({"action":"status"})"),session_->workspace().project.dir).getBool("replayPending"))
            fxPreview_->zoom(float(wheel));
    });
}
void StudioHost::tickLightBake() {
    if (!bakeFiles_) return;
    const auto& ws=session_->workspace();
    const bool stale=session_->graphDocumentScope().getStr("epoch")!=bakeEpoch_ || ws.map.revision!=bakeRevision_;
    if (stale && !pendingBake_) bakeJob_.cancel();
    try {
        if(pendingBake_){
            if(stale)throw std::runtime_error("Map changed during capture");
            ensureScene();
            const bool current=mapSnapshot_ && rulesSnapshot_ && rulesSnapshotProject_==ws.project.dir &&
                mapSnapshot_->path==ws.map.path && mapSnapshot_->revision==ws.map.revision && *rulesSnapshot_==ws.project.rulesJson;
            auto input=onScene([&]{return preview_->prepareLightBake(current?*mapSnapshot_:ws.map,ws.project.dir,ws.project.rules,
                current?*rulesSnapshot_:ws.project.rulesJson,float(ws.project.rules.levelHeight.toDouble()));});
            if(!input)return;
            editor::captureBakeMaterials(*input,ws.map.data,ws.project.rulesJson,ws.project.manifest);
            input->settings=pendingBake_->settings;input->folder=pendingBake_->folder;
            input->force=pendingBake_->force;input->oldHash=pendingBake_->oldHash;
            bakeJob_.start(std::move(*input),
                [files=bakeFiles_](const auto& path,auto& bytes){return files->read(path,bytes);},
                [files=bakeFiles_](const auto& path,const auto& bytes){return files->stage(path,bytes);});
            pendingBake_.reset();
            return;
        }
        const auto result=bakeJob_.poll();
        if (!result) return;
        bakeFailed_=stale || !result->error.empty();
        if (stale) bakeMessage_="Map changed during baking";
        else if (!result->error.empty()) bakeMessage_=result->error;
        else if (result->unchanged) {
            if(result->generatedUvs)bakeFiles_->publishRecoveredUvs();
            bakeMessage_="Baked lighting is up to date";
        }
        else {
            bakeFiles_->publish();
            bakeMessage_="Baked "+std::to_string(result->stats.pages)+
                (result->stats.pages==1?" atlas page and ":" atlas pages and ")+
                std::to_string(result->stats.probes)+(result->stats.probes==1?" probe":" probes");
            if(!result->warnings.empty())bakeMessage_+="\n"+result->warnings;
        }
    } catch (const std::exception& e) { bakeFailed_=true; bakeMessage_=e.what(); }
    pendingBake_.reset();bakeFiles_.reset();
    sendEventPayload("lightBake.finished",Json::string(bakeEpoch_));
}
Json StudioHost::linkedLightBake(const std::string& name,const Json& params) {
    const auto epoch=session_->graphDocumentScope().getStr("epoch");
    Json command=Json::object();
    command.set("expectedDocumentEpoch",Json::string(epoch));
    if(name=="lightbake_bake") {
        Json settings=Json::object();
        for(const auto& [key,value]:params.members())if(key!="force")settings.set(key,value);
        if(params.has("force") && params["force"].type()!=Json::Type::Bool)throw std::runtime_error("Expected boolean force");
        command.set("action",Json::string("start"));
        command.set("force",Json::fromBool(params.getBool("force")));
        lightBakeJob(command,settings);
        Json result=Json::object();
        result.set("ok",Json::fromBool(true));result.set("started",Json::fromBool(true));
        result.set("next",Json::string("Poll lightbake_status until state is idle"));
        return result;
    }
    auto status=lightBakeJob(command);
    const auto display=preview_?onScene([&]{return preview_->bakedSceneStatus();}):Json::object();
    status.set("state",Json::string(pendingBake_?"capture":status.getBool("running")?"baking":"idle"));
    status.set("progress",status["fraction"]);
    status.set("failed",Json::fromBool(bakeEpoch_==epoch && bakeFailed_));
    status.set("bake",editor::lightBakeInfo(session_->workspace()));
    status.set("loaded",Json::fromBool(display.getBool("loaded")));
    status.set("lightmappedPrimitives",Json::number(int64_t(display.getInt("lightmapped"))));
    status.set("probePrimitives",Json::number(int64_t(display.getInt("probed"))));
    return status;
}

Json StudioHost::lightBakeJob(const Json& params,const Json& settings) {
    if (projectLoading_) throw std::runtime_error("Project is loading");
    const auto& ws=session_->workspace();
    const auto epoch=session_->graphDocumentScope().getStr("epoch");
    if (params.getStr("expectedDocumentEpoch")!=epoch) throw std::runtime_error("Map changed");
    const auto action=params.getStr("action","status");
    if (action=="start") {
        const auto relative=editor::lightBakeMapRel(ws);
        if (bakeFiles_) throw std::runtime_error("A light bake is already running");
        if (relative.empty()) throw std::runtime_error("Save the active map before baking");
        if (game_ && game_->state().getBool("active")) throw std::runtime_error("Stop the play-test before baking");
        ensureScene();
        bake::CapturedBake input;
        input.folder=bake::bakeFolderFor(relative);
        input.settings=editor::lightBakeSettings(ws);
        if(settings.size()){
            std::string error;
            if(!bake::settingsFromJson(settings.dump(-1),input.settings,error))throw std::runtime_error(error);
        }
        input.force=params.getBool("force");
        const auto info=editor::lightBakeInfo(ws);
        if(info.getBool("exists"))bake::parseHex64(info.getStr("hash"),input.oldHash);
        auto files=std::make_shared<StudioLightBakeFiles>(ws.project.dir,input.folder);
        if(settings.size())editor::applyLightBakeSettings(session_->workspace(),input.settings);
        pendingBake_=std::move(input);
        bakeFailed_=false;
        bakeFiles_=std::move(files);
        bakeEpoch_=epoch;
        bakeRevision_=ws.map.revision;
        bakeMessage_.clear();
        sendEventPayload("lightBake.started",Json::string(epoch));
    } else if (action=="cancel") {
        if (bakeFiles_ && bakeEpoch_==epoch) {
            if(pendingBake_){
                pendingBake_.reset();bakeFiles_.reset();bakeFailed_=true;bakeMessage_="cancelled";
                sendEventPayload("lightBake.finished",Json::string(epoch));
            } else bakeJob_.cancel();
        }
    } else if (action!="status") throw std::runtime_error("Unknown light bake action");
    const auto progress=bakeJob_.progress();
    Json reply=Json::object();
    reply.set("running",Json::fromBool(bool(bakeFiles_)));
    reply.set("stage",Json::string(pendingBake_?"capture":bakeFiles_?progress.stage:"idle"));
    reply.set("fraction",Json::number(pendingBake_?0.0:double(progress.fraction),4));
    reply.set("message",Json::string(bakeEpoch_==epoch?bakeMessage_:""));
    return reply;
}

void StudioHost::refreshStudioNativePad(){
    // One throttled native poll shared by editor consumers, never alongside
    // the game client, which owns its own backend polling.
    if(game_){studioNativePad_={};studioNativePadIndex_=-1;studioNativePadPolled_=-1;return;}
    const double now=platform_.now();
    if(studioNativePadPolled_>=0&&now>=studioNativePadPolled_&&now-studioNativePadPolled_<.032)return;
    studioNativePadPolled_=now;
    platform::pollGamepads();
    studioNativePadIndex_=-1;studioNativePad_={};
    for(int i=0;i<platform::kMaxGamepads;++i)if(platform::gamepad(i).connected){
        studioNativePadIndex_=i;studioNativePad_=StudioNavigationPad::fromNative(platform::gamepad(i));break;
    }
    if(!studioNativePad_.valid()){studioNativePadIndex_=-1;studioNativePad_={};}
}
void StudioHost::releaseNativePreviewPad(PreviewId session){
    if(session&&session!=nativePadPreview_)return;
    if(auto it=previewBindings_.find(nativePadPreview_);it!=previewBindings_.end())it->second.input.cancelPad();
    nativePadPreview_=0;nativePadPreviewIndex_=-1;
}
StudioNavigationPad StudioHost::nativePreviewPad(PreviewId id,bool senderFocused,bool& resetPad){
    if(!senderFocused||game_||projectLoading_||(!htmlComposite_&&platform_.sceneFocused())){
        releaseNativePreviewPad(id);return {};
    }
    if(nativePadPreview_!=id){
        releaseNativePreviewPad();nativePadPreview_=id;
        resetPad=true;
    }
    refreshStudioNativePad();
    if(nativePadPreviewIndex_!=studioNativePadIndex_){
        resetPad=true;nativePadPreviewIndex_=studioNativePadIndex_;
    }
    return studioNativePad_;
}
void StudioHost::tickSceneGamepad(){
    // Composite Scene obtains standard snapshots from its focused WebView.
    // The existing game client owns native polling whenever its host exists.
    if(htmlComposite_)return;
    if(sceneMarkup_||game_||!preview_||!placement_.visible||!platform_.surfaceDrawable(StudioSurface::Scene)||
       !platform_.sceneFocused()||sceneCaptureActive()||mouse_.active||!splineDrag_.empty()||wpDrag_.active||
       !scenePickerToken_.empty()||forestPlantArm_.isObject()){
        sceneNavigation_.cancelPad();scenePadIndex_=-1;scenePadTime_=0;return;
    }
    const double now=platform_.now();
    const float seconds=scenePadTime_>0?float(std::clamp(now-scenePadTime_,0.,.1)):0.f;
    scenePadTime_=now;
    releaseNativePreviewPad();
    refreshStudioNativePad();
    const int index=studioNativePadIndex_;
    if(index!=scenePadIndex_){sceneNavigation_.cancelPad();scenePadIndex_=index;}
    if(index<0)return;
    const auto sample=studioNativePad_;
    const bool globe=onScene([&]{return preview_->caveGlobeRequested();});
    applySceneNavigationActions(sceneNavigation_.resolvePad(sample,seconds,globe));
}
void StudioHost::tick() {
    placeGroup_.tick(platform_.now());
    if (closeAfterBuild_ && !session_->workspace().building()) { closeAfterBuild_ = false; platform_.requestClose(); }
    if(!projectLoading_)expireSceneInputLease();
    publishBuildingPanelFrame();
    if (projectLoading_) return; // the background thread owns the session right now
    schedulePreviewService();
    tickLightBake();
    if(!launchedPlayers_.empty() && platform_.now()>=nextPlayerCheck_){
        nextPlayerCheck_=platform_.now()+0.5;
        std::erase_if(launchedPlayers_,[&](const LaunchedPlayer& player){
            const auto status=player.exitStatus();
            if(!status)return false;
            if(*status && session_->workspace().project.dir==player.project){
                if(player.mode=="standalone"){
                    const auto message="AiverseGame exited with code "+std::to_string(*status);
                    session_->workspace().log("play",message,true);
                    sendEvent("standalonePlay.error",message);
                    return true;
                }
                const std::string name=player.mode=="listen"?"Host":"Client";
                const auto message=name+" exited with code "+std::to_string(*status)+
                    (player.mode=="listen"?". Check that ports 27100 and 27101 are available.":". Check the server address and project.");
                session_->workspace().log("multiplayer",message,true);
                sendEvent("networkPlay.error",message);
            }
            return true;
        });
    }
    pollScriptChanges();
    reconcileGameInputFocus();
    tickGame();
    tickTextureGraph(session_->workspace().project.dir); // independent of Scene visibility
    // Serve the Hub as soon as it opens. A startup project must finish opening first.
    if (pendingProject_.empty() && session_->pollAgentLink()) {
        sendEvent("assets.changed", "");
        sendEvent("document.changed", "");
        sendEvent("agent.changed", "");
    }
    if (pendingProject_.empty() && session_->pollCollab()) {
        sendEvent("document.changed", "");
        sendEvent("collab.changed", "");
    }
    if (pendingProject_.empty()) pumpCollabPresence();
    // AgentLink can change map/history without any new pointer sample.
    reconcileSceneCapture();
    pollSceneMarkup();
    reapPreviewProjects();
    // An empty workspace has a provisional MapDoc. Only render a loaded project.
    if (session_->workspace().project.dir.empty()) return;
    tickSceneGamepad();
    // Extension gizmos (editor/extensions.lua scene_gizmos) a few times a second.
    if (preview_ && platform_.now() >= nextGizmoPoll_) {
        nextGizmoPoll_ = platform_.now() + 0.2;
        std::vector<StudioScene::OverlayShape> shapes;
        try {
            const Json gizmos = session_->extensionGizmos(); // a temporary would die before the loop (C++20)
            for (const auto& g : gizmos.items()) {
                if (!g.isObject() || shapes.size() >= 256) continue;
                const std::string kind = g.getStr("kind");
                StudioScene::OverlayShape sh;
                sh.kind = kind == "line" ? 1 : kind == "circle" ? 2 : kind == "point" ? 3 : kind == "label" ? 4 : 0;
                if (sh.kind == 4) { sh.text = g.getStr("text"); if (sh.text.empty()) continue; }
                if (!sh.kind) continue;
                auto f = [&](const char* k, double d) { const double v = g[k].toDouble(d); return float(std::isfinite(v) ? v : d); };
                sh.a = {f("x", 0), f("y", 0), f("z", 0)};
                sh.b = {f("x2", 0), f("y2", 0), f("z2", 0)};
                sh.radius = std::clamp(f("radius", sh.kind == 3 ? 4 : 12), 1.f, 120.f);
                sh.thickness = std::clamp(f("thickness", 2), 1.f, 10.f);
                auto c = [&](const char* k, double d) { return uint8_t(std::clamp(f(k, float(d)), 0.f, 1.f) * 255); };
                sh.r = c("r", 0.35); sh.g = c("g", 0.7); sh.bl = c("b", 1.0);
                shapes.push_back(sh);
            }
        } catch (...) {}
        extShapes_ = std::move(shapes);
        if (!session_->splineEdit().empty() && splineDrag_.empty()) splineCache_ = session_->splineHandles();
        else if (session_->splineEdit().empty()) splineCache_ = Json();
        rebuildOverlay();
    }
    editor::physis_remote::link().poll(::aiverse::net::nowMs());
    tickAgentScreenshot();
    pollAgentRequests();
    finishLensCapture();
    if(gpuEmitterSurface_.renderer && gpuEmitterProject_!=session_->workspace().project.dir)
        surfaceDetached(StudioSurface::GpuEmitter);
    if(gpuEmitterSurface_.renderer && gpuEmitterSurface_.placement.visible && platform_.surfaceDrawable(StudioSurface::GpuEmitter)){
        try { onScene([&]{platform_.sceneThreadScope([&]{
            const auto& rect=gpuEmitterSurface_.placement;
            gpuEmitterSurface_.renderer->drawGpuEmitter(rect.pixelsW,rect.pixelsH);
        });}); } catch(const std::exception& e){sendEvent("gpuEmitter.previewError",e.what());surfaceDetached(StudioSurface::GpuEmitter);}
    }
    if(effectFileSurface_.renderer && effectFileProject_!=session_->workspace().project.dir)
        surfaceDetached(StudioSurface::EffectFile);
    if(effectFileSurface_.renderer && effectFileSurface_.placement.visible && platform_.surfaceDrawable(StudioSurface::EffectFile)){
        try { onScene([&]{platform_.sceneThreadScope([&]{
            const auto& rect=effectFileSurface_.placement;
            effectFileSurface_.renderer->drawEffectFile(rect.pixelsW,rect.pixelsH);
        });}); } catch(const std::exception& e){sendEvent("effectFile.previewError",e.what());surfaceDetached(StudioSurface::EffectFile);}
    }
    if(weatherLights_ && lightingSurface_.placement.visible && platform_.surfaceDrawable(StudioSurface::Lighting)) {
        if(session_->graphDocumentScope().getStr("epoch")!=weatherEpoch_) {
            weatherLights_.reset();
            if(lightingSurface_.renderer)onScene([&]{lightingSurface_.renderer.reset();});
        } else try {
            if(!renderThread_){
                const char* threaded=std::getenv("AIVERSE_STUDIO_RENDER_THREAD");
                renderThread_=std::make_unique<StudioRenderThread>([this]{renderSceneFrame();},!(threaded&&std::string(threaded)=="0"));
            }
            const double seconds=platform_.now()-weatherStart_;
            onScene([&]{platform_.sceneThreadScope([&]{
                auto& asset=lightingSurface_;
                if(!asset.renderer)asset.renderer=std::make_unique<StudioScene>(platform_.createDevice(StudioSurface::Lighting));
                render::Lighting environment;
                weatherLights_->updateSky(environment,seconds);
                weatherDay_.night=weatherLights_->night();
                asset.renderer->setWeatherPreview(environment,weatherDay_,float(seconds));
                const auto& ws=session_->workspace();
                asset.renderer->frame(asset.placement.pixelsW,asset.placement.pixelsH,ws.map,ws.map.data.worldSpace,
                    "","",Json{},0,float(ws.project.rules.levelHeight.toDouble()),ws.project.dir,ws.project.rulesJson);
            });});
        } catch(const std::exception& e) {
            weatherLights_.reset();
            sendEvent("lighting.previewError",e.what());
            surfaceDetached(StudioSurface::Lighting);
        }
    }
    if(lensSurface_.renderer && lensProject_!=session_->workspace().project.dir) surfaceDetached(StudioSurface::LensCamera);
    if(lensSurface_.renderer && lensSurface_.placement.visible && platform_.surfaceDrawable(StudioSurface::LensCamera)) {
        try {
            onScene([&] { platform_.sceneThreadScope([&] {
                if(!lensSurface_.renderer->lensCameraReady())return;
                const auto& ws=session_->workspace();
                lensSurface_.renderer->frame(lensSurface_.placement.pixelsW,lensSurface_.placement.pixelsH,
                    ws.map,ws.map.data.worldSpace,"","",Json{},0,float(ws.project.rules.levelHeight.toDouble()),
                    ws.project.dir,ws.project.rulesJson);
            }); });
        } catch(const std::exception& e) {
            sendEvent("lens.previewError",e.what());
            surfaceDetached(StudioSurface::LensCamera);
        }
    }
    for (const auto surface : {StudioSurface::Attachments, StudioSurface::SourceModel, StudioSurface::ImportedClip}) {
        auto& asset = assetSurface(surface);
        const bool source = surface == StudioSurface::SourceModel;
        const bool clip = surface == StudioSurface::ImportedClip;
        const auto& project = clip ? importedClipProject_ : source ? sourceModelProject_ : attachmentProject_;
        if (asset.renderer && project != session_->workspace().project.dir) surfaceDetached(surface);
        if (!asset.renderer || !asset.placement.visible || !platform_.surfaceDrawable(surface)) continue;
        try {
            onScene([&] { platform_.sceneThreadScope([&] {
                if(source)asset.renderer->drawSourceModel(asset.placement.pixelsW,asset.placement.pixelsH);
                else asset.renderer->drawAttachments(asset.placement.pixelsW,asset.placement.pixelsH);
            }); });
        } catch(const std::exception& e) {
            sendEvent(clip ? "importedClip.previewError" : source ? "sourceModel.previewError" : "attachments.previewError",e.what());
            surfaceDetached(surface);
        }
    }
    tickNaturePreview();
    tickAnimationPreview(StudioSurface::AnimationGraph);
    tickAnimationPreview(StudioSurface::AnimationRig);
    tickCharacterPreview(StudioSurface::FacialRig);
    tickCharacterPreview(StudioSurface::Character);
    tickCharacterPreview(StudioSurface::Appearance);
    if(!facialRigSurface_.placement.visible)session_->rigPreviewBinding().setGpuStatus(false,"Facial Rig preview hidden");
    if(!activeHumanRenderer())session_->setFacialPreviewGpuStatus(false,"Character preview hidden");
    tickAssetPreview(StudioSurface::Material);
    tickAssetPreview(StudioSurface::Shader);
    tickFx(); // dedicated native FX drawable continues even if Scene is hidden
    if (!placement_.visible || !platform_.surfaceDrawable(StudioSurface::Scene)) {
        // ProjectSplash hides the native Scene viewport via data-native-overlay while
        // waiting for model streaming to finish; keep streaming on the render thread
        // without touching the swapchain so the splash completes instead of deadlocking.
        if (loadingShown_) {
            try {
                ensureScene();
                tickScene(true);
            } catch (const std::exception& e) {
                loadingShown_ = false;
                lastLoadDone_ = lastLoadTotal_ = -1;
                sendLoading("done", "", 0, 0);
                failScene(e.what());
            }
        }
        return;
    }
    try {
        ensureScene();
        tickScene();
    } catch (const std::exception& e) {
        failScene(e.what());
    }
}
// UI thread: snapshot what the map frame reads (document, rules, editor state), hand it to the
// render thread and publish the last finished frame's results.
void StudioHost::tickScene(bool preloadOnly) {
    const auto& ws = session_->workspace();
    const double now = platform_.now();
    const auto& map = ws.map;
    // Copy only on change (and once a second for edits that did not bump the revision).
    const auto document=session_->sceneDocument();
    if (!mapSnapshot_ || !mapSnapshotDocument_ || *mapSnapshotDocument_!=document || now >= nextMapSnapshot_) {
        auto copy = std::make_shared<editor::MapDoc>();
        copy->data = map.data; copy->path = map.path; copy->revision = map.revision;
        mapSnapshot_ = std::move(copy); mapSnapshotDocument_=std::make_shared<const StudioSceneDocument>(document); nextMapSnapshot_ = now + 1.0;
    }
    if (!rulesSnapshot_ || rulesSnapshotProject_ != ws.project.dir || now >= nextRulesCheck_) {
        const size_t hash = std::hash<std::string>{}(ws.project.rulesJson.dump(-1));
        const bool rulesChanged=!rulesSnapshot_ || rulesSnapshotProject_ != ws.project.dir || hash != rulesSnapshotHash_;
        const auto& manifestTerrain=ws.project.manifest["terrain"];
        if(rulesChanged || manifestTerrain!=planetManifestTerrain_){
            auto look=std::make_shared<game::TerrainLook>();
            game::applyTerrainLook(*look,ws.project.rulesJson["terrain"]);
            game::applyTerrainLook(*look,manifestTerrain);
            planetLookSnapshot_=std::move(look);planetManifestTerrain_=manifestTerrain;
        }
        if (rulesChanged) {
            rulesSnapshot_ = std::make_shared<const Json>(ws.project.rulesJson);
            rulesSnapshotHash_ = hash; rulesSnapshotProject_ = ws.project.dir;
        }
        nextRulesCheck_ = now + 1.0;
    }
    FrameInputs in;
    const auto& gamePost=ws.project.manifest["postfx"];
    if (!gamePostSnapshot_ || *gamePostSnapshot_!=gamePost) gamePostSnapshot_=std::make_shared<const Json>(gamePost);
    in.gamePost=gamePostSnapshot_;
    in.postQuality=postQuality_;in.postVisible=postInScene_;
    in.width = placement_.pixelsW; in.height = placement_.pixelsH;
    if(erosionHighlightDocument_ && *erosionHighlightDocument_==document)in.erosionHighlight=erosionHighlight_;
    in.natureLayers=natureLayers_;
    in.document=mapSnapshotDocument_;in.map = mapSnapshot_; in.rules = rulesSnapshot_;in.planetLook=planetLookSnapshot_;
    const auto& brush=session_->sceneBrush();
    in.brushArmed=brush.armed;
    in.editBaseTerrain=brush.editsBaseGrid() && !map.data.worldSpace;
    if(brush.armed && brush.kind=="region")in.regionBorderLetter=brush.regionLetter.front();
    else if(brush.regionBorders)in.regionBorderLetter='.';
    in.fps = ws.map.data.worldSpace;
    in.geometryFile=editor::configuredGeometryScene(ws);
    in.preloadOnly = preloadOnly;
    in.selected = session_->selectedObjectId();
    in.levelHeight = float(ws.project.rules.levelHeight.toDouble());
    in.project = ws.project.dir;
    const auto ids = session_->selectedObjectIds();
    in.selection = std::set<std::string>(ids.begin(), ids.end());
    if(!preloadOnly && (!game_||!game_->active()) && in.document)
        in.hierarchy=session_->hierarchyFrame(*in.document);
    in.hidden = session_->hiddenIds(); in.locked = session_->lockedIds(); in.hover = hoverId_;
    if((natureLayers_.physisOutlines||natureLayers_.physisHeatmap||natureLayers_.physisWind||natureLayers_.physisFire)&&game_&&!map.data.planet()&&game_->launchedMapCurrent()&&studioPlaySourceMatches(game_->launchPlan(),ws)){
        if(now>=nextNatureSample_){
            const auto camera=onScene([&]{return preview_->cameraState();});
            outlines_.reset();
            if(natureLayers_.physisOutlines){
                if(const auto* world=game_->localPhysisWorld()){
                    auto rings=std::make_shared<StudioScene::FieldOutlines>();
                    editor::eachPhysisOverlayVolume(*world,world->resourceConst<physis::State>()->tick,[&](Vec3 center,Real radius,physis::DebugColor color){
                        if(rings->size()<32 && radius>Real{})rings->push_back({center,radius,color});
                    });
                    outlines_=std::move(rings);
                }
            }
            heatmap_.reset();
            if(natureLayers_.physisHeatmap){
                if(const auto* world=game_->localPhysisWorld()){
                    editor::PhysisSceneOverlayState overlay;
                    overlay.radiusCells=natureLayers_.physisRadius;
                    overlay.stride=natureLayers_.physisStride;
                    overlay.layer=static_cast<physis::DiagnosticLayer>(natureLayers_.physisLayer);
                    editor::updatePhysisOverlayTiles(overlay,*world,camera.target.x,camera.target.z);
                    heatmap_=std::make_shared<const StudioScene::HeatmapTiles>(std::move(overlay.tiles));
                }
            }
            if(natureLayers_.physisWind||natureLayers_.physisFire)
                natureFrame_=game_->natureFrame(std::floor(camera.target.x/natureLayers_.spacing)*natureLayers_.spacing,std::floor(camera.target.z/natureLayers_.spacing)*natureLayers_.spacing,natureLayers_.radius);
            nextNatureSample_=now+.25;
        }
        if(natureLayers_.physisOutlines)in.outlines=outlines_;
        if(natureLayers_.physisHeatmap)in.heatmap=heatmap_;
        in.nature=natureFrame_;
    }else{outlines_.reset();heatmap_.reset();natureFrame_.reset();nextNatureSample_=0;}
    in.wind = session_->windPreview();
    {
        std::lock_guard<std::mutex> io(renderIoMutex_);
        renderInputs_ = std::move(in);
    }
    renderThread_->kick();
    FrameOutputs out;
    {
        std::lock_guard<std::mutex> io(renderIoMutex_);
        if (!renderOutputsFresh_) return;
        out = renderOutputs_; renderOutputsFresh_ = false;
    }
    if (!out.error.empty()) {
        if (loadingShown_) {
            loadingShown_ = false; lastLoadDone_ = lastLoadTotal_ = -1;
            sendLoading("done", "", 0, 0);
        }
        failScene(out.error);
        return;
    }
    publishSceneFrame(out);
}
// Render thread: one map frame from the latest published inputs.
void StudioHost::renderSceneFrame() {
    FrameInputs in;
    {
        std::lock_guard<std::mutex> io(renderIoMutex_);
        in = renderInputs_;
    }
    if (!in.map || !in.rules || !preview_) return;
    FrameOutputs out;
    try {
        platform_.sceneThreadScope([&] {
            if (in.preloadOnly) {
                preview_->preloadSceneModels(*in.map, in.fps, in.levelHeight, in.project, *in.rules);
                out.load = preview_->modelLoadProgress();
                out.preloadOnly = true;
                return;
            }
            preview_->setHierarchyFrame(std::move(in.hierarchy));
            preview_->setEditorState(std::move(in.selection), std::move(in.hidden), std::move(in.locked), std::move(in.hover));
            if(!in.brushArmed)preview_->setBrushCursor(false,{},0);
            preview_->setNatureLayers(in.natureLayers);
            preview_->syncStaticGeometry(in.project,in.geometryFile);
            preview_->setPlanetTerrainLook(in.planetLook);
            preview_->setBaseTerrainView(in.editBaseTerrain);
            preview_->setRegionBorders(in.regionBorderLetter);
            preview_->setErosionHighlight(in.erosionHighlight);
            preview_->setFieldOutlines(in.outlines);
            preview_->setHeatmapTiles(in.heatmap);
            preview_->setNatureFrame(in.nature);
            preview_->setWindPreview(in.wind);
            preview_->setPostPreview(in.project,*in.gamePost,in.map->data.extra["postfx"],in.postQuality,in.postVisible);
            preview_->renderMapOutput(*in.document,in.width,in.height,[&](int width,int height){
                preview_->frame(width,height, *in.map, in.fps, in.selected, "", Json::object(), 0,
                            in.levelHeight, in.project, *in.rules, nullptr);
            });
            renderedSceneDocument_=in.document;
            out.lightingStatus = preview_->lightingStatus();
            out.load = preview_->modelLoadProgress();
            out.camera = preview_->cameraState();
            out.thumbnails = preview_->takeFinishedThumbnails();
            out.drawCalls = preview_->drawCalls();
            out.spectraStatus = preview_->spectraSceneStatus();
        });
    } catch (const std::exception& e) {
        out.error = e.what();
        if (out.error.empty()) out.error = "Scene render failed";
    }
    std::lock_guard<std::mutex> io(renderIoMutex_);
    renderOutputs_ = std::move(out);
    renderOutputsFresh_ = true;
}
// Events of a finished Scene frame (UI thread): Stats history, GPU and lighting status,
// model streaming progress, viewport.ready and the HTML gizmo camera.
void StudioHost::publishSceneFrame(const FrameOutputs& out) {
    if (out.preloadOnly) {
        const auto& load = out.load;
        if (load.total > 0 && load.done < load.total) {
            if (load.done != lastLoadDone_ || load.total != lastLoadTotal_) {
                lastLoadDone_ = load.done; lastLoadTotal_ = load.total; loadingShown_ = true;
                sendLoading("models", load.current, load.done, load.total);
            }
        } else if (loadingShown_) {
            loadingShown_ = false; lastLoadDone_ = lastLoadTotal_ = -1;
            sendLoading("done", "", load.total, load.total);
        }
        return;
    }
    {
        // Stats panel: smoothed time between finished Scene frames.
        const double now = platform_.now();
        if (lastSceneFrame_ > 0) {
            const double ms = (now - lastSceneFrame_) * 1000.0;
            sceneFrameMs_ = sceneFrameMs_ <= 0 ? ms : sceneFrameMs_ * 0.95 + ms * 0.05;
            frameHistory_.push_back({float(ms), out.drawCalls, simulationMsSinceSceneFrame_});
            if (frameHistory_.size() > 6000) frameHistory_.pop_front();
        }
        simulationMsSinceSceneFrame_ = 0;
        lastSceneFrame_ = now;
        session_->setSceneFrameStats(sceneFrameMs_, ++sceneFrameCount_);
    }
    // SpectraFX failures (graph definition, admission, shader/pipeline, draw) are
    // never silent: Console line, inspector field and fx_graph_* results.
    if (session_->setSpectraSceneStatus(out.spectraStatus)) sendEvent("document.changed", "");
    for (const auto& asset : out.thumbnails) {
        Json payload = Json::object();
        payload.set("path", Json::string(asset));
        sendEventPayload("asset.thumbnail", payload);
    }
    if ((lightingStatusTicks_++ % 60) == 0) sendEvent("lighting.status", out.lightingStatus);
    {
        // Scene model streaming progress (status bar / splash).
        const auto& load = out.load;
        if (load.total > 0 && load.done < load.total) {
            if (load.done != lastLoadDone_ || load.total != lastLoadTotal_) {
                lastLoadDone_ = load.done; lastLoadTotal_ = load.total; loadingShown_ = true;
                sendLoading("models", load.current, load.done, load.total);
            }
        } else if (loadingShown_) {
            loadingShown_ = false; lastLoadDone_ = lastLoadTotal_ = -1;
            sendLoading("done", "", load.total, load.total);
        }
    }
    if (!readyEmitted_) {
        sendEvent("viewport.ready", "Native Renderer3D");
        readyEmitted_ = true;
        cameraSent_ = false;
    }
    publishCamera(out.camera);
}
void StudioHost::failScene(const std::string& message) {
    closeSceneMarkup();
    platform_.log("AIVERSE native Scene failed: " + message);
    sendEvent("viewport.error", message);
    readyEmitted_ = false;
    placement_.visible = false;
    // Reset all physical capture owners even when the renderer has failed.
    try{cancelScenePointer();}
    catch(const std::exception&){ /* The failed renderer is retired below. */ }
    {
        ViewportRect hidden;
        NativeViewportPlacement none;
        (void)platform_.placeSurface(StudioSurface::Scene, hidden, none);
    }
    {
        std::lock_guard<std::mutex> io(renderIoMutex_);
        renderOutputsFresh_ = false;
    }
    textureGraphWork_=false;textureGraphScope_.clear();textureGraphError_.clear();
    try { onScene([&] { preview_.reset(); }); }
    catch (const std::exception& e) { platform_.log(std::string("AIVERSE native Scene release failed: ") + e.what()); }
}
void StudioHost::publishCamera(const StudioScene::CameraState& camera) {
    if (!htmlComposite_) return;
    if (cameraSent_ && std::abs(camera.yaw - lastCameraYaw_) < 1e-4 && std::abs(camera.pitch - lastCameraPitch_) < 1e-4 &&
        std::abs(camera.distance - lastCameraDistance_) <= 1e-3 * std::max(1.0, lastCameraDistance_) &&
        lastCameraOrtho_ == camera.ortho) return;
    lastCameraYaw_ = camera.yaw; lastCameraPitch_ = camera.pitch;
    lastCameraDistance_ = camera.distance; lastCameraOrtho_ = camera.ortho; cameraSent_ = true;
    Json payload = Json::object();
    payload.set("yaw", Json::number(double(camera.yaw), 5));
    payload.set("pitch", Json::number(double(camera.pitch), 5));
    payload.set("distance", Json::number(double(camera.distance), 4));
    payload.set("ortho", Json::fromBool(camera.ortho));
    sendEventPayload("viewport.camera", payload);
}

// ---------------------------------------------------------------- Scene operations
void StudioHost::orbit(double dx, double dy) { if (preview_ && finite({dx, dy})) onScene([&] { preview_->orbit(float(dx), float(dy)); }); }
void StudioHost::zoom(double amount) { if (preview_ && std::isfinite(amount)) onScene([&] { preview_->zoom(float(amount)); }); }
void StudioHost::look(double dx, double dy) { if (preview_ && finite({dx, dy})) onScene([&] { preview_->look(float(dx), float(dy)); }); }
void StudioHost::pan(double dx, double dy) { if (preview_ && finite({dx, dy})) onScene([&] { preview_->pan(float(dx), float(dy)); }); }
void StudioHost::moveCamera(double right, double up, double forward) {
    if (preview_ && finite({right, up, forward})) onScene([&] { preview_->move(float(right), float(up), float(forward)); });
}
void StudioHost::focusLiveSelection() {
    if (!game_ || projectLoading_) return;
    const auto position = game_->selectedEntityPosition();
    if (!position) return;
    ensureScene();
    const bool worldSpace=session_->workspace().map.data.worldSpace;
    onScene([&] {
        if(worldSpace || !preview_->hasSceneCamera()) {
            preview_->requestSceneFocus(*position,18.f);
        } else {
            const auto camera=preview_->cameraState();
            preview_->tweenCamera(*position,18.f,camera.yaw,camera.pitch);
        }
    });
    sendEventPayload("ui.showPanel",Json::parse(R"({"panel":"scene"})"));
}

void StudioHost::focusSelection() {
    if (projectLoading_ || !preview_) return;
    onScene([&] { preview_->focusSelected(session_->workspace().map, session_->workspace().map.data.worldSpace, session_->selectedObjectId()); });
}
void StudioHost::pumpCollabPresence() {
    const auto& collab=session_->collab();
    if(!collab.active()){
        if(!collabPeersKey_.empty()){
            collabPeersKey_.clear();collabFollowActor_=0;collabFollowCamera_.clear();collabFilesRevision_=0;
            if(preview_)onScene([&]{preview_->setCollabMarks({});});
            sendEvent("collab.changed","");
        }
        return;
    }
    // Project files others changed were written to disk: panels and asset caches reload them.
    if(collab.filesRevision()!=collabFilesRevision_){
        collabFilesRevision_=collab.filesRevision();
        sendEvent("workspace.changed","");sendEvent("ui.assetsChanged","");sendEvent("collab.changed","");
    }
    const auto now=std::chrono::steady_clock::now();
    if(now-lastCollabPresence_<std::chrono::milliseconds(120))return;
    lastCollabPresence_=now;
    if(preview_&&!projectLoading_){
        float eye[3]={0,0,0},target[3]={0,0,0};
        const bool camera=onScene([&]{
            if(!preview_->hasSceneCamera())return false;
            const auto e=preview_->cameraEye();const auto st=preview_->cameraState();
            eye[0]=e.x;eye[1]=e.y;eye[2]=e.z;target[0]=st.target.x;target[1]=st.target.y;target[2]=st.target.z;
            return true;
        });
        if(camera)session_->publishCollabView(eye,target);
    }
    const Json status=collab.status();
    const std::string key=status["peers"].dump(-1);
    if(key==collabPeersKey_)return;
    collabPeersKey_=key.empty()?"[]":key;
    auto marks=editor::collabPeerMarks(status);
    if(collabFollowActor_){
        const auto it=std::find_if(marks.begin(),marks.end(),[&](const auto& m){return m.actor==collabFollowActor_;});
        if(it==marks.end())collabFollowActor_=0,collabFollowCamera_.clear();   // left: stop following
        else if(it->hasCamera){
            const std::string cam=std::to_string(it->eye[0])+","+std::to_string(it->eye[1])+","+std::to_string(it->eye[2])+"/"+
                std::to_string(it->target[0])+","+std::to_string(it->target[1])+","+std::to_string(it->target[2]);
            editor::CollabOrbit orbit;
            if(cam!=collabFollowCamera_&&editor::collabOrbitFromEye(it->eye,it->target,orbit)&&preview_){
                collabFollowCamera_=cam;
                onScene([&]{preview_->lookFromCollab(orbit);});
            }
        }
    }
    if(preview_)onScene([&]{preview_->setCollabMarks(std::move(marks));});
    sendEvent("collab.changed","");
}

// studio.collabFollow {actor, mode}: "once" moves the Scene camera to that participant's view, "follow" keeps
// doing so while their camera moves, actor 0 (or mode "stop") stops following. Programmatic camera setter.
Json StudioHost::collabFollow(const Json& params) {
    const auto& collab=session_->collab();
    if(!collab.active())throw std::runtime_error("Not in a collaborative session");
    const int64_t actor=params.getInt("actor",0);
    const std::string mode=params.getStr("mode","once");
    if(mode!="once"&&mode!="follow"&&mode!="stop")throw std::invalid_argument("mode must be once, follow or stop");
    Json out=Json::object();
    if(mode=="stop"||actor==0){collabFollowActor_=0;collabFollowCamera_.clear();out.set("following",Json::number(int64_t(0)));return out;}
    const auto marks=editor::collabPeerMarks(collab.status());
    const auto it=std::find_if(marks.begin(),marks.end(),[&](const auto& m){return int64_t(m.actor)==actor;});
    if(it==marks.end())throw std::runtime_error("That participant is not in the session");
    editor::CollabOrbit orbit;
    if(!it->hasCamera||!editor::collabOrbitFromEye(it->eye,it->target,orbit))
        throw std::runtime_error(it->name+" has not shared a Scene camera yet");
    if(projectLoading_||!preview_)throw std::runtime_error("Scene is not ready");
    onScene([&]{preview_->lookFromCollab(orbit);});
    collabFollowActor_=mode=="follow"?uint32_t(actor):0;
    collabFollowCamera_.clear();
    out.set("following",Json::number(int64_t(collabFollowActor_)));
    return out;
}
void StudioHost::resetView() { if (preview_) onScene([&] { preview_->resetView(); }); }
void StudioHost::frameAll() {
    if (projectLoading_ || !preview_) return;
    onScene([&] { preview_->frameAll(session_->workspace().map, session_->workspace().map.data.worldSpace); });
}
void StudioHost::setPivotSnap(bool on) { if (preview_) onScene([&] { preview_->setPivotSnap(on); }); }
void StudioHost::setTool(int tool) {
    if (!preview_ || tool < 0 || tool > 3) return;
    // Toolbar snapshots often repeat the active tool. They must not retire
    // renderer capture while the host still owns it.
    if(int(onScene([&]{return preview_->transformTool();}))==tool)return;
    if(sceneEditInput_.held()||!transformDragScope_.empty()||mouse_.active||wpDrag_.active)
        cancelScenePointer();
    onScene([&] { preview_->setTransformTool(StudioScene::TransformTool(tool)); });
    static const char* names[4] = {"view", "move", "rotate", "scale"};
    sendEvent("viewport.tool", names[tool]);
}
int StudioHost::tool() { return preview_ ? int(onScene([&] { return preview_->transformTool(); })) : 1; }
bool StudioHost::gizmoAt(double x, double y, double w, double h) {
    if (!preview_) return false;
    const int hit = onScene([&] { return preview_->orientationGizmoHit(float(x), float(y), float(w), float(h)); });
    if (hit < 0) return false;
    onScene([&] { preview_->activateOrientationGizmo(hit); });
    return true;
}
bool StudioHost::moveBegin(double x, double y, double w, double h) {
    if (projectLoading_ || !session_ || !preview_ || !scenePickerToken_.empty() ||
        !transformDragScope_.empty()) return false;
    const auto scope=session_->graphDocumentScope().dump(-1);
    if(!onScene([&] { return preview_->beginTransformDrag(float(x), float(y), float(w), float(h)); }))return false;
    transformDragScope_=scope;
    transformDragSelection_=session_->selectedObjectIds();
    if(!transformSelectionCurrent()){cancelScenePointer();return false;}
    return true;
}
bool StudioHost::transformSelectionCurrent()const{
    if(!session_||transformDragSelection_.empty()||transformDragSelection_!=session_->selectedObjectIds())return false;
    for(const auto& id:transformDragSelection_)
        if(session_->lockedIds().contains(id)||session_->hiddenIds().contains(id))return false;
    return true;
}
void StudioHost::moveUpdate(double x, double y, double w, double h, bool invertSnap) {
    if(transformDragScope_.empty())return;
    if(projectLoading_||!session_||!preview_||transformDragScope_!=session_->graphDocumentScope().dump(-1)||!transformSelectionCurrent()){
        cancelScenePointer();return;
    }
    const std::string caption = onScene([&] {
        preview_->updateTransformDrag(float(x), float(y), float(w), float(h), invertSnap);
        return preview_->transformCaption();
    });
    if (caption != lastActionCaption_) { lastActionCaption_ = caption; sendEvent("viewport.action", caption); }
}
void StudioHost::moveEnd() {
    if(transformDragScope_.empty())return; // orphan or duplicate release
    if(projectLoading_||!session_||!preview_||transformDragScope_!=session_->graphDocumentScope().dump(-1)||!transformSelectionCurrent()){
        cancelScenePointer();return;
    }
    transformDragScope_.clear(); // consume once before dispatching any edit
    const auto capturedSelection=std::exchange(transformDragSelection_,{});
    const auto commit = onScene([&] { return preview_->endTransformDrag(); });
    lastActionCaption_.clear();
    sendEvent("viewport.action", "");
    if(commit&&(!commit->expectedRevision||
       capturedSelection.empty()||commit->id!=capturedSelection.back()||
       *commit->expectedRevision!=session_->workspace().map.revision||
       session_->lockedIds().contains(commit->id)||session_->hiddenIds().contains(commit->id))){
        onScene([&]{preview_->clearTransformPreview();});return;
    }
    if(commit&&commit->surfacePlacement.isObject()){
        Json params=Json::object();params.set("entityId",Json::string(commit->id));
        params.set("componentId",Json::string("SurfacePlacement"));
        params.set("key",Json::string("placement"));params.set("value",commit->surfacePlacement);
        if(commit->expectedRevision)params.set("expectedRevision",Json::number(int64_t(*commit->expectedRevision)));
        const auto outcome=request("studio.setProperty",params);
        if(outcome.has("error"))platform_.log("AIVERSE planet move: "+outcome.getStr("error"));
        else sendEvent("document.changed","");
        return;
    }
    using Tool = StudioScene::TransformTool;
    const bool unchanged = !commit ||
        (commit->tool == Tool::Move && std::abs(commit->move.x) + std::abs(commit->move.y) + std::abs(commit->move.z) < 1e-4f) ||
        (commit->tool == Tool::Rotate && (!std::isfinite(commit->degrees) || std::abs(commit->degrees) < 1e-3f)) ||
        (commit->tool == Tool::Scale && (!std::isfinite(commit->factor) || std::abs(commit->factor - 1.0f) < 1e-4f));
    if (unchanged) { onScene([&] { preview_->clearTransformPreview(); }); return; }
    // Read current Transform values through the same inspector API the UI uses, then
    // write ONE undoable studio.setProperties (y promotes legacy units; lights use height).
    Json params = Json::object();
    params.set("entityId", Json::string(commit->id));
    const auto inspected = request("studio.inspect", params);
    Json colliderScope;
    std::map<std::string, double> current;
    for (const auto& component : inspected["result"]["components"].items()) {
        const bool box=component.getStr("id")=="OrientedBoxCollider" && commit->tool!=Tool::Move;
        if(box)colliderScope=component["scope"];
        if (!box && component.getStr("id") != "Transform") continue;
        for (const auto& field : component["properties"].items())
            if (field.getBool("editable", true) && field["value"].isNumber()) current[field.getStr("key")] = field["value"].toDouble();
    }
    Json values = Json::object();
    auto add = [&](std::initializer_list<const char*> keys, auto apply, int digits) {
        for (const char* key : keys) if (current.count(key)) { values.set(key, Json::number(apply(current[key]), digits)); return; }
    };
    if (commit->tool == Tool::Move) {
        const float d[3] = {commit->move.x, commit->move.y, commit->move.z};
        if (std::abs(d[0]) > 1e-5f) add({"x"}, [&](double v) { return v + d[0]; }, 4);
        if (std::abs(d[1]) > 1e-5f) add({"y", "height"}, [&](double v) { return v + d[1]; }, 4);
        if (std::abs(d[2]) > 1e-5f) add({"z"}, [&](double v) { return v + d[2]; }, 4);
        // Surface snap: the moved object rests on the terrain at its new spot.
        if (surfaceSnap_ && commit->id.rfind("entity:", 0) == 0 && current.count("x") && current.count("z") && current.count("y")) {
            const auto& ws = session_->workspace();
            const float nx = float(current["x"] + d[0]), nz = float(current["z"] + d[2]);
            values.set("y", Json::number(double(terrainPreviewHeight(ws.map.data, nx, nz, float(ws.project.rules.levelHeight.toDouble()))), 4));
        }
    } else if (commit->tool == Tool::Rotate && commit->axis >= 0 && commit->axis < 3) {
        static const char* keys[3] = {"rotationX", "rotationY", "rotationZ"};
        add({keys[commit->axis]}, [&](double v) { return std::remainder(v + double(commit->degrees), 360.0); }, 3);
    } else if (commit->tool == Tool::Scale) {
        static const char* keys[3] = {"scaleX", "scaleY", "scaleZ"};
        for (int a = 0; a < 3; ++a) if (commit->axis == 3 || commit->axis == a || (commit->axis >= 4 && commit->axis - 4 != a))
            add({keys[a]}, [&](double v) { return std::clamp(v * double(commit->factor), 0.001, 10000.0); }, 4);
    }
    if (!values.members().empty()) {
        Json set = Json::object();
        set.set("entityId", Json::string(commit->id));
        set.set("componentId", Json::string(colliderScope.isObject()?"OrientedBoxCollider":"Transform"));
        if(colliderScope.isObject())set.set("scope",colliderScope);
        set.set("values", values);
        if(commit->expectedRevision)set.set("expectedRevision",Json::number(int64_t(*commit->expectedRevision)));
        const auto outcome = request("studio.setProperties", set);
        if (outcome.has("error")) platform_.log("AIVERSE transform: " + outcome.getStr("error"));
    }
    onScene([&] { preview_->clearTransformPreview(); });
    sendEvent("document.changed", "");
}
void StudioHost::marquee(double ax, double ay, double bx, double by, double w, double h) {
    if (!preview_ || w < 2 || h < 2) return;
    onScene([&] { preview_->setMarquee(true, float(ax / w), float(ay / h), float(bx / w), float(by / h)); });
}
void StudioHost::marqueeEnd(double ax, double ay, double bx, double by, double w, double h, const std::string& mode) {
    if (projectLoading_) { if (preview_) onScene([&] { preview_->setMarquee(false); }); return; }
    if (!preview_) return;
    const auto ids = onScene([&] {
        preview_->setMarquee(false);
        return preview_->idsInRect(float(ax), float(ay), float(bx), float(by), float(w), float(h),
                                   session_->workspace().map, session_->workspace().map.data.worldSpace);
    });
    Json params = Json::object(), list = Json::array();
    for (const auto& id : ids) list.push(Json::string(id));
    params.set("ids", list);
    params.set("mode", Json::string(mode));
    if (!request("studio.select", params).has("error")) sendEvent("selection.changed", "");
}
void StudioHost::hover(double x, double y, double w, double h) {
    if (projectLoading_ || !preview_ || onScene([&] { return preview_->transformDragActive(); })) return;
    if (updateBrushCursor(x, y, w, h)) return;
    const std::string id = x < 0 || y < 0 ? std::string() : onScene([&] {
        return preview_->pick(float(x), float(y), float(w), float(h), session_->workspace().map, session_->workspace().map.data.worldSpace); });
    if (id == hoverId_) return;
    hoverId_ = id;
    sendEvent("viewport.hover", id);
}
void StudioHost::selectionAction(const std::string& method) {
    if (projectLoading_) return;
    Json params = Json::object(), list = Json::array();
    for (const auto& id : session_->selectedObjectIds()) list.push(Json::string(id));
    if (list.size() == 0) return;
    params.set("entityIds", list);
    const auto outcome = request(method.c_str(), params);
    if (outcome.has("error")) { platform_.log("AIVERSE " + method + ": " + outcome.getStr("error")); return; }
    sendEvent("document.changed", "");
    sendEvent("selection.changed", "");
}
// Ring under the cursor while the Scene brush is armed (radius; river: half its width; road: a dot).
bool StudioHost::resolveBrushPoint(double x,double y,double w,double h,render::float3& at,std::string* error,std::string* planetBody,double* elevation) {
    if(!preview_||x<0||y<0||w<2||h<2||x>=w||y>=h)return false;
    const auto& brush=session_->sceneBrush();
    const auto& map=session_->workspace().map;
    if(map.data.planet() && (brush.kind=="terrain" || brush.kind=="paint")){
        std::string body;double height=0;
        if(!onScene([&]{return preview_->baseTerrainView()==brush.editsBaseGrid() && preview_->planetBrushPoint(x,y,w,h,map,at,body,height);}))return false;
        if(planetBody)*planetBody=body;
        if(elevation)*elevation=height;
        return true;
    }
    if((brush.editsBaseGrid() || (brush.kind=="terrain" && (brush.op=="stamp" || brush.op=="set"))) && !map.data.worldSpace && !map.data.planet()){
        const auto hit=onScene([&]() -> std::optional<render::float3> {
            if(preview_->baseTerrainView()!=brush.editsBaseGrid())return {};
            return preview_->flatMapPoint(float(x),float(y),float(w),float(h),map,brush.pickHeight);
        });
        if(!hit)return false;
        at=*hit;if(elevation)*elevation=at.y;return true;
    }
    if(session_->sceneBrush().kind!="caverns")
        return onScene([&]{return preview_->groundPoint(float(x),float(y),float(w),float(h),at);});
    render::float3 origin{},direction{};
    if(!onScene([&]{return preview_->caveScreenRay(float(x),float(y),float(w),float(h),origin,direction);}))return false;
    double px=0,py=0,pz=0;
    if(!session_->caveBrushPoint(origin.x,origin.y,origin.z,direction.x,direction.y,direction.z,px,py,pz,error))return false;
    at={float(px),float(py),float(pz)};return true;
}
bool StudioHost::updateBrushCursor(double x, double y, double w, double h) {
    if (!preview_) return false;
    const auto& b = session_->sceneBrush();
    render::float3 at{};
    if (!b.armed || !resolveBrushPoint(x,y,w,h,at)) {
        onScene([&] { preview_->setBrushCursor(false, {}, 0); });
        return b.armed;
    }
    const float r = b.kind == "road" ? 0.6f : b.kind == "river" ? float(b.width * 0.5) : float(b.radius);
    onScene([&] { preview_->setBrushCursor(true, at, r,b.kind=="caverns",b.caveMode=="fill"); });
    return true;
}
void StudioHost::brushAdjust(double factor, bool disarm) {
    if(projectLoading_)return;
    if(disarm&&session_->strokeActive())cancelScenePointer();
    const auto& b = session_->sceneBrush();
    Json params = Json::object();
    if (disarm) params.set("armed", Json::fromBool(false));
    else params.set("radius", Json::number(std::clamp(b.radius * factor, 0.25, 64.0), 2));
    const auto reply = request("studio.sceneBrush", params);
    if (reply.has("result")) sendEventPayload("brush.changed", reply["result"]);
    if (disarm && preview_) onScene([&] { preview_->setBrushCursor(false, {}, 0); });
}
bool StudioHost::brushArmed() const { return !projectLoading_ && preview_ && session_->sceneBrush().armed; }
// Scene overlay: extension gizmos + spline handles (Roads / Water "Edit nodes").
std::string StudioHost::worldProcessSceneBody(){
    if(projectLoading_||!session_||!preview_)return {};
    const auto& ws=session_->workspace();
    if(!ws.map.data.planet())return {};
    return onScene([&]{return preview_->planetSceneBody(ws.project.dir,ws.map.path,ws.map.revision);});
}
std::optional<StudioForestCameraFocus> StudioHost::worldProcessForestCamera(){
    if(projectLoading_||!session_||!preview_||!placement_.visible)return {};
    const auto& ws=session_->workspace();
    if(!ws.map.data.planet())return {};
    return onScene([&]{return preview_->planetForestCamera(ws.project.dir,ws.map.path,ws.map.revision,placement_.pixelsW,placement_.pixelsH);});
}
Json StudioHost::sampleWorldProcessLive(){
    if(!game_||!wpLiveOptions_.live||(game_->planetMatch()&&!worldProcessPlanetMapCurrent())){wpForestRenderSnapshot_=Json{};return {};}
    if(!wpLiveOptions_.forest){wpForestRenderSnapshot_=Json{};return game_->ecologyState(wpLiveOptions_);}
    const auto camera=worldProcessForestCamera();
    const auto body=camera?camera->body:worldProcessSceneBody();
    return game_->ecologyState(wpLiveOptions_,body,camera,&wpForestRenderSnapshot_);
}
Json StudioHost::planetSceneBodyRequest(const Json& params){
        if(projectLoading_||!session_||!preview_)throw std::runtime_error("Scene unavailable");
        const auto& ws=session_->workspace();
        if(!ws.map.data.planet())throw std::runtime_error("Planetary map required");
        if(params.has("body")){
            if(!params["body"].isString()||params.getStr("mapPath")!=ws.map.path||params.getStr("expectedRevision")!=std::to_string(ws.map.revision))
                throw std::runtime_error("Reload the current planetary map");
            if(session_->strokeActive()||brushArmed()||wpDrag_.active||mouse_.active||onScene([&]{return preview_->transformDragActive();}))throw std::runtime_error("Finish the active Scene gesture first");
            const auto body=params.getStr("body");const int bi=ws.map.data.findBody(body);
            if(!body.empty()&&(bi<0||!ws.map.data.bodies[size_t(bi)].surface()))throw std::runtime_error("Unknown surface body");
            const bool armed=forestPlantArm_.isObject();forestPlantArm_=Json{};
            onScene([&]{preview_->setPlanetSceneBody(ws.project.dir,ws.map.path,body);});
            if(armed){Json payload=Json::object();payload.set("cancelled",Json::fromBool(true));sendEventPayload("planetForest.planted",payload);}
            wpLiveSnapshot_=Json{};wpLiveRefresh_=0;rebuildOverlay();
            Json event=Json::object();event.set("override",Json::string(body));event.set("mapPath",Json::string(ws.map.path));event.set("revision",Json::string(std::to_string(ws.map.revision)));
            sendEventPayload("planetScene.bodyChanged",event);
        }
        Json out=Json::object();out.set("override",Json::string(onScene([&]{return preview_->planetSceneBodyOverride(ws.project.dir,ws.map.path);})));out.set("activeBody",Json::string(worldProcessSceneBody()));
        return out;
}
Json StudioHost::planetForestLiveRequest(){
        if(game_&&worldProcessPlanetMapCurrent()){
            const auto body=worldProcessSceneBody();
            if(wpLiveOptions_.live&&wpLiveOptions_.forest&&game_->planetSnapshotCurrent(wpLiveSnapshot_)&&
               wpLiveSnapshot_["forest"].getBool("active")&&wpLiveSnapshot_["forest"].getStr("focusBody")==body)
                return wpLiveSnapshot_["forest"];
            const auto camera=worldProcessForestCamera();
            return game_->planetForestState(camera?camera->body:body,camera);
        }
        Json out=Json::object();out.set("active",Json::fromBool(false));return out;
}
Json StudioHost::sceneViewAgentRequest(const std::string& name,const Json& params){
    if(projectLoading_||!session_||session_->workspace().project.dir.empty())
        throw std::runtime_error("Open a project before using Scene tools");
    const auto& ws=session_->workspace();
    if(name=="view_gizmos"){
        const auto next=natureLayers_.patched(params,true);
        Json result=Json::object();
        if(params.has("select")){
            const auto& id=params["select"];
            const int index=id.isString() && !id.str().empty()?ws.map.findEntity(id.str()):-1;
            if(index<0)throw std::runtime_error("No map entity with that id");
            Json selection=Json::object();
            selection.set("id",Json::string(studioDocumentId(ws.map,editor::DocumentEntityRef::mapEntity(size_t(index)))));
            const auto reply=request("studio.select",std::move(selection));
            if(reply.has("error"))throw std::runtime_error(reply.getStr("error","Selection failed"));
            result.set("selected",Json::number(int64_t(index)));
            sendEvent("selection.changed","");
        }
        if(next!=natureLayers_){
            natureLayers_=next;nextNatureSample_=0;
            if(preview_)onScene([&]{preview_->setNatureLayers(next);});
            sendEventPayload("viewport.natureLayers",next.json(false));
        }
        result.set("ok",Json::fromBool(true));
        result.set("layers",next.json(true));
        result.set("summary",Json::string("Scene overlays updated"));
        return result;
    }
    if(!preview_)throw std::runtime_error("Native Scene unavailable");
    if(name=="view_pick" || name=="view_focus" || name=="view_ground"){
        const auto width=placement_.pixelsW,height=placement_.pixelsH;
        if(!placement_.visible || !platform_.surfaceDrawable(StudioSurface::Scene) || width<2 || height<2)
            throw std::runtime_error("Show the Scene panel to inspect its viewport");
        const auto document=session_->sceneDocument();
        return onScene([&]{
            if(!renderedSceneDocument_ || *renderedSceneDocument_!=document || !preview_->hasSceneCamera())
                throw std::runtime_error("Wait for the current map to render in Scene");
            if(name=="view_ground")return preview_->groundHeights(params["points"],ws.map);
            if(name=="view_pick"){
                const double u=params["u"].toDouble(),v=params["v"].toDouble();
                if(!params["u"].isNumber() || !params["v"].isNumber() || !finite({u,v}) ||
                   u<0 || u>1 || v<0 || v>1)throw std::runtime_error("u and v must be numbers from 0 to 1");
                const auto objectId=preview_->pick(float(u*width),float(v*height),float(width),float(height),ws.map,ws.map.data.worldSpace);
                return studioMapPickResult(objectId,ws.map);
            }
            if(!params.has("x") || !params.has("z"))throw std::runtime_error("Camera target requires x and z");
            const float x=editor::cameraNumber(params,"x",0),y=editor::cameraNumber(params,"y",0);
            const float z=editor::cameraNumber(params,"z",0),distance=editor::cameraNumber(params,"distance",-1);
            return preview_->focusCoordinates(x,y,z,distance,ws.map);
        });
    }
    if(!ws.map.data.planet()||!params["expectedProject"].isString()||params.getStr("expectedProject")!=ws.project.dir||
       !params["mapPath"].isString()||params.getStr("mapPath")!=ws.map.path||
       !params["expectedRevision"].isString()||params.getStr("expectedRevision")!=std::to_string(ws.map.revision))
        throw std::runtime_error("Planetary project/map changed; read current identity before retry");
    if(name=="studio_planet_forest_live"){
        if(!worldProcessPlanetMapCurrent())throw std::runtime_error("Start local Play on the current saved map");
        const auto out=planetForestLiveRequest();
        if(!out.getBool("active"))throw std::runtime_error("Completed local forest snapshot unavailable");
        return out;
    }
    if(name=="studio_planet_scene_body_set"){
        if(!params["body"].isString())throw std::runtime_error("Body string required");
        return planetSceneBodyRequest(params);
    }
    if(name!="studio_planet_scene_get"&&name!="studio_planet_scene_camera_set")throw std::runtime_error("Unknown planetary view operation");
    if(name=="studio_planet_scene_camera_set"){
        if(session_->strokeActive()||brushArmed()||wpDrag_.active||mouse_.active||forestPlantArm_.isObject())
            throw std::runtime_error("Finish the active Scene gesture first");
        const auto body=worldProcessSceneBody();
        if(body.empty()||params.getStr("body")!=body)throw std::runtime_error("Wait for the requested rendered body");
        if(!params["target"].isArray()||params["target"].size()!=3||params["ortho"].type()!=Json::Type::Bool)
            throw std::runtime_error("Camera target and orthographic flag required");
        const auto bounded=[](const Json& j,double lo,double hi){
            if(!j.isNumber())throw std::runtime_error("Numeric camera field required");
            const double v=j.toDouble();
            if(!std::isfinite(v)||v<lo||v>hi)throw std::runtime_error("Camera field out of range");
            return float(v);
        };
        StudioScene::CameraState camera;
        camera.target={bounded(params["target"][0],-8192,8192),bounded(params["target"][1],-8192,8192),bounded(params["target"][2],-8192,8192)};
        camera.distance=bounded(params["distance"],2,8192);
        camera.yaw=std::remainder(bounded(params["yaw"],-1000,1000),6.28318530718f);
        camera.pitch=bounded(params["pitch"],-1.5707963,1.5707963);camera.ortho=params.getBool("ortho");
        onScene([&]{
            if(preview_->planetSceneBody(ws.project.dir,ws.map.path,ws.map.revision)!=body||preview_->transformDragActive())
                throw std::runtime_error("Scene changed or transform gesture active");
            preview_->setPlanetOrbitCamera(camera);
        });
        wpLiveRefresh_=0;
        cameraSent_=false;publishCamera(camera);
    }
    Json out=planetSceneBodyRequest(Json::object());
    out.set("project",Json::string(ws.project.dir));out.set("mapPath",Json::string(ws.map.path));
    out.set("revision",Json::string(std::to_string(ws.map.revision)));
    if(!out.getStr("activeBody").empty()){
        const auto camera=onScene([&]{return preview_->cameraState();});
        Json view=Json::object(),target=Json::array();
        for(float value:{camera.target.x,camera.target.y,camera.target.z})target.push(Json::number(double(value),4));
        view.set("target",std::move(target));view.set("distance",Json::number(double(camera.distance),4));
        view.set("yaw",Json::number(double(camera.yaw),6));view.set("pitch",Json::number(double(camera.pitch),6));
        view.set("ortho",Json::fromBool(camera.ortho));out.set("camera",std::move(view));
    }
    return out;
}
bool StudioHost::worldProcessPlanetMapCurrent() const {
    if(projectLoading_||!session_||!game_||!game_->launchedMapCurrent()||wpLivePlanetMapPath_.empty())return false;
    const auto& ws=session_->workspace();
    return ws.project.dir==wpLivePlanetProject_&&ws.map.path==wpLivePlanetMapPath_&&
        ws.map.revision==wpLivePlanetRevision_&&!ws.map.dirty;
}
void StudioHost::rebuildOverlay() {
    if (!preview_) return;
    auto shapes = extShapes_;
    // World-process authoring overlays use the existing native Scene
    // OverlayShape renderer. This is a read-only projection of MapDoc,
    // never a second ECS simulation or a new viewport.
    if(session_ && !session_->workspace().project.dir.empty()) {
        auto worldShapes=worldprocess_gizmos::collect(session_->workspace().map,{},wpLiveOptions_.layer);
        shapes.reserve(shapes.size()+worldShapes.size());
        for(auto& shape:worldShapes)shapes.push_back(std::move(shape));
        if(wpLiveOptions_.live&&wpLiveSnapshot_.getBool("active")){
            for(const auto& r:wpLiveSnapshot_["regions"].items()){
                if(shapes.size()+5>=1390)break;
                const float x0=float(r.getInt("minXcm",0))/100.f,z0=float(r.getInt("minZcm",0))/100.f;
                const float x1=float(r.getInt("maxXcm",0))/100.f,z1=float(r.getInt("maxZcm",0))/100.f;
                const auto u=[&](const char* key){return std::clamp(float(r.getInt(key,0))/1e9f,0.f,1.f);};
                float red=u("pollution"),green=u("fertility"),blue=.35f;
                if(wpLiveOptions_.layer=="fertility")red=.15f;
                if(wpLiveOptions_.layer=="pollution")green=.15f;
                if(wpLiveOptions_.layer=="succession"){red=.15f;green=u("succession");blue=.85f;}
                if(wpLiveOptions_.layer=="durability"){green=u("durability");red=1-green;}
                if(wpLiveOptions_.layer=="off")continue;
                const auto rr=uint8_t(red*255),gg=uint8_t(green*255),bb=uint8_t(blue*255);
                render::float3 center{(x0+x1)*.5f,.9f,(z0+z1)*.5f};
                worldprocess_gizmos::rectangle(shapes,center,x1-x0,z1-z0,rr,gg,bb);
                shapes.push_back(worldprocess_gizmos::makeLabel(
                    {center.x,1.3f,center.z},"LIVE F:"+std::to_string(int(u("fertility")*100))+
                    "% P:"+std::to_string(int(u("pollution")*100))+"%",rr,gg,bb));
            }
        }
        if(wpLiveOptions_.live&&wpLiveSnapshot_.getBool("active")){
            for(const auto& p:wpLiveSnapshot_["plants"].items()){
                if(shapes.size()>=1250)break;
                const bool fallen=p.getBool("fallen"),dead=p.getBool("dead");
                const bool juvenile=p.has("mature")&&!p.getBool("mature");
                shapes.push_back(worldprocess_gizmos::makePoint(
                    float(p.getInt("x",0))/100.f,1.f,float(p.getInt("z",0))/100.f,
                    dead?160:fallen?240:100,dead?95:fallen?150:230,juvenile?240:80,juvenile?3.f:5.f));
            }
            for(const auto& c:wpLiveSnapshot_["weather"].items()){
                if(shapes.size()+4>=1300)break;
                const float size=float(c.getInt("size",0))/100.f;
                if(size<=0)continue;
                const float wet=std::clamp(float(c["wetness"].toDouble(0)),0.f,1.f);
                if(wet<.05f)continue;
                worldprocess_gizmos::rectangle(shapes,
                    {float(c.getInt("x",0))/100.f+size*.5f,1.1f,
                     float(c.getInt("z",0))/100.f+size*.5f},
                    size,size,60,uint8_t(80+wet*120),240);
            }
        }
        const auto selected=session_->selectedObjectId();
        const auto pivotSelection=session_->selectedObjectIds();
        std::string currentPreviewSelection;
        for(const auto& id:pivotSelection){
            currentPreviewSelection+=id;
            currentPreviewSelection.push_back('|');
        }
        if(wpNumericPreview_.isObject()&&pivotSelection.size()>1&&
           currentPreviewSelection==wpPreviewSelection_){
            render::float3 center{};
            if(worldprocess_edit::groupCentroid(session_->workspace().map,
                                                pivotSelection,center)){
                std::int64_t pivotX=std::llround(double(center.x)*100.);
                std::int64_t pivotZ=std::llround(double(center.z)*100.);
                if(wpNumericPreview_.getStr("pivot")=="custom"){
                    pivotX=wpNumericPreview_["pivotXcm"].integer();
                    pivotZ=wpNumericPreview_["pivotZcm"].integer();
                }
                std::vector<worldprocess_edit::AreaPreview> numeric;
                if(worldprocess_edit::previewGroupScale2D(
                       session_->workspace().map,pivotSelection,
                       wpNumericPreview_["scaleNumerator"].integer(),100,
                       wpNumericPreview_["scaleNumeratorZ"].integer(),100,
                       pivotX,pivotZ,numeric,
                       wpNumericPreview_.getStr("pivot")=="individual") &&
                   shapes.size()+numeric.size()*4+2<1390){
                    for(const auto& region:numeric)
                        worldprocess_gizmos::rectangle(shapes,
                            {float(region.centerX),.62f,float(region.centerZ)},
                            float(region.halfWidth*2.),
                            float(region.halfDepth*2.),90,210,255);
                    shapes.push_back(worldprocess_gizmos::makePoint(
                        float(pivotX)/100.f,.8f,float(pivotZ)/100.f,
                        90,210,255,11.f));
                }
            }
        }

        if(pivotSelection!=wpPivotSelection_){
            wpPivotSelection_=pivotSelection;
            wpCustomPivot_=false;
            // Never retain an old numeric overlay across a new selection.
            wpNumericPreview_=Json();
            wpPreviewOwner_.clear();
            wpPreviewSelection_.clear();
        }
        render::float3 centroid{};
        if(worldprocess_edit::groupCentroid(session_->workspace().map,
                                            pivotSelection,centroid)){
            const auto pivot=wpCustomPivot_?wpGroupPivot_:centroid;
            if(shapes.size()+3<1390){
                shapes.push_back(worldprocess_gizmos::makePoint(
                    pivot.x,pivot.y,pivot.z,100,195,255,12.f));
                shapes.push_back(worldprocess_gizmos::makeLabel(
                    {pivot.x,pivot.y+.6f,pivot.z},
                    "Group pivot X "+std::to_string(std::llround(double(pivot.x)*100.))+
                    " Z "+std::to_string(std::llround(double(pivot.z)*100.))+" cm",
                    100,195,255));
            }
        }
        if(selected.rfind("entity:@",0)==0){
            auto handles=worldprocess_edit::handles(
                session_->workspace().map,selected);
            for(const auto& handle:handles){
                if(shapes.size()>=1400)break;
                auto marker=worldprocess_gizmos::makePoint(
                    handle.position.x,handle.position.y,handle.position.z,
                    (wpDrag_.active&&wpDrag_.owner==handle.owner&&
                     wpDrag_.component==handle.component&&wpDrag_.key==handle.key)?100:245,
                    (wpDrag_.active&&wpDrag_.owner==handle.owner&&
                     wpDrag_.component==handle.component&&wpDrag_.key==handle.key)?255:245,
                    (wpDrag_.active&&wpDrag_.owner==handle.owner&&
                     wpDrag_.component==handle.component&&wpDrag_.key==handle.key)?160:245,
                    8.f);
                shapes.push_back(std::move(marker));
            }
            if(wpDrag_.active && wpDrag_.valid && shapes.size()<1398){
                const auto index=session_->workspace().map.findEntity(wpDrag_.owner);
                if(index>=0){
                    const auto origin=worldprocess_edit::point(
                        session_->workspace().map.data.entities[std::size_t(index)]);
                    if(wpDrag_.neighborSnap && shapes.size()+2<1398){
                        shapes.push_back(worldprocess_gizmos::makeLine(
                            wpDrag_.snapGuideA,wpDrag_.snapGuideB,255,205,90,4.f));
                        shapes.push_back(worldprocess_gizmos::makeLabel(
                            wpDrag_.snapGuideA,
                            "Snap: "+wpDrag_.snapTarget,255,205,90));
                    }
                    // Read-only candidate gameplay rectangle during drag.
                    const auto& owner=session_->workspace().map.data.entities[std::size_t(index)];
                    worldprocess_edit::AreaPreview areaPreview;
                    if(wpDrag_.component=="EvolveArea" &&
                       worldprocess_edit::previewArea(owner,
                           static_cast<worldprocess_edit::Handle::Mode>(wpDrag_.mode),
                           double(wpDrag_.value),wpDrag_.symmetric,areaPreview) &&
                       shapes.size()+4<1398){
                        worldprocess_gizmos::rectangle(shapes,
                            {float(areaPreview.centerX),.38f,float(areaPreview.centerZ)},
                            float(areaPreview.halfWidth*2.),
                            float(areaPreview.halfDepth*2.),100,255,160);
                    }
                    if(wpDrag_.component=="EvolveArea" &&
                       wpDrag_.key=="cornerXZ"){
                        const auto selected=session_->selectedObjectIds();
                        const auto& authored=owner.extra["components"]["EvolveArea"];
                        const auto oldX=authored.getInt("halfWidthCm",0);
                        const auto oldZ=authored.getInt("halfDepthCm",0);
                        const auto newX=std::llround(std::abs(
                            double(wpDrag_.value)-authored.getInt("offsetXcm",0)));
                        const auto newZ=std::llround(std::abs(
                            double(wpDrag_.valueZ)-authored.getInt("offsetZcm",0)));
                        render::float3 centroid{};
                        if(selected.size()>1 && oldX>=50 && oldZ>=50 &&
                           newX>=50 && newZ>=50 &&
                           worldprocess_edit::groupCentroid(
                               session_->workspace().map,selected,centroid)){
                            const auto pivot=wpCustomPivot_&&!wpDrag_.symmetric?
                                wpGroupPivot_:centroid;
                            std::vector<worldprocess_edit::AreaPreview> group;
                            if(worldprocess_edit::previewGroupScale2D(
                                session_->workspace().map,selected,
                                newX,oldX,newZ,oldZ,
                                std::llround(double(pivot.x)*100.),
                                std::llround(double(pivot.z)*100.),group,
                                wpDrag_.symmetric) &&
                               shapes.size()+group.size()*4+2<1390){
                                for(const auto& region:group)
                                    worldprocess_gizmos::rectangle(shapes,
                                        {float(region.centerX),.5f,float(region.centerZ)},
                                        float(region.halfWidth*2.),
                                        float(region.halfDepth*2.),255,195,90);
                                shapes.push_back(worldprocess_gizmos::makePoint(
                                    pivot.x,pivot.y,pivot.z,255,195,90,11.f));
                                shapes.push_back(worldprocess_gizmos::makeLabel(
                                    {pivot.x,pivot.y+.6f,pivot.z},
                                    "Scale X "+std::to_string(newX*100/oldX)+
                                    "% Z "+std::to_string(newZ*100/oldZ)+"%",
                                    255,195,90));
                            }
                        }
                    }
                    // One group preview: individual, shared centroid or
                    // explicit custom pivot. Never draw conflicting overlays.
                    if(wpDrag_.component=="EvolveArea" &&
                       (wpDrag_.key=="halfWidthCm"||wpDrag_.key=="halfDepthCm")){
                        const auto selected=session_->selectedObjectIds();
                        if(selected.size()>1){
                            std::vector<worldprocess_edit::AreaPreview> group;
                            render::float3 pivot{};
                            bool valid=false;
                            const auto mode=static_cast<worldprocess_edit::Handle::Mode>(wpDrag_.mode);
                            if(wpDrag_.symmetric||!wpCustomPivot_){
                                valid=worldprocess_edit::previewGroupResize(
                                    session_->workspace().map,selected,wpDrag_.owner,
                                    mode,double(wpDrag_.value),wpDrag_.symmetric,
                                    group,pivot);
                            }else{
                                worldprocess_edit::AreaPreview active;
                                const auto& authored=owner.extra["components"]["EvolveArea"];
                                if(worldprocess_edit::previewArea(
                                       owner,mode,double(wpDrag_.value),false,active)){
                                    const bool x=wpDrag_.key=="halfWidthCm";
                                    const auto oldHalf=authored.getInt(wpDrag_.key.c_str(),0);
                                    const auto newHalf=std::llround(
                                        (x?active.halfWidth:active.halfDepth)*100.);
                                    if(oldHalf>0){
                                        pivot=wpGroupPivot_;
                                        valid=worldprocess_edit::previewGroupScale2D(
                                            session_->workspace().map,selected,
                                            x?newHalf:1,x?oldHalf:1,
                                            x?1:newHalf,x?1:oldHalf,
                                            std::llround(double(pivot.x)*100.),
                                            std::llround(double(pivot.z)*100.),group);
                                    }
                                }
                            }
                            if(valid && shapes.size()+group.size()*4+2<1390){
                                for(const auto& region:group)
                                    worldprocess_gizmos::rectangle(shapes,
                                        {float(region.centerX),.47f,float(region.centerZ)},
                                        float(region.halfWidth*2.),
                                        float(region.halfDepth*2.),255,195,90);
                                shapes.push_back(worldprocess_gizmos::makePoint(
                                    pivot.x,pivot.y,pivot.z,255,195,90,11.f));
                                shapes.push_back(worldprocess_gizmos::makeLabel(
                                    {pivot.x,pivot.y+.6f,pivot.z},
                                    wpDrag_.symmetric?"Individual centers":
                                    (wpCustomPivot_?"Custom group pivot":"Group centroid"),
                                    255,195,90));
                            }
                        }
                    }
                    shapes.push_back(worldprocess_gizmos::makeLine(
                        origin,wpDrag_.previewPoint,245,245,245,3.f));
                    shapes.push_back(worldprocess_gizmos::makePoint(
                        wpDrag_.previewPoint.x,wpDrag_.previewPoint.y,
                        wpDrag_.previewPoint.z,100,255,160,10.f));
                    if(wpDrag_.component=="EvolveArea" &&
                       worldprocess_edit::previewArea(owner,
                           static_cast<worldprocess_edit::Handle::Mode>(wpDrag_.mode),
                           double(wpDrag_.value),wpDrag_.symmetric,areaPreview) &&
                       shapes.size()<1395){
                        shapes.push_back(worldprocess_gizmos::makeLabel(
                            {float(areaPreview.centerX),.95f,float(areaPreview.centerZ)},
                            "W "+std::to_string(int(std::lround(areaPreview.halfWidth*2.*100.)))+
                            "cm / D "+std::to_string(int(std::lround(areaPreview.halfDepth*2.*100.)))+
                            "cm",100,255,160));
                    }
                    if(shapes.size()<1399)
                        shapes.push_back(worldprocess_gizmos::makeLabel(
                            {wpDrag_.previewPoint.x,
                             wpDrag_.previewPoint.y+0.8f,
                             wpDrag_.previewPoint.z},
                            wpDrag_.label+(wpDrag_.component=="EvolveArea" &&
                               (wpDrag_.key=="halfWidthCm"||wpDrag_.key=="halfDepthCm")?
                               (wpDrag_.symmetric?" [symmetric]":" [opposite fixed]"):"")+
                             (wpDrag_.snap?" [1m snap]":""),
                             245,245,245));
                }
            }
        }
    }
    if(buildingGraphOverlayScene_){
        const auto snapshot=session_->buildingGraphSnapshot(buildingGraphOverlayScene_);
        size_t boxes=0;
        auto drawBounds=[&](const Json& row,uint8_t r,uint8_t g,uint8_t bl){
            if(boxes>=128)return;
            const auto& lo=row["min"];const auto& hi=row["max"];
            if(!lo.isArray()||!hi.isArray()||lo.size()!=3||hi.size()!=3)return;
            float a[3]{},b[3]{};
            for(size_t i=0;i<3;++i){
                const double x=lo[i].toDouble(),y=hi[i].toDouble();
                if(!lo[i].isNumber()||!hi[i].isNumber()||!std::isfinite(x)||!std::isfinite(y)||x>y||std::abs(x)>1e7||std::abs(y)>1e7)return;
                a[i]=float(x);b[i]=float(y);
            }
            ++boxes;
            auto corner=[&](unsigned c){return render::float3{c&1?b[0]:a[0],c&2?b[1]:a[1],c&4?b[2]:a[2]};};
            for(unsigned c=0;c<8;++c)for(unsigned bit:{1u,2u,4u})if(!(c&bit)){
                if((a[1]==b[1])&&(bit==2u||(c&2u)))continue;
                StudioScene::OverlayShape sh;sh.kind=1;sh.thickness=2.f;
                sh.r=r;sh.g=g;sh.bl=bl;sh.a=corner(c);sh.b=corner(c|bit);
                shapes.push_back(sh);
            }
        };
        if(buildingGraphOverlayLayers_&1u)drawBounds(snapshot["lastChange"],255,120,40);
        const auto& owners=snapshot["ownerTelemetry"];
        if(owners.isObject())for(const auto& [name,report]:owners.members()){
            (void)name;
            const auto& rows=report["overlayBounds"];
            if(!rows.isArray())continue;
            size_t inspected=0;
            for(const auto& row:rows.items()){
                if(++inspected>128||boxes>=128)break;
                const auto kind=row.getStr("kind",report.getStr("overlayKind"));
                if(kind=="nav-tiles"&&(buildingGraphOverlayLayers_&2u))drawBounds(row,70,200,255);
                if(kind=="grid-cells"&&(buildingGraphOverlayLayers_&4u))drawBounds(row,80,230,130);
                if(kind=="hpa-clusters"&&(buildingGraphOverlayLayers_&8u))drawBounds(row,185,120,255);
                if(kind=="owner-bounds"&&(buildingGraphOverlayLayers_&16u))drawBounds(row,255,210,70);
            }
        }
    }
    for (const auto& seg : splineCache_["segments"].items()) {
        StudioScene::OverlayShape sh; sh.kind = 1; sh.thickness = 2; sh.r = 255; sh.g = 200; sh.bl = 80;
        sh.a = {float(seg[0].toDouble()), 0.15f, float(seg[1].toDouble())};
        sh.b = {float(seg[2].toDouble()), 0.15f, float(seg[3].toDouble())};
        shapes.push_back(sh);
    }
    for (const auto& hd : splineCache_["handles"].items()) {
        const bool active = hd.getStr("id") == splineDrag_;
        StudioScene::OverlayShape sh; sh.kind = 3; sh.radius = active ? 6 : 4;
        sh.r = 255; sh.g = active ? 255 : 220; sh.bl = active ? 255 : 120;
        sh.a = {float(hd["x"].toDouble()), 0.2f, float(hd["z"].toDouble())};
        shapes.push_back(sh);
    }
    onScene([&] {
        preview_->setOverlayShapes(std::move(shapes));
        Json sceneSnapshot=wpLiveOptions_.live&&wpLiveOptions_.anyPlanetLayer()&&worldProcessPlanetMapCurrent()&&
            wpLiveSnapshot_.getBool("active")&&wpLiveSnapshot_.getStr("topology")=="planet"
            ?wpLiveSnapshot_:Json{};
        if(sceneSnapshot.getBool("active")&&wpLiveOptions_.forest&&wpForestRenderSnapshot_.getBool("active")&&
           wpForestRenderSnapshot_.getInt("tick",-2)+1==sceneSnapshot.getInt("tick",-1)){
            sceneSnapshot.set("forest",wpForestRenderSnapshot_);
            const auto& terrain=wpForestRenderSnapshot_["nativeTerrain"];
            if(terrain.getBool("active")&&terrain.getInt("tick",-1)==wpForestRenderSnapshot_.getInt("tick",-2))
                sceneSnapshot.set("forestTerrain",terrain);
        }
        preview_->setPlanetLiveSnapshot(std::move(sceneSnapshot),wpLivePlanetProject_,wpLivePlanetMapPath_,wpLivePlanetRevision_,wpLiveOptions_.layer,wpLiveOptions_.aetherLayer);
    });
}
// World Processes: drag authored stable-ID references or area handles.
// Hit-testing and hover preview read ONLY the MapDoc. Commit is a single
// validated StudioSession operation at mouse-up; never edit ECS/physics here.
bool StudioHost::worldProcessDrag(int phase,double x,double y,
                                  double w,double h,bool symmetric,bool snap){
    if(projectLoading_||!preview_||!session_||
       session_->workspace().project.dir.empty())return false;
    const auto& map=session_->workspace().map;
    if(map.data.planet()){
        if(phase==0){
            wpDrag_={};
            if(session_->selectedObjectIds().size()>1)return false;
            const auto id=session_->selectedObjectId();
            if(id.empty()&&session_->selectedObjectIds().empty()){
                if(!onScene([&]{return preview_->beginPlanetGravityDrag(map,float(x),float(y),float(w),float(h));}))return false;
                wpDrag_.active=true;wpDrag_.component="PlanetGravity";return true;
            }
            if(session_->lockedIds().contains(id)||session_->hiddenIds().contains(id))return false;
            if(!onScene([&]{return preview_->beginPlanetRegionDrag(map,id,float(x),float(y),float(w),float(h));}))return false;
            wpDrag_.active=true;wpDrag_.component="PlanetEvolveArea";return true;
        }
        if(wpDrag_.active&&wpDrag_.component=="PlanetGravity"){
            auto params=onScene([&]{return preview_->updatePlanetGravityDrag(map,float(x),float(y),float(w),float(h),snap,phase==2);});
            if(phase==2){
                wpDrag_={};
                if(params){
                    const auto reply=request("studio.op",std::move(*params));
                    if(reply.has("error"))platform_.log("AIVERSE planet gravity: "+reply.getStr("error"));
                    else sendEvent("document.changed","");
                }
            }
            return true;
        }
        if(!wpDrag_.active||wpDrag_.component!="PlanetEvolveArea")return false;
        auto params=onScene([&]{return preview_->updatePlanetRegionDrag(map,
            float(x),float(y),float(w),float(h),symmetric,snap,phase==2);});
        if(phase==2){
            wpDrag_={};
            if(params){
                const auto reply=request("studio.worldProcessAreaSet",std::move(*params));
                if(reply.has("error"))platform_.log("AIVERSE planet region: "+reply.getStr("error"));
                else sendEvent("document.changed","");
            }
        }
        return true;
    }
    if(phase==0){
        wpDrag_={};
        const auto& selected=session_->selectedObjectId();
        if(selected.rfind("entity:@",0)!=0)return false;
        if(session_->lockedIds().contains(selected)||
           session_->hiddenIds().contains(selected))return false;
        auto handles=worldprocess_edit::handles(map,selected);
        const auto selection=session_->selectedObjectIds();
        if(selection!=wpPivotSelection_){
            wpPivotSelection_=selection;
            wpCustomPivot_=false;
        }
        render::float3 centroid{};
        if(worldprocess_edit::groupCentroid(map,selection,centroid)){
            const auto pivot=wpCustomPivot_?wpGroupPivot_:centroid;
            handles.push_back({worldprocess_edit::Handle::Mode::GroupPivotX,
                               selected.substr(8),"EvolveGroupPivot","pivotXcm",
                               {},pivot,0});
            handles.push_back({worldprocess_edit::Handle::Mode::GroupPivotZ,
                               selected.substr(8),"EvolveGroupPivot","pivotZcm",
                               {},{pivot.x,pivot.y+.25f,pivot.z},0});
        }
        if(selection.size()>1){
            const int ownerIndex=map.findEntity(selected.substr(8));
            if(ownerIndex>=0){
                const auto& entity=map.data.entities[std::size_t(ownerIndex)];
                const auto& area=entity.extra["components"]["EvolveArea"];
                if(area.isObject()&&
                   worldprocess_edit::groupCentroid(map,selection,centroid)){
                    const float cx=entity.x+float(area.getInt("offsetXcm",0))/100.f;
                    const float cz=entity.z+float(area.getInt("offsetZcm",0))/100.f;
                    handles.push_back({worldprocess_edit::Handle::Mode::GroupCornerXZ,
                        entity.id,"EvolveArea","cornerXZ",{},
                        {cx+float(area.getInt("halfWidthCm",0))/100.f,.35f,
                         cz+float(area.getInt("halfDepthCm",0))/100.f},0});
                }
            }
        }
        if(handles.empty())return false;
        const auto candidates=onScene([&]{
            return worldprocess_edit::hitCandidates(
                handles,*preview_,x,y,w,h);
        });
        if(candidates.empty())return false;
        // Repeated presses at one screen location cycle deterministic
        // overlapping endpoints, even when multiple links point to
        // precisely the same world object.
        if(wpHitOwner_==selected&&std::hypot(x-wpHitX_,y-wpHitY_)<=9.)
            ++wpHitOrdinal_;
        else wpHitOrdinal_=0;
        wpHitOwner_=selected;
        wpHitX_=x;wpHitY_=y;
        const int index=candidates[wpHitOrdinal_%candidates.size()];
        const auto& hit=handles[std::size_t(index)];
        wpDrag_.active=true;
        wpDrag_.mode=static_cast<std::uint8_t>(hit.mode);
        wpDrag_.owner=hit.owner;
        wpDrag_.component=hit.component;
        wpDrag_.key=hit.key;
        wpDrag_.targetType=hit.targetType;
        wpDrag_.label=hit.component+"."+hit.key+
            (candidates.size()>1?
                 " ("+std::to_string(wpHitOrdinal_%candidates.size()+1)+
                 "/"+std::to_string(candidates.size())+")":"");
        wpDrag_.baseline=hit.baseline;
        wpDrag_.previewPoint=hit.position;
        wpDrag_.valid=false;
        rebuildOverlay();
        return true;
    }
    if(!wpDrag_.active)return false;
    wpDrag_.symmetric=symmetric;
    wpDrag_.snap=snap;
    if(phase==1||phase==2){
        if(wpDrag_.mode==static_cast<std::uint8_t>(
                worldprocess_edit::Handle::Mode::Reference)){
            // A dropped endpoint must be an actual stable authored map
            // entity with the required compatible component.
            worldprocess_edit::Handle handle;
            handle.targetType=wpDrag_.targetType;
            const auto* candidate=onScene([&]{
                return worldprocess_edit::nearestTarget(
                    map,handle,*preview_,x,y,w,h);
            });
            wpDrag_.previewTarget=candidate?candidate->id:std::string{};
            wpDrag_.valid=candidate!=nullptr;
            if(candidate)wpDrag_.previewPoint=
                worldprocess_edit::point(*candidate);
        }else{
            const int ownerIndex=map.findEntity(wpDrag_.owner);
            render::float3 ground{};
            const bool groundOK=ownerIndex>=0&&onScene([&]{
                return preview_->groundPoint(
                    float(x),float(y),float(w),float(h),ground);
            });
            if(!groundOK)wpDrag_.valid=false;
            else{
                worldprocess_edit::Handle handle;
                handle.mode=static_cast<worldprocess_edit::Handle::Mode>(
                    wpDrag_.mode);
                handle.baseline=wpDrag_.baseline;
                float value=0;
                if(wpDrag_.component=="EvolveGroupPivot"){
                    wpDrag_.valid=std::isfinite(ground.x)&&std::isfinite(ground.z);
                    value=wpDrag_.key=="pivotXcm"?
                        float(std::llround(double(ground.x)*100.)):
                        float(std::llround(double(ground.z)*100.));
                }else wpDrag_.valid=worldprocess_edit::extent(
                    map.data.entities[std::size_t(ownerIndex)],handle,
                    ground,value);
                if(wpDrag_.valid){
                    wpDrag_.neighborSnap=false;
                    wpDrag_.snapTarget.clear();
                    if(wpDrag_.component=="EvolveArea"&&wpDrag_.snap){
                        // Snap only to overlapping neighboring edge segments.
                        const auto snap=worldprocess_edit::snapNeighborEdge(
                            map,map.data.entities[std::size_t(ownerIndex)],
                            handle.mode,value,100.f);
                        if(snap.found){
                            value=snap.valueCm;
                            wpDrag_.neighborSnap=true;
                            wpDrag_.snapTarget=snap.targetId;
                            const auto& owner=map.data.entities[std::size_t(ownerIndex)];
                            const bool x=handle.mode==worldprocess_edit::Handle::Mode::AreaWidth||
                                handle.mode==worldprocess_edit::Handle::Mode::AreaWidthNegative;
                            const float edge=(x?owner.x:owner.z)+value/100.f;
                            wpDrag_.snapGuideA=x?
                                render::float3{edge,.42f,snap.guideStart}:
                                render::float3{snap.guideStart,.42f,edge};
                            wpDrag_.snapGuideB=x?
                                render::float3{edge,.42f,snap.guideEnd}:
                                render::float3{snap.guideEnd,.42f,edge};
                        }else value=std::round(value/100.f)*100.f;
                    }
                    wpDrag_.value=value;
                    if(handle.mode==worldprocess_edit::Handle::Mode::GroupCornerXZ){
                        const auto& entity=map.data.entities[std::size_t(ownerIndex)];
                        wpDrag_.valueZ=float(std::round((double(ground.z)-entity.z)*100.));
                        if(wpDrag_.snap)
                            wpDrag_.valueZ=std::round(wpDrag_.valueZ/100.f)*100.f;
                    }
                    wpDrag_.previewPoint=ground;
                }
            }
        }
    }
    if(phase==1){
        rebuildOverlay();
        return true;
    }
    // Pointer release: the preview is still the current drag result.
    const auto current=wpDrag_;
    wpDrag_={};
    rebuildOverlay();
    if(!current.valid)return true;
    if(current.component=="EvolveGroupPivot"){
        render::float3 centroid{};
        if(!worldprocess_edit::groupCentroid(map,session_->selectedObjectIds(),centroid))
            return true;
        if(!wpCustomPivot_)wpGroupPivot_=centroid;
        const float metres=current.value/100.f;
        if(current.key=="pivotXcm")wpGroupPivot_.x=metres;
        else wpGroupPivot_.z=metres;
        wpCustomPivot_=true;
        Json payload=Json::object();
        payload.set("pivotXcm",Json::number(
            std::int64_t(std::llround(double(wpGroupPivot_.x)*100.))));
        payload.set("pivotZcm",Json::number(
            std::int64_t(std::llround(double(wpGroupPivot_.z)*100.))));
        sendEventPayload("worldProcess.pivotChanged",payload);
        rebuildOverlay();
        return true; // editor-only pivot; never write an ECS or MapDoc component
    }
    Json params=Json::object();
    params.set("entityId",Json::string("entity:@"+current.owner));
    params.set("componentId",Json::string(current.component));
    params.set("key",Json::string(current.key));
    if(current.mode==static_cast<std::uint8_t>(
           worldprocess_edit::Handle::Mode::Reference)){
        if(current.previewTarget.empty())return true;
        params.set("value",Json::string(current.previewTarget));
    }else{
        if(current.mode==static_cast<std::uint8_t>(
               worldprocess_edit::Handle::Mode::Radius))
            params.set("value",Json::number(double(current.value),3));
        else
            params.set("value",Json::number(int64_t(std::lround(current.value))));
    }
    // Explicit edge operation: existing numeric extent RPC remains backward
    // compatible for inspectors and automation clients.
    const auto mode=static_cast<worldprocess_edit::Handle::Mode>(current.mode);
    if(!current.symmetric && (mode==worldprocess_edit::Handle::Mode::AreaWidth||
       mode==worldprocess_edit::Handle::Mode::AreaDepth||
       mode==worldprocess_edit::Handle::Mode::AreaWidthNegative||
       mode==worldprocess_edit::Handle::Mode::AreaDepthNegative)){
        params.set("edgeSide",Json::string(
            (mode==worldprocess_edit::Handle::Mode::AreaWidthNegative||
             mode==worldprocess_edit::Handle::Mode::AreaDepthNegative)?"negative":"positive"));
    }
    if(current.symmetric && current.component=="EvolveArea" &&
       (current.key=="halfWidthCm"||current.key=="halfDepthCm")){
        const int index=map.findEntity(current.owner);
        if(index<0)return true;
        worldprocess_edit::AreaPreview areaPreview;
        if(!worldprocess_edit::previewArea(
               map.data.entities[std::size_t(index)],mode,
               double(current.value),true,areaPreview))return true;
        const double half=current.key=="halfWidthCm"?
            areaPreview.halfWidth:areaPreview.halfDepth;
        params.set("value",Json::number(int64_t(std::lround(half*100.))));
    }
    if(current.component=="EvolveArea" &&
       mode==worldprocess_edit::Handle::Mode::GroupCornerXZ){
        const auto selected=session_->selectedObjectIds();
        if(selected.size()<2)return true;
        const int index=map.findEntity(current.owner);
        if(index<0)return true;
        const auto& owner=map.data.entities[std::size_t(index)];
        const auto& area=owner.extra["components"]["EvolveArea"];
        const auto oldX=area.getInt("halfWidthCm",0);
        const auto oldZ=area.getInt("halfDepthCm",0);
        const auto centerX=area.getInt("offsetXcm",0);
        const auto centerZ=area.getInt("offsetZcm",0);
        if(oldX<50||oldZ<50)return true;
        const std::int64_t newX=std::llround(std::abs(double(current.value)-centerX));
        const std::int64_t newZ=std::llround(std::abs(double(current.valueZ)-centerZ));
        if(newX<50||newZ<50)return true;
        Json ids=Json::array();
        for(const auto& id:selected)ids.push(Json::string(id));
        Json batch=Json::object();
        batch.set("entityIds",std::move(ids));
        batch.set("axis",Json::string("both"));
        const bool custom=wpCustomPivot_&&!current.symmetric;
        batch.set("pivot",Json::string(current.symmetric?"individual":
                                      (custom?"custom":"shared")));
        if(custom){
            batch.set("pivotXcm",Json::number(
                std::int64_t(std::llround(double(wpGroupPivot_.x)*100.))));
            batch.set("pivotZcm",Json::number(
                std::int64_t(std::llround(double(wpGroupPivot_.z)*100.))));
        }
        batch.set("scaleNumerator",Json::number(newX));
        batch.set("scaleDenominator",Json::number(oldX));
        batch.set("scaleNumeratorZ",Json::number(newZ));
        batch.set("scaleDenominatorZ",Json::number(oldZ));
        const auto response=request("studio.worldProcessAreaBatchResize",std::move(batch));
        if(response.has("error")){
            Json error=Json::object();
            error.set("message",Json::string(
                "EVOLVE corner resize: "+response.getStr("error")));
            sendEventPayload("assets.importError",error);
        }else{
            sendEvent("document.changed","");
            sendEvent("selection.changed","");
            rebuildOverlay();
        }
        return true;
    }
    // Group edge scaling is one atomic MapDoc operation. Shift selects
    // individual pivots; default group scaling uses the shared centroid.
    if(current.component=="EvolveArea" &&
       (mode==worldprocess_edit::Handle::Mode::AreaWidth||
        mode==worldprocess_edit::Handle::Mode::AreaWidthNegative||
        mode==worldprocess_edit::Handle::Mode::AreaDepth||
        mode==worldprocess_edit::Handle::Mode::AreaDepthNegative)){
        const auto selected=session_->selectedObjectIds();
        if(selected.size()>1){
            const int index=map.findEntity(current.owner);
            if(index<0)return true;
            const auto& owner=map.data.entities[std::size_t(index)];
            const auto& area=owner.extra["components"]["EvolveArea"];
            worldprocess_edit::AreaPreview candidate;
            if(!worldprocess_edit::previewArea(owner,mode,
                    double(current.value),current.symmetric,candidate))return true;
            const bool x=current.key=="halfWidthCm";
            const auto oldHalf=area.getInt(current.key.c_str(),0);
            const auto newHalf=std::int64_t(std::llround(
                (x?candidate.halfWidth:candidate.halfDepth)*100.));
            if(oldHalf<50||newHalf<50)return true;
            Json ids=Json::array();
            for(const auto& id:selected)ids.push(Json::string(id));
            Json batch=Json::object();
            batch.set("entityIds",std::move(ids));
            batch.set("axis",Json::string(x?"x":"z"));
            const bool custom=wpCustomPivot_&&!current.symmetric;
            batch.set("pivot",Json::string(current.symmetric?"individual":
                                          (custom?"custom":"shared")));
            if(custom){
                batch.set("pivotXcm",Json::number(
                    std::int64_t(std::llround(double(wpGroupPivot_.x)*100.))));
                batch.set("pivotZcm",Json::number(
                    std::int64_t(std::llround(double(wpGroupPivot_.z)*100.))));
            }
            batch.set("scaleNumerator",Json::number(newHalf));
            batch.set("scaleDenominator",Json::number(oldHalf));
            const auto response=request("studio.worldProcessAreaBatchResize",std::move(batch));
            if(response.has("error")){
                Json error=Json::object();
                error.set("message",Json::string(
                    "EVOLVE group resize: "+response.getStr("error")));
                sendEventPayload("assets.importError",error);
            }else{
                sendEvent("document.changed","");
                sendEvent("selection.changed","");
                rebuildOverlay();
            }
            return true;
        }
    }
    // Multi-selected EVOLVE areas translate by the same center delta.
    // A dedicated RPC validates all candidates before one MapDoc Undo entry.
    if(current.component=="EvolveArea" &&
       (mode==worldprocess_edit::Handle::Mode::AreaCenterX||
        mode==worldprocess_edit::Handle::Mode::AreaCenterZ)){
        const auto selected=session_->selectedObjectIds();
        if(selected.size()>1){
            const int index=map.findEntity(current.owner);
            if(index<0)return true;
            const auto& area=map.data.entities[std::size_t(index)]
                                .extra["components"]["EvolveArea"];
            const auto old=area.getInt(current.key.c_str(),0);
            const auto delta=std::int64_t(std::lround(current.value))-old;
            Json ids=Json::array();
            for(const auto& id:selected)ids.push(Json::string(id));
            Json batch=Json::object();
            batch.set("entityIds",std::move(ids));
            batch.set("axis",Json::string(
                mode==worldprocess_edit::Handle::Mode::AreaCenterX?"x":"z"));
            batch.set("deltaCm",Json::number(delta));
            const auto reply=request("studio.worldProcessAreaBatchMove",std::move(batch));
            if(reply.has("error")){
                Json error=Json::object();
                error.set("message",Json::string(
                    "EVOLVE group move: "+reply.getStr("error")));
                sendEventPayload("assets.importError",error);
            }else{
                sendEvent("document.changed","");
                sendEvent("selection.changed","");
                rebuildOverlay();
            }
            return true;
        }
    }
    const char* method=current.mode==static_cast<std::uint8_t>(
        worldprocess_edit::Handle::Mode::Reference)?
        "studio.setProperty":"studio.worldProcessAreaSet";
    const auto reply=request(method,std::move(params));
    if(reply.has("error")){
        Json error=Json::object();
        error.set("message",Json::string(
            "World Processes gizmo: "+reply.getStr("error")));
        sendEventPayload("assets.importError",error);
    }else{
        sendEvent("document.changed","");
        sendEvent("selection.changed","");
        rebuildOverlay();
    }
    return true;
}

// phase 0 press (true when a handle was hit), 1 drag, 2 release (commits the move).
bool StudioHost::splineDrag(int phase, double x, double y, double w, double h) {
    if (projectLoading_ || !preview_ || session_->splineEdit().empty()) return false;
    if (phase == 0) {
        float best = 12.f;
        std::string hit;
        for (const auto& hd : splineCache_["handles"].items()) {
            render::float2 p;
            if (!onScene([&] { return preview_->projectPoint({float(hd["x"].toDouble()), 0.2f, float(hd["z"].toDouble())}, float(w), float(h), p); })) continue;
            const float d = std::hypot(p.x - float(x), p.y - float(y));
            if (d < best) { best = d; hit = hd.getStr("id"); }
        }
        splineDrag_ = hit;
        rebuildOverlay();
        return !hit.empty();
    }
    if (splineDrag_.empty()) return false;
    render::float3 at{};
    const bool onGround = onScene([&] { return preview_->groundPoint(float(x), float(y), float(w), float(h), at); });
    if (phase == 1) {
        if (!onGround) return true;
        Json handles = Json::array();
        for (const auto& hd : splineCache_["handles"].items()) {
            if (hd.getStr("id") != splineDrag_) { handles.push(hd); continue; }
            Json m = hd;
            m.set("x", Json::number(double(at.x), 3));
            m.set("z", Json::number(double(at.z), 3));
            handles.push(std::move(m));
        }
        splineCache_.set("handles", std::move(handles));
        rebuildOverlay();
        return true;
    }
    // release: the cached handle holds the last ground position
    double hx = 0, hz = 0;
    bool found = false;
    for (const auto& hd : splineCache_["handles"].items())
        if (hd.getStr("id") == splineDrag_) { hx = hd["x"].toDouble(); hz = hd["z"].toDouble(); found = true; }
    std::string error;
    const std::string id = splineDrag_;
    splineDrag_.clear();
    if (found && !session_->splineMove(id, hx, hz, &error)) {
        Json payload = Json::object();
        payload.set("message", Json::string("Move node: " + error));
        sendEventPayload("assets.importError", payload);
    }
    splineCache_ = session_->splineHandles();
    rebuildOverlay();
    sendEvent("document.changed", "");
    return true;
}
// phase 0 begin, 1 drag, 2 end. Map coordinates: world x, world z (the terrain ops' x, y).
bool StudioHost::terrainStroke(int phase, double x, double y, double w, double h, bool shift) {
    if (projectLoading_ || !preview_) return false;
    std::string error;
    auto report = [&] {
        Json payload = Json::object();
        payload.set("message", Json::string("Scene brush: " + error));
        sendEventPayload("assets.importError", payload);
    };
    if (phase == 2) {
        if (!session_->strokeEnd(&error)) report();
        sendEvent("document.changed", "");
        return true;
    }
    render::float3 at{};
    std::string planetBody;
    if (!resolveBrushPoint(x,y,w,h,at,&error,&planetBody)) {
        if(!error.empty())report();
        onScene([&]{preview_->setBrushCursor(false,{},0);});
        return phase != 0;
    }
    const auto& brush=session_->sceneBrush();
    const float radius=brush.kind=="road"?.6f:brush.kind=="river"?float(brush.width*.5):float(brush.radius);
    onScene([&]{preview_->setBrushCursor(true,at,radius,brush.kind=="caverns",brush.caveMode=="fill");});
    const bool ok = phase == 0 ? session_->strokeBegin(at.x, at.z, &error,at.y,shift,planetBody) : session_->strokeDab(at.x, at.z, &error,at.y,shift,planetBody);
    if (phase==0&&ok)sendEvent("document.changed", ""); // History controls observe stroke ownership immediately.
    if (!ok && !error.empty()) {report();if(!session_->strokeActive())sendEvent("document.changed", "");}
    return ok;
}
bool StudioHost::placeAsset(const std::string& asset, double x, double y, double w, double h) {

    if (projectLoading_ || !preview_) return false;
    render::float3 at{};
    if (!onScene([&] { return preview_->groundPoint(float(x), float(y), float(w), float(h), at); })) return false;
    Json params = Json::object();
    params.set("asset", Json::string(asset));
    params.set("x", Json::number(double(at.x), 3));
    params.set("z", Json::number(double(at.z), 3));
    const auto outcome = request("studio.assetPlace", params);
    if (outcome.has("error")) {
        Json payload = Json::object();
        payload.set("message", Json::string("Place in Scene: " + outcome.getStr("error")));
        sendEventPayload("assets.importError", payload);
        return false;
    }
    sendEvent("document.changed", "");
    sendEvent("selection.changed", "");
    return true;
}
bool StudioHost::placeType(const std::string& type, double x, double y, double w, double h) {

    if (projectLoading_ || !preview_ || type.empty() || type.size() > 128) return false;
    render::float3 at{};
    if (!onScene([&] { return preview_->groundPoint(float(x), float(y), float(w), float(h), at); })) return false;
    // Resources and scenery start neutral, everything else belongs to player 1.
    const auto& t = session_->workspace().project.rulesJson["types"][type];
    const int owner = (t.has("resourceNode") || t.getBool("invulnerable")) ? 0 : 1;
    Json params = Json::object();
    params.set("type", Json::string(type));
    params.set("owner", Json::number(int64_t(owner)));
    params.set("x", Json::number(double(at.x), 3));
    params.set("z", Json::number(double(at.z), 3));
    const auto outcome = request("studio.entityCreate", params);
    if (outcome.has("error")) {
        Json payload = Json::object();
        payload.set("message", Json::string("Place " + type + ": " + outcome.getStr("error")));
        sendEventPayload("assets.importError", payload);
        return false;
    }
    sendEvent("document.changed", "");
    sendEvent("selection.changed", "");
    return true;
}
void StudioHost::humanOrbit(StudioSurface surface,double dx,double dy) {
    auto& asset=assetSurface(surface);
    if(asset.renderer&&finite({dx,dy}))onScene([&]{asset.renderer->orbit(float(dx),float(dy));});
}
void StudioHost::humanZoom(StudioSurface surface,double amount) {
    auto& asset=assetSurface(surface);
    if(asset.renderer&&std::isfinite(amount))onScene([&]{asset.renderer->zoom(float(amount));});
}
bool StudioHost::humanPick(StudioSurface surface,double x,double y,double w,double h) {
    auto& asset=assetSurface(surface);
    if(projectLoading_||!asset.renderer||(!session_->sculptBrush().armed&&!session_->sculptBrush().regionPick))return false;
    // Human Creator: a face blend region choice, or a sculpt brush stroke on the character.
    const bool region = session_->sculptBrush().regionPick;
    const auto& face = session_->facialPreviewBinding().face();
    vivid::HumanFaceHit hit;
    Json payload = Json::object();
    std::string pickError;
    if (face && onScene([&] { return asset.renderer->sculptPick(float(x), float(y), float(w), float(h), *face, hit, &pickError); })) {
        Json p = Json::array();
        for (float v : {hit.point.x, hit.point.y, hit.point.z}) p.push(Json::number(double(v), region ? 5 : 6));
        payload.set("hit", Json::fromBool(true));
        if (region) payload.set("point", std::move(p));
        else {
            Json params = Json::object(), n = Json::array();
            for (float v : {hit.normal.x, hit.normal.y, hit.normal.z}) n.push(Json::number(double(v), 6));
            params.set("point", std::move(p));
            params.set("normal", std::move(n));
            const Json outcome = request("studio.humanSculptStroke", std::move(params));
            if (outcome.has("error")) payload.set("error", outcome["error"]);
        }
    } else {
        payload.set("hit", Json::fromBool(false));
        if (!pickError.empty()) payload.set("error", Json::string(pickError));
    }
    sendEventPayload(region ? "human.facePick" : "human.sculpt", payload);
    return true;
}
void StudioHost::finishScenePick(Json result){
    if(scenePickerToken_.empty())return;
    result.set("token",Json::string(scenePickerToken_));
    const bool road=pickingRoad_;
    pickingRoad_=false;roadOrigin_.clear();roadScope_=Json{};
    const bool area=pickingArea_;
    scenePickerToken_.clear();pickingArea_=false;areaOrigin_.reset();areaScope_=Json{};
    if(area && preview_)onScene([&]{preview_->showAreaBounds({});});
    sendEventPayload(road?"roadPick.finished":area?"area.picked":"playerStart.picked",result);
}
void StudioHost::updateAreaPick(int phase,double x,double y,double w,double h){
    if(projectLoading_ || !session_ || !preview_ || session_->graphDocumentScope()!=areaScope_){
        finishScenePick(Json::object());return;
    }
    const auto hit=onScene([&]{return preview_->flatMapPoint(float(x),float(y),float(w),float(h),session_->workspace().map);});
    std::optional<StudioMapAreaBounds> bounds;
    if(hit){
        const StudioMapCell cell{int(std::floor(hit->x)),int(std::floor(hit->z))};
        if(phase==0)areaOrigin_=cell;
        if(areaOrigin_)bounds=studioAreaBetween(*areaOrigin_,cell);
    }
    if(phase==1 || (phase==0 && bounds)){
        onScene([&]{preview_->showAreaBounds(bounds);});return;
    }
    Json result=Json::object();
    if(bounds){
        Json rect=Json::array();
        for(int coord:*bounds)rect.push(Json::number(int64_t(coord)));
        result.set("rect",std::move(rect));
    }else result.set("error",Json::string("Both corners must be inside the map."));
    finishScenePick(std::move(result));
}
void StudioHost::roadPick(double x, double y, double w, double h, bool chain) {
    if (!pickingRoad_) return;
    Json update = Json::object();
    update.set("token", Json::string(scenePickerToken_));
    try {
        if (projectLoading_ || !session_ || !preview_ || session_->graphDocumentScope() != roadScope_)
            throw std::runtime_error("Map changed. Start a new road.");
        const auto& doc = session_->workspace().map;
        const auto hit = onScene([&] { return preview_->pick(float(x),float(y),float(w),float(h),doc,false); });
        if (hit == roadOrigin_ && !hit.empty()) return;
        Json ids = Json::array();
        const bool endpoint = hit.starts_with("entity:");
        if (endpoint && !roadOrigin_.empty()) ids.push(Json::string(roadOrigin_));
        if (endpoint) ids.push(Json::string(hit));
        Json params = Json::object();
        params.set("ids", ids);
        const auto selection = request("studio.select", params);
        if (selection.has("error")) throw std::runtime_error(selection.getStr("error"));
        sendEvent("selection.changed","");
        if (ids.size() == 2) {
            const auto& connected = selection["result"]["selectedRoad"];
            if (connected.isNull()) throw std::runtime_error("Choose two editable map objects.");
            params.set("scope", roadScope_);
            params.set("linked", Json::fromBool(!connected.boolean()));
            const auto edit = request("studio.selectedRoadSet", params);
            if (edit.has("error")) throw std::runtime_error(edit.getStr("error"));
            const auto& result = edit["result"];
            roadOrigin_ = chain ? result["selectedIds"][1].str() : "";
            roadScope_ = result["graphDocument"];
            sendEvent("document.changed","");
        } else roadOrigin_ = endpoint ? hit : "";
        update.set("hasOrigin",Json::fromBool(!roadOrigin_.empty()));
        sendEventPayload("roadPick.changed",update);
    } catch (const std::exception& e) {
        update.set("error",Json::string(e.what()));
        finishScenePick(std::move(update));
    }
}

void StudioHost::select(double x, double y, double w, double h, const std::string& mode) {
    if (pickingRoad_) { roadPick(x,y,w,h,false); return; }
    if(!scenePickerToken_.empty() && mode=="replace"){
        if(pickingArea_)return;
        Json result=Json::object(),start;
        if(!projectLoading_ && session_ && preview_ && placement_.visible && w>=2 && h>=2 && x>=0 && y>=0 && x<w && y<h){
            const auto& map=session_->workspace().map;
            const auto at=onScene([&]{return preview_->playerStartPlacement(float(x),float(y),float(w),float(h),map);});
            if(at)start=*at;
        }
        if(start.isNull())result.set("error",Json::string("No map surface at this point. Pick a point inside the map."));
        else result.set("start",std::move(start));
        finishScenePick(std::move(result));
        return;
    }
    if(forestPlantArm_.isObject()&&mode=="replace"){
        const auto arm=forestPlantArm_;forestPlantArm_=Json{};
        if(preview_)onScene([&]{preview_->setForestDragPreview(Json{});});
        Json payload=Json::object();
        try{
            if(projectLoading_||!preview_||!session_||session_->strokeActive())
                throw std::runtime_error("Scene planting unavailable");
            const auto& ws=session_->workspace();
            if(arm.getStr("project")!=ws.project.dir||arm.getStr("mapPath")!=ws.map.path||
               arm.getStr("expectedRevision")!=std::to_string(ws.map.revision))
                throw std::runtime_error("Forest planting cancelled: document changed");
            if(arm.getStr("sceneBody")!=worldProcessSceneBody())throw std::runtime_error("Forest action cancelled: Scene body changed");
            if(wpLiveOptions_.live&&wpLiveOptions_.forest)throw std::runtime_error("Disable live forest before authoring");
            const auto action=arm.getStr("action","plant");
            if(action=="pick"){
                const auto hit=onScene([&]{return preview_->forestPick(float(x),float(y),float(w),float(h),ws.project.dir,ws.map.path,ws.map.revision);});
                if(!hit)throw std::runtime_error("No visible authored plant hit; enable Scene gizmos and disable live forest");
                Json selected=*hit;selected.set("project",Json::string(ws.project.dir));selected.set("mapPath",Json::string(ws.map.path));
                selected.set("expectedRevision",Json::string(std::to_string(ws.map.revision)));
                onScene([&]{preview_->setForestSelection(selected);});
                payload.set("selected",*hit);sendEventPayload("planetForest.planted",payload);return;
            }
            const auto at=onScene([&]{return preview_->forestGroundPlacement(float(x),float(y),float(w),float(h),ws.map.path,ws.map.revision);});
            if(!at)throw std::runtime_error("No current planetary surface hit");
            Json params=arm;params.set("at",*at);
            const auto outcome=request(action=="move"?"studio.planetForestMove":"studio.planetForestPlant",params);
            if(outcome.has("error"))throw std::runtime_error(outcome.getStr("error"));
            if(action=="move"){
                Json selected=arm;selected.set("expectedRevision",outcome["result"]["revision"]);
                onScene([&]{preview_->setForestSelection(selected);});
                Json hit=Json::object();hit.set("species",arm["species"]);hit.set("key",arm["key"]);hit.set("direct",Json::fromBool(true));hit.set("body",(*at)["body"]);
                payload.set("selected",std::move(hit));
            }
            payload.set("document",outcome["result"]);
        }catch(const std::exception& e){payload.set("error",Json::string(e.what()));}
        sendEventPayload("planetForest.planted",payload);
        if(payload.has("document"))sendEvent("document.changed","");
        return;
    }
    if (projectLoading_ || !preview_) return;
    const std::string objectId = onScene([&] { return preview_->pick(float(x), float(y), float(w), float(h),
        session_->workspace().map, session_->workspace().map.data.worldSpace); });
    // A modifier click on empty space keeps the current selection.
    if (objectId.empty() && mode != "replace") return;
    Json params = Json::object();
    if (!objectId.empty()) params.set("id", Json::string(objectId));
    else params.set("id", Json());
    params.set("mode", Json::string(mode));
    if (!request("studio.select", std::move(params)).has("error")) sendEvent("selection.changed", "");
}
void StudioHost::importDroppedFiles(const std::vector<fs::path>& files, const std::string& folder) {
    if (projectLoading_ || files.empty() || files.size() > 64 || session_->workspace().project.dir.empty()) return;
    try {
        if(std::any_of(files.begin(),files.end(),isSpectraPackagePath)){
            if(files.size()!=1)throw std::runtime_error("Drop one VFX package at a time");
            sendEventPayload("spectrafx.packageStaged",stageSpectraPackage(session_->workspace().project.dir,files.front()));
            return;
        }
        sendEventPayload("assets.importPreview", session_->previewExternalAssets(files, folder));
    } catch (const std::exception& ex) {
        Json payload = Json::object();
        payload.set("message", Json::string(ex.what()));
        sendEventPayload("assets.importError", payload);
    }
}

// ---------------------------------------------------------------- neutral Scene input
// Unity Scene view mapping, shared with the HTML composite path (apps/studio-web/src/panels/sceneCamera.ts):
// LMB select (drag: marquee), Alt+LMB orbit, Alt+Command+LMB / MMB pan, RMB flythrough (WASD/QE), Alt+RMB zoom.
bool StudioHost::applySceneNavigation(StudioSceneNavigationInput::Sample sample){
    return applySceneNavigationActions(sceneNavigation_.resolve(sample));
}
bool StudioHost::applySceneNavigationActions(const StudioSceneNavigationInput::Actions& a){
    if(a.pan.actuated())pan(a.pan.x,a.pan.y);
    if(a.orbit.actuated())orbit(a.orbit.x,a.orbit.y);
    if(a.look.actuated())look(a.look.x,a.look.y);
    if(a.zoom!=0)zoom(a.zoom);
    if(a.move.actuated())moveCamera(a.move.x,a.move.y,a.move.z);
    if(a.focus)focusSelection();
    if(a.frameAll)frameAll();
    if(a.reset)resetView();
    return a.handled();
}
void StudioHost::sceneCameraPointer(int button,double dx,double dy,StudioSceneMods mods,bool hand,bool globe){
    if(button<0||button>2||!finite({dx,dy})||std::abs(dx)>1000||std::abs(dy)>1000)return;
    StudioSceneNavigationInput::Sample sample;
    sample.buttons=1u<<button;sample.dx=float(dx);sample.dy=float(dy);
    sample.alt=mods.alt;sample.command=mods.command;sample.ctrl=mods.ctrl;sample.shift=mods.shift;
    sample.hand=hand;sample.globe=globe;
    applySceneNavigation(sample);
}
namespace {
uint64_t sceneInputNowMs(){
    using Clock=std::chrono::steady_clock;
    static const auto epoch=Clock::now();
    return uint64_t(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now()-epoch).count());
}
}
void StudioHost::expireSceneInputLease(){
    if(sceneInputGeneration_.expire(sceneInputNowMs()))cancelScenePointer();
}
void StudioHost::cancelScenePointer(){
    sceneInputGeneration_.retire();
    const auto st=mouse_;
    const bool transformActive=!transformDragScope_.empty();
    transformDragScope_.clear();transformDragSelection_.clear();sceneEditSelection_.clear();
    sceneEditInput_.cancel();sceneShortcuts_.cancel();sceneEditEpoch_.clear();sceneEditRevision_.clear();mouse_={};sceneNavigation_.cancelMotion();
    if(projectLoading_||!session_)return;
    setPivotSnap(false);
    if(session_->strokeCancel())sendEvent("document.changed","");
    if(st.playerStart&&pickingArea_)finishScenePick(Json::object());
    if(!splineDrag_.empty()){
        splineDrag_.clear();
        splineCache_=session_->splineEdit().empty()?Json{}:session_->splineHandles();
    }
    if(preview_)onScene([&]{
        if(st.move||transformActive)preview_->clearTransformPreview();
        if(st.marquee)preview_->setMarquee(false);
        if(st.forest)preview_->setForestDragPreview(Json{});
        if(wpDrag_.active){preview_->cancelPlanetRegionDrag();preview_->cancelPlanetGravityDrag();}
    });
    if(st.move||transformActive){lastActionCaption_.clear();sendEvent("viewport.action","");}
    wpDrag_={};
    if(st.spline||st.worldProcess||st.marquee||st.forest)rebuildOverlay();
}
bool StudioHost::reconcileSceneCapture(){
    if(projectLoading_||!session_)return false;
    if(!sceneEditInput_.held()&&transformDragScope_.empty())return true;
    const auto scope=session_->graphDocumentScope();
    const bool staleTransform=!transformDragScope_.empty()&&
        (transformDragScope_!=scope.dump(-1)||!transformSelectionCurrent());
    // A brush owns its compound MapDoc edit and advances its own revision.
    // Other pointer gestures are read-only until release and must not rebase.
    bool selectionChanged=sceneEditSelection_!=session_->selectedObjectIds();
    if(mouse_.worldProcess)for(const auto& id:sceneEditSelection_)
        if(session_->lockedIds().contains(id)||session_->hiddenIds().contains(id))selectionChanged=true;
    const bool stalePointer=sceneEditInput_.held()&&
        (sceneEditEpoch_!=scope.getStr("epoch")||
         (mouse_.stroke?!session_->strokeActive():sceneEditRevision_!=scope.getStr("revision")||selectionChanged));
    if(staleTransform||stalePointer){cancelScenePointer();return false;}
    return true;
}
void StudioHost::sceneMouse(int phase, int button, double x, double y, double dx, double dy, double w, double h, StudioSceneMods mods) {
    if(sceneMarkup_||sceneNavigation_.touchActive())return;
    if(projectLoading_||!preview_||!session_||button<0||button>2||phase<0||phase>2||
       !finite({x,y,dx,dy,w,h})||w<2||h<2||w>20000||h>20000)return;
    if(!reconcileSceneCapture()&&phase!=0)return;
    if(!transformDragScope_.empty()&&!sceneEditInput_.held())return; // legacy handle owns capture
    if(button!=0&&sceneEditInput_.held())return; // captured authored gesture is exclusive
    if(onScene([&]{return preview_->spectraDockMode();})){
        // FX owns its private camera; never dispatch map-authoring actions.
        if(sceneEditInput_.held())cancelScenePointer();
        if(phase==1)sceneCameraPointer(button,dx,dy,mods,true);
        return;
    }
    StudioSceneEditInput::Result gesture;
    if(button==0){
        if(phase==0&&sceneEditInput_.held())return;
        gesture=sceneEditInput_.sample(phase,x,y,mods.alt,mods.shift,mods.command,mods.ctrl);
        if(phase==0&&gesture.phase!=StudioSceneEditInput::Phase::Begin)return;
        if(phase==1&&gesture.phase==StudioSceneEditInput::Phase::Idle&&mouse_.active){cancelScenePointer();return;}
        if(phase==2&&gesture.phase!=StudioSceneEditInput::Phase::End)return;
        if(phase==0){
            const auto scope=session_->graphDocumentScope();
            sceneEditEpoch_=scope.getStr("epoch");sceneEditRevision_=scope.getStr("revision");
            sceneEditSelection_=session_->selectedObjectIds();
        }
        if(phase==2){sceneEditEpoch_.clear();sceneEditRevision_.clear();sceneEditSelection_.clear();}
    }
    // Embedded VFX preview is *not* the game map. Its pointer input controls
    // its isolated camera only; never pick, sculpt, paint, select, drag or
    // delete an authored entity while this native layer belongs to FX.
    auto& m = mouse_;
    if(preview_&&onScene([&]{return preview_->caveGlobeRequested();})){
        // Globe coordinates are never passed to flat entity/terrain tools.
        if(button==1||button==2){if(phase==1)sceneCameraPointer(button,dx,dy,mods,false,true);return;}
        if(button!=0)return;
        if(phase==0){m={};m.active=true;m.pressX=x;m.pressY=y;return;}
        if(phase==1){
            if(m.active&&(m.dragged||std::hypot(x-m.pressX,y-m.pressY)>=5.)){
                m.dragged=true;sceneCameraPointer(button,dx,dy,mods,false,true);
            }
            return;
        }
        const auto st=m;m={};
        if(st.active&&!st.dragged&&gesture.click){
            const auto& ws=session_->workspace();
            auto hit=onScene([&]{return preview_->pickCaveGlobe(float(x),float(y),float(w),float(h),ws.map,ws.project.dir);});
            if(hit.getBool("hit",false)){
                hit.set("project",Json::string(ws.project.dir));
                hit.set("map",Json::string(ws.map.path.empty()?"":ws.relative(ws.map.path)));
                sendEventPayload("caverns.globePicked",hit);
            }
        }
        return;
    }
    if (button == 1) { // right: look, Alt zooms
        if (phase == 1) sceneCameraPointer(button,dx,dy,mods);
        return;
    }
    if (button == 2) { if (phase == 1) sceneCameraPointer(button,dx,dy,mods); return; }
    if (phase == 0) {
        if(!projectLoading_&&session_->strokeCancel())sendEvent("document.changed", "");
        m = {};
        m.active = true; m.pressX = x; m.pressY = y;
        if(gesture.edit && brushArmed() && session_->sceneBrush().pickHeight){
            m.active=false;
            render::float3 hit{};
            double elevation=0;
            if(resolveBrushPoint(x,y,w,h,hit,nullptr,nullptr,&elevation)){
                Json params=Json::object();
                params.set("targetHeight",Json::number(std::clamp(elevation,-2048.,2047.9375),6));
                params.set("pickHeight",Json::fromBool(false));
                const auto reply=request("studio.sceneBrush",params);
                if(reply.has("result"))sendEventPayload("brush.changed",reply["result"]);
            }
            return;
        }
        if(!scenePickerToken_.empty()&&gesture.edit&&!gesture.invert&&(pickingRoad_||!gesture.shift)){m.playerStart=true;if(pickingArea_)updateAreaPick(0,x,y,w,h);return;}
        if(forestPlantArm_.isObject()&&gesture.edit&&!gesture.invert&&!gesture.shift){m.forest=true;return;}
        // Explicit authored World Processes handles have priority only when
        // the clicked point is within their small screen-space hit radius.
        if(gesture.edit && !gesture.invert && !gesture.shift &&
           worldProcessDrag(0,x,y,w,h)){m.worldProcess=true;return;}
        // Spline handles (Roads / Water "Edit nodes"): LMB on a handle drags it.
        if (gesture.edit && splineDrag(0, x, y, w, h)) { m.spline = true; return; }
        // Scene brush armed: plain LMB paints; Alt still orbits.
        if (gesture.edit && brushArmed()) { m.stroke = terrainStroke(0, x, y, w, h, gesture.shift); if (m.stroke||session_->sceneBrush().kind=="caverns"||session_->sceneBrush().editsBaseGrid()) { if(!m.stroke)m.active=false;return; } }
        // Plain LMB on a handle starts a Move / Rotate / Scale drag (Unity W/E/R tools).
        m.move = gesture.edit && moveBegin(x, y, w, h);
        return;
    }
    if (phase == 1) {
        if (!m.active) { // plain hover, throttled (a pick per ~50 ms)
            const double now = platform_.now();
            if (now - lastHoverTime_ >= 0.05) { lastHoverTime_ = now; hover(x, y, w, h); }
            return;
        }
        if(m.playerStart){if(pickingArea_){updateAreaPick(1,x,y,w,h);return;}if(std::hypot(x-m.pressX,y-m.pressY)>=5.0)m.dragged=true;return;}
        if(m.forest){
            if(std::hypot(x-m.pressX,y-m.pressY)>=5.0)m.dragged=true;
            if(forestPlantArm_.getStr("action")=="move"&&session_&&preview_&&!projectLoading_){
                const auto& ws=session_->workspace();Json ghost;
                if(forestPlantArm_.getStr("project")==ws.project.dir&&forestPlantArm_.getStr("mapPath")==ws.map.path&&
                   forestPlantArm_.getStr("expectedRevision")==std::to_string(ws.map.revision)&&forestPlantArm_.getStr("sceneBody")==worldProcessSceneBody()&&
                   !(wpLiveOptions_.live&&wpLiveOptions_.forest)&&!mods.alt&&!mods.command&&!mods.ctrl&&!mods.shift){
                    const auto at=onScene([&]{return preview_->forestGroundPlacement(float(x),float(y),float(w),float(h),ws.map.path,ws.map.revision);});
                    if(at){ghost=forestPlantArm_;ghost.set("at",*at);}
                }
                onScene([&]{preview_->setForestDragPreview(std::move(ghost));});
            }
            return;
        }
        if(m.worldProcess){worldProcessDrag(1,x,y,w,h,gesture.shift,gesture.invert);return;}
        if (m.spline) { splineDrag(1, x, y, w, h); return; }
        if (m.stroke) { terrainStroke(1, x, y, w, h, gesture.shift); return; }
        if (m.move) { m.dragged = true; moveUpdate(x, y, w, h, gesture.invert); return; }
        // Hand tool (Q): plain LMB drag pans the view.
        if (!mods.alt && tool() == 0) { m.dragged = true; sceneCameraPointer(button,dx,dy,mods,true); return; }
        if (!mods.alt) {
            if (!m.marquee && !gesture.drag) return;
            m.marquee = true; m.dragged = true;
            marquee(m.pressX, m.pressY, x, y, w, h);
            return;
        }
        m.dragged = true;
        sceneCameraPointer(button,dx,dy,mods);
        return;
    }
    // release
    const auto st = m;
    m = {};
    if (!st.active) return;
    if(st.playerStart){
        if(pickingRoad_){
            if(!st.dragged && std::hypot(x-st.pressX,y-st.pressY)<5.0 && !mods.alt && !mods.command && !mods.ctrl)
                roadPick(x,y,w,h,mods.shift);
            return;
        }
        if(pickingArea_){
            if(mods.alt||mods.command||mods.ctrl||mods.shift)finishScenePick(Json::object());
            else updateAreaPick(2,x,y,w,h);
            return;
        }
        if(!scenePickerToken_.empty()&&!st.dragged&&std::hypot(x-st.pressX,y-st.pressY)<5.0&&
           !mods.alt&&!mods.command&&!mods.ctrl&&!mods.shift)select(x,y,w,h,"replace");
        return;
    }
    if(st.forest){
        const bool move=forestPlantArm_.getStr("action")=="move";
        if(preview_)onScene([&]{preview_->setForestDragPreview(Json{});});
        if(forestPlantArm_.isObject()&&(move||(!st.dragged&&std::hypot(x-st.pressX,y-st.pressY)<5.0))&&
           !mods.alt&&!mods.command&&!mods.ctrl&&!mods.shift)select(x,y,w,h,"replace");
        return;
    }
    if(st.worldProcess){worldProcessDrag(2,x,y,w,h,gesture.shift,gesture.invert);return;}
    if (st.spline) { splineDrag(2, 0, 0, w, h); return; }
    if (st.stroke) { terrainStroke(2, 0, 0, w, h); return; }
    if (st.move) { moveEnd(); return; }
    // Shift adds to the selection, Command toggles.
    const std::string mode = gesture.selectionMode();
    if (st.marquee) { marqueeEnd(st.pressX, st.pressY, x, y, w, h, mode); return; }
    if (st.dragged || !gesture.click) return;
    if (!forestPlantArm_.isObject()&&gizmoAt(x, y, w, h)) return;
    select(x, y, w, h, mode);
}
void StudioHost::sceneTouch(const StudioNavigationTouch& touch){
    if(sceneMarkup_){sceneNavigation_.cancelDevices();return;}
    if(touch.phase==StudioNavigationTouch::Phase::Cancel){
        sceneNavigation_.cancelDevices();return;
    }
    if(projectLoading_||!preview_||!session_||!touch.valid()||
       !placement_.visible||!platform_.surfaceDrawable(StudioSurface::Scene)||
       sceneCaptureActive()||mouse_.active||!splineDrag_.empty()||wpDrag_.active||
       !scenePickerToken_.empty()||forestPlantArm_.isObject()){
        sceneNavigation_.cancelDevices();return;
    }
    const auto mode=onScene([&]{return std::pair{preview_->cameraState().ortho,preview_->caveGlobeRequested()};});
    applySceneNavigationActions(sceneNavigation_.resolveTouch(touch,mode.first,mode.second));
}
void StudioHost::sceneMagnify(double magnification){
    if(sceneMarkup_||projectLoading_||!preview_||!placement_.visible||!platform_.surfaceDrawable(StudioSurface::Scene)||
       sceneCaptureActive()||mouse_.active||!splineDrag_.empty()||wpDrag_.active||
       !scenePickerToken_.empty()||forestPlantArm_.isObject()||
       !std::isfinite(magnification)||std::abs(magnification)>2)return;
    applySceneNavigationActions(sceneNavigation_.resolveMagnify(magnification));
}
void StudioHost::sceneWheel(double amount) {
    if(sceneMarkup_||sceneCaptureActive()||sceneNavigation_.touchActive()||!std::isfinite(amount)||std::abs(amount)>1000)return;
    StudioSceneNavigationInput::Sample sample;sample.wheel=float(amount);applySceneNavigation(sample);
}
bool StudioHost::sceneKey(StudioSceneKey key, bool down, StudioSceneMods mods, unsigned buttons,bool repeat,bool edgeOnly) {
    if(sceneMarkup_||projectLoading_||!preview_)return false;
    using K=StudioSceneKey;
    using A=StudioSceneShortcutInput::Action;
    const bool fly=(buttons&(1u<<sceneNavigation_.deviceBindings().lookButton()))!=0;
    using PK=platform::Key;
    PK physical=PK::Unknown;
    switch(key){
        case K::A:physical=PK::A;break;
        case K::B:physical=PK::B;break;
        case K::C:physical=PK::C;break;
        case K::D:physical=PK::D;break;
        case K::E:physical=PK::E;break;
        case K::F:physical=PK::F;break;
        case K::G:physical=PK::G;break;
        case K::H:physical=PK::H;break;
        case K::I:physical=PK::I;break;
        case K::J:physical=PK::J;break;
        case K::K:physical=PK::K;break;
        case K::L:physical=PK::L;break;
        case K::M:physical=PK::M;break;
        case K::N:physical=PK::N;break;
        case K::O:physical=PK::O;break;
        case K::P:physical=PK::P;break;
        case K::Q:physical=PK::Q;break;
        case K::R:physical=PK::R;break;
        case K::S:physical=PK::S;break;
        case K::T:physical=PK::T;break;
        case K::U:physical=PK::U;break;
        case K::V:physical=PK::V;break;
        case K::W:physical=PK::W;break;
        case K::X:physical=PK::X;break;
        case K::Y:physical=PK::Y;break;
        case K::Z:physical=PK::Z;break;
        case K::Left:physical=PK::Left;break;
        case K::Right:physical=PK::Right;break;case K::Up:physical=PK::Up;break;
        case K::Down:physical=PK::Down;break;case K::Home:physical=PK::Home;break;
        case K::Delete:physical=PK::Delete;break;case K::Escape:physical=PK::Escape;break;
        case K::BracketLeft:physical=PK::LeftBracket;break;case K::BracketRight:physical=PK::RightBracket;break;
        default:break;
    }
    if(physical==PK::Unknown)return false;
    // Touch owns Scene input until release/cancel. Key-up can still release
    // a previously held pivot; Escape is the only down edge that can intervene.
    if(down&&sceneNavigation_.touchActive()){
        if(physical==PK::Escape&&!repeat)cancelScenePointer();
        return true;
    }
    StudioSceneShortcutInput::Sample shortcut;
    shortcut.key=physical;shortcut.down=down;shortcut.repeat=repeat;
    shortcut.shift=mods.shift;shortcut.ctrl=mods.ctrl;shortcut.alt=mods.alt;shortcut.command=mods.command;
    shortcut.fly=fly;shortcut.brush=brushArmed();shortcut.captured=sceneEditInput_.held()||!transformDragScope_.empty();
    shortcut.focusKey=physical==sceneNavigation_.keyboardBindings()[6];
    const auto action=sceneShortcuts_.resolve(shortcut);
    if(action==A::PivotOff){setPivotSnap(false);return true;}
    if(!down)return false;
    if(action==A::Cancel||action==A::BrushDisarm){
        if(sceneEditInput_.held()||!transformDragScope_.empty()){cancelScenePointer();return true;}
        if(!scenePickerToken_.empty()){finishScenePick(Json::object());mouse_={};return true;}
        if(forestPlantArm_.isObject()){
            forestPlantArm_=Json{};mouse_={};onScene([&]{preview_->setForestDragPreview(Json{});});
            Json out=Json::object();out.set("cancelled",Json::fromBool(true));sendEventPayload("planetForest.planted",out);return true;
        }
        if(wpDrag_.active){cancelScenePointer();return true;}
        if(action==A::BrushDisarm){brushAdjust(1.0,true);return true;}
        return false;
    }
    // Never mutate an authored map from the isolated FX camera.
    if(onScene([&]{return preview_->spectraDockMode();})){
        if(action!=A::None)return true;
    }else{
        switch(action){
            case A::Delete:selectionAction("studio.entitiesDelete");return true;
            case A::Duplicate:selectionAction("studio.entitiesDuplicate");return true;
            case A::Hand:setTool(0);return true;
            case A::Move:setTool(1);return true;
            case A::Rotate:setTool(2);return true;
            case A::Scale:setTool(3);return true;
            case A::PivotOn:setPivotSnap(true);return true;
            case A::BrushSmaller:brushAdjust(.8,false);return true;
            case A::BrushLarger:brushAdjust(1.25,false);return true;
            default:break;
        }
    }
    if(sceneCaptureActive()||sceneNavigation_.touchActive())return false;
    StudioSceneNavigationInput::Sample sample;
    sample.keys[size_t(physical)]=true;sample.buttons=buttons&7u;
    sample.shift=mods.shift;sample.alt=mods.alt;sample.ctrl=mods.ctrl;sample.command=mods.command;
    sample.step=edgeOnly?0:1;
    if(repeat&&physical==sceneNavigation_.keyboardBindings()[6])return true;
    if(repeat&&physical==PK::Home)return true;
    return applySceneNavigation(sample);
}

// ---------------------------------------------------------------- bridge
// Assets panel thumbnails, cached outside the project (<cache>/AIVERSE/thumbnails): images are scaled here,
// models are rendered offscreen by the Scene (asset.thumbnail event).
Json StudioHost::assetThumbnail(const std::string& path) {
    const auto& ws = session_->workspace();
    if (ws.project.dir.empty()) throw std::runtime_error("Open a project first");
    // Type meshes may live in the project's models directory outside the catalog.
    const auto ext = lowerExt(fs::path(path));
    const bool typeMesh = path.starts_with("models/") && (ext == ".glb" || ext == ".gltf" || ext == ".obj");
    if ((!path.starts_with("content/") && !typeMesh) || path.find("..") != std::string::npos)
        throw std::runtime_error("Invalid asset path");
    const auto source = studioProjectAssetPath(ws.project.dir, path);
    if (source.empty()) throw std::runtime_error("Asset not found");
    std::error_code ec;
    const auto size = fs::file_size(source, ec);
    const auto stamp = fs::last_write_time(source, ec).time_since_epoch().count();
    uint64_t hash = 1469598103934665603ull;
    for (char c : (ws.project.dir + "|" + path + "|" + std::to_string(size) + "|" + std::to_string(static_cast<long long>(stamp)))) {
        hash ^= uint8_t(c);
        hash *= 1099511628211ull;
    }
    const fs::path dir = platform_.cacheDir() / "AIVERSE" / "thumbnails";
    fs::create_directories(dir, ec);
    char name[32];
    std::snprintf(name, sizeof name, "%016llx.png", (unsigned long long)hash);
    const fs::path file = dir / name;
    Json out = Json::object();
    auto dataUrl = [&](const fs::path& png) -> bool {
        std::error_code e2;
        const auto bytes = fs::file_size(png, e2);
        if (e2 || bytes == 0 || bytes > 2 * 1024 * 1024) return false;
        std::ifstream in(png, std::ios::binary);
        const std::string data((std::istreambuf_iterator<char>(in)), {});
        out.set("url", Json::string("data:image/png;base64," + editor::base64Encode(data)));
        return true;
    };
    if (fs::is_regular_file(file, ec) && dataUrl(file)) return out;
    static const std::set<std::string> images = {".png", ".jpg", ".jpeg", ".tga", ".bmp", ".gif", ".tif", ".tiff", ".webp", ".psd", ".hdr"};
    static const std::set<std::string> models = {".glb", ".gltf", ".obj", ".fbx", ".dae", ".ply", ".stl"};
    if (images.count(ext)) {
        if (size > 64ull * 1024 * 1024) throw std::runtime_error("Image too large to preview");
        int w = 0, h = 0, ow = 0, oh = 0;
        std::vector<uint8_t> rgba;
        if (!readImage(source, w, h, rgba)) throw std::runtime_error("Image cannot be read");
        const auto fitted = fitImage(rgba, w, h, 160, ow, oh);
        const std::string png = encodePng(fitted, ow, oh);
        { std::ofstream o(file, std::ios::binary); o.write(png.data(), std::streamsize(png.size())); if (!o) throw std::runtime_error("Thumbnail write failed"); }
        if (!dataUrl(file)) throw std::runtime_error("Thumbnail read failed");
        return out;
    }
    if (models.count(ext)) {
        if (!preview_) { out.set("pending", Json::fromBool(false)); return out; }
        onScene([&] { preview_->requestThumbnail(ws.project.dir, path, file.string()); });
        out.set("pending", Json::fromBool(true));
        return out;
    }
    out.set("none", Json::fromBool(true));
    return out;
}
// One-shot real GPU frame snapshot. The native RHI owns the readback; an
// immutable shared state lives until its GPU completion callback finishes.
// JPEG encoding stays in the callback and its result is read on the host UI
// thread. No continuous bitmap uploads, no arbitrary output file paths.
Json StudioHost::captureSpectraFrame(const Json& params) {
    const std::string action=params.getStr("action");
    Json out=Json::object();
    // Preserve the ordinary preview status envelope so the same typed
    // Studio/MCP response can carry a capture result without resetting
    // playback controls in React.
    const auto respond=[&](Json capture) {
        Json status=fxPreview_?onScene([&]{
            return fxPreview_->spectraPreviewCommand(
                Json::parse(R"({"action":"status"})"),
                session_->workspace().project.dir);
        }):Json::object();
        status.set("capture",std::move(capture));
        return status;
    };
    if(action=="captureCancel"||action=="captureStatus") {
        const auto shot=fxShot_;
        if(shot){
            if(!params["captureId"].isNull()&&params["captureId"].integer(-1)!=int64_t(shot->id))throw std::runtime_error("Stale capture ID");
            out.set("captureId",Json::number(int64_t(shot->id)));
            if(action=="captureCancel"){
                {std::lock_guard<std::mutex> lock(shot->mutex);shot->cancelled=true;}
                fxShot_.reset();out.set("pending",Json::fromBool(false));out.set("ready",Json::fromBool(false));out.set("cancelled",Json::fromBool(true));return respond(std::move(out));
            }
        }
        if(!shot) {
            out.set("pending",Json::fromBool(false));
            out.set("ready",Json::fromBool(false));
            out.set("error",Json::string("No pending SpectraFX frame capture"));
            return respond(std::move(out));
        }
        std::string jpeg,error;
        Json provenance=Json::object();
        int w=0,h=0;
        bool done=false;
        {
            std::lock_guard<std::mutex> lock(shot->mutex);
            done=shot->done;
            if(done) {
                jpeg=shot->jpeg;
                error=shot->error;
                provenance=shot->provenance;
                w=shot->width;
                h=shot->height;
            }
        }
        if(!done) {
            if(platform_.now()-fxShotStartedAt_>10.) {
                {std::lock_guard<std::mutex> lock(shot->mutex);shot->cancelled=true;}
                fxShot_.reset(); // callback owns its shared state until completion
                out.set("pending",Json::fromBool(false));
                out.set("ready",Json::fromBool(false));
                out.set("error",Json::string("SpectraFX GPU capture timed out"));
                return respond(std::move(out));
            }
            out.set("pending",Json::fromBool(true));
            out.set("ready",Json::fromBool(false));
            return respond(std::move(out));
        }
        fxShot_.reset();
        out.set("pending",Json::fromBool(false));
        out.set("ready",Json::fromBool(!jpeg.empty()&&error.empty()));
        out.set("width",Json::number(int64_t(w)));
        out.set("height",Json::number(int64_t(h)));
        out.set("mime",Json::string("image/jpeg"));
        out.set("provenance",std::move(provenance));
        if(!error.empty())out.set("error",Json::string(error));
        if(!jpeg.empty()&&error.empty())
            out.set("image",Json::string("data:image/jpeg;base64,"+
                editor::base64Encode(jpeg)));
        return respond(std::move(out));
    }
    if(action!="capture")throw std::runtime_error("Unknown FX capture operation");
    if(!fxPreview_ || !fxPlacement_.visible ||
       !platform_.surfaceDrawable(StudioSurface::Fx))
        throw std::runtime_error("Open the native SpectraFX GPU viewport before capture");
    const Json& raw=params["maxSide"];
    if(!raw.isNull() &&
       (!raw.isNumber()||raw.numberLiteral().find_first_of(".eE-")!=std::string::npos||
        raw.integer(0)<128||raw.integer(0)>768))
        throw std::runtime_error("FX snapshot maxSide must be an integer in 128..768");
    if(!params["requireReplayReady"].isNull() &&
       params["requireReplayReady"].type()!=Json::Type::Bool)
        throw std::runtime_error("requireReplayReady must be boolean");
    const bool requireReplayReady=params.getBool("requireReplayReady");
    const int maxSide=int(raw.isNull()?512:raw.integer());
    if(fxShot_) {
        std::lock_guard<std::mutex> lock(fxShot_->mutex);
        if(!fxShot_->done && platform_.now()-fxShotStartedAt_<=10.)
            throw std::runtime_error("An FX GPU capture is still pending");
    }
    if(fxShot_){std::lock_guard<std::mutex> lock(fxShot_->mutex);fxShot_->cancelled=true;}
    auto shot=std::make_shared<FxShot>();
    shot->id=nextFxShotId_++;
    out.set("captureId",Json::number(int64_t(shot->id)));
    fxShot_=shot;
    fxShotStartedAt_=platform_.now();
    try {
        onScene([&] {
            // Sample provenance on the same native render-owner that schedules readback.
            const Json nativeStatus=fxPreview_->spectraPreviewCommand(
                Json::parse(R"({"action":"status"})"),session_->workspace().project.dir);
            // Check and register capture in one render-owner dispatch. No
            // second IPC hop can interleave a simulation update here.
            if(requireReplayReady && !nativeStatus.getBool("replayReady"))
                throw std::runtime_error("FX replay has not reached its requested frame");
            Json metadata=Json::object();
            const auto requestedProject=session_->workspace().project.dir;
            const auto requestedGeneration=nativeStatus["generation"].integer(-1);
            const auto requestedTick=nativeStatus["tick"].integer(-1);
            metadata.set("projectPathAtRequest",Json::string(requestedProject));
            metadata.set("sampling",Json::string("render-owner-readback-request"));
            metadata.set("tick",nativeStatus["tick"]);
            metadata.set("generation",nativeStatus["generation"]);
            metadata.set("backend",nativeStatus["backend"]);
            metadata.set("camera",nativeStatus["camera"]);
            metadata.set("background",nativeStatus["background"]);
            metadata.set("gpu",nativeStatus["gpu"]);
            metadata.set("replayReady",nativeStatus["replayReady"]);
            metadata.set("frameSerialAtRequest",Json::number(int64_t(fxPreview_->fxFrameSerial())));
            metadata.set("completedFrameSerialAtRequest",Json::number(int64_t(fxPreview_->fxCompletedFrameSerial())));
            metadata.set("submissionFenceAtRequest",Json::number(int64_t(fxPreview_->fxSubmissionFence())));
            metadata.set("completedFenceAtRequest",Json::number(int64_t(fxPreview_->fxCompletedFence())));
            metadata.set("frameExact",Json::fromBool(false));
            {std::lock_guard<std::mutex> lock(shot->mutex);shot->provenance=std::move(metadata);}
            fxPreview_->captureNextFrameTagged(
                [shot,maxSide,requireReplayReady,requestedProject,requestedGeneration,requestedTick](uint64_t capturedFrame,int w,int h,std::vector<uint8_t> rgba,Json frameMetadata) {
                    {std::lock_guard<std::mutex> lock(shot->mutex);if(shot->cancelled)return;}
                    const bool identityMatches=frameMetadata.isObject()&&frameMetadata.getStr("projectPath")==requestedProject&&frameMetadata["generation"].integer(-2)==requestedGeneration;
                    {std::lock_guard<std::mutex> lock(shot->mutex);
                     shot->provenance.set("identityMatches",Json::fromBool(identityMatches));
                     shot->provenance.set("capturedFrameSerial",Json::number(int64_t(capturedFrame)));
                     shot->provenance.set("gpuFrameIdentified",Json::fromBool(capturedFrame!=0&&w>0&&h>0));
                     const bool matched=capturedFrame!=0&&w>0&&h>0&&identityMatches;
                     if(matched){
                         for(const char* key:{"tick","generation","backend","camera","background","grid","axes","gpu","replayReady","projectPath"})
                             shot->provenance.set(key,frameMetadata[key]);
                         shot->provenance.set("sampling",Json::string("matched-rendered-frame"));
                     }
                     shot->provenance.set("frameExact",Json::fromBool(matched));}
                    std::string jpeg,error;
                    int ow=0,oh=0;
                    if(frameMetadata.isObject()&&!identityMatches)error="Capture belongs to a different graph generation or project";
                    else if(requireReplayReady&&(!identityMatches||!frameMetadata.getBool("replayReady")||frameMetadata["tick"].integer(-2)!=requestedTick))
                        error="Captured frame has no matching replay-ready provenance";
                    else if(w<=0||h<=0||w>8192||h>8192||
                       uint64_t(w)*uint64_t(h)*4>64ull*1024ull*1024ull ||
                       rgba.size()<uint64_t(w)*uint64_t(h)*4)
                        error="Invalid native FX GPU capture dimensions";
                    else {
                        const int longest=std::max(w,h);
                        ow=std::max(1,w*maxSide/longest);
                        oh=std::max(1,h*maxSide/longest);
                        std::vector<uint8_t> pixels(size_t(ow)*oh*4);
                        for(int y=0;y<oh;++y)for(int x=0;x<ow;++x) {
                            const size_t sx=size_t(x)*w/ow,sy=size_t(y)*h/oh;
                            const auto* p=&rgba[(sy*size_t(w)+sx)*4];
                            auto* q=&pixels[(size_t(y)*ow+x)*4];
                            q[0]=p[0];q[1]=p[1];q[2]=p[2];q[3]=255;
                        }
                        jpeg=encodeJpeg(pixels,ow,oh,80);
                        // Bound a JSON-RPC response: 600 KiB JPEG encodes to
                        // <= 800 KiB base64, under the 1 MiB bridge limit.
                        if(jpeg.empty()||jpeg.size()>600u*1024u) {
                            jpeg.clear();
                            error="Native FX JPEG capture unavailable or too large";
                        }
                    }
                    {
                        std::lock_guard<std::mutex> lock(shot->mutex);
                        if(shot->cancelled)return;
                        shot->jpeg=std::move(jpeg);
                        shot->error=std::move(error);
                        shot->width=ow;shot->height=oh;
                        shot->done=true;
                    }
                });
        });
    } catch(...) {
        cancelSpectraCapture();
        throw;
    }
    out.set("pending",Json::fromBool(true));
    out.set("ready",Json::fromBool(false));
    return respond(std::move(out));
}
// Both HTML5 and authenticated MCP call this on the host UI thread.
// GPU work stays on the existing render owner; record actual dispatch time.
Json StudioHost::runSpectraPreview(const Json& params) {
    const auto sequence=++spectraDispatchSequence_;
    const double started=platform_.now();
    try {
        Json result=dispatchSpectraPreview(params);
        if(!result.getStr("error").empty()||!result["capture"].getStr("error").empty())
            ++spectraDispatchFailed_;
        Json metrics=Json::object();
        metrics.set("sequence",Json::number(int64_t(sequence)));
        metrics.set("action",Json::string(params.getStr("action")));
        metrics.set("elapsedMs",Json::number(std::max(0.,platform_.now()-started)*1000.,3));
        metrics.set("failed",Json::number(int64_t(spectraDispatchFailed_)));
        result.set("dispatch",std::move(metrics));
        return result;
    } catch(...) {
        ++spectraDispatchFailed_;
        throw;
    }
}
Json StudioHost::dispatchSpectraPreview(const Json& params) {
    if(projectLoading_ || session_->workspace().project.dir.empty())
        throw std::runtime_error("Open a project before SpectraFX preview");
    if(!fxPreview_)
        throw std::runtime_error("Show the native SpectraFX Graph preview to initialize its GPU device");
    const std::string project=session_->workspace().project.dir;
    if(params.has("expectedProjectPath") &&
       (!params["expectedProjectPath"].isString()||params.getStr("expectedProjectPath")!=project))
        throw std::runtime_error("Stale SpectraFX project");
    const std::string action=params.getStr("action");
    const auto current=onScene([&]{
        return fxPreview_->spectraPreviewCommand(Json::parse(R"({"action":"status"})"),project);
    });
    if(current.getBool("replayPending")&&action!="status"&&action!="stop"&&action!="replayCancel")
        throw std::runtime_error("Replay restore pending; cancel or wait");
    if(params.has("expectedGeneration")) {
        const auto& expected=params["expectedGeneration"];
        if(!expected.isNumber()||expected.numberLiteral().find_first_of(".eE-")!=std::string::npos||
           expected.integer(-1)<0)
            throw std::runtime_error("Invalid SpectraFX expected generation");
        if(current["generation"].integer(-2)!=expected.integer(-1))
            throw std::runtime_error("Stale SpectraFX runtime generation");
    }
    if(action=="capture"||action=="captureStatus"||action=="captureCancel")
        return captureSpectraFrame(params);
    // Stopping and inspecting a ready runtime never require the view to
    // remain on screen. Load/play/step/seek need a drawable to advance.
    if(action!="status" && action!="stop" && action!="replayCancel" &&
       (!fxPlacement_.visible || !platform_.surfaceDrawable(StudioSurface::Fx)))
        throw std::runtime_error("Open the dedicated SpectraFX native preview viewport");
    if(action=="cameraReset"||action=="cameraOrbit"||action=="cameraZoom") {
        if(!fxSurfaceVisible_)throw std::runtime_error("Show the embedded FX viewport for its isolated camera");
        if(action=="cameraReset") {
            return onScene([&] {
                fxPreview_->resetSpectraDockCamera();
                return fxPreview_->spectraPreviewCommand(Json::parse(R"({"action":"status"})"),project);
            });
        }
        if(action=="cameraOrbit") {
            const double dx=params["dx"].toDouble(),dy=params["dy"].toDouble();
            if(!params["dx"].isNumber()||!params["dy"].isNumber()||
               !finite({dx,dy})||std::abs(dx)>250||std::abs(dy)>250)
                throw std::runtime_error("FX cameraOrbit requires finite dx/dy within +/-250");
            return onScene([&] {
                fxPreview_->orbit(float(dx),float(dy));
                return fxPreview_->spectraPreviewCommand(Json::parse(R"({"action":"status"})"),project);
            });
        }
        const double amount=params["amount"].toDouble();
        if(!params["amount"].isNumber()||!finite({amount})||std::abs(amount)>250)
            throw std::runtime_error("FX cameraZoom amount must be finite within +/-250");
        return onScene([&] {
            fxPreview_->zoom(float(amount));
            return fxPreview_->spectraPreviewCommand(Json::parse(R"({"action":"status"})"),project);
        });
    }
    Json result=onScene([&]{return fxPreview_->spectraPreviewCommand(params,project);});
    if(action=="stop"||action=="replayRestore"||(action=="load"&&result.getBool("ready")&&result.getStr("error").empty()))
        cancelSpectraCapture();
    return result;
}
void StudioHost::applyViewport(const Json& params) {
    const std::string id = params.getStr("id");
    ViewportRect rect;
    rect.x = params["x"].toDouble(); rect.y = params["y"].toDouble();
    rect.width = params["width"].toDouble(); rect.height = params["height"].toDouble();
    rect.dpr = params["dpr"].toDouble(1); rect.visible = params.getBool("visible");
    if (id == "game") {
        NativeViewportPlacement placed;
        if (!platform_.placeSurface(StudioSurface::Game, rect, placed)) return;
        gamePlacement_ = placed;
        if (gamePlacement_.visible) platform_.gameDeviceChanged(gameState());
        else if (game_) game_->suspend();
        return;
    }
    if(id=="nature"||id=="importedClip"||id=="sourceModel"||id=="gpuEmitter"||id=="effectFile"||id=="lighting"||id=="shader"||id=="material"||id=="facialRig"||id=="character"||id=="appearance"||id=="animationGraph"||id=="animationRig"||id=="attachments"||id=="lensCamera") {
        const auto surface=id=="nature"?StudioSurface::Nature:id=="importedClip"?StudioSurface::ImportedClip:id=="sourceModel"?StudioSurface::SourceModel:id=="gpuEmitter"?StudioSurface::GpuEmitter:id=="effectFile"?StudioSurface::EffectFile:id=="lighting"?StudioSurface::Lighting:id=="lensCamera"?StudioSurface::LensCamera:id=="attachments"?StudioSurface::Attachments:id=="animationRig"?StudioSurface::AnimationRig:id=="animationGraph"?StudioSurface::AnimationGraph:id=="character"?StudioSurface::Character:id=="appearance"?StudioSurface::Appearance:id=="facialRig"?StudioSurface::FacialRig:id=="shader"?StudioSurface::Shader:StudioSurface::Material;
        auto& asset=assetSurface(surface);
        NativeViewportPlacement placed;
        if(platform_.placeSurface(surface,rect,placed)){
            if (surface==StudioSurface::Nature && placed.visible && natureShowsGame_!=params.getBool("liveNature")) {
                natureShowsGame_=params.getBool("liveNature");
                if (asset.renderer) onScene([&]{asset.renderer.reset();});
                if(liveNatureView_)liveNatureView_->presentation=Json::object();
            }
            if(surface==StudioSurface::Nature && natureShowsGame_ && liveNatureView_ && placed.visible && !asset.placement.visible)
                liveNatureView_->preview.settings.enabled=true;
            asset.placement=placed;
            if(!placed.visible){asset.error.clear();if(surface!=StudioSurface::ImportedClip&&surface!=StudioSurface::SourceModel&&surface!=StudioSurface::GpuEmitter&&surface!=StudioSurface::EffectFile&&surface!=StudioSurface::LensCamera&&surface!=StudioSurface::Attachments&&asset.renderer)onScene([&]{asset.renderer.reset();});}
        }
        return;
    }
    if(id=="fx") {
        NativeViewportPlacement placed;
        if(!platform_.placeSurface(StudioSurface::Fx,rect,placed))return;
        fxPlacement_=placed;
        fxSurfaceVisible_=placed.visible;
        return;
    }
    if(id!="scene")return;
    NativeViewportPlacement placed;
    if (!platform_.placeSurface(StudioSurface::Scene, rect, placed)) return;
    placement_ = placed;
    if (!placement_.visible) {cancelScenePointer();finishScenePick(Json::object());readyEmitted_ = false;}
}
Json StudioHost::viewportInput(const Json& input) {
    const std::string kind = input.getStr("kind");
    const auto target=input.getStr("surface");
    if(target=="character"||target=="appearance"){
        const auto surface=target=="character"?StudioSurface::Character:StudioSurface::Appearance;
        const auto& rect=assetSurface(surface).placement;
        if(kind=="reference"||kind=="brushCursor"){platform_.humanReference(surface,input);return Json::object();}
        if(!rect.visible||!platform_.surfaceDrawable(surface))return Json::object();
        if(kind=="orbit")humanOrbit(surface,input["dx"].toDouble(),input["dy"].toDouble());
        else if(kind=="zoom")humanZoom(surface,input["amount"].toDouble());
        else if(kind=="pick"){
            const auto x=input["x"].toDouble(),y=input["y"].toDouble();
            if(finite({x,y})&&x>=0&&y>=0&&x<=1&&y<=1)
                humanPick(surface,x*rect.width,y*rect.height,rect.width,rect.height);
        }else throw std::runtime_error("Invalid character viewport input");
        return Json::object();
    }
    if(kind=="erosionHighlight"){
        const auto document=session_->sceneDocument();
        if(projectLoading_ || input.getStr("projectPath")!=document.project || input.getStr("mapPath")!=document.path ||
           input.getStr("epoch")!=std::to_string(document.epoch) || input.getStr("revision")!=std::to_string(document.revision))
            throw std::runtime_error("Map changed. Reopen Scene overlays.");
        const auto& zones=session_->workspace().map.data.extra["erosionZones"];
        const size_t count=zones.isArray()?zones.size():0;
        if(input.has("index")){
            const double index=input["index"].toDouble();
            if(!input["index"].isNumber() || !std::isfinite(index) || index!=std::floor(index) || index< -2 || index>=double(count))
                throw std::runtime_error("Unknown erosion zone");
            erosionHighlight_=int(index);
            erosionHighlightDocument_=document;
        }
        Json result=Json::object(),names=Json::array();
        for(size_t i=0;i<count;++i)names.push(Json::string(zones[i].getStr("id")));
        result.set("zones",std::move(names));
        result.set("highlight",Json::number(int64_t(erosionHighlightDocument_ && *erosionHighlightDocument_==document?erosionHighlight_:-2)));
        return result;
    }
    if(kind=="focusGroup"){
        const auto& map=session_->workspace().map;
        const auto& ids=input["ids"];
        if(projectLoading_ || !sameDocumentScope(input["scope"],session_->graphDocumentScope()) || map.data.planet() ||
           !ids.isArray() || !ids.size())throw std::runtime_error("Choose a current group on a planar map");
        std::set<std::string> documentIds;
        Json refs=Json::array();
        for(const auto& value:ids.items()){
            const auto id=value.str();
            if(id.starts_with("preview:"))refs.push(Json::string(id.substr(8)));
            else documentIds.insert(id);
        }
        bool positioned=false;
        float x0=0,z0=0,x1=0,z1=0;
        auto include=[&](float x,float z){
            if(!positioned){x0=x1=x;z0=z1=z;positioned=true;}
            else{x0=std::min(x0,x);x1=std::max(x1,x);z0=std::min(z0,z);z1=std::max(z1,z);}
        };
        for(const auto& node:editor::enumerateDocumentSceneNodes(map)){
            if(!documentIds.erase(studioDocumentId(map,node.ref)))continue;
            editor::DocumentTransform t;
            if(editor::readDocumentTransform(map,node.ref,t))include(float(t.x),float(t.z));
            if(documentIds.empty())break;
        }
        if(!documentIds.empty())throw std::runtime_error("Group membership changed");
        if(refs.size()){
            const auto rows=session_->resolvePreviewRefs(refs);
            for(const auto& row:rows.items())if(row.has("x") && row.has("z"))include(float(row["x"].toDouble()),float(row["z"].toDouble()));
        }
        if(!positioned)throw std::runtime_error("This group has no positioned objects");
        const float distance=std::clamp(std::max(x1-x0,z1-z0)*1.2f+14.f,14.f,200.f);
        ensureScene();
        onScene([&]{preview_->requestSceneFocus({(x0+x1)*.5f,0.f,(z0+z1)*.5f},distance,std::array<float,4>{x0-.5f,z0-.5f,x1+.5f,z1+.5f});});
        sendEventPayload("ui.showPanel",Json::parse(R"({"panel":"scene"})"));
        return Json::object();
    }
    if(kind=="focusRecord"){
        const auto& map=session_->workspace().map.data;
        if(projectLoading_ || !sameDocumentScope(input["scope"],session_->graphDocumentScope()) ||
           map.planet() || map.worldSpace)throw std::runtime_error("Choose a record on the current grid map");
        const auto& record=input["record"];
        const auto type=record.getStr("kind"),key=record.getStr("key");
        auto index=[&](size_t size,int offset=0){
            const auto& number=record["index"];
            const double n=number.toDouble()-offset;
            if(!number.isNumber() || !(n>=0 && n<size && n==std::floor(n)))throw std::runtime_error("Unknown map record");
            return size_t(n);
        };
        float x=0,z=0;
        if(type=="area"){
            const auto& rect=map.extra["areas"][key];
            if(!rect.isArray() || rect.size()!=4)throw std::runtime_error("Unknown area");
            x=float(rect[0].toDouble()+rect[2].toDouble()*.5);
            z=float(rect[1].toDouble()+rect[3].toDouble()*.5);
        }else if(type=="player"){
            const auto& player=map.players[index(map.players.size(),1)];
            if(!player.hasStart)throw std::runtime_error("Player has no map start");
            x=player.startX;z=player.startZ;
        }else if(type=="road"){
            const auto [a,b]=map.roads[index(map.roads.size())];
            if(a<0||b<0||size_t(a)>=map.entities.size()||size_t(b)>=map.entities.size())
                throw std::runtime_error("Unknown road endpoint");
            x=(map.entities[a].x+map.entities[b].x)*.5f;
            z=(map.entities[a].z+map.entities[b].z)*.5f;
        }else if(type=="wave" || (type=="block" && inspectableMapBlock(map,key))){
            const auto& rows=map.extra[type=="wave"?"waves":key];
            const auto& row=rows[index(rows.items().size())];
            const auto& at=row["at"].isArray()?row["at"]:row["pos"];
            const size_t second=type=="block"&&at.size()>2?2:1;
            if(!at.isArray()||at.size()<=second||!at[0].isNumber()||!at[second].isNumber())
                throw std::runtime_error("Record has no map position");
            x=float(at[0].toDouble());z=float(at[second].toDouble());
        }else throw std::runtime_error("Unknown map record");
        if(!std::isfinite(x)||!std::isfinite(z))throw std::runtime_error("Invalid map position");
        ensureScene();
        onScene([&]{preview_->requestSceneFocus({x,0.f,z},18.f);});
        sendEventPayload("ui.showPanel",Json::parse(R"({"panel":"scene"})"));
        return Json::object();
    }
    if(kind=="focusRoad"){
        if(projectLoading_ || !sameDocumentScope(input["scope"],session_->graphDocumentScope()))
            throw std::runtime_error("Select the road again before showing it in Scene");
        const auto ids=session_->selectedObjectIds();
        int a,b;
        bool linked;
        if(ids.size()!=2 || input["ids"].size()!=2 || input["ids"][0].str()!=ids[0] || input["ids"][1].str()!=ids[1] ||
           !session_->selectedRoad(ids,a,b,linked) || !linked)throw std::runtime_error("Select a current movement road");
        const auto& entities=session_->workspace().map.data.entities;
        const render::float3 target{(entities[a].x+entities[b].x)*0.5f,0.f,(entities[a].z+entities[b].z)*0.5f};
        ensureScene();
        onScene([&]{preview_->requestSceneFocus(target,18.f);});
        sendEventPayload("ui.showPanel",Json::parse(R"({"panel":"scene"})"));
        return Json::object();
    }
    if(kind=="focusLight") {
        const auto id=input.getStr("entityId");
        if(projectLoading_ || input.getStr("expectedDocumentEpoch")!=session_->graphDocumentScope().getStr("epoch") ||
           id.rfind("light:",0)!=0 || id!=session_->selectedObjectId())
            throw std::runtime_error("Select the light again before showing it in Scene");
        const auto& map=session_->workspace().map;
        if(map.data.planet())throw std::runtime_error("Scene light framing requires a planar map");
        for(size_t i=0;i<map.data.extra["lights"].size();++i) {
            const auto ref=editor::DocumentEntityRef::light(i,map.data.worldSpace);
            if(studioDocumentId(map,ref)!=id)continue;
            editor::DocumentTransform position;
            if(!editor::readDocumentTransform(map,ref,position))break;
            ensureScene();
            onScene([&]{preview_->requestSceneFocus({float(position.x),float(position.y),float(position.z)},14.f);});
            return Json::object();
        }
        throw std::runtime_error("The selected light is no longer available");
    }
    Json result = Json::object();
    if(kind=="scenePointer"&&input["cancel"].type()==Json::Type::Bool&&input.getBool("cancel")){
        if(!htmlComposite_)return result;
        cancelScenePointer();result.set("ok",Json::fromBool(true));return result;
    }
    if((kind=="cameraPhysical"||kind=="cameraDevice")&&input["cancel"].type()==Json::Type::Bool&&input.getBool("cancel")){
        sceneNavigation_.cancelMotion();result.set("ok",Json::fromBool(true));return result;
    }
    // Pointer/keyboard navigation comes from HTML only in composite mode (the native view handles it
    // otherwise); toolbar commands work in both.
    const bool toolbarCommand = kind == "focus" || kind == "reset" || kind == "view" || kind == "projection" || kind == "tool" ||
                                kind == "hover" || kind == "frameAll" || kind == "camera" || kind == "placeAsset";
    if (!preview_ || (!htmlComposite_ && !toolbarCommand) ||
        (kind != "tool" && (!placement_.visible || !platform_.surfaceDrawable(StudioSurface::Scene))))
        throw std::runtime_error("Viewport input unavailable");
    auto delta = [&](const char* a, const char* b, double limit, const char* what) {
        const double x = input[a].toDouble(), y = input[b].toDouble();
        if (!input[a].isNumber() || !input[b].isNumber() || !finite({x, y}) || std::abs(x) > limit || std::abs(y) > limit)
            throw std::runtime_error(what);
        return std::pair<double, double>{x, y};
    };
    auto ok = [&] { result.set("ok", Json::fromBool(true)); return result; };
    auto realBool = [&](const char* k) { return input[k].boolean(false) == input[k].boolean(true); };
    if(kind=="sceneKey"){
        if(projectLoading_)throw std::runtime_error("Scene input unavailable during project load");
        for(auto k:{"shift","ctrl","alt","command","down","repeat"})if(!realBool(k))
            throw std::invalid_argument("Invalid Scene key modifiers");
        const auto key=input.getStr("key");
        using K=StudioSceneKey;
        K code=K::Other;
        if(key.size()==1&&key[0]>='a'&&key[0]<='z'){
            constexpr std::array<K,26> letters{K::A,K::B,K::C,K::D,K::E,K::F,K::G,K::H,K::I,K::J,K::K,K::L,K::M,
                K::N,K::O,K::P,K::Q,K::R,K::S,K::T,K::U,K::V,K::W,K::X,K::Y,K::Z};
            code=letters[size_t(key[0]-'a')];
        }else if(key=="escape")code=K::Escape;
        else if(key=="delete"||key=="backspace")code=K::Delete;
        else if(key=="["||key=="bracketleft")code=K::BracketLeft;
        else if(key=="]"||key=="bracketright")code=K::BracketRight;
        else if(key=="home")code=K::Home;
        else if(key=="arrowleft")code=K::Left;
        else if(key=="arrowright")code=K::Right;
        else if(key=="arrowup")code=K::Up;
        else if(key=="arrowdown")code=K::Down;
        if(code==K::Other)throw std::invalid_argument("Unknown Scene physical key");
        const double buttons=input["buttons"].toDouble();
        if(!input["buttons"].isNumber()||!std::isfinite(buttons)||std::floor(buttons)!=buttons||buttons<0||buttons>7)
            throw std::invalid_argument("Invalid Scene key buttons");
        StudioSceneMods mods{input.getBool("shift"),input.getBool("ctrl"),input.getBool("alt"),input.getBool("command")};
        result.set("handled",Json::fromBool(sceneKey(code,input.getBool("down"),mods,unsigned(buttons),input.getBool("repeat"),true)));
        return ok();
    }
    if(kind=="scenePointer"){
        if(projectLoading_)throw std::runtime_error("Scene input unavailable during project load");
        const auto phase=input.getStr("phase");
        const int p=phase=="down"?0:phase=="move"?1:phase=="up"?2:-1;
        const double button=input["button"].toDouble();
        if(p<0||!input["button"].isNumber()||!std::isfinite(button)||std::floor(button)!=button||button<0||button>2)
            throw std::invalid_argument("Invalid Scene pointer phase/button");
        auto [x,y]=delta("x","y",40000,"Invalid Scene pointer location");
        auto [dx,dy]=delta("dx","dy",1000,"Invalid Scene pointer delta");
        auto [w,h]=delta("width","height",20000,"Invalid Scene pointer extent");
        if(w<2||h<2||(p==0&&(x<0||y<0||x>w||y>h)))throw std::invalid_argument("Invalid Scene pointer bounds");
        for(auto k:{"shift","ctrl","alt","command"})if(!realBool(k))throw std::invalid_argument("Invalid Scene pointer modifiers");
        StudioSceneMods mods{input.getBool("shift"),input.getBool("ctrl"),input.getBool("alt"),input.getBool("command")};
        sceneMouse(p,int(button),x,y,dx,dy,w,h,mods);
        return ok();
    }
    if(kind=="cameraDevice"){
        if(projectLoading_)throw std::runtime_error("Scene input unavailable during project load");
        const auto device=input.getStr("device");
        // Reuse the validated physical preview sample parser; no semantic actions from JS.
        Json batch=Json::object(),samples=Json::array(),sample=Json::object();
        sample.set("cancel",Json::fromBool(false));sample.set("buttons",Json::number(int64_t(0)));
        sample.set("keys",Json::array());for(auto key:{"dx","dy","wheel","seconds"})sample.set(key,Json::number(int64_t(0)));
        sample.set("height",Json::number(int64_t(2)));
        if(device=="touch")sample.set("touch",input["touch"]);
        else if(device=="pad")sample.set("pad",input["pad"]);
        else throw std::invalid_argument("Unknown Scene camera device");
        samples.push(std::move(sample));batch.set("samples",std::move(samples));
        const auto parsed=readPreviewInput(batch).front();
        // Never navigate during an authored tool transaction.
        if(sceneCaptureActive()||mouse_.active||!splineDrag_.empty()||wpDrag_.active||!scenePickerToken_.empty()||forestPlantArm_.isObject()){
            sceneNavigation_.cancelDevices();return ok();
        }
        if(device=="touch"){
            if(!parsed.touch||!parsed.touch->valid())throw std::invalid_argument("Invalid Scene touch");
            sceneTouch(*parsed.touch);
        }else{
            const auto seconds=input["seconds"].toDouble();
            if(!parsed.pad||!input["seconds"].isNumber()||!std::isfinite(seconds)||seconds<0||seconds>.1)
                throw std::invalid_argument("Invalid Scene pad step");
            const bool globe=onScene([&]{return preview_->caveGlobeRequested();});
            applySceneNavigationActions(sceneNavigation_.resolvePad(*parsed.pad,float(seconds),globe));
        }
        return ok();
    }
    if(kind=="cameraPhysical"){
        if(projectLoading_)throw std::runtime_error("Scene input unavailable during project load");
        StudioSceneNavigationInput::Sample sample;
        const auto& buttons=input["buttons"];
        const double mask=buttons.toDouble();
        if(!buttons.isNumber()||!std::isfinite(mask)||std::floor(mask)!=mask||mask<0||mask>7)
            throw std::invalid_argument("Invalid Scene physical buttons");
        sample.buttons=unsigned(mask);
        for(const auto* name:{"alt","command","ctrl","shift"})if(!realBool(name))
            throw std::invalid_argument("Invalid Scene physical modifiers");
        sample.alt=input.getBool("alt");sample.command=input.getBool("command");sample.ctrl=input.getBool("ctrl");sample.shift=input.getBool("shift");
        const auto device=input.getStr("device");
        sample.globe=onScene([&]{return preview_->caveGlobeRequested();});
        if(device=="pointer"){
            auto [dx,dy]=delta("dx","dy",1000,"Invalid Scene physical motion");
            sample.dx=float(dx);sample.dy=float(dy);
            sample.hand=tool()==0;
        }else if(device=="wheel"){
            const double wheel=input["wheel"].toDouble();
            if(!input["wheel"].isNumber()||!std::isfinite(wheel)||std::abs(wheel)>8192)
                throw std::invalid_argument("Invalid Scene wheel");
            sample.webWheel=true;sample.wheel=float(wheel);
        }else if(device=="keyboard"){
            const auto& keys=input["keys"];
            const double ms=input["elapsedMs"].toDouble();
            if(!keys.isArray()||keys.size()>16||!input["elapsedMs"].isNumber()||!std::isfinite(ms)||ms<0||ms>100)
                throw std::invalid_argument("Invalid Scene keyboard sample");
            using K=platform::Key;
            for(const auto& item:keys.items()){
                if(!item.isString())throw std::invalid_argument("Invalid Scene key");
                const auto k=item.str();K key=K::Unknown;
                if(k.size()==1&&k[0]>='a'&&k[0]<='z')key=K(int(K::A)+k[0]-'a');
                else if(k=="arrowup")key=K::Up;else if(k=="arrowdown")key=K::Down;
                else if(k=="arrowleft")key=K::Left;else if(k=="arrowright")key=K::Right;
                else if(k=="home")key=K::Home;
                if(key==K::Unknown)throw std::invalid_argument("Unknown Scene key");
                sample.keys[size_t(key)]=true;
            }
            sample.webTick=true;sample.elapsedMs=float(ms);
        }else throw std::invalid_argument("Unknown Scene physical device");
        if(sceneEditInput_.held()||sceneNavigation_.touchActive())return ok();
        if(!transformDragScope_.empty())return ok();
        const float oldSpeed=sceneNavigation_.flySpeed();
        applySceneNavigation(sample);
        result.set("flySpeed",Json::number(double(sceneNavigation_.flySpeed()),3));
        result.set("speedChanged",Json::fromBool(sceneNavigation_.flySpeed()!=oldSpeed));
        return ok();
    }
    // Explicit programmatic camera commands remain for existing tools/agents.
    if (kind == "orbit") { auto [dx, dy] = delta("dx", "dy", 1000, "Invalid orbit delta"); orbit(dx, dy); return ok(); }
    if (kind == "look") { auto [dx, dy] = delta("dx", "dy", 1000, "Invalid look delta"); look(dx, dy); return ok(); }
    if (kind == "pan") { auto [dx, dy] = delta("dx", "dy", 1000, "Invalid pan delta"); pan(dx, dy); return ok(); }
    if (kind == "move") {
        const double r = input["right"].toDouble(), u = input["up"].toDouble(), f = input["forward"].toDouble();
        if (!input["right"].isNumber() || !input["up"].isNumber() || !input["forward"].isNumber() || !finite({r, u, f}) ||
            std::abs(r) > 50 || std::abs(u) > 50 || std::abs(f) > 50) throw std::runtime_error("Invalid camera movement");
        moveCamera(r, u, f);
        return ok();
    }
    if (kind == "focus") { focusSelection(); return ok(); }
    if (kind == "reset") { resetView(); return ok(); }
    if (kind == "view") {
        auto [yaw, pitch] = delta("yaw", "pitch", 100, "Invalid camera orientation");
        if (std::abs(pitch) > 1.5708) throw std::runtime_error("Invalid camera orientation");
        onScene([&] { preview_->setOrientation(float(yaw), float(pitch)); });
        return ok();
    }
    if (kind == "areaGesture" || kind == "handle") {
        const double x = input["x"].toDouble(), y = input["y"].toDouble(), w = input["width"].toDouble(), h = input["height"].toDouble();
        const std::string phase = input.getStr("phase");
        if (!input["x"].isNumber() || !input["y"].isNumber() || !input["width"].isNumber() || !input["height"].isNumber() ||
            !finite({x, y, w, h}) || w < 2 || h < 2 || w > 20000 || h > 20000) throw std::runtime_error("Invalid move coordinates");
        if(kind=="areaGesture"){
            if(!pickingArea_ || input.getStr("token")!=scenePickerToken_)return ok();
            if(phase=="down")updateAreaPick(0,x,y,w,h);
            else if(phase=="drag" || phase=="up"){
                if(areaOrigin_)updateAreaPick(phase=="up"?2:1,x,y,w,h);
            }else throw std::runtime_error("Invalid area gesture phase");
            return ok();
        }
        if (phase == "down") { result.set("hit", Json::fromBool(moveBegin(x, y, w, h))); return result; }
        if (phase == "drag") { moveUpdate(x, y, w, h, input["invertSnap"].boolean(false)); return ok(); }
        if (phase == "up") { moveEnd(); return ok(); }
        throw std::runtime_error("Invalid move phase");
    }
    if (kind == "hover") {
        // Hierarchy row hover highlights the object in the Scene.
        const std::string id = input["id"].isString() ? input["id"].str() : "";
        if (id.size() > 256) throw std::runtime_error("Invalid hover id");
        hoverId_ = id;
        return ok();
    }
    if (kind == "frameAll") { frameAll(); return ok(); }
    if (kind == "camera") {
        // Camera bookmarks: read the Scene camera, or tween to a stored one.
        const auto& set = input["set"];
        if (set.isObject()) {
            const double x = set["x"].toDouble(), y = set["y"].toDouble(), z = set["z"].toDouble(), dist = set["distance"].toDouble(),
                         yaw = set["yaw"].toDouble(), pitch = set["pitch"].toDouble();
            for (double v : {x, y, z, dist, yaw, pitch}) if (!std::isfinite(v) || std::abs(v) > 1e6) throw std::runtime_error("Invalid camera");
            const double fov = set["fov"].toDouble();
            if (set.has("fov") && (!set["fov"].isNumber() || !std::isfinite(fov) || fov <= 0 || fov >= 3.141592653589793))
                throw std::runtime_error("Invalid camera field of view");
            onScene([&] {
                if (set.has("fov")) preview_->setFieldOfView(float(fov));
                preview_->setOrthographic(set.getBool("ortho"));
                preview_->tweenCamera({float(x), float(y), float(z)}, float(std::clamp(dist, 0.5, 100000.0)), float(yaw), float(pitch));
            });
        }
        const auto cam = onScene([&] { return preview_->cameraState(); });
        result.set("x", Json::number(double(cam.target.x), 3)); result.set("y", Json::number(double(cam.target.y), 3));
        result.set("z", Json::number(double(cam.target.z), 3)); result.set("distance", Json::number(double(cam.distance), 3));
        result.set("yaw", Json::number(double(cam.yaw), 5)); result.set("pitch", Json::number(double(cam.pitch), 5));
        result.set("ortho", Json::fromBool(cam.ortho));
        result.set("fov", Json::number(double(cam.fov), 9));
        return result;
    }
    if (kind == "tool") {
        // Scene toolbar: tool, Global/Local, snapping, gizmo visibility.
        static const char* names[4] = {"view", "move", "rotate", "scale"};
        const std::string t = input.getStr("tool");
        const auto next=natureLayers_.patched(input,false);
        if(next!=natureLayers_)nextNatureSample_=0;
        natureLayers_=next;
        for(int i=0;i<4;++i)if(t==names[i])setTool(i);
        onScene([&] {
            if (realBool("local")) preview_->setLocalSpace(input["local"].boolean());
            preview_->setNatureLayers(natureLayers_);
            if (realBool("worldAxes")) preview_->setWorldAxes(input["worldAxes"].boolean());
            if (realBool("objectBounds")) preview_->setObjectBounds(input["objectBounds"].boolean());
            if (realBool("selectionBox")) preview_->setSelectionBox(input["selectionBox"].boolean());
            if (realBool("gizmos")) preview_->setGizmosVisible(input["gizmos"].boolean());
        });
        if (realBool("surface")) surfaceSnap_ = input["surface"].boolean();
        if (realBool("snap"))
            onScene([&] { preview_->setSnap(input["snap"].boolean(), float(input["snapMove"].toDouble(0)),
                              float(input["snapRotate"].toDouble(0)), float(input["snapScale"].toDouble(0))); });
        result.set("tool", Json::string(names[int(onScene([&] { return preview_->transformTool(); }))]));
        return ok();
    }
    if (kind == "projection" && realBool("ortho")) { onScene([&] { preview_->setOrthographic(input["ortho"].boolean()); }); return ok(); }
    if (kind == "zoom" && input["amount"].isNumber()) {
        const double wheel = input["amount"].toDouble();
        if (!std::isfinite(wheel) || std::abs(wheel) > 1000) throw std::runtime_error("Invalid zoom delta");
        zoom(wheel);
        return ok();
    }
    if (kind == "pick" || kind == "placeAsset") {
        const double x = input["x"].toDouble(), y = input["y"].toDouble(), w = input["width"].toDouble(), h = input["height"].toDouble();
        if (!input["x"].isNumber() || !input["y"].isNumber() || !input["width"].isNumber() || !input["height"].isNumber() ||
            !finite({x, y, w, h}) || w < 2 || h < 2 || w > 20000 || h > 20000 || x < 0 || y < 0 || x > w || y > h)
            throw std::runtime_error("Invalid pick coordinates");
        if (kind=="placeAsset") {
            // A resolved in-window Assets drag uses the same scene placement
            // and document validation as a native file drop on the GPU view.
            const auto path=input.getStr("asset");
            if(projectLoading_ || !session_ || session_->workspace().project.dir.empty() ||
               input.getStr("projectPath")!=session_->workspace().project.dir ||
               path.empty() || path.size()>1024 || path.rfind("content/",0)!=0)
                throw std::runtime_error("Invalid project asset drop");
            result.set("ok",Json::fromBool(placeAsset(path,x,y,w,h)));
            return result;
        }
        if (input.has("roadToken")) {
            if (pickingRoad_ && input.getStr("roadToken")==scenePickerToken_)
                roadPick(x,y,w,h,input.getBool("chain"));
        } else if (!pickingRoad_) select(x, y, w, h, "replace");
        return ok();
    }
    throw std::runtime_error("Unsupported viewport input");
}
void StudioHost::clearPlayReviews() {
    playReview_ = Json();
    agentPlayReview_ = Json();
}

Json StudioHost::localPlayOperation(const std::string& method, const Json& params, Json& reviewSlot) {
    if(method=="studio.gameAiDataset"){
        const auto& project=session_->workspace().project.dir;
        if(!game_||project.empty()||params.getStr("expectedProject")!=project||
           game_->launchPlan().project!=project||!params["epoch"].isString()||
           !params["expectedTick"].isNumber())
            throw std::runtime_error("AI dataset project or request changed");
        const auto tick=params["expectedTick"].toDouble();
        if(!(tick>=0&&tick<=4294967295.0)||std::floor(tick)!=tick)
            throw std::runtime_error("Invalid AI dataset tick");
        return game_->aiDataset(params.getStr("epoch"),static_cast<uint32_t>(tick));
    }
    if (method == "studio.gameProfile") {
        const auto& project=session_->workspace().project.dir;
        if(project.empty()||params.getStr("expectedProject")!=project)
            throw std::runtime_error("Simulation Profiler project changed");
        const auto action=params.getStr("action");
        if(action!="status"&&action!="start"&&action!="stop")throw std::runtime_error("Invalid profiler action");
        uint32_t steps=0;
        if(action=="start"){
            const auto n=params["steps"].toDouble();
            if(!params["steps"].isNumber()||!(n>=1&&n<=120)||double(int(n))!=n)
                throw std::runtime_error("Invalid profile capture size");
            steps=uint32_t(n);
        }
        if(game_)return game_->profile(action,steps);
        if(action!="status")throw std::runtime_error("No local match is running");
        Json out=Json::object();out.set("available",Json::fromBool(false));
        out.set("epoch",Json::string("0"));out.set("reason",Json::string("No local match is running"));return out;
    }
    if (method == "studio.deviceTelemetry") {   // Device Telemetry window / studio_device_telemetry (docs/device-telemetry.md)
        const auto& project=session_->workspace().project.dir;
        if(project.empty()||params.getStr("expectedProject")!=project)
            throw std::runtime_error("Device Telemetry project changed");
        std::string gameJson;
        {
            std::ifstream in(std::filesystem::path(project)/"game.json",std::ios::binary);
            if(in)gameJson.assign(std::istreambuf_iterator<char>(in),std::istreambuf_iterator<char>());
        }
        return deviceTelemetry_.handle(params,gameJson);
    }
    if (method == "studio.computeProfile") {
        const auto& project=session_->workspace().project.dir;
        if(project.empty()||params.getStr("expectedProject")!=project)
            throw std::runtime_error("Compute Profiler project changed");
        const auto action=params.getStr("action");
        if(action!="status"&&action!="mode"&&action!="capture"&&action!="stop")throw std::runtime_error("Invalid compute profiler action");
        uint32_t frames=0;
        if(action=="capture"){
            const auto n=params["frames"].toDouble();
            if(!params["frames"].isNumber()||!(n>=1&&n<=600)||double(int(n))!=n)throw std::runtime_error("Invalid compute capture size");
            frames=uint32_t(n);
        }
        if(game_)return game_->computeProfile(action,params.getStr("twin"),params.getStr("mode"),frames);
        if(action!="status")throw std::runtime_error("No local match is running");
        Json out=compute::computeReportJson(nullptr);
        out.set("epoch",Json::string("0"));out.set("controllable",Json::fromBool(false));
        out.set("reason",Json::string("No local match is running"));return out;
    }
    if (method == "studio.gameRegions") {
        const auto& project=session_->workspace().project.dir;
        if(project.empty()||params.getStr("expectedProject")!=project)
            throw std::runtime_error("World Explorer project changed; refresh the panel");
        if(game_)return game_->regions();
        Json out=Json::object();
        out.set("active",Json::fromBool(false));out.set("available",Json::fromBool(false));
        out.set("epoch",Json::string("0"));out.set("tick",Json::number(int64_t(0)));
        out.set("reason",Json::string("No local match is running"));return out;
    }
    if(method=="studio.gameEdit"){
        const auto& project=session_->workspace().project.dir;
        if(project.empty()||params.getStr("expectedProject")!=project)
            throw std::runtime_error("Runtime edit project changed");
        if(!game_)throw std::runtime_error("No local game running");
        return game_->editRuntime(params);
    }
    if (method == "studio.gameSelectEntity" || method == "studio.gameEntities" || method == "studio.gameInspect") {
        // Older clients omit expectedProject. Entity Debugger always sends it.
        if(params.has("expectedProject")&&(session_->workspace().project.dir.empty()||
            params.getStr("expectedProject")!=session_->workspace().project.dir))
            throw std::runtime_error("Runtime inspection project changed");
        if(method=="studio.gameSelectEntity"){
            if(!game_ || !params.has("expectedProject"))throw std::runtime_error("Select an entity in an open game");
            game_->selectEntity(params.getStr("epoch"),params.getStr("ref"),params.getStr("mode","replace"));
            if (params.getBool("focus")) focusLiveSelection();
            return gameState();
        }
        if (method == "studio.gameEntities") {
            if (!params["offset"].isNumber() || !params["limit"].isNumber() || !params["query"].isString() ||
                params["offset"].toDouble() < 0 || params["offset"].toDouble() > 10000000 ||
                params["limit"].toDouble() < 1 || params["limit"].toDouble() > 100) throw std::runtime_error("Invalid runtime page");
            const auto offset = int(params["offset"].integer()), limit = int(params["limit"].integer());
            StudioRuntimeInspect::GroupQuery group;
            if(params.has("group")){
                group.config=studioHierarchyConfig(session_->workspace().project.manifest);
                const int index=params.getInt("group",-1);
                if(index<0 || size_t(index)>=group.config.groupings.size() || !params["path"].isArray())
                    throw std::runtime_error("Unknown live hierarchy group");
                group.keys=group.config.groupings[size_t(index)].by;
                if(group.keys==std::vector<std::string>{"parent"}){
                    if(params["path"].size())throw std::runtime_error("Invalid nesting path");
                    if(params.has("collapsed") && !params["collapsed"].isArray())throw std::runtime_error("Invalid collapsed entities");
                    for(const auto& value:params["collapsed"].items()){
                        uint64_t ref=0;
                        const auto text=value.str();
                        auto [end,error]=std::from_chars(text.data(),text.data()+text.size(),ref);
                        if(error!=std::errc{} || end!=text.data()+text.size() || !ref)throw std::runtime_error("Invalid collapsed entity");
                        group.collapsed.insert(ref);
                    }
                }
                if(params["path"].size()>group.keys.size())throw std::runtime_error("Invalid live hierarchy depth");
                for(const auto& part:params["path"].items()){
                    if(!part.isString())throw std::runtime_error("Invalid live hierarchy path");
                    group.path.push_back(part.str());
                }
            }
            if (game_) return game_->entities(offset, limit, params.getStr("query"),group);
            StudioRuntimeInspect empty;
            return empty.entities(nullptr, "0", offset, limit, params.getStr("query"));
        }
        if (!game_) throw std::runtime_error("No game is running");
        if(params.has("traceAction")&&(!params["traceAction"].isString()||
            session_->workspace().project.dir.empty()||
            params.getStr("expectedProject")!=session_->workspace().project.dir||
            game_->launchPlan().project!=session_->workspace().project.dir))
            throw std::runtime_error("AI trace project changed or invalid request");
        const bool hasBreak=params.has("breakDefinition")||params.has("breakHash")||params.has("breakKind")||params.has("breakId");
        const auto traceAction=params.getStr("traceAction");
        if(hasBreak!=(traceAction=="break"))throw std::runtime_error("Incomplete or unexpected AI breakpoint configuration");
        Json breakpoint;
        if(hasBreak){
            if(!params.has("breakDefinition")||!params.has("breakHash")||!params.has("breakKind")||!params.has("breakId"))
                throw std::runtime_error("Incomplete AI breakpoint configuration");
            breakpoint=Json::object();
            breakpoint.set("definition",params["breakDefinition"]);breakpoint.set("definitionHash",params["breakHash"]);
            breakpoint.set("kind",params["breakKind"]);breakpoint.set("id",params["breakId"]);
        }
        return game_->inspect(params.getStr("epoch"), params.getStr("ref"),traceAction,breakpoint);
    }
    if(method=="studio.previewPlayChanges"){
        reviewSlot=Json();
        if(!game_||!game_->canReview(session_->workspace()))
            throw std::runtime_error("Pause a local saved-map session with unchanged source before reviewing changes");
        if(params.getStr("expectedProject")!=session_->workspace().project.dir)
            throw std::runtime_error("Play review project changed");
        for(const char* flag:{"positions","amounts","removeDead"})
            if(params[flag].type()!=Json::Type::Bool)throw std::runtime_error("Invalid play review options");
        const auto states=game_->mapEntityStates();
        Json p=Json::object(),r=Json::object();
        if(states.has("spawn")) {
            if(!params.getBool("actorSpawn") || params.getBool("positions") ||
               params.getBool("amounts") || params.getBool("removeDead"))
                throw std::runtime_error("Choose only the local player spawn for an actor map");
            p.set("actorSpawn",states["spawn"]);
        } else if(params.getBool("actorSpawn")) {
            throw std::runtime_error("Spawn review requires an actor map");
        }
        p.set("entities",states["entities"]);p.set("positions",params["positions"]);
        p.set("amounts",params["amounts"]);p.set("removeDead",params["removeDead"]);p.set("dryRun",Json::fromBool(true));
        r.set("id",Json::number(int64_t(0)));
        r.set("method",Json::string("studio.keepPlayChanges"));r.set("params",p);
        const auto preview=session_->dispatch(r);
        if(preview.has("error"))throw std::runtime_error(preview.getStr("error"));
        const auto token=editor::net::randomToken();
        reviewSlot.set("token",Json::string(token));reviewSlot.set("epoch",game_->state()["epoch"]);
        reviewSlot.set("states",states);p.erase("dryRun");reviewSlot.set("params",p);
        auto out=preview["result"];out.set("token",Json::string(token));out.set("tick",states["tick"]);return out;
    }
    if (method == "studio.keepPlayChanges") {
        if (params.getStr("token").empty() || params.getStr("token") != reviewSlot.getStr("token"))
            throw std::runtime_error("Play review expired; capture a new preview");
        const auto review = std::move(reviewSlot);
        reviewSlot = Json();
        if (!game_ || !game_->canReview(session_->workspace()) ||
            params.getStr("expectedProject") != session_->workspace().project.dir ||
            game_->state()["epoch"] != review["epoch"] || game_->mapEntityStates() != review["states"])
            throw std::runtime_error("Play review expired; capture a new preview");
        Json request = Json::object();
        request.set("id", Json::number(int64_t(0)));
        request.set("method", Json::string("studio.keepPlayChanges"));
        request.set("params", review["params"]);
        const auto reply = session_->dispatch(request);
        if (reply.has("error")) throw std::runtime_error(reply.getStr("error"));
        clearPlayReviews();
        return reply["result"];
    }
    throw std::invalid_argument("Unknown local Studio play operation");
}

// Methods the host answers itself (windows, native views, game, dialogs). False: StudioSession's.
void StudioHost::closeSceneMarkup() {
    sceneMarkupDrawing_.clear();
    markupFreshRecheck_.cancelCapture("scene");
    if(!sceneMarkup_)return;
    const auto pending=sceneMarkup_->readback;
    sceneMarkup_.reset();
    if(preview_&&pending)onScene([&]{preview_->cancelMarkupMapCapture(pending);});
}
void StudioHost::pollSceneMarkup() {
    if(!sceneMarkup_)return;
    if(projectLoading_||!session_||!preview_||session_->sceneDocument()!=sceneMarkup_->document) {
        sceneMarkupError_="Scene document changed; MARKUP closed.";
        closeSceneMarkup();return;
    }
    const auto now=platform_.now();
    if(now>=sceneMarkup_->leaseDeadline) {
        sceneMarkupError_="Scene MARKUP lease expired.";closeSceneMarkup();return;
    }
    if(sceneMarkup_->frame) {
#if !defined(NDEBUG)
        auto& frame=*sceneMarkup_->frame;
        if(frame.ownership) {
            if(now>=sceneMarkup_->acquisitionDeadline)frame.ownership.reset();
            else if(frame.ownership->ready()) {
                auto pixels=frame.ownership->take(frame.image.key,markup::PixelOwnerDomain::AuthoredScene);
                frame.ownership.reset();
                if(pixels&&markup::validPixelOwnership(*pixels,frame.image.key,markup::PixelOwnerDomain::AuthoredScene)&&
                   std::all_of(pixels->owners.begin(),pixels->owners.end(),[&](const auto& owner){
                       return owner.world==frame.document.epoch&&frame.owners.resolve(owner.entity)!=nullptr;
                   }))sceneMarkup_->ownership=std::move(*pixels);
            }
        }
#endif
        return;
    }
    const auto& pending=sceneMarkup_->readback;
    if(pending&&pending->ready()) {
        auto frame=pending->take(sceneMarkup_->document);
        if(!frame){sceneMarkupError_="Scene capture failed or became stale.";closeSceneMarkup();return;}
        sceneMarkup_->frame=std::move(*frame);return;
    }
    if(now>=sceneMarkup_->acquisitionDeadline) {
        sceneMarkupError_="Scene MARKUP capture timed out.";closeSceneMarkup();
    }
}
std::string StudioHost::saveFreshMarkupReceipt(StudioPreviewWebOwners::View sender,bool focused,
    const std::string& surface,const GameMarkupPreview& preview,markup::FrameKey key,const std::string& captureId) {
    const auto project=session_->workspace().project.dir;
    auto intent=markupFreshRecheck_.take(sender,focused,project,surface,preview.lease,preview.id,key,platform_.now());
    if(!intent)return "Reviewed feedback saved locally.";
    try{
        auto history=localMarkupHistory(project);
        const auto original=history.load(intent->feedback);
        const auto candidate=history.load(captureId);
        if(original.surface!=surface||candidate.surface!=surface||!candidate.finalPng.empty()||
           captureId==intent->feedback)throw std::runtime_error("MARKUP fresh capture scope changed");
        StudioMarkupAgentJournal(localMarkupAgentDirectory(project)).recordFreshCapture(intent->run,intent->feedback,{captureId,key});
        return "Reviewed feedback saved with native post-exit capture receipt. Open MARKUP History and refresh; verdict is still pending.";
    }catch(...){
        return "Reviewed feedback saved, but native capture receipt could not be recorded. Re-arm and capture again, or use manual archive review.";
    }
}
Json StudioHost::sceneMarkupCommand(const Json& params,StudioPreviewWebOwners::View sender,bool senderFocused) {
    if(projectLoading_||!session_)throw std::runtime_error("Scene is loading");
    pollSceneMarkup();
    const auto action=params.getStr("action");
    Json result=Json::object();
    const auto inactive=[&] {
        result.set("active",Json::fromBool(false));
        result.set("ready",Json::fromBool(false));
        result.set("error",Json::string(sceneMarkupError_));
        return result;
    };
    if(action=="start") {
        if(sceneMarkup_)throw std::runtime_error("Scene MARKUP already active");
        if(!sameDocumentScope(params["document"],session_->graphDocumentScope())||
           params.getStr("expectedProject")!=session_->workspace().project.dir||
           params.getStr("expectedEpoch")!=session_->graphDocumentScope().getStr("epoch"))
            throw std::runtime_error("Scene document changed");
        if(!preview_||!placement_.visible||!platform_.surfaceDrawable(StudioSurface::Scene)||
           !readyEmitted_||session_->agentScreenshotPending()||agentShot_||
           sceneCaptureActive()||mouse_.active||!splineDrag_.empty()||wpDrag_.active)
            throw std::runtime_error("Show a ready Scene viewport and finish the active edit or capture first");
        cancelScenePointer();
        if(!sameDocumentScope(params["document"],session_->graphDocumentScope()))
            throw std::runtime_error("Scene document changed during capture admission");
        const auto document=session_->sceneDocument();
        const auto& map=session_->workspace().map;
        auto selection=SceneMarkupSelection::collect(session_->selectedObjectIds(),
            [&](const std::string& uid){return map.findEntity(uid)>=0;});
        const int w=placement_.pixelsW,h=placement_.pixelsH;
        if(w<2||h<2)throw std::runtime_error("Scene viewport unavailable");
        const auto [width,height]=editor::SceneScreenshotOptions::boundedViewportSize(w,h);
        auto pending=std::make_shared<SceneMarkupReadback>(document,width,height);
        if(!onScene([&]{return preview_->requestMarkupMapCapture(document,width,height,pending);}))
            throw std::runtime_error("Scene capture slot busy or unavailable");
        const double now=platform_.now();
        sceneMarkup_=SceneMarkupSession{document,std::to_string(++sceneMarkupSerial_),now+5,now+15,pending,{},{},std::move(selection)};
        sceneMarkupError_.clear();
        if(!panelInputProfileLoaded_){
            panelInputProfileLoaded_=true;
            if(!loadPanelInputProfile(panelInputOwners_))platform_.log("Invalid Studio panel input profile; using defaults");
        }
        sceneMarkupDrawing_.start(sender,sceneMarkup_->lease,panelInputOwners_.profile());
        (void)markupFreshRecheck_.begin(sender,senderFocused,session_->workspace().project.dir,"scene",sceneMarkup_->lease,now);
    } else {
        const auto lease=params.getStr("lease");
        if(!sceneMarkup_||lease.empty()||lease!=sceneMarkup_->lease) {
            if(action=="status"||action=="close")return inactive();
            throw std::runtime_error("Scene MARKUP lease changed");
        }
        if(!sameDocumentScope(params["document"],session_->graphDocumentScope())) {
            sceneMarkupError_="Scene document changed; MARKUP closed.";closeSceneMarkup();return inactive();
        }
        if(action=="close"){closeSceneMarkup();return inactive();}
        sceneMarkup_->leaseDeadline=platform_.now()+15;
        if(action!="status") {
            if(!sceneMarkup_->frame)throw std::runtime_error("Scene MARKUP frame not ready");
            const auto& frame=*sceneMarkup_->frame;
            auto& cache=sceneMarkup_->preview;
            if(action=="drawingInput"){
                if(params.getStr("expectedProject")!=session_->workspace().project.dir)
                    throw std::runtime_error("MARKUP drawing project changed");
                result=sceneMarkupDrawing_.handle(sender,senderFocused,lease,frame.image.key,params);
            }else if(action=="frame"||action=="preview") {
                std::vector<markup::Stroke> strokes;
                std::optional<StudioMarkupDraft> draft;
                if(action=="preview") {
                    cache.reset();draft=studioMarkupDraft(frame.image,params["draft"]);
                    strokes=draft->annotation.strokes;
                }
                auto image=markup::attachmentImage(frame.image.key,frame.image.rgba,strokes,1280);
                if(!image)throw std::runtime_error("Scene MARKUP image conversion failed");
                if(draft)markup::applyRedactions(*image,draft->redactions.rects());
                auto png=encodePng(image->rgba,image->width,image->height);
                if(png.empty()||png.size()>8u*1024u*1024u)throw std::runtime_error("Scene MARKUP image limit exceeded");
                result.set("image",Json::string("data:image/png;base64,"+editor::base64Encode(png)));
                result.set("width",Json::number(int64_t(image->width)));
                result.set("height",Json::number(int64_t(image->height)));
                if(draft) {
                    const auto text=markup::agentClipboardText(draft->annotation,{frame.image.key,std::nullopt,{}});
                    if(!text)throw std::runtime_error("Scene MARKUP export rejected");
                    std::ostringstream context;context.imbue(std::locale::classic());
                    context<<"Studio Scene View (offscreen authoring capture; not a simulation tick)\n"
                           <<"Document revision: "<<frame.document.revision<<"\n"
                           <<"Camera eye: "<<frame.camera.eye[0]<<","<<frame.camera.eye[1]<<","<<frame.camera.eye[2]
                           <<" target: "<<frame.camera.target[0]<<","<<frame.camera.target[1]<<","<<frame.camera.target[2]
                           <<" fovY(rad): "<<frame.camera.fovY<<" orthographic: "<<frame.camera.ortho
                           <<" near/far: "<<frame.camera.nearPlane<<"/"<<frame.camera.farPlane<<"\n";
                    context<<"Authored selection at capture request (not pixel ownership):";
                    if(sceneMarkup_->selection.ids.empty())context<<" none verified";
                    for(const auto& id:sceneMarkup_->selection.ids)context<<" "<<id;
                    context<<"\n";
                    if(sceneMarkup_->selection.omitted)
                        context<<"Selection entries omitted: "<<sceneMarkup_->selection.omitted<<"\n";
                    bool ownershipReported=false;
#if !defined(NDEBUG)
                    if(sceneMarkup_->ownership) {
                        const auto& pixels=*sceneMarkup_->ownership;
                        std::uint64_t budget=64000000;
                        std::ostringstream regions;regions.imbue(std::locale::classic());
                        regions<<"Authored model opaque ownership (main depth agreement; not overlays, HUD, transparency or equal-depth attribution):\n";
                        std::size_t emitted=0;
                        bool valid=true;
                        for(std::size_t i=0;i<draft->annotation.strokes.size();++i) {
                            const auto report=markup::inspectPixelRegion(pixels,frame.image.key,
                                draft->annotation.strokes[i],budget,markup::PixelOwnerDomain::AuthoredScene);
                            if(!report){valid=false;break;}
                            regions<<"Region "<<i+1<<": ";
                            if(report->budgetExceeded||report->invalidToken){regions<<"unavailable\n";continue;}
                            using Shape=markup::RegionPixelReport::Shape;
                            const char* shape=report->shape==Shape::Polygon?"closed freehand":
                                report->shape==Shape::ArrowTip?"arrow tip":
                                report->shape==Shape::Ellipse?"ellipse":
                                report->shape==Shape::OpenPenBounds?"open pen bounds":"rectangle";
                            regions<<shape<<", samples="<<report->pixels<<" unresolved="<<report->unresolved
                                   <<" non-authored="<<report->nonEcs<<"\n";
                            std::size_t count=0;
                            for(const auto& hit:report->hits) {
                                if(count>=32||emitted>=128){regions<<"  owner list truncated\n";break;}
                                const auto* id=frame.owners.resolve(hit.owner.entity);
                                if(!id||hit.owner.world!=frame.document.epoch){valid=false;break;}
                                regions<<"  object="<<*id<<" pixels="<<hit.pixels<<"\n";
                                ++count;++emitted;
                            }
                            if(!valid)break;
                        }
                        if(valid){context<<regions.str();ownershipReported=true;}
                    }
#endif
                    if(!ownershipReported)context<<"Marked-pixel ownership: unavailable.\n";
                    context<<"Runtime ECS/LivePatch target: unavailable.\n";
                    auto scrubbed=markup::scrubText(context.str()+*text,draft->redactions.terms());
                    const auto id=std::to_string(++gameMarkupPreviewSerial_);
                    result.set("previewId",Json::string(id));result.set("text",Json::string(scrubbed));
                    cache=GameMarkupPreview{lease,id,std::move(scrubbed),std::move(png)};
                    (void)markupFreshRecheck_.preview(sender,senderFocused,session_->workspace().project.dir,"scene",lease,id,frame.image.key,platform_.now());
                }
            } else if(action=="historyList"||action=="historyOpen"||action=="historyDelete") {
                result=markupHistoryRead(session_->workspace().project.dir,params);
            } else if(action=="historySave"||action=="copyText"||action=="copyImage") {
                if(!cache||cache->lease!=lease||cache->id!=params.getStr("previewId"))
                    throw std::runtime_error("Prepare and review a new Scene MARKUP preview first");
                if(action=="historySave"){
                    auto history=localMarkupHistory(session_->workspace().project.dir);
                    const auto captureId=history.save({"scene",cache->text,cache->png});
                    result.set("historyId",Json::string(captureId));
                    result.set("message",Json::string(saveFreshMarkupReceipt(sender,senderFocused,"scene",*cache,frame.image.key,captureId)));
                } else if(action=="copyText") {
                    platform::setClipboardText(cache->text);
                    result.set("message",Json::string("Text clipboard write requested. Select the preview text if unavailable."));
                } else {
#if !defined(NDEBUG)
                    if(!platform::setClipboardPng(std::vector<uint8_t>(cache->png.begin(),cache->png.end())))
                        throw std::runtime_error("Image clipboard unavailable on this host");
                    result.set("message",Json::string("Annotated image copied."));
#else
                    throw std::runtime_error("Image clipboard requires a Debug Studio host.");
#endif
                }
            } else throw std::runtime_error("Unknown Scene MARKUP operation");
        }
    }
    result.set("active",Json::fromBool(true));
    result.set("ready",Json::fromBool(sceneMarkup_->frame.has_value()));
    result.set("lease",Json::string(sceneMarkup_->lease));
    if(const auto& frame=sceneMarkup_->frame) {
        result.set("epoch",Json::string(std::to_string(frame->image.key.epoch)));
        result.set("serial",Json::string(std::to_string(frame->image.key.serial)));
        result.set("revision",Json::string(std::to_string(frame->document.revision)));
    }
    return result;
}

bool StudioHost::handleHostMethod(const Json& req,StudioPreviewWebOwners::View sender,bool senderFocused) {
    const std::string method = req.getStr("method");
    const bool hasId = req["id"].isNumber();
    const Json& params = req["params"];
    auto answer = [&](auto&& body) {
        Json reply = Json::object();
        reply.set("id", req["id"]);
        try { reply.set("result", body()); }
        catch (const std::exception& e) { reply.set("error", Json::string(e.what())); }
        sendReply(reply);
        return true;
    };
    if(method=="studio.collabFollow")return answer([&]{return collabFollow(params);});
    if(method=="studio.sceneInput.get")return answer([&]{
        auto result=navigationInputSettings(sceneNavigation_.keyboardBindings(),sceneNavigation_.deviceBindings());
        const auto& c=sceneInputGeneration_.counters();
        Json diagnostics=Json::object();
        auto count=[&](const char* key,uint64_t value){diagnostics.set(key,Json::string(std::to_string(value)));};
        count("acquired",c.acquired);count("retired",c.retired);count("accepted",c.accepted);
        count("rejected",c.rejected);count("ownerConflicts",c.ownerConflicts);count("stale",c.stale);
        count("reordered",c.reordered);count("unavailable",c.unavailable);count("malformed",c.malformed);
        count("overflows",c.overflows);count("recovered",c.recovered);
        count("heartbeats",c.heartbeats);count("watchdogExpirations",c.watchdogExpirations);
        diagnostics.set("active",Json::fromBool(sceneInputGeneration_.owner()!=0));
        result.set("captureDiagnostics",std::move(diagnostics));return result;
    });
    if(method=="studio.panelInput.get")return answer([&]{
        StudioPanelInputOwners probe;
        const bool valid=loadPanelInputProfile(probe);
        StudioPanelInput input;
        StudioPanelInput::Profile profile;
        if(valid){
            const auto path=panelInputProfilePath();std::error_code ec;
            if(fs::exists(path,ec)&&platform::enhanced_config::loadProfileFile(path,profile))input.applyKeyboardProfile(profile);
        }
        return panelInputSettings(input.keyboardBindings(),!valid);
    });
    if(method=="studio.panelInput.set")return answer([&]{
        const auto& keys=params["keys"];
        if(!keys.isArray()||(keys.size()!=4 && keys.size()!=StudioPanelInput::keyboardIds.size()))
            throw std::invalid_argument("Expected panel keyboard bindings");
        StudioPanelInput current;
        if(keys.size()==4)current.applyKeyboardProfile(panelInputOwners_.profile());
        auto selected=current.keyboardBindings();
        for(size_t i=0;i<keys.size();++i){
            const auto key=keys[i].isString()?StudioPanelInputOwners::domKey(keys[i].str()):platform::Key::Unknown;
            if(!StudioPanelInput::rebindable(key))throw std::invalid_argument("Unsupported panel key");
            selected[i]=key;
        }
        const auto profile=StudioPanelInput::keyboardProfile(selected);
        if(!panelInputOwners_.applyProfile(profile))throw std::invalid_argument("Panel keys must be distinct");
        gameMarkupDrawing_.setProfile(profile);sceneMarkupDrawing_.setProfile(profile);
        panelInputProfileLoaded_=true;
        if(!platform::enhanced_config::saveProfileFile(panelInputProfilePath(),profile))
            throw std::runtime_error("Could not save Studio panel input profile");
        return panelInputSettings(selected);
    });
    if(method=="studio.previewInput.get")return answer([&]{
        StudioPreviewInput input;
        const bool valid=loadPreviewInputProfile(input);
        return previewInputSettings(input,!valid);
    });
    if(method=="studio.previewInput.set")return answer([&]{
        // Only the trusted shell reaches handleHostMethod; package views are
        // admitted exclusively by handlePreviewBridge, never settings RPC.
        StudioPreviewInput input;
        const auto& keys=params["keys"];
        if(!keys.isArray()||keys.size()!=StudioPreviewInput::keyboardIds.size())
            throw std::invalid_argument("Expected all seven preview keys");
        auto selected=StudioPreviewInput::keyboardDefaults;
        for(size_t i=0;i<selected.size();++i){
            const auto name=keys[i].str();
            if(!keys[i].isString()||name.size()!=1||name[0]<'A'||name[0]>'Z')
                throw std::invalid_argument("Preview keys must be A-Z");
            selected[i]=platform::Key(int(platform::Key::A)+name[0]-'A');
        }
        // Old clients sending keyboard only preserve existing device settings.
        if(!loadPreviewInputProfile(input))platform_.log("Repairing invalid Studio navigation profile");
        auto devices=input.deviceBindings();
        if(params.has("devices")){
            const auto& dev=params["devices"];
            if(!dev.isObject())throw std::invalid_argument("Invalid navigation devices");
            for(const auto* name:{"swapMouse","swapSticks","swapTriggers"})
                if(dev[name].type()!=Json::Type::Bool)throw std::invalid_argument("Invalid navigation device swap");
            devices.swapMouse=dev.getBool("swapMouse");devices.swapSticks=dev.getBool("swapSticks");devices.swapTriggers=dev.getBool("swapTriggers");
            const auto& buttons=dev["padButtons"];
            if(!buttons.isArray()||buttons.size()!=devices.padButtons.size())throw std::invalid_argument("Expected three pad buttons");
            for(size_t i=0;i<devices.padButtons.size();++i){
                const double b=buttons[i].toDouble();
                if(!buttons[i].isNumber()||!std::isfinite(b)||std::floor(b)!=b||b<0||b>=int(platform::PadButton::Count))
                    throw std::invalid_argument("Invalid pad button");
                devices.padButtons[i]=int(b);
            }
        }
        const auto profile=StudioPreviewInput::navigationProfile(selected,devices);
        if(!devices.valid()||!input.applyNavigationProfile(profile))
            throw std::invalid_argument("Navigation keys and pad buttons must be distinct, and axis pairs compatible");
        if(!platform::enhanced_config::saveProfileFile(previewInputProfilePath(),profile))
            throw std::runtime_error("Could not save Studio preview input profile");
        // Apply to reopened previews and on next Studio process startup.
        // Never reinterpret queued physical presses in an existing context.
        return previewInputSettings(input);
    });
    if(method=="studio.previewPackage.openInstalled")return answer([&]{return openInstalledPreviewPackage(params);});
    if(method=="studio.animationRuntime")return answer([&]{
        auto& ws=session_->workspace();
        if(params.getStr("project")!=ws.project.dir)throw std::runtime_error("Play-test project changed");
        return ws.call(params.getStr("panel")=="rig"?"rig_runtime_status":"animation_runtime_status",Json::object());
    });
    if(method=="studio.animationEditorState")return answer([&]{
        const auto panel=params.getStr("panel");
        if((panel!="rig" && panel!="graph") || params.getStr("project")!=session_->workspace().project.dir)
            throw std::runtime_error("Animation editor scope changed");
        if(!params["graph"].isNull() && (!params["graph"].isObject() || params["graph"].dump().size()>256*1024))
            throw std::runtime_error("Invalid animation editor document");
        std::lock_guard lock(animationEditorMutex_);
        auto& state=animationEditors_[panel=="rig"?1:0];
        state=params;
        state.set("lifetime",Json::string(std::to_string(session_->workspace().projectLifetime())));
        return Json::object();
    });
    if (method == "studio.windowDrag" || method == "studio.windowZoom" ||
        method == "studio.windowMinimize" || method == "studio.windowResize") {
        try { (void)platform_.windowRequest(method, params); } catch (const std::exception&) {}
        return true;
    }
    if (method=="studio.uiAutomation") return answer([&] {
        // Only the latest editor_ui request is kept; an older or duplicate reply is ignored.
        const auto request=params["request"].toDouble(-1);
        if (request!=double(uiAutomationRequest_) || uiAutomationReport_.getBool("done",false)) return Json::parse(R"({"ok":false})");
        if (!params["controls"].isArray() || params["controls"].size()>512 || !params["applied"].isArray() || params["applied"].size()>32)
            throw std::invalid_argument("Invalid UI automation report");
        Json report=params;
        report.set("done",Json::fromBool(true));
        if (report.getStr("action")=="shader_graph_preview") shaderGraphReport_=report;
        uiAutomationReport_=std::move(report);
        return Json::parse(R"({"ok":true})");
    });
    if (method=="studio.panelInventory") return answer([&] {
        if (!params["windows"].isArray() || params["windows"].size()>512) throw std::invalid_argument("Invalid panel inventory");
        for (const auto& row:params["windows"].items())
            if (row.getStr("id").empty() || row.getStr("title").empty() || row.getStr("group").empty() ||
                row["open"].type()!=Json::Type::Bool) throw std::invalid_argument("Invalid panel");
        panelInventory_=Json::object();
        panelInventory_.set("windows",params["windows"]);
        return Json::parse(R"({"ok":true})");
    });
    if (method == "studio.webDiagnostic") {
        const std::string note = params.getStr("message");
        if (note.size() <= 1200) platform_.log("[studio-web] JS: " + note);
        return true; // diagnostics never touch Workspace or the filesystem
    }
    if(method=="studio.placementGhost") {
        const auto scope=session_->graphDocumentScope();
        try {
            if(scope.getStr("epoch")!=params.getStr("expectedDocumentEpoch") ||
               scope.getStr("revision")!=params.getStr("expectedDocumentRevision"))
                throw std::runtime_error("Map changed; refresh placement");
            auto& ws=session_->workspace();
            const auto patch=ws.call("overlay_placement_preview",params);
            if(patch.has("error"))throw std::runtime_error(patch.getStr("error"));
            if(!patch["rows"].size())throw std::runtime_error("Choose a structure on a planar map");
            auto ghost=std::make_shared<StudioPlacementGhost>(ws,patch,params.getStr("placeType"));
            auto reply=std::make_shared<Json>(Json::object());
            platform_.runInBackground([ghost,reply]{
                try {
                    const auto pixels=ghost->frame();
                    const auto png=encodePng(pixels,StudioPanelRenderTarget::Side,StudioPanelRenderTarget::Side);
                    if(png.empty())throw std::runtime_error("Placement model capture failed");
                    reply->set("url",Json::string("data:image/png;base64,"+editor::base64Encode(png)));
                } catch(const std::exception& e){reply->set("error",Json::string(e.what()));}
            },[this,alive=alive_,id=req["id"],scope,reply]{
                if(!*alive)return;
                if(!sameDocumentScope(scope,session_->graphDocumentScope()))sendError(id,"Map changed; refresh placement");
                else if(reply->has("error"))sendError(id,reply->getStr("error"));
                else {Json response=Json::object();response.set("id",id);response.set("result",*reply);sendReply(response);}
            });
        } catch(const std::exception& e){sendError(req["id"],e.what());}
        return true;
    }
    if(method=="studio.lightBakeJob")return answer([&]{return lightBakeJob(params);});
    if(method=="studio.lightBakeDisplay")return answer([&]{
        if(params.has("enabled")){
            if(params["enabled"].type()!=Json::Type::Bool)throw std::runtime_error("Expected baked lighting visibility");
            showSceneBake_=params.getBool("enabled");
            if(preview_)onScene([&]{preview_->setBakedSceneEnabled(showSceneBake_);});
            sendEvent("lightBake.displayChanged","");
        }
        Json out=preview_?onScene([&]{return preview_->bakedSceneStatus();}):Json::object();
        out.set("enabled",Json::fromBool(showSceneBake_));
        return out;
    });
    if(method=="studio.lightBakeAtlas" && hasId){
        const auto& ws=session_->workspace();
        const auto map=editor::lightBakeMapRel(ws);
        const auto epoch=params.getStr("expectedDocumentEpoch");
        if(projectLoading_ || map.empty() || epoch!=session_->graphDocumentScope().getStr("epoch")){
            sendError(req["id"],"Map changed. Reopen the atlas.");return true;
        }
        if(atlasPreviewBusy_){sendError(req["id"],"Another atlas page is loading.");return true;}
        auto reply=std::make_shared<Json>(Json::object());reply->set("id",req["id"]);
        atlasPreviewBusy_=true;
        platform_.runInBackground([project=ws.project.dir,map,params,reply]{
            try { reply->set("result",editor::lightBakeAtlasPreview(project,map,params)); }
            catch(const std::exception& e){reply->set("error",Json::string(e.what()));}
        },[this,alive=alive_,reply,epoch]{
            if(!*alive)return;
            atlasPreviewBusy_=false;
            if(epoch!=session_->graphDocumentScope().getStr("epoch"))sendError((*reply)["id"],"Map changed. Reopen the atlas.");
            else sendReply(*reply);
        });
        return true;
    }
    if(method=="studio.lightingPreview")return answer([&]{
        const auto& ws=session_->workspace();
        const auto epoch=session_->graphDocumentScope().getStr("epoch");
        if(ws.project.dir.empty() || epoch!=params.getStr("expectedDocumentEpoch"))
            throw std::runtime_error("Map changed; reopen Lighting");
        auto patch=studioMapLightingPatch(params);
        if(params.getStr("key")!="weather")throw std::runtime_error("Expected preview weather");
        const float time=float(patch["time"].toDouble()), clouds=float(patch["clouds"].toDouble()), storm=float(patch["storm"].toDouble());
        auto lights=std::make_unique<game::GameLights>();
        const auto block=ws.map.data.worldSpace?ws.map.toJson()["lighting"]:ws.map.data.extra["lighting"];
        lights->configure(ws.project.manifest["lighting"],block);
        lights->setPreview(true,time,clouds,storm);
        if(!weatherLights_ || weatherEpoch_!=epoch)weatherStart_=platform_.now();
        weatherLights_=std::move(lights);weatherEpoch_=epoch;
        weatherDay_.clouds=std::max(clouds,.85f*storm);
        return Json::object();
    });
    if(method=="studio.worldProcessGroupPivot")return answer([&]{
        Json result=Json::object();
        const auto selection=session_->selectedObjectIds();
        render::float3 centroid{};
        if(!worldprocess_edit::groupCentroid(session_->workspace().map,
                                             selection,centroid))
            throw std::runtime_error("Select at least two EVOLVE regions");
        if(selection!=wpPivotSelection_){
            wpPivotSelection_=selection;
            wpCustomPivot_=false;
        }
        const auto pivot=wpCustomPivot_?wpGroupPivot_:centroid;
        result.set("pivotXcm",Json::number(
            std::int64_t(std::llround(double(pivot.x)*100.))));
        result.set("pivotZcm",Json::number(
            std::int64_t(std::llround(double(pivot.z)*100.))));
        result.set("custom",Json::fromBool(wpCustomPivot_));
        return result;
    });
    if(method=="studio.worldProcessDiagnostics")return answer([&]{
        const auto cap=params.has("budget")?params["budget"].integer(-1):64;
        if(cap<0||cap>512||(params.has("budget")&&(!params["budget"].isNumber()||
            params["budget"].fx()!=Real::fromInt(cap))))
            throw std::invalid_argument("Diagnostic budget must be an integer 0..512");
        if(params.has("focus")&&params["focus"].type()!=Json::Type::String)
            throw std::invalid_argument("Diagnostic focus must be an entity reference string");
        if(game_)return game_->worldProcessDiagnostics(int(cap),params.getStr("focus"));
        Json out=Json::object();out.set("active",Json::fromBool(false));return out;
    });
    if(method=="studio.planetSceneBody")return answer([&]{return planetSceneBodyRequest(params);});
    if(method=="studio.playerStartPick" || method=="studio.areaPick" || method=="studio.roadPick")return answer([&]{
        const auto token=params.getStr("token");
        if(token.empty()||token.size()>128)throw std::runtime_error("Invalid Scene picker token");
        if(params.getBool("armed")){
            if(projectLoading_||!session_||!preview_||!placement_.visible||!platform_.surfaceDrawable(StudioSurface::Scene))
                throw std::runtime_error("Open the Scene view to pick map coordinates.");
            if(brushArmed()||session_->strokeActive()||mouse_.active||wpDrag_.active||forestPlantArm_.isObject()||
               onScene([&]{return preview_->caveGlobeRequested();}))throw std::runtime_error("Finish the active Scene tool first.");
            finishScenePick(Json::object());
            if(method=="studio.areaPick"){
                const auto& map=session_->workspace().map.data;
                if(map.planet()||map.worldSpace)throw std::runtime_error("Area drawing requires a flat grid map.");
                areaScope_=session_->graphDocumentScope();pickingArea_=true;
            }
            if(method=="studio.roadPick"){
                const auto& map=session_->workspace().map.data;
                const auto current = session_->graphDocumentScope();
                if (map.planet() || map.worldSpace || !sameDocumentScope(params["scope"],current))
                    throw std::runtime_error("Choose a current grid map to edit roads.");
                roadScope_=current;pickingRoad_=true;
                Json armed=Json::object();armed.set("token",Json::string(token));
                sendEventPayload("roadPick.armed",armed);
            }
            scenePickerToken_=token;
            if(pickingArea_ && htmlComposite_){
                Json armed=Json::object();armed.set("token",Json::string(token));
                sendEventPayload("area.armed",armed);
            }
        }else if(scenePickerToken_==token)finishScenePick(Json::object());
        return Json::object();
    });
    if(method=="studio.planetForestArm")return answer([&]{
        Json out=Json::object();forestPlantArm_=Json{};
        if(preview_)onScene([&]{preview_->setForestDragPreview(Json{});});
        if(!params.getBool("armed",false)&&preview_)onScene([&]{preview_->setForestSelection(Json{});});
        if(params.getBool("armed",false)){
            if(projectLoading_||!session_||!preview_||session_->strokeActive()||brushArmed())
                throw std::runtime_error("Finish the active Scene tool first");
            const auto& ws=session_->workspace();
            if(!ws.map.data.planet()||params.getStr("mapPath")!=ws.map.path||
               params.getStr("expectedRevision")!=std::to_string(ws.map.revision))
                throw std::runtime_error("Reload the current forest document");
            const auto action=params.getStr("action","plant");
            if(action!="plant"&&action!="pick"&&action!="move")throw std::runtime_error("Invalid forest Scene action");
            if(action!="pick"&&(!params["species"].isNumber()||params["species"].integer()<1||params["species"].integer()>1000000||
               params["species"].fx()!=Real::fromInt(params["species"].integer())))throw std::runtime_error("Invalid forest species");
            if(action=="plant"&&params.getStr("habit")!="tree"&&params.getStr("habit")!="shrub"&&params.getStr("habit")!="grass")
                throw std::runtime_error("Invalid planting habit");
            if(action=="move"&&(!params["key"].isNumber()||params["key"].integer()<1||params["key"].integer()>1000000000||
               params["key"].fx()!=Real::fromInt(params["key"].integer())))throw std::runtime_error("Invalid plant key");
            if(wpLiveOptions_.live&&wpLiveOptions_.forest)throw std::runtime_error("Disable live forest before authoring");
            if(mouse_.active||wpDrag_.active)throw std::runtime_error("Finish the active Scene gesture first");
            const auto sceneBody=worldProcessSceneBody();if(sceneBody.empty())throw std::runtime_error("Wait for a current planetary Scene");
            finishScenePick(Json::object());
            forestPlantArm_=params;forestPlantArm_.set("project",Json::string(ws.project.dir));forestPlantArm_.set("sceneBody",Json::string(sceneBody));
        }
        out.set("armed",Json::fromBool(forestPlantArm_.isObject()));return out;
    });
    if (method=="studio.physisNature") return answer([&] {
        const auto& ws=session_->workspace();
        const auto epoch=session_->graphDocumentScope().getStr("epoch");
        if (projectLoading_ || epoch.empty() || ws.project.dir.empty() ||
            params.getStr("expectedProject")!=ws.project.dir || params.getStr("expectedDocumentEpoch")!=epoch)
            throw std::runtime_error("Map changed. Reopen the PHYSIS panel.");
        if (naturePreview_ && (naturePreview_->epoch!=epoch || naturePreview_->revision!=ws.map.revision))
            naturePreview_.reset();
        const auto action=params.getStr("action");
        if (action=="reset" || action=="grid") {
            if (ws.map.data.planet()) throw std::runtime_error("Nature preview requires a terrain map.");
            auto settings=naturePreview_?naturePreview_->preview.settings:editor::PhysisNaturePreviewSettings{};
            if (action=="grid") {
                if (!naturePreview_) throw std::runtime_error("Create the map preview first.");
                const auto& size=params["cellMeters"];
                const auto& humidity=params["humidity"];
                const double meters=size.toDouble(), fraction=humidity.toDouble();
                if (!size.isNumber() || !std::isfinite(meters) || meters!=std::floor(meters) ||
                    meters<0 || meters>64 || !humidity.isNumber() || !std::isfinite(fraction) ||
                    fraction<0 || fraction>1)
                    throw std::runtime_error("Choose a cell size of 1–64 m or the map grid, and humidity from 0 to 100%.");
                if (meters==0 && !naturePreview_->preview.hasAuthoredGrid())
                    throw std::runtime_error("The current map has no enabled PHYSIS grid.");
                if (params.has("shoreSand")) {
                    const auto& value=params["shoreSand"];
                    const double sand=value.toDouble();
                    if (!value.isNumber() || !std::isfinite(sand) || sand<0 || sand>40)
                        throw std::runtime_error("Choose a bare shore width from 0 to 40 m.");
                    settings.shoreSandMeters=float(sand);
                }
                settings.previewCellMeters=int(meters);
                settings.humidity=float(fraction);
            }
            auto next=std::make_shared<StudioNaturePreview>(epoch,ws.map,float(ws.project.rules.levelHeight.toDouble()),settings);
            auto frame=next->read(params);
            if (natureSurface_.renderer) onScene([&]{natureSurface_.renderer.reset();});
            naturePreview_=std::move(next);
            return frame;
        }
        if (!naturePreview_) {
            if (action=="view") return editor::readPhysisGameFrame(nullptr,params);
            throw std::runtime_error("Create the map preview first.");
        }
        if (!naturePreview_->preview.settings.enabled && action!="view") throw std::runtime_error("Enable the map preview first.");
        if (action=="playback") naturePreview_->commandPlaying=false;
        return naturePreview_->apply(action,params);
    });
    if(method=="studio.physisRemoteFields")return answer([&] {
        const auto& ws=session_->workspace();
        if(projectLoading_ || ws.project.dir.empty() || params.getStr("expectedProject")!=ws.project.dir ||
           params.getStr("expectedDocumentEpoch")!=session_->graphDocumentScope().getStr("epoch"))
            throw std::runtime_error("The map changed. Reopen Map zones.");
        const bool apply=params.getStr("action")=="apply";
        const auto map=apply?ws.map.toJson():Json{};
        return studioPhysisRemoteFields(editor::physis_remote::link(),params,ws.map.revision,apply?&map:nullptr);
    });
    if(method=="studio.physisFieldEdit")return answer([&] {
        const auto& ws=session_->workspace();
        if(projectLoading_ || ws.project.dir.empty() || params.getStr("expectedProject")!=ws.project.dir ||
            params.getStr("expectedDocumentEpoch")!=session_->graphDocumentScope().getStr("epoch"))
            throw std::runtime_error("The map changed. Reopen Map zones.");
        const auto action=params.getStr("action");
        if(action!="status" && action!="apply")throw std::runtime_error("Unknown PHYSIS field edit action.");
        if(game_)return game_->physisFieldEdit(ws,params,action=="apply");
        if(action=="apply")throw std::runtime_error("Start a local play-test of this map.");
        Json out=Json::object();out.set("available",Json::fromBool(false));
        out.set("status",Json::string("Offline"));out.set("message",Json::string("Start a local play-test of this map."));
        return out;
    });
    if(method=="studio.physisLive")return answer([&] {
        const auto& project=session_->workspace().project.dir;
        if(project.empty() || projectLoading_ || params.getStr("expectedProject")!=project)
            throw std::runtime_error("PHYSIS project changed; reopen the panel");
        const bool edit=params.getStr("action","view")=="presentation";
        if (!edit && params.getStr("action","view")!="view") throw std::runtime_error("The live simulation is read-only.");
        if(game_ && game_->launchPlan().project==project) {
            auto frame=game_->physisFrame(params);
            const auto& ws=session_->workspace();
            const bool current=frame.getBool("active") && !ws.map.data.planet() && game_->launchedMapCurrent() && studioPlaySourceMatches(game_->launchPlan(),ws);
            frame.set("canShowNature",Json::fromBool(current));
            const bool visible=current && natureShowsGame_ && liveNatureView_ && natureSurface_.placement.visible &&
                liveNatureEpoch_==game_->runtimeEpoch() && liveNatureView_->epoch==session_->graphDocumentScope().getStr("epoch") &&
                liveNatureView_->revision==ws.map.revision;
            if (edit) {
                if (!visible || params.getStr("expectedDocumentEpoch")!=liveNatureView_->epoch ||
                    params.getStr("runtimeEpoch")!=std::to_string(liveNatureEpoch_) || params.has("igniteOnClick"))
                    throw std::runtime_error("Reopen the current play-test viewport to change its display.");
                liveNatureView_->setDisplay(params);
            }
            if (visible) {
                frame.set("livePresentation",liveNatureView_->presentation);
                frame.set("presentation",liveNatureView_->displayStatus());
                frame.set("runtimeEpoch",Json::string(std::to_string(liveNatureEpoch_)));
            }
            return frame;
        }
        if(edit)throw std::runtime_error("The play-test has stopped.");
        Json out=Json::object();out.set("active",Json::fromBool(false));return out;
    });
    if(method=="studio.planetForestLive")return answer([&]{return planetForestLiveRequest();});
    if(method=="studio.evolveState")return answer([&]{
        // Browser polling can reuse the same completed-tick geometry sampled
        // for the native Scene. No duplicate heavy GRANULAR query.
        if(wpLiveOptions_.live&&game_&&worldProcessPlanetMapCurrent()&&game_->planetSnapshotCurrent(wpLiveSnapshot_))return wpLiveSnapshot_;
        if(wpLiveOptions_.live&&game_&&game_->planetMatch()&&!worldProcessPlanetMapCurrent()){
            Json out=Json::object();out.set("active",Json::fromBool(false));out.set("regions",Json::array());return out;
        }
        if(game_)return game_->ecologyState();
        Json out=Json::object();out.set("active",Json::fromBool(false));
        out.set("regions",Json::array());return out;
    });
    if(method=="studio.evolveLayer")return answer([&]{
        const auto next=wpLiveOptions_.patched(params);
        if(next.live&&next.forest&&forestPlantArm_.isObject()){
            cancelScenePointer();forestPlantArm_=Json{};if(preview_)onScene([&]{preview_->setForestDragPreview(Json{});});
            Json cancelled=Json::object();cancelled.set("cancelled",Json::fromBool(true));sendEventPayload("planetForest.planted",cancelled);
        }
        if(next!=wpLiveOptions_){
            wpLiveOptions_=next;
            wpLiveSnapshot_=sampleWorldProcessLive();
            wpLiveRefresh_=platform_.now();
            rebuildOverlay();
        }
        return wpLiveOptions_.json();
    });
    if(method=="studio.worldProcessAreaPreview")return answer([&]{
        const auto selected=session_->selectedObjectIds();
        std::string selectionKey;
        for(const auto& id:selected){selectionKey+=id;selectionKey.push_back('|');}
        const auto revision=params["revision"].integer(-1);
        const auto owner=params.getStr("owner");
        if(owner.empty()||owner.size()>128)
            throw std::runtime_error("Invalid EVOLVE preview owner");
        if(revision<0)throw std::runtime_error("Missing EVOLVE preview revision");
        // A release is allowed even after the selection changed, but
        // cannot release another window's active preview.
        if(params.getStr("selectionKey")!=selectionKey && !params.getBool("clear"))
            throw std::runtime_error("EVOLVE preview selection changed");
        if(owner!=wpPreviewOwner_ && params.getBool("clear")){
            Json ignored=Json::object();
            ignored.set("stale",Json::fromBool(true));
            return ignored;
        }
        if(owner==wpPreviewOwner_ && revision<wpPreviewRevision_){
            Json ignored=Json::object();
            ignored.set("stale",Json::fromBool(true));
            return ignored;
        }
        wpPreviewOwner_=owner;
        wpPreviewRevision_=revision;
        wpPreviewSelection_=selectionKey;
        if(params.getBool("clear")||selected.size()<2){
            wpNumericPreview_=Json();
            wpPreviewOwner_.clear();
            wpPreviewSelection_.clear();
        }else{
            const auto& sx=params["scaleNumerator"];
            const auto& sz=params["scaleNumeratorZ"];
            const auto pivot=params.getStr("pivot");
            if(!sx.isNumber()||!sz.isNumber()||
               sx.integer()<1||sx.integer()>1000000||
               sz.integer()<1||sz.integer()>1000000||
               (pivot!="shared"&&pivot!="individual"&&pivot!="custom")||
               (pivot=="custom"&&(!params["pivotXcm"].isNumber()||
                                   !params["pivotZcm"].isNumber())))
                throw std::runtime_error("Invalid numeric EVOLVE preview");
            for(const auto& id:selected)
                if(session_->lockedIds().contains(id)||session_->hiddenIds().contains(id))
                    throw std::runtime_error("EVOLVE preview requires editable regions");
            if(pivot=="custom"){
                const auto px=params["pivotXcm"].integer();
                const auto pz=params["pivotZcm"].integer();
                if(px < -evolve::kAreaCoordinateCm || px > evolve::kAreaCoordinateCm ||
                   pz < -evolve::kAreaCoordinateCm || pz > evolve::kAreaCoordinateCm ||
                   params["pivotXcm"].numberLiteral()!=std::to_string(px) ||
                   params["pivotZcm"].numberLiteral()!=std::to_string(pz))
                    throw std::runtime_error("Invalid custom EVOLVE preview pivot");
                wpGroupPivot_={
                    float(params["pivotXcm"].integer())/100.f,.65f,
                    float(params["pivotZcm"].integer())/100.f};
                wpCustomPivot_=true;
                wpPivotSelection_=selected;
            }
            wpNumericPreview_=params;
        }
        rebuildOverlay();
        Json result=Json::object();
        result.set("ok",Json::fromBool(true));
        return result;
    });
    if (!hasId) return false;
    if(method=="studio.buildingGraphOverlay")return answer([&]{
        const auto raw=params.getStr("sceneId");
        if(raw.empty()){buildingGraphOverlayScene_=0;rebuildOverlay();}
        else{
            if(!preview_)throw std::runtime_error("Open the native Scene viewport");
            if(raw.size()>19||raw[0]=='0')throw std::runtime_error("Invalid scene ID");
            uint64_t id=0;
            for(char c:raw){if(c<'0'||c>'9'||id>(uint64_t(INT64_MAX)-uint64_t(c-'0'))/10)throw std::runtime_error("Invalid scene ID");id=id*10+uint64_t(c-'0');}
            const auto snap=session_->buildingGraphSnapshot(id);
            if(!snap["lastChange"].isObject())throw std::runtime_error("No committed building invalidation snapshot");
            const auto layers=params.getInt("layers",1);
            if(layers<1||layers>31)throw std::runtime_error("Invalid graph overlay layers");
            buildingGraphOverlayLayers_=uint32_t(layers);
            buildingGraphOverlayScene_=id;rebuildOverlay();
        }
        Json out=Json::object();out.set("active",Json::fromBool(buildingGraphOverlayScene_!=0));return out;
    });
    if(method=="studio.buildingPreview")return answer([&]{
        if(projectLoading_||buildingPreviewPending_)throw std::runtime_error("Building preview is busy");
        const auto& project=session_->workspace().project.dir;
        if(project.empty())throw std::runtime_error("Open a project before preview");
        auto model=studioBuildingPreviewCpuModel(fs::path(session_->workspace().engineDir),fs::path(project),params);
        ++buildingPreviewToken_;buildingPreviewActive_=false;
        if(!buildingPreviewThread_)buildingPreviewThread_=std::make_unique<StudioRenderThread>([this]{renderBuildingPanelFrame();});
        const BuildingPreviewJob job{req["id"],buildingPreviewToken_,.65f,.42f,1.f,0.f,0.f};
        auto result=buildingPreviewThread_->invoke([&]{
            platform_.sceneThreadScope([&]{
                if(!buildingPanelPreview_)buildingPanelPreview_=std::make_unique<StudioBuildingPanelPreview>();
                buildingPanelPreview_->setModel(std::move(model));
            });
            return buildingPanelFrame(job);
        });
        buildingPreviewActive_=true;return result;
    });
    if(method=="studio.bridgePreview")return answer([&]{
        if(projectLoading_||buildingPreviewPending_)throw std::runtime_error("Building preview is busy");
        const auto& project=session_->workspace().project.dir;
        if(project.empty())throw std::runtime_error("Open a project before preview");
        auto model=studioBridgePreviewCpuModel(fs::path(session_->workspace().engineDir),fs::path(project),params);
        ++buildingPreviewToken_;buildingPreviewActive_=false;
        if(!buildingPreviewThread_)buildingPreviewThread_=std::make_unique<StudioRenderThread>([this]{renderBuildingPanelFrame();});
        const BuildingPreviewJob job{req["id"],buildingPreviewToken_,.75f,.38f,1.15f,0.f,0.f};
        auto result=buildingPreviewThread_->invoke([&]{
            platform_.sceneThreadScope([&]{
                if(!buildingPanelPreview_)buildingPanelPreview_=std::make_unique<StudioBuildingPanelPreview>();
                buildingPanelPreview_->setModel(std::move(model));
            });
            return buildingPanelFrame(job);
        });
        buildingPreviewActive_=true;return result;
    });
    if(method=="studio.buildingPreviewView"){
        if(projectLoading_||!buildingPreviewActive_||!buildingPreviewThread_||
           params.getStr("token")!=std::to_string(buildingPreviewToken_)){
            sendError(req["id"],"Building preview is no longer current");return true;
        }
        if(buildingPreviewPending_){sendError(req["id"],"Building preview camera is busy");return true;}
        for(const char* key:{"yaw","pitch","zoom","panX","panY"})if(!params[key].isNumber()){
            sendError(req["id"],"Building preview camera values required");return true;
        }
        BuildingPreviewJob job{req["id"],buildingPreviewToken_,float(params["yaw"].toDouble()),float(params["pitch"].toDouble()),
            float(params["zoom"].toDouble()),float(params["panX"].toDouble()),float(params["panY"].toDouble())};
        if(!std::isfinite(job.yaw)||!std::isfinite(job.pitch)||!std::isfinite(job.zoom)||!std::isfinite(job.panX)||!std::isfinite(job.panY)||
           std::abs(job.yaw)>10000.f||std::abs(job.panX)>2.f||std::abs(job.panY)>2.f||job.zoom<.55f||job.zoom>2.5f){
            sendError(req["id"],"Invalid Building preview camera");return true;
        }
        buildingPreviewPending_=true;
        {std::lock_guard<std::mutex> lock(buildingPreviewMutex_);buildingPreviewJob_=std::move(job);}
        buildingPreviewThread_->kick();
        return true; // reply from UI tick after worker finishes
    }
    if(method=="studio.buildingPreviewStop")return answer([&]{
        if(params.getStr("token")==std::to_string(buildingPreviewToken_))retireBuildingPanelPreview();
        Json result=Json::object();result.set("active",Json::fromBool(false));return result;
    });
    if (method == "studio.windowOpen" || method == "studio.windowClose" || method == "studio.windowTitle")
        return answer([&] { return platform_.windowRequest(method, params); });
    if (method == "studio.windowBroadcast") return answer([&] {
        // UI-only notifications between Studio windows (no Workspace access).
        const std::string event = params.getStr("event");
        if (event.rfind("ui.", 0) != 0 || event.size() > 64) throw std::runtime_error("Invalid window event");
        sendEventPayload(event, params["payload"]);
        Json r = Json::object(); r.set("ok", Json::fromBool(true)); return r;
    });
    if (method == "studio.openProjectStudio") return answer([&] {
        const auto& ws = session_->workspace();
        if (ws.project.dir.empty() || ws.project.dir != params.getStr("project") || ws.building())
            throw std::runtime_error("Project or build state changed");
        if (ws.map.dirty || ws.project.rulesDirty || ws.project.manifestDirty)
            throw std::runtime_error("Save the project before opening its Studio");
        const auto built = editor::findNativeBuilt(ws);
        std::string reason;
        if (!editor::nativeBuildReady(ws, built, {}, &reason)) throw std::runtime_error(reason);
        platform_.openProjectStudio(built.editor, ws.project.dir);
        Json result = Json::object(); result.set("ok", Json::fromBool(true)); return result;
    });
    if (method == "studio.buildReveal") return answer([&] {
        // Show a build folder (or the last build log); the path is the session's, never JS-provided.
        const auto& ws = session_->workspace();
        if (ws.project.dir.empty()) throw std::runtime_error("Open a project first");
        const std::string target = params.getStr("target");
        static const std::regex valid("^(macos|ios|android|web|windows|linux)?$");
        if (!std::regex_match(target, valid)) throw std::runtime_error("Unknown build target");
        fs::path path = fs::path(ws.project.dir) / "Builds";
        if (!target.empty()) path /= target;
        if (params.getBool("log")) path = const_cast<editor::Workspace&>(ws).lastLogFile();
        if (params.getBool("logFolder")) path = ws.logsDir();
        std::error_code ec;
        if (path.empty() || !fs::exists(path, ec)) throw std::runtime_error("Nothing built there yet");
        platform_.revealInFileManager(path, params.getBool("logFolder"));
        Json r = Json::object(); r.set("ok", Json::fromBool(true)); return r;
    });
    if (method == "studio.humanMakeupAlign") return answer([&] {
        // Makeup layers placed from the shown face (needs the GPU preview's CPU copy).
        if (!activeHumanRenderer()) throw std::runtime_error("Покажите персонажа во вьюпорте");
        Json r = Json::object(); r.set("values", onScene([&] { return activeHumanRenderer()->alignMakeup(session_->facialPreviewBinding()); })); return r;
    });
    if (method == "studio.humanLookCapture") return answer([&] {
        // Preset card picture: the next character frame is cropped around the head and written beside the look.
        if (!activeHumanRenderer() || !session_->facialPreviewBinding().bound())
            throw std::runtime_error("Покажите персонажа во вьюпорте, чтобы снять превью");
        const auto path = studioHumanLookThumbnailFile(session_->workspace().project.dir, params.getStr("name"), true);
        onScene([&] { activeHumanRenderer()->captureFacialThumbnail(path.string()); });
        Json r = Json::object(); r.set("ok", Json::fromBool(true)); return r;
    });
    if (method == "studio.spectraPreview")
        return answer([&]{return runSpectraPreview(params);});
    if(method=="studio.placeGroup")return answer([&]{
        const auto action=params.getStr("action");
        const auto& ws=session_->workspace();
        const auto lifetime=std::to_string(ws.projectLifetime());
        const auto project=StudioPlaceGroup::fromUtf8(ws.project.dir);
        if(action=="start"){
            const auto name=params.getStr("scene");
            if(params.has("scene") && (name.empty() || ws.project.dir.empty() ||
                params.getStr("project")!=ws.project.dir || params.getStr("lifetime")!=lifetime))
                throw std::runtime_error("Project changed. Choose a Place scene again.");
            placeGroup_.start(platform_.placePlayer(),platform_.now(),[&](const auto& exe,const auto& args){
                return platform_.launchPlacePlayer(exe,args);
            },project,name,lifetime);
        }else if(action=="stop")placeGroup_.stop(params.getStr("generation"));
        else if(action=="reconnect")placeGroup_.reconnect(params.getStr("generation"),platform_.now());
        else if(action=="simulate"){
            int client=0;
            if(params.has("client")){
                const auto seat=params["client"].dump(-1);
                if(seat!="1" && seat!="2")throw std::runtime_error("Invalid Place client.");
                client=seat=="1"?1:2;
            }
            placeGroup_.simulate(params.getStr("generation"),params.getStr("profile"),client);
        }
        else if(action!="status")throw std::runtime_error("Unknown multiplayer group operation.");
        Json result=Json::object();
        Json scenes=Json::array();
        if(action=="status" && (placeGroup_.state()=="idle" || placeGroup_.state()=="failed") &&
           params.getStr("project")==ws.project.dir && !ws.project.dir.empty())
            for(const auto& name:StudioPlaceGroup::scenes(project))scenes.push(Json::string(name));
        result.set("scenes",std::move(scenes));
        result.set("lifetime",Json::string(lifetime));
        result.set("scene",Json::string(placeGroup_.sceneName()));
        result.set("previousProject",Json::fromBool(!placeGroup_.sourceLifetime().empty() &&
                                                  placeGroup_.sourceLifetime()!=lifetime));
        result.set("generation",Json::string(placeGroup_.generation()));
        result.set("state",Json::string(placeGroup_.state()));
        result.set("port",Json::number(int64_t(placeGroup_.port())));
        if(action=="status"){
            if(auto network=placeGroup_.network())result.set("network",std::move(*network));
        }
        result.set("error",Json::string(placeGroup_.error()));
        return result;
    });
    if(method=="studio.networkPlay" || method=="studio.standalonePlay")return answer([&]{
        const auto& ws=session_->workspace();
        const bool standalone=method=="studio.standalonePlay";
        std::vector<std::string> args;
        if (standalone) {
            if (params.getStr("project")!=ws.project.dir) throw std::runtime_error("Project changed before launch");
            args={"--project",studioGameLaunch(ws,false).project};
        } else args=studioNetworkArguments(ws,params);
        auto status=platform_.launchGamePlayer(args);
        launchedPlayers_.push_back({ws.project.dir,standalone?"standalone":params.getStr("mode"),std::move(status)});
        return Json::object();
    });
    if (method == "studio.legacyCameraBookmarks") return answer([&] {
        const auto& project = session_->workspace().project.dir;
        if (project.empty() || project != params.getStr("project")) throw std::runtime_error("Project changed");
        const auto dir = platform_.legacyEditorSettingsDir();
        Json views = Json::array();
        if (dir.empty()) return views;
        const auto slots = editor::legacy_camera::read(editor::legacy_camera::bookmarkFile(dir, project));
        for (size_t i = 0; i < slots.size(); ++i) {
            const auto& c = slots[i];
            if (!c.valid) continue;
            Json view = Json::object();
            view.set("slot", Json::number(int64_t(i + 1)));
            view.set("name", Json::string("Imported view " + std::to_string(i + 1)));
            view.set("x", Json::number(double(c.target.x), 9));
            view.set("y", Json::number(double(c.target.y), 9));
            view.set("z", Json::number(double(c.target.z), 9));
            view.set("yaw", Json::number(double(c.yaw), 9));
            view.set("pitch", Json::number(double(c.pitch), 9));
            view.set("distance", Json::number(double(c.distance), 9));
            view.set("fov", Json::number(double(c.fov), 9));
            view.set("ortho", Json::fromBool(c.ortho));
            views.push(std::move(view));
        }
        return views;
    });
    if (method == "studio.tileAtlas") return answer([&] {
        if(projectLoading_)throw std::runtime_error("Wait for the project to open");
        const auto& ws=session_->workspace();
        const auto path=ws.map.data.extra["tiles"].getStr("tileset");
        if(ws.project.dir.empty() || params.getStr("tileset")!=path ||
           params.getStr("project")!=ws.project.dir)throw std::runtime_error("The map tileset changed");
        std::string definition;
        if(!readStudioOverlayAsset(ws.project.dir,path,definition))throw std::runtime_error("Tileset file unavailable");
        const auto ts=game::loadTileset(Json::parse(definition));
        const auto read=[&](const std::string& name,std::string& bytes){return readStudioOverlayAsset(ws.project.dir,name,bytes);};
        const auto decode=[](const std::string& bytes,atlas::Image& image){
            return render::decodeImage(bytes,image.width,image.height,image.rgba);
        };
        atlas::ImageSource packed(read,decode);
        atlas::Image source;
        if(!packed.load(ts.atlas,source)){
            std::string bytes;
            if(!read(ts.atlas,bytes)||!decode(bytes,source))throw std::runtime_error("Cannot load tile atlas: "+ts.atlas);
        }
        if(ts.columns>source.width/ts.tileW || ts.tileH>source.height)throw std::runtime_error("Tile layout exceeds atlas dimensions");
        int width=0,height=0;
        auto pixels=fitImage(source.rgba,source.width,source.height,768,width,height);
        Json out=Json::object();
        out.set("width",Json::number(int64_t(source.width)));out.set("height",Json::number(int64_t(source.height)));
        out.set("tileWidth",Json::number(int64_t(ts.tileW)));out.set("tileHeight",Json::number(int64_t(ts.tileH)));
        out.set("columns",Json::number(int64_t(ts.columns)));
        out.set("url",Json::string("data:image/png;base64,"+editor::base64Encode(encodePng(pixels,width,height))));
        return out;
    });
    if (method == "studio.viewportInput") return answer([&] {
        if(sceneMarkup_&&params.getStr("surface")!="character"&&params.getStr("surface")!="appearance")
            return Json::object();
        return viewportInput(params);
    });
    if (method == "studio.gameSelectEntity" || method == "studio.gameEntities" || method == "studio.gameInspect" || method == "studio.gameRegions" ||
        method == "studio.gameProfile" || method == "studio.computeProfile" || method == "studio.deviceTelemetry" || method == "studio.gameEdit" || method == "studio.gameAiDataset" ||
        method == "studio.previewPlayChanges" || method == "studio.keepPlayChanges") {
        return answer([&] {
            auto result = localPlayOperation(method, params, playReview_);
            if (method == "studio.keepPlayChanges") sendEvent("document.changed", "");
            return result;
        });
    }
    if (method == "studio.scriptWatch") return answer([&] {
        if (params.has("restart")) restartOnScriptChange_=params.getBool("restart");
        Json result=Json::object();result.set("restart",Json::fromBool(restartOnScriptChange_));return result;
    });
    if (method == "studio.gameScriptLog") return answer([&] { return game_ ? game_->scriptLog(false) : Json::array(); });
    if (method == "studio.gameDevices") return answer([&] { return studioGameDevices(); });
    // Independent local archive: no viewport, game, pause or MARKUP lease required.
    if(method=="studio.markupHistory"){
        if(!hasId)return true;
        const auto project=params.getStr("expectedProject");
        const auto action=params.getStr("action");
        const auto id=params.getStr("historyId");
        const auto current=[&]{
            return session_&&!projectLoading_&&!project.empty()&&params["expectedProject"].isString()&&
                project==session_->workspace().project.dir;
        };
        if(!current())return answer([&]()->Json{throw std::runtime_error("MARKUP history project changed");});
        if(action=="historyList")return answer([&]{return markupHistoryRead(project,params);});
        if(action=="historyOrphanRuns")return answer([&]{
            session_->pollMarkupAgentOutcome();
            Json result=Json::object();result.set("orphanRuns",markupOrphanRuns(project,session_->markupAgentRunningId()));return result;
        });
        if(action=="historyOpen"||action=="historyAgentRuns")return answer([&]{
            Json result=Json::object();
            if(action=="historyOpen")result=markupHistoryRead(project,params);
            else{(void)localMarkupHistory(project).load(id);result.set("historyId",Json::string(id));}
            try{
                session_->pollMarkupAgentOutcome();
                result.set("agentRuns",markupAgentRuns(project,id,session_->markupAgentRunningId()));
            }catch(...){result.set("agentJournalWarning",Json::string("Local agent run journal unavailable."));}
            return result;
        });
        if(!sender||!senderFocused||!params["historyId"].isString()||!StudioMarkupHistory::validId(id))
            return answer([&]()->Json{throw std::runtime_error("Select a local MARKUP record in the focused Studio panel");});
        if(action=="historyRecheckArm"||action=="historyRecheckCancel")return answer([&]{
            if(markupAgentConfirming_)throw std::runtime_error("Wait for the MARKUP confirmation");
            Json result=Json::object();
            if(action=="historyRecheckCancel"){
                markupFreshRecheck_.retire(sender);
                result.set("message",Json::string("Pending native recheck intent cancelled for this view."));return result;
            }
            const auto runId=params.getStr("agentRunId");
            if(!params["agentRunId"].isString()||!StudioMarkupAgentJournal::validRunId(runId))
                throw std::runtime_error("Choose a completed MARKUP agent run");
            const auto validate=[&]{
                session_->pollMarkupAgentOutcome();
                const auto original=localMarkupHistory(project).load(id);
                const auto run=StudioMarkupAgentJournal(localMarkupAgentDirectory(project)).load(runId);
                if(run.feedback!=id||run.state!=StudioMarkupAgentJournal::State::Exited||
                   run.freshCaptures.size()>=StudioMarkupAgentJournal::MaxFreshCaptures||
                   run.rechecks.size()>=StudioMarkupAgentJournal::MaxRechecks)
                    throw std::runtime_error("MARKUP recheck run scope, state or quota changed");
                if((original.surface=="game"&&game_&&game_->markupActive())||
                   (original.surface=="scene"&&sceneMarkup_))
                    throw std::runtime_error("Close the existing MARKUP capture before arming a fresh one");
                return original.surface;
            };
            const auto surface=validate();
            const auto binding="fresh-recheck:"+runId+":"+surface;
            const auto token=markupFreshArmReview_.issue(sender,project,id,binding);
            if(!token)throw std::runtime_error("Cannot prepare native recheck intent");
            struct ConfirmationGuard {
                bool& busy;explicit ConfirmationGuard(bool& b):busy(b){busy=true;}
                ~ConfirmationGuard(){busy=false;}
            } guard(markupAgentConfirming_);
            if(!platform_.confirmDiscardChanges("Arm fresh MARKUP recheck?",
                "Reproduce the original defect and start a new "+surface+" MARKUP capture within two minutes. Review and save the redacted feedback. This replaces any pending recheck intent; it does not save a verdict.","Arm capture")){
                markupFreshArmReview_.clear();result.set("cancelled",Json::fromBool(true));return result;
            }
            if(!current()||!markupFreshArmReview_.consume(sender,project,id,*token,binding)||validate()!=surface||
               !markupFreshRecheck_.arm(sender,project,id,runId,surface,platform_.now()))
                throw std::runtime_error("MARKUP fresh recheck scope changed");
            result.set("historyId",Json::string(id));
            result.set("message",Json::string("Native recheck armed for "+surface+". Start a new MARKUP capture, review and save within two minutes, then refresh History."));
            return result;
        });
        if(action=="historyRecheckPreview"||action=="historyRecheckSave")return answer([&]{
            if(markupAgentConfirming_)throw std::runtime_error("Wait for the MARKUP confirmation");
            const auto runId=params.getStr("agentRunId"),captureId=params.getStr("captureId");
            if(!params["agentRunId"].isString()||!StudioMarkupAgentJournal::validRunId(runId)||
               !params["captureId"].isString()||!StudioMarkupHistory::validId(captureId)||captureId==id)
                throw std::runtime_error("Choose a distinct archived MARKUP capture");
            const auto validate=[&]{
                auto history=localMarkupHistory(project);
                const auto original=history.load(id);
                auto candidate=history.load(captureId);
                if(candidate.surface!=original.surface||!candidate.finalPng.empty())
                    throw std::runtime_error("Choose a single reviewed capture from the same Game or Scene surface");
                const auto run=StudioMarkupAgentJournal(localMarkupAgentDirectory(project)).load(runId);
                if(run.feedback!=id||run.state!=StudioMarkupAgentJournal::State::Exited)
                    throw std::runtime_error("MARKUP recheck run scope or state changed");
                return std::make_pair(std::move(candidate),StudioMarkupAgentJournal::hasFreshCapture(run,captureId));
            };
            const auto reviewed=validate();
            const bool fresh=reviewed.second;
            const std::string binding="visual-recheck:"+runId+":"+captureId+(fresh?":native-fresh":":archive");
            Json result=Json::object();
            if(action=="historyRecheckPreview"){
                markupRecheckReview_.clear();
                const auto& candidate=reviewed.first;
                result.set("recheckProvenance",Json::string(fresh?"user-confirmed-native-fresh":"user-confirmed-archive"));
                result.set("historyId",Json::string(id));
                result.set("captureId",Json::string(captureId));
                result.set("recheckImage",Json::string("data:image/png;base64,"+editor::base64Encode(candidate.png)));
                result.set("recheckText",Json::string(candidate.text));
                const auto token=markupRecheckReview_.issue(sender,project,id,binding);
                if(!token)throw std::runtime_error("Cannot prepare visual recheck");
                result.set("recheckReviewId",Json::string(*token));
                return result;
            }
            if(!params["verdict"].isString()||!params["recheckReviewId"].isString())
                throw std::runtime_error("Review the capture and choose a visual verdict");
            const auto verdict=StudioMarkupAgentJournal::parseVerdict(params.getStr("verdict"));
            const auto token=params.getStr("recheckReviewId");
            if(!markupRecheckReview_.matches(sender,project,id,token,binding))
                throw std::runtime_error("Review the exact archived capture before saving a verdict");
            struct ConfirmationGuard {
                bool& busy;explicit ConfirmationGuard(bool& b):busy(b){busy=true;}
                ~ConfirmationGuard(){busy=false;}
            } guard(markupAgentConfirming_);
            if(!platform_.confirmDiscardChanges("Save visual recheck verdict?",
                "Original "+id.substr(0,12)+", capture "+captureId.substr(0,12)+", run "+runId.substr(0,12)+
                ": "+std::string(StudioMarkupAgentJournal::verdictName(verdict))+
                (fresh?". Native post-exit capture receipt is present. Scenario equivalence is not verified.":
                    ". You confirm review of these archived images. Capture chronology and scenario equivalence are not verified."),"Save verdict")){
                markupRecheckReview_.clear();result.set("cancelled",Json::fromBool(true));return result;
            }
            if(!current()||!markupRecheckReview_.consume(sender,project,id,token,binding))
                throw std::runtime_error("MARKUP recheck scope changed during confirmation");
            if(validate().second!=fresh)throw std::runtime_error("MARKUP capture provenance changed; review again");
            const bool added=StudioMarkupAgentJournal(localMarkupAgentDirectory(project)).addRecheck(runId,id,{captureId,verdict,fresh});
            result.set("historyId",Json::string(id));
            result.set("agentRuns",markupAgentRuns(project,id,session_->markupAgentRunningId()));
            result.set("message",Json::string(added?"User visual verdict saved. No automatic defect closure.":"Identical visual verdict already saved."));
            return result;
        });
        if(action=="historyAgentReference")return answer([&]{
            if(markupAgentConfirming_)throw std::runtime_error("Wait for the MARKUP agent confirmation");
            const auto runId=params.getStr("agentRunId"),url=params.getStr("referenceUrl");
            if(!params["agentRunId"].isString()||!StudioMarkupAgentJournal::validRunId(runId)||
               !params["referenceUrl"].isString()||StudioMarkupAgentJournal::referenceKind(url).empty())
                throw std::runtime_error("Enter an exact GitHub issue, pull request or full commit URL without query or fragment");
            (void)localMarkupHistory(project).load(id);
            auto journal=StudioMarkupAgentJournal(localMarkupAgentDirectory(project));
            const auto run=journal.load(runId);
            if(run.feedback!=id||(run.state!=StudioMarkupAgentJournal::State::Submitted&&
               run.state!=StudioMarkupAgentJournal::State::Exited))
                throw std::runtime_error("MARKUP reference run scope or state changed");
            struct ConfirmationGuard {
                bool& busy;explicit ConfirmationGuard(bool& b):busy(b){busy=true;}
                ~ConfirmationGuard(){busy=false;}
            } guard(markupAgentConfirming_);
            Json result=Json::object();
            if(!platform_.confirmDiscardChanges("Associate GitHub reference?",
                "Link this URL to local run "+runId.substr(0,12)+" of feedback "+id.substr(0,12)+
                ": "+url+". This records your assertion only, not a verified fix or remote status.","Save reference")){
                result.set("cancelled",Json::fromBool(true));return result;
            }
            if(!current())throw std::runtime_error("MARKUP project changed during reference confirmation");
            (void)localMarkupHistory(project).load(id);
            session_->pollMarkupAgentOutcome();
            const bool added=StudioMarkupAgentJournal(localMarkupAgentDirectory(project)).addReference(runId,id,url);
            result.set("historyId",Json::string(id));
            result.set("agentRuns",markupAgentRuns(project,id,session_->markupAgentRunningId()));
            result.set("message",Json::string(added?"Local GitHub reference saved (user-confirmed; not remotely verified).":"Reference already associated."));
            return result;
        });
        if(action=="historyDelete"||action=="historyRetention")return answer([&]{
            if(markupAgentConfirming_)throw std::runtime_error("Wait for the MARKUP confirmation");
            struct ConfirmationGuard {
                bool& busy;explicit ConfirmationGuard(bool& b):busy(b){busy=true;}
                ~ConfirmationGuard(){busy=false;}
            } guard(markupAgentConfirming_);
            Json result=Json::object();
            if(action=="historyDelete"){
                requireUnlinkedMarkupArchive(project,id);
                const std::string binding="delete-archive:"+id;
                const auto token=markupRetentionReview_.issue(sender,project,id,binding);
                if(!token)throw std::runtime_error("Cannot prepare archive deletion");
                if(!platform_.confirmDiscardChanges("Delete local MARKUP record?",
                    "Permanently remove archived feedback "+id.substr(0,12)+
                    ". No linked agent runs or visual evidence may remain. Game and project state are unchanged.","Delete")){
                    markupRetentionReview_.clear();result.set("cancelled",Json::fromBool(true));return result;
                }
                if(!current()||!markupRetentionReview_.consume(sender,project,id,*token,binding))
                    throw std::runtime_error("MARKUP archive deletion scope changed");
                requireUnlinkedMarkupArchive(project,id);
                localMarkupHistory(project).erase(id);
                markupAgentReview_.clear();markupRecheckReview_.clear();
                result.set("message",Json::string("Unlinked local MARKUP record deleted."));
                return result;
            }
            using Journal=StudioMarkupAgentJournal;
            using Retention=Journal::Retention;
            const auto runId=params.getStr("agentRunId"),kind=params.getStr("retentionKind"),target=params.getStr("target");
            if(!params["agentRunId"].isString()||!Journal::validRunId(runId)||
               !params["retentionKind"].isString()||!params["target"].isString())
                throw std::runtime_error("Choose an exact local MARKUP retention target");
            Retention operation;
            if(kind=="run")operation=Retention::Run;
            else if(kind=="reference"&&!Journal::referenceKind(target).empty())operation=Retention::Reference;
            else if(kind=="verdict"&&StudioMarkupHistory::validId(target))operation=Retention::Verdict;
            else if(kind=="receipt"&&StudioMarkupHistory::validId(target))operation=Retention::Receipt;
            else throw std::runtime_error("Invalid MARKUP retention target");
            const auto protectedRun=[&]{
                session_->pollMarkupAgentOutcome();
                if(markupFreshRecheck_.protectsRun(project,runId,platform_.now()))
                    throw std::runtime_error("Cancel the pending native recheck intent or wait for it to expire");
                return session_->markupAgentTrackedId();
            };
            auto journal=Journal(localMarkupAgentDirectory(project));
            const auto snapshot=journal.load(runId);
            if(snapshot.feedback!=id)throw std::runtime_error("MARKUP retention run scope changed");
            (void)Journal::retentionCandidate(snapshot,operation,target,protectedRun());
            const std::string binding="retention:"+kind+":"+target+"\n"+Journal::encode(snapshot);
            const auto token=markupRetentionReview_.issue(sender,project,id,binding);
            if(!token)throw std::runtime_error("Cannot prepare MARKUP retention review");
            const std::string description=operation==Retention::Run?
                "Run "+runId.substr(0,12)+" ("+Journal::stateName(snapshot.state)+"), "+
                    std::to_string(snapshot.references.size())+" links, "+std::to_string(snapshot.rechecks.size())+
                    " verdicts, "+std::to_string(snapshot.freshCaptures.size())+" receipts. "+
                    "Unresolved process status does not prove that a process stopped; check other Studio instances before removal.":
                "Run "+runId.substr(0,12)+" · "+kind+": "+target+".";
            if(!platform_.confirmDiscardChanges("Remove local MARKUP metadata?",
                description+" This permanently removes only local metadata. Archived images, GitHub objects and game state are unchanged.","Remove")){
                markupRetentionReview_.clear();result.set("cancelled",Json::fromBool(true));return result;
            }
            if(!current()||!markupRetentionReview_.consume(sender,project,id,*token,binding))
                throw std::runtime_error("MARKUP retention scope changed during confirmation");
            const auto protectedId=protectedRun();
            Journal(localMarkupAgentDirectory(project)).applyRetention(snapshot,operation,target,protectedId);
            markupAgentReview_.clear();markupRecheckReview_.clear();
            result.set("historyId",Json::string(id));
            result.set("agentRuns",markupAgentRuns(project,id,session_->markupAgentRunningId()));
            result.set("message",Json::string("Local MARKUP metadata removed."));
            return result;
        });
        if(action=="historyAgentReview"||action=="historyAgentStart")return answer([&]{
            if(markupAgentConfirming_)throw std::runtime_error("Wait for the MARKUP agent confirmation");
            if(action=="historyAgentReview")markupAgentReview_.clear();
            const auto makePrompt=[&]{
                const auto record=localMarkupHistory(project).load(id);
                const auto prompt=markupAgentPrompt(id,record.surface,record.text,!record.finalPng.empty());
                if(!prompt)throw std::runtime_error("MARKUP feedback exceeds the agent request limit; export the bundle instead");
                return *prompt;
            };
            const auto prompt=makePrompt();
            Json result=Json::object();
            if(action=="historyAgentReview"){
                const auto review=markupAgentReview_.issue(sender,project,id,prompt);
                if(!review)throw std::runtime_error("Cannot prepare MARKUP agent review");
                result.set("historyId",Json::string(id));
                result.set("agentReviewId",Json::string(*review));
                result.set("agentPrompt",Json::string(prompt));
                return result;
            }
            const auto client=params.getStr("client"),review=params.getStr("agentReviewId");
            if(!params["client"].isString()||(client!="codex"&&client!="claude-code")||
               !params["agentReviewId"].isString()||!markupAgentReview_.matches(sender,project,id,review,prompt))
                throw std::runtime_error("Review the current MARKUP request before starting an agent");
            struct ConfirmationGuard {
                bool& busy;explicit ConfirmationGuard(bool& b):busy(b){busy=true;}
                ~ConfirmationGuard(){busy=false;}
            } guard(markupAgentConfirming_);
            if(!platform_.confirmDiscardChanges("Send reviewed MARKUP request?",
                "Start "+client+" using the reviewed text of record "+id.substr(0,12)+
                ". Images will not be sent. The existing Studio agent workflow applies.","Start agent")){
                markupAgentReview_.clear();result.set("cancelled",Json::fromBool(true));return result;
            }
            if(!current()||!markupAgentReview_.consume(sender,project,id,review,makePrompt()))
                throw std::runtime_error("MARKUP agent review changed during confirmation");
            Json request=Json::object(),start=Json::object();
            request.set("id",req["id"]);request.set("method",Json::string("studio.agentStart"));
            start.set("expectedProject",Json::string(project));start.set("client",Json::string(client));
            start.set("prompt",Json::string(prompt));request.set("params",std::move(start));
            // Reuse the sole agent runner; native-only journal admission happens before launch.
            result=session_->startMarkupAgent(request,localMarkupAgentDirectory(project),id);
            result.set("historyId",Json::string(id));
            result.set("message",Json::string("MARKUP request submitted to the Studio agent. Visual verification is still pending."));
            sendEvent("agent.changed","");
            return result;
        });
        if(action=="historyCopyText")return answer([&]{
            const auto record=localMarkupHistory(project).load(id);
            platform::setClipboardText(record.text);
            Json result=Json::object();
            result.set("message",Json::string("Archived text clipboard write requested."));
            return result;
        });
        if(action=="historyExport"){
            // Validate the immutable archive before opening a native destination dialog.
            try{(void)localMarkupHistory(project).load(id);}
            catch(const std::exception& e){return answer([&]()->Json{throw std::runtime_error(e.what());});}
            const auto requestId=req["id"].integer();
            auto alive=alive_;
            platform_.chooseSaveFile(project,"markup-"+id.substr(0,12)+".json",
                [this,alive,requestId,project,id](std::string file){
                    if(!*alive)return;
                    Json reply=Json::object();reply.set("id",Json::number(requestId));
                    try{
                        Json result=Json::object();
                        if(file.empty())result.set("cancelled",Json::fromBool(true));
                        else{
                            if(projectLoading_||!session_||session_->workspace().project.dir!=project)
                                throw std::runtime_error("MARKUP history project changed during export");
                            // Reopen by content ID after the dialog. Never trust a browser-supplied payload/path.
                            const auto record=localMarkupHistory(project).load(id);
                            Json bundle=Json::object();
                            bundle.set("schema",Json::number(int64_t(1)));
                            bundle.set("kind",Json::string("aiverse-markup-feedback"));
                            bundle.set("recordId",Json::string(id));
                            bundle.set("surface",Json::string(record.surface));
                            bundle.set("text",Json::string(record.text));
                            bundle.set("imagePngBase64",Json::string(editor::base64Encode(record.png)));
                            if(!record.finalPng.empty())
                                bundle.set("finalImagePngBase64",Json::string(editor::base64Encode(record.finalPng)));
                            // User-selected destination only; never overwrite existing files.
                            platform::writeNewFileDurably(fs::path(file),bundle.dump(-1),"MARKUP export");
                            result.set("message",Json::string("Local MARKUP feedback bundle exported."));
                        }
                        reply.set("result",std::move(result));
                    }catch(const std::exception& e){reply.set("error",Json::string(e.what()));}
                    sendReply(reply);
                });
            return true;
        }
        return answer([&]()->Json{throw std::runtime_error("Unknown MARKUP history operation");});
    }
    if (method=="studio.sceneMarkup") return answer([&] { return sceneMarkupCommand(params,sender,senderFocused); });
    if (method=="studio.gameMarkup") return answer([&] {
        if(!game_||params.getStr("expectedProject")!=session_->workspace().project.dir||
           params.getStr("expectedEpoch")!=std::to_string(game_->runtimeEpoch()))
            throw std::runtime_error("MARKUP Game project or runtime changed");
        const auto action=params.getStr("action");
        Json result=Json::object();
#if !defined(NDEBUG) && defined(AIVERSE_STUDIO_MARKUP_LOCAL_OBJECT)
        const bool sameView=sender&&sender==gameMarkupOwner_;
        const auto scopeCurrent=[&] {
            if(!game_||!gameMarkupScope_||!game_->markupActive()||
               gameMarkupScope_->runtimeEpoch!=game_->runtimeEpoch()||
               gameMarkupLaunchProject_!=session_->workspace().project.dir)return false;
            const auto current=markupProjectHash(gameMarkupLaunchProject_);
            return current&&*current==gameMarkupScope_->projectHash;
        };
        if(gameMarkupOwner_&&game_->markupActive()&&!sameView&&action!="start")
            throw std::runtime_error("MARKUP belongs to another native view");
        if(gameMarkupConfirming_&&action!="status")
            throw std::runtime_error("Wait for the native MARKUP confirmation");
        const auto outcomeAvailable=[&] {
            const auto& outcome=game_->markupObjectOutcome();
            return sameView&&game_->markupActive()&&gameMarkupOutcomeArchive_&&outcome&&outcome->valid()&&
                gameMarkupOutcomeArchive_->project==session_->workspace().project.dir&&
                gameMarkupOutcomeArchive_->lease==game_->markupLease()&&
                gameMarkupOutcomeArchive_->before==outcome->beforeFrame&&gameMarkupOutcomeArchive_->tick==outcome->tick&&
                outcome->beforeFrame.epoch==game_->runtimeEpoch();
        };
        const auto outcomeFrameAvailable=[&] {
            if(!outcomeAvailable())return false;
            const auto* frame=game_->markupFrame();
            const auto& outcome=*game_->markupObjectOutcome();
            return frame&&frame->key==outcome.finalFrame&&frame->tick==outcome.tick;
        };
        const auto requireLocal=[&] {
            if(!sameView||!senderFocused||!game_||projectLoading_||
               params.getStr("lease")!=game_->markupLease()||
               params.getStr("expectedEpoch")!=std::to_string(game_->runtimeEpoch())||
               params.getStr("expectedProject")!=session_->workspace().project.dir)
                throw std::runtime_error("MARKUP local approval context changed");
        };
        const auto confirm=[&](const std::string& title,const std::string& body,const std::string& verb){
            struct Guard {bool& busy;explicit Guard(bool& b):busy(b){busy=true;}~Guard(){busy=false;}};
            Guard guard(gameMarkupConfirming_);
            return platform_.confirmDiscardChanges(title,body,verb);
        };
#else
        (void)sender;(void)senderFocused;
#endif
        if(action=="start") {
            if(!gamePlacement_.visible||!platform_.surfaceDrawable(StudioSurface::Game))
                throw std::runtime_error("Show the Game viewport before starting MARKUP");
            if(!game_->beginMarkupCapture())
                throw std::runtime_error(game_->markupCaptureError().empty()?"MARKUP is already active. Close it or wait for its lease to expire.":game_->markupCaptureError());
            gameMarkupPreview_.reset();
            if(!panelInputProfileLoaded_){
            panelInputProfileLoaded_=true;
            if(!loadPanelInputProfile(panelInputOwners_))platform_.log("Invalid Studio panel input profile; using defaults");
        }
            gameMarkupDrawing_.start(sender,game_->markupLease(),panelInputOwners_.profile());
            (void)markupFreshRecheck_.begin(sender,senderFocused,session_->workspace().project.dir,"game",game_->markupLease(),platform_.now());
#if !defined(NDEBUG)
            gameMarkupScope_.reset();
            gameMarkupOwner_=sender;
            gameMarkupDelivery_.clear();
            gameMarkupOutcomeArchive_.reset();
#if defined(AIVERSE_STUDIO_MARKUP_BUILD_SHA)
            if(gameMarkupLaunchHash_&&gameMarkupLaunchProject_==session_->workspace().project.dir) {
                const auto current=markupProjectHash(gameMarkupLaunchProject_);
                const auto nonce=markupSessionNonce();
                if(current&&nonce)gameMarkupScope_=markupNativeScope(AIVERSE_STUDIO_MARKUP_BUILD_SHA,
                    *gameMarkupLaunchHash_,*current,*nonce,game_->runtimeEpoch());
            }
#endif
#endif
        } else {
            const auto lease=params.getStr("lease");
            if(lease.empty()||lease.size()>48||lease!=game_->markupLease()) {
                if(action=="status"||action=="close") {
                    result.set("active",Json::fromBool(false));
                    result.set("ready",Json::fromBool(false));
                    result.set("error",Json::string(game_->markupCaptureError()));
                    return result;
                }
                throw std::runtime_error("MARKUP lease expired or changed");
            }
            if(action=="close") {
                gameMarkupDrawing_.clear();
                markupFreshRecheck_.cancelCapture("game");
                gameMarkupPreview_.reset();
#if !defined(NDEBUG)
                gameMarkupScope_.reset();
#endif
                if(!game_->endMarkupCapture())throw std::runtime_error("Game owner refused to resume. Retry Close or Stop the game.");
            } else {
                if(!game_->renewMarkupLease(lease))throw std::runtime_error("MARKUP lease expired");
#if !defined(NDEBUG) && defined(AIVERSE_STUDIO_MARKUP_LOCAL_OBJECT)
                const bool transactionActive=game_->markupObjectStatus().getBool("active");
                if(action=="objectPreview") {
                    requireLocal();
                    if(transactionActive||!scopeCurrent()||!gameMarkupPreview_||
                       !params["objectReviewId"].isString()||!params["previewId"].isString()||
                       gameMarkupPreview_->id!=params.getStr("previewId")||
                       !game_->markupRefreshAvailable())
                        throw std::runtime_error("Review a fresh local Object draft first");
                    const auto* frame=game_->markupFrame();
                    if(!frame||!gameMarkupDelivery_.matches(sender,lease,frame->key))
                        throw std::runtime_error("Review the current native frame first");
                    const StudioMarkupReviewBinding binding{session_->workspace().project.dir,lease,
                        gameMarkupPreview_->id,frame->key,frame->tick};
                    auto review=gameMarkupPreview_->objectReview.take(params.getStr("objectReviewId"),binding);
                    if(!review)throw std::runtime_error("Object review expired or already used");
                    const auto gate=gameMarkupPreview_->inspectGate;
                    const auto nativeScope=*gameMarkupScope_;
                    const auto description=review->draft.getStr("target")+" · "+
                        review->request.getStr("component")+"."+review->request.getStr("field")+"\n"+
                        review->draft.getStr("before")+" -> "+review->draft.getStr("proposed")+
                        "\nPreview changes the paused local simulation. Roll back to restore it.";
                    if(!confirm("Preview local Object change?",description,"Preview")) {
                        result.set("message",Json::string("Preview cancelled; review again."));
                    } else {
                        requireLocal();
                        if(gameMarkupOwner_!=sender||!scopeCurrent()||*gameMarkupScope_!=nativeScope||
                           !game_->renewMarkupLease(lease)||!game_->markupFrame()||
                           game_->markupFrame()->key!=binding.frame||game_->markupFrame()->tick!=binding.tick)
                            throw std::runtime_error("Object review changed during confirmation");
                        // Cache only the native reviewed, already redacted export.
                        // No raw frame is retained by the archive. Save requires a
                        // separate user action after the owner has resolved.
                        if(!gameMarkupPreview_||gameMarkupPreview_->id!=binding.previewId||
                           gameMarkupPreview_->lease!=lease)
                            throw std::runtime_error("Reviewed feedback changed during confirmation");
                        auto& source=*gameMarkupPreview_;
                        const auto feedbackId=StudioMarkupHistory::digest(
                            StudioMarkupHistory::encode({"game",source.text,source.png}));
                        const auto edit=markup::scrubText(review->draft.getStr("target")+" · "+
                            review->request.getStr("component")+"."+review->request.getStr("field")+"\n"+
                            review->draft.getStr("before")+" -> "+review->draft.getStr("proposed"),source.scrubTerms);
                        gameMarkupOutcomeArchive_=MarkupOutcomeArchive{binding.project,lease,nativeScope.buildSha,
                            nativeScope.projectHash,feedbackId,edit,source.png,binding.frame,binding.tick,source.scrubTerms};
                        gameMarkupPreview_.reset();gameMarkupDelivery_.clear();
                        if(!game_->markupObjectPreview(nativeScope,gate,review->request,review->draft))
                            throw std::runtime_error("Object Preview refused; check transaction status for recovery");
                    }
                } else if(action=="objectAccept"||action=="objectRollback") {
                    requireLocal();
                    const auto status=game_->markupObjectStatus();
                    const auto patch=params.getStr("patchId");
                    if(!params["patchId"].isString()||!livepatch::hexId(patch,32)||
                       patch!=status.getStr("patchId")||!status.getBool("active"))
                        throw std::runtime_error("Object transaction changed");
                    if(action=="objectRollback") {
                        gameMarkupDelivery_.clear();
                        if(!status.getBool("rollbackAvailable")||!game_->markupObjectRollback(patch))
                            throw std::runtime_error("Object rollback refused; inspect recovery status or Stop");
                    } else {
                        const auto serial=params.getStr("serial");
                        const auto* frame=game_->markupFrame();
                        if(!params["serial"].isString()||!frame||serial!=std::to_string(frame->key.serial)||
                           !status.getBool("acceptAvailable")||!scopeCurrent()||
                           !gameMarkupDelivery_.matches(sender,lease,frame->key))
                            throw std::runtime_error("Verified Object frame unavailable");
                        const auto key=frame->key;
                        if(confirm("Accept local Object change?","Keep the verified change in this running simulation? This does not save the authored project.","Accept")) {
                            requireLocal();
                            if(gameMarkupOwner_!=sender||!scopeCurrent()||!game_->renewMarkupLease(lease)||
                               !game_->markupFrame()||game_->markupFrame()->key!=key||
                               !gameMarkupDelivery_.matches(sender,lease,key)||
                               !game_->markupObjectAccept(patch,serial))
                                throw std::runtime_error("Object acceptance refused; inspect recovery status");
                        } else result.set("message",Json::string("Accept cancelled."));
                    }
                } else if(action=="historyReviewOutcome") {
                    requireLocal();
                    if(gameMarkupOutcomeArchive_){
                        gameMarkupOutcomeArchive_->finalPng.clear();
                        gameMarkupOutcomeArchive_->finalReviewId.clear();
                        gameMarkupOutcomeArchive_->finalReviewFrame={};
                    }
                    if(transactionActive||!outcomeFrameAvailable())
                        throw std::runtime_error("Verified final Object frame unavailable");
                    const auto* frame=game_->markupFrame();
                    if(!params["serial"].isString()||params.getStr("serial")!=std::to_string(frame->key.serial)||
                       !gameMarkupDelivery_.matches(sender,lease,frame->key))
                        throw std::runtime_error("Review the current final frame first");
                    const auto& rects=params["redactions"];
                    if(!rects.isArray()||rects.size()>markup::Redactions::MaxRects)
                        throw std::runtime_error("Invalid final-frame redaction list");
                    markup::Redactions redactions;
                    for(const auto& rect:rects.items()){
                        if(!rect.isArray()||rect.size()!=2||
                           !redactions.addRect({studioMarkupPoint(rect.items()[0]),studioMarkupPoint(rect.items()[1])}))
                            throw std::runtime_error("Invalid final-frame redaction rectangle");
                    }
                    auto image=markup::attachmentImage(frame->key,frame->rgba,{},1280);
                    if(!image)throw std::runtime_error("Final Object image conversion failed");
                    // Never reuse masks from the before frame implicitly.
                    markup::applyRedactions(*image,redactions.rects());
                    auto png=encodePng(image->rgba,image->width,image->height);
                    if(png.empty()||png.size()>StudioMarkupHistory::MaxPng)
                        throw std::runtime_error("Final Object image limit exceeded");
                    auto& archive=*gameMarkupOutcomeArchive_;
                    const auto& outcome=*game_->markupObjectOutcome();
                    archive.finalReviewId=StudioMarkupHistory::digest(std::string(outcome.id())+png);
                    archive.finalReviewFrame=frame->key;
                    archive.finalPng=std::move(png);
                    result.set("outcomeReviewId",Json::string(archive.finalReviewId));
                    result.set("image",Json::string("data:image/png;base64,"+editor::base64Encode(archive.png)));
                    result.set("finalImage",Json::string("data:image/png;base64,"+editor::base64Encode(archive.finalPng)));
                    result.set("serial",Json::string(std::to_string(frame->key.serial)));
                } else if(action=="historySaveOutcome") {
                    requireLocal();
                    if(transactionActive||!outcomeAvailable())
                        throw std::runtime_error("Verified terminal Object outcome unavailable");
                    const auto& archive=*gameMarkupOutcomeArchive_;
                    const auto& outcome=*game_->markupObjectOutcome();
                    const auto mode=params.getStr("mode");
                    const bool pair=mode=="comparison";
                    if(!pair&&mode!="metadata")throw std::runtime_error("Choose an explicit local archive mode");
                    if(pair&&(!outcomeFrameAvailable()||!params["outcomeReviewId"].isString()||
                       archive.finalReviewId.empty()||params.getStr("outcomeReviewId")!=archive.finalReviewId||
                       archive.finalReviewFrame!=outcome.finalFrame||archive.finalPng.empty()))
                        throw std::runtime_error("Review the verified redacted comparison before saving");
                    const auto state=outcome.kind==StudioMarkupObjectOutcome::Kind::Accepted?"Accepted":"Rolled back (restored frame verified)";
                    std::ostringstream report;report.imbue(std::locale::classic());
                    report<<"MARKUP Object outcome: "<<state<<"\n"<<archive.text
                          <<"\nSource feedback content ID: "<<archive.feedbackId
                          <<"\nPatch: "<<outcome.id()<<"\nBuild: "<<archive.buildSha
                          <<"\nProject manifest SHA-256: "<<archive.projectHash
                          <<"\nRuntime epoch: "<<outcome.beforeFrame.epoch<<"\nTick: "<<outcome.tick
                          <<"\nBefore frame serial: "<<outcome.beforeFrame.serial
                          <<"\nFinal verified frame serial: "<<outcome.finalFrame.serial
                          <<"\nBefore checksum: "<<outcome.before.checksum<<" / commands: "<<outcome.before.executedCommands
                          <<"\nFinal checksum: "<<outcome.final.checksum<<" / commands: "<<outcome.final.executedCommands
                          <<(pair?"\nImages: reviewed redacted before annotation and separately reviewed final verified frame.\n":
                                  "\nImage: reviewed redacted annotation before the edit; no final image saved.\n")
                          <<"Local runtime outcome only; not a project save or replay.";
                    auto history=localMarkupHistory(archive.project);
                    result.set("historyId",Json::string(history.save({"game",
                        markup::scrubText(report.str(),archive.scrubTerms),archive.png,pair?archive.finalPng:std::string{}})));
                    result.set("message",Json::string("Verified Object outcome saved locally."));
                } else if(transactionActive&&action!="status"&&action!="frame") {
                    throw std::runtime_error("Resolve the Object transaction before further MARKUP operations");
                } else
#endif
                if(action!="status") {
                    const auto* frame=game_->markupFrame();
                    if(!frame)throw std::runtime_error("MARKUP frame is not ready");
                    if(action=="drawingInput"){
                        result=gameMarkupDrawing_.handle(sender,senderFocused,lease,frame->key,params);
                    }else if(action=="refresh") {
                        if(!params["serial"].isString()||!params["tick"].isString()||
                           !game_->refreshMarkupCapture(params.getStr("serial"),params.getStr("tick")))
                            throw std::runtime_error("Same-tick refresh unavailable or frame changed");
                        gameMarkupPreview_.reset();
                    } else if(action=="frame") {
                        auto image=markup::attachmentImage(frame->key,frame->rgba,{},1280);
                        if(!image)throw std::runtime_error("MARKUP frame conversion failed");
                        auto png=encodePng(image->rgba,image->width,image->height);
                        if(png.empty()||png.size()>8u*1024u*1024u)throw std::runtime_error("MARKUP image limit exceeded");
                        result.set("image",Json::string("data:image/png;base64,"+editor::base64Encode(png)));
                        result.set("width",Json::number(int64_t(image->width)));
                        result.set("height",Json::number(int64_t(image->height)));
#if !defined(NDEBUG) && defined(AIVERSE_STUDIO_MARKUP_LOCAL_OBJECT)
                        if(sameView)(void)gameMarkupDelivery_.record(sender,lease,frame->key);
#endif
                    } else if(action=="preview") {
                        gameMarkupPreview_.reset();
                        const auto draft=studioMarkupDraft(*frame,params["draft"]);
                        const auto text=markup::agentClipboardText(draft.annotation,{frame->key,frame->tick,{}});
                        auto image=markup::attachmentImage(frame->key,frame->rgba,draft.annotation.strokes,1280);
                        if(!text||!image)throw std::runtime_error("MARKUP export rejected by work or data limits");
                        markup::applyRedactions(*image,draft.redactions.rects());
                        auto png=encodePng(image->rgba,image->width,image->height);
                        if(png.empty()||png.size()>8u*1024u*1024u)throw std::runtime_error("MARKUP export image limit exceeded");
                        std::string context="Studio Game View\n";
                        if(auto owners=game_->markupOwnershipReport(draft.annotation)) {
                            context+="Opaque replay checked against main depth; transparency, HUD and equal-depth ownership are not certified.\n";
                            context+=*owners;
                        } else context+="Marked-pixel ownership: unavailable in Studio for this frame.\n";
                        auto inspectGate=game_->markupInspectorCandidates(draft.annotation);
                        Json candidates=Json::array();
                        for(const auto& ref:inspectGate.refs())candidates.push(Json::string(ref));
                        result.set("inspectCandidates",std::move(candidates));
                        context+="Automatic ECS selection and LivePatch target: unavailable.\n";
                        auto scrubbed=markup::scrubText(context+*text,draft.redactions.terms());
                        auto id=std::to_string(++gameMarkupPreviewSerial_);
                        result.set("previewId",Json::string(id));
                        result.set("text",Json::string(scrubbed));
                        result.set("image",Json::string("data:image/png;base64,"+editor::base64Encode(png)));
                        gameMarkupPreview_=GameMarkupPreview{lease,std::move(id),std::move(scrubbed),std::move(png),std::move(inspectGate)};
                        gameMarkupPreview_->scrubTerms=draft.redactions.terms();
                        (void)markupFreshRecheck_.preview(sender,senderFocused,session_->workspace().project.dir,"game",lease,gameMarkupPreview_->id,frame->key,platform_.now());
                    } else if(action=="inspect") {
                        if(!gameMarkupPreview_||gameMarkupPreview_->lease!=lease||
                           gameMarkupPreview_->id!=params.getStr("previewId")||!params["ref"].isString())
                            throw std::runtime_error("Review a current MARKUP preview before inspecting");
                        const auto detail=game_->markupInspect(gameMarkupPreview_->inspectGate,params.getStr("ref"));
                        auto inspection=detail.dump(2);
                        if(inspection.size()>256u*1024u)throw std::runtime_error("MARKUP inspector result exceeds the local display limit");
                        result.set("inspection",Json::string(std::move(inspection)));
                        result.set("livePatchFields",detail["livePatchFields"]);
                    } else if(action=="objectDraft") {
                        // Only the native, canonical result is retained; never
                        // trust a draft payload supplied by the WebView.
                        if(gameMarkupPreview_)gameMarkupPreview_->objectReview.clear();
                        if(!gameMarkupPreview_||gameMarkupPreview_->lease!=lease||
                           gameMarkupPreview_->id!=params.getStr("previewId"))
                            throw std::runtime_error("Review a current MARKUP preview before drafting");
#if !defined(NDEBUG)
                        if(gameMarkupScope_) {
                            const auto current=markupProjectHash(gameMarkupLaunchProject_);
                            if(!current||*current!=gameMarkupScope_->projectHash||
                               gameMarkupLaunchProject_!=session_->workspace().project.dir||
                               gameMarkupScope_->runtimeEpoch!=game_->runtimeEpoch())gameMarkupScope_.reset();
                        }
#endif
                        const auto draft=game_->markupObjectDraft(gameMarkupPreview_->inspectGate,params);
                        Json request=Json::object();
                        for(const auto* field:{"ref","component","field","expectedCurrent","proposed"})
                            request.set(field,Json::string(params.getStr(field)));
                        if(gameMarkupObjectReviewSerial_==UINT64_MAX)
                            throw std::runtime_error("MARKUP review ID exhausted; restart Studio");
                        const auto id=std::to_string(++gameMarkupObjectReviewSerial_);
                        const StudioMarkupReviewBinding binding{session_->workspace().project.dir,
                            lease,gameMarkupPreview_->id,frame->key,frame->tick};
                        if(!gameMarkupPreview_->objectReview.issue(id,binding,std::move(request),draft))
                            throw std::runtime_error("MARKUP review binding refused");
                        result.set("objectDraft",draft);
                        result.set("objectReviewId",Json::string(id));
                    } else if(action=="historyList"||action=="historyOpen"||action=="historyDelete") {
                        result=markupHistoryRead(session_->workspace().project.dir,params);
                    } else if(action=="historySave"||action=="copyText"||action=="copyImage") {
                        if(!gameMarkupPreview_||gameMarkupPreview_->lease!=lease||
                           gameMarkupPreview_->id!=params.getStr("previewId"))
                            throw std::runtime_error("Prepare and review a new MARKUP preview first");
                        if(action=="historySave"){
                            auto history=localMarkupHistory(session_->workspace().project.dir);
                            const auto captureId=history.save({"game",gameMarkupPreview_->text,gameMarkupPreview_->png});
                            result.set("historyId",Json::string(captureId));
                            result.set("message",Json::string(saveFreshMarkupReceipt(sender,senderFocused,"game",*gameMarkupPreview_,frame->key,captureId)));
                        } else if(action=="copyText") {
                            platform::setClipboardText(gameMarkupPreview_->text);
                            result.set("message",Json::string("Text clipboard write requested. Select the preview text if clipboard is unavailable."));
                        } else {
#if !defined(NDEBUG)
                            const auto& png=gameMarkupPreview_->png;
                            if(!platform::setClipboardPng(std::vector<uint8_t>(png.begin(),png.end())))
                                throw std::runtime_error("Image clipboard unavailable on this host");
                            result.set("message",Json::string("Annotated image copied."));
#else
                            throw std::runtime_error("Image clipboard requires a Debug Studio host.");
#endif
                        }
                    } else throw std::runtime_error("Unknown MARKUP operation");
                }
            }
        }
        result.set("active",Json::fromBool(game_->markupActive()));
        result.set("ready",Json::fromBool(game_->markupFrame()!=nullptr));
        result.set("refreshAvailable",Json::fromBool(game_->markupRefreshAvailable()));
#if !defined(NDEBUG)
        // Status remains visible during a pending/failed verified readback.
        // No publication route is enabled by this read-only response.
        result.set("objectTransaction",game_->markupObjectStatus());
#if defined(AIVERSE_STUDIO_MARKUP_LOCAL_OBJECT)
        result.set("objectOutcomeAvailable",Json::fromBool(outcomeAvailable()));
        result.set("objectOutcomeFrameAvailable",Json::fromBool(outcomeFrameAvailable()));
        result.set("objectScopeAvailable",Json::fromBool(gameMarkupOwner_==sender&&sender&&gameMarkupScope_&&
            game_->markupActive()&&gameMarkupScope_->runtimeEpoch==game_->runtimeEpoch()));
#else
        result.set("objectScopeAvailable",Json::fromBool(false));
#endif
        // Scope is native-only: never serialize the nonce or project identity.
#endif
        result.set("lease",Json::string(game_->markupLease()));
        result.set("error",Json::string(game_->markupCaptureError()));
        if(const auto* frame=game_->markupFrame()) {
            result.set("epoch",Json::string(std::to_string(frame->key.epoch)));
            result.set("serial",Json::string(std::to_string(frame->key.serial)));
            result.set("tick",Json::string(std::to_string(frame->tick)));
        }
        return result;
    });
    if (method == "studio.gameStart" || method == "studio.gameStop" || method == "studio.gameState" ||
        method == "studio.gameControl" || method == "studio.gameDevice") return answer([&] {
        auto ensureGame = [&] { if (!game_) game_ = std::make_unique<StudioGameSurface>(platform_.createDevice(StudioSurface::Game)); };
        if (method == "studio.gameDevice") {
            const auto profile = StudioGameDevice::parse(params);
            ensureGame();
            game_->setDevice(profile);
            platform_.gameDeviceChanged(gameState());
        } else if (method == "studio.gameStart") {
            const auto entry = params.getStr("entry");
            if (entry != "map" && entry != "menu") throw std::runtime_error("Invalid game entry");
            std::optional<uint8_t> seat;
            if (params.has("localSeat")) {
                if (!sameDocumentScope(params["scope"],session_->graphDocumentScope())) throw std::runtime_error("Map changed. Choose a player again.");
                const double value=params["localSeat"].toDouble(-1);
                if (!params["localSeat"].isNumber() || !(value>=0 && value<=255) || value!=std::floor(value))
                    throw std::runtime_error("Invalid local seat");
                seat=static_cast<uint8_t>(value);
            }
            auto plan = studioGameLaunch(session_->workspace(), entry == "map",seat);
            if (entry == "map" && params.getBool("fromScene") && preview_) {
                const auto cam = onScene([&] { return preview_->cameraState(); });
                plan.camera = std::array<float, 5>{cam.target.x, cam.target.z, cam.distance, float(cam.pitch * 57.29578), float(cam.yaw * 57.29578)};
            }
            startGame(plan);
        } else if (method == "studio.gameStop") {
            stopGame();
        } else if (method == "studio.gameControl") {
            if (!game_) throw std::runtime_error("No game is running");
            clearPlayReviews();
            const auto action=params.getStr("action");
            if(action=="restart"){
                restartGame();
            }else if(action=="setSpeed"){
                game_->setSimulationSpeed(params["speed"].isNumber() ? params["speed"].toDouble() : 0);
            }else game_->control(action);
            if(action=="checkpointRestore"){
                wpLiveSnapshot_=Json();wpLiveRefresh_=0;rebuildOverlay();
            }
        }
        auto state = gameState(method == "studio.gameState" && params.getBool("scriptErrors"));
        if (method == "studio.gameState" && params.has("statisticsProject")) {
            if (params.getStr("statisticsProject") != session_->workspace().project.dir)
                throw std::runtime_error("Statistics project changed");
            if (game_) state.set("playerHistory",game_->playerHistory(params.getInt("afterTick",-1),params.getStr("epoch")));
        }
        if (method == "studio.gameState" && params.has("geometryProject")) {
            const auto& project = session_->workspace().project.dir;
            if (params.getStr("geometryProject") != project) throw std::runtime_error("Geometry project changed");
            if (game_)state.set("geometry",game_->staticGeometryReport(session_->workspace()));
            if (preview_ && placement_.visible && state["geometry"].isNull()) {
                const auto file=editor::configuredGeometryScene(session_->workspace());
                auto authored=onScene([&]{return preview_->staticGeometryReport(project,file);});
                if(!authored.isNull()) {
                    state.set("geometrySource",Json::string("Scene"));
                    state.set("geometry",std::move(authored));
                }
            }
        }
        return state;
    });
    if(method=="studio.portFolder"){
        const auto id=req["id"];
        auto alive=alive_;
        platform_.chooseFolder("Choose project folder","",[this,alive,id](std::string folder){
            if(!*alive)return;
            Json reply=Json::object();reply.set("id",id);reply.set("result",Json::string(folder));sendReply(reply);
        });
        return true;
    }
    if(method=="studio.projectPort"){
        const auto id=req["id"];
        const auto operation=params.getStr("action");
        if(projectLoading_ || portJobActive_ || (operation!="scan" && operation!="import")){
            sendError(id,"Project import unavailable or already running");return true;
        }
        portJobActive_=true;
        auto result=std::make_shared<Json>();
        auto error=std::make_shared<std::string>();
        auto alive=alive_;
        platform_.runInBackground([operation,params,engine=session_->workspace().engineDir,result,error]{
            try{
                Json input=Json::object();
                input.set("path",params["path"]);
                if(operation=="import")for(const char* key:{"out","mode","scale"})input.set(key,params[key]);
                const Json report=editor::runProjectPort(engine,operation,input);
                *result=Json::object();
                for(const char* key:{"ok","engine","version","summary","counts","error","errors","destination"})
                    if(report.has(key))result->set(key,report[key]);
                if(operation=="scan"){
                    Json counts=report["counts"].isObject()?report["counts"]:Json::object();
                    for(const char* key:{"assets","scenes","scripts"})if(report[key].isArray())counts.set(key,Json::number(int64_t(report[key].size())));
                    result->set("counts",counts);
                }
            }catch(const std::exception& e){*error=e.what();}
        },[this,alive,id,result,error,operation]{
            if(!*alive)return;
            portJobActive_=false;
            if(!error->empty()){sendError(id,*error);return;}
            if(operation=="import" && result->getBool("ok",true) && !result->has("error"))
                importedProject_=result->getStr("destination");
            Json reply=Json::object();reply.set("id",id);reply.set("result",std::move(*result));sendReply(reply);
        });
        return true;
    }
    if(method=="studio.openImported"){
        if(projectLoading_ || importedProject_.empty() || params.getStr("dir")!=importedProject_){
            sendError(req["id"],"Import the destination before opening it");return true;
        }
        const auto id=req["id"].integer();
        if(!confirmClose())sendProjectCancelled(id);else openProject(importedProject_,id);
        return true;
    }
    if (method == "studio.pluginManager" || method == "studio.pluginProgress" || method == "studio.pluginWindows" || method == "studio.pluginWindow" ||
        method == "studio.pluginRuntime" || method == "studio.pluginModule" ||
        method == "studio.hubTemplates" || method == "studio.wizardPlan") {
        // Catalog requests, plugin file verification and scanning the chosen artwork folder can all take time.
        const int64_t requestId = req["id"].integer();
        auto result = std::make_shared<Json>();
        auto error = std::make_shared<std::string>();
        auto alive = alive_;
        platform_.runInBackground(
            [engineDir = session_->workspace().engineDir, approvedArt = session_->wizardArtDir(), method, params, result, error] {
                try {
                    if (method == "studio.pluginManager") *result = editor::manageStudioPlugins(engineDir, params.getStr("action"),
                        params.getStr("action") == "install_local" ? params.getStr("path") : params.getStr("id"));
                    else if (method == "studio.pluginProgress") *result = editor::manageStudioPlugins(engineDir, "progress");
                    else if (method == "studio.pluginWindows") *result = editor::studioPluginWindows();
                    else if (method == "studio.pluginRuntime") *result = editor::studioPluginRuntime();
                    else if (method == "studio.pluginModule") *result = editor::studioPluginModule(params.getStr("plugin"));
                    else if (method == "studio.pluginWindow") *result = editor::studioPluginWindow(params.getStr("plugin"), params.getStr("window"));
                    else if (method == "studio.wizardPlan") *result = editor::planGame(engineDir, studioWizardSpec(engineDir, params, approvedArt));
                    else *result = hubTemplatesJson(engineDir, params);
                }
                catch (const std::exception& e) { *error = e.what(); }
            },
            [this, alive, requestId, result, error] {
                if (!*alive) return;
                Json reply = Json::object();
                reply.set("id", Json::number(requestId));
                if (!error->empty()) reply.set("error", Json::string(*error));
                else reply.set("result", *result);
                sendReply(reply);
            });
        return true;
    }
    if (method == "studio.wizardDictation") {
        Json reply = Json::object(); reply.set("id", req["id"]);
        reply.set("result", wizardDictation_.handle(params));
        if (params.getStr("action") == "start") platform_.dictationStarted();
        sendReply(reply);
        return true;
    }
    if (method == "studio.wizardFetchArt") {
        const auto id = req["id"];
        const std::string url = params.getStr("url");
        if (url.empty() || url.size() > 8192) { sendError(id, "Enter an artwork link"); return true; }
        auto dir = std::make_shared<std::string>();
        auto error = std::make_shared<std::string>();
        auto alive = alive_;
        const auto sourceRequest = ++wizardArtRequest_;
        platform_.runInBackground([engine = session_->workspace().engineDir, url, dir, error] {
            try { *dir = editor::fetchWizardArt(engine, url, editor::wizardStagingDir(), error.get()); }
            catch (const std::exception& e) { *error = e.what(); }
        }, [this, alive, sourceRequest, id, dir, error] {
            if (!*alive) return;
            if (sourceRequest != wizardArtRequest_) { sendError(id, "Another artwork source was chosen"); return; }
            if (dir->empty()) { sendError(id, error->empty() ? "Could not download artwork" : *error); return; }
            session_->setWizardArtDir(*dir);
            Json result = Json::object(); result.set("dir", Json::string(*dir));
            Json reply = Json::object(); reply.set("id", id); reply.set("result", result); sendReply(reply);
        });
        return true;
    }
    if (method == "studio.wizardArt") {
        const auto id = req["id"];
        auto alive = alive_;
        const auto sourceRequest = ++wizardArtRequest_;
        platform_.chooseFolder("Choose a folder with artwork, models or audio", session_->wizardArtDir(),
            [this, alive, id, sourceRequest](std::string folder) {
                if (!*alive) return;
                if (sourceRequest != wizardArtRequest_) { sendError(id, "Another artwork source was chosen"); return; }
                if (!folder.empty()) session_->setWizardArtDir(folder);
                Json result = Json::object(); result.set("dir", Json::string(folder));
                Json reply = Json::object(); reply.set("id", id); reply.set("result", result); sendReply(reply);
            });
        return true;
    }
    if (method == "studio.wizardCreate") {
        const auto id = req["id"];
        if (wizardCreating_) { sendError(id, "A game is already being created"); return true; }
        const auto engine = session_->workspace().engineDir;
        auto spec = studioWizardSpec(engine, params, session_->wizardArtDir());
        if (spec.title.empty() || spec.title.size() > 120) { sendError(id, "Give the game a title of up to 120 bytes"); return true; }
        wizardCreating_ = true;
        auto alive = alive_;
        const auto epoch = packageProjectEpoch_;
        platform_.chooseFolder("Choose the parent folder for " + spec.title, editor::defaultProjectsDir(),
            [this, alive, id, engine, epoch, spec](std::string parent) mutable {
                if (!*alive) return;
                if (parent.empty()) { wizardCreating_ = false; sendProjectCancelled(id.integer()); return; }
                spec.location = parent;
                auto dir = std::make_shared<std::string>();
                auto error = std::make_shared<std::string>();
                platform_.runInBackground([engine, spec, dir, error] {
                    try {
                        editor::Workspace workspace;
                        workspace.engineDir = engine;
                        editor::GameMaker maker(workspace, spec);
                        const auto report = maker.runAll();
                        if (maker.failed()) {
                            *error = report.getStr("error", "Game generation failed");
                            if (!maker.projectDir().empty()) *error += " (project folder: " + maker.projectDir() + ")";
                        }
                        else *dir = maker.projectDir();
                    } catch (const std::exception& e) { *error = e.what(); }
                }, [this, alive, id, dir, error, epoch] {
                    if (!*alive) return;
                    wizardCreating_ = false;
                    if (dir->empty()) { sendError(id, error->empty() ? "Game generation failed" : *error); return; }
                    if (epoch != packageProjectEpoch_ || projectLoading_ || !confirmClose()) {
                        sendError(id, "Game created at " + *dir + ". Open it from Project Hub."); return;
                    }
                    openProject(*dir, id.integer());
                });
            });
        return true;
    }
    if (method == "studio.hubOpen" || method == "studio.hubCreate") {
        // Project hub: open a RECENT project (only folders the registry lists, never a path from JavaScript
        // alone), or copy a template into a folder the user picks in a native dialog, then open it.
        const int64_t requestId = req["id"].integer();
        if (projectLoading_) { sendError(req["id"], "A project is loading"); return true; }
        if (!confirmClose()) { sendProjectCancelled(requestId); return true; }
        if (method == "studio.hubOpen") {
            const std::string dir = params.getStr("dir");
            bool listed = false;
            for (const auto& p : editor::recentProjects()) if (p.dir == dir && p.exists) listed = true;
            if (!listed) { sendError(req["id"], "This project is not in the recent list"); return true; }
            openProject(dir, requestId);
            return true;
        }
        const std::string name = params.getStr("name"), templ = params.getStr("template");
        if (name.empty() || name.size() > 120) { sendError(req["id"], "Give the project a name"); return true; }
        bool known = false;
        if (editor::isCatalogTemplate(templ)) {   // a catalog template package: its id is checked by aiverse_pkg.py
            known = templ.size() > 4 && templ.size() < 70 &&
                    templ.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-", 4) == std::string::npos;
        }
        for (const auto& t : editor::listTemplates(session_->workspace().engineDir)) if (t.id == templ) known = true;
        if (!known) { sendError(req["id"], "Unknown template"); return true; }
        const std::string location = editor::defaultProjectsDir();
        std::error_code ec;
        fs::create_directories(fs::path(location), ec);
        auto alive = alive_;
        platform_.chooseFolder("Choose where to create “" + name + "”", location, [this, alive, requestId, name, templ](std::string folder) {
            if (!*alive) return;
            if (folder.empty()) { sendProjectCancelled(requestId); return; }
            // Copying or downloading a template package can take a while: do it off the UI thread.
            auto dir = std::make_shared<std::string>();
            auto error = std::make_shared<std::string>();
            platform_.runInBackground(
                [engineDir = session_->workspace().engineDir, templ, name, folder, dir, error] {
                    try { *dir = editor::createProject(engineDir, templ, name, folder, "", error.get()); }
                    catch (const std::exception& e) { *error = e.what(); }
                },
                [this, alive, requestId, dir, error] {
                    if (!*alive) return;
                    if (dir->empty()) {
                        sendError(Json::number(requestId), error->empty() ? "Could not create the project" : *error);
                        return;
                    }
                    openProject(*dir, requestId);
                });
        });
        return true;
    }
    if (method == "studio.openProject") {
        // The path is chosen in a native dialog, never accepted from untrusted JavaScript.
        const int64_t requestId = req["id"].integer();
        const auto& ws = session_->workspace();
        if ((ws.map.dirty || ws.project.rulesDirty || ws.project.manifestDirty) &&
            !platform_.confirmDiscardChanges("Discard unsaved AIVERSE changes?",
                "Opening another project discards unsaved map and project changes.", "Discard and Open")) {
            sendProjectCancelled(requestId);
            return true;
        }
        auto alive = alive_;
        platform_.chooseProject([this, alive, requestId](std::string path) {
            if (!*alive) return;
            if (path.empty()) sendProjectCancelled(requestId);
            else openProject(path, requestId); // replies when the background load finishes
        });
        return true;
    }
    if (!session_->workspace().project.dir.empty()) {
        if (method == "studio.saveAs" || (method == "studio.save" && session_->workspace().map.path.empty())) {
            const int64_t requestId = req["id"].integer();
            auto alive = alive_;
            platform_.chooseSaveFile(session_->workspace().project.dir + "/maps", "scene.json", [this, alive, requestId](std::string file) {
                if (!*alive) return;
                Json r = Json::object();
                r.set("id", Json::number(requestId));
                r.set("method", Json::string("studio.snapshot"));
                Json reply = session_->dispatch(r);
                if (!file.empty()) {
                    try {
                        reply.set("result", session_->saveMapAs(file));
                        sendEvent("document.changed", "");
                    } catch (const std::exception& error) {
                        reply = Json::object();
                        reply.set("id", Json::number(requestId));
                        reply.set("error", Json::string(error.what()));
                    }
                }
                sendReply(reply);
            });
            return true;
        }
        if ((method == "studio.openMap" || method == "studio.newMap") && !confirmClose()) {
            auto cancelled = req;
            cancelled.set("method", Json::string("studio.snapshot"));
            sendReply(session_->dispatch(cancelled));
            return true;
        }
    }
    if(method=="studio.spectraPackageChoose"){
        if(projectLoading_||session_->workspace().project.dir.empty()){
            sendError(req["id"],"Open a project first");return true;
        }
        const auto project=session_->workspace().project.dir;
        const auto epoch=packageProjectEpoch_;
        const auto requestId=req["id"].integer();
        auto alive=alive_;
        platform_.chooseImportSources(project,[this,alive,project,epoch,requestId](std::vector<fs::path> sources){
            if(!*alive)return;
            Json reply=Json::object();reply.set("id",Json::number(requestId));
            try{
                if(projectLoading_||epoch!=packageProjectEpoch_||session_->workspace().project.dir!=project)
                    throw std::runtime_error("Project changed while choosing package");
                Json result=Json::object();
                if(sources.empty())result.set("cancelled",Json::fromBool(true));
                else{
                    if(sources.size()!=1)throw std::runtime_error("Select one .aivfx package");
                    result=stageSpectraPackage(project,sources.front());
                    sendEventPayload("spectrafx.packageStaged",result);
                }
                reply.set("result",std::move(result));
            }catch(const std::exception& e){reply.set("error",Json::string(e.what()));}
            sendReply(reply);
        });
        return true;
    }
    if (method == "studio.assetImportPreview") {
        // The browser can choose a verified relative DESTINATION only. Source paths come from a native dialog.
        const std::string destination = params.getStr("destination");
        if (destination.size() > 512) { sendError(req["id"], "Invalid import destination"); return true; }
        if (session_->workspace().project.dir.empty()) { sendError(req["id"], "Open a project before importing assets"); return true; }
        const int64_t requestId = req["id"].integer();
        auto alive = alive_;
        platform_.chooseImportSources(session_->workspace().project.dir, [this, alive, requestId, destination](std::vector<fs::path> sources) {
            if (!*alive) return;
            Json reply = Json::object();
            reply.set("id", Json::number(requestId));
            if (sources.empty()) {
                Json cancelled = Json::object();
                cancelled.set("cancelled", Json::fromBool(true));
                reply.set("result", std::move(cancelled));
            } else {
                try {
                    if (sources.size() > 64) throw std::runtime_error("Select at most 64 assets");
                    reply.set("result", session_->previewExternalAssets(sources, destination));
                } catch (const std::exception& error) { reply.set("error", Json::string(error.what())); }
            }
            sendReply(reply);
        });
        return true;
    }
    return false;
}
void StudioHost::afterSessionReply(const Json& req, const Json& reply) {
    reconcileSceneCapture();
    if (reply.has("error")) return;
    const std::string method = req.getStr("method");
    if(method=="studio.openProject"||method=="studio.openMap"||method=="studio.newMap"||method=="studio.hubOpen"||method=="studio.hubCreate"){
        const bool armed=forestPlantArm_.isObject();forestPlantArm_=Json{};
        if(preview_)onScene([&]{preview_->setPlanetSceneBody("","","");});
        if(armed){Json out=Json::object();out.set("cancelled",Json::fromBool(true));sendEventPayload("planetForest.planted",out);}
    }
    if(method=="studio.windSet")sendEvent("wind.changed","");
    if(method=="studio.sceneBrush" && req["params"].size())sendEventPayload("brush.changed",reply["result"]);
    if (method == "studio.select" && platform_.hasFloatingWindows()) sendEvent("selection.changed", ""); // floats follow it
    if (preview_ && (method == "studio.openMap" || method == "studio.newMap")) {
        onScene([&] { preview_->resetCamera(); });
        mapSnapshot_.reset(); rulesSnapshot_.reset();
    }
    if(method=="studio.materialCreate"||method=="studio.materialsToFiles"||method=="studio.materialPatch"||
       (method=="studio.op"&&(req["params"].getStr("op")=="shader_graph_apply" ||
                              req["params"].getStr("op")=="terraweave_photo_import")))sendEvent("assets.changed","");
    if(method=="studio.projectHistoryStep" || method=="studio.rulesSet" ||
       (method=="studio.op" && req["params"].getStr("op")=="terraweave_photo_import"))
        sendEvent("rules.changed","");
    if (method == "studio.materialPreview") {
        materialSurface_.error.clear();
        sendEvent("material.preview", req["params"].getStr("name"));
    }
    if(method=="studio.assetMetaPatch"||method=="studio.assetHistoryStep"||method=="studio.assetTransferCommit"||method=="studio.assetDelete"||method=="studio.assetFolderCreate"||method=="studio.assetTrashApply"||method=="studio.assetHistoryResetApply"||method=="studio.agentBatchApply"||(method=="studio.agentHistoryStep"&&req["params"].getStr("scope")=="assets"))sendEvent("assets.changed", "");
    if (documentChangingMethods().count(method) || (method=="studio.projectRule" && req["params"].has("value")) || ((method == "studio.op" || method == "studio.contextAction") && reply["result"].getBool("changed")))
        sendEvent("document.changed", "");
}
Json StudioHost::openInstalledPreviewPackage(const Json& params){
    if(!*alive_||projectLoading_||!params.isObject()||!params["package"].isString()||
       !params["expectedProject"].isString()||!params["maps"].isArray()||
       params["picking"].type()!=Json::Type::Bool||params.size()!=4)
        throw std::invalid_argument("Invalid installed preview request");
    const auto& ws=session_->workspace();
    const auto project=ws.project.dir;
    const auto lifetime=ws.projectLifetime();
    if(project.empty()||params.getStr("expectedProject")!=project)
        throw std::invalid_argument("Installed preview project changed");
    const auto& requested=params["maps"];
    if(!requested.size()||requested.size()>StudioPreviewPackageScopes::maxMaps)
        throw std::invalid_argument("Approve between one and 32 saved maps");
    StudioPreviewPackageScopes::Grant grant{params.getStr("package"),project,{},params.getBool("picking")};
    editor::PreviewMapReadScope reader(project);
    std::string list;
    for(const auto& item:requested.items()){
        if(!item.isString())throw std::invalid_argument("Invalid approved map");
        const auto map=item.str();
        const auto rel=editor::PreviewMapReadScope::relative(map);
        if(rel.generic_string()!=map||!grant.maps.insert(map).second)
            throw std::invalid_argument("Duplicate or noncanonical approved map");
        for(unsigned char c:map)if(c<32||c==127)throw std::invalid_argument("Invalid map name");
        (void)reader.mapPath(map); // verify actual saved file before prompting
        list+="\n  "+map;
    }
    const auto installed=editor::readInstalledStudioPreviewPackage(editor::studioInstalledPluginRoot(),grant.package);
    if(grant.picking&&!installed.picking)throw std::invalid_argument("Package does not declare picking capability");
    // No persistent authorization and no package-provided project/permission
    // grant. The native user confirmation binds the exact captured HTML bytes.
    const auto description="Open installed SDK "+installed.id+" "+installed.version+
        "\nProject: "+project+"\nRead-only saved maps:"+list+
        "\nPicking / Inspector: "+(grant.picking?"allowed":"denied")+
        "\nHTML SHA-256: "+installed.bodyDigest+
        "\nOpen only if you trust this installation. The package can read the approved rendered maps. No authored edits.";
    Json out=Json::object();
    if(!platform_.confirmDiscardChanges("Allow installed SDK preview?",description,"Open Preview")){
        out.set("opened",Json::fromBool(false));return out;
    }
    if(!*alive_||projectLoading_||session_->workspace().projectLifetime()!=lifetime||
       session_->workspace().project.dir!=project)
        throw std::runtime_error("Project changed during preview approval");
    const auto checked=editor::readInstalledStudioPreviewPackage(editor::studioInstalledPluginRoot(),grant.package);
    if(checked.manifestDigest!=installed.manifestDigest||checked.bodyDigest!=installed.bodyDigest)
        throw std::runtime_error("Package changed during approval; review again");
    openPreviewPackageWindow(grant,installed.body);
    out.set("opened",Json::fromBool(true));out.set("package",Json::string(installed.id));
    out.set("version",Json::string(installed.version));
    return out;
}
void StudioHost::openPreviewPackageWindow(const StudioPreviewPackageScopes::Grant& grant,const std::string& verifiedBody){
    if(!*alive_||projectLoading_||grant.project!=session_->workspace().project.dir||
       verifiedBody.empty()||verifiedBody.size()>4*1024*1024)
        throw std::invalid_argument("Invalid native package preview window");
    platform_.openPreviewPackageWindow(grant,verifiedBody);
}
void StudioHost::handlePackagePreviewMessage(const std::string& json,StudioPreviewWebOwners::View sender,
                                             const std::function<void(const Json&)>& reply,bool senderFocused){
    // No implicit currentWeb, broadcast or ordinary shell fallback.
    if(!reply||!previewPackageScopes_.restricted(sender)||json.size()>1024*1024)return;
    Json req;
    try{req=Json::parse(json);}catch(...){return;}
    if(handlePreviewBridge(req,sender,reply,senderFocused))return;
    if(req["id"].isNumber()){
        Json error=Json::object();error.set("id",req["id"]);
        error.set("error",Json::string("Package view cannot invoke Studio shell operations"));
        reply(error);
    }
}
void StudioHost::reservePreviewPackageView(StudioPreviewWebOwners::View sender){
    if(!previewWebOwners_.sessions(sender).empty())
        throw std::invalid_argument("Package view must be reserved before any preview mounts");
    previewPackageScopes_.reserve(sender);
}
void StudioHost::authorizePreviewPackageView(StudioPreviewWebOwners::View sender,StudioPreviewPackageScopes::Grant grant){
    if(!*alive_||projectLoading_||grant.project!=session_->workspace().project.dir||
       !previewWebOwners_.sessions(sender).empty())
        throw std::invalid_argument("Package preview grant requires active project and empty dedicated view");
    previewPackageScopes_.authorize(sender,std::move(grant));
}
void StudioHost::forgetDestroyedPreviewPackageView(StudioPreviewWebOwners::View sender){
    closePreviewWebView(sender);
    previewPackageScopes_.forgetDestroyed(sender);
}
void StudioHost::closePreviewWebView(StudioPreviewWebOwners::View sender){
    gameMarkupDrawing_.retire(sender);sceneMarkupDrawing_.retire(sender);
    markupAgentReview_.retire(sender);
    markupRecheckReview_.retire(sender);
    markupFreshArmReview_.retire(sender);markupFreshRecheck_.retire(sender);markupRetentionReview_.retire(sender);
#if !defined(NDEBUG) && defined(AIVERSE_STUDIO_MARKUP_LOCAL_OBJECT)
    if(sender&&gameMarkupOwner_==sender){
        gameMarkupOwner_=0;gameMarkupPreview_.reset();gameMarkupScope_.reset();gameMarkupDelivery_.clear();gameMarkupOutcomeArchive_.reset();
        if(game_&&game_->markupActive())(void)game_->endMarkupCapture();
    }
#endif
    if(sender&&sceneInputGeneration_.owner()==sender)cancelScenePointer();
    previewPackageScopes_.revoke(sender);
    for(auto id:previewWebOwners_.sessions(sender)){
        const auto owner=previewWebOwners_.require(sender,id);
        try{closePreviewOwner(owner);}
        catch(const std::exception& e){platform_.log(std::string("Preview WebView retirement: ")+e.what());}
        previewWebOwners_.erase(sender,id);
    }
}
namespace {
StudioHost::PreviewId readPreviewId(const Json& p,const char* key){
            const auto v=p.getStr(key);
            if(!p[key].isString()||v.empty()||v.size()>16||v.find_first_not_of("0123456789")!=std::string::npos)
                throw std::invalid_argument("Invalid preview session id");
            const auto id=std::stoull(v);
            if(!id||id>9007199254740991ULL)throw std::invalid_argument("Invalid preview session id");
            return id;
}
StudioHost::PreviewCamera readPreviewCamera(const Json& p){
            const auto& c=p["camera"];
            if(!c.isObject())throw std::invalid_argument("Preview camera required");
            StudioHost::PreviewCamera out;
            auto number=[&](const char* key){
                if(!c[key].isNumber())throw std::invalid_argument("Invalid preview camera field");
                const auto n=c[key].toDouble();
                if(!std::isfinite(n)||std::abs(n)>1000000)throw std::invalid_argument("Invalid preview camera extent");
                return n;
            };
            out.x=number("x");out.y=number("y");out.z=number("z");out.distance=number("distance");
            out.yaw=number("yaw");out.pitch=number("pitch");
            if(c["ortho"].type()!=Json::Type::Bool)throw std::invalid_argument("Invalid preview projection");
            out.ortho=c.getBool("ortho");
            return out;
}

platform::Key previewDomKey(const std::string& code){
    using K=platform::Key;
    if(code.size()==4&&code.rfind("Key",0)==0&&code[3]>='A'&&code[3]<='Z')return K(int(K::A)+code[3]-'A');
    if(code=="ShiftLeft")return K::LeftShift;
    if(code=="ShiftRight")return K::RightShift;
    return K::Unknown;
}
std::vector<StudioPreviewInput::Sample> readPreviewInput(const Json& p){
    const auto& samples=p["samples"];
    if(samples.type()!=Json::Type::Array||samples.size()>64)throw std::invalid_argument("Invalid preview input batch");
    std::vector<StudioPreviewInput::Sample> out;
    for(const auto& item:samples.items()){
        if(!item.isObject()||item["cancel"].type()!=Json::Type::Bool)throw std::invalid_argument("Invalid preview input sample");
        StudioPreviewInput::Sample s;s.cancel=item.getBool("cancel");
        if(s.cancel){out.push_back(s);continue;}
        auto number=[&](const char* k){if(!item[k].isNumber())throw std::invalid_argument("Invalid preview input field");return item[k].toDouble();};
        const double buttons=number("buttons");
        if(!std::isfinite(buttons)||buttons<0||buttons>7||std::floor(buttons)!=buttons)throw std::invalid_argument("Invalid preview buttons");
        s.buttons=unsigned(buttons);s.dx=number("dx");s.dy=number("dy");s.wheel=number("wheel");s.height=number("height");s.seconds=number("seconds");
        const auto& keys=item["keys"];
        if(keys.type()!=Json::Type::Array||keys.size()>32)throw std::invalid_argument("Invalid preview input keys");
        for(const auto& key:keys.items()){
            if(!key.isString())throw std::invalid_argument("Invalid preview key");
            const auto code=previewDomKey(key.str());
            if(code==platform::Key::Unknown)throw std::invalid_argument("Unsupported preview key");
            s.keys[size_t(code)]=true;
        }
        if(item.has("touch")){
            const auto& t=item["touch"];
            if(!t.isObject()||!t["id"].isNumber()||!t["x"].isNumber()||!t["y"].isNumber())
                throw std::invalid_argument("Invalid preview touch");
            StudioPreviewInput::Touch touch;
            const auto phase=t.getStr("phase");
            using P=StudioPreviewInput::Touch::Phase;
            if(phase=="begin")touch.phase=P::Begin;
            else if(phase=="move")touch.phase=P::Move;
            else if(phase=="end")touch.phase=P::End;
            else if(phase=="cancel")touch.phase=P::Cancel;
            else throw std::invalid_argument("Unknown preview touch phase");
            const double id=t["id"].toDouble();
            if(!std::isfinite(id)||id<0||id>2147483647||std::floor(id)!=id)
                throw std::invalid_argument("Invalid preview touch ID");
            touch.id=int64_t(id);touch.x=t["x"].toDouble();touch.y=t["y"].toDouble();s.touch=touch;
        }
        if(item.has("nativePad")){
            if(item["nativePad"].type()!=Json::Type::Bool||item.has("pad"))throw std::invalid_argument("Invalid native pad request");
            s.nativePad=item.getBool("nativePad");
        }
        if(item.has("pad")){
            const auto& p=item["pad"];
            if(!p.isObject()||p["connected"].type()!=Json::Type::Bool)throw std::invalid_argument("Invalid preview pad");
            StudioPreviewInput::Pad pad;pad.connected=p.getBool("connected");
            if(pad.connected){
                const auto& axes=p["axes"];const auto& buttons=p["buttons"];
                if(!axes.isArray()||axes.size()!=pad.axes.size()||!buttons.isArray()||buttons.size()!=pad.buttons.size())
                    throw std::invalid_argument("Invalid preview pad layout");
                for(size_t i=0;i<pad.axes.size();++i){
                    if(!axes[i].isNumber())throw std::invalid_argument("Invalid preview pad axis");
                    pad.axes[i]=axes[i].toDouble();
                }
                for(size_t i=0;i<pad.buttons.size();++i){
                    if(!buttons[i].isNumber())throw std::invalid_argument("Invalid preview pad button");
                    pad.buttons[i]=buttons[i].toDouble();
                }
            }
            s.pad=pad;
        }
        out.push_back(s);
    }
    return out;
}
Json previewCameraJson(const StudioHost::PreviewCamera& c){
    Json j=Json::object();
    for(const auto& [key,v]:std::initializer_list<std::pair<const char*,double>>{
        {"x",c.x},{"y",c.y},{"z",c.z},{"distance",c.distance},{"yaw",c.yaw},{"pitch",c.pitch}})j.set(key,Json::number(v,6));
    j.set("ortho",Json::fromBool(c.ortho));return j;
}
}
StudioHost::PreviewId StudioHost::previewAgentOwner(uint64_t connection){
    if(!connection||connection>=(uint64_t{1}<<62))throw std::invalid_argument("Invalid preview agent identity");
    return (uint64_t{1}<<62)|connection;
}
void StudioHost::reapPreviewProjects(){
    if(!previewBindings_.empty()&&previewProjectLifetime_!=session_->workspace().projectLifetime()){
        if(!retirePreviewRenderer())platform_.log("Preview project retirement is not yet safe");
    }
}
Json StudioHost::runPreviewAgent(uint64_t connection,const Json& p){
    if(!*alive_||projectLoading_||!p.isObject()||p.has("owner")||p.has("extensionWidget")||
       !p["expectedProject"].isString()||p.getStr("expectedProject").empty()||
       p.getStr("expectedProject")!=session_->workspace().project.dir)
        throw std::invalid_argument("Preview agent project changed or invalid request");
    reapPreviewProjects();
    const auto owner=previewAgentOwner(connection);
    const auto action=p.getStr("action");
    if(action=="closeAll"){closePreviewOwner(owner);return Json::object();}
    if(action=="open"){
        if(p.has("map")&&!p["map"].isString())throw std::invalid_argument("Preview map must be project-relative text");
        size_t count=0;for(const auto& [id,binding]:previewBindings_)if(binding.owner==owner)++count;
        if(count>=2)throw std::invalid_argument("Agent preview session budget exceeded");
        const auto id=openPreviewSession(owner,readPreviewCamera(p),p.getStr("map"));
        Json r=Json::object();r.set("session",Json::string(std::to_string(id)));return r;
    }
    return dispatchPreviewOperation(owner,readPreviewId(p,"session"),action,p,false);
}
Json StudioHost::dispatchPreviewOperation(PreviewId owner,PreviewId id,const std::string& action,const Json& p,bool web,bool allowInputPick,bool senderFocused){
    requirePreviewBinding(owner,id);
    Json result=Json::object();
            if(action=="update"){updatePreviewSession(owner,id,readPreviewCamera(p));requirePreviewBinding(owner,id).input.cancelSelection();}
            else if(action=="input"){
                if(!web)throw std::invalid_argument("Preview device input requires its owning WebView");
                auto& binding=requirePreviewBinding(owner,id);
                const auto previous=binding.camera;
                auto samples=readPreviewInput(p);
                StudioPreviewInput::validateSamples(samples); // fail before acquiring/polling
                if(!senderFocused||platform_.gameFocused()){
                    binding.input.cancel();releaseNativePreviewPad(id);binding.nativePadSource=false;
                    result.set("camera",previewCameraJson(previous));
                    result.set("changed",Json::fromBool(false));
                    result.set("focus",Json::fromBool(false));
                    return result;
                }
                // No raw native pad state is returned to JS. One poll sample
                // per batch, with native foreground focus checked by the shell.
                size_t lastNative=samples.size();
                for(size_t i=0;i<samples.size();++i)if(samples[i].nativePad)lastNative=i;
                for(size_t i=0;i<samples.size();++i){
                    auto& sample=samples[i];
                    if(sample.cancel){releaseNativePreviewPad(id);binding.nativePadSource=false;continue;}
                    if(sample.nativePad&&i==lastNative){
                        if(!binding.nativePadSource){sample.resetPad=true;binding.nativePadSource=true;}
                        sample.pad=nativePreviewPad(id,senderFocused,sample.resetPad);
                    }else if(sample.pad){
                        if(binding.nativePadSource){releaseNativePreviewPad(id);sample.resetPad=true;binding.nativePadSource=false;}
                    }
                }
                const auto next=binding.input.apply(previous,samples);
                if(next.camera!=previous)updatePreviewSession(owner,id,next.camera);
                result.set("camera",previewCameraJson(next.camera));
                result.set("changed",Json::fromBool(next.camera!=previous));
                result.set("focus",Json::fromBool(next.focus));
                if(next.pickSample){
                    const auto& candidate=p["samples"][*next.pickSample]["pick"];
                    if(candidate.isObject()){
                        if(!allowInputPick)result.set("pickDenied",Json::fromBool(true));
                        else{
                            if(!candidate["u"].isNumber()||!candidate["v"].isNumber())
                                throw std::invalid_argument("Preview pick coordinates required");
                            const double u=candidate["u"].toDouble(),v=candidate["v"].toDouble();
                            if(!std::isfinite(u)||!std::isfinite(v)||u<0||u>=1||v<0||v>=1)
                                throw std::invalid_argument("Invalid preview pick coordinates");
                            auto hit=pickPreviewFrame(owner,id,readPreviewId(candidate,"ticket"),readPreviewId(candidate,"generation"),u,v);
                            result.set("pick",std::move(hit));
                        }
                    }
                }
            }
            else if(action=="reload")reloadPreviewSession(owner,id);
            else if(action=="close"){
                closePreviewSession(owner,id);
            }else if(action=="submit"){
                const auto dimension=[&](const char* key){
                    const auto n=p[key].toDouble();
                    if(!p[key].isNumber()||!std::isfinite(n)||n<2||n>512||std::floor(n)!=n)
                        throw std::invalid_argument("Preview bridge dimensions must be integer 2..512");
                    return int(n);
                };
                const int w=dimension("width"),h=dimension("height");
                // Limit the encoded reply to one bounded image per request.
                if(w*h>384*384)throw std::invalid_argument("Preview bridge pixel budget exceeded");
                auto& binding=requirePreviewBinding(owner,id);
                const auto now=std::chrono::steady_clock::now();
                std::optional<PreviewId> ticket;
                if(now-binding.lastWebSubmit>=std::chrono::milliseconds(80)){
                    ticket=submitPreviewFrame(owner,id,w,h);
                    if(ticket)binding.lastWebSubmit=now;
                }
                result.set("accepted",Json::fromBool(ticket.has_value()));
                if(ticket)result.set("ticket",Json::string(std::to_string(*ticket)));
            }else if(action=="pick"){
                if(!p["u"].isNumber()||!p["v"].isNumber())throw std::invalid_argument("Preview pick coordinates required");
                result=pickPreviewFrame(owner,id,readPreviewId(p,"ticket"),readPreviewId(p,"generation"),p["u"].toDouble(),p["v"].toDouble());
            }else if(action=="poll"){
                auto& binding=requirePreviewBinding(owner,id);
                const auto displayed=p.has("displayedTicket")?readPreviewId(p,"displayedTicket"):PreviewId{0};
                const auto known=p.getStr("knownImage");
                if(p.has("knownImage")&&(!p["knownImage"].isString()||known.size()>80))
                    throw std::invalid_argument("Invalid preview image key");
                refreshPreviewBinding(id,binding);
                auto [frames,state]=onScene([&]{
                    auto output=previewRenderer_->takeSession(owner,id);
                    auto state=previewRenderer_->frameStatus(owner,id,displayed);
                    return std::make_pair(std::move(output),state);
                });
                result.set("pending",Json::fromBool(state.pending));
                result.set("current",Json::fromBool(state.current));
                result.set("ready",Json::fromBool(!frames.empty()));
                if(!frames.empty()){
                    auto& frame=frames.front();
                    result.set("ticket",Json::string(std::to_string(frame.frame.ticket)));
                    result.set("generation",Json::string(std::to_string(frame.frame.generation)));
                    result.set("selection",Json::string(frame.frame.selection));
                    if(!frame.error.empty())result.set("error",Json::string(frame.error));
                    if(frame.error.empty()){
                        const auto& pixels=frame.pixels;
                        const auto digest=pack::sha256(pixels.rgba.data(),pixels.rgba.size());
                        const auto key=std::to_string(pixels.width)+"x"+std::to_string(pixels.height)+":"+
                            pack::toHex(digest.data(),digest.size());
                        result.set("width",Json::number(int64_t(pixels.width)));
                        result.set("height",Json::number(int64_t(pixels.height)));
                        result.set("imageKey",Json::string(key));
                        const bool unchanged=key==known;
                        result.set("notModified",Json::fromBool(unchanged));
                        if(!unchanged){
                            const auto png=encodePng(pixels.rgba,pixels.width,pixels.height);
                            if(png.empty()||png.size()>750*1024)
                                throw std::runtime_error("Preview PNG encoding failed or exceeded reply budget");
                            const auto encoded=editor::base64Encode(png);
                            if(web)result.set("url",Json::string("data:image/png;base64,"+encoded));
                            else result.set("png_base64",Json::string(encoded));
                        }
                    }
                }
            }else throw std::invalid_argument("Unknown preview session action");

    return result;
}
bool StudioHost::handlePreviewBridge(const Json& req,StudioPreviewWebOwners::View sender,
                                      const std::function<void(const Json&)>& directReply,bool senderFocused){
    const auto method=req.getStr("method");
    if(method.rfind("studio.previewSession.",0)!=0)return false;
    const auto& p=req["params"];
    const auto& requestId=req["id"];
    if(!requestId.isNumber())return true;
    try{
        if(!sender||!p.isObject()||p.has("owner"))
            throw std::invalid_argument("Preview requires a trusted native WebView");
        const auto action=method.substr(std::string("studio.previewSession.").size());
        const bool package=previewPackageScopes_.restricted(sender);
        if(package)previewPackageScopes_.check(sender,session_->workspace().project.dir,action);
        Json result=Json::object();
        if(action=="open"){
            if(p.has("map")&&!p["map"].isString())throw std::invalid_argument("Preview map must be project-relative text");
            const auto widget=p.getStr("extensionWidget");
            if(p.has("extensionWidget")&&(!p["extensionWidget"].isString()||widget.empty()||widget.size()>128))
                throw std::invalid_argument("Invalid preview extension widget");
            if(package)previewPackageScopes_.checkOpen(sender,session_->workspace().project.dir,
                    p.getStr("map"),p.has("extensionWidget"),previewWebOwners_);
            const auto viewCamera=readPreviewCamera(p);
            const auto owner=previewWebOwners_.allocate(sender);
            const auto id=openPreviewSession(owner,viewCamera,p.getStr("map"));
            try{
                requirePreviewBinding(owner,id).extensionWidget=widget;
                previewWebOwners_.bind(sender,id,owner);
            }catch(...){closePreviewOwner(owner);throw;}
            result.set("session",Json::string(std::to_string(id)));
            // Report the effective session bindings, not the current disk
            // profile (another window may have changed it since opening).
            const auto settings=previewInputSettings(requirePreviewBinding(owner,id).input);
            result.set("bindings",settings["bindings"]);
            result.set("devices",settings["devices"]);
        }else{
            const auto id=readPreviewId(p,"session");
            const auto owner=previewWebOwners_.require(sender,id);
            const bool allowInputPick=!package||previewPackageScopes_.require(sender,session_->workspace().project.dir).picking;
            result=dispatchPreviewOperation(owner,id,action,p,true,allowInputPick,senderFocused);
            if(package&&action=="input"&&result["pick"].getBool("available"))
                result.member("pick").set("map",Json::string(requirePreviewBinding(owner,id).relativeMap));
            if(action=="close")previewWebOwners_.erase(sender,id);
            if(package&&action=="pick"&&result.getBool("available"))
                result.set("map",Json::string(requirePreviewBinding(owner,id).relativeMap));
        }
        Json reply=Json::object();reply.set("id",requestId);reply.set("result",std::move(result));
        if(directReply)directReply(reply);else sendReply(reply);
    }catch(const std::exception& e){
        if(directReply){
            Json error=Json::object();error.set("id",requestId);error.set("error",Json::string(e.what()));
            directReply(error);
        }else sendError(requestId,e.what());
    }
    return true;
}
void StudioHost::handleMessage(const std::string& json,StudioPreviewWebOwners::View sender,bool senderFocused) {
    if (json.size() > 1024 * 1024) return;
    Json req;
    try { req = Json::parse(json); }
    catch (const std::exception& e) { platform_.log(std::string("AIVERSE bridge: bad message: ") + e.what()); return; }
    try {
        // Reserved views must use the dedicated direct-reply entry point,
        // never the shell route even when the grant is revoked.
        if(previewPackageScopes_.restricted(sender))return;
        if(handlePreviewBridge(req,sender,{},senderFocused))return;
        if(htmlComposite_&&req.getStr("method")=="studio.viewportInput"){
            const auto& input=req["params"];const auto kind=input.getStr("kind");
            const bool heartbeat=kind=="sceneCaptureHeartbeat";
            const bool physical=kind=="scenePointer"||kind=="sceneKey"||kind=="cameraDevice"||kind=="cameraPhysical"||heartbeat;
            if(physical||kind=="sceneCaptureAcquire"){
                // Check on admission too: a late queued event must not renew
                // an expired lease merely because a host tick was delayed.
                if(!projectLoading_)expireSceneInputLease();
                auto replyInput=[&](Json result){
                    Json reply=Json::object();reply.set("id",req["id"]);reply.set("result",std::move(result));sendReply(reply);
                };
                using Reject=StudioSceneCaptureGeneration::Reject;
                const bool focused=sender&&senderFocused&&!platform_.gameFocused();
                const bool available=focused&&!sceneMarkup_&&!projectLoading_&&preview_&&placement_.visible&&
                    platform_.surfaceDrawable(StudioSurface::Scene);
                auto rejected=[&]{
                    Json result=Json::object();result.set("ok",Json::fromBool(false));
                    result.set("captureRejected",Json::fromBool(true));
                    // A recovery hint is only an acquisition CAS, never a
                    // usable sample token in another WebView.
                    const bool recover=available&&sceneInputGeneration_.mayRecover(sender);
                    result.set("captureCanRecover",Json::fromBool(recover));
                    if(recover&&sceneInputGeneration_.owner()==sender)
                        result.set("captureRecoveryGeneration",Json::string(std::to_string(sceneInputGeneration_.generation())));
                    replyInput(std::move(result));
                };
                auto id=[&](const char* key)->uint64_t{
                    const auto v=input.getStr(key);
                    if(!input[key].isString()||v.empty()||v.size()>20||
                       v.find_first_not_of("0123456789")!=std::string::npos)return 0;
                    try{const auto n=std::stoull(v);return std::to_string(n)==v?n:0;}
                    catch(const std::exception&){return 0;}
                };
                const bool cancel=input["cancel"].type()==Json::Type::Bool&&input.getBool("cancel");
                if(kind=="sceneCaptureAcquire"){
                    const auto previous=id("captureGeneration");
                    const bool recover=input["captureRecover"].type()==Json::Type::Bool&&input.getBool("captureRecover");
                    if((input.has("captureGeneration")&&!previous)||
                       (input.has("captureRecover")&&input["captureRecover"].type()!=Json::Type::Bool)){
                        sceneInputGeneration_.reject(Reject::Malformed);rejected();return;
                    }
                    if(!available){sceneInputGeneration_.reject(Reject::Unavailable);rejected();return;}
                    if((recover&&!sceneInputGeneration_.mayRecover(sender))||
                       !sceneInputGeneration_.mayAcquire(sender,previous)){
                        sceneInputGeneration_.reject(sceneInputGeneration_.owner()&&sceneInputGeneration_.owner()!=sender?
                            Reject::OwnerConflict:Reject::Stale);
                        rejected();return;
                    }
                    // Renew an idle same-view stream without changing held pivot
                    // state. Owner transfer or unfinished capture must cancel.
                    if(sceneInputGeneration_.owner()!=sender||sceneCaptureActive()||sceneNavigation_.touchActive()||recover){
                        cancelScenePointer();
                        const auto generation=sceneInputGeneration_.acquire(sender,0,sceneInputNowMs());
                        if(generation&&recover)sceneInputGeneration_.noteRecovery();
                        Json result=Json::object();result.set("captureGeneration",Json::string(std::to_string(generation)));
                        result.set("ok",Json::fromBool(generation!=0));replyInput(std::move(result));return;
                    }
                    const auto generation=sceneInputGeneration_.acquire(sender,previous,sceneInputNowMs());
                    Json result=Json::object();result.set("captureGeneration",Json::string(std::to_string(generation)));
                    result.set("ok",Json::fromBool(generation!=0));replyInput(std::move(result));return;
                }
                // Validate identity and ordering before cancellation or focus
                // handling: an old blur/release cannot touch a new capture.
                if(heartbeat&&(cancel||input.size()!=3)){
                    sceneInputGeneration_.reject(Reject::Malformed);rejected();return;
                }
                if(!sceneInputGeneration_.accept(sender,id("captureGeneration"),id("captureSequence"),sceneInputNowMs())){
                    rejected();return;
                }
                if(!available||cancel){
                    if(cancel&&input["captureOverflow"].type()==Json::Type::Bool&&input.getBool("captureOverflow"))
                        sceneInputGeneration_.noteOverflow();
                    cancelScenePointer();
                    Json result=Json::object();result.set("ok",Json::fromBool(cancel));replyInput(std::move(result));return;
                }
                if(heartbeat){
                    // No camera action, key state, edit, or native pad polling.
                    sceneInputGeneration_.noteHeartbeat();
                    Json result=Json::object();result.set("ok",Json::fromBool(true));replyInput(std::move(result));return;
                }
                const auto generation=sceneInputGeneration_.generation();
                try{
                    auto result=viewportInput(input);
                    if(sceneInputGeneration_.generation()!=generation){
                        result.set("captureRejected",Json::fromBool(true));
                        // Successful Escape/other native retirement is not
                        // a rejected packet; allow an idle fresh handshake.
                        result.set("captureCanRecover",Json::fromBool(available&&sceneInputGeneration_.mayRecover(sender)));
                    }
                    replyInput(std::move(result));
                }catch(...){cancelScenePointer();throw;}
                return;
            }
        }
        if(req.getStr("method")=="studio.panelInput.voice"){
            // Voice for 2D panels (InputFlow Stage 67): recognizer text becomes Device::Voice controls of the panel owner.
            if(!req["id"].isNumber())return;
            try{
                const bool focused=sender&&senderFocused&&!platform_.gameFocused();
                Json reply=Json::object();reply.set("id",req["id"]);
                reply.set("result",panelInputOwners_.voice(sender,focused,req["params"]));
                sendReply(reply);
            }catch(const std::exception& e){sendError(req["id"],e.what());}
            return;
        }
        if(req.getStr("method")=="studio.panelInput"){
            // 2D panel InputFlow: the WebView only forwards normalised samples.
            if(!panelInputProfileLoaded_){
                panelInputProfileLoaded_=true;
                if(!loadPanelInputProfile(panelInputOwners_))platform_.log("Invalid Studio panel input profile; using defaults");
            }
            if(!req["id"].isNumber())return;
            try{
                const bool focused=sender&&senderFocused&&!platform_.gameFocused();
                Json reply=Json::object();reply.set("id",req["id"]);
                reply.set("result",panelInputOwners_.handle(sender,focused,req["params"]));
                sendReply(reply);
            }catch(const std::exception& e){panelInputOwners_.cancelAll();sendError(req["id"],e.what());}
            return;
        }
        if (handleHostMethod(req,sender,senderFocused)) return;
        const std::string method = req.getStr("method");
        if (method == "studio.contextAction" || method == "studio.contextMenu")
            req.member("params").set("playing", Json::fromBool(game_ && game_->active()));
        if (game_ && (method == "studio.openMap" || method == "studio.newMap")){
            buildingGraphOverlayScene_=0;session_->setBuildingGraphReader({});session_->setBuildingModuleReader({});game_->stop();wpLiveSnapshot_=Json();wpLivePlanetMapPath_.clear();rebuildOverlay();
        }
        if (projectLoading_ && method != "studio.viewportRect") { sendError(req["id"], "Project is loading"); return; }
        // handleHostMethod has already completed the close confirmation.
        if(method=="studio.openMap"||method=="studio.newMap")cancelScenePointer();
        Json reply;
        if (method == "studio.assetThumbnail" && req["id"].isNumber()) {
            reply = Json::object();
            reply.set("id", req["id"]);
            try { reply.set("result", assetThumbnail(req["params"].getStr("path"))); }
            catch (const std::exception& e) { reply.set("error", Json::string(e.what())); }
        } else if (method == "studio.cavernsPreview" && req["id"].isNumber()) {
            const auto& ws=session_->workspace();const auto& params=req["params"];
            if(ws.project.dir.empty()||params.getStr("expectedProject")!=ws.project.dir||
               !params["expectedMap"].isString()||params.getStr("expectedMap")!=(ws.map.path.empty()?"":ws.relative(ws.map.path)))
                throw std::runtime_error("Caverns preview project/map changed");
            if(!preview_)throw std::runtime_error("Open the native Scene panel first");
            reply=Json::object();reply.set("id",req["id"]);
            if(params.has("globeBody")){
                if(!params["globeBody"].isString())throw std::runtime_error("Caverns globe body must be text");
                const auto body=params.getStr("globeBody");
                if(!body.empty()){
                    if(session_->sceneBrush().armed)throw std::runtime_error("Disarm the Scene brush before entering globe mode");
                    editor::planet_caves::validateAnchor(ws.map.data,{body,0,{}, {},100});
                }
                cancelScenePointer();
                onScene([&]{preview_->setCaveGlobe(body,ws.project.dir,ws.map.path);});
            }
            reply.set("result",onScene([&]{return preview_->cavernsPreview(params);}));
        } else if (method == "studio.textureReadback" && req["id"].isNumber()) {
            const auto& request = req["params"];
            if (!preview_ || !placement_.visible || request.getStr("project") != session_->workspace().project.dir)
                throw std::runtime_error("Scene textures are unavailable for this project");
            reply = Json::object();
            reply.set("id",req["id"]);
            reply.set("result",onScene([&]{ return preview_->textureReadback(request, [](const void* rgb, int w, int h) {
                std::string png;
                if (!stbi_write_png_to_func(appendBytes, &png, w, h, 3, rgb, w * 3)) png.clear();
                return png;
            }); }));
        } else if (method == "studio.gpuStats" && req["id"].isNumber()) {
            // Frame Capture / Texture Resources: Scene frame history (CPU frame time, draw calls) and live GPU textures.
            reply = Json::object();
            reply.set("id", req["id"]);
            Json result = Json::object(), history = Json::array();
            const bool capture = req["params"].getBool("capture");
            if (capture && req["params"].getStr("project") != session_->workspace().project.dir)
                throw std::runtime_error("Frame Capture project changed");
            const size_t count = capture ? frameHistory_.size() : std::min<size_t>(240, frameHistory_.size());
            for (size_t i = frameHistory_.size() - count; i < frameHistory_.size(); ++i) {
                const auto& f = frameHistory_[i];
                Json o = Json::array();
                o.push(Json::number(double(f.cpuMs), 2));
                o.push(Json::number(int64_t(f.draws)));
                if (capture) o.push(Json::number(f.simulationMs, 4));
                history.push(std::move(o));
            }
            if (req["params"].getBool("prisma")) {
                const auto& ws=session_->workspace();
                if(req["params"].getStr("project")!=ws.project.dir)throw std::runtime_error("PostFX project changed");
                Json sources=Json::object();
                if (game_ && game_->launchPlan().project==ws.project.dir)
                    sources.set("Game", game_->prismaFrameReports());
                onScene([&]{
                    if (preview_ && placement_.visible) sources.set("Scene", preview_->prismaFrameReports(ws.project.dir,ws.map.path));
                    if (lensSurface_.renderer && lensSurface_.placement.visible && lensProject_==ws.project.dir)
                        sources.set("LENS "+std::to_string(lensCameraId_),lensSurface_.renderer->prismaFrameReports(ws.project.dir,ws.map.path));
                });
                result.set("prisma", std::move(sources));
            }
            result.set("history", history);
            result.set("frames", Json::number(int64_t(sceneFrameCount_)));
            if (preview_) {
                result.set("drawCalls", Json::number(int64_t(onScene([&] { return preview_->drawCalls(); }))));
                if (req["params"].getBool("textures")) result.set("gpu", onScene([&] { return preview_->textureResources(); }));
            } else result.set("error", Json::string("The Scene panel is not visible"));
            reply.set("result", std::move(result));
        } else if (method == "studio.importedClipPreview" || method == "studio.sourceModelPreview" || method == "studio.gpuEmitterPreview" || method == "studio.effectFilePreview" || method == "studio.attachmentsPreview" || method == "studio.lensPreview") {
            const bool importedClip = method == "studio.importedClipPreview";
            const bool sourceModel = method == "studio.sourceModelPreview";
            const bool lens = method == "studio.lensPreview";
            const bool gpuEmitter = method == "studio.gpuEmitterPreview";
            const bool effectFile = method == "studio.effectFilePreview";
            const auto surface = importedClip ? StudioSurface::ImportedClip : sourceModel ? StudioSurface::SourceModel : gpuEmitter ? StudioSurface::GpuEmitter : effectFile ? StudioSurface::EffectFile : lens ? StudioSurface::LensCamera : StudioSurface::Attachments;
            auto& asset = assetSurface(surface);
            auto& ownerProject = importedClip ? importedClipProject_ : sourceModel ? sourceModelProject_ : gpuEmitter ? gpuEmitterProject_ : effectFile ? effectFileProject_ : lens ? lensProject_ : attachmentProject_;
            const auto& params = req["params"];
            const auto& project = session_->workspace().project.dir;
            if (project.empty() || params.getStr("project") != project)
                throw std::runtime_error("Project changed");
            Json result = Json::object();
            if (effectFile && params.has("inputCode")) {
                if (!sender || !senderFocused || platform_.gameFocused() || projectLoading_ ||
                    !asset.placement.visible || !asset.renderer || ownerProject!=project)
                    throw std::runtime_error("Effect preview is not focused");
                const auto code=params.getStr("inputCode");
                auto key=previewDomKey(code);
                if(key==platform::Key::Unknown)key=studioGameKey(code);
                if(code=="Equal"||code=="NumpadAdd"||code=="+")key=platform::Key::Equal;
                if(code=="Minus"||code=="NumpadSubtract")key=platform::Key::Minus;
                StudioPreviewInput::Sample sample;
                if(key!=platform::Key::Unknown)sample.keys[size_t(key)]=true;
                const auto step=fxInputs_.at(surface).orbitStep(sample);
                Json command=Json::object();
                if(step.x)command.set("orbitX",Json::number(step.x));
                if(step.y)command.set("orbitY",Json::number(step.y));
                if(step.zoom)command.set("zoom",Json::number(step.zoom));
                result=onScene([&]{return asset.renderer->effectFileCommand(project,command);});
            } else if (lens && params.getBool("capture")) {
                captureLensFrame(params.getInt("id"));
            } else if (lens && params.getBool("useInScene")) {
                ensureScene();
                result=onScene([&] { return preview_->configureLensCamera(params); });
            } else if (lens && params.getBool("copyScene")) {
                if (!preview_) throw std::runtime_error("Open Scene to copy its camera");
                result = onScene([&] { return preview_->lensViewPose(); });
            } else if (params.getBool("close")) {
                onScene([&] { asset.renderer.reset(); });
                if(lens){lensShot_.reset();lensCameraId_=0;}
                ownerProject.clear();
            } else {
                const bool publishing = importedClip ? params["model"].isString() : sourceModel ? (params["model"].isString()||params["type"].isString()) : (gpuEmitter || effectFile) ? params["source"].isString() : params["document"].isObject();
                if (!renderThread_) {
                    if (!publishing) throw std::runtime_error("Open the attachment preview first");
                    const char* threaded = std::getenv("AIVERSE_STUDIO_RENDER_THREAD");
                    renderThread_ = std::make_unique<StudioRenderThread>([this] { renderSceneFrame(); },
                        !(threaded && std::string(threaded) == "0"));
                }
                onScene([&] {
                    platform_.sceneThreadScope([&] {
                        if (!asset.renderer || ownerProject != project) {
                            if (!publishing) throw std::runtime_error("Open the attachment preview first");
                            asset.renderer = std::make_unique<StudioScene>(platform_.createDevice(surface));
                            if(lens)asset.renderer->setContinuousRedraw(false);
                            ownerProject = project;
                        }
                        if (lens) {
                            if(lensShot_)throw std::runtime_error("Wait for the camera capture");
                            result=asset.renderer->configureLensCamera(params);
                            lensCameraId_=params.getInt("id");
                        } else if(gpuEmitter) result=asset.renderer->gpuEmitterCommand(project,params);
                        else if(effectFile) result=asset.renderer->effectFileCommand(project,params);
                        else if (importedClip) {
                            Json settings=params;
                            if(publishing){
                                Json layout=Json::object();layout.set("parent",params["model"]);layout.set("attachments",Json::array());
                                settings.set("document",std::move(layout));
                            }
                            result=asset.renderer->attachmentCommand(project,settings);
                        } else if (sourceModel) {
                            result=asset.renderer->sourceModelCommand(project,session_->workspace().project.rulesJson,params);
                        } else result=asset.renderer->attachmentCommand(project,params);
                    });
                });
            }
            reply = Json::object();
            reply.set("id", req["id"]);
            reply.set("result", std::move(result));
        } else if (method == "studio.viewportRect" && req["id"].isNumber()) {
            applyViewport(req["params"]);
            reply = Json::object();
            reply.set("id", req["id"]);
            Json result = Json::object();
            result.set("ok", Json::fromBool(true));
            reply.set("result", std::move(result));
        } else {
            if (preview_ && (method == "studio.wind" || method == "studio.windSet")) session_->setWindSceneStats(onScene([&] { return preview_->windStats(); }));
            if (method=="studio.lightAdd" && req["params"].getBool("atSceneTarget")) {
                const auto& map=session_->workspace().map;
                if(map.data.planet())throw std::runtime_error("Scene target placement requires a planar map");
                if(!preview_)throw std::runtime_error("Open Scene before placing a light at its target");
                const auto target=onScene([&] {
                    if(!preview_->hasSceneCamera())throw std::runtime_error("Open Scene before placing a light at its target");
                    return preview_->cameraState().target;
                });
                auto& params=req.member("params");
                params.set("x",Json::number(std::round(double(target.x)*2)*.5,3));
                params.set("z",Json::number(std::round(double(target.z)*2)*.5,3));
            }
            if (method == "studio.projectMigrationApply" && game_ && game_->active())
                throw std::runtime_error("Stop Play before migrating the project.");
            reply = session_->dispatch(req);
            if (method == "studio.projectMigrationApply" && reply["result"].getBool("applied")) {
                // Use the full native project switch, including preview retirement,
                // all floating windows and the original request's async reply.
                const std::string project = session_->workspace().project.dir;
                openProject(project, req["id"].integer());
                return;
            }
        }
        sendReply(reply);
        afterSessionReply(req, reply);
    } catch (const std::exception& e) {
        // Every request with an id gets an answer: the UI waits for it (there is no RPC timeout).
        platform_.log(std::string("AIVERSE bridge exception: ") + e.what());
        if (req["id"].isNumber() && req["id"].integer() != 0) sendError(req["id"], e.what());
    }
}

} // namespace aiverse::studio
