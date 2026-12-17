# SPATIUM migration ledger

Issue #341. Stage 11. The goal is to migrate first-party spatial-query implementations to the engine-owned SPATIUM contracts, removing redundant implementations once equivalent behavior is proven. Specialized acceleration structures may remain as certified backends, not independent competing authorities. This is a candidate ledger, not proof of exhaustive repository coverage.

## Canonical API

`engine/spatial/{Spatial,Bvh,SpatialTree,AdaptiveSpatial,HierarchicalSpatial}.h` own integer spatial primitives. The former library include paths are removed; the CMake target `AIVERSE::lib_spatial` and namespace `aiverse::lib::algorithms` are unchanged. Engine code must not include the libraries layer. Integer simulation stays deterministic with an explicit CPU backend; presentation may use measured CPU/GPU routing once parity and device gates pass.

## First consumers

| Consumer | Contract | Stage 11 status |
|---|---|---|
| `libraries/include/aiverselib/world/EvolveSpatialIndex.h` | Half-open integer bounds; inclusive conversion; stable snapshot ordinals; rebuild at tick barrier | Source migrated to AdaptiveSpatial2D pinned to BVH2. Isolated equivalence fixture passes; full EVOLVE/replay unverified. |
| `engine/view/Frustum.h` | Four side planes; exact legacy comparisons; sphere radius validation | Source migrated to shared predicates. Isolated exact-formula tests pass; expanded native View test not yet run. |
| `engine/spatial/GpuQueryTypes.h` | Conservative presentation AABB/frustum oracle | Shared conservative CPU predicate; shader code unchanged. Isolated formula parity passes. |
| `engine/view/game/GameTerrainRender.cpp`, `GamePlanetRender.cpp`, `GameView.cpp` | Existing View visibility callers | Consume shared predicates via the existing Frustum interface; scene-level parity unverified. |

The View side planes use `viewPlaneRejects` for both boxes and spheres with the caller's floating-point settings.
View and SPATIUM select the same box corner with `planeSupportPoint`. SPATIUM keeps strict evaluation
for exact and conservative boxes and for spheres. On ARM64, a fused multiply-add can change the sign
at a plane boundary. The two suites verify each consumer against its original reference.
The regression in `tests/view/frustum.cpp` compares the original and shared predicates without a tolerance.

## Stage 12 — ordered GameCore buckets

GameCore SpatialHash delegates reset, insertion and query traversal to `engine/spatial/DenseBuckets.h`. Inherited fields retain the explicit archive contract (`cell,w,h,buckets,used`); no new state is serialized. Planar negative-coordinate truncation after Fixed flooring, clipped radius window, row-major order, insertion order, repeated IDs and sparse threshold are preserved for valid legacy inputs. Extreme integer arithmetic is widened/saturated; invalid grid dimensions are rejected instead of undefined behavior. Spherical bucket topology remains owned by Surface; shared backend visits the returned ordered bucket IDs. MechCrowd uses common cell/window and rectangle traversal helpers; its flat-array fine grid, contact math and ECS order are unchanged. Existing movement returns through the spherical path before MechCrowd. Isolated ordered parity passed; native adapter, save/load, movement/replay and performance checks remain pending.

## Stage 13 — fixed-point world collision

SpatialWorld's sparse map/set and oversized index are replaced by the shared `OrderedSpatialGrid<3,uint32_t>`. Raw Fixed coordinates, integer floor mapping, inclusive bounds, 4096-cell limit, sorted unique IDs and equal-fraction tie rules remain. The shared set-bucket policy avoids duplicate candidate accumulation; it also stores a derived copy of collider bounds, so memory/performance must still be measured. Wide query cell coordinates are now int64, and malformed collider coordinates are checked without signed absolute-value overflow. Inverted bounds keep the old literal overlap behavior by scanning the authoritative map. The existing public streaming Cell type is unchanged. Box/triangle narrow phase, Collider generations, publication/streaming API and callers remain unchanged. Exact linked SpatialWorld/Fixed/TriangleCollision fixture passed on GCC and Clang and under sanitizers. Actual CollisionStream, actor, terrain/caverns integration, deterministic replay and Box3D runtime tests remain unverified.

## Stage 14 — PHYSIS field candidates

PHYSIS FieldBuckets now delegates to shared `BudgetedPointBuckets<2>`. The new backend preserves append ordinal order, whole-cell candidates, independent per-type reference budgets, overflow/global fallback and allocation-free point traversal. Signed floor/capped range math is shared with SpatialGrid via IntegerCellRange.h; prior collision regression passes. PHYSIS retains typed data, COW snapshot, exact force/radial/time policies and public FieldSpatialIndex API; no simulation owner or persistence change. The generic old/new ordered-stream fixture passes; full native PHYSIS sampling/diagnostics/rollback acceptance remains pending.

## Stage 15 — NEREID finite water broadphase

WaterQueryIndex now uses the shared integer Bvh2D with four entries per leaf and generation-safe packed IDs. No per-query temporary candidate vector; visit order is tree-dependent but exact water reduction is order-independent (priority, graded surface, packed ID). Infinite oceans and the existing conservative geometry bounds, exact coverage and flow/flood postprocessing remain NEREID-owned. Existing read-phase lifetime and adaptive sampling route unchanged. Standalone BVH visitor parity passes; native NEREID/reference sampling, save/replay and cross-system integration remain unverified. Spherical water and specialized shoreline/flow queries are not included in this migration.

## Stage 16 — Caverns authored influence hybrid

CaveSnapshotSpatialIndex now uses shared BudgetedPointBvh<3,uint32_t> for both stamps and entrances, retaining separate posting budgets, exact overflow AABB pruning, whole-cell local candidates, source ordinal IDs, immutable snapshot identity/revision and original conservative influence bounds. Integer max/min reduction and separate Carve/Fill passes unchanged; existing indexed SDF consumers inherit the migration. dirtyCaveChunks now shares checked bounded integer range enumeration, preserving half-open region semantics and X-fastest order. Actual standalone field/ray/mesh parity passes GCC/Clang and sanitizers. Full native planet/streaming/nav/editor/GPU acceptance pending. Terrain foliage exclusion, terrain streaming and other TerraWeave-specific indices remain candidate migration work.

## Stage 17 — TerraWeave building exclusion, scatter and residency

Rectangular building exclusion uses BudgetedPointBuckets<2> with short-circuit anyCandidate; 64 m cells, 256 postings per building, new 4,000,000 total posting cap with conservative global fallback. Exact half-open contains, road and polygon predicates unchanged. Road/polygon indexing is deliberately deferred because existing degenerate polygon edges can accept points outside their geometric AABB; changing their behavior is a separate owner-reviewed fix. TerraWeave scatter, terrain planner and synchronous/asynchronous forest residency plus recruited presentation share checked integer range traversal. Existing deterministic seed/order, terrain tile scoring, hysteresis, grass snap, worker scheduling and owner boundaries unchanged. Standalone actual mask/scatter/streaming parity fixture passes. ForestScene RHI compilation and native integration remain unverified. Other forest selection indices, specialized terrain queries and planetary owner integration remain candidate work.

## Stage 18 — TerraWeave road/polygon masks and forest selection

Roads, polygon water masks and rotated footprints use shared budgeted point candidates; exact legacy predicates unchanged, including global fallback for zero-length polygon edges. Each category has bounded postings and oversized fallback. Resident forest nearest/rectangle queries traverse the existing ordered cell map; local recruited queries collect IDs from existing chunk buckets and restore identity order, while wide queries retain the full original scan. No new owner or persistent index. Isolated mask and map parity passes; native ForestScene compilation/lifecycle and physical performance remain unverified. Specialized terrain/planet query consumers remain candidates for the later full inventory.

## Stage 19 — STRATA homogeneous clip predicates

Geometry and STRATA CPU final visibility use shared exact eight-corner homogeneous clip rejection; CPU LOD coarsening selects its existing depth convention. STRATA Metal/Vulkan source assembly uses one shared shader predicate with existing [-w,w] final-selection semantics and nonfinite fail-open. Projected error, cluster hierarchy, residency, temporal state, GPU metadata and draw ownership unchanged. Exact CPU predicate and isolated software GLES fragment parity pass. Full native STRATA shaders/selection/draws are not verified; no GPU BVH/Morton backend integration or measured culling benefit claimed. Remaining scene-level culling, conservative clipmap and other render consumers need separate semantic review.

## Stage 20 — STRATA diagnostic Morton prefilter

Explicit dispatchSpatialDiagnostic composes existing Morton build and Wide BVH query, followed by checked GPU candidate mask and a separate STRATA selector variant. Mask invalidity retains all; encoded refusal publishes no filtered receipt. Certified conservative source bounds, matching legacy frustum, complete valid resident metadata and exclusive caller buffer leases are prerequisites. Stateless frustum passes only; production indirect commands not exposed. Full STRATA/RHI/physical device acceptance remains outstanding; no default scene integration or measured routing. Generic CPU mask and direct software GLES reset/mark parity pass; see the physical diagnostic measurements below for the snapshot route.

## Stage 21 — persistent STRATA diagnostic snapshots

The existing explicit spatial diagnostic route accepts owner-certified snapshot epochs and retained build/inverse handles. Rebuild, FullRefit, DirtyRefit and Reuse select the existing SPATIUM GPU kernels; the frustum query and candidate mask run for every submission. One outstanding fence at a time (including partial refusal and transient calls); no implicit wait or multi-flight ring. Explicit invalidation and observed device failure clear retained validity. Exact standalone policy test passes; six-step native Metal sequence authored but not executed. Bounds/dirty producers and measured runtime selection remain owner integration work, not production activation.

### Physical selection measurements for stages 20 and 21 (#545, 2026-12-16)

The [STRATA benchmark](agents/strata.md#diagnostic-spatium-selection-on-physical-gpus-2026-12-16-545)
compares plain selection, full snapshot rebuild and stable snapshot reuse.
It exercises the Morton build, Wide BVH query and candidate mask through
the snapshot owner. At 256 and 1,024 single-cluster instances plain selection
won every CPU comparison on Mac Metal and Android Vulkan. Only one Vulkan
case reduced GPU time with reuse. Keep the filter diagnostic. Dirty refits,
the separate stateless entry point and production draws remain unmeasured.
[Results and limitations](agent-handoffs/strata-spatial-prefilter-initial.md).

## Native scene acceptance (issue #490, 2026-12-13)

The scene acceptance left pending by stages 11-18 now runs natively in CTest:

- `evolve_forest_demo_acceptance` (physics builds; `tools/evolve-demo-acceptance.py` over
  `aiverse_evolve_forest_demo --acceptance`): the EVOLVE forest scene with PHYSIS climate grid, wind zones and drifting
  storms, a NEREID lake and TerraWeave forest ecology. Rollback replay (saveState/loadState checksum), disk save/load
  roundtrip and resumed-vs-uninterrupted continuation are checksum-identical, and at every 128th tick the migrated
  indices equal their unindexed references on the live state: `evolve::SpatialIndex` vs the extent scan, PHYSIS
  `FieldSpatialIndex` vs `windAt` / `gravityAt` / `stormsAt`, NEREID `WaterQueryIndex` vs `sampleWater`. This closes
  EVOLVE replay, PHYSIS rollback and NEREID save/replay.
- ForestScene: `terraweave_forest_scene` (native ForestScene with the migrated resident nearest / recruited queries)
  and `terraweave_streaming` pass; with `physis_field_runtime`, `physis_spatial_index` and `ecs_nereid_query_index_test`.
  Evidence: Linux, Release, physics on. Renderer frames of ForestScene are not part of this check.
- STRATA spatial prefilter: stays diagnostic. STRATA itself has no production draw route yet (docs/agents/strata.md),
  and STRATA owns future routing decisions using the stage 20–21 measurements above.

## Next migration batches (discovered candidates)

| Area | Candidate paths | Required preservation before replacing |
|---|---|---|
| GameCore dense grid (source migrated, native acceptance pending) | `engine/nav/MapGrid.h`, `MapGrid.cpp`, `MechCrowd.cpp`, `GameState.h` | Candidate broad phase, row-major bucket order then insertion order, sparse bucket order, fixed-point radius expansion. Preserve callback ordering and duplicates where legacy requires them. |
| Spherical world (shared traversal migrated, topology retained) | Surface bucket traversal / bucketsAround | Preserve spherical topology, seams and conservative candidate coverage; do not treat as a planar grid. |
| World collision (shared broad phase migrated) | `engine/world/SpatialWorld.cpp`, `TriangleCollision.cpp` | Separate broad phase from narrow phase, preserve contact and ray hit order, tie breaks and deterministic replay. |
| Box3D dynamics | `engine/physics/Scene.h`, `World.h`, vendor Box3D | Review query adapters and native broad-phase ownership; keep the physics solver's internal acceleration as a backend rather than introduce duplicate rigid-body authority. |
| PHYSIS (field index source migrated) | `engine/physis/PhysisSpatialIndex.h` | Signed coordinates, generation and ownership rules, deterministic fixed-point semantics. |
| Terrain / caverns / specialized water (finite NEREID BVH migrated) | `engine/world/TerraWeaveCavernsSdfSpatialIndex.h`, `TerraWeaveCavernsRaycast.h`; TerraWeave/NEREID consumers | Preserve streaming and revision invalidation, SDF/terrain narrow phase, water contact semantics. |
| Rendering | `engine/render/Geometry.cpp` (geometryBoxVisible), StrataView and shader callers | Six homogeneous clip planes are not the View four-side-plane predicate; preserve transform, depth convention and renderer ownership. |
| GI / lighting | `engine/render/GiGpuBvh.h`, `LumaWeaveDdgiSpatialIndex.h`, `LumaWeaveDdgiSpatialLookup.h`, `LumaWeaveDdgiSpatialGpu.h`, `LumaWeaveHybridAoGpuMorton.h`, `engine/bake/Bvh.h` | Preserve triangle traversal, ray hit semantics, packed layouts, GPU lifetime and owner-specific acceleration structures. |
| VFX | `engine/fx/SpectraFunctionalSpatialIndex.h` | Preserve packed 4x4x4 candidate masks and shader ABI. |
| AI, navigation, network interest, streaming, picking | Full source inventory pending | Classify query semantics, deterministic authority, output order and caller lifetime. |

Candidate paths are starting points from connector search and inspection, not confirmed exhaustive migration targets. Hardware RT BLAS/TLAS, physics narrow-phase solvers and navigation graph/pathfinding algorithms are not interchangeable with spatial broad-phase queries. Keep specialized implementations behind shared contracts when appropriate; record and review any exclusion.

## Audit and acceptance

Run in a complete checkout:

```sh
python3 tools/spatial/audit_queries.py --json
python3 tools/spatial/audit_queries.py --check-legacy-includes
```

The audit searches tracked first-party files for candidate tokens and obsolete include paths. It is lexical and may miss indirect calls, generated code or differently named algorithms. Classify each hit, add missing call sites and retain explicit reviewed exclusions. The obsolete-include check is a standalone gate, not yet wired into CI. Full checkout audit was blocked by DNS during stage 11; synthetic repository audit passed.

Each migrated consumer requires old/new ordered-result parity (not merely equal sets if order matters), boundary/invalid-input and lifecycle tests, native integration tests and a deterministic replay or visual/GPU acceptance test as appropriate. Physical GPU routes additionally require real device parity, fence-safe publication and measured admission. Remove duplicate code only after parity; do not enable GPU simulation authority. Full merged-tree gates remain required before main.

## Stage 22–23C — STRATA diagnostic owner and measured route

The owner-backed STRATA snapshot, three independent completed-fence slots, exact ordinal deltas, stable domain, owned checked uploads and diagnostic legacy fallback are implemented in source. The existing spatial performance router shares provenance and improvement predicates with the STRATA maintenance-route policy, but the latter keeps CPU encode and GPU scope durations separate and uses their sum only as an explicitly diagnostic cost proxy. Do not publish it as a nonoverlapping critical-path sample. Native RHI device classification excludes CPU/software, virtual and unknown adapters from physical calibration; native Metal simulator is not admitted. Device type is driver-reported, not a hardware attestation. Production Renderer3D routing, native parity, actual GPU measurements and merged-tree gates remain pending. See `docs/agent-handoffs/spatium-stage23c-physical-telemetry.md`.

## Stage 29D — Metal PBR acceptance status (in progress)

The explicit single-item Renderer3D ICB probe remains experimental. The strict PBR fixture must pair pixel parity with actual GPU argument status for the selected and overflow-to-original capture frames. Readback is a post-pass diagnostic only; it cannot grant production admission or trigger a second draw. Native physical Metal execution and calibrated cost remain required before widening routing. See `docs/agent-handoffs/spatium-stage29d-metal-pbr-status.md`.

## Stage 30A — bounded Metal multi-item diagnostic routing

Queue independent per-item requests after the full original draw roster. Multi-item admission requires explicit disabled ordinary instancing, multidraw and generic GPU-authored draws. Ambiguous coincident source/transform matches, duplicate probe/item/token, roster changes and special passes fail closed. No default production change or performance claim.

## Stage 30B — native multi-item acceptance fixture

The existing opt-in Metal PBR test family now includes a separate three-original fixture with two independently queued ICB probes sharing one spatial mask and one ordinary draw. Strict pixel, status and instance-count checks are required; native execution remains pending.

## Stage 30C — CPU roster admission contract

The bounded exact identity and duplicate guards are now shared pure CPU predicates exercised by an ordinary SPATIUM CTest fixture. Renderer uses the same helpers. Native renderer and physical Metal acceptance remain separate gates.

## Stage 31A — explicit scene-owned Metal diagnostic packets

GeometryScene can explicitly queue one staged rigid source per physical Metal frame after all original ModelDraw submissions. The owner retains a bounded shared mask and individual probe leases. Host selection/raster/cost gates remain independent; HLOD, portable aliases, temporal and auxiliary configurations stay ordinary. Shutdown settles the probe owner before metadata and source models. No automatic production routing.

## Stage 31B — ordinary batching reservation barriers

Main opaque queued original item indices reserve their individual route. Direct instancing and CPU MDI may group ordinary items only until a reserved original, including isolated host fallback of a reserved item. Auxiliary passes retain the original grouping rules. Mixed CPU/ICB passes do not train the CPU-only adaptive comparison. Generic GPU grouping is still bypassed for the frame when any explicit probe prepares. No physical performance claim.

## Stage 31C — reservation acceptance

The CPU reservation contract is exhaustively tested over 16-bit masks. The opt-in native Metal raster family adds a five-original mixed mode with two reserved ICB items and three ordinary items, requiring an actual ordinary instanced draw, exact instance counts, independent GPU statuses and legacy pixel equality. CPU MDI remains guarded in source but a distinct native multi-primitive MDI acceptance is pending. No physical Metal or performance claim.

## Stage 32A — paired Metal frame-cost policy

Whole-frame comparison must keep CPU wall and completed physical GPU durations separate; their sum is not frame latency. Paired observations require exact workload/revision identity, complete route coverage, no host fallback, monotonic nearby frames and five fresh pairs. A diagnostic preference permits at most 2% regression on either clock and requires >15% improvement on at least one, in addition to independent acceptance. No automatic route change.

## Stage 32B — physical Metal paired cost fixture

Opt-in native test `strata_metal_spatium_pbr_cost` first verifies five-original raster/status parity, then alternates ordinary and spatial ICB frames after warmup. Existing Device timing router correlates all 24 completed GPU command-buffer intervals with independent CPU encode intervals. No screenshot/readback is requested on timed frames. Twelve complete pairs are required; a slower route is valid evidence, not a failure. This isolated fixture cannot certify a deployed workload or enable production routing.

## Stage 32C — explicit mixed generic Metal ICB

An additional default-off diagnostic flag permits the existing generic GPU grouping beside successfully prepared SPATIUM probes only under explicit non-adaptive authored policy without HiZ or GPU LOD/fade. All queued originals are excluded from generic selection/cache and checked again at execution. Already-covered generic items are barriers to ordinary batching in the mixed pass. Native five-original fixture requires two generic, two SPATIUM and one ordinary original, with exact pixel/status parity. Native execution and cost comparison are still pending.

## Stage 32D — shared presentation-work budget

Explicit scene-owned Metal groups reserve logical work on the existing Device before optional mask and selection work. Fixed aggregate ceilings per frame: 16 items, 1024 command slots, 262144 estimated source-node visits and 131072 range-pair comparisons. No refund on failed encoding; deny the whole requested group rather than change capacity. Existing fence owners remain responsible for actual allocation lifetime. This does not cap GPU milliseconds, memory, mask maintenance or direct diagnostic callers. Default routing remains unchanged.

## Stage 32E — measured scene admission (explicit)

Metal frame-cost keys now include process-local device, scene/fixture scope, source and renderer identity, exact projection and ordered probe transforms/tokens, selection capacity, threshold, clip convention, dimensions and revisions. The host epoch must additionally change for non-probed draws, lighting, policy, build or reused lifetimes. GeometryScene can describe its current key and explicitly queue using fresh profitable paired evidence plus independent selection/raster acceptance. Fixture evidence cannot cross into a scene. This is not a trusted attestation or automatic runtime sampling; native acceptance remains pending.

## Stage 33A — LumaWeave DDGI cell addressing migration

`DdgiSpatialIndex::build` now uses `engine/spatial/FloatCellRange.h` for bounded closed support AABB cell addressing. Keep the existing DDGI hash, linear probing, z/y/x traversal, source order, per-cell candidate cap, packed 32-byte cell ABI and GPU lookup shader unchanged. Failed conversion/build never publishes a partial index. CPU comparison against the frozen former builder requires identical packed bytes and success/refusal decisions across generated and boundary workloads. Other GI acceleration structures, GPU lookup/lighting and native acceptance remain with LumaWeave.

## Stage 33B — SpectraFX normalized packed grid

SpectraFX functional spatial AABB insertion uses the shared `clampedNormalizedFloatCellRange` in `FloatCellRange.h`. The separate normalized finite-grid contract retains double arithmetic, floor then clamp, the existing 0.0001 cell-unit edge pad, 4x4x4 layout, 64-bit masks, 66 packed rows, float point addressing and shader ABI. Part boxes, transport, scoring and owner-side admission stay with SpectraFX. On invalid helper input the shared outputs are transactional and the owner clears its index for full-scan fallback. The existing functional volume test now includes a frozen pre-migration builder comparing every mask and packed row, plus helper refusal and boundary coverage. Authored, not compiled/run; native shader and catalog gates remain pending.

## Stage 33C — GI and bake ray/AABB predicates

The shared `SpatialPredicates.h` now supplies two explicit slab contracts: direct division with the runtime GI near-parallel branch and reciprocal multiplication with the baker's floored inverse and expanded far endpoint. GI retains its 1e-10 parallel threshold and DFS order; baker retains its 1e-12 reciprocal floor, 1.0000004 far factor, near-distance ordering, SAH, alpha callbacks and triangle tests. Neither owner changes packed layouts or GPU shaders. Frozen predicates and 8392 generated/boundary comparisons authored in the existing GI validator fixture. Native C++ tests not run. Do not equate these two policies; the baker's legacy near-zero convention and depth behavior are separate review items.

## Stage 33D — shared GPU Morton key/merge shader

`MortonKeyMergeShader.h` shares 10-bit axis interleave, lexicographic `(key, ordinal)` comparison and binary-search merge-rank dispatch across SPATIUM BVH8 and Hybrid AO. The shader macro explicitly accepts input/output element bases: SPATIUM uses zero, AO uses existing region offsets. Invalid sentinel ordering, unique ordinal, partial tail runs and 4,000,000 count limit remain owner contracts. Centroids, validity checks, quantization, scatter, tree shapes, packet ABI, buffer bindings, admission and fences remain separate. Existing CPU merge reference extended with guard-padded subspans; AO fixture checks emitted Metal/GLSL shared fragment and offsets. Source authored, not compiled/run; actual shader compilation and GPU parity pending.

## Stage 34A — AI sight and navigation tile addressing

Senses builds a temporary shared integer BVH of ID-sorted target ordinals only for >=32 targets and >=2 observers. Query closed eye-centered AABB with max sight/peripheral range plus one metre to conservatively cover Q16 product and sqrt truncation. Exact hostility, hiding, sampleSight, LOS callbacks, budget counters and observer/target order remain unchanged; small input uses original full scan. No persistent or GPU simulation state. NavMesh uses checked origin-relative half-open cell lookup and shared inclusive dirty-tile traversal (X fastest); stacked spans, tiles, portal graph and pathfinding stay owner-specific. Existing genre/nav tests extended; not compiled/run. Hearing, trails, alert, and further AI/navigation inventory remain pending.

## Stage 34B — hearing, trails and alert receivers

Senses shares one per-tick ordered ordinal point BVH adapter across sight, hearing (ear positions, noise radius), trails (expired markers removed before indexing, feet position query), and alerts (observer feet positions). Each index is temporary, uses >=32 points and >=2 queries, and is destroyed before the next phase; small rosters scan. Candidate order remains source ordinal order and the exact fixed-point predicates, callback/skip budgets, loudness order, marker tie rules, pending alert capacity and delivery remain authoritative. The one-metre conservative expansion covers rounded Q16 products and floor square roots. No graph/path or authoritative state change. Large-roster regressions authored; no compile or replay run.

## Stage 34C — Shared bounded target ranking

BoundedRanking<T,N> centralizes stable bounded nearest reduction; weapon keeps packed Entity tie and retained-duplicate policy, Senses search uses bounded stable distance rank for valid config and preserves legacy public fallback for invalid oversized maxPoints. Shared fixture authored; native acceptance pending.

## Stage 35A — Replica interest traversal

Replica dense cell visits use shared last-axis-fastest inclusive iterator, retaining 21-bit address bounds, sparse scan branch, exact sphere, ownership/visibility, hysteresis, budgets and visitation order. Shared fixture authored; native acceptance pending.

## Stage 35B — Chunk streaming traversal

ChunkStreamer uses shared last-axis-fastest inclusive traversal over int32-clipped observer cubes. Chebyshev priority, catalog membership, pins, budgets, retry and load/unload order unchanged. No persistent or authoritative state added. Shared fixture authored; native acceptance pending.

## Stage 36A — Visual and editor ray picking

Model primitive broad phase now uses shared direct ray/AABB predicate at its existing epsilon. Studio rotated-proxy and editor AABB picking share validated interval calculation with explicit divide versus multiply-inverse modes; the original local transform, inside exit versus near-zero selection, strict tie order and no geometry fallback are preserved. Triangle, alpha, terrain and rendered-ID owners unchanged. Shared fixture authored; native acceptance pending.

## Stage 36B — Spatial region selection

MARKUP polygon containment uses shared even-odd predicate with unchanged scalar promotion and strict crossings. Pixel-region inspection uses shared x-fastest inclusive iterator only on nonempty clamped half-open pixel bounds; work budget, sample centers, owner-token validity, ordering, depth and report behavior stay in MARKUP. Not a new GPU picking route. Shared fixture authored; native acceptance pending.

## Stages 37A–37D — integration and focused acceptance preparation

See `docs/spatium-integration-audit.md` for exact branch divergence, known overlaps and owner exclusions. Historical CPU fixtures and the existing serial CPU performance benchmark are restored to root CTest registration. `tools/spatial/native_acceptance.py` requires exact registered test names, clean SHA provenance, catalog checks and rejects missing/skipped JUnit tests. It can probe main integration without checking out or merging. Physical native acceptance, actual timings, conflict resolution, complete audit and merged-tree quick gate remain pending. No new production route or main merge.
