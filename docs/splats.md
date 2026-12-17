# Gaussian splat scenes (5.0.0)

Scenes from scans: capture a place with a phone, train or export a 3D Gaussian splat file in any
common scanner or trainer, and place the photoreal scan in a scene next to ordinary models,
characters, lights and shadows. Roadmap item `gaussian-splat-scenes` (system "Render and
materials", target 5.0.0); feature manifest `docs/features/gaussian-splat-scenes.json`.

Splats are presentation data. They never feed authoritative ECS state, so all splat maths is
float in both numeric modes, and GPU twins are checked against the CPU reference by tolerance.

## Status

| Stage | Content | State |
|---|---|---|
| G0 | Roadmap item, plan, manifest, this document | done |
| G1 | `SplatCloud`, importers for `.ply`, `.splat`, `.spz` | done (CPU, tests) |
| G2 | Projection (EWA) + depth keys, CPU reference and GPU twin; sort via `GpuRadixSort` | done (Vulkan, GLES parity; Metal fixture passed) |
| G3 | Splat draw in `Renderer3D::drawCustom` (GPU path + CPU path for devices without compute, e.g. WebGL2) | done (Vulkan, GLES pixels; Renderer3D frame on Vulkan; Metal fixture passed) |
| G4 | Chunks (256 splats, Morton order, importance inside), chunk frustum culling and LOD in the projection twin, `.aspl` format, `splatconv` | native loose-file streaming implemented (Vulkan, GLES and Metal projection tested) |
| G5 | `SplatScene` component, map document, game client draw, MCP `splat_*`, Studio **Scans** window, skill `aiverse-splats`, demo `demos/splat-scene` | done (Linux client frame on Vulkan; Studio Scans captured in WKWebView on Mac) |
| G6 | Depth from alpha, proxy surface (height grid + mesh, GPU twin), light probe from a scan (L1 SH, GPU twin), MCP `splat_proxy` / `splat_light`; mesh shadows on scans still open | G6e aligns exported static meshes to selected map placements. Depth, proxy, light done (Vulkan, GLES; Metal fixture passed) |
| G6f | Edit placement, scale, LOD bias and visibility of a placed scan through Studio Inspector | native fields implemented. Verify with StudioSessionTests --splats and the garden demo |
| G6g | Check the nine scan controls, history and persistence in the native Mac WebView | verified on an isolated garden copy |
| G6h | Preview, convert and place a scan in Scans, save and reopen the garden | verified in Studio on Mac, including a map-space proxy and ambient probe export |
| G7 | glTF `KHR_gaussian_splatting`, crop / cleanup / align tools, capture guide | static glTF/GLB import and guide implemented, crop by centre bounds, opacity cleanup, base alignment and scale implemented |
| G8 | Example scene, web demo, Mac/Android measurements, devlog | synthetic garden, offscreen Metal frame and measurement available. Android and web demo pending |

## Data model

`engine/render/splat/SplatCloud.h` (target `aiverse_splat`). One structure-of-arrays cloud in
engine space (right-handed, +Y up, -Z forward, metres; "RUB"):

| Array | Per splat | Meaning |
|---|---|---|
| `position` | 3 floats | centre |
| `scale` | 3 floats | linear standard deviation along the local axes (files store log scale) |
| `rotation` | 4 floats | unit quaternion `(x, y, z, w)`, `w >= 0` |
| `opacity` | 1 float | in [0, 1], after the sigmoid |
| `shDc` | 3 floats | raw degree-0 SH coefficient; base colour = `0.5 + 0.2820948 * dc` |
| `shRest` | 3 x (1..15) floats | higher SH bands, coefficient-major with RGB inner, 3DGS basis order |

`evalSplatSh` evaluates the view-dependent colour (CPU reference for the projection twin).
`reflectAxes` converts between axis frames of the standard family (diagonal flips): positions
`M p`, quaternion vector part `det(M) M v`, SH coefficients by basis parity (same table as the SPZ
reference loader).

## Import

`engine/render/splat/SplatImport.h`:

```cpp
#include "engine/render/splat/SplatImport.h"
using namespace aiverse::render::splat;
SplatImportResult r = importSplats("room.spz", bytes);   // std::span<const uint8_t>
if (!r.ok) log(r.error);
const SplatCloud& cloud = r.cloud;                      // engine space, invalid splats removed
```

| Format | Detection | Source frame | Notes |
|---|---|---|---|
| `.ply` (3DGS) | `ply` magic + `f_dc_0` or `scale_0`/`rot_0`/`opacity` | RDF | ASCII, binary LE/BE; any scalar property types; SH degree 0-3 from `f_rest_*`; `red/green/blue` accepted instead of `f_dc_*` |
| `.splat` | extension, size multiple of 32 | RDF | 32 bytes per splat, 8-bit colour/opacity/rotation |
| `.spz` v1-3 | gzip magic | RUB | single gzip stream (inflated by the static stb copy in `SplatSpz.cpp`) |
| `.spz` v4 | `NGSP` magic | RUB | one zstd frame per attribute stream (runtime zstd decoder); SH degree 4 cut to 3; extensions ignored with a warning |
| `.glb` / `.gltf` | KHR_gaussian_splatting | RUB | GLB binary, base64 and relative external buffers |

A mesh `.ply` (no Gaussian properties) is not a splat file: `detectSplatFormat` returns
`Unknown` and the model importer keeps handling it. Compressed (chunked) PLY from SuperSplat is
refused with a readable error until G7. Options: `convertToEngineAxes`, `maxShDegree`,
`dropInvalid`, `maxSplats` (hostile-header guard, default 2^26).

### glTF and GLB scans

Export the static scan using the Khronos [KHR_gaussian_splatting extension](https://github.com/KhronosGroup/glTF/tree/main/extensions/2.0/Khronos/KHR_gaussian_splatting).
Use a POINTS primitive with the ellipse kernel. Ordinary mesh primitives remain model data.
The importer visits the default scene (or the first scene), bakes the node hierarchy
and gathers indexed and non-indexed scan primitives into one cloud. A file without scenes
uses its root nodes, or each mesh once if it has no nodes. External buffers must be relative
to the scan folder. `SplatImportOptions::readBuffer` receives the decoded relative name.
The CLI, client and Studio provide readers. In-memory callers can omit it for GLB or base64.

The decoder handles float and permitted integer attributes, interleaved views, sparse
overrides and complete RGB SH bands through degree 3. It validates count and byte ranges
before allocating the cloud. It uses the engine JSON reader, base64 decoder, glTF component
reader and TRS decomposition. Under non-uniform scale, the ellipsoid's transformed
covariance is re-factored using the existing 3D eigensolver. Each SH band rotates with
the node. These are one-time import operations (`render.splat_gltf`, GPU-TWIN exempt).
No new draw pass, simulation state, or serialized scene field is introduced.

Limitations: the converter takes the static pose. It rejects skinned scans, morph targets,
shear, mirrored transforms, unsupported required extensions and mixed color spaces.
It preserves the source SH numeric values. For display sRGB it warns that the engine
uses a linear rendering pipeline. The existing renderer still sorts by view depth.
This is asset import coverage, not a reference glTF compositor.

### Capture and check a room

1. Walk slowly around stationary surfaces with overlapping views. Include floor and
   ceiling features, keep exposure stable, and measure one visible distance for scale.
2. Remove isolated points and moving subjects in the capture tool. Export the scan
   in metres with +Y up, preferably as one self-contained GLB with linear Rec.709 colors.
3. Put it in the game's scans folder. Open **Scans**, inspect the count and bounds,
   and orbit the preview. Check orientation and the measured distance. Adjust the
   placement scale and rotation before saving the map.
4. Use **Save new .aspl** or `splatconv scans/room.glb scans/room.aspl --json`.
   Inspect warnings and compare the preview with the original. Ship the converted
   asset and check collisions separately using the baked proxy.

### Crop, clean and align (G7b)

In **Scans → Convert scan** enable **Crop to bounds (m)** to edit the six
coordinates. The filter keeps centres inside or on the box in engine
axes. Set minimum opacity between 0 and 1 to remove faint samples.
**Center base at origin** centres X and Z on the retained bounding box
and moves the lowest retained centre to Y=0. Positive uniform scale
then changes both positions and Gaussian radii. For a tilted floor adjust
the authored SplatScene rotation separately. Alignment uses the bounds
and does not estimate a floor plane. A low outlier should be cropped first.

```sh
splatconv scans/room.glb scans/detail.aspl --crop -1 -3 -1 1 4 1 --min-opacity 0.1 --align-ground --scale 2
```

The same `splat_convert` parameters are
`{"path":"scans/room.glb","out":"scans/detail.aspl","crop":[-1,-3,-1,1,4,1],"minOpacity":0.1,"alignGround":true,"scale":2}`.
The response includes the number filtered out. Edits require a new output
file. Empty results and invalid bounds are refused before writing. Load the
new scan in **Scans** to review the result and bake a matching proxy.

Native tools call `prepareSplatConversion` in `SplatConvert.h` on a disposable
import before `writeSplatAspl`. The conversion preserves relative order and
colour coefficients. It drops obsolete chunks and the writer rebuilds them.
`render.splat_convert` is exempt because filtering and unit conversion are
one-time file preparation. The runtime reads the final asset.

## GPU twins

| Id | CPU reference | GPU twin | Check |
|---|---|---|---|
| `render.splat_gltf` | `SplatGltf.cpp` | — | Exempt. Load-time file decoding and static node transforms. |
| import / decode | `SplatImport.cpp`, `SplatSpz.cpp` | — | outside the twin rule (file I/O) |
| `render.splat_project` (G2) | `SplatProject.h` | `GpuSplatProject.h` | Tolerance |
| gather (G3) | `gatherSplatsCpu` (`SplatRender.h`) | gather kernel in `GpuSplatProject.h` (same catalog row) | BitExact (permutation) |
| draw (G3) | `rasterizeSplatsCpu` (`SplatRender.h`) | `SplatRenderer.h` vertex/fragment shaders | Tolerance: PSNR >= 40 dB, <= 0.1% pixels off by more than 32 |
| sort (G2) | `std::stable_sort` of (key, index) in `projectAndSortSplatsCpu` | `engine/spatial/GpuRadixSort.h` (`spatial.radix_sort`) | BitExact on equal keys |
| chunk culling + LOD (G4) | `projectSplatCpu` (chunked layout) | same kernel, `render.splat_project` | Tolerance (identical on lavapipe/llvmpipe); culling is conservative: never drops a splat the per-splat test keeps |
| `render.splat_chunk_order` (G4) | `SplatChunks.h` | — | Exempt: built once per cloud at load or conversion (rare, load-time code) |
| `.aspl` read/write (G4) | `SplatAspl.cpp` | — | outside the twin rule (file I/O) |
| depth from alpha (G6) | `splatAlphaDepthCpu` (`SplatRender.h`) | `SplatRenderer.h` depth pass (colour writes off) | Tolerance: probe-quad image PSNR >= 30 dB, <= 0.5% pixels off by more than 32 |
| `render.splat_proxy` (G6) | `SplatProxy.h` | `GpuSplatProxy.h` | Tolerance (baked data): counts identical, tops within 1 mm, <= 0.1% cells off; identical on lavapipe/llvmpipe |
| proxy mesh (G6) | `splatProxyMesh` (`SplatProxy.h`) | — | outside the twin rule (O(cells) output formatting) |
| `render.splat_light` (G6) | `SplatLight.h` (lanes) | `GpuSplatLight.h` | Tolerance (baked data): every coefficient within 1e-4 of the largest; identical on lavapipe/llvmpipe |

## Projection and sorting (G2)

`SplatProject.h` (CPU reference) and `GpuSplatProject.h` (GPU twin, one shader body for Metal and
portable GLSL) compute per splat, for one view: the view-space position, the 3D covariance from
scale and rotation, the EWA 2D conic with the reference 0.3 px^2 dilation (and the mip-splatting
opacity compensation when the cloud is flagged antialiased), a 3-sigma screen radius, the SH colour
for the object-space view direction, and a 16-bit back-to-front depth key over the depth range of the
cloud bounds. Culled splats (behind the near distance, off screen, alpha below 1/255, degenerate)
get key `0xffff` and radius 0, so a stable 16-bit radix sort puts them last and the renderer can draw
all instances without compaction.

| Buffer | Layout |
|---|---|
| records | `SplatGpuRecord` 64 B: position + opacity, scale, quaternion, DC |
| sh | rest SH floats, `info.z` per splat |
| projected | `SplatProjected` 32 B: centre (px, origin lower-left), conic a/b/c, view depth, radius, RGBA8 |
| keys | `SplatSortKey` (key, index), ping-pong for `GpuRadixSort` |

Tolerance (enforced by `splat_gpu_*`): visibility and keys may differ for at most 0.1% of splats
(keys by one step), colour bytes by one for at most 1%, radius by one pixel, centre and depth within a
relative 1e-4 / 1e-5, conic within 1e-3. On lavapipe and llvmpipe the results are identical to the CPU.

## Drawing (G3)

`engine/render/splat/SplatRenderer.h` (header only, any backend) and `SplatRenderer3D.h` (Renderer3D glue):

```cpp
#include "engine/render/splat/SplatRenderer3D.h"
using namespace aiverse::render::splat;
SplatRenderer splats;           splats.init(device);
SplatDrawInstance room;         splats.upload(room, importResult.cloud);
// every frame, after renderer.beginScene(...) and before renderer.render(...):
drawSplats(renderer, splats, room, entityWorldMatrix);
```

Per frame, outside passes: projection + 16-bit depth sort (GPU twin, or the CPU reference when the
device has no compute or no storage-buffer-to-texture copy: WebGL2, old GLES), a gather into
back-to-front order, and an upload into an RGBA32F texture (4096 texels wide, two texels per splat,
up to 16.7 M splats per instance). In the main pass (`drawCustom`: after opaque and translucent meshes,
before PRISMA): one instanced draw of screen-aligned quads, centre +- radius pixels, the conic
evaluated per fragment from the pixel offset, `alpha = min(0.99, opacity * exp(power))`, fragments
under 1/255 discarded, premultiplied "over" blending, depth test on (meshes occlude the scan), no
depth write. The quad centre goes through the frame's own projection matrix, so TAA jitter and lens
shift follow the scene. Colour: SH output is display-referred; the HDR pass decodes it from sRGB
(`AIVERSE_HDR`), the LDR pass writes it as is. Orthographic views are refused (later stage).
The CPU copy of the records is dropped on the GPU path unless `upload(..., keepCpuCopy = true)`.
Known limits until G4/G6: every splat is drawn as an instance (culled ones are degenerate), the scan
writes no depth (meshes behind a scan are not hidden by it), no shadows on or from scans.

## Chunks, culling and LOD (G4)

`SplatChunks.h` puts the cloud in draw order once per cloud (`SplatRenderer::upload`, or the writer of
`.aspl`): Morton order of the centres in chunks of 256 splats, inside each chunk the most important
splats first (opacity x area of the two largest axes). Each chunk keeps a bounding sphere over its
splats' 3-sigma extent. The record buffer holds the splats, then one record per chunk (sphere, count).

Per view, inside the projection twin (flag bit 1 of `SplatViewParams::info.w`): a chunk whose sphere
is behind the near distance or outside a side plane of the frustum draws nothing; a visible chunk draws
`clamp(ceil(lodBias x pixel radius^2), 16, count)` of its splats (an importance prefix). Culled splats
get the culled key, so the sort and the draw are unchanged. Chunk culling is conservative: tests check
that, with LOD off, the visible set equals the plain layout's. `SplatRenderer::setLodBias` (default 1:
a chunk keeps everything once its sphere is 16 px in radius; <= 0 disables LOD). On the test scan seen
from 40 m, bias 1 draws 37% of the splats at 38 dB PSNR against all of them; up close it draws all.
Not yet: compaction of culled splats before the sort (the radix sort still runs over every splat),
camera-driven eviction of distant pages.

## `.aspl` format and `splatconv` (G4)

`SplatAspl.h`: engine axes, chunk draw order, chunk table up front, then quantised streams (positions
16 bit in the chunk box, log scales 8 bit in the chunk range, opacity 8 bit, rotation smallest-three
10 bit, SH DC 16 bit, SH rest 8 bit), zstd over the payload in host builds (runtime builds read it,
write uncompressed). About 20 bytes per splat plus 1 byte per SH coefficient before zstd; the importer
returns the chunk table (`SplatImportResult::chunks`) so `SplatRenderer::upload(inst, cloud, false,
&result.chunks)` skips the reorder.

```sh
"$BUILD_ROOT/splatconv" room.ply            # -> room.aspl
"$BUILD_ROOT/splatconv" room.spz out.aspl --max-sh 1 --json
```

### Progressive loading (G4b)

For large local scans, choose **Store uncompressed for streaming** in Scans,
pass `--no-compress` to splatconv or set `"compress":false` on splat_convert.
This preserves the v1 layout. `streamSplatAspl(fileBytes, read, options,
firstPage, chunksPerPage)` validates the envelope, then reads ranges from
the table and the six attribute streams. The default 256 chunks per page
hold at most 65,536 splats. The reader accepts 1–4,096 chunks per page.
It passes the first usable page to the caller if the scan spans multiple
pages and the first page contains valid samples. Read failures return
an error. A single zstd stream returns std::nullopt for regular import.

ClientSplats uses this reader on the existing worker for loose .aspl files
on native desktop builds. As soon as a first page is available, the draw
system can display it while the rest is loading. It replaces that partial
draw with one complete, globally sorted draw. This bounds encoded staging
memory and reads each source byte once. The complete decoded cloud and
final GPU buffers still need to fit. This is not a view-dependent cache.
Protected builds, mounted packs, mods, Android and web continue through
the platform content reader. The test compares all attributes and chunk
ranges with ordinary import, including a short last page and SH reduction.

## Scenes with scans (G5)

A scan placed in a scene is an Entity with the ECS component `SplatScene` (`SplatComponents.h`, schema
`aiverse.splat.scene` v1: content-relative path, offset in millimetres, yaw/pitch/roll in millidegrees, scale and
LOD bias in permille, visible). Maps and Studio author it as the placed object's `components.SplatScene`
(`SplatSceneDocument.h`); only `path` is required, and absolute paths, `..` and drive letters are refused:

```json
{"type": "scan", "pos": [10, 7], "facing": 90, "components": {"SplatScene": {
  "path": "scans/garden.aspl", "offset": [0, 0, 0], "rotation": [0, 0, 0], "scale": 1, "lodBias": 1}}}
```

`GameCore::setupMap` registers the component when a map uses it. The game client (`apps/client/ClientSplats.cpp`)
reads each scan once per path off the frame thread (in the frame on the web), uploads one `SplatDrawInstance` per
entity with the file's chunk table, and draws it every frame between `beginScene` and `render` with the entity
transform (position, facing) times `splatSceneLocal`. Splats stay presentation: no system reads them.
The per-entity GPU state is ECS data in a presentation World owned by the client (`SplatViewSource` links the
simulation entity and the scan path, `SplatViewGpu` holds the draw instance), never in the simulation World (rollback
copies its pools) and never in a map keyed by entity. Three systems with declared `SystemAccess` run per frame:
`client.splats.retire`, `client.splats.spawn` and `client.splats.draw`; Debug builds audit their writes.

MCP (`apps/editor/core/SplatOps.cpp`): `splat_list`, `splat_info`, `splat_convert` (to `.aspl`), `splat_preview`
(CPU picture from an orbit, `SplatPreview.h`, base64 PNG or a file) and `splat_place` (new object at x,z or an
existing one by id/index; other components are kept; undo and activity feed as for entity edits). Studio window
**Scans** (Look workspace) shows the same: file list, contents, orbit preview, Save new .aspl, Bake collision and navigation, Place on the map.

Demo: `demos/splat-scene` (a synthetic 40 000-splat garden from `tools/splat/make_demo_scan.py`, converted with
`splatconv --max-sh 0`, 543 KB, with a soldier standing in it). Run:
`AiverseGame --project demos/splat-scene --map 0`.

### Edit a placed scan in Studio (G6f)

Select the object in the Hierarchy and open **Inspector → Gaussian scan**.
Edit offsets in metres, yaw, pitch and roll in degrees, uniform scale, LOD bias
or visibility. A zero LOD bias disables LOD. The file path is read-only.
Use **Scans** or `splat_place` to place an asset. Save the map to keep edits.
Moving or hiding a scan does not update a baked collision or navigation asset.
Refresh **Scans** and choose the visible placement again before rebaking.

The existing Inspector uses `studio.inspect` and `studio.setProperties` with
the current project, map, epoch and revision. It validates each selected
entity with `readSplatSceneDocument` before applying any changes. A paste
is one Undo step. The component retains the same integer units and schema.
Malformed scans remain read-only. This is document editing with existing
widgets, without physical input mappings, bulk computation or new GPU work.

## Depth from alpha and the proxy surface (G6)

Splats are drawn after opaque and translucent geometry, so meshes already hide the scan and the scan already
covers meshes behind it. What draws after the scan (PRISMA fog, SSAO, DOF, overlays) needs its depth too:
`SplatRenderer::draw` runs a second instanced pass with colour writes off that writes the splat centre depth
where a splat's own alpha reaches the cut (`setDepthAlphaCut`, default 0.5, 0 turns it off). Reference:
`splatAlphaDepthCpu` in `SplatRender.h`.

The proxy surface (`SplatProxy.h`) stands in for the scan where geometry is needed (collision, navigation,
placing objects on the scan): a top-surface height grid in the scan's object space, cells on multiples of
`cellSize`; each splat with opacity >= `minOpacity` raises the cell under its centre to
`centre.y + extentSigma * sigma_y`; cells with fewer than `minSplats` splats are dropped as floaters.
`SplatProxyGrid::heightAt(x, z, y)` queries it; `splatProxyMesh` makes a blocky closed-top mesh. GPU twin
`GpuSplatProxy.h` (catalog `render.splat_proxy`) scatters with integer atomics; use it for multi-million-splat
scans. MCP `splat_proxy {"path", "cell", "minOpacity", "minSplats", "out": "x.obj"}` bakes it and writes OBJ
(the demo garden at 0.25 m: 32x32 cells, 842 filled, tree crown 3.36 m, 5 110 triangles).

A light probe from the scan (`SplatLight.h`): the irradiance a point inside the scan receives from the scan's
colours, as L1 spherical harmonics in the layout of baked light probes (`bake::LightProbeGrid`, 12 floats). Each
splat adds its colour (sRGB approximated by gamma 2) over its opacity-weighted solid angle; overlapping weights
beyond the full sphere are normalised; occlusion between splats is ignored. GPU twin `GpuSplatLight.h`
(`render.splat_light`, 4096 strided lanes summed on the host in the same order). MCP `splat_light {"path", "at"}`.

### Static collision and navigation (G6c)

In Studio **Scans**, choose the cell size and **Bake collision and navigation**.
The file beside the scan ends in `.proxy.json`. To choose another name use
`splat_proxy {"path":"scans/garden.aspl","cell":0.25,"out":"scans/garden.proxy.json"}`.
This mode requires a new file to avoid overwriting existing project JSON.
`splatProxyScene(splatProxyMesh(grid))` in `SplatProxyScene.h` writes one
static mesh in scan space. Increase the cell size for assets above the Scene
limit of 65,536 vertices or 131,072 triangles. Check the heights and holes,
especially under tree canopies. This is a top surface and cannot represent
stacked floors. Use a collision asset authored separately for those.

Load the same saved bytes for both consumers. The host supplies the
generation bounds, cell size and agent dimensions in `nav::GenConfig cfg`.
Use `engine/nav/StaticMeshScene.h` and, with optional AIVERSE::physics,
`engine/physics/Scene.h`.

```cpp
auto doc = Json::parse(bytes);
auto geometry = nav::staticMeshSceneTriangles(doc);
nav::NavMeshBuilder navmesh;
std::string error;
if (!navmesh.build(cfg, geometry, {}, &error)) throw JsonError(error);
auto collision = physics::Scene::staticCopy(doc);
```

The NAV reader accepts one static mesh with baked coordinates. Loading
the geometry, mapping bodies to entities and stepping physics remain
explicit host actions. Never regenerate collision per frame or from live GPU
state. Only asset I/O is exempt in render.splat_proxy_scene and
nav.static_mesh_scene. Projection, proxy scatter and navigation generation
use the existing twin implementations. See `tests/render/splat_proxy_scene.cpp`
for navigation across a gap, ray queries and contact with a falling sphere.

### Align an exported proxy with a map object (G6e)

In **Scans**, refresh the scan list after editing the map. Under **Bake
coordinates** select a static object by type, index and authored position.
Choose **Bake collision and navigation** to create a new `.proxy.json`
beside the scan. **Scan origin** keeps the original unplaced coordinates.

For MCP, call `splat_info` with the scan path, select an entry from
`placements` and pass its `token` as `placement` to `splat_proxy` along with
the same path and an unused `.proxy.json` output. This option is unavailable
for OBJ. Moving or editing the object invalidates the selection. Refresh
`splat_info` before retrying. The response includes `space: "world"` and
the map index. Grid measurements remain in scan coordinates.

The editor loads a temporary copy of the map at tick zero using GameCore.
It reads the snapped position, terrain height and facing from ECS. Both
the game client and the exporter compose them with the same offset, yaw,
pitch, roll and uniform scale via `splatSceneWorld`. Native callers pass
this matrix as the third argument to `splatProxyScene`. The resulting mesh
is ready for both Box3D and NAV without another transform. Only the initial
pose of a visible, non-mobile scan on a non-planet map is supported. Rebake
after moving a scan, changing the terrain or changing placement rules.
No collision bodies are created or moved at runtime by the renderer.

Selecting the entity and computing one matrix per object are control
work (`render.splat_placement`). Applying the existing render matrix while serializing the
static vertices remains part of the output formatting exemption. The
proxy grid and rendered geometry still use their existing GPU twins.

### Ambient probe for the map (G6d)

For a small static space with consistent lighting, orient the scan with
world axes and save the map. In **Scans → Map lighting**, choose **Bake
ambient for this map**. It samples the centre of the scan bounds and
creates one map-wide L1 ambient probe. Reload the map in the game to see
it. This estimate ignores occlusion. Keep the regular baker for multiple
rooms, directional variation across the map, shadow masks and lightmaps.

For MCP, read `lightbake_get`. If `bake.exists` is false, supply its exact
`bake.folder` as `bakeFolder` to `splat_light`, optionally with the probe
position in scan coordinates. For the garden the call is
`{"path":"scans/garden.aspl","at":[2.5,1,0],"bakeFolder":"maps/garden.bake"}`.
Omit `bakeFolder` for the original read-only query. Existing directories,
unsaved maps, mismatched paths, and baked-only lights are refused. Those
lights need the complete scene bake to keep their contributions.

`splatLightBake` in `SplatLightBake.h` packages the twelve coefficients as
a 1×1×1 indirect `bake::LightmapData`. The usual `saveLightmapData` writes
`probes.bin` and publishes `lightmap.json` last. GameClient's existing
`configureBakedLighting` reads these through `loadLightmapData`. The native
Studio regression checks this loader and evaluates the restored probe.
The serialization step alone is exempt under render.splat_light_bake.
The estimator keeps its existing CPU reference and GPU twin.

The [Mac game frames](evidence/scan-ambient-3310b087/) compare the garden
with and without the probe at 960×540. In the first pair, 593 pixels on the
soldier changed by more than two levels on at least one RGB channel.
Moving the soldier from (12, 8) to (9, 8) moved the effect to 571 pixels
in a separate region. The garden itself stayed unchanged. Mesh shadows
on the scan remain open. Static proxy loading remains a host decision.

## Timing the garden on Metal

Use the Mac test configuration with `-DAIVERSE_SPATIUM_METAL_GPU_TESTS=ON`.
From the repository root, point `BUILD_ROOT` to the configured build directory.

```sh
cmake --build "$BUILD_ROOT" --target aiverse_splat_gpu_metal
mkdir -p "$BUILD_ROOT/captures"
AIVERSE_SPLAT_GARDEN=demos/splat-scene/scans/garden.aspl \
AIVERSE_SPLAT_CAPTURE="$BUILD_ROOT/captures" \
"$BUILD_ROOT/aiverse_splat_gpu_metal"
```

The optional garden workload renders just the scan from a fixed camera at
960×540. Each frame includes preparation, command encoding, submission and
waiting for GPU completion. The fixture discards 10 warmup frames and reports
the median and 95th percentile of 60 wall-clock samples. Loading, upload,
readback and PNG encoding are outside the timer. The separate capture checks
GPU usage and coverage before writing `splat-garden.png`. Use the workload to
compare like builds and hardware. It does not measure game FPS or GPU time alone.

## Tests

The Metal fixture on Mac measured 50.52 dB for the GPU draw, 50.47 dB for
the quantised .aspl round trip and 51.34 dB for the depth probe. On the
200,000-splat proxy fixture every height and count matched the CPU. These
are offscreen comparisons. The separate [PULSE client measurements](evidence/splat-garden-pulse-mac-387a4d7c.log.txt)
matched 451 GPU samples per run after startup. On Mac arm64 at 960×540,
GPU p95 with the garden was 2.02 and 1.99 ms. Without the scan it was
0.50 and 0.59 ms. These measurements do not cover mobile hardware.

`splat_studio` exercises the native Scans tool group against a temporary copy
of the garden. The group exposes the seven scan actions used in the panel
and rules_list for entity types. Scans requests must target the open project.
The native preview returns image bytes and refuses file output. The MCP
preview still accepts an output path.


`splat_import` (label `SPLAT`): writes PLY (three encodings, SH degrees 0/1/3), `.splat`, SPZ
v2/v3 (gzip, stored blocks) and v4 (zstd raw blocks) with the reference encodings, decodes them
and compares within the quantisation of each format; checks truncated/hostile files, invalid
splat removal, SH truncation, and that axis conversion maps covariance to `M Σ M` and SH colour
seen along `d` to colour seen along `M d`.

`splat_project` checks the CPU reference against closed-form cases (isotropic splat radius and
conic, pinhole centre, back-to-front order, culling, anisotropy). `splat_gpu_vulkan`,
`splat_gpu_gles` and `splat_gpu_metal` run the GPU twin against it on 1, 257 and 70 001 splats from two
views (inside and outside the cloud, rotated and scaled entity); they also check the gather
bit for bit and render a 32 000-splat scan (sphere shell over a ground disc, SH degree 1) at 480x320
with the GPU path, the CPU path and with a depth plane in front, against `rasterizeSplatsCpu`
(lavapipe and llvmpipe: PSNR 46.7 dB, max byte difference 11, no pixel off by more than 32).
`splat_gpu_vulkan` also renders the scan through `Renderer3D` with an unlit box in front, in the
LDR and the HDR (PRISMA) pass, and checks that the box occludes the scan and the scan keeps its
colours around it. `AIVERSE_SPLAT_CAPTURE=<dir>` writes the frames as PNG.
G4 adds: projection parity in four views (inside, outside, sideways with chunks behind the camera,
far away with LOD) for the plain layout, the chunked layout with culling only and with LOD; LOD image
quality near and far against all splats; the scan rendered from an `.aspl` round trip (46.7 dB against
the original). `splat_import` round-trips `.aspl` (zstd and stored), checks quantisation bounds,
chunk spheres and refusal of truncated/foreign files; `splat_project` checks chunk order invariants and
conservative culling on the CPU.

G6 adds to `splat_gpu_vulkan` / `splat_gpu_gles`: depth from alpha (a blue quad behind the scan shows exactly
where splats wrote depth, against `splatAlphaDepthCpu`; with the cut off the quad covers every pixel) and proxy
parity on the 32 000-splat scan and a random 200 000-splat cloud (identical cells and tops on lavapipe and
llvmpipe), light probe parity at three points (identical); `splat_scene` checks proxy heights and the light probe
(one splat, a closed shell giving pi g) in closed form, floaters, opacity cut and the mesh; `splat_ops`
bakes the demo's proxy to OBJ.

G5 adds `splat_scene` (component archive round trip and schema, map document read/write and ten refusals,
scan -> entity transform, CPU preview colours) and `splat_ops` (MCP end to end on the demo: list skips mesh `.ply`,
info, convert, preview as base64 and file, place new and on an existing object keeping its other components, the
saved map, refusals).

```sh
ninja -C "$BUILD_ROOT" aiverse_splat_import_tests aiverse_splat_project_tests aiverse_splat_gpu_vulkan
"$BUILD_ROOT/aiverse_splat_import_tests" && "$BUILD_ROOT/aiverse_splat_project_tests" && "$BUILD_ROOT/aiverse_splat_gpu_vulkan"
```
