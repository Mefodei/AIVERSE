# Lockstep panel and desync report export

Commit `802975428542643eb0c03a6b588963b5d852a66b` on
`codex/lockstep-panel-50-1217`, based on `28cff02d99f920ae61cd2ac90394cea0a81068fb`.

## Fix

The initial WKWebView inspection showed a Read button for an operation that
writes a desync file. In `apps/studio-native/StudioTools.h` the exact name now
overrides the general report suffix rule. `apps/studio-native/StudioSession.cpp`
keeps the write separate from the open-document change notification. Existing
dirty-state and undo-depth checks remain. `apps/studio-native/tests/StudioSessionTests.cpp`
checks all five operation flags. Replay verification and report comparison remain
reads. No changes to the protocol, simulation, input bindings or storage format.

## Execution

`docs/evidence/lockstep-wk-1217.json` contains the repeat command, the optional
build recipe and a digest of its log. The native binaries were linked before
recording, with SHA-256 digests in the log. For a fresh run use an empty private
`$N`, a Studio CMake command database and frontend dependencies under `$M`,
and the matching Mac build `$B` and `$GATE_LOG`.
The Debug x86_64 deterministic libraries and headless tool came from
`4191498559` after completion of the MCP target. Its executable digest matched.
The baseline differs only in records. The test and panel host both use
the changed candidate StudioSession and the current Studio headers.
The complete no-argument session test and `tests/lockstep_mcp.py` passed.

A small AppKit test host opened a nonpersistent WKWebView with the real
floating dock, ToolPanel and bridge.ts. Native requests reached StudioSession.
The fixture used a private copy of the skirmish template and recorded a
60-second headless match with seed 3. No network service or physical device
was needed. The first process rejected implicit numeric mode, applied
deterministic lockstep, undid both project history entries and redid them.
The second process read back the same project and repeated the panel workflow.

- The replay verified 1200 ticks and 60 checkpoints. A path outside the
  project was refused. Each process generated two reports at tick 400 and
  one at tick 420, with 581 sections. Equal-tick reports matched, and reports
  from different ticks were rejected as incomparable.
- Apply created report files with `changed=false`. The open map path,
  revision, scene entities, clean status, history and map bytes remained stable.
- The two inspected 820 × 1030 captures are
  `docs/evidence/lockstep-wk-replay-1217.png` and
  `docs/evidence/lockstep-wk-report-1217.png`. They show the standalone panel
  in an actual WKWebView. No full packaged StudioHost, multiplayer peers,
  additional platforms, public release or site publication was tested.
  The original `test_reports` list remains for the integrator's rerun.

Next verify the remaining platform matrix and prepare release material.
See `docs/handoff/studio-html5/lockstep-wk-1217.md`.
