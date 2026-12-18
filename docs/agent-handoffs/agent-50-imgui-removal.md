# agent-50-imgui-removal: remove the ImGui editor (5.0 theme 9)

Roadmap `studio/imgui-editor-removal` (target 5.0.0). Manifest `docs/features/imgui-editor-removal.json`.
Branch `agent-50-imgui-removal`, based on main 4f8862a3. Owner rule for this round: no push, no PR, no CI
run from the branch; CI runs once on main after MAIN integrates. The removal is a separate commit so MAIN
can include or drop it.

## Stage 1: inventory and plan (2026-12-18)

### What `apps/editor` contains

Measured with an include-closure scan over every tracked C++ file outside the ImGui UI (seed: CMake
sources of the `aiverse_editor` executable plus `apps/editor/windows/*`).

| Part | Files | Users |
|---|---|---|
| `apps/editor/core/` (241 files) | `aiverse_editor_core` static library: `Workspace`, `MapDoc`, every `*Ops.cpp`, project history, collab, NativeBuild, FileAssoc | `aiversemcp`, `aiverse_studio` and its tests, many CTest executables. Stays. |
| 26 shared files at `apps/editor/` top level | `AuthoredWaterQuery.h`, `AuthoringComponents.h`, `AuthoringWater.h`, `ClientHost.{h,cpp}`, `Devices.h`, `DocumentEntityIdentity.h`, `EditorEntityAdapter.h`, `EditorSceneNodes.h`, `EditorSelection.h`, `EditorSpeech{.h,.cpp,_mac.mm}`, `EditorTransformGizmo.h`, `EditorWorldEdit.h`, `Physis{Authoring,DiagnosticDemo,GizmoGeometry,LiveEdit,NaturePreview,RemoteEdit}.h`, `SceneRenderable.h`, `TerraWeave{ForestPreview,ForestTiles,PlacementMask,SparsePreview}.h` | Studio native host, core ops, `tests/editor/*`, PHYSIS and TerraWeave tests. Stay. |
| ImGui UI: 43 top-level files + `windows/` (57 files) + `animation/AnimationEditor.h` | `main.cpp`, `Editor.{h,cpp}`, `EditorShell`, `EditorTheme`, `EditorUtil.h`, `EditorWindow.h`, `EditorAgent`, `EditorPlayOps`, `EditorWorld`, `EditorFxOps`, `EditorClientPlay`, `EditorOpenFile`, `EditorProjects`, `EditorGameWizard`, `EditorMcpConnect`, `EditorNativeBuild`, `DetailsPanel`, `GameHud`, `EditorActor.cpp` (linked from `engine/actor/CMakeLists.txt`), `NatureGizmos.h`, `PhysisFieldEditor.h`, `PhysisSceneOverlay.h`, `ScriptHudDraw.h`, `ViewportGpuRetirement.h` and the other UI-only headers; 51 `AIVERSE_EDITOR_WINDOW` registrations | Only the `aiverse_editor` executable. No file outside the UI includes them except the archived, unbuilt `examples/experimental/genre-integration/source` snapshot. |
| `apps/editor/branding/` | `icon_1024.png`, `AppIcon.icns`, `AiverseEditor.ico`, `editor.rc` | `icon_1024.png` is used by `tests/tests_editor.cpp` and the file-association logo; art comes from `tools/branding/logo/make_logo.py`. Only `editor.rc` is an `aiverse_editor` build input. |

The `aiverse_editor` target is already opt-in: `AIVERSE_BUILD_EDITOR` defaults to OFF, and every
workflow, preset, release script and `aiversebuild` invocation passes OFF. Nothing in CI builds it.
`NativeBuild` already builds project-specific Studio (`aiverse_studio`), not the ImGui editor.

### References to the ImGui editor outside its sources

- CMake: the `aiverse_editor` block in `CMakeLists.txt` and the `if(TARGET aiverse_editor)` hooks for
  fx preview, dictation, i18n/ui, GameHud, open-file/project icons, hosted client play;
  `engine/actor/CMakeLists.txt` (`EditorActor.cpp`); the `AIVERSE_BUILD_EDITOR` option and its use in
  several `OR` conditions.
- Workflow path filters: `gpu-batching.yml`, `terraweave.yml`, `texture-rhi.yml`,
  `spectrafx-validation.yml`, `physis.yml` (shared headers, still valid), `enhanced-input.yml`,
  `prisma-final-validation.yml`, `studio-validation.yml` (`apps/editor/**`, still valid).
- `-DAIVERSE_BUILD_EDITOR=OFF` in about 30 workflows, `run-tests.sh`, `CMakePresets.json`,
  `tools/aiversebuild/main.cpp`, release and Studio verification scripts, Python test helpers and all
  nine READMEs. Kept working: passing OFF stays accepted after the removal.
- Tools: `tools/studio/migration_audit.py` (+ test) reads the `apps/editor/windows` inventory;
  `tools/numeric/numeric_mode_debt.json` lists five window sources; `tools/branding/logo/make_logo.py`.
- Manual capture scripts that drive a running ImGui editor over the agent link:
  `tools/editor/{alpine_beauty,alpine_cards,nereid_legacy_water_shots,prisma_waterline,terra_forest_perf,terra_horizon_shots}.py`,
  `tests/shader_graph/editor_smoke.py`, the non-Studio branch of `tests/modeling/mcp_preview.py`. None is a CTest case.
- Release index: `tools/release/publish_builds.py` still recognizes `aiverse_editor` in old packages; kept so
  older archives index correctly.
- Docs and skills: README (all nine languages: Agent window config, editor flag), `docs/breaking-changes-5.0.md`,
  `docs/migration-5.0*.md`, `docs/agents/editor-unification.md` and its AGENTS.md routing row,
  `docs/agents/mcp-coverage.md`, `docs/studio-html5-parity.md`, `third_party/fonts/README.md`,
  `engine/physis/AGENTS.md`, skills `aiverse-script-hud`, `aiverse-lens-native`, `aiverse-prisma`,
  `aiverse-spectrafx`, `aiverse-physis`, `aiverse-roads`, `aiverse-terraweave-caverns`, `aiverse-water`.
  Handoffs and evidence under `docs/agent-handoffs`, `docs/handoff*`, `docs/evidence` are historical
  records and are not rewritten.

### Parity checklist

- `docs/studio-html5-parity.md` § Window inventory: one row per legacy window (51). Its own header says
  inventory coverage does not establish workflow parity. Rows still name open Windows checks for:
  animation_graph (skinned playback), console, fog, materials (visual acceptance), rules (WebView2),
  studio_frame_capture, lens_cameras (runtime), Game window settings (runtime), Windows WebView
  interaction, physical Vulkan and native Unicode overlay text in general.
- `docs/devlog/systems.json` `studio-only-editor` is `in-progress`; `imgui-editor-removal` is
  `in-progress` with "Windows verification is pending".
- `docs/agent-handoffs/release-50-pr-integration.md`: "No ImGui removal or release until the missing
  workflows pass."

### MCP operations only the ImGui editor registered

GUI operations registered by the ImGui shell and windows with no registration by name in
`apps/studio-native` or `apps/studio-web/src`: `animation_assets_open`, `device_list`, `device_set`,
`fx_preview`, `graph_gpu_owner_profile`, `graph_live_owner_profile`, `graph_live_owner_snapshot`,
`graph_live_owner_watch`, `material_preview`, `play_command`, `play_units`,
`region_ownership_diagnostics`, `shader_graph_preview`, `shader_graph_preview_status`, `view_lighting`.
Core stubs exist for `device_*`, `play_*`, `region_ownership_diagnostics`, `graph_*_owner_*` and
`view_lighting` (listed by `aiversemcp`, refuse without a GUI host). After removal these tools have no
live implementation. The Studio panels cover the same workflows interactively; agent access needs Studio
registrations. This is a removal blocker for MCP parity, not for the build.

### Plan

1. Main CI: the Windows MSVC job on `main` already builds the Studio frontend; add `npm run test:web`
   so the Studio web suite runs on Windows (this commit).
2. Removal (separate commit): delete the ImGui UI files and `editor.rc`, the `aiverse_editor` target and
   its hooks; `AIVERSE_BUILD_EDITOR=ON` fails at configure with a pointer to Studio; keep `apps/editor/core`
   and the shared headers where they are. Moving them would rewrite include paths in about 300 files that
   other agents edit in parallel, and the layer checker does not cover `apps/`, so no move is needed.
   Update tools, docs, skills and READMEs.
3. Verify on Linux: configure with Studio and tests, build `aiverse_editor_core`, `aiversemcp`,
   `aiverse_studio`, the editor test executables; run the Studio web suite and focused CTest cases.

### Evidence for this stage

- Studio web suite on Linux x64 at 4f8862a3 (Node 22.23.5): `npm run test:web` in `apps/studio-web`,
  552 tests, 547 pass, 0 fail, 5 skipped.
- `python3 tools/agents/check_feature.py docs/features/imgui-editor-removal.json` after this stage.
- NOT RUN: any CI (owner rule), macOS (no Mac here), Windows.

Next: removal commit.

## Stage 2: port the 15 ImGui-only MCP tools to HTML5 Studio (2026-12-18)

Owner decision: port the tools first, then remove the editor. Commits on local branch `agent-50-port`
(pushed for the Mac runner as `wip/agent50-imgui`; no CI runs for `wip/*`):

| SHA | Content |
|---|---|
| `62451cb2211d6954c56671ce6ead6517fc450a11` | Port (code, web, tests, docs) |
| `38cad36caab4e908c54d0a2dfc5da0873f5d0456` | Removal (stage 3 below), separate so MAIN can drop it |
| `551a462e92a9006a7ec857b4c41a366d2ee1e033`, `54803418790efd184aa6fcbbf3eb3b3ee5cd523a` | Fixes to `tests/studio_plugins/editor_tool_ports.py` only; they apply with or without the removal |

The earlier local removal commit `02cff4b9` and handoff `2837a903` (branch `agent-50-imgui-removal`) are
superseded by this order; the removal content is the same apart from texts that now point to the Studio tools.

### Per-tool status

| Tool | Studio host and owner | Live macOS result |
|---|---|---|
| `device_list` | core op, `apps/editor/Devices.h` (headless, no link needed) | PASS (also standalone) |
| `device_set` | `StudioGameSurface` device frame (`StudioGameDevice`) | PASS: iPhone preset, portrait, then landscape keeps device and safe area; unknown device refused |
| `play_units` | Game window match, `SimTools::playUnitsJson` | PASS: 534 live objects, owner/type/limit filter, unknown type refused |
| `play_command` | Game window match, `SimTools::commandFromJson` -> `HostedClient::submitCommand` | PASS: `stop` at tick 4; refused after `play_stop` |
| `region_ownership_diagnostics` | `SimTools::regionOwnershipJson` on the match world | PASS: `available:false` before a match, answer with epoch during it |
| `graph_live_owner_snapshot` | `HostedClient` -> `GameClient::hostAnimationGraphSnapshot` / `hostParticleStats` | PASS: spectrafx aggregate counters, motionweave answer for a live entity |
| `graph_live_owner_profile` | `GameView::sharedAnimationProfile` through the hosted client | PASS (answered for a live entity) |
| `graph_live_owner_watch` | `graph_telemetry::Watch` in `StudioGameSurface`, captured each Game frame | PASS (status); spectrafx watch refused (no shared Studio preview instance) |
| `graph_gpu_owner_profile` | `graph_gpu_profile::Capture` around the Game window frame | PASS start/read/stop; 0 samples in the 1.5 s window on Metal (scope timing results not verified) |
| `view_lighting` | Lighting panel weather preview (`studio.lightingPreview`) | PASS: preview with values, out-of-range refused, off |
| `fx_preview` | Effects panel preview (`studio.effectFilePreview`) | PASS: plays, ImGui-only options refused, unknown effect refused, stop |
| `material_preview` | Materials panel GPU preview (`studio.materialPreview`) | PASS: library material shown, unknown refused |
| `shader_graph_preview` | Shader Graph panel and native preview (`studio.shaderGraphPreview`) | PASS: saved graph opened and previewed |
| `shader_graph_preview_status` | panel outcome + `shaderSurface_` diagnostic | PASS: `ready` after the preview |
| `animation_assets_open` | `editor_ui` to `anim_assets` | PASS |

Panel tools go through `editor_ui` with a new `action {tool, args}` that the panel performs itself
(`apps/studio-web/src/uiAutomation.ts`, `registerUiAction`); outcomes in `editor_ui_state`. No physical input
is synthesized; InputFlow ownership is unchanged. Changed options: `fx_preview` refuses `x`, `y`, `z`, `scale`,
`color`, `advance`, `freeze`, `pitch`, `distance`; `material_preview` refuses `shape` and inline materials;
inline `shader_graph_preview` graphs are previewed, not opened for editing. Agent history policy classifies
all new tools (`StudioAgentHistoryPolicy.h`).

### Evidence

- Linux x64 (this machine, Debug -O0 build tree): `aiversemcp` built; `tools/mcp/audit_registry.py`: 734 tools,
  all 38 families PASS incl. `studio_editor_ports` and `devices`, linked-only refusal, `device_list` headless (12
  iPhone presets), tools/list == mcp_registry. `tests/studio_plugins/editor_tool_ports.py` (standalone): PASS.
  Studio web suite 555 tests, 550 pass, 0 fail, 5 skipped; typecheck passed. Linking `aiverse_studio` on Linux
  was not finished (shared machine; the build was stopped by a session restart).
- macOS arm64 (owner's Mac Studio, Release, runner job at `38cad36c` and `54803418`): built `aiversemcp`,
  `aiverse_studio` (AiverseStudioHTML5.app) and `aiverse_studio_owner_history_tests`; registry audit same result;
  CTest `studio_editor_tool_ports` and `studio_owner_history` 2/2 passed; Studio web 555 tests, 550 pass, 0 fail,
  5 skipped; live `editor_tool_ports.py --studio` with the skirmish template: every line above PASS. Captures
  (`fx_preview`, `material_preview`, `shader_graph_preview`, `view_lighting`, `play`) stay on the Mac build volume,
  not committed.
- Static on the final tree: skill audit 0 errors, catalog check, runtime flags 0 problems, numeric debt ok,
  contracts 0 errors, README 9/0, layers OK, ECS zero findings, migration audit 0 ImGui files,
  `check_feature.py` 0 errors.
- NOT RUN: Mac quick gate, full CTest, Windows, Linux GTK live Studio.

## Stage 3: removal on top of the port (2026-12-18)

`38cad36caab4e908c54d0a2dfc5da0873f5d0456`: same deletions and doc updates as described in the stage 1 plan
(ImGui UI, `aiverse_editor` target and hooks, `editor.rc`, `EditorInfo.plist.in`, registries, READMEs, overview,
migration guides, breaking changes, skills), with texts pointing to the Studio-hosted tools. Built on macOS as
part of the evidence above (the tree has no `aiverse_editor`).

Integration notes for MAIN:
- The removal deletes paths named in `changed_paths` of 26 manifests; `docs/evidence/ecs-view-objects-645.json`
  names deleted files in its command. Strict readiness for those goes stale. `CMakeLists.txt` changes have the
  same effect broadly.
- `docs/features/fog-of-war-memory.json` loses the deleted `FogWindow.cpp` from its evidence (status unchanged).
- Conflict-prone: `CMakeLists.txt`, `ci.yml` (one line), `tools/flags/runtime_flags.json`,
  `docs/runtime-flags.md`, READMEs, `apps/studio-native/StudioHost.cpp`.
- Left as history: handoffs, evidence, QA logs, `docs/terrain/*`, old build recipes in area docs, the ownership
  table in `workflow-parallel.md`, the archived genre-integration example, `tools/release/publish_builds.py`.
- Roadmap `studio/imgui-editor-removal` stays `in-progress` until Windows parity is accepted.

### Windows checks that need a manual owner run (not covered by CI)

From `docs/studio-html5-parity.md`: WebView2 interaction and physical input in Hierarchy and Game; Rules panel
validation on WebView2; Console, Fog and Frame Capture desktop runs; Materials visual acceptance; Animation Graph
skinned playback; Actors & Cameras runtime; Game window settings runtime; physical Vulkan; native Unicode overlay
text. New with this branch: the live `editor_tool_ports.py --studio` run on Windows (WebView2) and Linux GTK.
The main CI run adds the Windows build, all Windows CTest cases, the Studio web suite step and the packaged Studio
launch.

Next: MAIN review and squash; after the main CI run record per-job results; owner runs the Windows checks above.
