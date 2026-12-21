# Workshop checks on 5.2.0

Base 2cefd85e4e1a103b70cf98de0a98b2e75de95e66. The native Workshop retained the previous runner's Record move prompt after view.select changed to the witness. The next click checked the selection, but a round trip could restore a stale target request. Cancel the request when the current selection loses eligibility. Check both the native HUD and command boundary. Keep device, server, tool and browser evidence separate.

## Plan selection cancellation and expanded Workshop checks · e6506dce0b92274e31fb0153d3811b526a3df797

Updated docs/gameplay/mechanics-5.2.md, docs/features and this delivery record. The original HUD showed the stale hint on ticks 12 and 22. All eleven manifests passed structural checks. Next cancel invalid requests in selection cleanup and test the command boundary and live client.

## Cancel targeting when the selected command source changes · d387b7ce44e85b5f99a8229372d6f700c258fac2

apps/client/GameClientInput.cpp and ScriptCommandInput.h now reconcile targeting with the cleaned live selection. tests/libraries/mechanics520_input_tests.cpp covers owner loss, changed and empty selections, non-targeted definitions and invalid indexes. The original HUD retained Record move on ticks 12 and 22 after selecting Witness. The rebuilt arm64 Metal client cleared it on both ticks. The Float x86_64 input test passed. Both hosted client runs accepted all 19 cards with separated toggles.

New failure and next step in docs/gameplay/mechanics-5.2.md and docs/features. Rapid toggles generated three commands for two presses in two mouse and two touch runs. The standalone replay recorded seq 1, 2 and 3. Remove the duplicate HUD activation and check the actual hosted client.

## Dispatch each HUD card activation once and test mouse and touch in Workshop · ef688c539343ab012fc69da3927fb3c198177872

engine/assets/ui/hud.rml now invokes each action on click only. The extra double-click binding on the automatic card grid, tools and top actions delivered another order on the second click. No new timer or input mapping. tests/render/mechanics520_controls_frame.cpp, CMakeLists.txt and examples/native/mechanics520/README.md add repeatable hosted-client checks for the native Workshop build on Mac.

The original rapid case failed twice each with mouse and touch. The standalone recording showed fold_toggle at ticks 6, 10, 10. The same run on the corrected HUD produced ticks 6 and 10 only. Two rapid damage clicks left HP at 70 and 90. Even two presses during one frame produced only two commands. Five standalone playbacks, including the original triple dispatch, replayed through tick 12. The initial focused run of client_controls_frame, mechanics520_hud_mouse and mechanics520_hud_touch passed 3/3 on Metal with real picking and 20 accepted commands per Workshop run. The test received formatting and a device argument guard after the first run. Run it again in the combined matrix.

The first broad build with tools disabled stopped on editor-only event names in tests/tests_editor.cpp. The official Mac test configuration includes tools. Retry with those dependencies enabled. This is a focused development check, not release acceptance.

## Record Workshop device, failover and Mac test results · 80c754dd19c11ef3e6cc3ce39733fe5c41057c60

docs/evidence/mechanics-520-qa/README.md indexes the device frames, replay and server logs. docs/evidence/mechanics-520-qa.json and docs/evidence/mechanics-520-qa.log.txt record clean 3dd7b3792372c82a47edb195d71e46cd3950399a. All eleven docs/features manifests reference that run. With tools enabled 56/56 selected Mac tests passed including 280927 core checks and both HUD tests. Replay matched 160/160 checkpoints. Android Chrome exercised all eleven scenes and published TRANSMUTE. WebKit and the iOS simulator reported WebGPU unavailable, and TRANSMUTE put its explanation below the initial viewport.

The corrected client recovered with matching HP on two Metal clients in attempt 06 through tick 220. Attempts 02, 03 and 04 failed different recovery checks. A separate in-memory database probe reproduced older checkpoints replacing newer ones. Causality is unproven. Next compare history and same-tick game state across handoff and investigate the ordering of snapshots, then repeat device and remote testing. Neither release acceptance nor the full main gate is claimed.
