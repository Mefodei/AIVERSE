# Compact STRATA scene pressure on Metal

Code dba19976ab6db9ac425c6681a5e7ab571806ecb6 on codex/strata-budget-510
from 16a91f03b481ae200ec13ceb3d7c1fbc4f826fca. The [report](../evidence/strata-budget-510.json)
and [log](../evidence/strata-budget-510.log.txt) cover the Release x86_64
runner on Apple M3 Ultra. No runtime changes. Other CPU tests ran on
the machine. The numbers characterize the tested configuration.

Configure a separate Release tree in $B/mac with tests and
AIVERSE_STRATA_METAL_GPU_TESTS enabled. Build aiverse_strata_metal_mesh_pages,
aiverse_strata_disk_pages_tests and aiverse_strata_index_residency_tests.
Set TMPDIR to a dedicated scratch directory on the build volume.
Run the command below without the Metal debug layer for timing.

```sh
python3.12 -B tests/render/strata_metal_orbit.py "$B/mac/aiverse_strata_metal_mesh_pages"
```

The Python driver checks the demo GLB digest and launches the optional
path in tests/render/strata_metal_mesh_pages.mm three times.
tests/render/strata_metal_orbit.inc loads the original sculpt using the
engine GLB importer. The initial unmodified per-corner attributes yielded
369 pinned roots and no refinement. A 512 KiB allocation could not stage
them. The final depth and coverage pass shares only identical positions
and retains the original triangle winding. A single sculpture fit below
the smallest scene budget. The measured scene bakes nine copies into one
rigid source, with 69,624 triangles and 34,812 vertices across 1,308 nodes
including 14 pinned roots. The compact archive occupies 1,553,814 bytes.
An overlapping Ninja attempt during setup was interrupted. The isolated
target rebuild completed before measurement.

SceneStaging, DiskIndexPages and PortableSource drive both passes. Each
orbit has 240 serialized frames at 960×540 with four near/far cycles,
a 0.65 pixel error threshold and the same 8 MiB index arena. Timings
include demand collection, residency, selection, indexed Metal drawing
and waiting for frame completion. They exclude import and archive setup.
Every twentieth frame additionally checks nonempty, non-full coverage
via GPU readback. This is a geometry pass without material shading, not
an end-to-end client frame or a peak process memory measurement.

| Vertex cap | Peak live VB bytes | Peak live IB bytes | Evictions | p50 ms | p95 ms | Maximum ms |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 8 MiB | 6,988,500 | 1,433,232 | 2,332–2,336 | 8.425–8.454 | 9.457–9.637 | 24.202 |
| 1 MiB | 1,044,540 | 215,580 | 246 | 8.441–8.489 | 9.623–9.865 | 19.031 |

At 1 MiB the renderer deferred 91,868–91,872 requests per orbit and
submitted about 3.04 million triangles compared with 10.15 million at
8 MiB. The smaller cap reduces detail. No failed transfers, disk failures
or budget overruns occurred over 1,440 frames. All 72 sampled images
passed coverage checks. These are not visual quality equivalence checks.

Three CTests passed with MTL_DEBUG_LAYER=1, including the original
64-frame compact raster comparison. Native Vulkan hardware, Studio
visual acceptance and publication remain separate. The previous Studio
and MCP reports remain historical evidence. Run Mac quick on integration.

The readiness audit on 1e91fc3a3e454716c06bad03f8c6bea068107c6d
flagged a post-test edit to docs/agents/strata.md. Retained the original
stage 5 note exactly as tested. This handoff supersedes that stage's
pending orbit note for the physical Metal geometry pass.

## Android hardware follow-up

Code 6485de6c8f13425b6ca8ba9a9fb014f1665cdc2d from 965b90e9dd on
codex/strata-budget-510 adds tests/render/strata_android_orbit.cpp,
.cmake and .py, and shares the gallery through strata_metal_orbit.inc.
[Dual-device report](../evidence/strata-dual-510.json) and
[log](../evidence/strata-dual-510.log.txt). No runtime changes.

Use a separate NDK 27 Release build at $A with Ninja, arm64-v8a,
android-28, static libc++, AIVERSE_VULKAN and AIVERSE_ZSTD_ENCODER on,
AIVERSE_BUILD_TESTS, AIVERSE_BUILD_CLIENT, AIVERSE_FETCH_TEMPLATES and
AIVERSE_SPIRV_OPT off. Supply the NDK Android CMake toolchain, configure
CMAKE_PROJECT_TOP_LEVEL_INCLUDES to tests/render/strata_android_orbit.cmake
and use compiler prefix maps for source, build and toolchain directories.
Build only aiverse_strata_android_orbit. Run the Python driver with that
binary as its only argument after checking the device and artifact.

On Android API 35 the USB runner used a fresh temporary directory, streamed
only a stripped test binary and the pinned GLB, and confirmed removal on
exit. No app installation, display or settings change. The RHI required a
physical integrated or discrete Vulkan GPU. Software and virtual devices
fail the test. The root check compared all 16 decoded vertex payloads and
rebased indices against synchronous GPU buffer readback. The renderer
then completed 480 frames with 24 sampled color readbacks and no disk or
upload errors. The recorded 1 MiB run reached 1,043,280 live vertex bytes,
252 evictions and p95 10.126 ms. At 8 MiB the peak was 6,910,080 bytes,
2,196 evictions and p95 28.098 ms. Shader optimization was disabled.
This validates the device path, not production mobile timing.

The Metal rerun passed the original three CTests and another 1,440 frames
with 72 sampled readbacks. Android and Mac independently cooked the
same source into 1,307 and 1,308 nodes respectively. There is no assertion
of identical cross-platform LOD or pixel output. Each root check uses
its own decoded archive as the reference. Studio and publication remain
separate. Run full Mac quick on the integration tree.
