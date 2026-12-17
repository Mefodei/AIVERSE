# HTML5 Studio — project Lua inspectors, 5.0

Implementation began at ae10f3f9b64a1e49daecce1262afcdaaef357afd.
Final fixture and dispatch checked on the shared main snapshot
4805761486eb2bff3a91ec4f83bcbda6f0f6cefa with concurrent Studio edits.
No separate commit or publication by this agent.

## Owners and files

- `apps/studio-native/StudioLuaInspector.h` owns the bounded, project-local
  `editor/inspectors/<sanitized type>.lua` VM. This ports the sandbox and
  property path semantics from LuaCustomInspector. No old window or friend
  fixture is required. There is no equivalent handler in editor/core.
  GPU-TWIN: exempt — infrequent editor script I/O, widget and edit control flow.
- `apps/studio-native/StudioSession.cpp` includes the owner and
  `apps/studio-native/StudioLuaInspector.inc` at the extension dispatch site.
  `studio.extensions` reads the schema. `studio.contextAction` with a scoped
  inspector request inherits the native play flag and document.changed path.
  Requests require the current document epoch, revision and ordered selection.
  Writes require a declared editable widget. Lock, visibility, play and stroke
  guards precede the single MapDoc beginEdit/touched transaction. All edits
  are first applied to copies of matching entities' extra data.
- `apps/studio-web/src/types.ts`, `apps/studio-web/src/panels/InspectorPanel.tsx`,
  `apps/studio-web/src/components/LuaInspector.tsx` expose controls only in
  the unpinned edit inspector. StudioTextarea supports the type-specific Lua
  template, reload and explicit save. The Scripts screen only accepts scripts/
  and has separate simulation checks, so it cannot author these documents.
  Studio UI widgets use ordinary value editing.
  No physical bindings, file access or new bridge method. The same-type toggle
  defaults to all. Nested fields use one-based arrays.
- `apps/studio-native/StudioSession.h` pins the canonical root and lifetime
  only after a successful native project open. `apps/editor/core/ProjectDocumentJournal.h`
  accepts creation at editor/inspectors/<safe-type>.lua with a single ASCII
  stem. The native handler validates the Lua script and schema, checks
  expected source and presence under the project writer lock and uses
  ProjectFileEdits for atomic publication. Script files are saved explicitly.
  Map undo/redo applies to widget edits, not source-file saves.
- `apps/studio-native/tests/StudioSessionTests.cpp` adds creation, replacement,
  conflict, guarded paths, stale scopes, validation, play and two-entity undo/redo.
- `CMakeLists.txt` and `tests/editor/lua_inspector_sandbox_tests.cpp` exercise
  the shipped owner using real project files with a 30-second CTest timeout.
  Direct dependencies are aiverse_engine and aiverse_lua.

## Checks

- Isolated Mac CMake target with vendored Lua, Json.cpp, Fixed.cpp and the
  actual sandbox test passed 1/1 in 0.36 s. Checked raw field/global lookup,
  forbidden finalizers, bounded allocation and same-state recovery,
  instruction limit, cyclic results, deep values and numeric validation.
  Also checked input size, validation failures, callback replacements,
  nested arrays, rejection of readonly or unknown keys,
  missing and unsafe asset paths and rejection before a partial batch write.
- Initial standalone link lacked Fixed.cpp. The first run exposed a case
  mismatch in a new expected array diagnostic. Both were corrected and rerun.
- Isolated Studio Web TypeScript noEmit and Vite production build passed,
  2094 modules, large chunk warning. The scratch copy needed the shared
  type-blocks JSON and engine branding asset to reproduce the project layout.
- Independent Node inspectorActions and bridge tests passed 24/24.
- A first isolated StudioSession syntax pass saw a header and include from
  different stages (missing request method) and was stopped. Clean Mac
  clang++ -fsyntax-only reruns passed for StudioSession.cpp, StudioSessionTests.cpp
  and ProjectFileEdits.cpp.
- Isolated x86_64 journal probe passed template creation, loading, reset action
  and replacement with 9 expected refusals for stale, duplicate, malformed
  or linked paths. Initial direct link used arm64 with x86_64 Lua. Matching
  architecture succeeded with a 15.0 vs 15.6 deployment target warning.
- Chrome Playwright, real component in a 275 px panel with a synthetic
  bridge and synthetic project data. Edit Lua, template, Save, slider from
  12 to 50 and color #007fff to [0,0.498,1,0.9] passed. Only console error
  was the fixture favicon 404. This did not exercise WKWebView or native IPC.
- Integrated Mac session binary, restored from the Studio phase 3 build
  and relinked in private staging after rebuilding StudioSession.cpp and
  StudioSessionTests.cpp. Both --hierarchy-groups and the full session
  contract passed, exit 0. First run stopped at template publication because
  the earlier Hierarchy test had left a selected entity locked. The fixture
  now explicitly checks the locked refusal before clearing test flags.
  The final dispatch uses request() to enforce declared widget permissions.
  Verified the source copies of StudioSession.cpp, StudioLuaInspector.inc
  and StudioSessionTests.cpp matched the worktree byte for byte.

## Boundaries

Inspector state is fresh per request. Script globals do not persist across
requests. Nested pcall/xpcall are disabled so a script cannot catch the
instruction-limit exception. No change to the independent extensions.lua or
context_menus.lua VMs. Asset fields use the shared AssetReferencePicker plus
a text input. External changes require Reload. Stale source edits are refused.
No Mac quick, native screenshots, CI, packaging or cross-platform validation by
this agent. Rebuild all StudioSession consumers after the private layout change.

## Native integration on 336d4b37e874347a9f4dff92b8ccdd59a9cd5268

The isolated Mac application was relinked with the current Session and editor core, and its signature verified. The native WKWebView and MCP reviewer on a Road Circuit copy saved the template, reset health to 100 and changed it to 43. The new tint picker produced [0, 0.502, 1, 1]. A concurrent external edit blocked saving and the draft remained open. No document overflow at 1280 by 800. The committed test uses the same controls via project_compatibility.py --lua-inspector. This was an incremental host build. Repeat on Windows and Linux.

Looked: OBSERVED — the right Inspector shows the driver color channels, health slider at 43 and reset action. In the template frame the code area scrolls inside the panel. Images in docs/devlog/media/2026-12-17-studio-lua-inspector.
