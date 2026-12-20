# Multiplayer 5.1.0 first wave

Shared delivery record and manifest multiplayer-wave-one. Base 9005db3305.
Execution owns world roles and command gates. Replication owns privacy,
entity identity, ownership and revocation tests. Studio owns local session
controls. Integration owns Place supervision, packaging and combined tests.
Accept when two authenticated clients share a server world, private updates
stay with their owner, a reconnect retains identity, and group cleanup is isolated.
Keep Lockstep, replay and existing actor launches working. No distributed zones.

Planning de9d7136e86e06d88d294b34c4d05f503c3c5fac registered the shared scope and roadmap. Site feed regenerated and staged privacy scan passed. Next integrate Place and the three implementation branches.

Implementation d4c0ab2e4d8d5b55e8cdd67694f0ddc87318b7cd wired apps/place/PlaceServer.cpp,
PlaceClient.cpp and tests/place/place_tests.cpp. Replica and Place built,
place_secure hit a name clash between its test World and the ECS World.
Next rename the fixture, run secure sessions and validate group supervision.

Implementation ba1275eac8835edc2adff7bb49abdbb38f390486 added apps/place/StudioSession.cpp,
the PlaceLink callbacks, CMake assets and secure test fixture rename.
Web typecheck, bundle and 530 tests passed. Replica passed 38 tests, 57561 checks.
Real group testing pending the native rebuild. Next verify reconnect, visibility
renewal and the packaged coordinator with concurrent groups.

cdcc5981ceb86329232656d871828bb4521a45a3 — apps/place, tests/place, CMakeLists.txt. Replica 38/38 passed. Fast Debug Place prediction and secure takeover assertions failed. Graphical probe failed resolving the engine directory. Next fix packaged asset discovery and isolate network regressions.

42c659d79bf5877fd0f3ff88b40d530de6d668e7 — apps/place/PlaceView.cpp and tests/place/studio_group.py. Fixed empty resource root after the graphical smoke failed. Headless group passed. Next run the graphical probe against the packaged player.

65916c674d036fccf5b8c8bba2c226d1169160b1 — apps/place/PlaceServer.h and PlaceServer.cpp. Secure suite 1260 checks passed, three replacements then contested. Headless groups and Replica passed. Baseline Place prediction passed but integration missed the mean and correction frequency thresholds. Next compare the predictors on identical inputs.

116ff6749a871b13ec5284405d73a027efa03d01 — apps/place/PlaceServer.cpp, PlaceServer.h, docs/multiplayer-wave-one.md and Place server skill. Original Place prediction case passed unchanged, mean correction 0.0320 m, 16.18% above 1 cm compared to 18.96% for stand-ins. Graphical two-player probe passed on 42c659d79b. Next verify shipping assets, native tests and full focused suite on the combined tree.

4455f2bd4db9af9b0fb78edaedc9f59a75dc9dc5 — tests/net_tests.cpp, CMakeLists.txt. Portable build failed on missing baked template paths. Use runtime resolver and CTest working directory. Fast Debug gate passed all seven tests including 523 bodies at 0.808 ms average. Next rebuild net tests in the portable configuration and check Studio.

9390c668ea4ba7885083428c8a26c9bad37bbb62 — final desktop evidence and feature scope.
The macOS build produced aiverse_client, aiverse_place and aiverse_studio.
Studio typecheck, web build and 530 web tests passed. Checked embedded JS,
binary, locale and scene. Ran tests/place/studio_group.py headless and with
windows against the packaged player. Also drove the real StudioPlaceGroup
controller through start, reconnect and stop using a local process harness.
The standalone Studio session test first timed out waiting for its local
agent fixture during concurrent compilation and passed on retry without edits.
The portable network target passed 28 cases and 1016 checks. Both focused
CTest selections passed. The headless run uses AIVERSE_PLACE_FAST_DEBUG.
The paired steering experiment was discarded. The shipped prediction
benchmark uses the original bots, scene, seed and thresholds.

Integration destination is 5.1.0. No automatic replication of arbitrary
projects, no distributed world partitioning. Before main verify other desktop
platforms, capture UI evidence, run the merged-tree Mac gate and publish.
