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

## CI follow-up on 67f600ec70bdb2fa0ddcb474bcec596bf4272d1b

AppleClang reproduced both missing initializer_list errors in
engine/core/simd/Simd.h by including GridSimd.h alone, as in
[Linux Clang](https://github.com/chromealex/AIVERSE/actions/runs/49882479905/job/153721729228).
The runtime flag audit reported 385 entries and one error, the missing
AIVERSE_SIMD environment variable. Add the direct standard include,
register the existing cap, regenerate the flags reference, rerun
header isolation and check native parity. No kernel changes planned.

Plan 8041721a0687b84dcf677426cba546bc69aa3670 records both failures
and the existing runtime cap in the roadmap. At
0e3bd509429ad71b61630875303e09f97b0187d5 the shared header directly
includes initializer_list. tools/flags/runtime_flags.json registers
AIVERSE_SIMD and docs/runtime-flags.md is regenerated. No change to
kernel code, dispatch, feature flags or compiler options.

AppleClang compiled Simd.h, GridSimd.h, GridFields.h and SpatialSimd.h
individually as C++20 with warnings as errors. Auto selected NEON and
the scalar override selected scalar. The runtime flag check found
386 flags and zero problems. Layer, site and catalog checks passed.
Native NEON and WASM SIMD128 each passed 40,104 spatial checks and
1,200 grid runs. The WASM scalar build passed 26,736 spatial checks
and 600 grid runs. The first run had no em++ on PATH. The second used
Emscripten 3.1.74. No new timings or claims about x86 or Android.

3a5274fc201115f00e3cecd209d8d335ac59d47e includes the manifest and
docs/evidence/simd-direct-include-mac.json and simd-headers-mac-wasm.json
with logs. Feature readiness and strict audit against 67f600ec70 passed.
Next check hosted CI, including the complete library suite, and run
the full merged-tree Mac quick gate before squash.

### Integration with main 482ab96959, 2026-12-16

Main added the same initializer_list include during stage 2.
d3d79418939f3e463ee2713b5ac27ad0323855b4 preserves the upstream
implementation, test files and build settings byte for byte. The
remaining change registers AIVERSE_SIMD in tools/flags/runtime_flags.json
and updates the generated documentation and delivery records.

15a8a2d99659269bf64bc292df04a464e4177217 records the test run at
d3d7941893 in docs/evidence/simd-flag-stage2.json and its companion log.
On native NEON and WASM SIMD128, each run passed 40104 spatial checks,
1200 grid cases and 1200 navigation mask cases. The WASM scalar build
passed 26736 spatial checks, 600 grid cases and 800 mask cases.
Four isolated headers compiled and all 386 runtime flags validated.
Feature readiness and strict audit passed. The separate ARM64 View
assertion in the earlier CI run remains under investigation. Recheck
the current hosted jobs and combined Mac quick before squash.

### Integration with main d43151bdff, 2026-12-16

Synchronized d43151bdffd221e29178d9a7059c2a99e1f1d7a2 at 2a9c281d65c9071b217d8415508d1e5b169db430. Preserved main's registry and added the four absent entries for SIMD, LIQUA and the two MARKUP fixtures in tools/flags/runtime_flags.json. Regenerated docs/runtime-flags.md. No net change to engine, apps, CMake or tests.

9db05186408993885a3d0fc0ef32472afc18131e records docs/evidence/simd-flag-50.json and docs/features/simd-hot-loops.json. Verified 387 flags, all four independent headers, scalar override and NEON auto-selection. Native NEON and WASM SIMD128 each passed 40,104 spatial checks and 1,200 runs each for grid and navigation masks. WASM scalar passed 26,736 spatial checks, 600 grid runs and 800 mask runs. Neighbor parity passed on all three. Layers, skills, site check, feature readiness and strict audit passed. Combined Mac quick and CI remain pending.

### Integration with main 08bcf4323d, 2026-12-16

6e8c33b2b702c929877807287498fe95c104ea5b regenerated the feed after 08bcf4323df35bcc79960bf6eb946b77d1edd8e0. The previous report covered an older AGENTS.md and site.json. Repeated the full focused matrix and recorded docs/evidence/simd-flag-50b.json at c0094a44728ddc63ed7a4940d49c332a35abd6d9. All 387 flags, standalone headers, scalar override, layers, skills, site and all three parity configurations passed with the same counts as at 2a9c281d65. Feature readiness and strict audit passed. Combined Mac quick and CI remain pending.

### Scalar-only header build, 2026-12-17

At d7470df03b6c9d81e95a88258c6b8e2eb699ffce the scalar Emscripten 6.0.13 syntax check of tests/simd/nav_step_mask_tests.cpp failed with -O3 -std=c++20 -Wall -Wextra -Wpedantic -Werror. The end variable at engine/nav/GridStepMasks.h line 145 only has readers inside backend-specific cases. This also blocked the #619 ScriptEngine check at 46751b97cd0de8af2f4b4497f375716d8c248b36. Verify the fix with strict scalar and vector compiles, optional scripting configurations and the full SIMD parity script. Keep the existing algorithms, warning policy and tests.

Plan 9274689d9ea4cae953c2aff8d44e0dbf21417573 updates the existing SIMD roadmap and delivery record. The unmodified navigation test failed in default WASM and passed with -msimd128. Use the same warning flags for both after the change.

### Integration with main 08bcf4323d, 2026-12-17

0a54db9c42c128635879bc77e4801d0975f0f0ea marks only the backend-specific row limit in engine/nav/GridStepMasks.h as potentially unused. The step mask calculation is unchanged. No warning flags were altered. dd1343a4b756b497a69d46c98334d45096c5b021 records docs/evidence/simd-scalar-header-50.json. Five navigation syntax checks and four ScriptEngine configurations passed with strict AppleClang and Emscripten 6.0.13 warnings. The parity matrix, runtime flags, standalone headers, layers, catalog, site, feature readiness and strict audit passed. Combined Mac quick and CI pending.

### MinGW Windows header order, 2026-12-17

MinGW jobs 153804563360 and 153789568957 both failed in engine/nav/GridStepMasks.h at lines 99 and 101 when compiling engine/net/authority/Session.cpp. At f1ae3be08da08ea7f5895e7cb6c4ccba4d85e486 GCC 16.2.0 preprocessing windows.h defined near as an empty macro. Compiling tests/simd/nav_step_mask_tests.cpp with -include windows.h reproduced both errors. Rename only the local mask and repeat the Windows include-order regression plus the strict matrix. The existing roadmap covers this grid kernel.

At b3406d5253dcfca34046bf3fc68e8f9462a9d2c5 the isolated Windows header order failure is recorded. Keep the platform macros intact.

### Integration with main 08bcf4323d, 2026-12-17

c14e9c89e99fdf514640496a9232ec9249c17d19 renames the local mask in engine/nav/GridStepMasks.h to adjacentLevels. MinGW GCC 16.2.0 accepted the unchanged nav_step_mask_tests.cpp with -include windows.h and produced a Windows object for engine/net/authority/Session.cpp. 9bad6cbe45ef45cf766f44f6e7c2711b93e2a3ae records the commands in docs/evidence/simd-mingw-50.json. The nine strict Mac and Emscripten 6.0.13 syntax checks, standalone headers, parity matrix, runtime flags, layers, catalog, site, feature readiness and strict audit all passed. This is cross-compilation evidence. Hosted Windows execution, CI and combined Mac quick pending.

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

### 5.0 stage 3 follow-up, 2026-12-17

The stage 3 sphere grid header in e281cf2f4e3e3b281e896bc5e2e91577bd3e31bd repeats the near macro collision in stepLanes at lines 204 and 205. Confirmed with MinGW GCC 16.2.0, -include windows.h and the stage 3 test translation unit. Rename the sphere local as for the flat path and repeat all compiles and parity checks. Keep upstream stage 3 measurements as historical evidence.

Sync a5a1429e211c75e7d6ca0f8b6a0b0169f1129786 retains the upstream sphere kernel, its tests and benchmark records.

a6dd468d42e10a1258eb31acf494a90c610bddd8 fixed the sphere near collision. GCC 16.2.0 accepted both the Windows-first test and Session.cpp. The following AppleClang scalar-only check failed on the unused block parameter at line 249. The block lambda always receives the current cell index. Use its existing capture by reference for that index and rerun both scalar and vector checks, preserving all warning flags.

### Integration with main e281cf2f4e, 2026-12-17

The stage 3 update at e281cf2f4e3e3b281e896bc5e2e91577bd3e31bd is retained. 94e76c6c49776268b8c2c36a3218ed5dfeccdc8a reads the current cell through the existing reference capture in engine/nav/GridStepMasks.h. No dispatch condition, mask expression or warning settings changed. ef1b9072def83011ab483374f08b0b66dd8ba0f1 records docs/evidence/simd-sphere-50.json. MinGW GCC 16.2.0 accepted Windows headers first and compiled Session.cpp. All five strict navigation and four scripting compiles passed. Navigation parity passed 1800 NEON, 1800 WASM SIMD128 and 1200 scalar WASM runs. Spatial, grid, neighbor, catalog, layers, site, runtime flags, readiness and strict audit passed. The previous Mac quick at 050e5ae9a1 predates the new main and cannot cover this revision. Require fresh CI and Mac quick.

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

### Integration with main 5e9f500248, 2026-12-17

90778319507648caf686ab0b8ef9a6c864716edb keeps both stage reports in
docs/agent-handoffs/simd-hot-loops.md and all upstream changes from
5e9f5002483bb34cf76d58152603e02855eda5d4.
0303cf137ec0a52a7d95fe2ee075dcedd3c4c399 updates docs/features/simd-hot-loops.json
with docs/evidence/simd-sphere-arm64-50.json and the matching log.
MinGW accepted Windows-first navigation and Session.cpp. Native and WASM
syntax checks passed. Navigation parity passed 1800 NEON, 1800 WASM
SIMD128 and 1200 scalar WASM runs. SPATIUM migration passed 2025 integer
and 51005 plane cases. The arm64 matrix alignment test passed. The full
Mac quick on 050e5ae9a1 was for a previous revision. It had 1004 passes,
seven skips and three failures (aiverse_tests world tree, compute catalog
and numeric debt). Repeat CI and the Mac gate on the final combined tree.

Stage 8105f63b8784cc45393e1c469e08c4463f37543b repeated the compiler
and parity matrix on 773b14710f9c5ed8d7ec6a7343a35e13c756c2af.
docs/features/simd-hot-loops.json now points at
docs/evidence/simd-repeat-773b14710f.json. The strict gate passed.
For each backend tested, 458752 masks and 6881280 lanes passed across
arm64 (scalar, NEON), translated x86_64 (scalar, SSE2) and WebAssembly
(scalar, SIMD128). Apple and MinGW AVX2 assembly checks passed. Rosetta
AVX2 timing is diagnostic only. Next verify the aggregate release gate.
