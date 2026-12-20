// Studio tool panels (World, Look, Logic, Publish groups of the legacy editor): which Workspace ops
// each HTML panel may run through studio.op, which of them only read, and the two panels that have
// no op of their own (Input actions file, Asset Audit scan). Everything here goes through the same
// ops the MCP agent uses, so edits are validated and undoable exactly like in the old editor.
#pragma once
#include "engine/data/Json.h"
#include "engine/platform/EnhancedInputFileIO.h"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <regex>
#include <set>
#include <string>
#include <vector>

namespace aiverse::studio {

struct StudioToolGroup { const char* panel; std::vector<const char*> ops; };

inline const std::vector<StudioToolGroup>& studioToolGroups() {
    static const std::vector<StudioToolGroup> groups = {
        {"building_generator", {"building_graph_diagnostics", "building_module_simulate", "building_module_list"}},
        {"simulation_profiler", {"time_series_preview", "scenario_timeline_preview"}},
        {"compute_profiler", {"studio_compute_profile"}},
        {"voice_chat", {"voice_get", "voice_set", "voice_simulate"}},
        {"video", {"video_list", "video_info", "video_preview", "video_frame", "video_codecs", "camera_list", "camera_grab", "clip_record", "clip_list"}},
        {"speech", {"speech_voices", "speech_preview", "speech_voice_set", "speech_lines", "speech_bake"}},
        {"sound_generator", {"audio_generate_providers", "audio_generate_preview", "audio_generate_sound", "audio_generate_music", "audio_generate_livepatch"}},
        {"device_telemetry", {"studio_device_telemetry"}},
        {"localization", {"i18n_status", "i18n_languages_add", "i18n_pending", "i18n_apply", "i18n_fonts", "i18n_fit_estimate", "i18n_fit_check"}},
        {"time_travel", {"timetravel_open", "timetravel_status", "timetravel_seek", "timetravel_state", "timetravel_commands", "timetravel_find_divergence",
                         "timetravel_trace_write", "timetravel_trace_compare", "timetravel_restore_check", "timetravel_close"}},
        {"splats", {"rules_list", "splat_list", "splat_info", "splat_preview", "splat_convert", "splat_proxy", "splat_light", "splat_place"}},
        {"pulse_profiler", {"pulse_summary", "pulse_hotspots", "pulse_situations", "pulse_frame", "pulse_compare", "pulse_experiment_report", "pulse_survey_report", "pulse_reproduction_report"}},
        {"feature_readiness", {"feature_readiness_get", "feature_readiness_query", "feature_readiness_status_get", "feature_readiness_refresh"}},
        {"terrain", {"terrain_ground_cover", "terrain_season_get", "terrain_season_set", "terraweave_photo_preview", "terraweave_photo_import", "terraweave_clipmap_get", "terraweave_clipmap_set", "map_info", "planet_info", "terrain_sculpt", "terraweave_sparse_paint", "terrain_level", "terrain_height", "terrain_heights", "terrain_paint",
                     "terraweave_meadow_get", "terraweave_meadow_set", "terrain_paint_material", "terrain_material", "terrain_layer_tiling", "terrain_detail", "heightmap_import", "heightmap_export"}},
        {"caverns", {"terraweave_caverns_paint","terraweave_caverns_pick"}},
        {"water", {"water_types", "water_network", "water_set", "water_delete", "water_shores", "water_bake", "nereid_water_state"}},
        {"roads", {"simulation_budget_plan", "road_types", "road_network", "road_add", "road_delete", "road_node_set", "road_edge_set", "road_split",
                   "road_toggle", "road_type_set", "road_stop_set", "road_driveway_set"}},
        {"tiles", {"tileset_list", "tile_info", "tiles_init", "tile_paint", "tiles_remove"}},
        {"fog", {"rules_get", "rules_merge", "rules_delete"}},
        {"generate", {"gen_presets", "map_generate", "map_generation_disable", "map_mirror", "map_resize", "map_validate", "map_ascii"}},
        {"postfx", {"view_postfx", "postfx_get", "postfx_physical_sky_get", "postfx_physical_sky_set", "postfx_compositor_set", "postfx_volumes_set", "postfx_catalog", "postfx_add", "postfx_set", "postfx_enable", "postfx_remove",
                    "postfx_preset", "postfx_estimate", "postfx_lut_neutral"}},
        {"effects", {"fx_list", "fx_templates", "fx_get", "fx_set", "fx_bind", "fx_delete"}},
        {"lightbake", {"lightbake_get", "lightbake_set", "lightbake_clear", "lightbake_atlas_preview"}},
        {"shader_graph", {"shader_graph_create","shader_graph_apply"}},
        {"ai_graph", {"ai_graph_list","ai_graph_get","ai_graph_validate","ai_graph_catalog","ai_graph_set","ai_graph_history_status","ai_graph_history_step","ai_policy_train","ai_model_list","ai_model_get","ai_model_validate","ai_model_set","strategic_campaign_state","strategic_campaign_apply"}},
        {"static_geometry", {"geometry_instances_list","geometry_strata_set"}},
        {"models", {"asset_list", "model_info", "material_techniques_get", "material_techniques_set", "geometry_catalog", "geometry_analyze", "strata_capabilities", "strata_model_analyze", "geometry_proxy_analyze", "geometry_proxy_bake", "geometry_proxy_lod"}},
        {"scripts", {"script_api", "script_list", "script_read", "script_write", "script_check"}},
        {"overlays", {"overlay_plan_preview", "overlay_placement_preview", "overlay_templates", "overlay_list", "overlay_get", "overlay_set", "overlay_delete", "overlay_preview"}},
        {"branding", {"branding_get", "branding_set", "splash_preview", "icons_preview", "object_deformation_preview", "sprite_deformation_preview", "ui_sprites_preview", "ui_sprites_create"}},
        {"fields", {"field_list", "field_get", "field_paint", "field_set_rules", "region_paint", "territory_paint"}},
        {"physis", {"physis_zone_group", "physis_zone", "physis_demo", "physis_get", "physis_validate", "physis_set"}},
        {"actor", {"actor_get", "actor_set", "lens_scene_get", "lens_camera_presets", "lens_scene_validate", "lens_scene_set", "lens_camera_set", "lens_camera_delete"}},
        {"raid", {"raid_info", "raid_set", "raid_point", "raid_run"}},
        {"haptics", {"haptics_get", "haptics_validate", "haptics_preview", "haptics_set"}},
        {"xr", {"xr_bindings", "xr_ar_recording_info", "xr_ar_recording_hit"}},
        {"liqua", {"liqua_presets", "liqua_list", "liqua_get", "liqua_set", "liqua_delete", "liqua_preview"}},
        {"lockstep", {"lockstep_project_get", "lockstep_project_set", "lockstep_replay_verify", "lockstep_desync_report", "lockstep_desync_diff"}},
        {"build", {"asset_license_check"}},
        {"online", {"online_project_get", "online_project_set", "online_server_config_set", "online_server_config_get", "online_rooms_get", "online_rooms_set", "online_fleet_status"}},
        {"mods", {"mods_policy_get", "mods_policy_set", "mods_resolve", "mods_preview_file", "mods_new", "mods_manifest_update"}},
        {"playtest", {"playtest_report_get", "playtest_run"}},   // agent playtest (docs/playtest.md)
        {"balance", {"balance_curve_catalog", "balance_curve_evaluate", "balance_curve_trial", "balance_curve_get", "balance_curve_preview", "balance_curve_set", "balance_curve_study", "balance_curve_experiment", "balance_stats", "balance_duel", "balance_matrix", "balance_batch", "match_run", "scenario_run", "rules_lint", "number_format_preview", "prestige_preview"}},
        {"fx_graph", {"fx_graph_list", "fx_graph_node_catalog", "fx_graph_get", "fx_graph_validate", "fx_graph_set", "fx_graph_edit",
                      "fx_graph_bake", "fx_graph_delete", "fx_graph_draft_list", "fx_graph_draft_get", "fx_graph_draft_set", "fx_graph_draft_publish", "fx_graph_preview", "fx_asset_check", "fx_replay_prepare", "fx_replay_status", "fx_replay_capture", "fx_checkpoint_timeline", "fx_checkpoint_file", "fx_replay_preset_list", "fx_replay_preset_get", "fx_replay_preset_save", "fx_replay_preset_check", "fx_replay_preset_relocate_preview", "fx_replay_preset_relocate_apply", "fx_replay_preset_portable_export", "fx_replay_preset_portable_preview", "fx_replay_preset_portable_apply", "fx_replay_package_list", "fx_replay_package_export", "fx_replay_package_preview", "fx_replay_package_apply"}},
        {"fx_functions", {"fx_gpu_list", "fx_gpu_read", "fx_gpu_validate", "fx_gpu_save", "fx_function_list", "fx_function_get", "fx_function_set", "fx_function_import", "fx_function_export", "fx_import_unity"}},
        {"modeling", {"anatomy_atlas_preview", "medical_viewer_preview", "modeling_inspector_preview", "modeling_preview", "modeling_catalog", "modeling_volume_texture_import", "modeling_list", "modeling_get", "modeling_create", "modeling_edit", "modeling_validate", "strata_capabilities", "strata_model_analyze", "modeling_apply", "modeling_build",
                      "modeling_duplicate", "modeling_lod", "modeling_export", "modeling_script", "modeling_live_packet", "modeling_pick", "modeling_gizmo", "modeling_sculpt", "modeling_undo", "modeling_redo", "modeling_describe", "modeling_curve", "modeling_snap", "modeling_place", "modeling_mirror", "modeling_joints", "modeling_joint_set", "modeling_joint_pose", "modeling_joint_clip", "modeling_joint_physics", "modeling_joint_sweep", "modeling_collision", "modeling_fracture", "modeling_generators", "modeling_generate", "modeling_variants", "modeling_texture_bake", "modeling_view", "modeling_reference", "modeling_outline", "modeling_graph_set", "modeling_graph_import", "modeling_graph_publish",
                      "texture_patterns", "texture_generate", "texture_graph_catalog", "texture_graph_image_asset", "texture_graph_list", "texture_graph_get", "texture_graph_validate", "texture_graph_set", "texture_graph_preview", "texture_graph_bake", "texture_graph_templates", "texture_graph_bake_set", "texture_graph_cache", "texture_graph_material_variant", "texture_graph_gpu_preview", "texture_graph_publications_get", "texture_graph_publication_finalize", "texture_graph_publication_quarantine", "texture_graph_quarantine_get", "texture_graph_quarantine_restore", "texture_graph_publication_resume"}},
        {"anim_assets", {"animation_model_info", "animation_root_motion_generate", "animation_ragdoll_generate", "animation_asset_list", "animation_avatar_suggest", "animation_avatar_validate", "modeling_list", "animation_get", "animation_asset_get", "animation_asset_save", "animation_generate", "animation_bake", "animation_sample"}},
        {"anim_graph", {"graph_catalog", "graph_list", "graph_get", "graph_node_catalog", "graph_validate", "graph_diagnostics", "graph_dependencies", "graph_property_schema", "graph_asset_dependencies", "graph_runtime_capabilities", "graph_runtime_probe", "graph_live_snapshot", "graph_live_watch", "graph_live_profile", "graph_gpu_profile", "graph_debug_session", "animation_graph_preview", "animation_graph_edit", "animation_graph_list", "animation_graph_get", "animation_graph_validate", "animation_graph_set", "animation_graph_apply",
                        "animation_montage_validate"}},
        {"anim_rig", {"animation_avatar_suggest", "animation_avatar_validate", "rig_auto_weights", "rig_edit", "animation_ragdoll_generate",
                      "animation_root_motion_generate"}},
        {"model_anim", {"model_info", "animation_editor", "animation_edit"}},
        // Motion Director (guided animation sequencer). Its ops exist only when the build has AIVERSE_MOTION_DIRECTOR;
        // without them studio.ops returns an empty list and Studio hides the panel.
        {"motion_director", {"motion_list", "motion_create", "motion_get", "motion_set", "motion_undo", "motion_redo", "motion_validate",
                             "motion_providers", "motion_sample", "motion_generate", "motion_retarget", "modeling_list"}},
        // Video mocap (MIMIC). Its ops exist only when the build has AIVERSE_VIDEO_MOCAP; without them the panel is hidden.
        // The panel also reads modeling_list / modeling_get / motion_list / motion_get, allowed through their own groups.
        {"video_mocap", {"mocap_estimators", "mocap_list", "mocap_import", "mocap_estimate", "mocap_get", "mocap_process", "mocap_solve",
                         "mocap_frame", "mocap_estimate_picture", "mocap_record_camera"}},
        {"snapshot_diff", {"game_file_read"}},
        {"project_data", {"game_file_read", "game_file_write"}},
        {"project", {"game_info", "set_manifest", "web_graphics"}},
        {"world_persistence", {"world_save_list", "world_save_status", "world_save_page", "world_save_backups",
            "world_save_pool_start", "world_save_pool_status", "world_save_pool_stop", "world_save_pool_restart",
            "world_save_create", "world_save_checkpoint", "world_save_retention_preview", "world_save_retention_apply", "world_save_fork",
            "world_job_start", "world_job_status", "world_job_cancel", "world_job_release",
            "world_simulation_lod_get", "world_simulation_lod_validate", "world_simulation_lod_set",
            "world_region_residency_get", "world_region_residency_validate", "world_region_residency_set"}},
        {"hierarchy", {"editor_select"}},
        {"project_import", {"port_scan", "port_report", "port_item", "port_resolve", "port_import"}},
        // Package catalog (AIVERSE-PACKAGES): search and install content into the open project.
        {"catalog", {"package_search", "package_info", "package_status", "package_add", "package_remove", "package_install"}},
        // TerraWeave Generator panel (landscape heightfield + Arbor forest recipe).
        {"terraweave_generator", {"map_info", "terraweave_preview", "terraweave_generate", "terraweave_forest_get",
                                  "terraweave_forest_set"}},
    };
    return groups;
}

inline const StudioToolGroup* studioToolGroup(const std::string& panel) {
    for (const auto& g : studioToolGroups()) if (panel == g.panel) return &g;
    return nullptr;
}

inline bool studioToolAllowed(const std::string& op) {
    for (const auto& g : studioToolGroups())
        for (const char* o : g.ops) if (op == o) return true;
    return false;
}

// Ops that never change the project or the map: the panel runs them without an undo step or a
// document refresh.
inline bool studioToolReadOnly(const std::string& op) {
    if (op=="asset_license_check") return true;
    if (op=="terraweave_photo_preview") return true;
    if(op=="balance_curve_study"||op=="balance_curve_evaluate"||op=="balance_curve_trial"||op=="balance_curve_catalog")return true;
    if(op=="animation_graph_edit"||op=="animation_graph_preview"||op=="animation_ragdoll_generate"||op=="animation_root_motion_generate")return true;
    if(op=="editor_select"||op=="ai_policy_train")return true;
    if(op=="motion_providers")return true;
    if(op=="mocap_estimators"||op=="mocap_frame"||op=="mocap_estimate_picture")return true; // video mocap: reads, nothing in undo history
    if (op == "xr_bindings" || op == "xr_ar_recording_info" || op == "xr_ar_recording_hit") return true;
    if(op=="i18n_pending"||op=="i18n_fonts")return true; // localization reads (i18n_status/_estimate/_check match the suffixes)
    if(op=="building_graph_diagnostics" || op=="view_postfx")return true;
    if(op=="building_module_simulate")return true; // headless sandbox, writes nothing
    if(op=="liqua_preview"||op=="liqua_presets")return true; // liqua: headless preview / preset table, no map change
    // This report writes the selected file. Override the generic _report read suffix.
    if(op=="lockstep_desync_report")return false;
    if(op=="lockstep_replay_verify"||op=="lockstep_desync_diff")return true; // lockstep: re-simulation / comparison, no project change
    if(op=="mods_resolve"||op=="mods_preview_file")return true; // player mods: resolution preview, writes nothing
    if(op.rfind("timetravel_",0)==0)return true; // time-travel debugger: replay re-simulation, traces/reports only, no map or project change
    if (op.starts_with("pulse_")) {
        const auto* group = studioToolGroup("pulse_profiler");
        return group && std::find(group->ops.begin(), group->ops.end(), op) != group->ops.end();
    }
    if (op == "feature_readiness_query" || op == "feature_readiness_refresh") return true; // engine report only, no project mutation
    if (op == "texture_graph_preview" || op == "texture_graph_image_asset" || op == "texture_graph_catalog" || op == "texture_graph_templates" || op == "texture_graph_cache") return true;
    if (op == "strata_capabilities" || op == "graph_diagnostics" || op == "graph_dependencies" || op == "graph_property_schema" || op == "graph_asset_dependencies" || op == "graph_runtime_capabilities" || op == "graph_runtime_probe" || op == "graph_live_snapshot" || op == "graph_live_watch" || op == "graph_live_profile" || op == "graph_gpu_profile" || op == "graph_debug_session") return true;
    if(op=="simulation_budget_plan"||op=="terraweave_caverns_pick"||op=="project_history_status")return true;
    if(op=="world_save_page"||op=="world_save_backups"||op=="world_save_retention_preview"||op=="world_job_status"||op=="world_simulation_lod_get"||op=="world_simulation_lod_validate"||op=="world_region_residency_get"||op=="world_region_residency_validate")return true;
    static const char* suffixes[] = {"_get", "_list", "_info", "_types", "_network", "_catalog", "_templates",
                                     "_presets", "_validate", "_ascii", "_estimate", "_api", "_read", "_check",
                                     "_preview", "_analyze", "_state", "_export", "_run", "_scan", "_report", "_sample",
                                     "_stats", "_duel", "_matrix", "_batch", "_suggest", "_patterns", "_item", "_lint",
                                     "_search", "_status"};
    for (const char* s : suffixes) {
        const std::string suf = s;
        if (op.size() > suf.size() && op.compare(op.size() - suf.size(), suf.size(), suf) == 0) return true;
    }
    return false;
}

// "terrain_paint_material" -> "Terrain paint material" (History label).
inline std::string studioToolLabel(const std::string& op) {
    std::string out = op;
    std::replace(out.begin(), out.end(), '_', ' ');
    if (!out.empty()) out[0] = char(std::toupper(static_cast<unsigned char>(out[0])));
    return out;
}

// ---- Input actions (input/actions.json, InputFlow asset) ----
inline Json studioInputNames() {
    namespace ec = platform::enhanced_config;
    Json out = Json::object(), keys = Json::array(), pad = Json::array(), axes = Json::array();
    for (size_t i = 1; i < ec::detail::kKeyNames.size(); ++i) keys.push(Json::string(ec::detail::kKeyNames[i]));
    for (const char* b : ec::detail::kPadButtons) pad.push(Json::string(b));
    for (const char* a : ec::detail::kPadAxes) axes.push(Json::string(a));
    out.set("keys", keys); out.set("padButtons", pad); out.set("padAxes", axes);
    Json xrButtons = Json::array(), xrAxes = Json::array();
    for (const char* b : ec::ei::kXrButtonNames) xrButtons.push(Json::string(b));
    for (const char* a : ec::ei::kXrAxisNames) xrAxes.push(Json::string(a));
    out.set("xrButtons", xrButtons); out.set("xrAxes", xrAxes);
    Json devices = Json::array();
    for (const auto d : {ec::ei::Device::Keyboard, ec::ei::Device::MouseButton, ec::ei::Device::MouseAxis, ec::ei::Device::MouseWheel,
                         ec::ei::Device::GamepadButton, ec::ei::Device::GamepadAxis, ec::ei::Device::Touch,
                         ec::ei::Device::Voice, ec::ei::Device::XrButton, ec::ei::Device::XrAxis})
        devices.push(Json::string(ec::detail::deviceName(d)));
    out.set("devices", devices);
    return out;
}

// ---- Asset Audit: quoted paths in data files that point at no file ----
struct StudioAuditRow { std::string source, reference; };
struct StudioAuditResult { std::vector<StudioAuditRow> rows; size_t scanned = 0; bool truncated = false; };

inline StudioAuditResult studioAssetAudit(const std::filesystem::path& project, const std::filesystem::path& engine) {
    namespace fs = std::filesystem;
    StudioAuditResult out;
    std::error_code ec;
    const fs::path root = fs::weakly_canonical(project, ec);
    if (ec) return out;
    static const std::set<std::string> known = {".png", ".jpg", ".jpeg", ".webp", ".bsp", ".gltf", ".glb", ".obj", ".fbx", ".lua", ".rml",
                                                ".rcss", ".wav", ".ogg", ".mp3", ".json", ".rtex", ".ktx2"};
    static const std::set<std::string> inspected = {".json", ".lua", ".rml", ".rcss"};
    const std::regex quoted(R"RE(["']([^"'\r\n]{3,240})["'])RE");
    // Engine-provided content (shared materials, UI theme, fonts) is resolved by the runtime too.
    std::vector<fs::path> engineRoots;
    if (!engine.empty()) { engineRoots.push_back(engine); engineRoots.push_back(engine / "engine" / "assets"); }
    for (fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end; it != end && !ec; it.increment(ec)) {
        const std::string name = it->path().filename().string();
        if (it->is_directory(ec)) {
            if (name == ".git" || name == "node_modules" || name == "build" || name == "Builds" || name == "dist" || name == ".aiverse-cache")
                it.disable_recursion_pending();
            continue;
        }
        if (!it->is_regular_file(ec) || !inspected.count(it->path().extension().string()) || it->file_size(ec) > 1024 * 1024) continue;
        if (++out.scanned > 3000) { out.truncated = true; break; }
        std::ifstream file(it->path(), std::ios::binary);
        if (!file) continue;
        const std::string content((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
        for (std::sregex_iterator match(content.begin(), content.end(), quoted), last; match != last; ++match) {
            const std::string path = (*match)[1].str();
            if (!known.count(fs::path(path).extension().string()) || path.find("://") != std::string::npos ||
                path.find("${") != std::string::npos || path.find('%') != std::string::npos)
                continue;
            const fs::path ref(path);
            if (ref.is_absolute() || path.find("..") != std::string::npos || path.find('\\') != std::string::npos) continue;
            if (fs::exists(root / ref, ec) || fs::exists(it->path().parent_path() / ref, ec)) continue;
            bool engineHas = false;
            for (const auto& e : engineRoots) if (fs::exists(e / ref, ec)) { engineHas = true; break; }
            if (engineHas) continue;
            out.rows.push_back({it->path().lexically_relative(root).generic_string(), path});
            if (out.rows.size() >= 1000) { out.truncated = true; return out; }
        }
    }
    return out;
}

} // namespace aiverse::studio
