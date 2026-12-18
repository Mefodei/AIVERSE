#include "TimeSeriesPreview.h"
#include "ModelingOps.h"
#include "ModelingImageOps.h"
#include "ShellCommand.h"
#include "Workspace.h"
#include "PhysisNatureCommandSchema.h"
#include "StudioPlayTools.h"
#include <aiverselib/runtime/WorkBudget.h>
#include "ShaderGraphOps.h"
#include "GraphOps.h"
#include "AiGraphOps.h"
#include "FeatureGateOps.h"
#include "PulseOps.h"
#include "AnimationOps.h"
#if AIVERSE_MOTION_DIRECTOR
#include "MotionDirectorOps.h"
#endif
#if AIVERSE_VIDEO_MOCAP
#include "MocapOps.h"
#endif
#include "GeometryOps.h"
#include "engine/actor/ActorModule.h"
#include "ScenarioOps.h"
#include "SchemaOps.h"
namespace aiverse::editor { void registerActorOps(Workspace& ws); void registerWorldPersistenceOps(Workspace& ws); }
#ifdef AIVERSE_BATTLE_OPS
namespace aiverse::editor { void registerBattleNetOps(Workspace& ws); }   // agent-net-mobile
namespace aiverse::editor { void registerLockstepOps(Workspace& ws); }    // lockstep-module
namespace aiverse::editor { void registerOnlineOps(Workspace& ws); }      // online-backend
namespace aiverse::editor { void registerModsOps(Workspace& ws); }        // player-mods
namespace aiverse::editor { void registerTimeTravelOps(Workspace& ws); }  // time-travel debugger
namespace aiverse::editor { void registerLiquaOps(Workspace& ws); }       // liqua-fluids (engine/fluid)
#endif
namespace aiverse::editor { void registerPlaytestOps(Workspace& ws); }    // agent playtest (docs/playtest.md)
namespace aiverse::editor { void registerCampaignOps(Workspace& ws); }   // CampaignOps.cpp
namespace aiverse::editor { void registerStrategicOps(Workspace& ws); }   // StrategicOps.cpp
namespace aiverse::editor { void registerUiOps(Workspace& ws); }
#include "VideoOps.h"        // video_* (REEL: codecs, file info, picture at a time)
#include "SplatOps.h"        // splat_* (scans: list, info, .aspl convert, preview, place)
#include "LocalizationOps.h"   // i18n_* (languages, agent translation, fonts, text fit)         // UiOps.cpp (screens, ui_preview)
#include "SimTools.h"
#include "apps/editor/Devices.h"
#include "TileOps.h"
#include "TerrainOps.h"
#include "GenOps.h"
#include "DataOps.h"
#include "BalanceOps.h"
#include "NumberOps.h"
#include "HapticsOps.h"
#include "NeuralModelOps.h"
#include "XrOps.h"
#include "SoundGenOps.h"
#include "SpeechOps.h"
#include "VoiceOps.h"
#include "LightOps.h"
namespace aiverse::editor { void registerPhysisOps(Workspace&); }
#include "ScriptOps.h"
#include "PostFxOps.h"
#include "LightBakeOps.h"   // agent-lightbake
#include "HumanCreatorOps.h"   // VIVID human_* ops
#include "BuildingBridgeOps.h" // ARCHON building_* and bridge_* ops
#include "PlanetOps.h"
#include "OverlayOps.h"
#include "FieldOps.h"
#include "RaidOps.h"
#include "RouteOps.h"
#include "RoadOps.h"
#include "FogOps.h"
#include "WaterOps.h"
#include "WizardOps.h"
#include "FxOps.h"
#include "PackageOps.h"
#include "PortOps.h"
#include "MaterialOps.h"
#include "BrandingOps.h"
#include "DeviceLinkOps.h"
#include "ToolchainOps.h"
#include "CloudBuildOps.h"
#include "NativeBuildOps.h"
#include "Projects.h"
#include "ProjectFile.h"
#include "tools/migrate/ProjectMigrate.h"
#include "ProjectFileEdits.h"
#include "ProjectHistoryPersistence.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#if !defined(_WIN32)
#include <sys/wait.h>
#endif
#include "engine/pack/FileCopy.h"
#include "engine/sim/Simulation.h"
#include "engine/game/ComputerPlayer.h"
#include "engine/game/GameCore.h"
#include "tools/aiversebuild/WebGraphics.h"

namespace fs = std::filesystem;

namespace aiverse::editor {

// ================================================================= json paths

namespace {
struct PathPart { std::string key; long index = -1; };
std::vector<PathPart> splitPath(const std::string& path) {
    std::vector<PathPart> out;
    std::string cur;
    for (size_t i = 0; i <= path.size(); ++i) {
        char c = i < path.size() ? path[i] : '.';
        if (c == '.' || c == '/') { if (!cur.empty()) out.push_back({cur}); cur.clear(); continue; }
        if (c == '[') {
            if (!cur.empty()) out.push_back({cur});
            cur.clear();
            size_t e = path.find(']', i);
            if (e == std::string::npos) break;
            out.push_back({"", std::atol(path.substr(i + 1, e - i - 1).c_str())});
            i = e;
            continue;
        }
        cur += c;
    }
    return out;
}
} // namespace

Json* jsonPath(Json& j, const std::string& path, bool create) {
    Json* cur = &j;
    for (auto& p : splitPath(path)) {
        if (p.index >= 0) {
            if (!cur->isArray()) { if (!create) return nullptr; *cur = Json::array(); }
            while (create && cur->size() <= size_t(p.index)) cur->push(Json());
            if (size_t(p.index) >= cur->size()) return nullptr;
            cur = &cur->at(size_t(p.index));
        } else {
            if (!cur->isObject()) { if (!create) return nullptr; *cur = Json::object(); }
            Json* n = cur->find(p.key);
            if (!n) { if (!create) return nullptr; n = &cur->set(p.key, Json()); }
            cur = n;
        }
    }
    return cur;
}
const Json* jsonPath(const Json& j, const std::string& path) { return jsonPath(const_cast<Json&>(j), path, false); }

namespace {
bool erasePath(Json& j, const std::string& path) {
    auto parts = splitPath(path);
    if (parts.empty()) return false;
    PathPart last = parts.back();
    parts.pop_back();
    Json* parent = &j;
    for (auto& p : parts) {
        parent = p.index >= 0 ? (parent->isArray() && size_t(p.index) < parent->size() ? &parent->at(size_t(p.index)) : nullptr) : parent->find(p.key);
        if (!parent) return false;
    }
    if (last.index >= 0) { if (!parent->isArray() || size_t(last.index) >= parent->size()) return false; parent->eraseAt(size_t(last.index)); return true; }
    return parent->erase(last.key);
}
Json ok(Json extra = Json::object()) { extra.set("ok", Json::fromBool(true)); return extra; }
Json str(const std::string& s) { return Json::string(s); }
Json num(double v) { return Json::number(v, 3); }
Json schema(const char* text) { return Json::parse(text); }
float pf(const Json& p, const char* k, float def = 0) { return p.has(k) ? float(p[k].toDouble(def)) : def; }
int pi(const Json& p, const char* k, int def = 0) { return p.has(k) ? int(std::lround(p[k].toDouble(def))) : def; }
std::string ps(const Json& p, const char* k, const std::string& def = "") { return p.getStr(k, def); }

char cellChar(const std::string& kind) {
    if (kind == "ground" || kind == ".") return '.';
    if (kind == "water" || kind == "~") return '~';
    if (kind == "blocked" || kind == "cliff" || kind == "#") return '#';
    if (kind == "nobuild" || kind == ",") return ',';
    if (kind == "shallow" || kind == "=") return '=';
    if (kind == "ramp" || kind == "/") return '/';
    if (kind == "rock" || kind == "R") return 'R';
    if (kind == "road" || kind == "+") return '+';
    // game-defined map characters (rules "diggable": dungeon rock, gold veins, ...); map_validate checks them
    if (kind.size() == 1 && kind[0] > ' ' && kind[0] < 127 && !(kind[0] >= '0' && kind[0] <= '9')) return kind[0];
    throw std::runtime_error("unknown terrain kind '" + kind + "' (ground, water, blocked, nobuild, shallow, ramp, rock, road, or a map character from rules 'diggable')");
}
// shape: {"rect": [x0,y0,x1,y1]} or {"circle": [cx,cy,r]}
struct Shape { bool rect = true; int x0 = 0, y0 = 0, x1 = 0, y1 = 0, cx = 0, cy = 0, r = 0; };
Shape readShape(const Json& p) {
    Shape s;
    if (p.has("circle")) {
        s.rect = false;
        s.cx = int(p["circle"][0].toDouble()); s.cy = int(p["circle"][1].toDouble()); s.r = int(p["circle"][2].toDouble(1));
        s.x0 = s.cx - s.r; s.y0 = s.cy - s.r; s.x1 = s.cx + s.r; s.y1 = s.cy + s.r;
    } else if (p.has("rect")) {
        s.x0 = int(p["rect"][0].toDouble()); s.y0 = int(p["rect"][1].toDouble()); s.x1 = int(p["rect"][2].toDouble()); s.y1 = int(p["rect"][3].toDouble());
        if (s.x0 > s.x1) std::swap(s.x0, s.x1);
        if (s.y0 > s.y1) std::swap(s.y0, s.y1);
    } else throw std::runtime_error("expected \"rect\": [x0,y0,x1,y1] or \"circle\": [cx,cy,r]");
    return s;
}
const char* kShapeSchema = R"("rect": {"type": "array", "items": {"type": "number"}, "description": "[x0, y0, x1, y1] inclusive cells"},
                               "circle": {"type": "array", "items": {"type": "number"}, "description": "[cx, cy, radius] in cells"})";
} // namespace

// ================================================================= project

std::string Project::rulesPath() const { return dir + "/" + manifest.getStr("rules", "rules.json"); }

bool Project::load(const std::string& d, std::string* err) {
    try {
        recoverProjectFileEdits(d);
        if(fs::exists(fs::path(d)/".aiverse-cache"/"studio-history-batch"))
            throw std::runtime_error("Pending coordinated asset history recovery; open in native Studio");
        auto manifestText = readProjectFileBytes(fs::path(d)/"game.json");
        Json m;
        try {m=Json::parse(manifestText);}
        catch(const JsonError& e){throw JsonError(d+"/game.json: "+e.what());}
        JsonOrigin origin;
        Json r = composeJson(d + "/" + m.getStr("rules", "rules.json"), fileReader(), &origin);
        auto rawRulesText=origin.text;
        {   // what saveRules would write for each file now: a save rewrites only the files an edit changed
            auto parts = splitComposed(r, origin);
            for (size_t i = 0; i < parts.size(); ++i) origin.text[i] = parts[i].second.dump() + "\n";
        }
        game::Rules parsed;
        if(m.getStr("module", "game")=="actor")actor::readConfig(r);else parsed=game::loadRules(r);   // == actorSession() of the manifest being loaded
        dir = d; manifest = std::move(m); rulesJson = std::move(r); rulesOrigin = std::move(origin); rules = std::move(parsed);
        savedRulesText=std::move(rawRulesText);savedManifestText=std::move(manifestText);
        rulesError.clear();
        rulesDirty = manifestDirty = false;
        documentHistory=ProjectHistory{};historyRequiresReload=false;
        savedHistoryCheckpoint.reset();historyPersistenceWarning.clear();
        try{
            savedHistoryCheckpoint=readProjectHistoryCheckpoint(dir);
            if(savedHistoryCheckpoint){
                ProjectHistoryBaseline baseline;
                const auto root=fs::canonical(dir);
                baseline.emplace("game.json",*savedManifestText);
                for(size_t i=0;i<rulesOrigin.files.size();++i)
                    baseline.emplace(fs::canonical(rulesOrigin.files[i]).lexically_relative(root).generic_string(),savedRulesText.at(i));
                documentHistory=decodeProjectHistory(dir,*savedHistoryCheckpoint,baseline);
            }
        }catch(const std::exception& e){historyPersistenceWarning=e.what();}
        return true;
    } catch (const std::exception& e) {
        if (err) *err = e.what();
        return false;
    }
}
bool Project::reloadRules() {
    try { if(actorSession()){actor::readConfig(rulesJson);rules=game::Rules{};}else rules = game::loadRules(rulesJson); rulesError.clear(); return true; }
    catch (const std::exception& e) { rulesError = e.what(); return false; }
}
void Project::applyHistoryTransaction(const std::vector<ProjectFileEdit>& edits,ProjectHistory next){
    if(next.versionToken()==documentHistory.versionToken()){
        applyProjectFileEdits(dir,edits);return;
    }
    auto plan=edits;
    auto checkpoint=prepareProjectHistoryCheckpoint(dir,savedHistoryCheckpoint,next);
    // Initialization is a safe empty baseline, even if publication fails.
    if(!savedHistoryCheckpoint)savedHistoryCheckpoint=checkpoint.before;
    auto bytes=checkpoint.after;
    plan.push_back(std::move(checkpoint));
    applyProjectFileEdits(dir,plan);
    documentHistory=std::move(next);savedHistoryCheckpoint=std::move(bytes);
    historyPersistenceWarning.clear();
}
std::vector<ProjectFileEdit> Project::stageDirtySave(){
    if(!rulesDirty&&!manifestDirty)return {};
    if(dir.empty()||!savedManifestText)throw std::runtime_error("Project documents must be loaded before saving");
    const auto previous=Json::parse(*savedManifestText);
    const bool topology=previous.getStr("rules","rules.json")!=manifest.getStr("rules","rules.json")||
                        previous.getStr("module","game")!=manifest.getStr("module","game");
    if(rulesDirty&&(topology||historyRequiresReload))
        throw std::runtime_error("Reopen after changing the rules source or module before saving rules");
    auto manifestBytes=*savedManifestText;
    if(manifestDirty&&previous.dump()!=manifest.dump())manifestBytes=manifest.dump()+"\n";
    std::vector<ProjectFileEdit> edits={{fs::path(dir)/"game.json",*savedManifestText,manifestBytes}};
    if(rulesDirty){
        const auto parts=splitComposed(rulesJson,rulesOrigin);
        if(rulesOrigin.files.empty()||parts.size()!=savedRulesText.size()||
           fs::weakly_canonical(rulesOrigin.files.front())!=fs::weakly_canonical(rulesPath()))
            throw std::runtime_error("Rules file set changed; reopen the project");
        for(size_t i=0;i<parts.size();++i){
            const auto normalized=parts[i].second.dump()+"\n";
            const auto before=savedRulesText.at(i);
            const auto after=rulesOrigin.text.at(i)==normalized?before:normalized;
            edits.push_back({parts[i].first,before,after});
            savedRulesText[i]=after;rulesOrigin.text[i]=normalized;
        }
    }else if(manifestDirty&&!topology){
        for(size_t i=0;i<rulesOrigin.files.size();++i){
            const auto& bytes=savedRulesText.at(i);edits.push_back({rulesOrigin.files[i],bytes,bytes});
        }
    }
    auto next=documentHistory;
    next.record(std::vector<ProjectFileEdit>(edits),{});
    if(next.versionToken()!=documentHistory.versionToken()){
        auto checkpoint=prepareProjectHistoryCheckpoint(dir,savedHistoryCheckpoint,next);
        savedHistoryCheckpoint=checkpoint.after;
        edits.push_back(std::move(checkpoint));
        documentHistory=std::move(next);historyPersistenceWarning.clear();
    }
    savedManifestText=std::move(manifestBytes);
    if(manifestDirty&&topology)historyRequiresReload=true;
    rulesDirty=false;manifestDirty=false;
    return edits;
}
bool Project::saveRules(std::string* err,const std::string& historyLabel,const ProjectFileEdit* newFile) {
    try {
        if(!savedManifestText||rulesOrigin.files.empty())
            throw std::runtime_error("Project documents must be loaded before saving rules");
        const auto parts=splitComposed(rulesJson,rulesOrigin);
        if(parts.size()!=savedRulesText.size() || fs::weakly_canonical(rulesOrigin.files.front())!=fs::weakly_canonical(rulesPath()))
            throw std::runtime_error("Rules file set changed; reopen the project");
        auto nextRaw=savedRulesText;
        auto nextNormalized=rulesOrigin.text;
        std::vector<ProjectFileEdit> edits={{fs::path(dir)/"game.json",*savedManifestText,*savedManifestText}};
        for(size_t i=0;i<parts.size();++i) {
            const auto text=parts[i].second.dump()+"\n";
            const auto& before=savedRulesText.at(i);
            const auto after=rulesOrigin.text.at(i)==text?before:text;
            edits.push_back({parts[i].first,before,after});
            nextRaw[i]=after;nextNormalized[i]=text;
        }
        const std::string noHistory;
        auto history=documentHistory;
        history.record(std::vector<ProjectFileEdit>(edits),historyRequiresReload?noHistory:historyLabel);
        if (newFile) {
            if (!newFile->createOnly) throw std::runtime_error("Expected a new project file");
            edits.push_back(*newFile);
        }
        applyHistoryTransaction(edits,std::move(history));
        savedRulesText=std::move(nextRaw);rulesOrigin.text=std::move(nextNormalized);
        rulesDirty=false;
        return true;
    } catch(const std::exception& e) {if(err)*err=e.what();return false;}
}
std::vector<std::string> Project::rulesFiles() const {
    std::vector<std::string> out;
    for (auto& f : rulesOrigin.files) out.push_back(fs::path(f).lexically_relative(dir).generic_string());
    if (out.empty()) out.push_back(manifest.getStr("rules", "rules.json"));
    return out;
}
bool Project::saveManifest(std::string* err,const std::string& historyLabel) {
    try {
        if(!savedManifestText)throw std::runtime_error("Project manifest must be loaded before saving");
        const auto previous=Json::parse(*savedManifestText);
        const auto normalized=manifest.dump();
        auto next=previous.dump()==normalized?*savedManifestText:normalized+"\n";
        const bool topology=previous.getStr("rules","rules.json")!=manifest.getStr("rules","rules.json")||
                            previous.getStr("module","game")!=manifest.getStr("module","game");
        const bool mapList=previous["maps"].dump()!=manifest["maps"].dump();
        std::vector<ProjectFileEdit> edits={{fs::path(dir)/"game.json",*savedManifestText,next}};
        // A recorded manifest edit must include exact rules dependencies, so
        // history cannot silently restore a manifest against external rule edits.
        const bool tracked=!historyLabel.empty()&&!historyRequiresReload&&!topology&&!mapList;
        if(tracked)for(size_t i=0;i<rulesOrigin.files.size();++i){
            const auto& bytes=savedRulesText.at(i);
            edits.push_back({rulesOrigin.files[i],bytes,bytes});
        }
        const std::string noHistory;
        auto history=documentHistory;
        history.record(std::vector<ProjectFileEdit>(edits),tracked?historyLabel:noHistory);
        applyHistoryTransaction(edits,std::move(history));
        savedManifestText=std::move(next);manifestDirty=false;
        if(topology){historyRequiresReload=true;}
        return true;
    } catch(const std::exception& e){if(err)*err=e.what();return false;}
}
std::string Project::historyVersion() const {
    return dir+"|project|"+documentHistory.versionToken();
}
Json Project::historyStatus() const {
    Json out=Json::object(),steps=Json::array();
    size_t i=0;
    for(const auto& entry:documentHistory.steps()){
        Json row=Json::object();row.set("label",str(entry.label));
        row.set("done",Json::fromBool(i++<documentHistory.position()));steps.push(std::move(row));
    }
    out.set("scope",str("project"));out.set("steps",std::move(steps));
    out.set("persistent",Json::fromBool(true));
    if(!historyPersistenceWarning.empty())out.set("persistenceWarning",str(historyPersistenceWarning));
    out.set("position",Json::number(int64_t(documentHistory.position())));
    out.set("bytes",Json::number(int64_t(documentHistory.bytes())));
    out.set("maxSteps",Json::number(int64_t(ProjectHistory::MaxSteps)));
    out.set("maxBytes",Json::number(int64_t(ProjectHistory::MaxBytes)));
    out.set("version",str(historyVersion()));
    const bool blocked=dir.empty()||rulesDirty||manifestDirty||historyRequiresReload;
    out.set("canUndo",Json::fromBool(!blocked&&documentHistory.canUndo()));
    out.set("canRedo",Json::fromBool(!blocked&&documentHistory.canRedo()));
    if(blocked)out.set("blockedReason",str(historyRequiresReload?"Reopen after changing rules source or module":"Open a project and save pending changes first"));
    return out;
}
std::vector<ProjectFileEdit> Project::stageHistoryStep(bool redo) {
        if(dir.empty()||rulesDirty||manifestDirty||historyRequiresReload||!savedManifestText)
            throw std::runtime_error("Project history requires an open, saved project with unchanged rules source");
        const auto& entry=documentHistory.next(redo);
        auto edits=redo?entry.files:reverseProjectFileEdits(entry.files);
        // Refuse unsaved owner mutations, even if a caller forgot to set a dirty flag.
        if(manifest.dump()!=Json::parse(*savedManifestText).dump())throw std::runtime_error("Unsaved manifest changes");
        const auto current=splitComposed(rulesJson,rulesOrigin);
        if(current.size()!=rulesOrigin.files.size()||edits.size()!=current.size()+1)
            throw std::runtime_error("Project history dependency set changed");
        std::map<fs::path,const ProjectFileEdit*> target;
        for(const auto& edit:edits){
            if(!target.emplace(edit.path.lexically_normal(),&edit).second)
                throw std::runtime_error("Duplicate project history dependency");
        }
        const auto manifestEdit=target.at((fs::path(dir)/"game.json").lexically_normal());
        if(manifestEdit->before!=*savedManifestText)throw std::runtime_error("Manifest history baseline changed");
        for(size_t i=0;i<current.size();++i){
            if(current[i].second.dump()+"\n"!=rulesOrigin.text.at(i)||
                target.at(fs::path(current[i].first).lexically_normal())->before!=savedRulesText.at(i))
                throw std::runtime_error("Rules history baseline changed");
        }
        // Validate the complete target document with the same composition and
        // game/actor loader BEFORE any disk writes, using only the typed plan.
        auto nextManifest=Json::parse(manifestEdit->after);
        if(!nextManifest.isObject()||
           nextManifest.getStr("rules","rules.json")!=manifest.getStr("rules","rules.json")||
           nextManifest.getStr("module","game")!=manifest.getStr("module","game")||
           nextManifest["maps"].dump()!=manifest["maps"].dump())
            throw std::runtime_error("Project history topology changed");
        JsonOrigin nextOrigin;
        auto nextRules=composeJson(rulesPath(),[&](const std::string& path,std::string& out){
            const auto it=target.find(fs::path(path).lexically_normal());
            if(it==target.end()||it->second==manifestEdit)return false;
            out=it->second->after;return true;
        },&nextOrigin);
        if(nextOrigin.files!=rulesOrigin.files)throw std::runtime_error("Project history rules include set changed");
        auto nextRaw=nextOrigin.text;
        const auto parts=splitComposed(nextRules,nextOrigin);
        for(size_t i=0;i<parts.size();++i)nextOrigin.text[i]=parts[i].second.dump()+"\n";
        game::Rules nextParsed;
        if(actorSession())actor::readConfig(nextRules);else nextParsed=game::loadRules(nextRules);
        auto nextManifestText=manifestEdit->after;
        manifest=std::move(nextManifest);rulesJson=std::move(nextRules);
        rulesOrigin=std::move(nextOrigin);savedRulesText=std::move(nextRaw);
        savedManifestText=std::move(nextManifestText);rules=std::move(nextParsed);
        rulesError.clear();documentHistory.advance(redo);
        return edits;
}
bool Project::historyStep(bool redo,const std::string& expectedVersion,std::string* err){
    try{
        if(expectedVersion!=historyVersion())throw std::runtime_error("Project history changed; refresh before navigating");
        Project staged=*this;
        const auto edits=staged.stageHistoryStep(redo);
        applyHistoryTransaction(edits,std::move(staged.documentHistory));
        staged.documentHistory=std::move(documentHistory);
        staged.savedHistoryCheckpoint=std::move(savedHistoryCheckpoint);
        staged.historyPersistenceWarning=std::move(historyPersistenceWarning);
        *this=std::move(staged);
        return true;
    }catch(const std::exception& e){if(err)*err=e.what();return false;}
}

// ================================================================= workspace

void registerLensOps(Workspace& ws);
Workspace::Workspace() { registerLensOps(*this); registerGeometryOps(*this); registerModelingOps(*this); registerModelingImageOps(*this); registerAnimationOps(*this);
#if AIVERSE_MOTION_DIRECTOR
    registerMotionDirectorOps(*this);   // 4.1.0 preview, off by default
#endif
#if AIVERSE_VIDEO_MOCAP
    registerMocapOps(*this);            // 4.2.0 preview, off by default
#endif
    registerShaderGraphOps(*this); registerActorOps(*this); registerWorldPersistenceOps(*this); registerCoreOps(); registerPortOps(*this); registerPackageOps(*this); registerTileOps(*this); registerTerrainOps(*this); registerGenOps(*this); registerDataOps(*this); registerBalanceOps(*this); registerNumberOps(*this); registerHapticsOps(*this); registerNeuralModelOps(*this); registerXrOps(*this); registerSoundGenOps(*this); registerSpeechOps(*this); registerVoiceOps(*this); registerLightOps(*this); registerPhysisOps(*this); registerFxOps(*this); registerOverlayOps(*this); registerBrandingOps(*this); registerDeviceLinkOps(*this); registerPlanetOps(*this); registerScenarioOps(*this); registerCampaignOps(*this); registerSchemaOps(*this); registerMaterialOps(*this); registerPostFxOps(*this); registerScriptOps(*this); registerToolchainOps(*this); registerCloudBuildOps(*this); registerNativeBuildOps(*this); registerStrategicOps(*this); registerUiOps(*this); registerLocalizationOps(*this); registerVideoOps(*this); registerSplatOps(*this); registerFieldOps(*this); registerRaidOps(*this); registerRouteOps(*this); registerRoadOps(*this); registerFogOps(*this); registerWaterOps(*this); registerWizardOps(*this); registerLightBakeOps(*this); registerHumanCreatorOps(*this); registerBuildingBridgeOps(*this); registerGraphOps(*this); registerAiGraphOps(*this);
#ifdef AIVERSE_BATTLE_OPS
    registerBattleNetOps(*this);
#endif
    registerLockstepOps(*this);
    registerOnlineOps(*this);
    registerModsOps(*this);
    registerPlaytestOps(*this);
    registerTimeTravelOps(*this);
    registerLiquaOps(*this);
    // Discoverable, genre-independent SpectraFX native Studio tools.
    // Headless MCP hosts retain the schemas but receive an explicit
    // no-native-viewport error from spectraPreview().
    registerOp({"fx_asset_check",
        "Check an indexed model or texture GUID using native Studio CPU decoding; does not verify GPU upload.",
        Json::parse(R"({"properties":{"guid":{"type":"string"}},"required":["guid"]})"),
        [this](const Json& p)->Json {return spectraAssetCheck(p);}});
    registerOp({"fx_replay_prepare",
        "Prepare a native SpectraFX replay at an exact tick with optional CPU RNG seed, Metal allocation seed or Metal shader seed. Poll fx_replay_status until replayReady.",
        Json::parse(R"({"properties":{"tick":{"type":"integer","minimum":0,"maximum":3600},"parameters":{"type":"object"},"seed":{"type":"integer","minimum":0,"maximum":2147483647},"gpuAllocationSeed":{"type":"integer","minimum":0,"maximum":2147483647},"gpuShaderSeed":{"type":"integer","minimum":0,"maximum":4294967295}},"required":["tick"]})"),
        [this](const Json& p)->Json {
            Json request=p;request.set("action",Json::string("replayPrepare"));
            return spectraPreview(request);
        }});
    registerOp({"fx_checkpoint_file",
        "Transfer SPFT checkpoint in ordered 32 KiB hex chunks; import runs on render owner.",
        Json::parse(R"({"properties":{"action":{"type":"string","enum":["checkpointFileBegin","checkpointFileAppend","checkpointFileExport","checkpointFileRead","checkpointFileImport","checkpointFileCancel"]},"offset":{"type":"integer","minimum":0,"maximum":1048600},"chunk":{"type":"string","maxLength":65536},"transferId":{"type":"integer","minimum":1}},"required":["action"]})"),
        [this](const Json& p)->Json {
            const auto action=p.getStr("action");
            if(action!="checkpointFileBegin"&&action!="checkpointFileAppend"&&action!="checkpointFileExport"&&action!="checkpointFileRead"&&action!="checkpointFileImport"&&action!="checkpointFileCancel")throw std::runtime_error("Invalid checkpoint file action");
            return spectraPreview(p);
        }});
    registerOp({"fx_checkpoint_timeline",
        "Save or restore a paused Metal preview checkpoint; poll fx_replay_status for completion.",
        Json::parse(R"({"properties":{"action":{"type":"string","enum":["checkpointSave","checkpointRestore","checkpointCancel","status"]},"checkpointId":{"type":"integer","minimum":1}},"required":["action"]})"),
        [this](const Json& p)->Json {
            const auto action=p.getStr("action");
            if(action!="checkpointSave"&&action!="checkpointRestore"&&action!="checkpointCancel"&&action!="status")throw std::runtime_error("Invalid checkpoint action");
            return spectraPreview(p);
        }});
    registerOp({"fx_replay_status",
        "Read native SpectraFX replay readiness, tick, GPU seed retry state and backend. Requires a running Studio FX viewport.",
        Json::parse(R"({"properties":{}})"),
        [this](const Json&)->Json {
            Json request=Json::object();request.set("action",Json::string("status"));
            return spectraPreview(request);
        }});
    registerOp({"fx_replay_capture",
        "Queue or poll a bounded native SpectraFX JPEG capture. Use action=capture with requireReplayReady=true; then action=captureStatus. Provenance is request-time, not exact GPU frame completion.",
        Json::parse(R"({"properties":{"action":{"type":"string","enum":["capture","captureStatus","captureCancel"]},"maxSide":{"type":"integer","minimum":64,"maximum":1024},"requireReplayReady":{"type":"boolean"},"captureId":{"type":"integer","minimum":1}},"required":["action"]})"),
        [this](const Json& p)->Json {
            const std::string action=p.getStr("action");
            if(action!="capture"&&action!="captureStatus"&&action!="captureCancel")
                throw std::runtime_error("fx_replay_capture: invalid action");
            return spectraPreview(p);
        }});
}
Workspace::~Workspace() { if (buildThread_.joinable()) buildThread_.join(); }

namespace {
std::string shellQuote(const std::string& s) {
#if defined(_WIN32)
    return "\"" + s + "\"";
#else
    std::string o = "'";
    for (char c : s) { if (c == '\'') o += "'\\''"; else o += c; }
    return o + "'";
#endif
}
} // namespace

static std::string stamp(const char* fmt);

void Workspace::startBuild(const std::string& target, const std::string& config, const std::string& extraArgs, const std::string& outputDir) {
    if (project.dir.empty()) throw std::runtime_error("no game is open");
    if (map.dirty && !map.path.empty() && !building_) map.save(map.path, nullptr);
    const bool estimate = extraArgs.find("--estimate") != std::string::npos;   // the Build window's size estimate: one file, overwritten
    startTool("--target " + target + " --config " + config + (extraArgs.empty() ? "" : " " + extraArgs) +
              (outputDir.empty() ? "" : " --out " + shellQuote(outputDir)), estimate ? "estimate" : "build-" + target, true);
}

namespace {
// Progress lines rewritten with '\r' (sdkmanager, emsdk, curl): keep only what was printed last.
std::string lastSegment(const std::string& line) {
    std::string body = line, nl;
    while (!body.empty() && (body.back() == '\n' || body.back() == '\r')) { if (body.back() == '\n') nl = "\n"; body.pop_back(); }
    size_t cr = body.rfind('\r');
    return (cr == std::string::npos ? body : body.substr(cr + 1)) + nl;
}
} // namespace

void Workspace::startTool(const std::string& args, const std::string& label, bool withProject) {
    if (building_) throw std::runtime_error("a build is already running");
    if (withProject && project.dir.empty()) throw std::runtime_error("no game is open");
    startCommand(shellQuote(buildTool) + (withProject ? " --project " + shellQuote(project.dir) : std::string()) + " --engine " + shellQuote(engineDir) + " " + args,
                 "$ aiversebuild " + args, label);
}

static const char* const kCannotCancel = "this run cannot be cancelled here (a command started from a console window)";

bool Workspace::cancelBuild() {
    std::lock_guard<std::mutex> lk(buildMutex_);
    // past EOF the command's own result stands; before it starts, one Cancel is applied when it opens
    if (!building_ || buildReadDone_ || (buildCancelled_ && !buildPipe_)) return false;
    // a second Cancel while it still runs escalates (SIGKILL on macOS/Linux)
    if (buildPipe_ && !shellCancel(buildPipe_, buildCancelled_)) throw std::runtime_error(kCannotCancel);
    buildCancelled_ = true;   // the run ends with === CANCELLED === once its processes are gone
    return true;
}

void Workspace::appendBuildLog(const std::string& line) {
    if (building_) return;
    std::lock_guard<std::mutex> lk(buildMutex_);
    buildLog_ += line + "\n";
}

Json Workspace::buildLogChunk(int64_t requestedFrom, int64_t expectedRun) {
    std::lock_guard<std::mutex> lock(buildMutex_);
    const bool running = building_.load();
    const int runs = runCount_.load();
    const int64_t run = int64_t(runs) + (running ? 1 : 0);
    size_t from = size_t(std::clamp<int64_t>(requestedFrom, 0, int64_t(buildLog_.size())));
    if (expectedRun >= 0 && expectedRun != run) from = 0;
    const auto continuation = [&](size_t at) {
        return (static_cast<unsigned char>(buildLog_[at]) & 0xc0) == 0x80;
    };
    while (from < buildLog_.size() && continuation(from)) ++from;
    size_t end = std::min(buildLog_.size(), from + 256 * 1024);
    while (end < buildLog_.size() && end > from && continuation(end)) --end;
    Json out = Json::object();
    out.set("from", Json::number(int64_t(from)));
    out.set("next", Json::number(int64_t(end)));
    out.set("size", Json::number(int64_t(buildLog_.size())));
    out.set("text", Json::string(buildLog_.substr(from,end-from)));
    out.set("run", Json::number(run));
    out.set("runs", Json::number(int64_t(runs)));
    out.set("running", Json::fromBool(running));
    out.set("exitCode", Json::number(int64_t(buildRc_)));
    out.set("cancelled", Json::fromBool(buildCancelled_));
    out.set("label", Json::string(runLabel_));
    out.set("logFile", Json::string(logFile_));
    return out;
}

void Workspace::startCommand(const std::string& command, const std::string& shown, const std::string& label) {
    if (building_) throw std::runtime_error("a build is already running");
    if (buildThread_.joinable()) buildThread_.join();
    std::string cmd = command + " 2>&1";
#if defined(_WIN32)
    cmd = "\"" + cmd + "\"";   // cmd.exe strips the outer quotes of a command that starts with one
#endif
    const bool keep = label != "estimate";
    const fs::path logFile = fs::path(logsDir()) / (keep ? label + "-" + stamp("%Y%m%d-%H%M%S") + ".log" : "build-estimate.log");
    {
        std::lock_guard<std::mutex> lk(buildMutex_);
        building_ = true;
        buildLog_ = shown + "\n";
        buildRc_ = 0;
        buildCancelled_ = false;
        buildReadDone_ = false;
        runLabel_ = label;
        logFile_ = logFile.string();
    }
    buildThread_ = std::thread([this, cmd, logFile, keep] {
        std::ofstream lf(logFile);
        { std::lock_guard<std::mutex> lk(buildMutex_); lf << buildLog_; }
        FILE* p = shellOpen(cmd);
        if (!p) {
            std::lock_guard<std::mutex> lk(buildMutex_);
            buildLog_ += "cannot start: " + cmd + "\n"; buildRc_ = -1;
            buildCancelled_ = false; buildReadDone_ = true;
        }
        else {
            {
                std::lock_guard<std::mutex> lk(buildMutex_);
                buildPipe_ = p;
                if (buildCancelled_ && !shellCancel(p)) {   // cancelled before it started, and it went to _popen
                    buildCancelled_ = false;
                    buildLog_ += std::string(kCannotCancel) + "\n";
                    lf << kCannotCancel << "\n";
                }
            }
            char buf[1024];
            std::string line;
            while (std::fgets(buf, sizeof buf, p)) {
                line += buf;
                if (line.back() != '\n' && line.size() < 64 * 1024) continue;   // fgets split a long line
                std::string clean = lastSegment(line);
                line.clear();
                std::lock_guard<std::mutex> lk(buildMutex_);
                buildLog_ += clean;
                lf << clean;
                lf.flush();
            }
            if (!line.empty()) { std::lock_guard<std::mutex> lk(buildMutex_); buildLog_ += lastSegment(line); lf << lastSegment(line); }
            { std::lock_guard<std::mutex> lk(buildMutex_); buildPipe_ = nullptr; buildReadDone_ = true; }   // cancelBuild no longer reaches p
            int rc = shellClose(p);
#if !defined(_WIN32)
            if (rc != -1 && WIFEXITED(rc)) rc = WEXITSTATUS(rc);
#endif
            std::lock_guard<std::mutex> lk(buildMutex_);
            // a cancel that came after the command had already succeeded changes nothing
            if (rc == 0) buildCancelled_ = false;
            // cancelled: never 0, so callers that check the exit code do not take it for a finished build
            if (buildCancelled_) rc = 143;
            buildRc_ = rc;
            const char* status = buildCancelled_ ? "\n=== CANCELLED ===\n" : rc == 0 ? "\n=== OK ===\n" : "\n=== FAILED ===\n";
            buildLog_ += status;
            lf << status;
        }
        lf.close();
        std::error_code ec;
        if (keep) aiverse::pack::copyFileReplace(logFile, logFile.parent_path() / "build-last.log", ec);
        std::lock_guard<std::mutex> lock(buildMutex_);
        ++runCount_;
        building_ = false;
    });
}

Json Workspace::toolchainCheck(const std::string& target) const {
    for (char c : target) if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '-')) throw std::runtime_error("bad target: " + target);
    std::string cmd = shellQuote(buildTool) + " --check-toolchain " + target + " --json 2>&1";
#if defined(_WIN32)
    cmd = "\"" + cmd + "\"";
    FILE* p = shellOpen(cmd);
#else
    FILE* p = popen(cmd.c_str(), "r");
#endif
    if (!p) throw std::runtime_error("cannot start aiversebuild");
    std::string out;
    char buf[1024];
    while (std::fgets(buf, sizeof buf, p)) out += buf;
#if defined(_WIN32)
    shellClose(p);
#else
    pclose(p);
#endif
    size_t brace = out.find('{');
    if (brace == std::string::npos) {
        while (!out.empty() && std::isspace(static_cast<unsigned char>(out.back()))) out.pop_back();
        std::error_code ec;
        if (buildTool.empty() || !std::filesystem::exists(buildTool, ec)) throw std::runtime_error("aiversebuild не найден: " + (buildTool.empty() ? std::string("путь не задан") : buildTool));
        throw std::runtime_error(out.empty() ? "aiversebuild ничего не ответил (" + buildTool + ")" : "aiversebuild: " + out.substr(0, 400));
    }
    return Json::parse(out.substr(brace));
}

void Workspace::registerOp(Op op) {
    for (auto& o : ops_) if (o.name == op.name) { o = std::move(op); return; }
    ops_.push_back(std::move(op));
}

// Every log of the editor and its tools goes to <engine>/logs (git-ignored): editor.log (agent and
// editor actions), build-<target>-<time>.log + build-last.log (aiversebuild output).
std::string Workspace::logsDir() const {
    std::error_code ec;
    fs::path d = (engineDir.empty() ? fs::current_path(ec) : fs::path(engineDir)) / "logs";
    fs::create_directories(d, ec);
    return d.string();
}

static std::string stamp(const char* fmt) {
    std::time_t t = std::time(nullptr);
    std::tm tm{};
#if defined(_WIN32)
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    char buf[32];
    std::strftime(buf, sizeof buf, fmt, &tm);
    return buf;
}

void Workspace::log(const std::string& source, const std::string& text, bool error) {
    activity.push_back({clock(), source, text, error});
    if (std::ofstream f(fs::path(logsDir()) / "editor.log", std::ios::app); f)
        f << stamp("%Y-%m-%d %H:%M:%S") << ' ' << source << (error ? " ERROR " : " ") << text << '\n';
    if (activity.size() > 500) activity.erase(activity.begin(), activity.begin() + 100);
}

std::string Workspace::relative(const std::string& file) const {
    std::error_code ec;
    fs::path rel = fs::relative(fs::path(file), fs::path(project.dir), ec);
    return ec || rel.empty() ? file : rel.generic_string();
}

Json Workspace::toolList() const {
    Json tools = Json::array();
    for (auto& o : ops_) {
        Json t = Json::object();
        t.set("name", str(o.name));
        t.set("description", str(o.description+(o.studioLinkOnly?" Requires authenticated HTML5 Studio link; no local fallback.":"")));
        Json s = o.schema.isObject() ? o.schema : Json::object();
        if (!s.has("type")) s.set("type", str("object"));
        if (!s.has("properties")) s.set("properties", Json::object());
        t.set("inputSchema", s);
        tools.push(t);
    }
    return tools;
}

Json Workspace::call(const std::string& name, const Json& params, const std::string& source) {
    for (auto& o : ops_) {
        if (o.name != name) continue;
        try {
            Json r = o.fn(params.isObject() ? params : Json::object());
            if (source != "editor" && r.has("summary")) log(source, r.getStr("summary"));
            return r;
        } catch (const std::exception& e) {
            if (source != "editor") log(source, name + ": " + e.what(), true);
            Json err = Json::object();
            err.set("error", str(e.what()));
            return err;
        }
    }
    Json err = Json::object();
    err.set("error", str("unknown operation '" + name + "'"));
    return err;
}

std::vector<GameInfo> Workspace::listGames() const {
    std::vector<GameInfo> out;
    std::error_code ec;
    for (auto& e : fs::directory_iterator(gamesDir(), ec)) {
        if (!e.is_directory() || !fs::exists(e.path() / "game.json")) continue;
        GameInfo g;
        g.id = e.path().filename().string();
        g.dir = e.path().string();
        try {
            Json m = Json::parseFile((e.path() / "game.json").string());
            g.name = m.getStr("name", g.id);
            g.maps = int(m["maps"].size());
        } catch (...) { g.name = g.id + " (ошибка game.json)"; }
        out.push_back(g);
    }
    std::sort(out.begin(), out.end(), [](const GameInfo& a, const GameInfo& b) { return a.id < b.id; });
    return out;
}

bool Workspace::isTemplateProject() const {
    // openGame canonicalizes project.dir. Compare ancestors by identity, including on
    // case-insensitive filesystems. A sibling named templates-copy is a user project.
    std::error_code ec;
    const fs::path catalog = gamesDir();
    if (!fs::is_directory(catalog, ec)) return bool(ec) && ec != std::errc::no_such_file_or_directory;
    for (fs::path parent(project.dir); !parent.empty(); parent = parent.parent_path()) {
        if (fs::equivalent(parent, catalog, ec) || ec) return true;
        if (parent == parent.root_path()) break;
    }
    return false;
}

bool Workspace::openGame(const std::string& idOrDir, std::string* err) {
    return openGame(idOrDir, err, DescriptorPolicy::EnsureOnOpen);
}

bool Workspace::openGame(const std::string& idOrDir, std::string* err, DescriptorPolicy policy) {
    // a .aiverse (double-click / Open with), a project folder, its game.json, or a template id
    std::string why;
    std::string dir = resolveProjectDir(idOrDir, &why);
    if (dir.empty() && !isProjectFilePath(idOrDir) && fs::exists(fs::path(gamesDir()) / idOrDir / "game.json")) dir = gamesDir() + "/" + idOrDir;
    if (dir.empty()) { if (err) *err = why.empty() ? "no game.json in " + idOrDir : why; return false; }
    std::error_code ec;
    dir = fs::weakly_canonical(dir, ec).string();
    // A standalone asset-history owner can recover the same native journal
    // before Project::load checks for an outstanding coordinated transaction.
    std::unique_ptr<ProjectAssetWriteLock> assetLease;
    if(recoverAssetsBeforeProjectLoad){
        try {
            assetLease=std::make_unique<ProjectAssetWriteLock>(dir);
            recoverAssetsBeforeProjectLoad(dir);
        }catch(const std::exception& e){if(err)*err=e.what();return false;}
    }
    if (!project.load(dir, err)) return false;
    ++projectLifetime_; // includes reopening the same project
    buildingGraphDiagnosticsProvider={}; // never expose the previous project's runtime
    buildingModuleProvider={};
    {   // recent projects (shared with aiversemcp); the engine's own templates aren't user projects
        const bool isTemplate = isTemplateProject();
        bool created = false;
        // Keep the legacy editor's create-on-open path. Studio and MCP preview first.
        project.file = isTemplate || policy == DescriptorPolicy::DeferUntilMigration
            ? findProjectFile(dir) : ensureProjectFile(dir, &created);
        if (created) log("editor", "Создан файл проекта " + fs::path(project.file).filename().string() + " (двойной клик по нему открывает проект)");
        if (!isTemplate) rememberProject(dir, project.manifest.getStr("name", fs::path(dir).filename().string()), project.file);
    }
    // open the first map of the game (or a fresh one)
    std::string first = project.manifest["maps"][0].getStr("file");
    std::string merr;
    if (first.empty() || !map.load(dir + "/" + first, &merr)) map.reset(48, 32);
    note({Change::Project, 0, 0, -1, -1, -1, "Открыта игра " + project.manifest.getStr("name", idOrDir)});
    return true;
}

// ================================================================= operations

namespace {
// device_list (any host): the presets of apps/editor/Devices.h, shared with the Studio Game window.
Json deviceListJson(const std::string& filter) {
    auto lower = [](std::string v) { for (auto& c : v) c = char(std::tolower((unsigned char)c)); return v; };
    const std::string f = lower(filter);
    static const char* cutNames[] = {"none", "notch", "island", "punch-center", "punch-left", "waterdrop"};
    auto insets = [](const Insets4& i) {
        Json j = Json::object();
        j.set("left", Json::number(double(i.left), 0)); j.set("top", Json::number(double(i.top), 0));
        j.set("right", Json::number(double(i.right), 0)); j.set("bottom", Json::number(double(i.bottom), 0));
        return j;
    };
    Json arr = Json::array();
    for (const auto& d : kDevices) {
        if (!f.empty() && lower(d.name).find(f) == std::string::npos && lower(d.id).find(f) == std::string::npos &&
            lower(d.group).find(f) == std::string::npos) continue;
        Json j = Json::object();
        j.set("id", Json::string(d.id)); j.set("name", Json::string(d.name)); j.set("group", Json::string(d.group));
        j.set("points", Json::string(std::to_string(d.w) + "x" + std::to_string(d.h)));
        j.set("pixels", Json::string(std::to_string(int(std::lround(d.w * d.scale))) + "x" + std::to_string(int(std::lround(d.h * d.scale)))));
        j.set("scale", Json::number(double(d.scale), 3));
        if (d.w > 0) { j.set("safePortrait", insets(d.portrait)); j.set("safeLandscape", insets(d.landscape)); }
        j.set("cutout", Json::string(cutNames[int(d.cutout)]));
        j.set("touch", Json::fromBool(d.touch));
        j.set("gpuTier", Json::number(int64_t(d.gpuTier)));
        arr.push(j);
    }
    Json r = Json::object();
    r.set("devices", arr);
    return r;
}
} // namespace

void Workspace::registerCoreOps() {
    registerStudioPlayTools(*this);
    registerPulseOps(*this, shellQuote);
    auto add = [this](const char* name, const char* desc, const char* sch, OpFn fn) {
        registerOp({name, desc, schema(sch), std::move(fn)});
    };
    add("time_series_preview", "Validate AITS1 text and replay synchronized physical channels without modifying the project.",
        R"({"type":"object","properties":{"recording":{"type":"string","maxLength":65536}},"required":["recording"],"additionalProperties":false})",
        timeSeriesPreview);
    // MCP registry introspection: agents can distinguish registered operations from live/GUI-only support.
    // This is a source-of-truth snapshot of the Workspace, NOT proof that GPU features are operational.
    add("mcp_registry", "Inspect registered MCP operations and GUI-only restrictions; filter by prefix. Registration does not prove runtime support.",
        R"({"type":"object","properties":{"prefix":{"type":"string"}},"additionalProperties":false})",
        [this](const Json& p) {
            const std::string prefix = p.getStr("prefix");
            Json result = Json::object(), entries = Json::array();
            int total = 0, guiOnly = 0;
            for (const auto& op : ops_) {
                if (!prefix.empty() && op.name.rfind(prefix, 0) != 0) continue;
                Json entry = Json::object();
                entry.set("name", str(op.name));
                entry.set("guiOnly", Json::fromBool(op.guiOnly));
                entry.set("studioLinkOnly", Json::fromBool(op.studioLinkOnly));
                entry.set("inputSchema", op.schema.isObject() ? op.schema : Json::object());
                entries.push(entry);
                ++total;
                if (op.guiOnly) ++guiOnly;
            }
            result.set("tools", entries);
            result.set("count", Json::number(int64_t(total)));
            result.set("guiOnlyCount", Json::number(int64_t(guiOnly)));
            result.set("note", str("Registration only. Verify tools/call against the built MCP executable and active editor; compile-time capabilities and runtime dependencies may differ."));
            return result;
        });
    add("building_graph_diagnostics", "Read actual building graph invalidation ACK state from an attached runtime owner. Returns unavailable without a provider; ACK does not mean completed graph rebuild.",
        R"({"type":"object","properties":{"sceneId":{"type":"string","pattern":"^[1-9][0-9]{0,18}$"}},"required":["sceneId"],"additionalProperties":false})",
        [this](const Json& p){
            const auto raw=p.getStr("sceneId");
            if(raw.empty()||raw.size()>19||raw[0]=='0')throw std::runtime_error("Invalid building scene ID");
            uint64_t id=0;
            for(char c:raw){
                if(c<'0'||c>'9'||id>(uint64_t(INT64_MAX)-uint64_t(c-'0'))/10)
                    throw std::runtime_error("Invalid building scene ID");
                id=id*10+uint64_t(c-'0');
            }
            Json out=Json::object();
            if(!buildingGraphDiagnosticsProvider){
                out.set("available",Json::fromBool(false));
                out.set("reason",str("No runtime building diagnostics provider attached"));
                return out;
            }
            const auto snapshot=buildingGraphDiagnosticsProvider(id);
            out.set("available",Json::fromBool(snapshot.isObject()));
            if(snapshot.isObject())out.set("snapshot",snapshot);
            else out.set("reason",str("Building scene diagnostics unavailable"));
            return out;
        });
    add("feature_readiness_get", "Read an existing engine readiness report snapshot; not live verification.",
        R"({"type":"object","additionalProperties":false})",
        [this](const Json&) { return featureReadinessSnapshot(*this); });
    add("feature_readiness_query", "Page feature readiness snapshot sections: features, tasks, dependencies, blockers and schedule.",
        R"({"type":"object","properties":{"section":{"enum":["features","tasks","dependencies","blockers","schedule"]},"owner":{"type":"string"},"feature":{"type":"string"},"kind":{"type":"string"},"offset":{"type":"integer","minimum":0},"limit":{"type":"integer","minimum":1,"maximum":200}},"additionalProperties":false})",
        [this](const Json& p) { return featureReadinessQuery(*this,p); });
    add("feature_readiness_status_get", "Inspect report-generation job status without opening a game.",
        R"({"type":"object","additionalProperties":false})",
        [this](const Json&) {
            Json out=Json::object();
            out.set("busy", Json::fromBool(building()));
            out.set("label",str(runLabel()));
            out.set("runCount",num(int64_t(runCount())));
            out.set("exitCode",num(int64_t(buildResult())));
            return out;
        });
    add("feature_readiness_refresh", "Queue the fixed local feature policy report generator. Does not build, test or mutate a project.",
        R"({"type":"object","additionalProperties":false})",
        [this](const Json&) {
            if (building()) throw std::runtime_error("Another background job is running");
            if (engineDir.empty()) throw std::runtime_error("Engine root is unavailable");
            const auto script=fs::absolute(fs::path(engineDir)/"tools/agents/feature_policy.py");
            const auto output=fs::absolute(fs::path(engineDir)/"logs/feature-readiness.json");
            if (!fs::is_regular_file(script)) throw std::runtime_error("Feature policy script unavailable");
            const char* env=std::getenv("AIVERSE_PYTHON");
#if defined(_WIN32)
            const std::string python=env&&*env?env:"python";
#else
            const std::string python=env&&*env?env:"python3";
#endif
            auto safeArg=[](const std::string& value) {
                if (value.find_first_of("\r\n")!=std::string::npos) throw std::runtime_error("Unsupported newline in tool argument");
#if defined(_WIN32)
                if (value.find_first_of("\"%!^&|<>")!=std::string::npos) throw std::runtime_error("Unsupported command character");
#endif
                return shellQuote(value);
            };
            const std::string command=safeArg(python)+" "+safeArg(script.string())+" --base origin/main --output "+safeArg(output.string());
            const int count=runCount();
            startCommand(command,"Feature readiness report","feature-readiness");
            Json out=Json::object();
            out.set("queued",Json::fromBool(true));
            out.set("runCount",num(int64_t(count)));
            return out;
        });
    add("simulation_budget_plan", "Calculate deterministic recurring decision visits per tick and maximum revisit latency. Pure planning only; does not change rules or live simulation.",
        R"({"type":"object","properties":{"count":{"type":"integer","minimum":0,"maximum":2000000000},"periodTicks":{"type":"integer","minimum":1,"maximum":36000},"maxVisitsPerTick":{"type":"integer","minimum":0,"maximum":2000000000}},"required":["count","periodTicks"],"additionalProperties":false})",
        [](const Json& p){
            auto read=[&](const char* key,uint32_t maximum,uint32_t minimum,bool required){
                if(!p.has(key)&&!required)return uint32_t(0);
                const auto& v=p[key];
                if(!v.isNumber()||q16(v.fx())%kQ16One||v.integer()<minimum||uint64_t(v.integer())>maximum)
                    throw std::runtime_error(std::string("invalid simulation budget field: ")+key);
                return uint32_t(v.integer());
            };
            const auto count=read("count",2000000000,0,true);
            const auto period=read("periodTicks",36000,1,true);
            const auto cap=read("maxVisitsPerTick",2000000000,0,false);
            const auto plan=lib::runtime::planRecurringWork(count,period,cap);
            Json out=Json::object();
            out.set("visitsPerTick",Json::number(int64_t(plan.visitsPerTick)));
            out.set("maxRevisitTicks",Json::number(int64_t(plan.maxRevisitTicks)));
            out.set("meetsPeriod",Json::fromBool(plan.meetsPeriod));
            return out;
        });
    auto needProject = [this] { if (project.dir.empty()) throw std::runtime_error("no game is open: call open_game first"); };
    auto entityRef = [this](const Json& p) {
        int i = -1;
        if (p.has("id")) i = map.findEntity(ps(p, "id"));
        else if (p.has("index")) i = pi(p, "index", -1);
        if (i < 0 || i >= int(map.data.entities.size())) throw std::runtime_error("entity not found (pass \"id\" or \"index\")");
        return i;
    };
    auto entityJson = [this](int i) {
        const auto& e = map.data.entities[size_t(i)];
        Json j = Json::object();
        j.set("index", Json::number(int64_t(i)));
        if (!e.id.empty()) j.set("id", str(e.id));
        j.set("type", str(e.type));
        j.set("owner", Json::number(int64_t(e.owner)));
        j.set("x", num(e.x)); j.set("z", num(e.z));
        if (e.garrison >= 0) j.set("garrison", Json::number(int64_t(e.garrison)));
        if (e.amount >= 0) j.set("amount", num(e.amount));
        return j;
    };
    auto rulesChanged = [this](const std::string& what) {
        project.rulesDirty = true;
        if(!project.reloadRules()) throw std::runtime_error("rules rejected by the loader: " + project.rulesError);
        std::string err;
        if(!project.saveRules(&err,what)) throw std::runtime_error(err);
        note({Change::Rules, 0, 0, -1, -1, -1, what});
    };

    // ---------------------------------------------------------------- games
    auto templatesJson = [this] {
        Json arr = Json::array();
        // official catalog templates (from the package cache) + engine templates the catalog does not replace
        for (auto& t : hubTemplates(engineDir, true)) {
            Json j = Json::object();
            j.set("id", str(t.id)); j.set("name", str(t.name));j.set("genre",str(t.genre));
            j.set("source", str(t.source));
            if (!t.version.empty()) j.set("version", str(t.version));
            if (!t.description.empty()) j.set("description", str(t.description));
            if (!t.dir.empty()) j.set("dir", str(t.dir));
            j.set("maps", Json::number(int64_t(t.maps)));
            arr.push(j);
        }
        return arr;
    };
    auto projectsJson = [this] {
        Json arr = Json::array();
        for (auto& pr : recentProjects()) {
            Json j = Json::object();
            j.set("name", str(pr.name)); j.set("dir", str(pr.dir)); j.set("exists", Json::fromBool(pr.exists));
            if (!pr.file.empty()) j.set("file", str(pr.file));
            j.set("open", Json::fromBool(pr.dir == project.dir));
            arr.push(j);
        }
        return arr;
    };
    add("list_projects", "Recently opened game projects (they live anywhere on disk) and the engine's templates to start a new one from.", "{}",
        [=](const Json&) {
            Json r = Json::object();
            r.set("projects", projectsJson());
            r.set("templates", templatesJson());
            r.set("defaultLocation", str(defaultProjectsDir()));
            return r;
        });
    add("list_games", "Same as list_projects (kept for older agents): recent projects + templates.", "{}", [=](const Json&) {
        Json r = Json::object();
        r.set("projects", projectsJson());
        r.set("templates", templatesJson());
        r.set("games", projectsJson());
        return r;
    });
    add("open_game", "Open a game project by its .aiverse (or legacy .rtsproj) file or folder path (or a template id from templates/ to edit the template itself); opens its first map.",
        R"({"properties": {"game": {"type": "string", "description": "project .aiverse / .rtsproj file or folder (absolute), or a template id"}}, "required": ["game"]})", [this](const Json& p) {
            std::string err;
            if (!openGame(ps(p, "game"), &err, DescriptorPolicy::DeferUntilMigration)) throw std::runtime_error(err);
            Json r = ok();
            r.set("dir", str(project.dir));
            if (!project.file.empty()) r.set("file", str(project.file));
            r.set("summary", str("Открыт проект " + project.manifest.getStr("name")));
            return r;
        });
    auto create = [this](const Json& p) {
        const std::string name = ps(p, "name");
        std::string location = ps(p, "location", defaultProjectsDir());
        const std::string folder = ps(p, "folder", ps(p, "id"));
        std::string err;
        const std::string dir = createProject(engineDir, ps(p, "template", "skirmish"), name, location, folder, &err);
        if (dir.empty()) throw std::runtime_error(err);
        if (!openGame(dir, &err)) throw std::runtime_error(err);
        Json r = ok();
        r.set("dir", str(dir));
        if (!project.file.empty()) r.set("file", str(project.file));
        r.set("summary", str("Создан проект «" + name + "» в " + dir));
        return r;
    };
    add("create_project", "Create a new game project in a folder of your choice from a template (list_projects shows them; "
        "'empty' = minimal game; 'pkg:<id>' = a template package of the catalog, package_search {category: templates} finds more) and open it. location: parent folder (default ~/AiverseProjects); folder: name of the new folder (default: from the name).",
        R"({"properties": {"name": {"type": "string"}, "template": {"type": "string"}, "location": {"type": "string"}, "folder": {"type": "string"}}, "required": ["name"]})",
        create);
    add("create_game", "Same as create_project (older name; 'id' = folder).",
        R"({"properties": {"id": {"type": "string"}, "name": {"type": "string"}, "template": {"type": "string"}, "location": {"type": "string"}}, "required": ["name"]})",
        create);
    add("game_info", "Manifest (game.json), rules summary and maps of the open game.", "{}", [this, needProject](const Json&) {
        needProject();
        Json r = Json::object();
        r.set("dir", str(project.dir));
        r.set("manifest", project.manifest);
        r.set("originalManifest", str(project.manifest.dump()));
        Json s = Json::object();
        s.set("resources", Json::number(int64_t(project.rules.resources.size())));
        s.set("types", Json::number(int64_t(project.rules.types.size())));
        s.set("techs", Json::number(int64_t(project.rules.techs.size())));
        s.set("factions", Json::number(int64_t(project.rules.factions.size())));
        r.set("rulesSummary", s);
        if (!project.rulesError.empty()) r.set("rulesError", str(project.rulesError));
        return r;
    });
    add("set_manifest", "Set a value in game.json (name, version, orientation, window, icon, maps, input, ...). Saved immediately. An empty path replaces the object root. valueJson accepts raw JSON without browser numeric conversion; expectedManifest guards against changes since game_info.originalManifest. window = desktop window: {mode: windowed|fixed|maximized|fullscreen, width, height, minWidth, minHeight, keepAspect, allowFullscreen, macos|windows|linux: overrides}.",
        R"({"properties": {"path": {"type": "string"}, "value": {}, "valueJson": {"type": "string"}, "expectedManifest": {"type": "string"}}, "required": ["path"], "oneOf": [{"required": ["value"]}, {"required": ["valueJson"]}]})", [this, needProject](const Json& p) {
            needProject();
            if(p.has("expectedManifest") && (!p["expectedManifest"].isString() || p.getStr("expectedManifest")!=project.manifest.dump()))
                throw std::runtime_error("Project settings changed; reload before saving");
            if(!p["path"].isString() || p.has("value")==p.has("valueJson") ||
               (p.has("valueJson") && !p["valueJson"].isString()))
                throw std::runtime_error("Manifest path and exactly one value or valueJson are required");
            const Json value=p.has("valueJson")?Json::parse(p.getStr("valueJson")):p["value"];
            if(ps(p,"path").empty() && !value.isObject())
                throw std::runtime_error("Project settings must be a JSON object");
            Json backup=project.manifest;
            *jsonPath(project.manifest, ps(p, "path"), true) = value;
            std::string err;
            if (!project.saveManifest(&err,"Manifest: "+ps(p,"path"))) {project.manifest=std::move(backup);throw std::runtime_error(err);}
            Json r = ok();
            r.set("summary", str("game.json: " + ps(p, "path")));
            return r;
        });

    add("web_graphics", "Web graphics backend of the open game (docs/webgpu.md): mode auto|webgpu|webgl2 "
        "(game.json graphics.web; auto = WebGPU when the project ships webgpu/shaders.wgslpack, else WebGL2) and the "
        "WGSL pack state. Pass mode to change it (saved to game.json immediately); without mode it only reports. "
        "Record the pack with tools/webgpu/record_pack.sh on a web build of this project, then copy it to webgpu/shaders.wgslpack.",
        R"({"properties": {"mode": {"type": "string", "enum": ["auto", "webgpu", "webgl2"]}, "expectedManifest": {"type": "string"}}})",
        [this, needProject](const Json& p) {
            needProject();
            if (p.has("mode")) {
                const std::string mode = p["mode"].isString() ? p.getStr("mode") : std::string();
                if (mode != "auto" && mode != "webgpu" && mode != "webgl2") throw std::runtime_error("mode must be auto, webgpu or webgl2");
                if (p.has("expectedManifest") && (!p["expectedManifest"].isString() || p.getStr("expectedManifest") != project.manifest.dump()))
                    throw std::runtime_error("Project settings changed; reload before saving");
                if (aiverse::build::webGraphicsMode(project.manifest) != mode) {
                    Json backup = project.manifest;
                    const Json g = aiverse::build::withWebGraphicsMode(project.manifest, mode);
                    if (g.size()) project.manifest.set("graphics", g); else project.manifest.erase("graphics");
                    std::string err;
                    if (!project.saveManifest(&err, "Manifest: graphics.web")) { project.manifest = std::move(backup); throw std::runtime_error(err); }
                }
            }
            const auto plan = aiverse::build::webGraphicsPlan(project.manifest, project.dir);
            Json r = ok();
            r.set("mode", str(plan.mode));
            r.set("webgpu", Json::fromBool(plan.webgpu));
            r.set("pack", Json::fromBool(plan.packBytes > 0));   // present in the project (shipped unless webgl2)
            r.set("packPath", str(aiverse::build::kWebGpuPackPath));
            r.set("packBytes", Json::number(int64_t(plan.packBytes)));
            r.set("summary", str(plan.note));
            r.set("originalManifest", str(project.manifest.dump()));
            return r;
        });

    add("project_history_status","Inspect bounded project document history (separate from map history).","{}",[this,needProject](const Json&){
        needProject();return project.historyStatus();
    });
    add("project_history_step","Undo or redo one saved project document edit. Requires exact version from project_history_status; refuses conflicts.",
        R"({"properties":{"direction":{"type":"string","enum":["undo","redo"]},"expectedVersion":{"type":"string"}},"required":["direction","expectedVersion"]})",
        [this,needProject](const Json& p){
            needProject();
            const auto direction=p.getStr("direction");
            if(direction!="undo"&&direction!="redo")throw std::runtime_error("Invalid project history direction");
            if(!p["expectedVersion"].isString())throw std::runtime_error("Project history version required");
            std::string err;
            if(!project.historyStep(direction=="redo",p.getStr("expectedVersion"),&err))throw std::runtime_error(err);
            note({Change::Rules,0,0,-1,-1,-1,"Project history: "+direction});
            return project.historyStatus();
        });
    // Linked Studio-only asset operations. The standalone MCP registry
    // advertises the schema, but the native session owns the actual mutation.
    auto addLinked=[this](const char* name,const char* desc,const char* sch,OpFn fn){
        registerOp({name,desc,schema(sch),std::move(fn),false,true});
    };
    const auto requireStudioLink=[](const Json&)->Json{throw std::runtime_error("Requires an authenticated HTML5 Studio agent link");};
    addLinked("view_wind","Control forest and nature in the private PHYSIS viewport.",windShowcaseSchema,requireStudioLink);
    // Collaborative editing (docs/collab.md): the agent works inside the linked Studio's session as that
    // Studio's agent (own undo stack, its name on every change, its status shown to everyone).
    addLinked("collab_status","Collaborative session of the linked Studio: link state, participants with cursors/selections/status, recent changes with authors, invite (host only).",
        R"({"type":"object","properties":{},"additionalProperties":false})",requireStudioLink);
    addLinked("collab_host","Start hosting the open map as a collaborative session; returns the invite others join with. address: what others dial (default: this machine's LAN address); port 0 = 47390 or a free one. relay: host:port of the developer's own aiverse_collab_relay to host over the internet instead of the LAN.",
        R"({"type":"object","properties":{"address":{"type":"string"},"port":{"type":"integer","minimum":0,"maximum":65535},"loopbackOnly":{"type":"boolean"},"relay":{"type":"string"},"name":{"type":"string"}},"additionalProperties":false})",requireStudioLink);
    addLinked("collab_join","Join a collaborative session with an invite (aiverse-collab:1:...); the linked Studio's map is replaced by the session map.",
        R"({"type":"object","properties":{"invite":{"type":"string"},"name":{"type":"string"}},"required":["invite"],"additionalProperties":false})",requireStudioLink);
    addLinked("collab_leave","Leave the collaborative session (the map keeps its current state).",
        R"({"type":"object","properties":{},"additionalProperties":false})",requireStudioLink);
    addLinked("collab_presence","Tell the other participants what the agent is doing: name, status line, world cursor {x,y,z} and lease (ids it is working on). Selection comes from the Studio selection.",
        R"({"type":"object","properties":{"name":{"type":"string"},"status":{"type":"string"},"cursor":{"type":"object","properties":{"x":{"type":"number"},"y":{"type":"number"},"z":{"type":"number"}}},"lease":{"type":"array","items":{"type":"string"}}},"additionalProperties":false})",requireStudioLink);
    addLinked("collab_undo","Undo the agent's own last map edit in the session; paths someone else changed since are skipped and counted.",
        R"({"type":"object","properties":{},"additionalProperties":false})",requireStudioLink);
    addLinked("collab_redo","Redo the agent's own last undone map edit in the session.",
        R"({"type":"object","properties":{},"additionalProperties":false})",requireStudioLink);
    addLinked("physis_nature_preview","Inspect or control the PHYSIS nature preview in linked Studio.",
        physisNatureCommandSchema,requireStudioLink);
    for(const char* name:{"animation_runtime_status","rig_runtime_status"})
        addLinked(name,"Read per-entity animation diagnostics from the running Studio play-test.",
            R"({"type":"object","properties":{},"additionalProperties":false})",requireStudioLink);
    for(const char* name:{"animation_editor_open","rig_editor_open"})
        addLinked(name,"Open a saved or inline animation graph in the linked editor.",
            R"({"type":"object","properties":{"name":{"type":"string"},"graph":{"type":"object"}}})",requireStudioLink);
    for(const char* name:{"animation_editor_status","rig_editor_status"})
        addLinked(name,"Read the linked editor draft, evaluated local pose and contact diagnostics.",
            R"({"type":"object","properties":{},"additionalProperties":false})",requireStudioLink);
    addLinked("studio_planet_forest_live","Read the completed local ECS forest snapshot for the current saved planetary map. No remote simulation, no mutation.",
        R"({"type":"object","properties":{"expectedProject":{"type":"string"},"mapPath":{"type":"string"},"expectedRevision":{"type":"string"}},"required":["expectedProject","mapPath","expectedRevision"],"additionalProperties":false})",requireStudioLink);
    addLinked("studio_planet_scene_get","Read desired and rendered surface body and the current Scene orbit camera, with project/map/revision guards.",
        R"({"type":"object","properties":{"expectedProject":{"type":"string"},"mapPath":{"type":"string"},"expectedRevision":{"type":"string"}},"required":["expectedProject","mapPath","expectedRevision"],"additionalProperties":false})",requireStudioLink);
    addLinked("studio_planet_scene_body_set","Select a surface body in linked Studio, or empty body for Auto. Changes only transient Scene state; wait for activeBody before camera edits.",
        R"({"type":"object","properties":{"expectedProject":{"type":"string"},"mapPath":{"type":"string"},"expectedRevision":{"type":"string"},"body":{"type":"string"}},"required":["expectedProject","mapPath","expectedRevision","body"],"additionalProperties":false})",requireStudioLink);
    addLinked("studio_planet_scene_camera_set","Set the current planetary Scene orbit camera in body-local metres and radians. Transient view only; no ECS or document mutation.",
        R"({"type":"object","properties":{"expectedProject":{"type":"string"},"mapPath":{"type":"string"},"expectedRevision":{"type":"string"},"body":{"type":"string"},"target":{"type":"array","items":{"type":"number"},"minItems":3,"maxItems":3},"distance":{"type":"number","minimum":2,"maximum":8192},"yaw":{"type":"number","minimum":-1000,"maximum":1000},"pitch":{"type":"number","minimum":-1.5707963,"maximum":1.5707963},"ortho":{"type":"boolean"}},"required":["expectedProject","mapPath","expectedRevision","body","target","distance","yaw","pitch","ortho"],"additionalProperties":false})",requireStudioLink);
    addLinked("studio_asset_history","Read current linked Studio asset history and project identity.",
        R"({"type":"object","properties":{},"additionalProperties":false})",[](const Json&)->Json{
            throw std::runtime_error("Requires an authenticated HTML5 Studio agent link");
        });
    addLinked("studio_asset_catalog","Read existing linked Studio content GUIDs and importer settings; no metadata creation.",
        R"({"type":"object","properties":{"expectedProject":{"type":"string"},"offset":{"type":"integer"},"limit":{"type":"integer"}},"required":["expectedProject"]})",[](const Json&)->Json{
            throw std::runtime_error("Requires an authenticated HTML5 Studio agent link");
        });
    addLinked("studio_asset_meta_patch","Change one existing asset importer setting through linked Studio history.",
        R"({"type":"object","properties":{"expectedProject":{"type":"string"},"expectedVersion":{"type":"string"},"guid":{"type":"string"},"key":{"type":"string"},"value":{}},"required":["expectedProject","expectedVersion","guid","key","value"]})",[](const Json&)->Json{
            throw std::runtime_error("Requires an authenticated HTML5 Studio agent link");
        });
    addLinked("studio_asset_folder_create","Create a content folder through linked Studio history.",
        R"({"type":"object","properties":{"expectedProject":{"type":"string"},"expectedVersion":{"type":"string"},"parent":{"type":"string"},"name":{"type":"string"}},"required":["expectedProject","expectedVersion","parent","name"]})",[](const Json&)->Json{
            throw std::runtime_error("Requires an authenticated HTML5 Studio agent link");
        });
    addLinked("studio_history_capabilities","Inspect linked Studio history policy for every registered MCP operation. Unverified means potential side effects, not safe bulk undo.",
        R"({"type":"object","properties":{},"additionalProperties":false})",[](const Json&)->Json{throw std::runtime_error("Requires an authenticated HTML5 Studio agent link");});
    addLinked("studio_asset_move_preview","Review internal content move or rename by existing GUIDs; no external import.",
        R"({"type":"object","properties":{"expectedProject":{"type":"string"},"expectedVersion":{"type":"string"},"guids":{"type":"array","items":{"type":"string"},"minItems":1,"maxItems":64},"destination":{"type":"string"},"newName":{"type":"string"}},"required":["expectedProject","expectedVersion","guids","destination"]})",
        [](const Json&)->Json{throw std::runtime_error("Requires an authenticated HTML5 Studio agent link");});
    addLinked("studio_asset_move_commit","Apply a reviewed linked Studio internal move using its token and explicit non-destructive decisions.",
        R"({"type":"object","properties":{"expectedProject":{"type":"string"},"expectedVersion":{"type":"string"},"token":{"type":"string"},"decisions":{"type":"array","items":{"type":"object","properties":{"id":{"type":"integer"},"action":{"type":"string","enum":["import","keep-both","skip"]}},"required":["id","action"]}}},"required":["expectedProject","expectedVersion","token","decisions"]})",
        [](const Json&)->Json{throw std::runtime_error("Requires an authenticated HTML5 Studio agent link");});
    addLinked("studio_asset_dependencies","Read known direct or multi-hop dependency edges by existing GUID, paginated.",
        R"({"type":"object","properties":{"expectedProject":{"type":"string"},"guid":{"type":"string"},"depth":{"type":"integer","minimum":1,"maximum":16},"offset":{"type":"integer","minimum":0,"maximum":65536},"limit":{"type":"integer","minimum":1,"maximum":100},"direction":{"type":"string","enum":["all","incoming","outgoing"]},"expectedToken":{"type":"string"}},"required":["expectedProject","guid"],"additionalProperties":false})",
        [](const Json&)->Json{throw std::runtime_error("Requires an authenticated HTML5 Studio agent link");});
    addLinked("studio_asset_recovery_storage","Read linked Studio logical recovery storage and quota.",
        R"({"type":"object","properties":{"expectedProject":{"type":"string"}},"required":["expectedProject"],"additionalProperties":false})",
        [](const Json&)->Json{throw std::runtime_error("Requires an authenticated HTML5 Studio agent link");});
    addLinked("studio_asset_trash_list","Read paginated recovery records and retained-history protection.",
        R"({"type":"object","properties":{"expectedProject":{"type":"string"},"offset":{"type":"integer","minimum":0},"limit":{"type":"integer","minimum":1,"maximum":100}},"required":["expectedProject"],"additionalProperties":false})",
        [](const Json&)->Json{throw std::runtime_error("Requires an authenticated HTML5 Studio agent link");});
    addLinked("studio_asset_trash_restore_review","Review exact recovery record identity for restore only.",
        R"({"type":"object","properties":{"expectedProject":{"type":"string"},"id":{"type":"string"}},"required":["expectedProject","id"],"additionalProperties":false})",
        [](const Json&)->Json{throw std::runtime_error("Requires an authenticated HTML5 Studio agent link");});
    addLinked("studio_asset_trash_restore","Restore a reviewed recovery record. Clears asset history; requires explicit confirmation.",
        R"({"type":"object","properties":{"expectedProject":{"type":"string"},"id":{"type":"string"},"token":{"type":"string"},"expectedVersion":{"type":"string"},"confirmed":{"type":"boolean"}},"required":["expectedProject","id","token","expectedVersion","confirmed"],"additionalProperties":false})",
        [](const Json&)->Json{throw std::runtime_error("Requires an authenticated HTML5 Studio agent link");});
    addLinked("studio_asset_delete","Move an existing GUID to reversible project trash. Requires confirmation and current asset history.",
        R"({"type":"object","properties":{"expectedProject":{"type":"string"},"guid":{"type":"string"},"expectedVersion":{"type":"string"},"confirmed":{"type":"boolean"}},"required":["expectedProject","guid","expectedVersion","confirmed"],"additionalProperties":false})",
        [](const Json&)->Json{throw std::runtime_error("Requires an authenticated HTML5 Studio agent link");});
    addLinked("studio_asset_recovery_quota_set","Set retained trash quota in MiB with expected old value; zero means unlimited.",
        R"({"type":"object","properties":{"expectedProject":{"type":"string"},"expectedMiB":{"type":"integer","minimum":0,"maximum":1048576},"quotaMiB":{"type":"integer","minimum":0,"maximum":1048576}},"required":["expectedProject","expectedMiB","quotaMiB"],"additionalProperties":false})",
        [](const Json&)->Json{throw std::runtime_error("Requires an authenticated HTML5 Studio agent link");});
    addLinked("studio_asset_trash_cleanup_review","Review selected history-unprotected recovery slots for cleanup. Permanent purge remains native UI only.",
        R"({"type":"object","properties":{"expectedProject":{"type":"string"},"ids":{"type":"array","items":{"type":"string"},"minItems":1,"maxItems":50}},"required":["expectedProject","ids"],"additionalProperties":false})",
        [](const Json&)->Json{throw std::runtime_error("Requires an authenticated HTML5 Studio agent link");});
    addLinked("studio_agent_history_list","Read retained conversation history links and exact owner boundaries; no mutation.",
        R"({"type":"object","properties":{"expectedProject":{"type":"string"},"offset":{"type":"integer","minimum":0,"maximum":2000},"limit":{"type":"integer","minimum":1,"maximum":100}},"required":["expectedProject"],"additionalProperties":false})",
        [](const Json&)->Json{throw std::runtime_error("Requires an authenticated HTML5 Studio agent link");});
    addLinked("studio_agent_history_step","Undo or redo an exact retained agent edit at its current owner boundary. Stop the hosted agent first.",
        R"({"type":"object","properties":{"expectedProject":{"type":"string"},"scope":{"type":"string","enum":["map","project","assets"]},"historyId":{"type":"string"},"direction":{"type":"string","enum":["undo","redo"]},"expectedVersion":{"type":"string"},"confirmed":{"type":"boolean"}},"required":["expectedProject","scope","historyId","direction","expectedVersion","confirmed"],"additionalProperties":false})",
        [](const Json&)->Json{throw std::runtime_error("Requires an authenticated HTML5 Studio agent link");});
    addLinked("studio_agent_batch_preview","Review the exact fully tracked conversation batch for undo or redo. Stop the hosted agent first.",
        R"({"type":"object","properties":{"expectedProject":{"type":"string"},"direction":{"type":"string","enum":["undo","redo"]}},"required":["expectedProject","direction"],"additionalProperties":false})",
        [](const Json&)->Json{throw std::runtime_error("Requires an authenticated HTML5 Studio agent link");});
    addLinked("studio_agent_batch_apply","Apply a reviewed conversation batch using its exact token; stop the hosted agent first.",
        R"({"type":"object","properties":{"expectedProject":{"type":"string"},"direction":{"type":"string","enum":["undo","redo"]},"token":{"type":"string"},"confirmed":{"type":"boolean"}},"required":["expectedProject","direction","token","confirmed"],"additionalProperties":false})",
        [](const Json&)->Json{throw std::runtime_error("Requires an authenticated HTML5 Studio agent link");});
    addLinked("studio_owner_history","Read linked Map, Project and Assets owner history, version tokens, dirty flags and save availability.",
        R"({"type":"object","properties":{"expectedProject":{"type":"string"}},"required":["expectedProject"],"additionalProperties":false})",
        [](const Json&)->Json{throw std::runtime_error("Requires an authenticated HTML5 Studio agent link");});
    addLinked("studio_owner_history_step","Navigate one owner step or the advertised modelFolder pair in assets. Requires exact owner version and confirmation. Stop hosted agent first.",
        R"({"type":"object","properties":{"expectedProject":{"type":"string"},"scope":{"type":"string","enum":["map","project","assets"]},"direction":{"type":"string","enum":["undo","redo"]},"expectedVersion":{"type":"string"},"confirmed":{"type":"boolean"},"modelFolder":{"type":"boolean"}},"required":["expectedProject","scope","direction","expectedVersion","confirmed"],"additionalProperties":false})",
        [](const Json&)->Json{throw std::runtime_error("Requires an authenticated HTML5 Studio agent link");});
    addLinked("studio_save_documents","Save the currently named map and dirty Project documents with native atomic checkpoints. No Save As or arbitrary file path.",
        R"({"type":"object","properties":{"expectedProject":{"type":"string"},"expectedMap":{"type":"string"},"expectedOwnerVersion":{"type":"string"},"confirmed":{"type":"boolean"}},"required":["expectedProject","expectedMap","expectedOwnerVersion","confirmed"],"additionalProperties":false})",
        [](const Json&)->Json{throw std::runtime_error("Requires an authenticated HTML5 Studio agent link");});
    addLinked("studio_asset_history_reset_review","Read a review of a damaged asset checkpoint. Archive/reset apply remains native UI only.",
        R"({"type":"object","properties":{"expectedProject":{"type":"string"}},"required":["expectedProject"],"additionalProperties":false})",
        [](const Json&)->Json{throw std::runtime_error("Requires an authenticated HTML5 Studio agent link");});
    // ---------------------------------------------------------------- rules
    add("rules_get", "Read rules.json or a part of it by path (e.g. 'types.footman', 'resources', 'triggers[0]'). No path = whole file. "
        "Rules split over files (rules.json \"include\") read as one document; \"extends\" entries are shown as written, "
        "resolved: true shows them with their bases applied (what the game loads). 'files' lists the rules files.",
        R"({"properties": {"path": {"type": "string"}, "resolved": {"type": "boolean"}}})", [this, needProject](const Json& p) {
            needProject();
            const Json resolved = p.getBool("resolved") && needsExtends(project.rulesJson) ? resolveExtends(project.rulesJson) : Json();
            const Json& doc = resolved.isObject() ? resolved : project.rulesJson;
            const Json* v = p.has("path") ? jsonPath(doc, ps(p, "path")) : &doc;
            if (!v) throw std::runtime_error("path not found: " + ps(p, "path"));
            Json r = Json::object();
            r.set("value", *v);
            if (project.rulesOrigin.files.size() > 1) {
                Json files = Json::array();
                for (auto& f : project.rulesFiles()) files.push(str(f));
                r.set("files", files);
            }
            return r;
        });
    add("rules_list", "Compact list of resources, types (id, name, kind, cost) and techs of the open game.", "{}", [this, needProject](const Json&) {
        needProject();
        const auto& R = project.rules;
        Json types = Json::array();
        for (auto& t : R.types) {
            Json j = Json::object();
            j.set("id", str(t.id)); j.set("name", str(t.name));
            j.set("kind", str(t.structure ? "structure" : t.resourceNode >= 0 ? "resource" : t.speed > Real{} ? "unit" : "object"));
            std::string cost;
            for (auto& c : t.cost) cost += std::to_string(c.value.toInt()) + " " + R.resources[c.res].id + " ";
            if (!cost.empty()) j.set("cost", str(cost));
            types.push(j);
        }
        Json res = Json::array();
        for (auto& rd : R.resources) res.push(str(rd.id));
        Json techs = Json::array();
        for (auto& k : R.techs) techs.push(str(k.id));
        Json r = Json::object();
        r.set("resources", res); r.set("types", types); r.set("techs", techs);
        return r;
    });
    add("rules_set", "Set a value in rules.json by path and save. Examples: path 'types.archer' value {...whole type...}; "
        "'types.archer.weapons[0].damage' value 12; 'resources.oil' value {\"start\": 100}. The loader validates the result; "
        "invalid data is rolled back and the error is returned.",
        R"({"properties": {"path": {"type": "string"}, "value": {}}, "required": ["path", "value"]})", [this, needProject, rulesChanged](const Json& p) {
            needProject();
            Json backup = project.rulesJson;
            const bool wasDirty=project.rulesDirty;
            *jsonPath(project.rulesJson, ps(p, "path"), true) = p["value"];
            try { rulesChanged("Правила: " + ps(p, "path")); }
            catch (...) { project.rulesJson = std::move(backup); project.reloadRules(); project.rulesDirty=wasDirty; throw; }
            Json r = ok();
            r.set("summary", str("Правила: " + ps(p, "path")));
            return r;
        });
    add("rules_merge", "Deep-merge an object into rules.json at path (keeps other fields), validate and save.",
        R"({"properties": {"path": {"type": "string"}, "value": {"type": "object"}}, "required": ["path", "value"]})", [this, needProject, rulesChanged](const Json& p) {
            needProject();
            Json backup = project.rulesJson;
            const bool wasDirty=project.rulesDirty;
            std::function<void(Json&, const Json&)> merge = [&](Json& dst, const Json& src) {
                if (!src.isObject() || !dst.isObject()) { dst = src; return; }
                for (auto& [k, v] : src.members()) { Json* d = dst.find(k); if (d) merge(*d, v); else dst.set(k, v); }
            };
            merge(*jsonPath(project.rulesJson, ps(p, "path"), true), p["value"]);
            try { rulesChanged("Правила: " + ps(p, "path")); }
            catch (...) { project.rulesJson = std::move(backup); project.reloadRules(); project.rulesDirty=wasDirty; throw; }
            Json r = ok();
            r.set("summary", str("Правила (слияние): " + ps(p, "path")));
            return r;
        });
    add("rules_delete", "Delete a value from rules.json by path (e.g. 'types.archer'), validate and save.",
        R"({"properties": {"path": {"type": "string"}}, "required": ["path"]})", [this, needProject, rulesChanged](const Json& p) {
            needProject();
            Json backup = project.rulesJson;
            const bool wasDirty=project.rulesDirty;
            if (!erasePath(project.rulesJson, ps(p, "path"))) throw std::runtime_error("path not found");
            try { rulesChanged("Правила: удалено " + ps(p, "path")); }
            catch (...) { project.rulesJson = std::move(backup); project.reloadRules(); project.rulesDirty=wasDirty; throw; }
            Json r = ok();
            r.set("summary", str("Правила: удалено " + ps(p, "path")));
            return r;
        });

    // ---------------------------------------------------------------- maps
    add("map_list", "Maps of the open game (files in maps/ and entries of game.json).", "{}", [this, needProject](const Json&) {
        needProject();
        Json files = Json::array();
        std::error_code ec;
        std::vector<std::string> names;
        for (auto& e : fs::directory_iterator(mapsDir(), ec)) if (e.path().extension() == ".json") names.push_back("maps/" + e.path().filename().string());
        std::sort(names.begin(), names.end());
        for (auto& n : names) files.push(str(n));
        Json r = Json::object();
        r.set("files", files);
        r.set("inGame", project.manifest["maps"]);
        r.set("open", str(map.path.empty() ? "" : relative(map.path)));
        return r;
    });
    add("map_open", "Open a map file of the game (path relative to the game folder, e.g. 'maps/valley.json').",
        R"({"properties": {"file": {"type": "string"}}, "required": ["file"]})", [this, needProject](const Json& p) {
            needProject();
            std::string f = ps(p, "file");
            if (!fs::path(f).is_absolute()) f = project.dir + "/" + f;
            std::string err;
            if (!map.load(f, &err)) throw std::runtime_error(err);
            note({Change::Map, 0, 0, map.data.w - 1, map.data.h - 1, -1, "Открыта карта " + relative(f)});
            Json r = ok();
            r.set("summary", str("Открыта карта " + relative(f)));
            return r;
        });
    add("map_new", "Start a new empty map (not saved until map_save).",
        R"({"properties": {"width": {"type": "integer"}, "height": {"type": "integer"}, "name": {"type": "string"}}, "required": ["width", "height"]})",
        [this](const Json& p) {
            map.reset(std::clamp(pi(p, "width", 64), 8, game::kMaxMapSize), std::clamp(pi(p, "height", 48), 8, game::kMaxMapSize));
            if (p.has("name")) map.data.name = ps(p, "name");
            note({Change::Map, 0, 0, map.data.w - 1, map.data.h - 1, -1, "Новая карта"});
            Json r = ok();
            r.set("summary", str("Новая карта " + std::to_string(map.data.w) + "x" + std::to_string(map.data.h)));
            return r;
        });
    add("map_save", "Save the open map (to its file, or to 'file' relative to the game folder). 'addToGame': also list it in game.json.",
        R"({"properties": {"file": {"type": "string"}, "addToGame": {"type": "boolean"}, "title": {"type": "string"}}})", [this, needProject](const Json& p) {
            needProject();
            std::string f = p.has("file") ? ps(p, "file") : map.path;
            if (f.empty()) throw std::runtime_error("map has no file yet: pass \"file\", e.g. maps/new.json");
            if (!fs::path(f).is_absolute()) f = project.dir + "/" + f;
            std::error_code ec;
            fs::create_directories(fs::path(f).parent_path(), ec);
            std::string err;
            if (!map.save(f, &err)) throw std::runtime_error(err);
            if (p.getBool("addToGame", false)) {
                std::string rel = relative(f);
                bool listed = false;
                for (auto& m : project.manifest["maps"].items()) if (m.getStr("file") == rel) listed = true;
                if (!listed) {
                    Json e = Json::object();
                    e.set("file", str(rel)); e.set("title", str(ps(p, "title", map.data.name)));
                    Json backup=project.manifest;
                    project.manifest.member("maps");
                    if (!project.manifest["maps"].isArray()) project.manifest.set("maps", Json::array());
                    project.manifest.find("maps")->push(e);
                    if(!project.saveManifest(&err)){
                        project.manifest=std::move(backup);
                        throw std::runtime_error("Map saved, but manifest update failed: "+err);
                    }
                }
            }
            Json r = ok();
            r.set("summary", str("Сохранена карта " + relative(f)));
            return r;
        });
    add("map_info", "Size, players, object counts and extra blocks (areas, waves, triggers, victory) of the open map.", "{}", [this](const Json&) {
        const auto& d = map.data;
        Json r = Json::object();
        r.set("name", str(d.name)); r.set("file", str(map.path.empty() ? "" : relative(map.path)));
        r.set("width", Json::number(int64_t(d.w))); r.set("height", Json::number(int64_t(d.h)));
        r.set("dirty", Json::fromBool(map.dirty));
        Json players = map.toJson()["players"];
        r.set("players", players);
        r.set("entities", Json::number(int64_t(d.entities.size())));
        r.set("roads", Json::number(int64_t(d.roads.size())));
        // heightfield: corner heights present? how they are stored, and what the rules do with them
        Json hf = Json::object();
        hf.set("corners", Json::fromBool(!d.corners.empty()));
        if (!d.corners.empty()) {
            auto [mn, mx] = std::minmax_element(d.corners.begin(), d.corners.end());
            hf.set("min", Json::number(double(*mn) / 16.0, 2)); hf.set("max", Json::number(double(*mx) / 16.0, 2));
            hf.set("storage", str(d.corners.size() > kInlineCornersMax ? "file " + map.cornersFileName() : "inline"));
        }
        hf.set("model", str(project.rules.terrain.model == game::TerrainModel::Heightfield ? "heightfield"
                           : project.rules.terrain.model == game::TerrainModel::Flat ? "flat" : "levels"));
        r.set("heightfield", hf);
        Json keys = Json::array();
        for (auto& [k, v] : d.extra.members()) keys.push(str(k));
        r.set("extraBlocks", keys);
        if (d.planet()) {   // planet map (world block): bodies with their surfaces and orbits
            Json bodies = Json::array();
            for (const auto& b : d.bodies) {
                Json bj = Json::object();
                bj.set("id", str(b.id));
                for (const char* k : {"kind", "radius", "orbit", "orbitAltitude", "seaLevel", "generate"}) if (b.meta.has(k)) bj.set(k, b.meta[k]);
                bj.set("faceSize", Json::number(int64_t(b.faceSize)));
                if (b.surface()) {
                    bj.set("cells", Json::number(int64_t(6 * b.faceSize * b.faceSize)));
                    auto [mn, mx] = std::minmax_element(b.corners.begin(), b.corners.end());
                    bj.set("heightMin", Json::number(double(*mn) / 16.0, 2)); bj.set("heightMax", Json::number(double(*mx) / 16.0, 2));
                    bj.set("cornersStorage", str(b.corners.size() > kInlineCornersMax ? "file " + map.bodyCornersFileName(b) : "inline"));
                    int objs = 0;
                    for (auto& e : d.entities) if (e.at.isObject() && e.at.getStr("body") == b.id) ++objs;
                    bj.set("entities", Json::number(int64_t(objs)));
                }
                bodies.push(bj);
            }
            Json world = Json::object();
            world.set("bodies", bodies);
            for (auto& [k, v] : d.worldExtra.members()) world.set(k, v);
            r.set("world", world);
        }
        return r;
    });
    add("map_ascii", "Text picture of the open map (terrain, levels, fields, objects) — the fastest way to 'see' a map.",
        R"({"properties": {"maxWidth": {"type": "integer"}}})", [this](const Json& p) {
            Json r = Json::object();
            r.set("text", str(map.ascii(pi(p, "maxWidth", 128))));
            return r;
        });
    add("map_get", "Read the open map as JSON (or a part by path: 'players[0]', 'waves', 'triggers', 'areas', 'victory').",
        R"({"properties": {"path": {"type": "string"}, "includeTerrain": {"type": "boolean"}}})", [this](const Json& p) {
            Json j = map.toJson();
            if (Json* t = j.find("terrain")) t->erase("cornersBlob");  // binary corners of big maps: not for JSON clients
            if (!p.getBool("includeTerrain", false) && !p.has("path")) { j.erase("terrain"); j.erase("fields"); j.member("regions").erase("rows"); }
            const Json* v = p.has("path") ? jsonPath(j, ps(p, "path")) : &j;
            if (!v) throw std::runtime_error("path not found");
            Json r = Json::object();
            r.set("value", *v);
            return r;
        });
    add("map_set", "Set any value of the map JSON by path (players, waves, triggers, areas, victory, roadsOnly, name...). "
        "For terrain and objects prefer the dedicated tools.",
        R"({"properties": {"path": {"type": "string"}, "value": {}}, "required": ["path", "value"]})", [this](const Json& p) {
            Json j = map.toJson();
            *jsonPath(j, ps(p, "path"), true) = p["value"];
            MapDoc probe;
            std::string err;
            if (!probe.loadJson(j, &err)) throw std::runtime_error(err);
            std::string file = map.path;
            map.beginEdit();
            auto undoSafe = map.data; (void)undoSafe;
            map.data = probe.data;
            map.path = file;
            map.touched();
            note({Change::Map, 0, 0, -1, -1, -1, "Карта: " + ps(p, "path")});
            Json r = ok();
            r.set("summary", str("Карта: " + ps(p, "path")));
            return r;
        });
    add("map_generate", "Generate a playable map procedurally: terrain (water, blocked rock, cliff plateaus with ramps), optional resource "
        "fields, decorations/resources placed as objects, start positions for N players, symmetric for fairness. Replaces the open map "
        "(undo restores it). Then refine it with the painting tools.",
        R"JS({"properties": {"width": {"type": "integer"}, "height": {"type": "integer"}, "players": {"type": "integer"}, "seed": {"type": "integer"},
            "symmetry": {"type": "string", "enum": ["mirror", "point", "none"]}, "water": {"type": "number", "description": "0..1 amount of lakes/rivers"},
            "rock": {"type": "number", "description": "0..1 impassable rock"}, "plateaus": {"type": "integer", "description": "number of cliff plateaus (levels 1-2) with ramps"},
            "field": {"type": "string", "description": "resource id painted as fields (ore/spice)"}, "fields": {"type": "integer"},
            "decor": {"type": "string", "description": "type id scattered as forests (trees)"}, "decorDensity": {"type": "number"},
            "nodes": {"type": "string", "description": "type id of resource nodes near each start (mines)"}, "nodesPerPlayer": {"type": "integer"},
            "startObjects": {"type": "array", "items": {"type": "string"}, "description": "type ids placed at every start (e.g. town hall, workers)"},
            "name": {"type": "string"}}})JS",
        [this](const Json& p) {
            const int W = std::clamp(pi(p, "width", 64), 16, 512), H = std::clamp(pi(p, "height", 48), 16, 512);
            const int players = std::clamp(pi(p, "players", 2), 1, 8);
            uint32_t seed = uint32_t(pi(p, "seed", 1));
            std::string sym = ps(p, "symmetry", players == 2 ? "point" : "none");
            auto rnd = [&seed]() { seed = seed * 1664525u + 1013904223u; return float((seed >> 8) & 0xFFFFFF) / float(0x1000000); };
            // value noise on a coarse lattice, bilinear (editor tool: floats are fine here)
            auto makeNoise = [&](int cell) {
                int gw = W / cell + 2, gh = H / cell + 2;
                std::vector<float> g(size_t(gw * gh));
                for (auto& v : g) v = rnd();
                return [g, gw, cell](float x, float y) {
                    float fx = x / float(cell), fy = y / float(cell);
                    int ix = int(fx), iy = int(fy);
                    float tx = fx - float(ix), ty = fy - float(iy);
                    tx = tx * tx * (3 - 2 * tx); ty = ty * ty * (3 - 2 * ty);
                    auto at = [&](int a, int b) { return g[size_t(b * gw + a)]; };
                    return (at(ix, iy) * (1 - tx) + at(ix + 1, iy) * tx) * (1 - ty) + (at(ix, iy + 1) * (1 - tx) + at(ix + 1, iy + 1) * tx) * ty;
                };
            };
            auto n1 = makeNoise(std::max(6, W / 6)), n2 = makeNoise(std::max(3, W / 14));
            const float water = std::clamp(pf(p, "water", 0.12f), 0.0f, 0.6f), rockAmt = std::clamp(pf(p, "rock", 0.06f), 0.0f, 0.5f);
            map.beginEdit();
            std::string file = map.path;
            MapDoc fresh;
            fresh.reset(W, H);
            map.data = fresh.data;
            map.path = file;
            auto& d = map.data;
            d.name = ps(p, "name", "Generated");
            // start positions on a ring, mirrored/rotated by the symmetry
            std::vector<std::pair<float, float>> starts;
            for (int i = 0; i < players; ++i) {
                float a = 6.2831853f * float(i) / float(players) + (players == 2 ? 3.14159265f : 0.5f);
                starts.push_back({W * 0.5f + std::cos(a) * W * 0.36f, H * 0.5f + std::sin(a) * H * 0.34f});
            }
            auto nearStart = [&](float x, float y, float r) {
                for (auto& s : starts) if (std::hypot(s.first - x, s.second - y) < r) return true;
                return false;
            };
            // source half: left (mirror) or left half (point); copy to the other half afterwards
            const int srcW = sym == "none" ? W : (W + 1) / 2;
            for (int y = 0; y < H; ++y)
                for (int x = 0; x < srcW; ++x) {
                    float v = n1(float(x), float(y)) * 0.7f + n2(float(x), float(y)) * 0.3f;
                    char c = '.';
                    if (v < water) c = v < water * 0.82f ? '~' : '=';
                    else if (v > 1.0f - rockAmt) c = '#';
                    if (nearStart(float(x), float(y), 7)) c = '.';
                    d.cells[d.idx(x, y)] = c;
                }
            // plateaus: rounded blobs of level 1 (and a level-2 core), each with two ramps
            int plateaus = std::clamp(pi(p, "plateaus", 2), 0, 12);
            for (int k = 0; k < plateaus; ++k) {
                float cx = 4 + rnd() * float(srcW - 8), cy = 4 + rnd() * float(H - 8);
                if (nearStart(cx, cy, 9)) continue;
                float r = 3.5f + rnd() * float(std::min(W, H)) * 0.08f;
                for (int y = int(cy - r) - 1; y <= int(cy + r) + 1; ++y)
                    for (int x = int(cx - r) - 1; x <= int(cx + r) + 1; ++x) {
                        if (!d.inside(x, y) || x >= srcW) continue;
                        float dd = std::hypot(float(x) - cx, float(y) - cy) + n2(float(x) * 3, float(y) * 3) * 1.5f;
                        if (dd < r && d.cells[d.idx(x, y)] != '~') { d.levels[d.idx(x, y)] = int8_t(dd < r * 0.45f && r > 6 ? 2 : 1); if (d.cells[d.idx(x, y)] == '=') d.cells[d.idx(x, y)] = '.'; }
                    }
                // ramps on two opposite sides
                for (float a : {rnd() * 6.28f}) for (float side : {0.0f, 3.14159f}) {
                    float rx = cx + std::cos(a + side) * (r - 0.5f), ry = cy + std::sin(a + side) * (r - 0.5f);
                    for (int t = -1; t <= 1; ++t) {
                        int x = int(rx + std::sin(a + side) * float(t)), y = int(ry - std::cos(a + side) * float(t));
                        for (int q = -1; q <= 1; ++q) {
                            int xx = x + int(std::round(std::cos(a + side) * float(q))), yy = y + int(std::round(std::sin(a + side) * float(q)));
                            if (d.inside(xx, yy) && xx < srcW && d.cells[d.idx(xx, yy)] != '~') d.cells[d.idx(xx, yy)] = '/';
                        }
                    }
                }
            }
            if (sym != "none")
                for (int y = 0; y < H; ++y)
                    for (int x = srcW; x < W; ++x) {
                        int sx = W - 1 - x, sy = sym == "point" ? H - 1 - y : y;
                        d.cells[d.idx(x, y)] = d.cells[d.idx(sx, sy)];
                        d.levels[d.idx(x, y)] = d.levels[d.idx(sx, sy)];
                    }
            // players and their start objects
            d.players.clear();
            static const char* names[] = {"Blue", "Red", "Green", "Yellow", "Purple", "Teal", "Orange", "Pink"};
            const auto& R = project.rules;
            for (int i = 0; i < players; ++i) {
                DocPlayer pl(names[i], i + 1);
                pl.hasStart = true;
                pl.startX = std::round(starts[size_t(i)].first * 2) / 2;
                pl.startZ = std::round(starts[size_t(i)].second * 2) / 2;
                d.players.push_back(pl);
                float ox = 0;
                for (auto& t : p["startObjects"].items()) {
                    int ti = R.findType(t.str());
                    if (ti < 0) throw std::runtime_error("unknown start type '" + t.str() + "'");
                    const auto& ty = R.types[size_t(ti)];
                    DocEntity e;
                    e.type = t.str(); e.owner = i + 1;
                    e.x = pl.startX + ox; e.z = pl.startZ;
                    if (ty.structure) { e.x = (ty.footprintW % 2) ? std::floor(e.x) + 0.5f : std::round(e.x); e.z = (ty.footprintH % 2) ? std::floor(e.z) + 0.5f : std::round(e.z); ox += float(ty.footprintW) * 0.5f + 1.5f; }
                    else { e.z += 2.5f; ox += 0.8f; }
                    d.entities.push_back(e);
                }
                // resource nodes near the start
                std::string node = ps(p, "nodes");
                if (!node.empty()) {
                    if (R.findType(node) < 0) throw std::runtime_error("unknown node type '" + node + "'");
                    int n = std::clamp(pi(p, "nodesPerPlayer", 1), 0, 8);
                    for (int k = 0; k < n; ++k) {
                        float a = 6.2831853f * float(k) / float(std::max(1, n)) + rnd();
                        DocEntity e;
                        e.type = node; e.owner = 0;
                        e.x = std::round(pl.startX + std::cos(a) * 7.5f); e.z = std::round(pl.startZ + std::sin(a) * 7.5f);
                        d.entities.push_back(e);
                    }
                }
            }
            // fields: patches between bases and near each start
            std::string field = ps(p, "field");
            if (!field.empty()) {
                if (R.findResource(field) < 0) throw std::runtime_error("unknown resource '" + field + "'");
                int nf = std::clamp(pi(p, "fields", players + 2), 0, 32);
                for (int k = 0; k < nf; ++k) {
                    float fx, fy;
                    if (k < players) { float a = rnd() * 6.28f; fx = starts[size_t(k)].first + std::cos(a) * 9; fy = starts[size_t(k)].second + std::sin(a) * 9; }
                    else { fx = 4 + rnd() * float(W - 8); fy = 4 + rnd() * float(H - 8); }
                    map.paintField(int(fx), int(fy), 2 + int(rnd() * 3), field, 7 + int(rnd() * 3));
                }
            }
            // forests of decor objects on free ground
            std::string decor = ps(p, "decor");
            if (!decor.empty()) {
                if (R.findType(decor) < 0) throw std::runtime_error("unknown decor type '" + decor + "'");
                float dens = std::clamp(pf(p, "decorDensity", 0.08f), 0.0f, 0.5f);
                auto forest = makeNoise(std::max(4, W / 10));
                for (int y = 1; y < H - 1; ++y)
                    for (int x = 1; x < W - 1; ++x) {
                        size_t i = d.idx(x, y);
                        if (d.cells[i] != '.' || nearStart(float(x), float(y), 8) || d.fieldAmt[i] > 0) continue;
                        if (forest(float(x), float(y)) > 1.0f - dens * 2.2f && rnd() < 0.55f) { DocEntity e; e.type = decor; e.owner = 0; e.x = x + 0.5f; e.z = y + 0.5f; d.entities.push_back(e); }
                    }
            }
            map.autoRamps();
            map.touched();
            note({Change::Map, 0, 0, W - 1, H - 1, -1, "Сгенерирована карта"});
            Json r = ok();
            r.set("summary", str("Сгенерирована карта " + std::to_string(W) + "x" + std::to_string(H) + " на " + std::to_string(players) + " игроков"));
            r.set("entities", Json::number(int64_t(d.entities.size())));
            return r;
        });
    add("map_resize", "Resize the map (keeps the top-left part).",
        R"({"properties": {"width": {"type": "integer"}, "height": {"type": "integer"}}, "required": ["width", "height"]})", [this](const Json& p) {
            map.resize(pi(p, "width"), pi(p, "height"));
            note({Change::Map, 0, 0, map.data.w - 1, map.data.h - 1, -1, "Размер карты"});
            Json r = ok();
            r.set("summary", str("Размер карты " + std::to_string(map.data.w) + "x" + std::to_string(map.data.h)));
            return r;
        });
    add("map_heightfield", "Add a flat heightfield (corner heights, all 0) to the open map, or remove it ('enabled': false). "
        "Sculpting is done with the terrain tools; the simulation uses the heights when rules terrain.model is 'heightfield'.",
        R"({"properties": {"enabled": {"type": "boolean"}}, "required": ["enabled"]})", [this](const Json& p) {
            map.setCorners(p.getBool("enabled", true));
            note({Change::Map, 0, 0, map.data.w - 1, map.data.h - 1, -1, "Рельеф"});
            Json r = ok();
            r.set("summary", str(map.data.corners.empty() ? "Рельеф удалён" : "Рельеф (высоты углов) включён"));
            return r;
        });
    add("map_mirror", "Make the map symmetric: copy the left half to the right ('horizontal') or rotate it 180° ('point'); owners 1 and 2 swap.",
        R"({"properties": {"mode": {"type": "string", "enum": ["horizontal", "point"]}}, "required": ["mode"]})", [this](const Json& p) {
            if (ps(p, "mode") == "point") map.mirrorPoint(); else map.mirrorHorizontal();
            note({Change::Map, 0, 0, map.data.w - 1, map.data.h - 1, -1, "Симметрия"});
            Json r = ok();
            r.set("summary", str("Карта отражена (" + ps(p, "mode") + ")"));
            return r;
        });
    add("terrain_paint", "Paint terrain kind on a rect or circle: ground, water, blocked, nobuild, shallow, ramp, rock.",
        (std::string(R"({"properties": {"kind": {"type": "string"}, )") + kShapeSchema + R"(}, "required": ["kind"]})").c_str(), [this](const Json& p) {
            char c = cellChar(ps(p, "kind"));
            Shape s = readShape(p);
            map.beginEdit();
            if (s.rect) map.paintRect(s.x0, s.y0, s.x1, s.y1, c); else map.paint(s.cx, s.cy, s.r, c);
            note({Change::Cells, s.x0, s.y0, s.x1, s.y1, -1, "Рельеф: " + ps(p, "kind")});
            Json r = ok();
            r.set("summary", str("Рельеф «" + ps(p, "kind") + "» в (" + std::to_string(s.x0) + "," + std::to_string(s.y0) + ")–(" + std::to_string(s.x1) + "," + std::to_string(s.y1) + ")"));
            return r;
        });
    add("terrain_level", "Set cliff level (0..9) on a rect or circle. Units change level only over 'ramp' cells; higher ground gives the bonuses defined in rules.heights.",
        (std::string(R"({"properties": {"level": {"type": "integer"}, )") + kShapeSchema + R"(}, "required": ["level"]})").c_str(), [this](const Json& p) {
            Shape s = readShape(p);
            int lv = pi(p, "level");
            map.beginEdit();
            if (s.rect) map.setLevelRect(s.x0, s.y0, s.x1, s.y1, lv); else map.setLevel(s.cx, s.cy, s.r, lv);
            note({Change::Cells, s.x0, s.y0, s.x1, s.y1, -1, "Уровень " + std::to_string(lv)});
            Json r = ok();
            r.set("summary", str("Плато уровня " + std::to_string(lv) + " в (" + std::to_string(s.x0) + "," + std::to_string(s.y0) + ")–(" + std::to_string(s.x1) + "," + std::to_string(s.y1) + ")"));
            return r;
        });
    add("terrain_height", "Raise (delta > 0) or lower the visual height smoothly in a circle (cosmetic; gameplay uses levels).",
        R"({"properties": {"circle": {"type": "array", "items": {"type": "number"}}, "delta": {"type": "integer"}}, "required": ["circle", "delta"]})", [this](const Json& p) {
            Shape s = readShape(p);
            map.beginEdit();
            map.raise(s.cx, s.cy, s.r, pi(p, "delta", 4));
            note({Change::Cells, s.x0, s.y0, s.x1, s.y1, -1, "Высота"});
            Json r = ok();
            r.set("summary", str("Высота изменена"));
            return r;
        });
    add("field_paint", "Paint a resource field (Red Alert ore, Dune spice) of 'resource' with density 1..9 (0 erases) on a rect or circle.",
        (std::string(R"({"properties": {"resource": {"type": "string"}, "amount": {"type": "integer"}, )") + kShapeSchema + R"(}, "required": ["resource"]})").c_str(),
        [this](const Json& p) {
            Shape s = readShape(p);
            std::string res = ps(p, "resource");
            if (project.rules.findResource(res) < 0) throw std::runtime_error("unknown resource '" + res + "'");
            int amt = pi(p, "amount", 9);
            map.beginEdit();
            if (s.rect) { for (int y = s.y0; y <= s.y1; ++y) for (int x = s.x0; x <= s.x1; ++x) map.paintField(x, y, 0, res, amt); }
            else map.paintField(s.cx, s.cy, s.r, res, amt);
            note({Change::Cells, s.x0, s.y0, s.x1, s.y1, -1, "Поле " + res});
            Json r = ok();
            r.set("summary", str("Поле ресурса " + res));
            return r;
        });
    add("map_area","Create, edit or remove a named map rectangle [x,z,width,height]. Renaming updates map triggers and wave routes.",
        R"({"properties":{"action":{"enum":["create","edit","remove"]},"name":{"type":"string"},"newName":{"type":"string"},"rect":{"type":"array","items":{"type":"number"},"minItems":4,"maxItems":4}},"required":["action","name"]})",
        [this](const Json& p){
            const auto action=p.getStr("action"),name=p.getStr("name"),next=p.getStr("newName",name);
            if(action!="create" && action!="edit" && action!="remove")throw std::runtime_error("Unknown area action");
            if(map.data.worldSpace || name.empty() || next.empty())throw std::runtime_error("Expected a named map area");
            auto& extra=map.data.extra;
            Json areas=extra["areas"];
            if(areas.isNull())areas=Json::object();
            if(!areas.isObject())throw std::runtime_error("The map areas block must be an object");
            if(action=="create" ? areas.has(name) : !areas.has(name))throw std::runtime_error(action=="create"?"Area already exists":"Unknown area");
            if(name!=next && areas.has(next))throw std::runtime_error("Area name already exists");
            const auto& rect=p["rect"];
            if(action!="remove" && (!rect.isArray() || rect.size()!=4 ||
               !std::all_of(rect.items().begin(),rect.items().end(),[](const Json& n){return n.isNumber() && std::isfinite(n.toDouble());}) ||
               rect[2].toDouble()<=0 || rect[3].toDouble()<=0))
                throw std::runtime_error("Use four coordinates and a positive width and height");
            if(action=="edit" && next==name && areas[name]==rect)return ok();
            Json triggers,waves;
            bool changedTriggers=false,changedWaves=false;
            if(action!="create" && (action=="remove" || name!=next)){
                const auto referenced=[&](const Json& row){return row.getStr("area")==name;};
                bool ruleReference=false;
                for(const auto& trigger:project.rulesJson["triggers"].items()){
                    ruleReference|=referenced(trigger["event"]);
                    for(const char* key:{"conditions","actions"})for(const auto& row:trigger[key].items())ruleReference|=referenced(row);
                }
                for(const auto& hazard:project.rulesJson["hazards"].items())ruleReference|=referenced(hazard);
                if(ruleReference)throw std::runtime_error("Project rules reference this area. Update the rules first.");
                auto updateRef=[&](Json* ref,bool& changed){
                    if(!ref || !ref->isString() || ref->str()!=name)return;
                    if(action=="remove")throw std::runtime_error("Remove this area's trigger or wave references first");
                    *ref=Json::string(next);changed=true;
                };
                triggers=extra["triggers"];
                for(auto& trigger:triggers.itemsMut()){
                    if(auto* event=trigger.find("event"))updateRef(event->find("area"),changedTriggers);
                    for(const char* key:{"conditions","actions"})if(auto* rows=trigger.find(key))
                        for(auto& row:rows->itemsMut())updateRef(row.find("area"),changedTriggers);
                }
                waves=extra["waves"];
                for(auto& wave:waves.itemsMut())if(auto* route=wave.find("route"))
                    for(auto& point:route->itemsMut())updateRef(&point,changedWaves);
            }
            if(action=="remove" || name!=next)areas.erase(name);
            if(action!="remove")areas.set(next,rect);
            map.beginEdit();
            extra.set("areas",std::move(areas));
            if(changedTriggers)extra.set("triggers",std::move(triggers));
            if(changedWaves)extra.set("waves",std::move(waves));
            note({Change::Map,0,0,-1,-1,-1,"Map area: "+name});
            return ok();
        });
    const auto regionLetter = [this](const Json& params) {
        if (map.data.worldSpace || map.data.planet()) throw std::runtime_error("Regions require a flat map");
        const auto letter = params.getStr("letter");
        if (letter.size() != 1 || letter.front() < 'A' || letter.front() > 'Z')
            throw std::runtime_error("Choose a region letter from A to Z");
        return letter.front();
    };
    add("region_list", "List region names and exact cell counts, with a bounded coverage map for the selected letter.",
        R"({"properties":{"letter":{"type":"string"}},"required":["letter"]})",
        [this, regionLetter](const Json& params) {
            const char selected = regionLetter(params);
            const auto& d = map.data;
            if (d.w <= 0 || d.h <= 0 || d.regions.size() != size_t(d.w) * d.h)
                throw std::runtime_error("Region grid is unavailable");
            const int stride = std::max(1, (std::max(d.w, d.h) + 95) / 96);
            std::vector<std::string> coverage((d.h + stride - 1) / stride, std::string((d.w + stride - 1) / stride, '.'));
            int counts[26]{};
            for (int y = 0; y < d.h; ++y) {
                for (int x = 0; x < d.w; ++x) {
                    const char c = d.regions[d.idx(x, y)];
                    if (c >= 'A' && c <= 'Z') ++counts[c - 'A'];
                    if (c == selected) coverage[y / stride][x / stride] = '#';
                }
            }
            Json entries = Json::array(), rows = Json::array();
            for (char c = 'A'; c <= 'Z'; ++c) {
                Json entry = Json::object();
                entry.set("letter", str(std::string(1, c)));
                const auto name = d.regionNames.find(c);
                entry.set("name", str(name == d.regionNames.end() ? "" : name->second));
                entry.set("cells", num(counts[c - 'A']));
                entries.push(std::move(entry));
            }
            for (const auto& row : coverage) rows.push(str(row));
            Json result = ok();
            result.set("regions", entries); result.set("coverage", rows);
            result.set("stride", num(stride)); result.set("width", num(d.w)); result.set("height", num(d.h));
            return result;
        });
    add("region_name", "Set the display name for a region. An empty name clears the label and keeps painted cells.",
        R"({"properties":{"letter":{"type":"string"},"name":{"type":"string"}},"required":["letter","name"]})",
        [this, regionLetter](const Json& params) {
            const char c = regionLetter(params);
            if (!params["name"].isString()) throw std::runtime_error("Expected a region display name");
            const auto name = params.getStr("name");
            if (name.size() > 256) throw std::runtime_error("Region name exceeds 256 bytes");
            auto& names = map.data.regionNames;
            auto previous = names.find(c);
            if (previous == names.end() ? name.empty() : previous->second == name) return ok();
            map.beginEdit();
            if (name.empty()) names.erase(c);
            else names[c] = name;
            note({Change::Map,0,0,-1,-1,-1,std::string("Region name: ") + c});
            return ok();
        });
    add("region_paint", "Paint a region (Northgard-style territory) with a letter (A-Z, '.' erases); optional display name.",
        (std::string(R"({"properties": {"letter": {"type": "string"}, "name": {"type": "string"}, )") + kShapeSchema + R"(}, "required": ["letter"]})").c_str(),
        [this](const Json& p) {
            Shape s = readShape(p);
            std::string l = ps(p, "letter", ".");
            char c = l.empty() ? '.' : l[0];
            map.beginEdit();
            if (s.rect) map.paintRegionRect(s.x0, s.y0, s.x1, s.y1, c); else map.paintRegion(s.cx, s.cy, s.r, c);
            if (p.has("name") && c != '.') map.data.regionNames[c] = ps(p, "name");
            note({Change::Cells, s.x0, s.y0, s.x1, s.y1, -1, std::string("Регион ") + c});
            Json r = ok();
            r.set("summary", str(std::string("Регион ") + c + (p.has("name") ? " «" + ps(p, "name") + "»" : "")));
            return r;
        });
    add("entity_place", "Place objects of a type on the map. owner: 0 neutral, 1..N player, -1 hostile creeps. "
        "count > 1 places a cluster around x,z ('spread' radius).",
        R"({"properties": {"type": {"type": "string"}, "owner": {"type": "integer"}, "x": {"type": "number"}, "z": {"type": "number"},
            "id": {"type": "string"}, "garrison": {"type": "integer"}, "amount": {"type": "number"}, "count": {"type": "integer"}, "spread": {"type": "number"}},
            "required": ["type", "x", "z"]})",
        [this, entityJson](const Json& p) {
            std::string type = ps(p, "type");
            int ti = project.rules.findType(type);
            if (ti < 0) throw std::runtime_error("unknown type '" + type + "' (see rules_list)");
            const auto& t = project.rules.types[size_t(ti)];
            int count = std::clamp(pi(p, "count", 1), 1, 200);
            float spread = pf(p, "spread", 1.2f);
            map.beginEdit();
            Json placed = Json::array();
            for (int k = 0; k < count; ++k) {
                DocEntity e;
                e.type = type;
                e.owner = pi(p, "owner", 0);
                float a = k * 2.39996f, rr = count > 1 ? spread * std::sqrt(float(k) / float(count)) * 1.6f : 0.0f;
                e.x = pf(p, "x") + rr * std::cos(a);
                e.z = pf(p, "z") + rr * std::sin(a);
                if (t.structure) { // snap to the footprint grid like the game does
                    e.x = (t.footprintW % 2) ? std::floor(e.x) + 0.5f : std::round(e.x);
                    e.z = (t.footprintH % 2) ? std::floor(e.z) + 0.5f : std::round(e.z);
                }
                if (p.has("id") && count == 1) e.id = ps(p, "id");
                if (p.has("garrison")) e.garrison = pi(p, "garrison");
                if (p.has("amount")) e.amount = pf(p, "amount");
                map.data.entities.push_back(e);
                placed.push(entityJson(int(map.data.entities.size() - 1)));
                note({Change::Entity, int(e.x), int(e.z), int(e.x), int(e.z), int(map.data.entities.size() - 1), "Объект " + t.name});
            }
            map.touched();
            Json r = ok();
            r.set("placed", placed);
            r.set("summary", str("Поставлен" + std::string(count > 1 ? "о " + std::to_string(count) + " ×" : "") + " " + t.name + " в (" +
                                 std::to_string(int(pf(p, "x"))) + ", " + std::to_string(int(pf(p, "z"))) + ")"));
            return r;
        });
    add("entity_list", "List objects on the open map (optionally filtered by type / owner / rect).",
        R"({"properties": {"type": {"type": "string"}, "owner": {"type": "integer"}, "rect": {"type": "array", "items": {"type": "number"}}}})",
        [this, entityJson](const Json& p) {
            Json arr = Json::array();
            for (size_t i = 0; i < map.data.entities.size(); ++i) {
                const auto& e = map.data.entities[i];
                if (p.has("type") && e.type != ps(p, "type")) continue;
                if (p.has("owner") && e.owner != pi(p, "owner")) continue;
                if (p.has("rect")) {
                    Shape s = readShape(p);
                    if (e.x < s.x0 || e.x > s.x1 + 1 || e.z < s.y0 || e.z > s.y1 + 1) continue;
                }
                arr.push(entityJson(int(i)));
            }
            Json r = Json::object();
            r.set("entities", arr);
            return r;
        });
    add("entity_update", "Change an object (by id or index): type, owner, x, z, id, garrison, amount; any other key is stored on the object (e.g. inventory {\"wood\": 20}, null removes).",
        R"({"properties": {"id": {"type": "string"}, "index": {"type": "integer"}, "set": {"type": "object"}}, "required": ["set"]})",
        [this, entityRef, entityJson](const Json& p) {
            int i = entityRef(p);
            map.beginEdit();
            auto& e = map.data.entities[size_t(i)];
            const Json& s = p["set"];
            if (s.has("type")) { if (project.rules.findType(s.getStr("type")) < 0) throw std::runtime_error("unknown type"); e.type = s.getStr("type"); }
            if (s.has("owner")) e.owner = pi(s, "owner");
            if (s.has("x")) e.x = pf(s, "x");
            if (s.has("z")) e.z = pf(s, "z");
            if (s.has("id")) e.id = s.getStr("id");
            if (s.has("garrison")) e.garrison = pi(s, "garrison");
            if (s.has("amount")) e.amount = pf(s, "amount");
            // anything else is an extra block of the map object (inventory, level, ...); null removes it
            for (auto& [k, v] : s.members()) {
                if (k == "type" || k == "owner" || k == "x" || k == "z" || k == "id" || k == "garrison" || k == "amount") continue;
                if (v.isNull()) e.extra.erase(k); else e.extra.set(k, v);
            }
            map.touched();
            note({Change::Entity, int(e.x), int(e.z), int(e.x), int(e.z), i, "Изменён " + e.type});
            Json r = ok();
            r.set("entity", entityJson(i));
            r.set("summary", str("Изменён объект " + e.type));
            return r;
        });
    add("entity_delete", "Delete an object by id/index, or all objects matching type/owner/rect when 'all' is true.",
        R"({"properties": {"id": {"type": "string"}, "index": {"type": "integer"}, "all": {"type": "boolean"}, "type": {"type": "string"}, "owner": {"type": "integer"},
            "rect": {"type": "array", "items": {"type": "number"}}}})",
        [this, entityRef](const Json& p) {
            int removed = 0;
            if (p.getBool("all", false)) {
                map.beginEdit();
                for (int i = int(map.data.entities.size()) - 1; i >= 0; --i) {
                    const auto& e = map.data.entities[size_t(i)];
                    if (p.has("type") && e.type != ps(p, "type")) continue;
                    if (p.has("owner") && e.owner != pi(p, "owner")) continue;
                    if (p.has("rect")) { Shape s = readShape(p); if (e.x < s.x0 || e.x > s.x1 + 1 || e.z < s.y0 || e.z > s.y1 + 1) continue; }
                    map.data.removeRoadEndpoint(i);
                    map.data.entities.erase(map.data.entities.begin() + i);
                    ++removed;
                }
                map.touched();
            } else { map.removeEntity(entityRef(p)); removed = 1; }
            note({Change::Map, 0, 0, -1, -1, -1, "Удалено объектов: " + std::to_string(removed)});
            Json r = ok();
            r.set("removed", Json::number(int64_t(removed)));
            r.set("summary", str("Удалено объектов: " + std::to_string(removed)));
            return r;
        });
    add("road_toggle", "Add or remove a road between two objects (ids or indices) — Mushroom Wars style movement graph.",
        R"({"properties": {"a": {}, "b": {}}, "required": ["a", "b"]})", [this](const Json& p) {
            auto ref = [&](const Json& v) { return v.isString() ? map.findEntity(v.str()) : int(v.toDouble(-1)); };
            int a = ref(p["a"]), b = ref(p["b"]);
            bool added = map.toggleRoad(a, b);
            note({Change::Map, 0, 0, -1, -1, a, added ? "Дорога добавлена" : "Дорога удалена"});
            Json r = ok();
            r.set("added", Json::fromBool(added));
            r.set("summary", str(added ? "Дорога добавлена" : "Дорога удалена"));
            return r;
        });
    add("player_set", "Change player N (1-based): name, team, faction, start [x,z] (faction start units spawn there) (on a planet: {body,face,x,y}) or null to clear it, waves (scripted side), resources {id: amount}, "
        "ai {preset: easy|normal|hard|rush|defender|economist, thinkTicks, aggression, any rules ai knob} for this slot's computer player ({} clears it).",
        R"({"properties": {"player": {"type": "integer"}, "name": {"type": "string"}, "team": {"type": "integer"}, "faction": {"type": "string"},
            "start": {"type": ["array","object","null"], "items": {"type": "number"}}, "waves": {"type": "boolean"}, "resources": {"type": "object"},
            "ai": {"type": "object"}}, "required": ["player"]})",
        [this](const Json& p) {
            int n = pi(p, "player");
            if(n<1 || (n>int(map.data.players.size()) && n>16)) throw std::runtime_error("player out of range");
            const auto& start=p["start"];
            if(start.isObject()){
                const int index=map.data.findBody(start.getStr("body"));
                if(index<0 || !map.data.bodies[size_t(index)].surface()) throw std::runtime_error("Unknown starting surface");
                const auto within=[](const Json& v,int limit){
                    return v.isNumber() && v.toDouble()>=0 && v.toDouble()<=limit;
                };
                const int size=map.data.bodies[size_t(index)].faceSize;
                if(!within(start["face"],5) || start["face"].toDouble()!=start["face"].integer() ||
                   !within(start["x"],size) || !within(start["y"],size)) throw std::runtime_error("Invalid start on planet face");
            }
            map.beginEdit();
            while (int(map.data.players.size()) < n && map.data.players.size() < 16)
                map.data.players.push_back({"Player " + std::to_string(map.data.players.size() + 1), int(map.data.players.size() + 1)});
            auto& pl = map.data.players[size_t(n - 1)];
            if (p.has("name")) pl.name = ps(p, "name");
            if (p.has("team")) pl.team = pi(p, "team");
            if (p.has("faction")) pl.faction = ps(p, "faction");
            if (p.has("start")) {
                pl.hasStart=!start.isNull();
                pl.startAt=start.isObject()?start:Json{};
                if(pl.hasStart){
                    pl.startX=float((start.isObject()?start["x"]:start[0]).toDouble());
                    pl.startZ=float((start.isObject()?start["y"]:start[1]).toDouble());
                }
            }
            if (p.has("waves")) pl.waves = p.getBool("waves");
            if (p.has("ai")) {   // validated like the loader does (map players[i].ai)
                game::parseAIPlayerRules(p["ai"], "players[" + std::to_string(n - 1) + "].ai");
                if (p["ai"].isObject() && p["ai"].members().empty()) pl.extra.erase("ai"); else pl.extra.set("ai", p["ai"]);
            }
            for (auto& [k, v] : p["resources"].members()) {
                bool found = false;
                for (auto& [rid, val] : pl.resources) if (rid == k) { val = float(v.toDouble()); found = true; }
                if (!found) pl.resources.push_back({k, float(v.toDouble())});
            }
            map.touched();
            note({Change::Players, int(pl.startX), int(pl.startZ), int(pl.startX), int(pl.startZ), -1, "Игрок " + pl.name});
            Json r = ok();
            r.set("summary", str("Игрок " + std::to_string(n) + ": " + pl.name));
            return r;
        });
    add("player_remove", "Remove player N (their objects become neutral).", R"({"properties": {"player": {"type": "integer"}}, "required": ["player"]})",
        [this](const Json& p) {
            int n = pi(p, "player");
            if (n < 1 || n > int(map.data.players.size())) throw std::runtime_error("player out of range");
            map.beginEdit();
            for (auto& e : map.data.entities) { if (e.owner == n) e.owner = 0; else if (e.owner > n) --e.owner; }
            map.data.players.erase(map.data.players.begin() + (n - 1));
            map.touched();
            note({Change::Players, 0, 0, -1, -1, -1, "Игрок удалён"});
            Json r = ok();
            r.set("summary", str("Игрок " + std::to_string(n) + " удалён"));
            return r;
        });
    add("map_validate", "Check the open map against the rules and the real game loader. Returns errors and warnings.", "{}", [this](const Json&) {
        auto issues = map.validate(project.rules, project.rulesJson);
        Json arr = Json::array();
        for (auto& i : issues) {
            Json j = Json::object();
            j.set("error", Json::fromBool(i.error)); j.set("text", str(i.text));
            if (!i.key.empty()) j.set("key", str(i.key));
            if (i.entity >= 0) j.set("entity", Json::number(int64_t(i.entity)));
            arr.push(j);
        }
        Json r = Json::object();
        r.set("issues", arr);
        r.set("ok", Json::fromBool(std::none_of(issues.begin(), issues.end(), [](const Issue& i) { return i.error; })));
        return r;
    });
    add("undo", "Undo the last map edit.", "{}", [this](const Json&) {
        map.undo();
        note({Change::Map, 0, 0, -1, -1, -1, "Отмена"});
        Json r = ok(); r.set("summary", str("Отменено")); return r;
    });
    add("redo", "Redo the last undone map edit.", "{}", [this](const Json&) {
        map.redo();
        note({Change::Map, 0, 0, -1, -1, -1, "Повтор"});
        Json r = ok(); r.set("summary", str("Повторено")); return r;
    });

    // ---------------------------------------------------------------- testing
    registerNativeSimulationCheck(*this, {"match_run", "Run a fast bot-vs-bot match on the open map (headless, deterministic) and report the outcome: winner, duration, "
        "per-player economy/army timeline, event counts and fired triggers; optional event log. Use it to balance and to verify a map is playable.",
        schema(R"({"properties": {"seconds": {"type": "number", "description": "time limit, default 900"}, "seed": {"type": "integer"},
            "difficulty": {"type": "integer", "description": "0 easy, 1 normal, 2 hard"},
            "events": {"description": "true = log every event (with time, players, objects), or a list of event names"},
            "maxEvents": {"type": "integer"},
            "saveCheck": {"type": "number", "description": "at this second: save, load into a fresh simulation and run both 10 s without bots; reports whether they stay identical"}}})"),
        [this, needProject](const Json& p) {
            needProject();
            SimConfig cfg;
            cfg.seed = uint64_t(std::max(0, pi(p, "seed", 1)));
            Simulation sim(cfg, std::make_unique<game::GameCore>());
            const Json simMap = mapForSim(map.toJson(), project.dir);
            sim.setup(project.simRules(simMap), simMap);
            auto& mod = sim.module().as<game::GameCore>();
            game::AIConfig ai;
            int diff = pi(p, "difficulty", 1);
            ai.thinkTicks = diff == 0 ? 20 : diff == 2 ? 6 : 10;
            std::vector<game::ComputerPlayer> bots;
            for (auto& pl : sim.players()) bots.emplace_back(pl.slot, cfg.seed, ai);
            const uint32_t limit = uint32_t(pf(p, "seconds", 900) * float(sim.tickRate()));
            Json timeline = Json::array();
            std::map<std::string, int64_t> events;
            SimRefs refs{sim, mod, mapEntityIds(sim, mod, simMap)};
            std::vector<int> logTypes;
            const bool logAll = (p["events"].type() == Json::Type::Bool) && p["events"].boolean();
            for (auto& e : p["events"].items()) {
                int t = simEventByName(e.str());
                if (t < 0) throw std::runtime_error("events: unknown event '" + e.str() + "' (" + simEventNames() + ")");
                logTypes.push_back(t);
            }
            const size_t maxLog = size_t(std::clamp<int64_t>(p["maxEvents"].integer(300), 1, 5000));
            Json eventLog = Json::array(), triggerLog = Json::array();
            Json saveCheck;
            const uint32_t saveTick = p.has("saveCheck") ? uint32_t(pf(p, "saveCheck", 0) * float(sim.tickRate())) : 0;
            while (sim.tick() < limit && sim.result() == 0) {
                if (saveTick && sim.tick() == saveTick) {   // save state check (agent-mech): load into a twin and compare
                    saveCheck = Json::object();
                    const std::string bytes = sim.serialize();
                    saveCheck.set("bytes", Json::number(int64_t(bytes.size())));
                    Simulation twin(cfg, std::make_unique<game::GameCore>()), copy(cfg, std::make_unique<game::GameCore>());
                    twin.setup(project.rulesJson, simMap);
                    copy.setup(project.rulesJson, simMap);
                    std::string err;
                    bool ok = !bytes.empty() && twin.deserialize(bytes, &err) && copy.deserialize(bytes, &err);
                    int diverged = -1;
                    for (int i = 0; ok && i < int(sim.tickRate()) * 10; ++i) { twin.step(); copy.step(); if (twin.checksum() != copy.checksum()) { diverged = i; break; } }
                    saveCheck.set("ok", Json::fromBool(ok && diverged < 0));
                    if (!err.empty()) saveCheck.set("error", str(err));
                    if (diverged >= 0) saveCheck.set("divergedAfterTicks", Json::number(int64_t(diverged)));
                }
                for (auto& b : bots) b.update(sim);
                sim.step();
                for (auto& ev : sim.events()) {
                    events[simEventName(ev.type)]++;
                    const double t = double(sim.tick()) / sim.tickRate();
                    if (ev.type == game::kEvTriggerFired && triggerLog.size() < 300) {
                        const auto& defs = mod.triggers().defs;
                        Json tj = Json::object();
                        tj.set("t", Json::number(t, 2));
                        tj.set("trigger", str(ev.value >= 0 && size_t(ev.value) < defs.size() && !defs[size_t(ev.value)].id.empty() ? defs[size_t(ev.value)].id : "#" + std::to_string(ev.value)));
                        tj.set("player", Json::number(int64_t(ev.player)));
                        triggerLog.push(tj);
                    }
                    if ((logAll || std::find(logTypes.begin(), logTypes.end(), int(ev.type)) != logTypes.end()) && eventLog.size() < maxLog) {
                        Json ej = eventJson(refs, ev);
                        ej.set("t", Json::number(t, 2));
                        eventLog.push(ej);
                    }
                }
                if (sim.tick() % (sim.tickRate() * 60) == 0) {
                    Json snap = Json::object();
                    snap.set("t", Json::number(int64_t(sim.tick() / sim.tickRate())));
                    Json ps_ = Json::array();
                    for (auto& pl : sim.players()) {
                        Json pj = Json::object();
                        int units = 0, structs = 0;
                        sim.world().each<game::Unit, Owner>([&](Entity, game::Unit& u, Owner& o) { if (o.player == pl.slot) (mod.rules().types[u.type].structure ? structs : units)++; });
                        pj.set("player", Json::number(int64_t(pl.slot)));
                        pj.set("units", Json::number(int64_t(units))); pj.set("structures", Json::number(int64_t(structs)));
                        Json res = Json::object();
                        for (size_t r = 0; r < mod.rules().resources.size(); ++r) res.set(mod.rules().resources[r].id, Json::number(game::sideEconomy(sim.world(), pl.slot).stock[r].toInt()));
                        pj.set("resources", res);
                        pj.set("alive", Json::fromBool(pl.alive));
                        ps_.push(pj);
                    }
                    snap.set("players", ps_);
                    timeline.push(snap);
                }
            }
            Json r = Json::object();
            int res = sim.result();
            std::string winner = res == 0 ? "none (time limit)" : res < 0 ? "draw" : "team " + std::to_string(res);
            for (auto& pl : sim.players()) if (res > 0 && pl.team == res) { winner += " (" + pl.name + ")"; break; }
            r.set("winner", str(winner));
            r.set("seconds", Json::number(int64_t(sim.tick() / sim.tickRate())));
            r.set("timeline", timeline);
            Json ev = Json::object();
            for (auto& [k, v] : events) if (!k.empty()) ev.set(k, Json::number(v));
            r.set("events", ev);
            if (eventLog.size()) r.set("eventLog", eventLog);
            if (triggerLog.size()) r.set("triggers", triggerLog);
            if (saveCheck.isObject()) r.set("saveCheck", saveCheck);
            char cs[32]; std::snprintf(cs, sizeof cs, "%016llx", (unsigned long long)sim.checksum());
            r.set("checksum", str(cs));
            r.set("summary", str("Тестовый матч: победа " + winner + " за " + std::to_string(sim.tick() / sim.tickRate()) + " с"));
            return r;
        }});

    // ---------------------------------------------------------------- assets
    add("asset_import", "Copy a file (model .glb/.gltf, texture .png/.jpg, sound .wav/.ogg, font, UI .rml/.rcss) into the game folder.",
        R"({"properties": {"source": {"type": "string", "description": "absolute path of the file to import"}, "dest": {"type": "string", "description": "path inside the game folder, e.g. models/tank.glb"}}, "required": ["source", "dest"]})",
        [this, needProject](const Json& p) {
            needProject();
            fs::path dst = fs::path(project.dir) / ps(p, "dest");
            fs::path canon = fs::weakly_canonical(dst);
            if (canon.string().rfind(fs::weakly_canonical(project.dir).string(), 0) != 0) throw std::runtime_error("dest must stay inside the game folder");
            fs::create_directories(dst.parent_path());
            std::error_code ec;   // re-import over an existing file: MinGW-safe copy (FileCopy.h)
            if (!aiverse::pack::copyFileReplace(ps(p, "source"), dst, ec)) throw std::runtime_error("copy " + ps(p, "source") + ": " + ec.message());
            Json r = ok();
            r.set("summary", str("Импортирован " + ps(p, "dest")));
            return r;
        });
    add("asset_list", "List files of the game folder (optionally a subfolder), with sizes.",
        R"({"properties": {"dir": {"type": "string"}}})", [this, needProject](const Json& p) {
            needProject();
            Json arr = Json::array();
            std::error_code ec;
            fs::path root = fs::path(project.dir) / ps(p, "dir", "");
            for (auto it = fs::recursive_directory_iterator(root, ec); it != fs::recursive_directory_iterator(); it.increment(ec)) {
                if (!it->is_regular_file()) continue;
                Json j = Json::object();
                j.set("path", str(relative(it->path().string())));
                j.set("bytes", Json::number(int64_t(it->file_size())));
                arr.push(j);
                if (arr.size() > 2000) break;
            }
            Json r = Json::object();
            r.set("files", arr);
            return r;
        });

    // ---------------------------------------------------------------- project migration (build/project-migrate-5)
    static_assert(kApiVersionMajor == 5, "project_migrate description names format 5: update it with the API major");
    add("project_migrate", "Bring the open project to project format 5 (API 5.0, engine/core/ApiVersion.h): renames legacy names that 5.0 "
        "removes (map \"royale\" -> \"lastStanding\", CMake target aiverse_fps -> aiverse_actor) and writes format 5 into "
        "the project file. dryRun (default true) only reports the changes, file by file; notices list what cannot be converted "
        "(4.x saves and replays). Same steps as `aiversebuild --migrate`. Reopen the project after applying.",
        R"({"properties": {"dryRun": {"type": "boolean", "description": "report only, write nothing; default true"}}})",
        [this, needProject](const Json& p) {
            needProject();
            if (p.has("dryRun") && p["dryRun"].type() != Json::Type::Bool)
                throw std::runtime_error("project_migrate requires a boolean dryRun.");
            const bool dry = p.getBool("dryRun", true);
            if (!dry && isTemplateProject())
                throw std::runtime_error("Migrate a copy of the installed template.");
            if (!dry && (map.dirty || project.manifestDirty || project.rulesDirty || building()))
                throw std::runtime_error("Save changes and finish the build before migrating.");
            const migrate::MigrationReport rep = migrate::migrateProject(project.dir, dry, engineVersion());
            Json r = rep.toJson();
            r.set("ok", Json::fromBool(rep.errors.empty()));
            r.set("summary", str(rep.text()));
            return r;
        });

    // ---------------------------------------------------------------- build
    add("build_start", "Package the open game for a platform in the background: macos, ios, android, web, windows, linux, all. Poll build_status. "
        "A missing toolchain ends the build with exit code 3 and a log line AIVERSE_MISSING_TOOLCHAIN <target>: <ids> (toolchain_check / toolchain_install).",
        R"({"properties": {"target": {"type": "string"}, "config": {"type": "string", "enum": ["Debug", "Release"]}, "installMissing": {"type": "boolean", "description": "install missing toolchains first, see toolchain_check"}, "install": {"type": "boolean", "description": "android only: adb install -r on the connected phone and start the app; with markup the app also pairs with the Agent Bridge by itself, no code to type"}, "markup": {"type": "boolean", "description": "build with MARKUP Send to Agent: uses the running Agent Bridge profile (tools/agent_bridge/run_bridge.py); Debug unless MARKUP in Release is on: markupRelease or game.json markup.release"}, "markupRelease": {"type": "boolean", "description": "Release build that still carries MARKUP, LivePatch and the Agent Bridge client, for testers only: never publish it; refused with protect or a protected project, game.json protection.encryptAssets; game.json markup.release, set in the Studio Build window, does the same, see docs/markup.md"}, "protect": {"type": "boolean", "description": "Release-only protected build (encrypted content, stripped symbols) even if game.json protection.encryptAssets is off; mode, key source and key server come from game.json protection, see set_manifest path protection and docs/protected-build.md; refused for Debug"}, "shaderWarmup": {"type": "string", "enum": ["all", "visible", "after-first-frame"], "description": "web only: which model shaders link before the first map frame in browsers without KHR_parallel_shader_compile (Android Chrome); overrides game.json packaging.targets.web.shaderWarmup, default all"}}, "required": ["target"]})",
        [this](const Json& p) {
            const bool markup = p.getBool("markup");
            const bool markupRelease = p.getBool("markupRelease") || project.manifest["markup"].getBool("release", false);
            const std::string config = ps(p, "config", markup && !p.getBool("markupRelease") ? "Debug" : "Release");
            if (markup && config != "Debug" && !markupRelease)
                throw std::runtime_error("markup: MARKUP is Debug-only unless MARKUP in Release is on (markupRelease or game.json markup.release)");
            const bool protect = p.getBool("protect");
            if (protect && (markup || config != "Release"))
                throw std::runtime_error("protect: protected builds are Release-only (never with MARKUP / Debug)");
            if (config == "Release" && markupRelease && (protect || project.manifest["protection"].getBool("encryptAssets", false)))
                throw std::runtime_error("markupRelease: MARKUP in Release cannot be combined with the protected build; turn one of them off");
            std::string extra = p.getBool("installMissing") ? "--install-missing" : "";
            if (markup) extra += std::string(extra.empty() ? "" : " ") + "--markup";
            if (p.getBool("markupRelease")) extra += std::string(extra.empty() ? "" : " ") + "--markup-release";
            if (p.getBool("install")) {
                if (ps(p, "target") != "android") throw std::runtime_error("install: Android target only");
                extra += std::string(extra.empty() ? "" : " ") + "--install";
            }
            if (protect) extra += std::string(extra.empty() ? "" : " ") + "--protect";
            if (p.has("shaderWarmup")) {
                const std::string w = ps(p, "shaderWarmup");
                if (w != "all" && w != "visible" && w != "after-first-frame")
                    throw std::runtime_error("shaderWarmup: expected all, visible or after-first-frame");
                extra += std::string(extra.empty() ? "" : " ") + "--shader-warmup " + w;
            }
            startBuild(ps(p, "target"), config, extra);
            Json r = ok();
            r.set("summary", str("Сборка " + ps(p, "target") + " запущена"));
            return r;
        });
    add("build_status", "State and log tail of the current/last build.", R"({"properties": {"tail": {"type": "integer"}}})", [this](const Json& p) {
        std::string log = buildLog();
        size_t tail = size_t(std::max(200, pi(p, "tail", 4000)));
        if (log.size() > tail) log = "..." + log.substr(log.size() - tail);
        Json r = Json::object();
        r.set("running", Json::fromBool(building_));
        r.set("exitCode", Json::number(int64_t(buildResult())));
        r.set("cancelled", Json::fromBool(buildCancelled()));
        r.set("log", str(log));
        return r;
    });
    add("build_cancel", "Cancel the running build (build_start, toolchain_install, native_build): stops its whole process tree. "
        "build_status then reports cancelled: true and the log ends with === CANCELLED ===.", R"({"properties": {}})", [this](const Json&) {
        Json r = ok();
        r.set("cancelled", Json::fromBool(cancelBuild()));
        r.set("summary", str(building_ ? "Сборка отменяется" : "Сборка не запущена"));
        return r;
    });

    // ---------------------------------------------------------------- editor-only (implemented by the GUI)
    auto gui = [this](const char* name, const char* desc, const char* sch) {
        Op op{name, desc, schema(sch), [](const Json&) -> Json { throw std::runtime_error("Open HTML5 Studio and connect its agent link to use this tool"); }, true};
        registerOp(std::move(op));
    };
    addLinked("studio_preview_session","Authenticated independent native preview: open/update/reload/submit/poll/pick/close/closeAll. Supply expectedProject; open/update require camera; poll returns native PNG image when ready. No main Scene or map edits.",
        R"({"type":"object","properties":{"action":{"type":"string","enum":["open","update","reload","submit","poll","pick","close","closeAll"]},"expectedProject":{"type":"string"},"session":{"type":"string"},"map":{"type":"string","description":"Project-relative saved map; omit for current authored map"},"camera":{"type":"object","properties":{"x":{"type":"number"},"y":{"type":"number"},"z":{"type":"number"},"distance":{"type":"number"},"yaw":{"type":"number"},"pitch":{"type":"number"},"ortho":{"type":"boolean"}},"required":["x","y","z","distance","yaw","pitch","ortho"],"additionalProperties":false},"width":{"type":"integer","minimum":2,"maximum":512},"height":{"type":"integer","minimum":2,"maximum":512},"ticket":{"type":"string"},"generation":{"type":"string"},"u":{"type":"number","minimum":0,"maximum":1},"v":{"type":"number","minimum":0,"maximum":1},"displayedTicket":{"type":"string"},"knownImage":{"type":"string"}},"required":["action","expectedProject"],"additionalProperties":false})",requireStudioLink);
    gui("view_screenshot", "HTML Studio captures its full main window by default (window: all). Game and PHYSIS capture their own visible native viewports. Scene screenshot defaults to clean render-texture capture; clean:false keeps viewport UI. Optional width/height render256..4096 up to8MP, pitch -89..89; camera inspection never changes the map.",
        R"({"properties": {"window": {"type": "string", "enum": ["all", "scene", "game", "physis"]}, "device": {"type": "string", "description": "device preset id (see device_list) or 'none'"}, "clean":{"type":"boolean"}, "width":{"type":"integer"}, "height":{"type":"integer"}, "x": {"type": "number"}, "y": {"type": "number"}, "z": {"type": "number"}, "distance": {"type": "number"}, "pitch": {"type": "number"}, "yaw": {"type": "number"}}})");
    gui("view_gizmos","Read or update Scene overlays for the local PHYSIS diagnostic heatmap, wind, fire spread, river flow, terrain slope, tree wind and erosion zones. Optional select is the map entity ID. Radius and spacing are metres. Use a non-clean Scene screenshot to capture overlays.",
        R"({"properties":{"physisOutlines":{"type":"boolean"},"physisRadius":{"type":"integer","minimum":6,"maximum":24},"physisStride":{"type":"integer","minimum":1,"maximum":4},"physisLayer":{"type":"integer","minimum":0,"maximum":13},"physisHeatmap":{"type":"boolean"},"physisWind":{"type":"boolean"},"physisFire":{"type":"boolean"},"nereidFlow":{"type":"boolean"},"nereidAllWater":{"type":"boolean"},"terraSlope":{"type":"boolean"},"terraSlopeAtTarget":{"type":"boolean"},"terraTreeWind":{"type":"boolean"},"erosionZones":{"type":"boolean"},"radius":{"type":"number"},"spacing":{"type":"number"},"select":{"type":"string"}}})");
    gui("view_ground","Read displayed ground heights in metres for world-space [x,z] points, in input order. Entity terrain maps sample terrain tile meshes with heightfield fallback.",
        R"({"properties":{"points":{"type":"array","items":{"type":"array","minItems":2,"items":{"type":"number"}}}},"required":["points"]})");
    gui("view_pick","Inspect a point in the visible Scene using normalized u,v coordinates from the top left. Returns hit, map entity index and entityId. HTML Studio also reports the picked document objectId. The current selection is preserved.",
        R"({"properties":{"u":{"type":"number","minimum":0,"maximum":1},"v":{"type":"number","minimum":0,"maximum":1}},"required":["u","v"]})");
    gui("view_focus", "Focus the visible Scene camera on x,y,z. On a planet, x,z are cells on the face under the center of the viewport. Height defaults to zero on planar maps. Distance is optional.",
        R"({"properties": {"x": {"type": "number"}, "y": {"type": "number"}, "z": {"type": "number"}, "distance": {"type": "number"}}, "required": ["x", "z"]})");
    addLinked("play_start","Launch the open map or client menu in the HTML Studio Game window.",
        R"({"properties":{"speed":{"type":"number"},"human":{"type":"integer"},"device":{"type":"string"},"client":{"type":"boolean"}}})",requireStudioLink);
    addLinked("play_stop", "Stop the Studio play-test and return to editing.", "{}",requireStudioLink);
    addLinked("region_ownership_diagnostics", "Read the last successful live region ownership reconciliation of the Studio Game window match.", "{}", requireStudioLink);
    addLinked("editor_select","Select map entities by docs with optional focus, inspect a project rule by key, the map, a named area, a region letter, a zero-based entity or a one-based player, or clear selection.",R"({"properties":{"docs":{"type":"array","items":{"type":"integer","minimum":0}},"refs":{"type":"array","items":{"type":["integer","string"]}},"epoch":{"type":"string"},"focus":{"type":"boolean"},"kind":{"type":"string","enum":["entity","player","area","region","type","resource","tech","faction","map","none"]},"key":{"type":"string"},"index":{"type":"integer","minimum":0}}})",requireStudioLink);
    addLinked("geometry_stats","Read the last rendered Studio Scene geometry counters and completed GPU timings.","{}",requireStudioLink);
    addLinked("editor_theme","Set Studio theme and accent.",R"({"properties":{"mode":{"type":"string","enum":["dark","light"]},"accent":{"type":"string","enum":["blue","violet","teal","orange"]}}})",requireStudioLink);
    addLinked("editor_window","Open or close a panel, switch workspace or restore the layout.", R"({"properties":{"id":{"type":"string"},"open":{"type":"boolean"},"resetLayout":{"type":"boolean"},"workspace":{"type":"string","enum":["scene","world","look","animate","character","logic","publish"]}}})",requireStudioLink);
    addLinked("world_regions_status","Read region ownership in the current preview or match.","{}",requireStudioLink);
    addLinked("world_entities","List and group filtered objects in the edit or play world.",R"({"properties":{"filter":{"type":"string"},"group":{"type":"array","items":{"type":"string"}},"limit":{"type":"integer"}}})",requireStudioLink);
    addLinked("world_entity","Inspect a world object by reference or map index.",R"({"properties":{"ref":{"type":"integer","minimum":1},"doc":{"type":"integer","minimum":0}}})",requireStudioLink);
    addLinked("editor_windows","List HTML Studio panels and their open state.", "{}",requireStudioLink);
    addLinked("editor_ui","Open a Studio panel, press a view toggle in it and choose dropdown options, without the pointer or window focus. Returns a request number; read the outcome and the panel's dropdowns and views with editor_ui_state.",
        R"({"properties":{"panel":{"type":"string"},"view":{"type":"string"},"model":{"type":"string"},"choose":{"type":"array","maxItems":16,"items":{"type":"object","properties":{"label":{"type":"string"},"value":{"type":"string"}},"required":["label","value"]}}}})",requireStudioLink);
    addLinked("editor_ui_state","Outcome of the last editor_ui request: done, ok or error, the window and the panel's dropdowns (label, value, options) and views (label, pressed).","{}",requireStudioLink);
    addLinked("play_status", "Current Studio play-test time, players, resources, units and result.", "{}",requireStudioLink);
    // Play-test and preview tools served by the linked HTML5 Studio (the ImGui editor that served them
    // was removed in 5.0). Shared logic: SimTools (play_*, regions), Devices.h (device_*).
    addLinked("play_units", kPlayUnitsDescription, kPlayUnitsSchema, requireStudioLink);
    registerOp({"play_command", playCommandDescription(), schema(playCommandSchema().c_str()), requireStudioLink, false, true});
    registerOp({"device_list", "Device presets of the Game window simulator: id, name, group, size in points and pixels, scale, "
        "safe-area insets (portrait and landscape), cut-out, touch, GPU tier. Optional 'filter' matches name, id or group.",
        schema(R"({"properties": {"filter": {"type": "string"}}})"), [](const Json& p) { return deviceListJson(p.getStr("filter")); }});
    addLinked("device_set", "Frame the Studio Game window as a device (phone simulator) or 'none'; orientation portrait | landscape; "
        "'safeArea' shows the safe-area insets. Keeps the current value of an omitted key.",
        R"({"properties": {"device": {"type": "string"}, "orientation": {"type": "string", "enum": ["portrait", "landscape"]}, "safeArea": {"type": "boolean"}}})",
        requireStudioLink);
    addLinked("animation_assets_open", "Open the Studio Animation Assets panel (Humanoid Avatar, Ragdoll, Montage, Root Motion). "
        "Returns a request number; read the outcome with editor_ui_state.", "{}", requireStudioLink);
    addLinked("fx_preview", "Play fx/<effect>.json in the Studio Effects panel preview (its own native viewport), then view_screenshot "
        "{window: 'all'} shows it. Options: loop, moving (circles the emitter), speed 0.1..2, quality off | low | medium | high. "
        "{stop: true} closes the preview. Returns a request number; read the outcome with editor_ui_state. Refused while the "
        "panel has unsaved edits.",
        R"({"properties": {"effect": {"type": "string"}, "loop": {"type": "boolean"}, "moving": {"type": "boolean"}, "speed": {"type": "number", "minimum": 0.1, "maximum": 2}, "quality": {"type": "string", "enum": ["off", "low", "medium", "high"]}, "stop": {"type": "boolean"}}})",
        requireStudioLink);
    addLinked("material_preview", "Show a library material in the Studio Materials panel GPU preview, then call "
        "view_screenshot {window: 'all'}. Without material the panel previews its selection. Returns a request number; read the outcome "
        "with editor_ui_state.",
        R"({"properties": {"material": {"type": "string", "description": "library material name"}}})",
        requireStudioLink);
    addLinked("shader_graph_preview", "Open a saved (name) or inline (graph) shader graph in the Studio Shader Graph panel. Refuses to "
        "replace unsaved edits. Returns a request number; read the outcome with editor_ui_state and shader_graph_preview_status.",
        R"({"properties": {"name": {"type": "string"}, "graph": {"type": "object"}}})", requireStudioLink);
    addLinked("shader_graph_preview_status", "Shader Graph panel state reported by Studio (graph name, unsaved edits, compile "
        "diagnostic) and the native preview GPU diagnostic. Call after the panel rendered a frame.", "{}", requireStudioLink);
}

} // namespace aiverse::editor
