# Runtime deformation in 5.1.0

A plate can bend in several places and expose a cable bundle only where the shell moves.
The same game ECS component stores per-entity controls for 3D models and sprites. GameCore samples those controls for contacts at runtime.

![Closed panel rendered on Metal](handoff/studio-html5/deformation-intact.png)
![Two local displacements reveal only the left coils](handoff/studio-html5/deformation-damaged.png)

## Author a 3D model

Use a rigid imported model with dedicated shell and interior meshes. Bake transforms so the
mesh coordinates share a local origin and axes. Subdivide the shell near expected impact areas.
A point moves existing vertices. A small radius that contains no vertices cannot form a dent.
Interior parts must already exist as named mesh nodes. Use separate mesh primitives for these
parts. Do not instance the shell mesh as an interior part.

In **Studio → Rules → Types → 3D deformation**, add as many points as needed. Set each local
position, radius, push vector and strength. Add interior parts by node name, local sample position
and threshold. Apply to model saves the type defaults. Use an empty list of points to keep a
pristine shell until runtime. Preview HP tests thresholds at a given fraction of health. The panel
reports the calculated visibility of named zones. Check node names and the rendered shape in Play.

Set `types.plate.view.deformation` via `rules_set` or the rules editor. An empty object enables
runtime deformation for a 3D type without initial points. Keep the existing `view.model`.

```json
{
  "byHealth": false,
  "points": [
    {"x":-0.5,"y":0,"z":0,"radius":0.95,"dx":0,"dy":0,"dz":-1,"strength":0.51},
    {"x":0.72,"y":0.5,"z":0,"radius":0.43,"dx":0,"dy":-1,"dz":0,"strength":0.19}
  ],
  "interiors": [
    {"node":"left","x":-0.5,"y":0,"z":0,"threshold":0.1},
    {"node":"right","x":0.5,"y":0,"z":0,"threshold":0.1}
  ]
}
```

For each point the displacement is the push vector times nonnegative strength times
`max(0, 1 - distance² / radius²)²`. Default vector is (0,1,0), default radius 0.45,
default strength 1. Coordinates and displacement use mesh units. Overlaps add at the original
position. Opposite pushes can cancel. With `byHealth` the sum scales by the fraction of health lost.
Each interior subtree becomes visible when displacement magnitude at its anchor is positive and
reaches its threshold (default 0.01). Assign separate nodes and increasing thresholds for successive
layers of damage. The coils in the second image use these anchors. No new interior geometry is generated.

The MCP tool `object_deformation_preview` accepts this object as `recipe` plus optional `hp` in 0–1.
It returns active point count and interior visibility. Use `rules_get` to check saved data.

## Runtime ECS

Include `engine/game/ObjectDeformation.h`. GameCore registers the persistent schema
`game.deformation` version 1 for authored deformable types, maps with `components.Deformation`
or projects setting `objectDeformation: true`. For 3D also opt the asset into dedicated geometry
with `view.deformation`. Use `sprite.deformation` for upright or billboard sprites. A placed entity
can start with `components.Deformation` containing its own points, grid and health setting.
Interior node definitions belong to the asset type.

A native system declares a write to `game::ObjectDeformation` and structural access for add/remove.
Run changes during simulation setup or a simulation tick. Pass a full shape when replacing the component.
To edit one point, copy the current immutable shape, change it and publish the copy.

```cpp
using namespace aiverse;
game::DeformationShape next;
if (auto* current = world.tryGetConst<game::ObjectDeformation>(entity); current && current->shape)
    next = *current->shape;
game::DeformationPoint hit;
hit.x = Real::fromRatio(-1, 2);
hit.radius = Real::fromRatio(3, 4);
hit.dy = Real{};
hit.dz = Real::fromInt(-1);
hit.strength = Real::fromRatio(2, 5);
next.points.push_back(hit);
game::setObjectDeformation(world, entity, std::move(next));
// To restore the type defaults later
game::clearObjectDeformation(world, entity);
```

For sprites, pass `true` as the fourth argument to validate sprite ranges. Set `columns` and
`rows` on the same shape. Positions use the normalized 2D frame, strength is 0–1 and the
[grid limits](game-format.md#sprite-deformation) still apply. Clearing the component restores
type defaults. An explicit empty point list suppresses deformation for just that instance.

Simulation Lua uses the same component. Omitted fields keep their current values, initially
the type defaults. The points array, when present, replaces the whole list. Use integers or
`fx` values in simulation scripts.

```lua
game.set_deformation(plate, {points={
    {x=fx("-0.5"),radius=fx("0.75"),dy=0,dz=-1,strength=fx("0.4")}
}})
game.set_deformation(sprite, {columns=24,rows=12})
game.set_deformation(plate, nil)
```

## Rendering and limits

Scene projection shares immutable controls across frames. Sprite packets retain the selected
mesh for secondary cameras. For 3D the view retains the source geometry and builds a separate
vertex stream per changed instance. The CPU path updates positions and tangent frames and reuses
the stream until inputs change. The compute twin in `engine/render/PointDeformation.h` uses one
kernel body for Metal and GLSL. The Metal test checks positions, tangents and bitangents against
CPU with maximum vector error below 0.0001. The runtime draw path currently uses CPU-baked streams.
The dedicated stream requires Metal or a compatible Vulkan backend. Only Metal has been tested.
Baked animation, combinations with authored morph targets, independently transformed mesh spaces
and pooled geometry are outside the supported 3D path. A large displacement may exceed original
culling bounds. Very strong or conflicting 3D controls can cause self-intersection. Point count is
limited by available resources and document/save budgets. Work per rebake scales with vertices
times points. Grid controls affect sprites only.

See `tests/render/object_deformation.cpp` for ECS, persistence, independent instances and the
offscreen Metal comparison. Run CTest cases `object_deformation` and `object_deformation_metal`.

## Runtime contacts

In Studio open **Rules → Types → Sprite deformation** or **3D deformation**. Leave
**Deform collision body** checked, apply the recipe and run Play. To keep the original
body, set `collision: false` on the type's deformation object. Both native ECS updates
and simulation Lua change the same component. Clearing it restores the authored points.

For example, on a model facing +X with scale 1 and gameplay radius 0.5, set
`view.deformation` to the following object. The +X contact moves to 0.25 while
the opposite side remains at 0.5.

```json
{"collision":true,"points":[{"x":0.5,"y":0,"z":0,"radius":0.5,"dx":-1,"dy":0,"dz":0,"strength":0.25}]}
```

Unit separation and projectile contacts sample the original disk or sphere in the contact
direction. Each local push contributes its radial component times strength and squared
falloff. Health scales the sum for `byHealth`. The resulting radius is clamped between
zero and twice the base radius. World-aware ColliderShape queries and camera sweeps adjust
circle and capsule width while retaining the spine and height. For native queries use
`colliderGap(world, entity, shape, position, point)` with a GameCore unit.

Sprite gameplay maps U and V onto local east and south regardless of camera rotation.
A push uses up to 0.44 times the point radius in UV per unit strength. Screen picking
uses the projected deformed grid outline. Ground decals are excluded. Grid resolution
and the rendering fold guard do not affect simulation. Keep contact points near the
gameplay boundary. A dent entirely inside that boundary may only change appearance.
Narrow grazing hits can fall between projectile sweep samples. This approximation
does not rebuild Box3D meshes, add bodies for revealed interiors, or change terrain,
pathfinding or 3D selection bounds.

GPU-TWIN: exempt — individual contact queries refine candidates from the existing spatial
index using simulation Real. No mesh readback or additional simulation pass is needed.

## Exact Box3D triangles in 5.1.0

In Studio under **Rules → Types** open **3D deformation** or **Sprite deformation**.
Enable **Deform collision body** and **Rebuild Box3D triangle mesh**, then apply.
Use offline Play in a physics-enabled build. For a sprite set Width and Height in world
units. Saving replaces automatic pixel sizing. Its grid follows the object's local XY
plane with the authored anchor and scale. The positive Z side faces the contact.
Camera rotation, billboarding, frame mirroring and depth bias cannot move the collider.

For a rigid model use a single imported source in `view.model`. For example:

```json
{"view":{"model":"models/plate.glb","forward":"+x","center":false,
  "deformation":{"collision":true,"box3dMesh":true,"points":[]}}}
```

The native host imports the original geometry once per selected type. Node bind matrices,
model placement, scale, entity position and facing transform its triangles. The model
uses the shared point field and includes interior nodes only when visible. Sprite grids
use the rendering grid, falloff and fold guard. Changing the ECS snapshot, grid or
health factor cooks new vertices and indices from the original asset. A pose change
moves the body without recooking. A clean tick reuses the body and mesh. Reset restores
type defaults. Save games store ECS controls and recreate handles on restore.

Static meshes are the default. Enable [dynamic bodies](#dynamic-triangle-bodies) for moving surfaces. Use flat-map placements and rigid, consistently wound triangles with
positive scale. Skinning, clips, procedural animations, terrain projection, alternate
visual models and camera-dependent offsets are outside this mode. Box3D limits are
65,536 vertices and 131,072 triangles per body. Invalid or tiny triangles reject the
replacement and leave the last valid mesh in place. Check `DeformationMeshes::error`
after a tick. The mesh is a surface, not a closed volume unless the asset is closed.

The Studio launchers and project-native Studio build enable physics. The package builder
detects the `box3dMesh` key. For manual builds set `AIVERSE_ENABLE_PHYSICS=ON`.
Only single-authority GameCore hosts use this floating-point scene. Lockstep peers,
replay and builds without physics retain GameCore's radial collision rules. Movement,
GameCore projectile programs, navigation and 3D selection still use their own queries.
Use the Box3D scene for triangle hits and rigid-body contacts.

### Native integration

Link `aiverse_deformed_mesh` and include `engine/view/game/DeformationMesh.h`.
The offline client already installs the adapter. Custom hosts call
`game::installDeformationMeshes(sim, read, scene)` once after GameCore setup with
`singleAuthorityPhysics` set. Pass an existing shared physics scene and step it
after the ECS tick, then call `game::publishDeformationMotion(sim)`. If omitted, the adapter creates and steps its scene at the simulation
rate. A host should use only one owner for stepping. Query on the owner thread.

```cpp
if (auto* meshes = sim.world().resourceConst<game::DeformationMeshes>()) {
    auto handle = meshes->body(entity);
    auto hit = meshes->scene->raycast({3, 0, 5}, {0, 0, -4});
    if (handle != physics::kNoBody && hit.body == handle) {
        // hit.point is on the rebuilt surface.
    }
}
```

GPU-TWIN: exempt — native triangle packing and Box3D acceleration structure replacement
are host API operations. Model displacement reuses the CPU/Metal-tested point kernel.
See `tests/physics/deformation_mesh.cpp` and CTest `deformation_mesh`.

## Dynamic triangle bodies

In either Studio deformation panel enable **Rebuild Box3D triangle mesh** and
**Dynamic Box3D body**. Use **Mass** in kg, **Inertia** in kg·m² and **Gravity scale**.
Mass and inertia default to 1 and accept 0.001 through 1,000,000. Gravity scale defaults
to 0 so an unrestrained plate stays in place until pushed. Use 1 for normal gravity
with a supporting convex collider in the same scene. Values from −100 to 100 are valid.

For example, set this object in `view.deformation` on a rigid model:

```json
{"collision":true,"box3dMesh":true,"box3dDynamic":true,
 "box3dMass":2,"box3dInertia":3,"box3dGravity":0,"points":[]}
```

For sprites, set the same body fields in `sprite.deformation` with a valid grid and
initial point. Dynamic sprites rotate in world space with the body. The camera and
automatic facing mirrors do not change the mesh. Use the existing native or Lua
deformation API to modify points during motion.

A mesh can be open or planar. Its mass centre stays at the asset's local origin.
Inertia is isotropic and independent of vertex positions. The contact geometry uses
the actual triangles. Replacement preserves the body, velocities and mass properties
and wakes the body to resolve changed contacts. Use a sphere, capsule, convex hull
(including boxes) or another enabled mesh. Height-field pairs, mesh sensors
and bullet CCD are unsupported. For fast mesh pairs use the continuous option below.

The offline host steps Box3D once and publishes position to Transform plus rotation,
velocities and sleep state to the persistent ECS component `game.deformation.motion`.
An external scene owner must publish after its own step. Apply impulses or set velocities
through the scene body handle. Reacquire the handle after restoring a save. Avoid giving
the same body a second movement controller. Keep this mode off for lockstep and replay.
Run CTest `physics_scene` and `deformation_mesh` to check falling contact, recooking
while moving, save/load, and both scene ownership modes.

## Mesh pair contacts

In Studio open **Rules → Types → Sprite deformation** or **3D deformation** on
both types. Enable **Rebuild Box3D triangle mesh** and leave **Collide with
triangle meshes** checked on both. Enable **Dynamic Box3D body** on at least one.
For example, a movable plate and a stationary panel can each use a different recipe.
Use `rules_set` on the deformation recipe to set the same flags via MCP.

```json
{"collision":true,"box3dMesh":true,"box3dMeshPairs":true,"box3dMeshCCD":true,"box3dRestitution":0.65,
 "box3dMeshImpactLimit":8,"box3dMeshImpactPolicy":"hold",
 "box3dDynamic":true,"box3dMass":2,"box3dInertia":3,"points":[]}
```

Pair contacts default on for ECS triangle bodies, including existing recipes.
Set `box3dMeshPairs: false` on either type to keep only convex counterpart contacts.
For native Scene bodies set `BodyDesc::meshPairs` explicitly on both, or set
`meshPairs` in scene JSON. Body collision masks still apply. The native extension
`b3Shape_EnableMeshPairs` changes the flag between steps. Replacing the triangles
keeps it. The scene's contact events and the Box3D impulse solver handle both bodies.

Box3D queries both mesh acceleration trees in local space, tests candidate triangles
on separating axes and uses its convex distance query to obtain contact points.
The solver retains up to eight distinct normal groups with a reduced set of points.
Pairs are two-sided surfaces. A fully enclosed surface without a crossing is not a
solid-volume overlap. Coplanar sprites can contact along their in-plane edges.
The normal Box3D speculative margin and rest offset apply.

### Continuous mesh collision

Check **Continuous mesh collision (CCD)** on both types to catch a crossing
between ticks. The setting is off by default. It maps to `box3dMeshCCD` in the
ECS recipe and `meshCCD` on native BodyDesc or scene JSON. Both surfaces
must also enable mesh pair contacts. This option runs in the single-authority
Scene step, including an externally owned Scene.

The sweep runs from the pose at step entry to the integrated pose. Matching
vertices move from the shape before the first replacement to the last authored
shape. Changed indices or vertex count start a new shape without interpolation.
Explicit setTransform calls before the step are teleports. The sweep interpolates
rotation along the short arc and splits it into up to 128 segments with a
curvature margin. Swept triangle bounds in a Box3D dynamic tree prune candidates.
Conservative advancement uses the fastest projected closing speed along a
separating axis. A segment stops conservatively on loss of progress or after
64 iterations. The base margin is 0.0001 world units.

### Multiple impacts in a single tick

In the same Studio panel set **Restitution** (`box3dRestitution` in the
deformation recipe, native `BodyDesc::restitution`). Both static and dynamic
meshes accept values from 0 to 1. The default 0 removes the closing normal
speed. At 1 an isolated frictionless normal hit is elastic. The higher value
applies above the Box3D restitution threshold. Surface friction uses the
geometric mean. This material also applies to ordinary Box3D contacts.

Each CCD hit advances the mesh trajectories to the earliest impact. The Scene
takes the relative velocity at the contact point, including spin and interpolated
vertex displacement. It applies the normal and friction impulses through
Box3D at that point. The affected bodies move at their new velocities for the
remaining fraction and all candidate times are recomputed. The host steps the
world once. Gravity and damping are integrated by that original world step.
Existing overlaps, joints and non-mesh contacts stay on the standard solver
schedule. The mesh pass does not replay those constraints after a rebound.

Read `scene.meshImpacts()` after the step and before the next one. This ordered
list includes repeated hits between the same bodies, even when they have already
separated at tick end. Each record has handles a and b, world point, normal
from a to b, impulse on b and absolute tick fraction in [0,1]. Ordinary
`contactBegins()` remains the native discrete event stream. The ECS host
publishes the final transform and DeformationMotion once per tick.

The pass processes simultaneous contacts sequentially with one witness per
hit. On reaching the configured limit the body applies its exhaustion policy.
No more mesh impulses are spent on it during this tick. Increase the tick rate
for tight channels, fast rotation or nonlinear edits. The mode remains
single-authority. The impulse kernel in `engine/physics/MeshImpact.inl` is
shared by CPU and compute shaders. The Metal test compares all impulse
components within 0.0001. GPU-TWIN: exempt — chronological event dispatch,
Box3D witness queries and native impulse application are sequential host work.

### Per-body impact limit

In either deformation panel enable **Dynamic Box3D body**, **Collide with
triangle meshes** and **Continuous mesh collision (CCD)**. Set **Max impacts
per tick** to an integer from 1 to 256. The default is 16. The counter resets
each tick. Each hit spends one slot on each dynamic participant. Static
surfaces have no counter. Independent pairs continue when a body stops.
A higher limit allows more rebounds and can increase the cost of a tick.

Use `box3dMeshImpactLimit` in the ECS recipe or via MCP `rules_set`.
Use `meshImpactLimit` on native BodyDesc or in Scene JSON. Standalone Scene
owners can call `scene.setMeshImpactLimit(handle, 8)` between steps.
`scene.meshImpactLimit(handle)` returns 0 for an invalid or ineligible body.

### At impact limit

Choose **At impact limit** below the counter in the sprite or 3D panel.
The last impulse is always applied first. Each participant uses its own policy.

| Studio | Recipe value | Effect |
|---|---|---|
| Hold until next tick | `hold` (default) | Keep the hit pose and retain post-impact velocities for the next tick. |
| Stop and clear velocity | `stop` | Keep the hit pose and clear both linear and angular velocity. Forces can move the body again. |
| Continue safely | `continue` | Sweep the remaining path at post-impact velocities. Stop at the next obstacle and retain velocity for the next tick. |

Existing `continue` recipes and saved overrides automatically use the guarded
path. With a clear path the body completes its motion. Guard checks participate
in the same chronological search as ordinary impacts. A blocked trajectory
ends at the next contact without adding a MeshImpact event, applying another
impulse or spending the other body's impact budget. When two moving meshes
meet, both trajectories stop there for this tick. Other bodies can still
encounter the stopped surfaces.

The guard covers eligible CCD triangle pairs and static, dynamic and kinematic
Box3D hulls, spheres and capsules owned by Scene. No mesh flag is required
on a convex obstacle. Sensors and filtered pairs are skipped. A moving convex
body can reach a mesh even if that mesh has no remaining velocity. At a guard
contact both poses stop at the same tick fraction. Velocities are retained.
This can truncate a kinematic target. Read the resulting pose before issuing
the next target.

With Continue safely enabled, Scene records awake convex poses at each position
integration barrier in one Box3D step. If two enabled CCD meshes and a dynamic
convex body eligible for a Continue guard are present, each configured substep
runs four native solver intervals (4–64 per tick). A sphere can approach the
plate and turn back under gravity within one configured substep even if its
endpoint poses are clear. Kinematic targets alone need no extra intervals.

This cadence applies to the whole world before the impact count is known.
It can increase CPU time and change integration of other bodies even when no
mesh exhausts its budget. The tick duration, event collection and impact limits
are unchanged. GPU-TWIN: exempt — selecting the native Box3D solver cadence
is host control flow.

For dynamic convex bodies, `b3World_StepWithCurveTrace` also records the free
linear velocity change Δv from gravity, applied force and damping. Box3D
integrates a single pose per interval. For the guard only, estimate the
centre of mass at fraction u of interval duration h by
`lerp(c0,c1,u) - h Δv u(1-u)/2`. This quadratic preserves both native poses.
The solver records the net velocity jump from warm starting and constraints
in `constraintDelta` before position integration. These impulses share a
time boundary. They change the next segment's direction immediately. Remove
the bend along the unlocked jump direction and preserve the tangent component
on an incline. Locked axes stay fixed. Speed clipping disables the bend.
The jump may combine several contacts or joints, so its direction need not
equal any one contact normal. Relaxation and restitution affect subsequent
motion. Orientation follows the shortest rotation between samples.

Bounds include the possible excursion h|Δv|/8. When the budget runs out
inside an interval, the query starts at that fraction of the original arc.
Split the remainder into at most 128 chords. Pad each by its maximum curve
error h|Δv|w²/8 for normalized chord width w, even at the cap. The stopped
pose uses the arc at the same time as the mesh. Native Box3D AABB tests
reject distant intervals and triangles in the midpoint mesh frame before
TOI. Bounds include both authored mesh poses and the convex radius, with
angular, curvature and triangle edit margins. GPU-TWIN: exempt — optional
solver telemetry and individual native TOI queries on the rare exhaustion
path, including chord selection and conservative query margins.

For fast bodies and bullets, native CCD can replace the integrated trajectory.
Entry zero stores its world-step `stopFraction`. Query the original native
sweep up to that time and hold the corrected pose for the rest of the tick.
If the budget runs out later, only the held pose participates. Samples are
transient.
For rotation the query subdivides each segment up to 128 times, padding
each midpoint orientation by a conservative
bound on motion. GPU-TWIN: exempt — pose sampling, interval selection and
dispatch of the existing Box3D time-of-impact query are host control flow.

Unobserved impulsive turns, full rotations between samples, teleports,
initial penetration and topology changes are outside this model. Conservative
margins can stop a body slightly early. For a changing mesh the physical surface
can temporarily lag the authored render shape. The Scene clips the recook at
contact and retries the remaining edit next tick unless a newer edit replaces
it. This pending geometry is transient and is rebuilt from the authored shape
when restoring a save.

Set `box3dMeshImpactPolicy` in the recipe or via MCP `rules_set`. Standalone
Scene owners use `meshImpactPolicy` in JSON or BodyDesc and
`scene.setMeshImpactPolicy(handle, policy)` between steps. Inspect
`exhaustedA` and `exhaustedB` on each MeshImpact. A field contains the
applied MeshImpactPolicy for that participant or None when it still has
budget or is static. The reported impulse precedes any velocity clearing.

For ECS-owned bodies change the existing motion component before the
deformed-mesh system runs. Declare write access to DeformationMotion.
The next synchronization applies the override without rebuilding the mesh.

```cpp
if (auto* motion = world.tryGet<aiverse::game::DeformationMotion>(entity)) {
    motion->setMeshImpactLimit(8); // false for invalid values, previous value retained
    motion->setMeshImpactPolicy(aiverse::physics::MeshImpactPolicy::Stop);
    // Reset independently with clearMeshImpactLimit() and clearMeshImpactPolicy().
}
```

Component `game.deformation.motion` version 3 saves both overrides. Version 2
retains its numeric override and inherits the policy. Version 1 inherits both
settings. The current tick's hit count stays transient.
GPU-TWIN: exempt — selecting the per-body loop exit and calling native
velocity setters are host control flow. Continue reuses the shared mesh sweep,
native Box3D TOI queries and the existing recook path.

`engine/physics/MeshSweep.inl` shares advancement between CPU and compute
shaders. Each input has 12 float4 values (six starting vertices then six ending
vertices, margin in the first w). Output w is the fraction, 1 for a miss.
Compare fractions within 0.0001. GPU-TWIN: exempt — native tree queries,
motion segment setup, filter checks and body updates coordinate Box3D state.


The axis test in `third_party/box3d/src/mesh_pair_axes.h` shares its implementation
with `engine/physics/MeshPairCompute.h` through `mesh_pair_axes.inl`. The float
parity test compares the oriented axis and signed separation to tolerance 0.0001.
GPU-TWIN: exempt — Box3D BVH callbacks, GJK witness lookup and manifold handoff
reuse the native solver APIs on its owner thread. Run CTest `physics_scene`,
`deformation_mesh` and, on macOS, `deformation_mesh_metal`.
