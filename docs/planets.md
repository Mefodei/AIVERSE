# Planets, orbits and terrain generation — design and contract

Written by MAIN as stage 0 for the agents `agent-planet-sim`, `agent-planet-render`, `agent-terrain-gen`.
Everything here is additive: a map without `world` / `generate` loads, plays and looks exactly as before
(checksums of every game in `templates/` must not change).

## ECS ownership in 5.1.0

Read `game::planetSurfaceState(world)` for the immutable authored recipe, current surface
and terrain revision. Use `GameCore::stagePlanetTerrain` for validated edits.
The grid and spatial hash receive the same immutable surface from `bindPlanetSurface`.
World copies share unchanged geometry. Saves retain the previous recipe, revision and
corner encoding. Flat worlds have no geometry and a zero revision.

Decorative map lights remain presentation data. `GameLights::parseLightWorld` imports
each authored object as a `GameLights::Light` component in a presentation World.
Runtime, Studio preview and light baking use this importer. Source indices preserve
editor selection across invalid and filtered rows. No light enters simulation hashes.

GPU-TWIN: exempt — map import and binding immutable references.
SIMD: exempt — JSON parsing and structural ECS writes.

## 1. Bodies

A map either describes today's flat battlefield (implicitly one body of kind `plane`), or has a `world` block:

```jsonc
"world": {
  "bodies": [
    {"id": "sun",   "kind": "star",   "radius": 40, "visual": {"color": [255, 220, 160]}},
    {"id": "terra", "kind": "planet", "radius": 64, "faceSize": 48, "seaLevel": 0,
     "orbit": {"around": "sun", "radius": 900, "period": 1200, "phase": 0.1},   // period in seconds, phase in turns
     "orbitAltitude": 12,                                                       // shell for move.layer "orbit"
     "terrain": {"faces": [ {"rows": [...], "levels": [...]}, ... 6 faces ], "corners": [ ... ] | "cornersFile": "maps/x.terra.r16"},
     "generate": { ... see §4 ... }},
    {"id": "luna",  "kind": "moon",   "radius": 20, "faceSize": 16, "orbit": {"around": "terra", "radius": 160, "period": 300}}
  ],
  "start": "terra"            // body the camera starts on
}
```

- `kind`: `plane` (today's map; only as body 0 and only implicitly for now), `planet` / `moon` (cube-sphere surface),
  `star` (no surface; light source, visual, may be impassable/damaging later).
- Orbits are circular and deterministic: angle(t) = phase + t / period (turns), position via `fxCosTurns`/`fxSinTurns`
  in the parent's orbital plane (XZ plane of the parent). A body without `orbit` is fixed at the world origin
  (or at `"pos": [x, y, z]`).
- All gameplay quantities are Fixed; sizes in world units (the flat-map cell is 1 unit).
- `"nereid": true | {"depth": d, "current": v, "axis": [x, y, z], "priority": p}` on a planet or moon makes its sea a
  NEREID water body on the sphere (`engine/world/nereid/NereidSphereWater.h`): one entity with
  `WaterSphereComponent` (centre = the body anchor, surface = `radius + seaLevel`, floor = surface - `depth`,
  default radius / 4; `current` m/s eastward about `axis`, default still water). Entities with a `WaterProbeComponent`
  and `WaterSphereContactComponent` get radial depth, the current and (with `WaterBuoyancyComponent`) buoyancy along
  the radial up; native modules add the probes. Maps without the key register nothing (saves and checksums unchanged).

### Drift on a spherical sea

To carry mobile ships with a current, set the body's `nereid` block, for example
`{"current": 5, "axis": [0, 1, 0], "drift": true}`. The speed is in metres per second.
Use water cells on the map. On a heightfield, the water surface must also be above the ground.
The default is off. A negative speed reverses the current. Drift acts before the water probe
is updated, including while a ship is idle. Airborne, transported and directly controlled
units stay under their own movement systems. Only the pure naval layer participates.

For loose debris, include `engine/world/nereid/NereidSphereDrift.h` and add
`world.add<aiverse::lib::nereid::WaterDrifterComponent>(piece)` to a non-unit entity with a
`Transform` in the water. Set `enabled = false` to anchor it. A drifter preserves its radial
distance, so buoyancy and rigid-body drag should not also drive the same object.
A step that would leave the water, cut a blocked corner or skip a cell is rejected.
Choose a speed and tick rate that keep the displacement within one neighboring cell.
Drift does not simulate tides or match wave crests to a rendered frame.

### Ocean swell

To give a planet a moving sea, add these fields to its body in `world.bodies`.

```json
{"seaLevel":4,"nereid":{"waves":{"amplitude":1.3,"period":6,"cycles":5,"direction":[1,0,0]}}}
```

The surface moves up to 1.3 metres above or below mean sea level every six seconds.
The direction is local to the planet. Buoyancy, ocean vertices and naval placement
use the last completed simulation step. Pausing freezes the swell. Small ripples
in the shading do not move the hull. A coarse mesh interpolates between vertices,
so short waves can look flatter than the point sample. Omit waves for calm water.

## 2. Cube-sphere surface

Six faces, each an N x N cell grid (`faceSize` = N). Cell id = `face * N * N + y * N + x`.

Face order and basis (cubemap convention). A face point is `n + u * s' + v * t'` with s, t in [-1, 1]:

| face | n | u | v |
|---|---|---|---|
| 0 | +X | (0, 0, -1) | (0, -1, 0) |
| 1 | -X | (0, 0, +1) | (0, -1, 0) |
| 2 | +Y | (+1, 0, 0) | (0, 0, +1) |
| 3 | -Y | (+1, 0, 0) | (0, 0, -1) |
| 4 | +Z | (+1, 0, 0) | (0, -1, 0) |
| 5 | -Z | (-1, 0, 0) | (0, -1, 0) |

- Cell coordinate a in [0, N] maps to s = 2a/N - 1, then the **tangent warp** s' = tan(s / 8 turn)
  (`fxTanTurns(s / 8)`) for near-uniform cells. Direction = normalize(face point); surface point =
  direction * (radius + height).
- Heights: `corners` per face, `(N+1)*(N+1)` int16 in 1/16 units (same unit as flat-map `terrain.corners`), faces in
  order 0..5, row-major. Edge/corner vertices shared between faces are stored on every face and must be equal;
  loaders average duplicates defensively; tools must write them equal.
- Per-face gameplay layers use the flat-map characters (`rows`, `levels`, fields, ...) per face.
- Neighbours across a face edge follow from the basis above (helper functions live in the sim; the view and
  the generator use the same code, `engine/spatial/CubeSphere.h` (SPATIUM, namespace `aiverse::spatial`)).
- Map objects/players on a planet: `"at": {"body": "terra", "face": 2, "x": 10.5, "y": 7}` (cell coordinates).

## 3. Simulation model (agent-planet-sim) — implemented

- **Grid layout.** `Surface` (`engine/spatial/Surface.h`) stacks the 6 faces of every surface body as rows of the one
  `MapGrid`: width = max faceSize, body b occupies rows `[rowBase, rowBase + 6N)`, grid cell = `(rowBase + f*N + y) * W + x`.
  Every per-cell layer (flags, levels, fields, vision, blocked, clearance, ...) works unchanged; cells `x >= N` of a smaller
  body are void. `Surface::gridCell(body, face, x, y)` / `cellFace(c, ...)` convert.
- **Positions.** Sim positions are body-local + an anchor: `pos = anchor(b) + local`, `anchor(b) = (8192 + 4096 b, 0, 0)`.
  So a position says by itself whether it is on a planet (`Surface::onSphere`) and on which body (`bodyAt`) — no extra
  component, and flat maps (x < 2048) never take a planet code path. Ground units stand at `dir * (radius + height)`,
  orbit units on the shell `radius + orbitAltitude`. World position = `bodyPosition(b, t) + (pos - anchor(b))`.
- **Routing.** `MapGrid::cellOf / cellXY / centerOf / offsetCell / canMoveCells / passableAt` hide the surface; pathing
  (`findPath` → A* on the neighbour table, string pulling along chords), clearance, `nearestPassable`, field search,
  free spots, auto-build spots and melee slots go through them. `dist2D` is the 3D chord on planets (xz on flat maps).
  Spatial hash: coarse cube-sphere buckets (~4x4 cells) per body. Movement: tangent-plane steps re-projected onto the
  surface / shell (`moveSphere`), slope speed from corner heights; separation in the tangent plane.
- **HPA\* on planets** (`MapHpaSphere.cpp`, the counterpart of `MapHpa.cpp`: same 10/14 costs, entrance rule, A\*
  refinement). Bodies with >= `rules movement.planetHpaCells` cells (default 65,536 = the flat 256x256 threshold, i.e.
  faceSize >= 105) route trips longer than 2 clusters through it; smaller bodies (templates/planets) keep plain A\*.
  `AIVERSE_PLANET_HPA=1|0` / headless `--planet-hpa on|off` force it (tests, benchmarks; all peers must agree).
  - Clusters: 16x16 tiles of each face; the last row / column is partial when faceSize is not a multiple of 16.
    A cluster is a rect of grid rows, so cluster costs are a Dijkstra on the neighbour table inside the rect.
  - Borders: every orthogonal cell step between two clusters, taken from the surface neighbour table — inside a face
    and across seams alike, whatever the relative orientation of the two faces. Pairs are ordered by (side, position
    along the side of the lower cluster); entrances are the classic runs (middle of a short run, both ends of a run
    of 6+). Cube corners: only the orthogonal steps exist between the three faces (the diagonal through the vertex
    does not), so a corner cell has a seam pair with each of the two other faces; no special case.
  - Bodies are separate cluster ranges with no shared border (paths never cross bodies; transit is separate).
  - One graph per path layer (layer + slope class), built at match start for every moving type's `pathLayer`;
    `MapGrid::block` / `cellChanged` mark the touched clusters dirty, the next query rebuilds their borders and the
    clusters on both sides (pure function of the grid, never hashed). Goals inside obstacles are routed to the nearest
    free cell (no node-budget exhaustion on "walk up to a building" queries).
- **Flow fields** (opt-in, `movement.flowField`; docs/nav.md) work on planets too: full fields on small bodies,
  hierarchical over the planet HPA* graph on big ones; fields never extend to other bodies.
- **Vision.** `Vision.cpp` (`visionSphereRef` = the definition): cells within sight (offset walk across seams), 3D sight
  line sampled once per cell against the ground radius + blockers → hills and the horizon hide; air/orbit units see
  everything in range. The fast pass (`visionSphereFast`) gives the same cells in the same order: a unit at the same exact
  position, sight and type for a second pass keeps its list of visible cells and replays it (with the reference's skip of
  cells already lit for the owner); lists are dropped when a 16 x 16 tile their sight lines sampled gets a new blocker /
  dug cell. Moving units take the reference path with cheaper exact primitives (interior squares without seam folds, cell
  centres and squared ground radii cached, sqrt-free distance test, division-free cell-edge walk). See docs/terrain.md § Vision.
- **Footprints** lie inside one face (`footprintAt(t, c, x0, y0, surface)` gives a plain grid rect or -1).
- **Bodies / orbits**: angle(t) = phase + t / period (turns), position via `fxCosTurns`/`fxSinTurns` in the parent's XZ
  plane; Fixed. Hashed (bodies, corners sample, transits) only when a world exists.
- **Transit**: `kCmdTransit`; component `Transit {from, to, depart, arrive, fromWorld, toWorld, arrival}`; the unit is
  `kUnitInHand | kUnitInTransit` (off every surface) until `arrive`.
- **Territory / dungeon on planets** (`Dungeon.cpp`, agent-planet-render): the per-cell `territory`, `dig`,
  `digMark` and `room` layers work on the stacked grid like every other layer; the neighbourhood code branches on
  `MapGrid::surf` (flat maps keep their exact x/y loops, checksums unchanged). `startRadius` squares around starting
  structures and discs around `players[].start` (`{body, face, x, y}` via `mapPos`) are cell offsets across seams;
  unit `claim` scans an offset square around the unit; the claimer / digger job search (`bfsCells`) and
  `adjacentOwned` use the 4 surface neighbours with `canMoveCells`; structure capture (`claimedByTerritory`
  ring, `capturable` centre) reads the footprint ring across seams; rooms flood-fill over surface neighbours (centre =
  mean of the cell centres projected back onto the surface); dig / paint-room rects are offsets from the first cell;
  `frontFrom` (auto-train fronts) is a BFS over the body. Territory victory / income only count cells and work as is.
  The bot's dig planning uses the same neighbours. Test: `planet_territory_claims_and_dig_cross_seams`.
- **Lanes** (`Lanes.cpp`): garrison pairs on the same body get a 3D Catmull-Rom spline through body-local control
  points projected onto the surface; offset lanes shift along `tangent x up`; lane walkers keep the 3D points.

### API for the view / editor / generator

| need | call |
|---|---|
| is this a planet map, bodies, layout | `GameCore::surface(sim)` → `const Surface*` (null on flat maps): `bodies`, `startBody`, `findBody(id)` |
| body centre at a sim tick | `GameCore::bodyWorldPosition(sim, body, tick)` (Fixed; view: `float(...)` at tick + alpha) = `Surface::bodyPosition(body, seconds)` |
| entity world position | `GameCore::worldPosition(sim, e, tick)` (transit interpolated); body of a position: `bodyOf(sim, pos)`; body-local = `pos - Surface::anchor(body)` |
| surface point / normal | `Surface::facePoint(body, face, a, b)` / `faceNormal(...)` (body-local); `Surface::up(pos)`, `heightAt(pos)`, `project(pos, alt)` |
| fog per body | `GameCore::cellVision(sim, player, body, face, x, y)` (0/1/2), or `GameState::vision[player][surface->gridCell(body, face, x, y)]` |
| place players / objects (generator, map JSON) | `"at": {"body", "face", "x", "y"}` on entities / players' `start` / waves (`GameCore::mapPos`); fields per face |
| sphere paths (fair starts) | `MapGrid::findPath(fromPos, toPos, layer, out, maxNodes)` (HPA\* on big bodies; raw cells: `sphereCellPath(s, g, layer, hpa, cells)`) with positions from `Surface::cellCenter(gridCell(...))` or `anchor(b) + facePoint(...)`; after `Simulation::setup`, the module's `state(sim).grid` |
| cube-sphere maths | `spatial::CubeSphere` (`engine/spatial/CubeSphere.h`, SPATIUM): cells, dirs, seams, `offset`, corners; GPU `GpuCubeSphere.h`; points on a sphere `SphereIndex.h`; any sphere grid through `SphereTopology.h` (cube-sphere default, `GeodesicSphere` alternative) |

## 4. Terrain generation (agent-terrain-gen)

```jsonc
"generate": {"preset": "continents", "seed": "match" | 12345, "players": 4, "symmetry": "auto", "params": { ... }}
```

- On a flat map: top-level `"generate"`; on a planet: `body.generate`.
- Deterministic integer/Fixed code only (noise, erosion, biomes, water, resources, start positions) — it runs at
  match start in lockstep (`"seed": "match"` takes the match seed), in headless, and in the editor/MCP (bake to a
  static map). Same seed + params + engine version = bit-identical map on every platform.
- Fair starts: symmetric layouts on flat maps; on planets maximally separated start sites, flattened base areas,
  equalised resources and path distances, validated with the pathfinder.
- Presets per genre: continents, islands/archipelago, highlands/canyons, Dungeon Keeper caves (dig layer), lanes
  (MW2), classic Warcraft/Red Alert land maps, TA metal maps, planets (rocky, ocean, moon).

Implemented (agent-terrain-gen, `modules/rts/gen/`, format and params: docs/game-format.md § Map generation):
- `body.generate` with presets `rocky`, `ocean`, `moon`: heights and land biomes from TerraWeave fields on the sphere (`engine/world/TerraWeaveSphere.h`: the TerraWeave octave sum and climate model sampled in 3D, so faces join without seams; `params.heights: "fbm"` keeps the older 3D fBm) at `CubeSphere::cornerDir` (GameSphere.h),
  so duplicated seam corners are bit-identical (and averaged defensively); craters for moons; sea level by quantile (written
  relative to `seaLevel` 0); faces get `rows` (`~` water, `#` peaks, `.` ice over polar seas), `terrain.material` per face
  (layer digits like `terrainMaterial`), `corners`; `generated.starts` = maximally separated land sites
  (farthest-point sampling with `sphereArcTurns`) as `{body, face, x, y}`, flattened base areas; `generated.minStartArc`.
- Runs at match start from `GameCore::setup` (per body seed = match seed mixed with the body index for `"seed": "match"`).
- Whole planet maps (map-level `generate` with a planet preset, `engine/game/gen/GenWorld.cpp`): bodies from the template's
  world, layouts `shared` (polar rotational symmetry, exact for 2 / 4 players) and `separate` (one identical planet per player),
  kit / near / far / moon objects with `at`, players' `start` as `{body, face, x, y}`, flattened bases away from face seams,
  graded causeways, fairness measured with `MapGrid::findPath` on the generated map after `Simulation::setup`
  (`generated.paths`, `pathSpread`, `nearResources`). MCP `map_generate` / editor **Генерация** (layout combo) work on planet maps.

## 5. Rendering (agent-planet-render)

Cube-sphere terrain with per-face quadtree/CDLOD chunks (reuse the flat terrain's materials, quality tiers and
water), orbit camera (surface ↔ planet ↔ system zoom), picking on spheres, units oriented to the local up,
fog of war and ground overlays on spheres, atmosphere/ocean with quality tiers, stars and orbit lines, a sphere
minimap. The flat path (`RtsTerrainRender`, `RtsTileView`) must not change.

Implementation (all presentation, float; nothing here touches the simulation):

| file | what |
|---|---|
| `modules/rts/view/RtsPlanet.{h,cpp}` | `PlanetWorld` / `PlanetBody` from the map `world` block (`loadPlanetWorld`: the one place to switch to sim bodies), circular orbits `center(body, seconds)`, `PlanetSurface` (corner directions from `RtsSphere` converted to float once per body, duplicates averaged, heights, normals, `heightAt` on the same triangles as the mesh, `raycast`) |
| `GamePlanetFlora.{h,cpp}` | TerraWeave trees and rocks: Arbor / rock prototypes, one site per land cell chosen by `terraweave::placeOnSphere` (sphere climate, slope, height), drawn on the visible side of the body within 260 units; body `visual.flora` |
| `GamePlanetRender.{h,cpp}`, `GamePlanetShaders.h` | `PlanetRenderer`: per face a quadtree (leaf 16 x 16 cells, one quad per cell; level k = 2^k cells per quad), CDLOD selection (`lodRange` 48, doubling per level), geomorph to the coarser grid in the vertex shader, skirts on every chunk edge (LOD cracks and face seams), lazy chunk builds (max 24 per frame, the parent stands in), culling per chunk: bounding sphere vs frustum + horizon (angular cap beyond the body's limb). Chunk vertices are chunk-relative (float precision on big bodies). Ocean = the same chunks projected onto the sea sphere (alpha blended, only chunks with corners near sea level; each pixel is cut where the ground under it is above the sea), shaded with NEREID's wave model (`engine/render/NereidWaveShaders.h`, sampled triplanar on the sphere): colour by depth, shallow water and foam along the coast. Sky: fullscreen starfield + star glow; stars = emissive spheres; far bodies (< 3 px) = plain spheres; atmosphere shell (analytic rim scattering, additive, Medium+ material tier); orbit lines at planet / system zoom; aerial haze and a night side ambient |
| `GamePlanetCamera.h` | `PlanetCamera`: the LENS sphere-orbit camera body (`engine/render/CameraSphereOrbit.h`, [camera-behaviors.md](camera-behaviors.md)) fed with the focused body; focus direction on a body + parallel-transported forward vector (no poles, no seams), pitch, distance. Zoom regimes blend the target from the surface point to the body centre (`planetBlend`) to the system centre (`systemBlend`); the frame turns into the orbital plane at system zoom. `focus(body)` = smooth transition. `render::SphereViewFrame`: the renderer draws in a "view world" (focus point at the origin, local up = +Y), so `Camera`, shadows, the light map and overlays work unchanged near the focus |
| `GamePlanetGroundFx.{h,cpp}` | territory / road overlays on sphere faces |
| `GamePlanetView.cpp` | `GameView` on planet maps: `setSimWorld` (match) / `setWorld` / `updateWorld` (editor: only chunks over changed corners rebuild), `sceneFromSphere`, `drawPlanets` (objects placed in their body's tangent frame: local up = normal of the sphere, flat-map style east (+a) / south (+b) axes so flat facings keep working; orbit units on their shell with a ground mark; transit units between bodies; selection rings, move markers; health bar anchors hidden behind the body), `pickPlanet`, fog of war per body (vision atlas 3 x 2 faces of N x N) |
| `apps/client/ClientPlanet.cpp`, `MinimapPlanet.cpp` | orbit camera input (wheel / pinch zoom, MMB / one-finger drag rotates over the surface, Q / E or two-finger twist turn, arrows / WASD / screen edges move, PageUp / PageDown pitch, Tab next body, Space back to base); globe minimap around the focus (fog, units, view box; click = look there), system panel at system zoom (click = focus a body) |
| `apps/editor/core/PlanetOps.*` | sculpt / paint / material brushes on MapDoc bodies (`DocBody` corners / cells / per-face `material`) (3D angular brush across face seams; duplicated seam corners written equal); MCP: `terrain_sculpt` / `terrain_paint` / `terrain_material` with `body` + `face` + `x`, `y` (cells on that face) or `dir` [x, y, z]; `planet_info` |

Simulation wiring (match maps): `GameView::setSimWorld(gs.surface, gs.grid, map)` builds the view world from the
simulation's `Surface` — bodies, orbits (`PlanetWorld::center` = `Surface::bodyPosition`, the same Fixed maths as
`GameCore::bodyWorldPosition`), corner heights exactly as the sim holds them (seams averaged by the loader, so units
stand on the drawn ground) and cell flags of the stacked grid; the map JSON only adds visual keys (atmosphere, colours,
whether a body has an ocean). `sceneFromSim` hands planet maps to `sceneFromSphere`: every object gets
`SceneObject::body` and body-local `pos` / `facing` / `target` (sim position − `Surface::anchor(body)`), units in
transit get `body = kBodyTransit` and a world position interpolated between `Transit::fromWorld` / `toWorld`
(like `GameCore::worldPosition`). Fog of war: the viewer's vision of the stacked grid (RtsFog fade / blur) cut into
every body (`PlanetRenderer::setVision` per body; minimap per body). Client picking returns sim-space points
(`anchor(body) + local`) used directly as command points; footprints are snapped by the sim. Editor maps without a
running sim (MapDoc `bodies`) go through `MapDoc::worldJson()` → `loadPlanetWorld`; entities / starts are placed with
`at {body, face, x, y}`.

Particles on planets: `ParticleSystem` has optional curved-world hooks (unset = flat behaviour, bit-identical):
`setUpFunction` (gravity / wind turn onto the local up, ground-aligned and upright particles follow it),
`setAltitudeFunction` (collision with the ground along the up vector) and `setViewSpace` (particles live in the
body-local space of the body the camera looks at, drawn through GameView::planetFxSpace; switching body clears
them). `GameFx::setPlaceFn` maps event / scene positions (sim space) to that space with the effect height along the
local up (events on other bodies are not shown). ClientFx::setPlanetView wires it up per frame.

Ground overlays on planets (`GamePlanetGroundFx`, looks from the visual `terrain.*` blocks as on flat maps): territory
fill + owner borders (neighbours across face seams), diggable rock as raised blocks with walls towards open cells,
gold nuggets / gem crystals per diggable kind, the viewer's dig marks with a digging progress bar, road cells (`+`,
road networks), MW2 lanes (the sim's surface lanes) and map `roads` between buildings (great-circle ribbons). Meshes
are body-local per 32x32 tile of a face; a tile rebuilds only when a layer changes in it or next to it (across seams).
Fog-of-war memory as on flat maps (territory and rock learned by seeing them); a dug cell the viewer saw updates the
planet terrain's cell flags. Real territory comes from the simulation (the former `AIVERSE_PLANET_TERRITORY_DEMO` knob is
gone).

Fog blur on planets (`PlanetFieldBlur`, installed through `FogOfWar::setBlur`): every face is box-blurred as an
(N + 2r)^2 image padded from the neighbouring faces across the seams (cube corners: nearest edge cell), separable and
integer, never across stacked face rows or into other bodies / void cells; the padding index table is cached per
radius. faceSize 256 (393,216 cells), radius 2, Release: 0.7 ms per fog update (the previous per-pass 3x3 mean over the
neighbour table: 3.8 ms); test `planet_fog_blur_seams_and_speed` prints both.

Quality: Low material tier = vertex colours by cell kind, no atmosphere shell; Medium+ = triplanar splat of the
visual `terrain.layers` by cell kind + slope cliff texture (no normal maps on spheres yet) + atmosphere. Shadows only
at surface zoom (the shadow map fit follows the RTS camera).

Test knobs: `AIVERSE_PLANET_CAM="distance[,pitch degrees[,body id]]"` overrides the start view (with a body id: looks at
the player's / an orbit unit there), `AIVERSE_SEED=n` fixes the match seed, `AIVERSE_FAST_FORWARD=seconds` lets bots play
(the human slot too) before the first frame, `AIVERSE_PLANET_DEBUG=1` prints transit / orbit / other-body counts, `AIVERSE_PLANET_CAM_FIGHT=1` looks at a fighting
unit, `AIVERSE_FX_DEBUG=1` prints effect counters, `AIVERSE_TERRAIN_STATS=1`
prints `[planet] chunks / drawn / culled / tris`, `AIVERSE_MINIMAP_DUMP=file.ppm` writes the planet minimap (the HUD is
not in screenshots).

Measured (llvmpipe software GL, 1280 x 760, faceSize 128 planet with radius 81 + a 32 moon + a 64 planet + star):
surface view 63 chunks / 40k triangles, planet view 55 chunks / 35k triangles, system view 18 chunks / 11.5k
triangles; ~55 ms per frame at surface / planet zoom vs ~30 ms for the flat skirmish map on the same renderer
(CPU culling + selection < 0.1 ms; the cost is fill rate of the software rasteriser).

### Authored planetary forest species (Stage 154)

The map's `world.terraweaveForest` optionally uses the existing TerraWeave forest species recipe schema. The authoritative planetary renderer selects the exact numeric species ID, not a modulo preset. For example:

```json
{"world":{"terraweaveForest":{"botanicalTextures":"textures","species":[{"id":42,"preset":"oak","prototypeSeed":7},{"id":77,"shape":"columnar","minHeightCm":500,"maxHeightCm":500,"branches":5}]}}}
```

This excerpt goes beside the existing `world.bodies`. Up to 64 unique IDs; existing botanical presets, custom profile fields, seed and optional PBR texture families are reused. Missing species retain the built-in fallback palette. Only current authoritative trees use this catalogue; cosmetic scatter and planar placement fields do not change. No arbitrary imported mesh support, Studio/MCP authoring or GPU acceptance yet. The map reload owns model uploads/retirement; no per-tree mesh or simulation authority is added.

### ARBOR-derived falling trunk collision (Stage 159)

For a species in the native `planetForest` configuration, set `naturalFallBody: {"fromArbor":true,"density":600,"frictionPermille":500}` and enable `naturalFallPermille`. Define the same species ID in the map's `world.terraweaveForest.species`. The shared CPU ARBOR profile and prototype seed produce a structural trunk capsule; age/vigor, shrub factor, body flora scale and remaining wood mass at delivery determine its dimensions. The native physics shape remains frozen after creation. Explicit radiusCm/halfHeightCm and fromArbor are mutually exclusive. This approximation does not collide individual branches or leaves. Actual motion still requires the explicitly installed single-authority physics host. Compilation and acceptance pending.
