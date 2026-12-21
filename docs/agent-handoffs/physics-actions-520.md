# Physical actions in native projects · 5.2.0

## Delivery record

Branch `feature/aiv520_physics_actions` from `7f9be4534d160579fe18ef64a7ddc5c6c96b6b9b`. [Plan](../gameplay/mechanics-5.2.md), [POLARIS](../features/polaris.json), [RESONANCE](../features/resonance.json), [UMBRA](../features/umbra.json).

Use the shared project dispatcher for authorized commands. Add native GameCore movement and release for a mobile magnet, a sustained drive with an edge-triggered polarity change, and a projected plate pin. Register only the active families during setup. Test real unit movement, rejected ownership, range, expired generations, release and active Simulation saves. The common workshop, command dispatcher, CMake targets and final integrated checks belong to the combined project stage.

## Active effects · 628c2d1464da6344723eaafe4b65e8234d74fcc0

Changed `libraries/include/aiverselib/mechanics/project/PhysicsActions.h`, `tests/libraries/PhysicsActions.cpp`, the three manifests and roadmap linked above, and this record. The integrator enables actions only when declared in project rules. Include `physicsActionAccess()` in the command declaration, call `installPhysicsActions` once immediately after `installPhysics`, and pass validated commands to `physicsAction`. The dispatcher owns player liveness, source selection, action ID resolution and duplicate suppression.

- `polaris_engage` takes one same-player, idle, mobile magnetic target within the mutual field. The source must have an active pole. `polaris_release` takes no target. The pre-movement system requests a bounded guided step from GameCore using the pair force and shared time step. A post-movement system stops that request to avoid residual travel after cancellation. Normal collision, path and avoidance remain with GameCore. Attraction within one metre renews a hold until release, repulsion or invalidation. An unrelated movement request interrupts unheld guidance. This uses synchronous planar paths and excludes off-map units, followers, possessed units and lane walkers.
- `resonance_drive` takes one integer frequency in args, 1 through 20000 Hz. `resonance_stop` decays the envelope. Neither takes a target. Each rising edge increases the saturating counter and reverses a colocated non-passive magnet. A sustained high signal does not produce repeated reversals.
- `umbra_pin` takes a mobile of the same player within the projected plate. The support query uses the unit's own radius as square half width, in a local horizontal frame with half a metre of vertical tolerance. `umbra_release` takes no target. Projection loss or a change of ownership cancels the link. Magnetic holds and shadow pins use a one-tick renewal of GameCore's existing stun, including its non-movement effects, preserving any longer stun. Queued movement resumes when that status expires.

Unused arguments and points must be empty. Target locks are exclusive. The v1 ECS schemas `polaris.grip`, `resonance.drive` and `umbra.hold` retain the owner seat, generation-safe handles, captured state, drive frequency, level and count. The sparse ordered admission and movement dispatch reuse twinned mechanics and existing simulation owners. No independent solver.

### Verification

Ran a focused test executable for each mode with Apple Clang C++20, `-Wall -Wextra -Wpedantic -Werror -fno-fast-math`. Read the existing Ninja command lines for `aiverse_mechanics520_project_tests` (arm64 Fixed) and `aiverse_mechanics520_rules_host_tests` (x86_64 Float), compiled only `tests/libraries/PhysicsActions.cpp` with `-DAIVERSE_NUMERIC_FLOAT=0` or `=1`, substituted that object into the corresponding GameCore link command, and ran the isolated executables without arguments. Both passed. Existing caches were read only.

The fixture uses the real GameCore map loader and movement owner with a test-only command adapter. Covered mobility and range rejection, motion, capture, release, off-band response, two distinct rising edges, polarity reversal, pinned and resumed move orders, loss of projected coverage, ownership transfer, deleted and recycled targets. A second Simulation loaded active saves and matched the live checksum on every subsequent comparison tick. Both reported zero runtime ECS access violations. Initial static ECS lint could not parse an arithmetic insertion index. Named the post-movement phase and reran `python3.12 -B tools/ecs/check_ecs.py .` successfully. Layer checks and partial feature validation passed.

The standalone compute catalog check flagged the new header exemption. The integrator owns this entry and the CMake test target. Shared dispatcher, Studio, remote replay, CTest, merged-tree Mac quick, non-Mac targets and publication NOT RUN on this branch. Next verify actual Workshop commands, command history and combined persistence with the shared dispatcher.
