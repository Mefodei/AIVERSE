# Studio Lighting and virtual sun shadows

The [interactive report](../evidence/vsm-studio-wk-50-dec17.json)
and [panel capture](../evidence/vsm-studio-wk-50-dec17.png) are in
`ab20ebb9b148e919c7893c945b074ea8dfd91a57`. Tested the clean checkout
`6f68ffd7d4d8fb3865b80a0326f1ef39665cfd6a` on macOS with a single
offscreen, nonpersistent WKWebView. Only local disposable projects were
opened. No engine, test threshold or publishing change.

## Scope of the run

The probe hosted the real nested dock, LightingPanel and PropertyField from
`apps/studio-web/src`. A main-frame-only handler forwarded the allowlisted
operations from `bridge.ts` to native `StudioSession::dispatch`. It supplied
the project path, snapshot-derived dirty state and current graph document
epoch in the same way as StudioPanelRenderer. The test drove the DOM controls
and checked native state independently. It covers the Lighting inspector,
not an entire packaged Studio application or in-game shadow admission.

The executable used the existing Mac Studio test objects. Their VFS overlay
for StudioSession.cpp, StudioTools.h and StudioSessionTests.cpp matched the
candidate byte for byte. The linked libraries and remaining ABI were from
`2a6189b5203e6234e02f8a9a416e73398c946109`. The report records the probe
binary hash and includes its build command. Reproduction requires the aligned
Studio object set and web dependencies in `H`, the matching Mac build in
`B` and an isolated scratch folder in `U`. The native fixture was linked
once before recording and reused unchanged. A rebuilt executable with
different input bytes requires fresh hash verification.

## Results

Grid and world-space maps each passed a new session and a separate process
reopen. The panel began with inherited project settings, accepted split mode,
rejected fractional and out-of-range job counts (2.5 and 33) and refused a
stale document epoch. A change from 16 to 8 survived undo, redo, clearing the
override, undoing the clear, Save map and reopening. The saved JSON contained
split and 8. The project still contained combined and 9. Mode, budget, reload
and save all fit the 390-by-1060 panel. All four final screenshots had the
same SHA-256, so one is retained.

An initial grid fixture used a root-level map. Native coordinated save
correctly refused it. Using the supported `maps/lighting.json` path and
waiting for the asynchronous save resolved that fixture error.

## Next checks

Repeat the earlier CPU, Metal and MCP reports on a matching build before
strict acceptance. The prior candidate's changed owner paths make those
three reports stale here. Finish the production host and workload checks,
other platforms and publication separately. The panel screenshot proves
the property editor only.
