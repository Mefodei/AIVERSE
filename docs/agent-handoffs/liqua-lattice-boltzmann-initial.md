# LIQUA bounded lattice flow

## 2026-12-16 · F13 plan

Owner LIQUA. Continued claude/project-thread-tf8bqe at 457306395f993280b0993ccd8b1caa513bf919ba.
Merge bd7d163f7e23a93fabe6139b27aa7bd771fcee0e retained main's F12 Clang fix and Metal verification.
The merged tree matched 7801d63e4ed630f5ea8826b25b5687ffc54d5609 exactly.
The roadmap and manifest cover a local D3Q19 low-speed fluid on an entity, solid obstacle
bounce-back, numeric-mode-aware reference, GPU kernel and deterministic continuation.
The existing particle volumes, AETHER and NEREID remain independent. No new visual effects.
See docs/features/liqua-lattice-boltzmann.json for paths. Tests NOT RUN at planning.
Next implement conservative collision, parity and opt-in native registration.

## 2026-12-16 · F13 · claude/project-thread-tf8bqe

Plan 54977c5760f1e20df3237cb367c5d1fad741e91b. Implementation 763cc8683b9aedd3b3455a1e71cd0e9533fddfe5.
The manifest in `docs/features/liqua-lattice-boltzmann.json` lists paths.
Native `engine/fluid/LiquaLattice.h`, `LiquaLatticeEcs.h` and `GpuLiquaLattice.h`
implement an opt-in, bounded, low-speed D3Q19 pressure lattice. Stationary wall and
obstacle reflection. The system writes its own persistent component once per tick.
`apps/editor/core/LiquaOps.cpp` accepts read-only lattice probes through `liqua_preview`.

- Five CTests passed via `./run-tests.sh --no-build --build-dir "$D/mac" --filter "^(liqua_lattice|liqua_ecs|liqua_cpu|liqua_nereid|liqua_data)$"`.
  The recorded rerun excludes the unrelated long particle CPU test. See `docs/evidence/liqua-lattice-f13-mac.json` and `docs/evidence/liqua-lattice-f13-mac.log.txt`.
- Device fixture built separately via the existing `tests/render/compute_gpu_metal.mm`
  harness, selecting just `runLiquaLattice` with both scalars. No divergence for 24
  Fixed steps and 2.48455e-7 peak absolute population error for 6 float steps.
  Vulkan SPIR-V and GLES 3.1 syntax compiled for both scalar modes. Device runs pending.
- Rebuilt `LiquaOps.cpp` and linked a standalone MCP server against matching existing
  libraries. Registry and `tests/liqua_mcp.py` passed. No live Studio UI verification.
- Layer, numeric mode, ECS, twin catalog and skill audits passed. No quick gate or CI.

Next run the full GPU fixtures on Vulkan and GLES, verify Studio round trip and extend
the flow field to smoke transport. The host can supply a runner. No default automatic
device selection, interactive visualization or map object yet. Roadmap remains in progress.

### 2026-12-16 · F14 regression · ec7b40ac78cd7ba23f6b3438be84a2651773bbcf

Shared catalog, MCP preview, documentation and tests now also cover FLIP.
The F13 CTest, Metal, GLSL and MCP cases were rerun in `docs/evidence/liqua-flip-f14-mac.json`.
The original F13 report remains in history. Live Studio still pending.

### 2026-12-16 · F15 · fc69e5cc1f1884009ee8caa4b3433fe097b2decb

Native `apps/studio-native/tests/StudioLiquaTests.cpp` verified the Liquids panel
advertises read-only lattice preview and repeated real probes before and after
a map save/reopen, with stable results and unchanged revision. See `docs/evidence/liqua-studio-f15-mac.json`.
The full GUI and non-Metal device suites were not run.

### F16 plan · 2026-12-16

Start at 2a4f8f62d1397d9d982032f90a3256c12d029178. F15 native Studio passed.
Strict readiness still reports existing roadmap mismatches and incomplete
compute-gpu-twins checks. Add an optional passive smoke scalar transported by
the D3Q19 velocity, wall containment, conserved mass, persistence and device
parity. Leave AETHER gas ownership unchanged. No rendering. Tests pending.

### 2026-12-16 · F16 · claude/project-thread-tf8bqe

Plan 9aa4ccb2c7ac627fbb7a327fb1f3542ed59e4ba4. Implementation 5bf8b208d437c2a16ea4ea7763dda8eb431c4d25.
The paths are recorded in `docs/features/liqua-lattice-boltzmann.json`.
`engine/fluid/LiquaLattice.h` optionally advects and diffuses passive smoke with
directed face fluxes. No gas chemistry or rendering. `GpuLiquaLattice.h` has the
four-buffer tracer twin. The ECS v2 archive migrates v1 grids without a marker.

An initial compile hit a duplicate local test variable. Renaming the archive
writer fixed it. CPU checks verified smoke mass and a sealed partition for 97
steps, save/load, rewind and truncated input. The Metal fixture compared every
population and tracer value, bit-exact for 24 Fixed steps and below 2e-5 for
six float steps. Real StudioSession and MCP probes reported preserved mass.
The same narrow harnesses as F15 were rebuilt for the touched code. Commands
and results in `docs/evidence/liqua-smoke-f16-mac.json` and `docs/evidence/liqua-smoke-f16-mac.log.txt`. Five CTests passed. Vulkan and GLES shaders
compiled. The device suites, full GUI, CI and full Mac run were not run here.
Next validate non-Metal compute backends and platform budgets.

### 2026-12-16 · F17 regression · a5e9542ecf6138249137cd552f0c9e3e4a2af8ab

Shared catalog, Studio and MCP changes for APIC were tested alongside the
bounded lattice and passive smoke. See `docs/evidence/liqua-apic-f17-mac.json` for the latest joint report.
The solver remains an opt-in simulation and probe without a renderer.

### 2026-12-16 · F30 · cross-backend verification

Metal and browser WebGPU both verified the 105-cell D3Q19 smoke
case. The 24 Fixed steps were bit-exact and six float steps had maximum
error 2.49e-7 or less. The focused liqua_lattice CTest passed. This is
a bounded simulation check. Smoke rendering is outside the fixture.

On `claude/project-thread-tf8bqe` the final test tree was
0f6259213206b77ce80d189b7c8889188847e7ef. Evidence commit
73b40971df7089cf144f71e598fedcb4d81e8b8e. See the commands and logs in
`docs/evidence/liqua-{neighbors,optics,game,session}-f30.json` and
the F30 entries in `docs/agent-handoffs/liqua-mesh-surface.md`.
No format or API change in this verification. CI and full Mac quick
NOT RUN here. The integrator owns the merged-tree checks.
