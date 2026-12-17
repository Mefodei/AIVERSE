# API versions and deprecation (5.0)

From 5.0 every surface that games, plugins and agents program against reports **one API version**, defined in
[`engine/core/ApiVersion.h`](../engine/core/ApiVersion.h): `kApiVersionMajor.kApiVersionMinor` (`5.0` now).
Roadmap items: `build/api-version-policy`, `build/project-migrate-5` (plan: [release-5.0-plan.md](release-5.0-plan.md)).

## Rules

- **Major** = engine major. It changes only in a major release (5.0, 6.0). Only a major may remove or change
  something in a way that breaks existing projects, native modules, Lua scripts, MCP clients or Studio plugins.
- **Minor** grows when a minor release adds API (5.1 -> `5.1`). Code written for `5.x` runs on any engine
  `5.y` with `y >= x` (`aiverse::apiCompatible(major, minor)`).
- **Deprecation**: a name or operation that will go away is marked in a minor release and keeps working until the
  next major:
  - C++: `[[deprecated("use X; removed in 6.0")]]`;
  - Lua: the old name logs one warning per session with the replacement;
  - MCP: the tool description starts with `Deprecated: use <tool>; removed in 6.0.` and the result carries
    `"deprecated": "<replacement>"`;
  - Studio plugins: the member keeps working and `studio.deprecated` (added with the first deprecation) lists it;
  - project data (game.json, rules, maps): the old key still loads; `aiversebuild --migrate` renames it.
  Every deprecation is listed in [breaking-changes-5.0.md](breaking-changes-5.0.md) (for 6.0: its own file) with the
  replacement. Nothing is removed without a migration step or a written replacement.
- A surface never carries its own version number next to this one. Where a surface had its own number before 5.0,
  it moves to the shared one in 5.0 (table below).

## Surfaces

| Surface | Where the version is reported | State |
|---|---|---|
| Project format | project file `<Title>.aiverse`: `"format": 5` (`kProjectFormat` in `apps/editor/core/ProjectFile.h`); 4.x files carry `1` | shared version from 5.0; `aiversebuild --migrate` writes it |
| `aiversebuild` | `aiversebuild --version [--json]`: engine version, API version, project format | shared |
| MCP | `initialize` result: `serverInfo.version` (engine version) and `serverInfo.apiVersion` | shared |
| Native modules | C++ systems use `kApiVersionString` from `engine/core/ApiVersion.h` | shared public version. The dynamic loader separately checks the binary layout revision `kNativeModuleAbi` (3 in 5.0) from the `aiverse_native_module_abi_v1` entry |
| Lua | `game.api_version()` in simulation and view scripts returns `kApiVersionString` | shared with the `apiVersion` field of `scriptApiReference()` |
| Studio plugins | `studio.engineApiVersion` and `studio.apiVersion` for packages declaring `minApiVersion` | shared, legacy numeric contract preserved |
| Saves | `kSaveVersion` (17 in 4.2) in `engine/sim/Simulation.cpp` | data format, not API: 5.0 refuses 4.x saves (no converter) |
| Replays | replay header version | data format: 5.0 refuses 4.x replays |

## Studio plugin compatibility

In a Studio plugin manifest, declare the oldest shared API your code uses, for example
`"minApiVersion": "5.0"`. Use two unsigned decimal components without leading zeros.
The package manager checks the syntax. Before loading native or UI code the host checks
`apiCompatible` using the same API version as MCP. A 5.2 host admits a 5.0 plugin and
rejects a 5.3 or 4.0 requirement. A rejected plugin has a reason in `studio_plugin_runtime`
and its script cannot be requested. Other independent packages remain usable.

Trusted and sandboxed plugins receive the host's shared version string in
`studio.engineApiVersion`. With a declared minimum, `studio.apiVersion` is the same
string. With no declaration, `studio.apiVersion` retains numeric `1` for legacy
code. API declarations do not change the plugin ABI, privileges or package version.
An older Studio host may predate this field. Check for `studio.engineApiVersion`
before using new members if supporting older hosts.

## Project migration

Open a copy of a 4.x project in Studio to review its migration. **Later** keeps the files unchanged.
Use **File → Migrate Project…** or **Migrate Project…** in the Project panel to reopen the preview. Save edits and stop Play, collaboration, builds and
hosted agent jobs first. Review each proposed file and warning, make a backup, then check the confirmation box
and choose **Apply and reopen**. A conflicting map, unreadable input or linked migration file blocks the write.
The host validates the open workspace and the reviewed input and output bytes again before committing through
the project document journal. A new review is required if those bytes change or the project is reopened.
Studio reloads the project on success. Use a project copy for installed templates.
When a folder has no descriptor, Studio and standalone MCP defer creation of the
new `.aiverse` file until migration is applied. Studio checks that the name is
still free when publishing the reviewed changes. Existing `.rtsproj` files
keep their names. The legacy editor still creates a missing descriptor on open.

For standalone MCP, pass the JSON boolean `false` in `dryRun` to apply changes.
Omitting it previews the changes. Strings, numbers and null are rejected.
An MCP connection to Studio can preview the same plan. Use **Apply and reopen**
in Studio to confirm it against the open document. This preserves the journal
and the checks for unsaved changes and stale previews.


`aiversebuild --project <dir> --migrate [--dry-run] [--json]` and the MCP operation `project_migrate {dryRun}`
(default dry run) run the same steps ([`tools/migrate/ProjectMigrate.h`](../tools/migrate/ProjectMigrate.h)):

| Step | What it changes |
|---|---|
| `direct-control` | Rename the top-level "topDown" key in game settings and rules, and "rules.topDown" in maps, to "directControl". The manifest selects the root rules and custom map files. Includes follow the same graph as the loader. Mixed names across composed rules stop the upgrade. Unrelated JSON settings stay intact. |
| `map-royale` | top-level map or rules key `"royale"` → `"lastStanding"` |
| `actor-royale` | rules block `actor.royale` → `actor.lastStanding` |
| `actor-mode` | value `battleRoyale` → `lastStanding` in `actor.mode` |
| `input-context` | version 1 InputFlow asset context names and profile rebinding contexts in the project’s `input/` directory |
| `native-target` | retired CMake link names and package IDs in `CMakeLists.txt` and `*.cmake`, listed below |
| `project-file` | project file `"format"` -> 5 and `"engine"` -> the engine version; creates `<name>.aiverse` when missing |

If a project already carries format 5 from an earlier development build, rerun
`aiversebuild --project <dir> --migrate --dry-run` to check for additional renames.
Generate another preview after resolving conflicting map or rules keys, including
a block defined both at the top level and under `actor`.

InputFlow uses its existing context names. `FPS` becomes `Character`, `RTS.TopDown`
becomes `Units.DirectControl`, `RTS.TopDownAbilities` becomes `Units.DirectControlAbilities`,
and other `RTS.` prefixes become `Units.`. Only `contexts[].name` and `rebindings[].context`
are updated. Action names, mapping IDs, controls, haptics and external player profiles
stay unchanged. Resolve duplicate contexts or duplicate binding IDs in the same
context before applying the migration. The existing InputFlow loader checks the
converted names during preview.

| Previous link name | Current link name |
|---|---|
| `aiverse_fps` | `aiverse_actor` |
| `AIVERSE::fps` | `AIVERSE::actor` |
| `aiverse_fps_bots` | `aiverse_combatant_bots` |
| `AIVERSE::fps_bots` | `AIVERSE::combatant_bots` |
| `AIVERSE::lib_battle_royale` | `AIVERSE::lib_last_standing` |
| `battle-royale` in `aiverse_native_use_libraries` | `last-standing` |

The planner recognizes direct link declarations, literal target lists and generator expression
payloads. Check computed names and custom CMake helpers manually. Bracket literals and comments
are preserved.

Steps edit files as text, so comments and formatting stay. Build outputs (`Builds/`, `build/`), hidden folders and
`node_modules` are never touched. A conflict (for example both `"royale"` and `"lastStanding"` in one map) is
reported as an error and nothing is written. Saves and replays from 4.x cannot be opened in 5.0.

Studio previews, the CLI and MCP list files that use retired E4.2 gameplay hooks.
The scan covers native `kHook*` and `kNativeHook*` identifiers and Lua twin hook definitions.
See the [full list](breaking-changes-5.0.md) and [component and event replacements](native-modules.md#gameplay-data-50-replaces-the-gameplay-hooks).
The migration leaves source files unchanged. Port them manually and rerun the preview.
The notice remains visible on format 5 projects until the old hooks are removed.
