# Multiplayer wave 3 · Replica object interest

Implementation commit `6e983984a7f9367f2b79e563fde626a698d81534` on `codex/aiv510-wave3-interest`, based on `0d4376b617`. The integrator owns the delivery record, manifest and roadmap.

- `engine/net/replica/Replica.h` exposes server-only `setInterest(id, radius, priority, positionField = -1)`. Zero radius is global. Positive radius is 0.1–1024 world units and requires a snapshot Vec3. Position defaults to the current field, initially the class field. Absolute budget priority is 0.1–10.
- `engine/net/replica/ReplicaServer.cpp` uses each object's policy in the existing sparse grid, incremental relevance checks, reliable gating and snapshot scheduling. The grid pass recomputes reach and viewer tolerance. Explicit visibility supersedes ownership, which supersedes distance. Class defaults return on ID reuse. No protocol or schema changes.
- `tests/replica/replica_interest_tests.cpp` adds three loopback cases covering entity.v3 movement, owner and visibility overrides, policy changes, reliable baseline recovery, validation, ID reuse and priority under a 64-byte snapshot cap.

Passed local syntax check with `clang++ -std=c++20 -Wall -Wextra -fno-modules -fsyntax-only -I. engine/net/replica/ReplicaServer.cpp tests/replica/replica_interest_tests.cpp`, staged whitespace and privacy checks. No executable tests run here.

Next step for integration is to supply `EcsEntities::Position` explicitly from Place, reconfigure for the new test file and run Replica and Place suites in the shared build. Existing hysteresis and small viewer movement tolerance continue to apply. Distance is a streaming policy. Use explicit visibility and owner-only fields for private data.
