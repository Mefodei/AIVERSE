# Studio Terrain cover acceptance

Baseline `06cb7c20c9` includes main. Both roadmap entries are in progress for 5.0.
The existing season inspector edits bindings owned by PHYSIS and NEREID.
The separate GameView block controls visual ground cover.

1. Add the existing ground-cover operation to Terrain with a localized inspector.
   Read the effective block and keep native warnings, model variants and custom keys.
   Guard edits against stale projects and changes made since the last read.
2. Check both forms with browser automation. Verify both operations, undo,
   redo and reopen with the standalone server on temporary projects.
3. Record focused proofs separately. Keep native host acceptance, large-map
   GPU budgets, owner reviews and unsupported platform claims open without evidence.

## Inspector implementation and acceptance

Commit `5f0ef0fd35827d4ab3ad8270ff723567f090472f` on
`codex/terrain-cover-acceptance-50-1217` adds a section to the existing Terrain
panel. Studio UI fields edit project-relative model paths, layer IDs, densities,
scale limits, slope, sink and shadows. Add or remove rows before applying.
Clearing the whole block requires confirmation. Reload discards a local draft.

The host uses `studio.ops` and `studio.op`. A read of `terrain_ground_cover`
returns a native JSON baseline including the effective source. Before dispatching
a replace or clear, StudioSession checks the project and compares that baseline
to the current Workspace response. Ordinary form controls add no input bindings.
No change to the runtime, simulation or renderer.

Chromium rendered the React form in English and Russian. The 320 px capture
`docs/evidence/terrain-cover-ground-inspector-1217.png` is from an isolated
browser fixture after the real MCP process reopened the project. Its bridge
adapter is test code. This is not a native shell or game rendering capture.
See `docs/agent-handoffs/terrain-cover-acceptance-1217.md` for tests and limits.

## Native Terrain dock follow-up

`6f68ffd7d4d8fb3865b80a0326f1ef39665cfd6a` passed the focused StudioSession suite
and a real WKWebView workflow in a temporary 350 px floating dock. The fixture
uses the current React panel and native session with libraries and matching
headers from `2a6189b520`. See `docs/agent-handoffs/terrain-cover-wk-1217.md`
for the scope, capture, compatibility and remaining gates.
