# Runtime ECS access and navigation

## Registration stage, 2026-12-17

Branch `codex/ecs-runtime-strict`, base `c177411a5c6a232fa1705fdf85b8d1bdf0be2d57`.
Code `5378d4f4da5a06c2bd44a464ecf7693b1ea6fc13`.

The changed paths in `docs/features/ecs-only-migration.json` cover actor, buildings, destruction, fluid,
mechanics, neural and physics. The 32 registrations keep their names and sequence. Region codecs contribute
their component types at setup. Supply the additional SystemAccess parameter for World access by custom
callbacks, admission predicates and position readers. The recorder and NEREID body scan use const iteration.
No change to tick arithmetic or serialized state.

`tools/ecs/check_ecs.py` now parses the insertion position separately, including a named or dereferenced
index. An index containing "access" cannot satisfy the declaration check. A temporary scanner fixture passed
12 combinations including four rejected name-only insertions. Compared scan() with the base JSON minus the
32 assigned registrations in 19 files before running --lower. The regular check passed with 256 remaining
hits in 112 files, including 93 undeclared registrations. Feature manifest structure and diff checks passed.

Focused Mac arm64 Clang C++20, sequential, current Simulation.cpp and affected sources with cached dependency
libraries. `tests/RuntimeAccess.h` checks audit, discovery, resource direction, structural operations and actual
execution. Passed `tests/ecs_{cross_host_mechanics,cross_host_locomotion,cross_host_projectile,cross_host_weapon_pipeline,kinematic_projectile,hitscan_resolution,projectile_composition,reactive_targets}_test.cpp`,
`tests/destruction_core_test.cpp`, `tests/world/region_cold_store_test.cpp` (including an unregistered component),
`tests/physics/static_box_simulation.cpp` with vendored Box3D, `tests/building_authored_world_test.cpp` with
the generated lift fixture, `tests/neural/neural_policy_test.cpp` and `tests/fluid/liqua_nereid_test.cpp`.
The latter initially caught the missing LiquaZone read and passed after correction, including 248 of 384
particles transferred in 60 ticks. BuildingAgentNavigation compiled. Its optional motor branches and standalone
dual leaves need integrated coverage.

The cached GameCore actor residency executable exited abnormally. A minimal fixture also exited 139 with old
actor objects. After rebuilding all ActorHost translation units, the focused fixture delegated setup, commands,
readiness and simulation to ActorHost using the residency test map and rules. All six actor registrations and
world.regionLifecycle ran and passed audit and discovery for 60 ticks each. The complete GameCore residency
test and region_gamecore_integration need a fresh compatible GameCore link in the combined gate. No full build,
CI, push, device or publication. Next remove the seven virtual declarations in stream and navigation code.

## Stream and navigation stage, 2026-12-17

Code `342d3fa1c99d545cf6a1dc0745af3216df392abd` on `codex/ecs-runtime-strict`, following
registration handoff `2ab743851c12bb4115b33f1581826e8cfd116b0e`.

`engine/nav/NavMesh.h` checks spans and link at compile time. Source adapters in bots, buildings,
world, generation, MapGrid, headless and tests use concrete data. `engine/nav/CompositeRegions.h`
keeps grid, mesh and circle settings in records and dispatches free functions. The planner stores
indices and one shared solver. `engine/game/MapGrid.cpp` uses that API with the existing mesh and
grid fallback. External callers must update derived source and region registrations per `docs/nav.md`.
`engine/mechanics/world/AsyncChunkStream.h` checks prepared data types on publication. CollisionStream,
WorldScene, forest and horizon use the shared payload owner. No change to job ordering, GPU upload,
mesh algorithms or save data. Recompile all consumers together.

Focused Mac arm64 checks with Clang C++20 ran sequentially in the same cache. Passed nav_composite
(including successful and failed cache invalidation), nav_generation, nav_links, nav_path_migration
(pre-migration hashes), terraweave_caverns_shadow_owners_test and building_authored_world_test with
generated collision data. Six cases from tests/tests_navmesh.inc ran against current MapGrid, MapHpa,
MapHpaSphere, MapGridSphere, Surface and FlowField with 867 checks. Four cases from tests/world/async.cpp
passed in a focused driver (asynchronous, triangleQueries, terrainCollision, corruptionAndSeams).
These include null, mismatched and released payloads, cancellation, publication and seam rejection.
WorldScene, headless, bots, building navigation, cave and earthworks adapters and the GPU composite
fixture passed syntax checks. ecs_system_access_test passed waves, audit, parity, rollback and discovery.

The second --lower followed an exact comparison with the previous debt minus seven virtual_sim hits
in three files. The final normal audit passed with 249 hits in 109 files across the tree (288 at base).
No remaining assigned hits. The common feature manifest passed structural validation.

Strict --ready on the clean code commit returned 17 errors. Platforms are not_run and 16 existing
evidence reports refer to different trees. Preserve those reports until fresh combined evidence is
available. The integrator needs to rerun the full GameCore residency, region integration, deterministic
match and async simulation/network tests on a compatible build. No platform GPU run, full Mac quick,
CI, push, publication or device use. Merge the changed_paths additions and the two debt reductions
with the other branches and regenerate the site feed after combining roadmap changes.
