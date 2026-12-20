// GameClient match lifecycle: match / replay files, MARKUP repro points, starting a match and fitting
// the camera. Split from GameClient.cpp (build memory).
#include <algorithm>
#if defined(AIVERSE_DEFORMED_MESH)
#include "engine/view/game/DeformationMesh.h"
#endif
#include "engine/game/LocalComputerAdmission.h"
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
#include "engine/livepatch/NativeParity.h"
#include "engine/pack/Sha256.h"
#endif
#include "GameClient.h"
#include "ClientPulse.h"
#include "StartPlayers.h"
#include "RegionSettings.h"
#include "engine/data/JsonCompose.h"
#include "engine/game/InitialVars.h"
#include "engine/game/Localize.h"
#include "engine/game/Tiles.h"
#include "engine/platform/ContentReader.h"
#include "engine/render/Renderer3D.h"
#include "engine/render/SunShadowCascadeSettings.h"
#include "engine/render/Prisma.h"
#include "engine/view/game/GameView.h"
#include "engine/world/WorldScene.h"
#include "engine/world/TerraWeaveHorizonFrameTimingBridge.h"
#include "engine/view/game/GameLights.h"
#include "engine/view/game/GameOverlayData.h"
#include "engine/world/TerraWeaveCavernsClientVisualHost.h"
#include "engine/world/TerraWeaveCavernsArchive.h"

using namespace aiverse;
using platform::Event;
using platform::EventType;
using platform::Key;
using i18n::Args;

namespace aiverse::client {

std::vector<std::string> GameClient::matchFileList(bool replay) const {
    return MatchFiles::list(std::filesystem::path(saveDir())/"matches", replay);
}

// Replay seeking: back from the nearest keyframe, forward by stepping; the view is rebuilt at the new tick.
bool GameClient::seekPlayback(uint32_t tick) {
    if (!playback_ || !sim_) return false;
    tick = std::min(tick, playback_->endTick);
    if (!playbackKeys_.seek(*sim_, tick)) return false;
    sceneFromSim(*sim_, *scene_, 0, spectator_ ? 0 : human_);
    return true;
}

bool GameClient::writeMatchFile(const std::string& slot, bool replay) {
    if (!sim_ || netMatch_ || city_ || playback_ || mapLoading_ || mapIndex_ >= maps_.size()) {
        error_ = "A local match is required";
        return false;
    }
    MatchFile file;
    file.map = maps_[mapIndex_].file;
    file.setup = matchSetup_.dump();
    file.contentHash = matchContentHash_;
    file.seed = sim_->config().seed;
    if (replay) {
        auto& timeline = file.replay;
        timeline.module = sim_->module().name();
        timeline.mapPath = file.map;
        timeline.rulesPath = manifest_.getStr("rules","rules.json");
        timeline.seed = file.seed;
        timeline.dataHash = file.contentHash;
        timeline.tickRate = sim_->tickRate();
        timeline.inputDelay = sim_->config().inputDelayTicks;
        timeline.endTick = sim_->tick();
        timeline.finalChecksum = sim_->checksum();
        timeline.commands = sim_->executedCommands();
    } else {
        file.simulation = sim_->serialize();
        for (const auto& bot : bots_) file.bots.emplace_back(bot.player(),bot.saveState(*sim_));
    }
    if (!MatchFiles::write(std::filesystem::path(saveDir())/"matches",slot,replay,file,error_)) return false;
    platform::syncUserData();
    slotsDirty_ = true;
    error_.clear();
    return true;
}
#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)

std::optional<markup::ReproPoint> GameClient::markupReproPoint() {
    // Local authority only, like replay slots: never a network/city/playback session.
    if (!sim_ || netMatch_ || city_ || playback_ || mapLoading_ || mapIndex_ >= maps_.size()) return std::nullopt;
    return markup::reproPoint(*sim_);
}

std::optional<Replay> GameClient::writeMarkupRepro(const std::filesystem::path& dir, const markup::ReproPoint& at, std::string& error) {
    if (!sim_ || netMatch_ || city_ || playback_ || mapLoading_ || mapIndex_ >= maps_.size()) { error = "A local match is required"; return std::nullopt; }
    const markup::ReproSource source{sim_->module().name(), manifest_.getStr("rules","rules.json"), maps_[mapIndex_].file, matchContentHash_};
    auto replay = markup::reproReplay(*sim_, source, at);
    if (!replay) { error = "Repro unavailable (history no longer reaches the marked frame, size limit or non-logical paths)"; return std::nullopt; }
    MatchFile file;
    file.map = maps_[mapIndex_].file;
    file.setup = matchSetup_.dump();
    file.contentHash = matchContentHash_;
    file.seed = sim_->config().seed;
    file.replay = *replay;
    if (!MatchFiles::write(dir, "repro", true, file, error)) return std::nullopt;
    return replay;
}
#endif

bool GameClient::openMatchFile(const std::string& slot, bool replay) {
    if (netMatch_ || city_) { error_ = "Leave the network match first"; return false; }
    MatchFile file;
    if (!MatchFiles::read(std::filesystem::path(saveDir())/"matches",slot,replay,file,error_)) return false;
    return startMatchFile(file, replay);
}

// GPU-TWIN: exempt — local diagnostic launch and MatchFiles I/O.
bool GameClient::autostartPulseReplay(const std::filesystem::path& path, size_t map) {
    if (netMatch_ || city_ || sim_ || map >= maps_.size()) return false;
    MatchFile file;
    if (!MatchFiles::readLocalReplay(path, std::getenv("AIVERSE_PULSE_REPLAY_SHA256"), file, error_) ||
        !file.replay.playableHere(&error_)) return false;
    return startMatchFile(file, true, map);
}

bool GameClient::startMatchFile(MatchFile& file, bool replay, std::optional<size_t> expectedMap) {
    if (file.nativeReplay) {
        describeNetMaps();
        const auto recorded = std::filesystem::path(file.map).lexically_normal().generic_string();
        const auto found = std::find_if(netMaps_.begin(),netMaps_.end(),[&](const auto& m) {
            const auto suffix = "/" + m.file;
            return m.dataHash == file.contentHash && (recorded == m.file ||
                (recorded.size() >= suffix.size() && recorded.compare(recorded.size()-suffix.size(),suffix.size(),suffix)==0));
        });
        if (found == netMaps_.end()) { error_ = "Replay content does not match an installed map"; return false; }
        file.map = found->file;
    }
    auto map = std::find_if(maps_.begin(),maps_.end(),[&](const auto& m){ return m.file == file.map; });
    if (map == maps_.end()) { error_ = "Saved map is unavailable"; return false; }
    if (expectedMap && *expectedMap != size_t(map-maps_.begin())) return false;
    if (replay && (file.replay.module != "game" || file.replay.tickRate == 0 || file.replay.tickRate > 1000 ||
        file.replay.seed != file.seed || file.replay.dataHash != file.contentHash)) {
        error_ = "Incompatible replay setup";
        return false;
    }
    return startMatch(size_t(map-maps_.begin()),Json(),&file,replay);
}

void GameClient::clearMatchView() {
    viewScripts_.clear();
    scriptUiReset();
    canvas_.clear();
    groundCanvas_.clear();
}

void GameClient::startMatchView(const Json& rules, const Json& map, uint8_t slot) {
    scriptUiReset();
    canvas_.clear();
    groundCanvas_.clear();
    if (std::getenv("AIVERSE_SCRIPT_LOG"))   // view scripts' log lines too ("[view]" / "[view error]")
        viewScripts_.onLog = [](const ScriptLogEntry& e) {
            std::printf("[view%s] t=%u %s\n", e.error ? " error" : "", unsigned(e.tick), e.text.c_str()); std::fflush(stdout); };
    if (viewScripts_.load(*sim_, rules, map, slot)) viewScripts_.attach(*sim_);
    view_->lights().configure(manifest_["lighting"], map["lighting"], map["lights"]); // day/night, map lights
    sunVsmSettings_ = render::parseSunVsmSettings(manifest_["lighting"], map["lighting"]);
    sunVsmLastStatus_.clear();
    ++sunVsmWorldEpoch_;sunVsmViewRevision_=sunVsmRigidWorldRevision_=0;
    const auto cascade = render::parseSunShadowCascadeSettings(manifest_["lighting"], map["lighting"]);
    // Game view submission includes camera/visibility-cropped and custom
    // caster sources. Authoring is NOT a completeness certificate.
    if(sunVsmSettings_.enabled())std::fprintf(stderr,"[lighting] requested VSM %s (%d jobs); checking native source owners\n",
        render::sunVsmModeName(sunVsmSettings_.mode),sunVsmSettings_.pageJobs);
    r3d_->setSunShadowCascadeRefresh(cascade.refresh);
    if (!r3d_->setSunShadowCascade(cascade.radius, cascade.size)) {
        r3d_->setSunShadowCascade(0.0f, cascade.size);
        std::fprintf(stderr, "[lighting] sun shadow cascade unavailable; using near shadow map\n");
    }
}

bool GameClient::startMatch(size_t idx, const Json& initialVars, const MatchFile* file, bool playback, std::optional<uint8_t> localSeat) {
    if (idx >= maps_.size() || netMatch_ || (file && city_)) return false;
    // A new map/game is a camera cut. Retire the old view's private
    // exposure + motion history without releasing shared render sizes.
    prisma_->retireView(3ULL);
    r3d_->retireObjectMotionView(3ULL,
        dev_ ? dev_->gpuSubmissionFence() : 0);
    std::string text;
    if (!platform::readContentFile(maps_[idx].file, text)) { error_ = "map not found: " + maps_[idx].file; return false; }
    Json map;
    try {
        map = Json::parse(text);
        Json setup = Json::object();
        if (file) setup = Json::parse(file->setup);
        else {
            setup.set("vars",initialVars); setup.set("players",startPlayers_); setup.set("deck",startDeck_);
            setup.set("human",Json::number(int64_t(human_))); setup.set("spectator",Json::fromBool(spectator_));
            setup.set("difficulty",Json::number(int64_t(difficulty_)));
            Json sets = Json::array();
            for (const auto& id : startRuleSets_) sets.push(Json::string(id));
            setup.set("ruleSets",std::move(sets));
        }
        if (localSeat) {
            const auto& players = map["players"];
            if (!players.isArray() || players.size()==0 || players.size()>255 || *localSeat>players.size() ||
                (*localSeat && players[*localSeat-1].getBool("waves")))
                throw std::runtime_error("The selected local seat is unavailable on this map");
            Json controllers = Json::array();
            for (size_t i=0; i<players.size(); ++i) {
                Json row = Json::object();
                row.set("controller", Json::string(controllerName(i+1==*localSeat ? SeatController::Human : SeatController::Computer)));
                controllers.push(std::move(row));
            }
            setup.set("players",std::move(controllers));
            setup.set("human",Json::number(int64_t(*localSeat ? *localSeat : 1)));
            setup.set("spectator",Json::fromBool(*localSeat==0));
        }
        const int human = int(setup.getInt("human",1));
        if (human < 0 || human > 255) throw std::runtime_error("Invalid saved seat");
        game::mergeInitialVars(map,setup["vars"]);
        const auto playerError = mergeStartPlayers(map,setup["players"],human,setup["deck"]);
        if (!playerError.empty()) throw std::runtime_error(playerError);
        if (setup["ruleSets"].size()) {
            Json sets = map["ruleSets"].isArray() ? map["ruleSets"] : Json::array();
            for (const auto& id : setup["ruleSets"].items())
                if (rulesJson_["ruleSets"][id.str()].isArray()) sets.push(id);
            if (sets.size()) map.set("ruleSets",sets);
        }
        std::string terr; // 2D tile maps: the tileset decides cell kinds / levels / fields
        if (!applyTilesToMap(map, [](const std::string& p, std::string& o) { return platform::readContentFile(p, o); }, &terr)) throw std::runtime_error(terr);
        SimConfig cfg;
        cfg.seed = uint64_t(std::time(nullptr));
        if (const char* sd = std::getenv("AIVERSE_SEED")) cfg.seed = uint64_t(std::strtoull(sd, nullptr, 10));   // testing: reproducible matches
        if (file) cfg.seed = file->seed;
        if (playback) {
            cfg.tickRate = file->replay.tickRate;
            cfg.inputDelayTicks = file->replay.inputDelay;
        }
        Json rules = rulesJson_;
        if (!embedScripts(rules, map, [](const std::string& p, std::string& o) { return platform::readContentFile(p, o); }, &terr)) throw std::runtime_error(terr);
        if (!file) cityPrepare(rules, map);
        // Decide before setup. A city mirror attaches its transport only after setup.
        cfg.role = playback ? WorldRole::Replay : city_ ? WorldRole::Mirror : WorldRole::Offline;
        cfg.singleAuthorityPhysics = cfg.role == WorldRole::Offline;
        auto candidate = std::make_unique<Simulation>(cfg, std::make_unique<GameCore>());
        Hasher content;
        content.str(rules.dump()); content.str(map.dump());
#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
        // LivePatch Stage 36: a relaunch restores into the rebuilt build, whose carried-over commit may change rules
        // (a module's config); the save-state load below still checks the World it restores.
        const bool relaunchRestore = livePatchRelaunchRestoring_;
#else
        constexpr bool relaunchRestore = false;
#endif
        if (file && !file->nativeReplay && !relaunchRestore && content.value() != file->contentHash) throw std::runtime_error("Match rules or map changed");
        candidate->setup(rules, map);
#if defined(AIVERSE_DEFORMED_MESH)
        game::installDeformationMeshes(*candidate, [](const std::string& path,std::string& out) {
            return platform::readContentFile(path,out);
        });
#endif
        // Replay consumes recorded commands, not local bot decisions.
        // Validate the effective seats after authored overrides and before
        // publishing the new Simulation, including saved bots and spectate.
        if (!playback && !ComputerPlayer::builtinAvailable()) {
            auto* core=candidate->module().getIf<GameCore>();
            if(core && !core->systems() && !core->rules().scriptedAI && !core->aiKind()){
                if(game::localMatchNeedsBuiltinComputer(candidate->players(), map, human,
                    setup.getBool("spectator"), file!=nullptr, file&&!file->bots.empty(),
                    std::getenv("AIVERSE_FAST_FORWARD")!=nullptr))throw std::runtime_error(
                    "Built-in computer player is not in this build; add computer-player to packaging.engineModules");
            }
        }
        std::vector<ComputerPlayer> restoredBots;
        if (file && !playback) {
            if (!candidate->deserialize(file->simulation,&terr)) throw std::runtime_error(terr);
            AIConfig ai;
            const auto difficulty = setup.getInt("difficulty",1);
            ai.thinkTicks = difficulty == 0 ? 30 : difficulty == 1 ? 15 : 8;
            ai.firstAttackArmy = difficulty == 0 ? 12 : difficulty == 1 ? 8 : 6;
            for (const auto& [seat,bytes] : file->bots) {
                if (!candidate->player(seat)) throw std::runtime_error("Unknown saved bot seat");
                if (std::any_of(restoredBots.begin(), restoredBots.end(),
                                [seat](const auto& bot) { return bot.player() == seat; }))
                    throw std::runtime_error("Duplicate saved bot seat");
                restoredBots.emplace_back(seat,cfg.seed,ai);
                if (!restoredBots.back().loadState(*candidate,bytes))
                    throw std::runtime_error("Invalid saved bot state");
            }
        }
        if (playback) {
            for (const auto& command : file->replay.commands) candidate->inject(command);
            candidate->setCommandSink([](Command&&) -> uint32_t { return 0; });
        }
        sim_ = std::move(candidate);
        if (!city_) { human_ = uint8_t(human); spectator_ = setup.getBool("spectator"); }
        difficulty_ = int(setup.getInt("difficulty",1));
        playback_ = playback ? std::optional<Replay>(file->replay) : std::nullopt;
        playbackKeys_.clear();
        if (playback) playbackKeys_.observe(*sim_);   // tick 0: every later tick stays reachable by seeking
        playbackSpeed_ = 1; playbackPaused_ = false;
        bots_ = std::move(restoredBots);
        matchSetup_ = std::move(setup); matchContentHash_ = content.value();
        mapCamera_ = map["camera"];
        startPlayers_ = startDeck_ = Json(); startRuleSets_.clear();
        hostPaused_ = false; pendingHostSteps_ = 0;
        if (!file && !city_) for (const auto& seat : sim_->players()) {
            const auto& authored = map["players"][size_t(seat.slot - 1)];
            const auto controller = authored.has("controller") ? seat.controller :
                (seat.slot == human_ && !spectator_ ? SeatController::Human : SeatController::Computer);
            if (seat.controller != controller) sim_->inject(seatControllerCommand(seat.slot, controller, true));
        }
        attachNoticeEvents(false);
        cityAttach();
        horizonFrameTiming_->detach(*dev_);
        if (cavernsVisual_) {
            if(!cavernsVisual_->closeAfterGpuIdle(*dev_))
                throw std::runtime_error(
                    "Caverns previous game visual GPU owner still in flight");
            cavernsVisual_.reset();
        }
        if (worldScene_) { worldScene_->shutdown(*dev_); worldScene_.reset(); }
        // Optional authored cave volume for BOTH standalone GameClient and
        // the Editor Play Game window. This is visual-only; no Box3D/nav ACK.
        const Json& caves=map["terraweaveCaverns"].isObject()
            ? map["terraweaveCaverns"] : map["extra"]["terraweaveCaverns"];
        lastCavernsVisualJson_=Json();
        if(caves.isObject()) {
            lastCavernsVisualJson_=caves;
            auto frozen=std::make_shared<terraweave::caverns::CaveVolumeSnapshot>(
                terraweave::caverns::caveSnapshotFromJson(caves));
            cavernsVisual_=std::make_unique<
                terraweave::caverns::CaveClientVisualHost>();
            cavernsVisual_->open(std::move(frozen));
        }
        // static scenery streamed around the camera instead of being loaded whole. The key is "streamedWorld" here:
        // in these maps "world" is the planet system (FPS maps keep the same block under "world")
        if (const Json& sw = map["streamedWorld"]; sw.getBool("async")) {
            worldScene_ = std::make_unique<world::WorldScene>(sw, platform::makeContentReader(platform::contentRoot()), view_->textureCache());
            worldRadius_ = int(std::clamp<int64_t>(sw.getInt("viewRadius", 2), 0, 4));
        }
        startMatchView(rules, map, uint8_t(spectator_ ? 0 : human_));
        if (auto pe = game::configurePlayerColors(manifest_["playerColors"]); !pe.empty()) std::fprintf(stderr, "%s\n", pe.c_str());
        configurePrisma(map);
        natureStart(map);
        configureBakedLighting(maps_[idx].file);
        quality_.reset(int(r3d_->shadowQuality()), int(r3d_->lights.quality()), int(r3d_->materialQuality()));
        // resolution steps after the tiers where the platform can change the render size at run time (Android);
        // every match starts at the device's default resolution
        // On by default; AIVERSE_RESOLUTION_GOVERNOR=0 turns it off. Galaxy A05s (09-terrain-gles-a05s, NEREID wet ocean):
        // the governor settles at 2/3 (800x360), wet 38.7 / 38.0 fps GLES and 37.2 fps Vulkan, dry stays 1200x540 at 60 fps.
        static const bool resolutionRung = [] { const char* e = std::getenv("AIVERSE_RESOLUTION_GOVERNOR"); return !(e && *e == '0'); }();
        quality_.setResolutionSteps(resolutionRung && platform::setRenderScaleFactor(1.0f) ?
                                    render::QualityGovernor::kResolutionLevels - 1 : 0);
    } catch (const std::exception& e) {
        error_ = e.what();
        // Nonfatal load failure: keep the existing UI error and expose the
        // caught failure in logs (including the browser's developer console).
        std::printf("[match] map rejected: %s: %s\n", maps_[idx].file.c_str(), error_.c_str());
        return false;
    }
    mapIndex_ = idx;
    if (pulse_) pulse_->mapIdentity = pulse::identity(text);
    if (!file) for (auto& p : sim_->players()) {
        const auto& authored = map["players"][size_t(p.slot - 1)];
        if (authored.has("controller") ? p.controller != SeatController::Computer : (p.slot == human_ && !spectator_)) continue;
        AIConfig c;
        c.thinkTicks = difficulty_ == 0 ? 30 : difficulty_ == 1 ? 15 : 8;
        c.firstAttackArmy = difficulty_ == 0 ? 12 : difficulty_ == 1 ? 8 : 6;
        bots_.emplace_back(p.slot, sim_->config().seed, c);
    }
    selection_.clear();
    for (auto& g : groups_) g.clear();
    view_->setTiles(map["tiles"]);
    {   // generated maps (map / world body "generate"): the view reads the map the simulation was built from
        const Json& vm = mod().generatedMap() ? *mod().generatedMap() : map;
        // planets: bodies / heights / cells from the simulation's Surface (visual keys from the map); flat: unchanged
        if (mod().surface(*sim_)) view_->setSimWorld(mod().state(*sim_).grid.surf, mod().state(*sim_).grid, vm);
        else view_->setWorld(vm);
        view_->setTerrainMaterial(vm["terrainMaterial"], mod().state(*sim_).grid.w, mod().state(*sim_).grid.h);
        view_->setTerrainDetail(vm);
#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
        livePatchTerrainMap_=vm;livePatchTerrain_.reset();   // terrain edits on pause start from this map
#endif
    }
    view_->buildTerrain(*dev_, mod().state(*sim_).grid);
    if (std::getenv("AIVERSE_SCRIPT_LOG") && mod().scripts())   // testing (screenshots, captures): script log lines on stdout
        mod().scripts()->onLog = [](const ScriptLogEntry& e) {
            std::printf("[script%s] t=%u %s\n", e.error ? " error" : "", unsigned(e.tick), e.text.c_str()); std::fflush(stdout); };
    if (const char* ff = std::getenv("AIVERSE_FAST_FORWARD"); !file && ff) { // testing (screenshots): bots play N game seconds first
        const uint32_t ticks = uint32_t(std::max(0.0, std::atof(ff)) * sim_->tickRate());
        std::vector<ComputerPlayer> ffBots = bots_;   // the human slot is played by a bot too while fast-forwarding
        if (!spectator_) ffBots.emplace_back(human_, sim_->config().seed, AIConfig{});
        for (uint32_t i = 0; i < ticks && sim_->result() == 0; ++i) { for (auto& b : ffBots) b.update(*sim_); sim_->step(); }
        if (!spectator_) ffBots.back().release(*sim_);
    }
    sceneFromSim(*sim_, *scene_, 0, spectator_ ? 0 : human_);
    view_->applyEntityLooks(*scene_);
    fitCamera();
    buildMinimap(map);
    mode_ = Mode::Normal;
    setScreen(Screen::Playing);
    audio_.stopAll(0.1f, combatBuses());
    sound_.attach(*sim_, spectator_ ? 0 : human_, maps_[idx].file);
    fxConfigureEntityEffects(map);   // data-declared entity effects (SpectraFX)
    fxStartMatch();
    heardSelection_.clear();
    beginMapLoading();
    error_.clear();
    return true;
}

void GameClient::fitCamera() {
    if (planet()) { fitPlanetCamera(); return; }
    auto& g = mod().state(*sim_).grid;
    float3 c{g.w * 0.5f, 0, g.h * 0.5f};
    bool small = std::max(g.w, g.h) <= 48;
    if (!small) for (auto& o : scene_->objects) if (o.owner == human_ && rules_.types[o.type].structure) { c = o.pos; break; }
    cam_.target = {c.x, 0, c.z};
    cam_.pitch = 0.95f; cam_.yaw = 0;
    cam_.maxDistance = std::max(40.0f, float(std::max(g.w, g.h)) * 1.3f);
    const auto overhead = render::overheadCameraFrom(manifest_);
    cam_.designAspect = overhead.designAspect;
    const float viewportAspect = platform::windowHeight() > 0 ? platform::windowWidth() / platform::windowHeight() : 1.6f;
    cam_.distance = small ? std::max(g.w / cam_.projectionAspect(viewportAspect), float(g.h)) * 1.05f + 4 : 24.0f;
    render::applyOverheadCamera(overhead, cam_, float(platform::framebufferHeight())); // game.json "camera" (2D games)
    if (const char* e = std::getenv("AIVERSE_CAM")) { // testing (close-up screenshots): "x,z,distance[,pitchDeg[,yawDeg]]"
        float v[5] = {c.x, c.z, cam_.distance, cam_.pitch * 57.2958f, cam_.yaw * 57.2958f};
        int n = std::sscanf(e, "%f,%f,%f,%f,%f", &v[0], &v[1], &v[2], &v[3], &v[4]);
        if (n >= 2) { cam_.target = {v[0], 0, v[1]}; cam_.distance = v[2]; cam_.pitch = v[3] / 57.2958f; cam_.yaw = v[4] / 57.2958f; cam_.minDistance = std::min(cam_.minDistance, v[2]); }
    }
    if (hasStartCamera_) {   // host "Play from here"
        hasStartCamera_ = false;
        const float* v = startCamera_;
        cam_.target = {v[0], 0, v[1]}; cam_.distance = std::clamp(v[2], 2.0f, cam_.maxDistance);
        cam_.pitch = std::clamp(v[3], 10.0f, 89.0f) / 57.2958f; cam_.yaw = v[4] / 57.2958f;
        cam_.minDistance = std::min(cam_.minDistance, cam_.distance);
    }
    directControlConfigure();   // directly controlled heroes: follow camera on the own hero (ClientDirectControl.cpp)
}

} // namespace aiverse::client
