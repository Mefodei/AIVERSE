# Breaking changes in 5.0

[Migration guide](migration-5.0.md) · [Переход с 4.x](migration-5.0.ru.md)

5.0 breaks compatibility once (plan: [release-5.0-plan.md](release-5.0-plan.md), rules:
[api-versioning.md](api-versioning.md)). This list grows with every 5.0 stage; each line says what to do. Run
`aiversebuild --project <dir> --migrate --dry-run` first: it lists the automatic edits for your project.

| Change | What to do | Automatic | Stage |
|---|---|---|---|
| Project file `"format"` is the API major: 5 (was 1) | run `aiversebuild --migrate` (or MCP `project_migrate`) | yes | P0 |
| Old map or rules block `royale`, nested `actor.royale` and `actor.mode` value `battleRoyale` | use `lastStanding` | yes | The 4.x import boundary accepts the old names before review. |
| Removed CMake aliases `aiverse_fps`, `AIVERSE::fps`, `AIVERSE::fps_bots`, `AIVERSE::lib_battle_royale` | use the [current target names](api-versioning.md#project-migration) | yes for literal links | L1 |
| Removed Vulkan pass overrides `AIVERSE_VK_DEPS` and `AIVERSE_VK_DEPTH_STORE` | remove overrides from launch scripts. Passes keep wide dependencies and depth write-back. | no | L1 |
| MCP `serverInfo.version` is the engine version (was a fixed `0.2.0`); `serverInfo.apiVersion` added | read `apiVersion` for compatibility checks | — | P0 |
| 4.x saves and replays do not load | finish or drop them before switching; no converter | no | E1-E9 (save version owned by the ECS migration) |
| GameModule registration and NativeModule ABI 3 | [Migrate hosts and bind static callbacks](migration-5.0.md#rebuild-native-code-for-abi-3), then rebuild all hosts and libraries | no | ECS migration |
| Native module gameplay hooks retired (`kHookSpeed`/`unitSpeed`, `kHookSend`/`allowSend`, `kHookDamage`/`damage`, `kHookDeath`/`unitDied`, `kHookAssault`/`assault`, `kHookDefeat`/`allowDefeat`, `kNativeHookGarrison`, `kNativeHookUpgrade`); Lua twins that define `unit_speed`, `allow_send`, `damage`, `unit_died`, `assault`, `allow_defeat`, `garrison_growth`, `upgrade_order` are refused; save version 18 | write the components `SpeedModifier`, `SendGate`, `DamageTaken`, `DefeatGuard`, `GarrisonGrowthMod`, `UpgradeModifier` and read the events `kEvDied` / `kEvRemoved` / `kEvAssault` ([native-modules.md](native-modules.md#gameplay-data-50-replaces-the-gameplay-hooks)); Lua: `game.set_*` | no (`--migrate` lists the files that still use them) | E4.2 (main c9f5d38f) |
| Native modules and Lua work through components and world queries (API v2) | port modules by the 5.0 migration guide | partly | E4 (`ecs/native-lua-api-v2`) |
| Project InputFlow contexts `FPS` and `RTS.*` | preview [canonical context names](api-versioning.md#project-migration) | yes for v1 assets and profiles under `input/` | L2. External profiles retain loader compatibility. |
| Game settings, rules and map overrides named "topDown" | use "directControl" | yes | 4.x data remains readable before review. |
| Engine C++ headers moved from `engine/systems/` to `engine/toolkit/` | Update include and build paths. Keep `aiverselib/systems/` unchanged. | no | E6 |
| Removed `AIVERSE_ECS_EXPERIMENTAL_RTS_TRANSFORM_JOBS` and `engine/experiments/` | Drop the CMake switch. RTS retains its default dense iteration. For World Processes reports pass a borrowed `aiverse::WorkerPool` and use `aiverse::lib::worldprocess::ReportExecutionMode`. Without a pool, reports run serially. | no | L3 |
| Client input fallbacks | Review the custom InputFlow actions below. | no | See migration guide |
| Linked MCP project migration | Preview with `project_migrate`, then confirm **Apply and reopen** in Studio. Standalone MCP accepts `dryRun: false`. | no | Studio review |
| ImGui editor removed: target `aiverse_editor` / `AiverseEditor.app`, `apps/editor` UI and windows; `-DAIVERSE_BUILD_EDITOR=ON` fails at configure | [Edit in HTML5 Studio](migration-5.0.md#edit-in-html5-studio) (`-DAIVERSE_BUILD_STUDIO_HTML5=ON`, target `aiverse_studio`). The shared editor core `aiverse_editor_core` stays. MCP tools that only the ImGui editor served now run in the linked Studio ([MCP coverage](agents/mcp-coverage.md#tools-ported-from-the-imgui-editor-to-html5-studio-2026-12-18-studioimgui-editor-removal)); `fx_preview` drops `x`, `y`, `z`, `scale`, `color`, `advance`, `freeze`, `pitch`, `distance` and `material_preview` drops `shape` and inline materials | no | `studio/imgui-editor-removal` |

### Custom InputFlow assets

Projects replacing the complete Units preset must bind each action they use.
A missing action no longer restores a built-in keyboard, button or gesture
shortcut for hero movement, possession or the planet camera. Use the
[Units preset](enhanced-input.md) for the new prompt, drag, crouch and look
actions. Existing binding IDs and the authored TopDown action names stay
valid. The project migrator updates context names and leaves the player's
choice of controls intact.
