# strata-vertex-pages — stage 1 handoff

Owner: strata
Branch: `claude/strata-vertex-pages`, from `origin/5.1.0` (868bdb9e0).
Stage commit: 410d7cced "Stream STRATA vertex records with their indices as mesh pages".

## Architecture / API

- `DiskIndexPages::writeArchive(path, asset, error, vertices)`: non-empty
  vertices write archive version 2 (mesh pages). Each node stores its unique
  `ModelVertex` records in first-use order, then local indices. Directory word 3
  (reserved in v1) is the page vertex count. Checksum covers both payloads.
  Size cap 16 GiB for v2; v1 keeps its 256 MiB cap. `MeshPage`, `buildMeshPage`,
  `readRoot(..., MeshPage&)`, `ready(..., MeshPage&)`, `meshPages()`,
  `pageVertices()`. Index-only `readRoot`/`ready` refuse a mesh archive.
- `IndexResidency::initialize(..., diskPages, vertexBudgetBytes)`: a mesh archive
  requires a vertex budget and vice versa. Second fixed Storage arena of vertex
  records (cap 1 GiB) with the same free/retired/fence logic; wanted mask honours
  both budgets; root records must fit. Page upload writes vertices, then indices
  rebased by the page's arena offset. Pages are verified as the exact first-use
  relabelling of the CPU hierarchy indices while those indices exist.
  `meshPages()`, `vertexBuffer()`, `vertexSpan()`, stats `activeVertexBytes`,
  `vertexBudgetBytes`, `vertexArenaBytes`, `meshPages`.
- `PortableSource::setVertexStreaming(bytes)` before `stage()`: allows a source
  with no VB/IB; requires an index budget, incremental RHI and a mesh archive.
  Alias binds the vertex arena, base vertex 0; primitives carry arena
  `firstVertex`/`vertexCount`. Captures, compaction, MACRO, VSM leaf proofs and
  resident-view packets are unavailable in this mode.

## Tests (real runs, Linux x86_64, GCC, Release, recording RHI)

Built `aiverse_strata_*_tests` (17 executables) in a fresh build tree with
`-DAIVERSE_BUILD_TESTS=ON`; every executable exited 0, including the new
`runMeshPages` (strata_disk_pages) and `testMeshPagePortable` Vulkan/Metal
(strata_portable) cases. Not run: Mac quick gate, Metal hardware, evidence report.

## Vulkan run through the Genesis lunar flight (Mesa lavapipe, Linux)

With mesh pages both lunar STRATA sources (globe 7,371 clusters, regional
12,422 clusters) staged with no source VB/IB and reported "streamed with vertex
pages". A 480 × 270 still at 50 km against the same build with mesh pages off:
mean absolute difference 0.39/255, 1.1% of pixels differ by more than 8 (the
streamed frontier after 10 warm-up frames had 1,781 resident nodes against
2,049). Per-update upload caps must grow about four times, because they now
count vertex bytes as well.

## Risks / next

- GeometryScene and `SceneStaging::writeDiskArchives` have no mesh-page opt-in yet.
- Mesh archives are keyed by the hierarchy signature only; hosts that rebake
  vertices must name the archive by their vertex content (the lunar SDK does).
- Next: Vulkan lavapipe run through the Genesis lunar flight, then Mac Metal.
