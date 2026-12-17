# ECS E4 and Native/Lua API v2 · 2026-12-17

Local branch claude/project-thread-pmoarn. Source 037dc1974ee0874f4936955cd971d39faf4e11fd.
Merge b5e3d874712560c905b90715d7c1d432fb135137 includes main 08bcf4323df35bcc79960bf6eb946b77d1edd8e0.
Typed lifecycle and cooldowns 040ed3fc8a33bda5774609e703621ba230d66266. Previous handoff
7843dc3d52ae7ff8719deba66b38790b741ede06 in ecs-only-migration-native-system.md.

## Scope

* engine/game/ScriptApi.cpp and tests/game/script_data.cpp. game.api_version() reads the public
  kApiVersionString ("5.0") from engine/core/ApiVersion.h in both simulation and view VMs.
  scriptApiReference() publishes apiVersion and exactly one entry for the query. No GameCore
  pointer or module is required. Public API numbering is independent of the native binary ABI.
* docs/api-versioning.md, docs/scripting.md, docs/ru/scripting.md, docs/devlog/systems.json,
  docs/devlog/live/site.json, docs/agent-handoffs/native-lua-api-v2-initial.md and manifests
  docs/features/{native-lua-api-v2,ecs-only-migration}.json. Local RU/EN update for the integrator.
  No visual output changed. No site publication, push, PR or CI.
* Merge with E4.3a keeps one scheduled scripts.flush immediately after scripts, including paused
  gameplay. Keep setup and observer synchronization for later writes, epoch guard and new stamps
  after same-tick rewind. Keep both main event trace deliveries in engine/game/ScriptEngine.cpp.
  No E7, renderer, Studio or network changes relative to this main.
* The integrator owns #621 and the release boundary for 4.x v17 saves and replay v2. The tracked
  engine/game/NativeAbi.h is unchanged from main here. Include #621 once in the release tree.
  Preserve the v19 ceiling in engine/sim/Simulation.cpp and GameCore::minimumSaveVersion in
  engine/game/Planets.cpp for native-only deadlines. engine/game/Save.cpp writes gameplay pools
  for formats >=18 and a separate native deadline stream at >=19 when no user Lua stream exists.
  If forcing a release floor, check both writer and reader, including older v9/v10 expectations
  in tests/ecs_native_unit_integration_test.cpp. Keep internal SimSnapshot and loadState intact.

## Focused Mac arm64 deterministic checks

AppleClang C++20 with -DNDEBUG, local -O0 -g0 overrides and compatible cached Release dependencies.
Rebuilt affected game units using dependency files and a local GameCore.h PCH, plus Simulation.cpp,
ReplayKeyframes.cpp, ScenarioTimeline.cpp and consumers. Single compiler, no shared archive edits.
Use aiverse_script_data_test, aiverse_native_system_test, aiverse_ecs_native_unit_integration_test
and aiverse_headless. Commands and results in docs/evidence/ecs-native-lua-version-mac.json
and its companion .log.txt.

* PASS script_data, native_system and ecs_native_unit_integration. Typed, mixed and legacy execution,
  v1 goal configuration bytes, command handling, v19 cooldowns, load validation, deep and COW rollback,
  same-tick rewind, gameplay pause, player slots and timer FIFO. Earlier local performance sample
  and first fixture failures are recorded in ecs-only-migration-native-system.md.
* PASS separate native loader probe using engine/game/NativeAbi.h from
  bede36bfe4bb41c4ff9bccd65b8debc8538c8f0f in a temporary build overlay. Compile NativeHotReload.cpp
  and the host with that header. Build tests/livepatch/generated/v2/PulseModule.cpp as two bundles
  using main's header (ABI 1) and the PR header (ABI 2). Extend a temporary copy of
  tests/livepatch/native_hot.cpp with the ABI 1 rejection before the usual ABI 2 hot reload.
  The symbol aiverse_native_module_abi_v1 stays unchanged. Observed "native module ABI version differs"
  for ABI 1, then livepatch_hot passed for ABI 2. Repeat in the actual combined release tree.
* PASS aiverse_lua_port_parity_test . --expect tests/lua_port/baseline.txt on the same clean source.
  All 33 outcomes across 11 projects matched. Includes access audit and per-tick checksums after
  mid-match restore where reached. First local link used the same case-insensitive object name for
  engine/game/Campaign.cpp and the campaign demo. Recompiled both with distinct names and relinked.
* PASS lua_lab seed 1 at 2 seconds against the prior 61a82c7333 runner. Both 148332-byte saves had
  SHA-256 bfb44ee9037cb7d71e86f42ba3ff43037769a915c7781711584bdf12e8ae4767.
  Both readers resumed the other writer's file to ac166e81058411d2 at 8 seconds.
* PASS lua_lab seeds 1–3 against all 2629 pre-E4.3a checkpoints and current references.
  Seed 1 passed 100 ticks after snapshot, disk and fresh disk restore and replay of 9221 ticks,
  396 commands and 461 checkpoints. See lua-lab-seat-indices.md for the E1.1 index experiment
  and native-lua-api-v2-queries.md for the three previously corrected references. No new goldens.
* PASS 113 query registrations, ECS debt ratchet, registry, layers, four sample Lua policies,
  strict skill audit and site check (310 entries with zero errors).

## Remaining work

Typed mutable state and four immutable resource-goal modules are covered. Other modules still use
the legacy adapter. Typed systems require a rebuild and do not support legacy NativeState hot swaps
or Lua twins. E4.4 controller conversion, the remaining E4.5 ports and E5/E6 are still open.
Full Mac quick is reserved for the integrator. Float, Windows, devices, GPU and CI were not run
for this stage. No claim of release readiness.
