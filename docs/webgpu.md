# WebGPU on the web (4.1.0, in progress)

Feature `webgpu-web` (manifest `docs/features/webgpu-web.json`, roadmap `render/webgpu-web`).
The web build gets a fifth RHI backend, `GfxWebGPU`, chosen at startup; browsers without WebGPU
stay on the existing WebGL2 (GLES3) backend. GPU twins (compute) run in the browser for the first time.

## Design

- **One wasm, two backends.** `engine/platform/web/PlatformWeb.cpp` decides at startup
  (`wantWebGPU` in `engine/platform/GraphicsSettings.h`): `?gfx=webgpu|webgl2` wins, then `game.json`
  `"graphics"`. Until W5 the default stays WebGL2. With WebGPU wanted, the platform calls
  `requestWebGPUDevice("#canvas", ...)` (`engine/gfx/webgpu/WebGPU.h`) and starts the main loop only when
  the async adapter/device request returns. No `navigator.gpu`, no adapter or no device: the same wasm
  creates the WebGL2 context and runs on GLES3. A canvas can hold only one context type, so if WebGPU
  already took `#canvas`, the fallback replaces it with a fresh clone. `device.lost` during play shuts the
  game's GPU resources down and requests a new device (WebGL2 if that fails), like a WebGL context loss.
- **Build switch.** CMake `AIVERSE_WEBGPU` (default OFF until W5) defines `AIVERSE_WITH_WEBGPU` and adds
  `--use-port=emdawnwebgpu`. `GfxWebGPU.cpp` is always compiled on web; without the switch
  `requestWebGPUDevice` returns false and the platform stays on WebGL2.
- **Backend over emdawnwebgpu** (Emscripten port `--use-port=emdawnwebgpu`, C API `webgpu.h`), code in
  `engine/gfx/webgpu/`. Modelled on the Vulkan backend: immutable pipelines, explicit passes, per-draw
  uniforms in a ring buffer with dynamic offsets, GPU readback only through `mapAsync`
  (`readBufferAsync`/`readTextureAsync`; synchronous `readBuffer` returns false in the browser).
- **Shaders are translated offline, never by hand and never in the wasm.** The same GLSL bodies go
  GLSL -> `translateGlsl` (Vulkan GLSL 4.50) -> glslang SPIR-V -> Tint -> WGSL on the host. Results are
  packed into `index.data`, keyed by the hash of the final GLSL. glslang + SPIRV-Tools are ~7 MB and Tint
  ~8 MB of native code, so neither ships in the browser.
- **Not in core WebGPU:** bindless texture tables, multi-draw indirect / ICB, ray queries,
  `buffer_reference`. Those passes keep their existing GLES/WebGL2 fallback paths on WebGPU.

## Shader translation tools (stage W0)

| Path | What it does |
| --- | --- |
| `engine/gfx/vulkan/VkShaderCompiler.cpp` | `AIVERSE_SHADER_CORPUS_DIR=<dir>`: a native Vulkan run writes every final GLSL program and its SPIR-V (`<fnv>.<vert|frag|comp|rq>.{glsl,spv}`). Off unless set. Set `AIVERSE_VK_SPV_DIR` to a scratch folder as well so the on-disk program cache does not hide programs. |
| `tools/webgpu/glsl_webgpu_spv.cpp` (`aiverse_glsl_webgpu_spv`) | Host tool: final GLSL -> SPIR-V prepared for Tint. Adds a prelude and textual rewrites only (below). |
| `tools/webgpu/wgsl_corpus.py` | Runs the tool and `tint --format wgsl` over a corpus, writes `<out>/*.wgsl` and `report.json`. |
| `tools/webgpu/validate_wgsl.mjs` | Compiles every WGSL module in headless Chromium on WebGPU (`createShaderModule`, plus a compute pipeline with `layout: 'auto'` on a device with the adapter's maximum limits). |
| `tests/webgpu/check_webgpu_prepare.py` (CTest `webgpu_glsl_prepare`) | CPU-only contract: the prepared SPIR-V of a fixture holds no instruction Tint rejects. |

WebGPU preparation (`tools/webgpu/glsl_webgpu_spv.cpp`), applied to every body without editing it:

| Construct | Why | Rewrite |
| --- | --- | --- |
| `isnan`, `isinf` | WGSL cannot represent NaN/Inf; Tint rejects `OpIsNan`/`OpIsInf` | bit tests on `floatBitsToUint` |
| `imulExtended`, `umulExtended`, `uaddCarry`, `usubBorrow` | no extended-arithmetic instructions in WGSL (used by `GpuInt64.h`) | 16-bit split / compare-based carry |
| `memoryBarrier*()`, `groupMemoryBarrier()` | WGSL has no standalone memory barrier | no-op; `barrier()` keeps workgroup/storage barrier semantics |
| `writeonly` storage buffer blocks | WGSL storage buffers are `read` or `read_write` | qualifier dropped (images keep `writeonly`) |
| `layout(push_constant) uniform` | no push constants in core WebGPU | std430 read-only storage buffer, `@group(3) @binding(0)` (same member offsets) |
| `uintBitsToFloat(0x7f800000u)` (+Inf) | WGSL constants must be finite | `3.402823466e38` |

Tint flags: `--allow-non-uniform-derivatives true` (WGSL uniformity analysis rejects implicit-derivative
sampling inside non-uniform branches; the directive keeps GLSL behaviour) and `--sampler-mapping 0,N:1,N`
(combined `sampler2D texN` becomes a texture at `@group(0) @binding(N)` and a sampler at `@group(1) @binding(N)`).

### W0 result (2026-12-13, main f4b9c000 + this branch)

Corpus: 590 programs recorded on Mesa lavapipe from the 35 `*_vulkan` CTests plus the Linux client on
map 0 (`AIVERSE_GFX=vulkan`, Xvfb): 152 vertex, 231 fragment, 202 compute, 5 ray-query.

| Step | Passed |
| --- | --- |
| Tint, after preparation (ray-query excluded) | 583 / 585 (99.7 %) |
| Chromium WebGPU: WGSL module validation (`createShaderModule`) | 583 / 583 |
| Chromium WebGPU on SwiftShader: compute pipeline creation as well | 573 / 583 |

The 10 compute kernels without a pipeline verdict are the largest ones (1.6k–6.6k WGSL lines): their WGSL
validates, but SwiftShader's code generator runs out of time or memory in the container. They are checked
on a hardware adapter in W4.

Remaining failures: 1 bindless texture table (`SPV_EXT_descriptor_indexing`) and 1 `buffer_reference`
compute shader — both keep their non-bindless fallback on the web; the 5 ray-query programs are out of
scope (no ray queries in WebGPU). Graphics shaders: 383 / 383.

Reproduce (cloud container, no GPU):

```sh
# 1. corpus from a native Vulkan build on lavapipe
export AIVERSE_SHADER_CORPUS_DIR=$CORPUS AIVERSE_VK_SPV_DIR=$SCRATCH VK_ICD_FILENAMES=/usr/share/vulkan/icd.d/lvp_icd.json
ctest -R vulkan -j3
# 2. translate (Tint built from the Dawn repository, host only)
python3 tools/webgpu/wgsl_corpus.py --corpus $CORPUS --out $OUT --tint $TINT --glsl-tool $BUILD/aiverse_glsl_webgpu_spv
# 3. browser verdict
node tools/webgpu/validate_wgsl.mjs --dir $OUT --timeout 360
```

Headless Chromium exposes WebGPU on SwiftShader with `--headless=new --enable-unsafe-webgpu
--ignore-gpu-blocklist --enable-features=Vulkan,WebGPU` when the page is served from localhost.
Adapter limits there: 10 storage buffers, 16 sampled textures, 4 storage textures per stage,
`timestamp-query` and `subgroups` available.

## W1 result (2026-12-13): backend skeleton and fallback

`Backend::WebGPU` (appended to the enum; GPU profile name "WebGPU", telemetry "webgpu"). `GfxWebGPU`
implements device/adapter limits and features (BC/ETC2/ASTC/timestamp flags), buffers (4-byte padded
uploads, dynamic buffers grow by GPU copy), 2D textures with mips and compressed uploads, the screen pass
(clear colour/depth, Depth24Plus screen depth), submission, and `captureNextFrame` (surface texture ->
256-byte-row readback buffer -> `mapAsync`, BGRA swizzled to RGBA). Shaders, pipelines and offscreen
passes return invalid handles with "stage W2" in `lastError()`.

Smoke: `aiverse_webgpu_smoke` (`tests/webgpu/webgpu_smoke_app.cpp`, page `webgpu-smoke.html`) creates a
buffer and a texture, clears the screen to (0, 0.5, 1) and captures frame 45.
`node tools/webgpu/smoke.mjs --dir $WEB_BUILD` runs three cases in headless Chromium and checks backend,
frame count, the device capture and the page screenshot:

| Case | Backend | Capture | Screenshot |
|---|---|---|---|
| `?gfx=webgpu` | webgpu | 0,128,255 | 0,128,255 |
| `?gfx=webgpu`, `navigator.gpu` hidden | webgl2 (fallback) | 0,128,255 | 0,128,255 |
| `?gfx=webgl2` | webgl2 | 0,128,255 | 0,128,255 |

Headless SwiftShader gotcha: with Chromium's default compositor, presenting a WebGPU canvas once makes
every later `mapAsync` fail ("A valid external Instance reference no longer exists"), and screenshots of
the canvas come out black. Plain JS pages show the same. `smoke.mjs` launches Chromium with
`--use-gl=angle --use-angle=vulkan --disable-features=SkiaGraphite`, which fixes both.
On Windows the same flags leave `requestAdapter()` null, and Playwright's Chromium has no `dxil.dll` for
Dawn's D3D12 backend. `smoke.mjs` and `record_misses.mjs` take their flags from `tools/webgpu/chrome_flags.mjs`:
ANGLE on Vulkan elsewhere, ANGLE on D3D11 with FXC (`--disable-dawn-features=use_dxc`) on Windows.

## W2 result, part 1 (2026-12-13): drawing

- **Shared text translation.** The glslang-free half of the Vulkan GLSL translation (`vk::translateGlsl`,
  `vk::scaleUByte4Inputs`, `vk::glslTextHash`) moved verbatim to `engine/gfx/vulkan/VkGlslText.cpp`, which the
  web runtime also compiles (a few KB). The browser derives the same final GLSL as the native backend and
  looks it up; it never compiles GLSL.
- **Programs, not stages.** Native corpus runs now also write `<vertex fnv>-<fragment fnv>.pair`;
  `aiverse_glsl_webgpu_spv pair` links both stages (varying locations match) and `wgsl_corpus.py` translates
  pairs. `tools/webgpu/wgsl_pack.py` writes the pack (`engine/gfx/webgpu/WgslPack.h`), mounted at
  `/shaders.wgslpack` (W3 moves it into `index.data` for games). Record corpora with
  `AIVERSE_VK_NO_USCALED=1` so the UByte4 rescaled programs the browser needs are recorded too; corpus mode
  skips the SPIR-V disk cache.
- **Orientation.** The WGSL vertex stage negates clip y (prepare step), so texel row 0 is the bottom of clip
  space, as in GL and the unflipped Vulkan backend: render-target sampling and `gl_FragCoord.y` agree.
  Screen passes draw into an RGBA8 back buffer; `endFrame` blits it flipped onto the canvas
  (backend-internal WGSL), and frame capture reads the back buffer bottom-up.
- **Backend.** Explicit bind group layouts from the WGSL declarations: group 0 = uniform blocks (one
  per-frame ring with dynamic offsets, 4 KB per slot as on Vulkan) + textures, group 1 = samplers (Tint
  sampler mapping). Pipeline variants per pass formats, depth, samples, HDR (RGBA16F pass, `AIVERSE_HDR=1`
  program) and which slots hold unfilterable textures (depth, float32 without `float32-filterable`), so
  `sampler2D` on a depth texture works. Offscreen `PassDesc` targets and `beginRenderTargets` (MRT, mip/layer,
  MSAA resolve). Depth textures are `depth32float`. Missing program: `lastError()` names its pair key.
- **Smoke.** `aiverse_webgpu_smoke_corpus` writes the smoke programs' corpus without a GPU; link the smoke
  with `-DAIVERSE_WEBGPU_SMOKE_PACK=<pack>`. The scene renders a gradient into a 64x64 target and draws it
  back with an indexed, tinted quad (U0, tex0). WebGPU, the fallback and WebGL2 give the same quadrant
  colours in the device readback and in the page screenshot: TL 64,191,0 · TR 191,191,0 · BL 64,64,0 ·
  BR 191,64,0.
- **Mips and readbacks (W2 part 2).** `TextureDesc::mipmaps` chains for RGBA8/sRGB/R8/RG8 (as GL), generated
  by a backend-internal downsample pass on creation and update. `readBufferAsync`, `readBufferRangeAsync`,
  `readColorTextureAsync`, `readDepthTextureAsync`, `readTexturePixelAsync`, `readTextureDepthPixelAsync`:
  copies go into the frame's encoder (or a one-off submit), buffers are mapped after submit, callbacks run at a
  later `beginFrame`; render targets return top-down rows. The smoke checks a texel and an index buffer.
- **Recording programs from the browser.** On a pack miss the backend pushes the exact final GLSL of both
  stages to `Module.aiverseWgslMisses`. `node tools/webgpu/record_misses.mjs --dir $WEB_BUILD --corpus
  $CORPUS [--query '&map=0&spectate']` opens the page with `?gfx=webgpu` and writes the misses as a corpus;
  then `wgsl_corpus.py --glsl-tool`, `wgsl_pack.py`, relink with `-DAIVERSE_WEBGPU_PACK=<pack>` (game targets
  mount it at `/shaders.wgslpack`) and record again. This is exact for the web build's own configuration
  (prelude, GLES-style paths), which a native Vulkan corpus is not. A program missing from the pack still
  gets a valid shader handle (its draws are skipped, the miss recorded), so one run lists every missing
  program instead of aborting in `Renderer3D::init`.
- **Binding limits.** `wgsl_corpus.py` drops module-scope resources the entry point never reads (Tint keeps
  every declaration glslang emitted): terrain declares 18 textures but reads 12, and WebGPU allows 16
  sampled textures and 16 samplers per stage (SwiftShader and most devices; WebGL2 on the same machine
  reports 32). Layout entries carry per-stage visibility. A program still over the limit fails creation
  (`lastError` names it), so the renderer takes its lower tier. Until W6 WebGPU uses the web (GLES) tiers:
  `mobileGlslBackend`, the terrain `webTier` caps and compact terrain GI.
- **Fixes found by the game.** The device no longer shadows `Device::fbW_`/`fbH_` (the renderer read 0 and
  drew the scene into a 1x1 capture target); `clipDepthZeroToOne` is false (shaders get the GL clip-z remap,
  as on Vulkan); destroyed buffers/textures are released, not `Destroy()`ed, because the open frame's encoder
  may still use them.
- **Result.** The game client (`?gfx=webgpu&map=0&spectate`, pack of 107 programs recorded from it, 4.1 MB)
  draws the whole match on headless Chromium WebGPU (SwiftShader): terrain, buildings, units, sun shadows,
  trees, water edge, particles, RmlUi and minimap, with no pack misses and no WebGPU validation errors.
- **Still to do:** cube/array/3D textures and views (the engine falls back while `supportsTextureDimension`
  says no), `readTextureAsync`, `copyColor`; building the pack in the normal build (W3).

## W3 result (2026-12-13): the pack ships with the build

- **Format 2, smaller.** `wgsl_pack.py` stores every distinct stage module once (`M` records) and programs
  refer to them by number (`P <vfnv> <ffnv> <vmod> <fmod>`); `wgsl_corpus.py` also writes a Tint-minified copy
  of each module (`--minify`: entry points and binding numbers kept), which the pack prefers. The game's pack
  went from 4.13 MB (930 KB gzip) to 1.84 MB (580 KB gzip): 107 programs, 86 modules. `WgslPack` still reads
  format 1; CTest `webgpu_wgsl_pack` covers both.
- **A file next to index.html, not inside index.data.** `shaders.wgslpack` is fetched only when the page asks
  for WebGPU, in parallel with the adapter/device request (`emscripten_async_wget2_data`), so WebGL2 visits
  download nothing extra and fast startup is unchanged. When the page gives up on WebGPU (no adapter, a declined
  adapter, a failed device request) it aborts that download before falling back to WebGL2
  (`tests/web/webgpu_pack_abort.mjs`). CMake `AIVERSE_WEBGPU_PACK` copies it into the game's
  build directory; `aiversebuild` web output and `tools/web/stage_static.py` carry it. A pack preloaded at
  `/shaders.wgslpack` (the smoke app) still wins.
- **Never draw with missing programs.** No pack, an empty or malformed pack: the device request ends with
  WebGL2. A program the pack lacks (stale pack after a shader change): the page reloads itself with
  `?gfx=webgl2`. A reload, not an in-place restart: the game client's init is not re-entrant after a
  shutdown, and with exception catching off a throw aborts the page. `?wgslrecord=1` (record mode) keeps the
  page on WebGPU and lists misses instead.
- **Recording.** `tools/webgpu/record_pack.sh $WEB_BUILD $CORPUS $TINT $GLSL_TOOL [query ...]` records each
  query (default: menu and `&map=0&spectate`) until a run finds nothing new, translates and writes
  `$WEB_BUILD/shaders.wgslpack`. From an empty corpus the menu needs one pass (23 programs, about 2 minutes on
  SwiftShader). `record_misses.mjs --play 1` opens the page as a player and prints the backend it settled on.
- **Checked** (headless Chromium, SwiftShader): pack fetched lazily, match on WebGPU, `settled: webgpu`; pack
  removed, `settled: webgl2`, match drawn; a third of the programs removed from the pack, the page reloads on
  WebGL2 and the match is drawn; `smoke.mjs` PASS x3; incremental web build with
  `-DCMAKE_COMPILE_WARNING_AS_ERROR=ON` clean.
- **Open:** the pack is per game build and has to be recorded again after shader changes (otherwise players
  get WebGL2). Recording in CI with a cached Tint, or translating misses in the browser, is W5 work, before
  WebGPU becomes the default.

## W4 result (2026-12-13): compute and GPU twins in the browser

- **Compute on the WebGPU device.** `GfxWebGPU` now implements the compute part of the RHI with the same ABI as
  Vulkan (`VkCompute.cpp`): texture-resource kernels (storage images 0..3, sampled 4..11, buffers 12..15,
  uniforms 16), buffer + push-constant kernels (push block becomes a read-only storage buffer at group 3) and
  storage-uniform kernels (buffers 0..N-1, uniforms 8). Kernels come from the same pack as graphics programs
  (`C <fnv> <module>` records keyed by the hash of the final compute source), so a twin whose kernel the pack
  lacks reports itself unsupported and the CPU reference runs. Storage textures RGBA8/RGBA16F/RGBA32F; an unbound
  image gets a 1x1 dummy; pipelines are cached per unfilterable-texture mask.
- **Blocking reads only with ASYNCIFY.** `readBuffer` and `waitForSubmittedGpuWork` wait with
  `emscripten_sleep` (600 s limit) and work only in `-sASYNCIFY` builds. The game build has no ASYNCIFY, so in-game
  twins on the web stay on the CPU for now (`supportsCompute` is false there); asynchronous readback for the game
  runtime is W6 work. `GpuFlatQuery::supported` accepts WebGPU with 9 storage slots; SpectraFx keeps its
  compute GLSL when the WebGPU backend is built (its execution policy still excludes WebGPU).
- **Translation fixes for kernels.** `aiverse_glsl_webgpu_spv` rewrites the -Inf bit pattern to `-3.4e38` and
  NaN bit patterns to a private variable (Tint aborts on NaN constants). `wgsl_corpus.py` moves every split
  `<name>_sampler` to group 1 with its image's binding, translates browser-recorded `.comp.glsl` files and
  works around a Tint minifier bug (`/*` produced by division by a dereference). The compute corpus is recorded
  natively (`AIVERSE_SHADER_CORPUS_DIR` with `aiverse_compute_gpu_vulkan` on lavapipe): the browser-recorded
  texts were a byte-identical subset, so native and web hashes agree. `record_misses.mjs` gained `--page`,
  `--until` and `--show` and writes compute misses.
- **Test page.** CMake target `aiverse_compute_gpu_web` (AIVERSE_WEBGPU=ON, EXCLUDE_FROM_ALL) builds
  `compute-gpu-web.html` from `tests/webgpu/compute_gpu_web.cpp`: the 19 fixture families of the native
  `compute_gpu_*` tests on the browser's WebGPU device, unchanged tolerances, `?only=a,b` to pick families,
  output `TWIN <family> PASS|FAIL|SKIP` and `TWINS p/t`. Run it with the pack of 101 kernels next to it:
  `node tools/webgpu/record_misses.mjs --dir $DIR --page compute-gpu-web.html --until 'TWINS [0-9]+/' --show '^TWIN'`.
- **Checked** (headless Chromium, WebGPU on SwiftShader, pack of 101 compute kernels): 16 of 19 families pass
  against unchanged tolerances (noise, grid fields, BC encode, gen, bake SDF, vision, caves, modeling bake,
  terrain brush, modeling image, fx evolution, video colour, speech, neural, destruction, voice denoise).
  Two miss by a hair, probably WGSL builtin precision on the software adapter: modeling SDF (one "frames" node
  2.5e-4 off, tolerance 2.2e-4) and audio notes (max error 2.69e-3, tolerance 2e-3; PSNR 88.7 dB passes).
  LIQUA: its kernels compile (pipeline validation passes), but the browser's GPU process drops the device on the
  first fixed-point substep (also with the GPU watchdog off), so it needs a real GPU. Native
  `aiverse_compute_gpu_vulkan` on lavapipe: all families pass. Web build (game + test page) with
  `-DCMAKE_COMPILE_WARNING_AS_ERROR=ON` clean; CTest `webgpu_glsl_prepare` and `webgpu_wgsl_pack` pass.
- **Chrome on a real GPU** (Chrome 158, Mac M3 Ultra, WebGPU on Metal, same files): 18 of 19 pass, modeling SDF
  and LIQUA included, no device loss. Only audio notes misses: synthetic/chunked max error 2.45e-3 against 2e-3
  (PSNR 93.6 dB passes; the other 23 stems pass). The kernel already range-reduces phases; the likely cause is
  the browser compiling WGSL with fast math. Native Metal/Vulkan twins pass the same bound.
- **Open:** audio notes precision under browser fast math (W6 with the game-runtime twins); asynchronous twins
  in the game build (W6).

## W5 result (2026-12-13): WebGPU by default, timers, loss and freshness

- **Default backend.** A web build that ships a WGSL pack (CMake `AIVERSE_WEBGPU=ON` + `AIVERSE_WEBGPU_PACK`,
  which defines `AIVERSE_WEBGPU_DEFAULT`) starts on WebGPU; builds without a pack keep WebGL2 and fetch nothing
  extra. Order: `?gfx=webgpu|webgl2`, then game.json `"graphics"` (now accepts `"webgpu"` / `"webgl2"`, also per
  platform: `{"web": "webgl2"}`), then the build default (`GraphicsSettings.h` `wantWebGPU`).
- **Every failure ends on WebGL2.** No adapter / device / pack: WebGL2 at start. A lost device (also a device
  destroyed from outside) or a program missing from the pack: the page reloads itself with `?gfx=webgl2`, so a
  session switches at most once. Previously a lost device re-initialised the app in place, which the game
  client cannot do.
- **GPU timers.** `enableGpuPassTimeline` / `setGpuPassLabel` / `takeGpuPassTimeline` on WebGPU: begin/end
  timestamp queries on every render and compute pass, resolved at `endFrame` and mapped asynchronously (no
  stall); needs the `timestamp-query` feature (requested when the adapter has it). Browsers quantise the values
  (Chrome: 100 us without "WebGPU Developer Features").
- **Pack freshness.** The pack belongs to one game build. `record_misses.mjs --play 1 --fail-on-miss 1` (menu,
  then `--query '&map=0&spectate'`) exits 1 while the pack lacks programs: run it before publishing, and
  `tools/webgpu/record_pack.sh` to refresh. A stale pack is safe for players (they get WebGL2), only slower.
  `record_misses.mjs` also got `--gfx default` (open without `?gfx=`) and `--lose-device <s>`.
- **Checked** (headless Chromium, SwiftShader): game page without `?gfx=` settles on WebGPU and draws a match;
  `--lose-device 40` -> "WebGPU device lost; reloading on WebGL2", the match is drawn on WebGL2;
  `tools/webgpu/smoke.mjs` PASS x3 with the new timeline check (2 labelled passes per frame on WebGPU);
  fast startup (`tools/web/smoke.mjs --webgpu --ready 'first menu frame'`): default WebGPU cold 3.76 s / repeat
  3.73 s, `?gfx=webgl2` 3.98 / 3.77 s (W2: 3.85 / 3.86 s). Real browsers: Chrome on Mac (W4 run).
- **Open:** Safari/Firefox/Android Chrome device checks on real hardware; compute in the game build (W6).

## W6 moved to 4.2 (user decision, 2026-12-13)

The web uses the mobile/WebGL2 render tier (`Renderer3D::mobileGlslBackend`), which creates no compute
programs: with compute switched on (`?webgpucompute=1`, a diagnostic flag) the game still records zero compute
kernels. Compute GI, shadows and GPU culling on the web need a WebGPU render tier of their own, plus an
asynchronous path for in-game twins (the game build has no ASYNCIFY, and hosts such as `DynamicGiHost` block on
GPU fences). Roadmap item `webgpu-render-tier`, target 4.2.0.

## W6a result (2026-12-14): resident compute, GPU fences, compute GI on WebGPU

- **Resident compute.** `Device::supportsResidentCompute()` (Gfx.h): compute whose results stay on the GPU or
  come back only through the asynchronous reads and GPU fences, with no blocking `readBuffer` and no
  `waitForSubmittedGpuWork`. It equals `supportsCompute()` on every backend except WebGPU, where it is true
  whenever the device is alive, also in the game build without ASYNCIFY. `supportsCompute()` keeps its meaning
  (twins that read back synchronously), so the twins of W4 behave as before.
- **GPU fences.** `GfxWebGPU` now implements `gpuSubmissionFence()` (the open frame's serial) and
  `gpuCompletedFence()` (advanced by `queue.OnSubmittedWorkDone` of each frame, never by the CPU frame index).
  Fence-based owners (GI bridge, resource retirement, budgets) work on WebGPU without waiting.
- **Texture reads.** `readTextureAsync` on WebGPU for one 2D mip of an uncompressed colour texture (RGBA8/16F/32F,
  R32F...), delivered at a later `beginFrame` like the other reads.
- **Compute GI on WebGPU.** `GiGpuSmallScene` (bounded one-bounce GI into the RGBA16F probe atlas) accepts
  WebGPU through `backendSupported()`; the kernel is the Vulkan GLSL body from the WGSL pack (storage image 0,
  buffers 12..15, uniforms 16). Web builds with `AIVERSE_WEBGPU=ON` keep the body (`AIVERSE_WITH_WEBGPU` is now
  set on `aiverse_engine` too, so every target sees the same headers); WebGL2-only builds still drop it.
  `DynamicGiHost` no longer blocks on GPU work: a light, sun/sky or geometry change while a GI job is in flight
  is kept and published by `update()` once the job's fence completes.
- **Twin check.** New fixture family `gi` (`tests/render/compute_gpu_gi_fixture.h`, in every `compute_gpu_*`
  runner and `compute-gpu-web.html`): a room open to the sky with a box, two lights (point + spot), sun and sky,
  24 probes x 48 samples, GPU atlas against `GiDynamicProbeReference`. It uses only the resident path (dispatch,
  wait for the fence by running frames, `readTextureAsync`). Tolerance 0.4 % of the largest coefficient (half
  precision atlas). `compute-gpu-web.html?log=1` prints a passing family's measurements.
- **Checked** (cloud container): `aiverse_compute_gpu_vulkan` on lavapipe, all families PASS, gi max error
  4.3e-4 (0.065 % of peak 0.66); headless Chromium WebGPU (SwiftShader), pack of 104 compute kernels recorded from
  that run: `gi` PASS, max error 1.7e-4 (0.026 % of peak), `noise` and `destruction` PASS. Linux Debug
  `aiverse_client` builds.
- **Open:** in-game twins on the asynchronous path, shadows and GPU culling tiers (W6c); Mac/Chrome-Metal run of
  the `gi` family.

## W6b result (2026-12-14): compute GI drawn in the browser

- **Page.** CMake target `aiverse_webgpu_gi` (AIVERSE_WEBGPU=ON, EXCLUDE_FROM_ALL) builds `webgpu-gi.html` from
  `tests/webgpu/webgpu_gi_app.cpp`: a Renderer3D room open to the sky (white floor, red and green walls, a box),
  direct sun from the renderer, one-bounce indirect light from `GiMainGpuBridge` (the GI compute kernel) sampled by
  the model shader. Built like the game: no ASYNCIFY, the page never blocks; GI jobs finish through the WebGPU
  fences while frames keep running. `?gi=gpu` (default) | `cpu` (`GiMainCpuBridge`, reference transport) | `off`.
  GI sources are published inside a GPU frame (the bridge stamps them with the frame fence).
- **Pack.** 16 graphics programs recorded from the page (`record_misses.mjs --page webgpu-gi.html --query '&gi=gpu'`)
  plus the 104 compute kernels of the native corpus: 905 KB.
- **Checked** (headless Chromium, WebGPU on SwiftShader, 960x600): converged after 25 frames (~64 s on the
  software adapter, 2.5 s a frame). Mean RGB of the green wall, which the sun does not reach, so only bounce
  light shows: off 17/46/30, GPU 24/123.9/36, CPU reference 24/124/36. Whole frame GPU against CPU: max
  difference 1/255, PSNR 84 dB; GI against off: max 90/255. Captures `docs/evidence/webgpu-render-tier/gi-{off,gpu,cpu}.jpg`.
- **Not checked:** Chrome on a real GPU (Mac/Windows/Android), Safari, Firefox.

## W6c result (2026-12-14): GPU-authored model draws with compute culling on WebGPU

- **RHI.** `GfxWebGPU::supportsGpuAuthoredIndirectDraw()` (resident compute + the `indirect-first-instance`
  feature) and `drawIndexedGpuIndirect` (one `DrawIndexedIndirect` per command, as on Vulkan); Storage buffers
  also carry Indirect usage, since the culling kernel writes the arguments into a storage buffer.
- **Renderer.** `GpuDrawPolicy` admits WebGPU and `GpuSceneDrawCommands` runs its Vulkan kernel there (same
  buffer + push-constant ABI): per-item frustum test, LOD range and `DrawIndexedIndirectCommand` written on the GPU,
  drawn without a CPU readback. On WebGPU it is opt-in until real-device checks: `AIVERSE_GPU_AUTHORED_DRAWS=1`.
  Fix found by WebGPU validation: the "visible count and LOD ranges" buffer is at least one LOD element long
  (WebGPU checks the binding against the shader's minimum size; Vulkan does not).
- **Checked** (headless Chromium, SwiftShader, `webgpu-gi.html?boxes=48&gpudraws=1`): 32 of 32 eligible model draws
  submitted from GPU-written arguments, no validation errors; the frame equals the CPU-submitted frame
  (`gpudraws=0`) exactly (max difference 0). Capture `docs/evidence/webgpu-render-tier/gpu-draws.jpg`.
- **Not yet:** Hi-Z occlusion and GPU LOD on WebGPU (the two-pass Hi-Z path needs depth pyramid kernels in the
  pack), Strata virtualized geometry culling (Vulkan multi-draw), VSM shadows; real-GPU browsers.

## W6d result (2026-12-14): asynchronous GPU twins in the game (pipelined ORCA)

- **Rule.** `movement.avoidanceTiming: "pipelined"` (default `"sync"`, docs/game-format.md): the ORCA batch recorded
  on tick N is applied on tick N + 1 (`Mobile::plan`, save version 17 only with the rule), so it can be solved
  between ticks. Without the rule nothing changes (same checksums as before).
- **Engine.** `GameCore::setAsyncCompute(device)` + `submitAsyncCompute(device)` (once per frame, inside the frame,
  outside passes; `GameClient::computeFrame` does it with `AIVERSE_ASYNC_COMPUTE=1`). `OrcaGpuBatch::submit` records
  the batch into the open frame and reads the velocities back with `readBufferAsync`; `GpuOrca::residentSupported`
  / `gpuKernelSupported(d, n, resident)` admit devices that only offer resident compute. A batch whose result has not
  arrived by the next tick (or that was never submitted) is solved on the CPU from the same packet; saves and
  snapshots (`prepareSnapshot`, `serializeState`) land a batch in flight first; a load or restore drops it.
- **Checked** (Linux, lavapipe, `aiverse_game_orca_gpu_vulkan`, 96 walkers, 240 ticks): pipelined CPU run vs async
  run (237 of 238 batches from the GPU), run with every fifth frame missing (189 GPU / 48 CPU), and async run with
  save and load halfway: every tick's checksum identical. Default `"sync"` runs unchanged (CPU, GPU, alternating).
  Full `aiverse_tests`: 279864 checks, 0 failed.
- **Browser: not yet.** `webgpu-orca.html` (`aiverse_webgpu_orca`) runs the same match on the page's WebGPU device,
  and `compute-gpu-web.html?only=orca` now has the ORCA twin family. On headless Chromium + SwiftShader the ORCA
  kernel hangs the GPU process (no progress for minutes, then "GPU process exited unexpectedly", device lost), even
  with 4 walkers; other families pass. Until the kernel is checked on real GPUs (Chrome on Mac / Android), the async
  path stays opt-in (`AIVERSE_ASYNC_COMPUTE=1`) and the web game keeps the CPU solve.

## W6e result (2026-12-14): two-pass Hi-Z occlusion on WebGPU

- **Renderer.** `GpuTwoPassOcclusion` admits WebGPU (resident compute) with the Vulkan GLSL kernels from the WGSL
  pack: farthest-depth pyramid in R32F storage textures (halving convention), then the indirect-command partition
  (early list from last frame's pyramid, late list retested against this frame's depth). `dispatchDepthLevel` and
  `DepthResources` ask for resident compute; `GfxWebGPU::supportsStorageTexture` lists R32F / RG32F. Needs the
  GPU-authored draws (W6c, opt-in `AIVERSE_GPU_AUTHORED_DRAWS=1`) and an offscreen main pass (PRISMA).
  `Renderer3D::gpuOcclusionDebug()` exposes the last partition's command buffers for checks.
- **Checked** (headless Chromium, SwiftShader, `webgpu-gi.html?gi=off&boxes=48&gpudraws=1&prisma=1`): with
  `occluded=48` boxes behind the back wall, 48 of 80 GPU commands held back by the early test and culled by the
  late one (none without the hidden boxes: 0 of 32); the frame equals the frame without the hidden boxes exactly
  (max difference 0) and the frame with Hi-Z off within 1/255. Vulkan `vulkan_two_pass_hiz` still passes.
  Capture `docs/evidence/webgpu-render-tier/hiz-on.jpg`.
- **Not yet:** real-GPU browsers; Hi-Z stays behind the WebGPU GPU-draws opt-in.

## W6f result (2026-12-14): virtual shadow maps (VSM) on WebGPU

- **Desktop tier.** WebGPU keeps the WebGL2 tier by default (16 texture slots, `mobileGlslBackend`). The page opts
  into the desktop tier with `?webgputier=desktop` (slots = the adapter's per-stage sampled-texture/sampler limit,
  capped at 32) or forces a slot count with `?webgpuslots=N`; the console prints
  "[gfx] WebGPU texture slots N (adapter binds M per stage)". Only in that tier: desktop shader paths,
  `Renderer3D::vsmBackend` (Metal, Vulkan, WebGPU desktop tier), and 2D array textures are advertised
  (`supportsTextureDimension(Texture2DArray)`), so the default web tier keeps the shader paths its WGSL pack was
  recorded with. Slot index is not binding count: the VSM receiver uses slots 25/26 but binds under 16 textures,
  so it also runs on an adapter that binds 16 per stage when the slot count is forced.
- **Backend.** `GfxWebGPU`: 2D array textures (create with packed layers, `updateTextureRegion` per mip/layer,
  2DArray views on D2Array bindings), `drawIndexedChecked` (WebGPU's base vertex is the canonical ABI),
  `supportsPersistentDepthAtlas`. Without `drawIndexedChecked` the receiver-feedback pass and the caster pages
  silently refused every draw.
- **Shaders.** Web builds carry no MSL; the VSM source injectors (`SunShadowSamplingShaders.h`) now skip their
  Metal edits on an empty MSL source instead of refusing the variant (`onceMsl`). Native builds are unchanged.
  Pack: 30 graphics programs (+5: receiver feedback, page clear, caster depth, VSM model receiver).
- **Checked** (headless Chromium, SwiftShader, `webgpu-gi.html?gi=off&prisma=1&vsm=1&webgpuslots=32`, play mode):
  admitted, 8 of 8 model draws through the VSM receiver, 0 pipeline fallbacks, receiver feedback 98 requests,
  180 resident pages, no pack misses. Against the conventional high shadow map (`&shadows=high`) the frame
  differs in 0.04% of pixels by more than 8/255 (PSNR 50.4 dB): the VSM shadow edge is sharper. Captures
  `docs/evidence/webgpu-render-tier/vsm-on.jpg`, `vsm-vs-shadowmap.jpg` (left VSM, right shadow map).
- **Chrome on Mac** (Chrome 159 headless, Apple M3 Ultra / Metal, `&gfx=webgpu&webgpuslots=32`): "texture slots 32
  (adapter binds 16 per stage)", VSM admitted, 8/8 model draws, 0 fallbacks, 164 resident pages. Hi-Z 48 of 80
  commands culled. `webgpu-orca.html`: 236 of 240 ticks applied from the GPU, 1 solved on the CPU, checksums equal,
  no device loss. The adapter binds 16 textures per stage, so `webgputier=desktop` alone keeps 16 slots (no VSM);
  forcing 32 slot indices is safe for these programs because each binds fewer than 16 textures.
  `pages rendered/published` are per-frame counters: 0 on a steady frame whose pages are all resident.
  Tint warns "code is unreachable" in the Hi-Z indirect partition kernel (harmless).
- **Not yet:** Safari, Firefox, Chrome on Android; the game client's VSM entry stays Metal/Vulkan only.

## W7 result (2026-12-13): Studio, MCP, skill, devlog

- **Project setting.** game.json `"graphics": {"web": "webgpu" | "webgl2"}` (no web key = auto) and the pack at
  `<project>/webgpu/shaders.wgslpack`. `tools/aiversebuild/WebGraphics.h` turns both into the web build's CMake
  variables: auto + pack -> `AIVERSE_WEBGPU=ON` + `AIVERSE_WEBGPU_PACK` (WebGPU by default), no pack -> WebGL2
  only, webgl2 -> no WebGPU code. aiversebuild prints the choice ("Web graphics: ..."). The pack is not game
  content: aiversebuild leaves the root `webgpu/shaders.wgslpack` out of content.rpak and out of the loose
  `--no-pack` content folder of desktop and mobile builds (CTest `aiversebuild_content_skips_wgslpack`).
- **MCP.** Editor op `web_graphics` (`{}` reports mode, pack presence and size; `{mode}` saves, a string
  `graphics` becomes per-platform entries so desktop/Android keep their backend; `expectedManifest` guard).
  Test `tools/mcp/test_web_graphics_stdio.py`.
- **Studio.** Build window, target Web: card **Web graphics** (backend select, pack state, warning when WebGPU is
  asked without a pack), `studio.buildWebGraphics` + `studio.buildInfo.webGraphics`. Captures:
  `docs/evidence/webgpu-web/studio-web-graphics-{pack,nopack}.png`.
- **Skill** `skills/visuals/aiverse-webgpu/SKILL.md` (catalog regenerated). Devlog entry `2026-12-13-webgpu-web`,
  roadmap `webgpu-web` done, `webgpu-render-tier` planned for 4.2.0.

## Device check fixes (2026-12-13, after the Mac/A05s run of templates/mushrooms)

- **Missing UI in the menu** (title, "How to play", "Difficulty" absent on Chrome Metal and the A05s): the WebGPU
  backend stores targets in GL row order (WGSL negates clip y) but set viewport and scissor rects in top-down
  order, so every clipped UI widget drew into the mirrored strip. `setViewport`/`setScissor` now flip y like GL
  (`passH - (y + h)`). Regression: `webgpu-smoke` clips a 16 px corner and reads it back
  (`scissor=[top-right, bottom-right]` in `tools/webgpu/smoke.mjs`; it FAILs without the fix).
- **Pack misses on phones** (A05s match fell back to WebGL2): touch devices pick the mobile tier and portrait
  layout, whose programs a desktop recording never compiles. `record_misses.mjs --mobile 1` records as a phone
  (412x915 portrait, touch, coarse pointer); `MOBILE=1 tools/webgpu/record_pack.sh ...` adds those runs, and the
  loop now repacks whenever a run still misses (pairs written by an earlier run used to be skipped). Mushrooms:
  56 -> 71 programs, 0 misses on desktop and phone emulation. **Record every game with `MOBILE=1`.**

## Mobile bandwidth (2026-12-13, A05s match ~37 fps on WebGPU vs ~59 on WebGL2)

Measured with `?webgpustats=1` (phone emulation, mushrooms match): ~34 draws, 20 pipeline switches and
~2.9 passes per frame, 2.6 Mpx screen. CPU command cost is negligible; the WebGPU path paid for extra memory
traffic that WebGL2 does not have, and that costs most on a tiled mobile GPU such as the Adreno 610:
- **No present blit.** Screen passes draw straight into the canvas texture, still in GL row order, and
  the canvas is shown flipped with CSS `transform: scaleY(-1)`. That removes one screen-sized read plus one
  screen-sized write per frame. Pointer and touch coordinates come from the element's bounding box, which
  the transform does not change. A mouse click in the menu was checked on both backends. Captures copy the
  canvas texture: the canvas is configured with CopySrc only while a capture is pending, and BGRA is swizzled.
- **Screen depth** is Depth24Plus (it was Depth32Float). Its store is skipped until a screen pass loads depth.
  The engine's "resume" passes do load it, so in the mushrooms match the store comes back about 1 s in; the
  log says "screen depth is stored from now on".
- **A/B switches for device measurements:** `?webgpublit=1` brings back the old back buffer and blit.
  `?webgpudepthstore=1` always stores depth. `?webgpustats=1` prints command counts every 120 frames, plus
  GPU ms per pass kind (screen/target/depth/blit) through timestamp queries when the browser has them.
- Shader precision is not the cause: GfxGL compiles `precision highp float`, the same as WGSL f32.

## Device policy (2026-12-13): WebGL2 by default on Adreno 6xx and older

Measured on a Samsung A05s (Chrome 158, Adreno 6xx, 2.11 Mpx) with main 64788d8b: the mushrooms match ran
35.8 fps on WebGPU and 59.9 fps on WebGL2. GPU time per frame was 23.7-24.8 ms, almost all of it in the screen
pass. Shadow/target passes took about 0.05 ms, and the old blit path measured 34.5 fps, so present and depth
traffic are not the cause: the browser's WebGPU path on this GPU is slower at the same fragment work.
So in **auto** mode (no `?gfx=`, no game.json `graphics.web`) the page declines a WebGPU adapter whose
vendor/architecture/description names a Qualcomm Adreno of generation 6 or older, and starts on WebGL2.
- The policy is `platform::webGPUAutoPrefersWebGL2` (GraphicsSettings.h; tests in tests_gameplay_kits
  graphics_setting). It is passed into `gfx::requestWebGPUDevice` as an adapter filter.
- It does not apply to Adreno 7xx+, the laptop Adreno X1, Mali, Apple or desktop GPUs. These are not
  measured slower and keep WebGPU.
- `?gfx=webgpu` or game.json `"graphics": {"web": "webgpu"}` skips the policy. The console says
  "WebGPU adapter ... declined: Adreno 6xx or older ...".

## Quality ladder in the pack (2026-12-14)

- **Problem.** On a OnePlus Nord 2 (Mali-G77 MC9, Chrome 158, Android 13) with a `MOBILE=1` pack the match
  started on WebGPU, but at ~13.9 s the adaptive quality governor took its first step down and the page logged
  "WGSL pack misses a program (stale pack); reloading on WebGL2". The recorder runs in headless desktop
  Chromium, where frames are fast and the governor never steps down, so the programs of the lower shadow /
  light / material tiers were never recorded. With the governor kept from stepping, the same phone stayed on
  WebGPU (48.1 fps against 36.9 on WebGL2).
- **Fix.** `record_pack.sh` records every query (and with `MOBILE=1` every device) a second time with
  `&adaptive-fake-ms=40`: the client sets `AIVERSE_ADAPTIVE_FAKE_MS` from it, every frame counts as slow, and
  the real governor walks its whole ladder down from the start tier, one rung at a time. These ladder runs last
  150 s. The URL switch is the web form of the existing testing variable; players never pass it.
- **Guard.** `aiverse_tests` case `lighting_quality_governor_pack_ladder` reads `ladder_load_ms` and
  `ladder_seconds` from the script and checks that, from every start tier the client can pass, the governor
  reaches the floor (shadows low, lights low, materials low) within the run minus 60 s of loading. A new rung
  or slower stepping that no longer fits fails the test.
- **Limits.** The recorder walks down from the tiers the headless page starts with (desktop, and phone
  emulation with `MOBILE=1`). A device that starts at a combination off that path, or a player who picks tiers
  in the pause menu, can still reach programs the pack lacks; the page then reloads on WebGL2 as before (W5).
  That reload stays: the game client cannot re-initialise in place.

## Stages

W0 translator spike (done) · W1 skeleton + fallback (done) · W2 drawing (done) · W3 WGSL pack (done) · W4 compute and twins in
the browser (done) · W5 GPU timers, WebGPU by default, device checks (done) · W6 compute GI / shadows / GPU culling (4.2: W6a resident compute + GI, W6b GI page, W6c GPU-authored draws, W6d async ORCA twin, W6e Hi-Z, W6f VSM done; Chrome on Mac checked) ·
W7 Studio, MCP, skill, devlog (done).

## 5.0 browser twin verification

Build `aiverse_compute_gpu_web` with `AIVERSE_WEBGPU=ON` and place the current
`shaders.wgslpack` next to `compute-gpu-web.html`. Run the recording tool
in strict mode to test the 21 current families, including GI and ORCA.
In Release and MinSizeRel with SIMD and size optimization, the test page
limits LLVM link-time optimization to O1 for Emscripten's JS exceptions.
This keeps vector arguments out of JS exception calls during Asyncify
rewind. The neural fixtures use a 2 MiB regular stack, separate from the
1 MiB Asyncify buffer. Game targets retain their normal link options.
The Mac check below uses installed Chrome through Playwright.

```sh
node tools/webgpu/record_misses.mjs --dir "$WEB_BUILD" --corpus "$CORPUS" \
    --channel chrome --check-twins 21 --require-adapter metal --seconds 240
```

The count is explicit so a stale page with fewer families cannot pass. For a
focused run use e.g. `--query '&only=noise' --check-twins 1`. Omit
`--require-adapter` on a portable run, and record the actual device in its report.
Mac tools request Metal by default. Windows uses ANGLE D3D11 and Linux uses
ANGLE Vulkan. A software adapter run does not establish hardware parity.

The verifier rejects missing shader programs, missing or duplicate results,
failed or skipped families, page exceptions, timeouts without a complete
summary, and a mismatched device when one was requested. Missing kernels are
still recorded for translation. Repeat the check after updating the pack.
A normal recording run without `--check-twins` keeps its previous exit policy.

## Shipping the pack (5.0)

Headless Linux CI uses SwiftShader for both ANGLE and Vulkan to keep the canvas
and device on the same backend ([Chromium 575926500](https://issues.chromium.org/issues/575926500)).
The recorder forwards graphics and compute misses before page navigation and
continues polling older builds. A recording that
falls back to WebGL2 must stop before translation. Web players still fall back
when their device does not support WebGPU. The standard WebGL build also checks
the client without the optional FX module, which reports zero particle counters.

A web build starts on WebGPU only when it ships a pack recorded from the same build configuration
(W3, W5). Three scripts make this a release step instead of a manual one:

- `tools/webgpu/build_tint.sh $OUT` builds the Tint command line tool with the SPIR-V reader from a pinned
  Dawn release tag (`DAWN_TAG`), without Dawn backends, samples or tests. CI caches `$OUT` keyed on the script.
- `tools/webgpu/ship_pack.sh record $AIVERSEBUILD $PROJECT $TINT $GLSL_TOOL $WORK [aiversebuild args]` builds a
  copy of the project with `graphics.web = "webgpu"` (the project's own game.json is untouched), records it
  with `MOBILE=1 record_pack.sh` (menu and `&map=0&spectate`, desktop and phone, including the quality ladder)
  and writes `<project>/webgpu/shaders.wgslpack`. The next ordinary `aiversebuild --target web` run then
  builds WebGPU by default and copies the pack next to `index.html`. Pass the same aiversebuild arguments
  (for example `--portable-paths`) to both runs so the shader texts match.
- `tools/webgpu/ship_pack.sh verify $WEB_DIR $WORK` opens the shipped page as a player (no `?gfx=`) on
  desktop and phone profiles, in the menu, in a match and down the quality ladder, and requires
  `settled: webgpu` each time. A program missing from the pack would reload the page on WebGL2 and fail
  the check. The same build without its pack must settle on WebGL2.
- `tools/webgpu/record_twins.sh $DIR $CORPUS $TINT $GLSL_TOOL $FAMILIES` records the compute kernels of
  `compute-gpu-web.html` from an empty pack (one missing kernel per family per run, so it repeats until a
  run finds nothing new) and then runs the strict twin verdict for exactly those families.

The release workflow (`.github/workflows/release.yml`, job `web`) records, ships and verifies the sample
game's pack on every release. The CI job `web-webgpu` runs the same steps on every push, then the twin page
on SwiftShader for the families that pass on a software adapter (`TWIN_FAMILIES`). SwiftShader shows that
translation, packing, shipping and the player fallback work. It does not establish hardware parity: the
full 21-family verdict still needs Chrome on a hardware adapter (Metal on a Mac, see above). CTest
`webgpu_ship_pack` checks the scripts with stub tools (no browser, Emscripten or Tint).

## Extending a format 2 pack with missing compute programs

Use a separate compute-only corpus when testing the twin page. Keep the
original pack and test the result in a copy of the web build. Start with
the pack from the same shader toolchain and runtime. The recorder can
report just the first missing kernel in a family. Repeat after each batch
until the strict verdict passes. A numerical failure with no misses needs
a fixture or algorithm investigation.

```sh
node tools/webgpu/record_misses.mjs --dir "$WEB_BUILD" --corpus "$COMPUTE" \
    --channel chrome --check-twins 21 --query '&log=1' --seconds 195
# When there are misses, translate and extend, then repeat the command above.
python3 tools/webgpu/wgsl_corpus.py --corpus "$COMPUTE" --out "$WGSL" \
    --tint "$TINT" --glsl-tool "$GLSL_TOOL"
python3 tools/webgpu/wgsl_pack.py --wgsl "$WGSL" \
    --base-pack "$WEB_BUILD/shaders.wgslpack" --out "$WEB_BUILD/shaders.wgslpack"
```

The check returns a failure while a kernel is missing. The corpus is still saved.
For a Metal run add `--require-adapter metal`. Use a SPIR-V-enabled Tint.
In extension mode a rejected translation, conflicting compute key or invalid
format 2 record fails before replacing the output. Each existing graphics
pair stays mapped to its original modules. Identical WGSL text reuses the
existing module. Reapplying the same translations leaves the pack unchanged.
For a translator change, regenerate the full corpus and pack with the new toolchain.
