# C++ game modules

**Gameplay logic is C++** (owner rule, 2026-12-05): a project's match rules, victory conditions, player commands,
event reactions and AI live in its `native/` modules. Lua is allowed only for UI logic (`ui/`, HUD documents, view
scripts that present events), for LivePatch previews that are never persisted (docs/livepatch.md, Stage 30) and,
since 2026-12-12, for a module's Debug-only **Lua twin** (`native/<module>/<id>.twin.lua`, [Lua twins](#lua-twins-livepatch-debug-builds)):
a duplicate of the C++ logic that a parity test keeps equal to it, used to change logic on paused phones. C++ stays
the source of truth.
`tools/agent_bridge/lua_policy.py <project>` flags simulation Lua. Existing Lua projects keep running while they are
ported: the engine still executes rules `scripts`, and `tests/checksums/games/lua_lab` deliberately keeps them as the
fixture of the Lua API that remains. Porting recipe: [Porting gameplay Lua](#porting-gameplay-lua-to-c).

C++ modules are statically linked into the game, editor, headless runner
and server executables. Adding a module does not require changing the engine sources. After changing C++ a rebuild and
restart are needed; shipped builds never load DLL/dylib code (desktop Debug builds can opt in to hot reload, see below). The mechanism does not depend on a dynamic loader and is
meant for iOS, Android and web as well.

## Typed systems

Use `engine/game/NativeSystem.h` with the usual factory signature and return
`game::NativeSystem::create<Logic>()`. Define a copyable, default-constructible `Logic::State`,
a stable ASCII `schema`, a positive `version` and field-wise `io(Archive&, State&)` in its namespace.
Use static functions as in [the accounting fixture](../tests/game/native_system.cpp).

* `setup(Simulation&, State&, const Json&)` initializes one registered resource per match.
  Register explicit schema migrations here. `validate(const World&, const State&, std::string&)`
  can reject a decoded world before installation. An absent resource always fails validation.
* `tickAccess()` declares additional dependencies for `tick(Simulation&, State&)`. Mark ordered effects
  when needed. The host declares the state write and runs the system in rules order.
* Declare `commandAccess()` when providing `command` or `scriptCommand`. Both take simulation and state
  followed by a command. The latter also takes the rule definition before the command and returns
  acceptance. The host owns validation, charging and cooldowns. Borrow state only for the call.

For a module with old scalar saves use `NativeSystem::ported<Logic>()`.
Define `fields(auto& state, auto emit)` in ascending, unique key order. Emit each configuration
field as `emit("limit", state.limit)`. Emit mutable int64 counters with inclusive bounds,
for example `emit("count", state.count, 0, state.limit)`. Keep the field list fixed for a given
configuration. On load, extra keys, arrays, changed settings or invalid counters fail before
installation. See [the arena example](../examples/genres/rts/moba/native/GameRules.cpp).

If an existing module uses arrays, `NativeSystem::encoded<Logic>()` keeps the original module
version and delegates to `encode(const State&)` and `decode(const NativeState&, State&)`.
Encode a complete NativeState in the original order. Decode into a candidate and return false for
malformed records. The engine re-encodes and compares all fields before installing the candidate.
The projection also runs during checksums, so measure its cost on the intended workloads.
A custom `hashEncoded(const State&, Hasher&)` must stream the exact original count, keys and
values. Compare every checksum against the legacy factory before using it.
For new formats prefer registered resource IO. See [the strategy module](../examples/native/strategy/Strategy.cpp).

For setup-only modules use `NativeSystem::installer<Logic>()` with static
`setup(Simulation&, const Json&)`. Keep component registration inside setup. Static
Register `inspectComponents` and `viewSnapshot` as static callbacks. The host writes
the old empty maps and skips the idle tick.

For a local controller register `makeAIController<State, update, archive>("kind")`.
State must copy independently and accept a slot and seed. The two callbacks receive
`(Simulation&, State&)` and `(Archive&, State&, uint8_t)`. The optional load function receives
a null World for validation and the match World during setup. Read settings from that World on
each decision. See [the controller test](../tests/libraries/bots/aiverse_tests.cpp).

For existing modules whose v1 data was entirely immutable configuration, see
[ResourceGoal](../examples/genres/rts/idle/native/GameRules.cpp). `configured<Logic>()` reads the settings
from the world. The scalar fields returned by `legacyConfig` must have unique, sorted keys.
Hashing streams them in order. Only archive IO builds the v1 map. Loading checks them against
the running configuration. Typed systems require a rebuild for code changes. Use the existing
`NativeModule` path below for live code swaps or Lua twins that rely on the legacy maps.

## Quick start

1. Copy `examples/native/income/` into `<project>/native/`.
2. Add to `rules.json`:

```json
"nativeModules": [
  {"id": "income", "config": {"resource": "gold", "amount": 5}}
]
```

3. Build the engine for the project:

```sh
cmake -S /path/to/AIVERSE -B build/my-game -DCMAKE_BUILD_TYPE=Release \
  -DAIVERSE_CONTENT_DIR=/path/to/project
cmake --build build/my-game --target aiverse_client aiverse_headless
build/my-game/aiverse_headless --project /path/to/project --seed 3
```

`aiversebuild --target <target> --project /path/to/project` picks up `native/` too. When sources are exported, the C++
travels with the project even if the data is packed into `.rpak`: the sources sit in `native/` next to the root
CMakeLists. C++ is not included in the resource pack. To develop several games you can build a shared set of modules with
`-DAIVERSE_NATIVE_DIR=/path/to/modules`. An empty value restores picking `native/` from `AIVERSE_CONTENT_DIR`. For the HTML Studio build, use **Build → Project C++ modules** as described below.

### Choosing an Income factory

The default ENTRY createIncomeModule keeps the v1 LivePatch adapter for
code:income, lua:income and mod twins, including the Debug web side module.
For a statically compiled project, change only ENTRY to createTypedIncomeModule
in the copied CMakeLists.txt and rebuild. Keep ID income and VERSION 1.
Both factories share validation and income logic. The typed variant registers
one World resource via NativeSystem::ported, pins amount and resource on
restore and keeps the v1 byte order. It refuses code swaps and legacy Lua
twins. Choose one entry for the project. The hot library exports only the
adapter. For a strict typed module generated from a schema see
[Native project toolkit](native-toolkit.md).

## Inspecting native ECS components in the editor

A statically linked `NativeModule` can optionally implement
`static void inspectComponents(World&, Entity, Json& components, Json& schemas)`.
The editor calls it for the **loaded module instances of the current
Simulation**, after its built-in ECS inspection. Implementations should
inspect real component pools with `World::tryGet<T>()`, report only
components actually present, and provide field titles/types as schemas.

This hook is observational and read-only. It does not register component
storage, create components, or persist edits. See
[`docs/editor-native-ecs-inspector.md`](editor-native-ecs-inspector.md)
for the full contract and example.

### Live edits of native components (LivePatch, Debug builds)

To let MARKUP edit a module component in a running local Debug build (docs/livepatch.md, Stage 31), declare
the writable fields in `static void liveEditFields(std::vector<NativeModule::LiveEditDecl>&)` (component, field, title,
`LiveEditValue::Integer | Fixed | Vec3`) and implement
`static bool liveEditWrite(GameCore&, Simulation&, NativeState&, Entity, const std::string& component, const std::string& field, std::span<const int64_t>)`.
Validate first and return false with World and NativeState unchanged; write and return true otherwise. Values
arrive as integers or `Fixed::raw`. The write runs both live (at a paused tick boundary) and in replay (start of
the same tick), so it must be deterministic, emit no events or commands and not use RNG. Built-in GameCore fields
are registered first; a module cannot replace them. The persisted form of an accepted edit is still the
project change (map/config/code), never the running build.

### Live configuration reload (LivePatch, Debug builds)

A module can let a running local Debug build replace its rules.json `config` object at a paused tick boundary
(docs/livepatch.md, Stage 33, Logic target `native:<id>`). The factory `NativeModule::bind<Logic>()` detects support when the logic type defines
`static bool liveConfig(GameCore&, Simulation&, NativeState&, const Json& previous, const Json& next, bool migrate)`.
With migrate = true (the reload itself, live and in replay) validate `next` first and return false with
NativeState unchanged, or move config-derived values into NativeState and return true. With migrate = false
(rollback, save-state load) NativeState already matches: do not touch it, return true. Deterministic, no events,
commands or RNG. `loadedConfiguration(id)` returns the new object afterwards. The persisted form is the
rules.json change, carried over by the agent.

### Generated modules (LivePatch logic edits)

`tools/agent_bridge/native_module.py new --project DIR --id ID --param NAME:KIND=DEFAULT[:MIN]` writes
`native/<id>/` and the rules.json entry for a new module with validated, live-reloadable parameters
(docs/livepatch.md, Stage 34). Write the logic between the LOGIC markers; regeneration keeps it.

### Hot reload on desktop Debug builds

With `-DAIVERSE_NATIVE_HOT_RELOAD=ON` each module is also built as `<build>/livepatch-modules/<id>.<ext>`; a running
desktop Debug client swaps to a rebuilt version through the LivePatch Logic target `code:<id>` (docs/livepatch.md,
Stage 35). State stays in NativeState; implement `adoptState` when a new version renames or adds state values.
Generated modules already contain the `AIVERSE_NATIVE_MODULE_EXPORT` entry. iOS, Android and Web never load code:
they use the next build or the Stage 36 hot relaunch, or the module's Lua twin below.

### Lua twins (LivePatch, Debug builds)

`native/<module>/<id>.twin.lua` duplicates the module's gameplay hooks in deterministic simulation Lua. A running
Debug build (also Android, iOS and Web, which never load code) switches the module to its twin, or to an edited twin,
through the LivePatch Logic target `lua:<id>` at a paused tick; `static` switches back. Configuration, live edit
fields, inspection and presentation stay C++. Keep the twin equal to the C++: the parity check runs both from one seed
and compares `Simulation::stateChecksum()` every tick (example and harness: `tests/livepatch/lua_twin.cpp`,
`tests/livepatch/twins/pulse.twin.lua`). A logic edit changes both files in the same project patch. Contract, hook
signatures and the state proxy `s`: `engine/game/NativeLua.h` and docs/livepatch.md Stage 39. Check a whole project
with `aiverse_headless --project DIR --lua-twin-parity` (both sides played by the same computer players; exit 0 when
equal on every tick). `tools/agent_bridge/native_module.py new` writes the twin next to each generated module;
`examples/native/income/income.twin.lua` is the twin of the income example.

```lua
-- native/pulse/pulse.twin.lua: same logic as PulseModule::tick
function tick(s)
  if game.tick() % s.v["cfg.period"] == 0 then
    s.v.pulse = s.v.pulse + s.v["cfg.amount"]   -- fx values are stored raw
  end
end
```

## Editor with project modules

On macOS, Windows and Linux, open **Build → Project C++ modules** in HTML Studio. The list shows each module required by the open project's rules and whether the running Studio contains it. Choose **Build Studio with project modules** to start a background build. Follow the output in the Build window. Choose **Show log file** to locate the active transcript in the engine's `logs/native-editor-*.log`.

The build configures the engine with `-DAIVERSE_CONTENT_DIR=<project>` in
`<project>/Builds/.temp/editor-<platform>` and builds the Release targets
`aiverse_studio`, `aiverse_headless` and `aiverse_client`. Each receives the project's
native modules. Set `AIVERSE_NATIVE_BUILD_JOBS` to control compilation parallelism.
On Linux the project editor is built at `apps/studio-native/AiverseStudio` inside the build directory.

When the build is ready, save any project changes and choose **Open project Studio** to open the same project in a new window. The button tooltip contains the executable or bundle path. To open the project
on macOS, run `open -n "<path to AiverseStudioHTML5.app>" --args --project "<project directory>"`.
On Windows, run `"<path to AiverseStudio.exe>" --project "<project directory>"`.
The Mac project bundle uses the identifier `com.aiverse.studio.html5.project`.

Over MCP, use `native_status` to inspect the required, compiled and missing modules
and the project build paths. Start the build with `native_build` and poll `build_status`.
For a standalone MCP process, `native_build` with `{"wait": true}` waits for completion.

## Registration

`native/CMakeLists.txt`:

```cmake
aiverse_native_module(ID income VERSION 1 ENTRY createIncomeModule SOURCES Income.cpp)
```

ID is a unique identifier of lowercase Latin letters, digits and `_`, starting with a letter. VERSION is a positive
uint32; change it when behaviour or the state schema changes. ENTRY is a unique factory in the global namespace:

```cpp
std::unique_ptr<aiverse::game::NativeModule> createIncomeModule();
```

One CMakeLists can register several modules; SOURCES accepts several files. An object target `aiverse_native_<id>` is
created: you can add include directories and compile definitions to it. The registry is generated with direct references
to the factories, so linker optimization will not remove the registration. Settings and sources must be self-contained
inside `native/` so that the export works on another machine. Registration order does not affect execution order: that
is set by the array in rules.json. Modules that are compiled but not listed in rules.json do not run.

### Engine libraries

`native/CMakeLists.txt` is loaded at the end of the engine's configure (`aiverse_native_configure()` in the top-level
CMakeLists): every engine target exists by then — `aiverse_net` (sockets, secure battle transport, `NetClient`),
`aiverse_grpc` / `aiverse_protobuf`, `aiverse_plugins`, the meta libraries, `aiverse_net_server` / `aiverse_server` /
`aiverse_battle_units` when the server is built, the executables (`aiverse_client`, `aiverse_headless`, ...) — and so is
`aiverse_protobuf_generate()`. Two helpers attach them to a module:

```cmake
aiverse_native_module(ID online VERSION 1 ENTRY createOnline SOURCES Online.cpp Plugin.cpp)
aiverse_native_use_grpc(ID online IMPORT_ROOT "${CMAKE_CURRENT_LIST_DIR}/proto" PROTOS api.proto auth.proto)  # messages + stubs
aiverse_native_link(ID online LIBRARIES aiverse_net aiverse_plugins)
```

`aiverse_native_link` gives the module's objects the libraries' include paths / definitions and links them into
`AIVERSE::native_modules`. That target is project code above the engine: it carries the module objects, the generated
`NativeRegistry.cpp` (one `aiverse::game::NativeRegistrar` with every module of the project) and every library the
modules use (`aiverse_native_use_libraries`, `_mechanics`, `_bots`, `_session`, `_meta`, `_link`). At the end of
configuration every executable that directly links a gameplay host (`aiverse_game`, `aiverse_game_view`,
`aiverse_net_game`, `aiverse_authority`, `aiverse_editor_core`, `aiverse_hosted_client`) links `AIVERSE::native_modules`.
Renderer/platform-only targets (`aiverse_runtime`, `aiverse_client_runtime`) are not gameplay hosts and do not
receive project module objects. Empty projects do not generate or attach a registry translation unit; engine targets
never link library packages (docs/architecture-layers.md). A binary without modules gets an empty
`compiledNativeModules()`. `aiverse_native_use_grpc` runs
`aiverse_protobuf_generate(... GRPC)` on the module target (`NO_STUBS`: messages only; no `PROTOS`: only the link) and
links `aiverse_grpc`. Developer tools and tests of the project can be plain `add_executable` targets in the same file.

## API and execution order

`engine/game/Native.h` contains the `NativeModule` interface:

- `setup(game, sim, state, config)` — after the map, Lua and built-in systems are created. Settings are validated here;
  a load error is a `std::runtime_error` with the module ID.
- `tick(game, sim, state)` — every fixed tick after built-in systems, triggers and user Lua. Events of the current tick
  are visible. Each module's tick is its own system `native.<id>`, in `nativeModules` order.
- Declared access of `tick` (ECS-only rule, 5.0): return a `SystemAccess` from static `tickAccess()` describing what `tick` reads
  and writes. `nativeOpsAccess(NativeOps::...)` covers the GameCore operations it calls (`Match`: messages, variables,
  victory, seats; `Economy`: side stock; `Units`: reading units; `World`: commands, spawning, damage, owners, unit
  types; `None`: only its own state, `sim.rng()`); add the module's own components and resources:

  ```cpp
  // In aiverse::game, with the project component FieldCrop in scope.
  struct Harvest {
      static void setup(GameCore&, Simulation&, NativeState&, const Json&);
      static void tick(GameCore&, Simulation&, NativeState&);
      static SystemAccess tickAccess() {
          return nativeOpsAccess(NativeOps::Match | NativeOps::Economy).write<FieldCrop>();
      }
  };
  std::unique_ptr<NativeModule> createHarvest() { return NativeModule::bind<Harvest>(); }
  ```

  A module that declares nothing runs with `NativeOps::All` (every GameCore operation, the widest access).
  `AIVERSE_ECS_ACCESS_DISCOVERY=<file>` plus `tools/ecs/declare_access.py <file> --system native.<id>` prints what a
  tick really touched; `Simulation::setAccessAudit(true)` reports writes outside the declaration (see
  `tests/lua_port_parity_test.cpp`).
- `command(game, sim, state, cmd)` — when a command executes, before the tick systems.

Between modules (each is its own system) the engine runs `world.flush()`. A module may use the public `GameCore` API (for example, `spawn`),
existing components, `sim.rng()` and `sim.emit()`. Lua keeps working through the existing API and sees the changes in the
shared world.

### Read committed Lua entity data

Include `engine/game/Script.h`. In a system ordered after `scripts`, declare
`.read<aiverse::game::ScriptData>()`. The query needs only a const world and an entity handle.

```cpp
bool marked(const aiverse::World& world, aiverse::Entity e) {
    return aiverse::game::hasScriptDataKey(world, e, "marked");
}
```

This checks presence, including a key set to false. A stale handle, absent component or missing key
returns false. Reading does not create a component or open a VM. The query sees the last published
table. Inside a Lua handler `game.has_data` also sees edits made since publication.

### Read a player seat

Include `engine/sim/Simulation.h` and `engine/game/Script.h`. Declare
`.readResource<aiverse::PlayerRoster>().read<aiverse::PlayerInfo>()`. Pass the original integer slot.

```cpp
bool activeSeat(const aiverse::World& world, int64_t slot) {
    const auto* info = aiverse::game::playerInfoAt(world, slot);
    return info && info->alive;
}
```

The query follows the roster entity and checks its generation. Invalid slots outside 1..254,
missing seats and stale handles return nullptr. A defeated seat still has a PlayerInfo.
Copy any fields needed later. Reacquire the pointer after structural changes, rollback or load.

### Module Lua functions

`openLua(lua_State* L)` registers the module's C++ functions in the simulation's Lua state. The engine calls it on a
temporary instance (from the factory) right after installing its own libraries and before running any game script, for
modules from `nativeModules` in array order — identically in headless, the client, the server and the editor. Usually the
module creates a library table:

```cpp
static void openLua(lua_State* L) {
    static const luaL_Reg fns[] = {{"flood", flood}, {nullptr, nullptr}};
    luaL_newlib(L, fns);
    lua_setglobal(L, "mygame_native");
}
```

This way heavy operations on state stored in Lua tables (grid traversals, spatial queries) run in C++, while scripts
remain the owners of the state. The functions must not keep pointers to the module instance, the world or the
simulation: they are pure functions of their arguments, deterministic under the same rules as scripts (no system time,
addresses or global mutable state). Errors go through `luaL_error`; at the moment of an error there must be no C++
objects with destructors on the stack. Work inside the function is not counted in the Lua instruction budget: the caller
limits how often it is called. A module that is compiled but not listed in rules.json does not register its functions.

### Gameplay data (5.0: replaces the gameplay hooks)

A module takes part in the engine's own rules by writing data that the built-in systems read (ECS-only rule: no
callbacks into module objects from inside the engine's systems). Write the components in `setup` (they apply at once)
or in `tick` (they apply from the next tick), on the entities they concern; read outcomes as events in `tick`.

| Component (`engine/game/Components.h`) | On | Read by | Replaces |
|---|---|---|---|
| `SpeedModifier{add, mul}` | a unit | `GameCore::stat` for `Stat::Speed`: `add` and `mul` after the built-in modifiers | `kHookSpeed` / `unitSpeed` |
| `SendGate{refuseIncoming, refuseOutgoing}` | a structure | `GameCore::canSend`, the send command, effects, bots | `kHookSend` / `allowSend` |
| `DamageTaken{mul}` | a unit | `dealDamage`, before mitigation; 0 = the unit is not hit at all | `kHookDamage` / `damage` |
| `DefeatGuard` | a side's seat entity (`SideRoster::bySlot[slot]`) | match modes, the Lua `defeat` call | `kHookDefeat` / `allowDefeat` |
| `GarrisonGrowthMod{rate, cap}` | a structure | garrison growth: `rate` replaces the default factor (1 owned, 0 neutral: neutral garrisons grow only with it), `cap >= 0` replaces the maximum | `kNativeHookGarrison` |
| `UpgradeModifier{cost, time, replaceType, refuse}` | a structure | its upgrade orders: cost / time factors, another structure type, or refused | `kNativeHookUpgrade` |

| Event (in `sim.events()`) | Replaces |
|---|---|
| `kEvDied` (player = owner, a = unit, b = killer, value = type) and `kEvRemoved` (the unit left without dying: entered a garrison, live-edit removal) | `kHookDeath` / `unitDied` |
| `kEvAssault` (player = attacker, a = structure, b = the unit, value = defenders lost; the attacker loses that unit) | `kHookAssault` / `assault` |

The data is saved (save version 18, written only while a match uses it) and hashed; Lua scripts and twins write the
same data with `game.set_speed_modifier`, `set_send_gate`, `set_damage_taken`, `set_defeat_guard`,
`set_garrison_growth`, `set_upgrade_modifier` ([scripting](scripting.md)). A Lua twin that still defines a retired
hook function (`unit_speed`, `allow_send`, `damage`, `unit_died`, `assault`, `allow_defeat`, `garrison_growth`,
`upgrade_order`) is refused with the component to write instead.

A typed `NativeSystem::installer` can expose the same scene hook with
`static void viewerBodies(const game::GameCore&, const World&, uint8_t viewer, std::vector<game::NativeModule::Body>& out)`.
The client supplies the current player's seat. No records are requested for an absent seat or spectator.
Only append visible, authorized presentation from ECS. Avoid private information and stop at a bounded
number of records. The scene builder also checks the viewer's cell visibility. Use this hook for a flat
map. Keep gameplay, targeting and save data on the original entities. The typed callback and the
legacy function share one descriptor slot. A typed module needs no NativeStore.

Two hooks remain: `kHookScene` (`sceneBodies(game, sim, state, out)`, presentation: extra bodies drawn as unit types —
`type`, `pos`, `facing`, `moving`; with `posed`: absolute height `pos.y` when `hasY`, tilt `rotX` / `rotZ` in degrees,
`scale`; it must not change anything) and `kNativeHookCommand` (below). For presentation a module emits `kEvNative`
(`sim.emit`): `value`, `a`, `b`, `pos` are the module's own; view scripts and the client read them like any other event.

`GameCore::mapData()` is the map the match was set up from (kept only for games that list native modules): `setup`
reads the module's own map blocks from it, `config` stays the place for rules-level defaults. Other engine systems a
module may build on: the environment (weather, wind, zones, splines: `environmentDef(world)` / `envState(sim)`, `envKilledByWeather`),
`payloadAccepts` (the unit filter of an ability's payload), `releaseUnit` (one unit leaves a garrison for a target the
way sends do), `onScreen` / `setScreenCenter` (multiscreen maps).

### Rules commands handled in C++

Player commands that need a button, hotkey, map click, HUD `send('id')` or MCP `play_command` are declared in rules
`"commands"` as usual (label, icon, hotkey, `args`, `targets`, `cost`, `cooldown`, `mapClick`, `card`) and name the
module that handles them:

```json
"commands": {
  "move_hero": {"label": "Move hero", "mapClick": true, "card": false,
                "args": [{"name": "where", "type": "point"}], "native": "arena_rules"}
},
"nativeModules": [{"id": "arena_rules", "config": {}}]
```

The engine validates the received command against the definition (argument ranges, living handles, the issuing
player's accepted selection), checks the cooldown and the cost, and then calls
`bool scriptCommand(game, sim, state, const ScriptCommandDef& def, const Command& cmd)` of that module. `def.id` is the
command id; read arguments with `scriptArgIndex(def, "where")` (`engine/game/Script.h`: a point is `cmd.args[k]` = x,
`cmd.args[k + 1]` = z as raw `Fixed`; enums are value indices, bools 0/1, units and entities packed handles) and the
selection from `cmd.units`. Return `true` to accept (the cost is paid and the cooldown starts) or `false` to refuse
(nothing is paid). A command whose `"native"` module is not listed in `nativeModules` is a load error. The command
travels as `kCmdScript`, so replays, lockstep and the client UI are unchanged.

### Gameplay actions

`GameCore` exposes the actions that the Lua `game.*` functions used to perform, as one shared implementation
(`engine/game/GameplayActions.cpp`; the Lua bindings call them, so a port keeps the same simulation results):

| C++ (`GameCore`) | Lua equivalent |
|---|---|
| `unitsOf(sim, owner, type)` (-1 = any) | `game.units{owner = ..., type = ...}` |
| `orderUnits(sim, units, kCmdMove / kCmdAttack / kCmdPatrol / kCmdStop / kCmdHold, point, target)` | `game.order` |
| `declareVictory(sim, player)` | `game.victory` |
| `setVar(sim, name, value)` | `game.set_var` (HUD `{var:NAME}`, triggers) |
| `addBuff(sim, unit, stat, add, mul, seconds)` | `game.buff` |
| `transformUnit(sim, unit, type)` | `game.transform` |
| `setUnitOwner(sim, unit, player)` | `game.set_owner` |
| `postMessage(sim, player, text, at, seconds, style)` | `game.message` |
| `applyCommand(sim, cmd)` with a filled `Command` | `game.command` |
| `state(sim).players[p].stock[r]`, `rules().findType/findResource` | `game.resource`, names |

Events (`unit_died`, `level_up`, `possessed`, ...) are `sim.events()` in `tick` (`kEvDied`: `player` = owner,
`value` = unit type; `kEvLevelUp`: `player`, `a` = unit). Copy the vector before acting when an action emits events
(messages, captures). `every(n, fn)` is `tick % (n * tickRate) == 0 && tick > 0`; `on_start` is a `started` flag in
`NativeState`; `game.after` is a stored tick.

### Porting gameplay Lua to C++

1. Record the Lua outcome first: run the project headless with fixed seeds (bots and scripted commands) and keep the
   winner, end tick and a gameplay digest. `tests/lua_port_parity_test.cpp` is the harness used for the repository
   samples; add the project to it or copy it.
2. Write `native/CMakeLists.txt` and one module per rule set; replace `"scripts"` with `"nativeModules"` and add
   `"native": "<id>"` to the rules commands. Keep the Lua order of work inside a tick: `every` handlers run before the
   tick's events; handlers see the events in emission order.
3. Rerun the harness on the C++ version: the outcome must match. `Simulation::checksum` itself differs, by design: Lua
   state is hashed in `ScriptStore`, module state in `NativeStore`.
4. Delete the simulation Lua; run `python3 tools/agent_bridge/lua_policy.py <project>` (no errors).
5. Generic hosts (the shipped Studio, the stand-alone MCP server) do not contain a project's modules: build them with
   the project (`native_build`, **Build → Project C++ modules**) or strip the modules from a test fixture that checks
   authoring only.

The repository samples ported this way (2026-12-05): `examples/genres/rts/*` (generated by
`tools/genres/create_samples.py`) and `demos/{order-upgrade,campaign-encounter,selection-targeting}`.

### Module commands

For custom commands, set a unique `"command": 32768` in the `nativeModules` element (range 32768–65535). Use
`Command.param`, `flags`, `units`, `target`, `point` for arguments and subtypes. Submit them through
`Simulation::submit` so they reach the network and the replay. The engine drops commands from non-existent and
eliminated players. The module must additionally check rights to the unit, the target, parameters and resources;
invalid commands are ignored without asserts/exceptions. Unknown commands in this range are ignored. One command type
belongs to one module; a repeated ID or command is a load error.

### Command filter hook

`kNativeHookCommand` (inferred by `NativeModule::bind` from `filterCommand`): `bool filterCommand(game, sim, state, Command& cmd)` runs
for every built-in command (type < 32768) of a living player before it executes, in `nativeModules` order: return false
to drop the command, or change it (target, param, units). Rules such as "sends only between certain structure types".
It follows the rules of `tick` (deterministic, mutable state only in `NativeState`) and runs inside the declared
system `commands` (the command phase, before the tick systems). Garrison growth and upgrade orders
are data now (`GarrisonGrowthMod`, `UpgradeModifier`, see Gameplay data).

Public `GameCore` API for such rules:

- `castPlayerAbilityFree(sim, player, ability, point, target)` applies the payload of a player ability at once: no cost,
  cooldown, charges or cast time (scripted casts).
- `matchMap()` is the map the match was set up from (after generation): read the module's own map keys in `setup`.
- Event `kEvAssault` (player = attacker, a = structure, b = the unit, value = defenders lost) is emitted for every unit
  that assaults a defended garrison; together with `kEvCaptured`, `kEvDied` (b = killer) and `kEvUpgraded` a module's
  `tick` sees every outcome of a garrison battle in `sim.events()`.

## State, rollback, saves and determinism

All methods are const: the module object's fields are for immutable configuration. Keep mutable state in the passed
`NativeState`: `values` is a string → int64 map, `arrays` is a string → vector<int64> map. It is a separate space for each
module. For fractional values use `Fixed::raw` / `Fixed::fromRaw`, for entity references `Entity::packed()` /
`Entity::fromPacked()` keeping all 64 bits. Do not hold pointers to state, resources or components between calls: rollback
replaces the World. Typed logic can be written as your own functions and structures that read and write this container.

The engine automatically copies the state on rollback, saves it and hashes it together with the ID, VERSION, config and
command number. Existing world components are saved by the standard mechanism. Adding your own ECS pools and mutable World resources is supported by registering each type during setup
with `sim.registerPersistentComponent<T>("module.component", version)` or
`sim.registerPersistentResource<T>("module.resource", version)` and defining portable field-wise
`io(Archive&, T&)`. Registered state is saved, hashed and included in World rollback;
unregistered custom pools still fail RTS saves. See [Native ECS persistence](native-ecs-persistence.md).

The simulation allows only Fixed and integer math, randomness through `sim.rng()`, and a stable iteration order. Do not
change the ECS composition inside `world.each`: collect the operations and apply them after the loop. C++ runs as trusted
project code without the Lua sandbox; following these rules is the author's responsibility. Do not use system time,
addresses, global mutable state or I/O to decide the game outcome. All participants of a network game, the server and the
replay viewer must have the same modules, versions and settings. VERSION is not an automatic hash of the sources — the
author updates it.

Without `nativeModules`, old checksums and the save format stay the same. A different set of modules/versions/config is
rejected when a save is loaded. As with a regular `Simulation::deserialize`, a failed load may partially change the
simulation: load into a new instance to check.

## Collision shapes of entities (ColliderShape)

`engine/game/ColliderShape.h`: the ECS component `game::ColliderShape` gives one entity its own collision shape, a
vertical circle (`radius`) or a horizontal capsule (`halfLength` along the unit direction `dir` in x/z) around its
`Transform` position, with a `height` above it and a `layer` mask. Use it for entities whose size varies per entity
and that a module creates at run time (a seeded forest, rubble, props); per-type `move.radius` and map `"collider"`
circles (`Colliders.h`) cover the rest. It is data, not a solver: `nearestColliderGap(world, game.state(sim).hash, p,
reach, maxExtent, layers)` and `forEachColliderNear(...)` find shapes on units through the unit hash (widened by
`maxExtent`, the largest `colliderReach` the caller expects) and give the horizontal gap to their edge.
`registerColliderShape(sim)` from the module's `setup` puts it into saves (idempotent). Test: `collider_shape`.

Presentation probes use `sweepColliders(world, hash, origin, dir, maxDistance, radius, maxColliderReach(world), layers,
ground)`: how far a sphere travels before it touches a shape (or the optional ground height). The game client's LENS
Shoulder camera (`lens.screen`, `CameraShoulderComponent`) pulls its boom in with it, so trunks, rocks and logs on
entities no longer come between the camera and the hero; a shape the probe starts in (a trunk the hero climbs) is skipped.

## Modules of a specific project

A module may implement mechanics of just one game: its factions, quests, special units or economy. There is no need to
add such logic to the engine sources. An example project structure with two modules:

```text
MyGame/
  game.json
  rules.json
  native/
    CMakeLists.txt
    Quests.cpp
    Factions.cpp
```

```cmake
aiverse_native_module(ID quests VERSION 1 ENTRY createQuests SOURCES Quests.cpp)
aiverse_native_module(ID factions VERSION 1 ENTRY createFactions SOURCES Factions.cpp)
```

In the `rules.json` of that game:

```json
"nativeModules": [
  {"id": "quests", "config": {"campaign": "north"}},
  {"id": "factions", "command": 32768, "config": {}}
]
```

Each factory returns its own `NativeModule` implementation. The config values are defined by the module itself; the
example does not require a universal schema for quests or factions. Other projects do not compile these sources and do
not run the modules. Different projects may use the same IDs: they belong to separate builds. `aiversebuild --project ...`
resets a stored `AIVERSE_NATIVE_DIR` and picks the current game's `native/`. A shared library can be added explicitly
through `add_subdirectory` in the project's CMakeLists. For a manual CMake build, when switching projects also reset the
previous override with `-DAIVERSE_NATIVE_DIR=` or use a separate build folder. A finished executable cannot load another
game's C++ without a rebuild; this applies to the editor too.

## Shared algorithm libraries from a project's native code

C++20 packages are available to external games through a public target:

```cmake
aiverse_native_module(ID my_game VERSION 1 ENTRY createMyGame SOURCES MyGame.cpp)
target_link_libraries(aiverse_native_my_game PRIVATE AIVERSE::libraries)
```

Use `#include "engine/core/Graphs.h"` (and other headers from `libraries/include/aiverselib`). Do not copy algorithms and do
not edit the engine CMake for a specific game: the target is already declared before the native project is loaded.
`aiversebuild` carries the libraries into source exports. Full example: `examples/native/libraries`; API and limits:
[libraries.md](libraries.md). Library containers are not saved automatically: persistent state lives in NativeState, and
temporary structures are rebuilt locally.

## Meta library from native code

For a shop, offers, rewards, quests, leaderboards and chats, use `aiverse::meta`. After `aiverse_native_module(...)` call
`aiverse_native_use_meta(aiverse_native_<id> CLIENT)` for client requests, or pass the selected server kit target instead
of CLIENT: the helper links the object target and the final library, so dependencies
are not lost. Meta services live outside the simulation tick; being available from native code does not allow feeding
non-deterministic data into a match. Full contract and an external example: [meta-game.md](meta-game.md),
`examples/meta/`. The needed definitions can be generated without changing the engine.

`NativeModule` modules are deterministic mechanics, not a network/UI lifecycle. For a meta client in AiverseGame use the
project's `plugins::NativePlugin` (`engine/platform/Plugins.h`, [plugins.md](plugins.md)) or the project's existing UI host;
Client::pump is called outside the sim. Linking through CMake alone does not install any UI. Calling the helper without a
side keeps the old behaviour and links every meta policy.

## Remote backends (a game's own meta server, matchmaker, battle nodes)

The engine knows no particular backend. An adapter to one (its wire formats, API client, matchmaking
session, result reports) is game code: it lives in the game's `native/` folder and is attached to the
engine targets from the game's `module.cmake`. Nothing of it is added to the engine tree. What the
engine gives it (all covered by `tests/remote_tests.cpp` with a synthetic backend):

| Need | Engine piece |
|---|---|
| MessagePack, base64 / hex / SHA-256 / HMAC-SHA256 | `engine/meta/MsgPack.h`, `engine/meta/Encoding.h`; target `AIVERSE::meta_codec` |
| HTTPS from the client (libcurl / NSURLSession / HttpURLConnection / WinHTTP / fetch) | `pack::httpRequest(HttpCall, done)` in `engine/pack/http/HttpRequest.h` (target `aiverse_pack`); `done` runs on a worker thread natively, on the main loop on the web |
| Plain HTTP inside a cluster and in tests (no TLS, no threads, native only) | `net::HttpServer`, `net::HttpClient`, `net::parseUrl` in `engine/net/PlainHttp.h` (target `aiverse_net`) |
| TCP / UDP / WebSocket | `engine/net/Socket.h`, `Udp.h`, `WebSocket.h` |
| `meta::Backend` for the meta screens | `engine/meta/Client.h` (`aiverse_native_use_meta(... CLIENT)`, section above) |
| Host a match the backend's matchmaker formed | `net::Server::reserve(Reservation)`; players join the queue `"ticket:<ticket>"`; `ServerConfig::ticketCheck` turns a ticket into `TicketInfo {externalId, userId, spectator, name}` |
| Spectators of such a match | a ticket with `spectator = true`: joins before or after the start, never takes a seat |
| Start / result reports, statistics | `ServerConfig::onExternalMatchStarted(id)`, `onExternalMatchEnd(ExternalMatchEnd)`: winner, end tick and hash, seats, replay file, and the confirmed input (`gameId`, `mapFile`, `seed`, `tickRate`, `inputDelay`, `commands`) so the host can re-simulate the match and observe anything it wants to report |
| Run next to the game server | a server extension (below) |
| Client side | a `plugins::NativePlugin` (below) |

### Server extensions

```cpp
#include "engine/net/server/ServerExtension.h"

class MyBackend final : public aiverse::net::ServerExtension {
public:
    void configure(const aiverse::Json& config, aiverse::net::ServerConfig& sc) override {
        // before the Server exists: sc.ticketCheck, sc.onExternalMatchStarted, sc.onExternalMatchEnd...
        // throw std::runtime_error("readable message") to refuse to start
    }
    bool start(aiverse::net::Server& server, std::string* error) override { server_ = &server; return true; }   // listening
    void update(uint64_t nowMs) override {}   // after every Server::update, on the server thread
private:
    aiverse::net::Server* server_ = nullptr;
};
AIVERSE_SERVER_EXTENSION("my-backend", MyBackend);
```

`aiverse_server --extension my-backend=config.json` (repeatable; the file is optional, `config` is then
null). An unknown name stops the server and lists the extensions in the build. The registration is a
static object, so compile the file into the executable itself, not into a static library the linker may
drop:

```cmake
# native/CMakeLists.txt (configured after the engine's targets, § Engine libraries)
if(TARGET aiverse_server)
    target_sources(aiverse_server PRIVATE ${CMAKE_CURRENT_LIST_DIR}/MyServerExtension.cpp)
    target_link_libraries(aiverse_server PRIVATE my_backend_core)
endif()
```

### Client side: a native plugin, Lua on top

Register a `plugins::NativePlugin` (`AIVERSE_PLUGIN("mybackend", MyPlugin)`, [plugins.md](plugins.md)) in a
source added to the client targets the same way. Lua reaches it with
`plugins.call("mybackend", method, args, function(ok, data) end)`; `update()` runs every frame (pump the
HTTP client there); the plugin talks back with `plugins::emit("mybackend", event, json)`, which UI scripts
receive per plugin with `plugins.on("mybackend", function(event, data, name) end)` (`plugins.off("mybackend"[, fn])`
removes them), and every UI script as `game.on('plugin', function(e) -- e.plugin, e.event, e.data`.

When the backend's matchmaker has formed a match, the script calls `game.connect(address, queue)`: the
client connects to that game server and joins the queue as soon as it is connected (`"ticket:<ticket>"`
for a reserved seat or a spectator place); the match then starts like any network match.
`game.start(i, {ruleSets = {...}})` switches named rule sets on for a local match.

Limits: `net::HttpServer` / `HttpClient` are HTTP/1.1 without TLS and without keep-alive, native builds
only; a browser build has no raw TCP, so a TCP matchmaker needs a WebSocket endpoint on the backend
side; the rule sets of a match on a remote server are those of the map (the data hash is fixed).

### Check simulations from a generic MCP host

Pass `"reportMissingNativeModules": true` to `script_check`, `match_run`, `scenario_run`, `balance_batch`, `balance_duel` or `balance_matrix`.
When the current host lacks modules declared by the open project, it returns a diagnostic before starting the simulation.

```json
{"status":"missing_native_modules","simulationRan":false,"missing":["economy","encounters"]}
```

Use `native_status` to inspect the project build and `native_build` to build a host containing those modules. Running the check on a compatible host produces its usual simulation result. Omitting the option preserves each tool's existing error handling. Static `balance_stats` reads the authored rules without starting a match.

### Explicit player-view snapshot

A native logic type can provide `static Json viewSnapshot(GameCore&, Simulation&, uint8_t viewer)` for public game presentation. The default is null. View Lua calls `view.native_snapshot("module_id")`; the runtime passes the local viewer and resolves only an actually loaded module. Return an object or null. The owner must bound traversal and explicitly check viewer authorization, fog/visibility and its own disclosure rules. This is not editor inspection, generic ECS reflection, network replication or a command interface. Never return private AI evidence, hidden world state, credentials or provider requests. Never write gameplay state, emit commands or call providers. The dispatcher limits payloads to 16 KiB, depth 8, 1024 nodes, key size 128 and string size 512 bytes before Lua conversion. Native calls are outside the Lua instruction count, so producers should be cheap and avoid unbounded scans. Initial use: the fixed visible spectator Gather Lab HUD. Native/view acceptance pending.

### Confirmed system input source (optional server extension)

`net::ServerConfig::systemInputFactory` creates a match-scoped `ConfirmedSystemInput` from `ConfirmedInputContext` (game/map identity, settings, seed and starting players). Reserve one explicit `systemInputType`, different from the seat-controller command, in a dedicated server config. Client frames cannot submit player-zero, seat-controller or that reserved command type. `take(tick)` may return at most one exact player-zero command for that tick, with sequence zero; the relay assigns canonical sequence and records/broadcasts it with other confirmed commands. `observe(tick,batch)` receives the exact canonical batch after confirmation; a producer must never invoke callbacks from a worker thread or mutate the relay. Optional `systemOwnedSlots()` can reserve starting bot seats against peer commands for the lifetime of the match. Optional `checksumAt(tick)` provides a bounded reference checksum; mismatch disables the producer. Exceptions, false returns and desync disable it without stopping the match. Limit producer work, external I/O, and per-match resources; catch-up is capped at eight producer steps per update. No live model invocation during client prediction or replay. This extends the lockstep input relay, not the thin-client snapshot servers. See docs/ai-llm-host-provider.md for the dedicated demo. Source acceptance pending.

## Native and Lua match queries

Include `engine/game/GameQueries.h` and `engine/sim/Simulation.h`. Use a configured game world.
The roster and economy components are authoritative. Reacquire borrowed definitions after restore.

```cpp
bool enemies(const aiverse::World& world, uint8_t a, uint8_t b) {
    return aiverse::game::hostileSides(world, a, b);
}
```

| Read | Declare |
|---|---|
| hostileSides | PlayerRoster resource, PlayerInfo components |
| mapLevel, mapHeight, connectingLanes | GameState resource |
| maySend, laneLength, matchScreen, withinScreen | GameState, RoutesConfig and RulesConfig resources, Statuses and SendGate components |
| abilityAvailable | RulesConfig and SideRoster resources, PlayerEconomy, SideDeck and SideAbilities components for a player |
| scriptCommands, scriptCommandCooldown | ScriptCommandsConfig, PlayerRoster and ScriptCooldowns |

Use `abilityDefinition` only with a valid index in the player's ability list. For cooldowns pass the
current simulation tick and tick rate. Slot 0 is passive neutral and slot 255 is hostile neutral.
