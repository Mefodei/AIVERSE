# Terrain cover checks on the 5.0 candidate

Code `5f0ef0fd35827d4ab3ad8270ff723567f090472f`, based on `06cb7c20c9`.
The two roadmap entries stay in progress. The branch does not publish or merge.

- `apps/studio-native/StudioTools.h`, `StudioSession.cpp` and
  `tests/StudioSessionTests.cpp` under that directory register ground cover,
  protect writes and add an undo/redo test with missing and stale baselines.
- `apps/studio-web/src/panels/ToolPanel.tsx` and `TerrainGroundCoverInspector.tsx`
  implement the form. See `docs/handoff/studio-html5/terrain-cover-50.md`,
  `docs/terrain/AGENT_HANDOFF.md` and `skills/world/aiverse-terrain/SKILL.md`.
  `CMakeLists.txt` registers `tests/terrain_ground_cover_mcp.py`.
- Both manifests under `docs/features/` retain earlier runtime and rendering
  reports as historical evidence. Current reports cover the focused checks below.

## Executed on the clean code commit

`docs/evidence/terrain-cover-acceptance-1217.json` records the commands and log.
Use a scratch `$W` with the Studio package dependencies available, a temporary
`$TERRAIN_CHECK`, the existing standalone server in `$MCP`, a Chromium
executable in `$SEASON_CHROMIUM` and Playwright available via `$NODE_PATH`.

1. Compiled and ran `tests/view/ground_cover.cpp` with the JSON and Fixed sources.
   Parsed warnings, placement repeatability, scale ranges and density passed.
2. Both MCP manifest audits passed. The server listed 729 tools and 36 required
   families. The ground cover fixture verified both storage locations, warnings,
   model variants, unchanged history on reads, undo, redo, reopening and clearing.
   The seasonal fixture checked seven invalid updates, shared field bindings,
   painting, undo/redo, reopening and unbinding. No new server build was needed.
3. `apps/studio-web/tests/terrainSeasonForm.mjs` and `terrainGroundCoverForm.mjs`
   ran separately in Chromium using controlled bridge replies. The latter caught
   a locale reset after clearing in a context without storage. Passing the locale
   into the draft fixed it. Both forms, TypeScript, 11 UI contract tests and
   Clang syntax checking of StudioSession plus its test source passed.
4. `docs/evidence/terrain-cover-form-mcp-1217.json` runs the production ground
   form in Chromium with a forwarding adapter to a real standalone server.
   Two model variants, radius 18.5 and density 0.25 survived save, project history
   and reopening. The inspector then cleared the block. The first recorded attempt
   exceeded a five-second UI wait. The rerun waited for completion or alert and
   asserted the saved status. The adapter does not exercise StudioSession itself.

## Remaining work

Run the native `studio_session` and `terrain_ground_cover_mcp` CTests in the
integrated build and check the new inspector in WKWebView. Verify stale-project
and stale-block rejection in that host. The previous native seasonal capture
is historical. No full build, platform CI, GPU profiling or publication ran here.

Ground cover still needs native Studio, hardware performance, platform coverage
and release material. Seasonal cover still needs merged Mac acceptance and
TerraWeave, PHYSIS and NEREID review, plus its existing performance, platform
and publishing work. No completion status was inferred from the focused tests.
