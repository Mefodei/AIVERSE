# ECS E3 — vision and fog memory

From edfc181ff3 on codex/terrain-season-hardware-50-1217.
Stage 0274a093de7ea3f2c5f8a4e1266f6e50acbba48a.

GameCore.cpp registers sysVision directly. GameCore.h retains the reference
switch for tests and exposes its const value. Vision.cpp and FogMemory.cpp
use the same GameState, SideVision, SideVisibleCells, VisionScratch and
SideFogMemory storage. Internal.h declares the two cross-unit functions.
The fifth-tick schedule, cached and reference kernels, visibility ordering,
record merge and GPU paths are unchanged. The system reads gameRules(world).
A const query host still supplies effective sight and canSee for the existing
perk, Lua, status and detector behavior. GameCoreAccess.cpp declares the
rules resource and the Construction read.

## Focused verification

Built aiverse_game in the dedicated Mac Debug deterministic tree. For a
focused executable, used the harness in tests/UnitTests.h and the entire
six-test section of tests/tests_view.cpp between the fog-of-war and lighting
headings, compiled with the existing aiverse_tests flags. Supplied the
standard part-2 registration container and check counters, then linked with
aiverse_view_visibility and the game library closure. The initial local
link omitted the visibility library and failed on parseVisibilityLook.
The corrected link used that library explicitly.

Run all six registrations and check the declared RulesConfig read, then
audit vision over 35 ticks on skirmish valley. Additionally run this
fixture in that translation unit, immediately after registration.

~~~cpp
auto probe = fogMemorySim();
auto hall = halls(*probe)[0];
probe->world().add<game::Construction>(hall, game::Construction{});
probe->setAccessAudit(true);
probe->step();
for (const auto& issue : probe->accessViolations()) CHECK(issue.system != "vision");
~~~

The first probe reported an undeclared Construction write in vision.
The fog record only reads progress. Switching this lookup to tryGetConst
and declaring read access fixed that failure. [Recorded checks](../evidence/ecs-e3-vision-fog-50.json)
ran the focused binary normally under access discovery, then with
AIVERSE_VISION=check. Both passed all six cases and 67 checks per run.
Discovery logged 39 simulations, 10770 vision invocations including
off-cadence ticks, RulesConfig and Construction reads and no writes to
either. git diff --check passed.

No change to the shared test source. The complete aiverse_tests binary,
all-template access suite and merged-tree Mac gate remain for integration.
No platform CI, publication or GPU benchmark was run.
