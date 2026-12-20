---
name: aiverse-modeling
description: Author AIVERSE models and animations without external DCC tools - modeling documents (primitives, lathe, mesh edits, LOD, export to GLB), parametric generators with seeded variants (buildings, rooms, stairs, fences, trees, bushes, rocks), rigs with auto weights, generated animations - through MCP and the «Моделирование / Создание анимации» windows.
---

# Model and animation authoring

Use when a game needs simple models or motions made inside the engine. Importing existing assets is
`skills/visuals/aiverse-assets-import`; materials and look `skills/visuals/aiverse-look`.

Authority: `docs/modeling.md`. Library: `AIVERSE::lib_modeling` (`libraries/modeling`, header `<aiverselib/modeling/Modeling.h>`). Game builds consume ordinary GLB models and
`view.animationGraph`; authoring data never becomes simulation state.

For fur on an opaque rigid mesh, inspect `modeling_catalog.fur` and the UVs first. Read the
document with `modeling_get`, put the full node including `fur` through revision-checked
`modeling_edit`, and compare `tufts:0` with sparse tufts using `modeling_build` and
`modeling_export`. Start from `examples/modeling/fur.json` or `examples/modeling/fur-ball.json`.
Compare `examples/modeling/fur-bear.json` with `examples/modeling/fur-bear-pc.json` for PC LOD0.
If long blades sparkle try `softness:0.9` (0–1, default 0). Check native output before
trying the optional PRISMA preview in `docs/modeling.md`. For larger locks try
`clump:0.8` on long blades and reduce repeats across growth. Try `occlusion:0.7` (0–1, default 0)
to shade gaps in the baked long coat. Share this setting across patches. To lift
longer blades above the surface, try `guard:0.3` (0–1, default 0). Reduce it if
the silhouette looks spiky. The short style ignores guard. For a full-detail long coat try
`lockWidth:0.004` in metres (0 to length, default 0). This groups some of
the fine hairs into bent strips beyond the mid LOD prefix. Compare with
zero on the same patch under grazing light. For longer, fuller groups
set `splitTips:true` with positive `lockWidth`. Each curved lock then
has three ends and costs four more LOD0 triangles at the same vertex
count. Check `modeling_build.fur` and both lower LODs. Reduce width if the tips
look like spikes. Inspect the result
with side lighting and without tufts. For real sun shadows inspect the rigid GLB with
`--shadows high --detail-shadows` in ModelView. Try `fur.shadowDiffusion:0.003`
(metres, 0–1, default 0) to soften the received shadow without changing
the geometry or the shared maps. Check both sides using `--sun-dir x,y,z`. Use a single
`exposure` (−2 to 2 EV, default 0) across the coat to preserve tile sharing and
paint the lighter muzzle in vertex colour. Check the vertex colors, normals
and UVs across region boundaries. Use signed fade to darken one end of the growth span.
Use `modeling_undo` or `modeling_redo` with the latest revision to compare changes.
Align flow with the groom, vary length with signed taper and use relief 0 for a single color map.
Check silhouette and LODs in the runtime. Never infer Android speed from a desktop capture.

1. Documents: `modeling_create`, `modeling_list`, `modeling_get`, `modeling_edit`, `modeling_duplicate`,
   `modeling_apply`, `modeling_build`, `modeling_lod`, `modeling_export`; node graphs `modeling_graph_import`,
   `modeling_graph_set`, `modeling_graph_publish`; catalog `modeling_catalog`; Lua `modeling_script`; live on a paused
   game `modeling_live_packet` -> `livepatch_propose`; viewport `modeling_pick` (face under x,y of the preview, with
   a ready `extrude` selection) and `modeling_gizmo` (move/rotate/scale a node by a drag); checks `modeling_describe`; CPU renders and picture comparison `modeling_view`, picture silhouettes
   `modeling_reference`, text/SVG checks `modeling_outline`;
   physics `modeling_collision` (Box3D bodies) and `modeling_fracture` (Voronoi pieces + bonds for FRACTURE) and `destruction_bake` (a SHATTER destruction asset), checked with `destruction_inspect` and `destruction_preview` (headless SHATTER run: shots, chunk states, split pieces, debris).
   Texture baking: give a visible, unwrapped node `"bake":{"source":"<detailed node>","maps":["normal","occlusion"],
   "lods":true,"wear":"paintedMetal"}` (or call `modeling_texture_bake` with node + bake, thumbnails, save) to bake
   normals, occlusion, curvature and wear (edges, dirt, chips) from a detailed construction node onto a simple node
   and its LODs; check `hitRatio` (raise `distance` if low). Example `examples/modeling/texture-bake.json`.
   Curves (M9): profiles/paths may be `{type: catmullRom|bezier|circle|rect|polyline, ...}`; `sweep` (twist, scale,
   up, closed paths), `loft` (sections at/rotate/scale), partial `lathe` (angle, caps); `modeling_curve` samples one.
   Examples: examples/modeling/scripts/vase.lua, bottle.lua, hook.lua.
   Edges (M10): modifiers `bevelEdges {amount, segments}` / `fillet` (round sharp edges of any closed mesh),
   `symmetrize {axis, keep}`, `reflect`; `modeling_mirror` (mirrored node), `modeling_snap` (vertex/edge/face/grid),
   `modeling_place` (drop a node onto another's surface), gizmo `snap {move, angle, scale}`; instance pattern
   `{kind: "curve", curve, count}`; curve `offset`; Lua `place`, `mirror`, `euler`, `axisAngle`, `lookAt`, `qmul`.
   Joints (4.1.0): node key `joint {type: hinge|slider|ball|fixed, axis, pivot, limits, value, physics}` (hinge degrees,
   slider metres; value may be a parameter); `modeling_joints`, `modeling_joint_set` (pivotWorld from a pick),
   `modeling_joint_pose`, `modeling_joint_clip` (clip channels `path: "joint"`), `modeling_joint_sweep` (where a lid or
   door hits the rest of the model), `modeling_joint_physics` (Box3D World bodies + joints). See "Moving parts and joints".
   Sculpt `modeling_sculpt` (push/pull/smooth/flatten/mask strokes with symmetry, one revision per stroke; see
   "Sculpting" in the doc). Remesh low-poly nodes before sculpting; undo is `modeling_undo`.
2. Rigs and motion: `rig_edit`, `rig_auto_weights`, `animation_generate`, `animation_edit`, `animation_sample`,
   `animation_bake`; graphs `animation_graph_set` / `animation_graph_validate`.
3. Standalone: `aiverse_modeling <project-dir> [engine-dir]` reads JSON lines.
4. Check: `aiverse_modeling_tests`, `aiverse_animation_tests`, `tests/modeling/mcp_preview.py`, screenshots.

Limits (from the doc): self-intersecting profiles are not supported; Euler joint limits are unsuitable for
unrestricted rotations.

Workflow recipe over existing tools and MCP operations; no runtime library.

For editable solid models, start with `examples/modeling/volume-csg.json`. In Studio use **Add volume CSG part**, Geometry dependencies and **Volume CSG**. Wire earlier fields into Boolean or noise inputs. For a density source, call `modeling_volume_texture_import` with a project-relative SPVT path and frame. Merge its returned texels into an existing densityTexture field. Save the source with `modeling_edit` and pass its returned revision to `modeling_export`. See the field and sampling limits in `docs/modeling.md`.

Volume fields (4.1.0): prefer exact primitives (`roundedBox`, `capsule`, `torus`, `cone`, `plane`) and smooth booleans
(`smoothUnion`/`smoothSubtract`/`smoothIntersect` with blend radius `k`) for organic joins; `shell` hollows, `offset`
inflates, `mesh` turns any closed geometry into a field. Per-primitive frames: `rotation`, `mirror`, `repeat`, `twist`,
`bend`. Resolution goes to 512 (sparse bricks); keep non-exact fields (ellipsoid, mesh, repeat, twist, bend) moderate.
Mesh modifiers after any geometry: `weld`, `smooth` (Taubin, keeps size), `displace` (noise along normals), `solidify`
(thickness for open sheets), `decimate` (ratio), `remesh` (even closed surface). Limits and parameters: `docs/modeling.md`.
For repeated or assembled objects use parts: `modeling_catalog` lists built-in parts (panel, pipe, bolt, wheel, column,
stairs); add your own under `parts` and place nodes with `instance` (`part`, `parameters` that may bind document
parameters, `material`, `pattern` linear/radial). Reuse meshes with geometry `ref`, fold many boolean operands with
`operands`, and shape faces with `extrude` + `select` (normal cone or box; scale < 1 with distance 0 insets).
Finish surfaces with `unwrap` (seam-aware UV atlas), material `preset`s (listed by `modeling_catalog`), part material
slots via instance `materials`, and a document `lod` chain (`levels` with decreasing `maxPixels`).
Generators (4.1.0): for buildings, rooms, stairs, fences, trees, bushes and rocks call `modeling_generators` for
kinds, styles and parameter ranges, `modeling_variants {kind, parameters, seed, count}` to compare seeds by size, then
`modeling_generate {kind, parameters, seed, name}` to save one, or place several in one document with generator nodes
(`{"id":..,"generator":{"kind":..,"seed":..,"parameters":{..}}}`; Lua `generator{}`). Leave parameters out to let the
seed vary them; give the ones the description fixes (height, floors, style). Same seed = same object. Examples:
`examples/modeling/generators/*.lua`. Check the result with `modeling_describe`.
## Capture an imported model

Run `aiverse_modelview --headless-capture cpu model.obj preview.png` to render a 512 × 512 bind-pose thumbnail with base color, vertex colors and the base texture. Windows builds also accept `d3d9`, `d3d11` and `d3d11-warp`. The command writes the PNG at the supplied path. See `docs/cpu-renderer.md` and `docs/direct3d.md` for backend limits.

## Forma-Pipe import

For a trusted Forma-Pipe script, run `python3 tools/models/forma.py examples/modeling/stand.forma <project> --forma <forma-cli> --modeling <aiverse_modeling>`.
Read `modeling_get {name:"stand"}`, check the material bindings in Studio Geometry dependencies and inspect the exported GLB.
Keep the Pipe file. Reimport with `--replace-revision N` only to replace the entire source at its current revision.
See `docs/modeling.md` for the pinned external tool, mesh and PBR limits, and recovery.

## Optional Medical SDK

Check the native modeling tool list for medical_viewer_preview and anatomy_atlas_preview
before opening SDK panels. If absent, use the separate trusted package described in
https://github.com/chromealex/AIVERSE-SDK-Medical/blob/main/docs/medical-sdk-plugin.md and restart the host. Never load a project-local binary.
Generic modeling, timeline and time-series APIs remain available without the plugin.

## 3D Inspector

In Model source graph choose **Create inspector demo**, select Slide and play the sweep.
Use `modeling_inspector_preview` with a source document or name, clip and time. Read the
posed dimensions, marks and section geometry. Persist only document.inspector through
revision-checked modeling_edit, never the sampled triangles. See docs/model-inspector.md
and apps/studio-web/src/graphs/inspectorDemo.json. Run model_inspector and model_inspector_mcp.

## Calibrated volumes

Read https://github.com/chromealex/AIVERSE-SDK-Medical/blob/main/docs/medical-viewer.md, docs/volume-fields.md and https://github.com/chromealex/AIVERSE-SDK-Medical/blob/main/docs/medical-import.md.
Open Modeling → Graph → Medical Viewer or use medical_viewer_preview in an
open project. Start with the synthetic phantom and a shared LPS cursor.
Use reviewed local inputs only. Keep the coverage mask with a difference map.
Inspect proposed masks and residuals before accepting edits. Preserve the
applied JSON and verify its fingerprint on reopen. Never infer anonymization
of pixel content from stripped headers. After development run volume_blocks,
volume_renderer, medical_import, volume_segmentation, volume_registration,
volume_comparison and medical_viewer_mcp plus the Studio host workflow.

## Anatomy Atlas

In Modeling → Graph open Anatomy Atlas with a native project. Use
`anatomy_atlas_preview` with `compact:true` for measurements or `render:false`
for the index and lesson only. Return the previous document unchanged except
for the desired edits. Search by query in Russian or English. Stable IDs
survive LOD, layer hiding and isolation. Use model:true to inspect the
VIVID-proportioned MotionWeave graph. Replay the events with ms, keep the
whole document to resume. Submit the selected ID through submit, confirm
the returned lesson stage and score. Use surfaces=true for the offline BodyParts3D
pack. Read https://github.com/chromealex/AIVERSE-SDK-Medical/blob/main/tools/modeling/assets/NOTICE.md for attribution. Isolate at lod=0
for detailed measurements. The training reference includes schematic guides. A synthetic XR ray check cannot establish headset readiness.
See https://github.com/chromealex/AIVERSE-SDK-Medical/blob/main/docs/anatomy-atlas.md.

## Rehab Lab (optional Medical SDK 1.2)

Open Modeling → Graph → Rehab Lab or call anatomy_atlas_preview with rehab:{}. Replay the returned workbook with rehab:{workbook}. Use phase for duration-normalized comparison or elapsed for original timing. Review missing samples, angle and COM estimates separately from instrument channels. Keep exercise bounds supplied by the author. A stop is terminal for this run. Export only de-identified local workbooks. See https://github.com/chromealex/AIVERSE-SDK-Medical/blob/main/docs/medical-rehab.md and https://github.com/chromealex/AIVERSE-SDK-Medical/blob/main/tests/modeling/medical_motion.cpp.

## Virtual Patient (optional Medical SDK 1.4)

Open Modeling → Graph → Virtual Patient. Use anatomy_atlas_preview with patient:{} for a fictional case. Return patient.document with choose or fork. Use ticks and checkpoint to resume PULSE. NEURON references atlas structures. Use Character for VIVID project presets. Optional case.character references a local look by name with optional guid, look and face. Interview starts with a still. Show 3D patient uses the native VIVID viewport for a case saved with a compatible model. The talk cycle is approximate. Recompute scores from branches. Export only de-identified cases with permitted voice data. See https://github.com/chromealex/AIVERSE-SDK-Medical/blob/main/docs/medical-patient.md.

## Soft Body Lab (optional Medical SDK 1.3)

In Modeling → Graph open Soft Body Lab or request anatomy_atlas_preview with softBody:{}. Replay softBody.document, compareGpu on Metal, or supply anonymized packets. Use capture only on explicit request. Smartgloves track motion only. Never treat simulator channels as measured forces. See https://github.com/chromealex/AIVERSE-SDK-Medical/blob/main/docs/medical-soft-body.md.

## Motion Lab (optional Medical SDK 1.1)

In Modeling → Graph choose Motion Lab. Call anatomy_atlas_preview with motion:{} for a virtual session. Replay the returned session in motion.session. Set motion.render=false to omit avatar matrices, motion.exportSeries=true for AITS1 instrument channels. Only consume de-identified recordings. Inspect offsetUs, residualUs, missing joints and channel quality. Never substitute zero for an absent force or infer clinical loads. Save raw streams and settings together. See https://github.com/chromealex/AIVERSE-SDK-Medical/blob/main/docs/medical-motion.md and https://github.com/chromealex/AIVERSE-SDK-Medical/blob/main/tests/modeling/medical_motion.cpp.

## Hospital Lab (optional Medical SDK 1.5)

Use Modeling → Graph → Hospital Lab or anatomy_atlas_preview with hospital:{}. Reuse the returned document with action route, flow, compare (repeats) or capture (tick). The first three return projections of stable room IDs and synthetic arrival journals. Capture returns files as Base64 and metadata with COCO annotations. Check the source tick, viewProjectionRowMajor, ID image and depth before using joint visibility. Use synthetic examples only. Planning widths, scheduled transit, sampled tracks and VIVID reference figures are illustrative. See https://github.com/chromealex/AIVERSE-SDK-Medical/blob/main/docs/medical-hospital.md.
For many similar nodes write a Lua script with `modeling_script` (`node`, `material`, `part`, `instance`, `parameter`,
`set`, loops and math; sandboxed). To show a change on a paused game, call `modeling_live_packet {name, target:
"model:TYPE"}` (optionally with `parameters`) and pass its `kind`, `target`, `payload_base64` to `livepatch_propose`;
save the accepted values with `modeling_edit`.
In Studio the Modeling panel's Workbench does the same by hand (preview picking and gizmos through InputFlow,
extrude face, parameters, parts, Lua).
To make a model from a text description follow `references/text-to-model.md` (plan sizes, Lua script,
`modeling_describe` + previews, fix loop) and start from the closest script in `examples/modeling/scripts/`.
To make a model from a photo, drawing or sketch follow `references/image-to-model.md`: `modeling_reference`
(silhouette, proportions, ready `lathe`/`outline` geometry), build as usual, then `modeling_view` from the picture's view
with the picture (IoU, hints in metres, overlay) and fix until it matches. 3D text and logos are geometry kinds
`text` (TTF/OTF, built-in Inter), `svg` and `outline` with chamfer or round bevel: `references/text-and-logos.md`,
check a spec with `modeling_outline`.
To share finished models as a catalog asset pack follow `references/asset-packs.md`: `modeling_pack_save`,
`modeling_pack_export`, then `modeling_pack_publish` without `confirm`, show the summary to the user and publish
with the returned token only after the user agrees.

For a separately authorized external FLiTo export, see docs/asset-licenses.md and tools/models/flito_import.py. For PLY and SPZ supply the trusted engine splatconv using --splatconv to check every scan before registration. Verify the project ledger with asset_license_check and the imported model or scan with the existing viewer. No bundled inference or weight download.
