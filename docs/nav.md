# NAV — pathfinding and navigation library (`engine/nav`)

NAV is the engine's one pathfinding and navigation library: `engine/nav`, namespace `aiverse::nav`, built on SPATIUM
(`engine/spatial`, spatial structures and queries only). It knows no game genre: callers describe walkability (cells,
graphs, spans, circles) and NAV does the rest. It is integer / Q47.16 fixed-point code with fixed iteration orders and
tie breaks, so every result is the same on every machine of a match. Every algorithm has a GPU twin (Vulkan, OpenGL ES
and Metal from one shader body) that is checked against the CPU bit for bit (`aiverse_nav_gpu_vulkan`,
`aiverse_nav_gpu_gles`, `aiverse_nav_gpu_metal`).

## Algorithms

| algorithm | header | GPU twin |
|---|---|---|
| best-first search loop (shared open set, settle/expand) | `BestFirstSearch.h` | - |
| graph A* / Dijkstra / flow, hierarchy, region cache | `GraphSearch.h`, `GraphHierarchy.h`, `GraphRegionCache.h` | `GpuGraphSearch.h` |
| grid integer Dijkstra, flow fields, A*, HPA*, sliced A* | `GridPathfinding.h` | `GpuGridNavigation.h` |
| JPS | `GridJumpPoint.h` | `GpuGridPathQueries.h` |
| Theta*, grid line of sight, string pulling | `GridAnyAngle.h`, `GridLineOfSight.h` | `GpuGridPathQueries.h` |
| bidirectional A* | `BidirectionalSearch.h` | `GpuGridPathQueries.h` |
| LPA* / D* Lite | `IncrementalPath.h` | `GpuGridPathQueries.h` |
| ORCA avoidance | `Orca.h` | `GpuOrca.h` |
| navigation mesh + funnel | `NavMesh.h` | `GpuNavFunnel.h` |
| navigation-mesh generation from triangles | `NavMeshGeneration.h` | `GpuNavGeneration.h` |
| off-mesh links in every search | `GridLinks.h`, `OffMeshLinks.h` | in every twin |
| corridor following, steering, smoothing | `PathCorridor.h`, `Steering.h` | `GpuNavCorridor.h` |
| cell-grid A*, HPA* (flat clusters and any rect clusters with caller neighbours), flow fields, all with caller step rules (the map grid's own searches) | `CellGridSearch.h`, `CellHpa.h`, `CellClusterHpa.h`, `CellFlowField.h` | `GpuCellSearch.h` (the caller's step rules are baked into a step table: cell A*, intra-cluster costs, abstract routes, flow values, entrance distances, descent) |
| circles (paths among circular obstacles) | `CircleNavigation.h` | `GpuCircleNavigation.h` |
| composite planner (an algorithm per map region) | `CompositePlanner.h`, `CompositeRegions.h` | `GpuGraphSearch.h` (abstract graph) |
| formations (slot offsets, march frame, 3D slots), flocking | `Formations.h`, `Flocking.h` | `GpuNavGroups.h` |
| multi-agent paths: cooperative A*, conflict-based search (CBS) | `MultiAgentPaths.h` | `GpuNavGroups.h` (pair conflicts), `GpuGridNavigation.h` (heuristic fields) |
| path request scheduling: priorities, aging, search budget per tick, path cache | `PathScheduler.h`, `PathRequestQueue.h` (whole searches of any caller, e.g. the map grid) | `GpuGridPathQueries.h` kernel AStar as the batch backend |
| volume navigation: 3D occupancy grid, 26-neighbour A* with links, line of sight, smoothing | `VolumeNavigation.h` | `GpuVolumeNavigation.h` |
| sparse volumes: brick walkability source from SPATIUM brick volumes / SVO | `SparseNavVolume.h` | buffer layout `gpuWords()` read by every sparse twin |
| sparse volumes: hierarchical search (bricks as clusters), incremental update | `SparseVolumeHierarchy.h` | `GpuSparseVolumeHierarchy.h` |
| sparse volumes: 3D flow fields for groups | `SparseVolumeFlowField.h` | `GpuSparseVolumeFlowField.h` |
| sparse volumes: Theta*, Lazy Theta*, brick-skipping line of sight, string pulling | `SparseVolumeAnyAngle.h` | `GpuSparseVolumeAnyAngle.h` |
| planets: A*, HPA*, flow fields on cube-sphere and geodesic cells, great-circle smoothing | `SphereNavigation.h`, `CellRouteGraph.h` | `GpuSphereNavigation.h` (+ `GpuCellSearch.h` kernels) |
| cave route following / steering (ECS) | `CaveEcsRouteFollow.h`, `CaveEcsSteering.h`, `CaveSimulationNavigation.h` | - |

Users: the engine's game map grid (`engine/game/MapGrid`, see "Game map grid" below), the bots library
(`libraries/.../bots`), TerraWeave Caverns (3D cave graphs) and building circulation.

## Off-mesh links in every search

An off-mesh link is an extra directed edge between two places: a jump, a drop, a ladder, a door, a teleport. Links are
one-way or two-way, carry an integer cost and can be switched on and off at runtime. A disabled link, or one whose end
cell is blocked, is never used.

| search | how links enter | header |
|---|---|---|
| grid A* (whole or sliced) | `gridAStar(g, s, t, allowed, &links)`, `GridAStarQuery` | `GridPathfinding.h` |
| flow fields | `gridIntegrationField(g, goals, &links)`, `gridFlowDirectionsLinked` (codes: k, 8 + edge, none) | `GridPathfinding.h` |
| HPA* | `GridHpa::build(g, K, intra, &links)`: link ends become abstract nodes, the link an abstract edge | `GridPathfinding.h` |
| Theta* | `gridThetaStar(g, s, t, max, &links)`: a vertex reached over a link is never shortcut across it | `GridAnyAngle.h` |
| JPS | `gridJumpPointSearch(g, s, t, max, &links)`: link starts are jump points, link targets expand all 8 directions | `GridJumpPoint.h` |
| bidirectional A* | `gridBidirectionalAStar(g, s, t, max, &links)`: forward uses links leaving a cell, backward links entering it | `BidirectionalSearch.h` |
| LPA* / D* Lite | `reset(grid, s, t, &links)`, `setLinkEnabled(link, on)` repairs like a cell change | `IncrementalPath.h` |
| graphs (A*, Dijkstra, flow, hierarchy, region cache) | `withLinks(graph, links)` adds the enabled links to `neighbors()` | `GridLinks.h` |
| navigation mesh | `Mesh::setLinks({MeshLink...})`, `Mesh::findRoute(from, to, query, route)`: walk legs + link legs | `NavMesh.h` |
| point-to-point over any owner mesh, tick-by-tick traversal | `planWithLinks`, `beginLink`, `stepLinkTraversal` (moved from nav-links) | `OffMeshLinks.h` |

Paths report which steps crossed a link: `viaLink[i]` = link index + 1 for the cell entered over a link (grid
searches), `RouteLeg::isLink()` on the mesh.

**Heuristics.** A straight-line bound is no longer admissible once a teleport can shortcut it. `LinkHeuristic`
computes the exact shortest distance in the relaxed graph "free movement + every link" (one O(E²) Dijkstra over the
link edges per query), so `h(v) = min(base(v, t), min_e base(v, from_e) + W_e)` is admissible and consistent for every
on/off state of the links. Searches stay optimal: A*, JPS, bidirectional A*, LPA* and D* Lite return the cost of a
Dijkstra over cells + links. With no links every search keeps its previous results exactly.

**Areas.** `Query::areaMask` filters rectangles (and links) by area id for agent types (areas >= 64 always pass);
`Query::areaCost` scales travel cost per area.

**GPU.** `GridLinks::gpuSection()` is appended to the kernel's cost buffer (`GpuGridPathParams::extra.z/w`,
`GpuNavParams::extra.y/z`). Kernels walk the same sorted link lists and build the same `LinkHeuristic` per thread;
path cells entered over a link carry bit 31 (`kGpuPathViaLink`). Planners keep per-planner link switches
(`kGpuPlannerLinkChange | link`). The graph twin takes links through `packGpuGraph(withLinks(graph, links))`.

## Navigation-mesh generation

`engine/nav/NavMeshGeneration.h` builds a `nav::Mesh` from level triangles, Recast-style, on an exact integer
lattice (CPU and GPU agree bit for bit):

| Stage | What it does |
|---|---|
| snap | Triangles to a lattice of `sub` steps per column and `cellHeight` voxels; triangles steeper than `slopeRise/slopeRun` keep only their solid (area 0). |
| raster | Per column the exact height range of each triangle clipped to the column square (vertices, edge crossings, covered corners), merged into solid spans in triangle order (Recast span merge, area kept within `agentClimb`). |
| filters | Low hanging obstacles, ledges, low height (Recast rules; filtered areas are computed from the raw ones, so re-filtering is idempotent). |
| open | Walkable open spans (floor, headroom) and area boxes `GenBox` (area 0 blocks: dynamic obstacles; other values retag). |
| connect | First neighbour span with `agentHeight` headroom and at most `agentClimb` step. |
| erosion | Agent radius: chamfer distance (2 orthogonal, 3 diagonal) to the nearest unwalkable or disconnected span; spans closer than `2 * agentRadius` drop out. The unique fixpoint, so Gauss-Seidel (CPU) and Jacobi (GPU) agree. |
| regions | Walkable spans of one tile and one area connected both ways; id = 1 + smallest span slot. |
| contours | Boundary edges walked like Recast `walkContour`, each loop led by its smallest edge key, simplified (region changes kept, wall runs Douglas-Peucker with `contourError` quarter columns). |
| mesh | `nav::Mesh` over the walkable spans (`GenSource`, `flat = false`): rectangles, portals, A*, funnel, off-mesh links and areas as before. |

`NavMeshBuilder` owns geometry, static area boxes and obstacles: `build`, `addObstacle` / `moveObstacle` /
`removeObstacle`, `setTriangles(tris, changedColumns)`, then `update()` recomputes only the windows a change can reach
(`genWindows`: raster, filters +1, open, connections +2, erosion + radius + 2, regions and contours in whole tiles) and
refreshes the mesh tiles there. `digest()` of an updated builder equals a fresh build. Agent classes: one builder per
`AgentClass` (`withAgent(config, agent)`). Surface voxelization (as Recast): the hollow inside of a closed box is
walkable but not connected to the outside.

GPU twin `GpuNavGeneration.h`: one kernel per stage over the same word layout (`GenLayout`) and windows;
`gpuNavGenerate` drives region convergence (counter readback) and leader pointer jumping. The buffer stays on the GPU
between rebuilds. The final rectangle merge runs on the CPU `nav::Mesh`.

## Corridor following, steering, smoothing

`engine/nav/PathCorridor.h` follows a `Mesh::findRoute` route the way Detour's dtPathCorridor does, on rectangles:
`plan`, `corners` (funnel of the current walk leg; the last corner is flagged `kCornerEnd` or `kCornerLink`),
`movePosition` (moveAlongSurface with wall slide + "merge start moved": the corridor always starts at the agent's
rectangle; when the agent cuts a corner into a rectangle further along, the corridor enters it directly),
`optimizeVisibility` (raycast shortcut), `linkReady` / `completeLink` with `MeshLinkTravel` for off-mesh links,
`valid` (false after a mesh refresh: plan again). `smoothPath` cuts corners (Chaikin) only where the cut stays on the
mesh. `Mesh` gained `raycast`, `moveAlongSurface`, `surfaceY`, `corridorPoints`, `reversePortal` and `findPath(...,
via)` / `Route::via` (portal used to enter each corridor rectangle; link steps are `kRouteViaLink | link`).

`engine/nav/Steering.h`: Detour crowd steering in fixed point: `steerCornerDirection` (one corner: straight; two:
turn anticipation), `steerDesired` (arrival inside `slowRadius` of the end corner), `steerSeparation`,
`steerIntegrate` (acceleration limit), batch `steerAgents` (Jacobi over CSR neighbour lists from SPATIUM queries).
Turn anticipation swings outward before a corner; on narrow rectangle corridors steer with one corner.

GPU twin `GpuNavCorridor.h`: raycast / move (visited rectangles and portals), smoothing, steering, bit-identical.

## Circles: paths among circular obstacles

`engine/nav/CircleNavigation.h` finds exact shortest paths among circular obstacles at any angle (tangent visibility
graph). `CircleNavigation::build(circles, config, links)` grows every circle by `agentRadius`; `findPath(start, goal)`
returns `CircleRoute` steps: straight tangent runs, arcs around a circle (`circle`, `ccw`) and off-mesh link steps
(`link`). Nodes are the tangent points of the four bitangents of every circle pair and of the two tangents from every
free point (path ends and link ends); edges are tangent segments no circle cuts and arcs between neighbouring tangent
points no other circle crosses or covers. A* over the graph with the link-aware bound of `GridLinks.h`; links can be
one-way, two-way, switched with `setLinkEnabled`; `cost` 0 means the straight distance. Costs are integers in 1/256
units (lengths rounded up, the heuristic rounded down). Limits: 256 circles, 31 links per query.

Everything is computed on fixed tables (`CircleTables`, one slot per candidate), so the GPU twin
`GpuCircleNavigation.h` fills the same tables bit for bit (Q47.16, CORDIC atan2 in turns as `fxAtan2Turns`);
`CircleNavigation::route(tables)` searches tables read back from the GPU, or pack the graph with `withLinks` for the
GPU graph twin (`GpuGraphSearch.h`).

## Composite planner: different algorithms for different parts of a map

`engine/nav/CompositePlanner.h` splits a map into regions, each answered by its own algorithm, and stitches them.
Use `buildComposite(planner, regions, regionOf, transitions, links)` in `CompositeRegions.h` with
`CompositeGridRegion` (grid A*, JPS or Theta*), `CompositeMeshRegion` or `CompositeCircleRegion` records.
The planner stores their configuration by value. Keep the referenced navigation data alive during queries.
For a custom policy use `planner.build(selectors, regionOf, solve, transitions, links)`. Each selector
is an integer passed to the shared solver as `solve(selector, a, b, budget, out)`. The solver fills a
`CompositeLeg` in 1/256 world units and returns success. Zero cost uses polyline length.
`regionOf(point)` picks the region of a point. `CompositeTransition` is a crossing between a point of one region and a point of the next
(`compositeGridTransitions` derives HPA*-style entrances from a cell grid); `CompositeLink` is an off-mesh link between
any two regions (one-way / two-way, `setLinkEnabled`).

`findPath(start, goal, query)` searches the abstract graph (transition and link ends plus the path ends; edges = legs
computed by the region's algorithm on demand and cached, crossings, links) with A* and the link-aware bound, then joins
the legs (`CompositePath::steps`: leg / cross / link with the region that answered). With `query.lineOfSight` the
route is string-pulled across regions, never across a link. Costs are 1/256 world units; a leg costs at least its
length, so the heuristic is admissible. `markDirty(region)` drops a region's cached legs after an edit;
`setRegion(i, selector)` switches the algorithm and clears the affected cache entries. `useCache` lets an owner keep the leg cache. GPU: `prepare()` gives the
abstract graph and links for the GPU graph twin (`packGpuGraph(withLinks(...))`, `GpuGraphSearch.h`); each region's
algorithm has its own twin.

## Groups: formations, flocking, multi-agent paths

NAV stage 2d. All three take off-mesh links where they search and are deterministic fixed-point / integer code.

- **Formations** (`Formations.h`, moved bit-identically from the map grid's group orders and the bots library).
  `formationOffsets(shape, n, spacing)`: line, box (ceil(sqrt(n)) columns), wedge (1, 3, 5, ... per rank), loose (box
  with doubled spacing); x to the right of the march direction, z behind the front rank. `formationMarchFrame(delta)`
  and `formationSlot(target, frame, offset)` place a group ordered to a point so it keeps its shape facing the march
  direction; `formationSlot3D(leader, yaw, pitch, offset)` for agents in open 3D space.
- **Flocking** (`Flocking.h`, moved bit-identically from the bots library): `flockSteer(config, self, others, goal,
  obstaclePush)` returns a bounded acceleration from separation, alignment, cohesion, goal seek and an owner obstacle
  push; `flockSteerAll` steers a whole flock.
- **Multi-agent paths** (`MultiAgentPaths.h`, new): collision-free paths for several agents on a `NavGrid` with
  `GridLinks`. One tick per step or wait; a link takes `GridLink::ticks` ticks in transit. Conflicts are vertex (same
  cell, same tick) and swap (two agents exchanging cells). `cooperativeAStar` plans agents in order against a
  reservation table (fast, may fail); `conflictBasedSearch` (CBS) is optimal for the sum of costs within
  `MapfConfig::maxNodes`, with space-time A* guided by the exact link-aware distance field to each goal. Agents stay on
  their goals after arriving.
- **GPU** (`GpuNavGroups.h`): kernels Flock (one thread per agent), Slots (one thread per member, sin / cos from the
  same table as `fxSinTurns`) and Conflicts (every agent pair in parallel). The CBS tree and space-time A* are
  sequential best-first searches and stay on the CPU; their heuristic fields are `GpuGridNavigation`'s.
- Verify: `aiverse_nav_groups_tests` (moved code equals the former code; CBS conflict-free, valid and never costlier
  than cooperative A*; links), GPU parity in `aiverse_nav_gpu_vulkan` / `_gles` / `_metal`.

## Large sparse 3D volumes

NAV stage 3. Paths through open air, caves or any space too big for a dense grid (`VolumeNavigation.h` stays the dense
option). All searches read one source and use the same 26 steps as `VolumeNavigation.h` (costs 10 / 14 / 17, no corner
cutting), off-mesh links included.

- **Source** (`SparseNavVolume.h`): the space is cut into 8x8x8 bricks (the `spatial::SparseBrickVolume` brick), each
  free, solid or mixed with a 512-bit solid mask; bricks that are not stored read as the background (free for open air,
  solid for rock). Builders: `sparseNavFromBricks` (a SPATIUM brick volume, caller says which values block),
  `sparseNavFromOctree` (a SPATIUM sparse voxel octree, only occupied subtrees are visited), `sparseNavFromGrid` (a
  dense `VolumeGrid`, for checks). `sparseNavChangedBricks(a, b)` lists the bricks that differ. Cost follows stored
  data, never the bounds: a 4096^3 space with a few hundred bricks is cheap.
- **Hierarchical search** (`SparseVolumeHierarchy.h`): every brick is a cluster. Free bricks are closed form (one
  entrance per shared face / edge / corner, octile costs inside); mixed bricks get one entrance per connected group of
  crossing steps. `build`, `update(next, changedBricks)` (only clusters within one brick of a change are recomputed,
  result equals a full rebuild) and `findPath(start, goal, links, maxExpanded, inflateShift)`. Paths are always valid
  and found whenever one exists within the budget; with `inflateShift = 0` the cost is the best path through the
  entrances, the default 6 is within 1/64 of it and expands far fewer nodes in open space. Like any HPA* it is not the
  voxel optimum (measured mean x1.11). Link ids are anchor ids (anchor i = `GridLinks` node i).
- **3D flow fields** (`SparseVolumeFlowField.h`): one integer field toward one or many goals, stored only in reached
  bricks, optionally limited by `SparseFlowRegion` (a corridor of bricks, a brick radius, `maxBricks`; overflow is an
  error, never a silent cut). Directions are 26 step codes plus link codes; `sample(position)` gives the next voxel and
  a unit direction for an agent. `update(newVolume, changedBricks, changedLinks)` equals a fresh build when every
  change is reported, at a fraction of its cost.
- **Any angle** (`SparseVolumeAnyAngle.h`): `sparseThetaStar`, `sparseLazyThetaStar` and `sparseStringPull`. The line
  of sight walks voxel centres with exact integer crossings and the same no-corner-cutting rule, and jumps across a free
  brick in one step; it visits exactly the voxels a plain walk visits. Edge costs are `floor(sqrt(100 d^2))`, so steps
  still cost 10 / 14 / 17. A link edge is never replaced by a straight line.
- **GPU**: hierarchy (one thread per cluster for entrance costs, one per query), flow fields (parallel relaxation to
  the Dijkstra fixed point, then directions), any angle (one thread per segment / query). All bit-identical with the
  CPU. Limits: a GPU flow field holds about 8191 bricks and needs a bounded region.
- Verify: `aiverse_nav_sparse_hierarchy_tests`, `aiverse_nav_sparse_flow_tests`, `aiverse_nav_sparse_anyangle_tests`
  (against brute-force Dijkstra on the dense equivalent, update == rebuild, links, 4096^3 scenes); GPU parity in
  `aiverse_nav_gpu_vulkan` / `_gles` / `_metal`.

## Planets

Paths on a sphere surface for any project, without the game map grid. `SphereNavigation nav(topology)` takes a SPATIUM
`SphereCellTopology`: `CubeSphereTopology` or `GeodesicSphere(n)`, steps from `bakeSphereSteps`.

- Cell costs `setCellCosts` (0 blocked, 1..255 multiplier), links `setLinks` / `setLinkEnabled` over cell ids. A step
  costs (chord + 1) x the cost of the cell entered; on the cube sphere a diagonal step also needs both side cells open.
- `findPath` (A*, heuristic floor(chord) x minimum cost, admissible and consistent), `buildHpa` + `findPathHpa` (cube
  sphere: face tiles across seams, the same clusters as `CellClusterHpa`; geodesic: nearest cell of a coarser geodesic
  grid), `flowField(goals)` + `flowNext` / `flowFollow`.
- Great-circle smoothing: `lineWalk(a, b)` follows the arc between two cell centres, `smoothPath` string-pulls the cell
  path (never longer, never across a link), `sampleRoute` gives position and heading along the arcs.
- GPU: A*, HPA* and flow fields run on `GpuCellSearch.h`'s kernels over the baked tables; `GpuSphereLines` does the arc
  line of sight in one dispatch (SPATIUM's shader `cubeSphereCellFromDir` / `geodesicCellFromDir` inline), and smoothing on the GPU gives the same route as the CPU.
- **Levels of detail** (`SphereNavigationLod.h`): coarser levels of the same topology (cube face size N >> l,
  geodesic frequency n >> l); a cell's parent is the coarser level's cellFromDir of its centre, so levels nest. A coarse
  cell is open when any of its fine cells is open (cost = rounded mean scaled by open share). `findPathLod` picks a
  level by distance, finds a coarse route, widens it by `margin` rings into a corridor and runs fine A* inside it,
  falling back to the full fine A* when the corridor fails, so reachability always equals plain A*. Measured on
  cube(96) / geodesic(80): about 0.5 ms per query against 1.6 / 2.2 ms for A*, cost within 1% of optimal.
  `flowFieldInCorridor` limits flow fields to the corridor.
- **Incremental HPA\***: `setCellCost` / `setLinkEnabled` mark only the affected clusters; the next query refreshes
  their entrances and inner costs (0.6 ms after one blocked cell against 80-130 ms for a full rebuild); the result
  equals a full rebuild.
- **Smooth routes** (`SphereRoute.h`): `smoothRouteTurns(nav, route, {radius})` replaces corners with circular-arc
  fillets on the sphere, each checked against the cells (smaller radius or the sharp corner when blocked; never next to a
  link). `sampleSmoothRoute(route, s)` gives position and unit heading; `followSphereRoute` gives an agent progress,
  lookahead target, desired heading, speed and replan / arrived / link flags (the `Steering.h` conventions).
  GPU-TWIN: exempt for `followSphereRoute` (per-agent control logic); sampling and clearance walks have twins.
- GPU: `GpuSphereNavigationLod.h` (coarse costs, corridor rings, corridor step tables; searches on `GpuCellSearch`),
  `GpuSphereRoute.h` (route samples, fillet clearance walks with SPATIUM's shader cellFromDir inline).
- Verify: `aiverse_nav_sphere_lod_tests`, `aiverse_nav_sphere_route_tests`, `aiverse_nav_sphere_tests` (both topologies, A* == Dijkstra, seams and 7-neighbour corners, flow fields,
  smoothing), GPU parity in `aiverse_nav_gpu_*`.

## Path requests: scheduler and cache

NAV stage 2e (`PathScheduler.h`). `GridPathScheduler(grid, links, config)` takes path requests (`submit(start, goal,
priority, tick)`, `cancel`, `setPriority`) and answers them in `tick(tick)`:

- order: effective priority (priority + waited ticks / `agingTicks`, so old requests are not starved), then submit tick,
  then id;
- budget: at most `budgetPerTick` A* expansions per tick over at most `maxActive` searches; a search that runs out keeps
  its state and continues next tick (`GridAStarQuery`, the same pops and path as `gridAStar`);
- cache (`GridPathCache`, least recently used eviction): `Exact` drops everything on any grid or link change, so a hit
  equals a fresh search bit for bit; `Cost` keeps paths a change cannot beat (closed cells off the path and off its
  diagonal corners, links disabled that the path does not use): a hit has the optimal cost but can be another
  equal-cost path, and hits depend on the request history; `Off`. Requests for a pair that just finished are served
  from the cache in the same tick;
- grid edits: `gridChanged(cells, opened)` and `linkChanged(link, enabled)`; searches in flight restart.

GPU: `takeBatch(tick, max, hits)` hands the next requests in the same order to a batch backend (the AStar kernel of
`GpuGridPathQueries.h`, one thread per request) and `finishBatch` records each result; the completions equal the CPU
scheduler's (`tests/render/nav_gpu_scheduler_fixture.h`). Verify: `aiverse_nav_scheduler_tests`.

Asynchronous requests for any caller use `PathRequestQueue<Key, Result, Job>` (`PathRequestQueue.h`): the same order
(priority with aging, submit tick, id), `status(id)` (Pending / Running / Unknown), `cancel`, `setPriority`, and a
cache valid for the world version it was filled at. `tick(tick, version, search)` runs whole searches within a budget
of caller work units; `tickJobs(tick, version, begin, step, finish)` runs resumable jobs (at most `maxActive` in
flight, `budgetPerTick` work units per tick spent on the most urgent job first, jobs restart when the version
changes). The resumable cell A* is `CellAStarQuery` (`CellGridSearch.h`; `cellAStar` is begin + one unbounded step).

The map grid uses it: `MapGrid::requestPath(from, to, layer, priority, tick, maxNodes, clearance, soft)` queues a
`findPath`, `servePathRequests(tick)` runs the queue (default budget 4096 settled A* cells per tick, 4 searches in
flight; `pathRequests().configure(...)`). A request starts with `beginPath` (straight lines, navigation mesh,
composite, HPA*, planets run whole there) and continues its plain A* stage with `stepPath` over later ticks. Any
`block` / `cellChanged` / reload restarts searches in flight and drops the cache, so every completion equals a direct
`findPath` on its completion tick, bit for bit. Soft requests run whole when they start and are never cached. GPU
batch: `pathStepTable(job)` bakes the grid's steps for a begun job, `GpuCellSearch` runs the A* stages, and
`finishPathCells` pulls the string (`tests/render/nav_gpu_cells_fixture.h`). Verify: `aiverse_tests
map_path_requests`.

Unit paths of a game (rules `movement.pathRequests: "async"`, docs/game-format.md) use the same queue for the
simulation: waiting requests are kept on the units (`Mobile::pathWait`, submit tick, priority), and each tick a fresh
`PathRequestQueue` built from them in request order runs `movement.pathBudget` whole `findPath` searches
(`GameCore::servePathWaits`). Nothing of the queue lives outside ECS, so saves, replays and checksums stay exact; the
default `"sync"` runs the searches when asked, bit for bit as before. Verify: `aiverse_tests async_unit_paths`.

## Navigation mesh (`NavMesh.h`)

One header, Fixed / integer math only. Walkability comes from a type satisfying the `nav::Source` C++20 concept (columns of walkable spans and the links
between neighbouring spans): the game map grid feeds passable cells of a path layer, the bots library feeds supported
floor spans from AABB collision, `NavMeshGeneration.h` builds the mesh from level triangles. Entry points:
`nav::Mesh::build`, `refresh`, `findPath`, `findRoute` (with off-mesh links).

### Model

- **Columns and spans.** The world is a raster of `width x depth` columns (`Config::cell` world units, corner at
  `originX/originZ`). `Source::spans(x, z)` lists the walkable surfaces of a column (ascending height, stacked floors
  allowed, an `area` class each). `Source::link(x0, z0, i, x1, z1, j)` says whether an agent crosses between span `i`
  and span `j` of an orthogonal neighbour; it must be symmetric.
- **Rectangles.** Linked spans of one area (and one height with `flat`) merge greedily (+x, then whole rows along +z)
  into rectangles. Rectangles never cross `tile` borders (default 32), so a change rebuilds only its tiles.
  Every point of a rectangle is walkable and every straight line inside it is too.
- **Portals.** For every side of a rectangle: runs of linked crossings to one neighbour rectangle. Each end records
  whether a wall touches that corner (`solid`) and on which side the wall continues (`pushLo/pushHi`).
- **Tile classes.** With `Config::maxRectRatio` > 0 a tile whose merge gives more than that many rectangles per span
  is *coarse* (a maze: rectangles shrink to cells and buy nothing): it keeps no rectangles, `coarseAt(x, z)` reports
  it and callers route through it with their own solver (the map grid's hybrid: grid A*). The class is a pure function of the
  tile, so it changes with the tile on refresh. `tileInfo(i)` gives spans / merged rectangles / class per tile.
- **Ids.** Rectangle ids are dense in tile order and stay valid until a refresh rebuilds tiles; `digest()` hashes the
  content (tests compare incremental refreshes with fresh builds).

### Queries

`findPath(from, to, Query, out, corridor)` returns `from, corners..., to`:

1. `locate` both points (column, then the span nearest in height within `yTolerance`).
2. A* over rectangles; the cost to enter a neighbour is the distance to the portal's crossing point (where the straight
   line to the goal meets the portal, clamped to it), scaled by `areaCost[area]`; heuristic = straight distance.
   `maxVisits` bounds the rectangles expanded. Ties by rectangle id.
3. Funnel (string pulling) over the portals of the corridor; portals shrink by `margin` at wall corners (never past
   their middle). Corners that would run along a portal line over a wall stretch step off it by up to half a cell,
   checked exactly against the corridor rectangles.

False: a point off the mesh, no connection, or the budget ran out. Callers keep their own fallback (the map grid: grid A*).

`Query::bestCorridor = true` replaces step 2 with A* over portal points (both shrunk ends and the middle of every
portal): it picks the corridor more reliably (paths a few % shorter than the default search and than string-pulled
grid paths) at about grid speed in open areas, but it is slow in mazes (many tiny portals), so it is off by default.

### Updates

`markDirty(x0, z0, x1, z1)` marks the columns whose spans or links may have changed (include the ring of columns whose
links to them change); `refresh(source)` rebuilds the dirty tiles and the portals of their 3x3 tile neighbourhood.
`locate` / `findPath` refuse a dirty mesh, so callers refresh first (the map grid does it in `MapGrid::navFor`).

### Determinism and limits

- Fixed math, fixed iteration order, ties by ids; results are a pure function of the source (refresh == build).
  Meshes are derived data: never hash or save them, rebuild from the same source.
- Rectangular cells only: no slopes inside a span, no triangle-collision import, no streaming between separately built
  regions. Off-mesh links (jumps, ladders, doors, teleports): `Mesh::setLinks` + `Mesh::findRoute`. Corner clearance is a margin, not an erosion of the walkable area:
  narrow passages stay open and a path may graze a wall corner it does not turn at.
- `maxSpans` (default 2^24) fails a build explicitly instead of truncating it.
- Measured on a VM with random obstacles: 256x256 build 4 ms, 1024x1024 build 86 ms, refresh after a 3x3 change 0.3 ms,
  query 0.05 ms (256²) / 0.7 ms (1024²). Unreachable goals cost a search of the whole connected region (no component
  labels: they would make every refresh global).

### Mesh, grid or composite on game maps (measured)

The `hybrid` column was measured with the former hybrid (HPA* route + per-cluster solver) before it moved onto the
composite planner; re-measure with `--bench-nav` before relying on it.

`aiverse_headless --project DIR --map maps/X.json --bench-nav N [--bench-clear C] [--bench-ratio R]` runs the same N
random ground queries with `grid`, `navmesh` and `hybrid` (time for found / unreachable goals, waypoints, length) and,
per 16x16 tile, times paths inside the tile with grid A* and with the rectangles, bucketed by rectangles per cell.
VM, 2026-11 (numbers are wall clock, diagnostics only):

| map | grid (A*/HPA* + string pulling) | navmesh | hybrid |
|---|---|---|---|
| template maps 48x36..64x48 | 0.006-0.05 ms | 2-4x faster; length -1..+4% | about grid; fewer waypoints |
| mixed 256² (plain, city, caves, maze) | 0.30 ms | 0.21 ms, -1.7% length | 0.24 ms (-19%) |
| mixed 1024² | 3.2 ms | 5.7 ms | 3.3 ms |
| heightfield 1024² (`mapgen.py --big`) | 1.06 ms | 15 ms (slopes cut the map into thousands of rectangles) | 1.22 ms, -1% length, -38% waypoints |

Per tile: rectangles answer 3x faster than grid A* below ~0.10 rectangles per cell; from ~0.20 grid A* is 2-7x
faster (mazes, caves). Hence `movement.hybrid.mazeRatio` defaults to 0.15. Summary: `navmesh` for small and medium
open maps; `hybrid` for big or mixed maps (it never falls far behind the grid and keeps the navmesh where it wins);
`grid` stays the default.



### Building circulation

nav::Mesh now has integrated off-mesh links (`Mesh::setLinks`, `Mesh::findRoute`, NAV stage 2); the building bridge keeps its own room-graph policy (lifts, stair movers) on top of findPath:
engine/buildings/BuildingNavMeshBridge.h resolves building StructureGraph
stairs/lift edges onto actual current nav polygon IDs and uses native
findPath for horizontal room legs. Stair actions include physical step
waypoints; lift edges need explicit asynchronous boarding/ride actions.
Links become stale after NavMesh::refresh, and dynamic platform collider
changes mark dirty native mesh tiles. See docs/building-runtime-circulation.md.

Tests: `navmesh_core_*` and the map-grid tests `navmesh_rts_*` in `tests/tests_navmesh.inc`; bots library:
`aiverse_library_navmesh_tests`.

## Game map grid (`engine/game/MapGrid`)

`game::MapGrid` is the engine's shared cell map (flat maps and cube-sphere planets) for every game that moves entities
on cells; its path queries (`findPath`, flow fields) run on NAV. Configuration keys are in docs/game-format.md
"Movement and bodies".

### Grid rules

Costs are 10 per straight and 14 per diagonal step; a diagonal is legal only when both orthogonal detours are (no
corner cutting). Passability is per path layer (an entity type's move layer + slope class on heightfields); bodies
larger than half a cell pay a clearance penalty in tight cells (A* only). Flat maps and planets (cube-sphere faces
stacked in one grid, `Surface.h`) share the same rules: on planets the 8 neighbours come from the surface's neighbour
table, so face seams and cube corners (7 neighbours) are ordinary steps.

Every search loop runs on NAV's shared `engine/nav/BestFirstSearch.h`: the grid keeps its cost model, heuristics and
labels; the open set and the settle/expand loop are NAV's, with the exact pop order of the former priority queues, so
paths and replays are unchanged (golden test `nav_path_search_migration_golden`).

| what | where | used for |
|---|---|---|
| A* | NAV `CellGridSearch.h` `cellAStar`, bound by `MapGrid::astarCells` (flat) and `astarSphere` (planets) | every short path; long paths on small maps; refinement of HPA* routes |
| HPA* | NAV `CellHpa.h` (flat, maps >= 256x256; bound in `MapHpa.cpp`), NAV `CellClusterHpa.h` (any rect clusters with caller neighbours: planet bodies >= 65,536 cells, bound in `MapHpaSphere.cpp`) | one entity's long trip: entrance graph of 16x16 clusters, then A* between consecutive waypoints |
| flow fields | NAV `CellFlowField.h` (full and hierarchical fields, descent), bound in `FlowField.cpp` | many entities to one goal: group moves >= `movement.flowField.minGroup`, waves with `waves: true` |
| navigation mesh | `engine/nav/NavMesh.h`, `MapGrid::navPath` | opt-in `movement.pathfinding: "navmesh"`: one entity's path on flat maps, any angle ("Navigation mesh" above) |
| composite | `MapGrid::hybridPath` -> `CompositePlanner.h` (a region per HPA* cluster: navmesh or grid A*) | opt-in `movement.pathfinding: "composite"` (deprecated name `"hybrid"`): big or mixed flat maps; flow fields on the same cluster graph |

`MapGrid::findPath` picks A* or HPA* (string pulling on top). Flow fields are opt-in per game or map
(docs/game-format.md "Movement and bodies"); without `movement.flowField` nothing changes.

The grid's own A*, HPA* and flow-field code in `engine/game` predates NAV and is specialised to the grid's step rules
(cliff levels, ramps, clearance, planet seams). It is scheduled to move into NAV behind a grid-source interface, as the
navigation mesh already did.

### Navigation mesh mode (`movement.pathfinding: "navmesh"`)

`MapGrid::findPath` first asks the layer's navigation mesh (flat maps, goal passable, not a surround-allies search):

- **Source.** `GridNavSource` in `MapGrid.cpp`: a cell is a span when `passable(x, y, layer)`; two orthogonal cells link
  when `canStep` allows both directions (cliff levels, ramps, slope classes). The mesh itself (`engine/nav`) knows no
  game types; other users feed the same mesh from AABB collision or generated geometry.
- **Mesh.** Linked cells merge greedily into rectangles inside 32x32 tiles; portals between rectangles mark wall
  corners. One mesh per path layer, built at match start (`prepareNavMesh`), derived like HPA* (never hashed).
- **Updates.** `block` / `cellChanged` mark the touched tiles (plus a one-cell ring) dirty; the next query rebuilds only
  those tiles and the portals around them. The result equals a fresh build (tested), so saves (`invalidatePathing`)
  and incremental play agree.
- **Search.** A* over rectangles (crossing point of each portal = where the straight line to the goal meets it,
  clamped), then a funnel; corners keep `0.5 * (1 + clearance)` from wall corners along portals and step off walls
  that run along a portal line. `maxNodes` bounds the rectangles expanded.
- **Fallback.** Start or goal off the mesh, no connection within the budget, `soft` paths: the grid search runs as
  before, so unreachable goals still end at the closest reachable cell. `MapGrid::navStats` counts answers / fallbacks.
- **Measured** (`engine/nav` alone, VM, random obstacles): 256x256 build 4 ms, 1024x1024 build 86 ms, rebuild after a
  3x3 structure 0.3 ms, path query 0.05 ms (256²) / 0.7 ms (1024²); paths ~7% shorter than octile grid paths and about
  as long as the string-pulled grid paths. Mode comparison: "Mesh, grid or composite on game maps" above.

### Composite mode (`movement.pathfinding: "composite"`, deprecated name `"hybrid"`)

The map grid's composite mode is the composite planner (see "Composite planner" above) with one region per HPA*
cluster (16x16, at any map size):

- **Regions.** The navmesh uses tiles = clusters with `maxRectRatio = movement.hybrid.mazeRatio` (default 0.15): open
  clusters answer legs with the navigation mesh (grid A* when the mesh can't), maze clusters with grid A*. Classes are
  a pure function of the cluster's cells and change with them (structures, digging).
- **Transitions.** The HPA* border entrances (the same ones flow fields use) join neighbouring clusters.
- **Legs.** Cached per (path layer, clearance class); a cluster rebuilt by the HPA* refresh drops its cached legs and
  those of its 8 neighbours. Legs never depend on the query's own end cells.
- **Route.** A* over the abstract graph (any distance, including short trips), joined legs string-pulled with the grid
  line test (look-ahead 48). No route on the abstract graph = unreachable: the grid search then only finds the closest
  reachable cell.
- **Changed from the old hybrid** (2026-12-10): leg costs are path lengths, not HPA* grid costs (no clearance
  penalty inside legs); short trips go through the same planner instead of a direct mesh query; paths differ from the
  old mode (golden `NAV_PATH_GOLD_HYBRID` re-recorded), reachability and wall rules are unchanged (`navmesh_rts_hybrid_paths`).
- **Flow fields.** `flowHierFor` is true on every composite map (`flatHierarchy`): fields use the same cluster graph.
- **Keys.** `movement.hybrid.mazeRatio` (rules or map, 0.01..1). `--bench-nav` / `--bench-ratio` measure a map.

### Flow fields

- **Key and sharing.** One `FlowField` per (goal cell, goal-area radius in cells, path layer, clearance class); every entity
  of the group move follows it. The goal area (all passable cells within the radius: `0.3 + spread * sqrt(entities)` world
  units) is what spreads a crowd over the target instead of piling it onto one cell.
- **Integration values** = integer cost from a cell to the goal area under exactly the A* step rules (a backward
  Dijkstra: step v -> u legal iff A* could take it). Followers take the steepest strictly-decreasing neighbour, so a
  descent always ends in the goal area and never cuts a corner.
- **Small maps / bodies:** one Dijkstra over the whole grid (with the A* clearance penalty), lazily cached directions.
- **HPA* maps / bodies (hierarchical):** a resumable reverse Dijkstra over the HPA* entrance graph (the same graph and
  intra-cluster costs as HPA*, flat or planet) gives each entrance its cost D to the goal area; a cluster's values are
  a Dijkstra inside the cluster seeded with its entrances' D (and the goal cells it holds). Only clusters that followers
  stand in or step into are computed, and the abstract search runs only as far as those need. Values are never below
  the A* optimum and, snapping to entrances like HPA*, a few % above it on average.
- **Invalidation.** `MapGrid::block` / `cellChanged` bump a grid stamp and the changed cluster's stamp; a field
  revalidates on its next use: seeds are recomputed, the abstract D restarts, a cluster block is rebuilt only when its
  cells changed or its seeds (entrance D) differ. Incremental results equal a full rebuild (tested).
- **Cache.** Fields are derived data (never hashed: they are pure functions of the grid). Entities following a field
  reference it each tick; unreferenced fields are evicted LRU beyond `maxFields` / `budgetMB`.
- **Steering.** Every 10 ticks (staggered by entity index) and when its waypoint is reached, a follower samples the field:
  the farthest cell of the descent it can see in a straight walkable line (doubling + bisection), or the goal itself
  when close and visible; ORCA avoidance, separation and the yield rule work as for any path. A follower stuck on a field
  re-samples it first (crowds clear by themselves) and falls back to its own A* path after repeated stalls; one pushed
  into a cell that can't reach the goal falls back at once. Planet followers slide along walls on the face axes.

#### Crowds (flow-field groups)

- **Arrival contagion.** A follower settles (stops, `Mobile::flowArrived` = goal cell) when it reaches the goal point,
  or when it touches an entity that already settled at the same goal while inside the settled disc
  (1.3 x 0.53 x body diameter x sqrt(settled) + 2). A follower that is stuck or has circled the crowd for 20 s settles
  wherever it touches it (up to twice the goal area); the first follower hovering 2 s in the goal area settles when the
  goal point itself is taken. The crowd fills the area around the goal from the inside out instead of jamming.
- **Pass-through.** Followers of the same field add no velocity obstacles for each other (they move the same way;
  separation keeps bodies apart) and are dropped from the ORCA candidate list before sorting; settled entities are static
  obstacles for followers still arriving and never take yield requests (others go around or settle against them).
- **Cheaper avoidance:** separation and ORCA neighbour candidates come from a one-cell grid over the agents with a
  partial sort (agent-mech, bit-identical to the spatial hash); flow followers additionally drop their own crowd from
  the candidates before sorting.
- **Blocked goals** (`movement.blockedGoals: "nearest"`, rules or map; off by default because it picks different cells
  than the classic search): a path to a goal inside a structure / obstacle aims at the free cell around it nearest to
  the start, instead of A* exploring the whole reachable area for the closest cell (chasing a building).

#### Measured (VM, headless `--bench-group N --bench-flow on|off`, one group move across the map; `AIVERSE_BENCH_HIST=1`
prints where the entities ended up)

See the table in the agent-flowfield report / `docs/planets.md`. On flat 256² / 1024² and a faceSize-128 planet the
move tick drops from hundreds or thousands of ms (one search per entity) to a few ms; total path time falls by 2-40x;
the remaining tick cost is local avoidance in the crowd, not pathing.

## Cave navigation (TerraWeave Caverns)

The cave SDF is a geometry source, not another pathfinding algorithm: `CaveNavigationDataProvider`
(`engine/world/TerraWeaveCavernsNavigationData.h`) samples clearance, support, water and area cost per agent profile;
`CaveNavigationGridView` exposes a bounded 3D graph for the NAV graph searches (A*, hierarchy, flow, region cache) and
`CaveSharedNavSource` feeds `nav::Mesh` for ground surfaces. Route following and steering are NAV ECS helpers
(`CaveEcsRouteFollow.h`, `CaveEcsSteering.h`: motor-neutral, the project's movement system stays the only position
writer). Stage log and binding rules: [docs/agents/caverns.md](agents/caverns.md).

## Verify

- `aiverse_nav_links_tests`: every grid search with links against a brute-force Dijkstra over cells + links, sliced A*
  against whole A*, LPA* / D* Lite with cell changes and link switches, mesh routes (one-way / two-way / teleport /
  toggles / area filter), and the moved nav-links planner against a verbatim copy of the old code.
- `aiverse_nav_gpu_vulkan`, `aiverse_nav_gpu_gles`, `aiverse_nav_gpu_metal`: the link fixtures
  (`tests/render/nav_gpu_links_fixture.h`).
- `aiverse_nav_generation_tests`: exact raster bounds against brute force, scene expectations (floors, stacked
  floors, slopes, low ceilings, erosion), paths through the generated mesh, obstacle and geometry updates against fresh
  builds, contours and agent classes; GPU: `tests/render/nav_gpu_generation_fixture.h`.
- `aiverse_nav_corridor_tests`: corners equal findPath, following with steering to the goal, local correction,
  wall slide, links on the corridor both ways, raycasts against the rectangle union, smoothing, steering rules; GPU:
  `tests/render/nav_gpu_corridor_fixture.h`.
- `aiverse_nav_circles_tests`: no obstacle = straight line, one circle = analytic tangent + arc length, every route
  feasible, A* equals Dijkstra on random scenes, links (teleport through a wall of circles, disabled, one-way); GPU:
  `tests/render/nav_gpu_circles_fixture.h`.
- `aiverse_nav_composite_tests`: grid quadrants by grid A*, JPS, Theta* and the navigation mesh (reachability equals a
  whole-grid A*, every segment walkable, abstract A* = Dijkstra), a grid next to a field of circles, links, dirty
  region == fresh planner; GPU: `tests/render/nav_gpu_composite_fixture.h`.
- `aiverse_nav_groups_tests`: formation offsets / slots and flocking against the former code, CBS and cooperative A*
  on random scenes (conflict-free, valid, CBS never costlier), links in transit; GPU:
  `tests/render/nav_gpu_groups_fixture.h`.
- `aiverse_nav_volume_tests`: 26-neighbour A* with links against a brute-force Dijkstra (no links: golden
  `nav_path_migration` "volume"); GPU: `tests/render/nav_gpu_volume_fixture.h` (search, partial paths, line tests).
- Caller-rule cell searches on the GPU: `tests/render/nav_gpu_cells_fixture.h` (cell A* with octile and table
  heuristics and budgets, flat and stitched HPA* costs and routes, flow values, entrance D, descent).
- `aiverse_nav_scheduler_tests`: completions equal fresh searches under grid edits, budget per tick, priorities, aging,
  cancel, cache modes and LRU, determinism; GPU: `tests/render/nav_gpu_scheduler_fixture.h`.
- Without links: `aiverse_nav_search_tests`, `aiverse_nav_path_migration_tests`, `aiverse_tests
  nav_path_search_migration_golden`.
