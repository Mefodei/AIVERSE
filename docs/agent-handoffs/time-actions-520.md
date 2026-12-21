# AIVERSE 5.2.0 · project actions for time and space

Base 7f9be4534d on feature/aiv520_time_actions. Q3 and Q4.
Use existing GameCore movement, Chronos, StructureDestruction, Carry,
SpatialWorld and portal owners. Exercise commands through an ECS consumer,
save during active effects and resume in a fresh simulation. The integration
owner supplies project command routing, input, examples and build targets.

## Integration contract

Add libraries/include/aiverselib/mechanics/project/TimeActions.h to the
project owner. Call installTimeActions after installTime in setup and include
timeActionAccess in the existing command access. Pass one authorized source
and the current tick to timeAction. The host owns authentication, duplicate
suppression, command signatures and the ordinary project order queue.
All actions reject additional arguments. The Workshop map has the following
examples, using zero-based indices.

- chronos_move on runner 0 with point (5,0,4) issues a GameCore movement
  order. Follow with chronos_echo after 10 to 20 ticks. The movement-only
  actor has Transform and TimeDouble, with no Unit, equipment or player
  rights. Its motor rechecks the grid and live source. Longer routes can
  be blocked by obstacles. Only the player uses full GameCore pathfinding.
- palimpsest_break on stand 3 destroys its anchored local piece and keeps
  one debris claim. palimpsest_restore consumes the same claim after checking
  control and restores saved structural health. The socket is local to the
  stand. It does not remove a route on the global game map.
- parallax_far and parallax_near on stand 3 move a Carry plank between two
  stand-local pads. Persist the free prop and pose. Derive local spatial
  queries and links from that geometry per placement. Collider generations
  remain host-local. The stand's world transform is unchanged.
- fold_toggle on stand 3 switches both apertures. fold_cross on runner 1
  targeting stand 3 requires shared ownership, a mobile source no farther
  than 5 m from the nearest gate, a fitting body and a clear approach and
  exit. The motion owner stops the old order. The transformed actor arrives
  at (20,0,8) and can return through the opposite gate.

GPU-TWIN and SIMD exemptions cover individual order admission, local prop
publication and ordered replay through existing owners. No independent
movement, portal, collision or structural solver is introduced.

## Action checks · b3dab586c1f06018c549f5e141e112df6050aaae

tests/libraries/TimeActions.cpp uses a test-only NativeSystem installer with
the shared document reader and a Simulation command handler. It loads the
real GameCore rules and map from examples/native/mechanics520. The host
adapter and four action sections in docs/gameplay/mechanics-5.2.md share
the same scope. All four docs/features manifests were updated.

On Mac, compile the single test with the existing Debug C++20 GameCore
flags, including the repository and libraries/include. Reuse the read-only
arm64 Fixed link from ninja -t commands aiverse_mechanics520_project_tests.
For x86_64 Float use ninja -t commands aiverse_script_data_test with the
Float compile definition. Replace the old test object and output with
branch-local files on the external build volume. No CMake changes here.

Both modes passed the initial run and a clean-commit repeat. Each executable
was invoked with examples/native/mechanics520 as the first argument.
Output in each mode was “Time actions passed GameCore orders, active restore,
crossing and cleanup”. The smoke test refused an out-of-bounds destination,
a closed gate and loss of control over a gate or debris. It saved during
echo motion with a broken structure, a closed gate and a double-size board.
A fresh simulation continued the movement, restored the piece, returned the
board and walked through the pair in both directions. The echo was cleaned
up. Both worlds finished with matching checksums and no ECS audit violations.
Four structural manifest checks, partial compliance and patch privacy passed.

Next, run the common project command dispatcher, example and integrated
audits. The test-specific handler bypasses the project's input and script
dispatch. No remote session, rendering, browser, full CTest or merged-tree
Mac gate was exercised. Q3 and Q4 return to the version integrator.
