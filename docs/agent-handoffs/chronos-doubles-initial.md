# CHRONOS doubles · 5.2.0 · Q4

Gameplay, branch `feature/aiv520_chronos`. The roadmap under gameplay uses
`chronos-doubles`. Q4 stays partial. PALIMPSEST, PARALLAX and FOLD wait in this
order and require separate worktrees, plans and acceptance.

## Delivery record

1. Extend the existing portals-rewind package with a bounded data-only clip
   of accepted commands on an ECS entity. One source, one action or idle
   per tick. Rebind the issuer and self-target to a live double. Recheck
   entity generations and refuse control commands, time overflow and duplicate
   steps. Prove save, restore, deterministic hashes and malformed-data rejection.
2. Connect opt-in ECS capture, spawn and playback with declared accesses
   and authoritative permission checks. Handle changes in geometry,
   inaccessible targets and command rejection in the current world.
3. Exercise multiple simultaneous doubles, rolling windows, rollback,
   replication, saved games, two native hosts and combined interactions.
4. Add authored limits, Studio, graph and MCP workflows, examples, budgets,
   captures and a playable demo before claiming readiness.

Stage 1 has no new dependency on the debugger or snapshots. The command owner
retains admission and effects. The library produces proposals only. No raw device
input, gameplay mutation or global timeline rewind. No changes to existing saves.

## 2026-12-20 · scope

Base 0c0323c6cefabc7805e8ce271ebb2d856bb664c9 matches local 5.2.0. Planning commit 47cbc1636a788fb03a2aeaa6fb65016d8dfc5cbb added this delivery record,
`docs/features/chronos-doubles.json` and `docs/agents/feature-policy.json`.
Checked the unique in-progress gameplay roadmap target and ran
`python3.12 tools/agents/check_feature.py docs/features/chronos-doubles.json` and
`git diff --cached --check`. Both passed. Native, CI and Mac quick NOT RUN at
the planning stage. No runtime or format change. Next implement stage 1.

## 2026-12-20 · bounded command clips

Code 75fa16c1b971f3f6e5931820dbfb6292bd6a13db on `feature/aiv520_chronos`,
synchronized with local 5.2.0. All paths are listed in the feature manifest.
`libraries/include/aiverselib/mechanics/portals-rewind/Chronos.h` adds
`recordChronos`, `startChronos` and `stepChronos` in portals-rewind 0.2.0.
The 30-second ring supports 1..120 ticks/sec. Record kind 176 is additive,
same numeric mode only. No global replay format, host or network changes.

Release CMake and CTest passed 1/1 from this clean commit. Reproduce the exact
build and test with argv from `docs/evidence/chronos-doubles-520-stage1.json`
using a dedicated external BUILD_ROOT. The initial evidence attempt detected
line-ending-only generator output. Restored unchanged files before recording.
Also passed on Mac with
`clang++ -std=c++20 -Wall -Wextra -Werror -pedantic -I. -Ilibraries/include -DAIVERSE_NUMERIC_FLOAT=1 -DNDEBUG -fsanitize=address,undefined tests/libraries/chronos_tests.cpp -o "$BUILD_ROOT/chronos-float"`
and `"$BUILD_ROOT/chronos-float"`. These test rolling capture, rejected inputs,
skipped ticks, command remapping, stale generations, replay after load and
invalid bytes. No performance or integration claim.

Passed with python3.12: `tools/skills/catalog.py check`, `tools/libraries/catalog.py check`,
`tools/skills/audit.py --strict`, `tests/skills/catalog_test.py`,
`tools/genre/check_registry.py`, `tools/layers/check_layers.py`,
`tools/site/build.py check`, and `tools/agents/check_feature.py docs/features/chronos-doubles.json`.
Full `tools/skills/policy_packages.py` regeneration exposed historical
unrelated stale entries including Railways.h. Retained only the generated
portals-rewind changes, restored all other packages, regenerated the skills
catalog and ran the checks above. Reconcile stale package sources before a
global policy regeneration.

NOT RUN: full library and native consumer suites, root CTest, two hosts, network,
editor, GPU, web, mobile, Windows, CI and merged-tree Mac quick. Local work only.
Next wire the ordinary command owner and declared ECS systems for actual
spawn, rejection and cleanup. Test a newly closed door. Host must exclude
recursive grants and check command types, action payloads and permissions.
Q4 is partial. No release, demo or publication.

## Stage 2 delivery · Q4

Roadmap gameplay/chronos-doubles is in progress on 5.2.0. Extend the package
with an opt-in ECS adapter, declared command access, persistence and two
ordered systems. Exercise the actual Simulation loop with changed door access,
competing actors, replay after restore, generation checks and release on despawn.
The owner supplies its normal action handler and installs safe spawn components.

## 2026-12-20 · stage 2 · Q4 returned

Code `079bbbb2933eea50ca5bee20b825fc7f1d03ee73` on feature/aiv520_chronos.
Hand Q4 back to the integrator now for 5.1.0 acceptance priority. Keep
gameplay/chronos-doubles partial on 5.2.0. No subsequent Q4 area started.

`libraries/include/aiverselib/mechanics/portals-rewind/ChronosEcs.h` adds
explicit access, recording and spawn helpers and playback/cleanup installers.
`Chronos.h` now validates archive input. Same record 176 layout. Native schema
chronos.clip v1 requires opt-in registration at both ends. Existing hosts
retain their original save contract. See the skill, mechanics guides, both
CMake registrations and the complete path list in the feature manifest.

Mac Release CTest passed 2/2 on this clean code SHA. Exact commands and log in
`docs/evidence/chronos-doubles-520-stage2.json`. `tests/libraries/chronos_ecs_tests.cpp`
runs Simulation with a shared admission function for player and doubles,
checks a sliding door's current panel against the arrival bounds, changed owner,
two doubles competing over a lever, release on expiry and source loss, no extra
external inputs, no access violations, COW rollback and binary restore parity.
This tests destination admission, not continuous locomotion.

Passed python3.12 checks for tools/ecs/check_ecs.py, tools/skills/catalog.py check,
tools/libraries/catalog.py check, tools/skills/audit.py --strict,
tools/genre/check_registry.py, tools/layers/check_layers.py,
tests/skills/catalog_test.py, tools/site/build.py check,
tools/agents/check_feature.py docs/features/chronos-doubles.json.
Stage 1 evidence retained for history only.

Next test a second native host and actual movement, cancellation on external
destruction, replication/reconnection and the two-lever safe. The host owns
permissions and actor initialization. Do not remove a held actor outside its
release path. Studio, MCP, web, mobile, CI, full consumers, stage 2 sanitizer
and float runs and merged-tree Mac quick NOT RUN. No release or main merge.

## Stage 3 scope

Resolve simultaneous attempts in stable actor order and support early cancellation.
Resume Q4 from 9e8e8f28d1. Verify the per-source cap, a second locomotion host,
exclusive pressure levers, vault timing, save/load, owner cancellation and release.
The dispatch owner retains the only item reservation. Keep the existing roadmap
item in progress. No website or demo in this stage.

## Stage 3 · Q4 returned

Code 6528693f3161e04400accea4eb87a779a95583ee on feature/aiv520_chronos.
ChronosEcs.h in libraries/include/aiverselib/mechanics/portals-rewind
now offers cancelChronosDouble and dispatches simultaneous actors by packed
handle. Player commands run first. The host still owns authorization and
grants. Use cancellation before external removal so cleanup can release
every held object once. See tests/libraries/chronos_ecs_tests.cpp and
chronos_vault.inc for the second host. The tests use stepMotion, reverse
the dense pool, race two doubles and the player, cancel one copy and
reload between lever actions. The vault opens on the same tick and final
checksums match. The existing door, clip cap and release regressions passed.
Documentation is in both mechanics package guides and the portals-rewind
skill and generator. Next check a real reconnect and scheduled input delay.
A fresh Simulation loading a save covers local restoration only.

Mac Clang with ASan and UBSan passed in fixed and float modes on the recorded
commit. Exact commands and output in docs/evidence/chronos-doubles-520-stage3.json
and its .log.txt. Python 3.12 skill catalog and manifest checks passed.
No full CTest, CI, linked network, other platforms, WebGPU demo or merged-tree
Mac gate in this stage. No main integration. Return Q4 to the integrator
after this increment of the 5.2.0 queue.

## Host delivery · 5.2.0

Admit delayed spawn commands once with live authority and a persistent sequence. See time-host-520.md.
