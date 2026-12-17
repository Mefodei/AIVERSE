# ECS E4.3c and E4.1b · 2026-12-16

Local claude/project-thread-pmoarn. Source 040ed3fc8a33bda5774609e703621ba230d66266.
Base 9300a19aadee5713716c1c4d2ef5030b49d56f0c includes main 482ab96959bd21b7e2f6d0530452719a6f6ff656.
No push, PR or CI.

## Scope and compatibility

* engine/game/GameCore.cpp, GameCoreAccess.cpp, Script.h, ScriptEngine.cpp. Keep exactly one
  scripts.flush after scripts. The two systems must both run during a gameplay pause. Remove only
  the final im.flushData(sim) from ScriptEngine::tick. Keep setup and observer flushes. Preserve
  the restore guard, stamp new dirty intervals separately even in one tick. Keep main's event tracing.
* engine/game/Internal.h, Save.cpp, Planets.cpp, engine/sim/Simulation.cpp. ScriptCooldowns on
  permanent seats, wire and hash order unchanged for scripts. Previously native rules with no
  user scripts dropped the deadlines on save and omitted them from checksums. New saves use v19
  for that case once cooldowns exist. Older native-only saves had no deadlines and clear them on
  load. No change to snapshot layout. Release refusal of 4.x v17 saves and replay v2 belongs to
  the integrator. A release minimum must not lower v19 or change SimSnapshot.
* engine/game/NativeSystem.h, Native.cpp and NativeLua.cpp. Static lifecycle callbacks, named
  schema, existing persistent registry, command declarations, validation, no cached World references.
  Typed-only matches do not create NativeStore. Mixed matches keep original legacy indices.
  Typed modules do not accept NativeState hot swaps or legacy twins. These remain for legacy modules.
* tools/genres/create_samples.py and examples/genres/rts/{idle,colony,city-builder,survival}/native/GameRules.cpp.
  Read-only typed settings, validated old scalar map on input and allocation-free ordered hash.
* CMakeLists.txt, tests/game/{native_system,script_data}.cpp, docs/{ru/,}{native-modules,scripting}.md,
  docs/agents/{ecs,ecs-only-audit}.md, docs/ecs-agent-handoff.md, docs/agents/feature-policy.json,
  skills/workflow/aiverse-lua-gameplay/SKILL.md, both manifests, E4 plan and RU/EN roadmap and feed.
  No renderer, E7, Studio, network, public ABI or golden edits in this stage.

## Evidence

Focused Mac arm64 deterministic AppleClang C++20. Cached Release dependencies from 615395ddde.
The MapGrid layout changed, so the local helper rebuilt 103 affected game translation units selected
from dependency files, plus Simulation.cpp and the test mains, one at a time with -O0 -g0 -DNDEBUG.
No writes to shared archives. Standard reproduction targets aiverse_script_data_test,
aiverse_native_system_test and aiverse_ecs_native_unit_integration_test. The first attempted native
launch during linking exited 137. The first complete fixture failed the command assertion because
both players were eliminated at tick zero. Added one unit per player and an alive assertion.
Clean source run and exact commands in docs/evidence/ecs-native-lifecycle-mac.json and companion log.
PASS all three tests, typed and mixed command routing, Lua/native deadlines, old settings in both
directions, rejected invalid state, deep and COW rewind, same-tick snapshot, pause, access audit,
112 query registrations, ECS debt 311 with none new, layers, registry, four sample policies,
skill audit and 299 site entries. A local harness compared createIdleRules from 9300a19aad to the
typed factory on the legacySave fixture. Seven alternating pairs of 600 ticks including checksum,
identical final bytes and bidirectional reload. Median 6318 vs 5824 microseconds. The earlier
temporary map projection measured 8206 vs 9138 and was replaced. These are local unoptimized
measurements, not a release performance claim.

Before the final immutable goal hash optimization, aiverse_headless --project tests/checksums/games/lua_lab
--seed 1, 2 and 3 --quiet --checksum-log matched the pre-E4.3a logs and existing goldens across all
2629 checkpoints. Seed 1 --verify-restore-at 2 --verify-restore-ticks 100 passed for snapshot, disk
and fresh disk. Replay passed 9221 ticks, 396 commands and 461 checkpoints.
No golden updates. Earlier index analysis in lua-lab-seat-indices.md.

Mac quick NOT RUN, reserved for the integrator. Float, device, CI and full sample suite not run here.
Next merge newer main, preserve traces, verify ABI compatibility and shared Lua API version.
Other modules, AI and E5/E6 are still open. This is not a complete 5.0 release sign-off.
