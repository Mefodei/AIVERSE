# 5.1.0 acceptance inventory

Snapshot of main `60b4269bb8dff3dc825d8a3f1a09b68ad00a0b5e` on 2026-12-20. No release authorization.
The site lists 51 roadmap rows targeting 5.1.0, including 7 done,
36 in progress and 8 planned. STRATA, VIVID and external import have
separate delivery and acceptance rows. Count each feature once.

Scope comes from docs/devlog/systems.json (target 5.1.0), mapped through
docs/agents/feature-policy.json or the same manifest ID for the four
direct network entries. For each file in the table run
`python3 tools/agents/check_feature.py --ready docs/features/<id>.json`
from a clean full-history checkout. The strict check passed one of 40.
31 have unrun checks. 35 need new evidence because tracked paths changed.
These groups overlap. A stale report does not establish a runtime failure.
Repeat the affected suites on one stable candidate before updating reports.
Do not close missing platform, publishing or permission checks by inference.

| Manifest | Unrun checks | Evidence | Strict gate |
|---|---|---|---|
| asset-license-ledger | performance, platforms, examples, publishing | repeat | open |
| ecs-planet-surface-lights | mcp, performance, platforms, publishing | repeat | open |
| flito-image-to-3d | studio, platforms, publishing | current | open |
| grass-ecosystem-traits | performance, platforms, publishing | repeat | open |
| living-ecosystem-traits | performance, platforms, publishing | repeat | open |
| multiplayer-wave-eight | publishing | current | open |
| multiplayer-wave-eighteen | publishing | repeat | open |
| multiplayer-wave-eleven | — | repeat | open |
| multiplayer-wave-fifteen | publishing | repeat | open |
| multiplayer-wave-five | publishing | repeat | open |
| multiplayer-wave-four | publishing | repeat | open |
| multiplayer-wave-fourteen | publishing | repeat | open |
| multiplayer-wave-nine | publishing | repeat | open |
| multiplayer-wave-nineteen | — | repeat | open |
| multiplayer-wave-one | platforms, publishing | repeat | open |
| multiplayer-wave-seven | publishing | repeat | open |
| multiplayer-wave-seventeen | publishing | repeat | open |
| multiplayer-wave-six | publishing | repeat | open |
| multiplayer-wave-sixteen | publishing | repeat | open |
| multiplayer-wave-ten | publishing | repeat | open |
| multiplayer-wave-thirteen | publishing | repeat | open |
| multiplayer-wave-three | publishing | repeat | open |
| multiplayer-wave-twelve | publishing | repeat | open |
| multiplayer-wave-two | publishing | repeat | open |
| project-place | platforms, publishing | repeat | open |
| replica-fields | platforms, publishing | repeat | open |
| replica-mirrors | — | repeat | open |
| replica-visuals | publishing | repeat | open |
| simd-hot-loops | — | repeat | open |
| sprite-deformation | platforms, publishing | repeat | open |
| strata-vertex-pages | studio, performance, platforms, publishing | current | open |
| terraweave-photo-foliage | performance, platforms, publishing | repeat | open |
| touch-scroll-test-timing | — | current | pass |
| transmute | — | repeat | open |
| typed-ecs-replication | platforms, publishing | repeat | open |
| video-mocap | platforms | repeat | open |
| vivid-humanoit | platforms, publishing | current | open |
| web-map-ready | — | repeat | open |
| web-parallel-bootstrap | — | repeat | open |
| web-transfer | — | repeat | open |

## Planned scope requiring a delivery decision

- Heat transfer and phase changes (`heat-phase-change`)
- Distributed world simulation (`distributed-world-sim`)
- Permanent material deformation (`deformable-matter`)
- Sound from physical contact (`material-contact-sound`)
- Spatial sound propagation (`spatial-sound-propagation`)
- Compose mechanics from a description (`description-to-mechanics`)
- Neural materials (`neural-materials`)
- A "cannot get stuck" check for maps of any genre (`map-softlock-check`)

## CI follow-up

The previous main run 50654901259 failed the runtime flag check and the Android cold start. Main 60b4269bb8 includes the generated flag reference correction. The Android fixture uses the same game APK as that failed run. Monitor Windows WebView2 activation independently of native CTest.

## Android launch acceptance

The failure on job 156309933736 delivered APP_CMD_DESTROY before
graphics initialization. The process exited with status zero and the crash
buffer was empty. .github/scripts/android-smoke.sh now reads package and
launcher from APK metadata and waits for emulator broadcasts, the home
transition and explicit launch completion. No retry or crash suppression.
.github/scripts/test-android-smoke.py covers the happy path, a launch timeout,
a dead process and a fatal log entry with a local ADB fixture.

- f5647f8900ecc10ef3790fc08506cc94b364cb06, run 50669938085, package-only resolution failed with code -91.
- 215acee4fd429396d5a6746d6599e191b438dec8, run 50670315458, explicit launch reproduced early Activity destruction.
- c98aaf840166264515cf21669e43605485625e31, run 50670774804, original APK passed launch, touch, background, resume, back and relaunch on API 34.

The original log does not prove which broadcast caused the transition.
Next check the repeat and run Mac quick before main.

The second independent Android run 50671158491 also passed on API 34.
On 0958703e51824cff824feb73192e76961f815096 Mac quick first failed
LAN advertisement (five focused and two full network suite repeats passed).
A second quick failed only animation_video_mocap_hands under concurrent
load. Its focused repeat passed in 19.77s. Retest on updated main with the
Windows handoff fix before pushing. No release or site changes.

## Studio startup follow-up

Windows job 156371458310 passed 1053 CTest cases then timed out with three
plugins awaiting the page. f8e8af844527d6a239f8e9cd6ffc4c3a317e7b53 makes
apps/studio-native/win/Main.cpp wait for AddScriptToExecuteOnDocumentCreated
completion before navigating main and floating views. Test on Windows run
50688640838. This corrects an ordering race, the logs alone cannot identify
the cause of all page timeouts. Keep earlier Windows Drop and host debts open.

## Hosted Windows Lua inspector and browser checks

On 9fcb1ba962c0b6ddd33970aead24a36393fe420f Mac quick passed all three
stages (1044 passed, 7 skipped). Earlier load-sensitive failures included
online_backend and tool_playtest. Both passed separately and in that full run.
Android 50696399218 also passed with the APK from main run 50682156298.
Chromium 156410493250 verified WebGPU, fallback and a real WebGL2 match
at 640x380 (1381 sampled colours, luminance 127). Windows 156410493505
activated all three plugins on four launches and passed panel inventory,
physical hierarchy and Rules before timing out on the Lua inspector.
2d5be41682d5c8c5efc28102ca1288ee3449f3a9 uses the disposable Windows
desktop and the existing hierarchy click for tests/studio_plugins/lua_inspector_workflow.py.
Retain existing platform debts. Check 50698863011 and repeat Mac quick.
