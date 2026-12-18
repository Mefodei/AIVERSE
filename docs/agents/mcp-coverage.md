# MCP coverage contract for AIVERSE agents

Updated: 2026-11-23. Source of truth: `Workspace::ops()` in `apps/editor/core/Workspace.cpp`; `aiversemcp` exposes it via `tools/list`.

## Before any authoring task

1. Sync the required branch and **rebuild both** `aiversemcp` and the Studio host. An old server or editor can hide or reject new tools.
2. Call `tools/list`, then `mcp_registry`. The latter exposes `guiOnly` and exact input schemas. Use a prefix (e.g. `fx_graph_`) to inspect one family.
3. Never assume that a subsystem, editor window, skill, or C++ class has a corresponding MCP operation. Search the actual names. A returned tool name proves registration only; it does **not** prove that the corresponding feature is operational.
4. For a mutating operation, call `tools/call` on an isolated fixture. Verify changes using its read-back tool, save/reopen, Undo/Redo where applicable, and the matching CTest. GPU features need GPU evidence and an actual Studio visual check.
5. GUI-only commands require a running, compatible editor. Headless local fallback uses `Workspace::call` and may not have the GUI operation registered. Never treat fallback as a successful editor mutation.
6. Do not silently substitute a generic JSON patch for a domain API. Apply the same validation, edit history, persistence, cross-project and genre-neutral constraints as the native editor.
7. Every change must include a handoff under `docs/agent-handoffs/`: owner, branch/SHA, exact changed files, intended behavior, actual tests (distinguishing NOT RUN from PASS), known gaps and next step.

## Running the audit

```sh
cmake --build build --target aiversemcp
python3 tools/mcp/audit_registry.py build/aiversemcp --engine .
python3 tools/skills/audit.py --strict
```

`audit_registry.py` launches a real standalone MCP process with `--no-editor --port 0`, checks `initialize`, `tools/list`, and the `mcp_registry` call, comparing the reported names, counts and `guiOnly` metadata. Required families are a **minimum smoke baseline**. A passing result does not mean every engine feature is exposed or tested.

## Known coverage gaps / do not claim complete parity

- Generic attach/remove of arbitrary ECS components on document scene entities is not available from the current `scene_component_set` patch API; implement explicit validated operations rather than guessing JSON fields.
- HTML5 Studio is the only live editor host since 5.0; `docs/studio-html5-parity.md` tracks missing previews, visual workflows and unfinished GUI behaviors.
- The tools that only the removed ImGui editor served now run in the linked Studio; see "Tools ported from the ImGui editor to HTML5 Studio" below for the changed options.
- Compile-time optional operations (e.g. STRATA builder and battle networking), platform GPU dependencies, loaded project, and editor compatibility must be validated at runtime.
- `tools/list` describes the **local workspace** registry; GUI-only commands registered by a live editor are not necessarily in that list. Verify the editor transport and version explicitly.

## How to expose the next missing feature

- Prefer an operation in `apps/editor/core/<Subsystem>Ops.cpp` registered by `Workspace`, with tight JSON input schema, project-aware path validation, proper revisions, Undo/Redo and save semantics.
- Do not put a renderer- or platform-specific behavior in the generic MCP transport (`tools/mcp/main.cpp`); keep transport as JSON-RPC forwarding and the feature in its owning subsystem.
- Add a test that uses the **built** `aiversemcp` and calls the operation end to end; test error paths, no mutation on failure, read-back, and GUI integration if GUI-only.
- Update the family baseline in `tools/mcp/audit_registry.py`, the owning skill/doc, and a handoff. Record any unimplemented capability explicitly.

### Planetary forest linked-view acceptance (Stage 161D5d)

Registry baseline: five authored `planet_forest_*` operations plus four linked-only `studio_planet_*` operations. The registry audit must verify linked-only metadata and standalone refusal. On a real authenticated Studio link, get project identity from `game_info.dir` and map identity from `planet_forest_get`. Call `studio_planet_scene_get`, select the moon with `studio_planet_scene_body_set`, poll until activeBody matches, set a bounded camera and read back pose. Verify document revision/Undo depth unchanged; reject wrong project/map/revision/body, invalid camera data and active gesture. Start local Play of the saved map and check `studio_planet_forest_live` completed tick, matching body and physical/plant rows; stop Play and verify refusal. Repeat on both bodies with actual Metal Scene and inspect viewport. Source registration and policy fixture only; these native/linked checks have not been run.

## Tools ported from the ImGui editor to HTML5 Studio (2026-12-18, `studio/imgui-editor-removal`)

These GUI tools had only the ImGui editor as a live host. They are now served by the linked HTML5 Studio and
refused by standalone `aiversemcp` with "Requires an authenticated HTML5 Studio agent link" (`studioLinkOnly`
in `mcp_registry`; checked by `tools/mcp/audit_registry.py`, family `studio_editor_ports`). Logic stays with
its owners; the Studio host only routes.

| Tool | Studio host | Notes |
|---|---|---|
| `device_list` | any (core, headless) | Presets of `apps/editor/Devices.h`; optional `filter`. |
| `device_set` | Game window (`StudioGameDevice`) | `device`, `orientation`, `safeArea`; omitted keys keep the current value. |
| `play_units`, `play_command` | Game window match (`apps/editor/core/SimTools`) | Same JSON as before; `play_command` needs a controllable local match and goes through `Simulation::submit` like player input. Map `id` names resolve from the launched map. |
| `region_ownership_diagnostics` | Game window match | `available:false` with a reason without a match or region ownership. |
| `graph_live_owner_snapshot`, `graph_live_owner_profile`, `graph_live_owner_watch`, `graph_gpu_owner_profile` | Game window hosted client | Owner hooks behind `graph_live_snapshot`, `graph_live_profile`, `graph_live_watch`, `graph_gpu_profile`. MotionWeave instances and aggregate SpectraFX counters of the match; no shared SpectraFX preview instance to watch; GPU scopes cover the Game window device. |
| `view_lighting` | Lighting panel weather preview | `time`, `clouds`, `storm` 0..1, `off`. |
| `fx_preview` | Effects panel preview viewport | `effect`, `loop`, `moving`, `speed` 0.1..2, `quality`, `stop`. The ImGui options `x`, `y`, `z`, `scale`, `color`, `advance`, `freeze`, `pitch`, `distance` are refused. |
| `material_preview` | Materials panel GPU preview | Library `material` name; inline objects and `shape` are refused. |
| `shader_graph_preview`, `shader_graph_preview_status` | Shader Graph panel and its native preview | Saved `name` opens for editing; inline `graph` is previewed, not opened. Status reports the panel outcome, the previewed graph and the native GPU diagnostic. |
| `animation_assets_open` | Animation Assets panel | Opens the panel. |

The panel tools return a request number; the panel performs the action and reports through `editor_ui_state`
(`action`, `state`, or `error` when it refuses, for example with unsaved edits). Studio web tests:
`apps/studio-web/tests/uiAutomation.test.mjs`. Live Studio test: `tests/studio_plugins/editor_tool_ports.py`.
