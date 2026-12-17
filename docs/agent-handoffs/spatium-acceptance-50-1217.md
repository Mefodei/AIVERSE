# SPATIUM release verification, 2026-12-17

The local branch `codex/spatium-acceptance-50-1217` starts at
`2a6189b5203e6234e02f8a9a416e73398c946109`, including main
`78c8b66094` and the View rounding fix from #637. That PR carries the
existing SPATIUM manifest. Open #618, #636 and #565 touch related topics
but do not own this manifest. There were no later local edits to it.
The existing roadmap acceptance item is `ecs/accept-spatium-adaptive-queries`.
No engine, site, test source, integration policy or threshold changed.

Acceptance commit `3277c39fce59ca315b9a5f78b47c7fc21115eeb5` updates
`docs/features/spatium-adaptive-queries.json` and the associated evidence.

## Plan and evidence

Verify the View and SPATIUM comparisons without changing the boundary
reference. Test the public query facade, save adapter, headless behavior,
performance and the remaining physical device cases for stages 47–49.
Audit dependencies, both spatial skills and the existing reports.
Keep hosted Linux ARM64 open until the combined candidate is tested.

[Commands and SHA](../evidence/spatium-acceptance-50-1217.json) and
[results](../evidence/spatium-acceptance-50-1217.log.txt) cover the clean
base. The first attempt to record them stopped at a shell heredoc boundary.
The corrected recording ran the checks on the same clean sources.

## CPU, ownership and compatibility

- AppleClang ARM64 compiled the unchanged View boundary sweep,
  `spatium_migration.cpp` and `spatial_query_simd_tests.cpp` at
  `-O3 -DNDEBUG`, with FP contraction both on and off. Both modes
  passed 2,025 integer queries, 51,005 plane comparisons, 40,104 SIMD
  comparisons with NEON, and the original box and sphere expectations.
  View retains its own evaluation order. The shared support point and
  SPATIUM's strict and conservative predicates keep their separate roles.
- Eight focused standalone CPU executables were reused only after checking
  the compiler dependency lists, source contents and modification times.
  The script recompiles if necessary. The cases exercise the adaptive
  integer index, ordered dense buckets, packet, motion, sweep and PVS
  queries, performance policy, GPU packet oracle and stages 47–49.
  They run without a renderer or GUI.
- The temporary archive test includes `engine/game/Save.cpp` and uses
  the production `io(Archive&, SpatialHash&)` on the GameCore adapter
  in `engine/nav/MapGrid.h`. It compared the encoded stream to the
  ordered `cell, w, h, buckets, used` fields, restored a mutated copy,
  checked a fresh read and duplicate entity order, and rejected truncation.
  The PVS fixture separately checks word and byte round trips plus corrupt
  input. These checks cover SPATIUM-owned data, not a full game replay.
- The spatial include audit found zero removed include references.
  Layers, 166 library catalog entries, 342 skills and 27 intents, and
  the compute twin catalog passed. Both registered spatial guides point
  to the canonical native facade. The current View rounding contract is
  covered in `docs/spatium-migration.md`.
- There is no new authoring operation, panel, property, graph node or
  visible output to register or publish. All tested dispatch controls
  remain test inputs. Queries provide candidates to existing owners and
  never turn presentation visibility into authoritative gameplay state.

## Performance

The stock CPU presentation benchmark measured 32 queries for each of
two layouts and three scene sizes (1,024 to 65,536 bounds). One warm-up
and five measured batches per layout compared compact and flat results
to the same oracle. The log separates cold builds, batch times and
logical buffer sizes. Do not treat logical payload as peak memory.

A separate warm-loop probe covered 32 passes over 65,536 bounds, checking
the output indices against flags plus View box and sphere decisions.
The first probe had not cleared the caller-owned output vector between
append calls. The corrected probe keeps capacity, clears the vector and
checks order on every iteration. It counted zero ordinary C++ new/new[]
calls in this loop. This does not measure all allocator types or drivers.

The existing [physical prefilter report](../evidence/strata-gpus-50-618.json)
covers 48 stage-specific CPU and GPU medians on Metal and Vulkan at
`e73b49d6a9`. Its digest and successful exit were verified. This is
historical cost evidence. The owner kept the expensive optional path
disabled. There is no new production routing or general speedup claim.

## Native GPU stages 47–49

Metal, Android GLES and Android Vulkan each completed all seven
comparisons without skips. All matched bit for bit.

| Stage | Checked on each backend |
|---|---|
| 47 | R-tree, multilevel grid and exact times for 3,614 swept contacts |
| 48 | 34,512 cube-sphere directions and 4,587,503 cap hits with k-nearest parity |
| 49 | 57,742 geodesic directions and 20,000 directions through both shader helpers |

Metal ran the normal `tests/render/spatium_gpu_metal.mm` in an offscreen
layer with `AIVERSE_SPATIUM_GPU_ONLY` set to 47, 48 and 49 in turn.
The existing backend object was reused after verifying its 19 compiler
inputs against `72c2592143`. Android used the normal GLES and Vulkan
fixtures with arm64 NDK API 26, C++20, float mode, `-O2 -DNDEBUG`,
the current renderer sources and matching glslang and SPIRV-Tools.
For the offscreen Vulkan command-line host only, `aiverseMain` was
compiled as `main`. GLES used an 8 by 8 pbuffer. No APK, capture or
screen interaction was needed.

Only the two checked executables were staged on the authorized handset.
Each device SHA-256 matched the scanned local binary before execution
and again before removal. All six process exits were zero. The report
rechecks the recorded Android rows and local binary hashes. It reruns
the three live Metal selections and does not contact the handset again.

## Open verification

Keep `platforms` open for the hosted Linux ARM64 GCC run on the combined
candidate. Verify CTest `view_frustum_culling`, `spatium_migration` and
`simd_spatial_query` including the boundary references. No hosted CI or
full Mac quick run was performed here. The integrator owns the merged
Mac gate. The original reports and earlier stages remain historical
evidence. The new report is the only current verification for this
manifest. Recheck freshness if the integrated paths change.
