# simd-hot-loops — stage 1 handoff (SIMD layer, first kernels, agent rule)

Branch: claude/project-thread-wyewek. Stage commits: 3a5278c7 (layer, kernels, rule), 56736de668 (parity runner,
measurements, manifest), 48fd50201f (parity evidence). Owner: compute (engine/core/simd), with SPATIUM and aiverselib grid
kernels. Roadmap compute/simd-hot-loops, target 5.1.0, stays in-progress (stage 2 next). Details: docs/simd.md.

## What changed
- engine/core/simd/Simd.h, StrictFp.h: the one SIMD detection layer (SSE2; AVX2 via target attribute and
  CPU+OS check at run time; NEON; WASM SIMD128; scalar). `SimdBackend`, `simdResolve`, env cap `AIVERSE_SIMD`.
  Lives in engine/core because engine/ never includes libraries/.
- engine/spatial/SpatialSimd.h: `spatialQueryFlags` / `spatialQueryCollect`, 4 boxes per step (8 with AVX2),
  bit for bit `gpuQueryVisible` / `validGpuBounds` including NaN/inf/inverted bounds and the conservative frustum
  margin. TemporalVisibilityCpu full refresh uses it. SpatialPredicates.h `planeRejectsAabb` now evaluates without FMA
  contraction (no change on x86; on Apple/Android clang it may differ from before by the last bit of the margin,
  which is what the SIMD path reproduces).
- libraries/include/aiverselib/algorithms/GridSimd.h: interior rows of `gridPropagate` and `gridMorphology`
  (dilate/erode, 4/8 neighbours); borders and the Scalar backend keep the per-neighbour reference.
- Rule: AGENTS.md bullet, architecture-common.md section "SIMD path for every computational CPU loop (owner rule,
  2026-12-16)" (contracts index baseline), skill skills/core/aiverse-simd (catalog regenerated), new-feature skill.
- CMake: `AIVERSE_WEB_SIMD` (ON) adds -msimd128 to web compile and link; CTest `simd_spatial_query`, `simd_grid`,
  `simd_bench` (label SIMD). tools/simd/run_parity.sh runs the parity tests on every reachable backend.

## Evidence (cloud container, 2026-12-16)
- docs/evidence/simd-hot-loops-parity.json: run_parity.sh bench, PASS on x86-64 GCC 13 and Clang 18 (scalar, SSE2,
  AVX2), AArch64 GCC 13 and Clang 18 under qemu-aarch64 (NEON), Emscripten 6.0.13 with and without -msimd128 under
  node 24 (WASM128 and scalar).
- docs/evidence/simd-hot-loops-ctest.json: CTest SIMD/SPATIUM/NAV 79/79 and aiverse_library_tests + library_noise 2/2
  (RelWithDebInfo, GCC 13).
- Timings (docs/simd.md table, shared VM, ±30%): SPATIUM 6-plane frustum scan of 65,536 boxes 2,725 µs -> 458 µs
  AVX2 (5.9x), 938 µs SSE2 (2.9x), WASM 5.7x; AABB scan 2.9x AVX2; gridPropagate 512x512x16 9-37x; dilate ~21x.
- Headless (RelWithDebInfo): skirmish, wildfire, planets, fourages seed 7 give the same checksum with
  AIVERSE_SIMD=scalar and auto (9dd61ddbccacd5cb, 4264c576bcccd81b, 33f1df146b9b56f3, 3467887acbf2fe95).
- Web: full Release build of aiverse_client with -msimd128 (966 steps, exit 0; index.wasm 15,645,175 B, 57,910
  SIMD instructions); tools/web/smoke.mjs --ready "first menu frame" cold 4.37 s, repeat 4.01 s, 0 errors.
- Feature gate: check_feature.py --ready simd-hot-loops 0 errors. audit_compliance --base origin/main: the only errors
  are the pre-existing not_run checks of docs/features/spatium-adaptive-queries.json (its note was updated because
  SpatialSimd.h / SpatialPredicates.h / TemporalVisibilityTypes.h are its tracked API).
- Guards: check_layers OK, ecs_only no new debt, numeric mode OK, skills catalog check OK, contracts 0 errors.
- Profile (perf on aiverse_headless): ~45% of simulation time is grid A* (SearchFrontier::pop, MapGrid::canStep,
  MapGrid::passable, MapGrid::stepPath; planets astarSphere/canMoveDir). Not touched in this stage.

## Not run / limits
- Mac (NEON native, Apple clang) and Android arm64 runs: NOT RUN here; requested through the coordinator after
  landing (merged-tree Mac quick gate). NEON timings NOT RUN (qemu timings are not meaningful).
- Web wasm size with SIMD off vs on from the same tree: NOT RUN (only the ON build was made).
- NoiseSimd.h keeps its own SSE2/AVX2/NEON dispatch (pre-rule); WASM path and move to the shared layer: open debt.

## Next (stage 2)
Per-cell 8-direction step masks for grid A*, built with vector rows (passable + level/ramp rule + no corner cutting),
cached per layer and invalidated on every grid edit (writers outside MapGrid such as Settlers, MechWorld, Dungeon must
invalidate explicitly), with a parity test mask == canStep on random maps and equal match checksums. Then
visionFlatFast, game GridFields diffusion (integer, lockstep) and NoiseSimd WASM.

# Stage 2 — step masks for grid A* (2026-12-16)

Branch: claude/project-thread-wyewek restarted from main 67f600ec after the stage 1 squash.

## What changed
- engine/nav/GridStepMasks.h: `gridStepMasks` builds one byte per cell, bit k = the move (kCellDx[k], kCellDy[k])
  passes flatSteps' `canStep` tests and, for diagonals, the four side steps (no corner cutting). Interior cells 16 at a
  time (SSE2 on all x86 incl. AVX2, NEON, WASM SIMD128), borders and the Scalar backend run `gridStepMaskRef`.
  Level difference test is exact for the full int8 range (wrapped byte difference plus signed order).
- MapGrid (engine/nav/MapGrid.h, engine/game/MapGrid.cpp): `stepMasksFor(layer)` caches pass/ramp/mask planes per
  movement layer and slope limit; `navDirty` (called by `block` with the footprint plus ring and by `cellChanged`
  with the 3x3) marks the dirty rectangle; full rebuild after `init`, `enableHeightfield`, `enableSphereHeights` or
  `invalidatePathing` (epoch, size, hf, airSolid in the key). `flatSteps` reads the mask byte; sphere grids keep the
  old path (no cache). Every runtime writer of flags/level/blocked found (MechWorld bridges, Dungeon digging,
  Settlers roads, planet seas) already goes through block/cellChanged or touches only bits canStep does not read.
- Simd.h: missing `<initializer_list>` include (found by the new test's TU).

## Evidence
- tools/simd/run_parity.sh: nav_step_mask_tests PASS on x86 GCC/Clang (scalar, SSE2, AVX2), NEON GCC/Clang under
  qemu, WASM with and without -msimd128 (400 random grids up to 260x90, full and dirty-rectangle builds).
- Headless, same 16 matches before (main 67f600ec binary) and after: templates skirmish, wildfire, fourages,
  borderrush, laneclash, metaltide, ironfront, clanlands x seeds 7 and 11: all 16 checksums equal. Total simulation
  time 62.1 s -> 49.5 s (1.26x); interleaved repeats: skirmish 3550/3816 -> 2633/2964 ms, wildfire 5131/4939 ->
  3708/4001 ms, fourages 11264/10506 -> 10013/8542 ms. perf: canStep/passable gone from the top; SearchFrontier::pop
  15.5% is now first.
- aiverse_tests: "path golden: grid 1acedd535831fff0 nav acb06afcfe2de7b4 hybrid 068b95aaf7e0c9bc sphere
  0f30e8239d57de01 roads 0 mismatches"; flow/crowd/async path tests OK. The binary segfaults in
  lens_late_overlay_failure_rolls_back_animation_frame_and_clears_packets (Renderer3D::sunCasterVisible) on this
  Linux container on main 67f600ec too (checked with the stage 2 changes stashed); the 430 tests after it, run one by
  one, give identical results on main and branch (419 pass, 11 render tests segfault on both).
- CTest SIMD + NAV 23/23.

## Not run / limits
- Mac, Android, web match runs of stage 2: NOT RUN here (request via coordinator; the merged-tree Mac gate).
- Sphere (planet) A* (`astarSphere`, `canMoveDir`) still calls canStep: next candidate, with the cube-sphere
  neighbour table instead of row offsets.

### Hardware check of stage 1 (main 67f600ec70, via coordinator, 2026-12-16)

- Mac M3 Ultra, native arm64, Apple clang 17: spatial_query_simd 40104 checks / 0 failures, grid_simd 1200 / 0.
  NEON speedups: AABB 1.60x, frustum6 3.76x, propagate4 16x, dilate4 20x, propagate8 15x, dilate8 28x.
  Match checksums seed 7, scalar = auto = x86: skirmish 9dd61ddbccacd5cb, wildfire 4264c576bcccd81b,
  planets 33f1df146b9b56f3, fourages 3467887acbf2fe95.
- Android A05s, NDK 27: both parity tests 0 failures, NEON 1.6x-11.4x. Headless checksums on Android NOT RUN.
- WASM on Mac NOT RUN. Note: Mac gates had been built x86_64 under Rosetta (SSE2 there 0.86x of scalar); the gate is
  moving to native arm64.
- Stage 2 evidence on Linux: docs/evidence/simd-hot-loops-stage2.json (parity, all backends) and
  docs/evidence/simd-hot-loops-stage2-ctest.json (80/80 SIMD|SPATIUM|NAV + 2/2 library). Stage 2 Mac/Android run pending.

## Stage 3: sphere A* step masks (2026-12-16)

- What: `engine/nav/GridStepMasks.h` gains `SphereStepPlanes`, `sphereStepRef`, `sphereStepMaskRef` (exactly
  `MapGrid::canMoveDir`) and `sphereStepMasks` (gather neighbour pass/level/ramp per direction into 64-cell blocks,
  then the same byte-lane step test on SSE2 / NEON / WASM SIMD128; AVX2 machines use the SSE2 blocks; tail and Scalar
  run the reference). `MapGrid::stepMasksFor` now serves sphere grids through `sphereStepMasksFor`: key adds the
  neighbour table pointer; `stepMasksDirty` on sphere grids records the reported cells (full rebuild past w*h/8);
  a rebuild refreshes their planes and recomputes masks within two neighbour rings. `astarSphere` reads the masks.
- Tests: `tests/simd/nav_step_mask_tests.cpp` adds random neighbour tables (missing neighbours, ranges off the block
  size) and the flat grid's own table (sphere masks must equal flat masks). x86 gcc/clang 2400 runs, NEON gcc (qemu)
  1800, wasm (node) 1800: 0 failures.
- Matches: 18 headless runs (skirmish, wildfire, fourages, planets, borderrush, laneclash, metaltide, ironfront,
  clanlands x seeds 7/11) checksums equal to main d43151bd; planets equal with AIVERSE_SIMD=scalar. Planets timings
  in docs/simd.md (seed 7 1.41x, seed 11 1.06x).
- Next: sphere vision (`visionSphereFast`, `CubeSphere::offset`, fixed-point atan2) dominates planets now; flat A*
  is bound by `SearchFrontier::pop` (sequential). Remaining SIMD candidates: visionFlatFast unit loop, game
  GridFields diffusion, NoiseSimd onto the shared layer + wasm path, web size SIMD on vs off.
- Guards: check_layers OK, check_ecs PASS (none new). check_numeric_mode FAILS on main d43151bd already
  (engine/markup/MarkupCauses.h, engine/sim/ExecutionTrace.h from the 5.0 integration), not touched by this stage.

## Fix: arm64 FMA contraction in the spatium_migration reference (2026-12-16)

- Found by the first native arm64 Mac gate (r462): `spatium_migration` failed ("SPATIUM migration parity failure").
  Clang contracts `a*b+c` into FMA by default on arm64; since stage 1 `planeRejectsAabb` never contracts
  (AIVERSE_SIMD_NO_CONTRACT + AIVERSE_SIMD_STRICT_FP), while the test's reference formula did.
- Fix: the test's exact / conservative / sphere references moved into helpers marked like the predicates;
  `planeRejectsSphere` (engine/spatial/SpatialPredicates.h) is now strict too, so arm64 and x86 agree on it as well.
- Evidence (Linux): clang++ --target=aarch64-linux-gnu -O2 under qemu: old FAIL, new PASS; aarch64 g++ PASS;
  x86 g++ and clang++ PASS (planeQueries=51005).
- Scan: other users of the strict predicates compare against the predicates themselves (spatial_query_simd_tests,
  gpuQueryVisible) or are double-precision legacy formulas (spatium_migrations_render_legacy.h): not affected.
  Any other float-equality test written as an inline formula can still differ on arm64 clang; a project-wide
  `-ffp-contract=off` would close the class (not done: it changes float results on arm64 builds; owner decision).
