# E6.2 · Fixed-manifest physics

Synced origin/main 08bcf4323d at af89182664be4dd57dbb865dc8b243195e5ba04a.
Regenerated the combined roadmap. No active physics, lift or ragdoll PR
or matching issue found. The replica physics branch was inactive.
Scope is engine/physics/World, its Box3D backend, body, collider and joint
components. Preserve the seed recording, native queries and stable manifest
order. Next run the fixed-manifest physics_runtime target in isolation.

## 2026-12-17 · E6.2

Code `d8df4870363bfffcd38f8fd6096c17f9f7a9888b`. For this E6.2 stage take
the delta after sync af89182664, including planning 00172ae743, code and
this handoff. The branch also contains earlier E6.1 and seasonal evidence.

- `engine/physics/World.h` and `World.cpp` replace the two owning vectors
  with native ECS pools in the standalone fixed-manifest World. One body
  entity owns RigidBody (the Object type for existing clients) and Collider.
  A joint entity holds Joint endpoints and JointInfo. The immutable public
  vectors borrow the pools directly. The backend resource holds the solver
  handle, tick, rate and substeps. Box3D continues to own integration,
  sleep, constraints and contact caches. No additional solver, numerical
  algorithm, catalog entry or per-frame copy.
- `engine/core/ECS.h` adds const readPool and contiguousData. Paged snapshots
  explicitly return null for the vector. The physics host owns a nonpaged
  registry, exposes it read-only and never removes scene entities. Never use
  a copied ECS registry to restore the native solver. Use save/restore.
  The new native body and shape IDs are validated before releasing the live
  solver and bound back to the original entities in manifest order.
- API notes in `docs/physics.md` and the physics skill API reference. Updated
  audit row 5.1, ECS notes, roadmap and the existing migration manifest.

### Local evidence

`docs/evidence/ecs-e62-physics.json` records tests at the code SHA.
Built only vendored box3d (-j1, no samples or unit suite), World.cpp and
tests/physics/tests.cpp using cached x86_64 engine objects. The initial
link warned about a deployment target mismatch. Relinking with the cache
target 15.6 produced no warnings. No complete client or engine build.

- physics_runtime with examples/physics/scene.json passed. Includes empty
  manifest, out-of-range handles, component identity, joint endpoints,
  shape ownership after restore, COW isolation, single vs four workers,
  impacts and impulses, hinge, slider, motor, weld and distance checks,
  corrupt and truncated seed rejection and continued trajectories.
- Two local probes compiled against the old World sources from 08bcf4323d
  and current sources with the same focused ABI tag and vendored solver.
  The old executable stepped the example 180 ticks and wrote save(). The
  new executable restored those bytes. Both wrote tick and trajectoryHash()
  before each step through tick 300. All 121 lines matched exactly.
  This is a trajectory comparison on one architecture, not a cross-ABI
  guarantee or a hash of the complete solver. No binaries or seeds committed.
- ECS ratchet passed with 310 existing hits, none new. Site check passed
  310 entries. Mac quick NOT RUN, reserved for the integrator per request.
  No CI, PR, push or publication.

Remaining E6 scope includes ragdoll-to-owner entity binding, the separate
dynamic Scene API, lifts and passengers, and cloth. This change only covers
the fixed-manifest physics host. Rebuild consumers of World.h at integration
because its private layout changed. Run the combined physics_runtime target
with AIVERSE_ENABLE_PHYSICS=ON.
