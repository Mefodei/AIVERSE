# PARALLAX · 5.2.0 · Q3

Gameplay delivery record on feature/aiv520_parallax from
eef0da6d26a079655aa55a40acb3ca79723c0ee7. Q4 returned after the PALIMPSEST
history handoff. The roadmap is docs/gameplay/mechanics-5.2.md.

1. Reuse physical-interactions, CarryableDef and the engine's turn functions.
   Compute a single proposal from confirmed views, depth and object extents.
   Reject invalid geometry and size limits. Check fixed and floating results.
2. Check visibility, support and occupied volumes using SpatialWorld queries.
3. Revalidate authority at the command tick and commit geometry, mass and
   navigation as one operation. Handle two competing players.
4. Verify a plank bridge, disconnected cameras and replay across hosts. Add
   authored settings, MCP, Studio, graph surface, capture and browser demo.

The first stage is a pure single-command preview. It owns no simulation
state, device bindings or presentation camera. GPU and SIMD exemptions
cover this one per-command bounds and scale calculation. The host supplies
authoritative camera values derived from admitted commands.

## Stage 1 · Q3 returned

Planning 925e96e922f291a42ec3fb328de2158b05e9de88, code
5d60b0267ee70e6a2af71654b45ccd054554dbd8. See libraries/include/aiverselib/mechanics/Parallax.h,
the PhysicalInteractions.h umbrella and tests/libraries/parallax_tests.cpp.
All changed paths are listed in docs/features/parallax.json. The proposal
uses CarryableDef, CarryObjectPose and physForward in physical-interactions
0.2.0. It preserves apparent height on a plane through the centre. It does
not authorize placement or compute the silhouette of a rotated mesh.

Mac Clang with ASan and UBSan passed in both numeric modes on the recorded
commit. Verified depth and scale bounds, camera yaw, changed FOV,
world limits, mismatched object ID, invalid input and repeatability. Exact argv
and logs in docs/evidence/parallax-520-stage1.json and its .log.txt. With
Python 3.12 tools/libraries/generate_gameplay.py --check,
tools/skills/catalog.py check, tools/libraries/catalog.py check,
tools/skills/audit.py --strict, tools/genre/check_registry.py,
tools/layers/check_layers.py, tools/agents/check_feature.py,
tests/skills/catalog_test.py and tools/site/build.py check passed.

No CTest, broader native host suite, CI, other platforms or merged-tree Mac
quick run. No main integration or publication. Hand Q3 back to the integrator
to advance the 5.2.0 queue. Next check visibility, support and overlap before
commit in the authoritative world.

## Stage 2 scope

Check occupied volume, visibility, support and current collider generation.
Resume Q3 from 7b6b489dcd. Use the existing WorldCollision and SpatialWorld
owners. Rejection must preserve the object and world mutation version.
The existing roadmap item remains in progress. Authoritative commit is stage 3.

## Stage 2 · Q3 returned

Code 69c21f7326e4649d49a5c01c0bb76fd9a94e9251 on feature/aiv520_parallax.
Added checkParallaxPlacement in libraries/include/aiverselib/mechanics/Parallax.h
with real SpatialWorld queries and the physical-interactions WorldCollision
adapter. tests/libraries/parallax_tests.cpp and its CMake linkage exercise
support, stale collider generation, mismatched bounds, a blocking wall and an
off-centre overlap. Space and collider versions remain unchanged on rejection.
The physical-interactions skill and mechanics package guides describe the
support gap, centre rays and conservative triangle bounds. This preview
checks centre support only. Next atomically commit the size, mass policy,
collision and navigation state after rechecking permissions, versions and
simultaneous player requests.

Mac Clang with ASan and UBSan passed in fixed and float modes on the recorded
commit. Exact commands and output in docs/evidence/parallax-520-stage2.json
and its .log.txt. Python 3.12 skill catalog and manifest checks passed.
No full CTest, CI, linked network, other platforms, WebGPU demo or merged-tree
Mac gate in this stage. No main integration. Return Q3 to the integrator
after this increment of the 5.2.0 queue.

## Host delivery · 5.2.0

Apply an approved placement with object and support generation checks, mass policy and navigation. See time-host-520.md.
