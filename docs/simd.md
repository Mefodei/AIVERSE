# SIMD in AIVERSE

Owner rule (2026-12-16): computational CPU code is written with a SIMD path and a scalar reference, and every backend
returns the same bits. Contract text: [architecture-common.md](agents/contracts/architecture-common.md#simd-path-for-every-computational-cpu-loop-owner-rule-2026-12-16).
Skill: [aiverse-simd](../skills/core/aiverse-simd/SKILL.md). Roadmap: `compute/simd-hot-loops` (5.1.0).

## Backends

| Backend | Where | How it is chosen |
|---|---|---|
| `Sse2` | every x86 build (x86-64 baseline) | compiled in, always available on x86 |
| `Avx2` | x86 with GCC, Clang or MSVC | functions carry `AIVERSE_SIMD_TARGET_AVX2`; used only when the CPU and OS support AVX2 (`__builtin_cpu_supports` / CPUID + XGETBV). The x86 baseline is not raised |
| `Neon` | AArch64: Apple silicon Macs and iOS, Android arm64-v8a, Linux arm64 | compiled in, always available there |
| `Wasm128` | web builds with `AIVERSE_WEB_SIMD=ON` (default), which passes `-msimd128` to compile and link | compiled in; browsers without SIMD128 (Safari before 16.4, 2023) need a build with the option OFF |
| `Scalar` | everywhere | the reference; also used for tails and borders |

`engine/core/simd/Simd.h` is the one detection layer (foundation tier, so `engine/` and `libraries/` both use it):
`SimdBackend`, `simdBackendAvailable`, `simdWidestBackend`, `simdResolve`, `simdSetOverride`, `simdBackendName`.
`AIVERSE_SIMD=scalar|sse2|avx2|neon|wasm128` in the environment caps `Auto` for the whole process: the A/B switch for
timings and the first step when bisecting a suspected desync. `AIVERSE_SIMD_DISABLE` compiles scalar only.

`engine/core/simd/StrictFp.h` holds `AIVERSE_SIMD_STRICT_FP` (Clang `fp contract(off)` in the body) and
`AIVERSE_SIMD_NO_CONTRACT` (GCC on AArch64, where FMA is baseline). Float kernels put both on the scalar reference and
on every vector path, so no compiler fuses `a*b+c` in one path and not in the other.

## Determinism

- Integer and fixed-point kernels are exact by construction; any lane order is allowed.
- Float kernels match the scalar reference bit for bit only with the same IEEE operations in the same order per lane,
  no contraction, no approximate reciprocals and no reordered reductions. Comparisons are ordered (NaN false) as in
  C++.
- Lockstep simulation (deterministic numeric mode) gets integer SIMD freely and float SIMD only when it is
  bit-identical by construction. Results are therefore the same on an AVX2 PC, a NEON phone, a WASM browser and the
  scalar path, and the same as the GPU twin's CPU oracle.
- Autovectorization under `-msimd128` (and `-O2`/`-O3` elsewhere) never reassociates floats because the engine builds
  with `-fno-fast-math`.

## Compiler pitfall: FMA contraction in reference formulas on arm64

Clang contracts `a*b+c` into FMA by default on arm64 (`-ffp-contract=on`); x86 builds without FMA do not. A test
that recomputes a strict kernel's float formula inline therefore passes on x86 and fails on an arm64 Mac. Put such
reference formulas in a function marked `AIVERSE_SIMD_NO_CONTRACT` with `AIVERSE_SIMD_STRICT_FP` in its body, like
the kernel (example: the references in `tests/libraries/spatium_migration.cpp`).

## Compiler pitfall: GCC -O2 aligned SSE on 4-aligned members

GCC 13 and 14 at `-O2` (not `-O3`, not Clang) vectorise the outer loop of a small matrix nest such as
`for c / for row / for k: s += a[k*4+row] * b[c*4+k]` and read a member float array with aligned SSE (`mulps m128`)
even when the member sits 8 mod 16 inside a 16-aligned object. `Renderer3D::lightViewProj_ * world` crashed every
Linux GCC client and `aiverse_tests` this way (fixed 2026-12-16). The fix is to copy the operands into local arrays
first (`mat4::operator*` in `engine/render/Math3D.h`, `mul` in `engine/ui/UiRender.cpp`); the sums stay identical.
Write new small fixed-size nests on members the same way, or use the explicit SIMD layer. Regression test:
`tests/render/math3d_alignment_test.cpp` (`math3d_alignment`), which crashes on the old code.

## Kernels

| Kernel | Header | Scalar reference | Parity test | GPU twin |
|---|---|---|---|---|
| SPATIUM bounded neighbour cube rejection (4 lanes, 8 with AVX2) | `engine/spatial/NeighborDistance.h` | `neighbor_detail::inside` | `simd_neighbor` | `GpuNeighborGrid.h` |
| SPATIUM flat query scan (AABB and conservative frustum, invalid bounds fail open) | `engine/spatial/SpatialSimd.h` `spatialQueryFlags`, `spatialQueryCollect` | `gpuQueryVisible`, `validGpuBounds` | `simd_spatial_query` | `engine/spatial/GpuQuery.h` |
| Grid max-field propagation (4/8 neighbours) | `libraries/include/aiverselib/algorithms/GridSimd.h` `propagateRow`, used by `gridPropagate` | per-neighbour loop in `gridPropagate` | `simd_grid` | `GpuGridFields.h` |
| Grid morphology dilate/erode (4/8 neighbours) | `GridSimd.h` `morphRow`, used by `gridMorphology` | per-neighbour loop in `gridMorphology` | `simd_grid` | - (not a twin algorithm) |
| Grid A* step masks (8 moves, cliff levels and ramps, no corner cutting) | `engine/nav/GridStepMasks.h` `gridStepMasks`, cached per movement layer by `MapGrid::stepMasksFor` and read by `MapGrid::flatSteps` | `gridStepMaskRef` (the `canStep` / `stepOk` tests) | `simd_nav_step_mask` | exempt: rebuilt on small dirty rectangles |
| Sphere A* step masks (planet maps, neighbour table) | `engine/nav/GridStepMasks.h` `sphereStepMasks` (neighbour planes gathered per direction, 64-cell blocks), cached by `MapGrid::stepMasksFor` and read by `MapGrid::astarSphere` | `sphereStepMaskRef` (`MapGrid::canMoveDir`) | `simd_nav_step_mask` | exempt: rebuilt around reported cells |
| Noise interpolation (Q16 value noise) | `libraries/include/aiverselib/algorithms/NoiseSimd.h` (before this rule: SSE2/AVX2/NEON, no WASM yet) | `Noise.h` | `library_noise` | `GpuNoise.h` |

Callers: the full refresh of `TemporalVisibilityCpu` (engine/spatial/TemporalVisibilityTypes.h) uses the batch query; every
`gridPropagate` / `gridMorphology` / `gridBoundary` call runs the vector rows.

## Measurements

`aiverse_simd_bench` (tests/simd/simd_bench.cpp): the scalar reference ("before") against each vector backend on the
same input, median of 7-15 runs, every vector result checked equal before it is timed. Numbers below (2026-12-16): Linux x86-64
cloud VM (Intel Xeon 2.1 GHz, 4 vCPU, shared, so ±30% noise), GCC 13 `-O2`.

| Kernel | Workload | Backend | Scalar µs | SIMD µs | Speedup |
|---|---|---|---|---|---|
| SPATIUM flat scan, AABB query | 65,536 boxes | sse2 (x86-64 GCC 13) | 561 | 377 | 1.49x |
| SPATIUM flat scan, AABB query | 65,536 boxes | avx2 (x86-64 GCC 13) | 561 | 194 | 2.90x |
| SPATIUM flat scan, 6-plane frustum | 65,536 boxes | sse2 (x86-64 GCC 13) | 2,725 | 938 | 2.91x |
| SPATIUM flat scan, 6-plane frustum | 65,536 boxes | avx2 (x86-64 GCC 13) | 2,725 | 458 | 5.95x |
| gridPropagate, 4 neighbours | 512x512, 16 passes | sse2 (x86-64 GCC 13) | 109,555 | 6,651 | 16.47x |
| gridMorphology dilate, 4 | 512x512, 4 passes | sse2 (x86-64 GCC 13) | 26,629 | 1,245 | 21.39x |
| gridPropagate, 4 neighbours | 512x512, 16 passes | avx2 (x86-64 GCC 13) | 109,555 | 2,972 | 36.86x |
| gridMorphology dilate, 4 | 512x512, 4 passes | avx2 (x86-64 GCC 13) | 26,629 | 1,240 | 21.47x |
| gridPropagate, 8 neighbours | 512x512, 16 passes | sse2 (x86-64 GCC 13) | 146,335 | 17,507 | 8.36x |
| gridMorphology dilate, 8 | 512x512, 4 passes | sse2 (x86-64 GCC 13) | 40,361 | 2,012 | 20.06x |
| gridPropagate, 8 neighbours | 512x512, 16 passes | avx2 (x86-64 GCC 13) | 146,335 | 5,494 | 26.64x |
| gridMorphology dilate, 8 | 512x512, 4 passes | avx2 (x86-64 GCC 13) | 40,361 | 1,874 | 21.53x |
| SPATIUM flat scan, AABB query | 65,536 boxes | wasm128 (WASM, node 24 (V8)) | 1,444 | 252 | 5.73x |
| SPATIUM flat scan, 6-plane frustum | 65,536 boxes | wasm128 (WASM, node 24 (V8)) | 3,022 | 533 | 5.67x |
| gridPropagate, 4 neighbours | 512x512, 16 passes | wasm128 (WASM, node 24 (V8)) | 55,978 | 5,952 | 9.41x |
| gridMorphology dilate, 4 | 512x512, 4 passes | wasm128 (WASM, node 24 (V8)) | 24,167 | 1,158 | 20.87x |
| gridPropagate, 8 neighbours | 512x512, 16 passes | wasm128 (WASM, node 24 (V8)) | 81,825 | 6,983 | 11.72x |
| gridMorphology dilate, 8 | 512x512, 4 passes | wasm128 (WASM, node 24 (V8)) | 31,868 | 1,420 | 22.45x |

The grid speedups are large because the scalar reference visits neighbours through a bounds-checked callback per
cell; the vector rows read eight neighbours with unaligned loads. WASM timings come from the same bench built with
`em++ -O2 -msimd128` and run under node (V8 compiles SIMD128 to SSE/AVX). NEON timings: NOT RUN on this machine
(qemu emulation timings are meaningless); NEON parity PASS under qemu with GCC and Clang.

Profile of the headless runner (perf, RelWithDebInfo, templates skirmish / wildfire / fourages / planets, seed 7):
about 45% of simulation time is grid A* (`SearchFrontier::pop`, `MapGrid::canStep`, `MapGrid::passable`,
`MapGrid::stepPath`; on planets `astarSphere` / `canMoveDir`). The priority queue is sequential; the SIMD-friendly part
is the per-neighbour step test.

Stage 2 replaced it with per-cell step masks (`GridStepMasks.h`): up to 24 `canStep` calls per expanded node became
one byte. Same 16 headless matches before and after (8 templates x seeds 7 and 11): every checksum equal; total
simulation time 62.1 s -> 49.5 s (1.26x; skirmish 1.2-1.4x, wildfire 1.3-1.45x, fourages 1.1-1.25x on repeated
interleaved runs). `canStep` / `passable` left the profile; the A* frontier (`SearchFrontier::pop`) is now the top
item.

Stage 3 did the same for planet maps (`sphereStepMasks`, bit k = `canMoveDir`): the neighbour table is gathered into
per-direction byte planes and tested 16 lanes at a time; edits rebuild the cells within two neighbour rings of each
reported cell with the scalar reference. 18 headless matches (the 16 above plus planets x 2): every checksum equal,
also with `AIVERSE_SIMD=scalar`. Planets, three interleaved repeats: seed 7 2255 -> 1597 ms (1.41x), seed 11 2733 ->
2572 ms (1.06x; that match is dominated by sphere vision, `CubeSphere::offset` / `fxAtan2Turns`). `canMoveDir` /
`passable` left the planets profile.

## Running the parity tests

CTest label `SIMD` (`simd_spatial_query`, `simd_grid`, `simd_bench`) covers the host backends.
`tools/simd/run_parity.sh [bench]` compiles the same tests for every backend this machine can reach: x86-64 GCC and
Clang, AArch64 GCC and Clang under `qemu-aarch64` (Linux: `apt install qemu-user g++-aarch64-linux-gnu`), and
WebAssembly with and without `-msimd128` under node (emsdk 6.0.13). Missing toolchains print NOT RUN.

## Adding a kernel

Follow the skill: keep the scalar loop, add `SimdBackend backend = Auto`, one function per backend, a parity test in
`tests/simd/` over all backends and edge input, a row in `aiverse_simd_bench`, a row in the kernel table above.
