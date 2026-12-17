# Virtual shadow measurements on the 5.0 candidate

Verification branch `codex/50-vsm-owner-audit`. Reports committed at
`f86f238a471b6471fe0f7df151f1f338d91a21bc`. The clean test commit
`d38873a0da3ee63264659476a709da3c84a4bdd0` differs from the native
candidate `6f68ffd7d4d8fb3865b80a0326f1ef39665cfd6a` only in Studio
verification records. The checks use the Mac Debug configuration, x86_64,
STRATA enabled. The native build is shared read-only. No change to engine
code, test limits, allocation policy or publication.

## Checks

- [Controls](../evidence/vsm-50-integrated-dec17-controls.json) includes
  six solar-shadow contracts, STRATA portable, Luma direct reference,
  GPU timing router, 35 QualityGovernor checks, native Studio validation
  and document tests, 10 Lighting schema cases, the actual lighting skill
  example, layer check and both catalogs.
- [Metal](../evidence/vsm-50-integrated-dec17-metal.json) exercised the real
  depth page edge probe and Renderer3D caster fixture. The atlas
  took 1.64 s and the caster regression 121.98 s, within the original
  90 and 180 s limits. Neither reported a skip.
- [MCP](../evidence/vsm-50-integrated-dec17-mcp.json) covered the 729-tool
  registry, 36 families and both isolated maps with undo, redo, save and
  reopen. An initial preflight stopped before launching MCP after the
  configured checkout acquired five MARKUP files. The retry checked their
  exact names, all 70 link inputs and the executable SHA-256 against the
  value recorded before those changes. The executable was unchanged.
- The previous [Studio check](virtual-sun-shadow-maps-50-studio.md)
  remains a panel test on the aligned Studio overlay. Its scope is unchanged.

## Matched receiver workload

[Recorded command](../evidence/vsm-50-integrated-dec17-profile.json) and
[raw measurements](../evidence/vsm-50-integrated-dec17-profile.log.txt).
Run with `B` pointing to the matching CMake build, `P` an isolated
scratch directory, `TARGET` the candidate SHA, `LOG` its build log
and `GATE` the log of the preceding completed test suite. For the controls
set `D` to scratch storage and `GOVERNOR_LOG` to the aiverse_tests build log.

The diagnostic reuses the real Metal fixture and the synthetic two-instance
cooked planar chart from `tests/render/sun_vsm_renderer_casters_gpu.cpp`.
A primary view publishes the atlas. The same renderer borrows it for a
second view with the same projection, target, 128×128 extent, light,
512-pixel conventional map, high shadows, fixed sampling seed and HDR.
A limit of two packets allows both instances to use the same path. The
original capacity-one fallback test runs separately without modification.

After stabilization and four warm-up rounds, each of 24 rounds rotated all
four modes. The timed interval covers secondary view submission through
pass completion. CPU values include scope setup and close. Metal timestamps
come from GpuScopeTimingRouter. Memory enumeration, CPU detachment, fence
drain, image readback and deallocation after retirement are outside this
interval. All measured views required admission, matched casters, zero
additional atlas writes, no pipeline fallback, no failed checked draws and
no unexpected passes. Every retained packet and record had to retire after
the GPU fence. The harness rejected invalid GPU timestamps.

| Secondary view | CPU median / p95 ms | GPU median / p95 ms | Camera / shadow triangles | Packets / records | C++ calls / requested bytes |
|---|---:|---:|---:|---:|---:|
| Original | 0.200 / 0.236 | 0.069 / 0.462 | 8 / 8 | 0 / 0 | 8 / 292 |
| Exact | 0.338 / 0.370 | 0.116 / 0.444 | 8 / 8 | 2 / 16 | 42 / 6682 |
| Coarse conventional | 0.333 / 0.721 | 0.113 / 0.426 | 4 / 8 | 2 / 14 | 49 / 6146 |
| Coarse directional | 0.336 / 0.473 | 0.093 / 0.281 | 4 / 8 | 2 / 14 | 49 / 6146 |

Both coarse modes halved camera triangles and kept the shadow geometry.
The final RGBA8 reads of the nonuniform synthetic chart were byte-identical.
The coarse medians stayed within 2% of exact on CPU, below the 10% gain
required by the diagnostic cost policy on the larger of CPU and GPU time.
For three non-overlapping groups of eight rounds, the gain versus exact
on that metric was −3.42%, −6.57% and 7.71% for coarse conventional, and
−2.95%, −9.01% and 13.65% for coarse directional. Neither cleared 10% in
three consecutive groups. Original geometry had the lowest median CPU time
in all groups on this tiny chart. No independent quality approval was
supplied. No policy change is justified.

The atlas held 33 resident pages within the 1024-page, 64 MiB depth pool.
The primary job cap was 32. The two-packet limit was respected with at most
16 of 65,536 logical records. Renderer3D reported 1,574,032 known texture
bytes and 2,441,264 known buffer bytes. These owner counters and the depth
pool estimate have distinct scopes. They do not measure total VRAM.

## Source-count stress

Two additional workloads used eight measurements each after warm-up.
GPU values use GpuTimingRouter for the entire offscreen command buffer.
CPU values measure encoding before submission, excluding initialization
and waiting for completion. The legacy and Luma jobs exercise different
render paths and have different resolutions.

- Legacy used a 32×32 grid of 1024 spot lights. The 256×256 map encoded all
  1024 quads with 16 virtual draws under a 16-face budget. Median CPU
  encoding took 25.661 ms and GPU time was 0.297 ms. Median ordinary C++
  allocations were 1168 calls requesting 1,425,492 bytes per measured frame.
  LightSystem reported 3,883,012 known bytes. The high CPU and allocation
  costs warrant profiling in a release build.
- Luma used 4096 overlapping spot lights with one selected virtual face
  and a deliberately distinct BVH fallback in the existing 8×8 hybrid
  probe. Each exact dispatch reported 262,144 evaluations, 36 map hits,
  28 misses and 262,080 ray-only evaluations. The 262,108 actual rays
  accounted for every miss and ray-only evaluation. Median CPU time was
  7.309 ms and GPU time 9.126 ms. The sidecar measured 131,536 bytes.
  Median C++ allocations were 15 calls requesting 526,704 bytes. This
  diagnostic stresses fallback routing without an image parity claim.

## Limits and next step

Operator new counters cover ordinary C++ new and new[] calls on the
submission thread. Requested byte counts exclude allocator overhead, C
allocations, aligned allocation, worker threads and GPU allocations. The
probe instruments the executable only. No replacement is linked into the
product. Debug timings while other CPU work was in progress do not establish
release frame rates. Validate independent scenes, the checked GameClient
LENS host, visual quality and production budgets before enabling automatic
mode changes. Verify the remaining device matrix and publishing evidence
separately. No CI, mobile or site work was performed here.
