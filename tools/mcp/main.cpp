// aiversemcp — Model Context Protocol server (stdio) for building games with AIVERSE.
//
// Every tool is an editor operation (see apps/editor/core/Workspace.cpp). When the editor is
// running (or can be started) the call is forwarded to it over localhost, so the user watches the
// agent work live: the camera flies to each change, it is listed in the activity feed and can be
// undone. Without an editor the same operations run here directly on the project files.
//
// The server only touches game projects (any folder with game.json; templates in <engine>/templates). It never edits engine code.
//
//   aiversemcp [--engine DIR] [--game ID] [--port N] [--no-editor] [--editor PATH] [--focus]
//
// An editor the server starts opens without taking keyboard focus from the person at the computer
// (AIVERSE_NO_FOCUS=1, engine/platform/WindowPresence.h; inherited by the games it runs). --focus, or
// AIVERSE_NO_FOCUS=0 in the server's environment, starts it as a normal foreground app.
//
// Claude Code:   claude mcp add aiverse -- /path/to/aiversemcp --engine /path/to/AIVERSE
// Claude Desktop (claude_desktop_config.json):
//   {"mcpServers": {"aiverse": {"command": "/path/to/aiversemcp", "args": ["--engine", "/path/to/AIVERSE"]}}}
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>
#include <thread>
#if !defined(_WIN32)
#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
extern char** environ;
#endif

#include "apps/editor/core/Net.h"
#include "engine/platform/WindowPresence.h"
#include "apps/editor/core/Workspace.h"
#include "apps/editor/core/ProjectFile.h"
#include "engine/core/ApiVersion.h"
#if defined(AIVERSE_MCP_ASSET_HISTORY)
#include "AiGraphHistory.h"
#endif
#include "engine/platform/EngineDir.h"

#ifndef AIVERSE_SOURCE_DIR
#define AIVERSE_SOURCE_DIR "."
#endif

namespace fs = std::filesystem;
using namespace aiverse;
using namespace aiverse::editor;

namespace {

struct Options {
    std::string engine = AIVERSE_SOURCE_DIR, game, editorPath;
    int port = net::kDefaultPort;
    bool noEditor = false;
    bool focus = false;   // --focus: the started editor may take keyboard focus
};

// Agents start the editor while the person keeps working: no focus unless asked (an explicit
// AIVERSE_NO_FOCUS in the environment wins). Children inherit the process environment.
void preferNoFocus(const Options& o) {
    if (o.focus || std::getenv(platform::kNoFocusEnv)) return;
#if defined(_WIN32)
    _putenv_s(platform::kNoFocusEnv, "1");
#else
    setenv(platform::kNoFocusEnv, "1", 0);
#endif
}

std::string findEditor(const Options& o, const std::string& self) {
    if (!o.editorPath.empty()) return o.editorPath;
    const fs::path directory(self);
    std::vector<fs::path> roots{directory, directory / "apps/studio-native"};
    const fs::path config = directory.filename();
    if (config == "Release" || config == "Debug" || config == "RelWithDebInfo" || config == "MinSizeRel")
        roots.push_back(directory.parent_path() / "apps/studio-native" / config);
#if defined(__APPLE__) || defined(_WIN32)
#ifdef __APPLE__
    const fs::path studio = "AiverseStudioHTML5.app/Contents/MacOS/AiverseStudioHTML5";
    // The MCP bundled inside the app is beside its executable.
    std::error_code ec;
    if (fs::is_regular_file(directory / "AiverseStudioHTML5", ec))
        return (directory / "AiverseStudioHTML5").string();
#else
    const fs::path studio = "AiverseStudio.exe";
#endif
    for (const char* build : {"Release", "RelWithDebInfo", "Debug", "MinSizeRel"})
        roots.push_back(directory / "apps/studio-native" / build);
#else
    const fs::path studio = "AiverseStudio";
#endif
    for (const auto& root : roots) {
        std::error_code error;
        const auto candidate = root / studio;
        if (fs::is_regular_file(candidate, error)) return candidate.string();
    }
    return {};
}

std::string findTool(const std::string& self, const char* name) {
    for (fs::path c : {fs::path(self) / name, fs::path(self) / (std::string(name) + ".exe")}) {
        std::error_code ec;
        if (fs::exists(c, ec)) return c.string();
    }
    return name;
}

bool startEditor(std::vector<std::string> args) {
#if defined(_WIN32)
    std::wstring command;
    for (const auto& arg : args) {
        const auto value = fs::path(std::u8string(arg.begin(), arg.end())).wstring();
        // These arguments are file names, option names and a port. Quotes cannot occur in Windows paths.
        if (value.find(L'"') != std::wstring::npos) return false;
        if (!command.empty()) command += L' ';
        command += L'"' + value;
        const auto last = value.find_last_not_of(L'\\');
        command.append(last == std::wstring::npos ? value.size() : value.size()-last-1, L'\\');
        command += L'"';
    }
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(nullptr, command.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &process)) return false;
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return true;
#else
    std::vector<char*> argv;
    for (auto& arg : args) argv.push_back(arg.data());
    argv.push_back(nullptr);
    posix_spawn_file_actions_t io;
    if (posix_spawn_file_actions_init(&io)) return false;
    pid_t child;
    const bool started = !posix_spawn_file_actions_addopen(&io, 0, "/dev/null", O_RDONLY, 0) &&
        !posix_spawn_file_actions_addopen(&io, 1, "/dev/null", O_WRONLY, 0) &&
        !posix_spawn_file_actions_adddup2(&io, 1, 2) &&
        !posix_spawnp(&child, argv[0], &io, nullptr, argv.data(), environ);
    posix_spawn_file_actions_destroy(&io);
    if (started) std::thread([child] { while (waitpid(child, nullptr, 0) < 0 && errno == EINTR) {} }).detach();
    return started;
#endif
}

// Connection to the editor. Reconnects lazily; launches the editor once if allowed.
class EditorLink {
public:
    EditorLink(Options o, std::string self, std::string projectDir) : projectDir_(std::move(projectDir)), opt_(std::move(o)), self_(std::move(self)) {}
    // Connect and authenticate (agent-link protocol 2, docs/mcp-agent-link.md): the editor
    // accepts tool calls only after {"method":"hello","token":...} with the token it wrote to
    // net::agentTokenPath(port). The token is re-read on every connect (a restarted editor
    // publishes a new one).
    bool connectAndHello() {
        if (!cli_.connect(opt_.port)) return false;
        std::string token;
        for (int i = 0; i < 20 && !net::readAgentToken(opt_.port, token); ++i)   // written right after listen()
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        if (token.empty()) {
            lastError_ = "no agent-link token at " + net::agentTokenPath(opt_.port).string();
            cli_.close();
            return false;
        }
        Json hello = Json::object();
        hello.set("id", Json::number(int64_t(++seq_)));
        hello.set("method", Json::string("hello"));
        hello.set("token", Json::string(token));
        if (!cli_.send(hello.dump(-1))) return false;
        std::string line;
        while (cli_.recv(line, 5000)) {
            Json resp;
            try { resp = Json::parse(line); } catch (...) { break; }
            if (resp["id"].integer() != int64_t(seq_)) continue;
            if (resp["result"].getBool("ok")) { lastError_.clear(); return true; }
            lastError_ = resp["result"].getStr("error", "agent link refused");
            break;
        }
        cli_.close();
        return false;
    }
    bool ensure() {
        if (cli_.connected()) return true;
        if (connectAndHello()) return true;
        if (opt_.noEditor || launched_) return false;
        launched_ = true;
        std::string ed = findEditor(opt_, self_);
        if (ed.empty()) return false;
        std::vector<std::string> args{ed, "--listen", std::to_string(opt_.port)};
        const auto executable = fs::path(ed).filename();
        if (executable == "AiverseStudioHTML5" || executable == "AiverseStudio" || executable == "AiverseStudio.exe") {
            if (!opt_.game.empty()) {
                if (projectDir_.empty()) return false;
                args.insert(args.end(), {"--project", projectDir_});
            }
            // Also as an argument: the environment does not survive every launch path (macOS LaunchServices).
            const char* env = std::getenv(platform::kNoFocusEnv);
            if (!opt_.focus && !(env && std::string(env) == "0")) args.push_back("--no-focus");
        } else {
            args.insert(args.end(), {"--engine", opt_.engine});
            if (!opt_.game.empty()) args.insert(args.end(), {"--game", opt_.game});
        }
        preferNoFocus(opt_);
        if (!startEditor(std::move(args))) return false;
        for (int i = 0; i < 100; ++i) {          // up to 10 s for the window to come up
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            if (connectAndHello()) return true;
        }
        return false;
    }
    const std::string& lastError() const { return lastError_; }
    // Returns false if the editor is gone (caller falls back to the local workspace).
    bool request(const std::string& method, const Json& params, Json& result) {
        if (!ensure()) return false;
        Json req = Json::object();
        req.set("id", Json::number(int64_t(++seq_)));
        req.set("method", Json::string(method));
        req.set("params", params);
        if (!cli_.send(req.dump(-1))) return false;
        std::string line;
        // builds and matches can take a while; the editor answers when the op is done
        while (cli_.recv(line, 600000)) {
            Json resp;
            try { resp = Json::parse(line); } catch (...) { break; }
            if (resp["id"].integer() != int64_t(seq_)) continue;
            result = resp["result"];
            return true;
        }
        cli_.close();
        return false;
    }
    bool connected() const { return cli_.connected(); }

private:
    std::string projectDir_;
    Options opt_;
    std::string self_;
    net::LineClient cli_;
    std::string lastError_;
    bool launched_ = false;
    uint64_t seq_ = 0;
};

void reply(const Json& id, Json result) {
    Json r = Json::object();
    r.set("jsonrpc", Json::string("2.0"));
    r.set("id", id);
    r.set("result", std::move(result));
    std::cout << r.dump(-1) << "\n" << std::flush;
}
void replyError(const Json& id, int code, const std::string& msg) {
    Json r = Json::object(), e = Json::object();
    r.set("jsonrpc", Json::string("2.0"));
    r.set("id", id);
    e.set("code", Json::number(int64_t(code)));
    e.set("message", Json::string(msg));
    r.set("error", e);
    std::cout << r.dump(-1) << "\n" << std::flush;
}

// Tool result -> MCP content. Screenshots come back as images the model can look at.
Json toContent(const std::string& name,const Json& result) {
    Json content = Json::array();
    // These status documents include the preview's error string even on a successful read.
    const bool editorStatus=(name=="animation_editor_status" || name=="rig_editor_status") && result["ready"].type()==Json::Type::Bool;
    // SpectraFX commands also return this status. Keep nonempty command errors visible.
    const bool previewStatus = name == "fx_graph_preview" && result["ready"].type() == Json::Type::Bool &&
                               result["error"].isString() && result.getStr("error").empty();
    const bool isError=result.has("error") && !editorStatus && !previewStatus;
    if (result.has("png_base64")) {
        Json img = Json::object();
        img.set("type", Json::string("image"));
        img.set("data", result["png_base64"]);
        img.set("mimeType", Json::string("image/png"));
        content.push(img);
        Json rest = result;
        rest.erase("png_base64");
        Json t = Json::object();
        t.set("type", Json::string("text"));
        t.set("text", Json::string(rest.dump()));
        content.push(t);
    } else {
        Json t = Json::object();
        t.set("type", Json::string("text"));
        // big texts (schema, ascii maps, logs) read better unescaped
        if (result.has("text") && result.size() == 1) t.set("text", result["text"]);
        else t.set("text", Json::string(result.dump()));
        content.push(t);
    }
    Json out = Json::object();
    out.set("content", content);
    if (isError) out.set("isError", Json::fromBool(true));
    return out;
}

const char* kInstructions =
    "Tools to build real-time strategy games with AIVERSE: a game is data (game.json, rules.json, maps). "
    "STRATA virtual geometry: strata_capabilities reports compiled authoring support; strata_model_analyze {model: project-relative path} builds read-only CPU staging, not GPU acceptance. "
    "Projects live anywhere on disk; the engine ships templates (sample games). "
    "Workflow: list_projects (recent projects + templates) / create_project {name, template, location} / open_game {game: folder} -> read rules_schema (the data format reference) -> rules_list / rules_get -> "
    "edit rules with rules_set / rules_merge (keep rules small: shared values in an \"abstract\": true base that entries \"extends\", "
    "levels only with what changes; big games split rules.json with \"include\": [\"rules/units.json\", ...], the rules ops save each "
    "entry back to its file; docs/game-format.md 'Splitting rules.json') -> build maps (map_new, terrain_paint, terrain_level, field_paint, region_paint, "
    "entity_place, player_set, map_set for waves/triggers/areas/victory) -> map_validate -> match_run (bots, balance check) -> "
    "map_save {addToGame:true} -> view_screenshot to look at it -> build_start for a platform. "
    "map_ascii gives a quick text picture of a map. 2D tile games: tileset_list, tiles_init, tile_paint. Dungeon / territory "
    "games: terrain_paint with the game's map characters, territory_paint. Relief: terrain_sculpt (sub-cell detail, erode, stamp), terrain_detail, terrain_paint_material, terrain_heights, "
    "terrain_material, heightmap_import / heightmap_export. Other data files (lang/*.json, audio.json, "
    "tilesets, fx, ui/*.rml): game_file_read / game_file_write; models, textures, sounds: asset_import. "
    "Balancing: balance_stats (numbers side by side: DPS per armor, value per cost) -> balance_duel / balance_matrix "
    "(arena fights at equal cost: who counters whom) -> rules_set to adjust -> balance_batch (many bot matches: win rate per "
    "slot and faction, match length, what never gets built; 'mirror' separates map side from faction). "
    "Online battles (direct-control PvP / PvE): battle_net_simulate {profile: bad, tickRate, rollbackWindow} checks network "
    "settings on a simulated mobile link (docs/battle-net.md). "
    "Phones: device_list {filter} (iPhone, iPad, Pixel, Galaxy, Redmi, desktops: sizes, safe areas, cut-outs) -> "
    "device_set {device, orientation, safeArea: true} -> view_screenshot {window: game}. "
    "The game's own screens (main menu, levels, shop, profile, settings, popups; RmlUi + Lua): ui_api -> ui_screen_create "
    "{name, template} -> game_file_write ui/screens/<name>.rml -> ui_validate -> ui_preview {screen, device}. "
    "To test a mechanic by playing: play_start, play_units, play_command (any player command, e.g. surrender, dig, ability), play_status. "
    "Studio UI checks run in the background without taking focus: editor_windows -> editor_ui {panel, view, model, choose:[{label,value}]} "
    "(opens a panel or dock tab, presses a view such as Graph / Workbench, picks dropdown options) -> editor_ui_state until done -> "
    "view_screenshot. Never bring Studio to the front for a check. "
    "Mechanics the data blocks can't express: Lua scripts - script_api (reference) -> script_write {path: scripts/x.lua, register: true} "
    "-> script_check (compile + short bot match, errors with file:line); simulation scripts use integers and fx() numbers, no floats. "
    "Import projects: port_scan {path}, port_import {path,out,scale?}, port_report, port_item {id}. For missing mechanics use rules_schema, "
    "then Lua, then native modules. Verify scenario_run/bot matches and source screenshots; port_resolve {id,how,reason} records verified work. "
    "Visual effects: fx_templates (explosion, fire, smoke, magic, weather, ...) or fx_import_unity {source: a Unity .prefab / folder} "
    "to make the same effect as a Unity one, tune with fx_get / fx_set, look with fx_preview {effect, loop} in the linked Studio + view_screenshot, "
    "attach to events with fx_bind (died, hit, attack, ability, spawned per type / weapon / ability). "
    "LENS cameras: lens_scene_get -> lens_scene_validate -> lens_camera_set / lens_scene_set / lens_camera_delete; "
    "lens_camera_presets lists camera presets for game.json camera, topDown.camera, camera.chase / firstPerson and a camera's follow block. "
    "Writes require expectedRevision (the revision from the last lens_scene_get; expectedScene is still accepted) and save immediately without undo; Reload the native LENS window afterward. "
    "Look of the game: own meshes / textures via asset_import, then the type's \"view\" block with rules_merge "
    "(model, materials overrides per material name, team colour, clips: docs/models.md; model_info lists nodes, clips, materials); "
    "custom materials: texture_generate (bricks, metal panels, wood, camo, scales, ... + normal maps, team masks) -> material_set "
    "(shared library materials.json) -> material_apply {type, material, target | node} -> material_preview + view_screenshot; "
    "MACRO material authoring: macro_material_templates returns editable graph and metric profile per starter. "
    "Edit or compose a graph, check macro_surface_validate for surfaceRay or bakedOnly, then macro_surface_save with a new name or original expected document. Bake via texture_graph_bake_set with a fresh textureName. "
    "Create a texture_graph_material_variant with macroSurface=true and an existing base, then material_apply and material_get. "
    "See skills/visuals/aiverse-macro/SKILL.md for the full workflow. "
    "lighting: lighting_set (sun, sky, day/night, presets), light_add / light_update (point lights on the map); "
    "PHYSIS map authoring: physis_get -> physis_validate -> physis_set with expectedRevision from physis_get; "
    "these edit map configuration only, not live simulation or visual fog. "
    "fog of war: rules_merge {path: \"fogOfWar\"} (mode, colour, style, softness, grid, lineOfSight for 3D visibility by heights, "
    "vision.blocks on wall types, delivery.blocksVision on smoke skills); look presets fog_presets / fog_preset "
    "(classic, memory, clouds, paper, tactical, pixel), optional fog memory (ghosts of last seen objects, orders on them) fog_memory; optional 3D fog layer fog_volume; "
    "Scene entities/components: scene_entity_list -> scene_entity_get -> scene_component_set. "
    "Lights: scene_light_create/delete with persistent entityId; configure GI/Luma with scene_render_lighting_get/set. "
    "Read engine skills/editor/aiverse-scene-entities/SKILL.md and skills/visuals/aiverse-lighting/SKILL.md; "
    "map_save persists requested edits. Other legacy scene IDs remain provisional. "
    "post effects (bloom, colour grading, LUT, vignette, tilt-shift, ...): postfx_catalog -> postfx_preset / postfx_add; their answers carry "
    "'warnings' with ms per frame for heavy effects (bloom, fxaa, sunShafts) - pass them on to the user; view_postfx {quality: low} + view_screenshot "
    "shows what weak phones get; "
    "game UI: ui_contract (documents, data bindings, events) -> game_file_write ui/hud.rml, ui/skin.rcss ... (the game's ui/ overrides the engine's). "
    "Map edits appear live in the editor with undo. Project-file tools describe their own save and reload behavior. "
    "You can only change game projects, never the engine.";

} // namespace

int main(int argc, char** argv) {
    Options opt;
    // without --engine: the source tree it was built from, or a packaged engine next to the executable
    // (AIVERSE/bin/aiversemcp of a builds-branch zip), the same lookup as the editor and aiversebuild
    opt.engine = aiverse::platform::resolveEngineDir(AIVERSE_SOURCE_DIR, argc > 0 ? argv[0] : nullptr);
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--engine" && i + 1 < argc) opt.engine = argv[++i];
        else if (a == "--game" && i + 1 < argc) opt.game = argv[++i];
        else if (a == "--port" && i + 1 < argc) opt.port = std::atoi(argv[++i]);
        else if (a == "--editor" && i + 1 < argc) opt.editorPath = argv[++i];
        else if (a == "--no-editor") opt.noEditor = true;
        else if (a == "--focus") opt.focus = true;
    }
    std::error_code ec;
    opt.engine = fs::weakly_canonical(opt.engine, ec).string();
    const std::string self = platform::hostExecutablePath(argv[0]).parent_path().string();

    Workspace local;                      // used when no editor is reachable
#if defined(AIVERSE_MCP_ASSET_HISTORY)
    installMcpAiGraphHistory(local);
#endif
    local.engineDir = opt.engine;
    aiverse::editor::setEditorLanguage(opt.engine + "/engine/assets/lang");
    local.buildTool = findTool(self, "aiversebuild");
    for (fs::path c : {fs::path(self) / "AiverseGame", fs::path(self) / "AiverseGame.exe", fs::path(self) / "AiverseGame.app/Contents/MacOS/AiverseGame",
                       fs::path(self) / "Release/AiverseGame.exe", fs::path(self) / "aiverse_client"}) {   // ui_preview renders screens with the client
        std::error_code ec2;
        if (fs::exists(c, ec2)) { local.gameExe = c.string(); break; }
    }
    if (!opt.game.empty()) { std::string err; local.openGame(opt.game, &err, Workspace::DescriptorPolicy::DeferUntilMigration); }
    EditorLink link(opt, self, local.project.dir);

    std::string line;
    while (std::getline(std::cin, line)) {
        if (line.empty() || line == "\r") continue;
        Json msg;
        try { msg = Json::parse(line); } catch (const std::exception& e) { replyError(Json(), -32700, e.what()); continue; }
        const std::string method = msg.getStr("method");
        const Json& id = msg["id"];
        const bool isRequest = msg.has("id");
        try {
            if (method == "initialize") {
                Json r = Json::object(), caps = Json::object(), info = Json::object();
                r.set("protocolVersion", Json::string(msg["params"].getStr("protocolVersion", "2025-06-18")));
                caps.set("tools", Json::object());
                r.set("capabilities", caps);
                info.set("name", Json::string("aiverse"));
                info.set("version", Json::string(aiverse::editor::engineVersion()));
                info.set("apiVersion", Json::string(aiverse::kApiVersionString));   // build/api-version-policy
                r.set("serverInfo", info);
                r.set("instructions", Json::string(kInstructions));
                reply(id, r);
            } else if (method == "tools/list") {
                Json r = Json::object();
                r.set("tools", local.toolList()); // same registry as the editor: the list never changes mid-session
                reply(id, r);
            } else if (method == "tools/call") {
                const std::string name = msg["params"].getStr("name");
                const Json& args = msg["params"]["arguments"];
                Json result;
                Json fwd = Json::object();
                fwd.set("name", Json::string(name));
                fwd.set("arguments", args.isObject() ? args : Json::object());
                bool viaEditor = link.request("call", fwd, result);
                if (!viaEditor && !link.lastError().empty())
                    std::fprintf(stderr, "aiversemcp: editor link: %s\n", link.lastError().c_str());
                if (!viaEditor) result = local.call(name, args, "agent");
                reply(id, toContent(name,result));
            } else if (method == "ping") {
                reply(id, Json::object());
            } else if (isRequest) {
                replyError(id, -32601, "method not found: " + method);
            }
            // notifications (initialized, cancelled...) need no answer
        } catch (const std::exception& e) {
            if (isRequest) replyError(id, -32603, e.what());
        }
    }
    return 0;
}
