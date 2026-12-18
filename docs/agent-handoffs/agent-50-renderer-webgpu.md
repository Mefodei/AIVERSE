# agent-50-renderer-webgpu · 5.0.0 themes 7 and 8

Branch `agent-50-renderer-webgpu`, base origin/main 4f8862a3. Roadmap items `render/gpu-twins-webgpu` and
`render/renderer3d-split` (docs/release-5.0-plan.md). Owner rule of 2026-12-18: no push, no PR and no CI
from this branch. CI runs once on main after the integrator merges every branch. Everything below that needs
CI, Emscripten, a browser GPU or Metal is listed as not run.

## Stage 1 · WebGPU pack distribution · 2026-12-18

What "distribution is pending" meant: every WGSL pack so far was recorded by hand on a developer Mac and
kept outside the repository (handoffs webgpu-release-skirmish-50, webgpu-mesa-fix-965387,
verify-5-stages-dec16: "regenerate and verify the distribution pack before shipping"). No workflow built
Tint or recorded a pack, so the release sample and every CI web build were WebGL2 only. CI had no WebGPU
step at all.

Code 84756503bfe8cc707e4da250c56de83dacb5daaa:

- `tools/webgpu/build_tint.sh` builds only the Tint command line tool (target `tint_cmd_tint_cmd`) with the
  SPIR-V reader from the pinned Dawn tag `v20261023.194543`, without Dawn backends, samples or tests.
- `tools/webgpu/ship_pack.sh record` builds a copy of the project with `graphics.web = "webgpu"`, records it
  with `MOBILE=1 record_pack.sh` and writes `<project>/webgpu/shaders.wgslpack`. aiversebuild then ships it
  (WebGraphics.h auto mode). `verify` requires `settled: webgpu` for the player page (no `?gfx=`) on desktop
  and phone, menu and match, and down the quality ladder (seven runs), and `settled: webgl2` without the pack.
- `tools/webgpu/record_twins.sh` records the twin page's kernels from an empty pack until a run finds nothing
  new, then runs the strict `--check-twins` verdict for the requested families.
- `.github/workflows/release.yml` job `web`: Tint (cached), `aiverse_glsl_webgpu_spv`, record, package,
  `test -s dist/web/shaders.wgslpack`, verify, smoke.
- `.github/workflows/ci.yml` new job `web-webgpu`: the same path for the Skirmish template, then
  `compute-gpu-web.html` on SwiftShader for nine families that passed on a software adapter in W4
  (noise, grid-fields, bc, gen, vision, caves, terrain-brush, fx-evolution, video-color).
- CTest `webgpu_ship_pack` (`tests/web/webgpu_ship_pack_test.py`) runs both modes with stub aiversebuild,
  node and packer: copy with webgpu mode and desktop backends kept, caller args forwarded, project game.json
  untouched, pack placed, phone and ladder recorded, seven player runs, stale and missing packs rejected.
- docs/webgpu.md "Shipping the pack (5.0)", skill `aiverse-webgpu` release steps.

Evidence `docs/evidence/webgpu-ship-pack-linux.json` (+ log) on 84756503, Linux x64: script syntax,
webgpu_ship_pack, webgpu_record_pack_python, webgpu_pack_extend (5 tests), twin verdict and Chrome flag
tests, workflow YAML parse and skill catalog check all passed.

NOT RUN (no emsdk, Dawn checkout or GPU browser on this host; no CI by owner rule): the Tint build, any
Emscripten build, pack recording, shipped-page verification, the SwiftShader twin families and both
workflow jobs. Risks for the first main CI run: Dawn CMake option names at the pinned tag, the duration of
seven-run recording on SwiftShader, and which twin families still pass on SwiftShader after W6 changes
(trim `TWIN_FAMILIES` if one fails only on the software adapter; never loosen tolerances). The full 21-family
verdict and hardware parity still need Chrome on Metal; Android Chrome remains open.

Next: renderer3d-split stage on the same branch (below).

## Stage 2 · Renderer3D split: shadow map, translucent meshes, overlays · 2026-12-18

What remained after E7.4 (handoffs renderer3d-model-passes, renderer3d-motion-history): `Renderer3D::render()`
was one 1070-line function in Renderer3D.cpp that still encoded the sun shadow map pass, the translucent mesh
pass (blend pipeline choice, NEREID range batching, mobile lite route, sun VSM water receiver) and the overlays
(halos, custom sprites, immediate triangles/lines, selection outline, RT debug, final RT light refresh) inline,
next to the scheduling. Renderer3D.h (3925 lines) still holds all private state.

Code 367fb8d5468f5bb9a7aa58a53463a5e95c54a42c:

- `Renderer3D::renderSunShadowMap()` in Renderer3DShadows.cpp, `renderTransparentMeshes()` in the new
  Renderer3DTransparent.cpp, `renderOverlays()` in the new Renderer3DOverlays.cpp. The blocks moved verbatim;
  render() keeps every section label, the pass order and the scheduling (1103 -> 908 lines).
- The translucent pass draws non-water meshes with render()'s opaque mesh encoder lambda, which captures the
  frame's receiver pipelines and fallbacks. It is passed as `MeshDrawRef` (object pointer + call thunk, no
  copy, no allocation, valid for the call), so the moved body is unchanged.
- Both renderer consumers (aiverse_runtime and the recording-device aiverse_tests) get the new files through
  `AIVERSE_RENDERER3D_PASSES`. No shader, uniform layout, draw order, state, public API or data member change.
  GPU-TWIN and SIMD: no algorithm moved or added (command encoding only); no new exemption needed.

Evidence `docs/evidence/renderer3d-pass-split-linux.json` (+ log) on 367fb8d5, Linux x64 GCC 13.3 Release:
the three blocks are byte-identical to 18423543 and render() is otherwise unchanged except the three calls;
the four renderer units compile with -Wall -Wextra -Wpedantic (one -Warray-bounds note from
SunShadowReceiverFeedback.h also appears when compiling the unchanged base file); layers (0 engine tier
inversions), subsystem layers and the ECS check passed.

NOT RUN: Metal captures (selection_outline_metal, selection_window_metal, additive_blend_frame), Vulkan, GLES,
WebGPU frames, the Mac quick gate. The recording-device `aiverse_tests` (which calls render() with water,
overlays and selection) did not finish building on the shared Linux host; it ran on the Mac (stage 3 entry). Earlier Metal evidence in renderer3d-selection-pass.json predates this stage and is stale for the
changed renderer files until rerun on the merged tree.

Remaining split (not done here): the main opaque pass (~500 lines: refraction capture choice, mesh receiver
routing, G-buffer/MRT, MACRO graph routes, Hi-Z, model draws) and the capture replay / opaque finalize block
still share render()'s locals; extracting them needs an explicit per-frame state struct and new frame
controls, not a verbatim move. The preparation block (VSM feedback borrowing) and VT feedback scheduling are
short and stay. Renderer3D.h state grouping and the per-camera GPU ownership stay with E7 (ECS owner).
Overlap with agent-50-ecs-zero (E7): none in its branch at the time of writing (it touched ECS tools only);
this stage changes only private Renderer3D methods.

## Stage 3 · MACRO opaque finalize leaves render() · Mac Metal parity for stages 2-3 · 2026-12-18

Owner rule of 2026-12-18 (later): builds and tests run on the owner's Mac through the agent50 job runner,
branch pushed only as `wip/agent50-render`. Local Linux C++ builds stopped.

Code a2f791b49 (`Renderer3D split: MACRO opaque finalize leaves render()`):

- The rigid temporal proof / receiver replay block (32 lines) and the MACRO local tile replay (95 lines) move
  verbatim to `Renderer3D::finishMacroTemporalOpaque()` and `renderMacroOpaqueTiles()` in
  Renderer3DOpaqueReplay.cpp, next to `runMacroLocalTiles` and the tile replay context. render() calls them at
  the same point (main.opaqueFinalize, before the translucent meshes). The view-epoch counter is still one
  function-local static. render() is now 783 lines (1103 before stage 2).
- Linux evidence `docs/evidence/renderer3d-macro-finalize-linux.json` (+ log) on a2f791b4: both blocks are
  byte-identical to b819370f and render() is otherwise unchanged except the two calls; both units compile
  with -Wall -Wextra -Wpedantic without warnings; layers (0 tier inversions) and ECS passed.

`tests/render/renderer3d_split_parity.sh BASE BUILD_DIR [JOBS]` (0a2df6d0) builds the Metal fixtures and
aiverse_tests at HEAD, runs them through CTest, dumps their frames, checks out engine/render and CMakeLists.txt
of BASE, rebuilds, dumps again, restores HEAD and compares byte for byte.

Mac evidence `docs/evidence/renderer3d-split-parity-mac.json` (+ log), recorded with tools/agents/evidence.py in
the runner's clean worktree at 0a2df6d063a4f5dc86105bb794c22c912d3a136b (HEAD = stages 2 and 3) against the
pre-split renderer 18423543, Apple M3 Ultra, Metal, Release:
- CTest 5/5 passed: selection_window_metal, selection_outline_metal, aiverse_tests (recording-device cases
  that call Renderer3D::render with meshes, water, overlays and selection), sun_vsm_renderer_casters_metal,
  additive_blend_frame.
- 22 frames compared, 0 different: 12 selection outline colour/depth frames (1622016 bytes, SHA-256 prefix
  cd1b2390, the same digest as the original selection stage), 4 skinned drawable images and the RGBA16F
  velocity (28819 moving pixels, outline 4174 / 3580 pixels), 16 additive/blend model and particle captures.
- An earlier exploratory run (same fixtures, b819370f vs 18423543) gave the same 22 identical frames. Its two
  Skirmish client screenshots differed between two runs of the same build, so game screenshots are not used as
  parity evidence (run-to-run animation noise).

Not covered: Vulkan, GLES and WebGPU frames of the split; a Metal fixture that draws NEREID water through the
translucent pass (water is covered by the recording-device aiverse_tests cases only); the merged-tree Mac quick
gate (MAIN). The CMake target `aiverse_glsl_webgpu_spv` is not defined on macOS (Vulkan-only block), so the
WebGPU pack tools cannot record on the Mac without a Vulkan/glslang host build; the Mac also has no emsdk or Tint.

Remaining split: the main opaque pass (~450 lines) still shares render()'s frame locals (capture choice, mesh
receiver pipelines, G-buffer/MRT, graph routes, Hi-Z); moving it needs a per-frame state struct and is left
for the E7 owner together with Renderer3D.h state grouping.

## WebGPU script tests on the Mac · 2026-12-18

`docs/evidence/webgpu-scripts-mac-2.json` (+ log), runner worktree at 0a2df6d0, macOS arm64: built
aiverse_wgsl_pack_test, aiverse_web_graphics_settings_test and aiversebuild; CTest 8/8 passed (webgpu_pack_extend,
webgpu_record_pack_python, webgpu_ship_pack, webgpu_chrome_flags, webgpu_twin_results,
aiversebuild_content_skips_wgslpack, webgpu_wgsl_pack, webgpu_web_graphics_settings). A first attempt
(not kept) also asked for aiverse_glsl_webgpu_spv, which macOS does not define, and failed at the build step.
Pack recording, shipping and the browser twin families still need the Linux CI job `web-webgpu` and the
release `web` job (emsdk, Tint, headless Chromium): first run on main CI. Hardware 21/21 parity stays the
earlier Chrome-on-Metal evidence; it was not repeated for this stage.

## Stage 4 · The main opaque pass leaves render(): render() is the scheduler · 2026-12-18

Owner decision: finish the split in 5.0, including the main opaque pass. Self-contained on top of 49d482c2.

Code ac7e203eff480b45bcae8330fd564834b3c67ff3:

- `Renderer3D::renderMainOpaque(MainViewFrame&)` in the new Renderer3DMainOpaque.cpp holds the whole main opaque
  phase that was inline in render() (526 lines): refraction/slab capture choice, MACRO tile/rigid/receiver/markup
  inventories, Hi-Z preparation, custom opaque draws, opaque meshes with receiver routing, the G-buffer/MRT and
  graph routes, model draws and the Hi-Z late pass, capture replay and the opaque finalize. Section labels and
  order are unchanged.
- The mesh encoder lambda became `drawMainMeshItem(MainViewFrame&, const DrawItem&, uint32_t)` (body verbatim).
  The translucent pass calls it again for non-water meshes, exactly as it called the lambda before.
- `Renderer3D::MainViewFrame` (private header Renderer3DMainView.h, forward-declared private nested type in
  Renderer3D.h) holds the frame's main pass reference, size, legacy direct-light permission, the receiver
  pipelines, the local VSM surface packet, the bound mesh pipeline and the forward-SSR / G-buffer results. It
  lives on render()'s stack for the frame, owns no GPU resource and is not copyable. MeshDrawRef is gone;
  `renderTransparentMeshes` now takes the frame.
- render() is 260 lines (1103 before stage 2): scene preparation, shadow passes, light map, VT feedback,
  reflections, receiver side passes, then renderMainOpaque, renderTransparentMeshes, transparent models and
  renderOverlays. No shader, uniform, draw order, state, public declaration or data member change.
  GPU-TWIN/SIMD: no algorithm moved (command encoding only).

Evidence:
- Linux `docs/evidence/renderer3d-main-opaque-linux.json` (+ log) on ac7e203e: the moved pass differs from
  49d482c2 only by the 7 frame-state declarations and the lambda call; the 79-line encoder body is verbatim;
  render() is otherwise unchanged; Renderer3DTransparent.cpp is unchanged after its new prologue; the three
  units compile with -Wall -Wextra -Wpedantic without warnings (GCC 13.3, Release); layers 0 inversions; ECS ok.
- Mac `docs/evidence/renderer3d-main-opaque-parity-mac.json` (+ log), runner worktree at ac7e203e, against
  49d482c2: CTest 5/5 passed (selection_window_metal, selection_outline_metal, aiverse_tests,
  sun_vsm_renderer_casters_metal, additive_blend_frame); 22 frames compared, 0 different.
- Mac `docs/evidence/renderer3d-split-full-parity-mac.json` (+ log), same commit, against the pre-split renderer
  18423543: CTest 5/5 passed; 22 frames compared, 0 different (outline dump SHA-256 prefix cd1b2390, as in
  every earlier stage).

Not covered: Vulkan, GLES and WebGPU frames; a Metal fixture drawing NEREID water through the translucent pass
(covered by the recording-device aiverse_tests cases); the merged-tree Mac quick gate (MAIN).
The split of Renderer3D::render() is complete. Renderer3D.h private state grouping and per-camera GPU ownership
remain with E7 (not required for this roadmap item).
