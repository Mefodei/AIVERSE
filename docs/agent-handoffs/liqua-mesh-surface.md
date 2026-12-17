# LIQUA meshed surface

## F19 · plan · 2026-12-16
Branch claude/project-thread-tf8bqe at 3363bd11d4d14cfdd3bcfbf8a909afca459e58e2.
Implement opt-in anisotropic particle density and a bounded marching cubes
extractor. Compare CPU against Metal, validate Vulkan and GLES shaders.
Reuse render::MeshBuilder for mesh assembly. Keep existing splats until pass
integration is verified. Tests NOT RUN. See feature manifest for paths.

## F19 · 2026-12-16 · bounded mesh preview

Plan 1bad6a23e117d8040ea19a9cb085d4cc43a488e1.
Implementation 4f544f0cc1217a501560b3e6fcabb44cb9f81f96.
All paths in `docs/features/liqua-mesh-surface.json`. The two new native
headers are `engine/fluid/LiquaMesh.h` and `engine/fluid/GpuLiquaMesh.h`.
The velocity-dependent density kernel and marching cubes programs output
one shared vertex per crossed edge plus per-cell index lists. The table
is generated from outward-oriented cube faces. The mesh can be added to
the existing renderer via `LiquaMesh::append`. No simulation writeback.

- `tests/fluid/liqua_mesh_test.cpp` checked all 256 masks, rejected
  invalid budgets, verified one closed surface with outward normals and
  winding (350 vertices, 696 triangles, aspect 1.595), material selection
  and clearing after an empty frame. Standalone and CMake builds passed.
- `tests/render/compute_gpu_liqua_mesh_fixture.h` on Metal produced identical
  indices and 184 active vertices. Maximum sum of position and unit-normal
  errors 5.621e-6, below 2e-4. Two SPIR-V and two GLES 3.1 syntax checks
  passed. The combined fixture and CPU test compiled with strict warnings
  under both Real modes. No Vulkan or GLES device execution.
- `docs/evidence/liqua-mesh-f19-mac.json` ties seven CTests, narrow Metal
  fixtures, existing native StudioSession and MCP regressions and repository
  audits to this code commit. The shared catalog and fixture changed, so
  the FLIP/APIC, lattice and shallow-water manifests now use this run as
  their current report. Earlier stage evidence remains in history.

No Studio or MCP mesh setting, renderer pass changes, frame captures,
full Mac suite, CI or publication in this stage. Existing splats stay
the default. Next bin particles for large grids, integrate the device
buffers with scene submission and the water material, then verify colour,
depth, refraction, shadow and reflection passes on real devices.

## F20 · plan · Windows constexpr portability

Branch `claude/project-thread-tf8bqe` at
`8dc8e212b1404abc71fd94ae588134fe17670570` includes main `3835d6acd6`.
MSVC C2131 in `engine/fluid/LiquaMesh.h` on run 49693348833,
job 153072640209, commit `a161f04800`. Evaluate each of the 256 cases
independently, preserve the CPU and GPU table and check all rows against
the original output with a low Clang constexpr step budget and MinGW.
Internal portability correction only. Roadmap `liqua-mesh-surface`
remains in progress. No shader, compiler flag or public API changes.

## F20 · Windows constexpr portability

Plan `a92d3cbe336d81a301e05551d2851fa213095ed1`.
Implementation `4cda693e442d39b71536b48647b4e299fc9f6845`.
`engine/fluid/LiquaMesh.h` now evaluates each case independently before
assembling the unchanged array with an index sequence. No shader, project
flag or geometry changes. `tests/fluid/liqua_mesh_test.cpp` compares each
public table row with direct triangulation of the same mask.

Clang with `-fconstexpr-steps=10000` rejected the original initializer at
case 31. The original table compiled at the default budget provided 256
reference rows. Each row, including unused entries, was emitted as an
independent static assertion against the new table. Clang at 10000 steps
and MinGW x86_64 passed all 256 comparisons and the layout check in both
numeric modes. Both MinGW CPU test objects compiled. Both Mac CPU tests
passed with 350 vertices, 696 triangles, closed and aspect 1.595.
See `docs/evidence/liqua-mesh-f20-constexpr.json` and its log.
`docs/features/liqua-mesh-surface.json` remains partial.
No Windows execution, GPU rerun, full Mac gate or publication here.
Next rerun the failing MSVC job on the integration commit.

## F21 · plan · MSVC failure after F20

Branch `claude/project-thread-tf8bqe` at
`46e56c4689ea97f8ca282dfaf2cb1928fa310669` includes main `1bd874ccf6`.
MSVC run 49713610776 job 153139880268 failed on `5e741cf615` with C2131
at the first case. F20 addressed a Clang step limit but did not solve
the Windows failure. Remove required constant evaluation. Reuse a single
immutable function-local table for CPU and GPU uploads and verify the
full table with an independent F19 digest. Existing extraction algorithm,
GPU code, flags and in-progress roadmap status remain unchanged.

## F21 · one shared topology table

Plan `108ddc241b4f95331715ea193d0ca921b4616cd6`.
Implementation `8bd31fa32aeedec22edee46933b87c4244155ef6`.
`engine/fluid/LiquaMesh.h` initializes the immutable local static once
in `liquaMeshCases()`. CPU extraction takes the reference outside the
node loop. GPU upload already uses the same accessor. The generator no
longer requires constant evaluation and the F20 templates were removed.

`tests/fluid/liqua_mesh_test.cpp` uses FNV-1a 64 over the 256 rows in
mask order, including all 11 words per row in little-endian byte order.
The digest `0x1b98dd534e406d66` was generated separately from F19
`4f544f0cc1217a501560b3e6fcabb44cb9f81f96`. In both numeric modes a
two-translation-unit check with the GPU fixture saw one table address
and all 2816 values matched a direct dump of the original exactly.
Clang at 10000 constexpr steps ran both CPU tests, 350 vertices and
696 triangles, closed and aspect 1.595. MinGW compiled both CPU test
objects and checked the GPU fixture syntax in each mode.
See `docs/evidence/liqua-mesh-f21-portability.json` and its log.
`docs/features/liqua-mesh-surface.json` remains partial.
No Windows execution, GPU rerun, full Mac gate or publication here.
Next rerun the failing MSVC job on the integration commit.

## 2026-12-16 · F23 · scene plan

Branch claude/project-thread-tf8bqe. Merge 14cdcd33557ad1c698a8ea1954c4630c9b7603a1
includes origin/main 25a0faacfc5449aeab361aedf61a7bbc0989a699. Preserved
the acceptance mappings and the four LIQUA records in docs/agents/feature-policy.json,
regenerated docs/devlog/live/site.json with python3 tools/site/build.py feed.
The checkout was clean at d4d3580da5360dd9aade40b4afbfcc9f21044153.
Reuse F19 density and extraction on interpolated ECS particles, submit a
bounded indexed surface through View, keep the current renderer on refusal.
Test geometry and obtain a real Metal scene readback. No save or simulation
changes. Tests pending. Paths in docs/features/liqua-mesh-surface.json.

## 2026-12-16 · F23 · first implementation and catalog failure

Plan cc3416f0c9dd32ea1ac1f0a2d55501b888a51238. Code
dab520c0b0035ae56487d46af60d077e890229b3 on claude/project-thread-tf8bqe.
The twelve paths are in docs/features/liqua-mesh-surface.json. New
engine/fluid/GpuLiquaSurface.h owns render buffers and packs F19 output.
engine/view/game/GameLiquids.{h,cpp} opts in with AIVERSE_LIQUA_MESH=1
or the overload of liquidsFromWorld. One closed water volume, lit opaque
material, no new simulation state, unchanged maps/saves and splat fallback.
tests/fluid/liqua_surface_fixture.h checks the packed output. Before commit
aiverse_liqua_render_metal passed 228/364/228 triangles, exact indices and
max combined error 5.6209487e-6. Clang syntax passed for GameLiquids.cpp
and tests/fluid/liqua_game_view_test.cpp. glslangValidator -V and -S comp
passed for the packing program. A focused WebGPU build of runLiqua5 passed
Chrome Metal with no skips or missing shaders on the unchanged test pack.
The mesh extraction test is independent of native index-buffer usage.

python3 tools/compute/check_twin_catalog.py FAILED on the missing declaration
for the new buffer layout header. Next register the layout under existing
compute support, rerun the focused checks, then verify the actual client frame.
No CI, full Mac, Vulkan or GLES draw run. The roadmap stays in progress.

## 2026-12-16 · F23b · support registration and browser replay

Code f5cd229d9d3089d12e2cc8fad0916e5ef9d291a3, claude/project-thread-tf8bqe.
tools/compute/gpu_support_headers.json registers the render layout, with
docs/features/liqua-mesh-surface.json updated. No API or save change.
The catalog now passes with 211 algorithms and 40 support headers.
At dab520c0b0035ae56487d46af60d077e890229b3 the focused command
`./run-tests.sh --no-build --build-dir "$L/mac" --filter "^(liqua_mesh|liqua_render_metal)$"`
passed 2/2. All 256 cases, closed 350 vertices and 696 triangles.
Packed streams on Metal passed 228/364/228 real triangles and the
original water/mud/lava and occlusion checks. These are geometry and
splat tests. The client frame is a separate check.

docs/evidence/liqua-mesh-f23-compute.json and its .log.txt record the
repeat browser check, mesh test, catalog, skills and layers. Reproduction
uses an isolated build under $B. Emscripten 6.0.13, C++20, -O2 -DNDEBUG
-fno-fast-math -DAIVERSE_WITH_WEBGPU=1 -fexceptions --use-port=emdawnwebgpu
-sASYNCIFY=1 -sASYNCIFY_STACK_SIZE=1048576 -sINITIAL_MEMORY=268435456
-sEXIT_RUNTIME=1. Use tests/webgpu/compute_gpu_web.cpp with only the
tests/render/compute_gpu_liqua_fixture.h include for fixtures and the
single family {"liqua", t::runLiqua5}. Link engine/core/Fixed.cpp,
engine/gfx/webgpu/GfxWebGPU.cpp and engine/gfx/vulkan/VkGlslText.cpp.
Use the unchanged integration test pack (digest in log) and browser
runner record_misses.mjs, chrome_flags.mjs and twin_results.mjs from
e3ac5359c8cbf0f645cf4d16cc05fc1c6dde39f4. No edits to that branch.
Chrome Metal passed all nine measurements without skips or pack misses.
This exercises the two extraction kernels, not WebGPU index usage.

The x86-64 Git and CMake processes stalled during the client build and
first evidence collection. Restarted those tasks with native Apple Git
and arm64 CMake 3.27.9 using the same build directory. Client acceptance
pending. Next inspect map 0 on Metal and compare to the default path.
CI, full Mac and publication not run.

## Metal game view acceptance · 2026-12-16

Implementation dab520c0b0035ae56487d46af60d077e890229b3, catalog
f5cd229d9d3089d12e2cc8fad0916e5ef9d291a3. The aiverse_client and
aiverse_liqua_game_view_tests targets completed in the existing Mac
Debug build. The ten CTests in docs/evidence/liqua-validation-f24.json
ran at 7ef5921dcef1a92f1fcd98ba4f66b9ec0c98748a. Scene geometry from
tests/fluid/liqua_game_view_test.cpp had 658 vertices and 1312 triangles
for 240 particles. This is the test snapshot. The client logged its first
submission at 121 particles on a 26 × 29 × 26 grid. 588120 reserved
index slots include padding. No CPU triangle count readback during play.

Repeated the off-screen client test at 6316937d93e0ec38bd93a6bf1db276320111ad31.
See docs/evidence/liqua-mesh-f23-metal.json and its .log.txt for commands,
SHA-256 hashes, bounds and timing. Use the existing build in $L/mac and
scratch space $B. The game loaded demos/liqua-pools map 0 in spectator
mode at a fixed 1/60 s step. AIVERSE_CAM=1.95,1.27,8.6,32,28.
The only visual option changed within each pair was AIVERSE_LIQUA_MESH.
Open the real game frames below. Both pairs and both diff images reproduced
byte for byte. At channel threshold 16 all differences stayed inside the
first tank. The second tank, UI and foreground frame bars were unchanged.

| Frame | Opaque GPU mesh | Default splats | Changed pixels |
|---|---|---|---|
| 75 | [Fountain](../evidence/liqua-mesh-f23-metal-75.png) | [Fountain](../evidence/liqua-mesh-f23-splats-75.png) | 71409 of 972800 |
| 245 | [Spread](../evidence/liqua-mesh-f23-metal-245.png) | [Spread](../evidence/liqua-mesh-f23-splats-245.png) | 82024 of 972800 |

Per grid node, field, edges, cases and packed streams request
16 + 96 + 124 + 84 + 120 = 440 bytes. The first mesh submission requests
8625760 bytes for those streams, 11264 for the immutable table and
3872 for particles. Excludes driver overhead, spare capacity after growth
and the rest of the renderer. GPU buffers are retained and grow on demand.
At frames 121–240 the mean host callback took 13.216 ms with mesh and
13.345 ms with splats. The first run measured 13.572 and 13.327 ms.
The final GPU samples were 1.803 and 1.781 ms on repeat, 7.247 and
1.794 ms initially. GPU samples are instantaneous. No speedup claim.

The surface is visibly opaque and rounded. It shows coarse folds later
in the simulation. Optical transmission and refraction remain on splats.
Reflective and shadow passes have no isolated acceptance. WebGPU extraction
passed separately. Drawing this mesh there needs index-capable buffers.
No new device runs on Vulkan or GLES, phone tests, full Mac, CI or site
publication. Next address compaction, optical material and authoring before
enabling the mesh by default.

Looked: OBSERVED - Blue water rises behind the rim, then spreads along
the bottom inside the glass (docs/evidence/liqua-mesh-f23-metal-75.png,
docs/evidence/liqua-mesh-f23-metal-245.png).

## F29 delivery

Route indexed water depth into LiquaRenderer. Keep optical thickness from the
whole particle volume, preserve auxiliary geometry, compare refraction and
occlusion on a real device and add a compact WebGL2 scene with the shared CPU
mesh reference for browsers without storage/index interop.

## F29 · optical depth in the resident path

Stage c1d8518eece0fd0f4c7ed7214b1d987b3188e0c8 after
ff636e9831df4f8ffebd606b0479cc020eaa8594.
Files in engine/fluid/LiquaRender.{h,cpp}, LiquaShaders.h,
engine/view/game/GameLiquids.{h,cpp}, engine/render/CompositeMesh.h,
Renderer3D.cpp, tests/fluid/liqua_render_fixture.h, liqua_web.cjs,
demos/liqua-optics and the LIQUA guide, skill and area notes.

The resident stream supplies the front depth of the water. Other materials
keep their original splat shader. The main view requests the opaque capture
and composites with thickness from the complete volume. Secondary packets
keep their ordinary mesh. Failure to prepare the mesh falls back to splats.
Initial Metal fixture exceeded the existing 2^25 particle/sample limit.
28 x 16 x 15 samples at 4,500 particles fit without changing the limit.
Optimised Metal fixture on Apple M3 Ultra with the cache device objects
passed. Coverage 0.1206, refraction A/B 0.0523, mesh/splat A/B 0.0400,
speckle 0.0044, 3,050 covered water pixels and zero leaks through the post.
The WebGL2 scene in Chrome repeated its initial frame byte for byte and
changed with step, surface and refraction. Packaging uses index.js and
index.wasm for the site's cache keys. Recheck final package and game below.
The focused WebGPU build repeated all nine comparisons, no skipped family
or missing shader. Shared pack unchanged.

Looked: OBSERVED - The checkerboard bends beneath the blue crest and the
foreground post occludes it. The web scene spreads across the tiles by
step 90. See the local Metal and WebGL captures in the F30 entry.

## F30 delivery plan

Capture actual sun depth, reflection and game frames. Verify the catalogue
through independent ComputeProfiler counters and owner tests. Preserve the
profiler owner's reports. Stage bilingual site materials for local integration.

## F30 · local verification and site entry

Plan 54c796d6efd4cc11784aa35f5d31031f90ee1f3b, stage
2383eb9644dd6686a011f05f7a265cbfbee0cc63. See
tests/fluid/liqua_profile_test.cpp and liqua_pass_fixture.h, the
liqua_game_view_test.cpp --metal-passes opt-in, bilingual entry and media
under docs/devlog for 2026-12-16-liqua-optics and the regenerated feed.
docs/evidence/liqua-neighbors-f30.json records 8/8 focused CTests including
SIMD, SPATIUM Metal, both solver paths, meshes and ECS. The standalone
profiler consumer validated seven independent counters in the 211-row
catalogue and the existing profile and policy tests passed. No profiler
runtime edits. Layer, skill and site checks passed. The local demo uses
the standard pinned site assets and needs --demo-root for first integration.
Next record the staged browser, device and auxiliary pass checks.

### F30 · results on 4463eb7c6d66d1306781ee648a28ce86c2fab1a1

The recorded browser and native checks in docs/evidence/liqua-optics-f30.json
used the F29 WebGL2 scene and a fresh isolated --use-port=emdawnwebgpu
runLiqua5 build with -msimd128 -ffp-contract=off, following F23b above.
WebGPU Apple Metal covered both exact flood masks, D3Q19, FLIP/APIC and
184 mesh edges with exact topology. Nine measurements, zero skips or
pack misses. No shared shader pack edits. The Metal runLiqua fixture
also verified deterministic PBF across contacts, batching, open volumes
and the moving zone, plus FloatReal tolerance. F28 repeat on the shared
host had worst wall times of 3.856 ms Fixed and 1.537 ms FloatReal
(3.271 and 1.365 ms spent on the thread). F27 code in the same repeat
peaked at 8.033 and 4.059 ms. No guarantee under a different host load.

The WebGL2 packaging step stages index.html, index.js and index.wasm via
tools/site/web_demos.py. Pinned files total 221687 bytes, checked for
local paths. First publication requires the integrator's --demo-root.
Rebuild with Emscripten 6.0.13 from the repo root using
`sh demos/liqua-optics/build.sh --target web "$DEMO_ROOT/liqua-optics"`.
Verify SHA-256 against site/manifest.json before using the demo. No new
publishing or CI run from this branch. Existing pools are retained.

Looked: OBSERVED - The native crest refracts the tiled wall, the post
blocks water without leaks, and the WebGL2 wave reaches the far wall
(docs/devlog/media/2026-12-16-liqua-optics/metal.png, post.png, wave.png).

### F30 · game passes and site manifest

At 1f02d431b94ad0720e5f03c7e7720b9ab840ef87 the strict manifest check
and audit_compliance.py --base origin/main both passed, 6 manifests,
0 errors. Base 67f600ec70bdb2fa0ddcb474bcec596bf4272d1b.
See docs/evidence/liqua-game-f30.json and its .log.txt. GameCore, game
view and NEREID passed 3/3 including the 16,384-cell budget, 8 L
conservation and 10 replay ticks. The native Metal renderer switched the
same 294 particles from splats to mesh with an explicit reflection plane
and no other shadow caster. The two GPU texture readbacks changed by
4,539 sun-depth texels and 5,467 planar-reflection pixels. Both frames
reported 12 main opaque triangles. No duplicate opaque mesh draw.
The 7 runner unit tests, actual Metal --liqua-5, the strict skill audit,
the 299 site entries and the pinned demo copy passed. No edits to
the shared Compute Profiler tests, history, implementation or shader pack.
Next confirm the real pools map with the new client and recheck the branch.

### 2026-12-16 · F30 · pools and authoring

Branch `claude/project-thread-tf8bqe`, test tree
0f6259213206b77ce80d189b7c8889188847e7ef. Capture and test record
73b40971df7089cf144f71e598fedcb4d81e8b8e. The two PNGs and
`docs/evidence/liqua-session-f30.{json,log.txt}` add evidence only.
Public APIs, simulation, serialization, shader pack and site unchanged.

Reused the Debug cache on the build volume. Built `aiverse_client`,
`aiverse_liqua_render_metal`, `aiverse_liqua_game_view_tests`,
`aiverse_studio_liqua_session_tests` and `aiversemcp` with CMake.
Ran the Apple M3 Ultra Metal client with `--project demos/liqua-pools
--map 0 --spectate`, `AIVERSE_CAM=1.95,1.27,8.6,32,28`, frame trace,
uncapped and no splash, saving frames 75 and 245 in separate runs with
`AIVERSE_LIQUA_MESH=1` and `0`. The active mesh reported 121 particles,
26 × 29 × 26 samples and 588,120 index slots. Both controls reproduced
the F23 splat PNGs byte for byte. At threshold 16 the new mesh changed
50,161 and 55,222 pixels against splats and 68,817 and 81,170 against
the F23 opaque surface. All RGB bytes outside x=370..850, y=95..620
matched the controls at 1280 × 760.

Looked: OBSERVED - A narrow column bends the dark rear post through the
water. The crest spreads across the tank and the bright streaks shift by
frame 245. The foreground rail stays in front of the liquid.
See `docs/evidence/liqua-optical-f30-metal-75.png` and
`docs/evidence/liqua-optical-f30-metal-245.png`.

`./run-tests.sh --no-build --build-dir "$L/mac" --ctest-jobs 2 --filter
"^(liqua_render_metal|liqua_mcp|studio_liqua_session)$"` passed 3/3.
`python3 tools/mcp/audit_registry.py "$L/mac/aiversemcp" --engine .`
passed for 726 registrations and 36 required families. This completes the focused set of 14 CTests across the three
F30 reports. The six-manifest ready check and strict branch audit on
the test tree both passed. The native indexed path remains opt-in for
one bounded water tank. WebGPU verifies extraction. The browser demo
uses the CPU mesh in Wasm and WebGL2 optics.

The integrator's d43151bdffd221e29178d9a7059c2a99e1f1d7a2 already
contains the LIQUA sources, demo, site pins and six matching manifests.
Renderer submission moved to Renderer3DSubmission.cpp there. The results
above describe this branch's build. Mac quick NOT RUN here, reserved
for the integrator. CI, phone and publication NOT RUN here by request.
Next use the evidence delta only when collecting these captures. Keep the
first demo deployment instructions above and check the merged-tree gate.
