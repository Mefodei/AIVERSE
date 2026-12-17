# Handoff: sky-dome-snow-coat (initial)

Tested on commit `7bb7539160f104c3b6a3c96e9ff0c8eb42246d48` (branch `claude/project-thread-qpkj4e`, the #628 tree); carried onto main with the batch U2 edit moved to `engine/render/Renderer3DModelBatches.cpp` (main split `Renderer3DModels.cpp`). The rebased tree has not been built here.

## What it is

- `lighting.skyDome` (game.json / map, MCP `lighting_set`): a gradient sky drawn first in the main pass, behind all
  geometry, instead of the flat clear colour (the client's light blue). Fog colour at the horizon, `zenith` above
  `height`, two additive sun glow lobes and a disc. GameLights drives the zenith and glow through dusk, night and storms.
  Renderer: `Renderer3D::drawSkyDome` (`engine/render/Renderer3DSkyDome.cpp`, `engine/render/SkyDomeShaders.h`, GLSL
  and MSL), every quality tier. PRISMA's physical sky still paints over it where it runs.
- `terrain.cover "models"` (threshold mode, MCP `terrain_season_set {"modelSnow"}`): seasonal snow coat on scenery
  models. `render::Lighting::snowCoat` = mean PHYSIS snowpack / models (`TerrainRenderer::modelSnowCoat`, set by
  GameView each frame). PBR model fragments whiten upward faces and green foliage (alpha-tested cards on any facing),
  broken by world-fixed wind drifts and crystals (`ModelShaders.h`, GLSL and MSL). Units that move carry
  `kDrawNoSnowCoat`. The value rides the unused MU2 `eyeOptics` row of PBR materials, marked z = w = -2, so every U2
  layout (subsurface rows, ICB, deformed feedback) is unchanged; the experimental Metal ICB keeps nine rows and draws
  bare models.
- `lighting.snowFog` / `snowFogAmount`: the air pales towards a winter colour by amount x snowCoat (the sky dome
  horizon follows the fog).

## Tests (real runs)

- Linux GL client build of this tree (`AiverseGame`, llvmpipe) with the Taiga demo: autumn frame shows the warm
  gradient sky instead of the flat blue; the weather preview at winter shows snowy pines, frosted ferns and grass,
  pale winter air, the bear keeps its colour; no shader or script errors
  (`docs/evidence/sky-dome-snow-coat-2026-12-17.log.txt`).
- `lighting_sky_dome_and_snow_coat` (tests/tests_view.cpp): authored, NOT RUN locally (aiverse_tests not built
  here); CI runs it.

## Exemptions

The sky dome and snow coat are per-pixel presentation shading, not computational algorithms: no GPU-twin row, no
CPU hot loop.

## Next

CI `aiverse_tests` on #628, then the merged-tree Mac quick gate before main. Metal and Vulkan pixels not checked.
