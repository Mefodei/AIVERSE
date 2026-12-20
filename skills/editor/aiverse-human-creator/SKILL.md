---
name: aiverse-human-creator
description: Author VIVID digital humans and Character Creator looks (skin, eyes, hair, face and body proportions, 52 facial rest channels, routes, rig, skin weights; looks of imported models from a text description) through the aiversemcp human_* / human_look_* tools or the Studio Character Creator window.
---

# VIVID Human Creator

Keep the fitted hair mesh and vivid-strands.png from the same build. Check the two-ring hairline in profile under neutral and side light before evaluating the full portrait. Inspect curl silhouettes at the crown and long-lock transparency against the shoulders. For rebuilt packages run tests/vivid/hair_geometry.py with --hairline --locks in the generator environment.

Use this skill when a user asks to create, change or review a digital human / character face, skin,
eyes or hair in an AIVERSE game, or asks about the Studio "Human Creator" window.

One document, two editors:
- Studio window "Human Creator" (centre dock, panel id human_creator), native bridge methods studio.humanCreator*.
- MCP tools `human_schema`, `human_list`, `human_get`, `human_create`, `human_edit`, `human_validate`
  (GPU-free; run in aiversemcp without an editor), plus `human_look_schema`, `human_look_list`, `human_look_get`,
  `human_look_save` for Character Creator looks of imported models.
- Both read and write `<project>/humans/<name>.json` (version 1: `dna`, `rigCorrections`, `skinWeights`, `routes`)
  through `engine/character/vivid/HumanCreatorWorkbench.h` (`aiverse::vivid::HumanCreatorWorkbench`, target `aiverse_vivid_human`).
  Saves are atomic and never truncate the last-good file.
- Code layout (docs/vivid.md § Layers and the Human Creator facade): VIVID layers core < asset < runtime < authoring,
  files listed in `tools/layers/subsystems.json`. In Studio, native `studio.human*` handling lives only in
  `apps/studio-native/StudioHumanCreator.cpp`.
- Studio windows: since 4.1.0 only in the catalog plugin chromealex/AIVERSE-SDK-HumanCreator (windows
  `plugin:human-creator/creator` and `/appearance`; its `src/web` calls `invokeHuman` from `humanCreatorApi.ts`). After
  changing a `studio.human*` method, update the plugin, re-lock and release it (docs/vivid.md § Human Creator plugin).

## Fitting imported body proportions

In Character Creator > Body adjust `body.kneeLine`, `body.hipLine` and the
width and depth fields for neck, thighs and calves. Inspect clothing in a
standing pose. To fit by centimetres use `human_look_save` with
`{"name":"Tailored","measurements":{"sourceCm":160,"heightCm":180,"kneeCm":52,"hipCm":98}}`.
Supply the actual source stature. The knee and hip heights are floor distances
for normalized reference lines, not circumference or inseam. Measurements
apply after other fields. Verify the stored scales with `human_look_get`.
Out-of-range proportions fail before writing the preset. Studio clients can
send the same measurements alongside look to studio.humanAppearanceApply
and studio.humanAppearanceSave. Read back the fitted look and verify its
body scales before continuing edits with the new preview revision.
To verify a saved fit, pass name and sourceCm to human_look_get or
studio.humanAppearanceLoad. Compare the returned measurements to your
target using the same source height, allowing 0.001 cm for rounding.

## Workflow (MCP)
1. `human_schema` once: section ids, field `key`s (DNA paths), `min`/`max`, presets, 52 channel names,
   reference rig `nodes`, morph `targets`, head `vertices`. Never guess a key or a range.
2. `human_create {name, preset}` (neutral | warm | cool | stylized).
3. `human_edit {name, ...}` - one all-or-nothing transaction, applied in order:
   `preset` -> `set {key: value}` -> `routes` (replaces the list) -> `rig` -> `skin`.
   ```json
   {"name":"ada","set":{"skin.melanin":0.55,"skin.melaninColor":[0.48,0.32,0.24],
     "eyes.irisColor":[0.22,0.36,0.18],"groom.lengthMeters":0.35,"groom.curl":0.4,
     "anatomy.jawWidth":0.95,"expressionRest.24":0.15},
    "rig":[{"node":"head","translation":[0,0.005,0]}]}
   ```
   An invalid edit (out of range, unknown key, duplicate bone, |offset| > 1, weight outside 0..1) rejects the whole
   call and writes nothing; read `error`, fix, retry.
4. `human_get {name}` to confirm the stored document.
5. Visual check: the user opens Studio > Human Creator > Load `<name>` > "Show in viewport". Say plainly that you did not
   see pixels: `aiversemcp` has no Studio screenshot tool yet.

## Project characters (Character Creator, model source)
The same window, source "Модель", edits an imported character (MetaHuman-style categories: Пресеты, Лицо, Скульпт,
Кожа, Глаза, Волосы, Тело, Одежда, Поза и свет). Looks are `<project>/human-looks/<name>.json`
(`{version:1, values:{key:number}, materials:{sourceMaterial: role}}`), with `<name>.png` preset pictures.

Agent draft from a text description ("пожилой рыбак, обветренная кожа"):
1. `human_look_schema` once: field `key`, `label`, `min`, `max`, `initial` (skin.*, eyes.*, hair.*, lashes.*, body.*).
   Never guess a key; colours are separate R/G/B keys (e.g. `eyes.irisR`).
2. `human_look_save {name, values, base?, materials?, overwrite?}` - values merge onto `base` (another look) or the
   defaults; the whole look is validated, nothing is written on error.
3. `human_look_list` / `human_look_get {name}` to confirm. The artist applies it in Studio > Character Creator >
   Пресеты (cards) and sets the face shape with the blend circle; face shape, sculpt and wardrobe have no MCP tools.
4. See the result: once the look is shown in Studio, `studio_character_snapshot {view: face|torso|full}` returns a PNG
   path of the Character Creator viewport (Studio must be running with this game). Open the PNG before you describe
   the result; if Studio does not answer, say that you could not see it.
MetaHuman look values added for imported packages: `cloth.sheen` / `cloth.sheenRoughness` (fabric uses the
Cloth shading model: Charlie sheen, damped GGX), `hair.shine` / `hair.shineWidth` (Kajiya-Kay style strand
lobes along the card tangent from `orientMetaHumanCardTangents`), `hair.strandCoverage` (procedural strands
on card atlases without coverage; set automatically for opaque baked atlases), `eyes.bakedIris` (painted
iris/sclera map under the corneal refraction; set automatically for `MI_EyeL/R_Baked` maps with the iris
radius measured from the map). A walking package takes a captured walk with `humanMocapWalk` (MotionWeave
`retargetBvhWalkCycle`).
Skin of imported heads scatters through the universal subsurface block (`render::Subsurface`, preset `skin`
in volume mode; do not add a parallel SSS): `skin.scatter`, `skin.scatterMm` (red mean free path, mm),
`skin.melanin` / `skin.hemoglobin` (shorten green / blue), `skin.transmission` (thickness that still passes
light, m). Cards: `hair.attributeAtlas` (R = A coverage, G depth, B seed; detected), `hair.depthShade`,
`lashes.procedural` (lash cards without coverage; detected), `lashes.cutoff`. Alpha-tested cards get a blended
soft-edge twin (`HumanHairFringe.h`), teeth a baked cavity occlusion (`HumanMouth.h`).

MetaHuman exports: run `human_metahuman_check {path, save_look}` first — it detects the MetaHuman, assigns material
roles and face meshes, reports ARKit coverage and lists unsupported parts; quote those notes, do not claim parity.
metahuman-to-glb exports leave textures OUTSIDE the GLB (teeth colour/normal/mouth occlusion, cavity, hair /
brow / beard coverage atlases, lash coverage, cloth AO/detail): without them mouths render white and cards
solid. Always run the package step with those maps: `node tools/vivid-dna-import/package_metahuman.cjs
<tooling> <source.glb> mh_materials.json <dir holding textures/> <new-out>` (source units, UE names kept; the
same `bake_materials.cjs` as Studio's `prepare_full_character.cjs`). The museum fetches the maps pinned by
SHA-256 (`tools/renderbench/museum_metahuman_maps.json`, `museum_metahumans.py --fetch-maps`).
The Presets tab can copy this request for you ("Запрос агенту"). Makeup is part of the look: `makeup.*` keys
(lips, blush, shadow, stubble with colour, position and size in skin UV).

Studio-only features (describe the steps, do not claim to have run them): face blend circle with per-part handles
picked in the viewport (`studio.humanFacePick`), drag sculpt with a brush circle, before/after (`studio.humanCompare`),
test expressions (preview animation `expression`: idle smile laugh surprise anger sad disgust talk), live wardrobe
try-on (`studio.humanTryOn`), clothing `tint` [r,g,b] in the wardrobe recipe, LOD/game budget after the build and
"В игру" (`studio.humanPlaceInGame` adds an RTS type with `view.model` and places one unit).

## Sections (Studio window = tools/vivid-creator)
Skin, Eyes, Hair/groom, Face and body proportions, Facial morph / 52 channels (baked into the preview through the
routes), Facial morph bindings (channel -> target, gain 0..4), Rig bone names, Rig correction authoring
(presentation-only node overlay), Skin weight authoring (per vertex + named bone), plus Identity.
Viewport brush painting, scalp collision meshes and imported glTF/FBX/OBJ packages stay in `tools/vivid-creator`.

## Native hosts (same document, no editor)
A native presentation host applies the same transaction with `vivid::applyHumanCreatorEdit(workbench, edit)`
and builds with `workbench.buildPreview(quality, figure?)`: a bust, or with a `HumanFigureOutfit` the
full-body figure whose semantic skeleton the MotionWeave walk (`humanWalkPreviewClip`) and idle
(`humanPreviewClip`) drive. `HumanIdleFace.h` adds blinks, saccades and an expression cycle;
`microMotion` / `lidRest` / `subtle` make it alive and calm (natural blink timing, micro-saccades, lids that
follow the gaze, small brow / mouth drift, mild additive mood - recipe keys `microMotion`, `lidRest`,
`expressionIntensity`, `subtleExpressions`). Example:
renderbench recipe `"vivid"` (`apps/renderbench/VividHumans.h`, museum hall 6).

## Rules
- DNA is presentation only: no gameplay authority, no ECS mutation, no MetaHuman/Unreal DNA files.
- Keep the 52 channel order (`engine/character/vivid/Face.h`); address channels as `expressionRest.<index>`.
- Groom budget: `groom.guideCount * groom.segments <= 262144`.
- Imported characters (scans, wardrobes, appearance looks) use the "VIVID Appearance" window and `studio.humanAppearance*`.

## Validation
- `ctest -R '^studio_human_(creator|appearance_session)$'` (native, Mac/BUILD_VOLUME build).
- `cd apps/studio-web && npm run test:human && npx tsc --noEmit`.
- After a change: `python3 tools/skills/catalog.py generate` and `python3 tools/skills/audit.py --strict`.

Reference: `docs/vivid.md` (Studio Human Creator), `docs/agent-handoffs/vivid.md`.

## Imported portrait presets

Read human_look_schema on the target build. For human_look_save the optional hairstyle field is a 32-digit hexadecimal project asset GUID resolved by Studio wardrobe. Set portrait.age (18–85), portrait.lockGray (0 or 1), hair.gray, brows.gray and beard.gray independently. Studio variations respect the age and manual lock. For MCP supply the desired artistic values explicitly. Use brows and beard for separate card materials, teeth for enamel, oral for tongue and gums. The imported skin normal map supplies creases for skin.wrinkles. eyes.scleraDetail uses the source eye texture on unbaked eyes. Check human_look_get after saving. Older hosts reject unfamiliar fields.

## Imported face and body presets

Read human_look_schema.schema for body.* (including chestDepth, waistDepth and hipDepth)
and faceSchema for noseBridge, noseTip, browForward and chinWidth. Supply the selected project
modelGuid together with face to human_look_save. Use the actual mesh names on that model.
Example face for an asset whose head mesh is named Head
```json
{"version":1,"meshes":["Head"],"values":{"noseBridge":0.01,"chinWidth":-0.04},"landmarks":[]}
```
human_look_get returns look and, for bound presets, modelGuid and face. Use base to keep the
sculpt when editing materials. Preserve the source GUID and avoid applying a sculpt to a baked
copy. Legacy looks leave the face unchanged. Studio saves a neutral bound face as null.

## Generated skin on an imported model

Read human_look_schema and check skinGen.amount exists. Start with a saved base that already
maps each skin material to skin. Use human_look_save with a new name and values such as
```json
{"name":"AdaFreckles","base":"Ada","values":{"skinGen.amount":0.72,"skinGen.seed":173,"skinGen.tone":0.59,"skinGen.warmth":0.16,"skinGen.variation":0.62,"skinGen.flush":0.34,"skinGen.freckles":0.95,"skinGen.pores":0.38,"skinGen.sheen":0.32}}
```
Read back with human_look_get. Keep seed integral in 0..65535. Set amount to zero to bypass the
layer. Source UVs determine the layout. The brush, model binding and hairstyle remain intact.

For complete fictional portraits use the named entries in apps/studio-web/src/panels/humanPortraitPresets.ts.
Use the data for the requested character, preserve locks and the source meshes and landmarks.
Save the combined face and values with human_look_save and modelGuid. Region labels only organize
the library. Do not infer an individual's appearance from a region.

### Optional VIVID Heads

Install the folder under project content as described in docs/vivid-creator.md.
Use the project GUID of VividHeads/Female/clay.gltf with human_look_save, an
empty version 1 look (values and materials are objects) and this face payload.

```json
{"version":1,"meshes":["VividHead"],"values":{},"landmarks":[],"identities":{"ama":0.5,"iris":0.5}}
```

Read back with human_look_get. Keep identities when adjusting features.
Choose only morph names present on that model, omitting the VIVID_ID_ prefix.
Use the first portrait's textured file for hair and skin. These are static heads.

### Dressed VIVID actors

Use the project GUID for VividActors/Female/iris-waves.gltf with the same face payload
above. For human_look_save set materials to
`{"Skin":"skin","Brows":"brows","Lashes":"lashes","Eyes":"eyes","Hair":"hair","Outfit":"cloth"}`
and values to `{"eyes.bakedIris":1,"eyes.roughness":0.2,"skin.pores":0.46,"hair.variation":0.42}`.
Verify with human_look_get. The full-body source includes skin weights, clothing
and a paired blink and smile. In Studio select the generated walk clip in Pose
and Light. Return to the preview pose before trying a T-pose.

For VividActors with diffuse hair cards, query human_look_schema and set hair.diffuseDetail to 0.9 in the appearance values. Preserve the face, material roles and unrelated values. Leave it at zero for legacy root maps. Packed attribute atlases ignore it. In Studio, use «Обновить материалы портрета» on a matching textured actor to reset portrait parameters. Wait for preview readiness before capture and verify both irises, brows and hairline after reload.

For fitted hair, confirm vivid-strands.png is present alongside the family glTF and heads.bin. Use the existing actor or bust GUID and the style suffix bob, short, curls, long or waves. Preserve .meta on pack updates. Keep using the Hair role and verify the same style after identity mixing and save / reopen. A material edit alone cannot upgrade old geometry. For VividActors long and waves, verify the 48 VividLock_ nodes, run the generated walk in Studio and pause it. The preview solves eight bundles against shoulder capsules. Busts, older assets and short styles remain rigid. For highlight tuning use hair.shine and hair.shineWidth on the Hair role. Preserve the actor GUID on human_look_save, then verify with human_look_get.

For VIVID skin detail verify the matching glTF, <identity>-skin-normal.png and <identity>-skin-roughness.png (for example iris-skin-normal.png and iris-skin-roughness.png). Keep the primary identity maps across hairstyle changes. New portrait skin.normal defaults to 1.1. Use human_look_schema, preserve the model GUID and face, then round-trip skin.complexion and skin.vividLips through human_look_save and human_look_get. Both range from 0 to 1. Only VividHead skin supports the lip mask. Compare skin.normal, skin.pores, skin.scatter and skin.scatterMm in neutral lighting. Preserve existing manual edits before refreshing portrait materials.

For editable VividHead eyes, eyes.irisTexture controls radial bundles and the warmer inner ring. Set eyes.redness to zero to remove local conjunctival colour while preserving source detail. Check the saved pupil radius and the painted eye fallback.

For editable VividHead eyes use the Eyes material role eyes, eyes.bakedIris 0, eyes.leftU 0.294, eyes.centerV 0.703, eyes.irisSize 0.103, eyes.pupilSize 0.038, eyes.roughness 0.36 and eyes.tearFilm 0.47. Preserve face.identities, modelGuid and other fields. For VividHead editable sclera start with eyes.scleraLightness 0.53, eyes.scleraDetail 0.31 and eyes.redness 0.18. Set redness to zero to remove the local lid tint. Check eyes.tearFilm and eyes.corneaIor on reopen with human_look_get. Enable faceIdle and playing on the portrait pose for VividActors with VividEye_l and VividEye_r. Do not promise eye motion for static busts.

For updated library portraits round-trip eyes.lidShadow and brows.fibreDetail through human_look_save and human_look_get. Use 0.69 and 0.88 respectively as starting values on VividHead. Use zero for legacy shading. Preserve identity weights and manual colours. Review in face view under neutral lighting.

For refreshed VIVID brow and lash maps, install the matching glTF files. Use lashes.coverage (0.78 default) for blended lashes. Cutoff applies only to masked assets. Preserve custom brows.melanin and brows.coverage across identity changes. Inspect both eyes during a blink.

For fitted hair, update the complete VividActors or VividHeads pack including vivid-strands.png. Keep existing .meta files. Update geometry, morph buffers and atlas together. Save a copy of custom materials before reapplying portrait defaults. Compare thin strand coverage with tests/vivid/hair_samples.py using two matching native captures. Use the --hair run in tests/vivid/REFERENCE.md to inspect the five actor styles at three angles.

To review VividActors speech, keep the preset GUID and face identities unchanged. In Studio use the face camera, relaxed pose, empty clip, playing on and expression talk. Check that jawOpen, mouthPucker and mouthStretchLeft/Right are present in the asset. To inspect a transition, change expression during playback and pause. Selecting a different expression while paused displays it immediately. For smile and laugh, check cheekSquintLeft and cheekSquintRight on the actor. Earlier packs require an asset update for cheek motion. The refined actor head has 13,911 vertices on its skin primitive. Compare neutral and smiling at fixed lighting for cheek and lower eyelid folds. The static skin.wrinkles control is independent. This preview cycles Aa, Oh, Ee, Fv and Mbp without audio input. Use tests/vivid/REFERENCE.md for reproducible local views.

For textured full-body VividActors with Teeth and Tongue, use Teeth → teeth and Tongue → oral. Keep mouth.enamel and mouth.wetness independent. The standard VividHead mixed atlas uses a colour mask to preserve red gums and recesses. Check other atlases in Talk before saving. Omit both mappings for VividHeads busts and clay. Explicit portrait material refresh adds missing bindings, preserves custom roles and mouth values, and reapplies skin, eye and hair defaults.

In Studio, review VividActors mouth lighting with the same look in Talk, paused at both narrow and wide lip openings. ActorMouth samples three local lip gaps and applies draw-local attenuation. Original comparison, missing seam data and unbound materials bypass the effect. A static texture bake does not include pose-dependent cavity shading.

For textured VividHeads and VividActors check the LidMargin primitive and vivid-lid.png together. Keep its native PBR material unmapped. Check both loops through a blink and squint on actors. Clay intentionally omits this layer.

Keep colour, normal and roughness atlases from one build. Review nasolabial relief under neutral and side lights. Check both folds against the previous archive with tests/vivid/skin_surface.py --individual --relief BASELINE.

Install matching glTF, heads.bin, vivid-lid.png and eyelashes01.png from one package. Inspect the lower margin under each pupil and at the inner corner. Run tests/vivid/head_library.py with --margin --relaxed in the generator environment.

Review wet-eye response with neutral and dramatic lighting in front and three-quarter views. VividHead uses the paired clear shell normals when present on the library eye atlas. The shared optical eye shader filters highlights with the normal footprint and widens the reflection beyond the iris. On editable VividHead eyes, eyes.lidShadow also shades the lower sclera along the UV meniscus. Zero disables lid contact. The lower mask does not follow independent lid deformation. Use eyes.lidShadow for socket falloff on library heads and check blink closure separately in native playback.

For packs with relaxed lids run tests/vivid/head_library.py ARCHIVE --lids --relaxed. Compare Iris and Yuna at rest, each unilateral blink and the bilateral apex. The additive blink is shared within each family. Check for overlap on narrow eyes and inspect the eye-wide control separately.

For individual brows, use the matching glTF and <identity>-browNNN.png together. Preserve shared eyebrowNNN.png files referenced by older models. Switching hairstyle retains the identity texture. Blending geometry does not interpolate textures. Run tests/vivid/hair_geometry.py PACK --brows for both packs, then add --compare-brows PREVIOUS_ACTORS NEW_HEADS on the new actor pack to compare against shared maps.

For regional skin colour, keep the matching <identity>-skin-colour.png in sRGB and normal and roughness maps in linear space. In Studio compare forehead, nose and cheeks in neutral and dramatic light before tuning skin.complexion. The base atlas already includes local pigment. Preserve existing skin controls and custom looks.

Request studio.humanCamera with view face after the preview is ready. VIVID actors and imports with FACIAL_L_Eye and FACIAL_R_Eye use the bind pair for framing. Do not apply a second import-specific zoom. Use tests/vivid/REFERENCE.md for paired profile and detail captures in an isolated fixture.
