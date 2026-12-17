---
name: aiverse-terrain
description: Change AIVERSE terrain of a map - cliff levels, heightfield simulation, sub-cell detail surface, materials and splat, heightmap PNG import/export, planet relief - through MCP and the «Рельеф» window, keeping old games' checksums.
packages: terrain-pbr
---

# Terrain: levels, heightfield, detail, materials

Use when a task sculpts or paints relief, switches a game to `model: "heightfield"`, adds a detail surface or
imports a heightmap. Map generation from presets is `skills/world/aiverse-map-generation`; whole-map building is
`skills/world/aiverse-map-build`; spline water is `skills/world/aiverse-water`.

Authority: `docs/terrain.md` (contract and branches), `docs/game-format.md` (keys), `docs/terrain-textures.md`.

1. Decide the layer. Simulation layers (`rows`, `levels`, `corners` with `rules.terrain.model: "heightfield"`)
   change pathing, vision and checksums; visual keys (`terrain` block, `detail`, splat, materials) do not.
2. Simulation relief: `terrain_level`, `terrain_height`, `terrain_heights`, `map_heightfield`; heightfield maps
   get slopes from corners (`MapGrid::surfaceHeight`), so check `move.maxSlope` of ground types afterwards.
3. Visual relief: `terrain_detail {action: create, scale}`, then `terrain_sculpt` (raise / lower / smooth /
   flatten / noise / set / erode / stamp) and `terrain_paint_material`; per-cell materials with
   `terrain_material` / `terrain_paint`. Code: `apps/editor/core/TerrainDetailOps.cpp`,
   `engine/view/game/GameTerrainSurface.h`.
   Visible texture repeat on sediment / gravel / sand / soil layers: `terrain_layer_tiling {layer, stochastic: true}`
   (game.json / rules.json `terrain.layers[i].stochastic`; High tier). TerraWeave clipmap palettes set
   `TerrainMaterialSlot::stochasticTiling`. Shared kernel `engine/render/StochasticTileSampling.h`; leave it off for
   structured maps (tiles, bricks) and use the control `noDetile` bit where a cell must repeat exactly.
   Undergrowth, moss, litter and pebbles over the whole map without entities: `terrain_ground_cover {cover}` writes
   game.json `terrain.groundCover` (kinds of patch models with `perCell` per terrain layer id, `maxSlope`, `scale`;
   presentation only, streamed around the camera; `engine/view/game/GameGroundCover.h`, docs/game-format.md § Ground
   cover). Author many small plants as one patch model per square metre or more, `perCell` below 1.
   In Studio open Terrain → Ground cover. Set radius, chunk size and seed. Add a kind, enter project-relative
   model paths (one per line) and layer IDs with densities, then apply. Re-read after a concurrent edit.
   The same MCP operation reads with no arguments, replaces with {cover} and clears with {cover: null}.
   Winter on scenery models: `terrain.cover "models"` (with `"level": "physis"`) is the mean snowpack of a full snow
   coat; PBR models whiten on upward faces and foliage, movers keep their colour (`terrain_season_set {"modelSnow"}`,
   docs/game-format.md § Season cover).
   Studio terrain editor (docs/terrain-editor.md): the Terrain panel's Scene brush (Sculpt, Paint, Vegetation,
   Objects; InputFlow scene contexts, one History step per stroke). Brush kernels are shared
   (`engine/world/TerrainBrush.h`, GPU twin `GpuTerrainBrush.h`), so an MCP dab equals a Studio dab.
   Vegetation / props / rocks: `terrain_scatter {x, z, radius, types[], density, spacing, maxSlope, minHeight,
   maxHeight, scaleMin, scaleMax, randomYaw, seed, mode: add|erase}` (objects of rules types with
   components.Transform yaw / scale; deterministic per seed). Trees and rocks from the modeling generators are
   ordinary types here.
   On pause in MARKUP (no rebuild): LivePatch Kind Logic target `terrain` with `{"strokes":[{tool: sculpt|paint,
   op, layer, points: [[x,z]...], radius, strength, hardness}]}` (`engine/livepatch/TerrainPatch.h`); objects on
   pause go through Kind Object / target `types` spawn. Heightfield-simulation maps: paint only on pause.
4. Heightmaps: `heightmap_export` / `heightmap_import` (16-bit PNG; `detail: true` for the detail grid).
5. Planets: the same tools with `body` and `face` (`apps/editor/core/PlanetDetailOps.cpp`,
   `engine/view/game/GamePlanetDetail.cpp`); planet bodies themselves - `skills/world/aiverse-planets`.
6. Check: `map_validate` (slopes, visual surface vs simulated ground on walkable cells), `view_screenshot`,
   a bot match (`match_run`); 2D tile games must look unchanged (`~/.aiverse/packages/templates/tiles2d`, `~/.aiverse/packages/templates/km2d`).

Invariants: the view never writes simulation layers; the terrain mesh is not rebuilt during play (editor edits
rebuild dirty chunks only); old maps without a `terrain` block keep pixels and checksums.

Limits: one surface height per cell column (no overhangs or caves; block worlds are the voxel packages,
`skills/world/aiverse-voxel-world`); runtime terrain deformation beyond digging/craters is not supported.

Workflow recipe over existing engine code and MCP tools; no runtime library.
