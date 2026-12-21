# GPU twins of compute algorithms

SPATIUM (`engine/spatial`) and NAV (`engine/nav`) already have GPU twins for their algorithms. This page covers the
GPU twins of the other engine and library compute algorithms. Each twin runs on Vulkan, OpenGL ES 3.1 and Metal and
is checked against the unchanged CPU reference.

Rules:

- **Bit-identical.** A twin returns the same bits as the CPU function for every input, including the "no result"
  answer for out-of-range input. Integer and fixed-point algorithms are written with 32-bit integer operations only
  (every `int64` is a `uvec2`), so no driver precision or fast-math setting can change a result.
- **Moved, not rewritten.** The CPU function stays the reference and keeps its results. The twin follows its
  operation order line by line.
- **One kernel source.** Kernels use the shared GLSL/MSL subset of `engine/spatial/GpuComputeKernel.h`
  (`gpuKernelSource`, `GpuKernelSet`) and the 64-bit helpers of `engine/spatial/GpuFixedPoint.h` and `engine/core/GpuInt64.h` (`int64` multiply,
  arithmetic shift and C++ truncating division on `uvec2`).
- **Exceptions are named.** Baked presentation output that is not simulation state may be verified within a
  tolerance instead. Such a twin is marked `GPU-TWIN: exempt — baked output, not sim state; tolerance-verified`
  in its header and listed below with the reason.

Tests: `compute_gpu_vulkan`, `compute_gpu_gles` (Linux; lavapipe / llvmpipe in CI) and `compute_gpu_metal`
(macOS, with `AIVERSE_SPATIUM_METAL_GPU_TESTS=ON`). The runners link only the graphics backend (plus
`engine/game/gen/GenNoise.cpp` for the map generator reference).

## Twin catalog

`engine/compute/ComputeTwinCatalog.h` is the one list of compute algorithms with a GPU twin and of explicit
exemptions: SPATIUM, NAV and the twins on this page. Each row has a stable id (`<area>.<algorithm>`, for example
`nav.orca`), the CPU reference header, the twin header and how the twin is checked:

| check | meaning | CPU/GPU switch |
|---|---|---|
| `BitExact` | same bits for every input (integer / fixed point) | at any call, in both numeric modes |
| `Tolerance` | within a stated max error / PSNR (float, presentation or baked output) | only at a safe point (new request, rebuild, load) |
| `Conservative` | GPU result is a documented superset of the CPU result (culling) | only at a safe point |
| `Exempt` | no twin; the reason is next to the CPU entry point and in the area doc | never |

```cpp
#include "engine/compute/ComputeTwinCatalog.h"
using namespace aiverse::compute;
for (const TwinInfo& t : computeTwins())
    if (t.switchableLive()) { /* t.id, t.cpu, t.gpu */ }
const TwinInfo* orca = findComputeTwin("nav.orca");
```

The table is constant data (no static registration, no global state). CTest `compute_twin_catalog`
(`tools/compute/check_twin_catalog.py`) fails when a `Gpu*.h` header in `engine/` or `libraries/` is neither a
catalog row nor listed with a reason in `tools/compute/gpu_support_headers.json` (shader helpers, buffer layouts,
render pipeline, resource lifetime), when a row names a missing header, or when a `GPU-TWIN: exempt` marker sits in a
file the catalog does not name. A new twin therefore adds one catalog row next to its fixture.
`check_twin_catalog.py --json` prints the parsed table for tools.

## Gameplay 5.2.0

The five `gameplay.project_*` entries cover document validation, map loading
and the three native adapters. These are bounded property decoding, ECS
schema registration, individual command dispatch and ordered expiry. They
use existing owner policies and do not add bulk simulation kernels.

The `gameplay.view_time` and `gameplay.view_project` adapters emit bounded
viewer-specific scene records for existing components. These sparse presentation
callbacks are exempt. They do not simulate movement or solve physics.

The four `gameplay.actions_*` entries cover ordered command admission, one
seat cursor, action-specific ECS state and calls to existing motion, force,
projection, transfer, damage and knowledge owners. These sparse control
paths are exempt. Existing numeric kernels retain their own twin policies.

One catalog id covers both numeric modes of each dispatch. The Metal fixture
checks Fixed bit for bit and FloatReal against the limits below. All five
rows use `Tolerance` because the policy has one check per id. In Auto,
apply a path change only at a safe point. A deterministic simulation stays
on the CPU under this policy. Direct GPU fixture parity does not install a
runtime call site. On Mac arm64 the same fixtures ran on Vulkan via MoltenVK for all three mechanics.
All 4099 Fixed cases per mechanic matched exactly. The largest FloatReal
projection error was 0.00038293 m. All six GLES variants compiled and linked
offline. Dispatch on a GLES device and native Vulkan drivers remains pending.

Headers below are relative to `engine/mechanics/`. Use the SPATIUM tests
with `AIVERSE_SPATIUM_GPU_ONLY` set to `polaris`, `resonance` or `umbra`.

| Catalog id | CPU | GPU | FloatReal criterion |
|---|---|---|---|
| `gameplay.polaris_pairs` | `Polaris.h` | `GpuPolaris.h` | Pair force, normalized component error ≤ 0.000002 |
| `gameplay.resonance_response` | `Resonance.h` | `GpuResonance.h` | Receiver level, error ≤ 0.000002 |
| `gameplay.resonance_transfer` | `Resonance.h` | `GpuResonance.h` | Link transmission, error ≤ 0.000002 |
| `gameplay.umbra_projection` | `Umbra.h` | `GpuUmbra.h` | Projected triangle, error ≤ 0.0015 m per axis |
| `gameplay.umbra_support` | `UmbraSupport.h` | `GpuUmbra.h` | Contact displacement, error ≤ 0.001 m and matching acceptance |

Control paths share the existing simulation owners. The CPU admission
path for UMBRA is separate from the parallel support geometry above.

| Catalog id | CPU | GPU | Exemption |
|---|---|---|---|
| `gameplay.chronos_clip` | `libraries/include/aiverselib/mechanics/portals-rewind/Chronos.h` | - | One command and bounded archive validation |
| `gameplay.chronos_lifetime` | `libraries/include/aiverselib/mechanics/portals-rewind/ChronosEcs.h` | - | Ordered ECS admission and lifetime management |
| `gameplay.fold_crossing` | `libraries/include/aiverselib/mechanics/portals-rewind/Fold.h` | - | One seam, current residency, navigation link and crossing selected by the spatial owner |
| `gameplay.forensics_disclosure` | `libraries/include/aiverselib/world/SocietyForensics.h` | - | Single-item evidence admission, viewer authorization and archive I/O |
| `gameplay.glyph_commands` | `libraries/include/aiverselib/systems/Glyph.h` | - | One language command and archive validation |
| `gameplay.glyph_gate` | `engine/game/GateLock.h` | - | Existing lock dispatch and grid edits |
| `gameplay.nexus_damage` | `engine/mechanics/EcsDamageSystems.h` | - | Ordered event routing with a receiver dependency at each hop |
| `gameplay.nexus_heat` | `libraries/include/aiverselib/mechanics/NexusHeat.h` | - | One confirmed transfer delegated to the heat owner |
| `gameplay.nexus_impulse` | `engine/physics/NexusImpulse.h` | - | One pre-step host event |
| `gameplay.nexus_movement` | `engine/mechanics/EcsLocomotionSystems.h` | - | One generation-checked command selection |
| `gameplay.oath_lifecycle` | `libraries/include/aiverselib/systems/Oath.h` | - | One command and bounded archive validation |
| `gameplay.oath_inventory` | `libraries/include/aiverselib/systems/OathInventory.h` | - | Bounded receipts and ordered effect dispatch |
| `gameplay.palimpsest_history` | `libraries/include/aiverselib/mechanics/portals-rewind/Palimpsest.h` | - | Single-piece archive and restoration through existing collision and support queries |
| `gameplay.parallax_placement` | `libraries/include/aiverselib/mechanics/Parallax.h` | - | One proposal, spatial query and exclusive placement commit |
| `gameplay.polaris_host` | `libraries/include/aiverselib/world/PolarisHost.h` | - | Ordered CIRCUIT command and Box3D dispatch |
| `gameplay.polaris_scene` | `engine/physics/PolarisBox3D.h` | - | Scene queries, ECS validation and ordered Box3D commands |
| `gameplay.resonance_host` | `libraries/include/aiverselib/world/ResonanceHost.h` | - | One confirmed pulse delivered to the circuit and destruction owners |
| `gameplay.resonance_links` | `engine/world/ResonanceLinks.h` | - | Endpoint validation, existing BFS and event ordering |
| `gameplay.umbra_arbitration` | `engine/mechanics/UmbraSupport.h` | - | ECS admission and ordered contact arbitration |

## Compute profiler

`engine/compute/ComputeProfile.h` records, for a bounded capture window, which path every catalogued algorithm took
(CPU reference or GPU twin) and what it cost. A host (game runtime, tool, bench) owns a `ComputeProfiler` and passes
a pointer to its call sites; a null or idle profiler makes every scope a no-op without allocation.

```cpp
ComputeProfiler profiler;                       // owned by the host, not a global
profiler.start(120);                            // capture 120 frames (1..600)
static constexpr int kOrca = computeTwinIndex("nav.orca");
{ ComputeScope s(&profiler, kOrca, ComputePath::Cpu); orcaStep(...); }
{ GpuComputeScope g(&profiler, kOrca, device);    // host time + GPU timestamp scope, inside a GPU frame
  g.transfer(uploadBytes, readbackBytes); gpuOrca.dispatch(device, ...); }
profiler.endFrame(device, frameIndex, cpuFrameMs, gpuFrameMs);   // once per frame/tick
for (const ComputeFrame& f : profiler.frames()) { /* f.twins[i]: cpuCalls, cpuNs, gpuCalls, gpuNs, bytes */ }
```

- CPU counters are relaxed atomics per catalog row, so worker threads are counted without locks.
- GPU time comes from the device's own `gfx::GpuScopeTimingRouter` (Vulkan, GL/GLES, Metal timestamp scopes). It
  arrives a few frames late and is written into the frame that issued it. A nested scope, which backends reject, is
  counted as `gpuUntimed` instead of failing; `gpuHostNs` is the CPU time spent encoding the GPU path.
- Profiles never enter ECS or simulation state. Test: CTest `compute_profile` (device double, no GPU).

## Twin bench

`engine/compute/TwinBench.h` runs an algorithm's CPU reference and its GPU twin on the same generated input at a few
sizes and reports, per size: CPU time, GPU timeline time (timestamp scope through `GpuComputeScope`), what a CPU
caller waits for on the GPU path (submit to completion, plus read back), the speed-up and the parity result (bit for
bit for `BitExact` twins, the stated tolerance otherwise). Cases derive from `TwinBenchCase`; the set shared by the
CLI and the Studio Compare view is `apps/twinbench/TwinBenchCases.h` (it lives in `apps/` because it uses engine and
library twins).

| case | twin | sizes |
|---|---|---|
| fractal 2D noise, 5 octaves | `noise.integer_noise` | 4,096 / 65,536 / 262,144 points |
| squared distance transform | `grid.fields` | 64² / 256² / 512² cells (library grid limit) |
| jump flood, 1 seed per 1,024 cells | `spatial.jump_flood` | 128² / 512² / 1024² cells |
| ORCA step, 10 neighbours | `nav.orca` | 256 / 4,096 / 32,768 agents |

```sh
aiverse_twin_bench_vulkan [--only nav.] [--reps 7] [--sizes 3] [--json bench.json]   # also _gles; Metal runner on macOS
```

The run fails (exit 1) when a supported case breaks parity, so CTest `twin_bench_vulkan` / `twin_bench_gles` double
as parity checks. On a software GPU (lavapipe, llvmpipe; `DeviceInfo::executionKind == Software`) the times are not
representative and the report says so; real numbers come from Metal and Android devices. JSON (`schema 1`) carries the
backend, the adapter name, and per row the catalog area and check kind. The automatic CPU/GPU policy uses these rows
as its starting estimate on a device.

## Automatic CPU/GPU selection

`engine/compute/ComputePolicy.h` decides, per device and per catalogued algorithm, whether a call runs the CPU
reference or the GPU twin. Modes: `Cpu`, `Gpu`, `Auto` (default). A host owns a `ComputePolicy` next to its
`ComputeProfiler`, puts the profiler in monitoring mode and hands call sites a `ComputeContext`:

```cpp
ComputeProfiler profiler; ComputePolicy policy;
profiler.setMonitoring(true);
policy.setGpuAvailable(kOrca, gpuOrca.initialize(device));        // only twins that run on this device
policy.seed(kOrca, row.elements, row.cpuMs.median, row.gpuWallMs.median + row.readbackMs.median);  // bench prior
ComputeContext ctx{&profiler, &policy};
// call site
if (ctx.choose(kOrca, {agents, /*safePoint*/ false, /*feedsSimulation*/ true}) == ComputePath::Gpu) { /* twin */ }
else { /* CPU reference */ }
// once per frame, host thread
profiler.endFrame(device, frame, cpuFrameMs, gpuFrameMs);
policy.endFrame(profiler, {cpuFrameMs, gpuFrameMs, budgetMs, thermalThrottled});
```

How `Auto` decides: from measured costs per element on both paths (CPU wall time; GPU timeline from timestamp scopes;
host time of the GPU path), it removes the algorithm's current share from the measured CPU and GPU frame times and
keeps the path with the shorter resulting frame (`max(cpu, gpu)`). A GPU-bound frame therefore moves work to the CPU
(reason `gpu-bound`), a CPU-bound frame moves it to the GPU (`cpu-bound`). Thermal throttling weights GPU cost by 1.5
(`thermal`). A switch needs a gain above 0.25 ms and 5 % of the algorithm's cost for 8 frames in a row, and 60 frames
on the current path. When one path was never measured, a bit-exact twin probes it for one frame every 600 frames.

Switch safety:

| twin check | switch |
|---|---|
| `BitExact` | at the next call, in both numeric modes; machines may differ, results do not |
| `Tolerance`, `Conservative` | the policy decides, the call site applies it at a safe point (`ComputeCall::safePoint`: new request, rebuild, load) |
| any non-bit-exact call with `feedsSimulation` in the deterministic numeric mode | always CPU |

`policy.switches()` returns the last 64 decisions (frame, algorithm, from, to, reason, estimated costs) for Studio and
MCP. Test: CTest `compute_policy`.

### Runtime owner and wired call sites

`engine/compute/ComputeRuntime.h` bundles the profiler, the policy and a dedicated compute device for one host. The
device is separate from the window's render device (a twin opens and waits for its own GPU frame) and is created by a
host-supplied factory: headless Vulkan on Vulkan builds, Metal on Apple; GL backends get none, so their algorithms stay
on the CPU. `GameClient` (standalone client and Studio's Game window) owns one: every frame it attaches it to the
match's `GameCore` (`GameCore::setCompute(ctx, device)`) and calls `runtime.frame(cpuFrameMs, device.gpuFrameMs())`.
`AIVERSE_COMPUTE=auto|cpu|gpu` sets the starting mode of every algorithm (`cpu` also skips creating the device).

| call site | twin | GPU path | evidence |
|---|---|---|---|
| `GameCore::moveAgents` (`engine/game/Avoidance.cpp`) ORCA solve | `nav.orca` (bit-exact) | neighbour lists recorded in the loop, one `nav::OrcaGpuBatch` (`engine/nav/OrcaGpuBatch.h`) solves all moving agents; static colliders go in as zero-velocity neighbours with full responsibility; if the device refuses, the same lines are solved on the CPU and the twin is marked unavailable | CTests `game_orca_gpu_vulkan`, `game_orca_gpu_gles`: per-tick checksums identical on CPU, GPU and alternating paths |
| `liqua.step` of a map's `liqua` volumes (`GameCore::setupLiquids`, `engine/fluid/LiquaEcs.h`) | `fluid.liqua_substep` (bit-exact in the deterministic mode) | each substep chosen per volume: `fluid::LiquaGpuStepper` (`engine/fluid/LiquaGpuStep.h`) uploads the state, runs `GpuLiquaSolver::step`, reads state and body pushes back (`BasicLiquaSolver::adoptSubstep`); emitters and drains stay on the CPU between substeps; a refused device steps on the CPU and marks the twin unavailable | live case of the LIQUA fixture in `compute_gpu_vulkan` / `compute_gpu_gles`: 48 substeps with a jet and a drain changing the count every substep, state hash and body impulses identical |

Every other catalogued twin still runs only in tests and the twin bench; each new call site adds a row here.

### Studio window, RPC and MCP

`engine/compute/ComputeReport.h` turns a `ComputeRuntime` into JSON and applies actions. Studio window
**Compute Profiler** (Runtime group; `apps/studio-web/src/panels/generated/ComputeProfilerPanel.tsx`) polls
`studio.computeProfile` (`StudioGameSurface::computeProfile` over the Game window's `GameClient`):

- Live: compute device, CPU/GPU frame time, the algorithms' share over the last 120 frames, each algorithm that ran
  in the match with path, mode (auto/cpu/gpu), average cost, cost per element, and a capture of 1-600 frames
  (calls, CPU, GPU host and GPU timeline per frame, transfer bytes).
- Switches: the policy's last 64 decisions with reason and the estimated costs at that moment.
- Coverage: all catalogued algorithms, their check kind, whether they ran here and whether a runtime call site uses
  the twin.

MCP: `studio_compute_profile {expectedProject, action: status|mode|capture|stop, twin, mode, frames}` routes to the
same RPC. Modes and captures need a controllable local match. Skill: `skills/core/aiverse-compute-profiler`.

## Integer noise

`libraries/include/aiverselib/algorithms/GpuNoise.h`, twin of `Noise.h` (package `noise`).

| Kind (`GpuNoiseKind`) | CPU reference |
|---|---|
| `Value`, `Gradient` | `periodicValueNoiseSample`, `periodicGradientNoiseSample` |
| `Simplex`, `SimplexSkew` | `simplexNoiseSample`, `simplexSkewNoiseSample` |
| `Fractal` | `fractalNoiseSample` (all bases and modes) |
| `DomainWarp` | `domainWarpNoiseSample` |
| `Cellular` | `cellularNoise` (F1, F2 squared) |
| `Curl`, `Vector` | `curlNoise`, `vectorNoise` |

```cpp
#include <aiverselib/algorithms/GpuNoise.h>
using namespace aiverse::lib::algorithms;
GpuNoiseRequest req{};
req.kind = GpuNoiseKind::Fractal;
req.dimensions = 2;
req.seed = 7;
auto params = gpuNoiseParams(req, count);          // nullopt: the CPU rejects these options
GpuNoise noise; noise.initialize(device);
// points: gpuNoisePackPoints<2>(points), 3 x int64 per point; out: 5 x int64 per point
noise.dispatch(device, 2, pointsBuffer, outBuffer, *params);   // inside a GPU frame
auto results = gpuNoiseDecode(readBack);            // GpuNoiseResult: ok, value, v[3]
```

`gpuNoiseReference<N>(req, point)` is the CPU result in the same layout. One thread per point; up to
`spatial::kMaxGpuQueryEntries` points per dispatch.

The map generator noise (`engine/game/gen/GenNoise`) and the voxel generator noise (`engine/toolkit/voxelgen`) are
separate algorithms with different hashes. They are not merged into `Noise.h`, because that would change generated
maps and worlds; each gets its own twin.

## Grid fields

`libraries/include/aiverselib/algorithms/GpuGridFields.h`, twin of `GridFields.h`, `GridVolume.h` and
`gridComponents` in `Grid.h` (package `grid`).

| GPU call | CPU reference | How it stays bit-identical |
|---|---|---|
| `squaredDistance`, `signedSquaredDistance` | `gridSquaredDistance`, `gridSignedSquaredDistance` | The same separable lower envelope, one thread per row, then one per column. Finite values are at most 2 x 4096^2, so the line transform is exact in 32-bit integers with the CPU's ceiling division. |
| `propagate` | `gridPropagate` | The same Jacobi passes. The CPU stops when a pass changes nothing; later passes are then the identity. |
| `volumeBegin` + `volumeStep` | `volumeDistance`, `volumeFloodFill`, `volumeComponents`, `gridComponents` | Hop distance and labels (the smallest cell index of a component) are unique, so min-relaxation until no pass changes anything reproduces them. |

Each `volumeStep(pass)` reads buffer `pass % 2`, writes the other and sets `flags[pass]` when a cell changed; the
caller stops after a pass that changed nothing.

`gridWatershed` has no GPU twin (`GPU-TWIN: exempt`): its key (bottleneck, hops, label) is not monotone under
extension, because a path with a lower bottleneck can carry more hops. Only the priority order of the CPU flood
defines the result, and an exact parallel version needs one round per distinct key.

## BC texture encoding

`engine/render/TextureBcGpu.h` `GpuBcEncoder`, twin of `engine/render/TextureBcEncode.h`.

- `encode(device, w, h, format, pixels, blocks)`: `encodeLevel` for BC1, BC3, BC4 and BC5, any size up to 1024 x 1024.
  Integer only; blocks are bit-identical. The block functions (`kGpuBcFunctions`) are the same text the texture
  graph's Metal/Vulkan BC pass (`gpuBcSource`) uses.
- `downsample(device, w, h, color, normal, pixels, next)`: `nextMip`. `GPU-TWIN: exempt — baked texture output, not
  sim state; tolerance-verified`: the filter runs in float with `pow`, so the check is each channel within 2 units and
  PSNR >= 50 dB of the CPU mip.

Pixels are packed RGBA8, one `uint` per pixel (`gpuBcPackPixels`).

## Map generation

`engine/game/gen/GpuGen.h`, twins of the map generator's integer algorithms (docs/game-format.md "Map generation").

| GPU call | CPU reference | How it stays bit-identical |
|---|---|---|
| `GpuGenNoise::dispatch` (kinds `Value2`, `Gradient2`, `Gradient3`, `Fbm2`, `Fbm3`) | `GenNoise.h` `valueNoise2`, `gradNoise2`, `gradNoise3`, `fbm2`, `fbm3` | Same hash, fade, lerp and gradients line by line. Every `int64` product, arithmetic shift and the final `sum * 65536 / norm` truncating division runs on `uvec2`. Octaves, gain, ridged mix, domain warp and the value basis are uniforms. |
| `GpuGenDistance::run` | `distanceToSources` (`GenDistance.h`, the terrain stage's capped water distance) | The BFS result is the unique `min(cap, chessboard distance to a source)`; `cap` Jacobi passes of `d = min(d, neighbour + 1)` reproduce it. |

Limits, checked by `gpuGenNoiseParams` and `gpuGenNoiseFits`: octaves 0..30, gain at most 65536 (1.0) and every
coordinate inside +-2^32 (Q16, 65536 lattice cells). The generator stays far inside them. `distanceToSources` was
moved out of `GenTerrain.cpp` unchanged so the reference and the twin share one header.

The domain-warp offsets use their own function (`genFbmWarp`: 3 octaves, exact halving, no ridge) instead of the
shared octave loop with constant arguments. On Metal the shared form gave warped results as if the warp calls had
received the outer gain (Mac gate 2026-12-12, "fbm2 ridged warp"); Vulkan and GLES were bit-identical either way.

The generator itself keeps running on the CPU at match start: a map is generated once and every peer must get the
same bits, which the CPU code already guarantees. The twins let tools, previews and large fields use the GPU with the
same values.

## Offline mesh SDF bake

`engine/bake/GpuMeshDistanceGrid.h`, GPU path of `bakeMeshDistanceGrid` (`engine/bake/MeshDistanceGrid.h`, used by
the SpectraFX static SDF baker and the `bakeSdf` graph action).

- `GPU-TWIN: exempt — baked output, not sim state; tolerance-verified`. The CPU bake measures distance in double and
  signs it with the solid-angle winding number. GPUs have no portable double, so the GPU path reuses SPATIUM's float
  mesh SDF kernel (`engine/spatial/GpuMeshSdf.h`: closest triangle over a `FloatBoxHierarchy`, sign from the closest
  feature's angle-weighted pseudonormal) instead of adding a second distance kernel.
- Validation and lattice are shared: `prepareMeshDistanceGrid` (weld, closed and consistently wound edges,
  degenerate faces, dimension and bounds) is the code the CPU bake runs, so both paths accept the same meshes, report
  the same errors and use the same origin and spacing. The CPU bake's results are unchanged by the split (checked
  sample for sample, including errors and work statistics).
- Check: every sample within 2e-6 of the lattice extent of the CPU value (cube, nested reversed shell, 64 cubes,
  torus, transformed welded sphere and torus up to 64^3). Measured on lavapipe and llvmpipe: at most 2.9e-7 of the
  extent. Sign differences occur only where both values are within that bound of zero.
- Flow: `prepare` (CPU) -> `upload` -> `encode` in a frame -> read `values` -> `finish` (surface epsilon and distance
  checks as on the CPU). The CPU work budget does not apply on the GPU.
- Passes: `encode(d, job, b, pass)` for `pass < passCount(job)` bakes at most `kPassSamples` (32,768) lattice nodes;
  submit each pass in its own frame. One dispatch over 64^3 nodes and a few thousand triangles ran past the GPU
  watchdog on Adreno 610 (Galaxy A05s: KGSL timestamp timeout, device lost); with passes the bake passes there.
  `GpuSdfParams::range` holds the pass window (0 = whole lattice, the previous behaviour). Values per node are the
  same either way.

## Planar Voronoi and Delaunay

`libraries/include/aiverselib/algorithms/Voronoi.h` (`voronoiCells`, `delaunay`) stays CPU only:
`GPU-TWIN: exempt`. It is a double-precision API with no engine callers, and GPUs have no portable double.
For GPU work use SPATIUM's exact integer `Delaunay2` (`engine/spatial/Delaunay2.h`, GPU twin `GpuDelaunay2.h`) or
`JumpFlood.h` for float sites on a grid. Moving `Voronoi.h` onto `Delaunay2` would quantize the sites and change its
results, so it was not done.

## Flat vision

`engine/game/GpuVision.h` (`GpuVisionFlat`), twin of the flat-map vision test (docs/terrain.md "Vision").

- Input: per cell the occlusion height, ground height (int64, 1/64 units) and cliff level (`gpuVisionPackCells`);
  per viewer its cell, sight radius, eye height and mode (`VisionFlatViewer`, `gpuVisionPackViewers`).
- Output: one flag per cell of each viewer's (2r+1)^2 sight box, in the order the reference visits them. Replaying the
  flags viewer by viewer gives the reference's `see()` calls, so `vision` and the ordered `visibleCells` come out the
  same.
- Bit-identical: the same ellipse test, the same sample cells (C++ truncating division written out, since GLSL leaves
  negative integer division to the driver), and every height product in int64 on `uvec2`. Mode 1 is the cliff-level rule
  (target level not above the eye level).
- CPU reference: `visionFlatViewerCells` / `visionFlatLineOfSight` in `engine/game/VisionLos.h`. The march was moved there
  unchanged from `Vision.cpp`, which now calls it from both `visionFlatRef` and the fast path's large-radius fallback.
- Limits: r <= 4096, map side <= 32768. A line-of-sight eye must be on the map, as in the reference.
- Planet vision (`visionSphereRef`) has no twin yet: its cube-sphere cell walk belongs to SPATIUM's `CubeSphere`.

## Modeling volume fields

`libraries/include/aiverselib/modeling/GpuSdfField.h` (`GpuSdfField`), twin of `sampleSdfLattice` /
`evaluateSdf` in `libraries/include/aiverselib/modeling/SdfField.h` (catalog `modeling.sdf_field`, Tolerance: geometry
input, not simulation state).

- One thread per lattice node runs the whole field program: legacy sphere/box/cylinder/density/noise and hard booleans,
  exact primitives, smooth booleans, shell, offset, and the primitive frames (rotation, mirror, repeat, twist, bend).
- Operations are packed as 12 `uvec4` each (`gpuSdfPackProgram`); density texels and baked mesh distance grids share one
  float buffer. Each thread keeps its operation values in a scratch buffer row, not in a dynamically indexed private
  array (Adreno).
- Noise reuses GpuNoise's `latticeSample` (bit-identical integer value noise); only the input coordinate is rounded from
  a float product on the GPU. Nodes whose noise coordinate exceeds 32768 m report `ok = 0` (callers use the CPU).
- Check: `|gpu - cpu| <= 2e-4 + 2e-5 |cpu|`, fixture `tests/render/compute_gpu_modeling_fixture.h` in
  `compute_gpu_vulkan` / `compute_gpu_gles` / `compute_gpu_metal`; 16384 nodes per submission.

`libraries/include/aiverselib/modeling/GpuVolumeMesh.h` (`GpuVolumeMesh`), twin of the surface extraction in
`volumeCsgGeometry` (catalog `modeling.volume_mesh`, Tolerance). It runs the Caverns mesh pipeline below (counts and
edge masks, CPU prefix and edge table, one thread per crossing edge, emission as edge references, `gpuCaveCompact`)
with two modeling kernels: `quantize` turns the volume lattice into chunk samples `llround(double(v) * 1e6)` exactly
in integers (float mantissa times 10^6, then a rounding shift), and `edgeVertices` probes the gradient on the volume's
trilinear lattice sampler instead of the cave field. Edges with samples beyond +-2e7 um (20 lattice units, where the
int32 crossing arithmetic would overflow) are flagged like ties, and `gpuVolumeMeshCompact` recomputes them and the
ties with the CPU sampler. Same lattice: samples bit-identical; measured on lavapipe and llvmpipe the mesh is
identical too (positions and normals 0 error); on Metal positions are exact and normals within 1.35e-4. The check
stays Tolerance (positions exact except ties, normals 5e-4) because the GPU float trilinear may differ in the last
bit on other drivers. Whole GPU volume vs CPU mesh: area within 1e-3, triangle count within 1%.

`libraries/include/aiverselib/modeling/GpuMeshOps.h` (`GpuMeshOps`), twins of `MeshOps.h` (catalog
`modeling.mesh_smooth`, `modeling.mesh_displace`, Tolerance `1e-5 + 1e-5 |p|`): one Jacobi step of Taubin smoothing per
dispatch on the welded CSR topology (neighbours summed in the CPU order), and displacement along welded normals (noise
octaves through GpuNoise's `latticeSample`, or a constant offset for solidify). Measured on lavapipe and llvmpipe: 0.
Decimation (`modeling.mesh_decimate`) is exempt: meshoptimizer's simplifier, shared with AutoLOD and STRATA.

`libraries/include/aiverselib/modeling/GpuSculpt.h` (`GpuSculpt`), twin of the sculpt dab in `Sculpt.h` (catalog
`modeling.sculpt`, Tolerance `1e-5 + 1e-5 |p|`, mask `1e-5`): one dispatch per dab over the welded vertices (float4
position + mask), ping-pong between two buffers; smooth reads neighbours in the CPU's CSR order. Fixture
`tests/render/compute_gpu_sculpt_fixture.h`: every brush, pressure ramps, x / y / xz / xyz mirrors, mask paint, erase,
invert and clear, as one dab sequence and stroke by stroke.

`libraries/include/aiverselib/modeling/GpuJointSweep.h` (`GpuJointSweep`), twin of the joint sweep work item in
`JointSweep.h` (catalog `modeling.joint_sweep`, Tolerance: distance `1e-5 + 1e-5 d`, inside flags equal on at least
99.9 % of the items): one thread per (joint sample, surface point) poses the point with the sample's 3x4 transform (or
its inverse for the other parts' points) and returns the nearest-triangle distance and the parity of a fixed ray's
crossings against the opposite triangle set. Fixture `tests/render/compute_gpu_modeling_joints_fixture.h`: a hinged box
swung through a sphere and a wall over 48 samples; lavapipe and llvmpipe give distance error 1.2e-7 and equal flags.
Joint parsing, clip expansion and the physics export (`modeling.joints`) are exempt control code.

`libraries/include/aiverselib/modeling/GpuTextureBake.h` (`GpuTextureBake`), twins of the texture bake kernels in
`TextureBake.h` (catalog `modeling.texture_bake_trace`, `modeling.texture_bake_wear`, Tolerance: baked texture data).
Trace: one thread per texel walks the uploaded `FloatBoxHierarchy` with the CPU's stack order, slab test and
Möller–Trumbore, front-facing cage ray, then occlusion rays from the same cosine direction table rotated by the same
integer hash (no trigonometry on the GPU). Wear: edge wear, dirt and chips through GpuNoise's `latticeSample`. Bounds
(fixture `tests/render/compute_gpu_modeling_bake_fixture.h`, bumpy displaced sphere, 24,000 texels): normals within
2e-3 for 99.5% of texels and mean 1e-3, occlusion mean |delta| 0.01 and 99% within 2 samples, curvature 1e-3 relative,
wear 2/255 for 99% of texels. Measured on lavapipe and llvmpipe: 0 on every channel. Texel rasterization, source
curvature and seam dilation are exempt (`modeling.texture_bake_setup`, linear passes).

`libraries/include/aiverselib/modeling/GpuImageMatch.h` (`GpuImageMatch`), twins of `ImageMatch.h` (model from a
picture): `raster` (catalog `modeling.view_raster`, Tolerance) draws the screen triangles of `renderView` one thread per
pixel with the same bounds test, edge functions and depth rule as `rasterizeView` (nearest z, ties keep the lower
index). Check: triangle ids differ on at most 0.5% of the covered pixels and only next to coverage edges, depth error
1e-5; measured on lavapipe and llvmpipe: 0 differing pixels, depth error 0. `classify` and `compare` (catalog
`modeling.silhouette_match`, BitExact) are integer only: picture pixel classification (alpha or squared RGB distance) and
per model pixel class, atomic class counts and per-row / per-column extents, equal to `classifySilhouettePixel` /
`compareMasks`. Mask cleanup, boundary tracing and simplification are exempt (`modeling.image_contour`: sequential
flood fill and boundary chaining, once per request).

`libraries/include/aiverselib/modeling/GpuOutline.h` (`GpuOutline`), twin of `outlineRingVertex` in `Outline.h` (3D
text and logos, catalog `modeling.outline_extrude`, Tolerance `1e-6 + 1e-6 |p|` for positions, `1e-5` for normals): one
thread per (profile ring, contour vertex) computes `point (1 - t) + target t` and the profile normals; full-bevel rings
(t = 1) hit the shared target exactly on both sides, so collapsed corners weld. Measured on lavapipe and llvmpipe: 0.
Font decoding, SVG parsing, curve flattening, nesting and ear clipping are exempt (`modeling.outline_triangulate`:
sequential per contour, once per authoring edit).

FUR undercoat (`modeling.fur`, Tolerance) uses `Fur.h` and `GpuFur.h`. Each texel resolves
four subpixel samples of tapered fibers in a periodic grid. Sum optical depths, weight pigment
and slopes by depth, then composite with coverage 1 − exp(−depth) before averaging. Periodic
noise bends groups of hairs and modulates pigmentation. For long styles, optional
occlusion samples the same warped lock field along four directions at two distances.
The steeper positive rise divided by distance sets each horizon. Its squared sine
estimates the fraction of cosine-weighted sky lost in the sector. The two across-growth
directions each carry weight 0.34 and the along-growth pair each carry 0.16.
Density and occlusion strength scale the loss and opposing differences bend the
tangent-space normal toward open sectors. Coverage stays unchanged. This is a local
height approximation with baked colour attenuation. It does not trace dynamic hair.
The shared compute source targets
Metal and GLSL backends. Compare each component with the CPU reference at max absolute error
0.002. The document authoring path uses the parallel CPU implementation. A device host can
dispatch the GPU version. GPU-TWIN: exempt — bounded root selection, UV layout and index
prefixes in MeshOps.cpp are import-time topology construction. Grouped tips reuse
the periodic noise function when choosing direction, length and colour per root.
Guard hairs reuse the existing seeded length rank for one-time blade placement
and vertex colour packing. This topology setup adds no runtime pass or texture.
Tuft geometry reuses the existing generator tube kernel. GPU-TWIN: exempt — undercoat
exposure is a transfer curve in the one-time 8-bit colour pack in TextureBake.cpp.
The CPU/GPU contract and tolerance apply to the unencoded linear sample. The asset
fixture checks the encoded maps, cache separation, monotonicity and neutral defaults.

Generator element meshing (`modeling.generator_mesh`, Tolerance): `GpuGenerators.h` meshes `boxes`, `skeleton` and
`foliage` element lists one thread per vertex with the formulas of `genBoxVertex` / `genTubeVertex` / `genCardVertex`
(`Generators.h`); positions within 1e-4 + 1e-4 |p| m, normals and UVs within 1e-3. The generator layout
(`modeling.generator_layout`, `libraries/modeling/Generators.cpp`) is exempt: branching control over a few hundred elements.

## Terrain brushes

`engine/world/GpuTerrainBrush.h` (`GpuTerrainBrush`), twins of `engine/world/TerrainBrush.h` (catalog
`world.terrain_sculpt`, `world.terrain_splat`, Tolerance: one height step (1/16 unit) and one splat step (1/255) per
sample after a whole stroke). One invocation per sample of the dab rect; the heights live in two int buffers (the dab
reads `grid`, writes `scratch`, then the rect is copied back), so smooth and erode read the pre-dab snapshot like the
CPU; flatten's weighted mean runs in one invocation in the CPU's row-major order. Material paint runs in place on
packed RGBA8. Differences come only from `sqrt` vs `hypot` and GPU division. Placement of the Vegetation brush
(`world.terrain_scatter`, `engine/world/TerrainScatter.h`) is exempt: at most 1,024 hashed candidates per dab with an
order-dependent spacing test. Fixture: `tests/render/compute_gpu_terrain_brush_fixture.h`.

## SYNAPSE neural inference

`engine/neural/GpuNeural.h` (`GpuNeuralKernels`, `GpuNeuralRunner`), twins of the per-element kernels in
`engine/neural/NeuralOps.h` (catalog `neural.gemm`, `neural.conv`, `neural.pointwise`, `neural.reduce`, `neural.layout`,
`neural.recurrent`, all Tolerance): one kernel per kind, one thread per output element, inner reductions in the CPU
order, operands in a constant buffer W and an activation arena A addressed like the CPU `StepMemory`. Steps larger than
one dispatch run as several dispatches with a base index. Check: `|gpu - cpu| <= 1e-4 + 1e-3 |cpu|`
(`tests/render/compute_gpu_neural_fixture.h`); measured on lavapipe and llvmpipe: max error 4.8e-7. The integer path for
the deterministic mode (`neural.int_gemm`, `neural.quantize`, BitExact) uses the same bodies: int32 accumulation and
fixed-point requantize, GPU output compared bit for bit (lavapipe, llvmpipe: identical, also with split dispatch). Planning and ONNX parsing are control / I/O code
outside the rule. Details: `docs/neural.md`.

## Cave density and mesh

`engine/render/TerraWeaveCavernsGpuMesh.h` (`GpuCaveMesh`), twins of `engine/world/TerraWeaveCavernsMesh.h`.

- `field` (points) and `gridValues` (chunk lattice): `caveFieldCmUnchecked`, bit-identical. Every hash, floor division,
  Q16 capsule projection and truncating division runs in int64 on `uvec2`. These values are the signed-centimetre
  authority (docs/agents/caverns.md).
- Field cost: values that provably fit 32 bits take int32 paths (hash % 1000 from the halves with 2^32 % 1000 = 296,
  the jitter, floor division of in-range coordinates, the Q16 capsule projection as a 16-step division because the
  quotient is below 65536, the final division by 2r once the clamp cases are out); anything else falls back to the
  int64 emulation, so the result is the CPU's for every input (the point check covers x / z beyond int32). A cell's
  three coordinate mixes are shared by its five salted hashes. Before, one evaluation ran a few hundred 64-iteration
  int64 divisions.
- Mesh, bit-identical to `generateCaveMesh` (vertices, normals, culling, order):
  `countTriangles` (per cube) and `edgeMasks` (per lattice node: which of the 7 tetrahedron edge directions +x, +y,
  +z, +x+y, +x+z, +y+z, +x+y+z change sign) -> CPU `gpuCavePrefix` and `gpuCaveEdgeTable` (edge vertex offsets per
  node, list of crossing edges) -> `edgeVertices`, one thread per crossing edge: the exact rational crossing rounded
  half away from zero, a tie flag (exact x.5) and the integer field gradient at +-spacing/2 (six field evaluations)
  -> `emitTriangles`, one thread per cube, no field evaluation: the CPU's classification, order and orientation as
  references to edge vertices (with the mesher's argument order) -> `gpuCaveCompact` on the CPU: the normal from the
  integer gradient with the CPU's double formula (`caveMeshVertex`), the zero-area cull (`caveFacetDegenerate`), and
  tie vertices recomputed by `caveEdgeVertex` in the mesher's order, because there the CPU's double `llround` decides.
  These three helpers are the CPU mesher's own code, shared since 4.1.0.
- Mobile: `gridValues(first, count)` and `edgeVertices(first, count)` take windows so a chunk can span several
  submissions; recommended `kGridPassSamples` 8,192 and `kEdgePassVertices` 2,048. Per-thread work is one field
  evaluation per sample and six per edge vertex. The 4.0 kernels (one emit thread for up to 12 triangles x 18 field
  evaluations) lost the device on Adreno 610 (KGSL timestamp timeout), so 4.0 meshes caves on the CPU there.
- Measured on lavapipe: the cave fixture (7 chunks up to 32^3 plus a one-dispatch 32^3) went from 102 s to 4.5 s;
  every sample, vertex and normal identical; 8,534 tie vertices finished on the CPU. llvmpipe GLES: same.

## Lightmap baker

`engine/bake/GpuBaker.h` (`GpuLightBaker`, `bakeLightingGpu`), GPU path of `engine/bake/Baker.cpp`.
`GPU-TWIN: exempt — baked output, not sim state; tolerance-verified`: the baker is a float Monte Carlo path tracer and
a fixed-point rewrite was declined (2026-12-12). Only the per-texel integration (hemisphere paths, bounces, sun and
light shadow rays, sun mask, AO, directional moments) runs on the GPU; `bakeLightingWith` keeps the rest on the CPU.
Same PCG32 streams keyed per texel and the same R2 pattern; traversal uses an object-median
`spatial::FloatBoxHierarchy`, so a grazing ray can hit another triangle and that path diverges.

- Check: decoded RGBM PSNR >= 40 dB, mean abs <= 0.5 % of peak, sun mask mean abs <= 1/255, over three cases
  (shadowmask; subtractive + directional + denoise; AO with 3 bounces) on a scene with an alpha-tested card,
  vertex colours, an emissive cube, sun, sky, point and spot lights.
- Measured on lavapipe and llvmpipe: worst 47.1 dB, mean abs <= 0.15 % of peak, mask <= 0.15/255. Scaling the
  indirect term by 0.7 fails the check.
- Tests: `bake_gpu_vulkan`, `bake_gpu_gles`, `bake_gpu_metal` (link `aiverse_bake`).

## SpectraFX particle evolution

`engine/fx/SpectraFxGpuEvolution.h` (catalog id `fx.particle_evolution`, Tolerance) runs one kernel body
(`AIVERSE_SPFX_EVOLUTION_BODY` in `engine/fx/SpectraFxComputeShaders.h`) on Metal, Vulkan and OpenGL ES 3.1; the CPU
reference is `spectraFxEvolveParticle` (`engine/fx/SpectraFxEvolutionKernel.h`), the same function the CPU twin mode
runs. Metal writes the RGBA32F position texture directly, Vulkan through its rgba32f storage image, GLES into a storage
buffer that is copied into the same texture (`copyStorageBufferToTexture2D`; portable GLES compute has no RGBA32F image
writes). Presentation-only float work, so no fixed point: the twin fixture in `compute_gpu_vulkan`, `compute_gpu_gles`
and `compute_gpu_metal` integrates 3000 particles (not a multiple of 64; dormant, nearly expired and bouncing ones) for
90 steps and allows 2e-3 + 2e-4·|x| per component (GPU compilers may fuse multiply-adds), at most 0.5% boundary
outliers and 0.5% differing ground-hit flags. Measured on lavapipe and llvmpipe: max error 0, no outliers. Vulkan and
GLES stay opt-in in `chooseSpectraFxBackend` (explicit GPU preference); Auto keeps the CPU twin there.

## Cloth

`engine/cloth/ClothGpu.h` (`GpuSolver`) runs one kernel body (`engine/cloth/ClothComputeShaders.h`) on Metal, Vulkan
and GLES 3.1: 7 storage buffers + uniform slot 8; render positions are copied from a buffer into the RGBA32F texture
(`copyStorageBufferToTexture2D`, added to the GLES backend). Tests `cloth_gpu_parity_vulkan`, `cloth_gpu_parity_gles`,
`cloth_gpu_parity_metal` compare it with the CPU solver run in the same colour order (tolerance: max 5 mm, RMS 0.5 mm
per particle; measured worst 1.4 mm on lavapipe / llvmpipe; cloth is presentation-only float simulation) and check
GPU sleep. Details: docs/cloth.md.

## Video color conversion

`engine/video/GpuVideoColor.h` (`GpuVideoColor`), twins of `engine/video/VideoColor.h` for REEL video
(docs/video.md): `video.yuv_to_rgb` (NV12 or I420 to RGBA8, BT.601 / BT.709, limited or full range) and
`video.rgb_to_nv12` (RGBA8 to NV12 for encoders, 2x2 chroma average). Both sides use the same integer arithmetic
(coefficients in 1/16384, round half up, clamp), so the check is BitExact. One thread per output pixel or per output
word of four samples; frames larger than one dispatch are sliced. Measured on lavapipe: bit-identical for four color
spaces, odd sizes with padded strides and a 2688x1600 frame (tests/render/compute_gpu_video_fixture.h). The container,
the media clock and the built-in Motion-JPEG/PCM codec are exempt (`video.container`, `video.media_clock`,
`video.builtin_codec`): control and I/O, and the platform hardware codecs do the production compression. Stage V3
adds three exempt rows: `video.codec_config` (avcC/hvcC/SPS/AAC config parsing, control), `video.platform_codecs`
(system decoder calls and the plane copies out of their buffers, I/O) and `video.camera_capture` (camera device
I/O and plane copies); colour conversion of their frames still runs through the twins above. Stage V4 adds the twin
`video.rgba_halve` (RGBA8 to half size, 2x2 box per channel `(a+b+c+d+2)>>2`, edge repeat for odd sizes; BitExact,
same fixture) used by clip recording to fit large frames, and the exempt row `video.clip_recorder` (queueing, timing,
encoder calls and muxing).

## Speech synthesis

`engine/audio/speech/GpuSpeechRender.h` (`GpuSpeechRender`), twin of `renderSample` in `engine/audio/speech/Speech.h`
(VOCE, catalog `audio.speech_render`, Tolerance: max abs error 2e-3 and PSNR >= 70 dB per line). One invocation per
output sample reads the control track (per-frame phase and linear F0, harmonic amplitudes, noise kernels); the noise
hash is integer and identical, the harmonic phase is computed in cycles and wrapped per harmonic. Measured on lavapipe
over seven presets: max error 5.3e-6, min PSNR 129 dB. The text front end (`audio.speech_text`) and the control track
build (`audio.speech_controls`, one sequential pass per 2.9 ms frame) are exempt: control path, well under a millisecond
per line. Neural voices (`audio.speech_neural`, `engine/audio/speech/NeuralVoice.h`) are exempt too: the network runs
on SYNAPSE, whose operators carry their own GPU twins (`neural.*`); the file only maps symbols to ids and durations to
phone times. Fixture: `tests/render/compute_gpu_speech_fixture.h`.

## Audio generation

`engine/audio/gen/GpuNoteRender.h` (`audio.note_render`, `Tolerance`) renders a generated score on the GPU from one
kernel body: every output frame is a closed-form sum of the notes whose span covers it (analytic phase, ADSR,
pitch drop, vibrato, partials, integer-hash noise), with notes bucketed per 256 frames (CSR), so frames are
independent. The CPU reference is `renderScore` in `engine/audio/gen/NoteRender.h`; both share
`NoteRenderMath.h`. Bound: max error 2e-3, PSNR 70 dB per stem (presentation output). Measured on lavapipe: worst
4.48e-4, 105.3 dB (`runAudioNotes` in the compute GPU fixture). Exempt, with the reason at the CPU entry point:
`audio.effect_describe` (word matching, a few hundred bytes of control data), `audio.effect_synth`
(`engine/audio/Synth.h`: short sequential IIR/delay layers rendered once at load) and `audio.spatial_mix`
(`engine/audio/AudioMixer.h`: real-time per-voice recursive filters on the audio thread, latency-bound).

The 5.0 browser fixtures also test a six-second, non-integral pitch with 32,767-frame chunks.
To keep the base phase stable late in a note, the host rounds the frequency divided by
the sample rate to an unsigned increment in units of 2^-32 turns. Both implementations
multiply by the local frame number modulo 2^32 before converting the phase to float.
No previous sample or dispatch state is required. The maximum pitch rounding error is
sampleRate / 2^33 Hz. Pitch drop and vibrato remain floating-point adjustments.
The final word of the existing 32-byte GPU note carries the increment. Regenerate
the WGSL pack for the new kernel. Old scores still load, but generated waveforms
may differ from earlier versions. Stored recordings are unaffected.

The 112-byte instrument record still contains three parameter vectors followed by
four vectors of harmonic amplitudes. Select a named vector first, then its lane.
On a physical GLES device a dynamic array index inside a struct function parameter
returned silent tones even though the same kernel produced the correct noise.
The comparison rejects non-finite samples before computing error or PSNR.

## Volumetric liquids (LIQUA)

`engine/fluid/GpuLiqua.h` (`GpuLiquaSolver`) is the twin of one substep of the Position Based Fluids solver in
`engine/fluid/Liqua.h` (catalog id `fluid.liqua_substep`). Kernels are written once over the mode-generic scalar of
`engine/compute/GpuReal.h` (`RT`, `rAdd`, `rMul`, `rDiv`, `rSqrt`, `R3`), which is a Fixed `uvec2` in the
deterministic mode and `float` in the float mode. Neighbour lists come from SPATIUM's `GpuNeighborGrid` on the same
quantised points as the CPU's `gpuNeighborReference`.

- Deterministic mode: positions, velocities and body impulses bit for bit after every substep (fixture: 504
  particles, 40 substeps, dam break plus a side jet, an SDF bowl, a moving sphere and a tilted box).
- Float mode (CPU double, GPU float): one substep within 1e-4 kernel units of position and 1e-2 kernel units/s of
  velocity (measured 8e-7 / 1e-4 on lavapipe and llvmpipe). Switch CPU/GPU only at a safe point in this mode.

In games the substeps of live volumes run through `fluid::LiquaGpuStepper` (`engine/fluid/LiquaGpuStep.h`) when the
host's compute policy picks the GPU (call-site table above).

Tests: the LIQUA case of `compute_gpu_vulkan`, `compute_gpu_gles`, `compute_gpu_metal` (twin substeps plus the live
stepper path).
