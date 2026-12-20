# Walk mode on the web: URL parameters, recipe keys, stills

`aiverse_renderbench --walk` is the first-person host behind the engine museum and external walk-through
demos. This page lists what a scene recipe (`scene.json`) and the page URL can change without patching
`apps/renderbench`, and how to take a fixed-view still for before/after comparisons. Added for 4.1.0
after the external demo reports #484, #485 and #486.

A copyable external project with this setup (CMake preset `web-walk`, starter scene, local server, GitHub Pages
workflow): [examples/web-walk-project](../examples/web-walk-project/README.md).

## Static hosting

`python3 tools/web/stage_static.py <build dir> <site dir>` splits `index.data` into 8 MiB content-addressed,
integrity-checked parts, adds a service worker that supplies COOP/COEP on hosts that cannot send headers
(GitHub Pages; one reload on the first visit), `_headers` and `.nojekyll`. `tools/web/serve.py <dir>` serves a
build locally with the headers; `--no-isolation` imitates GitHub Pages.

Standalone player builds without activation pre-JS preload index.wasm and index.data
as anonymous fetches in the document head. The stager removes these raw hints
before splitting the archive so the browser never requests both representations.

The static loader preloads JS and WebAssembly concurrently with the integrity-checked data parts
after isolation succeeds. It reads the manifest embedded in the entry HTML. Keep startup.json for
old pages. The script executes only after the archive has passed size and integrity checks.

Use `--gzip` with stage_static.py for a host that supports precompressed files (for example
`gzip_static on` with Nginx). It writes smaller .gz variants of the runtime, shader pack and parts.
Keep the originals. Serve the original URLs with Content-Encoding gzip for accepting clients,
Vary Accept-Encoding, and the original MIME type, especially application/wasm. Do not double-compress.
On a plain file host leave the switch off. Cache content-addressed parts as immutable. Revalidate
the entry HTML, scripts and other unhashed files on deploy.

For Brotli-capable hosts install the `brotli` command and stage with both
`--brotli --gzip`. The two options work independently. Brotli quality 10 takes
extra build time. Enable static Brotli negotiation on the host and serve .br
variants with Content-Encoding br at the original URLs. Keep gzip and original
files for other clients. The local HTTP/1.1 preview negotiates both formats and
uses representation-specific ETags to revalidate files after a rebuild.
GPU-TWIN: exempt — packaging, browser hints and HTTP I/O.

Preview locally with `python3 tools/web/stage_static.py "$PLAYER" "$SITE" --gzip` then
`python3 tools/web/serve.py "$SITE"`. The preview server negotiates fresh compressed files and
revalidates cached responses, so rebuilding can replace a file at the same URL.
The web map loader reuses the camera footprint within the initial scan. It finishes the progress
bar once models, shaders and splash images are ready. Boot minimum display time and shader warmup
settings are unchanged. GPU-TWIN: exempt — asset queue control and HTTP delivery.

## Toolchain

One Emscripten version: `platform/web/emscripten-version.txt` (CI and releases use the same one).
Configuring with another major version stops with the `emsdk install` command to run; another minor
version only warns. `-DAIVERSE_ALLOW_UNTESTED_EMSCRIPTEN=ON` turns the stop into a warning.

Minimal web configure for a walk scene (content folder holds `scene.json` and its models):

```sh
emcmake cmake -S <engine dir> -B build-web-walk -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DAIVERSE_ENABLE_PHYSICS=ON -DAIVERSE_BUILD_RENDERBENCH=ON -DAIVERSE_BUILD_CLIENT=OFF \
  -DAIVERSE_BUILD_EDITOR=OFF -DAIVERSE_BUILD_TOOLS=OFF -DAIVERSE_BUILD_TESTS=OFF \
  -DAIVERSE_CONTENT_DIR=<content dir>
ninja -C build-web-walk aiverse_renderbench
```

The content folder is preloaded into `index.data` at link time. Every file in it (and in
`engine/assets`) is a link dependency, so editing `scene.json` or a texture and running `ninja` again
relinks; no need to delete `index.html`. Only the link step runs, not the C++ compile.

### Startup smoke test

After a toolchain change (or any build you are about to publish), check that the Wasm runtime, heap views,
cross-origin isolation, WebGL2 and shader linking work in a real browser, on a cold and a repeat visit:

```sh
python3 tools/web/serve.py "$BUILD_ROOT/web-walk" --port 8000 &
node tools/web/smoke.mjs --url http://127.0.0.1:8000/ --json smoke.json
```

It prints the time to the first interactive frame for both visits and exits 1 on a page error, a WebGL error or
no interactive frame within `--timeout`. Known failures come with the fix, for example a custom host reading
`Module.HEAPF32` after an Emscripten update (export the heap views it reads with
`-sEXPORTED_RUNTIME_METHODS=HEAPF32,HEAPU8`), the Emscripten 3.1.x `timeout_high` failure, missing COOP/COEP,
or a wrong `.wasm` MIME type. For a custom host without the renderbench `[init] warm-up` line, ready means
`Module.calledRun` and a WebGL2 canvas; pass `--ready '<regex>'` for your own console line.
`tools/agents/consumer_check.py --target web` checks the installed `emcc` against the tested version first.

## URL parameters (web)

`platform/web/shell.html` turns `?key=value` into `--key value`. The walk entry accepts:

| Parameter | Effect |
|---|---|
| `profile=baseline\|hdr\|full\|low` | Render profile. Without it the recipe's `webProfile` is used, else `hdr`. |
| `start=x,y,z[,yaw[,pitch]]` or `start=<pose>` | Spawn position in metres (feet on the ground), yaw and pitch in degrees, or a named pose from `walk.poses`. Replaces `walk.start`, `walk.yawDegrees`, `walk.pitchDegrees`. |
| `tier=0\|1\|2` | First graphics tier (Low, Medium, High), also on touch devices. |
| `still` | No `walk.bodyCam` motion (steady review). Stills (`capture`) are always steady. |
| `stats` | Performance overlay (also recipe `walk.stats`): frame pacing p50 / p95, CPU sections of the frame, GPU time per pass where the device has a per-pass GPU timeline (not WebGL2: the overlay says so), texture memory. |
| `texture-mib=N` | Texture budget of the main model in MiB (also recipe `textureBudgetMiB`): larger RGBA8 images are halved before upload until the estimate fits. See "Texture memory". |
| `capture[=path]` | Take one still and stop (see below). |
| `capture-frames=N` | Walking frames before the still (default 120). |
| `freeze-time=seconds` | Hold the scene clock (animated lights, water) for comparable stills. |

Any other parameter prints `URL parameter --x ignored` in the console. Native runs take the same
names as command-line options (`--start`, `--tier`, `--stats`, `--texture-mib`, `--capture`, `--capture-frames`).

## Recipe keys

All keys and their ranges: [renderbench-scene-reference.md](renderbench-scene-reference.md). Check a recipe
offline, every problem in one pass: `aiverse_scene_check <scene.json> [--profile full]` (built with
`AIVERSE_BUILD_TOOLS`). renderbench prints the same list as `[recipe] error|warning ...` at load.

Added for walk demos:

| Key | Effect |
|---|---|
| `webProfile` | Default render profile on the web. `volumetricLight` and the screen-space pass need `full`. |
| `walk.graphicsTier` | Default graphics tier 0..2 on every platform. Touch devices stay on Low unless `?tier=` is given. |
| `walk.title` | Subtitle on the loading screen (default "Engine museum"). |
| `walk.help` | Text under the control bar (replaces the museum key help; `""` = none). |
| `walk.controlBar` | `false` hides the control bar (number keys still switch tier / time of day). A capture without the bar is a cleaner regression still. |
| `walk.hideBarWhenLocked` | Show only the crosshair while mouse-look is captured. |
| `walk.crosshair` | `false` removes the centre dot. |
| `walk.bodyCam` | Worn-camera motion: look lag, footfall dip, stride sway and roll, landing spring, lean into strafes, breathing and hand tremor. Keys (all optional): `strideLength` 0.74 m, `bob` 0.032 m, `runBob` 1.7, `sway` 0.022 m, `rollDegrees` 1.6, `joltDegrees` 0.9, `breathDegrees` 0.35, `tremorDegrees` 0.22, `lagSeconds` 0.075, `landDip` 0.09 m, `leanDegrees` 2.2, `enabled`. Presentation only; off with `?still`, `--capture`, the autopilot or `AIVERSE_BODYCAM=0`. |
| `autoExposureEnabled` | `true` turns on PRISMA auto exposure for this scene (the switch is otherwise the `AIVERSE_PRISMA_AUTO_EXPOSURE=1` environment variable, which a web page cannot set). The environment variable still wins. |

## Settings that do not apply

A recipe key that the chosen profile or environment switches off is printed as
`[recipe] <key> <reason>; ignored` and listed in the report under `ignoredSettings`. Covered:
`volumetricLight` outside `full`; `postfx`, `planarMirrors`, `virtualTextures`, `probeGI`,
`staticPointShadows`, `staticPointBounce`, `terra` in `low`; a `postfx` `autoExposure` effect without
`autoExposureEnabled` or without HDR.

## Fixed-view stills

`?start=...&capture` (native: `--start ... --capture out.ppm`) spawns at the pose, walks nowhere for
`capture-frames` frames, waits for dynamic GI to converge (at most four times as long), saves the frame
and ends the run. The log says `[capture] walk still after N frames (dynamic GI converged|off|NOT
converged: frame limit)`; the report records `walkCaptureFrames` and `walkCaptureGiConverged`.

On the web the still stays in memory: the page gets `window.aiverseCapture` (PPM bytes), an
`aiverse-capture` event and the console line `[capture] ready`. A browser test can wait for that line
and read the bytes:

```js
await page.goto(url + '?start=0,0.05,3,0&tier=2&capture&capture-frames=60');
await page.waitForEvent('console', m => m.text().startsWith('[capture] ready'));
const ppm = await page.evaluate(() => Array.from(window.aiverseCapture));
```

Software GL (headless Chrome with SwiftShader) runs at a few frames per second: keep `capture-frames`
low there and compare stills from the same GPU only.

## Texture memory

Large textures can exhaust GPU memory on phones and small laptops. One texture budget covers the main model,
the additions (`models`) and the streamed models, estimated as RGBA8 with a full mip chain:

- `?texture-mib=N` (native `--texture-mib N`; 0 turns it off), else
- recipe `textureBudgetMiB`, else
- on the web, automatic from `navigator.deviceMemory`: 2 GiB or less gets 128 MiB, 4 GiB or less 256 MiB, more
  none. Browsers without it (Safari) get 256 MiB on touch devices and none on desktop.

Models take their share in load order (main model, additions, streamed). Each one is first brought down to the
size limit chosen so far, then its largest RGBA8 images are halved (2x2 box filter) until it fits what is left.
This happens before the model's first upload, so no texture is bound before its mips exist and nothing resident
is replaced mid-walk; earlier models can keep more detail than later ones. KTX2 / DDS block-compressed and HDR
images are kept and counted. The console prints the budget and its source and one `[textures] <model>: A -> B MiB`
line per reduced model. The report has `textureBudget` (source, before / after, size limit, per model). `?stats`
shows the resident total.

Example: a 21.3 MiB main texture and a 21.3 MiB addition with `?texture-mib=8` give 5.3 MiB (1024 px) +
1.3 MiB (512 px) (`docs/evidence/web-walk-iteration/texture-budget-shared.png`); with an emulated
`deviceMemory` of 2 the automatic budget is 128 MiB. `docs/evidence/web-walk-iteration/stats-texture-budget.png`
compares a still with and without a budget from the same pose.

## Regression captures

Name the poses you check in the recipe and capture them before and after an edit:

```json
"walk": {"poses": {"entry": [0, 0.05, 3, 180, 0], "back-wall": [0, 0.05, -1, 0, 5]}}
```

Each pose is `[x, y, z, yawDegrees?, pitchDegrees?]` (feet position). `?start=entry` (native `--start entry`)
spawns there; numbers still work. With `?capture`, the page gets the still as `window.aiverseCapture` and,
when the run ends, the run report as `window.aiverseReport` (`walkPose`, `walk.framePacing` p50 / p95,
`gpuTimingSupported`, `gpuPasses`, `dynamicGiConvergenceMs`, `lightCacheChangedInputs`).

```sh
python3 tools/web/serve.py "$BUILD_ROOT/web-walk" --port 8000 &
node tools/web/walk_regress.mjs --url http://127.0.0.1:8000/ --poses entry,corner,back-wall,left-wall --out regress/before
# edit, rebuild
node tools/web/walk_regress.mjs --url http://127.0.0.1:8000/ --poses entry,corner,back-wall,left-wall --out regress/after --compare regress/before
```

Per pose it prints frame pacing p50 / p95 (wall-clock frame intervals while holding the pose, not GPU time),
whether GPU timing is available, the image difference against the earlier run (PSNR, changed pixels) and
any WebGL or page errors; `summary.json` holds the same for agents. It exits 1 when a pose fails. Compare runs
from the same browser, window size and device. Needs Node and Playwright (`npm i playwright`). Symptom table
and what each edit rebuilds: [web-lighting-troubleshooting.md](web-lighting-troubleshooting.md).

### Pose regressions in CI (own Mac)

On every push to `main`, `.github/workflows/perf-regress.yml` builds native renderbench (Release, arm64) on the
own Mac runner and runs `tools/perf/pose_regress.py`: every recipe under `examples/` and `demos/` with
`walk.poses` is captured once per pose (`--start <pose> --capture --freeze-time 0.5 --output`), then frame
pacing and the still are compared with the baseline stored on that Mac. The job fails when a pose fails to
capture, the image changes (PSNR below 40 dB or more than 0.5 % of pixels differ by more than 8) or frame
pacing grows (p50 by more than 10 %, p95 by more than 20 %, and by more than 1 ms). After an intended change,
dispatch the workflow with `update_baseline`; nothing else replaces the baseline. Run it locally the same way:

```sh
python3 tools/perf/pose_regress.py --renderbench "$BUILD_ROOT/aiverse_renderbench" --out perf/current \
    --baseline perf/baseline [--update-baseline] [--scene examples/web-walk-project/scene/scene.json]
```

### Stale baked light

The automatic light cache (`staticPointLightGrid`) is keyed by the light recipe and the whole content of every
scene geometry file, so a vertex reorder with the same byte count bakes again. When the cache misses, the console
lists what changed (`light cache: stale geometry /room.bin: content changed, same size …`) and the report has
`lightCacheChangedInputs`. `AIVERSE_LIGHT_CACHE=off` skips the cache; deleting the scene's `.cache` directory drops
old bakes.

## Dynamic GI on WebGL2

WebGL2 has no compute shaders, so `dynamicGI` runs on the CPU backend there (one cascade, no scrolling).
Each frame traces at most `maxProbesPerFrame` probes within `cpuBudgetMs`. The default cap is 4, raised
with the grid (probes / 240, at most 64); set it explicitly (1..1024) for large grids. Convergence takes
about probes ÷ probes per frame ÷ frame rate: a 24×4×16 grid (1536 probes) at 4 per frame and 30 fps needs
13 s, and at the 1 fps of software GL several minutes.

- Progress is logged every 10 %: `[gi] CPU probes 98/192 traced (50%) at 25.7 s, 4 per frame at most`.
  The report has `dynamicGiProgress`, `dynamicGiMaxProbesPerFrame` and `dynamicGiConvergenceMs`.
- Walk mode shows GI only once every probe has converged. `"showWhileConverging": true` presents the
  partly traced CPU atlas instead, so bounce light fills in while you walk.
- GI sources are separate from the direct light: `dynamicGI.sunIntensity` and `skyIntensity` default to 0,
  and the direct `sunIntensity` does not feed GI. Set them to the direct values for a physical balance;
  `indirectIntensity` (0..16, default 1) then scales all bounce light (sun, sky and point lights) without
  touching the direct sun. Use it instead of doubling the GI sun.
- `probeGI` cannot be combined with `dynamicGI`.
