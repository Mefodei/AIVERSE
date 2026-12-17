# E8 · Computer player state

Branch `feature/aiv616_device_report` after the previous squash. Sync
`e518320c17f8a89a015706e41aae47eeae597ec6` matches the entire tree at
`d43151bdffd221e29178d9a7059c2a99e1f1d7a2`. Kept the landed roadmap and
both generated feed files. No active ComputerPlayer PR or competing
E8 worktree found. The registered controller extension and the built-in
policy both run before step, only where the host generates input.

Move RNG, timers, terrain, waves and controller ownership onto the seat.
Remove the extra list of locally controlled seats. Keep sidecar versions
1–4 readable, preserve simulation hashes and replay via commands. Test
fresh load, rejected loads, deep and copy-on-write snapshots, late
confirmation and two simulators using one host descriptor.
Use the existing commander package and focused Mac objects only.
No new compute algorithm or changes to the shared GPU inventory.

## 2026-12-17 · E8 implementation and focused checks

Plan `d6950b43846a1d8293e635e13fe87a3745e2cceb`.
Implementation `3ea4e5a55aa26d30284634fefc61b9ce1e7e2c39`.
Sync `e94ed56b4ebd6a6d79e8c724c46e34e135fc12f4` incorporates
`08bcf4323df35bcc79960bf6eb946b77d1edd8e0`. That upstream change touched
instructions, documentation and site data. Regenerated the conflicting
live site JSON from both roadmap changes.

### Ownership

- `engine/game/ComputerPlayer.h` holds the seat data and a descriptor with
  initialization parameters. `ComputerPlayerSystem.h` borrows the component
  during one decision. ComputerPlayer, Tactics, Fidelity, Originals, MechAI
  and the disabled policy now share that host. No second mutable bot list in
  GameCore. BwAI reads local ownership from the seat.
- `engine/game/ComputerPlayerHost.cpp` stages the archive before installation.
  Registered controller data stays in the seat via the existing clone interface.
  The virtual plugin API tracked under 3.3 stays in place. The behavior
  planning libraries can address the same world and entities. This migration
  adds no GOAP planner or second source of decisions.
- `engine/game/Save.cpp` accounts for the host-only pool and clears it on a
  successful disk load. The legacy v4 payload still accompanies the save.
  Session peers and replays use commands. Ordinary SimSnapshot loads rewind
  memory. The policy resource in `engine/sim/Simulation.h` contains only a
  function pointer. `engine/net/Rollback.cpp` keeps current producers on
  network correction because the local inputs have already been submitted.
- Client match, LivePatch, Lobby, netbot, headless and library examples use
  the simulation explicitly. Release temporary and transferred seats.
  `libraries/include/aiverselib/bots/Commander.h` now requires the simulation
  in both save and load. Package 0.2.0 documents this source API change.
  See `docs/ai-controllers.md`, `docs/bots.md`, `docs/game-format.md`
  and `skills/ai/aiverse-bots-commander/SKILL.md`.

### Local verification

Mac x86_64 deterministic Debug. Serial compilation with matching CMake
flags and a private GameCore PCH. Rebuilt the game archive because the
GameCore layout changed. Reused the other compatible libraries and linked
the changed Rollback object first. No shared cache writes.

- Isolated CTest registration using the original library executable source,
  installed skirmish template and Debug flags. `./run-tests.sh --no-build
  --jobs 1 --build-dir "$E/ctest" --filter "^library_aiverse_bots$"`
  passed 1/1. Covers deep and COW rewind, v1–3 default payloads derived
  from an empty v4, bad archives, seat transfer, two network corrections,
  scripted AI, clone isolation, preset validation and 300 ticks after load.
- Across seeds 1, 2 and 3, 900 ticks on skirmish valley each, the checksum
  logs, tick-400 disk bytes and bot payloads matched the pre-change cached
  executable byte for byte. It was an existing binary, with no independent
  build SHA recorded. Loading each old save gave the original final hash.
  Replays consumed 39, 38 and 39 commands with 45 checkpoints each.
  `--verify-restore-at 20 --verify-restore-ticks 300` passed on seed 3
  for snapshot, same-world disk and fresh disk continuations. The check
  now includes exact commands and bot payloads alongside per-tick hashes.
- A focused local runner linked the real BW controller sources and five
  cases from `games/bunker-wars/tests/BwAITests.inc`, `tests/tests_editor.cpp`
  and `tests/tests_world.cpp`. Bwai deterministic and restore, skirmish and
  metaltide disk continuation, scripted controller and map player presets
  passed with 51 checks and zero failures. The full root executable was not built.
- C++ syntax passed for the client match, LivePatch, Lobby, netbot,
  lua_port_parity_test, tests_world, tests_editor, both library examples,
  disabled ComputerPlayer and its host. The initial showcase probe missed
  the target-specific engine root macro. It passed with that definition.
  Two existing unused lambda capture warnings remain in LivePatch.
- Tools for ECS debt, layers, library catalog, strict skills and partial
  feature compliance passed. Updated the existing RU/EN ECS roadmap.
  Local feed and site validation passed for 310 entries. The encompassing
  ECS item remains in progress.

Next, record clean-commit evidence. The integrator owns the merged Mac
quick, cross-platform verification and final squash. No CI, publication,
push, main update or shared GPU catalog change here.

### Clean-tree report

`cf617743f0cd6a12415c3a31763e132779dcda34` passed the recorded rerun.
`docs/evidence/ecs-e8-computer-player-mac.json` and its log cover the
focused CTest, the pre-change byte comparisons, old save continuations,
record/replay, three restore paths, ECS, dependency, recipe, catalog and
site checks. The five additional native cases and syntax checks above ran
separately. Final hashes for seeds 1–3 were `4da70ab80df17d24`,
`1092fc263dc432c8` and `c37f0070fb8ef53e` respectively.

The external test directory `$E` contains the isolated CTest registration,
the three pre-change save pairs and logs, and the linked Debug executables.
`$T` is the configured template root. Keep the shared manifest platform
gate pending. Mac quick NOT RUN here by integrator request.

### Local input policy and API review

The strict audit of `e262c4402f13b6b75bf0f1b695c77b5797af2e5d`
reported shared header ownership with MARKUP, Studio profiling and the
native sample port. MARKUP has an active owner. The prediction policy
only concerns the local producer and RollbackSession.

`2f622e51ddec5347d9d94bb96a8bf3c25fc18ad5` moved the policy above from
`Simulation.h` to `engine/sim/LocalInputHistory.h` and included it only
in those two translation units. Simulation.h matches upstream exactly.
Rebuilt both objects and relinked both focused executables against the
unchanged game objects. Repeated the E8 verification on this commit.
`docs/evidence/ecs-e8-input-history-mac.json` is the current report.
The prior report remains for the first stage.

GameCore no longer owns the local slot registry. The API review in
`docs/features/gameplay-lua-to-cpp.json` covers the removed methods and
the explicit destination in `tests/lua_port_parity_test.cpp`. Validate
the 11 native projects against the checked-in post-E1.1 baseline.
This baseline comes from the C++ port after seat allocation changed.

### Native sample parity

Rebuilt `aiverse_lua_port_parity_test` and all 11 project rule units
serially with the current game and host objects. On the clean report
commit `f61d5b1cda6e9b35a4812f5482089ea4e8988373`, running
`"$E/lua_port_parity_test" . --expect tests/lua_port/baseline.txt`
passed all 33 expected outcomes and the fresh-world per-tick restores.
The checked-in baseline was unchanged. Evidence lives in
`docs/evidence/ecs-e8-native-port-parity-mac.json`. Both affected feature
manifests reference current reports. Older gameplay checks remain linked
as historical evidence. Platform checks and the native sample web
publication stay pending for MAIN. No changes to the other owner branches.

### Integrated progression checkpoint

On 154aede034 the aggregate Mac test failed in tests/tests_progression.inc
after 200 ticks of resumed play. The disk test restored the simulation only.
Use the existing host checkpoint for the same seat as in the Lua parity
runner. Keep the simulation checksum, Lua, seeded choices and snapshot
rollback checks intact and compare continued bot checkpoints as well.

At da2bd1e1b1c506db95482b960637271c865a4df9 the focused Mac case
progression_bot_choices_determinism_save_rollback_and_lua passed 17 checks.
Recompiled tests/tests_gameplay_kits.cpp using the deterministic Debug
flags from the combined build and relinked the aggregate test objects
with that object replaced. An initial mixed-checkout include path caused
a duplicate NumericMode definition. The clean include set compiled
and linked. Repeat via CMake and the full Mac suite. No runtime, save
format or checksum algorithm changed.

### Wave-era native project comparison

The Mac build on 154aede034 reported six mismatches in lua_port_parity.
Compare the original pre-port sample rules from 601497adf9d1cc86eead93a6b849098acf0a3533
and the current native projects on the same deterministic engine before
refreshing tests/lua_port/baseline.txt. Require matching outcomes across
all 11 projects and all three seeds. Keep packed handles in the digest.

84865262f9 refreshed the six wave-sensitive outcomes from the original
Lua sample projects. Export the eight sample directories and three demo
directories listed by projects() in tests/lua_port_parity_test.cpp from
601497adf9d1cc86eead93a6b849098acf0a3533 into OLDLUA. PARITY_EXE is the
Mac deterministic aiverse_lua_port_parity_test. The recorded command in
docs/evidence/release50-original-lua-parity.json checked both roots against
the same baseline, 33 of 33 matches each. Adjusting just the hash indices
in a separate diagnostic did not reproduce the six older outcomes. Slot
allocation can also change the tick on which a unit is processed. No
normalization or change to the tested digest was applied. The prior baseline
remains available at 19b2fde928. The CMake-built aggregate rerun passed
280138 checks after the progression checkpoint fix.
