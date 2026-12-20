---
name: aiverse-tiles-2d
description: Build 2D tile-based AIVERSE games and maps through MCP - tilesets, tile layers, painting, sprites and atlases, checked with map_ascii and screenshots.
---

# 2D tiles

1. `tileset_list` - tilesets of the game; images and tile ids live in the game's tileset files (`game_file_read`).
2. New art: `asset_import` the sheet, describe the tileset with `game_file_write`; texture atlases are built by the atlas step of `aiversebuild` (`engine/atlas`), do not pack by hand.
3. `tiles_init` on the open map (layer, tileset, size) -> `tile_paint` (cells, brushes) -> `tile_info` to inspect a cell; `tiles_remove` to drop a layer.
4. Gameplay meaning stays in the map characters / terrain (`terrain_paint`): tiles are the picture, passability comes from terrain unless the tileset declares otherwise.
5. Check: `map_ascii`, `map_validate`, `view_focus` + `view_screenshot` at gameplay zoom; seams and wrong rotations show only on screenshots.
6. Units and buildings as sprites: the type's `view` block (`docs/models.md`), Spine skeletons `docs/spine.md`.
7. Bots: `match_run` - tiles never change pathing silently; if bots stall, compare terrain with the painted picture.

Runtime library: none. Workflow over the engine MCP tile tools.

## Sprite deformation (5.1)

For upright or billboard sprites set `types.<id>.sprite.deformation` via `rules_set`.
Use `{"points":[{"x":0.2,"y":0.3,"radius":0.3,"dx":1,"dy":0},{"x":0.8,"y":1,"dy":-1}],"byHealth":true}`.
Add arbitrary points in normalized source coordinates.
Set optional `columns` and `rows` on the deformation object, outside `points` (integers 2–48,
defaults 12 and 8). For example, choose 24 by 8 for finer horizontal detail.
Check that the preview returns the requested dimensions and six indices per cell. Call `sprite_deformation_preview` with that
object as `recipe` and `hp` in 0–1 to inspect UV, XY and triangle indices. Verify with `rules_get`
and inspect the mesh in Studio Rules → Types. See `docs/game-format.md` for limits and examples.

## Local sprite and model damage (5.1.0)

For direct visual dents, use the persistent game.deformation ECS component. Use
`game::setObjectDeformation` in native systems or `game.set_deformation` in simulation Lua.
For a rigid model opt into `types.<id>.view.deformation` via `rules_set`, specify local
`points` with radius, direction and strength, and use `interiors` with node, x, y, z and
threshold. Preview with `object_deformation_preview` or Studio Rules → Types → 3D deformation.
Check the model in Play. For sprites use `types.<id>.sprite.deformation` and
`sprite_deformation_preview`. See `docs/object-deformation.md` for coordinate conventions,
native writes and reset. Physics and MORPH spring constraints remain independent.

### GameCore collision
Use **Deform collision body** in Studio Rules → Types for sprite or 3D deformation.
Set `collision: false` in the type recipe for visual-only damage. Check separation and
projectile hits on both sides before and after clearing ObjectDeformation. The ECS
contact radius follows local displacement up to twice its base size. For Box3D surfaces enable Rebuild Box3D triangle mesh in offline Play.
Navigation remains unchanged. See `docs/object-deformation.md` for coordinate conventions.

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
