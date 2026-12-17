# LIQUA FLIP/APIC · 5.0

## 2026-12-16 · F14 plan

Continue claude/project-thread-tf8bqe at 90f03708d692a3da29955dd45093a4b37f01e75d.
Bounded water in a closed box. Use the existing LiquaSolver particle store, persistence
and host hooks. Transfer to face velocities, project with atmospheric air and sealed
walls, and transfer velocity changes back to particles. Check divergence and GPU parity
for both scalars. No duplicate shallow-water owner. APIC and large scene scaling remain
later work. Tests NOT RUN. See docs/features/liqua-flip-apic.json for paths.

## 2026-12-16 · F14 · claude/project-thread-tf8bqe

Plan 66aac1a17de31527beeeb55c4430e8c1fa1b44b8. Implementation ec7b40ac78cd7ba23f6b3438be84a2651773bbcf.
The exact paths are in `docs/features/liqua-flip-apic.json`. In `engine/fluid/LiquaFlip.h`
the `flipSubstep` hook drives the existing persistent LiquaVolume. The MAC grid
is reconstructed every step. `GpuLiquaFlip.h` supplies stable gather, pressure and
particle update passes. `apps/editor/core/LiquaOps.cpp` uses `liquaRunWith` for the
existing volume preview and explicitly rejects unsupported FLIP inputs.

- CTest via `./run-tests.sh --no-build --build-dir "$D/mac" --filter "^(liqua_flip|liqua_lattice|liqua_ecs|liqua_nereid|liqua_data)$"`.
  Check `docs/evidence/liqua-flip-f14-mac.json` and `docs/evidence/liqua-flip-f14-mac.log.txt` for the recorded commands and results.
- Dam break with 288 water particles preserved count across 60 steps. First-step
  squared divergence sum fell from 3.84755 to 0.1366717 in Fixed and from
  3.849444 to 0.1365658 in FloatReal. Save/load continuation, invalid size
  checks and restoration on mid-batch refusal passed.
- Metal via the project compute harness selecting `runLiquaFlip` on both scalars.
  All positions and velocities matched exactly for 12 Fixed steps and within
  3.8e-7 absolute error for 4 float steps. GLSL for all three passes compiled to
  Vulkan SPIR-V and passed GLES 3.1 syntax in both modes. Device runs pending.
- Rebuilt the native operation and linked the MCP executable against matching
  prebuilt dependencies. Registry and `tests/liqua_mcp.py` passed. Skills,
  architecture, numeric modes and compute catalog passed. No live Studio UI,
  full Mac gate, CI or publishing here.

Follow-up: run the device suites and Studio. Add sorted particle bins before
raising limits, then affine APIC transfer and saved scene solver selection.
No APIC matrices, heat, SDF, open volumes or bodies supported by this FLIP path.
No automatic GPU runner. The existing PBF solver and map schema stay the default.

### F15 plan · 2026-12-16

Resynced main 5e16bb0805 in 5c1760faf06726f8dc265746e78298e06528a288.
No newer solver branch found. Persist the solver in maps and simulation saves,
keep legacy volumes on PBF and verify FLIP and lattice preview in a native
StudioSession workflow including undo, redo, save and reopen. Tests pending.

### F15 · 2026-12-16 · claude/project-thread-tf8bqe

Plan 0e75b23afd0b990254502faf2095a6a356813004. Implementation fc69e5cc1f1884009ee8caa4b3433fe097b2decb.
The paths are recorded in `docs/features/liqua-flip-apic.json`.
`engine/fluid/LiquaData.h` reads and writes `volume.solver`. `LiquaEcs.h` and
`LiquaInstall.h` register `liqua.volume` v4 and retain v1–3 PBF migration readers.
An authored FLIP batch with unsupported live state pauses and rolls back until
the host removes the incompatible input. An incompatible preview returns an error.
Old maps continue using PBF. The selection in a preview does not rewrite a map.

- `apps/studio-native/tests/StudioLiquaTests.cpp` executed in a real StudioSession
  compiled from this checkout. Linked selected translation units against the same
  compatible dependencies as the standalone MCP build. The separate CTest target
  `studio_liqua_session` was added. The full Studio application was not built.
  Verified schema, read-only lattice probe, validation, FLIP write and inspection,
  undo, redo, save, reopen, unchanged selection after preview override and hashes.
- `tests/liqua_mcp.py` verified the same solver selection and a fresh server after
  save. `liqua_flip` exercised v3 migration, v4 continuation, refused batch retry
  and scene selection. Five focused CTests, narrow Metal runs, GLSL compilation
  and static checks in `docs/evidence/liqua-studio-f15-mac.json`. Logs in `docs/evidence/liqua-studio-f15-mac.log.txt`.
- No web UI changes, visual capture, full Mac gate or CI. Device coverage for
  Vulkan and GLES still pending. APIC and GPU host scheduling remain separate.

### F17 plan · 2026-12-16

Add APIC as a selectable pressure-grid transfer. Preserve a full 3 by 3
velocity gradient on each particle, use trilinear MAC weights, reuse the
FLIP pressure solve and exercise serialization, CPU/GPU parity, history and
preview. Old volume saves and FLIP and PBF behavior must be retained.

### 2026-12-16 · F17 · claude/project-thread-tf8bqe

Plan b660b0e2eaa1e5c9b25a72583e1eddde8b3d768d. Implementation a5e9542ecf6138249137cd552f0c9e3e4a2af8ab.
The full list is in `docs/features/liqua-flip-apic.json`. `engine/fluid/Liqua.h`
keeps the optional matrix aligned with each APIC particle. `LiquaFlip.h` and
`GpuLiquaFlip.h` transfer a local affine field on staggered faces and reuse the
FLIP pressure solve. `LiquaEcs.h` and `LiquaInstall.h` migrate older saves to
v5. Maps, the native editor and MCP accept `solver: apic`.

- The first analytic test selected a wall particle with zero tangential derivative.
  The corrected fixture verifies both that wall condition and the nonzero interior
  derivative. Fixed and FloatReal both reproduced an interior face velocity of
  0.375. Matrix movement on removal and zero initialization on insertion passed.
- `./run-tests.sh --no-build --build-dir "$D/mac" --filter "^(liqua_cpu|liqua_flip|liqua_lattice|liqua_ecs|liqua_nereid|liqua_data)$"`
  passed all six tests. Checked v3/v4 migration, v5 APIC continuation and rollback.
- The narrow Metal compute fixtures compared all 15 APIC scalars per particle
  at every step. 288 particles, 12 Fixed steps bit-exact and four float steps
  within 2e-5. Vulkan SPIR-V and GLES 3.1 syntax compiled for all passes.
- The real native StudioSession fixture and standalone MCP executable tested
  saved APIC selection, history, reopen and preview overrides. Links reused
  matching prebuilt dependencies. Both Real mode compilations of the new CPU
  tests and the combined GPU fixture passed Clang -Wall -Wextra -Werror.
  Commands and aggregate verification in `docs/evidence/liqua-apic-f17-mac.json` and `docs/evidence/liqua-apic-f17-mac.log.txt`.

The previously observed repository-wide strict gate still requires reconciliation
of older roadmap and compute-gpu-twins records. No broad policy exception applied.
No full Mac gate, CI, GUI capture or non-Metal device execution in this checkout.
Next measure target devices and compare the required density of particles against
PBF on production scenes. The GPU runner remains opt-in. Sorted bins, open volumes,
moving bodies and thermal materials are outside this bounded implementation.

### 2026-12-16 · F30 · cross-backend verification

Metal and browser WebGPU both matched 288 particles over 12 Fixed
steps exactly for FLIP and APIC. Maximum errors over four float steps
were 3.80e-7 and 5.67e-7 or less on Metal, 4.75e-7 and 6.51e-7 or
less on WebGPU. The focused liqua_flip CTest passed. These comparisons
use the bounded solver. They do not measure production particle density.

On `claude/project-thread-tf8bqe` the final test tree was
0f6259213206b77ce80d189b7c8889188847e7ef. Evidence commit
73b40971df7089cf144f71e598fedcb4d81e8b8e. See the commands and logs in
`docs/evidence/liqua-{neighbors,optics,game,session}-f30.json` and
the F30 entries in `docs/agent-handoffs/liqua-mesh-surface.md`.
No format or API change in this verification. CI and full Mac quick
NOT RUN here. The integrator owns the merged-tree checks.
