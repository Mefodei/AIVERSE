# Seasonal terrain on the 5.0 integration candidate

Tested `436bba4ec1f43c7f6c31c78a6a895fb5c1e35a43` in isolation. Only documentation and
evidence changed after `4412f941cb7e3615a29ba7c3eb36533d44fe319f`. Reused that Mac
build read-only after checking the source diff and matching build checkout.
`docs/evidence/release50-mac-quick-4412.json` reports 1,025 passes, 6 unrelated skips,
zero failures. The gate includes season_cover_frame, physis_integration, terrain_season_mcp
and the GLSL checks. This stage changes only `docs/features/terrain-season-cover.json`,
this handoff and `docs/evidence/terrain-season-hardware-1217.{json,log.txt}`.

Evidence commit `37b2bd383aa0e09e8bd3af52618afe453cea7b57`.

## Ownership review

- PHYSIS owns saved Surface fields. `engine/physis/PhysisProjectConfig.h` parses the
  snowIce policy. `PhysisIntegration.h` rejects external authority plus the internal
  snowpack model before installing either. `Physis.h` guards writeSnowIce by
  SurfaceAuthority and clamps inputs. The climate pass preserves the host values.
  `tests/tests_view.cpp` checks refusal, bounds and 40 steps of preservation.
  `tests/physis_integration_test.cpp` restores two distinct cells and compares
  checksums across two further ticks. See `docs/physis.md`, external snow/ice authority.
- NEREID owns the derived rise in `engine/world/nereid/NereidMapWaterLevel.h`.
  It defaults to zero on restore. One host writer per world reapplies the saved cause
  every tick by convention. The integration test reconstructs rise from restored ice.
  The legacy raster test checks exact wet cells, indexed parity and rollback.
  This visual level is separate from volume routing. See `docs/nereid/legacy-water-migration.md`.
- TerraWeave reads a const world in `engine/view/game/GameView.cpp` via seasonFromSim.
  It copies at most 256² PHYSIS samples per field and forwards one clamped water lift to
  the terrain and NereidWaterScene. `GameTerrainRender.cpp` packs water in the high bit,
  amount or threshold in seven bits, and uploads via existing tex3 alpha.
  The default pass compares at most 65,536 cells on a 1024² map, with a full scan on
  forced update. The renderer hashes the relative PHYSIS pattern, so uniform level
  offsets can reuse the mask. Navigation flags and simulation checksums survived
  readbacks. See `docs/game-format.md`, Season cover. This is a technical review by
  the acceptance agent. It does not record sign-off from other maintainers.

## Focused results

`aiverse_tests game_season_cover` passed 41 checks. PHYSIS core, PHYSIS integration,
NEREID legacy raster and the standalone seasonal MCP fixture passed, including seven
rejected edits, paint, history, reopen and unbind. Native Metal generated eleven
640×360 captures and exactly reproduced the JSON fixture in
`docs/evidence/terrain-season-frames/season.json`. The amount rebuild took 67.674 ms
in this Mac run. No comparison across Mac and Android build modes is intended.

The isolated Android executable used the current GameTerrainRender.cpp, NDK arm64
API 26 with optimization, the emitted es300-terrain-t0-nogrid vertex and fragment
sources and the fresh native scene. The GLES3 pbuffer mirrors
`tests/render/season_webgl.html`, including plain lake geometry. It checks all eleven
phases. The large texture tiles the same thresholds with the camera over a central 64²
patch. This isolates texture size while keeping visible geometry and 640×360 output
fixed. The CPU test independently packs every cell of a 1024² map.

| Region changed | Mac Metal | A05s 64² | A05s 1024² |
| --- | ---: | ---: | ---: |
| Snow on land | 28,800 | 28,800 | 28,800 |
| Ice on lake | 28,800 | 28,800 | 28,800 |
| Flood on low bank | 14,933 | 15,100 | 15,100 |
| Opposite region or ridge | 0 | 0 | 0 |

Thaw and recession reproduced the baseline exactly within each run. Capped rise,
prepared and published freeze, prepared flood and raised ice passed. Android counted
28,800 changed raised-ice pixels. Pixel identity across renderers is outside this test.

## Measured workload on Galaxy A05s

Millisecond values below are median / p95. CPU uses 21 samples after three warmups.
GPU uses 42 per mode after eight warmups, alternating order with EXT_disjoint_timer_query.
All 42 valid samples per mode were retained. Finish includes CPU submission and glFinish.

| Work | Cover disabled | Cover enabled |
| --- | ---: | ---: |
| GPU 64² | 18.653 / 18.969 | 21.506 / 23.087 |
| GPU 1024² | 18.647 / 18.816 | 21.379 / 21.688 |
| Finish 64² | 23.195 / 25.877 | 26.434 / 28.816 |
| Finish 1024² | 24.111 / 26.169 | 26.091 / 28.405 |

- CPU 1024² rebuild took 32.477 / 32.586 ms for amount and 73.432 / 73.476 ms
  for thresholds using 256² PHYSIS samples. Each first setSeasonCover allocated one
  1 MiB byte vector. The shared RGBA texture takes 4 MiB at 1024², including the
  alpha channel. Two float sample planes occupy 512 KiB at 256².
- Ten cached calls took 1 µs at timer resolution for amount and 8.464 / 8.507 ms
  for thresholds. The harness changes the uniform snow offset before each batch and
  checks the same storage. It observed zero scalar operator new calls over 240
  cached calls per mode. That counter covers the host test calls, excluding drivers.
- Incremental large-mask GPU cost was 2.732 ms by difference of medians. A full
  spatial pattern change can exceed the entire 33.3 ms reference frame on the CPU.
  Avoid assuming a full-game frame rate from these data. Profile frequent nonuniform
  changes in a representative game before committing to a frame budget.

## Reproduction and limits

The recorded argv contains the isolated test source and commands. Use an empty
scratch directory `$N` on the build volume, a matching Mac quick build `$B`,
`$BUILD_ROOT` with the NDK toolchain cache, a private scratch TMPDIR and the standard
ADB transient directory in `$ADB_TMP`. Run only with an authorized idle A05s.
The executable was checked for private host strings and verified by SHA-256 on
transfer and again before removal. No APK, device display or personal inputs were used.

Full games, Android browser, Vulkan and the alternate NEREID optical surface remain
untested here. Prior Studio and Chromium reports retain their original revisions.
The release integrator owns site publication. No CI, publication or push in this stage.
