# SPATIUM, SIMD and PR 645 integration verification

Branch `codex/spatium-simd-verify-50`. Stage
`89c7ecbeb1382bd66fd4ab376fc270a8cd272c50` records tests at
`8c8501ec51d3ec22a960dc60dbb82c9e8ff29676`. The branch advanced
through `b65f633f9d` to the integrated PR 645. Its only code delta is
`engine/spatial/SpatialSimd.h`. The candidate matches that file in
`c9b5cb364f`. The prior SPATIUM and active SIMD reports were stale.
The active SIMD report had already advanced from simd-sphere-arm64-50
to simd-sphere-643. Older reports remain historical evidence.

Updated the manifests in `docs/features/` for
`spatium-adaptive-queries`, `simd-hot-loops` and
`simd-avx2-msvc-transition`. No source, policy, threshold, feed or
roadmap edits. Ran the checks below on the clean integrated checkout,
with one compiler process per local test and isolated output directories.
Full commands appear in each JSON report and results in its matching
.log.txt file. No CI, external publication or full build.

## SPATIUM

`python3.12 -B tools/agents/evidence.py --id spatium-acceptance-50-645 -- bash -ec …`
wrote `docs/evidence/spatium-acceptance-50-645.json`.
All nine CPU fixtures, six contraction comparisons and the production
SpatialHash archive check passed. The warmed bounds workload ran 32
iterations of 65536 bounds with checksum 794624 and zero ordinary
new/new[] calls. The archived 48 timing rows are historical.

Built Metal, Vulkan and GLES executables from the current sources.
Metal ran the offscreen fixture for stages 47, 48 and 49 separately.
Android used the NDK API 26 arm64 compiler, C++20, float mode,
-O2 -DNDEBUG, the existing SPATIUM Vulkan and GLES fixtures,
CubeSphere, FixedMath and Fixed. The Vulkan command-line entry used
`-DaiverseMain=main` only for the test translation unit. Verified
the cached compiler-library sources against `42f3b4af2c`. Both
Android binaries were inspected for local paths and hashed before
staging. On a Galaxy A05s, the six runs set
`AIVERSE_SPATIUM_GPU_ONLY` to 47, 48 and 49 in turn, with the
Vulkan disk cache off. Each backend passed 3 + 2 + 2 bit-exact checks.
Reverified the staged SHA-256 values before removing only those two
binaries and the empty test directory. No APK, capture or screen action.
The formal report reruns Metal, checks the local Android binary hashes
and verifies the rows recorded from those physical Android runs.

## SIMD and AVX2

`python3.12 -B tools/agents/evidence.py --id simd-sphere-645 -- bash -ec …`
wrote `docs/evidence/simd-sphere-645.json`. MinGW compiled Session.cpp
and accepted the Windows-first navigation fixture. AppleClang and
Emscripten 6.0.13 passed native and WASM checks. Navigation parity
covered 1800 NEON, 1800 SIMD128 and 1200 scalar WASM runs. SPATIUM
migration, matrix alignment and the catalog checks passed.

`python3.12 -B tools/agents/evidence.py --id simd-avx2-masks-645 -- bash -ec …`
wrote `docs/evidence/simd-avx2-masks-645.json`. The report embeds
the regression harness. It enumerates all 256 rejection masks crossed
with all 256 invalid masks for AABB and frusta with one to six planes.
Each public path used 15 bounds to exercise tails, the invalid count,
conservative visibility, retained prefix and append order. Scalar,
SSE2, NEON and WASM SIMD128 passed. An isolated translated x86_64
process with AVX2 advertised by CPUID invoked step8Avx2 directly.
The ordinary public Auto choice remained SSE2. Both the old and new
kernels passed 458752 mask cases each. No dispatcher change.

AppleClang and MinGW emitted three movemasks and one return with
no YMM access or branch from vzeroupper to that return. The exploratory
assembly reader initially recognized only Mach-O function endings.
The recorded reader also recognizes MinGW SEH function endings.

Compared `b65f633f9d` against the integrated header with identical
AppleClang x86_64 flags, 65536 bounds, preallocated output and a
scalar check for each sorted list. Three sets per version with
three warmups and fifteen measurements per set gave these medians
of medians under Rosetta, in microseconds.

| Query | Before | After |
| --- | ---: | ---: |
| AABB | 376.708 | 349.292 |
| Six planes | 1092.000 | 947.833 |

These timings are local diagnostics. The MSVC figures remain an
author report in the original handoff. No MSVC timing claim here.

## Remaining checks

Partial compliance passed for all three manifests. Strict compliance
returned 1 with two open platform dimensions and the corresponding
dependency-readiness diagnostics. SIMD hot loops has no remaining
strict error. Next verify the integrated release under MSVC on a real
AVX2 host, including the exit sequence and comparative benchmark, and
repeat the SPATIUM boundary cases under Linux ARM64 GCC. No additional
approval of the merged-tree Mac gate is implied.
