# Luma native direct lighting

`engine/render/LumaWeavePostProcess.h` explicitly wraps the existing PRISMA
`PostProcess`. It adds linear HDR direct illumination before the downstream
resolve/tonemap. It does not own indirect GI or authoritative ECS state.

Initialize on the renderer thread, publish a `LumaWeaveRegistry` and matching
`LumaWeaveClusters`, and publish validated `GiGpuBvh` geometry with a nonzero
revision. Publish only outside encoders; retry while compute is pending. Enable
explicitly and pass the wrapper to `Renderer3D::render`. The normal
`resolvePrisma()` call finishes the wrapper and downstream processing.

Metal only. Up to 4096 stable point/spot sources, 8192 shadow triangles; clustered
overflow scans all sources rather than dropping energy. A bounded policy reduces
sample count/resolution; it can reject an excessive workload. The caller must
report unsupported/rejected configurations and retain ownership of its fallback.
Never silently truncate shadow geometry or replace a rejected source publication
with a claim that old GPU data is current.

Receiver side passes capture actual opaque PBR material, and High/Ultra capture
world normals/roughness (including graph and normal-map evaluation). Balanced
uses geometric normals and diffuse Lambert reflectance. High/Ultra use GGX.
Custom geometry needs both `drawCustomMaterialReceiver` and
`drawCustomSurfaceReceiver` callbacks with matching depth/material semantics.
Unknown frontmost geometry is excluded by receiver-depth checks. Transparent
surfaces are not resolved by this opaque screen path.

Legacy dynamic/static point direct light must be inactive; the wrapper refuses
to composite on ownership conflict. Sun, sky and indirect GI remain independent.
The HDR compositor uses premultiplied RGB with zero alpha, preserving destination
alpha. Generic Additive multiplies by source alpha and is not suitable here.

Every automatic scene has a unique material token. Poll GPU completion before
publication; same-command-buffer compute output can be composed immediately.
Confirmed history is reused only for an identical camera/source configuration.
A busy changed view can have no Luma contribution: hosts must account for this
before claiming continuous production lighting. Resources are fenced against
compute AND later graphics readers. On shutdown: finish frames, establish device
idle, poll, drain retired textures, then check `shutdown()` success.

`lighting_luma_gpu` compares actual Metal RGB against analytic Lambert/GGX
values, using 128 co-located sources to force clustered overflow. It covers
on/off, source removal, diffuse-only metallic rejection, legacy ownership,
GGX, BVH blockage and geometry restoration.
Native host/editor adoption, mobile/Vulkan implementations and production
performance are separate stages, not implied by this renderer integration.

## Native renderbench scene recipe

Add `"luma":{"backend":"auto","quality":"high"}` to a scene containing
`pointLights` (linear RGB) or imported glTF lights. Quality accepts balanced,
high, ultra. `backend:"gpu"` rejects unsupported devices/capacity; auto retains
the legacy LightSystem and reports the fallback. This host owns a fixed source
snapshot and automatically republishes opted-in animated caster geometry. It rejects simultaneous static light grid,
baked probeGI and staticPointBounce ownership. `dynamicGI` remains independent.

The native host waits for previously committed GPU work before a new Luma frame;
it never waits for an uncommitted current frame. Each requested view must actually
compose, otherwise the report is incomplete with an error. This removes missing
contributions during camera movement at the cost of synchronization; it is not a
measured performance optimization. Reports expose lumaBackend, lumaFallback,
lumaSources and lumaComposedFrames. Studio uses the same engine/render/LumaHost
through RenderLightingRuntime; its Lighting panel persists optional renderLighting
settings and reports the actual backend. The native viewport uses its existing
terrain/document proxy geometry as PBR receivers, not full game assets.

`lighting_luma_host` / `_gl` load a real glTF and verify report completion,
on/off pixels, moving-camera continuity, ownership rejection and GL fallback.


Animated native assets retain CPU geometry and share the GI snapshot revision.
The native animated acceptance moves a real glTF occluder, requires more than
90% RGB suppression in its filtered narrow shadow, restores illumination after
movement and checks live CPU/GPU GI geometry revisions. The separate broad-wall
GPU fixture checks analytic zero illumination. Low-resolution denoising softens
narrow shadow boundaries; it is not full-resolution ray-traced shadow parity.

## Area lights and particle lights

`LumaLightKind` has two area kinds besides `Point` and `Spot`:

- `Sphere` (`sourceRadius`): diffuse light from a sphere equals that of its centre, so the
  shader keeps the centre and clamps the falloff distance at `sourceRadius` (no singularity
  when a receiver is inside the emitter).
- `Tube` (`direction` = axis, `halfLength`, optional `sourceRadius`): shaded from the closest
  point of the axis segment (representative point). Bounds and clusters cover the whole
  segment; shadow rays aim at the same point.

Specular for both widens the GGX lobe by the source's angular size (`roughness +
sourceRadius / (2 d)`) and rescales it to keep the energy. These are approximations (no LTC):
a long tube is lit by its nearest point, not integrated along its length.

Authoring: map / Studio lights `"type": "sphere" | "tube"` with `sourceRadius` and `length`
(tube along `yaw`); MCP `light_add` / `light_update` accept them. `PointLight::sourceRadius` /
`halfLength` carry them to `LumaHost`; the legacy light map still shades them as points.

Particle lights: `fx::appendLumaFxLights` (`engine/fx/FxLumaBridge.h`) turns
`ParticleSystem::collectLights` output into Luma sources keyed `(namespace << 32) | particle uid`
(stable while the particle lives). Publish them every frame with
`LumaHost::setDynamicLights` / `RenderLightingRuntime::setDynamicLights`; when it returns false
Luma is not shading and the host keeps adding them to `LightSystem` (never both). Dynamic keys
must be >= 2^32 so they never collide with the host's static lights.

Tests: `lumaweave_direct_reference` (CPU: sphere clamp, tube closest point, bounds, packing,
particle keys), `lighting_luma_gpu` / `lighting_luma_vulkan` cases 10 (sphere) and 11 (tube).

## Exact tier, bounded clusters and static-grid composition (2026-11-29, branch museum/corridor)

`LumaWeaveQuality::Exact` (`"quality":"exact"`) is the deterministic tier for many moving lights:

- full view resolution (no 1/8-1/16 light buffer, no bilinear upsampling, `downsample == 1`);
- every candidate light of the receiver's cluster is evaluated (dispatch `samples == 0`): no
  importance sampling of lights, so no per-frame light-selection noise;
- one shadow ray per shadow-casting candidate (`castsShadows`), deterministic hard shadows;
- the denoiser is a passthrough (`spatial.z < 0`): no spatial blur, no temporal history, hence no
  ghosting behind moving lights and nothing to reproject;
- admission is `pixels x worstCandidates <= 1e9` where `worstCandidates` is the largest cluster of a
  bounded grid; over budget the frame is rejected (never silently downsampled).

`lumaFitClusterConfig(registry, cell)` fits a grid that encloses every source's bounds and sets
`LumaClusterConfig::bounded`; the packet carries it as `uniforms.cellSize.w = 1`, and all four
direct kernels (GLSL/MSL, diffuse/GGX) then give receivers outside the grid no light instead of a
full registry scan. Without `bounded` the old conservative full scan outside the grid remains.
`LumaHost` now always fits the grid to its sources (`"cellSize"`, default 1 m).

Composition with the baked static grid: `"compose":"staticGrid"` (`LumaWeavePostProcess::
setStaticGridComposition`) keeps `LightSystem`'s static point-light grid active and adds Luma's own
dynamic sources on top. The host owns disjointness: in this mode `LumaHost` registers no static
lights (the grid has them) and only `setDynamicLights` sources are shaded. Dynamic legacy
`LightSystem` lights still conflict. `"region"` limits Luma shadow casters to triangles that
overlap an AABB (the 8192-triangle BVH cap applies to the region only). With no published source
the wrapper is idle: no receiver passes, compute or composite, and the frame counts as composed.

Moving lights: `engine/render/LumaLightChoreography.h` (recipe `"movingLights"`): lanes, orbits and
travelling pulses, every light a pure function of time (fixed 1/fps steps in `--video`), keys
`(namespace << 32) | index`. `LightSystem::addHalo` draws their glow sprites without adding light.

For close-up captures with thin materials, Renderbench accepts
`"forwardMovingPointLights": true` alongside `movingLights`. Use unshadowed
point or spherical sources, omit the `luma` block and disable the static
point-light grid. The ordinary forward material pass then evaluates the
moving light against the surface normal and the subsurface thickness map.

For a fixed linear fixture, set the group type to `tube` and give its two world-space endpoints
in `from` and `to`. Each segment contributes one Luma tube. Its `radius` sets the reach from
the axis and `sourceRadius` describes its luminous surface. Join short segments along a curve.
When an unshadowed fixture extends beyond the declared caster regions, include its receiving
surfaces in `luma.additionalReceiverRegions` (an array of boxes with `min` and `max`).

Tests: `lighting_lumaweave_exact` (CPU: bounded grid exactness, packet flag, Exact admission,
choreography determinism and wrap fade), `lighting_luma_gpu` / `lighting_luma_vulkan` cases 12
(Exact GGX), 13 (Exact BVH shadow) and 14 (Exact composed over an active static grid).


## Stage 6c7e — checked LumaWeave HDR receiver group

Use explicit opaqueSunAndLumaReceiversOnly with receiverPost and the actual
published lumaOccluderRevision. The host certifies the matching terrain
occluder BVH, begins the nonzero view token and publishes Luma inputs before
terrain submission. Fixed High/Ultra/Exact PBR tier; no legacy point/spot
lights or static grid. Checked colour, material and surface share the exact
ordinary lattice/seam/material route; all three must succeed for Luma
composition. Refuse missing targets, wrong view/post, stale revision, diffuse
substitution and prior output. Strict Luma history is invalidated every
frame and on departure (pending fences remain owned). No analytic-depth,
indirect GI, automatic BVH generation or production activation.
See `docs/agent-handoffs/terraweave-geometry-clipmap-stage6c7e.md`; full CTest/native QA NOT RUN.


## Stage 6c7f — bounded Clipmap visibility BVH extraction

Use extractGeometryClipmapMaskedOccluders with the exact current height cache,
masked plan and presentation origin. It extracts every selected regular block
and replacement seam (including off-camera casters), with exact tile-area
and count checks. Displaced R32F heights use the existing immutable physical
offset array; undisplaced nonzero spatial morph is refused until native
precision parity is proven. Build the combined visibility-only packet with
buildGeometryClipmapLumaOccluders, supplying a complete host-certified remaining
scene roster, tagged fallback heightfield tiles and the same origin. Only
suppressed fallback heightfield casters are removed; protected and other
casters must remain. The existing 8192-triangle Luma BVH limit applies to
the entire packet; no partial success or new GPU geometry owner.
Publish a fresh nonzero monotonically increasing geometry revision with
LumaWeavePostProcess::publishFreshCheckedGeometry after beginView and source
publication, then use the exact same mask in the checked receiver route.
A freshly published replacement BVH is permanently checked-only until a
newer ordinary BVH is successfully published. Failed registration, missing
receiver completion or departure suppress Luma composition; the host can
restore fallback lighting by publishing a newer matching fallback BVH. No automatic host transaction, indirect albedo,
whole-ring extraction, hardware RT or production activation yet.
See docs/agent-handoffs/terraweave-geometry-clipmap-stage6c7f.md; repository CTest/native QA NOT RUN.

## Stage 6c7g — masked-route Luma BVH transaction

For automatic BVH publication within the explicit diagnostic route, use
`scope.opaqueSunAndLumaReceiversOnly`, the exact `scope.receiverPost`, a fresh
`scope.lumaOccluderRevision` and `scope.automaticLuma` containing the typed
Luma post, the actual prepared height pages, complete scene caster roster,
explicit scene token and triangle cap. Begin the Luma view, publish sources
and settle earlier GPU work first. The same sparse/masked/imported helper
now plans coverage, checks terrain suppression, prewarms actual draw resources,
builds/publishes the bounded caster BVH from that exact immutable mask, checks
the published revision again, registers checked receiver draws, and only then
suppresses fallback ground. No second plan, callback-owned roster or terrain
owner. Failed publication keeps fallback; after publication any later refusal
withholds Luma using the existing checked-only protection. Restore a fresh
matching ordinary BVH before ordinary Luma lighting. Legacy manual publication
remains unchanged; whole-ring automatic publication is refused. Host completeness,
8192-triangle cap, nonzero undisplaced morph, native acceptance, analytic
MACRO, indirect GI, paged BVH and production default routing remain unresolved.
See `docs/agent-handoffs/terraweave-geometry-clipmap-stage6c7g.md`.

## Stage 6c7h1 — expanded paged Luma caster packet

An explicit host-owned GiGpuPagedCasterPacket in scope.automaticLuma.paged
allows a live triangle cap up to 65536 (set maxTriangles explicitly).
The legacy flat route and other GI consumers retain 8192; individual BLAS
are still bounded by 8192. The actual selected mask plus filtered scene
caster stream is divided into stable ordered 2048-triangle CPU pages.
Unchanged exact input pages share their source/BLAS and arena addresses;
no hash certificate. Changed pages are prepared transactionally using the
existing GiGpuChunkBvhCache/GiGpuPagedBvhArena, validated, and committed only
after the existing Luma producer accepts the complete GPU upload. Refusal
keeps the previous CPU cache and Luma checked ownership. No shader ABI change.
This is a larger bounded paged CPU packet, NOT GPU sparse uploads or unlimited
world streaming: Luma still uploads complete buffers and native timing is
unverified. WorldScene automatic caster extraction and ownership certification
remain separate work. See docs/agent-handoffs/terraweave-geometry-clipmap-stage6c7h1.md.

## Stage 6c7h2 — actual WorldScene and fallback caster source

Opt in to retained CPU geometry before streaming: WorldScene manifest
`retainLumaCasterGeometry: true`, TerrainMutationCoordinator
`setLumaCasterGeometryRetention(true)` before any resident publication.
Use the existing model upload geometry-retention path (no new terrain mesh,
opaque decoded textures still release). Disable Renderer3D model LOD for
this exact rigid base-model diagnostic. Bind
`scope.automaticLuma->additionalCasters = makeTerraWeaveWorldLumaCasterSource(...)`
from TerraWeaveLumaWorldCasters.h. It enumerates the real resident WorldScene
models and current visual runtime fallback models, not collision proxies;
uses the exact draw transform/origin, requires the authored-ground suppression
roster to match runtime replacements, and skips the actual masked fallback
tiles before packing. Fixed duplicate-ground detection now uses the real
terrain-model presence even without forest/Horizon. The host-provided caster
roster must exclude these automatically collected owners and still cover all
other casters (vegetation, buildings, caves, dynamic ECS etc.). Both rosters
charge the same bounded budget. Unsupported skin/morph/alpha/graph/MACRO depth,
missing CPU geometry, mismatched origin or owner selection refuse publication.
Opt-in only; CPU retention and collection cost must be measured, native GPU
acceptance not run. See docs/agent-handoffs/terraweave-geometry-clipmap-stage6c7h2.md.

## Stage 6c7i1 — transactional sparse GPU caster upload

The explicit expanded paged Luma route now uses LumaWeavePagedGeometryUpload:
two grow-only, bounded storage-buffer pairs owned by the existing producer,
per-slot real submission fences, exact byte comparisons, and the canonical
GiGpuSparsePatch planner. An identical active packet writes zero bytes. A
changed packet writes only differing ranges relative to the fenced inactive
slot; cold/growing/dirty slots or fragmented deltas use full active-range
copies. Checked storage uploads must all succeed before switching the active
pair; a failed prefix dirties/quarantines only the inactive slot. Both compute
bindings use the accepted pair. No shader ABI change. Legacy flat uploads are
unchanged. This trades an additional bounded replica (up to approximately
20.4 MiB total expanded buffer capacity, plus the small legacy pair) for
transactional safety; the CPU comparison and slot warmup cost remain. See
`docs/agent-handoffs/terraweave-geometry-clipmap-stage6c7i1.md`.

## Stage 6c7i2 — exact selected portable STRATA caster source

GeometryScene can explicitly retain original CPU model data using
`retainLumaCasterGeometry: true` before load. For this diagnostic, use
`setRuntimeOptions(false,false,false,cache)`, disable Renderer3D model LOD,
and use fully resident portable STRATA (no streamed/disk/compacted index
route or GPU-only selection). The retained path keeps contiguous merge but
turns off compacted index submission; the old default is unchanged.
`GeometryScene::drawWithLumaRigidCasters` registers its normal draw exactly
once and atomically appends the complete ordinary/portable rigid caster
roster. Call before terrain publication; pass the resulting roster as part
of the other Luma casters only if collection succeeded. Actual final alias
index ranges, including merged clusters and shared alias reuse, resolve
against the exact retained source indices/vertices; no re-selection or
LOD0 substitution. False means no new caster roster, but draw is already
registered; do not draw a second time. Partial/streamed/compacted/GPU-only
STRATA and missing retained source fail closed. No new GPU owner.
See `docs/agent-handoffs/terraweave-geometry-clipmap-stage6c7i2.md`.

## Stage 6c7j1 — selected streamed/compacted STRATA caster capture

An optional bounded PortableCpuIndexCapture on prepareModel copies the actual
selected CPU index ranges at the same alias preparation barrier. It maps
streamed GPU page spans back to the selected source cluster, supports merged
ranges, and reads compacted bytes from the existing compressed index store.
Compacted capture verifies reuse by exact gathered bytes, not only a hash;
streamed archive reads are compared with retained CPU data when present.
Disk-streamed capture still requires retained CPU indices; no blocking IO or
readback. Receipts match alias, transform, buffer identities, source revision
and preparation/residency epoch. GeometryScene uses the actual per-instance
alias for capture (no hash-only shared-alias reuse) and keeps compacted STRATA
available. Budget or missing source invalidates the capture, not the normal
draw. GPU-only selection, partial sources, and arbitrary dynamic draws remain
outside this route. See docs/agent-handoffs/terraweave-geometry-clipmap-stage6c7j1.md.

## Stage 6c7j2 — dynamic rigid ModelDraw / ECS caster capture

Use LumaModelDrawCasterSource.h captureLumaRigidModelDraws to wrap the actual
submission of additional rigid model owners before the masked terrain
publication. It chains/restores the existing Renderer3D ModelPacketTap and
copies current posed rigid node and instance transforms, live material
selection, material/node filters and view-layer admission synchronously.
EcsLumaModelRender.h exposes drawEcsStaticModelsWithLumaCasters using the
existing universal hierarchy-derived ECS ModelDraw path. Retain the source
CPU geometry before upload. The host must not duplicate owners already in
WorldScene/terrain/GeometryScene rosters, and must certify the combined
caster domain. Collection refusal leaves the output unchanged, but ordinary
submission already happened exactly once. Auto LOD with a live chain,
GPU-selected indices, vertex overrides, skin/morph, nonordinary coverage
and unsupported material techniques still refuse. No new ECS component or
GPU mesh; GPU-driven selection remains a separate publication problem.
See docs/agent-handoffs/terraweave-geometry-clipmap-stage6c7j2.md.

## Stage 6c7k1 — retained CPU pose casters (skin + morph)

`captureLumaModelDraws` / `appendLumaModelDrawCasters` extend the existing
synchronous ModelDraw source to retained current CPU node matrices and
morph weights. Shared ModelCpuPosePrimitive implements sparse morph before
normalized skin rows and instance transform, using the same joint matrix
operation as Animation::paletteMatrices and the offline GI model source.
Active morphs require matching uploaded texture identity/range and retained
position deltas, including exact index-only aliases. Invalid palette, pose,
weight, range or missing retained data refuses the entire caster append.
The original strict rigid API is unchanged. No new GPU mesh or ECS state.
GPU-only vertex overrides, baked-only poses and GPU-authored selection still
refuse; automatic LOD chains still require an actual selected range. CPU
shader-equivalent math is not evidence of native bit/pixel parity. See
`docs/agent-handoffs/terraweave-geometry-clipmap-stage6c7k1.md`.

## Stage 6c7k2 — GPU-only rigid override caster candidate

GiGpuCasterRefitTopology / GiGpuCasterRefitMetal provide a bounded native
candidate builder using the exact current ModelDraw vertexOverride and source
index buffer (dedicated Metal rigid draws). A CPU prefix of ordinary/terrain
triangles can share the same 64B triangle and 48B node ABI. Compute expands
actual 60B vertex positions, records invalid index/nonfinite GPU data in a
status word, and refits deterministic fixed topology bottom-up via separate
ordered encoders. Caller supplies fenced inactive storage and pipeline handles;
no extra GPU geometry owner or readback. The receipt certifies encoding only,
NOT execution or status=0. This candidate is not yet a checked Luma publication:
the status-aware live consumer and native Metal evidence are still required.
GPU-only skinning/baked deformation, Vulkan and frustum-culled GPU STRATA
commands remain unintegrated. The main-view GPU STRATA cut alone is not a
complete offscreen shadow caster roster. See docs/agent-handoffs/terraweave-geometry-clipmap-stage6c7k2.md.


## Stage 6c7k3 — checked same-submission GPU caster publication

Metal-only explicit checked receiver route: supply disjoint, complete,
already rebased GPU override ranges in GeometryClipmapLumaPublicationRequest
(gpuCasters, gpuCastersDisjoint). Reserve their triangles from the SAME
whole-scene budget; no CPU paged cache simultaneously. The existing Luma
two-slot owner provides inactive triangle/node/status buffers, preserves
the active packet on refusal, fences failed writes and invalidates the CPU
sparse mirror. Source streams must remain immutable through submission.
Expansion sets an error bit; root refit sets the complete bit. The separate
PBR shader variant checks the exact complete word before any BVH ray read
and emits zero RGBA on invalid/partial status. No diffuse substitution or
temporal/confirmed-history reuse. Frame/fence/scene/revision must match the
publication. Same-frame composition is GPU-gated; the CPU records
gpuCasterCompositionEncoded separately from composited success. Optional
asynchronous four-byte status readback reports completion/status, with
unknown status on readback refusal; a fence alone is NOT geometry success.
No GPU mesh owner, vertex/index readback, production activation, Vulkan,
GPU-only skin/STRATA selection, analytical MACRO or indirect GI parity.
See docs/agent-handoffs/terraweave-geometry-clipmap-stage6c7k3.md; repository build, CTest and native Metal NOT RUN.


## Stage 6c7k4a — GPU complete STRATA caster frontier
Explicit Metal-only one-rigid-primitive diagnostic. The existing GPU selector
disables frustum culling and temporal hysteresis, uses checked transfers and
dedicated fenced range/counter/prefix slots. Actual staged metadata identity,
shared pooled VB/IB, primitive range, source revisions, current scene and GPU
fence are checked. The GPU scan refuses invalid/overflow/mismatched ranges and
reserves no more than the caller's fixed triangle budget. Parallel expansion
reads actual pooled indices and positions with the original baseVertex,
validates indices and finite positions, initializes all reserved slots (unused
slots are degenerate padding), and ORs the shared error word. No CPU selection
or vertex/index readback; no duplicate GPU mesh. This stage encodes a candidate
only; it does not mark status complete, refit or publish the STRATA ranges
inside live Luma. Next stage must combine exact CPU/override/STRATA reserves
and fence-owned status in the existing Luma producer. Off-camera per-primitive
coverage, not certified whole-scene ownership or main-raster LOD equality.
No Vulkan/native parity, skin, indirect GI or production activation.
See docs/agent-handoffs/terraweave-geometry-clipmap-stage6c7k4a.md; CTest/native QA NOT RUN.


## Stage 6c7k4b — combined checked GPU caster BVH
The STRATA complete-frontier receipt exports a generic GiGpuClusterCasterBatch
with the same current selection buffers, source/owner/frame/fence/scene/revision
validation and reserved triangle count. Luma has no direct STRATA link
dependency. The explicit checked masked request accepts gpuClusters alongside
gpuCasters and the real CPU terrain/other caster prefix. All reserves share
one bounded 65536-triangle capacity; duplicate selection receipts, cross-source
scratch/destination aliases and stale source publications refuse before writes.
The existing two Luma slots and producer-owned fixed scan/expand/refit pipelines
encode one status reset, CPU prefix, all override and cluster expansions, then
one bottom-up refit; only the last root writes the complete bit. GPU-only
empty subtrees (coincident/degenerate padding) use inverted bounds and the
shared Metal ray query skips them, preventing world-origin box inflation.
The same status-gated PBR and no-history rules from 6c7k3 apply. No CPU selected
index readback, extra mesh or GPU BVH owner. Host must provide the complete,
disjoint, rebased roster, exact source generations and reserve limits.
No automatic whole-scene enumeration, GPU skin, streamed GPU STRATA residency,
Vulkan, analytic MACRO, indirect GI or native parity yet.
See docs/agent-handoffs/terraweave-geometry-clipmap-stage6c7k4b.md; CTest/native QA NOT RUN.


## Stage 6c7k5a — checked RtDeform software visibility caster adapter
Explicit Metal-only RtDeformPurpose::CheckedVisibility does not require hardware
RT. Same deformation kernel (morph first, then skin or baked rows); CPU checks
all parameter/texture/source spans, Metal validates per-vertex palette slots
and final positions and ORs the shared candidate error word. One grow-only
model-relative scratch pose in the existing RtDeform owner, consumed immediately
by the existing indexed GPU triangle expansion. Dedicated ModelDraw sources,
including VIVID override plus skin, capture current actual pose, material/filter
and index inputs, with exact frame/fence/scene/revision admission. No CPU vertex
readback, new animation kernel, LOD re-selection or second mesh. This stage is
standalone: host supplies the private inactive candidate status/triangle
buffers and explicit idle lifetime; it does not mark the candidate complete or
publish into Luma. Next stage wires these primitive batches into the existing
mixed BVH publication/refit. Automatic LOD, pooled posed sources, unsupported
materials, concurrent hardware RT, Vulkan, native parity and production remain
unadmitted. See docs/agent-handoffs/terraweave-geometry-clipmap-stage6c7k5a.md; build/CTest/native GPU NOT RUN.


## Stage 6c7k5b — mixed checked deformed caster publication
The RtDeform source adapter exports a sealed GiGpuDeformedCasterBatch, with
immutable actual draw inputs, capture identity, exact device/frame/fence/
scene/revision and source generation checks. Borrow one explicit checked
RtDeform owner for the entire candidate; its scratch and parameter buffers
are checked against every source and inactive BVH destination. The mixed
packet accepts CPU prefix, override, cluster and deformed casters in one
65536-triangle budget, with at most 1024 posed primitives and 1048576
dispatched posed vertices per packet. Duplicate copied captures and multiple
deformation owners refuse. Deform -> immediate indexed expansion repeats
before the one shared root refit and status-gated PBR pass. No vertex/index
readback, new mesh, second animation kernel or hard RtDeform link dependency
in header-only Luma users. Optional captureLumaRtDeformCasters wraps the
explicit disjoint ModelDraw owners once. Host must keep source/owner resources
alive and release RtDeform only after actual GPU completion. No automatic
whole-scene ownership enumeration, Vulkan, pooled posed sources/auto LOD,
analytic MACRO, indirect GI or production switch. Native QA pending.
See docs/agent-handoffs/terraweave-geometry-clipmap-stage6c7k5b.md.


## Stage 6c7k6a — Vulkan pooled STRATA GPU caster path
Explicit checked Metal/Vulkan cluster frontier and existing mixed BVH owner.
Vulkan uses a four-buffer no-frustum/no-history/no-indirect specialization
of the existing STRATA traversal, then six-buffer scan/expand and shared
logical BVH topology refit. Requires six storage descriptors, 128-byte
push constants, checked storage transfers and existing pooled geometry.
No extra vertex/index owner or geometry readback. The Vulkan PBR layout
retains four storage buffers: after root refit, ordered checked GPU copy
mirrors the status word into meta.x of one reserved physical tail node;
logical node count excludes this record. The PBR variant accepts only the
exact complete word before any ray read, rejects inverted empty subtrees
and keeps prior history disabled. Failed status copy/encode quarantines
the inactive slot. Dedicated override and deformed ranges remain refused
on Vulkan (current raster/storage contracts differ). No automatic scene
enumeration, production activation or native parity claim. See docs/agent-handoffs/terraweave-geometry-clipmap-stage6c7k6a.md.


## Stage 6c7k6b — Vulkan checked dedicated software-deformed casters
Vulkan can explicitly bind immutable Vertex/Index/Storage sources through
the readonly geometry descriptor path (trusted readonly shader declaration,
not an arbitrary writable storage binding), with storage usage and actual
maxStorageBufferRange checks. Vulkan `setComputeBuffer` refuses both
dedicated Vertex and Index buffers, even when backed by storage usage.
Use `bindComputeGeometryRead` for these inputs, including the LumaWeave
opaque and alpha gathers. See [Vulkan compute access to geometry](vulkan.md). The RtDeform GLSL specialization removes the hardware RT
buffer-address extension/lookup, uses existing four TextureResources
buffers (pose, params, original source, status), and validates GPU joint
slots before reads and final positions. The same indexed expansion GLSL
reads the original IB and the existing reusable scratch pose, then uses
the existing mixed BVH, status-tail copy, PBR gate and GPU fence. Actual
dedicated raster skin, morph, baked and copy-mode primitives are admitted;
raw Vulkan ModelDraw.vertexOverride (including VIVID) remains refused
because Renderer3D rejects that route. No new mesh, CPU geometry readback,
hardware RT requirement or descriptor ABI. Pooled posed/automatic LOD,
whole-scene enumeration and native parity remain unverified. See docs/agent-handoffs/terraweave-geometry-clipmap-stage6c7k6b.md.


## Stage 6c7k6c — Vulkan dedicated GPU vertex override and VIVID
The same explicit modelVertexOverrideGpuReady gate now controls Renderer3D,
the raw indexed caster adapter, the RtDeform adapter and VIVID attachment.
Vulkan checks an immutable Storage vertex stream (existing vertex+storage
usage), typed original Index/Storage source, model-relative extents, same
device/submission and actual buffer sizes. Static/baked/pooled/independent
GPU indexed overrides remain refused. Existing raster uses the same override
handle for model passes, no new geometry owner or pose stream duplication.
VIVID uses the original CSR morph and 60B packing GLSL bodies with a Vulkan
push-constant specialization; immutable checked Vulkan weights and checked
dispatches do not mark a refused output fresh. Per-actor outputs, sharing
and current-frame attachment remain unchanged. Opt-in writesVertexInput
barrier orders previous graphics vertex/index reads before a reused stream
is overwritten. Raw override and skin-after-override now enter the same
Vulkan checked BVH and status-gated Luma. No automatic scene enumeration,
pooled deformed streams, unsupported materials, native pixel/shadow parity
or production activation. See docs/agent-handoffs/terraweave-geometry-clipmap-stage6c7k6c.md.


## Stage 6c7k7a — automatic disjoint ModelDraw caster routing
Frame-scoped LumaMixedCasterRoster consumes the real pre-cull ModelDraw
tap once, chooses exactly one retained CPU / raw GPU override / checked
RtDeform source route, and never retries a refused GPU input as bind pose.
One global bounded triangle/work budget; exact Model::order, view policy,
frame/fence/scene/revision, origin and owner admission. Existing taps
remain chained and raster still submits on refusal. Explicit complete CPU
and STRATA cluster owner appenders preserve terrain fallback tags and
reject duplicate cluster selection receipts. Sealing still requires host
certification of complete disjoint external owners. The optional checked
mask request binds the sealed spans and verifies source identity and
current submission before publication. No independent scene traversal or
GPU BVH owner. GeometryScene's actual GPU-selected route, world owner
enumeration, non-ModelDraw casters and production activation remain next
steps. See docs/agent-handoffs/terraweave-geometry-clipmap-stage6c7k7a.md; native tests NOT RUN.

### Stage 6c7k7b — explicit GeometryScene mixed owner

`GeometryScene::drawWithLumaMixedCasters(renderer, roster, origin)` captures the actual once-submitted, visible-layer rigid and selected portable/streamed/compacted STRATA sources. The scene must retain CPU caster geometry, with automatic model LOD, HLOD, legacy geometry substitution, surface proxies and inset disabled. Partial material sources refuse. GPU-indexed Vulkan raster selections enqueue exact accepted source/primitive/world/instance descriptors; after ordinary scene submission, the existing STRATA selector dispatches complete off-camera caster frontiers (no frustum or temporal selection), conservatively reserving all logical archived triangles. The roster charges CPU, GPU and other owners together and rejects duplicate named owners, stale policy/origin, unsupported data or incomplete preparation. Scene/model/selector resources must stay alive and immutable through checked publication and submitted GPU work. An exhausted shared selector or reserve refuses publication; it is not a new raster fallback. The path is diagnostic/explicit, not a production switch; later draws/views sharing selector slots need budget validation. WorldScene/TerraWeave masked owner integration and whole-world/native acceptance remain pending.

### Stage 6c7k7c — WorldScene and mask-bound terrain owner

Call `drawTerraWeaveWorldWithLumaMixedCasters(world, terrain, renderer, originCell, originCellSize, roster, otherOwnersComplete, allowCertifiedSurfaceGroup)` instead of ordinary `WorldScene::draw` for this explicit route. Actual authored chunk ModelDraws enter the roster during their normal submission; no duplicate world enumeration. The world replacement cells must exactly match the runtime residents. A single named, borrowed masked CPU owner is registered before `seal(true)`; the host separately certifies all vegetation/Horizon, grass, water, Caverns, buildings, and other custom/dynamic providers. Do not wrap the same world draw in the generic tap or mix legacy `additionalCasters` with a sealed mixed roster. Bind the roster to the existing masked Luma request; after actual mask certification, only unsuppressed current visual patch triangles are collected through the same filter as fallback rendering, with tags only for replaceable regular heightfields. Both the original roster remaining budget and the actual mask residual budget apply; sealed spans remain immutable. Current scene/renderer, rebase, soil/surface epoch and visual publication identity (including adaptive same-soil changes), authored residency/replacement generation and exact cell roster are rechecked. Refusal preserves ordinary raster submission and blocks incomplete Luma publication. No new scene/BVH owner, no production activation; full host integration and native verification remain pending.

### Stage 6c7k7d1 — explicit mixed scene host transaction

`engine/world/TerraWeaveMixedLumaScene.h` exposes
`drawTerraWeaveMixedLumaScene` as a synchronous opt-in replacement for the
normal world, GeometryScene, external owner and runtime terrain submissions.
Pass the existing active renderer/post, prepared sparse clipmap view, pages,
exact world cell origin, scene/revision, one triangle budget and immutable
named owners. Each owner selects ModelDraw capture, an explicit receipt
append, or certified non-caster. `makeEcsStaticModelLumaOwner` borrows the
existing universal ECS presentation traversal and uses the transaction
rebase. The named plan is bounded (64 owners including world/terrain/
optional GeometryScene) and rejects malformed/duplicate identities before
any draw; submitted=false means the caller may use its normal route.
Valid plans submit each ordinary owner once even on diagnostic refusal.
The mandatory pure host certificate covers embedded/absent providers,
GeometryScene lifetime and complete disjoint source coverage; each named
owner also supplies a current-generation proof. The roster rechecks it at
seal, bind and publication (including after mask collection). The same
existing sparse masked bridge alone publishes/registers/suppresses terrain.
False rosterBound or terrain Fallback is not a GPU execution result;
rosterBound only reports CPU binding. No extra scene, traversal, mesh, BVH
or implicit production activation. Other vegetation/Horizon, Caverns,
grass, water, building and custom casters still need real disjoint receipts
or valid non-caster proof; no automatic whole-world parity. Real combined
portable/GPU GeometryScene, ECS/WorldScene/terrain and cross-view selector
acceptance remains pending. Build, CTest, catalog and native QA NOT RUN.

### Stage 6c7k7d2a — native mixed-scene integration fixture and preflight

The explicit host now refuses diagnostic collection before consuming shared
selector/caster work if the active post cannot publish the fresh exact
revision, the real height owner or stamp differs, or the prepared stable PBR
material does not match the same observer/rebase. Ordinary draw submission
is preserved. Existing publication-time gates remain authoritative.

Added the opt-in driver-backed CTest
`terraweave_mixed_luma_scene_vulkan` (Vulkan + STRATA build). It loads two
real hashed WorldScene chunks, two real prepared STRATA instances including
one outside the camera, a hierarchy-derived ECS model, and two resident
runtime terrain patches, with a nonzero common rebase. Separate portable
and GPU STRATA configurations exercise the actual mixed host, exact mask,
checked HDR receiver passes and native Luma completion. Rejected proof,
mid-submission stale owner, insufficient shared budget and insufficient
mask residual cases assert once-only ordinary submission; the later-view
stress uses the existing GeometryScene selector in the same RHI frame.
The test-only parity gate is not a production certificate. Use
`--require-device` for a no-skip native acceptance run. This source is
authored, NOT compiled or executed here. No pixel parity, real LENS
scheduler integration, Metal execution, or native acceptance claim.

### Stage 6c7k7d2b — checked view demand and early refusal

The mixed host declares an explicit checked-only Luma demand before capture.
Even if the mask, owner proof, budget or GPU preflight refuses before a new
BVH is published, the current view cannot composite an old ordinary BVH
or confirmed direct history. A demand is exact to the requested geometry
revision, idempotent for the same revision, sticky-invalid on conflicting
or zero revisions, and reset at beginView/resolve/shutdown. Legacy callers
which never declare the demand retain their ordinary route.
The host also refuses pending terrain or uncertified surface groups before
mixed capture. Ordinary raster registration remains unchanged. The native
combined fixture now renders the very first refused view with a previous
ordinary geometry packet already published; it requires no direct composite,
dispatch or history reuse, followed by a fresh successful checked view.
Native fixture authored, not run; no pixel or whole-world parity claim.

### Stage 6c7k8a — embedded buildings and grass

The mixed host accepts explicit `TerraWeaveMixedLumaEmbeddedOwners{buildings,
grass}` switches (default false for existing manually certified callers).
Opted-in WorldScene building owners are captured via the actual named
shell/aperture/lift ModelDraw submission; a failed provider refuses the whole
roster, even if it submitted some geometry. Duplicate attachment uses the
existing WorldScene deduplication, and an external plan reusing the exact
embedded identity is rejected before drawing. Attachment/elapsed policy is
rechecked through the existing masked world guard. The host still freezes
building simulation/presentation sources through submission and GPU lifetime.
Opted-in grass is submitted once before seal; the existing masked bridge
skips only that already-submitted grass in success and ordinary fallback.
Legacy grass no-shadow draws cost no triangles. For shadow-casting grass,
opt into GrassPatchRenderer::setLumaCasterGeometryRetention before upload;
the actual retained CPU mesh is eligible with ordinary opaque coverage,
model LOD disabled and no shader vertex deformation. RT-only foliage
classification does not change CPU visibility. Grass publication/wind/
presentation generation is rechecked. Unsupported graph/animated coverage
refuses, never approximates with bind pose. No additional mesh, ECS or BVH.
Forest/Horizon, cave/custom/analytical coverage and native acceptance remain
open. Existing ordinary draw behavior and production settings are unchanged.

### Stage 6c7k8b — exact rigid Forest tiers and embedded capture

`ModelDraw::hostSelectedRigidLod` is a universal opt-in authored rigid detail
route. It uses the existing forcedModelLod clamp in Renderer3D and retained
caster extraction even with automatic model LOD disabled. Static packet
replay, independent shadow LOD and GPU screen-size LOD substitution are
excluded for explicit draws. No alias mesh, extra GPU allocation or new
selector. The selected primitive keeps its actual node/instance matrix,
including borrowed CPU branch poses; invalid explicit requests stay at
base geometry in the ordinary raster but refuse checked publication.
Forest manifest `retainLumaCasterGeometry` (defaults to the world retention
setting) keeps real uploaded prototype and exposed-root CPU geometry.
`explicitRigidLod: true` independently selects existing Flora High/Medium/Low
tiers for merged or per-branch rigid meshes; default false preserves old
raster policy. The mixed host's third embedded switch, forest, captures
the actual named WorldScene forest submission once, never a second scatter.
Revision covers residency, presentation tick, wind/season, roots, plant
condition, hidden/recruited/regrowth state and upload. Pending root uploads,
vertical origin mismatch and debug skeleton mode refuse the diagnostic
route. CPU opaque geometry and existing rigid transforms only: active GPU
wind graph, cutout/impostor coverage and independent auto LOD remain
unadmitted. Host still certifies the full presentation domain, including
other non-forest providers. Native QA pending.

### Stage 6c7k8c1 — canonical rigid canopy vertex motion

The checked CPU reference evaluates the actual built-in canopy wind graph
using retained vertex position/RGBA8 alpha, pre-offset rebased world
position, actual node/instance matrix and borrowed rigid draw parameters.
Object-space offset is applied before the same world transform, not a
second forest mesh or collision proxy. Only the canonical graph identity
is admitted; arbitrary ShaderGraph, skin/morph, baked/lightmap parameter
aliasing and alpha coverage still refuse. Explicit rigid LOD may now
retain its authored selection with this known topology-preserving graph.
The mixed roster only enables the reference while capturing the actual
Renderer3D ModelDraw, with a live Metal/Vulkan graph sampler route and
no competing baked GI, dynamic GI or environment. The borrowed renderer
proof is rechecked at seal/publication. Direct collectors default to
strict refusal. Parameter/coordinate ranges are bounded; native GPU
floating-point position parity is NOT yet verified. Hierarchical packed
WindRig, Horizon spatial/field graphs and alpha coverage remain pending.

### Stage 6c7k8c2 — texture-free spatial and exact-field vertex motion

The existing canonical rigid CPU position reference now admits the engine-owned spatial and exact-field Horizon wind program identities in addition to canopy/grass. It decodes the submitted RGBA8 vertex payload and actual I.anim rather than querying or resampling the wind field, and applies the same object-space offset before the node/instance transform. The same renderer proof (Metal/Vulkan, graph sampler budget, no baked/dynamic GI or environment) now also excludes RT and wind debug and rechecks renderer policy at publication. The existing named roster and rigid LOD contract are reused. Unknown graphs, alpha coverage, lightmap/skin/morph aliasing and unavailable graph routes refuse. Horizon owner capture and exact CPU retention of mutable GPU-updated vertex generations are still separate pending work; no claim that all Horizon cards are representable. Texture-backed hierarchical WindRig remains pending. Authored reference cases, not driver parity; full build/CTest/catalog/native GPU NOT RUN.

### Stage 6c7k8c3 — checked hierarchical packed WindRig

The existing canonical rigid caster route now evaluates the first-party WindRig graph using its actual resolved rig/atlas RGBA8 texture bindings, retained uploaded pixel generations, authored vertex node/flutter payload, submitted I.anim and the shader's cofactor/transpose normal convention. It reuses PackedWindRig rather than generating a second hierarchy. The reference checks dimensions, header, each bounded parent/mask path, live RHI metadata and finite affine transforms. Existing retention opt-in preserves only the required shared table/atlas CPU pixels; ordinary upload behavior is unchanged. Up to 256 unique source receipts are checked again at seal/publication against model revisions, exact image generation/handle and renderer two-slot admission. Missing generation (including uncertified pre-borrowed atlases), invalid data, unknown graph, lightmap/skin/morph/alpha coverage and unavailable native sampler routes refuse rather than approximating. CPU/reference only: no native shader position/raster parity claimed. No second mesh, ECS or BVH owner. Native build, CTest and catalog NOT RUN.

### Stage 6c7k8d1 — bounded nearest-mask caster coverage

The checked retained caster path can represent clamp-addressed nearest RGBA8 alpha masks with the existing 64-byte BVH triangle ABI. It clips original deformed triangles in barycentric space against the opaque texel-cell runs, using actual transformed UVs, base alpha, cutoff and the certified uploaded pixel generation. Transparent holes contribute no triangles. Raster ModelDraw and GPU meshes remain unchanged; generated triangles belong only to the existing checked BVH packet. All examined cells, including empty cells, charge the shared inspection budget, and emitted triangles charge the existing global triangle budget. Pixel-generation/handle/model revision receipts are capped and rechecked at publication. Ordinary direct collectors remain strict by default. UV rotations and clamp edges are handled; nearest boundary ties and native precision still require acceptance. Linear/mipmapped, repeat, VT, compressed, procedural, hair/eye and differing vertex-alpha/shadow coverage remain explicitly unadmitted. Standard foliage/impostor textures are often linear/mipmapped and are NOT claimed supported by this stage. Native build, CTest, catalog and GPU parity NOT RUN.


### Stage 6c7k8d2 — CPU UV-aware filtered visibility reference

`GiCpuAlphaVisibility` builds exactly one original triangle per input, reuses the existing BVH topology and keeps an immutable UV/material sidecar reordered with the BVH source permutation. A rejected alpha intersection does not shorten traversal; the next opaque hit, including another triangle at the same distance, remains eligible. It supports explicit nearest or bilinear base-level sampling, explicit trilinear mip chains (including supplied coverage-preserving alpha bytes), independent clamp/repeat addressing, interpolated vertex alpha, base alpha and cutoff. Ray-wide LOD is an explicit input, not a raster derivative. Caps: 65,536 triangles, 256 images, 64 MiB retained single-channel alpha and 4096x4096 per base level; malformed sources/rays refuse. The legacy 64-byte GPU triangle ABI and 8192 legacy BLAS cap are unchanged. This is a CPU reference, **not** an admitted native Luma/RT caster packet: no upload provenance, live material capture, ray-footprint policy, GPU sidecar binding, native shader parity or production activation yet. Authored regression cases in the existing visibility caster test; full build, CTest, catalog and native GPU NOT RUN.


### Stage 6c7k8d3 — checked retained ModelDraw alpha capture

Actual successful uncompressed RGBA8 uploads can retain immutable one-channel alpha levels: nearest base level and explicitly uploaded alpha-coverage mip chains only. The existing keepPickingGeometry mask path opts in before upload; shared cache borrow/promotion copies the actual handle-bound generation, and release drops the model lease. Failed explicit mip uploads, driver-generated mips, compressed/VT/procedural sources and uncertified pre-resident textures do not acquire a receipt. The explicit CPU-only `LumaCpuAlphaDrawCapture` reuses the actual retained ModelDraw selection/pose/wind/UV path, existing renderer tap and shared inspection/triangle limits. Image generations are shared without copying alpha bytes per instance; original triangles and transformed UV/cutoff sidecars are sealed into the immutable reference after host completeness/lifetime proof, frame/fence, model revision and texture checks. The public legacy/native adapter cannot opt in and still refuses filtered coverage. Different colour/shadow vertex-alpha coverage, draw fade, unsupported geometry or native sampler policy remain unadmitted. No native sidecar binding, raster LOD parity, scene-wide mixed-owner integration or production activation yet. Recording regressions authored for actual Model upload, fallback refusal, transformed material overrides, stale revision, frame and budget refusal, and immutable lifetime. Build, CTest, catalog and native GPU NOT RUN.


### Stage 6c7k8d4 — native UV-aware direct shadow candidate

The existing Luma producer has an explicit checked CPU-authored alpha geometry route on Metal and Vulkan. It packs one UV/material sidecar per original BVH triangle (in sorted order), image/mip descriptors and four alpha bytes per uint into the meta lanes of physical nodes after the logical traversal prefix. This reuses the existing two fence-protected paged slots, 64-byte triangle/48-byte node ABI and four Vulkan storage bindings; no extra scene/GPU geometry owner. Native alpha bytes cap is 16 MiB (CPU reference remains 64 MiB), and physical node storage is separately bounded. A dedicated PBR compute variant continues traversal after transparent intersections and samples nearest/bilinear/trilinear clamp/repeat alpha. Explicit per-hit ray-cone policy uses receiver pixel footprint, light source radius, world-plane UV gradients and bounded oblique projection; it is not raster derivative equivalence. CPU-authored data is validated and uploaded transactionally; failed writes preserve the previous active slot. Frame/fence/scene/revision, checked receiver publication, no diffuse substitution and no persistent/temporal history are enforced. Ordinary opaque and status-gated GPU-refit routes remain distinct. The mixed GPU-only refit/STRATA/RtDeform and terrain-mask integration still need an index-corresponding alpha sidecar tail and status proof; this stage does NOT admit those filtered casters or activate production. Recording tests authored for packing, ordering, both backend publication, failure/expiry/legacy transition; native shader compilation, CTest, catalog and GPU parity NOT RUN.


### Stage 6c7k8d5 — fixed-order mixed GPU alpha publication

The real mixed caster roster now has explicit `enableAlphaVisibility()` before owner capture. It shares the existing inspection/triangle budget and retained ModelDraw adapter, requires a live host completeness proof, checks actual retained image generations, and never exposes alpha-blind CPU spans to legacy callers. External strict opaque/already-clipped owners remain unchanged. The actual mask/suppression publication barrier preserves surviving CPU sidecar order, appends opaque masked terrain/owner coverage, and builds either the sorted CPU packet or a fixed-order tail for the existing mixed GPU refit. The fixed tail has exactly one sidecar per original prefix/reserved triangle; existing strict override, STRATA cluster reservations and RtDeform suffix are opaque, including empty reservations. The same inactive slot encodes tail upload before expansion/refit, with status mirror at the original Vulkan offset and alpha header following it; Metal uses its original separate status buffer. Combined PBR variants gate on the exact GPU status before UV-aware traversal. No extra BVH owner or ordinary fallback; frame/scene/revision, host/image proof and no temporal history remain enforced. No support is claimed for **filtered GPU-only** source vertices or material coverage not certified by the retained path, and production remains opt-in. Recording regressions authored for fixed order, wrong count rejection, combined publication, stale source and hidden legacy span. Native shader compile/build/CTest/catalog/actual combined scene GPU parity NOT RUN.

### Checked mixed host alpha opt-in (6c7k8d6)

`TerraWeaveMixedLumaEmbeddedOwners::alphaVisibility` explicitly enables the UV-aware mixed host path before capture. The retained forest/grass sources must already satisfy the same live image/geometry proof; the legacy CPU paged cache cannot be supplied in this mode. Public request casters are empty/incomplete, and only the checked publication borrows the aligned CPU source. `alphaVisibilityBound` indicates binding, not GPU acceptance. Build/CTest/catalog/native parity NOT RUN. See `docs/agent-handoffs/terraweave-geometry-clipmap-stage6c7k8d6.md`.

### Stage 6c7k9 — retained Horizon and real Arbor impostor caster integration

The existing Horizon runtime gains a pre-stream `lumaForestCasters` policy. Only its real forest cards become shadow casters; distant ground stays a non-caster. The actual worker model requests explicit alpha-coverage mips, preserves original vertex/index arrays and the uploaded alpha generation; active/cache/transition ownership moves the same Model. The opt-in disables the legacy unchecked atlas/terrain in-place patch, using the existing full region upload instead. Checked sparse wind writes mirror EACH accepted range into the retained Model, including partial refusal, with geometry revision advancement and mirror preflight. The ordinary patch/streaming/crossfade behaviour remains unchanged when disabled; existing blended transition draws remain non-casters (no invented opaque shadow). No duplicate GPU mesh/atlas. A separate `terraweaveForest.lumaImpostorCasters` option requires retained geometry and enables real bark/leaf mask casters in every authored azimuth override before upload; seasonal blended leaf noncasters remain unchanged. The actual WorldScene and masked host gain a trailing `embedded.horizon` switch and live revision/mirror checks; enabled Horizon/impostor casters require the actual embedded owner and alpha route. Missing or stale mip/geometry proof refuses checked lighting, preserving ordinary raster. Existing finite triangle and alpha atlas budgets still apply, and card shadows represent authored proxies, not original near tree volumes. Recording fixtures authored for real generated Horizon and trimmed Arbor impostor sources, uploaded mip receipt, partial wind retry, native packet build, and noncaster policy. Full build, CTest, catalog, native Metal/Vulkan and actual visual/performance acceptance NOT RUN. Production remains opt-in.

### Stage 6c7k10 — checked flat-world Caverns visibility integration

The actual native Caverns owner can opt into retained source geometry before opening/staging. The existing shard GeometryScene instances retain the same raster Model bytes, including ordinary and portable STRATA paths. A translation-only non-HLOD GeometryScene draw carries one parent translation through ordinary draw, residency demands, portable selection, GPU frontier transforms and debug output; no world instance or simulation coordinate mutation. Caverns uses these actual committed shards, not a reconstruction from collision or SDF, and refuses catalog-only/external ownership, pending graphics stages, uncommitted edits, closed rim barriers, restore/recovery or stale revisions. Existing ordinary draw remains available. The mixed host gains a CheckedGeometry owner route that claims one composite identity and submits each actual disjoint child once, sharing the existing global roster budget. For a nonzero terrain surface epoch, the host now requires exactly one current typed surface-group proof, not only the old scope boolean. makeCaveLumaSceneOwner binds the identical immutable native rim group and terrain binding, actual committed volume revision/physics leases, soil revision, terrain residency and protected cut-tile classification; only terrain fallback owns surface rim triangles, and volume/collar geometry remains untagged. Existing suppression cannot replace cut tiles with a full heightfield. All proofs are borrowed for one synchronous view; the existing renderer/physics/GPU retirement owners remain authoritative. No independent cave scene or ray solver, no gameplay schema changes, no implicit default-client or planetary activation. Authored recording regression checks composite route shape, exact epoch/soil, duplicate and stale proof, catalog-only refusal, retention policy and signed rebase. Full build, CTest, catalog, native Metal/Vulkan, portal lighting/pixel parity and performance NOT RUN.

### Stage 6c7k11a — standalone MACRO3 direct ray grain visibility

Opt-in ray-only diagnostic for actual retained opaque rigid base ModelDraw charts. Reuses the existing MACRO seed, cell jitter, density, ellipsoid dimensions, metric UV transform and bounded 3x3 intersection/fade. A grain-tagged sidecar in the existing alpha packet carries metric UV and compact parameters, not another mesh or persistent point cloud. Flat and mixed GPU-refit publications retain original triangle/node ABIs and four Vulkan storage bindings. The maximum positive ray correction is bounded by two grain heights and the 0.6 direction admission; traversal visits base intersections up to best+padding, then updates best only for an accepted closer positive hit. CPU oracle, MSL and GLSL implement the same projected-footprint policy. Grain chart/normal/precision and normal texture binding proof are checked; a fixed refit tail must match actual grain prefix triangles byte-for-byte, and GPU-only suffix remains strict. Shared global limits plus a maximum of 8192 grain triangles. Model capture, GeometryScene's actual retained base route and TerraWeave host explicitly opt in, sharing existing alpha publication lifetime and opaque fallback rules. Material/geometry revision or source changes refuse publication. This is not a continuous height-field or composite grain-on-height implementation, not a fully displaced receiver, and not a general solid (base footprint clipping, front-facing and steep-ray restrictions remain). Luma's existing 20 mm receiver bias and 1 mm hit cutoff remain unchanged; this does not prove micrometre self-shadowing. Checked terrain analytic palette/combined height, nonplanar or nonmetric charts, alpha+grain, GPU-only MACRO and displaced receiver parity remain excluded. No production activation. Authored recording/CPU regressions for positive hits beyond base segment, nearest ordering, footprint fade, chart refusal, exact fixed prefix matching, both backend publication and actual retained ModelDraw. Full build, CTest, catalog, shader compilation, real GPU rendering/performance NOT RUN.
