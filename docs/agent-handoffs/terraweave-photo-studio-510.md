# Photo foliage in Studio, 5.1.0

Branch `feature/aiv510_photo_foliage`. Implementation `d24247db51d92ad394abea6b18ed4eae3fa3ce92`.
Acceptance sources are the photo foliage delivery record, TerraWeave roadmap item
and `docs/terrain/vegetation-authoring.md`. Mac arm64 Debug with AppleClang, Python
3.12 and local disposable projects. No external service or project account.

## Behavior

Open Terrain → Vegetation → Plant from photo. Select an image from the project
content index, review alpha or color selection and add a new type. The upper portion
can become a rounded bloom with its own material and child wind node. Preview
shows the cropped pixels and the split line. Lean is baked around the root.
Choose additional types and weight them in the existing scatter brush. Existing
InputFlow stroke and document history remain responsible for map edits. The
project history owns type insertion. Model files survive Undo for Redo and reuse.
A copied complete pack can be added in a second project without the original photo.
No change to the map schema or runtime simulation.

## Verification

| ID | Action and expectation | Result and evidence |
|---|---|---|
| F1 | Reload the native GLB, inspect mask holes, root, three tiers and normals | PASS. Direct AppleClang test with CMake flags. Rounded head verified for winding, distinct transmission, child wind and 358/84/20 triangles. |
| F2 | Studio form at 240 and 380 pixels, preview and enable Add after naming | PASS in a WebKit component harness with substituted bridge responses and a real mask. No horizontal overflow. Local captures in `$B/output/playwright/final-{compact,wide}.png`. This does not exercise the native bridge. |
| F3 | Standalone MCP registry and project lifecycle | PASS. The actual `aiversemcp` registered both operations among 728 tools. `tools/mcp/audit_registry.py` verified 36 required families. `tests/terraweave_photo_mcp.py` checked stale previews, links, traversal, duplicates, project undo/redo, map undo/redo, save, reopen and registration of a copied pack in a second project. |
| F4 | Real photo and deterministic mixture | PASS. Two imports from the same JPEG via MCP, one rounded and one crossed-card. A weighted brush with 2 bloom slots and 1 card slot placed 35 entities on a 16 × 16 flat map. The saved map contained 18 blooms and 17 cutouts. |
| F5 | UI regression | PASS. TypeScript, Vite, 529 web tests, 76 Python Studio checks with one additional skip, layer checks, contract routing, catalog and strict skill audit. First web check lacked jsonc-parser. Installing declared dependencies into the external build tree fixed it. |
| F6 | Studio session bridge, asset index, arm brush and paint, undo/redo, save, reopen | PASS. CTest terraweave_photo_studio via the real C++ session dispatcher, independent of the WebKit harness. |

The first background MCP link used a CMake graph generated before PhotoFoliageOps.cpp
was added. The link failed on registerPhotoFoliageOps. Regenerating the graph
compiled the new source and linked successfully.

## Import costs

Same [Amada44 flower](https://commons.wikimedia.org/wiki/File:Flower_on_white_Background.jpg)
as in the earlier terrain handoff, CC BY-SA 4.0, local only. 3103 × 2903 JPEG,
75 cm, bloom 82%, lean 8°. One timed desktop CLI run per size during other builds,
using `time -l`. These numbers describe host import only.

| Texture cap | GLB bytes | Elapsed seconds | Maximum RSS bytes |
|---|---:|---:|---:|
| 256 | 252916 | 3.77 | 467435520 |
| 512 | 782092 | 3.79 | 483770368 |
| 1024 | 2535756 | 4.00 | 505544704 |

## Scope

A single flower head uses a surface of revolution with repeated back pigment.
The artist chooses the cut. Foliage below it stays on crossed cards. Multi-bloom
separation, individual hidden petal reconstruction and in-app alpha painting
are outside this implementation. Use a corrected PNG for complicated backgrounds.
Use a flat map. The editor tool has no standalone browser runtime.

## Build and regression

Built `aiversemcp`, `aiverse_studio_session_tests`, `aiverse_terraweave_photo_foliage_test`
and `aiverse_terraweave_vegetation` without warnings on the refreshed CMake graph.
`ctest --test-dir "$B" -R '^terraweave_photo_(mcp|studio|foliage)$' --output-on-failure --timeout 120`
passed 3/3 in 3.41 s. Direct rerun on the clean implementation commit in
`docs/evidence/terraweave-photo-studio-d24247db51.json`.
Final web edits to handle palette refresh were typechecked and built after the full web suite.
Full desktop host and Metal capture pending at this checkpoint. CI, full Mac quick suite,
other platforms and site publication NOT RUN. Next verify actual rendering before main.

## Paths in this stage
- CMakeLists.txt
- apps/editor/core/ModelingOps.cpp
- apps/editor/core/ModelingOps.h
- apps/editor/core/PhotoFoliageOps.cpp
- apps/studio-native/CMakeLists.txt
- apps/studio-native/StudioHost.cpp
- apps/studio-native/StudioSession.cpp
- apps/studio-native/StudioTools.h
- apps/studio-native/tests/StudioSessionTests.cpp
- apps/studio-web/src/panels/PhotoFoliage.tsx
- apps/studio-web/src/panels/SceneBrushBar.tsx
- apps/studio-web/src/panels/ToolPanel.tsx
- docs/agent-handoffs/terraweave-photo-foliage-initial.md
- docs/features/terraweave-photo-foliage.json
- docs/terrain/vegetation-authoring.md
- skills/world/aiverse-terra-vegetation/SKILL.md
- tests/terraweave_photo_foliage.cpp
- tests/terraweave_photo_mcp.py
- tools/mcp/audit_registry.py
- tools/terrain/PhotoFoliage.cpp
- tools/terrain/PhotoFoliage.h
- tools/terrain/vegetation.cpp

## Metal verification and correction

On `2e3540c8a91ffbf7971610ba3b98baca7677ab7f` the changed files are
`tools/terrain/PhotoFoliage.cpp`, `tests/terraweave_photo_foliage.cpp`,
`docs/features/terraweave-photo-foliage.json` and
`docs/agent-handoffs/terraweave-photo-foliage-initial.md`.
Mac arm64 Debug CTest passed all three photo tests again in 26.19 s.
The registry audit passed. See the clean rerun in
`docs/evidence/terraweave-photo-studio-2e3540c8a9.json`.
Meadow MCP passed during the earlier regression run. The general studio_session
fixture first timed out waiting for its local agent and passed in 94.47 s with
the system temporary directory for test projects. The app build reported existing
unused captures in GameClientLivePatch.cpp and WKProcessPool deprecations in
StudioPreviewPackageWindow.h.

The initial Metal capture exposed holes in the closed flower head. The importer
now uses an opaque bloom, extends pigment beneath alpha in the flower region,
smooths ring extents and reduces depth. The leaf and stem material still uses
alpha masking. Reimported through the updated standalone MCP. The unchanged
Studio Metal renderer loaded both models from the saved map and captured seven
1280 × 800 frames with AIVERSE_STUDIO_WIND_SHOTS, including calm, two wind
states, part IDs, depth, weights and skeleton. The diagnostic reported 35 rigged
instances, 53 parts and two models. The same 82% split and camera no longer
showed holes. For this large flower 90% reduced stray petal fragments below
the split further. Put the line below the petals. If fragments remain, isolate
a longer stem or correct the PNG before import. Narrow stalks and side views
can still reveal the crossed cards.

Local-only 90% check, 120 cm, 512 px, camera `8 0.6 8 7.5 0.25 0.30`.
The original photo and derived frames stay outside the repository. SHA-256
of the native PPMs in the directory recorded by `$B/photo-frame-name.txt`:

- 0-calm.ppm `3f110cb96af65a828e7b5461828ed403ccb2245343d095aff2ee8b52df0624c8`
- 1-wind-a.ppm `61ae93cd273f771df8fdcda869f81a3e3801160ebbed8c990326b700113df88a`
- 3-parts.ppm `3d29d2165aaa173a447c6c108fbb990797a121b7cc7a034056d912bd05aa0584`

No public site update for this development branch. Before main, provide
publication-ready Studio frames, validate frame budgets and other target
platforms, and run the merged-tree Mac quick suite.
