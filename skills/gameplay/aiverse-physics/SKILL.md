---
name: aiverse-physics
description: Use AIVERSE's optional Box3D rigid-body physics for collisions, queries, sensors, joints, motors, breakable assemblies, debris, server-authoritative runtime scenes and the kinematic character controller (stepCharacter, pushes, platforms, client prediction against static copies and dynamic proxies). Covers World, Scene, Character and the direct C API, lifecycle, snapshots and integration boundaries; deterministic vehicle and interaction policies remain their existing owners.
---

# Box3D physics in AIVERSE

This is an existing-engine reference recipe. Runtime library provided by this skill: none.
Reuse `engine/physics/World.h` (`aiverse::physics::World`), `engine/physics/Scene.h`
(`physics::Scene`), `engine/physics/Character.h` (`physics::stepCharacter`) and the vendored public
`third_party/box3d/include/box3d/box3d.h`; do not install another physics engine.
The engine target is **`AIVERSE::physics`**, enabled by **`AIVERSE_ENABLE_PHYSICS=ON`**
(default OFF). It publicly links `aiverse_engine` and `box3d::box3d`.
Do not pass this reference package to `aiverse_native_use_libraries`: it is not a generated
`AIVERSE::lib_*` implementation. Link the existing target to the actual native host.

## Choose the owner before writing code

1. Inspect the checked-out headers and `docs/physics.md`. Verify the host actually enables
   physics and calls it; CMake availability alone does not create a world or wire a game.
2. Cosmetic debris may run in a separate presentation world. Do not read its floating-point
   results back into RTS Fixed lockstep, gameplay damage, navigation or replicated decisions.
3. If rigid-body physics is authoritative, explicitly provide its server/host tick owner,
   command validation, entity mapping, replication and save/restore integration. The wrapper
   supplies none of these. Never put mutable Box3D objects in an RTS NativeModule and assume
   NativeState automatically serializes them. Integer quantization alone does not make a
   float solver deterministic across machines.
4. For existing deterministic vehicle handling/damage/seats/races use
   `skills/gameplay/aiverse-vehicle-controllers/SKILL.md`; for carry/doors/platforms/breakable policies use
   `skills/gameplay/aiverse-physical-interactions/SKILL.md`. Their Box3D mirrors remain presentation-only.
   A raw wheel joint is not the vehicle controller, and a revolute joint is not a lock/key policy.
5. Games keep their adapters and asset definitions in their own project. Engine changes, if
   requested, must be generic. No automatic ECS, FPS motor, Lua or editor-physics binding is
   implied by Box3D's presence. Report precisely which integration path was verified.

## Pick the API

- **Fixed composition, JSON-authored scene:** use `World`. Read
  [wrapper and API map](references/api.md). Its body manifest must remain unchanged; do not
  create/destroy bodies, shapes or joints behind it and expect `objects()`/restore to stay valid.
  `nativeId()` is useful for queries, events and supported state changes.
- **Dynamic composition, detachable parts, custom joints or collision geometry:** own the
  world and stable object manifest with the C API. Read
  [runtime integration](references/runtime.md), especially events and hinge frames.
- **Server-authoritative host with bodies coming and going (players, spawned props) and walking
  characters:** use `Scene` (stable handles, copied events, sorted queries, JSON loader) and
  `Character` (`stepCharacter`, pushes, platforms). Client prediction steps the same controller
  against `Scene::staticCopy` plus proxies of nearby bodies and characters. Read
  [Scene, Character and prediction](references/scene-character.md).
- For exact signatures/defaults use the pinned headers, not Box2D examples or recalled APIs.
  The API map covers every public subsystem and points to the complete declarations.

## Build and a minimal working scene

```sh
cmake -S . -B build/.temp/physics -DCMAKE_BUILD_TYPE=Release \
  -DAIVERSE_ENABLE_PHYSICS=ON -DAIVERSE_BUILD_TESTS=ON \
  -DAIVERSE_BUILD_PHYSICS_DEMO=OFF
cmake --build build/.temp/physics --target aiverse_physics_tests -j4
ctest --test-dir build/.temp/physics -R '^physics_runtime$' --output-on-failure
```

On Apple Silicon add `-DCMAKE_OSX_ARCHITECTURES=arm64`; multi-config generators also need
`--config Release` / `ctest -C Release`. The consumer links:

```cmake
target_link_libraries(my_physics_host PRIVATE AIVERSE::physics)
```

```cpp
#include "engine/physics/World.h"
auto scene = aiverse::Json::parse(R"({"bodies":[
  {"id":"floor","motion":"static","size":[20,1,20],"position":[0,-0.5,0]},
  {"id":"ball","shape":"sphere","radius":0.5,"position":[0,3,0]}
]})");
aiverse::physics::World world(scene, 1);
world.step(); // one fixed physics tick, not one render frame
if (const auto* ball = world.find("ball")) {
    const b3Pos p = b3Body_GetPosition(ball->body);
    (void)p; // feed the host's render snapshot, not RTS simulation state
}
```

```cpp
#include "engine/physics/Character.h"
using namespace aiverse::physics;
auto scene = Scene::fromJson(sceneJson);                     // server: everything
CharacterParams params;
CharacterState st; st.position = {0, 0, 0};
BodyHandle proxy = scene->createCharacter(params, st.position);
// per tick: characters first (pre-step world), then pushes, proxies, physics
Pushes pushes;
stepCharacter(scene->world(), params, st, CharacterInput::unpack(frame), scene->dt(), &pushes, proxy);
scene->applyPushes(pushes);
scene->moveCharacter(proxy, st);
scene->step();
for (const auto& e : scene->sensorEvents()) { /* begin / end, ends of destroyed bodies too */ }
```

## Implementation and acceptance

- Metres, seconds, kilograms, radians; +Y up. Document the asset's forward axis separately.
  JSON box `size` is full size; `b3MakeBoxHull` takes half extents. Apply mesh scale to collision
  dimensions once. Visual mesh LOD is independent of collision geometry.
- One owner thread per world. Advance fixed ticks, consume/copy transient events after the
  step, apply deferred mutations, publish poses. Never advance twice from update and draw.
- Use default-definition constructors, valid handles, simple collision proxies and explicit
  filters. Copy event data before destroying bodies/joints; callbacks must not mutate the world.
- Bind model nodes through world-to-parent transforms. Keep lights/sockets on their actual
  moving part. Do not let animation and physics both overwrite a detached node.
- Verify real contact-driven behaviour, not only scripted damage calls or animation clips.
  Test impact zones, repeated contact suppression, opposite-side isolation, hinge limits,
  reopening after sleep, one-time detachment, gravity and collision after release.
- Run `physics_runtime` for wrapper changes and `physics_scene` for Scene / Character changes
  (`aiverse_physics_scene_tests examples/physics/scene.json [--bench]`); prediction changes also
  `place` (`aiverse_place_tests examples/place/scene.json prediction_near_dynamic_obstacles` prints
  the share of corrections over 1 cm). Test custom lifecycle, filters, sensors and queries
  used by the integration. Verify restore continuation and reacquire handles. Run actual
  native/export consumers if linking changes, and in-client visual checks for render wiring.
- Report tested platform/compiler and remaining host/network/render gaps. Worker trajectory
  agreement on one build is not a cross-platform lockstep guarantee. See the snapshot limits
  in the references before accepting any save or network data.

For skill-only changes run `tools/skills/catalog.py generate`, `check`,
`tests/skills/catalog_test.py`, `tools/libraries/catalog.py check` and validate local links.

## Stage54v1 — PHYSIS-oriented native motion
- The existing Box3D character motor exposes `stepCharacterOriented` and `Scene::moveCharacterOriented`: quaternion maps local +Y to actual support up. Local yaw/input, world-space state and pushes; rotate capsule, rays, collision planes and platform velocities through the same solver. Ordinary +Y API remains available. Caller owns tick, proxy synchronization and physics step.
- `engine/world/TerraWeaveCavernsPlanetMotion.h` reads actual PHYSIS gravityAt in simulation-anchor coordinates, derives chart tangent basis, adapts existing Fixed stepMotion and existing ECS cave steering request. No Transform writer or second gravity solver. `stepCavePlanetCharacter` in the optional physics bridge checks region admission and uses the same oriented motor. Zero/near-zero gravity refuses grounded motor; existing host must select flight/swim/etc. mode. Rigid-body force bridge remains existing applyPhysisToBody (no double gravity).
- Existing chart-Y pathfinding support is still conservative; 54v2 handles navigation. No automatic game-host motor wiring, no native tests run. Native API and source fixtures only.

## Checked quantities at a deterministic boundary

Use the shared header below for explicit unit conversion, including in projects without Box3D.
Keep the authoritative value in the finest appropriate unit. Q47.16 rounds to the nearest
raw step with ties away from zero, so a small volume can round to zero in cubic metres.
A failed conversion indicates an invalid unit, dimension mismatch or overflow. Never
substitute zero on failure. FixedMath consumes turns. Box3D still expects radians.

```cpp
#include "engine/core/PhysicalUnits.h"

constexpr auto length = aiverse::units::convert(
    {aiverse::Fixed::fromInt(1250), aiverse::units::Unit::Millimeter},
    aiverse::units::Unit::Meter);
static_assert(length && length->value == aiverse::Fixed::fromRatio(5, 4));
```

Store the signed 64-bit raw value losslessly with the case-sensitive ASCII symbol from
`symbol(unit)`. Decode with `parseUnit` and `Fixed::fromRaw`. Reject unknown symbols.
Never persist the enum ordinal. Celsius and Kelvin represent absolute readings, so use
the same scale without an offset for differences. This converter does no domain validation.
Build `aiverse_physical_units_test` and run CTest `^physical_units$`.
### Stage 20I5A — native contact loads, snow materials and grass burial

Opt-in single-authority `engine/world/PhysisSnowBox3D.h` reads real touching Box3D manifolds after the existing Scene step and before collider replacement. It uses `totalNormalImpulse` across substeps, projects the ground-to-body normal onto local up, quantizes impulse once and combines points into canonical snow bins. Explicit live ground-owner filter, scene and climate/contact tick guards, awake dynamic sources, sensor and unsupported normal rejection. Native handles stay outside ECS. The host supplies per-source effective contact area; integer allocation distributes it once across occupied bins by load with capacity bounds and reports actual versus requested area. No measured pressure footprint, no cached sleeping impulse, no inferred gait or automatic native installation. Planar and expected-body planetary site resolvers use existing PHYSIS columns; motor proxies can submit an explicitly supplied normal load only from their actual grounded state. Record quantized samples for replay; do not treat float physics as deterministic lockstep. Publish through existing persistent SnowLoadContact slots before compaction.

The planar native SnowTerrainBinding now enables snow optics and grass burial using the same immutable height offset. TerrainPatch retains optional centimetre depths at its existing physical vertices; classify each original triangle into six buckets (0..5 cm), emit it once into a bounded material group. Compatible active normal-mapped opaque MACRO materials use shared `applySnowDepthCoating` on a copy of the authored profile; no invented SWE or new shader. Ordinary opaque PBR can use an explicitly approximate untextured factor proxy, unsupported graph/transparent/slab/team materials remain unchanged. Dry restores the authored material, and uniform flat quads remain indexed. Native frame/auto driver accepts an optional authored material provider. Grass samples the same frozen snow offset, keeps roots at original substrate, omits conservatively fully buried blades/heads at existing LODs, preserves fire/wind and authoritative coverage, dirties only intersecting patches. Partial burial relies on terrain occlusion; no plant mortality/canopy snow or new fine tessellation. Existing PHYSIS SWE and planetary water/bulk owners unchanged.

Exact standalone C++20 policies compiled and run on Linux Clang and GCC (portable Fixed on GCC), warnings-as-errors and UBSan: both PASS, identical 100000 area allocations, 1649666 bins, 91785 clipped requests, 2848500 triangle buckets per variant; load unit and burial checks. 20 source/identity checks PASS. Authored optional real `physis_snow_box3d` fixture and extended `terraweave_review_fixes` material/burial regressions; native CTest, full build, actual renderer/Box3D, Metal/Vulkan, Studio, catalog, visual/performance NOT RUN. Fine planar tessellation, planet fine seam tracks/material rendering, sleeping/load policy and automatic native app wiring remain. See `docs/agent-handoffs/physis-snowpack-stage20i5a-2026-12-02.md` / `docs/handoffs/macro-stage20i5a-snow-native-2026-12-02.md`.

## GameCore deformable surfaces
For static or dynamic triangle colliders use the existing Scene::replaceMesh between steps.
See docs/object-deformation.md for the single-authority ECS adapter, exact sprite
grid and rigid model requirements. Use the existing host scene when supplied.
Check a dynamic probe, a ray at the dent, stable handle, restore and invalid triangles.
Keep mesh data and handles out of lockstep state. Test with CTest deformation_mesh.

For moving meshes enable Dynamic Box3D body and set mass, isotropic inertia and
gravity scale. Enable Collide with triangle meshes on both ECS recipes
(`box3dMeshPairs`, enabled by default for exact bodies). For raw Scene meshes
set `meshPairs` on both. Use at least one dynamic body. Test gaps, changed
geometry, contact response and opt-out. For fast pairs enable Continuous mesh collision (CCD)
on both types (`box3dMeshCCD`, native `meshCCD`, off by default). Keep topology
stable for vertex sweeps. Set Restitution (`box3dRestitution`, 0–1) on the
surface. Check ordered `scene.meshImpacts()`, same-tick velocity changes and
repeated bounces. Set Max impacts per tick on each dynamic type
(`box3dMeshImpactLimit`, native `meshImpactLimit`, integer 1–256, default 16).
Override per entity with DeformationMotion::setMeshImpactLimit, reset with
clearMeshImpactLimit. Choose At impact limit (`box3dMeshImpactPolicy`, native
`meshImpactPolicy`). Hold preserves velocity by default, stop clears it, Continue safely
(`continue`) sweeps the remaining path against CCD mesh pairs and static,
dynamic or kinematic convex Scene bodies. With two CCD meshes and an eligible
dynamic obstacle, Continue runs four native solver intervals per configured
substep for the whole scene. The guard estimates an acceleration arc between
native poses. Check sliding transverse to a solver impulse. For native CCD
verify both the pre-impact sweep and the held pose after stopFraction.
Check clear endpoints with an interior hit and a near miss,
a reversal inside one substep, a detour around the mesh, a crossing outside the end
bounds, rotation, both clipped poses, clear travel and no extra impulse. Use DeformationMotion::setMeshImpactPolicy and
clearMeshImpactPolicy per entity. Check exhaustedA/B, next tick and save/restore. Existing scene owners call publishDeformationMotion after their own step.
See docs/object-deformation.md and CTest physics_scene and deformation_mesh.

## NEXUS impulse handoff

For an opt-in one-hop transfer before Scene::step use
`engine/physics/NexusImpulse.h`. Attach NexusImpulseLink to a live entity,
set the NexusImpulseCursor resource and call applyNexusImpulse on the Scene
owner thread with one ordered world event ID, a world-space impulse in N·s
and a pure entity-to-handle resolver. Include nexusImpulseAccess and the
resolver's reads. Rebuild the map for the current Scene after reload. A
static or missing partner keeps the impulse local. This path is independent
of motion wishes and HP. Do not feed Scene floats back into Fixed lockstep.
Run physics_nexus_impulse with the optional physics module enabled.
