---
name: aiverse-project-mechanics
description: Configure eleven opt-in map components in the Studio Inspector or over MCP, then exercise the linked GameCore commands and check the saved Workshop map.
---

# Author map mechanics

Use this workflow for initial component settings and native command cards.
For a new simulation rule, start with the component owner instead. Search
`tools/skills/catalog.py` for the owner and read the selected recipe.
Use `aiverse-portals-rewind` for movement echoes, structural history and
seams, `aiverse-physical-interactions` for perspective placement,
`aiverse-ecs-impact-damage` for damage links, `aiverse-tag-conditions`
for vows, `aiverse-society` for witness knowledge and
`aiverse-object-interactions` for signs. The physical policies are
`engine/mechanics/Polaris.h`, `engine/mechanics/Resonance.h` and
`engine/mechanics/Umbra.h`.

## Start with the map

Copy `examples/native/mechanics520` to a disposable project for experiments.
The object entries in `examples/native/mechanics520/maps/workshop.json`
carry a `components` dictionary. Component IDs are case sensitive. Use a
spawned ECS entity. A static collider cannot own these components. Several
different components can share one entity. Inspect
`examples/native/mechanics520/rules.json` for source types and argument schemas.

| Component | Example configuration | Exercise in a fresh match |
| --- | --- | --- |
| Chronos | Runner, `maxDoubles` 2 | Send `chronos_move` to a nearby point, wait 10–20 ticks, then `chronos_echo`. The copy has no player rights. |
| Nexus | Runner and witness, `channel` 7, runner `shareBps` 2500 | Send `nexus_pulse` from the runner while the pair is nearby. Expect 85 and 95 HP. |
| Polaris | First stand, `maxForceN` 75 | Use `polaris_engage` on the runner. Check movement, then `polaris_release`. |
| Palimpsest | Panel, `historyTicks` 60 | Use `palimpsest_break` and `palimpsest_restore` inside that window. |
| Oath | Runner, `durationTicks` 90 | Use `oath_equip` before expiry. The forbidden item revokes the reward and costs 10 HP. |
| Resonance | First stand, `naturalHz` 160 | Send `resonance_drive` at 160 Hz, observe the pole change on the rising edge, then `resonance_stop`. |
| Parallax | Panel, `maxScalePercent` 250 | Alternate `parallax_far` and `parallax_near`. Check the board depth and size. |
| Forensics | Witness, `credibility` 800 and `shareEvidence` 1 | Use `forensics_interview` from the runner on the witness. Check the runner’s knowledge. |
| Umbra | First stand, `halfWidthCm` 500 | Release the magnet before `umbra_pin` on the runner. Then use `umbra_release`. |
| Fold | Panel, `exitOffsetM` 12 | Use `fold_toggle` on the panel, then `fold_cross` from the witness targeting the panel. A closed seam rejects crossing. Reopen and retry. |
| Glyph | Runner, `knownSigns` 1 | Use `glyph_learn` and `glyph_toggle` from the runner on the friendly gate. Check passage. |

## Edit and verify

1. In Studio select the first stand in the Workshop Inspector. Use the
   component picker for a missing component. Edit the POLARIS maximum force
   from 75 to 123 N. Undo and redo, save the map and reopen the project.
   Use the current card scope for `studio.setProperties`. On conflict,
   refresh the selection and reconcile changes before trying again.
2. To perform the same edit over MCP, start again with an unmodified copy.
   Call `mechanic_list` with an empty object for the current IDs, field
   keys, ranges and defaults. Read `mechanic_get` with
   `{"entityId":"entity:2","componentId":"Polaris"}` in this sample.
   Resolve the actual entity in a different project. Check `present`
   because an absent component also reports its defaults.
3. For `mechanic_set` pass both IDs, the returned `map` and `revision`,
   and `"patch":{"maxForceN":123}`. Use a nonempty patch of known integer
   fields within the listed bounds. Strings, booleans and fractional values
   fail. Re-read after edits, undo, redo or a stale revision. For deletion
   use `"remove":true` without a patch on an existing component. Call
   `map_save`, reopen and read back the config.
4. Start a new match to consume the saved map. Map settings seed the owners
   at setup. An in-progress snapshot restores the active ECS state. Keep
   accepted actions and timers in the owner's tick order. Compare restored
   and uninterrupted runs with the same numeric mode, rules and module.

## Native host and checks

Use `examples/native/mechanics520/native/CMakeLists.txt` and
`examples/native/mechanics520/native/Workshop.cpp` as the host example.
Add `{"id":"project_mechanics"}` to the rules’ `nativeModules` array and call
`aiverse_native_use_mechanics(aiverse_native_project_mechanics)` after
`aiverse_native_module`. The module factory is `createProjectMechanics`
in `libraries/include/aiverselib/mechanics/project/ProjectMechanics.h`.
The shared schema lives in `engine/mechanics/MechanicDocument.h`.

Use InputFlow for player activation. For programmatic commands resolve
the card by ID with `scriptCommandIndex` and submit a `kCmdScript`
through the simulation as in `tests/libraries/mechanics520_actions_tests.cpp`.
Keep the issued tick, source, seat, sequence and typed arguments.
GameCore and the owners enforce permissions, ranges and replay ordering.
Never write gameplay state from an editor or preview callback.

With the matching binaries in `$QA_BIN`, run from the engine checkout:

```sh
python3 tools/mcp/test_mechanics_stdio.py "$QA_BIN/aiversemcp" "$QA_BIN/aiverse_mechanics520_project_tests"
"$QA_BIN/aiverse_mechanics520_actions_tests" examples/native/mechanics520 "$BUILD_ROOT/actions.rpl"
```

See `examples/native/mechanics520/README.md` for native build, replay and
Studio checks. This workflow does not provide graph definitions or a renderer.
It has no runtime library or CMake target of its own.
