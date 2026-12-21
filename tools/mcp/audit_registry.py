#!/usr/bin/env python3
"""Audit the actual built AIVERSE MCP tools/list, not just source-code mentions.

Usage: python3 tools/mcp/audit_registry.py /path/to/aiversemcp [--engine /path/to/AIVERSE]
This checks registration and the mcp_registry tool; it is not a GPU/runtime parity test.
Manifests declaring scoped Agent Bridge operations also require its pinned SDK in
this Python environment. The audit uses temporary sessions, never a project token.
"""
import argparse
import json
import subprocess
import sys
from pathlib import Path

# Stable, already-implemented families; expand this as new universal authoring areas land.
REQUIRED = {
    "ui_sprites": ("object_deformation_preview", "sprite_deformation_preview", "ui_sprites_preview", "ui_sprites_create"),
    "macro": ("macro_material_templates", "macro_surface_validate", "macro_surface_save", "texture_graph_get", "texture_graph_bake_set", "texture_graph_material_variant", "material_apply"),
    "core": ("open_game", "map_validate"),
    "actor_map": ("actor_get", "actor_set"),
    "transmute": ("transmute_get", "transmute_set"),
    "mechanics": ("mechanic_list", "mechanic_get", "mechanic_set"),
    "scene": ("scene_entity_list", "scene_component_set"),
    "camera": ("lens_scene_get", "lens_camera_set"),
    "animation": ("animation_graph_list", "animation_graph_set"),
    # Motion Director (4.1.0, CMake AIVERSE_MOTION_DIRECTOR, default ON); an OFF build fails this family by design.
    "motion_director": ("motion_list", "motion_create", "motion_get", "motion_set", "motion_validate", "motion_providers",
                        "motion_sample", "motion_generate", "motion_retarget"),
    "terrain": ("terrain_season_get", "terrain_season_set", "terraweave_photo_preview", "terraweave_photo_import", "terrain_sculpt", "terrain_material", "terraweave_meadow_get", "terraweave_meadow_set"),
    "planet_forest": ("planet_forest_get", "planet_forest_set", "planet_forest_plant", "planet_forest_move", "planet_forest_remove"),
    "lighting": ("light_list", "scene_light_create", "lightbake_get", "lightbake_set", "lightbake_bake", "lightbake_status"),
    "physis": ("physis_get", "physis_set"),
    "haptics": ("haptics_get", "haptics_validate", "haptics_set", "haptics_preview"),
    "neural": ("neural_model_list", "neural_model_info", "neural_run", "neural_benchmark", "neural_dataset_info"),
    "xr": ("xr_bindings", "xr_ar_recording_info", "xr_ar_recording_hit"),
    "lockstep": ("lockstep_project_get", "lockstep_project_set", "lockstep_replay_verify", "lockstep_desync_report", "lockstep_desync_diff"),
    "online": ("online_project_get", "online_project_set", "online_server_config_set", "online_server_config_get"),
    "mods": ("mods_policy_get", "mods_policy_set", "mods_resolve", "mods_preview_file", "mods_new", "mods_manifest_update"),
    "difficulty": ("balance_curve_catalog", "balance_curve_evaluate", "balance_curve_trial", "balance_curve_get", "balance_curve_preview", "balance_curve_set", "balance_curve_study", "balance_curve_experiment"),
    "playtest": ("playtest_run", "playtest_report_get"),
    "timetravel": ("timetravel_open", "timetravel_status", "timetravel_seek", "timetravel_state", "timetravel_commands", "timetravel_find_divergence",
                   "timetravel_trace_write", "timetravel_trace_compare", "timetravel_restore_check", "timetravel_close"),
    "liqua": ("liqua_presets", "liqua_list", "liqua_get", "liqua_set", "liqua_delete", "liqua_preview"),
    "spectrafx": ("fx_graph_list", "fx_graph_set"),
    "postfx": ("postfx_get",),
    "geometry": ("modeling_inspector_preview", "geometry_catalog", "strata_capabilities"),
    "human": ("human_schema", "human_create", "human_look_schema", "human_look_save", "human_look_get"),
    "building": ("building_graph_diagnostics", "building_list_styles", "building_generate", "bridge_generate", "building_module_simulate", "building_module_list"),
    "strategic_diplomacy": ("strategic_diplomacy", "strategic_load", "strategic_state", "strategic_order", "strategic_bots", "strategic_campaign_state", "strategic_campaign_apply"),
    "ai_graphs": ("ai_graph_list", "ai_graph_get", "ai_graph_validate", "ai_graph_catalog", "ai_graph_set", "ai_graph_history_status", "ai_graph_history_step", "ai_policy_train", "studio_runtime_ai_dataset", "ai_model_list", "ai_model_get", "ai_model_validate", "ai_model_set"),
    "graphs": ("graph_catalog", "graph_list", "graph_get", "graph_node_catalog", "graph_validate", "graph_edit", "graph_save", "graph_diagnostics", "graph_dependencies", "graph_property_schema", "graph_asset_dependencies", "graph_runtime_capabilities", "graph_runtime_probe", "graph_live_snapshot", "graph_live_watch", "graph_live_profile", "graph_gpu_profile", "graph_debug_session", "texture_graph_catalog", "texture_graph_list", "texture_graph_get", "texture_graph_validate", "texture_graph_set", "texture_graph_preview", "texture_graph_bake", "texture_graph_templates", "texture_graph_bake_set", "texture_graph_cache", "texture_graph_publications_get", "texture_graph_publication_finalize", "texture_graph_publication_quarantine", "texture_graph_quarantine_get", "texture_graph_quarantine_restore", "texture_graph_publication_resume", "texture_graph_material_variant", "texture_graph_gpu_preview"),
    "pulse": ("pulse_summary", "pulse_hotspots", "pulse_situations", "pulse_frame", "pulse_compare", "pulse_experiment_report", "pulse_survey_report", "pulse_reproduction_report"),
    "mcp": ("mcp_registry", "feature_readiness_get", "feature_readiness_query", "feature_readiness_status_get", "feature_readiness_refresh"),
    "simulation": ("simulation_budget_plan", "time_series_preview", "scenario_timeline_preview"),
    "studio_preview": ("studio_preview_session",),
    # Tools the removed ImGui editor served; the linked HTML5 Studio hosts them (refused standalone).
    "studio_editor_ports": ("play_units", "play_command", "region_ownership_diagnostics", "device_set",
                            "animation_assets_open", "fx_preview", "material_preview", "shader_graph_preview",
                            "shader_graph_preview_status", "view_lighting"),
    "devices": ("device_list",),
    "studio_planet_view": ("studio_planet_forest_live", "studio_planet_scene_get", "studio_planet_scene_body_set", "studio_planet_scene_camera_set"),
    "studio_assets": ("studio_asset_history", "studio_asset_catalog", "studio_asset_meta_patch",
                      "studio_asset_folder_create", "studio_asset_dependencies",
                      "studio_asset_recovery_storage", "studio_asset_trash_list",
                      "studio_asset_trash_restore_review", "studio_asset_trash_restore",
                      "studio_asset_delete", "studio_asset_recovery_quota_set",
                      "studio_asset_trash_cleanup_review", "studio_asset_move_preview",
                      "studio_asset_move_commit", "studio_agent_history_list",
                      "studio_agent_history_step", "studio_agent_batch_preview",
                      "studio_agent_batch_apply", "studio_history_capabilities",
                      "studio_owner_history", "studio_owner_history_step",
                      "studio_save_documents", "studio_asset_history_reset_review"),
}

# Exact server ownership, independent of both manifests and observed results.
# New names default to Workspace. An identically named tool on the wrong
# server must never satisfy a registration check.
BRIDGE_TOOLS = frozenset({
    "bridge_session", "bridge_create_pairing",
    "markup_list_feedback", "markup_wait_feedback", "markup_get_feedback",
    "markup_get_screenshot", "markup_history",
    "livepatch_propose", "livepatch_upload_module", "livepatch_list_results",
    "livepatch_record_project_patch", "livepatch_mark_project_patch",
    "livepatch_patch_state", "livepatch_get_relaunch", "livepatch_mark_relaunch",
    "livepatch_get_project_patch", "device_submit_feedback", "device_get_patch",
    "device_report_patch",
})


def bridge_registry():
    # The helper starts the actual SDK server with synthetic credentials and
    # verifies roles and session isolation before returning its tools/list.
    audit = Path(__file__).resolve().parents[1] / "agent_bridge" / "audit_markup.py"
    done = subprocess.run([sys.executable, "-B", str(audit), "--registry-json"],
                          capture_output=True, text=True, timeout=120, check=False)
    if done.returncode:
        raise ValueError("Bridge audit failed")
    names = json.loads(done.stdout)
    if (not isinstance(names, list) or not names or
            not all(isinstance(name, str) and name in BRIDGE_TOOLS for name in names) or
            len(names) != len(set(names))):
        raise ValueError("Bad Bridge registry")
    return set(names)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary")
    parser.add_argument("--engine")
    parser.add_argument("--feature-manifest", action="append", type=Path, default=[])
    parser.add_argument("--feature-dir", type=Path, help="Audit every manifest in this directory")
    args = parser.parse_args()
    features = {}
    paths = list(args.feature_manifest)
    if args.feature_dir is not None:
        if not args.feature_dir.is_dir():
            parser.error("feature directory does not exist")
        discovered = sorted(args.feature_dir.glob("*.json"))
        if not discovered:
            parser.error("feature directory contains no manifests")
        paths.extend(discovered)
    for path in paths:
        try:
            data = json.loads(path.read_text(encoding="utf-8"))
            ident = data["id"]
            if not isinstance(ident, str) or ident != path.stem:
                raise ValueError("feature id must match filename")
            names = data["integrations"]["mcp_tools"]
            if not isinstance(names, list) or not all(isinstance(n, str) and n.strip() for n in names) or len(set(names)) != len(names):
                raise ValueError("invalid or duplicate mcp_tools")
            status = data["checks"]["mcp"]["status"]
            if status not in ("pass", "fail", "not_run", "not_applicable"):
                raise ValueError("invalid MCP check status")
            if status == "pass" and not names:
                raise ValueError("MCP pass requires tool references")
            if ident in features:
                raise ValueError("duplicate feature id")
            features[ident] = (status, set(names))
        except (OSError, ValueError, KeyError, TypeError) as exc:
            parser.error(f"{path}: {exc}")
    cmd = [args.binary, "--no-editor", "--port", "0"]
    if args.engine:
        cmd += ["--engine", args.engine]
    requests = [
        {"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2024-11-05","capabilities":{},"clientInfo":{"name":"aiverse-audit","version":"1"}}},
        {"jsonrpc":"2.0","method":"notifications/initialized","params":{}},
        {"jsonrpc":"2.0","id":2,"method":"tools/list","params":{}},
        {"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"mcp_registry","arguments":{}}},
        *[{"jsonrpc":"2.0","id":100+i,"method":"tools/call","params":{"name":name,"arguments":{}}}
          for i,name in enumerate(REQUIRED["studio_assets"] + REQUIRED["studio_planet_view"] + REQUIRED["studio_preview"] + REQUIRED["studio_editor_ports"])],
        {"jsonrpc":"2.0","id":99,"method":"tools/call","params":{"name":"device_list","arguments":{"filter":"iphone"}}},
    ]
    try:
        done = subprocess.run(cmd, input="\n".join(map(json.dumps, requests))+"\n",
                              text=True, capture_output=True, timeout=30, check=False)
    except (OSError, subprocess.TimeoutExpired) as exc:
        print("ERROR: MCP executable failed:", exc, file=sys.stderr)
        return 2
    if done.returncode != 0:
        print("ERROR: MCP executable exited", done.returncode, done.stderr[-1000:], file=sys.stderr)
        return 2
    responses = {}
    for line in done.stdout.splitlines():
        try:
            msg = json.loads(line)
            if isinstance(msg, dict) and type(msg.get("id")) is int:
                if msg["id"] in responses:
                    print("ERROR: duplicate MCP response id", msg["id"], file=sys.stderr)
                    return 2
                responses[msg["id"]] = msg
        except ValueError:
            continue
    if not isinstance(responses.get(1, {}).get("result"), dict):
        print("ERROR: initialize failed", file=sys.stderr)
        return 2
    if not isinstance(responses.get(2, {}).get("result"), dict):
        print("ERROR: tools/list failed", done.stderr[-1000:], file=sys.stderr)
        return 2
    tools = responses[2]["result"].get("tools")
    if not isinstance(tools, list) or any(not isinstance(t, dict) or not isinstance(t.get("name"), str) or not t["name"] for t in tools):
        print("ERROR: malformed tools/list", file=sys.stderr)
        return 2
    listed = {t["name"] for t in tools}
    if len(listed) != len(tools) or responses[2]["result"].get("nextCursor"):
        print("ERROR: duplicate or incomplete tools/list", file=sys.stderr)
        return 2
    # Destructive recovery and arbitrary picker/file paths remain native only.
    forbidden = {"studio_asset_history_reset_apply", "studio_asset_trash_purge",
                 "studio_asset_trash_cleanup_apply", "studio_asset_import_preview"}
    if forbidden & listed:
        print("ERROR: native-only operations exposed:", sorted(forbidden & listed), file=sys.stderr)
        return 2
    missing = {group: [n for n in names if n not in listed]
               for group, names in REQUIRED.items()}
    missing = {k:v for k,v in missing.items() if v}
    print(f"registered={len(listed)}, required_families={len(REQUIRED)}")
    for group, names in REQUIRED.items():
        print(f"{'FAIL' if group in missing else 'PASS'} {group}: {', '.join(names)}")
    # This is a real tools/call smoke check, not merely static source matching.
    response = responses.get(3, {})
    result = response.get("result")
    if not isinstance(result, dict) or result.get("isError") or "error" in response:
        print("ERROR: mcp_registry tools/call failed", file=sys.stderr)
        return 2
    content = result.get("content")
    if not isinstance(content, list):
        print("ERROR: malformed MCP content", file=sys.stderr)
        return 2
    payload = None
    for item in content:
        if isinstance(item, dict) and item.get("type") == "text":
            try:
                payload = json.loads(item["text"])
                break
            except (ValueError, KeyError, TypeError):
                pass
    if not isinstance(payload, dict) or not isinstance(payload.get("tools"), list):
        print("ERROR: mcp_registry tools/call did not return a registry object", file=sys.stderr)
        return 2
    if any(not isinstance(t, dict) or not isinstance(t.get("name"), str) or not t["name"] for t in payload["tools"]):
        print("ERROR: malformed registry entry", file=sys.stderr)
        return 2
    registry = {t["name"]:t for t in payload["tools"]}
    if len(registry) != len(payload["tools"]):
        print("ERROR: duplicate registry names", file=sys.stderr)
        return 2
    if registry.keys() != listed or payload.get("count") != len(listed):
        print("ERROR: tools/list and mcp_registry disagree", file=sys.stderr)
        return 2
    if any(not isinstance(t.get("guiOnly"), bool) for t in registry.values()):
        print("ERROR: missing guiOnly metadata", file=sys.stderr)
        return 2
    for i,name in enumerate(REQUIRED["studio_assets"] + REQUIRED["studio_planet_view"] + REQUIRED["studio_preview"] + REQUIRED["studio_editor_ports"]):
        if not registry.get(name, {}).get("studioLinkOnly"):
            print("ERROR: missing Studio link restriction:", name, file=sys.stderr)
            return 2
        result = responses.get(100+i, {}).get("result", {})
        if not result.get("isError") or not any("Requires an authenticated HTML5 Studio agent link" in item.get("text","") for item in result.get("content",[])):
            print("ERROR: standalone Studio operation did not refuse:", name, file=sys.stderr)
            return 2
    print("PASS Studio linked-only metadata and standalone refusal")
    # device_list needs no editor host: the shared presets answer headless.
    devices = responses.get(99, {}).get("result", {})
    text = next((item.get("text", "") for item in devices.get("content", []) if item.get("type") == "text"), "")
    try:
        listed_devices = json.loads(text).get("devices", []) if text else []
    except ValueError:
        listed_devices = []
    if devices.get("isError") or registry.get("device_list", {}).get("studioLinkOnly") or not listed_devices or \
            any("iphone" not in (d.get("id", "") + d.get("name", "") + d.get("group", "")).lower() for d in listed_devices):
        print("ERROR: device_list did not answer headless with filtered presets", file=sys.stderr)
        return 2
    print(f"PASS device_list headless ({len(listed_devices)} iPhone presets)")
    print("PASS tools/list == mcp_registry (count, names, guiOnly metadata)")
    bridge = set()
    if any(names & BRIDGE_TOOLS for _, names in features.values()):
        if listed & BRIDGE_TOOLS:
            print("ERROR: Agent Bridge operation exposed by Workspace", file=sys.stderr)
            return 2
        try:
            bridge = bridge_registry()
        except (OSError, ValueError, subprocess.TimeoutExpired):
            # Avoid disclosing any private paths, protocol bodies or tokens.
            print("ERROR: Agent Bridge registry failed; check the pinned SDK and run "
                  "tools/agent_bridge/audit_markup.py", file=sys.stderr)
            return 2
        print(f"PASS Agent Bridge scoped registry ({len(bridge)} tools)")
    for ident, (status, names) in sorted(features.items()):
        scoped = names & BRIDGE_TOOLS
        workspace = names - scoped
        absent = sorted((workspace - listed) | (scoped - bridge))
        if absent:
            missing["feature:" + ident] = absent
        registration = ("missing" if absent else "registered") if names else (
            "not_applicable" if status == "not_applicable" else "undeclared")
        print("FEATURE", json.dumps({"id": ident, "declared_status": status,
                                     "registration": registration,
                                     "tools": sorted(names), "missing": absent,
                                     "workspace": sorted(workspace), "agent_bridge": sorted(scoped),
                                     "runtime_verification": "not_run"}, sort_keys=True))
    if missing:
        print("MISSING:", json.dumps(missing, sort_keys=True))
    print("NOTE: authoring and GPU validation still need dedicated per-system tests.")
    return 1 if missing else 0

if __name__ == "__main__":
    sys.exit(main())
