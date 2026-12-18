# Move a 4.x project to AIVERSE 5.0

[Русский](migration-5.0.ru.md) · [Breaking changes](breaking-changes-5.0.md) · [API versions](api-versioning.md)

## Keep the old game playable

Keep the 4.x build, its assets, saves and replays together. Finish active matches in that build. Work on a copy or a clean project branch. Leave projects pinned to a different engine on their pinned version until their owners choose to upgrade.

The project migrator updates source data. It cannot convert match files. A 5.0 save starts with `AVS5`. The following number describes the archive layout, which depends on the components and numeric mode. A small layout number is normal. Earlier `RTSV` saves, including layout 17, and replay versions 1 and 2 require the original game. Never change header bytes to bypass the check.

## Preview and apply

Run the new CLI from the project directory. Review the engine version, API version and project format before applying any changes.

```sh
aiversebuild --version --json
aiversebuild --project . --migrate --dry-run --json
```

Check every affected map, included rule file, input profile and build script. If both `royale` and `lastStanding` occur in the same scope, decide which settings to keep, remove the duplicate and preview again. Resolve duplicate input contexts and binding IDs before applying.

```sh
aiversebuild --project . --migrate
aiversebuild --project . --migrate --dry-run --json
```

The second preview should propose no more file edits. Warnings about retired source hooks may persist. In Studio, save edits and stop Play and builds. Choose **File → Migrate Project…**, inspect the preview, confirm the backup and select **Apply and reopen**. A linked MCP client can request a preview using `project_migrate`. Confirm in Studio. Standalone MCP applies changes only with the JSON boolean `dryRun: false`.

## Rebuild native code for ABI 3

Rebuild clients, servers, editor hosts, desktop modules and web side modules together.
The loader rejects ABI 1 and 2 before calling the factory. The entry name
`aiverse_native_module_abi_v1` stays unchanged.

In C++ projects and SDKs, replace the `engine/systems/` prefix in includes and
build scripts with `engine/toolkit/`. For example, use
`#include "engine/toolkit/Reservations.h"`. The subfolders and C++ namespaces
are unchanged. Keep `aiverselib/systems/` includes as they are. If a project
also builds against an older engine, select the available header with `__has_include`.

Remove inheritance from `GameModule` and the corresponding `override` specifiers.
Pass `std::make_unique<MyHost>()` to `Simulation`. Keep simulation state in the World.
Use `sim.module().getIf<MyHost>()` for optional access or `sim.module().as<MyHost>()`
when the exact type is required (throws `std::bad_cast` on mismatch).
For a native module, move callbacks into an empty type with static methods,
including `setup`. Return `NativeModule::bind<Logic>()` from the factory.
See [native modules](native-modules.md#api-and-execution-order).

## Edit in HTML5 Studio

The ImGui editor (`aiverse_editor`, `AiverseEditor.app`) is removed. Open projects in HTML5 Studio
(`aiverse_studio`; `studio_mac.command`, `studio_windows.cmd`). Remove `-DAIVERSE_BUILD_EDITOR=ON` from build
scripts: configure stops with an error and points to `-DAIVERSE_BUILD_STUDIO_HTML5=ON`. `OFF` is still accepted.
Studio keeps the same `.aiverse` files, maps and layouts; the old window IDs open the matching Studio panels.
Agents connect with `aiversemcp` as before; a running Studio is the live host. The shared editor core
(`aiverse_editor_core`, `apps/editor/core`) is unchanged, so native tools that link it keep building.

## Review code and verify

- Check the descriptor for format 5. Review the [rename table](api-versioning.md#project-migration), especially computed CMake targets. Keep action IDs and player bindings intact. External profiles remain outside the migration.
- Replace gameplay hooks manually using [components and events](native-modules.md#gameplay-data-50-replaces-the-gameplay-hooks). For example, replace Lua `unit_speed` with `game.set_speed_modifier` when the modifier changes. Rebuild native modules with the matching headers.
- Check MCP compatibility with `serverInfo.apiVersion`. Set a Studio plugin's `minApiVersion` to the oldest API it actually needs. Test activation and disabling.
- Open a map, check controls and start a fresh match. Save, reopen and compare the result. Record and play a new replay with the same game data and numeric mode. Float replays also need the identical build. Confirm a 4.x file is refused without replacing the active match.

If validation fails, return to the untouched project copy and its original build. Keep the migration preview and the first error for diagnosis.
