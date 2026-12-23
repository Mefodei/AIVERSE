# Terra plants: from a forest to a leaf

One generator makes a plant for every distance. The outline of a leaf and its surface are functions
(`TerraWeaveLeafForm.h`), so a card, a mesh and a close-up show the same leaf and approach only adds detail.

| Header (`engine/world/`) | What it does |
| --- | --- |
| `TerraWeaveArborGrowth.h`, `TerraWeaveArborForms.h` | growth towards light, whorls, bushes; integers only; species |
| `TerraWeaveArborGrowthMesh.h` | wood, sprig places with crown light, three levels |
| `TerraWeaveLeafForm.h`, `TerraWeaveLeafSprig.h`, `TerraWeaveSprigAtlas.h` | leaf, shoot, pictures of the shoot |
| `TerraWeaveGrassTuft.h` | grass, sedge, flowers as geometry, no alpha |
| `TerraWeavePlantMacro.h` | sprigs with real leaves, skins, repeating micro relief of leaf and bark |
| `TerraWeavePlantImpostor.h` | pictures from a dome of directions; also measures cover and light of a level |

Presentation only: nothing here is authoritative. Growth is deterministic, meshes use floats.

## In the engine

```cpp
TreeProfile p;                  // heights, trunk radius and habit as for any Arbor tree
p.speciesId = 7; p.minHeightCm = 1600; p.maxHeightCm = 2200; p.trunkRadiusCm = 44;
p.crownRadiusCm = 860;          // 0: the species' own proportion
setGrownForm(p, "oak");         // oak, umbrella-acacia, fever-tree, spruce, pine, birch, thorn-bush, shrub
adapter.setPhenology({1000, 1000, 520, 700, 260}); // full leaves, summer green: without it the leaves stay grey
adapter.addPrototype(p, seed);  // ArborForestAdapter, ForestScene and streaming as before
```

**Always set the leaf colour.** The leaf pictures are near grey so that one set serves every season. The neutral
`CanopyPhenology{}` shows them as they are, and `seasonalCanopy(preset, CanopySeason::Summer)` is neutral, because it
is meant for trees with coloured leaf textures. One forest has one phenology, so its species share the colour.

- `grownForm` 0 (default) keeps the recipe tree bit for bit.
- `generateTree()` returns the thick branches of the same tree, so colliders, wind rigs, felling and harvest follow
  what is drawn. The numbers are integers.
- `makeGrownTreeModel` (`engine/render/TerraWeaveGrownTreeModel.h`) makes three merged levels. The leaves bring their
  own pictures, near grey: the season tint (`CanopyPhenology`) gives the colour. The bark is a painted tile of 60 cm;
  `applyBotanicalTexture` puts a project's own bark in its place.
- `makeBareGrownTreeModel` is the tree in winter: wood only, with the fine branches that leaves hide. The adapter
  draws it for bare trees up to the impostor distance.
- Far cards carry colour and relief of the near tree and are lit in the frame.
- Use several seeds a species: one prototype is one tree. A prototype takes about 5 s of one core to make (growth,
  three levels, winter wood, far pictures); leaf and bark pictures are painted once a species.

## Export

`tools/terrain/plants.cpp` writes GLB. It needs no engine library:

```
clang++ -std=c++20 -O2 -I. tools/terrain/plants.cpp -o plants -pthread
./plants --out OUT --species oak,spruce --pack trees --materials VEGETATION_TEXTURES
./plants --out OUT --tufts fescue,sedge --pack meadow
./plants --out OUT --species oak --levels macro --atlas 1536
```

`VEGETATION_TEXTURES` is the `textures` folder of the `vegetation-pbr` package (bark).

- Meshes: `species.variant.level`. Metres, y up, foot at the origin. Normal maps are +y up.
- Albedo is brightness without hue, mean about 0.62. Multiply by the colour of the leaf.
- `surface` picture: r transmission, g roughness, b wood (do not tint).
- `_OPEN` light that reaches the place in the crown, for ambient light. `_SWAY` freedom in the wind.
  `_DRY` (grass) 0 leaf colour, 1 straw; on petals 1 is the disc.

| Level | Triangles of a tree | Use |
| --- | --- | --- |
| film | 50-150 thousand | offline |
| 0 | up to 16 thousand | the nearest trees |
| 1 | about 4 thousand | from 30 m |
| 2 | about 500 | from 100 m |

A thinned level keeps the best lit sprig of every group, enlarges it towards its own stem and gives it the mean
light of the group. That holds outline, cover and brightness.

## Close-up

`--levels macro` writes for a tree or bush:

- `species.macro.glb`: `species.sprig.0..3`, the four sprigs of the atlas with real leaves, in the frame of the
  card: stem from the origin along +y, upper side +z. Material `leaf` holds four skins in a 2 x 2 sheet;
  `skinCm` in its extras is the size of one sheet cell.
- `species.variant.places.bin`: every sprig of the tree, 16 bytes, little endian: int16 x, y, z in cm; uint8 cell;
  uint8 light; int8 x3 direction of the stem; int8 x3 upper side; uint16 size of the card in mm. A mesh is scaled by
  size / `card` (extras of the GLB). Near the camera draw cards from this list and meshes for the nearest ones.
- `micro.leaf`, `micro.blade` (8 mm, r brightness around 0.5, g stomata, b hairs) and `micro.bark-rough`,
  `micro.bark-smooth` (20 cm, r brightness, g moss, b lichen). All repeat. Albedo x 2r, normals add up.
