# 5.1.0 acceptance inventory

[Main integration](main-510-publication.md) tested at `38fe19dd481878a118cd6de266c2e65181fb8da3` based on main `773b14710f9c5ed8d7ec6a7343a35e13c756c2af`. No release authorization.
The site lists 65 roadmap rows targeting 5.1.0, including 56 done,
one in progress and 8 planned. STRATA, VIVID and external import have
separate delivery and acceptance rows. Count each feature once.

Scope comes from docs/devlog/systems.json (target 5.1.0), mapped through
docs/agents/feature-policy.json or a matching manifest ID. For each file in the table run
`python3 tools/agents/check_feature.py --ready docs/features/<id>.json`
from a clean full-history checkout. The strict check passed 53 of 54.
Only manual MIMIC physical capture is outstanding in these manifests. All reports
are current for this candidate. This includes earlier verified platform
evidence where the feature paths still match.

| Manifest | Unrun checks | Evidence | Strict gate |
|---|---|---|---|
| asset-license-ledger | — | current | pass |
| chronos-doubles | — | current | pass |
| ecs-planet-surface-lights | — | current | pass |
| flito-image-to-3d | — | current | pass |
| fold | — | current | pass |
| forensics | — | current | pass |
| glyph | — | current | pass |
| grass-ecosystem-traits | — | current | pass |
| living-ecosystem-traits | — | current | pass |
| multiplayer-wave-eight | — | current | pass |
| multiplayer-wave-eighteen | — | current | pass |
| multiplayer-wave-eleven | — | current | pass |
| multiplayer-wave-fifteen | — | current | pass |
| multiplayer-wave-five | — | current | pass |
| multiplayer-wave-four | — | current | pass |
| multiplayer-wave-fourteen | — | current | pass |
| multiplayer-wave-nine | — | current | pass |
| multiplayer-wave-nineteen | — | current | pass |
| multiplayer-wave-one | — | current | pass |
| multiplayer-wave-seven | — | current | pass |
| multiplayer-wave-seventeen | — | current | pass |
| multiplayer-wave-six | — | current | pass |
| multiplayer-wave-sixteen | — | current | pass |
| multiplayer-wave-ten | — | current | pass |
| multiplayer-wave-thirteen | — | current | pass |
| multiplayer-wave-three | — | current | pass |
| multiplayer-wave-twelve | — | current | pass |
| multiplayer-wave-two | — | current | pass |
| nexus | — | current | pass |
| oath | — | current | pass |
| palimpsest | — | current | pass |
| parallax | — | current | pass |
| polaris | — | current | pass |
| project-place | — | current | pass |
| rating-sign-520 | — | current | pass |
| replica-fields | — | current | pass |
| replica-mirrors | — | current | pass |
| replica-visuals | — | current | pass |
| resonance | — | current | pass |
| simd-hot-loops | — | current | pass |
| sprite-deformation | — | current | pass |
| strata-vertex-pages | — | current | pass |
| terraweave-photo-foliage | — | current | pass |
| tests-tools-off-520 | — | current | pass |
| touch-scroll-test-timing | — | current | pass |
| transmute | — | current | pass |
| typed-ecs-replication | — | current | pass |
| umbra | — | current | pass |
| video-mocap | platforms | current | open |
| vivid-humanoit | — | current | pass |
| web-map-ready | — | current | pass |
| web-parallel-bootstrap | — | current | pass |
| web-shadow-fit | — | current | pass |
| web-transfer | — | current | pass |

## Fourth QA wave

[Publication verification](qa-wave-four-510.md) covered the assembled site
and all [30 local publication packages](release-510-publication.md).
Fifteen bilingual articles include 42 distinct media files. Two new browser
demos were exercised through their system pages. Publication readiness
does not imply deployment. The eight planned roadmap items below still
need a release scope decision. Merged-tree Mac quick passed. See the integration record above.

## Third QA wave

[Wave three](qa-wave-three-510.md) cleared 25 stale report references
across 22 manifests and completed both outstanding native Studio checks.
At that stage the strict gate still required [30 publication checks](release-510-publication.md)
and one manual MIMIC camera check. Eight planned roadmap items below
are outside this count. Feature compliance covered 38 manifests with no errors.

## Second QA wave

See [measurements and limitations](qa-wave-two-510.md). The 58 strict
findings comprise 25 stale report references, 30 pending publications,
two Studio checks (STRATA and authorized external import) and the
manual MIMIC camera check. No performance or MCP dimension remains
marked not run. These figures apply to the local candidate only.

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

## Windows Play investigation

Mac quick at da6e0ff3e10c588e2f2d99bf83b3a6e7c18594ed passed 1044 tests,
7 skipped. Windows job 156442858587 passed inventory, hierarchy, Rules
and Lua Inspector including edit, save, reload, slider, RGBA and concurrent
file protection. The next Play scenario timed out waiting for Pause after
migration. bcbdf93ff27fb5d6f933cfd4b9106997af87eb17 adds a visible Game
viewport precondition and state diagnostics in project_compatibility.py.
Check 50711870972, especially the staged Vulkan receipt, before claiming Play.

## Hosted Vulkan discovery

Play job 156483978531 saw a visible Game panel but the app reported a
Vulkan error and stayed stopped. FX graph preview and Effects right arrow
also timed out. The driver exported Win32 surface support but the elevated
runner's loader ignored VK_DRIVER_FILES. With owner permission only on
disposable GitHub-hosted Windows, 4de978c6ab807a8a58de26d116bbbda23c685fc7
temporarily registers the pinned manifest for the lifetime of the test
processes. tools/studio/validate_staged_vulkan.py checks path and hashes
and removes only the new value. Run 50726927518 detected Win32 surface
support and confirmed cleanup on success and a deliberately raised error.
Check full Studio run 50726874646 before accepting Play and FX.

## Workshop integration and remaining Windows views

On Windows run 50726874646 the isolated Vulkan Game surface passed
migration, Play, Pause, step 7 to 8, device rotation, Inspector, Resume
and Stop. Cleanup passed. FX still timed out before Load graph.
In 50725742225 the synthetic camera saw zero trusted right-arrow events,
even using physical scan codes. 39e9fe73da051e8ec3a72292de0e03cc8a9173bc
returns keyboard focus from the native effect viewport to its own WebView
on drag release, and targets the actual drawable when centering SpectraFX.
Check run 50738801280. No permission to release. After PR 657, 14 additional
roadmap rows target 5.1.0, including 11 Workshop manifests needing refreshed
evidence. The strict check reported 102 findings for the 54 manifest set.

Windows 50738801280 passed Game and both Vulkan SpectraFX captures, with
two verified manifest removals. The initial inventory activation and the
Effects right arrow still timed out. Mac quick at 3342020d5947a8333d641e29cd12c5c04c10683e
passed 1075 tests, 7 skipped. 809ffd3096b4ebf031da8f645c233ff91cd24c7f
drops the ineffective native focus change, opens the inventory in foreground
only on the hosted VM and forwards the logical arrow name from EffectPlayback.tsx
to InputFlow. Check Windows 50750762181 and rerun Mac quick.

Windows 50750762181 passed foreground inventory, hosted camera keys,
both FX captures and Vulkan cleanup. Play stepped 8 to 9, then lost the
read-only device snapshot during the switch to a phone. Mac quick at
2adedafe83668693b390c477998d9e0fb142988c passed 1075 tests, 7 skipped.
254d81160e6e138fcee1d2148c462160e98624e8 permits one new read on explicit
plugin ticket expiry during Lavapipe Game and device observations. All 144
mocked combinations of action, command, backend, error and second result
passed, including single delivery of commands and propagation of repeat
failure. Check Windows 50770723414 and Mac quick on the integration tree.

Windows 50770723414 passed Play and camera together, but Rules stalled
after an attempted reopen and FX could not acquire desktop foreground.
Mac quick on c234b22a57 passed with seven skips.
Stage f152bfe03d20299b1d63414d77f3132cf58f8b51 waits for the enabled
migration button in tests/studio_plugins/project_compatibility.py and
uses tests/studio_plugins/windows_physical.py without foreground acquisition
only for widget-only FX and inventory. Python compilation passed.
Windows 50734359795 failed under /WX on transitive GameCore headers.
tests/libraries/glyph_tests.cpp confines known MSVC diagnostics to that
include. Verify library_glyph and packaged Studio in Windows 50792530791
and repeat Mac quick on the squash before integration.
