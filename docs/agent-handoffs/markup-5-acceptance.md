# MARKUP 5.0 acceptance

Branch `feature/aiv202612161_markup_trace`. Started from
`09e7d95227f1aa4d60d589cae55d2bc1231b114e`. Merged
`67f600ec70bdb2fa0ddcb474bcec596bf4272d1b` in
`a5fc577608289c95fe1a64d444501a0aab1a2964`. Preserved both the SIMD
policy and the MARKUP prerequisite in `docs/agents/feature-policy.json`,
regenerated the site feed and checked 299 entries with no errors.
The ECS owner covers ecs-only-migration and compute-profiler. The hosted
Studio simulation profiler belongs to Studio. No shared certificate edits.

The base record has 14 open checks. Follow `docs/markup-interactive-acceptance.md`
on disposable content. Verify input, clip isolation, real captures, release
exclusion, feedback, Studio, graph and Inspector scope, performance and
dependencies. Local site materials only. No physical devices, external
agent launches or user content. Use existing owner APIs and keep the
interactive checks distinct from unit tests. Test orchestration adds no
computational kernel. No full Mac or CI run.

Plan `4f3fe431de3eba24143bcb7b28541254a56e62c2` updated
`docs/devlog/systems.json`, `docs/devlog/live/site.json` and
`docs/features/aiverse-markup.json`. Site check passed 299 entries.
Feature record passed structure only. Next run the isolated application
through the existing host event and capture paths.

## Packaged regression and checkpoint repair

Implementation `5a7b7263f053bfe4c60259a096edce83e8c225d3`.
`engine/markup/MarkupClip.h` and `apps/client/MarkupDebugHost.h` associate
a pending image with the actual submission. Expired serials lose the tick.
`tests/markup/markup_clip.cpp` passed with Clang C++20 and warnings as
errors, including delayed and expired tags. The filter is unchanged.

`tests/markup/trace_host.inc` and `tests/markup/host_acceptance.py`
run through the packaged host. The short probe passed default and
rebound drawing, historical export, redaction and resume. Cold startup
exceeded 75 seconds once. The longer scenario first tried closing before
Metal scheduled readback. Waiting for the actual pending callback exposed
a separate refusal at unchanged tick on an already paused map.
Diagnostic build only, outside source control, confirmed the save pool
count check failed with an unexpected empty VideoFullscreen pool.
`apps/client/GameClient.cpp` now passes a match to the cutscene query
only when it can have playback and fullscreen components. No registry,
save validation or REEL code edits. Procedure in `docs/markup.md`.
Next rerun the full scenario against the rebuilt CMake target.

Studio web production build passed, focused panel tests 50/50 with
zero skips. Both forbidden Release flag combinations were rejected.
`docs/evidence/markup5-bridge-mac-py312.txt` records 28 installed host
packages checked against the pinned SDK dependency graph, with installed
license file hashes. This is local acceptance inventory only. Distribution
review and other platforms remain separate.

## Paused refresh verified and local site updated

Site stage `94ea5b8e6cba50db9675306478e1c3febea0d0ab`.
Rebuilt the changed GameClient and host against cached Debug libraries.
The disposable Skirmish package passed both default and rebound runs.
Each stored all 13 requested clip frames without timeouts. Closing
an outstanding capture, reopening it, verifying a newer same-tick
presentation and restoring the previous pause all passed. This is a
short regression run, before the CMake rebuild and timed workload.

`docs/devlog/entries/2026-12-16-markup-causal-chains.json` now includes
`docs/devlog/media/2026-12-16-markup-causal-chains/overlay.png` captured on
Metal at 1280 × 760, tick 48. Inspected the actual pixels and PNG chunks,
losslessly compressed to 812038 bytes. Regenerated
`docs/devlog/live/site.json` and `docs/devlog/live/entries/2026-12-16.json`.
Local site validation passed 299 entries with zero errors. No publication.
Next collect fresh formal results on the packed Debug and Release clients.

## Current local checks

`6c0bb9d01332fa97e69f34d8ce34cd778e16356b` records tests at
`489cbd2c7fcfcf04cd4bd140697b2f210a0e6634` in
`docs/evidence/markup5-local.json` and its matching log.
The cached float and deterministic cases passed for causes, repro and
simulation profiles. Both Pulse generations compiled in syntax checks.
The 50 Bridge unit tests and five-tool SDK stdio audit passed, including
session isolation. Revalidated 28 host dependency pins and installed
license hashes. Passed 50 targeted web tests without skips, package
exclusion checks, clip, ECS, twin catalog, layers, skills and site.
Both `docs/features/aiverse-markup.json` and
`docs/features/markup-entity-trace.json` passed structure. Replacing
the pre-sync report in stages. Next record the rebuilt clients, including
full pause and clip measurements, before reevaluating readiness.

## Paired Debug clip workload

`f380cc39d5e72ebd421e376a17719736fe70dc65` records tests at
`b0ef2a2f66e1065fc868d1a8305e4feadf4ae6b2` in
`docs/evidence/markup5-workload.json` and its matching log.
Metal on Apple M3 Ultra, macOS 15.6, arm64 float Debug, packed scripted
Skirmish, map 0 default starting view, 1280 × 760 stock settings.
Rebuilt client entry point and GameClient with cached Debug libraries.
All three pairs of 30 seconds passed the functional checks. Frame wall
time in ms went from 15.253 to 29.208, 14.710 to 44.924 and 13.967 to
49.067. The log separates sampled render CPU sections and backend GPU
time from the readback wall counter. 438/438 requests stored without
timeout. Peak retained RGBA was 15617952 bytes within 48 MiB. Highest
sampled process RSS was 206656 KiB. One readback took 4233.673 ms.
Concurrent builds and memory pressure make a controlled retest necessary.
No throughput PASS. Both manifests passed structure. Next complete
production baseline and check current native test coverage.

## Packaged causal roundtrip and new upstream ABI

`5dd788fe510a1cd5c1c120d8e169efafc9dd384f` adds
`docs/evidence/markup5-probe.json` and matching log, tested
`0fdc253f4fa442d915d46b58820a92759bb6ad03`. Repaired packed Skirmish
client on the 67f600ec70 base selected the same projected candidate over
two pauses, seven script writes to Unit.hp at tick 29. Local repro stayed
private. Agent Bridge stdio accepted the task and both images with exact
frame metadata and an idempotent retry. Late Metal drawable passed.
The Controls package loaded for 90 frames. Projection grants no Inspector
authority. The isolated trace validator passed. The strict gate still
blocked on 11 base dimensions. Partial audit 4/0, strict 4/34 including
inherited ECS and Studio findings. Both diff privacy checks passed.

During the rebuild main advanced through E4.3a and navigation SIMD
to `482ab96959bd21b7e2f6d0530452719a6f6ff656`. MapGrid layout changed.
Stopped both incomplete CMake jobs on the previous tree under severe Mac
memory pressure. Neither job counts as passed. Next integrate the new ABI
and Lua flush step, use serial focused verification.

## Upstream E4.3a and navigation SIMD

Merge `d3f03ee2553fa1d3c9f84367cebd88a6fcc8fafa` integrated
`482ab96959bd21b7e2f6d0530452719a6f6ff656` including
`112732ecdb` E4.3a. The Lua delivery callbacks and upstream per-tick
flush coexist in `engine/game/ScriptEngine.cpp` and
`engine/game/GameCore.cpp`. CMake retains both the packed MARKUP fixtures
and the navigation SIMD test. Site validation passed 299 entries.
No old object files can be treated as evidence for the changed MapGrid ABI.
Next extend the existing `tests/markup/markup_causes_game.cpp` to check
both Lua stores before any checksum and replay the marked command.
Use the same in-progress roadmap and scoped manifests.

## Pre-checksum regression

`3f885f22f71a7f243da7c5fd7552a074bf811067` extends
`tests/markup/markup_causes_game.cpp`. The real capture handler now
writes a global and an entity key. Both must already be in their ECS
stores after the tick, identical with and without tracing, and unchanged
after hashing. Command, event, Lua delivery, field change and replay
checks remain. Clang C++20 with warnings as errors passed syntax for
both numeric modes. Serial arm64 rebuild is running. Runtime acceptance
of this new assertion still requires a matching GameCore build.

## Upstream catalog failure and integrated 5.0 baseline

Report commit `e10ceb5a400cce7d7618cc8b5bdcc90c7880dcff` records
`d52a38ffa0f122a0b5565e339a16263f176c0535` in
`docs/evidence/markup5-e43-local.json`. Both numeric modes and both Pulse
and E4.3a syntax checks passed before the catalog guard failed.
`engine/nav/GridStepMasks.h` declares an exemption missing from
`engine/compute/ComputeTwinCatalog.h` on both 482ab96959 and the new
integrator snapshot d43151bdff. No gate or shared manifest edits.

The integrator has already squashed both host fixes, local evidence and
site through the preceding sync. The integrated snapshot changes ECS.h,
GameCore, ScriptEngine and Save. Retarget the focused build before
accepting the new per-tick regression. Keep the failed report separate.

## Integrated 5.0 handoff boundary

Merge `de5754175c05685c19f5650d52d2627b9e9e3f72` brings
`d43151bdffd221e29178d9a7059c2a99e1f1d7a2` into the feature branch.
Verified that `tests/markup/markup_causes_game.cpp` and this handoff in
the squash matched 12862caa3e, retained the newer regression and notes,
and verified identical MARKUP prerequisites in the combined policy.
Regenerated the feed. Site check passed 310 entries, generated files
identical to the integrated snapshot. Shared manifests, client changes,
media and feature policy match the integrator. Only test, failed report
and notes differ. Run the new E4.3a regression against this integrated
ABI. The pre-integration reports describe their tested revisions only.

## Integrated Studio web and Bridge verification

`a6c53a1750bb15485c51815bffe1ac8e7b7e0fc1` records tests at
`1d13e2efca67e21feb5395060bdefb714cb6a268` in
`docs/evidence/markup5-integrated-bridge.json` and matching log.
Current web production build passed with 2090 modules, 50 panel tests
passed without skips, 50 Bridge unit tests and five-tool scoped stdio
audit passed, 28 license digests checked. ECS reported no new findings,
skills validated 340 entries and 26 intents. Layers and 310 site entries
passed. Both manifests passed structure and the partial delta audit
against d43151bdff passed 2/0. Previous reports retained as historical
evidence. Rebuild the runtime before renewing the native test verdict.

Separate rerun of `tools/compute/check_twin_catalog.py` on d43151bdff
with this branch's test delta failed on missing catalog entries for
`engine/game/Lanes.cpp`, `engine/game/Routes.cpp`,
`engine/game/ScriptApi.cpp`, `engine/nav/GridStepMasks.h`,
`engine/render/MobileGlslPolicy.h` and `engine/view/SceneHistory.h`.
Coordinate those with the shared catalog owner. No exclusions changed.

## Integrated numerical coverage

`8929b3a192312c16366b69a8c53153212540669b` adds
`docs/evidence/markup5-integrated-numeric.json` and matching log, tested
`bae708a3d5ee1c106089dfd8b37a4637469fdeb2`. Recompiled the relevant
arm64 simulation, replay and test sources for both numeric modes. Causes,
repro and simulation profiles passed twice. Both 601-tick runs retained
512 nodes and exported 46661 bytes. Pulse v1/v2 and E4.3a fixture syntax
passed in both modes. CMake markup_causes passed 1/1. Both manifest
structures passed. Next run the GameCore fixture with actual scripted
delivery on the integrated ABI.

## 2026-12-17 · E4.3a acceptance and handback

`8a5481296984362c5b569aebb1d6ca39f90dbc83` records tests at
`404c43d5db5405ff43187dec126aa072c2942607` in
`docs/evidence/markup5-integrated-game.json` and matching log.
The arm64 Debug GameCore build and serial CTest passed 2/2. Command
28763 at tick 1 led to captured, then the Lua handler changed Owner.player
from 2 to 1. Both script stores had the key before checksum, control and
observer matched and replay reproduced the causal report. The isolated
trace validator passed. Partial audit 2/0, strict 2/24 against 08bcf4323d.
11 open base checks, including Studio gesture and approval workflow,
Inspector, graph preview, production baseline and device coverage.
No edits to other owners' manifests. Both path scans and diff checks clean.

The integrator already included the host repairs, first packaged checks
and both local frames in d43151bdff. The delta is the E4.3a test and
evidence. Additional serial native fixtures are building. No full Mac
quick, phone, publication, CI or external agent launch here. Main gate
remains with the integrator. Next assignment is the 5.0 SDK/package
compatibility pass in the two dedicated repositories.


## Integrated native checks, E4.3a

Evidence commit `a36c0de9addb1c75792e4dd46d0f8bfc5695abdf` tested
`d04cca824284920aa038325b79298aa7f7b9128b`. Both MARKUP manifests
reference `docs/evidence/markup5-native.json` and its checked log.
Serial Mac Debug CTest passed all 37 selected tests in 151.04 seconds,
including the Lua flush and replay, both Metal fixtures, shortcut and
drawing input, the Studio panel and capture tests, live object edits,
video playback, simulation and SIMD. The native API check is recorded.

The portable build initially failed compiling the LivePatch fixture.
It assumes a compile-time AIVERSE_TEMPLATES_DIR. Rebuilt only that
target using its generated make rules with the developer macro set
to a relative test-templates link to the installed official fixtures.
Portable builds still need that override for this test. No production
or shared LivePatch edits. The integrated packaged host and Vulkan
were excluded. Dedicated test executables may be relinked from cache.

Partial audit passed for both manifests. Isolated trace validation
passed with Git evidence. Strict audit returned 22 errors including
10 open base dimensions and the dependency chain. The next acceptance
step is the current-ABI packaged client and native Studio approval
workflow. Device checks and the merged Mac gate remain separate.

## 2026-12-17 — Baseline acceptance on the local 5.0 integration

Branch `codex/markup-accept-1217`, tested `2a6189b5203e6234e02f8a9a416e73398c946109`.
Evidence commit `a8cd1ab1fd3a0c3b421cc5e322a8ba18d69752e7` updates
`docs/features/aiverse-markup.json`, `docs/evidence/markup5-accept-1217.json`
and `docs/evidence/markup5-accept-1217.log.txt`. No client, API or save changes.

Ran `python3.12 -B tools/agents/evidence.py --id markup5-accept-1217 -- bash -ec …`.
The JSON stores the full command. Use an isolated HOME, TMPDIR and scratch
directory D on the build volume, SDK for the installed Python 3.12 Bridge
environment, MBUILD for the integration build and b for the previous MARKUP
build root. Ran the existing binaries directly in scratch. The two Studio input
and capture-generation binaries came from the earlier Debug build described
above. Their fixtures and panel input host have no diff since d04cca8242.
All 25 executables passed with SHA256 checked before and after each run.
This identifies cached binaries without claiming a fresh build. The 50 web
tests and five notices tests passed. Checked 28 Mac host package versions,
license expressions and digests. Windows requires pywin32>=311 separately.

The Workspace registry held 729 names and all 36 required families.
`build_start` refused unapproved Release and protected MARKUP combinations
without starting a build. The separate scoped Agent Bridge SDK passed all
five MARKUP calls and isolation checks. The unmodified required Workspace
audit with `--feature-manifest docs/features/aiverse-markup.json` returned 1
for those five names. The diagnostic runner checked that precise failure.
Its exit 0 does not certify the failing combined registry. The original
InputFlow bypass is gone. Keep interactive G1–G3, S1, O1–O3 and A1–A4,
clip switching during pending feedback, rendered graph rollback, integrated
packaging, production workload and other platforms open. See
`docs/markup-interactive-acceptance.md`.

Structural check and `python3 -B tools/agents/audit_compliance.py --base 2a6189b520 --allow-partial`
passed. `python3 -B tools/agents/check_feature.py docs/features/aiverse-markup.json --ready`
returned 1 with 10 open checks and four stale earlier reports. CI, full Mac
gate, device and publishing NOT RUN by assignment. Next fix server ownership
in the registry audit and reproduce against all three mixed or Bridge manifests.
The separate McpAuditTest fixture also omits Studio preview refusal metadata,
causing two of its three tests to fail before feature checks run.

## 2026-12-17 — Studio Metal capture repair plan

Branch `codex/markup-accept-1217` fast-forwarded to
`6f68ffd7d4d8fb3865b80a0326f1ef39665cfd6a`. The available integration
build has Studio disabled. Debug Studio with generated native identity
78c8b6609456 and a disposable Controls project from the new branch passed
Scene capture and local History, but its first tagged Game readback was
refused. The capture and Metal sources match both revisions. Scope a
readable drawable to the requested render before beginFrame, inherit the
live UI requirement on exit and retain serial, epoch, tick and size checks.
Test the owner and repeat the native interaction using a private relink.
No network agent, user project, clipboard, publication or camera.

## 2026-12-17 — Exact Game readback in Studio on Metal

Code `422efc705c3d3014a843d18cd73a43bf7ce2224e`, report
`3200b456dafec534712b25e77d71ffee7f89f6f3` on
`codex/markup-accept-1217`. Base `6f68ffd7d4d8fb3865b80a0326f1ef39665cfd6a`.
The original Game capture reported "Tagged Game readback failed or did
not match the requested frame." Metal normally acquires a framebuffer-only
drawable. Requesting a copy after drawing can delay it to the next serial.

`apps/studio-native/StudioGameSurface.cpp` uses the scoped helper in
`apps/studio-native/StudioMarkupCapture.h` to prepare a copyable Metal
drawable before the first pass of the requested frame. It restores the
current UI requirement on exit using the new internal read-only
`HostedClient::uiReadsScreen()` in `apps/client/HostedClient.h` and
`apps/client/HostedClient.cpp`. Exact frame validation, GPU retirement,
capture slots, asynchronous delivery, approval gates, wire format and
save files are unchanged. Updated `docs/markup.md`, the MARKUP manifest
and `tests/markup/markup_studio_capture.cpp`.

### Actual binaries and test boundary

The available 2a6189b520 integration cache has Studio disabled. Used
the idle macOS arm64 Debug Studio cache with native identity 78c8b6609456,
local Object enabled, unchanged on disk. Ran the failing original first.
For a private relink compiled only StudioGameSurface.cpp and HostedClient.cpp
using that cache's flags.make definitions, includes and CXX_FLAGS, with the
four changed C++ files as the first include root. Substituted those objects
in the existing Studio link.txt command, redirected output to a private
application and used the original read-only resources. Original and
replacement SHA256 values are respectively
`a02d01fb1c0b4b2e5412c05e1dd26be079d3ffa1ea52d8f67d7fc20de9601f7b`
and `16a4e7cdc039efca9aef0034352fa7a02f6478a6e9b0fb8d73b27d77571191f6`.

The four edited sources originally matched 78c8b6609456. So did StudioHost,
the Mac shell, GfxMetal, the Controls fixture and the portable readback test.
All other objects and the embedded build identity still come from that cache.
`git diff --name-only 78c8b6609456 6f68ffd7d4` lists the complete 1,227-file
difference, including GameClient layout and UI/debug input, client effects,
video, LivePatch, match startup, lobby, StudioSession and StudioTools,
renderer changes and MarkupCauses' trace field rename. This is a focused
regression replay. The full current application was NOT built. Also ran
`clang++ -fsyntax-only` for both edited units with current checkout headers
and the generated compiler options, with and without NDEBUG. All four passed.

### Actual checks

Ran `python3.12 -B tools/agents/evidence.py --id markup5-studio-metal -- bash -ec …`.
The complete recorded command and log are in
`docs/evidence/markup5-studio-metal.json` and its matching .log.txt.
The portable test passed 80 checks each in Debug and NDEBUG including
the rejected next serial. The local temporary WebKit driver and native
launch helper are fingerprinted in the report. They are outside the tree.
The portable test is the checked-in regression. To repeat the scenarios
follow `docs/markup-interactive-acceptance.md`. This run used
`python3.12 -B tools/markup-prepare-acceptance.py --root "$SCRATCH"`,
isolated profile and agent link, and
`"$STUDIO" --dev --no-focus --listen "$PORT" --project "$PROJECT"`.
The native dev page served on loopback called the typed host operations
directly through WKWebView. It used the real Metal surfaces and InputFlow
samples. It did not drive physical pointer focus or the production React UI.

* Scene and Game captured 710 by 460. Both cancelled a drag, rejected a
  stale drawing serial, wrong lease and invalid point, previewed four
  tools, replaced the draft with three, rejected the old preview, redacted
  text and changed the checked PNG region to opaque black. Resized Scene.
  The project map hash and executable stayed unchanged.
* Game rejected stepping during capture. Refresh on tick 2 moved from
  serial 45 to 140 and rejected the old draft and save. Close during
  capture resumed the running game. A previous pause persisted at tick 9.
  Restart replaced epoch 3 with 7 and rejected the old frame.
* After Stop both History entries matched the reviewed text and image
  byte for byte. Prepared a text-only redacted request and verified no
  agent submission. The visible scout's bounds produced zero certified
  references and "Marked-pixel ownership: unavailable in Studio for this
  frame." Inspect refused the uncertified reference. O1–O3 remain blocked.
* Physical UI undo, letterboxing, focus loss and resize during a drag,
  uncontrolled match rejection, clipboard, dialog export, confirmed edits,
  external agent run, fresh recheck and retention remain NOT RUN here.
  No full Mac, CI, device or publication was requested for this stage.

Structural and partial audits passed. `python3 -B tools/agents/check_feature.py docs/features/aiverse-markup.json --ready`
returned 1 with nine open dimensions and five stale earlier reports. Next reproduce the confirmed
capture on an integrated Debug Studio and inspect why this Controls frame
offers no certified owner. Keep conservative ownership rejection in place.

## 2026-12-17 — MARKUP pending request and dependency review

Stage `505d4ede0fec676aa3de461f112f3433bd6a1bf3` on
`codex/markup-check-436b` records tests at
`436bba4ec1f43c7f6c31c78a6a895fb5c1e35a43`. Outside docs the
tree matches `4412f941cb7e3615a29ba7c3eb36533d44fe319f`.
Files are `docs/features/aiverse-markup.json`,
`docs/evidence/markup5-integration-436b.json` and its matching
`.log.txt`. No production changes. The report contains the exact
`python3.12 -B tools/agents/evidence.py --id markup5-integration-436b -- bash -ec …`
payload, fixture extension and binary digests.

### Debug client and two local transports

* The first private link used stale ComputerPlayer callers and failed.
  The successful link used the 4412f941cb integration archives and
  `aiverse_hosted_client` objects. Built only `apps/client/main.cpp`
  and `ClientSplash.cpp` separately. The older CMake client target
  supplied a link recipe and app metadata only. Omitted separate
  actor and voxel hosts and disabled the neural voices definition.
  The resulting x86_64 macOS Debug test client uses bundled test
  content, a loopback-only Bridge identity and the trace test define.
  No production app or Release behavior is inferred.
* To repeat, use the scripted skirmish pack from the procedure in
  `docs/markup.md` and the test include overlay in the report.
  The first test extension set a second comment apart from the UI
  buffer and failed its assertion after the form synchronized.
  The recorded extension uses the actual form text and checks its
  exact value after an attempted frame switch.
* `tests/markup/host_acceptance.py` passed default and rebound
  InputFlow controls. At 1280 × 760 each run stored 12 of 12
  requests with zero timeouts. The temporary server accepted only
  a loopback TLS hello. The real DeviceClient had a synthetic
  restored session and an outstanding send. Selecting history
  returned the required refusal and preserved the frame, tick,
  three strokes, comment, repro choice and pixel mask. Disconnect
  allowed entry into history, scrubbed local export, live return
  and paused refresh. This tests an in-flight request. No data
  reached a remote server and no TLS trust settings changed.
* Independently `tests/markup/trace_host.py` observed eight script
  writes to Unit.hp at the second pause (tick 17). Selection was
  a projected candidate. The local MCP device retry was idempotent.
  Agent readback matched the task, frame and both PNGs. No external
  agent, clipboard, camera, microphone or user project was involved.
* 24 native tests passed with unchanged binary hashes. All 50
  Studio web tests, six Bridge store tests and five notices tests
  passed. Graph checks exercise the existing adapters and PRISMA
  fixtures. Rendered graph edits through a real proposal are open.

### Host SDK and notices

The 28 Mac Python 3.12 pins and license digests matched.
Linux marker evaluation selected the same metadata. Windows
added `pywin32>=311` via MCP. Checked the minimum version's
[PyPI release metadata](https://pypi.org/pypi/pywin32/311/json) and
`pywin32-311-cp312-cp312-win_amd64.whl` SHA-256 without running
Windows code. The wheel metadata says PSF. Its archive also carries
the LGPL 2.1 text in adodbapi and redistribution terms in win32,
pythonwin and win32com. The report lists each digest. The generated
portable Bridge package contained just two JSON files and one skill.
The SDK is installed separately. Actual Linux and Windows resolver
outputs, installed license files and delivery remain unverified.

### Remaining acceptance

Structural and partial audits passed. The strict check returned 1
with nine open dimensions and six older stale reports. The recorded
Debug run does not establish physical Studio focus transitions, a
remote proposal awaiting approval, Inspector ownership, Release
exclusion, performance budgets or acceptance on other backends.
Next rerun the MCP and portable Studio checks against the current
sources. Keep the scope of any older Studio binary explicit.

## 2026-12-17 — Repeat Workspace, Bridge and Studio checks

Stage `b1e11cbd2ae5ffe629236e5cb629753b4e1c4e9e` on
`codex/markup-check-436b` records tests at
`544fae08712994d1083a3808bd9cf8c1285a37b1`. Production files still
match `4412f941cb7e3615a29ba7c3eb36533d44fe319f`.
Updated `docs/features/aiverse-markup.json`, with commands and logs
in `docs/evidence/markup5-mcp-4412.json` and
`docs/evidence/markup5-studio-4412.json` and their matching .log.txt files.

* `python3.12 -B tools/agents/evidence.py --id markup5-mcp-4412 -- bash -ec …`
  checked the exact integration Workspace binary before and after the
  run. The same pinned SDK served the other owner. All 25 tool references
  in three manifests resolved. Both invalid Release combinations were
  refused, role isolation and synthetic feedback passed, absence of the
  SDK returned 2 and all five registry regression tests passed.
* `python3.12 -B tools/agents/evidence.py --id markup5-studio-4412 -- bash -ec …`
  rebuilt the portable capture test only. Debug and NDEBUG passed 80
  checks each. The independent WebKit run used the same older private
  Studio binary from the 78c8b6609456 relink, with four matching overlay
  files and unchanged helper hashes. It confirmed redaction, cancellation,
  refresh at tick 2, prior pause preservation, retired lease rejection,
  History and redacted review without launch. The visible scout still had
  zero certified candidates. Inspection correctly refused. No acceptance
  of integrated Studio, physical focus, inspector edits or an agent launch.
* Removed only the five new temporary test binaries and objects after
  checking their identities. Reports and source fixtures remain intact.

Structural and partial audits passed. The strict check returned 1
with nine unverified dimensions and four earlier reports differing
from the current sources (integrated Bridge, numeric, game and native).
Next rerun those workloads when a matching cache and space are available.
Use a full current Studio to investigate the missing certified owner
without relaxing Inspector refusal.
