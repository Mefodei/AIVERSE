# Ground cover on Metal, 5.0

The Mac x86_64 Debug client used the native sources at 4412f941cb7e3615a29ba7c3eb36533d44fe319f. The report at 436bba4ec1 was committed as d4b0f06005. The allocation probe uses the same sources. Neither probe changes the production implementation.

## Workload

The test copied River Valley, assigned a flat 64 by 48 heightfield and a grass layer, and used tests/modeling/stand.glb as a visible placement marker. The pilot scale was too small for a clear visual check. At scale 3 to 4 the enabled frame visibly shows markers, with none in the control. This measures the cost of scattering and submitting instances. It does not measure the Taiga fern materials or their overdraw.

Radius 30, chunk side 8, cover seed 909, 0.25 placements per cell, no shadow casting. Background Metal, 1280 by 760, audio disabled. Each run recorded 360 frames through PULSE. The order was off, on, on, off, off, on. Serials 115 through 354 had matching camera position, tick and LOD in all six runs and a valid GPU time in every sample. The table gives the median of the three run medians and the median of the three p95 values.

| Metric in ms | Off median | Off p95 | On median | On p95 |
| --- | ---: | ---: | ---: | ---: |
| Frame interval | 16.6656 | 17.6479 | 16.6848 | 17.1972 |
| Client frame body | 8.0774 | 9.2716 | 11.1297 | 12.4556 |
| Scene submission | 1.2030 | 1.3549 | 2.8831 | 3.1027 |
| GPU | 0.6140 | 0.8367 | 0.6578 | 0.9021 |

The body and GPU each fit a 60 Hz frame period on this machine. Their execution overlaps. The paced frame interval p95 exceeds one period in both variants. Median peak footprint measured by the operating system rose from 1052.99 to 1067.21 MiB. This is whole-process memory, including startup.

## Allocation check

The separate diagnostic client counts ordinary new and new[] on the calling thread from the start of active draw to just before eviction. The first compilation mixed headers from two worktrees and failed. The repeated build uses a single header tree, with the shared libraries from the same native revision. Five construction frames created up to six chunks each. Peak allocation was 389040 requested bytes. On 236 resident frames, 337 instances were submitted each frame with zero calls. The counter excludes aligned allocation, direct malloc, other threads and driver memory. Timings above use the uninstrumented binary.

See docs/evidence/release50-ground-cover-metal.json and docs/evidence/release50-ground-cover-alloc.json for the probes. The remaining platform and site checks are independent.
