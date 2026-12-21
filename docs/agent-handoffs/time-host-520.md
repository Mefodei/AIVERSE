# Time and space · host delivery

Branch feature/aiv520_time_host from origin/5.2.0 at 5aa63c4ea1.
Gameplay, Q3 and Q4. The integration stage covers the four host checks in
docs/gameplay/mechanics-5.2.md. Use existing Simulation commands, ECS owners,
SpatialWorld, NavLink and current residency decisions. Host operations run
under existing exclusive world access. No new input context, scene renderer,
external packages, generated site files or root build targets.
Mac Clang host checks passed in fixed and floating-point numeric modes.

## Host contracts

- CHRONOS hosts register ChronosAdmission on the recording owner, declare
  its command write, and check the authenticated player at dispatch. Submit
  chronosSpawnRequest through Simulation. Pass confirmChronosSpawn a live
  ownership predicate. Advance the application serial only after success.
  The source receipt survives a save even if the transport sequence changes.
- PALIMPSEST hosts use confirmPalimpsestRestore with the current debris claim,
  trusted template and reserved collider and bridge link. Run the existing
  support and collision checks under the same world exclusion as publication.
- PARALLAX stores free CarryableDef and CarryObjectPose instances on one
  entity. The host resolves current views, carry rights, mass policy and the
  top-surface navigation link. Rebuild spatial tickets after a load.
- FOLD hosts refreshFoldLink on residency and seam changes, use visibleFoldPoint
  for sight queries and confirmFoldBody for movement. Invalidate the revision
  on either kind of change. Supply authoritative residency at both surfaces
  and the actual arrival point. The spatial owner selects the nearest seam.

GPU-TWIN and SIMD exemptions cover only serial command validation, single-link
publication and ordered ECS effects. Existing motion, support, pathfinding
and spatial queries stay with their respective engine owners.

## Stage 5.2.0 · 61f77e64e4860cb5aae4430ccdb130c3d8e15ba9

The four initial delivery records and docs/gameplay/mechanics-5.2.md describe
this increment. File names below use libraries/include/aiverselib/mechanics/
and tests/libraries/ as their respective roots.

- portals-rewind/ChronosEcs.h and chronos_vault.inc through chronos_ecs_tests.cpp.
  Changing control during the delay refused spawn. Two copies of a pending
  request restored into a fresh Simulation created one actor. Another retry
  after a second restore was refused. The next serial admitted a second actor.
  The original chronos_tests.cpp clip checks passed as well.
- portals-rewind/Palimpsest.h and palimpsest_tests.cpp. A real collapsed bridge
  refused stale debris, changed rights, missing support, occupied bounds and
  an already used collider ID. One successful restore consumed one debris
  body, restored saved health, enabled the link and left the history intact.
- Parallax.h and parallax_tests.cpp. Replacing the support invalidated the
  preview. The first authorized placement doubled the dimensions and increased
  mass eightfold. A rival holding the old generation lost. Halving dimensions
  with fixed mass retained the new mass. Navigation followed the top face.
- portals-rewind/Fold.h and fold_tests.cpp. Closing the destination removed
  sight and the real off-mesh route. Missing end-point residency, stale
  revisions and repeated submissions spent no additional crossing budget.

Mac Clang C++20 with NDEBUG and warnings-as-errors on the five test programs,
AIVERSE_NUMERIC_FLOAT=0 and 1, ten passes. Full build and run commands plus
the exact commit are in docs/evidence/time-host-520.json. Output is in
docs/evidence/time-host-520.log.txt. Partial compliance and all four structural
manifest checks passed. No changes needed in CMake or the compute catalog.

Return Q3/Q4 to the version integrator for the combined run. Next, exercise
the policies in a live game host with actual player transport, inventories,
streaming residency and save/load reconstruction of derived links and boxes.
This test uses owner callbacks, a controlled residency boundary and separate
Simulation instances. No live network, terrain streaming, renderer, Studio,
MCP, AIVERSE demo, full CTest or merged-tree Mac gate was tested here.
