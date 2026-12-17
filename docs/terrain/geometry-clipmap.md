# Geometry Clipmap — TerraWeave presentation

Status: stage 6c1 source integrated on integration/terraweave-macro-20261130:
canonical MACRO profiles and appearance, selected terrain native tile
occluder replay, original color/depth and material state. Native terrain
microgeometry candidate depth/eligibility, production parity and actual
GPU acceptance remain pending.

## Ownership

`engine/render/GeometryClipmap.h` is a C++20, graphics-backend-independent
presentation primitive for sampled X/Z heightfields. It owns neither heights
nor simulation, and does not include TerraWeave, a game module, ECS or RHI.
TerraWeave/Earthworks remains the authority for terrain; the existing fixed
collision, cave cuts, navmesh, GI geometry and soil revision contracts remain
intact. Each LENS observer can calculate a separate clipmap plan and reuse the
same templates. A future host must keep camera-dependent presentation strictly
separate from gameplay residency.

## Native API

- `GeometryClipmapSettings`: quarterCells (power of two, 4..64), 1..16
  levels, base sample spacing in integer centimetres.
- `GeometryClipmapTemplates(q)`: one immutable integer X/Z lattice and five
  index variants. Upload once per device/configuration in the future RHI host.
  `vertices()` and `indices(topology)` borrow spans valid for the template lifetime.
  The caller must keep templates alive; no GPU resource ownership is implied.
- `planGeometryClipmap(settings, cameraXcm, cameraZcm)`: allocation-free,
  per-observer plan with absolute world centimetres and topology IDs.
  Throws for invalid configurations or coverage outside +/-1e9 cm.
  Consume `active()` only from a valid plan returned by this function.

```cpp
#include "engine/render/GeometryClipmap.h"

using namespace aiverse::render;
const GeometryClipmapSettings settings{16, 8, 100};
const GeometryClipmapTemplates templates(settings.quarterCells);
const auto cameraA = planGeometryClipmap(settings, 0, 0);
const auto cameraB = planGeometryClipmap(settings, -4200, 9876);
// These are descriptors, not draw calls. Use each level's origin and spacing,
// shared lattice and selected index variant for a future heightfield shader.
for (const auto& level : cameraA.active()) {
    const auto vertices = templates.vertices();
    const auto indices = templates.indices(level.topology);
    // vertex X/Z world cm = level.origin + integer lattice * level.spacingCm.
}
```

## Geometry and seam contract

Each level is a 4q-by-4q square with a 2q-by-2q inner hole except level 0.
The sample step doubles outward. The centre snaps down to a multiple of
twice the level step; relative to its coarser neighbour, the finer centre
is offset by either zero or one coarse sample per axis. The ring hole is
selected from four possible offsets, so the union is gap-free in X/Z.

Odd outer-border vertices are removed from the indexed topology; degenerate
triangles are discarded. The remaining fine boundary segments exactly match
coarse hole segments, without skirts. A future height sampler must use the
same world-space sample at every shared edge vertex (including residency
fallback) to retain the seam in three dimensions. These are topological
seams, not a temporal geomorph or proof of GPU height parity.

Default q=16: 4,225 shared lattice vertices, eight level descriptors, five
precomputed index variants. The level plan has fixed capacity 16 and does
not allocate. No measured frame-time or draw-call improvement is claimed.
A ring is presently one indexed mesh, not a spatially culled group of tiles.

## Integration roadmap

1. **Stage 1:** immutable topology, signed-centimetre snapping and per-camera
   planning, plus CPU test source.
2. Stage 2: revisioned GPU height/control cache from the canonical Earthworks
   snapshot; dirty-page uploads, signed coordinates and missing-page policy.
3. Stage 3: RHI vertex displacement and draw integration, conservative bounds,
   height parity, temporal LOD morph and shadow/depth/secondary camera parity.
4. Stage 4: hybrid backend selection with existing adaptive terrain, one-quad
   flat patches, cave rims and STRATA. Never draw two representations of the
   same ground. Exclude clipped/non-heightfield topology from the regular path.
5. Subsequent stages: material palettes, detiling, displacement and MACRO,
   optional NEREID and planet adapters, LENS/Studio and performance acceptance.
   Existing scene owners retain their responsibilities.

The algorithm here is independently authored; no Terrain3D source or
Godot dependency was copied. Geometry clipmaps are a general published
terrain technique. The reference project is
https://github.com/TokisanGames/Terrain3D.

## Verification

`aiverse_geometry_clipmap_test` / CTest `geometry_clipmap` checks winding,
area, index ranges, manifold edges, exact world-space seam intervals, all
ring offsets, signed coordinates, invalid inputs and independent camera plans.

Native C++ build and CTest: NOT RUN at stage 1. An independent JavaScript
translation was executed during implementation, covering all 25 combinations
of five supported quarter sizes and five index variants for winding, area,
manifold edges and boundary intervals. This is not native test evidence.
At stage 1 there was no GPU path or visual acceptance.

## Stage 2: world height cache and observer atlas

`engine/render/GeometryClipmapHeightCache.h` owns a bounded LRU of 16x16
world-aligned sample pages keyed by spacing and signed page X/Z. Samples are
lazy and use the read-only canonical sampler. There is one page cache per
world; it does not depend on camera position. All cameras with matching sample
spacing can share pages. No gameplay or persistence state is stored in this
cache. No default height is fabricated if sampling fails.

`GeometryClipmapHeightStamp{epoch,revision}` identifies the stable world
snapshot. The host supplies a unique, never-reused epoch on restore/rollback
(including equal numeric revisions), base changes and world replacement. It
calls `advance` at a source barrier; sampling and uploads are owner-thread
operations against the same immutable snapshot. The cache keeps one complete
delta transition. An older view or missing delta triggers a full refresh;
a same-epoch revision rewind is rejected. Partial invalidation evicts
intersecting pages conservatively.

`prepareGeometryClipmapHeights` constructs a transactional batch against
the last successfully published per-observer window. Each level has a
(4q+1)^2 toroidal R32F slice in metres. The physical texel coordinate is
positiveMod(worldCm / spacingCm, side). Common samples remain in place when
the origin snaps. Only newly entering or dirty samples are uploaded. Wrapped
rectangles are split into physical non-overlapping rectangles. The current
planner scans a bounded mask on changed levels, does not scan unchanged levels,
and samples only the selected cells. Incremental-mask CPU cost, page-cache
miss cost and float precision at extreme elevations remain to be measured.

`publishGeometryClipmapHeights` validates the batch and publishes the new
window only after every transfer succeeds. A partial failure clears the
window; the existing renderer must remain the fallback until a complete
refresh succeeds. If the texel budget is insufficient, preparation returns
nullopt without changing the prior publication. Old publication may be used
only while its world stamp and coverage remain suitable; otherwise use fallback.

`engine/world/TerraWeaveClipmapHeightSource.h` binds Earthworks without
duplicating heights or changing soil. It validates ordered contiguous edit
revisions, expands dirty bounds conservatively by the source grid spacing
for bilinear sampling, and leaves a safe world-edge margin.

`engine/render/GeometryClipmapHeightRhi.h` specifies one nearest-sampled,
single-mip R32F Texture2DArray (one slice per level). It accepts a dedicated
host-owned texture and invokes checked Device::updateTextureRegion uploads.
Default q=16, levels=8: 135,200 payload bytes (about 132 KiB), excluding
backend overhead. This is a calculation, not measured GPU allocation.
The caller must prove exclusive write access: no pending GPU use or captured
reader, no active render pass, same dedicated texture/window pairing. On a
new texture clear the window before a full upload. The existing Device
allocation-budget/retirement owner must manage resource creation and lifetime.
There is not yet a production atlas owner, lease/ping-pong rotation, upload
scheduler or actual vertex shader draw. Unsupported backends retain fallback.

`aiverse_geometry_clipmap_height_test` / CTest `geometry_clipmap_height`:
source coverage of shared pages, scrolling, negative coordinates, dirty edits,
budget deferral, failure recovery, epoch reset, Earthworks interpolation and
RHI descriptor validation. No compiled native or hardware GPU test yet.

## Stage 3a: immutable GPU geometry and diagnostic rendering

The existing RHI owns all graphics operations. No native backend calls and
no new scene or physics authority. `GeometryClipmapGpuRenderer` creates one
immutable Float2 lattice VB and five UInt32 IBs per world/configuration,
once on the graphics owner thread inside a recording frame before passes.
It charges their logical allocation to the existing Device shared
GpuAllocationBudget. The same buffers are reused by all prepared views.
The current diagnostic path issues one indexed draw per active ring.

The bounded atlas pool (default 6, maximum 32 slots) allocates only when
needed. `prepare(device, worldPages, observerId, plan, maxTexels)` returns
an immutable `GeometryClipmapGpuLease` or no lease. Identical current
observer/window/stamp can reuse a slot without writing. Otherwise the slot
must have no outstanding CPU/capture leases AND its last GPU submission
fence must have completed. Every upload attempt and draw records the
actual Device GPU fence. A failed transfer invalidates the slot window.
No CPU frame count, waits or forced eviction in prepare/draw. When there
are no safe slots or the allocation/upload budget denies the operation,
the caller must use its existing fallback. The host retains the atlas
owner until all captures and submitted GPU work are complete.

The resource lifetime API is explicit: initialize while recording but
outside passes; prepare before passes; draw inside the host pass; shutdown
between frames. `shutdown(device)` is nonblocking and refuses to destroy
resources if any lease survives or the GPU fence is incomplete.
`shutdown(device,true)` permits the existing idle barrier only at explicit
shutdown. Failed partial initialization is not silently retried; call
shutdown before reinitializing. A Device without a real GPU submission
timeline, R32F/2D-array support or valid shaders/pipelines stays unsupported.
The caller must keep the same world cache alive for the owner's lifetime.
Settings/format changes use a separately retired owner, not a hot overwrite.

`GeometryClipmapDrawData.h` defines the 128-byte GLSL std140/MSL uniform ABI.
Keep X/Z in signed rebased integer centimetres through vertex addition, then
convert to metres so shared seam positions agree. The texture addresses use
global modulo origins and local integer lattice coordinates. Heights use
nearest R32F texelFetch/read (no implicit mip filtering). The optional
outer transition band blends to the exact planar triangles of the next
coarser heightfield. Shared outer edge vertices coincide with coarse samples,
and the coarse inner boundary is outside its own morph band. This is spatial
geomorphing, not yet temporal snap-transition smoothing or velocity parity.

`GeometryClipmapGpuShaders.h` supplies shared vertex code for both colour
and depth-only variants, in GLSL and MSL. The diagnostic colour uses a
geometric derivative normal and simple fixed light. It is not a production
PBR shader. The requested colour target is RGBA8/RGBA8_sRGB/RGBA16F; current
pipelines are single-sample. Depth-only uses the same geometry and a
pass-specific VP. Real shader compilation, depth coverage, HDR display and
native backend parity still need tests. No D3D/CPU shader fallback claimed.

`GeometryClipmapRenderer3DBridge.h` registers opt-in diagnostic draws through
existing Renderer3D::drawCustomOpaque and drawCustomShadow. The callbacks
hold owner and atlas leases, and use the actual main/light matrices at
execution. Call after beginScene, once the atlas is prepared, with the
correct host rebase origin and main-pass target format. Use a dedicated
heightfield-only diagnostic scene with no overlapping legacy terrain.
Registration is not a GPU draw success signal. The bridge does not
automatically disable existing terrain; it does not yet cover reflection,
spot shadow, GI receivers, RT, motion vectors or production capture replay.
Do not enable it as the default terrain renderer.

Stage 3b must integrate real shared terrain material/light/shadow receiving,
conservative bounds/culling, pass parity, temporal snap transitions and
hybrid fallback with the existing scene owner. Preserve the authoritative
Earthworks/collider residency and Caverns exact cut topology.

CPU source tests: `geometry_clipmap_gpu_contract` is a mock-RHI contract
test for buffer reuse, atlas upload, bounded fences/leases, failed transfers,
main/depth uniform equality and explicit shutdown. It is NOT a hardware test.
Independent JS integer seam/morph oracle ran 270 configurations and
273240 boundary samples; all passed. Native C++/CTest, real GLSL/MSL
compilation, renderer integration, visual/hardware acceptance: NOT RUN.

## Stage 3: GPU topology, height displacement and atlas leases

`GeometryClipmapDrawData.h` defines a 128-byte std140/MSL uniform ABI.
Rebased X/Z remains in signed integer centimetres through shader addition,
then converts to float metres, so shared LOD vertices use identical integer
positions. Spatial morph in a narrow outer band samples the actual coarse
triangle plane (not a bilinear surface); the parent inner edge is unmorphed.
This is spatial LOD morph, not a fully validated temporal snap crossfade.

`GeometryClipmapGpuShaders.h` provides GLSL/MSL vertex lookup using nearest
integer reads of the toroidal R32F array; the diagnostic colour and depth-only
passes share the vertex code. Colour is a simple diagnostic light, not
production PBR or shadow receiving.

`GeometryClipmapGpuRenderer.h` owns six immutable geometry buffers, two
pipelines and a bounded pool of dedicated observer atlases (1..32 slots).
Use a single owner per world/cache/config; initialize before a render pass
inside a frame with a valid GPU submission fence. `prepare` returns an
immutable shared lease only after complete upload publication. Exact view
snapshots may be reused while in flight; mutable reuse requires both no
external lease and confirmed gpuCompletedFence. Memory is charged to the
existing Device allocation budget. Pool exhaustion or upload failure returns
no lease; keep the existing terrain fallback. No automatic idle waits.
`draw` takes the same lease and pass-specific VP; it records use against the
current fence. `shutdown` must succeed between frames before Device/owner
destruction, after all capture leases expire; explicit idle is shutdown-only.

`GeometryClipmapRenderer3DBridge.h` registers diagnostic opaque and sun
shadow callbacks through the canonical Renderer3D API. The host supplies
the correct target format and origin. This does not disable existing
terrain, provide all LENS capture/PRISMA motion/GI/RT receiver paths, or
prove production visual parity. Do not enable by default.

`geometry_clipmap_gpu_contract` is a mock-RHI CPU test source, not a
hardware GPU test. Independent JS oracle checked 270 camera/configuration
combinations and 273,240 seam samples. Native build, CTest, shader compile
and GPU acceptance NOT RUN.

## Stage 4: hybrid whole-tile coverage routing

`GeometryClipmapCoverage.h` owns the pure CPU policy. The candidate must
cover a complete rectangle aligned to existing terrain cells, not fractions
of cells. The host supplies an explicit current-revision roster including
every cell in the rectangle and its one-cell exterior collar, with actual
visual boundary profiles for occupied adjacent fallback tiles. An absent
cell is not assumed empty. Only ready regular heightfield tiles may be
suppressed. Flat quads, authored meshes, Caverns, STRATA and empty tiles
inside the rectangle reject the whole candidate. Their existing owners
stay unchanged. Exterior protected tiles may coexist if their actual
piecewise-linear boundary and corner heights match; the native diagnostic
runtime is more conservative and rejects any active Caverns surface epoch.

The seam validator compares the complete union of breakpoints, in signed
integer centimetres, with the canonical outer boundary sampled from the
height source. A finer collinear edge is allowed; an omitted kink or a
one-centimetre mismatch is rejected. This is a geometric profile certificate,
not yet a proof of native floating-point rasterization parity. Host-supplied
profiles must come from the actual displayed fallback mesh after edge
stitching, not solely from collision or an independently sampled height map.

Disabled/Auto/PreferClipmap modes affect presentation only. Auto compares
exact clipmap index counts and draw count with the host's fallback geometry
counters and configurable cost ratios. PreferClipmap bypasses only cost
checks. There is no measured frame-time feedback yet. A rejected route has
no suppressed cells; it must retain the ordinary fallback.

`TerraWeaveClipmapHybrid.h` provides a native opt-in diagnostic entry point
`drawTerraWeaveClipmapDiagnostic` using the existing Renderer3D callbacks
and `TerrainMutationCoordinator` visual filter. The scope must explicitly
allow a diagnostic scene, exclusive terrain ownership and opaque/sun depth
passes only. It validates the GPU lease, format, terrain revision and
source identity, and obtains boundary samples directly from that
Earthworks instance. The runtime validates selected resident patches and
retains ordinary submission for all unsuppressed tiles and grass. It does
not change colliders, global replacement rosters, navmesh or other observers.
Current suppression is conservative: each suppressed resident revision must
exactly match the current soil revision, so unrelated soil changes can
defer the clipmap. A failed GPU draw after registration is a diagnostic
frame failure, not production fallback success.

Page caches created by makeEarthworksClipmapHeightPages carry the process-local
borrowed Earthworks identity. The native adapter checks it before advancing
the cache or routing a view. Keep the Earthworks instance, cache and renderer
owner alive; source identity is not persistence and does not replace epochs.

Limitations: no automatic production switch, no per-ring internal exclusions,
no automatic coverage roster/visual edge extraction, no full-pass parity,
no measured performance or visual acceptance. Stage 4 does not complete
the production hybrid backend. The ordinary renderer remains the default.

Test source: geometry_clipmap_coverage and updated geometry_clipmap_height.
Independent JS checks covered 25 topology counts and 80 boundary profile
cases. No native build/CTest or GPU execution in this stage.

## Stage 4b: masked block coverage and native roster extraction

`GeometryClipmapBlocks.h` partitions the exact five canonical index variants
into immutable two-by-two sample-cell ranges. No triangles are retessellated
or duplicated. Blocks retain actual local bounds, index offsets/counts and
twice their X/Z area. The GPU owner uploads the reordered five index buffers
once; the full-ring path still uses the identical oriented triangle set.
The CPU metadata/indices remain resident for coverage planning.

`GeometryClipmapMaskedCoverage.h` assigns a block to a terrain tile only
when every triangle lies completely inside that tile. A tile is selected
only when the non-overlapping original triangle area equals its complete
area and the actual outer boundary segments form complete profiles.
A partially covered tile, absent/unknown/stale occupancy, flat quad,
clipped/volume geometry, STRATA or authored mesh cannot be suppressed.
Explicitly empty tiles are not drawn. Protected interior tiles can stay
with their existing renderer while independent eligible neighbors use
clipmap. Exposed cardinal boundaries must have exactly matching piecewise
linear height profiles, including all breakpoints; diagonal contacts check
corner height. Monotonic elimination rechecks neighbors when a candidate
returns to fallback. Arbitrary triangle cuts crossing a tile boundary and
incompatible profiles still retain fallback; no synthetic skirt, overlapping
transition strip or partial-tile draw is fabricated.

Each selected block records the min/max of actual canonical vertex heights.
Masked draws use morph width zero to keep these certificates exact; normal
full-ring draws retain stage-3 spatial morph. Seam compatibility is a CPU
geometric certificate, not a proof of native floating-point rasterization.
A later transition/morph stage must preserve these exact ownership rules.

`GeometryClipmapGpuRenderer::drawMasked` uses the existing atlas leases,
immutable VB/IB and pass-specific VP. Consecutive selected index ranges are
coalesced; homogeneous AABB tests independently trim invisible leading and
trailing blocks from each run (GL or zero-to-one depth convention).
Invisible blocks between visible blocks may still be submitted deliberately
to avoid raising the planned draw-call count. No new GPU allocations or
geometry uploads are made in the callback. Counters track block tests and
actual omitted blocks. Planner CPU work and atlas use remain bounded by
settings; default maxBlocks is 16384, hard max 262144. Native performance
has not been measured. Auto uses exact selected index counts and maximum
unculled contiguous run counts versus logical fallback geometry counters.

`TerraWeaveClipmapTileCertificate.h` captures the actual TerrainPatch visual
triangulation before CPU geometry is discarded. Regular grid winding,
coordinates and heights are checked; existing stitched edge samples are
retained. A real single quad is protected. A clipped patch is never a
clipmap candidate; its intact actual triangle-edge chains can certify
adjacent terrain if they form an unambiguous integer-centimetre profile.
Regular grid verification adds work at patch publication (not measured).
The existing TerrainPatchResident stores the compact certificate and swaps
it only when the corresponding model commits, without replacing collision.

`extractTerraWeaveClipmapCoverage` derives occupied/empty/unknown cells
from the actual SparseTerrainAuthoring and resident patch state, including
the exterior collar. Only use the borrowed edge spans at the same owner
barrier. The host must explicitly prove the sparse roster is the complete
ground occupancy authority (no hidden external owner); an occupied but
unloaded tile is unknown, never empty. Foreign Earthworks identity or
tile sizes reject extraction. External STRATA/mesh owners can supply an
explicit roster instead.

`drawTerraWeaveMaskedClipmapDiagnostic` and
`drawTerraWeaveSparseMaskedClipmapDiagnostic` opt into the existing
Renderer3D opaque/sun depth hooks and guarded per-view fallback filter.
Active cave surface groups are allowed only after existing certified group
publication is ready and the host explicitly proves matching cave volumes,
rims and exclusive pass ownership. The runtime verifies uncut transformed
heights against the original Earthworks patch, checks the regular grid
certificate, and never suppresses clipped/flat/foreign tiles. A non-group
surface epoch remains incompatible. Physics, collision/navmesh residency,
grass and global scene replacement rosters remain unchanged.

Default renderer selection is unchanged. No production PBR, shadow
receiving, GI/RT/motion/capture parity, temporal masked morph or generated
transition strips for mismatched profiles yet. A post-registration GPU
failure is a diagnostic frame failure, not a verified runtime fallback.
Native test/visual acceptance and performance measurement remain required.

Tests: geometry_clipmap_masked, geometry_clipmap_gpu_contract, and
terraweave_review_fixes (native roster extraction source). Independent JS
checks: 25 variants, 693408 triangles, 87787 blocks, 162 camera/grid cases
and 45900 complete tile boundary interval checks. Native build, CTest and
hardware GPU NOT RUN.

## Stage 4c: bounded seam replacement and masked spatial geomorph

`GeometryClipmapSeamTransition.h` adds optional seam correction via
GeometryClipmapTransitionSettings. It is disabled by default; callers opt
in with settings.transition.enabled=true. For every exposed side, both
the canonical clipmap profile and actual fallback mesh profile must be
complete and current. Their corner heights must agree exactly. Correction
checks the union of profile knots and rejects differences greater than
maxHeightDeltaCm (default 200). Unknown, malformed or excessively different
profiles retain the original terrain route. No skirt or vertical wall is
introduced to hide a crack.

`planGeometryClipmapMaskedCoverage` replaces complete affected two-cell
blocks, not their surrounding terrain. Every existing exterior triangle
edge is split at all interior target-profile breakpoints. The actual
fallback edge height is assigned to those points; all unchanged vertices
retain their canonical height. Multiple corrected edges on one triangle
are subdivided while preserving winding and exact signed X/Z area. All
triangles of the replaced block are omitted from the immutable GPU draw
ranges. Thus one selected tile owns its complete area exactly once.
Non-integer interpolated target heights are represented as float metres
for rendering; agreement with native fallback rasterization still needs
actual backend validation. Incompatible corners, protected/unloaded
surfaces, and arbitrary partially intersected cells are not replaced.
Transition budget exhaustion rejects the candidate mask atomically.
The output includes replacement geometry, transition block count, actual
triangles and the additional logical draw. maxTransitionTriangles defaults
to 65536, with hard limit 262144. This is bounded CPU-generated geometry;
no claim that it is faster than the original terrain renderer is made.

The extended shared draw U0 has 144 bytes and includes integer tile span
and phase. When transition.morphCells is positive, a compatible mask
uses the existing coarse-triangle spatial morph with a smooth weight
that falls to zero at every terrain-cell boundary. Vertices coincident
with the parent lattice remain pinned. GLSL and MSL implement the same
formula; conservative block bounds include the morphed height and a
rounding margin. CPU-generated transition meshes use exact unmorphed
atlas heights at their adjoining lattice. Therefore the planner disables
morph for the entire selected mask when any replacement strip is required.
This is a deliberate conservative limitation, not temporal snap
continuity or a completed transition between two camera plans.

`GeometryClipmapGpuRenderer::prepareMasked` is an owner-thread pre-pass
operation. It lazily prepares transition colour/depth pipelines and
publishes immutable transition VB/IB allocations into a bounded pool
(the same slot count as the atlas pool), charged to the existing Device
allocation budget. Exact unchanged meshes can reuse their buffers;
a live CPU capture lease prevents replacing the mask identity, and
GPU completion is required before releasing/reallocating buffers.
Partial allocation remains fenced and unpublished. The draw method
refuses a mask with missing transition buffers before encoding any
lattice draws. Transition coordinates reconstruct exact integer world
centimetres from two float parts before origin subtraction in GLSL/MSL.
Both diagnostic colour and sun depth use the same immutable mesh.
Renderer3D registers both callbacks only after preparation succeeds,
so pre-pass allocation failure leaves fallback submission intact.
A later GPU execution failure is still a diagnostic frame failure.
Explicit shutdown must wait for capture release and GPU completion.
Counters expose transition reserved bytes, successful uploads and draws.

Native regression source extends geometry_clipmap_masked and
geometry_clipmap_gpu_contract with corrected profile knots, exact area,
corner/delta/budget refusal, pinned morph, immutable transition leases,
allocation failure and colour/depth command parity. Independent JS
oracle executed 400 triangle subdivision cases (2200 triangles, 1800
inserted knots) and 360 profile correction-cap cases. This is mathematical
verification, not compiled C++ or GPU execution. Native compilation,
CTest and real GPU/visual acceptance remain NOT RUN.

The default renderer and authoritative Earthworks/Caverns/collision
state are unchanged. Remaining work includes production PBR/control
maps, real camera/pass/receiver integration, simultaneous morph with
CPU/GPU seam replacements, temporal snap continuity, and actual QA.

## Stage 5a: independent terrain material control map

`engine/world/TerrainControlMap.h` is a presentation-authoring data owner,
not terrain elevation or collision. Existing legacy splat data is unchanged.
The opt-in map uses fixed integer-centimetre spacing (10..100000 cm), signed
world grid cells, one immutable material palette and a sparse set of
non-default overrides (hard limit 1048576). Stable slots 0..31 refer to
existing material asset identifiers; physical texture-array layer numbers
are resolved separately. The packed schema 1 layout is:

| Bits | Field |
|---|---|
| 0..4 | base palette slot |
| 5..9 | overlay palette slot |
| 10..17 | overlay weight 0..255 |
| 18..21 | rotation, 16 steps per turn |
| 22..24 | scale, half-octave steps; code 3 neutral |
| 25 | noDetile |
| 26..31 | reserved, must be zero |

Each word is converted explicitly to four little-endian bytes. The GPU
control texture is linear RGBA8, nearest, one mip; do not filter categorical
IDs or reinterpret a float as a packed control word. No hole, nav or collision
flags are introduced in this material map. Unknown palette slots and reserved
bits reject edits. Both slots must resolve even for zero blend. `apply`
validates expected epoch/revision, old values, duplicate cells and palette
references before staging nodes and committing. No-op edits preserve revision.
Change records support undo/replay and a conservative dirty rectangle. Snapshot
schema 1 includes palette, spacing, default word, sorted overrides and revision;
restore validates configuration and increments a transient epoch, even on a
same-revision restore. This is an in-memory native snapshot, not yet integrated
with a project save format, networking or Studio brush UI.

`TerrainControlMapRhi.h` implements a fixed-resolution toroidal camera-local
window, independent of geometry LOD. Overlapping world cells retain physical
texel positions; camera scroll and the last known complete edit transaction
produce checked partial uploads. Unknown history/epoch refreshes the whole
window. Budget refusal leaves publication untouched; transfer failure invalidates
it. Outside the window, shader lookup returns an explicitly supplied fallback
word; a production far-material policy and occupancy-independent streamed
control pages are future work. No missing-page material is silently invented.

`TerrainControlAtlasPool.h` allocates dedicated single-mip RGBA8 2D textures
through the existing Device and shared allocation budget. Bounded slots (1..32)
hold immutable per-observer leases. Reuse for writes requires no external CPU
lease and actual GPU completion. `textureForDraw` records every use against
the current submission fence; never use untracked raw handles. Explicit shutdown
must occur before source/device destruction and after leases/fences complete.
Default 256-square logical atlas payload is 262144 bytes per slot, not measured
driver memory. No allocations or waits are done inside shader sampling.

`TerrainControlMaterial.h` validates existing live Texture2DArray metadata and
maps each stable material asset to independently resolved layers for packed
base RGB/AO, normal RGB/roughness and scalar height. Base color is either sRGB
decoded by the RHI or already linear; normal and height data must be linear.
The existing texture asset/streaming owner retains the resources; this adapter
does not load files, own material textures or create a new VT page table.
The palette supports the existing terrain-pbr packed maps when their assets
have been resolved by the host. Missing/ambiguous assets, invalid layers or
unsupported format/dimension bindings fail closed.

The numerical helpers provide monotone height-weighted blending (preserve
paint endpoints, equal heights and zero contrast), 16 rotations, eight scale
codes (frequency = 2^((code-3)/2)), double-precision world UV phase at the
integer rebased origin, absolute 4-repeat patch identity and stable uint32 hash.
`TerrainControlSamplingShaders.h` supplies matching GLSL/MSL functions for
exact control decoding/nearest fetch, direct-array base/normal/roughness/AO/
height reads with explicit UV gradients, smooth four-anchor detiling, random
quarter-turn and inverse normal rotation, and height-weighted material blend.
The host supplies repeat samplers, resolved layer indices, rebased UV phase
and continuous gradients. It must also apply inverse authored UV rotation to
the sampled normal before converting to the world tangent frame. The normal
from detiling is expressed in the authored UV frame. Keep local UV/patch
arithmetic in signed-int representable ranges; far terrain needs its own
presentation policy. This is shared sampling code, not a compiled or bound
production shader.

Stage 5b will wire the atlas and material palette into GeometryClipmap's
main and transition colour shaders, including a GPU-accessible rebased
UV phase table, shared TerrainPbrShaders GGX lighting, correct normal frame,
receiving shadows and later GI/RT/motion/capture parity. Reuse canonical
VirtualTextureSampling helpers for virtual layers instead of creating a
second page table. Studio/MCP, actual project persistence and texture asset
loading remain pending. Existing renderer remains default.

Native test source: terrain_control_map (format, edit/undo/restore, partial
atlas transfers, mock GPU leases, palette, height weights and UV phase).
Independent JS oracle: 1572864 codec combinations including normalized
RGBA8 round-trip; 40 toroidal cases and 3365371 updated texels; 20480 height
weight samples and 1024 UV rebase axes. These are mathematical checks,
not actual C++ or GPU execution. Native compilation, CTest, GLSL/MSL
compilation, catalog check, Metal/Vulkan/GL/GLES captures NOT RUN.

## Stage 5b: direct-array terrain PBR draws

`TerrainControlPbrBinding.h` adds a per-view material publication and a
bounded UV phase-table pool. The table contains 384 x 32 RGBA32F texels:
three texels for every slot/rotation/scale combination, storing two UV
gradient rows, fractional phase, and signed detile patch coordinates split
into exact float-representable 16-bit parts. The table key is the integer
render origin and the palette repeat distances, not camera position or
geometry LOD. Identical keys reuse a publication. Each slot reserves
196608 logical bytes via the existing Device ledger; actual driver memory
is unmeasured. As with the height/control atlas, writes require a real
completion fence and no external reader lease. Allocation or transfer
failure returns no publication. Shutdown is explicit and fence/lease-safe.

The host provides a `TerrainControlPbrAssets` publication from its existing
asset system. It contains resolved direct-array layers, a resource lifetime
token and a markUsed callback recording actual GPU submission fences on
the asset owner. A token alone is not a GPU fence. The host certifies the
actual repeat samplers and that the referenced material texture content is
immutable for the publication. This does not introduce a second texture
loader or asset cache. Unresolved slots, invalid array metadata or sampler
ownership fail closed.

`prepareTerrainControlPbr` validates the current control atlas stamp,
resolves the palette, and prepares the UV phase table. U2 is a 576-byte
std140/MSL block of 32 stable-slot layer/repeat records and control window,
integer-origin, fallback-word and blending/mip parameters. The frame
publication retains control atlas, phase atlas and material asset leases.
Preflight verifies the observer and render origin against the geometry
lease and rejects stale source stamps. Before every actual GPU read the
material binding pins its three texture arrays and the control/phase
textures against the current submission fence.

`GeometryClipmapPbrShaders.h` composes the existing regular and transition
vertex code with a shared direct-array color fragment implementation.
Slots: tex0 = canonical Renderer3D sun shadow, tex1 = geometry height
array (vertex-only in regular geometry), tex2 = nearest RGBA8 control,
tex3 = base/AO array, tex4 = normal/roughness array, tex5 = scalar material
height array, tex6 = nearest RGBA32F phase table. U0 geometry, U1 canonical
sun frame, U2 material. Seven declared texture slots, three uniform
slots. No extra textures are bound in the original depth pass.

The fragment reads the fixed-resolution world cell; outside the local
control atlas it uses the authored default word. The palette uses the
same control word for base and overlay sampling. Explicit UV gradients
support deterministic detiling and inverse authored and detile rotation
of tangent-space normals. The mixed normal is transformed through a
world-XZ projected tangent frame derived from the actual surface.
Single-material endpoints avoid sampling the unused layer. Height contrast
affects material weights only; it does not modify authoritative height
or displace geometry.

For distant/subpixel material detail, smoothly blend to the coarsest
declared mip sampled at a fixed UV, neutral normal, and reduced detail.
Fully near and fully far fragments avoid the unused branch's texture
reads. The local-UV extent guard (1024..2048 repeats) avoids unsafe
precision at extreme relative coordinates; it is origin-relative and
not a final world-streaming/far-material solution. Outside-window painted
data is not yet streamed; only the explicit default is shown.

Lighting reuses TerrainPbrShaders dielectric GGX, canonical shadowAt,
the existing scene HDR/LDR encode/tone helpers and scene fog. The
Renderer3D bindCustomSunFrame hook binds U1 plus the sun shadow without
overwriting the custom material/height slots with the point-light ABI.
The optional color path works for whole clipmap, masked lattice and
transition replacement geometry. The original depth path is unchanged.
TerrainControlPbrLease is an optional argument on existing diagnostic
submission and TerraWeave hybrid draw entry points. Requested material
variants and leases are preflighted before fallback suppression.
A post-registration GPU or asset pin failure is still a diagnostic
frame failure, not production acceptance.

The host still supplies the material arrays/asset publication and
control authoring map. There is no automatic production renderer switch,
local-light/GI/RT/motion/capture/spot-shadow parity, full project asset
loader, VT sampling/feedback, far-control page streaming or Studio
painter yet. Next stage 5c: adapt the canonical VirtualTextureSampling
and existing streamer/feedback contracts, then stage 6 displacement/MACRO.
The independent JS numeric oracle checked 24576 phase entries, 245040
local UV samples within the defined detail range (maximum error about
0.000171 texture periods), 4096 inverse rotation cases and 36 far-fade
cases. Extended native test sources terrain_control_map and
geometry_clipmap_gpu_contract; native C++/CTest, shader compilation,
catalog and actual Metal/Vulkan/GL/GLES acceptance NOT RUN.

## Stage 5c: virtual material domains and GPU visibility feedback

`TerrainControlVirtualBinding.h` resolves the same stable 32-slot material
palette into three borrowed canonical VirtualTextureFileStreamer domains:
base RGB/AO, normal RGB/roughness and scalar material height. Each slot
can use independent virtual layer IDs; -1 retains the corresponding direct
Texture2DArray layer. Direct arrays are always retained as fallback data.
The current file-backed archive format is linear RGBA8, so the asset owner
must certify that base color has been converted to linear and that page
gutters were authored for repeat wrap. Do not mix sRGB bytes with linear
fallback colors. The adapter requires ready indexed page tables, square
power-of-two mip-zero grids (at most 2048 per axis), a complete mip
pyramid, <=16 logical layers per domain, a positive integer gutter and
live Device texture metadata matching the streamer's configuration.
The conservative square-grid constraint keeps the canonical sample and
feedback page addressing identical at every mip. Up to 32 palette slots
may share logical layers or retain direct channels.

The canonical file streamer exposes its Device identity and a saturating
resource epoch that changes at shutdown/reinitialization. Domain views
retain a host asset lifetime token and validate the actual resource
epoch/handles before use. The owner must implement markUsed with the real
submission fence and canPump with the shared mutation barrier for every
consumer of the streamers. No competing host may mutate or destroy those
resources while live GPU commands read them. Retaining a shared_ptr is
not proof of GPU completion. No new texture residency, page table, file
worker, or asset loader is introduced.

TerrainControlPbrAssets.textureMode selects Direct (unchanged default),
Auto (virtual if the domain, slot budget and warmed pipeline are usable,
otherwise complete direct-array color) or Virtual (require a compatible
virtual publication/pipeline before suppressing the ordinary terrain).
Even in Virtual mode, individual unmapped/missing pages sample the
matching direct material channel. The optional material publication
retains a virtual-domain view. Existing PBR binding slots 0..6 remain
unchanged; virtual color uses slots 7..12 for three physical atlas/table
pairs and a 640-byte U3 with slot layers, domain topology, logical
texture dimensions, gutter, mip bias and feedback selection. Unsupported
fragment texture budgets do not force VT.

`GeometryClipmapVirtualShaders.h` composes the existing regular/seam
vertex geometry and shared terrain PBR fragment with the canonical
gfx::kVirtualTextureGLSL/MSL trilinear helpers. Each weighted detile tap
uses the same transformed UV and analytic gradients in the color and
feedback variants. Addressing is Repeat in the virtual domain and
edge-safe in the physical page; parent fallback and mip selection are
the existing VT implementation. Direct-array fallback is currently
evaluated for each material tap before the canonical virtual lookup;
actual sampling cost is not measured. The coarse detail fade continues
to use the direct material mips. The original shadow depth geometry
path remains unchanged.

`TerrainControlVirtualFeedbackSession` owns one bounded canonical
VirtualTextureFeedbackPass per channel and observer, not a second
feedback renderer. Each has linear single-sample RGBA8 IDs and a depth
attachment. A 48-accepted-capture cycle covers three channels, two
material choices, four detile anchors and lower/upper virtual mip
endpoints. Invalid/zero-weight taps produce the canonical zero ID.
Fragment derivatives are rescaled from the feedback viewport to the
main view pixel grid. The feedback shader is not tone-mapped or HDR.
Feedback repeats the selected full/masked/seam geometry with the same
VP, origin and spatial morph. Other scene occluders are not replayed,
so requests can be conservative and excess; this is not full-scene
visibility parity. Each call captures at most one domain. Busy targets
refuse without advancing the schedule. The host can pass an optional
TerrainControlFeedbackCapture to the existing Renderer3D and TerraWeave
diagnostic bridge. Feedback capture failure does not alter color
submission; ordinary terrain suppression still requires preflight.

The session uses the existing pass's asynchronous readback decoder,
prefetch planner and updateStreaming to dispatch missing pages and pump
the existing file-backed streamer. It checks matching domains and
owner-granted mutation barriers. No synchronous readback or GPU waits
are used in normal capture/pump. Logical feedback color/depth target
storage is charged to the Device budget; default 256x144 x 8 bytes x
three domains = 884736 bytes, excluding driver/readback overhead.
Explicit shutdown checks the real completion fence before releasing
feedback targets; canonical readback shutdown invalidates late callbacks.
The streamers remain host-owned. A conservative owner fence policy can
delay streaming under sustained GPU-in-flight load; no throughput claim.

Remaining: far painted controls beyond the fixed-resolution local atlas
still use the authored default word. A separate categorical page policy
must preserve packed IDs rather than average/filter words as colors.
Implement this with revisioned nearest control pages and bounded
residency, not ordinary filtered material VT. Production asset import,
host scheduling, scene-wide occlusion feedback, all GI/RT/motion/capture/
spot-shadow parity, editor/MCP/persistence and temporal snap continuity
remain pending. Default terrain stays unchanged.

Verification: independent JavaScript checked the actual fetched shader
splice anchors and six extra slots, 48 unique feedback choices and 37324
virtual-page/feedback parity cases with signed/wrapped UV and detile
taps. Existing terrain_control_map and geometry_clipmap_gpu_contract
test sources extended, including canonical file streamers and synthetic
async GPU readback routed to the real disk worker/prefetch path.
Native C++/CTest, GLSL/MSL compilation and real Metal/Vulkan/GL/GLES
acceptance NOT RUN.

## Stage 5d: categorical far control residency

`TerrainControlMap::visitOverrides` is read-only deterministic iteration at
the source owner-thread barrier. No second authored material map, collision
authority, physics system, or material VT disk cache is introduced.

`TerrainControlFarPages.h` defines a bounded multi-resolution presentation
window in source control cells, independent of geometry tessellation.
Each level contains 4x4 world-aligned pages of 32x32 words; texel stride
is 2^level source cells. Floor division is signed, including across zero.
Each successive centered window encloses the previous one. There are
1..24 configured levels (default 16). `terrainControlFarRequiredLevels`
computes the smallest sufficient count for a host-supplied inclusive world
cell rectangle; `terrainControlFarCovers` checks extent. The host chooses
the pool size and may intentionally cap its coverage.

Level zero copies exact source cells. Coarse texels count ALL exact source
cells covered by that texel, including implicit default cells; they choose
the most frequent entire original packed word. Equal area prefers the
default, otherwise the numerically lowest packed word among tied candidates.
Reduction is directly from the source overrides, NOT recursive reduction
of already reduced representatives. Thus base/overlay IDs, blend, rotation,
scale and noDetile are always a legal original word. No averaging,
interpolating, sRGB conversion, hardware mip filtering or material-VT
page sampling is used for control words. This intentionally loses fine
paint regions/variations that do not dominate a coarse cell; it is not
coverage-weighted multilayer blending or temporal transition smoothing.

The far atlas is a single linear nearest RGBA8 Texture2D, width 128,
height 128*levels, explicit mip count 1. Each level occupies a 128-square
band, pages wrapped by their signed page coordinates modulo four.
A physical page stores 4096 bytes. No extra page-table texture or new RHI
backend is needed. Default 16-level logical payload is 1048576 bytes per
slot; 24 levels cost 1572864 bytes. Budget includes logical bytes, not
driver memory. The near exact-resolution control window takes precedence.
Outside it the shader picks the finest published covering far level;
outside the configured far extent (or valid world-cell range) it uses
the explicitly authored default word. No automatic far coverage disk I/O
is implied.

`prepareTerrainControlFarBatch` prepares all entering pages and pages
intersecting a known complete last edit rectangle. A missed revision,
restore epoch, source/layout change or failed previous upload requires
complete regeneration. Exact unchanged windows have no CPU/GPU page work.
Each batch is preflighted for the page count, source override traversal
and sparse histogram entry budgets before any transfer. The current
implementation traverses source overrides once and checks each changed
level (bounded, but not a spatially indexed incremental histogram);
default work cap 16 Mi visits, 262144 histogram entries. Large/dense
scenes can defer and need a later measured optimization. The uploader
validates complete dirty-page order, data length and packed/palette
validity. Each changed page is uploaded via checked RHI region updates;
a failure invalidates the slot publication. Partial successful updates
are never exposed as a new snapshot.

`TerrainControlFarPool` owns the dedicated textures through the existing
Device budget, with bounded 1..32 slots (default six) and immutable
observer leases. It prefers a safe slot with the fewest changed pages.
Reuse for mutation requires no external CPU lease and actual GPU
completion. Every draw pins the slot fence. Explicit shutdown is
required before Device/source destruction. No implicit GPU waits in
normal frames; budget/transfer failure returns no far lease.

`prepareTerrainControlPbr` optionally accepts farOwner and farControl.
Both must be provided together, refer to the same current source,
stamp and observer as the near atlas, and fit device limits. The lease
retains both atlases, and the draw pins each actual GPU read. Requested
far controls may not silently degrade to near-only due to stale resources.
Auto material VT can still fall back to direct arrays under slot pressure
while preserving far control lookup. Direct/feedback with far use eight
texture slots (far tex7); VT color uses fourteen (far tex13). U4 is a
400-byte block of level page origins, strides, atlas Y offsets and valid
cell range. Existing U0/U1/U2/U3 contracts and depth geometry remain
unchanged. Near/far lookup shares portable signed integer floor/mod
helpers in GLSL/MSL, avoiding negative-operand shader remainder
ambiguity. All full/masked/seam PBR and feedback variants use the exact
same far publication and read packed words by texelFetch/read only.
Existing non-far shader variants retain their original texture budgets.

This is opt-in native presentation infrastructure; the host still
prepares the far lease at its actual frame barrier and passes it through
the existing material/diagnostic route. No production default switch,
automatic Studio brush wiring, project serialization, disk-backed control
paging, full-pass parity, geometry displacement/MACRO or temporal LOD
crossfade yet. Native compilation and actual visual/raster seam and
performance acceptance remain required.

Verification: extended terrain_control_map and geometry_clipmap_gpu_contract
test sources for dense reduction, negative coordinates, dirty ancestor
pages, scroll, restore, budget refusal, failed transfer recovery, GPU
leases and all direct/VT/feedback variants. Executed independent JS
reference: 24 window frames (5 full rebuilds, 19 partial/idle), 734
uploaded pages, 1572864 categorical texels compared against dense exact
source-cell counts, 384 signed address cases, 253 nesting cases and 6
actual shader splice-anchor variants. These are mathematical/source
composition checks, not native C++ execution or shader compilation.
Native CTest and Metal/Vulkan/GL/GLES acceptance NOT RUN.

## Stage 6a: metric material displacement and meshless surface source

The separate branch feature/macro-microgeometry-20261130 already owns
MACRO material profiles, normal-derived relief, virtual points,
screen-driven samples, analytical/appearance shading and tile capture
and replay. Do not copy those implementations into TerraWeave. This
stage adds only the existing terrain surface and material-height inputs
that the eventual shared MACRO path needs. No merge of the other branch
or actual MACRO shader/point draw integration is performed here.

`TerrainControlDisplacement.h` adds optional presentation-only material
height relief. The existing texture asset owner supplies immutable
linear UNORM8 scalar height mip chains for each populated stable palette
slot, certified to describe the same retained TerrainControlPbrAssets
publication. Per-material signed amplitude is 0..10 metres. The adapter
does not read back a GPU texture, reimport assets or create a competing
texture cache. All populated palette slots need height data, including
zero-amplitude slots used in a height-blended pair. Dimensions are
bounded to 8192, full mip chains to 1x1, total referenced red-channel
payload to 64 MiB (conservative sum of referenced sizes). The production
asset decoder and normal-derived MACRO height integration remain external.

At each lattice sample, the existing control word determines stable
base/overlay IDs, paint blend, rotation, scale and noDetile. Reuse
terrainControlUvTransform, terrainControlDetileHash and
terrainControlHeightBlend. CPU reference bilinear repeat/trilinear mip
sampling uses exact world-centimetre coordinates and double UV phase;
lattice spacing determines texture footprint and mip. The signed
height offset is (2*h-1)*amplitude, faded between four and two grid
samples per texture repeat. Blend offsets using bounded material
height contrast. This is vertex-scale displacement, not subpixel
microgeometry or a claim of exact fragment/vertex filtering parity.
VT material pages remain a fragment detail source; displacement uses
the certified resident CPU height mip chain, never unresident VT
geometry. Existing PBR normal maps are not yet compensated for their
overlap with geometric slope detail.

The snapshot is in the existing plan's physical toroidal R32F atlas
order, one bounded float delta per lattice sample. Keep outer LOD
edges, inner ring/hole edges, every existing ownership tile boundary,
and the near-control window edge pinned to canonical height. Smooth
fade into the interior over configured 1..8 lattice cells (default
two). No displacement outside the near exact-control window.
Validate all topology, source/observer/material identity, vertex work
budget, finite bounded offsets and exact seam pins before combining.
A zero-offset or refused snapshot leaves the caller on the ordinary
height path. No new vertex/index buffers, collision changes, ECS
authority, navmesh or authoritative Earthworks modifications.

`GeometryClipmapGpuRenderer::prepare` accepts an optional immutable
GeometryClipmapDisplacementLease. Its material identity is weak to avoid
pinning every near/far/phase slot through internal geometry-cache slots;
the color/feedback callback retains its actual material publication.
Same plan, source stamp, observer and displacement identity can reuse
the immutable GPU lease. A displaced snapshot is plan dependent.
Any new displaced upload or reuse of a formerly displaced slot for
ordinary heights forces a complete canonical atlas refresh; do not
reuse a height-only scroll delta over displaced contents. Combine only
after the full canonical batch is validated. Existing Device budget
and lease/fence barriers govern the same texture slots. Additional
CPU snapshot and full-upload cost are not measured.

All regular color, sun depth and VT feedback draws consume the exact
same combined atlas. No vertex shader variants or new GPU textures are
required. Spatial morph is disabled on displaced views in ALL passes
because interpolation could otherwise invalidate pinned ownership seams.
A masked route with corrected CPU transition triangles is rejected until
their adjoining geometry can share displacement; tile span must match
the pinning contract. Block culling bounds expand conservatively by the
maximum signed offset plus rounding margin. The existing whole/masked
diagnostic bridge preflights the exact material and source before
suppressing ordinary terrain. Missing/stale/mismatched publication
keeps ordinary terrain. As before, post-registration GPU failure is a
diagnostic frame failure, not production acceptance.

`GeometryClipmapSurfaceSource.h` is a read-only CPU reference bridge
to the existing MACRO screen surface contract, not another mesh owner.
visitGeometryClipmapSurfaceTriangles checks actual GPU owner, height-cache
identity and current canonical stamp; it visits exactly the full or
selected immutable index ranges and actual replacement triangles. It
refuses a morphing lattice (displaced leases always use zero morph),
foreign or stale views and overbudget visits before the first callback.
Vertices use the same float heights as the combined atlas; the normal
is derived from the actual triangle geometry. No persistent point/mesh
allocation and no visibility inference. The generic
geometryClipmapProjectedTriangle adapter fills the existing
macro::ScreenSurfaceVertex-compatible position, normal, tangent,
UV and homogeneous clip members without importing MACRO's separate
implementation. It requires the caller's actual consistent material
UV chart and rejects eye-plane-clipped triangles; handedness matches
terrain's X/Z tangent frame. The future integration must use canonical
MACRO sampleProjectedTriangle/makeScreenPoint and actual frontmost GPU
scene replay, including all ordinary/STRATA/terrain occluders. It must
resolve mixed/detiled controls per sample, not assume a single material
per triangle. CPU projection is not a GPU raster/occlusion certificate.

Tests: existing geometry_clipmap_gpu_contract mock source extended with
actual combined R32F upload payloads, pinned boundaries, invalid seam
refusal, matching material, same color/depth resource, zero morph,
selected triangle/projection contract, fence-safe canonical restoration.
Independent JS reference checked 216 nested plans, 1613664 lattice
vertices, 1014209 pinned vertices, 599435 nonzero candidate vertices,
50976 shared ring vertices, 2160 periodic sample comparisons and
62208 bounded blend cases. This is mathematical verification only;
native C++, CTest, catalog, shader/GPU compilation, real Metal and
visual/performance acceptance NOT RUN.

Next: Stage 6b integrate the shared MACRO screen-driven sample source,
material profile/normal-derived relief and tile-demand/replay with the
existing MACRO branch. Do not create a separate authored micro mesh.
Adaptive subdivision, simultaneous corrected seam displacement,
temporal snap continuity and macro/submicron local-coordinate precision,
production asset import and scene/full-pass integration remain pending.

## Stage 6b: canonical MACRO integration

The isolated integration branch combines the actual MACRO implementation
at bba314355cd7e0f4b2c716ac166838b8e4fba093 and the TerraWeave clipmap
implementation at 3c8786c83463b05063d8c95a9959c278883232ea in a two-parent
merge commit 126c8bdfd1c8b752626b63ce60d2555932161af6.
The common ancestor is aa9a389d2ba9c6621df6f8abe200630080fcb143.
All 59 TerraWeave changed paths were reconciled against the pinned MACRO
tree. Four common-file insertions (CMakeLists, feature policy, devlog,
Renderer3D.h) were retained alongside the MACRO changes. No change was
made to either source branch or main. Further feature work on this
integration must not assume either source branch has stopped advancing.

TerrainControlMacroProfiles.h maps each optional stable terrain palette
slot to the canonical macro::MaterialProfile, stable asset/chart domain
key and optional immutable macro::NormalHeightTile. The existing
material owner supplies these resources, with metric repeat matched to
the terrain palette. bakeTerrainMacroRelief delegates to the canonical
normal integration/explicit-height implementation at asset/import time;
never solve a height tile on the frame/render thread. No duplicated
profile schema, normal solver, grain generator, or persistent cloud.
The host asset importer still needs to publish these profiles and baked
tiles automatically.

TerrainControlPbrAssets optionally retains a TerrainControlMacroPalette.
prepareTerrainControlPbr validates matching assets/metric and prepares
optional per-slot appearance parameters using macro::packAppearanceGpu.
View detail cap 0 disables MACRO; 1..3 caps the material profiles.
U5 is a 1552-byte uniform block (32 canonical 48-byte records and one
16-byte chart offset). Procedural colour uses a fixed world X/Z chart,
not wrapped material UV or camera-seeded randomness. Texture rotation
and detiling still use the existing material path. The stable chart
offset is relative to the current render origin; the canonical float
precision floor fades unresolvable far-chart detail. This is not a
submicron-precision world chart rebase system.

GeometryClipmapMacroShaders.h composes the canonical macroRefineAlbedo
GLSL/MSL function with the existing direct/VT PBR color fragments,
including near/far and regular/transition variants. Only the canonical
single-model U6 declaration is adapted to the terrain's per-slot U5
binding (MSL buffer 6). No duplicate noise algorithm, texture slots,
vertex geometry or fragment depth override. Apply appearance before
the existing material blend/coarse fade and lighting. The actual
GeometryClipmapGpuRenderer prepares, warms and binds these optional
color variants and records macroAppearanceDraws. No change to depth
or VT page feedback, and no new macro geometry buffer. Ordinary
material publications keep their original shader permutations.
Actual GLSL/MSL compilation and GPU visual acceptance remain open.

TerrainControlMacroSampling.h is a bounded CPU reference adapter.
makeTerrainMacroScreenGrid delegates to canonical ScreenGrid and
makeScreenGrid, with actual target width/height, sample budget and
profile/view detail cap. Defaults remain Macro1 one site per 2x2
pixels, Macro2 one site/pixel, Macro3 2x2 sites/pixel. These are sample
sites, not a second topology or a proof of GPU visible points.

sampleTerrainMacroCandidate consumes a current geometry/material lease
and an actual selected triangle from GeometryClipmapSurfaceSource.
It projects through the original view, uses the canonical screen
location and perspective triangle sampler, and resolves the actual
near-control word at the interpolated position. The caller supplies
actual linear base/normal/height texture samples from the same material
asset publication. Mixed base/overlay fields and four detile anchors
use the existing control transforms/hash/height-blend; inverse
detile/authored rotations recover the terrain tangent frame. The
canonical normal/height tile sampler, appearance evaluator and
makeScreenPoint produce one ephemeral candidate with its screen
footprint. Do not treat mixed/detiled materials as one texture UV.
Reference sampling refuses far/unsupported routes. Base already
displaced by stage 6a receives no second signed material-height offset.
For a single granular flat chart at neutral rotation/scale, no detile,
and no base displacement, the existing composite relief ray and grain
appearance routines can generate an analytic candidate. Unsupported
charts retain the bounded continuous candidate; native analytic depth
or frontmost visibility is not certified. Per-sample CPU projection
does not account for all ordinary scene occluders and is not an
authorization to draw a new point or change scene depth.

MACRO's actual selected-command replay currently blocks custom
opaque/terrain submissions. This stage does not bypass that guard,
register an incomplete replay, or claim a native terrain screen tile
composition. Next stage 6c: supply exact custom opaque clipmap replay
commands/provenance and native per-sample material/normal/relief
variants to the canonical MACRO raster scheduler. Then validate real
point/surfel/analytic coverage, shared depth, GI/SSR/temporal handling,
asset import, large-world/submicron precision and performance.

Verification: eight actual shader splice-anchor variants, canonical
appearance function retained and no injected fragment depth, and 945
independent viewport/tier/budget arithmetic cases. Extended native
geometry_clipmap_gpu_contract source to link aiverse_macro and test
canonical bake, grid, mixed material candidates, shader composition,
U5 binding and unchanged depth. Native C++/CTest, shader compilation,
catalog and real GPU acceptance NOT RUN (container GitHub DNS failure).

## Stage 6c1: exact selected Clipmap opaque replay

The canonical MACRO selected-command ledger now accepts explicitly
registered custom opaque sources with exact CPU indexed ranges. Model,
custom and mesh source slots use disjoint view-local owner namespaces.
Multiple coalesced runs and transition draws of one custom terrain
submission share the same owner; customOrdinal identifies only its
binding record. The existing unknown-custom, mirror, scene capture,
surface MRT and other incompleteness blockers remain in place.

Renderer3D::drawCustomOpaqueReplayable registers an ordinary main draw
with an optional exact-record sink and a bind-only callback. Only
actual main-pass indexed submissions are admitted in their original
order. A record/draw failure marks the whole inventory incomplete.
The sealed MACRO replay invokes the custom binder through the same
bindMacroTileModel dispatch; replaySelectedOpaqueCommands still owns
all indexed calls. No second LOD selection, geometry cache or persistent
point cloud. Source records are valid only for the current view/fence.

GeometryClipmapMacroReplayCapture retains the existing owner, height,
material and optional mask leases, exact selected ranges and U0,
actual Direct/VT/near/far/appearance permutation, and at most two
bounded original U1 sun-frame snapshots (regular/seam). Rebinding
requires the same fence, active replay view and shadow-map identity.
It does not recompute the frame lighting or reselect VT fallback.
GeometryClipmapGpuRenderer::prepareMacroReplay warms native-centre
RGBA32F and RGBA16F + RGBA32F MRT pipeline variants before any scratch
pass. Unsupported backend/format or preparation refusal keeps the
ordinary main terrain path and existing custom opaque blocker.
The optional bridge registers only when the MACRO tile callback is
already armed at the scene barrier. No automatic production callback
or tile scratch allocation is introduced.

GeometryClipmapMacroReplayShaderSource composes the existing PBR
variants and canonical U7 crop/owner ABI. Apply crop to clip XY only;
Z/W and original vertex heights remain unchanged. Preserve full-view
shadow sample coordinates via original physical pixel origin and
reciprocal sample rate. Native-centre metadata and base MRT metadata
write the ordinary source owner and original depth with state 1.
Candidate pass writes original occluding depth and state 0 (missing
candidate). Terrain is NOT marked MACRO analytic eligible. This
permits exact terrain participation as an occluder in a complete
compatible scene replay but cannot compose a terrain microgeometry
pixel yet. Existing procedural albedo remains in the normal color
path. Real raster/visibility parity still needs hardware evidence.
Do not declare replay complete if any other scene source is unsupported.

Native regression source extends geometry_clipmap_gpu_contract with
recorded full PBR geometry, masked coalesced ranges and transition
indices, 32 shader source permutations, exact U0, ordinary metadata
states, canonical replay draw ownership and invalid range refusal.
macro_gpu_screen adds custom owner/ordinal and budget/invalid command
checks. Independent JS checks: 32 shader splice permutations, 4536
tile crop comparisons and 196608 disjoint owner encodings. These are
source/algorithm checks, not native shader compilation or GPU draws.
Native C++/CTest, catalog and real GPU acceptance NOT RUN.

Next stage 6c2: actual terrain MACRO material/relief candidate shader
and per-fragment eligibility; resolve near/mixed/detiled controls,
reuse canonical relief and appearance kernels. Preserve original
opaque occluders and unchanged scene depth until actual same-ray
candidate provenance is certified. No main merge.

## Stage 6c2a — canonical granular shader source staging

TerrainControlMacroGrains.h packs the canonical analytic MACRO profile
into 32 112-byte U6 slots (3584 bytes). The existing U5 fixed chart
offset is retained. The initial grain-only path refuses baked relief,
already displaced bases and caps below Macro3.
GeometryClipmapMacroGrainShaders.h builds four source phases for each
regular/seam, direct/VT and near/far PBR route. Per-fragment eligibility
requires valid near control, a single effective slot, no detile, neutral
rotation/scale, nearly flat geometry and sufficient cell-boundary and
precision margins. Native and candidate reuse the canonical grain
intersection, preserve the original ray, and shade the actual hit;
base preserves ordinary depth. Candidate only certifies a complete hit.
No additional mesh or persistent points.

These are unbound source/ABI helpers, not a live terrain analytic path.
The 6c1 ordinary replay and production depth are unchanged. Stage 6c2b
must retain actual main analytic selection, warm/bind all same-ray
phases and collect conservative demand. Mixed/detiled/baked-height
relief, far/default charts, GI/SSR/temporal parity and actual GPU
acceptance remain pending. See the 6c2a handoff. 32 independent source
splice cases passed; C++/CTest, catalog and real shader execution NOT RUN.

## Stage 6c2b — optional native grain route and tile demand

Prepare a GeometryClipmapMacroGrainLease before the main encoder; it
retains exact geometry/material, projection, submission fence and canonical
3584-byte U6. Warm main RGBA16F, native-centre RGBA32F and separate base/
candidate MRT variants for actual direct/VT, regular/seam routes. Actual
main draw chooses grain only when the full route is ready. Replay records
the actual grain flag and pipeline and reuses original U0/U1/U6. Ordinary
and stale/refused routes never synthesize analytic metadata. All grain
resources retire through existing fenced shutdown.

The armed optional HDR renderer capture opts in; the main admission
rejects known scene blockers, incompatible surface/receiver passes and
debug modes. A late blocker prevents scratch composition but does not
undo previously encoded native depth. No default host scratch owner.
Prepare conservative near-control bounds outside the encoder; submit
one priority-2 rate-4 demand to the existing planner only after actual
recorded grain draws. Masked height bounds include seams; full ring uses
signed cm source bounds. Broad demand is not exact visibility.
No extra geometry or texture uploads. Counters report encoded draws/binds.
Mixed/detiled/baked-height/displaced terrain and appearance-independent
admission remain pending. Native C++/Metal/Vulkan NOT RUN. See 6c2b handoff.

## Stage 6c3a — canonical continuous normal/height relief

At asset time buildTerrainMacroReliefUpload uses the existing canonical
NormalHeightTile and signed RG16 encoder. One padded linear RGBA8 array
preserves each chart's original texel dimensions and periodic wrap;
4 MiB logical cap including padding. Validate exact upload bytes and
actual texture metadata before publication. The existing external
asset owner allocates the unpublished texture, uploads it, publishes
TerrainControlPbrAssets::macroRelief and includes it in retain/markUsed.
No default importer or per-frame bake/upload.

The existing U6 gains optional continuous slots (keys.w=one-based array
layer, shape.xy=logical size) while grain-only slots retain keys.w=0.
Use canonical continuous ray solver, adapting array fetch and bounds
only, original selected geometry and frame projection. Actual PBR phase
UV/gradients, single near non-detiled neutral-scale detailed chart,
categorical margin and metric slope guards. Main/native/candidate trace
the same field; base preserves ordinary depth; only complete hits
certify candidates. Preserve mapped normals for normal-derived/height
relief, not double slope. A baked granular slot uses substrate only.
Slot 14 is separate from original direct/VT/far textures. 64 unique
grain-only/relief pipeline keys; actual main/replay retains identical
material, texture/U6, projection and fence. Optional failures retain
supported grain-only or ordinary path, including insufficient U5.
No new geometry or draw-time transfers. Pure continuous requests 2x2,
grain-capable publication up to 4x4 under existing shared budgets.

Mixed/detiled/non-neutral-scale fields, composite and displaced-base
residual, arbitrary slope, host/importer/scratch owner, pass parity and
real GPU acceptance remain pending. See the 6c3a handoff. Independent
source checks: 32 shader variants, 64 keys, 197757 wrap cases and
100005 quantization cases. C++/CTest/catalog/Metal/Vulkan NOT RUN.

## Stage 6c3b — mixed, detiled and scaled combined relief

The existing relief publication now retains outward-rounded partial
derivative bounds for each logical signed RG16 chart, including wrap
edges. Compute once at validated asset upload; no padding samples or
extra GPU resource. U6 relief grain.yz stores those slopes, shape.w the
certified normalized height texture extent. Use actual terrain phase,
canonical terrainVirtualTap weights/hash/rotation, authored scale and
footprint fade. Blend both continuous relief slots with the existing
height contrast function at the actual ray sample; final PBR keeps
identical explicit gradients. Do not average independent depths.

For nonzero height contrast the asset owner must explicitly certify
repeat linear/trilinear normalized height sampling and actual R8/RGBA8
array extent <=16384. VT with nonzero contrast is refused pending a
continuity certificate; paint-only blend is independent of page height.
Both active mixed slots need valid continuous relief. The combined
route is near-control only, mild slope (normal.y>0.99) and finite
detailed chart/boundary envelope. World-Y height over the local selected
plane uses rise=dot(ray,N)/N.y. A conservative spatial slope certificate
admits only rise>1.1*L*length(ray.xz). The real-arithmetic residual is
strictly decreasing: bracket the unique positive root, at most 18
bisections, choose farther endpoint. Refuse nonmonotone, invalid and
incomplete rays; no fabricated candidate metadata or base-depth change.
Existing exact single-chart quadratic and grain-only routes retained.
All four phase sources and exact native/replay binding remain under
existing opt-in HDR gates. No new geometry or draw-time uploads.

Independent checks: 32 shader source variants, 32000 field pairs,
4000 detile seam comparisons, 10000 mixed-field rays. Exact standalone
C++20 oracle 100000 linear-field cases PASS. Full native/CTest,
catalog, real GPU and performance NOT RUN. Nonmonotone/VT contrast,
composite grain+height, displaced residual, default importer/scratch,
pass parity and Studio/MCP remain pending. See 6c3b handoff.

## Stage 6c4a — pinned MACRO dependency and anchored terrain composite

Merge MACRO source 4fa5bd81 into isolated terrain integration (two-parent
3d5c8081). Do not modify the source agent's branch. Terrain custom replay
adapts to canonical automatic FP32 scratch; explicit FP16 remains,
actual sample format retained in frame lease and verified against
replay context. Native centre FP32, main HDR FP16. Checked native
pipeline and draw encoding before recording. Earlier opt-in registration
uses the same AIVERSE_MACRO_LOCAL_TILES environment flag; no separate
scratch owner or default activation. Complete-scene blockers retained.

Composite Macro3 slots reuse the canonical anchored-grain union over
signed height substrate; stable world X/Z grain lattice separate from
actual periodic height UV. U6 112-byte record unchanged: composite tag
pigment.z=1, pigment.w blend extent, detail.xy logical size, detail.zw
UV slopes; keys.w array layer. U5 retains appearance. Recover the exact
continuous record for unsupported composite charts. Flat neutral single
near material only for anchored grains; mixed/detiled/scaled charts
retain existing bounded continuous field. Use the same height cap, keep
complete substrate on bounded grain refusal, rotate mapped normal only
on real grain hit. Existing resource/budget/ownership contracts.
Displaced-base residual relief, general slopes, nonmonotone and VT
contrast continuity remain pending. See stage 6c4a handoff. Native
compile/CTest/Metal/Vulkan acceptance NOT RUN.

## Stage 6c4b — exact residual over existing displacement

Pinned MACRO 16B2 a09fd260 merged into the isolated integration branch
(8de50f57), preserving both parents. Asset-time same-source proof
certifyTerrainDisplacementResidual compares explicit NormalHeight
logical dimensions, amplitude and each canonical baked height to
the actual displacement level-zero red bytes. Retain the immutable
exact proof, strength and seam settings on the displacement snapshot;
uncertified callers remain ordinary. Optional finest original R32F
height slice in the existing paired atlas (plan.count), same owner,
upload budget and fence. Max 264196 extra logical bytes per paired
atlas, no new texture handle or binding, no new mesh. Allocation or
optional reference failure preserves ordinary displaced geometry if
backend healthy.

Unchanged vertices/clip coordinates; original relative Y and regular
grid varyings yield actual D and affine gradD. Trace only the residual
fade*(strength*H-D) over the existing displaced triangle, not a second
full displacement. Canonical periodic height anchor, positive
monotone bracket, 18 bisections, farther endpoint. Single effective
certified explicit-height slot, no detile, actual UV rotation/scale,
finest regular fully pinned same-word cell; original/displaced normals
y>0.6, front/precision/slope/triangle clearance guards. Ordinary coarse
rings and unsupported or negative/unresolved rays. U6 pigment.z=2,
pigment.w=strength, shape.w=seam width; U0 mask.w=exact original slice.
Separate residual native/replay pipeline identity and exact retained
proof; base keeps displaced depth. No draw-time transfer. Demand
includes actual displacement bounds. Independent shader source
(16 variants), residual equation (400000), C++ isolated (100000 rays
and 10000 no-double cases) PASS; repository/native GPU NOT RUN.
Host importer/proof publication, mixed/detiled and composite residual,
nonmonotone search, receiver parity and real GPU QA pending.
See stage 6c4b handoff.

## Stage 6c5a — stable fine-scale terrain grain chart and pigment

Exact integer-cm/binary32 cell division in TerrainControlMacroGrains.h
publishes low 32 bits of mathematical floor and fractional phase
separately. The 3584-byte canonical U6 slot prefix is unchanged;
32 chart records append 512 bytes (total 4096). Final
geometryClipmapMacroDetailShaderSource adapts the canonical local
grain lattice and unsigned cell hash, including composite anchored
grains. The height chart, original vertices, depth and replay
provenance stay unchanged. Local render coordinates must remain
precise enough; coarse U5 chart fade and existing coverage/solver
limitations still apply. Refuse an unrepresentable local offset.
Canonical hash identity repeats modulo 2^32 cells.

Main/Candidate colour phases retain raw PBR albedo alongside the
existing chart-refined result and call the canonical grain-local
pigment only on actual complete grain hits. U5 appearance bands and
physical scales, U6 geometry seed and actual hit identity; no
duplicate chart refinement, no new mesh or texture. Residual and
continuous height paths remain ordinary colour/height as before.
Exact standalone coordinate division C++20 200000 cases PASS;
independent 200000 splits, 100000 local rebases and 80 final shader
source checks PASS. Full native/visual/performance/catalog gates
NOT RUN. See 6c5a handoff.

## Stage 6c5b — bounded nonmonotone and exact mixed residual

Retain the strict monotone path. MacroBoundedReliefSearch and its shared
GLSL/MSL helper traverse a complete certified positive-ray envelope
right-first, with endpoint Lipschitz exclusion, 24 pending intervals
and 128 visits. Require a positive witness and bounded rightmost root
envelope; clipped, invalid or incomplete results keep ordinary depth.
A negative initial residual is not a miss for a nonmonotone field.

For the displaced residual, require both participating explicit-height
slots to certify the actual level-zero red bytes and physical amplitude.
Reconstruct UNORM8 from normalized RG16 before periodic bilinear
filtering; certificate requires at most one RG16 code error per texel
so existing two-code slope headroom covers recovered edges. Reuse
canonical four detile taps, rotation/scale and height-contrast blend.
Subtract the actual interpolated displacement and affine gradient,
never add full displacement again. Preserve exact original slice,
proof/lease, finest regular pinned same-word triangle, control clearance,
native/replay and base depth rules. No new resource or ABI.
Direct combined height contrast retains its existing source certificate;
VT combined height contrast, arbitrary slopes, residual composite grains,
automatic importer/proof publication and full GPU acceptance pending.
Isolated exact C++20 headers: 100000 analytic-oracle cases PASS
(88549 hit, 9208 miss, 2243 safe incomplete). Canonical source adapter
checks and 3840 binary32 red-recovery cases PASS. Repository native
CTest, shaders, hardware, visual/performance and catalog NOT RUN.
See `docs/agent-handoffs/terraweave-geometry-clipmap-stage6c5b.md`.

## Stage 6c6a — imported terrain MACRO asset publication

Use TerrainControlMacroAssetImport.h at the asset/worker barrier:
buildTerrainMacroImport consumes the exact immutable original PBR
publication, terrain palette and decoded source records tied to that
generation and its resolved layers. Preserve authored metric; require
actual explicit height source match, canonical linear normal pixels,
complete certified red mip chain for displacement. Canonical normal/
height bake and padded relief budget; per-slot refusal retains other
materials and ordinary PBR. Never infer displacement strength.

At render-owner asset commit, publishTerrainMacroAssets validates
live array dimensions/layers/mips/format and exact plan/source evidence.
TerrainMacroReliefPool owns only optional signed relief arrays under
the shared Device ledger; reuse exact immutable palette, evict only
completed/unretained slots, quarantine failed partial transfers.
Compose original asset markUsed with exact relief fence, retain original
base/VT owners. Rebind displacement to the enriched publication and
certify residual source once at commit. Keep asset lease; never rebake,
upload signed array or scan proof per frame. Explicit pool shutdown
after all view/material leases and GPU work are released.

prepareGeometryClipmapImportedView consumes the asset publication and
existing atlas/phase owners, prepares optional displacement/canonical
geometry and reuses an exact unchanged previous view. Optional failure
keeps ordinary geometry when healthy. drawTerraWeaveImportedClipmapDiagnostic
delegates to the existing sparse masked ownership barrier, not default
production activation. Actual host decoded-source loader and production
switch, VT continuity and receiver/pass parity remain pending.
Exact isolated C++20 pool/validator bodies with test doubles:
46080 mip, 18432 normal and 1000 lifecycle scenarios PASS. 13 source
contract checks PASS. Repository/native GPU and catalog NOT RUN.
See `docs/agent-handoffs/terraweave-geometry-clipmap-stage6c6a.md`.

## Stage 6c6b — stable MACRO height source with VT color/normal

VT gutters alone do not certify a continuous streamed height field:
different resident mips/parent fallback may disagree across pages.
TerrainControlPbrAssets::macroStableDirectHeightMask is an immutable
per-slot policy (default zero for legacy materials). Apply only with
the actual owner's linear/repeat certificate and normalized live
R8/RGBA8 direct array extent <=16384. Reuse shared
terrainControlMacroBlendExtent for the existing U6 slope contract.
Imported MACRO plans default stableHeightBlend=true, can opt out;
choose planned relief slots independent of optional allocation success
or view detail cap. Original asset mappings are not mutated.
Use existing U3 height layer -1; keep color/normal VT bindings, U3
640 bytes and U6 4096 bytes. No extra texture, resource or owner.
Combined nonzero height contrast reads both ACTUAL direct height
sentinels from the bound U3 (direct shader uses true); require both
slope certificates. Naturally direct VT height also works. Retain
same tex5 explicit gradients at the final hit. Actual virtual height
fields remain refused for contrast rays until continuity is proven.
Guarantee concerns residency independence at fixed UV/gradients,
not invariant mip choice across cameras or raster sampling rates.
Feedback session identity includes exact logical routes and stable
mask; retire stale session before changing routes. Skip inactive
channels in canonical 48-entry cycle without dropping active
overlay/tap/mip selections or advancing on refused capture.
Exact isolated C++20 routing/metadata and scheduler tests PASS:
10000 masks, 11560000 slot pairs, 60000 identities, 46092 metadata,
1152 schedule cases and 336 cycles. All 32 final relief source
variants PASS. Full native/visual/performance/catalog NOT RUN.
See `docs/agent-handoffs/terraweave-geometry-clipmap-stage6c6b.md`.


## Stage 6c7a — explicit material/surface receiver diagnostic

Ordinary PBR vertex/material/normal source is shared by the two RGBA16F
LumaWeave receivers. Lazy prewarm of all requested regular/seam variants
precedes tile suppression; actual indexed ranges are identical to the
ordinary main pass for the same view. Direct and explicit Virtual material
routes are admitted, Auto with a VT lease is not. Native analytic fragment
depth is disabled in this receiver route. Host must certify the exact
post object and absence of additional pass requirements. No production
default change. See docs/agent-handoffs/terraweave-geometry-clipmap-stage6c7a.md; repository/native GPU QA NOT RUN.


## Stage 6c7b — checked spot caster and planar mirror colour

Explicit auxiliary-only diagnostic scope adds the existing spot depth and
planar mirror colour callbacks. Same immutable terrain window/mask and
materials, pass-specific matrices, checked encoding on Metal/Vulkan, no
second geometry/target owner. Spot failure disables that shadow for the
frame; mirror failure suppresses its publication. No local-light receiver,
water/probe/RT/motion or analytical fragment-depth parity. Host certifies
exact post and scene scope. See `docs/agent-handoffs/terraweave-geometry-clipmap-stage6c7b.md`; full native QA NOT RUN.


## Stage 6c7c — static terrain camera reprojection

Use the explicit opaqueSunAndStaticTemporalOnly diagnostic scope with the
exact canonical HDR PRISMA post owner. Checked ordinary direct PBR geometry
uses existing scene-depth camera motion. Exact weak resource identities and
bounded CPU mask/coverage/origin words reset only the affected viewport on
changes, incomplete encoding or departure. Rebuilt equal masks are stable;
ring snap, rebase or height/material change conservatively reseed history.
No strong previous GPU lease, no new velocity texture, no fake motion.
VT, external temporal owners, analytic depth and other passes are excluded.
See `docs/agent-handoffs/terraweave-geometry-clipmap-stage6c7c.md`; full CTest/native QA NOT RUN.


## Stage 6c7d — ordinary terrain local-light receiving

Use explicit opaqueSunAndLocalLightsOnly with compatible canonical PRISMA
or no post, optional existing spot caster and planar mirror. The existing
LightSystem supplies current-view light map/static grid and exact LightU
(1328 bytes); U6 and texture 7/8 or 13/14 are reserved for this ordinary PBR
route. All 16 source variants preserve direct/VT/far/MACRO appearance,
regular/seam geometry and normal sampling. Diffuse/specular, cloud shadows
and existing ambient visibility evaluate before fog; spot receiving is the
canonical projected light map, not a new exact dynamic shadow implementation.
Checked preflight refuses unstable Auto VT and unsupported resource capacity.
No independent Luma/temporal/RT owner or analytic MACRO replay is admitted.
No extra geometry or light-map owner, no production default change.
See `docs/agent-handoffs/terraweave-geometry-clipmap-stage6c7d.md`; full CTest/native QA NOT RUN.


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
opaque and alpha gathers. See [Vulkan compute access to geometry](../vulkan.md). The RtDeform GLSL specialization removes the hardware RT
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

## Stage 6c7k11b — common spatial morph height reference

Stage 6c7k11b: shared selected-surface spatial morph CPU reference and strict invariant-height Luma extraction. Nonconstant, rounding-dependent morph remains excluded from checked Luma until native parity is proved; explicit CPU MACRO reference opt-in only.

The existing seam planner and selected surface visitor now share one
height evaluation using fine and parent atlas spacing, triangular coarse
interpolation, edge smoothstep and optional pinned ownership-tile weight.
A whole ring has no tile pin. Displacement still forces effective morph
zero; a CPU seam replacement cannot mix with active spatial morph.
The CPU reference explicitly distinguishes interpolation-independent
heights (inactive blend, pinned edge, shared parent sample, constant
parent neighbourhood) from rounding-dependent interpolation. Checked
Luma extraction accepts a nonzero morph mask only when every referenced
vertex is invariant. It refuses the whole candidate on the first
rounding-dependent vertex. No new mesh, GPU cache or simulation owner.
The ordinary selected-surface visitor still refuses morph unless its
budget explicitly enables allowReferenceMorph; heightReferenceOnly
marks a result containing rounding-dependent heights. This is NOT a
native GPU visibility certificate or temporal snap/motion-vector proof.
Authored CPU regression checks, native build and CTest NOT RUN.


## Stage 6c7k11c — shared uploaded baked spatial morph

Stage 6c7k11c: explicit masked baked morph R32F publication shares exact uploaded heights with Luma and selected-surface CPU readers; ordinary native shader morph remains strict, full host activation/native acceptance pending.

The existing GPU atlas owner optionally evaluates the shared CPU spatial morph before R32F upload. All masked raster variants read the same physical height texels with shader morph disabled, and the checked Luma and selected-surface adapters consume the retained upload values. Full refresh is required on mode changes; no new mesh or GPU binding. Only matching masked width/span, no displacement or transition mesh. Bounds are conservatively widened to the atlas height extrema. Ordinary native morph remains unchanged and restricted to invariant values in Luma. This is an explicit diagnostic preparation API, not production host activation or native pixel parity. Mock regression authored; full build/CTest/catalog/native GPU NOT RUN.


## Stage 6c7k11d — actual selected-mask host baked morph

Stage 6c7k11d: explicit selected-mask host bake budget, same upgraded atlas lease through real mixed Luma publication and masked raster/receiver registration; zero/no-parent fast path, strict fallback and native fixture authored.

Set the trailing optional diagnostic scope `bakedMorphMaxTexels` to opt in after selection. The GPU owner derives width/span from the accepted mask; zero budget is cache-only, zero effective morph or only parentless selected blocks keep the ordinary lease. Active morph cannot overwrite a displaced view. A positive opt-in is masked only; prepublished external Luma cannot be silently rebound. The actual hybrid barrier (also used by imported material and the mixed-Luma scene host) selects a single upgraded lease before fresh BVH/receiver preparation, checks suppression eligibility again, then submits that exact view. Refusal leaves full ordinary terrain, and checked-only demand still excludes stale lighting. The existing bounded atlas pool can hold both the input and the bake; no extra texture binding or geometry owner. New baked upload/draw counters. Mock and native mixed Vulkan fixtures authored; not executed. Build/CTest/catalog/Metal/Vulkan/visual/performance NOT RUN; production gate remains off.


## Stage 6c7k12a — continuous/composite MACRO CPU ray visibility

Stage 6c7k12a: bounded continuous/composite MACRO ray CPU visibility adapter through the existing BVH sidecar and immutable authored height tiles; native packet admission deliberately refused pending uploaded-byte proof and shaders.

The existing CPU alpha/grain BVH accepts an explicit relief sidecar with normalized calibrated UV and immutable height tile sources. It uses the original continuous texel-cell quadratic oracle and anchored composite union, not an additive displacement or a new mesh. Positive correction uses the total material bound; the traversal extends base intersections by the maximum procedural padding. Ray cone, angle, precision and bounded traversal limits retain the underlying reference fallback policy. Shared procedural triangle cap (8192), 128 relief sources, 32 MiB relief and 64 MiB combined byte limits. Native sorted and fixed-refit packets explicitly refuse this CPU-only tag. Regression source authored; build/CTest/catalog/native GPU NOT RUN. No production activation; actual uploaded bytes, native shaders, ModelDraw and terrain palette provenance still pending.


## Stage 6c7k12b — exact uploaded MACRO height resource receipts

Stage 6c7k12b: actual ordinary Model RGBA8 upload receipts retain compact R/RG height bytes, exact native encoding CPU decode and current material/resource checks; no native relief packet or live caster admission yet.

The existing Model upload owner optionally retains compact level-zero R/RG channels from the actual successful RGBA8 transfer. Authored red UNORM8 and derived signed RG16 are decoded using the same physical encoding as the native height shader (bounded endpoint rounding, not a native bit-parity claim). The retained-picking path opts in referenced opaque PBR height slots within 32 images/8 MiB per Model; explicit preupload opt-ins retain at most 512x512 per image. Shared file cache transfers only existing receipts, never reconstructs them; release clears them. The resident normal staging helper has an explicit late-chart opt-in. The CPU adapter rechecks current material, transform, device/handle, texture format and derived normal generation. No extra GPU owner, no shader ABI change. Recording regressions authored, full build/CTest/catalog/native GPU NOT RUN; native relief caster admission and production remain disabled.


## Stage 6c7k12c — staged ALR2 native relief wire format

Stage 6c7k12c: staged ALR2 native relief packet with exact retained R/RG bytes, shared per-source descriptors and sorted/fixed mixed BVH tails; intentionally distinct nonpublishable candidate type pending Metal/Vulkan consumers.

ALR2 reuses existing alpha/grain sidecar serialization, node/triangle layouts and relative word offsets, with a new relief tag and 16-word shared source descriptor. The descriptor references actual retained level-zero R/RG bytes and records physical scale, total bound, trace mode and canonical grain parameters. Both sorted and fixed GPU-refit candidate layouts are built; GPU-only suffix remains opaque. Live receipt and exact decoded tile checks precede packing, with combined procedural and byte budgets. Different magic and C++ candidate types explicitly prevent publication by legacy ALPH consumers. No GPU dispatch or shader compatibility claim. Build/CTest/catalog/native GPU NOT RUN; production gate remains off.


## Stage 6c7k12d — explicit Metal ALR2 ray visibility

Stage 6c7k12d: explicit Metal ALR2 sorted CPU caster publication, shared bounded continuous/composite ray traversal and checked PBR permutation; fixed GPU-refit/Vulkan/live ModelDraw still pending.

The shared Metal BVH gains a dedicated ALR2 branch using packed native R/RG heights, the existing ray-cone/metric chart policy, bounded periodic bilinear quadratic cell tracing and anchored grain union. The original ALPH consumer remains distinct. The same-view CPU sorted ALR2 producer rechecks uploaded material receipts, compiles its own PBR variant, uses the existing transactional paged buffers, and declares checked-only view demand; no ordinary fallback or history substitution. Old receiver bias and base-footprint limits remain. Vulkan, fixed GPU refit and automatic live terrain/ModelDraw admission remain excluded. Recording and real Metal ray/compile fixtures authored, full build/CTest/catalog/native GPU NOT RUN; production gate remains off.


## Stage 6c7k12e — Vulkan ALR2 checked ray visibility

Stage 6c7k12e: sorted ALR2 checked PBR publication and bounded continuous/composite ray visibility on Vulkan, sharing existing four SSBO bindings and native Metal/Vulkan fixture; fixed GPU-refit and automatic ModelDraw remain pending.

GLSL 450 ALR2 uses packed original height bytes, bounded periodic quadratic cell traversal and anchored grain union, with explicit ALR2 header/SSBO extent checks. The production PBR shader and diagnostic ray kernel share the same ray-query source. Existing sorted checked publication and paged buffers support both Metal and Vulkan with the unchanged four Vulkan SSBOs and same-view stamps; legacy ALPH and fixed GPU-refit behavior stay unchanged. Recording and native fixtures authored, build/CTest/catalog/Metal/Vulkan execution NOT RUN. Production remains opt-in and automatic host capture is pending.


## Stage 6c7k12f — mixed ALR2 status-gated GPU refit

Stage 6c7k12f: status-gated mixed ALR2 fixed GPU refit publication on Metal/Vulkan, exact full CPU prefix and device/frame/fence/scene/revision admission; GPU-only suffix remains opaque; automatic ModelDraw/terrain relief provenance pending.

The existing GPU refit transaction supports one typed ALPH or ALR2 sidecar. ALR2 fixed tails bind exact full CPU prefix bytes and same device/frame/fence/scene/revision; only freshly rebuilt receipts may enter the explicit owner path. GPU-only override/STRATA/RtDeform reservations remain opaque. Metal places the tail after logical nodes; Vulkan places it after the existing status service node. Both status PBR permutations reject any status other than the exact accepted word before ray reads, with no new bindings or persistent geometry. Recording and real Vulkan pose/refit ray fixtures authored; native Metal status variant compile fixture added. Build/CTest/catalog/native GPU NOT RUN; production gate remains off.


## Stage 6c7k12g — retained ModelDraw ALR2 integration

Stage 6c7k12g: explicit retained ModelDraw ALR2 relief capture, shared current material receipts and automatic checked sorted/mixed-refit publication through the real TerraWeave mixed host; terrain palette and displaced receiver parity remain separate.

The existing retained draw adapter can opt into ALR2 with actual selected normalized UV, metric rigid axes, planar normals and exact uploaded height receipts. Shared per-material/chart sources retain selected material copies and current Model resource revisions; the host freezes actual override/transform state. Legacy standalone/opaque routes still refuse active height/composite. Mixed roster preserves sidecar order through masked terrain collection, uses sorted or fixed ALR2 depending on GPU-only reservations, and retains checked-only fallback. Trailing `macroReliefVisibility` host switch is explicit and requires alpha. New source/triangle/height-byte counters. Terrain palette and receiver displacement parity are not inferred. Recording/native fixtures authored; build/CTest/catalog/native GPU NOT RUN; production gate remains off.


## Stage 6c7k12h1 — terrain MACRO2/MACRO3 visibility reference

Stage 6c7k12h1: selected terrain MACRO2/MACRO3 CPU ray reference with retained native RG16 height, actual control/phase palette, combined detile/paint/height-contrast field and world-split standalone/anchored grain union. Native terrain ALR2 and displaced receiver integration are not yet enabled.

The existing asset/atlas owner can retain actual signed logical RG bytes and optional direct normalized height mips even when physical displacement is disabled. A synchronous CPU diagnostic uses exact masked geometry and the prepared terrain control, phase and U6 generation. Neutral pure charts use the periodic cell solver; detile/scale/paint blends use the bounded combined field. MACRO3 uses fixed world X/Z split-cell identity and bounded anchored grain union, with continuous-only combined fields matching current terrain shader admission. Near direct material only; missing certificates and unsupported queries retain base. No native terrain ALR2 or receiver displacement parity, no new GPU mesh/bindings. Recording fixtures authored; full build/CTest/catalog/native GPU NOT RUN.


## Stage 6c7k12h2 — staged ALR3 terrain visibility wire format

Stage 6c7k12h2: staged ALR3 terrain MACRO2/MACRO3 wire packet preserving ALPH/ALR2 ModelDraw rows, exact selected terrain source order, control/phase tables, logical RG16, normalized contrast mips and split grain keys; sorted/fixed candidate only, no native terrain upload or shader admission yet.

ALR3 extends the existing relative-word tail with one shared terrain descriptor, logical control atlas, slot/phase tables, exact signed height and optional direct normalized contrast mips. Model ALPH/ALR2 offsets stay unchanged. Both continuous and grain/composite terrain modes use their actual prepared material parameters and split world cell keys. Only the exact selected terrain rows are tagged, preserving original collector order for fixed refit and sorted source permutation otherwise; no caller tag or GPU-only relief is inferred. Shared 16 MiB raw texture budget, 32 MiB decoded reference, existing physical node ceiling including metadata. New staged type/magic is intentionally not accepted by current uploaders. Tests authored, C++ build/CTest/catalog/native GPU NOT RUN; production gate remains off.


## Stage 6c7k12h3 — Metal ALR3 terrain MACRO2/MACRO3 ray consumer

Stage 6c7k12h3: staged Metal ALR3 terrain MACRO2/MACRO3 ray consumer, shared ALR2 height and bounded interval solver, direct contrast/detile and world-split anchored grain union; separate PBR/status permutations and native ray fixture, no live uploader admission.

The shared BVH source interprets terrain rows only in the distinct ALR3 variant, alongside existing model coverage. Pure charts reuse the existing bounded bilinear cell solver; combined fields reuse the exact bounded interval shader state machine with actual detile and normalized contrast mips. MACRO3 uses split world cell keys and capped standalone/anchored union; combined fields remain continuous. Relative offsets and chart/control guards are checked; Metal still depends on host-certified buffer extent. New PBR and status PBR shader variants plus native shared-wire fixture are authored. No live upload/refit admission, Vulkan ALR3 or displaced receiver parity. Build/CTest/catalog/native GPU NOT RUN.


## Stage 6c7k12h4 — Vulkan ALR3 terrain MACRO2/MACRO3 ray consumer

Stage 6c7k12h4: staged Vulkan GLSL ALR3 terrain MACRO2/MACRO3 ray consumer, same retained control/phase/height/contrast and world-split grain union as Metal; physical SSBO/status admission and shared native fixture; live uploader/host not yet enabled.

The GLSL adapter mirrors the Metal terrain field, bounded height/combined search, direct normalized contrast and world-split grain union. The existing bounded-search string is shared with terrain raster and the new native ray query. Validate actual SSBO extent, accepted status mirror, coverage/leaf ranges and relative offsets before accessing the terrain tables. Sorted and status-gated ALR3 PBR permutations are separate from ALPH/ALR2; the common fixture now covers both backends plus Vulkan status/truncated-tail refusal. No extra GPU binding, mesh or new live owner. Build/CTest/catalog/native GPU NOT RUN; live checked publication and receiver parity remain pending.


## Stage 6c7k12h5 — checked ALR3 terrain GPU integration

Stage 6c7k12h5: explicit checked ALR3 terrain MACRO2/MACRO3 publication on Metal/Vulkan, same sorted/paged and status-gated mixed refit slots, exact masked terrain and retained ModelDraw sidecars, frame/fence/scene/revision and live source proof; ordinary receiver depth and fallback material owners remain separate.

The actual mixed host now accepts an explicit terrain-relief option, prepares exact material U6 after mask/baked-morph receiver admission, and rebuilds a stamped native candidate directly from the canonical collector and retained scene sidecars. Sorted and fixed refit use the existing paged owner and separate ALR3 PBR/status variants; live source checks guard inactive-slot commit and existing checked-only demand blocks stale composition. GPU-only suffix and surviving legacy fallback terrain remain opaque. This is ray-only relief visibility, not displaced receiver parity. No production activation; recording/native Vulkan host fixtures authored, build/CTest/catalog/native GPU NOT RUN.


## Stage 6c7k12i1 — selected terrain displaced receiver group

Stage 6c7k12i1: selected masked terrain MACRO2/MACRO3 checked displaced colour/material/surface receiver group, reusing one canonical main shader depth/hit/normal/pigment source and exact camera/U6/geometry lease; explicit opt-in, ModelDraw displaced receivers and measured pixel parity remain pending.

The direct near masked terrain can explicitly request displaced receivers. Both receiver shaders derive from the same existing main MACRO shader, changing only final output while keeping fragment depth, world normal and pigment. Prewarm the full main/material/surface regular/seam group, reuse the exact same camera, geometry and U6 lease in each checked callback, and refuse rather than fall back to ordinary receiver depth. Existing ALR3 ray-only route remains available; ModelDraw, residual/far/VT, ordinary fallback and directional shadow caster parity are separate. No extra geometry/resources; source and binding regressions and actual Vulkan host fixture authored, build/CTest/catalog/native GPU NOT RUN.


## Stage 6c7k12i2 — checked ModelDraw displaced receivers

Streamed height stage: verify incoming R8 height values and periodic gutters against the actual immutable direct mip source. Only exact resident pages can replace a direct sample at the same mip.

Camera-local appearance stage: carry the signed global pigment lattice cell and fractional phase independently from local geometry. Preserve authored directional and sediment bases and the existing procedural pigment function.

Native pixel acceptance in progress: read scene D32, independent material and surface D32, linear albedo/metallic and signed normal/roughness on the actual mixed-host frame.

Stage 6c7k12i2: explicit retained rigid ModelDraw MACRO2/standalone/composite MACRO3 displaced receivers, exact selected direct ModelItems and same camera/U6/geometry/material proof across colour/albedo/normal, shared roughness AA, checked group failure gate; native pixel parity and production activation pending.

The explicit modelDisplacedReceivers route preflights actual retained rigid ModelItems and three warmed HDR permutations, reuses the canonical MACRO hit/material/depth source with receiver returns after shared roughness AA, and freezes the exact selected primitive, resource generations, camera and U6. Checked single-primitive direct draws occur in the same three passes; unrelated ordinary geometry/batches are unchanged. Any missing/duplicate/stale/failed group member poisons checked Luma composition. Coexists with ALR2/ALR3 and the independent selected-terrain displaced switch. Tests authored for shader source and native Vulkan host, not executed; native pixel parity and production gates remain pending.

## Map authoring

The Studio and MCP authoring stage targets the WorldScene manifest used by the current map. It covers the routing preference, quarter-grid size, level count, and base spacing in centimetres. The native validator owns topology limits and the renderer owns admission for each view.

Native host integration will read the authored policy at scene submission. Complete native terrain and scene owners are required to replace resident tiles. Missing, disabled, stale or incompatible inputs keep the ordinary terrain.

The next import check uses encoded author-supplied raster mip chains and the standard material image decoder. The PBR arrays and the MACRO import source share those exact decoded pixels. A failed layer must leave the preceding material publication usable.


### Loading map material arrays

The native render-thread owner loads packed base colour/AO, tangent normal/roughness and linear height from project-relative raster paths through `TerrainControlRasterPackage::load`. Each layer specifies every mip through 1×1. Layers share the same dimensions and are charged against the device allocation budget. The generation supplies both the PBR material and the source receipts for `buildTerrainMacroImport`. Its `streamedHeight(pageSize,gutter)` verifier checks physical page texels against the uploaded direct height. For an authored Texture Graph, compile the graph using its normal bindings and pass the result of `bakeTerrainControlGraphHeight` as the layer's height chain. Leave the corresponding height filenames empty.

A corrupt file or failed upload produces no material publication. Keep the prior package active and release the candidate at a safe resource barrier with `shutdown(device,true)`. Release all source plans, materials and view leases before shutting down a published package. The package pins the upload and all draws to the device submission fence.
