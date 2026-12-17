---
name: aiverse-lua-gameplay
description: Gameplay in AIVERSE is C++ (project native modules); Lua only for UI logic and LivePatch previews. Port existing simulation Lua to a native module, keep the outcome identical, and audit projects with lua_policy.py.
---

# Gameplay logic: C++, not Lua

Owner rule (2026-12-05): **gameplay logic is C++ through the native API; Lua is allowed only for UI logic.**
Order of preference for a mechanic: data blocks (`rules_schema`, engine and `AIVERSE::libraries` mechanics) ->
project C++ module in `native/` (`docs/native-modules.md`). Never add new simulation Lua (`rules.json` / map
`"scripts"`). Lua stays for `ui/` scripts, view scripts that present events, LivePatch previews that are never
persisted (`docs/livepatch.md`) and Debug-only Lua twins of C++ modules (`native/<module>/<id>.twin.lua`, LivePatch
Stage 39): a duplicate kept equal to the C++ by a per-tick parity check, so paused phones can preview logic edits
through `lua:<id>`. A twin is never loaded by `"scripts"` and never replaces the C++. The rule and its one exemption (`tests/checksums/games/lua_lab`, the fixture of the
Lua API that remains): `docs/lua-coverage.md`.

## New gameplay
1. Module: `native/CMakeLists.txt` with `aiverse_native_module(ID ... VERSION 1 ENTRY ... SOURCES ...)`, listed in
   `rules.json` `"nativeModules"` (`docs/native-modules.md` Quick start; scaffold: `skills/core/aiverse-native-scaffold`).
2. Player commands with a button / hotkey / map click / HUD `send`: rules `"commands"` with `"native": "<module id>"`,
   handled by `NativeModule::scriptCommand` (arguments via `scriptArgIndex`).
3. Actions: `GameCore::unitsOf`, `orderUnits`, `declareVictory`, `setVar`, `addBuff`, `transformUnit`,
   `setUnitOwner`, `postMessage`, `applyCommand`; events from `sim.events()` in `tick`. For new typed state use
   `NativeSystem::create<Logic>` with registered resource IO, tickAccess and commandAccess
   (tests/game/native_system.cpp). Preserve ordered v1 scalar streams with NativeSystem::ported
   and bounded counter fields. For existing array codecs use NativeSystem::encoded and verify
   byte parity, malformed input handling and checksum cost. Use NativeSystem::installer when setup already registers ECS systems.
   Legacy twins use NativeState. Use the project's numeric mode,
   `sim.rng()` and stable order.
4. Build a host with the project's modules (`native_status`, `native_build`, Studio **Build -> Project C++ modules**);
   generic hosts report `missing_native_modules` with `reportMissingNativeModules: true`.

## Porting a project's simulation Lua
1. Baseline first: run the Lua version headless with fixed seeds, bots and scripted commands; record winner, end
   tick and a gameplay digest (harness: `tests/lua_port_parity_test.cpp`).
2. Port each handler; keep the Lua order inside a tick (`every` before events, events in emission order;
   `on_start` = a started flag; `game.after` = a stored tick).
3. Replace `"scripts"` with `"nativeModules"`, add `"native"` to the rules commands, delete the Lua.
4. Rerun the harness: same outcome (the full `Simulation::checksum` differs by design: ScriptStore vs native ECS resources).
   Save/restore mid-match must continue identically.
5. `python3 tools/agent_bridge/lua_policy.py <project>`: no errors.

Runtime library: none. Workflow over the native module API, the headless harness and the policy audit.

## Reading existing Lua data from native systems

For an existing script fixture or preview, include `engine/game/Script.h` and declare `.read<game::ScriptData>()`.
After `scripts.flush`, use `game::hasScriptDataKey(world, entity, "marked")` with a const World.
A false value is present. A stale entity is absent. Check the script_data CTest for same-tick reads and rollback.

## Reading seats

For a native port of an existing player query, declare `.readResource<PlayerRoster>().read<PlayerInfo>()`
and call `game::playerInfoAt(world, slot)` before narrowing the slot. Check for nullptr first, then
read the team or alive flag. Re-query after rollback. See [the example](../../../docs/native-modules.md#read-a-player-seat).

For a native port include `engine/game/GameQueries.h`. Match the declared reads in
[match queries](../../../docs/native-modules.md#native-and-lua-match-queries) and pass a configured
world to hostileSides, mapLevel, abilityAvailable and scriptCommands. Query Lua without a module
pointer in the script_data test. Run `python3 tests/game/script_queries.py` after binding changes.
