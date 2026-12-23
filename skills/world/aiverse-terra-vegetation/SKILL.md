---
name: aiverse-terra-vegetation
description: Build AIVERSE trees, grass, rocks and forest scenes through native TerraWeave Arbor/Flora and shared PBR/LOD APIs; diagnose sparse cover, repeated silhouettes and disconnected foliage before writing custom vegetation.
packages: vegetation-pbr, terrain-pbr
---

# Native Terra vegetation

Use with `skills/workflow/aiverse-terra-first/SKILL.md`. Determine whether the visible
asset came from Terra or a scene-local placeholder before changing parameters.

## Plant from one photo

For an upright isolated plant, use the desktop tool `aiverse_terraweave_vegetation --photo plant.png --out new-plant --height-cm 70`.
An alpha PNG or plain-background JPEG/PNG needs no external PBR pack or service.
For mask review add `--mode preview` and inspect the resulting `preview.png`. After
editing alpha, bake that PNG into a fresh directory with `--mask alpha`. Use
`--texture-size 512` for a smaller pack and check the stem at the intended distance.
Keep the GLB and its WindRig sidecar together. Read the mask notes in `catalog.json`,
inspect root placement and test the three tiers. This bakes crossed cards with
estimated detail normals. For one flower over a stem, set `--bloom-percent` to the
cropped upper percentage to fit a rounded head with its own wind node and material.
In Studio use Terrain → Vegetation → Plant from photo. Preview a content image or
a complete copied plant.glb pack and add a new type. For MCP pass the revision from
`terraweave_photo_preview` to `terraweave_photo_import` with the same source and
mask settings. Verify with `rules_get` and use `terrain_scatter` on flat maps.
Repeating a type weights the mix within the 32-slot limit. Project history changes
the palette, map history changes strokes. Keep the pack available for Redo. See [vegetation authoring](../../../docs/terrain/vegetation-authoring.md).
Run CTest `terraweave_photo_foliage` for the CPU import and reload path.

## Grown trees and grass tufts

For trees seen from near to far prefer grown forms: `setGrownForm(profile, "oak")` with `crownRadiusCm`
(`engine/world/TerraWeaveArborGrownTree.h`), then the usual ArborForestAdapter or ForestScene. Crowns grow towards
light, leaves need no texture package, winter wood and lit far cards come with it. Register three or more seeds a
species. Leaves are near grey: always set `CanopyPhenology` to the leaf colour (linear, divided by the mean albedo
0.62). For GLB files, close-ups and geometric grass use the tool `aiverse_terraweave_plants`.
Read [Terra plants](../../../docs/terrain/terra-plants.md). CTest `terraweave_grown_plants`.

## Trees

Reuse `engine/world/TerraWeaveArbor.h`, `engine/world/TerraWeaveArborMesh.h` and
`engine/render/TerraWeaveModelAdapter.h`. Cache bounded shared prototypes with varied
seeds/profile dimensions; do not generate a unique mesh for every instance or frame.

For the supplied 2x2 conifer spray atlas, opt into ArborMeshSettings naturalConifer
and choose sprayPairs (1..12). It places sprays along curved structural branches,
with stem ends toward their owner. Use doubleSidedLeaves=false with a double-sided
alpha-masked material to avoid duplicated back-face triangles. Supply shared bark
and foliage PBR maps; the adapter's opaque fallback is not finished foliage.

The whole-model adapter preserves the High skeleton through all three natural-conifer
LOD tiers, reducing tube/spray detail. The per-branch adapter retains its existing
independent branch LOD. Neither is proof of visually seamless transitions. Existing
phenology, age and ecology owners remain authoritative; cosmetic mesh changes must
not silently rewrite seeded skeleton/save state. Ten parameterized botanical recipes are now available in
engine/world/TerraWeaveTreePresets.h and the exporter --catalog botanical. Read
docs/terrain/vegetation-authoring.md for age/winter and shared PBR families.
Recipes and leafless winter are implemented; seasonal snow coating, final art
acceptance and smooth root/branch junction welding remain unfinished.
For live ForestScene register the unscaled profile and let existing instance
age/ecology size it once; offline treeProfileAtAge is for exports only.
Larch has explicit Deciduous canopy habit despite its conifer crown shape.

Thin foliage: ordinary model alpha-test PNGs use shared coverage-preserving mip
upload (docs/terrain/alpha-coverage-mips.md). Diagnose texture minification as well
as geometry LOD; adding triangles alone does not recover discarded needle alpha.
Preserve authored compressed mips/nearest. Dynamic texture atlases must opt out
before upload; do not patch only level0 of manual coverage chains.

Natural broadleaf limbs: `botanicalArborMeshSettings` now sets
`limbCurvaturePermille` (oak/maple/willow 850, birch 600, poplar 350) and 6+ curve
rings: seeded kinks at every ~1.1 m growth node, a gravitropic belly with an
upturned tip, kinked twigs and a gently wandering trunk inside the crown. It is a
presentation curve over the unchanged integer skeleton; children, sprays, wind
pivots and colliders all sample the same curve. 0 keeps the legacy chord.

Continuous life of one hero tree (preferred for anything that animates age):
`planArborLife(preset.profile, seed)` uses the MATURE skeleton as the one topology for
the whole life; `arborLifeStateAt(preset, env)` -> `arborGrowthView(plan, state)` gives
each branch's visible fraction of its mature curve (born when the parent tip passes,
extends, thickens, sheds from the tip, snaps; most scaffold limbs stay as stubs, the
trunk top breaks), leaf scale/colour (turn and drop one by one) and bark tints
(young olive, brown, dead silver-grey, moss; materials x `kArbor*TintHeadroom`).
`buildArborGrowthMesh` has an identical layout for every state, so
`engine/render/TerraWeaveArborLifeModel.h` (`makeArborLifeKeys`, `blendArborLifeKeys`,
`ArborLifeResident`: one dynamic VB) blends keys per frame with no popping;
`arborBarkSurface` gives normal/roughness per age; `treeLimbCapsules(view, ...)`
gives colliders of the current pose. Broadleaf (naturalBroadleaf) only.

Discrete stage recipes (offline stills): `treeProfileAtGrowth(preset, env, seed)`
(monotonic height, fewer limbs and orders while young), `treeCanopyAtGrowth`,
`treeDeadwoodAtAge` -> `ArborMeshSettings::deadwoodPermille` (`senescentTree`:
twigs shed, limbs break into stubs, trunk snaps into a snag; branch indices stay
stable). Live forests keep ForestEcology/setDeadTrees; do not apply both.
Walkable trees: `TerraWeaveTreeLimbColliders.h` capsules along the visible trunk
and limbs, `makeTreeLimbBox3DBody` for Box3D (forests keep one trunk capsule).
Reference host: `apps/renderbench/WalkTree.h` (museum walk bar).

## Grass

Use `engine/render/TerraWeaveGrassRender.h` over existing aggregate GrassPatch state.
Choose patch area AND maxBladesPerPatch: a cap of 1024 over a large field is sparse,
regardless of the logical population. bladeSegments (1..4), bladeHeightCm (4..150)
and bladeHalfWidthCm (1..12) control bounded bent ribbons. Density must be evaluated
per square metre and visually at the gameplay camera. Include bare paths and varied
patch coverage rather than a uniform carpet. Use makeGrassPatchLodModel for resident/exported chains: it preserves tuft centres,
reduces blades within each tuft and compensates width, rather than re-scattering
all roots at each level. Exporter patch fields can tune bladeHeightCm,
bladeHalfWidthCm, bladesPerTuft, tuftRadiusCm and heightVariationPermille.
No per-blade ECS entities or draw calls.

Natural meadows: set GrassRenderQuality::meadow (empty = legacy, byte-identical).
Author JSON "meadow" (preset meadow|lushMeadow|dryMeadow|pasture|lawn|steppe|
wetland|legacy, or species/clumps/field objects) in the exporter ground snapshot,
per patch, or the map block "grass": {"meadow": ...}; parse with
parseGrassMeadow. Species presets: meadowFine, broadBlade, tallDry (panicles),
timothy (spikes), lawn, clover, wildflower, sedge. Clumps and fields are
world-anchored (no per-patch tiling); budgets via meadowGrassQuality(GrassTier)
and grassTriangleBudget. Author a map through terraweave_meadow_set with either preset or config; terraweave_meadow_get reads it back. Both operations are in the Studio Terrain panel. Read docs/terrain/grass-meadow.md before tuning.

Use the optional GrassPlacementFilter in CPU generation for water/road exclusions;
the live GrassPatchRenderer still requires the host to supply suitable patch state.
Do not claim the offline mask was installed into native streaming. Regenerate only
affected patches after terrain/coverage changes, with the owning RHI lifecycle.

## Tree collisions and streaming

Trunk colliders: `engine/world/TerraWeaveTreeColliders.h` (SpatialWorld AABBs per streamed tile,
Box3D capsules in `TerraWeaveTreeCollidersBox3D.h`, nav footprints) from resident ForestScene trees and
the species Arbor skeleton — do not hand-place collider entities per tree. Pinned terrain/grass/
collision tiles come from `TerraWeaveStreamingPlanner` (`engine/world/TerraWeaveStreaming.h`,
`publishNativeTerraWeaveFrameAuto`). Exported tree entities have no LOD/impostor chain in the editor
path (docs/terrain/qa-2026-11-22-terra-next.md): prefer the live ForestScene for large forests.

Studio flat Scene preview retains overlapping scatter tiles and publishes trunk bounds from the same
masked placements into an isolated SpatialWorld. The nature showcase reports forestTiles, forestTrunks
and forestTrunkInSight (eye to orbit target). These bounds are for editor queries only. Game hosts must
pin simulation tiles independently of the camera.

## Rocks and offline export

Use `engine/world/TerraWeaveRocks.h`, `engine/render/TerraWeaveRockModel.h` and
`docs/terrain/rocks.md`. Reuse native scatter/height support, seeded variants and LOD.

Host tool aiverse_terraweave_vegetation exports the SAME native Arbor/grass models;
see `docs/terrain/vegetation-authoring.md` for arguments and the bounded ground-grid
schema. aiverse_terraweave_rocks exports native rocks. Both refuse existing output
directories. Keep PBR maps external and shared once per pack; preserve glTF rtsLods.
The grass fallback is a dielectric rough PBR material, not a textured blade atlas.

## Verify

Run the relevant TerraWeave model/arbor/rocks tests and build the exporter. Inspect
actual native close/mid/far images, alpha silhouettes, grounding and material scale.
Report tested backend and triangle/instance counts without claiming GPU speedups.
Keep renderer-owned LOD, bounded CPU generation and per-stage handoffs.

Runtime library: none. Workflow over existing native TerraWeave APIs and host tools.


For close native bark, prefer the opt-in `*_bark_projected` materials
from `materials/vegetation/bark_projection`, assigned ONLY to TerraWeave Bark.
The PBR libraries are catalog packages, not engine files: install them with
`python3 tools/pkg/aiverse_pkg.py skill aiverse-terra-vegetation --project <project>`
(or `add vegetation-pbr` / `add terrain-pbr`); bake sources: `fetch vegetation-pbr-sources`.
Read vegetation-authoring.md before installation; merge both material libraries.
They share family textures across prototypes; do not bake a huge unique atlas
for every tree by default. Graph92nodes/sixsamples, rigid Metal High/Low/yaw/macro
verified, mobile performance/animated poses not established. Botanical exporter
now enables continuous seeded basal root skin; conditional erosion-exposed roots
and soil/fall simulation remain separate owners. Branch junction anatomy and
arbitrary-slope root fitting still require work.

For native exported ground v2, preserve `grassMaskSource`, sand/wet masks and the
configured sand threshold. The native PBR baker and vegetation exporter use the
same NEREID-footprint/graded-height shore mask. Do not add a global water-plane
height rejection on top: it incorrectly removes lowland grass far from rivers.
Legacy v1 snapshots keep their old behavior until deliberately re-exported.


Native GrassRenderQuality now appends naturalBlades=false (legacy profile retained).
The native vegetation exporter enables it, with default bladeHalfWidthCm=1 rather
than3: seeded sweep/width variation, folded lighting normals, root-to-tip pigment
and8% dry-tuft palette. No additional vertices/textures/materials/draw calls;
ordinary dielectric PBR and resident/exported shared LOD remain in use. Explicit
width overrides still apply. This is not a textured species atlas or live wind.


For winter visuals, merge the opt-in vegetation/winter material library AFTER
the ordinary and projected libraries, then select *_bark_snow/*_leaves_snow
on their respective slots. Retain native deciduous winter canopy removal.
Read vegetation-authoring.md: this is a bounded PBR surface coating, not
weather-driven accumulation, snow geometry or load simulation. The host owns
season selection. Generic thinTransmission is direct diffuse-sheet sun
transport, default0; native botanical leaf materials opt into.35, snow materials
0. Do not call either shadowDiffusion or this thin-sheet approximation full SSS.


For varied shores and mountains, terrain detail builder supports paired sand
and rock families with --height-normals (requires normalFromHeight native
compiler). Read vegetation-authoring.md: six layers stay117nodes/13samples/
3sources, using albedo alpha as physical height and explicit opaque color.
Retain normalScale0 override in this mode to avoid double normal mapping.
This is PBR shading only; terrain/entity/erosion ownership stays native Terra.

For individual botanical shoots in a close view, call
`buildArborShootLayout(tree, preset, botanicalArborMeshSettings(preset))`
from `engine/world/TerraWeaveArborShoots.h`. Use the same native TreeSkeleton
that supplies the trunk. Emit woody axes and lateral shoots in array order.
A shoot's base/mid/tip are in centimetres; its midpoint is at station 0.5.
A petiole starts at its leaf's baseCm and extends along direction by petioleCm.
The lamina's U axis is side and its V axis is direction. Group by stable IDs
for near-field detail. Use the existing branch LODs and impostor for distance.

Use `seasonalCanopy(preset, CanopySeason)` to map the host season to native tint and cover. The renderbench model and distant spray consume the same palette exported by `terra_apple_export --seasons`. Larch follows the deciduous winter cover.
