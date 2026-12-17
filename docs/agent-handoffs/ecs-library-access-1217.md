# Library systems and host transport · ECS migration

Start from c177411a5c6a232fa1705fdf85b8d1bdf0be2d57 after verifying main
78c8b660945627e04f0d2ea17ec678a91e88b6ba is an ancestor.
Declare component and resource dependencies of each library registration,
including callback contributions and staged world transactions. Preserve
tick order and data formats. Replace the virtual provider interface with
compile-time host transport requirements, keeping provider I/O outside ECS.
Check actual access under simulation and compare the debt JSON before and
after lowering. Leave AnimationCrowdSystems.h and the other owners alone.

## Library migration · 2026-12-17

Tracking c38ab669206617e5df45e482042257557aea2d0d. Implementation
ab42ee4f9f38c3dabef1d3fe506aa8b62c393443. Scope correction
9b921f2bd08e55a5f55c2769a05f378cbe5b1dcf added 51 required path entries
after the initial coverage check. No gate statuses changed.

Under `libraries/include/aiverselib` the Behavior, animation, mechanics and
world registrations now declare ECS components, shared resources, ordered
effects and structural changes. Provider, before-plan, motor, impact and
gravity hooks contribute explicit access. Migrate callers as in
`examples/native/universal_ai*` and the updated AI, animation, impact and
GRANULAR skills. BehaviorLlmHost and BehaviorLlmHostPump now bind a borrowed
transport through a C++20 concept. See `docs/ai-llm-host-provider.md`.
Host I/O stays outside simulation. This changes registration and dispatch,
with no new numerical algorithm or change to GPU/SIMD kernels.

Compared the complete scan to the old baseline before running
`python3.12 -B tools/ecs/check_ecs.py --lower`. The diff in
`tools/ecs/ecs_debt.json` removes exactly 34 library records (41 undeclared
systems, four virtual methods). All other records are identical. A repeat
`check_ecs.py` passed with 243 known hits in 97 files, down from 288.
The sole library hit is the separately assigned component_object in
AnimationCrowdSystems.h. No checker, threshold or exclusion changed.

Ran the following test executables sequentially with Apple Clang C++20,
`-O0 -g0 -fno-modules`, `AIVERSE_NUMERIC_FLOAT=1` then `0`, using the
cached Fixed, FixedMath, Json, Simulation and ProjectileData objects and
dead stripping. All 20 runs passed. The shared planning fixture comes
from `examples/libraries/behavior/shared-planning.json`.

- `ecs_library_access_test`
- `ecs_ai_adaptive_test`
- `ecs_ai_context_test`
- `ecs_ai_shared_channels_test`
- `ecs_ai_treaty_delivery_test`
- `ecs_cross_host_inventory_test`
- `ecs_cross_host_impact_queue_test`
- `ecs_echo_acoustics_test`
- `world_processes_map_hydration_test`
- `world_processes_linked_test`

`tests/ecs_library_access_check.h` checks discovered reads, writes,
resources and structure alongside the runtime access audit. The new
18-system case checks both gravity paths, root motion callback resources,
rollback, session cancellation, stale completions and future command delivery.
Initial runs exposed missing personality and memory reads during observation
and an incorrect expected registration count of 19. Corrected both before
rerunning. Ten additional syntax checks passed with Box3D headers and the
planet physics host enabled for WorldProcessesNativeModule,
WorldProcessesPlanetPhysicsHost, WaypointModule, GatherModule, DirectorModule,
CommunityServerExtension, CommunityLlmHost, world_processes_gamecore_native_test,
ecs_ai_gather_gamecore_test and ecs_ai_waypoints_gamecore_test. These checks
did not execute the full hosts.

The RU/EN ECS roadmap and generated site data reflect this stage.
Site check passed (311 entries) and skills catalog check passed (342 skills,
27 intents). Partial compliance against c177411a5c passed. Strict compliance
also requires a World Processes owner record for WorldProcessesNativeModule.h.
Next, exercise its four surface registrations directly and record the results
alongside the shared manifest without changing owner acceptance statuses.

## Planetary registration verification · 2026-12-17

Follow-up to 4cf7dfd2a650c67fd416cb33e31d99aa4ca65b06.
Test commit 39f6d25d41a9f3ab1cf59b674ccc0d288217ccb6 adds the
`ecs_library_surface_access_test` CTest entry in CMakeLists.txt.
The World Processes manifest adds only the test and this handoff to
changed_paths because its tracked native registration header changed.
Studio editing, map schema, MCP and public surface installer signatures
are unchanged.

Compiled and ran `tests/ecs_library_surface_access_test.cpp` serially with
the same two numeric configurations and cached objects as above, plus
`engine/game/Surface.cpp` and `engine/spatial/CubeSphere.cpp`. The first
direct link lacked CubeSphere, which the CMake engine target already owns.
Both complete runs passed. The fixture builds a real six-face surface,
installs four systems with GameState, checks initial history insertion
and subsequent update, granular mass, MORPH sampling and gas transfer,
with discovery and runtime audit enabled. Total 22 successful runs across
11 focused executables. Final dedicated cache size 19,628 KiB.

On clean 39f6d25d41 the ECS ratchet, two manifest structural checks,
`git diff --check c177411a5c HEAD` and
`python3.12 -B tools/agents/audit_compliance.py --base c177411a5c --allow-partial`
passed. Strict compliance against the same base failed with 42 diagnostics
including repeated policy checks. No unclaimed API or implementation paths
remain. ECS platforms and World Processes performance are marked not_run.
Both dependency chains remain pending and earlier test reports cover
different trees. Keep the existing reports and statuses until owners
rerun acceptance on the integration tree. Full Mac quick, complete GameCore
and physics host runtime, platform/device and GPU stress checks were not run
in this branch. The integrator owns those release gates. No CI, push,
publication or integration branch change.
