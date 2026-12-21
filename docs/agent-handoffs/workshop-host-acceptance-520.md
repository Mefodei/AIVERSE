# Compiled GameCore host acceptance

## Plan for 5.2.0

Base `6693d65b73487f31e2851a8e62374f3304c92dd4`. Work in `codex/aiv520_host_acceptance`. The current actions fixture injects the module factory directly. Exercise the generated registry through the default GameCore constructor, check that the compiled route matches the reference tick by tick, and verify observable effects and rejection at the command boundary. Keep builds that do not link the Workshop usable and never report a compiled-host pass for them.

Compare the scope of each of the 19 cards with the [original plan](../gameplay/mechanics-5.2.md). Keep broader scenarios separate from this native project. Check the last in-window and first expired restore tick on the actual Workshop map. No changes to network state, the HUD, archive formats or performance tests.

## Stage 9f30767a7c4bd19f6c08249024a54f1099ffa71c

`tests/libraries/mechanics520_actions_tests.cpp` includes `tests/libraries/mechanics520_host_checks.h`. The new path instantiates the default GameCore with the compiled `project_mechanics` registry, compares every checksum and executed command with the reference and checks a second sequence against the actual ECS and MapGrid. Registry absence skips only the compiled section by default. The explicit acceptance option requires the linked project.

A broken panel gets no new samples. Eviction on write alone allowed a stale debris claim to restore after loading. Before the fix a restore at age 60 advanced the action receipt. `libraries/include/aiverselib/mechanics/portals-rewind/Palimpsest.h` now checks that the sample is at most the current tick and its age is strictly below the configured window. `libraries/include/aiverselib/mechanics/project/TimeActions.h` checks this before mutation. Two fresh loads start from one snapshot at age 59. Immediate restoration consumes the claim and debris. Waiting one tick preserves the broken state, claim, debris and receipt on rejection. No archive layout change.

## Scope of the implementation check

| Mechanic | Compiled Workshop in this stage | Other native checks and limits |
|---|---|---|
| CHRONOS | An echo requires a recording, moves without Unit or Owner authority and is then removed. | Delayed authority, replay protection, contention and the vault were tested in the CHRONOS hosts. |
| NEXUS | A pulse leaves 85 and 95 HP. When FOLD separates the pair, a new pulse fails without damage. | Heat, movement, damage and body impulse have separate channel tests. |
| OATH | Equipping one item clears reward mask 4 and costs 10 HP. Repetition fails. | Inventory tests cover rejected and forced transactions and once-only revocation. |
| POLARIS | The stand pulls and holds the runner, repels on polarity reversal and releases its target. | The Scene fixture checks CIRCUIT power, bounded acceleration, a real grip and deletion. The cards use character motion. |
| RESONANCE | 100 Hz keeps the grip. 160 Hz produces one rising edge and reverses the pole. Stop clears the drive. | Separate threshold tests cover CIRCUIT, SHATTER and ECHO. Workshop does not demonstrate cavity discovery. |
| UMBRA | A held runner refuses a competing pin. After the grip ends, a pin stops commanded movement until released. | Projected support, generation loss, blocked motion and light handover use the physics fixture. |
| PARALLAX | Far and near move a panel to depths 8 and 4. Far preserves its mass and refuses a redundant request. | Spatial tests cover support generation, occupancy, mass policy and navigation. |
| PALIMPSEST | One debris claim restores a panel with 80 health. A second spend fails. After load, age 59 succeeds and age 60 fails. | A separate collapse fixture checks occupancy, support, collider and navigation commit. |
| FORENSICS | Interview raises knowledge to 6, ends contact and refuses a second grant. | Private custody, rejected transfer, disclosure and rollback use separate inventory fixtures. |
| GLYPH | An unknown phrase fails. Learning succeeds once, then the phrase blocks and clears a real MapGrid cell. | Observation, authorization and lock checks also run in the gate fixture. |
| FOLD | A closed seam blocks transfer. A remote crossing breaks NEXUS reach and the return lands at (7, 7). | The portal fixture checks region residency, revision, visibility, navigation and crossing. |

The right column uses previous [time and spatial](../evidence/time-host-520.log.txt), [rules](../evidence/rules-host-520.log.txt), [physics](../evidence/mechanics520-physics-host.log.txt) and [27-test owner matrix](../evidence/mechanics-520-host-matrix.log.txt) runs. Those policies do not all have Workshop cards. The implementation entries for the 11 corresponding manifests under `docs/features/` distinguish the two scopes. The [roadmap](../gameplay/mechanics-5.2.md) retains the separate content, platforms and release work.

## Reproduction and evidence

Use an engine build with `examples/native/mechanics520` selected and run the actions test from the repository root.

```sh
"$BUILD_ROOT/aiverse_mechanics520_actions_tests" --require-compiled examples/native/mechanics520
```

[Recorded commands](../evidence/workshop-host-520.json) and [output](../evidence/workshop-host-520.log.txt) use isolated executable names and shared read-only engine archives. On Mac Debug arm64 Fixed the actions test and Workshop were compiled from the stage sources using the actions target flags and the generated registry. On Mac Debug x86_64 Float the script data target supplied compatible flags and archives. The run rebuilt the test, Workshop, generated registry, Native and ScriptCommands objects. Each linked binary passed all 19 cards, 160 matching ticks within its own numeric mode, command history, access audit and the loaded window boundary. The original reference and AI checks passed too. The arm64 test linked without Workshop and registry objects printed SKIP for the compiled section and passed the reference tests.

A direct standalone compile of `tests/libraries/palimpsest_tests.cpp` initially omitted SpatialWorld link dependencies. Rebuilding with the same two target link lines and substituting the standalone test object resolved them. Both `"$BUILD_ROOT/pali-fixed"` and `"$BUILD_ROOT/pali-float"` passed exclusive debris, structure, collider, link, collapse, occupancy, generation, gaps, eviction and persistence checks.

Next, run the actions target with the generated Workshop registry on the integrated branch. This stage did not run a remote deployment, platform sweep, performance check or merged-tree Mac quick gate.
