# Mechanics Workshop · 5.2 development

This native AIVERSE project loads eleven opt-in mechanics from one map. Use the workshop to edit component properties, run the map and verify simulation persistence. The interactive examples live in [the lab](../../../demos/mechanics520/).

## Choose an action with an AI graph

[WorkshopIntent.h](WorkshopIntent.h) connects the existing behavior tree runtime to the same 19 commands used by the manual cards. This is an opt-in example for an AI controller. Opening the map still leaves the player in control.

1. Load [ai/workshop.json](ai/workshop.json) with `aiverse::lib::readAiPlanning`. Its root selector tries the children in authored order. The stable action IDs follow the array in `workshop::actions`. Action 1 is Record move and 2 is Replay move.
2. Offer at most one populated script command per action for a single seat and tick. Use the script registry for the command index. A fact bit means that an offer is present. For example, 3 makes both actions 1 and 2 available. Unavailable intents fall through to the next child.
3. Call `workshop::propose(tree, sim.world(), seat, sim.tick(), offers)`. Submit the selected command through the usual simulation path if present. The proposal preserves arguments, selection and target. Ownership, current target validity and application stay with GameCore. Replays use the admitted input stream and do not reevaluate the graph.

To change priority, open the AI graph named `workshop` and reorder the selector children. In MCP, use `ai_graph_get` for `original` and `ai_graph_list` for `projectLifetime`. Pass these unchanged as `expected` and `expectedProjectLifetime` to `ai_graph_set`, then reopen. The `ai_graph_mcp_stdio` test switches the first two children in a temporary project and checks the new choice in C++. The `mechanics520_actions` test compares graph-selected and direct commands across 160 ticks.

GPU-TWIN: exempt — bounded selection among at most 19 commands delegates planning to the existing AI runtime. No new bulk simulation kernel or saved state.

## Run the project

From the engine checkout with the build volume configured, select the native module when configuring the host.

```sh
build="$BUILD_VOLUME/AIVERSE-builds/workshop"
cmake -S . -B "$build" -DAIVERSE_NATIVE_DIR="$PWD/examples/native/mechanics520/native" -DAIVERSE_BUILD_TESTS=ON
cmake --build "$build" --target aiverse_headless aiversemcp aiverse_mechanics520_project_tests aiverse_mechanics520_actions_tests
"$build/aiverse_mechanics520_actions_tests" examples/native/mechanics520 "$build/actions.rpl"
"$build/aiverse_headless" --project examples/native/mechanics520 --replay "$build/actions.rpl"
"$build/aiverse_headless" --project examples/native/mechanics520 --max-seconds 8 --seed 41 --record "$build/workshop.rpl"
"$build/aiverse_headless" --project examples/native/mechanics520 --replay "$build/workshop.rpl"
python3 tools/mcp/test_mechanics_stdio.py "$build/aiversemcp" "$build/aiverse_mechanics520_project_tests"
```

The first replay contains 27 commands and compares all 160 ticks. The second runs the map without commands to check the baseline. Keep the same working directory when recording and replaying relative asset paths.

## Try the action cards

Start the client with `--lang ru` for Russian names, cards and targeting prompts or `--lang en` for English. Both languages send the same commands.

Use a native game client built with this project's module and the normal command UI. Select one object owned by the Workshop player. The command card supplies defaults for scalar arguments. For a point or a target, pick it on the map. All 19 definitions are in `rules.json`.

| Select | Cards | What to try |
| --- | --- | --- |
| Runner | Share damage, Equip forbidden item | Pulse once while the witness is nearby. The two health totals become 85 and 95. Equip before tick 90 to lose the vow and another 10 HP. |
| Runner | Interview witness, Learn gate sign, Speak gate phrase | Interview the witness, then learn the missing sign at the friendly gate. Repeat the phrase to reopen the gate. |
| Test stand | Link magnet, Release magnet | Pick the runner. Watch the runner move toward the stand, then release it. |
| Test stand | Drive resonator, Stop resonator | Drive at 160 Hz to flip the pole when the level first crosses the threshold. |
| Test stand | Pin shadow, Release shadow | Release any magnet first. Pin the runner in the projected shadow and then release it. |
| Runner | Record move, Replay move | Pick a nearby point and wait 10–20 ticks before creating a movement echo. |
| Seam and panel | Break panel, Restore panel, Place farther, Place nearer | Restore the broken support within 60 ticks. The placement changes the board's depth and dimensions on this stand. |
| Seam and panel, then Witness | Toggle seam, Cross seam | Close and reopen the passage on the panel. Select the witness and target the panel to cross. |

Restart the match to repeat one-time actions. The echo has a transform and motor without player rights. Placement and panel geometry belong to the local stand. Magnetic guidance needs a flat grid with synchronous movement. Holding uses the ordinary stun status and temporarily suspends other actions.

## Read the scene

[Initial layout](../../../docs/evidence/mechanics-520-client/idle.png) · [Active commands](../../../docs/evidence/mechanics-520-client/active.png) · [Shadow hold](../../../docs/evidence/mechanics-520-client/shadow.png)

Gold dots connect damage partners. A gold crystal above the runner marks the active vow. Green and amber bands show additional witness knowledge and a complete gate phrase. These indicators expose no testimony or decoded text.

Red and blue rings mark poles. Small cyan crystals trace a magnetic pull. A yellow ring follows resonance level and a violet ring marks shadow support. The purple figure replays the runner's recorded path. A mint block shows the remaining panel. The amber board changes depth and size. Cyan frames are open. Coral frames with a crossbar are closed.

All fourteen display types are optional. The active player's view derives them from ECS each frame, with a maximum of 128 time and geometry objects plus 128 other markers. Visibility follows the map's fog cells. Commands still target the original units. The six glTF meshes and the repeating tile were built for this example.

### Reproduce the client checks

Build with the same project module as above and enable `AIVERSE_BUILD_CLIENT`. On macOS, run these commands from the checkout.

```sh
cmake --build "$build" --target aiverse_client aiverse_mechanics520_view_tests aiverse_mechanics520_time_view_tests aiverse_mechanics520_input_tests aiverse_mechanics520_network_tests
ctest --test-dir "$build" -R '^mechanics520_(time_view|view|input|network)$' --output-on-failure
client="$build/AiverseGame.app/Contents/MacOS/AiverseGame"
python3 tests/libraries/mechanics520_capture.py "$client" "$build/frames" idle --frames 52
python3 tests/libraries/mechanics520_capture.py "$client" "$build/frames" active --frames 122
python3 tests/libraries/mechanics520_capture.py "$client" "$build/frames" shadow --frames 58
```

The capture fixture uses a temporary copy. The active and shadow runs add temporary view scripts that send ordinary commands. Shadow and magnet holds are mutually exclusive on one target. Input tests supply the picked unit or map point at the client boundary. Network tests use local transport and a delayed input frame with full and copy-on-write snapshots. Lockstep requires deterministic numeric mode. A float build skips this network case.

### Test the HUD on macOS

With the native Workshop module and client enabled, build `aiverse_mechanics520_controls_frame` and run `ctest --test-dir "$build" -R '^mechanics520_hud_' --output-on-failure`. The four tests use a 1440 × 880 hosted viewport in English and Russian. Mouse and touch events enter through GameClient. They activate all 19 cards, including two rapid toggles, and verify 20 accepted commands. They also check invalid targets and cancellation. Physical devices are outside this test.

## Two-player Workshop

For a two-human map, use [online/allocate.json](online/allocate.json) as the
base of the Online lockstep queue's `allocate` object. Supply the actual
deployed map descriptor, choose two one-player teams and configure the
two relay endpoints on the server. Keep these allocation settings on the
spare. The single-player map retains its computer opponent.

The Workshop shows confirmed state. At 20 Hz the five-tick input delay
requests execution 250 ms ahead. The updated health becomes visible on
the following step. Slow delivery can stall a client or move the command
to a later tick. This is a queue policy for the Workshop. Other projects
can use speculative rollback as before. Use the standard lease cadence
unless the control service can reliably sustain fast recovery.

See [online recovery](../../../docs/online-backend.md) for the two-client
fixture. Run `mechanics520_recovery_loss` to exercise both relays under
loss and compare the observations against a native replay.

## Edit a copy

Open the project in Studio. In the Inspector, select the first stand (entity index 2) and change the POLARIS maximum force from 75 to 123 N. Save the map and start a fresh match. The Inspector and the MCP workspace share the typed component definitions.

For MCP, call `mechanic_list` to discover fields, integer bounds and defaults. Read `mechanic_get` with `{"entityId":"entity:2","componentId":"Polaris"}`. Pass those IDs and the returned `map` and `revision` to `mechanic_set` with `"patch":{"maxForceN":123}`. Refresh after a conflicting edit. Use `"remove":true` alone to delete the component. Call `map_save` to persist edits. The stdio test uses temporary project copies.

For a live WebView test, also build `aiverse_studio` and set `STUDIO_BIN` to the Studio executable. Run the following in a graphical session.

```sh
python3 tests/studio_plugins/project_compatibility.py --studio "$STUDIO_BIN" --mcp "$build/aiversemcp" --mechanics-workshop "$build/aiverse_mechanics520_project_tests"
```

This checks all eleven Inspector cards on a copy. MCP changes the force to 110 N. The Inspector changes it to 123 N. The GameCore consumer reads the saved map and exercises NEXUS on both sides of a snapshot. A 20-point environmental hit costs the first runner 15 HP and its partner 5 HP. After loading, the same event is rejected. A new hit from the other direction costs both runners 10 HP each.

## Integrate with gameplay

Register the installer as in `native/CMakeLists.txt`, enable `project_mechanics` in the project rules and add component objects to map entities. Omitted fields use the schema defaults. The installer binds placed entities before play. For NEXUS, place exactly two partners on the same channel.

Maps without native action definitions keep the passive installer. In an active project, GameCore validates the command card and the module checks the live seat, source and target. The last accepted tick and sequence for each seat persist with the world. The action schemas are opt-in. Restore a match with the same project rules and map. Existing passive saves have no action state.

The shared damage pulse is explicit. To include a project's other hits, route an original hit through `deliverProjectNexus` and apply each resulting hit once through the damage owner. Do not feed shared damage back into NEXUS. Recording a CHRONOS double requires an authorized command. Keep physical input in InputFlow. Loading a map sets initial configuration. Restoring a running match uses the simulation snapshot and the same registered module. The workshop checks state and timers, without saving external controller or device state.
