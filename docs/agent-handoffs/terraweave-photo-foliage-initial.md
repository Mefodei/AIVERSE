# TerraWeave photo foliage delivery record

Branch `feature/aiv510_photo_foliage` starts at `25a0faacfc5449aeab361aedf61a7bbc0989a699`.
Roadmap `terraweave/terraweave-photo-foliage` targets 5.1.0. No changes to the next release or tags.
[Workflow reference](https://shazoo.ru/2026/12/15/195655/entuziast-s-pomoshhiu-gpt-63-astra-sozdal-plagin-dlia-unity-kotoryi-prevrashhaet-odno-foto-rasteniia-v-gotovuiu-rastitelnost-dlia-igr).

## Scope and acceptance

1. Offline import. The existing Arbor and meadow exporter builds procedural species from presets.
   It lacks a photo input. Extend it to bake one upright isolated plant into a portable glTF
   prototype with a ground pivot, UVs, cutout, normals, descending geometry budgets and a
   WindRig sidecar. Verify reload, image bounds, empty masks and overwrite refusal.
2. Part authoring. Preview and correct a difficult matte, separate leaves and petals, add
   volumetric buds and per-part wind and transmission. Compare close, medium and far views
   under backlight and wind. Keep cloud services optional with explicit consent before upload.
3. Studio and MCP. Reuse the same native bake and project asset paths for import, inspection
   and a reusable palette. Reopen in another project without the source photo. Extend the
   existing InputFlow vegetation brush and terrain_scatter for weighted species, density per
   square metre, spacing, scale, yaw, tilt, slope and altitude. Test undo, redo, save and
   reopen, with explicit surface support checks and no duplicate world state.
4. Verify platform, memory and frame budgets, real captures, demo and merged-tree Mac gate.

The bake uses existing glTF, material, LOD and wind consumers. It has no dependency on the
meadow generator or terrain editor manifest. Neither runtime simulation nor saves change.
Planning only. Native tests NOT RUN. Next implement the offline path in tools/terrain.

## Mask review and export size

Reuse silhouette extraction for an offline transparent PNG preview. Allow the artist to
correct alpha externally and reimport it explicitly. Cap output textures after mesh
creation. Compare ground pivot, UVs, LODs, wind and model size across resolutions.

## Studio integration

Use native Workspace operations for mask preview and creation from content images.
Publish immutable packs and insert a type through the project rules history. Verify
rejection of stale previews, unsafe paths and duplicates, mixed terrain placement,
undo, redo and reopening. Reuse the Scene Vegetation brush and project asset index.

For a single upright bloom, allow an artist-defined split as a percentage of the cropped
height. Fit a separate rounded flower head to horizontal mask spans, preserve the lower
stem/leaf cutout, and verify three decreasing budgets and independent wind and transmission.
Keep the unsplit mode as the default for foliage, branched flowers and grass.

Metal review found background holes on the rounded head. Use an opaque material on
the closed shell, preserve the lower cutout and verify the resulting image on the
same map with calm and moving wind.
