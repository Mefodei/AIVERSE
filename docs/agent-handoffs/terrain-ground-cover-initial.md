# terrain-ground-cover — initial handoff

Owner: render (game view terrain presentation)
Branch/SHA: claude/project-thread-qpkj4e, code commit 9f7bee3b (from main cec3f65b)

## What it is

`terrain.groundCover` in game.json / rules: authored undergrowth models (ferns, grass, moss cushions, shrubs,
saplings) scattered over the game-view terrain per terrain layer, streamed in chunks around the camera. It is the
game-view counterpart of the planet flora scatter, which GameView did not have. Format: docs/game-format.md
"Ground cover".

## Architecture / API

- `engine/view/game/GameGroundCoverConfig.h` (header-only): `parseGroundCover(json, warnings)`,
  `groundCoverCell(cfg, kind, perCell, cx, cz, out)`. Placement is a pure function of seed, kind index and cell, so
  every client and every visit builds the same scatter.
- `engine/view/game/GameGroundCover.{h,cpp}`: model load/upload/retirement through the existing render resource
  paths; chunks (chunk x chunk cells) built at most 6 a frame and evicted 120 frames after leaving the radius;
  static draws without shadow casting unless `castShadow`. The radius follows `Renderer3D::materialQuality()`
  (High 1, Medium 0.7, Low 0.45), so the QualityGovernor ladder shrinks it on slow devices.
- GameView owns it next to the terrain renderer; the "ground cover" surface layer queries the cell's terrain layer
  (map `terrainMaterial` row, else the cell kind's layer), water flag and slope.
- No simulation state, no ECS components: view presentation only.
- GPU-TWIN: exempt — streaming control path (hashing at most 6 chunks a frame); the bulk work is GPU instancing.
- MCP: `terrain_ground_cover` (apps/editor/core/TerrainDetailOps.cpp) sets or clears the block, returns warnings.

## Tests (real runs)

- `aiverse_ground_cover_tests` built from tests/view/ground_cover.cpp with engine/data/Json.cpp and
  engine/core/Fixed.cpp: exit 0 (docs/evidence/terrain-ground-cover-2026-12-16.json).
- Linux client (linux-release, Mesa llvmpipe under Xvfb) with the AIVERSE-Demo-Bear taiga content: ferns, autumn
  ferns, grass and moss render around the bear (docs/evidence/terrain-ground-cover-taiga.jpg). Built on the Bear's
  engine pin with this diff applied, because Bear native modules still use the hooks removed in c9f5d38f.
- llvmpipe 1280x760, 300 frames: about +28 ms a frame at radius 30 (54.2 s vs 46.4 s total). Not measured on a
  real GPU.
- Not run: full CTest, Mac quick gate, web build of the engine examples.

## Risks / next

- Performance on weak web GPUs: the Taiga CI smoke (SwiftShader) is the next check.
- Studio panel / inspector field not added (MCP op only).
- Next: Taiga pins this branch, CI web smoke, then devlog entry after merge.
