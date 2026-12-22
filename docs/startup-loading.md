# Client asset loading

The standalone client initializes shared presentation services at boot and defers unit models
and sprite sheets until a map is selected. The editor also defers type loading, while the
standalone model viewer keeps eager loading. `GameView::setDeferredLoading(true)` must precede
`init`; `loadType` is idempotent and resolves the visual definition (model variants,
attachments, stages and sprite sheet). The editor additionally calls
`setDeferAppearanceVariants(false)` so a selected type still exposes all its appearances.
Clients retain streaming alternatives according to `view.streaming.initialModels`.

After simulation setup the client collects distinct Unit types from the whole world, including
fog-hidden units. It does not trim simulation rules, script definitions, production or reinforcements.
On native platforms model reads, image decoding, geometry preparation and skeletal animation
baking run in an independent worker with a checked project reader. The render thread polls without
waiting, uploads the completed model and finalizes type appearances with an 8 ms budget between
types. Progress includes completed model files within a type, and the current filename is shown.
The web build uses cooperative per-type loading without threads. GPU uploads, native adapter
finalization and shared terrain/effects/audio/UI initialization remain on the render thread; a
large upload or native asset can exceed the budget.

New types created later by scripts, production, saved states or building previews are loaded on
first use. Existing assets remain cached across maps. Escape cancels offline map loading. Network
sessions continue pumping while the initial visual queue is processed. Hosted editor loading draws
into the host target rather than replacing the desktop framebuffer.

Native client adapters can use `typeAssetLoader_` to prepare additional per-type presentation
resources in the same queue. They must also handle types first seen later at runtime.

## Diagnostics

`[loading] map=... types=N/M` reports the actual initial queue. Completion logs distinguish map
asset preparation from the first rendered menu/map frame. `AIVERSE_BENCH_STARTUP=1` exits after
that first frame. `AIVERSE_EAGER_LOADING=1` restores eager type loading for same-binary A/B checks.
`AIVERSE_LOAD_TRACE=1` logs render-thread type finalization costs.
Use identical content, seed, resolution, splash mode and machine load. `AIVERSE_SPLASH=off`
removes the branding minimum delay but does not disable the map asset progress screen.

Test target: `aiverse_deferred_loading_tests` (subset, idempotence, runtime type, missing file,
reinitialization, eager editor behavior). Also run the native game client and inspect loading and
completed map screenshots. A single GPU upload or native asset finalization may still cause a short hitch; numbers from a
warm OS cache must not be described as cold disk results.

## Editor asset residency (macOS, Windows, Linux)

The editor **no longer uploads every type in `rules.json` at startup**. The Scene view loads
actual map object types and generated world-preview types on demand; the model inspector,
material-type browser, preview ghosts, and `model_info` load their selected type even if it
does not occur in the map. Once a type is selected, **all variants** are immediately available.
Hidden map objects are retained so changing editing layers does not repeatedly reload models.

Every five seconds the editor checks for models no longer referenced by retained types.
Unused preview-only types are eligible for release after **15 seconds**. A button in
**Статистика → Память ассетов** triggers the same safe sweep (does not bypass the grace
period). No eviction takes place during editor play/client-host sessions.
Changes to a model or rules continue to reinitialize the view normally; textures shared
between retained models remain alive. Unreferenced GPU texture leases and decoded
CPU image-cache entries are cleared during a type-residency trim (pending users
of shared decoded pixels still keep their own references).
Sprite/terrain/custom renderer caches have their
own lifecycles and are **not covered by this model eviction policy**.

**A/B rollback:** launch with `AIVERSE_EDITOR_EAGER_MODELS=1` to restore the old
editor behavior without reverting code. This setting affects only the editor; the
standalone client still uses `AIVERSE_EAGER_LOADING` to configure its asset loader.

The Statistics tab distinguishes **GPU pool occupied / allocated bytes**, pooled and
cached model counts, loaded types, decoded CPU image-cache bytes and number of shared
GPU textures. It intentionally does not call the total application memory from these
values: dedicated geometry, texture sizes, render targets, terrain, sprites, FX, OS
allocations and driver overhead are not included. Compare pool stats after the same
project/map has opened and all visible assets are loaded. When testing, also verify
an out-of-map type in the Model inspector, switching maps, play mode, renderer
A/B, model variants, and reopening a type after the trim interval.

```sh
cmake -S . -B build-metal -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES=arm64 \
  -DAIVERSE_BUILD_EDITOR=ON -DAIVERSE_BUILD_TESTS=ON
cmake --build build-metal --target aiverse_editor aiverse_deferred_loading_tests -j8
ctest --test-dir build-metal -R '^aiverse_deferred_loading_tests

A game can set `loading.initialModelsPerType` and an explicit `loading.streamTypes` ID array
in game.json. The client applies `view.streaming.initialModels` to those presentation types.
For array model definitions this keeps one appearance per unique file, up to the limit, at
map startup. Remaining choices append during play, with native CPU preparation in a worker
and a cooperative 2 ms main-thread finalization budget. Individual GPU uploads may exceed it.
Existing entity choice indices and animation state stay unchanged; newly seen entities use
the expanded pool. The editor keeps all choices **for each requested type**. Other types are not eagerly uploaded.
`AIVERSE_STREAM_MODELS=off` disables the manifest policy for same-binary comparisons.
`[streaming]` logs queue size and the simulation tick when background work finishes.

## Shared textures and spatial loading

`ModelTextureCache` shares external model images by normalized content path. CPU decoding is
synchronized and bounded by a 64 MiB LRU; models hold shared immutable pixel data until upload.
GPU textures are shared per path and sampler settings; explicitly trimming unreferenced model types can also release their now-unused GPU textures.
The cache is shared with native vehicle presentation and streamed WorldScene models.
Embedded GLB images remain model-owned: asset installers should externalize repeated textures.
`prepareModelUpload` computes tangents, shadow batches and material batches before worker
publication. Only GPU allocation/upload remains on the device thread.

`loading.initialRadius` opts into spatial type loading. The initial ring covers the camera
footprint plus a margin. `loading.typeRadii` supplies conservative extents for large models;
`loading.warmTypes` includes types dynamically spawned near the player (vehicles, people,
traffic light states). All simulation rules/entities remain present. Remaining map types load
in distance order and stay cached. A camera jump into an unready area pauses offline play and
shows progress instead of missing models. Individual uploads/native callbacks can exceed 2 ms.
`AIVERSE_FULL_MAP_LOADING=1` disables spatial selection for diagnostics.

## Asynchronous shader warmup

Spatial loading queues model material, shadow, instancing, skinning, LOD, outline and fade
pipeline variants while CPU asset jobs are running. On Metal, library and render pipeline
compilation use completion handlers. Callbacks write only privately owned results; device
resource pools and renderer caches are updated by polling on the render thread. Dropped Metal
jobs release their results without publishing handles. The loading screen waits for required
variants before play, with a localized shader preparation label. Other backends use the
synchronous default.
On Android GLES without `KHR_parallel_shader_compile`, a host that uses deferred builds
(`Device::setDeferredShaderBuild`) gets programs linked on a background thread with its own EGL
context; the device thread loads the result as a program binary at the first bind, and draws whose
program is still pending are skipped. `AIVERSE_GL_BUILD_THREADS` sets the number of threads (default 1,
0: off; on an Adreno 610 more threads were slower). Programs that a pass requires linked still build on
the device thread.
Metal HDR colour-target variants are also compiled asynchronously and must be ready before play.
Identical source/colour-space requests share a compiled Metal library within the device lifetime;
individual shader handles retain their normal independent ownership.
Unknown variants requested directly by rendering still compile synchronously. Non-model
render passes are not covered by this model warmup. Errors follow the normal renderer error path.

`AIVERSE_STREAM_TRACE=1` records frame intervals, CPU/background/world-update durations,
nearby missing types and readiness waits. It also logs uncached shader/pipeline variants.
These diagnostics measure content readiness, not pixel-perfect visibility or GPU residency.

## Build-time Metal compilation (macOS)

Release builds can remove runtime source compilation with `-DAIVERSE_PRECOMPILE_METAL=ON`.
The post-link step captures the actual startup variants, compiles each full source with the
Xcode Metal Toolchain into a content-addressed `.metallib`, then runs the client against those
exact libraries to create a host-GPU `MTLBinaryArchive`. A third launch requires both packaged
libraries and archive hits (`MTLPipelineOptionFailOnBinaryArchiveMiss`); missing or invalid
artifacts fail packaging. The stage needs a macOS GUI session and runs before signing/packing.
It is off by default for developer/headless builds. For content-only changes without a relink,
rerun the standalone command below before packaging. The default scenario is map index 0;
`AIVERSE_METAL_CAPTURE_MAP` selects another map. Native launchers with separately resolved content
set `AIVERSE_METAL_CONTENT_DIR` to that loose content folder.

Standalone equivalent:

```sh
python3 tools/metal/precompile.py --executable /path/AiverseGame.app/Contents/MacOS/AiverseGame \
  --content /path/resolved-content --work-dir /path/Builds/.temp/metal-precompile
```

Logs and compiler output are retained in a unique run directory. `engine/metal/manifest.json`
records source identities, artifact hashes, compiler version and platform. Full expanded source
(including HDR and material defines) determines the SHA-256 lookup key, so source changes cannot
silently pick an obsolete shader. The capture is scenario-based, not proof of coverage of all maps,
quality levels, effects or future material graphs. Uncaptured shaders use the existing async/sync
fallback. This stage currently captures graphics shaders, not compute kernels.

Libraries contain portable macOS Metal IR; the pipeline archive is GPU/OS-specific. Other GPUs,
OS upgrades or rejected archives may still compile pipeline binaries from the packaged IR.
No universal cold-start guarantee is implied. The runtime reads artifacts through the content
reader (including packs); archives are copied to a content-hashed temporary native file because
Metal's archive API requires a URL. Missing/corrupt artifacts retain the ordinary compilation path.
Generate artifacts before creating `content.rpak`; the opt-in CMake stage rejects an already-packed
content input. Runtime capture does not modify a signed bundle.

Diagnostics: `AIVERSE_METAL_PRECOMPILED=off` disables packaged artifacts for an A/B run;
`AIVERSE_METAL_REQUIRE_PRECOMPILED=1` rejects source compilation and archive misses for verification;
`AIVERSE_METAL_SOURCE_CAPTURE=<directory>` and `AIVERSE_METAL_ARCHIVE_CAPTURE=<file>` are build-only
capture switches. `[metal-assets]` reports unique loaded libraries, source misses and pipeline
requests. First-launch benchmarks must report whether strict mode was used and whether driver
caches were reset; warm build-machine driver state alone does not prove a portable cold start.
 --output-on-failure
./build-metal/AiverseEditor.app/Contents/MacOS/AiverseEditor
```

## Background appearance variants

A game can set `loading.initialModelsPerType` and an explicit `loading.streamTypes` ID array
in game.json. The client applies `view.streaming.initialModels` to those presentation types.
For array model definitions this keeps one appearance per unique file, up to the limit, at
map startup. Remaining choices append during play, with native CPU preparation in a worker
and a cooperative 2 ms main-thread finalization budget. Individual GPU uploads may exceed it.
Existing entity choice indices and animation state stay unchanged; newly seen entities use
the expanded pool. The editor keeps all choices. Other maps/types are not eagerly streamed.
`AIVERSE_STREAM_MODELS=off` disables the manifest policy for same-binary comparisons.
`[streaming]` logs queue size and the simulation tick when background work finishes.

## Shared textures and spatial loading

`ModelTextureCache` shares external model images by normalized content path. CPU decoding is
synchronized and bounded by a 64 MiB LRU; models hold shared immutable pixel data until upload.
GPU textures are shared per path and sampler settings, and live until the view shuts down.
The cache is shared with native vehicle presentation and streamed WorldScene models.
Embedded GLB images remain model-owned: asset installers should externalize repeated textures.
`prepareModelUpload` computes tangents, shadow batches and material batches before worker
publication. Only GPU allocation/upload remains on the device thread.

`loading.initialRadius` opts into spatial type loading. The initial ring covers the camera
footprint plus a margin. `loading.typeRadii` supplies conservative extents for large models;
`loading.warmTypes` includes types dynamically spawned near the player (vehicles, people,
traffic light states). All simulation rules/entities remain present. Remaining map types load
in distance order and stay cached. A camera jump into an unready area pauses offline play and
shows progress instead of missing models. Individual uploads/native callbacks can exceed 2 ms.
`AIVERSE_FULL_MAP_LOADING=1` disables spatial selection for diagnostics.

## Asynchronous shader warmup

Spatial loading queues model material, shadow, instancing, skinning, LOD, outline and fade
pipeline variants while CPU asset jobs are running. On Metal, library and render pipeline
compilation use completion handlers. Callbacks write only privately owned results; device
resource pools and renderer caches are updated by polling on the render thread. Dropped Metal
jobs release their results without publishing handles. The loading screen waits for required
variants before play, with a localized shader preparation label. Other backends use the
synchronous default.
On Android GLES without `KHR_parallel_shader_compile`, a host that uses deferred builds
(`Device::setDeferredShaderBuild`) gets programs linked on a background thread with its own EGL
context; the device thread loads the result as a program binary at the first bind, and draws whose
program is still pending are skipped. `AIVERSE_GL_BUILD_THREADS` sets the number of threads (default 1,
0: off; on an Adreno 610 more threads were slower). Programs that a pass requires linked still build on
the device thread.
Metal HDR colour-target variants are also compiled asynchronously and must be ready before play.
Identical source/colour-space requests share a compiled Metal library within the device lifetime;
individual shader handles retain their normal independent ownership.
Unknown variants requested directly by rendering still compile synchronously. Non-model
render passes are not covered by this model warmup. Errors follow the normal renderer error path.

`AIVERSE_STREAM_TRACE=1` records frame intervals, CPU/background/world-update durations,
nearby missing types and readiness waits. It also logs uncached shader/pipeline variants.
These diagnostics measure content readiness, not pixel-perfect visibility or GPU residency.

## Web shader warmup (build option)

Browsers without `KHR_parallel_shader_compile` (Android Chrome on the tested phones, Firefox) link every
WebGL program synchronously. The loading screen links the model programs of the starting area one per
frame; on an ANGLE phone this can take seconds (#427). The build option chooses what links before the
first map frame:

| `packaging.targets.web.shaderWarmup` | before the first map frame | after it |
|---|---|---|
| `all` (default) | every required type | nothing left |
| `visible` | types with an object within the first camera footprint, unit types, `loading.warmTypes` | the other types, one program per frame |
| `after-first-frame` | nothing | all types, one program per frame |

Set it in game.json, pass `aiversebuild --shader-warmup <mode>` (wins over game.json) or MCP
`build_start {shaderWarmup}`. The build turns it into the CMake cache variable
`AIVERSE_WEB_SHADER_WARMUP` (`platform/cmake/WebShaderWarmup.cmake`). A web build can be tried with
another mode without rebuilding through the URL `?shader-warmup=<mode>` (client `--shader-warmup`). A model that draws
before its program is linked still links at that draw (a short hitch). Browsers with the extension
always use the deferred path and ignore the option. The default stays `all`: on a Nord 2 (#427) `after-first-frame`
showed the map 2.8 s sooner but ran at 2-3 FPS for the next 3.3 s, and both modes became smooth at about the same
time. A game that is happy to show a static view first sets `"shaderWarmup": "after-first-frame"`. The log prints `[loading] shader warmup after first
frame: N types` and `... done`.

## Build-time Metal compilation (macOS)

Release builds can remove runtime source compilation with `-DAIVERSE_PRECOMPILE_METAL=ON`.
The post-link step captures the actual startup variants, compiles each full source with the
Xcode Metal Toolchain into a content-addressed `.metallib`, then runs the client against those
exact libraries to create a host-GPU `MTLBinaryArchive`. A third launch requires both packaged
libraries and archive hits (`MTLPipelineOptionFailOnBinaryArchiveMiss`); missing or invalid
artifacts fail packaging. The stage needs a macOS GUI session and runs before signing/packing.
It is off by default for developer/headless builds. For content-only changes without a relink,
rerun the standalone command below before packaging. The default scenario is map index 0;
`AIVERSE_METAL_CAPTURE_MAP` selects another map. Native launchers with separately resolved content
set `AIVERSE_METAL_CONTENT_DIR` to that loose content folder.

Standalone equivalent:

```sh
python3 tools/metal/precompile.py --executable /path/AiverseGame.app/Contents/MacOS/AiverseGame \
  --content /path/resolved-content --work-dir /path/Builds/.temp/metal-precompile
```

Logs and compiler output are retained in a unique run directory. `engine/metal/manifest.json`
records source identities, artifact hashes, compiler version and platform. Full expanded source
(including HDR and material defines) determines the SHA-256 lookup key, so source changes cannot
silently pick an obsolete shader. The capture is scenario-based, not proof of coverage of all maps,
quality levels, effects or future material graphs. Uncaptured shaders use the existing async/sync
fallback. This stage currently captures graphics shaders, not compute kernels.

Libraries contain portable macOS Metal IR; the pipeline archive is GPU/OS-specific. Other GPUs,
OS upgrades or rejected archives may still compile pipeline binaries from the packaged IR.
No universal cold-start guarantee is implied. The runtime reads artifacts through the content
reader (including packs); archives are copied to a content-hashed temporary native file because
Metal's archive API requires a URL. Missing/corrupt artifacts retain the ordinary compilation path.
Generate artifacts before creating `content.rpak`; the opt-in CMake stage rejects an already-packed
content input. Runtime capture does not modify a signed bundle.

Diagnostics: `AIVERSE_METAL_PRECOMPILED=off` disables packaged artifacts for an A/B run;
`AIVERSE_METAL_REQUIRE_PRECOMPILED=1` rejects source compilation and archive misses for verification;
`AIVERSE_METAL_SOURCE_CAPTURE=<directory>` and `AIVERSE_METAL_ARCHIVE_CAPTURE=<file>` are build-only
capture switches. `[metal-assets]` reports unique loaded libraries, source misses and pipeline
requests. First-launch benchmarks must report whether strict mode was used and whether driver
caches were reset; warm build-machine driver state alone does not prove a portable cold start.
