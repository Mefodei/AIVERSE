# strata-vertex-pages — stage 2 handoff: compact mesh pages

Owner: strata
Branch: `claude/strata-mesh-page-codec`, from `origin/5.1.0` (1db5c0b02).
Stage commit: 1449571f196b5dfbf4b86e026637f8f4de989107 "STRATA compact mesh pages: shared quantisation grid, octahedral normals, zstd".

## Architecture / API

- `MeshPageCodec { Raw, Compact }`, `writeArchive(path, asset, error, vertices, codec)`.
  Raw keeps archive version 2. Compact writes version 3: a 64-byte grid block
  after the directory (position base xyz, position step, UV base uv, UV step,
  reserved 0), then pages back to back. Directory offsets are contiguous; a
  page's stored size is the gap to the next offset (the last ends at file size).
- Page payload: one method byte (0 stored planes, 1 zstd), then byte planes of
  14 vertex columns (grid x/y/z and u/v zigzag deltas, octahedral normal and
  tangent 16-bit deltas, zero-vector flags, tangent w, colour, joints,
  weights) and 4 planes of zigzag index deltas: 45 bytes per vertex, 4 per index
  before zstd.
- Grid: 24 bits over the largest position extent, 20 bits over the UV extent,
  one grid per archive, so records shared by neighbouring pages decode to the
  same floats (`std::fma` dequantisation). Non-finite positions or UVs refuse
  the write.
- Checksum covers decoded records: the writer decodes each encoded page before
  hashing. Staging budgets count decoded bytes as before.
- zstd: `aiverse_strata_disk` links `aiverse_zstd_dec`; `AIVERSE_STRATA_ZSTD_WRITE`
  when `aiverse_zstd` exists. New CMake option `AIVERSE_ZSTD_ENCODER` (default
  OFF) brings the full zstd into packaged builds that write archives at run
  time. `DiskIndexPages::compactCompression()` reports it; `AIVERSE_STRATA_COMPACT_PAGES`
  marks the API for hosts.
- GPU-TWIN: not applicable, archive encoding is offline I/O.

## Tests (real runs, Linux x86_64, GCC, Release)

- All 17 `aiverse_strata_*_tests` built and exited 0. New `runCompactPages` in
  `tests/render/strata_disk_pages.cpp`: 64×64 grid, raw vs compact size
  (686,008 → 38,721 bytes with zstd), per-field error bounds, zero normal and
  tangent, exact w/colour/skin, bit-identical shared border records across the
  two child pages, residency streaming of compact pages, NaN refusal, payload
  corruption and truncation failures.
- `StrataDiskPages.cpp` clean under GCC and clang `-Wall -Wextra -Werror
  -fsyntax-only`, with and without `AIVERSE_STRATA_ZSTD_WRITE`.
- Lunar flight (SDK, lavapipe Vulkan): regional relief archive 1,303,804,288 →
  334,501,335 bytes, moon archive 55.9 MB → 14.9 MB. Stills at 200 km, 50 km
  and 8 km against raw mesh pages: mean difference 0.010, 0.015 and 0/255.
- Not run: the stored-planes path in a decoder-only build (shared decode code
  is covered), Mac Metal, merged-tree Mac quick gate.

## Next step

Mac Metal run of the lunar flight with compact pages; `GeometryScene` and
`SceneStaging::writeDiskArchives` opt-in remain open from stage 1.

## Stage 2b: streamed sources skip the resident hierarchy copy

Commit 85518b9b96464b6668cd5a1b2e0cc91d6acc7e33. `PortableSource::stage` with an
index budget no longer builds the combined CPU copy of every hierarchy index
nor applies the 256 MB resident cap to it (it is never uploaded in that mode;
`IndexResidency` checks its own arena budget, max 64 MB). A 4097-square lunar
grid (626,672 clusters, 904 MB of hierarchy indices) staged and streamed with
compact mesh pages on lavapipe Vulkan. All 17 `aiverse_strata_*_tests` pass.
