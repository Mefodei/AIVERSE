# Ground cover in native Studio

Tested `6f68ffd7d4d8fb3865b80a0326f1ef39665cfd6a` on
`codex/terrain-native-50-1217`. This follow-up changes the ground cover manifest
and QA records only. No engine, API, input mapping or project format change.

## Build boundary

The prebuilt Mac libraries came from `2a6189b5203e6234e02f8a9a416e73398c946109`.
Both caches use deterministic numbers, legacy models on and x86_64 Debug.
`apps/editor/core/TerrainDetailOps.cpp` and `engine/view/game/GameGroundCoverConfig.h`
are identical. Other headers differ, including animation, ECS and XR. No binary
compatibility of those unrelated changes is assumed.

The test used all three changed Studio native sources from the candidate through
a Clang file overlay on the library revision, with the other Studio sources
unchanged. The overlay contains `apps/studio-native/StudioSession.cpp`,
`StudioTools.h` and `tests/StudioSessionTests.cpp`. All five session test units
were recompiled. Both links used the same 64 existing archives or objects with
unchanged modification times and sizes during linking. This verifies the Studio
delta against the earlier backend. The full candidate build remains independent.

## Recorded checks

- `docs/evidence/terrain-cover-wk-1217.json` includes the invocation, optional
  rebuild recipe and the two binary hashes in its companion log. For a fresh
  run use an empty private `$N`, a read-only compatible Studio CMake database
  and web dependencies under `$M`, and the matching Mac libraries under `$B`.
  The recorded run reused the two freshly linked local executables.
- The full no-argument `aiverse_studio_session_tests` executable passed,
  including the inert read, missing project and baseline, stale update, change
  notification and project history assertions in `authoredEntityWorkflow`.
- A minimal offscreen AppKit host ran a nonpersistent WKWebView with
  `NestedDockWorkspace`, `ToolPanel`, `TerrainGroundCoverInspector`, the Studio
  CSS and `bridge.ts` from the candidate. A native script message handler
  dispatched the real operations to StudioSession. No fake replies were used
  for the operations under test. The first bare panel experiment inherited
  the application's 650 px minimum width. The recorded test uses the real
  floating shell layout, with all ground cover controls inside the 350 px dock.
- On a temporary lake fixture, Apply saved two model references, radius 19.5
  and a density of 0.375 on loam. Undo removed the block and redo restored it.
  A concurrent radius edit to 21 survived a stale attempt to save 20.
  A different project was rejected. Clear, confirmation, undo and disk
  readback passed. A second process reopened the file, verified the controls
  and repeated the workflow. The native panel capture is
  `docs/evidence/terrain-cover-wk-1217.png`.

The isolated host does not verify the packaged StudioHost, Metal rendering,
real model assets or game performance. Previous Chromium, C++ and MCP results
remain historical evidence. Hardware budgets, platforms, public material and
the integrator's full Mac gate remain separate.
