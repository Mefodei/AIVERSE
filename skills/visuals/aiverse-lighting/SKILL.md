---
name: aiverse-lighting
description: Configure and integrate AIVERSE Light entities, probe GI and Luma direct lighting using native MCP and the shared renderer runtime; validate actual backend behavior.
---

# AIVERSE lighting

Read authored map light entities through `GameLights::parseLightWorld`. Keep source indices for Studio and preserve mixed and baked inclusion when capturing the bake.

Read `AGENTS.md`, `docs/studio-light-entities.md`, `docs/dynamic-gi.md`,
`docs/luma-native-lighting.md` and the latest lighting handoff. Use PRISMA's
existing image pipeline for post-processing; do not build a second renderer.

## Authoring via MCP

Use `open_game`, then `scene_entity_list`/`scene_entity_get` to discover actual
entities and components. Lights have Transform and Light components, with one
canonical document payload and persisted entityId. `scene_light_create` creates
one entity; `scene_component_set` patches its declared component. Example arguments:

```json
{"name":"Key light","position":[4,2,4],"light":{"type":"point","radius":12,"intensity":6,"color":[1,0.8,0.6]}}
```

`scene_render_lighting_get` reads map renderLighting v1;
`scene_render_lighting_set` accepts a patch, for example:

```json
{"patch":{"indirect":"auto","direct":"luma","quality":"high"}}
```

Indirect modes: off/cpu/auto/gpu. Direct modes: legacy/luma. Use native validation
for probe counts, layers, spacing, rays and budget, then `map_save` for persistence.
The settings getter reports authored settings, not the actual GPU backend.
Use Studio's actual lighting status or renderbench reports to verify fallback.

## Native integration and evidence

Use `engine/render/RenderLightingRuntime.h`, `DynamicGiHost.h`, `LumaHost.h` and
`GiModelGeometry.h`. Keep geometry complete: bounded GPU overflow falls back or
rejects explicitly; never silently drop casters. Retire GPU resources with the
existing fence/idle contract. Studio currently previews terrain/document proxies.
Animated benchmark poses wait for convergence; that is not realtime gameplay
performance. Opaque snapshots do not model transparency or shader displacement.

For static GI, use lightbake_get, lightbake_set, lightbake_bake and lightbake_status.
Offline/headless bakes can integrate on a GPU with bake::bakeLightingGpu (engine/bake/GpuBaker.h;
tolerance-checked against the CPU baker, see docs/lightbake.md "GPU path").
Enable directional for normal-mapped models and followDaylight for global scaling
outside subtractive mode. Capture fixed cutouts with bake::StaticSurface. For
Unity-compatible full HDR exports, map each renderer as described in docs/lightbake.md.

Follow the project build and testing contract. Use the existing Metal lighting tests
and `tools/renderbench/lighting_release_acceptance.py` for fixed-camera Release
arm64 OFF/ON/OFF measurement. Separate load/convergence from submitted CPU/GPU
frames; background builds invalidate isolated performance claims. Experimental
ICB stays OFF by default. Android/Vulkan hardware parity is unverified until an
actual device run; shader compilation is not hardware acceptance.

## Many moving lights (Luma Exact)

For hundreds to a few thousand moving point lights use Luma with `"quality":"exact"`: full
resolution, every cluster candidate evaluated, one shadow ray per `castsShadows` light, no
temporal history, so nothing flickers or ghosts. Keep most lights unshadowed and a few shadowed.
Next to a baked static grid use `"compose":"staticGrid"` (grid keeps the scene lights, Luma only
its dynamic sources) and `"region"` for its shadow casters (8192 triangles). Describe the motion
with recipe `"movingLights"` (`engine/render/LumaLightChoreography.h`: lane, orbit, pulse, or a stationary tube between `from` and `to`; keys
>= 2^32; a pure function of time) or publish your own `LumaHost::setDynamicLights` every frame.
Exact is Metal/Vulkan; GL keeps the legacy fallback. See docs/luma-native-lighting.md.

## Planar mirrors (exact reflections on any plane)

For a real mirror (wall, ceiling, any orientation) use the engine's planar mirrors, not SSR or
a glossy material: `Renderer3D::setPlanarMirrors(std::vector<PlanarMirror>)` with data from
`planar_mirror::parse` (`engine/render/PlanarMirror.h`). Recipe/scene key `"planarMirrors"`:
`[{ "id", "center": [x,y,z], "normal": [x,y,z] (reflecting side), "up": [0,1,0], "size": [w,h],
"tint": [r,g,b] (reflectance, ~0.9), "resolutionScale": 0.25..1 (default 0.5), "maxDistance": m,
"minScreenFraction" }]`. Each frame the most visible mirror gets one extra scene pass (opaque and
translucent meshes/models, light glows) from the mirrored camera with an oblique near plane on
the mirror, scissored to its screen box; mirrors behind the camera, off screen, too small or
beyond `maxDistance` cost nothing. Put a backing panel (e.g. a polished PBR material) at least
1 cm behind the rectangle and a frame proud of it: the panel shows whenever the pass is skipped.
Not mirrored: custom renderers (terrain, sprites), SpectraFX particles, PRISMA sky (clear colour
instead). Only one mirror per frame; water keeps its own horizontal path (`Renderer3DReflect.cpp`).
Stats: `Renderer3D::planarMirrorStats()`; renderbench rows `planarMirror*`. Example:
`tools/renderbench/museum_showcase.py` hall 4. Test: `aiverse_planar_mirror --unit` and
`aiverse_planar_mirror <prefix>` (real backend). No MCP/Studio authoring yet.

## Local reflection probes (rooms, halls, corridors)

When glossy floors or metals inside a room reflect the sky (SSR misses: camera looking down,
reflected rays leave the screen), add box-projected reflection probes, not a brighter ground colour:
map or recipe key `"reflectionProbes"`: `[{ "id", "boxMin": [x,y,z], "boxMax": [x,y,z] (the room),
"position": [x,y,z] (capture point inside the box, default its centre; keep it out of exhibits),
"blendDistance": m outside the box (default 0.5, covers door openings), "resolution": 16..512
(face size, default 128), "intensity": 0..8, "enabled" }]`, at most 15 per scene, 8 bound per frame.
Native: `Renderer3D::setReflectionProbes(reflection_probe::parse(json))`; after a time-of-day or light
change call `rebakeReflectionProbes()` (never per frame); `setReflectionProbeBakeBudget(1)` spreads a
rebake over frames; `reflectionProbeStats()` reports baked/active/bake ms/errors. Nested boxes: the
smaller one wins. Diffuse ambient is not taken from probes. Not captured: terrain/custom renderers,
particles, the PRISMA sky. Example: `tools/renderbench/museum_showcase.py` `reflection_probes()`.
Tests: `reflection_probes_unit`, `ssr_shader_compile` (probe permutations). No MCP/Studio authoring yet.

## LumaWeave Hybrid AO scene hosts

Author the nested renderLighting.hybridAo settings. Keep the existing lighting
mode and direct-light ownership independent of AO. Software/auto AO admission
requires explicit certified coverage; missing sources or exhausted budgets
must refuse the view, not trace a reduced set of occluders.
- Temporal accumulation is opt-in. The static proof compares exact ordered
  geometry/material identities, transforms and numerical policy; mutable,
  deformed, cutout or custom geometry uses raw AO. History has independent
  memory/work limits and resets on revision/camera discontinuities.
- Secondary LENS AO is opt-in; each admitted camera owns its own history and
  GPU resources. Default maximum two secondary owners, configurable 1..4.
- The finite WorldScene producer admits only when all authored cells are
  resident and the complete rigid geometry fits the primitive budget.
  Partially streamed worlds, procedural forest/horizon, water, dynamic ground
  replacements, building owners, planets and caverns are not certified by
  this preflight. Never substitute collision meshes for render coverage.
- Read `docs/LumaWeaveMobileHybridAoTemporalHosts.md`,
  `docs/LumaWeaveMobileHybridAoLens.md`, and
  `docs/LumaWeaveMobileHybridAoFiniteWorld.md` before extending these contracts.
  Distinguish source implementation from real device acceptance.

### Bounded streamed-world AO
Use renderLighting.hybridAo.regionalWorld (default false) and regionHalfExtent
(default 32 m; 1..4096) for the primary GameClient. A partially resident
WorldScene requires the explicit streamedWorld.regionalAoBoundsCertified
boolean declaration: every authored cell's rigid render geometry obeys
its manifest meshOverhang, including still-unloaded assets. The owner checks
every authored cell overlapping the receiver window plus conservative
ray halo and overhang; missing cells refuse admission. All resident
geometry is submitted; only receivers/taps outside the window are masked.
No temporal reuse, native RT, cutouts, custom/vegetation/water producers or
partial geometry truncation in this initial regional path. See
`docs/LumaWeaveMobileHybridAoRegionalCoverage.md`.

### Caverns regional AO
The shared native GameClient/hosted Play visual owner can admit a bounded
3D receiver region using regionalWorld, regionHalfExtent, and
regionHalfHeight (default 8 m, range 1..4096). All touching lattice cells,
including empty committed cells, must match the current cave source epoch
and active GPU shard revisions. It uses the stitched visual models, never
collision meshes or pending replacements. Ordinary STRATA, chart/rim and
planet cave views remain outside this exact-source contract. See
`docs/LumaWeaveMobileHybridAoCaverns.md`.

### Exact finite planetary AO
Enable renderLighting.hybridAo.planetaryWorld explicitly (default false) in
the native GameClient/hosted Play scene, with opaque certified software AO.
The first producer admits a single bounded dry surface body with no fog,
atmosphere, vegetation, cave cuts or incompatible opaque immediate draws.
It warms the actual six-face finest leaf VB/IB stream under the same geometry
limits, disables CDLOD morph for admitted views and uses its native
depth-equal HDR diffuse sideband. Never certify a collision mesh or an
arbitrary custom callback. See `docs/LumaWeaveMobileHybridAoPlanet.md`.

### Reactive temporal history
Enable temporal=true and reactiveTemporal=true for bounded complete opaque
presentations. The exact ordered rigid capture supplies old/new source bounds
expanded by AO ray support and correspondence/numerical slack. The temporal
compute stage resets affected world-space receivers and retains history only
outside that support. At most eight reactive boxes; overflow merges instead
of dropping a changed source. Do not equate receiver motion vectors or an
approximate skinned bound with unchanged AO transport. Deformed, alpha,
custom and partial-region domains retain raw AO or the existing exact static
route until their respective proof is available. See
`docs/LumaWeaveMobileHybridAoReactiveHistory.md`.

### GPU posed reactive temporal history
Enable temporal, reactiveTemporal and deformedTemporal together for certified
complete opaque presentations. Skinning, baked palettes, sparse morphs and
supported VIVID compute vertex streams use the actual gathered TLAS leaf
bounds, not approximate CPU pose/culling bounds. Up to four spatial groups
of current posed support are stored in each fenced history slot and invalidate
history together with all previous consumed slot groups. Small sets retain one
box per primitive; larger sets bin centroids along their longest axis and keep
whole leaf bounds. Empty current support does not discard old occupied regions.
Up to 128 posed primitive
instances; excess, unproved sources or missing leaf mappings disable
temporal proof, never truncate occluders. This path preserves history
outside the changed support; it does not claim per-vertex motion history
on the deforming surface itself. No CPU readback or additional pose
evaluation. See `docs/LumaWeaveMobileHybridAoDeformedHistory.md`.

### Native opaque AO source preflight (not active tracing)
Primary Auto mode on hardware RT may prepare an exact rigid opaque source
plan from the same sealed automatic GPU snapshot as software AO. The plan
includes all instances and deduplicated local chunks; no independent RT
reflection registrations, distance selection, alpha, partial coverage,
custom/raw sources or deformations. It carries the current view/fence and
bounds the staging bytes/work. The new staging helpers use validated gather
positions and locally generated indices, with one validity word per triangle.
Never pass unchecked asset indices to an acceleration builder. Native
query evidence must reject globally invalid staging before using a miss.
The current scene host remains software-only; plan readiness is diagnostic,
not proof of hardware numerical equivalence or GPU execution. See
`docs/LumaWeaveMobileHybridAoNativeOpaque.md`.

The standalone native opaque owner now supports capped initial BLAS/TLAS
builds, three fenced immutable generations, exact static-scene reuse and
shared allocation-ledger accounting. Its candidate still carries per-triangle
GPU validity words, not a complete native trace certificate. It is not wired
into automatic AO backend selection yet; keep the software scene host active.

Native staging now reduces all triangle validity words on GPU, rejecting
nonfinite/degenerate triangles; the global word is pinned with the native
scene. A dedicated Metal/Vulkan ray query reads it before traversal. The
optional concordance helper independently traces the same rays against a
matching regional software publication and preserves unknown/conflict;
accepted evidence copies the conservative reference. This is diagnostic
validation, not a native-only speedup. Do not select hardware for production
AO solely because the candidate or query was encoded.

Primary Auto mode now optionally runs native concordance when
`nativeValidation=true` (default false). Independently budget native
geometry/build and validation scratch/work. It compares all actual software
rays after successful software HDR consumption, without retracing software or
using diagnostic evidence for HDR. The 32-byte asynchronous GPU summary
reports agreed hits/misses, conflicts, unknown and global validity only for a
completed view/fence. LENS secondary cameras do not run this diagnostic.
See the NativeOpaque handoff for limits and remaining physical acceptance.

Experimental `nativeAssist=true` in primary Auto mode uses native hits only
as shorter-segment hints. The conservative software prefix tracer must
prove a nearest hit inside the shortened segment; prefix misses, uncertain
hits and failed proofs use the ordinary full-ray traversal. No native miss
is accepted, no hardware distance is copied to evidence, and no diagnostic
agreement promotes native-only tracing. Off by default; nativeValidation
has priority. Existing native experiment budgets bound extra scratch and
worst-case prefix work. See the NativeOpaque handoff for numerical scope
and deferred physical acceptance.

Native-assisted AO now records actual fallback decisions on GPU (invalid,
no-prefix fallback, accepted prefix, attempted-prefix fallback). Dead hit
and prefix scratch is reused for the decision histogram; 32-byte async
readback is fence/source/revision checked. These counts do not measure
speedup. Ordinary software and alpha/transmission shader bindings are
unchanged.

When the experimental nativeAssist is opted in, nativeAssistAdaptive=true
now chooses between assisted and ordinary software tracing from completed
scoped GPU timestamps on an identical static scene/projection/workload.
Software is the default until enough comparable samples exist. Cold AS
construction is excluded and used only to warm the cache. Nested/refused
scopes, changed keys and stale samples cannot enable assist. Setting the
adaptive switch false forces the earlier experiment, subject to all bounds
and fallback gates. Trace timings are not whole-frame speedup; never infer
native-only correctness from counters or timing.

Native AO acceptance: the CPU GPU-layout fixture covers native source and
budget contracts and scoped adaptive timing transitions. On hardware Metal,
The CTest selected with `ctest -R ^studio_metal_lighting$` also compiles eight native kernels and
checks same-snapshot BLAS/TLAS, controlled evidence and actual GPU decision
counts, stale fence and malformed-index refusal. The scene-host verify
script requires the native markers by default on Darwin. An explicit
`AIVERSE_REQUIRE_NATIVE_AO=0` run is portable-only, not native acceptance.

## Adaptive quality tiers in the client

`render::QualityGovernor` is the one frame-time governor for shadow, light and material tiers; reuse it, never add a
second. Ladder: lights high->medium, shadows high->medium, materials high->medium, shadows ->low, materials ->low,
lights ->low (none goes off). A step needs most frames of two 2 s windows slow: slower than 1.35x the best frame and
18 ms, or slower than `absoluteSlowMs()` on any device: the minimum frame rate (`setMinFps`, default 30 fps, kept
across `reset`) plus 10 % jitter, 36.7 ms; a steady 30 fps cap never steps. Pass the material tier to
`reset(shadows, lights, materials)` to include it; a manual menu choice calls `lock()`. Testing: `AIVERSE_ADAPTIVE=off`,
`AIVERSE_ADAPTIVE_FAKE_MS=<ms>`, `AIVERSE_ADAPTIVE_MIN_FPS=<fps>` (0 = relative bound only), `AIVERSE_MATERIALS=low|medium|high`; the client logs `[quality] down|up:` with the
window mean and the previous step's gain. #319: above the minimum FPS, restore an exhausted ladder after 70 s
without at least 5% overall gain (the mean of those 70 s decides, against the mean of the slow windows that started
the ladder, without the run's first); suppress relative-only reductions until a 15% workload change or minimum FPS miss. Every one-window
trigger of this rule (clear 10% gain, missed minimum, workload change) must last 3 windows (6 s) in a row: on a
vsync-quantized display one 2 s window is noise.
After a failed recovery, require 10% extra headroom at that rung. Absolute overload keeps the ladder active.
Tests: `aiverse_tests lighting_quality_governor` (CPU only).
window mean and the previous step's gain. Tests: `aiverse_tests lighting_quality_governor` (CPU only).

## Far sun cascade and virtual sun shadow map work

For the existing conventional far cascade, author the same keys in project
`game.json` lighting or in renderbench view/look. Example project lighting:
`{"lighting":{"sunShadowCascade":450,"sunShadowCascadeSize":4096,"sunShadowCascadeRefresh":1}}`.
Radius is metres (0 disables), size is 2048/4096/8192, refresh is 1..16 frames.
Map lighting overrides project keys individually. The far cascade shader
currently exists for Metal/Vulkan; devices without its texture binding use the
near map. Low/Off do not render or sample the far cascade. Medium and High
can use the authored far cascade until VSM is integrated. These project
changes are in-progress and have not yet been compiled or captured.

VSM is not yet a runtime feature: `engine/render/SunShadowClipmap.h` provides
the CPU clipmap/residency foundation on the existing virtual texture cache.
Do not enable or advertise a VSM project switch until the depth-atlas pass,
shader sampling, quality/governor integration and GPU acceptance are complete.
See `docs/agent-handoffs/virtual-sun-shadow-maps-stage-01.md` and the feature
manifest for remaining work.

### Native VSM caster diagnostic (in progress)

`Renderer3D::requestSunVsmCasterPages(certifiedWorldEpoch)` is a development-only reference path. Call after beginScene and setting complete finite scene shadow bounds, before any draw submissions. The host must submit all relevant casters, even offscreen, and guarantee exact geometry revisions and immutable immediate mesh buffers within the epoch. Do not use the legacy shadow bounds as proof of coverage. Only certified rigid opaque source geometry is admitted; unsupported source refuses the view. The atlas and feedback stats may be read natively; there is no production sampling or project VSM switch yet. Use the stage 06 handoff and native/CPU CTests for verification, not a feature-complete claim.

### Native VSM reference colour path (in progress)

The development-only `Renderer3D::requestSunVsmLighting(certifiedWorldEpoch)` uses the same complete source certificate as the depth-only diagnostic, with explicit High/native/direct draw policy and ordinary resolved PRISMA primary view. It must be called before submissions; do not infer coverage from a camera-filtered draw list. Optional lit/model shaders use current-fence depth/table at 25/26; unsupported or failed variants retain conventional shadows. No default activation or game.json VSM key yet. `sunVsmLightingStats()` counts checked VSM draws, not pixels. Stage 08 handoff describes admission, reference cost and unrun native tests.

### VSM bounded PCF page translation (stage 09)

The native reference filter caches up to four page translations per attempt; individual positive-weight taps still read actual depth and any required missing page rejects the whole level. Do not equate this static fetch bound with GPU timing. Conventional filtering is still evaluated first. Very large absolute texel coordinates fall back rather than risking inaccurate addressing. See stage 09 handoff; tests NOT RUN.

### VSM certified rigid alpha casters (stage 10)

Optional second argument `certifiedAlphaEpoch` to the native reference request enables rigid masked model casters only under complete world submission and stable texture contents/samplers/lifetime. Zero remains conservative whole-view refusal for masked sources. Advance the certificate for untracked/in-place updates, including R8 coverage; handle and live material U2 edits are separately tracked. Ordinary phase-0 alpha shadow shader and UV/cutoff pack are reused; masked colour receivers remain conventional. No production setting or default activation. Tests NOT RUN; see stage 10 handoff.

### VSM split static/dynamic reference cache (stage 11)

The optional third boolean `splitStaticDynamic` on native VSM caster/lighting requests keeps independent static and dynamic page caches. Existing calls stay combined. Use only a complete certified source; `kDrawStatic` selects the static domain but edits still invalidate it. Split colour requires 29 slots, two current-fence depth/table pairs and the same projection/windows. Filter uses min of both depths per tap, not multiplication of filtered visibility. Missing domains/pages must use coarser or conventional fallback. Reference memory doubles to two 64 MiB depth estimates plus two tables; no performance or native acceptance claim. See stage 11 handoff.

### VSM bounded receiver feedback and split scheduling (stage 12)

Native reference feedback reads a fixed 960x540 target (2,073,600 RGBA8 bytes per capture), with rotating sample phase only on decimated axes; actual source-pixel footprint is preserved. Demand remains advisory, not a coverage certificate. Direct/halo keys are deduplicated and ranked in the current window; completed visibility expires after eight submission fences, exact unchanged window demand is reused. Split allocation remains two equal pools, but the dynamic layer can borrow unused static page jobs under the total 32 job limit. Diagnostics expose readback bytes, sample phase, demand reuse/expiry, duplicates and per-domain budgets. No measured GPU speedup; see stage 12 handoff.

### VSM optional page budget governor (stage 13)

Reuse `render::QualityGovernor`; do not create a VSM-specific timing controller. Only a host that actually submits certified VSM opts into the fourth `reset` argument (0..32; -1 retains the legacy ladder). Pass `governor.sunVsmPageJobs()` as the fourth argument of the native caster/lighting request before submission. The total page-job cap applies to combined and split modes; zero stops new jobs but not invalidation or fence completion. The High->Medium shadow tier transition still disables VSM admission, and the original conventional fallback remains. VSM-only budget steps do not change PRISMA tiers. Native production host/settings integration and GPU measurements are pending; see stage 13 handoff.

### VSM authored mode / page budget (stage 14)

Project `game.json` or map `lighting`: `{"sunVsmMode":"auto","sunVsmPageJobs":16}`. Missing keys inherit independently; default off/32. Auto chooses combined on an eligible native reference host, split explicitly requests the two-pool mode. Unsupported device/source preserves conventional shadows. On a certified single immutable resident Renderbench model, use the same keys at recipe root or in `look`; inspect `sunVsm` report (submitted, admitted, modelDraws, jobsScheduled, requestMisses, reason). GameClient and Studio preview do not yet certify complete casters, so do not claim live VSM there. Edit map intent through existing `lighting_set` and `light_list`, or Studio Lighting, then `map_save`; validation is native and authoring does not prove runtime support. Fixed Renderbench uses authored cap, not adaptive timing. See stage 14 handoff; tests NOT RUN.

### VSM complete resident source envelopes (stage 15)

Before a certified native request, enumerate every source owner into `SunVsmEnvelopeBuilder`; require successful finish and use `setSunVsmSourceBounds` after beginScene before the request. This does not change ordinary cascade bounds or grant a source certificate. Use `rejectSunVsmCasterSource()` for incomplete ownership, and `ModelDraw::sunVsmStaticCaster` for VSM-only static classification. Ordinary resident GeometryScene and all-manifest-resident rigid WorldScene can append their bounds; partial/placed/STRATA/HLOD/optional world providers are not certified by these routes. Renderbench can now cover additional rigid models and instances together with the main model. The composite GameView/Studio still use conventional shadows. Native verification pending; see stage 15 handoff.

### VSM rigid animation and finite terrain sources (stage 16)

Use the existing pose evaluator and `sunVsmRigidPoseBounds(model,world,nodeWorld,bounds)` to check the actual rigid primitive envelope. Animated Renderbench resident models need explicit world-space `sunVsmMotionBounds` and must remain inside it; keep immutable geometry/material/alpha resources and classify motion as dynamic. No skin/morph or animated GI certificate. A complete finite Earthworks tile-only Renderbench scene may join after all authored tiles are uploaded, only while visible, without forest/Horizon/graph material routes. Missing tiles, moving outside the declared envelope or unsupported sources preserve conventional shadows. No general GameClient/Studio activation or measured GPU acceptance. See stage 16 handoff.

### VSM original-source STRATA reference (stage 17)

Complete finite resident GeometryScene CPU portable STRATA sources can cast into native VSM using the original immutable uploaded Model ranges, independent of camera-selected aliases. The existing GeometryScene/Renderer3D owners capture each original once; do not capture selected compacted aliases or draw original geometry twice. Preserve explicit world/alpha certificates and the ordinary fallback. Alias receivers remain conventional; GPU-selected frontiers, HLOD/proxies and nonresident original sources are not certified. Full original triangles are rasterized, not per-page cluster frontiers. Native acceptance pending.

### VSM finite mutable terrain (stage 18)

At the committed terrain owner barrier, provide the complete sorted authored finite cell domain to `TerrainMutationCoordinator::appendSunVsmResidentBounds`. Use a stable enclosing world AABB, immutable source/alpha epochs, and call `drawSunVsmFinite(renderer,expected,terrain.sunVsmPresentationRevision(),origin)` after a successful VSM request. Every actual terrain model replacement has its own nonreused `ModelDraw::sunVsmSourceGeneration` in the exact caster key. Do not advance the global world epoch solely for a tracked local tile change. Missing/dirty/derived/grass routes refuse rather than publish partial coverage; never infer the expected domain from residentCells(). Existing generic terrain draw and ordinary shadows remain intact. Native verification pending.

**Streamed caster coverage (stage 19):** only an exhaustive authored source owner may call `Renderer3D::excludeSunVsmCasterSource(lo,hi)` for each unavailable source after requesting VSM. Use conservative full possible shadow geometry bounds in the stable world envelope. Intersecting pages at all levels are invalidated and skipped in both domains; unknown coverage must reject the entire view. Generic streamed terrain remains unqualified. Tests NOT RUN.

- VSM streamed finite terrain: use the owner-bound generated certificate and stable authored scene envelope via prepareNativeTerrainSunVsm. Missing sources exclude intersecting pages; never infer complete coverage from residency. Stages 20–26 add mutation-region caching and native GPU page-table recovery fixture; native acceptance remains unrun.


## Local virtual shadows with LumaWeave (experimental)

See `docs/virtual-shadow-maps-lumaweave-plan.md` and Stage 44 handoff. Author `renderLighting.localShadows` (Renderbench: `luma.localShadows`) with `mode`, `certified`, `faceBudget`, `pageJobs`; `shadowMode` per light overrides the default (`auto` inherits). Default `rayTraced`, certificate false. The host must independently prove matching complete opaque raster and Luma BVH caster domains before `requestLocalShadows`; never enable solely from a JSON certificate. Initial native routes are limited to immutable primary model or single Studio preview model. Unsupported or missing maps retain BVH visibility; Off clears Luma's existing GPU shadow flag. Do not claim native acceptance, performance, legacy LightSystem sampling or full scene coverage from source integration alone.

## Gradient sky dome (cheap sky on every tier)

`lighting.skyDome` (game.json / map, `lighting_set {"skyDome": ...}`) draws a gradient sky behind all geometry instead of the flat clear colour: fog colour at the horizon, `zenith` above `height`, sun `glow` lobes and a disc; it follows day, dusk, night and storms (GameLights). Renderer: `Renderer3D::drawSkyDome` (engine/render/Renderer3DSkyDome.cpp, SkyDomeShaders.h), GLSL and MSL, every quality tier. Use it where the PRISMA physical sky is too heavy (web, phones, Low post quality); the physical sky still paints over it where it runs. docs/game-format.md (lighting block).

For web inspection cameras see [shadow coverage and temporal stability](../../../docs/web-shadow-fit.md).
