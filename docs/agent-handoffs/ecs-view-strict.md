# E7.7 · View ECS · 2026-12-17

Branch codex/ecs-view-strict starts at c177411a5c including 78c8b66094.
Scope is engine/view, its focused fixtures and the matching debt entries.
The baseline has sixteen entity_map and three undeclared_system findings.
Check generation reuse, source order, ownership, camera scope, event order,
access audit and discovery. Keep the existing guard and other limits intact.

## Storage and access contract

SceneHistory.h now places a Source on the same local World entity as the
presentation columns. A vector of bucket heads contains only Entity handles.
Collisions follow generation-checked links and compare the entire key. The
existing SplitMix64 primitive chooses buckets. Source traversal survives
swap removal and rehashing. Previously unordered traversal is insertion order.
Ordered native frames and parent links use ascending keys. Sprite expiry sorts
only departing keys before applying the existing draw and corpse limits.

The render.scene_history GPU catalog entry still applies. These operations
manage sparse host identity, lifetime and event delivery. They introduce no
simulation kernel. Easing, camera thresholds, animation and GPU code are unchanged.
The GameView owner retains stable addresses for published data. Move-only
MotionWeave rows are pinned and cannot be copied. Authoritative commit promotes
a staged generation by move and performs no insert or entity deletion.
The native EntityHierarchy::resolve return type changes to NativeFrames.
Existing key/frame ranges remain accepted as input. Rebuild consumers and
use auto or NativeFrames for return values. Reacquire unpinned references
after structural changes.

GameAudio, GameFx and GameViewScript use the shared collectEvents registration.
The Simulation event stream is outside World resources. Stage presentation.collect
declares ordered effects with empty component and resource sets. The script
limit still admits the whole last batch when the starting count is below 20000.

## Delivery at e8efeab40b9e539cc0b0143d6dce47a955070b78

Integration base c177411a5c6a232fa1705fdf85b8d1bdf0be2d57. Integrate both the
implementation and this record. No change to Audit, Simulation, GameCore,
physical inputs, shader code or saved data. No site publication or CI.

- engine/view/SceneHistory.h and game/{GameView,Game2DView,EntityHierarchy,
  EntityFx,DirectControlPrediction}.h plus game/GameOverlays.cpp use the
  full-width Source component. No map of payloads or source-to-entity pairs
  remains in these owners.
- engine/view/View.h stores LOD and per-camera selection on presentation
  sources. MotionWeaveScenePublication.h and MotionWeaveSceneOwnedHost.h
  store generation and provider ownership on local entities.
- engine/view/CollectEvents.h and game/{GameAudio,GameFx,GameViewScript}.cpp
  share the ordered event registration. tests/deferred_loading.cpp includes
  a focused Simulation host with audit and discovery. Three real registrations
  ran twice with enabled, disabled, expired and threshold conditions. All
  declarations and observations had zero component or resource access,
  no structural mutations and no access violations. The test drives the
  registration helper directly without loading audio, FX or Lua backends.
- tests/view/camera_lod.cpp checks camera isolation, cloning, forgetting,
  aging, staging and rollback, including 121 active empty scenes. First
  standalone link lacked the model archive. Linking the existing model
  dependency fixed it. No provider retirement on a physical GPU was tested.
- Apple Clang arm64, one process at a time, cached dependencies, no PCH.
  Recompiled GameView.cpp and Simulation.cpp. Checked eleven additional
  units with syntax-only compilation including the real consumer adapters.
  Six local drivers passed. These include the current camera test, extracted
  deferred history and collector tests, production appearance (6 checks),
  correction (7), hierarchy (128), 20000 mixed history operations against
  three reference maps, and 64000 lookups with 41753 bit-identical matrices
  against the d53ed77c5b map implementation. Focused directory 5204 KiB.
  See docs/evidence/ecs-view-strict.json and its log.
- tools/ecs/check_ecs.py --lower changed only tools/ecs/ecs_debt.json entries
  in engine/view. Compared every other entry with c177411a5c. entity_map
  fell from 16 to 0 locally, undeclared_system from 3 to 0. Global total
  fell from 288 to 269. The checker, 243 GPU entries, layers and genre passed.

Keep concurrent decreases elsewhere when merging the debt file. Rebuild
native consumers and run the complete merged Mac gate at integration.
This handoff closes these two findings in engine/view only. The broader
ECS transition and device acceptance remain separate.

## E7.8 · Native Caverns position access

Merge b886a342eee449146f47dd53aa8ba0126bc291bc joins cbae2f8399 and
30d4cdd6bd. Kept both independent sections of the audit roadmap and
checked the debt file against the exact union of reductions from c177411a5c.
Scope covers native callback metadata and focused Simulation audit only.
No changes to the motor, physical movement or canonical world scheduler.

### Delivery at 84a787827223af4fcaf937a41d7f10082a46dfa4

- The final optional argument of installPlanetCavesInNativeSimulation in
  engine/view/game/caverns/TerraWeaveCavernsPlanetNativeHost.h forwards
  positionAccess to the canonical installer with its existing 8 and 65536
  budgets. Rebuild consumers. Describe each World read of the callback.
  Pure captured coordinates require no World access.
- examples/world/terraweave_native/PlanetCavernsDemo.cpp reads ActorPosition.
  The native setup in skills/world/aiverse-terraweave-caverns/SKILL.md
  documents component and resource declarations.
- Apple Clang arm64 syntax checks passed for the full demo and
  tests/terraweave_caverns_planet_collision_test.cpp. A focused CPU driver
  compiled the demo source up through DemoModule with the original position
  callback. Visual-only constants produced unused warnings in the driver.
  Chamber and Swim ran one step and repeated it from the saved snapshot.
  Audit and discovery matched the component and resource accesses of all
  three navigation systems. Only repath and intent read ActorPosition.
  Neither declared a write. Capture had no ActorPosition access.
- Ran checkNativePositionAccess from the collision test in isolation.
  It exercised a live route, a component and a resource, two readers and
  snapshot restore. The complete tests/terraweave_caverns_planet_authority_test.cpp
  also passed, covering captured coordinates, save and rollback.
- docs/evidence/ecs-view-position-access.json and its .log.txt record the
  repeat run. ECS reported 227 existing hits in 92 files and no new hits.
  The twin catalog, layer and genre checks passed. No debt limit changed.

The demo motor callback was unbound in this CPU probe. Physical movement,
the complete collision executable, graphics and devices remain untested here.
Run the registered collision test and merged Mac gate at integration.
