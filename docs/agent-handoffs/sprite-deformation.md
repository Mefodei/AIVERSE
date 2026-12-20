# Sprite deformation

Use the existing SpriteBatch polygon, UV mapping and caster paths. Author normalized impact and displacement with Rules, preview the native mesh, optionally drive by HP. No simulation writes.

Planning 42e2788333bb2a679189bab87c9b52be5983a131. Updated docs/devlog/systems.json, generated site feed and registered docs/features/sprite-deformation.json. Manifest check passed. Next implement the mesh and preview.

## 5.1.0 sprite deformation

Implementation 051e2bad6d38708247c0bc2736edfa4777dd762a on feature/aiv510_sprite_deform.
See engine/render/SpriteDeformation.h and engine/view/game/GameSprites.cpp for mesh baking and submission.
See apps/studio-web/src/panels/SpriteDeformation.tsx, apps/editor/core/UiOps.cpp and
docs/game-format.md for authoring, native preview and the two-point example.

Mac Studio and Studio session tests built. The studio_session test and tests/editor/ui_sprites_mcp.py
passed. See docs/evidence/sprite-deformation-051e2bad6d.json. The latter covers 1,025 controls including
overlap, winding, HP, invalid data and reopening two authored points. Registry audit passed.
Studio web typecheck, bundle and 530 tests passed. Confirmed the updated bundle in the Mac app.
In an isolated WebKit panel using precomputed native grids and a fixture bridge, selected the canvas,
added a third point, used the right preset, checked the three serialized controls and deleted the third.
This exercise covers panel behavior only. Drag cancellation and rendering in a running game still need
end-to-end verification with a live host.

Next before main, capture Play with mirrored and trimmed atlas frames, check shadows, benchmark dense
scenes, verify other platforms, run the merged-tree Mac quick gate and prepare the public demo.

Grid extension planned for 5.1.0. Validate independent dimensions, topology, persistence and Studio preview on the same renderer.

Planning 8a83acaa51b8f2bf32d5b4015e734f101354ca20. Updated docs/devlog/systems.json, generated feed and docs/features/sprite-deformation.json. Manifest check passed. Next extend engine/render/SpriteDeformation.h and Studio.

## Adjustable sprite grids for 5.1.0

Implementation ef449dfc636f991709cae26baa4667948f02a130 on feature/aiv510_sprite_grid.
engine/render/SpriteDeformation.h validates columns and rows independently before allocation.
apps/editor/core/UiOps.cpp exposes effective dimensions. apps/studio-web/src/panels/SpriteDeformation.tsx
offers two sliders, vertex and triangle counts and Reset grid. See docs/game-format.md for the recipe.

The initial Mac session test build found a duplicate local preview variable. Renamed it and rebuilt.
Mac Studio built with the new bundle. Native studio_session passed including a read-only 20×5 preview.
tests/editor/ui_sprites_mcp.py passed with default and omitted axes, 2×2 through 48×48,
rectangular grids, UVs, winding, invalid dimensions and persisted 20×5 controls.
See docs/evidence/sprite-deformation-4722c81735.json. Web typecheck, bundle and 530 tests passed.
Skill catalog, strict audit and agent contract checks passed.
In WebKit the isolated panel used native MCP grid fixtures via a test bridge. Changing both sliders
from 12×8 to 13×9 showed 140 vertices and 234 triangles, submitted both fields with the original
control and reset to 117 vertices and 192 triangles. The fixture capture is
[Studio mesh detail](../handoff/studio-html5/510-sprite-grid.png).

Before main, measure dense sprite scenes and check live GPU output on target platforms including
trimmed frames, then complete the merged-tree Mac quick gate and demo publication.

Verification rerun on 4722c817350fb2211bb3567100c6f337cbb6298e with the same implementation. Replaced an earlier report that read the elapsed time from a previous log. Both native and MCP checks passed. Next integrate into 5.1.0.

Runtime extension planned for 5.1.0. Use the existing presentation store, immutable meshes and per-frame packets. No ECS writes.

Planning ab6553b6a7a565fa5686977442b6798b23afac6d. Updated docs/devlog/systems.json, generated feed and docs/features/sprite-deformation.json. Manifest check passed. Next bind the view script API and test live updates.

Expanded scope before implementation. Use one persistent ECS source of truth for sprites and 3D. Simulation scripts and native gameplay edit the same component. Renderers only project it. Reuse ModelVertex override for dedicated 3D assets and visibility masks for interior zones.

Scope 5dad0d18a1a46a3489b23acd120a6747e6e2f1a1. Updated docs/devlog/systems.json, generated feed and docs/features/sprite-deformation.json. Manifest check passed. Next implement component persistence and rendering.

## ECS runtime and model interiors

Implementation 2195edcf5edd075615d51c4be5bf628e48cc507c. See engine/game/ObjectDeformation.h,
engine/view/game/ObjectDeformationCache.h, engine/render/PointDeformation.h and docs/object-deformation.md.
The first Metal test used the wrong compute entry point. Changed it to cs_main and verified real
offscreen Renderer3D output from sceneFromSim with two ECS pushes. Red changed at 38,766 pixels and reset
restored the original RGBA bytes. For 1,026 pushes max CPU/Metal vector error was 0.00000379 (<0.0001).
TypeScript duplicate default warnings were corrected before typecheck, bundle and 530 web tests passed.
Native studio_session, MCP and reference catalog checks passed. Next rerun focused checks on the final tree.

## 5.1.0 runtime verification

Tested ff62414b1c100e8f61bfe1c4a891c54dd136e219. See docs/evidence/sprite-deformation-ff62414b1c.json.
The runtime source is game::ObjectDeformation. Simulation Lua and native systems use the same ECS
write, and GameScene carries an immutable shape. The integration does not introduce a second view store.
Map hydration, Lua grid patch, invalid input, independent entities, checksum, save/load, sphere and flat
scene compilation, instance vertex streams, interior masks and GPU resource retirement were covered by
focused build and tests. The Metal fixture draws the same plate through Renderer3D from ECS snapshots
before damage, under two impacts and after reset. The readback matched the original on reset.
Native Studio session, sprite GPU fault tests, 3D and sprite MCP tests passed. The Mac app includes
the 3D panel. Isolated WebKit with a fixture bridge submitted a point at X −0.4 with strength 0.6
and a named interior anchor. The native operation independently tested threshold evaluation.

Use Rules → Types → 3D deformation. See docs/object-deformation.md and tests/render/object_deformation.cpp.
Current support covers dedicated rigid meshes with a shared local frame and authored interiors.
Next before main, check large-scene timings, other platforms, shipped model imports in Play, the merged-tree
Mac gate and public demo. The current images use generated geometry in an offscreen Metal test.

Planned for 5.1.0: project ECS controls onto GameCore collision bodies, integrate movement and projectile hits, sprite picking and Studio settings.

Planning 26fdb5e05ba48c6c5a77214e921ccb4af3c57990 updated docs/devlog/systems.json, generated feed and docs/features/sprite-deformation.json. Manifest check passed. Next implement local-space GameCore contacts and verify before/after/reset.

## 5.1.0 runtime collision (a8b66461278bc5ed9b2d9d31af28cac2a111c98f)

The GameCore type cache in engine/game/DeformationCollision.h samples ECS instance
controls for movement, projectile contacts and engine/game/ColliderShape.h queries.
See engine/view/game/GameSprites.cpp for grid picking and apps/studio-web/src/panels/
SpriteDeformation.tsx and ObjectDeformation.tsx for **Deform collision body**.
Apply the type, then compare separation on opposite sides and after clearing damage.
See docs/object-deformation.md for limitations of radial contacts and sweep sampling.
Box3D meshes, revealed interiors and navigation are unchanged.

Mac debug build including Studio. All 530 web tests passed. The bundled script contains
the new control. MCP recipe reopen, object_deformation, object_deformation_metal,
collider_shape and studio_session passed. See docs/evidence/sprite-deformation-a8b6646127.json
and tests/render/object_deformation.cpp for runtime-only sprite controls, 3D dents,
contact reset, disabled collisions, health scaling, sweeps and camera probes.
Next before main: interactive Play and capture, crowd timings, platform coverage,
public demo and merged-tree Mac quick gate.

5.1.0 plan: reuse Scene and point/grid deformation for single-authority static Box3D mesh replacement, Studio choice and native contact probes.

Planning 1b7097ca31aec6451c1e1e10b5fd9face08f7266: docs/devlog/systems.json, generated feed and docs/features/sprite-deformation.json. Feature check passed. Next implement and verify native mesh exchange.

## ECS Box3D mesh replacement for 5.1.0

Tested fb210a429c7f66764aa0518f906e9f2c3fc9d94a. engine/physics/Scene.cpp
swaps valid static geometry on the original shape. engine/view/game/DeformationMesh.cpp
connects GameCore to a single-authority scene. apps/client/GameClientMatch.cpp
installs it for offline Play. In apps/studio-web/src/panels/SpriteDeformation.tsx
and ObjectDeformation.tsx enable Rebuild Box3D triangle mesh. See docs/object-deformation.md
for native use and frame limits. Dynamic bodies can contact static surfaces.
The GameCore radius and network/replay behavior stay separate.

Mac physics-enabled build. Initial test link failed due to a stale Scene object and
the runtime entry point. Recompiled Scene and switched the test to aiverseMain.
All six focused CTest cases passed, including deformation_mesh (dynamic contact,
triangle count, unchanged ticks, reset, invalid data, HP, restore, removal and
existing scene), physics_runtime, collider_shape, object_deformation,
object_deformation_metal and studio_session. MCP rules round trip passed.
See docs/evidence/sprite-deformation-fb210a429c.json and tests/physics/deformation_mesh.cpp.
Web bundle, typecheck and 530 web tests passed. Native Studio and packager built.
Next before main: Play captures, large-mesh timing, additional platforms, public demo
and merged-tree Mac quick gate.

5.1.0 plan: opt-in dynamic triangle meshes with stable mass and motion, ECS restore and Studio authoring. Verify real contacts against convex shapes.

Planning b11802edbd3fb9f461972077ef898a6e4d2da202 updated docs/devlog/systems.json, generated feed and docs/features/sprite-deformation.json. Manifest check passed. Next test dynamic mesh contacts.

## Dynamic Box3D triangle bodies in 5.1.0

Tested e3bc3ff35b6c13bdf9113178974d59a38f0d2043. engine/physics/Scene.cpp
retains mass and motion across mesh exchange. engine/game/DeformationMotion.h
and engine/view/game/DeformationMesh.cpp publish and restore ECS motion.
In Rules → Types select sprite or 3D deformation, enable mesh replacement,
then Dynamic Box3D body (apps/studio-web/src/panels/DeformationBody.tsx).
Mass and isotropic inertia default to one. Gravity scale defaults to zero.
Use convex counterparts. No mesh–mesh contacts, bullet CCD or lockstep.
External scene owners publish after stepping. See docs/object-deformation.md.

Mac build including Studio and game client. Typecheck, web bundle and 530 web tests
passed. Seven CTest cases and MCP recipe round trips passed on the implementation
commit. See docs/evidence/sprite-deformation-e3bc3ff35b.json. tests/physics/scene_tests.cpp
checks a falling mesh on a static box, the changed support height and velocities.
tests/physics/deformation_mesh.cpp checks static and dynamic sprites and models,
real triangle counts, ray hits, contact, reset, rotation, save/load and both host modes.
Next before main: interactive Play captures, large-mesh timing, additional platforms,
public demo and merged-tree Mac quick gate.

5.1.0 plan: native Box3D mesh pair contact manifolds, per-type ECS opt-out, Studio control, real response, recook and GPU axis checks.

Planning c530c114802c3d1ed896bf7c680c3d6d982428f2 updated docs/devlog/systems.json, generated feed and docs/features/sprite-deformation.json. Manifest check passed. Next integrate the Box3D contact path.

## Mesh pair response in 5.1.0

Tested ba23e749ac801df2aa25f9d0d10924b8f967204d. third_party/box3d/src/mesh_pair.h
uses both BVHs and the shared axis test in mesh_pair_axes.inl. Existing Box3D
manifold reduction and solver apply impulses. engine/view/game/DeformationMesh.cpp
enables pair contacts by default for exact ECS meshes. Use Collide with triangle
meshes on both bodies in apps/studio-web/src/panels/DeformationBody.tsx.
See docs/object-deformation.md for discrete limits, masks and native opt-in.

The first falling plate test missed the changed support. A non-touching contact
was reused across a gap smaller than the recycle tolerance. Pair recycling is now
disabled in third_party/box3d/src/contact.c. tests/physics/scene_tests.cpp passed
for both rebuilt surfaces, empty regions inside overlapping bounds, opt-out,
mask filtering and rotated triangles. tests/physics/deformation_mesh.cpp passed
for two independent displacements closing a gap, bilateral impulse and release
on models and sprites. Metal axis comparison on 243 triangle pairs passed at
0.0001 tolerance. Mac Studio and client built. Typecheck, web bundle and 530 web
tests passed. Eight CTest cases and MCP round trip passed on the implementation
commit. See docs/evidence/sprite-deformation-ba23e749ac.json.
Next before main: interactive Play captures, large mesh timings, additional
platforms, publication and merged-tree Mac quick gate.

## 5.1.0 continuous mesh pairs
Plan opt-in continuous mesh contact on the existing Scene and ECS path, including fast relative motion, vertex changes, filtering and Studio persistence.

Planning commit b387a9a6ac6885ef26b2f9b8bb592cd3bc7d9397 updated docs/devlog/systems.json, generated feed, ownership and docs/features/sprite-deformation.json. Feed generation and staged path check passed. Next implement and verify continuous pairs.

## Continuous mesh pairs in 5.1.0

Implementation 32b51174b592882db906856ab2e9d95ffdd54a4c.
See engine/physics/SceneMeshSweep.inl, engine/physics/MeshSweep.inl,
engine/view/game/DeformationMesh.cpp, apps/studio-web/src/panels/DeformationBody.tsx,
third_party/box3d/src/broad_phase.c and docs/object-deformation.md.
Enable Continuous mesh collision (CCD) on both mesh types. The first hit
clamps dynamic poses, with native contacts and impulses on the next step.
Keep indices and vertex count fixed for vertex sweeps. Teleports are excluded.

The first incremental run used a stale deformation test object. Rebuilt and
verified explicit CCD output for both ECS fixtures and the Metal sweep.
A standalone physics_scene invocation omitted its JSON argument. CTest supplied
the fixture and passed including rotation, relative motion, two recooks,
release, filters, opt-out and a near miss. Fixed the missing planning evidence
field and rechecked the manifest. Mac client and Studio built, web typecheck,
bundle and 530 web tests passed. Eight CTest cases and MCP round trip passed.
CPU/Metal impact fraction maximum error 0.00000006 for 243 inputs, limit 0.0001.
See docs/evidence/sprite-deformation-32b51174b5.json.
Next before main: interactive Play captures, large-mesh performance,
other platforms, publication and merged-tree Mac quick gate.

Initial package inspection found a stale frontend with AIVERSE_STUDIO_WEB_BUILD
disabled. Rebuilt into the configured AIVERSE_STUDIO_WEB_DIST, ran
aiverse_studio_web_assets and checked the packaged index and referenced script
byte for byte against the build, including the CCD label and box3dMeshCCD.

Verification commit cc8603b8adcafeb8fdb7927822b4fbc397d3751d recorded
docs/evidence/sprite-deformation-32b51174b5.json. The path audit then
flagged three missing entries. Added MeshSweep.h, MeshSweep.inl and
SceneMeshSweep.inl to docs/features/sprite-deformation.json for the version audit.

## Multiple CCD hits per tick
Plan immediate impulses, remaining-time sweeps and Studio restitution for ECS meshes. Check rebounds, momentum transfer, recooks and event timing.

Planning commit 2c68eb03d2ec37402e104d43645db6d792441478 updated docs/devlog/systems.json, generated feed, feature manifest and ownership. Feed generation and staged privacy check passed. Next implement time-ordered mesh impacts.

## Multiple mesh impacts in 5.1.0

Implementation d88310f88d2744054d1ed126b7fffad2492da355.
See engine/physics/SceneMeshSweep.inl, engine/physics/MeshImpact.inl,
engine/view/game/DeformationMesh.cpp, apps/studio-web/src/panels/DeformationBody.tsx,
tests/physics/scene_tests.cpp, tests/physics/deformation_mesh.cpp and docs/object-deformation.md.
Enable mesh CCD on both types. Restitution defaults to 0. Read scene.meshImpacts()
after the tick. The mesh pass handles 16 impacts per dynamic body and leaves
ordinary contacts and joints on the original Box3D solver schedule.

The rotating blade regression initially repeated a zero-impulse hit at a
single time. A first filter revision also misinitialized the inverse step
and failed both vertex motion tests. Fixed the initializer and checked closing
speed at the witness. The rotating blade now records nonzero impulses at
distinct times. Tests passed for three rebounds, stale paths, momentum transfer,
shape-driven secondary impact, cap, filter and ECS sprite/model velocity publication.
CPU/Metal impact kernel maximum error 0.00000003 for 243 inputs, limit 0.0001.
Eight CTest cases and MCP round trip passed. Mac client, embedded Play and
Studio built. Packaged UI verified, web bundle, typecheck and 530 web tests passed.
See docs/evidence/sprite-deformation-d88310f88d.json.
Next before main: interactive Play captures, large-mesh timing, additional
platforms, publication and merged-tree Mac quick gate.

## Per-body CCD limits
Plan type defaults, live entity overrides, validation and independent counters with default 16. Verify persistence, reset and Studio authoring.

Planning commit e94e4b789b6552013a3881cce939ee10fea978bd updated docs/devlog/systems.json, generated feed, manifest and ownership. Feed generation and staged privacy check passed. Next implement per-body limits and test save/restore.

## Configurable CCD limits in 5.1.0

Implementation 18cdbbc424e138543abdcf3dff82139631b46f47.
See engine/physics/MeshImpactLimit.h, engine/physics/SceneMeshSweep.inl,
engine/game/DeformationMotion.h, engine/game/GameCore.cpp,
engine/view/game/DeformationMesh.cpp, apps/studio-web/src/panels/DeformationBody.tsx,
tests/physics/scene_tests.cpp, tests/physics/deformation_mesh.cpp and docs/object-deformation.md.
Max impacts per tick is a per-dynamic-body integer from 1 to 256, default 16.
Use box3dMeshImpactLimit for types. Use DeformationMotion::setMeshImpactLimit
or clearMeshImpactLimit before ECS synchronization to change one entity.

Mac physics tests checked independent budgets 1 and 4, tick reset, limits above
16, rejected inputs and stale handles. ECS sprite and model tests checked live
changes without recooking, clear, save/load, and same-tick impacts. Tested the
v1 motion field reader on a legacy payload and the v2 save round trip.
Nine CTest cases and the MCP rules round trip passed. Mac client, embedded Play
and Studio built. Verified packaged frontend, typecheck, 530 web tests and
rendered markup for default/custom values, hidden controls and invalid limits.
See docs/evidence/sprite-deformation-18cdbbc424.json.
Next before main: interactive Play captures, large-mesh timing, additional
platforms, publication and merged-tree Mac quick gate.

## Behavior on CCD exhaustion
Plan backward-compatible hold, stop and continue, independent entity overrides and persistence. Check response after the final impulse, next tick and Studio.

Planning commit a84c084aa0088cf7f75139382619b4739a28df23 changed docs/devlog/systems.json, generated feed, feature manifest and ownership. Feed generation and staged privacy check passed. Next implement post-impact choices.

## CCD policy at the impact limit in 5.1.0

Implementation 9836dc8d7214dd6706cc3947814be9e14219186d.
See engine/physics/MeshImpactLimit.h, engine/physics/SceneMeshSweep.inl,
engine/game/DeformationMotion.h, engine/game/GameCore.cpp,
engine/view/game/DeformationMesh.cpp, apps/studio-web/src/panels/DeformationBody.tsx,
tests/physics/scene_tests.cpp, tests/physics/deformation_mesh.cpp and docs/object-deformation.md.
Set At impact limit on dynamic CCD bodies. Hold retains post-impact velocity,
stop clears both velocities and continue projects the remaining time without
more mesh sweeps. Inspect MeshImpact exhaustedA/B for the policy applied.
Use box3dMeshImpactPolicy on types, setMeshImpactPolicy and clearMeshImpactPolicy
on DeformationMotion for one entity.

Mac physics tests compared the same last impulse with three policies, independent
participant events, linear and angular response, next tick and invalid inputs.
ECS model and sprite tests checked publication, live overrides, reset and save/load.
Checked the v1 and v2 readers with legacy payloads and v3 round trips.
Nine CTest cases and MCP rules round trip passed. Mac client, embedded Play
and Studio built. Verified packaged UI, typecheck, 530 web tests and rendered
markup for all three choices, visibility, default and continue warning.
Initial bundle check searched for a wrong label. Verified At impact limit,
box3dMeshImpactPolicy, entry script and index against the configured build.
See docs/evidence/sprite-deformation-9836dc8d72.json.
Next before main: interactive Play captures, large-mesh timing, additional
platforms, publication and merged-tree Mac quick gate.

## Safe continuation at CCD limit
Plan to guard Continue trajectories without more impulses. Check free paths, nearest barriers, moving meshes and Studio persistence.

Planning commit e1ce3fbbb48629dff544773170f6cb4d33200a38 changed docs/devlog/systems.json, generated feed, feature manifest and ownership. Feed generation and staged privacy check passed. Next implement and verify guarded motion.

## Safe continuation in 5.1.0

Implementation 94fe06978ad8704b313c32bae5b27cd004e32faa.
See engine/physics/Scene.cpp, engine/physics/SceneMeshSweep.inl,
third_party/box3d/src/broad_phase.c, apps/studio-web/src/panels/DeformationBody.tsx,
tests/physics/scene_tests.cpp, tests/physics/deformation_mesh.cpp and docs/object-deformation.md.
Continue safely retains the existing continue value. Remaining time is swept
without extra impulse events. The guard covers eligible mesh CCD pairs and
static convex obstacles. Moving convex shapes, initial overlap and topology
changes are outside this guard. Clipped edits can lag the visual mesh. The
pending recook is transient and a fresh edit supersedes it.

The first ray check approached the back face. Corrected the query to approach
the front face and ignore the moving body. Verified clipped geometry and
the deferred edit on the next step. Tested moving and static mesh barriers,
box, sphere, capsule, masks, opt-out, sensors, unblocked travel, one impulse
and ECS pose publication for model and sprite.
The evidence wrapper expected two limit markers. Both fixtures now run
twice. Updated the expected count to four and reran the suite.
Nine CTest cases and MCP rules round trip passed. Mac client, embedded Play
and Studio built. Verified packaged UI, typecheck, 530 web tests and rendered
markup for selection, visibility and help.
See docs/evidence/sprite-deformation-94fe06978a.json.
Next before main: interactive Play captures, large-mesh timing, additional
platforms, publication and merged-tree Mac quick gate.

## Moving convex guards
Plan relative sweeps after the mesh CCD limit. Check moving hulls, spheres and capsules, rotation, filters, stopped meshes and ECS publication.

Planning commit 144fcdc3a5abc77e359652b5584667929f43fe48 updated docs/devlog/systems.json, generated feed, feature manifest and ownership. Feed generation and staged privacy check passed. Next implement relative convex sweeps.

## Moving convex guards in 5.1.0

Implementation c6652910aa63004bfe6955f4c2156428fdf10f4d.
See engine/physics/Scene.cpp, engine/physics/SceneMeshSweep.inl,
apps/studio-web/src/panels/DeformationBody.tsx, tests/physics/scene_tests.cpp,
tests/physics/deformation_mesh.cpp and docs/object-deformation.md.
Continue safely retains the continue recipe. Mesh and moving convex obstacle
stop together when the remaining trajectories meet. Velocities are retained.
Kinematic targets may be truncated. The model uses centre-of-mass motion
and shortest rotation between tick poses, with conservative angular padding.
It cannot replay changes of direction inside the native world step.

Mac physics tests covered dynamic and kinematic boxes, spheres and capsules,
transverse motion beyond the final bounds, rotation, a stopped mesh,
retreating obstacles, masks, sensors and one move notification per body.
ECS model and sprite fixtures verified clipped pose publication, save/load
and a single budgeted impulse. Nine CTest cases and MCP round trip passed.
Mac client, embedded Play and Studio built. Verified packaged UI, typecheck,
530 web tests and rendered selection, visibility and help.
See docs/evidence/sprite-deformation-c6652910aa.json.
Next before main: interactive Play captures, large-mesh timing, additional
platforms, publication and merged-tree Mac quick gate.

## Convex substep trajectories
Plan native substep samples, chronological mesh guards, turn and near-miss tests and Studio integration.

Planning commit f35ada5b2bd20f47f64ba1b59ca60ba0b44efeca updated docs/devlog/systems.json, generated feed, feature manifest and ownership. Feed generation and staged privacy check passed. Next implement native convex substep samples.

## Convex substep trajectories in 5.1.0

Implementation c0f1f43645e1956684748288e6f74ef2c682f761.
See third_party/box3d/src/solver.c, third_party/box3d/src/physics_world.c,
engine/physics/Scene.cpp, engine/physics/SceneMeshSweep.inl,
apps/studio-web/src/panels/DeformationBody.tsx, tests/physics/scene_tests.cpp,
tests/physics/deformation_mesh.cpp and docs/object-deformation.md.
Continue safely now follows intermediate convex poses on the remaining
timeline of the same ECS tick. The corrected chord takes precedence when
native fast-body CCD replaces the integrated endpoint. Turns within one
substep are unresolved. No recipe migration is required.

The initial build exposed a missing path argument in the interval helper.
After correction, reversal and detour tests passed with 1, 4, 8 and 16
substeps. Sprite and model ECS cases verified clipped poses and one impulse.
Nine Mac CTest cases and the MCP round trip passed. See
docs/evidence/sprite-deformation-c0f1f43645.json.
Built Mac client and Studio, verified packaged help, rendered controls
and 530 web tests. Next before main, capture interactive Play, measure
large scenes, check other platforms, publication and the merged Mac quick gate.

## Intra-substep convex continuation
Plan finer native Box3D solver integration for Continue, same ECS tick and budget.
Check one configured substep, a reversal, a detour, ECS and Studio.

Planning commit 218fe4a449de77255e7ef21dd436545c21c1b7d0 updated docs/devlog/systems.json, generated feed, feature manifest and ownership. Feed generation and staged privacy check passed. Next implement native solver refinement.

## Intra-substep convex continuation in 5.1.0

Implementation 5b9d753921420ddfeb3e2e2950fd2e9528a84d19.
See engine/physics/Scene.cpp, engine/physics/Scene.h, engine/physics/SceneMeshSweep.inl,
apps/studio-web/src/panels/DeformationBody.tsx, tests/physics/scene_tests.cpp,
tests/physics/deformation_mesh.cpp and docs/object-deformation.md.
Continue safely uses four native solver intervals per configured substep when
two enabled CCD meshes and an eligible dynamic convex obstacle are present.
The entire world uses the finer cadence even before exhaustion. This may
affect trajectories and CPU time. Native CCD endpoint correction still
supersedes the trace. Turns within one interval remain unresolved.

An initial eight-substep fixture already overlapped at exhaustion. Moving
the sphere farther back isolated the intended later crossing. Reversals
and detours passed at 1, 4, 8 and 16 configured substeps. Hold, masks, sensors
and a missing peer retained normal cadence. Sprite and model ECS fixtures
covered one configured substep, one tick and one impulse.
Nine Mac CTest cases and the MCP round trip passed. See
docs/evidence/sprite-deformation-5b9d753921.json.
Built Mac client and Studio, verified packaged help, rendered controls
and 530 web tests. Next before main, capture interactive Play, measure
large scenes, check other platforms, publication and the merged Mac quick gate.

## Intra-interval convex continuation
Plan endpoint-preserving acceleration curves, conservative native TOI guards,
a hidden excursion and a near miss, ECS and Studio integration.

Planning commit 962ff16998cb94dc6587702c08e2099fe2fed58d updated docs/devlog/systems.json, generated feed, feature manifest and ownership. Feed generation and staged privacy check passed. Next implement native acceleration sampling and guarded trajectory queries.

## Convex acceleration arcs in 5.1.0

Implementation 1d85a59de44314dbec4cc44b2c6bd1df0220e973.
See third_party/box3d/src/solver.c, third_party/box3d/src/physics_world.c,
engine/physics/Scene.cpp, engine/physics/SceneMeshSweep.inl,
apps/studio-web/src/panels/DeformationBody.tsx, tests/physics/scene_tests.cpp,
tests/physics/deformation_mesh.cpp and docs/object-deformation.md.
Continue safely estimates centre-of-mass motion inside each interval by a
quadratic matching both native poses. Query margins bound chord error.
Locked and constrained components remain linear. Native fast-body endpoint
correction still takes precedence. No new solver intervals or recipe fields.

Mac physics tests covered gravity and applied force with clear endpoints,
a near miss and budgets ending before, during and after the excursion.
Sprite and model ECS fixtures verified clipping beyond both interval endpoints.
Nine CTest cases and the MCP round trip passed. See
docs/evidence/sprite-deformation-1d85a59de4.json.
Built Mac client and Studio, verified packaged help, rendered controls
and 530 web tests. Next before main, capture interactive Play, measure
large scenes, check other platforms, publication and the merged Mac quick gate.

## Convex contact timing
Plan impulse-aware interval traces and native CCD stop times with guarded
motion before and after the stop. Verify native, ECS and Studio behavior.

Planning commit a5c8d668dfb5b179a9c95963a673eaf55efe644a updated docs/devlog/systems.json, generated feed, feature manifest and ownership. Feed generation and staged privacy check passed. Next implement native impulse and CCD timing.

## Convex contact timing in 5.1.0

Implementation d6ca00b3701513a3b89b0c640bfffb6ccccb59dc.
See third_party/box3d/src/solver.c, third_party/box3d/include/box3d/box3d.h,
engine/physics/SceneMeshSweep.inl, apps/studio-web/src/panels/DeformationBody.tsx,
tests/physics/scene_tests.cpp, tests/physics/deformation_mesh.cpp and docs/object-deformation.md.
Continue safely records net constraint velocity changes at the native solve
barrier. Tangential acceleration survives oblique impacts. Native fast-body
CCD uses its original time of impact and then holds the corrected pose.
Multiple contacts combined by the solver cannot be replayed as separate
timed impacts. Free motion inside each interval is still an approximation.

The incline test initially assumed an ideal plane normal. It now checks
the measured jump tangent and zero normal bend independently. Both bullet
and ordinary bodies passed pre-stop, held-pose and clear-path cases.
Sprite and model ECS cases covered the held pose. Nine Mac CTest cases
and the MCP round trip passed. See docs/evidence/sprite-deformation-d6ca00b370.json.
The guard benchmark includes one thousand spheres and a 2048 triangle mesh,
four warmup ticks and 24 timed ticks. AABB pruning reduced the initial
Debug Continue median from 42.68 to 22.29 ms in local paired runs.
Built Mac client and Studio, verified packaged help, rendered controls
and 530 web tests. Next before main, capture interactive Play, verify other
platforms, publication and the merged Mac quick gate.
