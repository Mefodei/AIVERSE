# E4.4 and E4.5 on the combined release tree · 2026-12-17

Local codex/50-e44-adapters, source 59baff53cde9cefa2f3d1a07df00dc5f6a6cd558.
Base 2c49ffde6c46ed7f19e924a66823f532de6efa10 includes origin/main 08bcf4323d,
the previous native work through 037dc1974e, #621, E8 and the combined v19/v20 layout.
Integrate the delta from that base only. The previous branch and its handoffs remain intact.
No edits to the integration branch, main, SDKs, renderer, Studio, network, CI or goldens.

## Ownership and compatibility

* engine/game/AIControllers.{h,cpp}, ComputerPlayer.h, ComputerPlayerHost.cpp, GameCore.{h,cpp}
  and GameData.cpp. makeAIController binds a concrete value type, update and archive callback.
  GameCore freezes registration per match. The E8 seat owns a copyable value inside
  ComputerPlayerState. Local input producers run before step. Keep replay and network inputs
  as commands. The v4 producer block, fields for v1–3 and outer game archive are unchanged.
  Recompile external controller extensions. Replace AIController/AIControllerConfig inheritance,
  clone() and GameCore::aiConfig() with typed registration and immutable World settings.
* games/bunker-wars/native/bw-ai/{BwAI.h,BwAI.cpp,BwAIModule.cpp}. BwAIConfig is a World
  resource. The controller borrows it per invocation. Its private sidecar keeps v2 with
  v1 support. Reject mismatched embedded player IDs before installing a loaded value.
* engine/game/NativeSystem.h, Native.cpp. ported<Logic> declares sorted scalar fields with
  checked mutable ranges and immutable settings. Hash and v1 archive order match the previous
  maps. Decode into a candidate before replacing the resource. installer<Logic> keeps both
  empty maps on disk and no idle tick. Existing view and inspection callbacks still delegate.
  No edits to NativeAbi.h, GameCore::minimumSaveVersion or the save and replay readers.
* tools/genres/create_samples.py and examples/genres/rts/{action-rpg,moba,survivors,tower-defense}/native.
  Typed arena state, including the authored stat choices. demos/{campaign-encounter,fog-memory,
  order-upgrade,selection-targeting}/native carry typed resources. examples/native/{universal_ai,
  universal_ai_gather,universal_ai_director}/native only register their ECS systems.
* docs/{ru/,}native-modules.md, docs/agents/{ecs,ecs-only-audit}.md, tools/ecs/ecs_debt.json,
  skills/workflow/aiverse-lua-gameplay/SKILL.md, local RU/EN roadmap and feed, manifests
  ecs-only-migration, native-lua-api-v2 and gameplay-lua-to-cpp. No visual change.

## Mac arm64 deterministic checks

Single compiler, AppleClang C++20 with -DNDEBUG and local -O0 -g0. Reused read-only Release
archives from 615395ddde. Rebuilt 106 affected game translation units with local GameCore.h
PCH where applicable, plus Simulation, Replay, ReplayKeyframes, ScenarioTimeline, Rollback,
the modules and consumers. See docs/evidence/ecs-e44-e45-combined-mac.json and companion log
for the exact focused commands. Test executables use local cache names.

* native → aiverse_native_system_test (tests/game/native_system.cpp). v1 mutable scalar
  cross-load, identical bytes and five malformed payloads refused. Same suite exercises
  typed and mixed command routing, native v19 cooldowns, v20 cooldowns with zones, Lua,
  deep and COW rewind, access audit and load validation.
* bots → aiverse_library_aiverse_bot_tests (tests/libraries/bots/aiverse_tests.cpp).
  v1–4 input state, wrong destination, truncation, independent worlds, deep/COW rewind,
  late correction and 300-tick fresh continuation.
* bw → aiverse_bunker_wars_tests (games/bunker-wars/tests/BwAITests.inc). Full focused run
  returned 60 checks, 0 failed. Four bot pairings ended at 212, 122, 74 and 98 seconds.
  Passed deterministic seeds, 1200-tick save continuation and both snapshot modes.
  External-game case SKIPPED because AIVERSE_BW_GAME_DIR was unset. Clean report repeats
  the new typed seat test. The complete suite ran against the identical compiled sources.
* way and gather → tests/ecs_ai_{waypoints,gather}_gamecore_test.cpp. Real orders, deposits,
  saves and COW. other → tests/ecs_ai_director_encounters_test.cpp linked with DirectorModule
  and FogTour. Exercises the encounter gate. The Director Lab project itself was compile/link
  checked only. script → tests/game/script_data.cpp including same-tick rewind and both VMs.
* parity → tests/lua_port_parity_test.cpp --expect tests/lua_port/baseline.txt. 33 outcomes
  across 11 projects with no legacy store and fresh restore checks where applicable.
* cross → independent local comparison. Compile the eight previous arena/demo sources from
  2c49ffde6c renaming only their factory functions. Add fogtour and demos/fog-memory to
  the parity driver definitions and project list. For seed 1 run the same submitSteps on each
  pair for 420 iterations without bots. Compare every checksum and serialized bytes after
  iterations 1, 174 and 371. Deserialize the other writer's bytes in each direction and continue.
* No new ECS debt. Removed five virtual_sim entries. Registry, layers, skills and site checked.

## Boundaries

Keep v19 native command deadlines and v20 zones and regions in the integrating tree.
Typed modules need a rebuild. No transition of legacy LivePatch code swaps or Lua twins.
Further work includes the strategy and library examples with structured array codecs,
the hot-reload income example and the World Processes host adapters under their owners.
E4.5 stays open. Do not mark the entire migration ready. No full Mac quick, float matrix,
Windows, device, CI or site publication here. The integrator owns final release checks.
