# Close-up walls: piers, corners, window reveals and broken masonry

For first-person scenes where a wall is seen from arm's length. Structure comes from
[building generation](../skills/world/aiverse-building-gen/SKILL.md), surface relief from
[MACRO](../skills/visuals/aiverse-macro/SKILL.md), materials from the material library ([models.md](models.md)).
This page joins them in two worked examples. Issue #479.

## The layers of a wall

| Layer | What it is | Owner | Rules |
|---|---|---|---|
| Structure | axis-aligned boxes: collision, navigation, the lighting bake proxy | `engine/toolkit/BuildingGen.h`, the owner's collision | never changes when the visible surface is detailed; openings keep their clearance |
| Visible shell | the mesh the camera sees: faces, reveals, sills, bevels, broken edges | a model (glTF) or in-engine modeling | sits **on** the structure faces, never overlapping them; one closed backing so no light passes through |
| Material | base colour, normal, roughness/metallic, occlusion | `materials.json` (`material_set`) | metric UVs; colour maps sRGB, data maps linear |
| Relief | mortar depth, chips and pits at millimetre to centimetre scale | MACRO surface graph on the material | metric tile; normal and height from one height field |

Keep the structural boxes simple and stable: change only the visible shell when the look changes, then re-verify the
opening against the structure (step 6 of each example).

## Material bindings

| Map | Material key | Colour space | Notes |
|---|---|---|---|
| Base colour | `texture` (or the glTF base colour texture), `color` factor | sRGB texture, linear factor | KTX2: `*_SRGB` formats |
| Normal | `normalMap`, `normalScale` | linear | tangent space; KTX2 `*_UNORM` |
| Roughness / metallic | `metallicRoughnessMap` (G roughness, B metallic), `roughness` / `metallic` factors | linear | glTF packing |
| Ambient occlusion | `occlusionMap` (R), `occlusionStrength` | linear | used on the high material tier |
| Height / relief | MACRO: `texture_graph_material_variant {..., "macroSurface": true}` writes the physical height map and the matching normal | linear, metres | `tileMetres` and `maxDisplacementMetres` are physical; read them back with `material_get` |
| Tiling | `uvScale`, `uvOffset` | — | prefer metric UVs on the mesh over per-material tiling when corners must line up |

Source of truth: the material table in [models.md](models.md#materials) and the MACRO metric table in
[macro.md](macro.md).

## When normal maps are enough

- **Normal map only**: walls seen from 2 m and beyond, or at angles above ~30° from grazing. Cheapest; every backend.
- **MACRO relief**: arm's length and grazing light (mortar joints, fissures, pits). Check eligibility with
  `macro_surface_validate`: `surfaceRay` evaluates the graph directly where the renderer supports it; `bakedOnly`
  (with a reason) uses the baked height map. The direct SurfaceRay route is opt-in and Metal/Vulkan only; WebGL2
  uses the baked fallback.
- **Geometry**: anything that changes the **silhouette** — a corner seen edge-on, a sill projecting from the wall, a
  broken edge. Relief does not change silhouettes on WebGL2. Model a bevel or the actual displaced edge, with a closed
  backing behind it.

Budget detail by distance: relief and small bevels only where the player can stand within a few metres; distant
faces keep the normal map. Decals (stains, posters) go on top of the final shell, offset along the normal, and never
bridge a seam between two meshes.

## Example 1 — brick window pier with a sill and a corner

A pier 0.9 m wide between two windows, with an outside corner at one end and a stone sill under each window.

1. **Structure.** Keep the building-gen boxes (wall, window opening). Do not cut the reveal into the collision box.
2. **Metric layout.** Pick the brick module first: for example 215 × 65 mm bricks with 10 mm joints, a 75 mm course.
   Set the shell height and every sill and lintel to whole courses, so courses meet the openings at a joint.
3. **One UV strip around the corner.** Unwrap the outside face, the corner and the return into the window reveal as
   one continuous strip with the same texel density (UV metres = world metres × one scale), so a course continues
   round the 90° turn without a jump. Put the UV seam inside the reveal, at the back, where it is out of sight.
   Check tangent orientation on both faces: the normal map's "up" must be +V on every face of the strip.
4. **Mortar depth.** Model the joints as shallow recesses only where the camera reaches arm's length; elsewhere let
   MACRO `macro_brick` (per-brick face detail) plus a separate wall-scale mortar layer carry it. A displacement
   pass must keep a **closed backing** behind the joints, or light leaks through them.
5. **Corner and sill.** Bevel the corner bricks (2–5 mm) and vary the bevel per brick for wear; give the sill its
   own material and a drip edge that overhangs the wall face by a few centimetres.
6. **Check.** Same camera poses, before and after:
   - from both sides at arm's length, under grazing sun and under strong backlight;
   - from across the room;
   - with the normal map only and with relief, at the same pose.

   Look for courses that jump at the corner, missing mortar depth, light through joints (pinholes), floating paint
   or decals, and collision around the opening that changed.

## Example 2 — partially collapsed brick wall

A breach in a 2-brick-thick wall: the top courses are gone over 1.5 m, with broken bricks at the edge.

1. **Outline on the course grid.** Draw the fracture outline in whole courses: every horizontal step of the edge is a
   multiple of the course height, every vertical step lands at a head joint. An outline that ignores the courses
   looks like a comb of identical boxes.
2. **Stagger through the thickness.** The front and back skins break at different courses, and chipped edges vary
   in depth, so the cross-section is not a flat cut.
3. **Join the faces.** The front face, the back face and the exposed cross-section share boundary vertices (no
   T-junctions, no gaps). Give the cross-section a separate rough material for broken brick and mortar; do not
   project the face texture onto exposed brick ends.
4. **UVs along the broken edge.** Measure UV distance along the edge (U follows the edge length in metres) so
   horizontal ledges do not stretch the texture into stripes.
5. **Structure and bake.** Keep a simpler structural proxy (a box per remaining wall part) for collision and the
   lighting bake, and rebake after the silhouette changes; `lightbake_bake` skips the bake when nothing it uses changed.
6. **Check** both sides, in backlight, at arm's length and from across the room: repeating teeth, holes, stretched
   textures, visible seams, and the opening against the structural proxy.

## Acceptance

Captures of both examples (normal map vs relief at the same pose, grazing sun and backlight, near and far) belong
under `docs/evidence/` when this guide gains its sample scene; until then follow the check lists above on your own
scene and keep the before/after captures with your project.
