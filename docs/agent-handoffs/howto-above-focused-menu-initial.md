# How to play opens above the main menu and the pause modal

Branch `fix/howto-above-menu`, base `main` at cec3f65ba5. Code commit d1281b50f6.

## Problem

"How to play" opened from the main menu or the pause modal appears under that menu. The press focuses the menu button,
and RmlUi (`Context::OnFocusChange`) pulls the focused document to the front when its z-index is automatic. Loading
`howto.rml` last does not help after that.

## Change

`howto.rml`: the body has `z-index: 1`, so it stays above documents with an automatic z-index. While the window is closed
the body still lets the pointer through.

## Evidence

`aiverse_ui_viewport_tests` loads the shipped `howto.rml` and `theme.rcss`, focuses a menu document under it and opens the
window. On Windows it fails without the fix (`How to play opens above the focused menu`) and passes with it. It also
checks that a closed window lets the pointer through.

## Not run

Linux, macOS, iOS, Android, web, the Mac quick gate. No new device check with this fix.

## Next step

Review; squash into main.

### Mac hit tests, 2026-12-16

Commit d66698466ce4ab06500664017bdaca43ae921632 updates
`docs/features/howto-above-focused-menu.json`.
At 719caec4486b83f0328e809698943613cfa5d0e5 the Release Mac viewport suite
passed twice in 9.85 and 2.57 seconds. The latter is recorded in
`docs/evidence/howto-menu-mac-625.json`. This checks the focused menu
with the actual RML and theme and checks the closed overlay for pointer
pass-through. No phone run or standalone demo is claimed.

The partial audit passed. The strict audit still has 210 inherited
diagnostics and four diagnostics for publication, its dependent checks
and the premature done state. Next, capture the client window, verify
the devlog and run current CI and the combined Mac quick gate.

### Client capture on Mac

Commit 293be00adcae5f0a641006a195936660cc23134f adds the bilingual
`docs/devlog/entries/2026-12-16-ui-howto-menu.json`, engine capture,
feed and status records. Built aiverse_client in Release at
4461d4808258f5fb70787ba8cc633ae8b7c40a3c. With AIVERSE_BACKGROUND=1,
AIVERSE_EXIT_AFTER_FRAMES=900 and AIVERSE_SCREENSHOT set, the Mac Metal
client used the mushrooms template and --lang ru --size 1280x800 --howto.
The first 240-frame Russian capture still had the splash. Frame 900
shows the entire help dialog above the dimmed menu. The PNG encoded
by tools/visual/compare.py has identical RGB pixels to the client PPM.
The separate English skirmish capture showed missing arrow glyphs and
was not selected. No phone or paused match capture.

Site check passed for 295 entries. Only this unmerged feature's new row
is in progress. Published release history remains unchanged. Partial
audit passed, strict audit reported 210 inherited and three publication
diagnostics. Sync main, check site publication after integration and
verify the complete combined Mac tree.

### Integration with main 25a0faacfc, 2026-12-16

25a8ad6650476674ebfa77e4269d00022e8762e4 preserves both roadmap records,
the new acceptance links and the devlog feed. Site validation passed
with 299 entries. The old report was stale after CMakeLists.txt changed.
Rebuilt the Release viewport target in the same Mac tree. The test passed
in 1.19 seconds. Commit 2ed4bd70ccf897af40f1aec68fc95904b596a5a0 updates
`docs/features/howto-above-focused-menu.json` with
`docs/evidence/howto-menu-sync-625.json`. Partial audit passed. The three
strict diagnostics concern pending publication. The frame is from the
previous revision. Check the combined Mac gate, CI and publication before
calling the feature delivered.

### Integration with main e281cf2f4e, 2026-12-17

7ecfa238e79915877a8d8c2ff8028316479003c8 incorporates e281cf2f4e3e3b281e896bc5e2e91577bd3e31bd. Preserved the two sets of site entries. Site validation passed for 311 entries. Rebuilt the Mac Release viewport target. Its CTest passed in 1.00 s. 2e95861bbd9ecb500683b3a668ffc064a6718b19 records docs/evidence/howto-menu-sync-625-50.json. Partial audit passed. Three strict diagnostics remain around publication and readiness. The earlier capture remains historical. Current hosted CI and combined Mac quick are pending.
