# 5.0 combined verification, 2026-12-16

First candidate `df13c022c641866347f1e9164c4ed052d5035eab` on
`codex/verify-5-stages-1216` combines the following branch records with main
`5e16bb0805`. Source paths are listed in the corresponding feature manifests.

- `383ff885af` REEL platform recording, track edits and playback
- `e66f464076` project format migration preview in Studio
- `98b4b001fe` Gaussian scene import
- `90f03708d6` LIQUA lattice solver

Mac `./run-tests.sh --quick --debug-info none --jobs 6 --ctest-jobs 6` with
the external build directory compiled. CTest took 1518.54 seconds. 981 passed,
seven skipped and one failed. See `docs/evidence/combined-5-dec16.json`.
Layers report zero inversions. Twin, skills, ECS debt, numeric and site checks
passed. There is no release or main acceptance from this run.

`tool_playtest` classified all three fake processes as hangs before tick zero
with its three-second limit. A direct retry during the concurrent build also
failed. Once the parallel phase ended, the direct run passed both cases in
3.924 s. On the same build, `ctest -C Debug -R '^tool_playtest$' --repeat
until-fail:3 --no-tests=error` passed three times (5.57, 4.26 and 3.73 s).
The deadline and the crash and hang assertions were unchanged.

Next: combine the later branch handoffs, schedule this timing-sensitive test
apart from simultaneous CTests and repeat the full Mac gate. Run platform CI
on the combined branch. Keep incomplete areas in progress.

## Scheduling and second intake

Stage `6e560886b3ecb8f6f66e63a4612a296b51b7660c` in
`codex/verify-5-stages-1216` adds RUN_SERIAL to the existing CMake registration
of `tool_playtest`. The process time limit, runner, fake fixtures and assertions
are unchanged. CMake configuration passed. CTest JSON showed RUN_SERIAL and
`ctest -C Debug -R '^tool_playtest$' --repeat until-fail:3 --no-tests=error`
passed 3/3 in 3.85, 3.88 and 3.86 seconds.

Combined locally through `c8c33243ada0eb61a7c9a67266933f3b2ce8a19c`:
`c0d4cdf263` Studio, plugins and old names, `172a770210` scan import, proxies,
lighting and Metal, `659626e8e7` LIQUA through APIC, `8db5cf18de` seasonal
cover, `03287e4885` browser verification, `f6dce3c812` file-only video mocap.
Source paths, API, save compatibility and outstanding device checks remain
in their stage handoffs and manifests. The feed was regenerated after merging.
Next: include the audio correction, A05s and XR results, then repeat platform
CI and the complete Mac verification before any readiness decision.

## Third intake and browser launch failure

The CI branch at d22de2c3a6e00e4f4e1d817e99d4fdf1d6eabc13 includes A05s
1c77cc1a42, XR 50546cf226 and audio 88e5b10102. GitHub run 49663552458
started for that revision. Full local Mac verification is still running.

Local candidate d21476436240847399782f159df27e21364719a8 on
codex/verify-5-next-1216 adds REEL bdc7be08d5, Studio Input 6023bd2579,
placed splats 6e8e751e57, incremental WGSL a314acf201 and LIQUA 18fec33acd.
Paths and the stage evidence are recorded in the associated feature manifests.
No change to the tested remote branch during local integration.

The first combined browser run in docs/evidence/combined-5-browser-liqua.json
passed structural checks for 19 manifests, partial audit, 216 twin entries,
layers (0 inversions), site and packaging tests. The isolated Chrome process
hung opening its page. Closed only that test instance after seven minutes.
No GPU pass claimed for that run. Rebuilt aiverse_compute_gpu_web on this tree
and extended the 181-program pack by 14 kernels from the shared LIQUA bodies.
An isolated browser retry on Metal passed LIQUA including both masks, D3Q19,
FLIP, APIC and the 184-edge mesh. Next repeat all groups with the stock runner.

## Browser retry dd3538ff897af143c4fd5e2b33a59269115ece0d

docs/evidence/combined-5-browser-retry.json with its log records the repeat
on Chrome WebGPU with Apple Metal, no missing shaders, 21/21 passed and
zero skips. The build used the same code as d214764362. In addition to
the aggregate verdict the runner checked explicit lines for each LIQUA test.

- 385 flood classifications matched in each numerical mode.
- D3Q19 smoke (105 cells), FLIP and APIC (288 particles) were bit-exact in
  deterministic mode. Maximum float errors 2.48e-7, 4.75e-7 and 6.50e-7.
- Mesh topology matched across 184 edges. Maximum error 3.09e-6.

The updated pack contains 195 programs in 192 modules, including 14 new
compute translations from the LIQUA flood, mesh, lattice, tracer and
FLIP/APIC shader sources. Reproduce via the compute corpus and incremental
packing in docs/webgpu.md. No shipped game asset changed. Native Vulkan
and GLES device coverage, Studio authoring and rendered liquid integration
remain open. Current results do not close the roadmap or replace Mac CTest.

## First full Mac repeat d22de2c3a6e00e4f4e1d817e99d4fdf1d6eabc13

docs/evidence/combined-5-final-dec16.json records the 995-case Mac quick run
with six build and CTest workers. Configure, build and test stages passed.
988 passed, 7 skipped, 0 failed in 1289.24 s. The isolated tool_playtest
passed in 3.53 s. No platform or GPU result is inferred from skipped tests.
This run predates the five follow-ups through 85953d356d. Native platform
CI started at the same d22de2c3a6 revision, run 49663552458.

Strict syntax for Android arm64 API 26 (NDK 27) and MinGW x64 GCC 16.2
passed at 85953d356d with -std=c++20 -Wall -Wextra -Werror -fsyntax-only
for tests/fluid/liqua_mesh_test.cpp, tests/fluid/liqua_nereid_test.cpp,
tests/render/splat_proxy_scene.cpp, tests/video/video_clip_test.cpp and
tests/render/compute_gpu_liqua_fixture.h included in separate translation
units. The 10 checks are compile coverage only. Next verify the combined
Mac tree, retain evidence from the first revision and check CI separately.

## Mac run on 221504fe33a15c592e61b183a79631491ae8121c

docs/evidence/combined-5-late-dec16.json records 989 passed, 7 skipped,
one timeout in 997 tests in 1395.53 s. The new LIQUA mesh and exchange,
WebGPU pack extension, splat proxy placement, clip and input tests ran
in the combined tree. tool_playtest passed in 3.82 s. nav_sparse_hierarchy
hit its 240 s timeout after 240.84 s. A separate invocation during concurrent
builds timed out as well. The same test passed on d22de2c3a6 in 200.06 s.
The test, navigation and fixed math sources did not change between them.
No timeout, assertion or test selection has been relaxed.

Previous GitHub run 49663552458 on d22de2c3a6 recorded nine successes,
including Android emulator, Web, MinGW, Linux arm64 and Linux x64 clang.
Linux x64 GCC failed pulse_recovery. The next run superseded it while
MSVC was building and both Apple jobs queued. Run 49677887728 on
0eabb63f67 incorporates the fix and main 7e311614fe. See
docs/agent-handoffs/pulse-5.md. Next repeat the complete Mac check
after the external compiler load falls and inspect CI on the corrected code.

## PULSE fix verification and skill audit failure

The exact nav_sparse_hierarchy binary that previously timed out passed
in 176.66 s after the concurrent suite exited, with 432 routes and the
original 240 s limit. The subsequent complete build at
904183760b1613f8a53b87749703cbe21366fa22 used the same sources as
0eabb63f67. With four CTest workers nav_sparse_hierarchy passed in 148.44 s.
docs/evidence/combined-5-synced-dec16.json records 989 passed, 7 skipped,
1 failed in 1523.48 s. The only failure was the external SDK reference
in the GENESIS skill from main. The code targets and PULSE recovery passed.

GitHub run 49677887728 on 0eabb63f67: the same skill_audit error was
the sole failure among 1000 tests per Linux job 153019134856 (arm64),
153019134961 (x64 GCC) and 153019134967 (x64 clang). PULSE passed on all
three. See docs/agent-handoffs/genesis-sdk-reference.md for correction
c8bea7ab0be1a663d89c98cc36cf097a68b5ba08. Next retest the skill and full
combined tree, including the A05s results screen update and ECS E4.0.

## A05s and combined Mac retest

Candidate a161f048004c58eaf3fca736879996d721f20a4e includes the A05s budget
acb7d6b3539c20ee2751162af476e284afb16874 and its catalog entry
7eb1719d1b0fe4da0357eb10522da4891bf264e3. See
docs/agent-handoffs/a05s-30fps-stage9.md for measured runs on the phone.
The improved sphere result does not cover cold castle and skirmish on Vulkan.

On that candidate the external Mac quick build with six build and four test
workers passed. CTest reported 990 passes, 7 skips and no failures in
1469.40 s. See docs/evidence/combined-5-verified-dec16.json and its paired
log. The seven skips were museum_range_assets, video_clip_ops,
material_technique_frame, model_triplanar_frame, prisma_compositor_metal,
quake3_bsp_frame and lens_metal_frame. The standard configuration did not
build a game client for video_clip_ops. Neither that test nor any of the
other skips counts as a pass.

The GENESIS audit, tool_playtest, nav_sparse_hierarchy and pulse_recovery
passed. There were 50 additional successful PULSE recovery runs. Native
Metal at three quality levels changed only the expected 28800 pixels of
land or water, then restored the original frame byte for byte. H.264 and
AAC passed the required MP4 path with a 60-frame clip and 74-frame replay.
The mixer click landed at 1.000 s, the replay flash and click at 0.000 s.
All video inputs were fixtures. No live capture was performed.

Actions run 49693348833 targets this SHA. Check the separate client test
and the outstanding platform jobs, then refresh evidence links. This is
a verification branch. It does not declare 5.0 ready.

## Separate game client check

On 64d0e210cfebaf7c0186705c0b008f50bec7e133 the game client and MCP
were built together with the same code as a161f04800. The previously
skipped video_clip_ops failed twice. See the failed record
docs/evidence/combined-5-client-mcp.json. For a requested 1.5 s at 30 FPS,
tests/video/video_clip_ops.py saw 29 and 30 frames instead of 44 or 45.
A third run using the same operation reported 30 frames, zero dropped
by the encoder and 28 missed slots. Investigate host frame delivery on
Metal with the existing game clock and retain the original assertions.

## Opt-in frame checks

On f403adb774 the opt-in frame tests passed for material techniques,
triplanar mapping and the PRISMA compositor. The LENS frame failed
the same-camera primary and replay comparison with 31529 channel
differences over tolerance. See docs/evidence/combined-5-metal-opt-in.json
for the failed command. Check the first prepared fog surface before
publication and repeat the original comparison unchanged.

## Combined evidence index

The current Mac, Studio, scan and WebGPU reports cover commit
a161f048004c58eaf3fca736879996d721f20a4e. The tests field in each
manifest identifies the matching cases. Earlier notes about platforms,
performance and standalone runs refer to their original revisions.
The following reports have changed inputs. They remain in the repository
and in the tests evidence lists for historical comparison. No earlier
device result or skipped test is counted as a pass on the combined tree.
The active reports describe the verification performed on this revision.
All open, failed and unrun checks retain their status.

- a05s-30fps — `docs/evidence/a05s-fps30-stage9.json`
- api-version-policy — `docs/evidence/legacy-removal-5-input.json`
- gaussian-splat-scenes — `docs/evidence/gaussian-splat-scenes-g6e-placement-repeat.json`
- gpu-twins-webgpu — `docs/evidence/webgpu-twin-checks.json`, `docs/evidence/webgpu-pack-extend.json`, `docs/evidence/combined-5-browser-retry.json`
- inputflow-xr — `docs/evidence/inputflow-xr-contexts.json`
- legacy-removal-5 — `docs/evidence/legacy-removal-5-input.json`
- liqua-flip-apic — `docs/evidence/liqua-mesh-f19-mac.json`, `docs/evidence/combined-5-browser-retry.json`
- liqua-lattice-boltzmann — `docs/evidence/liqua-mesh-f19-mac.json`, `docs/evidence/combined-5-browser-retry.json`
- liqua-mesh-surface — `docs/evidence/liqua-mesh-f19-mac.json`, `docs/evidence/combined-5-browser-retry.json`
- liqua-shallow-water — `docs/evidence/liqua-mesh-f19-mac.json`, `docs/evidence/combined-5-browser-retry.json`
- project-migrate-5 — `docs/evidence/legacy-removal-5-input.json`
- pulse — `docs/evidence/pulse-5-main-export.json`, `docs/evidence/pulse-first-checkpoint.json`
- reel-video — `docs/evidence/reel-video-v1-linux.json`, `docs/evidence/reel-video-v2a-linux.json`, `docs/evidence/reel-video-v2b-demo-linux.json`, `docs/evidence/reel-video-v2b-linux.json`, `docs/evidence/reel-video-v3-linux.json`, `docs/evidence/reel-video-v4a-linux.json`, `docs/evidence/reel-video-v4b-linux.json`, `docs/evidence/reel-video-v5-merged-linux.json`, `docs/evidence/reel-android-sync.json`, `docs/evidence/reel-strict-mp4.json`
- terrain-season-cover — `docs/evidence/terrain-season-metal.json`
- video-mocap — `docs/evidence/video-mocap-c12-file-mac.json`
- xr-ar-session — `docs/evidence/xr-5-attached.json`
- xr-inspectors — `docs/evidence/xr-5-attached.json`
- xr-native-ar — `docs/evidence/xr-5-native.json`
- xr-tools — `docs/evidence/xr-5-attached.json`

## Combined capture checks

Tested 1da6f21ff6a8aab3ff49ef2461d421abf8e4baf6 after REEL 8886780e17
and the LENS correction 65c0299a52. The only source differences from
a161f04800 are engine/gfx/metal/GfxMetal.mm, engine/view/VisibilityField.h,
engine/view/VisibilityField.cpp, engine/view/game/GameView.cpp and
tests/video/video_clip_ops.py. See docs/evidence/combined-5-capture-dec16.json
and its companion log for the exact commands.

Rebuilt the game client, MCP and LENS test before the Mac quick build.
Ran the 997 tests in 1592.31 s with four test workers. 995 passed and
none failed. museum_range_assets and quake3_bsp_frame skipped because
their external fixture paths were unavailable. The other five earlier
skips all passed. LENS primary versus replay had zero differences over
the existing tolerance. A separate camera changed 25920 channels.
REEL delivered 45/45 pictures. The stricter game-clock assertion and
late drawable run passed, as did 50 PULSE repetitions and three Metal
terrain tiers. No camera device, microphone or user media was used.

Reports below describe earlier revisions. Their links are retained under
tests.evidence. The new record covers the cases named in each manifest.
This run did not repeat Android phone measurements, the linked Studio
application suite, the separate splat benchmark or WebGPU device parity.
Those results retain their original revision identifiers. No platform
or readiness status is advanced on the strength of the Mac run.

- a05s-30fps — `docs/evidence/combined-5-verified-dec16.json`, `docs/evidence/combined-5-browser-verified.json`
- api-version-policy — `docs/evidence/combined-5-verified-dec16.json`, `docs/evidence/combined-5-studio-proof-1216.json`
- fog-of-war-memory — `docs/evidence/fog-of-war-memory-linux-26d6ad17.json`, `docs/evidence/fog-of-war-memory-full-2838a2b0.json`, `docs/evidence/fog-of-war-3d-linux-12a0535b.json`, `docs/evidence/fog-of-war-3d-bank-linux-9a3990e5.json`, `docs/evidence/fog-of-war-3d-shroud-linux-5bfd57da.json`, `docs/evidence/fog-of-war-3d-relief-linux-35d0e85b.json`
- gaussian-splat-scenes — `docs/evidence/combined-5-verified-dec16.json`, `docs/evidence/combined-5-studio-proof-1216.json`, `docs/evidence/combined-5-splats-proof-dec16.json`
- legacy-removal-5 — `docs/evidence/combined-5-verified-dec16.json`, `docs/evidence/combined-5-studio-proof-1216.json`
- project-migrate-5 — `docs/evidence/combined-5-verified-dec16.json`, `docs/evidence/combined-5-studio-proof-1216.json`
- pulse — `docs/evidence/combined-5-verified-dec16.json`
- reel-video — `docs/evidence/combined-5-verified-dec16.json`
- terrain-season-cover — `docs/evidence/combined-5-verified-dec16.json`

## MSVC constant evaluation

GitHub Actions 49693348833 tested a161f048004c58eaf3fca736879996d721f20a4e.
Twelve platform and owner jobs passed. Job 153136555438 compared identical
checksums from Linux arm64 GCC, Linux x64 GCC and Clang, macOS arm64 and
Windows MinGW. MSVC did not produce a checksum. The only failing job,
153072640209, reported C2131 in engine/fluid/LiquaMesh.h at the initializer
of the 256-row table. No other compiler error appeared in its log.

The existing LIQUA branch merged main 3835d6acd6 before correction
4cda693e442d39b71536b48647b4e299fc9f6845. Test details and limits are in
docs/agent-handoffs/liqua-mesh-surface.md and
docs/evidence/liqua-mesh-f20-constexpr.json. The two compiler checks
compare all 256 rows in both numeric modes. Repeat the Mac and CI checks
including the latest REEL and fog changes. Windows acceptance is pending.

## Mac verification of the Windows portability change

Tested 5e741cf6158a31d58c6a235bccf0ad155c2df29e, including E4.1 and the
per-row LIQUA table initialization. The paired files
docs/evidence/combined-5-windows-dec16.json and
docs/evidence/combined-5-windows-dec16.log.txt record the local Mac run
for this fix. Windows execution is tracked separately in Actions 49713610776.

The game client, MCP server, LIQUA mesh and LENS frame targets built.
The mesh test checked 256 cases, 350 vertices, 696 triangles, a closed
surface and aspect 1.595. The LENS frame had zero mismatching channels
over tolerance, and a different camera changed 25920 channels. The late
drawable run passed the 45-frame assertion. The full Mac quick build
and 997-test run took 1797.32 s in CTest, with 995 passes, no failures
and the same two external fixture skips (museum_range_assets and
quake3_bsp_frame). All three Metal terrain tiers, the strict MP4 path
and 50 additional PULSE runs passed. No live camera used.

The fog sample native tick and the shared compute catalog differ from
the earlier fog and mesh reports. They remain in tests.evidence, including
the Clang and MinGW equality checks for 256 rows in both numeric modes.
No device or publishing gate is closed by this Mac result.

## Second Windows diagnosis

The 49713610776 run on 5e741cf615 passed 12 jobs plus the comparison
of five checksum files. Job 153199250294 compared Linux arm64 GCC and
x64 GCC and Clang, macOS arm64, and Windows MinGW. MSVC job 153139880268
still failed during compilation. C2131 now occurred while instantiating
caseRow<0>. Reducing the number of constant evaluation steps alone could
not resolve the issue. No MSVC checksum was available.

The F21 change 8bd31fa32aeedec22edee46933b87c4244155ef6 uses a single
immutable table initialized on first use and removes the templates.
See docs/evidence/liqua-mesh-f21-portability.json for source comparisons
and tests/fluid/liqua_mesh_test.cpp for the F19 reference hash. All 2816
words matched. The migration merge 583dac5621 includes main 1bd874ccf6
and preserves E4.2 manual-port notices alongside project preview and
confirmation. Next repeat the full matrix on this combined source.

## First full F21 Mac pass and timeout

On 9fa709de4be5b8a791dae22d3859f9a2f0c27f44 the game client, MCP and full quick
build completed. LIQUA passed the F19 hash and 256 mesh cases. The
opt-in LENS comparison had no differences over tolerance and the
late drawable run saved 45/45 pictures. CTest then reported 994
passes and two external fixture skips in 1709.28 s. The remaining
sun_vsm_renderer_casters_metal test timed out at 180.37 s. The failed
run is preserved in docs/evidence/combined-5-f21-dec16.json.

The same serial test immediately passed in isolation in 103.20 s with
the original timeout. The earlier three full runs took 144.59, 172.67
and 165.25 s for this test. No assertion, timeout or scheduling change
was made. Repeat the entire quick suite with the same binaries.

## F21 and E4.2 full Mac retest

The repeat at 01ece50cb219fb3c9c7bb75cace51c2df1fef449 had identical
code, configuration and test binaries to 9fa709de4be5b8a791dae22d3859f9a2f0c27f44.
Only the timeout record and its handoff were added. The command in
docs/evidence/combined-5-f21-retest.json verifies that source comparison.
The build was reused. CTest took 1519.00 s. 995 cases passed, none failed.
museum_range_assets and quake3_bsp_frame still lacked external data.
sun_vsm_renderer_casters_metal passed in 144.80 s with its original
180-second timeout. The earlier failed run remains in the history.

The F19 reference hash matched, with 350 vertices and 696 triangles
for the particle fixture. LENS compared equal within tolerance, the
other camera changed 25920 channels and the game client delivered 45
pictures. Both offline capture modes, the strict MP4 path, the three
Metal terrain tiers and 50 more PULSE recovery runs passed. The previous
device and Studio app tests retain their original scope. No live capture.

Seven manifests below had touched paths after E4.2 or the LIQUA change.
Their previous records remain available under tests.evidence. The
current Mac run covers the cases listed in the individual test notes.
No completion status changed.

- api-version-policy — `docs/evidence/combined-5-capture-dec16.json`
- fog-of-war-memory — `docs/evidence/combined-5-windows-dec16.json`
- gaussian-splat-scenes — `docs/evidence/combined-5-capture-dec16.json`
- legacy-removal-5 — `docs/evidence/combined-5-capture-dec16.json`
- liqua-mesh-surface — `docs/evidence/liqua-mesh-f21-portability.json`
- pulse — `docs/evidence/combined-5-capture-dec16.json`
- reel-video — `docs/evidence/combined-5-reel-clock.json`, `docs/evidence/combined-5-capture-dec16.json`

## Windows CI follow-up, 2026-12-16

Build owner, `codex/verify-5-stages-1216`, roadmap `build/ci-windows-5`.
MSVC compiled 9fa709de4be5b8a791dae22d3859f9a2f0c27f44 in run
49732923699. Four of 988 CTests failed. Preserve the checks for speech
and online JSON with non-ASCII text, release the SQLite handles before
fixture cleanup, provide software OpenGL for two real game launches and
keep the recording deadline inside the existing CTest limit. No media
from a camera. Recheck all four on Mac and rerun the Windows job in CI.

Planning commit 2bdf3cd96eb956911c02bcdccf10293c7a2182d8, implementation
and test revision 7322652fd88c7c5cbee41d20d7f98b72326d92b3.

- `tests/online/online_backend_test.py` closes the SQLite handles on every
  exit before temporary directory cleanup. `tests/online_mcp.py` reads
  game.json once with the project's UTF-8 encoding.
- `tools/speech/bake_lines.py`, `tests/speech/fake_tts_provider.py` and
  `tests/speech/speech_mcp.py` use explicit UTF-8 for provider text, the
  JSON response and the Cyrillic fixture.
- `tools/mcp/workspace_stdio.py` reads UTF-8. `tests/video/video_clip_ops.py`
  gives the two Windows launches 540 s inside CTest's 600 s limit. Other
  runs retain the 60 s deadline. No assertions removed.
- `.github/workflows/ci.yml` supplies app-local Mesa for the Windows test
  step. A missing GL 3.3 context would bring up a blocking dialog. The
  old log confirms a 60 s timeout, not which code path blocked. Verified
  the pinned archive digest and inspected imports of the two x64 DLLs.
  No system deployment and no library added to game packaging.
- Mac CTest with PYTHONIOENCODING=cp1252:strict, 4/4 passed in 50.36 s
  (`docs/evidence/combined-5-win-fixtures.json`). 45 clip pictures,
  replay 31 pictures and 1.033 s. This exercises the subprocess encoding,
  not Windows filesystem semantics. Next run the MSVC CI job and Mac quick.

## Mac run after the Windows fixture changes

Revision ec9974923c9ec7984f0a57248b39155e91967053 includes the
verification updates in 851cedb09a3b83706f055d9ec680643c43d74ce8 and
the explicit MCP operation list in docs/features/ci-windows-5.json.
The local quick run took 2074.09 s, 993 passed, 2 skipped for external
assets (museum_range_assets, quake3_bsp_frame), 2 timed out. The
60.52 s editor_shell_command and 180.65 s sun_vsm_renderer_casters_metal
timeouts make this a failed run. All four Windows regressions passed
on Mac. The two independent Metal checks passed before the suite.
See docs/evidence/combined-5-win-tests.json. Rerun the affected tests
in isolation and repeat the suite without changing any limits.

On c0d61219b6cc8b1a40ed6f757ac3258b6a8bce67, isolated editor_shell_command
passed in 3.83, 2.16 and 2.24 s. The unchanged shadow test passed in
104.22 s. See docs/evidence/combined-5-win-isolated.json. These results
do not replace the full run.

## Studio file inspection

The native view reproduced a missed last pose on the generated rotated
MOV. At duration 0.13333 s and 15.00004 fps the range stopped at
0.06666649 s on the first pose. Bring in the sampled ruler from the
MIMIC source branch and check against decoded frames after scrubbing,
switching files and reopening the recorded captures. Also check the
garden thumbnail and SplatScene fields on an isolated demo copy.

## MIMIC and Scans in the native Studio window

Integration revision 20f9d7b64ae5821ed4f3a9b904843fbd6be48638 takes the
web-only changes from a8a15d26b1cee14ba5d36fae02a176c2597a8fe6 and its
4d191cb1933ddcbe064416dc95d58864ff9e35e4 record. The original branch
merged main at d0d503d8b2 before work. The integration keeps its tested
C++ baseline. No runtime or workflow files changed since ec9974923c.

Updated apps/studio-web/src/panels/SequencerTimeline.tsx,
VideoMocapPanel.tsx and videoMocapModel.ts, apps/studio-web/tests/videoMocap.test.mjs,
docs/video-mocap.md and the video-mocap manifest. See
docs/agent-handoffs/video-mocap-c12-scrub.md for the model tests.

Evidence in docs/evidence/combined-5-studio-scrub.json and
docs/evidence/combined-5-studio-{cut-end,scans,inspect}.png.
The first setup hit a 90 s timeout under disk contention. The first
bundle staging omitted the editor type catalog. Staging the existing
editor and engine resources and retrying completed the build with
a Vite chunk-size warning. TypeScript and all 536 Web tests passed.
A fresh isolated copy used the existing StudioAcceptance host and the
newly built web bundle. The MIMIC owner code matches that host's
previous native check. The Studio shell was not rebuilt from scratch.

To reproduce, use the isolated profile and reviewer plugin pattern of
tests/studio_plugins/project_compatibility.py with a copy of
demos/splat-scene. Generate two 15-frame MOVs with the REEL test writer
(96 by 64 at 90 degrees, 128 by 80 at 0 degrees) and the test SimCC
model from tests/animation/video_mocap_ops.py. Save three pictures
per capture starting at 0.081 s with stride 2. In Video mocap visit
samples 1, 2, 1, 3 and switch source. The reviewer compared each SVG
image with mocap_frame at the stored videoTime. Last pose at 0.13 s
selects 0.233333 s from the source. No camera or microphone used.
The native Scans preview loaded the 40k garden. Selecting entity 0
showed the generic read-only SplatScene properties. Path detection
includes input values since the reference is inside a disabled field.
Dedicated property editing, real model timing and device validation
remain open. Repeat Mac quick and review the remote platform logs.

## Contended Mac repeat, d1737f5f45ab3dff12746717cb096d5d35b86e2d

The 3588.89 s run in docs/evidence/combined-5-win-retest.json failed.
989 passed, museum_range_assets and quake3_bsp_frame skipped, 6 failed.
LAN discovery could not bind its fixed port. Five isolated loopback
repeats passed all seven checks each. Navigation hierarchy, SPATIUM
treelet and VSM timed out. grid_fields_perf_256 measured 101.320 ms
against the 25 ms limit. The collaboration test missed the same-size
rewrite with preserved mtime. Concurrent observations included multiple
CTest processes and 61 to 95 compiler processes on 28 logical CPUs.
These observations do not establish the cause of each failure.
Retry when compiler pressure eases, retaining all limits and assertions.

## Pre-interpolation run, 875430fc5933b32094ac312e193cde9b6112e724

The retry in docs/evidence/combined-5-quiet.json and its .log.txt ran seven
CTest cases successfully before nav_sparse_hierarchy timed out at 240.63 s.
After the requested inclusion of network interpolation this older run was
interrupted (exit 130). The individual Studio, REEL and LENS checks in
the report passed. This is a failed, incomplete gate. Repeat against the
combined source and retain the earlier evidence.

## Cross-platform results and scope

CI https://github.com/chromealex/AIVERSE/actions/runs/49754064859 on
ec9974923c9ec7984f0a57248b39155e91967053 passed all 14 jobs. Rechecked
the job SHAs and CTest outcomes on e7ae84216ed67f05faba40bd4de8fc83f72e2f76.
See docs/evidence/combined-5-ci-windows-linux.json and its .log.txt.
Linux GCC passed 997, skipped 3. Windows MSVC passed 971, skipped 17.
Both had zero failures, including the project migration, five plugin
contracts, ten LIQUA tests, eight file mocap tests, thirteen XR tests
and five splat tests. Windows speech_mcp (0.71 s), online_backend
(5.27 s), online_mcp (0.70 s) and video_clip_ops (212.85 s) all passed.
Software graphics results leave physical device acceptance open.

The later WebView scrub changes, network clock and presentation reader
are outside this CI revision. Run 49807207754 targets the combined source
e7ae84216ed67f05faba40bd4de8fc83f72e2f76. The data in docs/features for
ci-windows-5, legacy-removal-5, api-version-policy, project-migrate-5,
liqua-mesh-surface, reel-video and video-mocap distinguishes that scope.

## PULSE hardware validation on d5ed6a5b8075d69fa92b3293488c02b662e2d01d

See docs/evidence/combined-5-pulse-a05s.json and its .log.txt. The Galaxy
A05s (Android API 35, ARM64) reported physical Vulkan. Each of three
offscreen runs checked the pixel, matched all 32 GPU intervals to frame
serials and an independent timing subscriber, and verified router teardown.
All 96 durations were positive. Peaks were 3.787969, 3.787187 and 3.797500 ms.
This is a fixed offscreen workload. Gameplay comparison remains open.

Built tests/pulse/vulkan_device.cpp, engine/platform/PluginJson.cpp and
the ten engine/gfx/vulkan source files from this tree using the Android
NDK API 26 arm64 clang++ driver, C++20, O2, NDEBUG, AIVERSE_NUMERIC_FLOAT,
AIVERSE_STRIP_FOREIGN_SHADERS, AIVERSE_WITH_VULKAN, ENABLE_OPT and static
libc++. Linked the existing ARM64 glslang and SPIRV-Tools archives after
checking that the vendored inputs match 42f3b4af2c. The test binary hash
was verified locally and on device. No APK was installed. The fixture
removed its traces, and the temporary executable and directory were removed.
No camera, microphone, user media or gameplay was accessed. The historical
emulator report is unchanged.

## 5.0 work allocation, 16 December

The public release feed at main cec3f65ba5 has 28 rows, of which eight are
done. The table covers the 20 remaining rows plus five entries unique to the
verification tree at 24ef557b85634104a7d9404d7cea575aba5e5748 and four
additional rows from the active tuning integration at bf91897ea7. The
assignment is a queue. Only the current steps are running. Preserve upstream
ownership, especially across PRs #620, #621, #622 and #627.

| 5.0 roadmap ID | Queue or existing owner | Next check or delivery |
|---|---|---|
| liqua-flip-apic | LIQUA | Compare both transfers with the native GPU implementations |
| liqua-shallow-water | LIQUA | Check flood parity and NEREID routing |
| liqua-mesh-surface | LIQUA | Check geometry on hardware, retain rendered integration as open |
| liqua-lattice-boltzmann | LIQUA | Verify lattice and smoke on native GPU backends |
| gpu-twins-webgpu | LIQUA | Keep browser evidence separate from native GPU tests |
| terrain-season-cover | LIQUA | Review remaining device and quality coverage with the terrain owner |
| api-version-policy | Studio | Fix plugin bundle contents and test native activation |
| project-migrate-5 | Studio | Verify the migration flow on linked Windows and Linux hosts |
| legacy-removal-5 | Studio | Verify compatibility notices and remaining old names |
| imgui-editor-removal | Studio | Track Studio-only parity before retiring any editor entry point |
| video-mocap | Studio | Test files only, preserve sampled final frame and overlay coverage |
| genesis-sdk-reference | Studio | Maintain SDK and skill validation |
| webgpu-note-phase | Studio | Verify documentation and browser tooling |
| gaussian-splat-scenes | Scans and XR | Edit scan properties in the document and check persistence and undo |
| xr-ar | Scans and XR | Preserve runtime, device and inspector gates separately |
| reel-video-playback | Scans and XR | Verify remaining platform playback and synchronization |
| reel-clip-recording | Scans and XR | Retain native encoder and in-game acceptance checks |
| physical-sky-mobile-limit | Scans and XR | #616 landed. Track remaining hardware coverage without duplicating code |
| ecs-only-migration | ECS owner, Studio liaison | Continue after E4.2b in the existing ECS thread |
| native-lua-api-v2 | ECS owner, Studio liaison | Check #621 and remaining Lua migration independently |
| renderer3d-split | ECS owner, Scans liaison | Coordinate with E7 presentation ownership |
| pulse-device-validation | Integration | Physical Vulkan tags verified, compare in-game samples next |
| a05s-30fps | Integration | Preserve the stage 9 sphere result and retest cold castle and skirmish |
| rollback-view-clock | Integration | Keep Lua binding and reconcile the clock with #627 |
| ci-windows-5 | Integration | Track #622 and rerun 49807207754 on the combined code |
| pulse-autotune-lod-textures | Tuning owner | Continue the existing tuning acceptance pass |
| difficulty-curve-editor | Tuning owner | Confirm Studio editing and application of measured presets |
| difficulty-profiles | Tuning owner | Verify campaign profiles and checkpoints |
| markup-causal-chains | Integration | Follow 52a76e2efc, preserve the base MARKUP dependency and verify a packaged host |

Working branches for the three delegated queues were synchronized with
main cec3f65ba5 at 8a962b6f33, 0aa01cdb92 and 48a764f7fd respectively.
The integration reports in this handoff predate their next changes.
The separate 5.1 plan remains with the tuning owner. This table changes
no public status and makes no release readiness claim.

## Network and LIQUA integration after main sync

Plan 89c3bd0e4a74a83282f10bdac98e4460f95d20e6. Integration
76d1b48ce4b0b8690b7bee7a83fe17ec8a6ba20f adopts PR #627's renderAlpha
as the only session fraction in engine/net/Rollback.h and Rollback.cpp.
The client call and tests/net_tests.cpp use that name. docs/lockstep.md
is updated. tests/ecs_cow_rollback_session_test.cpp matches cf28df0a74.
Lua still reads the scene after prediction.

At 6b2e409f6b429d469e277781a839613b41751243 the F22 change from
959042f178e95fa66ff28813e7d86e1dd4d3d7b6 and its handoff
d4d3580da5360dd9aade40b4afbfcc9f21044153 were integrated with the
four existing LIQUA manifests. tools/compute/check_liqua_gpu.py,
tests/fluid/liqua_gpu_runner_test.py and the five tests/render/compute_gpu
fixture and backend files match the source branch. The numeric hardware
report at docs/evidence/liqua-gpu-f22-device.json also matches. Seven runner
checks, the compute catalog and the rebuilt COW rollback test passed in
docs/evidence/combined-5-627-f22.json and its .log.txt. See
docs/agent-handoffs/liqua-gpu-f22.md for the earlier device results.

The LIQUA agent continued to MARKUP after finishing F22. The CI run on
e7ae84216e predates this main sync. Next recheck net, Lua and linked hosts
with the same Simulation headers, then combine the Studio and scan work.

## Studio integration and post-sync client verification

23349c641e401017d96ab752644d0b3fc77be55c incorporated the isolated Studio
plugin package and migration checks from 4881b1188d76b163609d3ecc52913133b8e90c27
and the 1a9a42fed2e298711cd7fba32c600fb1fcc77b97 handoff. The source change
covers apps/editor/core/StudioPlugin.cpp, apps/studio-native/win/StudioWindows.cmake,
tests/studio_plugins/bundle_tools.py and project_compatibility.py, plus the
existing Studio validation and HTML5 workflows.

fe7d7dd37f89de86bb9bba11d5273bf49733e177 incorporated the two Inspector
changesets ae31e2706b1ceb2d33b456d1b81f4486dc7d7e54 and
7db41ee051ee26db75aa43ffd7a4668ffccb3c91, preserving the previous
Scans reports. Rebuilt the Mac loader and tested the linked client
after the main sync. All eight CTests passed, including client_controls_frame,
aiverse_hosted_view_tests, project_migrate, studio_plugin_manager,
studio_bundle_tools, studio_plugin_loader, studio_plugin_op_calls and
studio_frame_policy. See docs/evidence/combined-5-sync-host.json and log.
Next check the combined garden and the Windows and Linux package workflows.

## Inspector repeat on 8845fdc3f3f88e06a4243e0b69be995bfd3400b3

Verified the two StudioSession translation units against the G6f test
inputs byte for byte. The G6f session executable passed --splats on the
combined synthetic garden. The isolated package tool, seven F22 runner checks
and site check (295 entries) also passed. See the combined-5-inspector-sync
report in docs/evidence. The new Inspector still needs a visual WebView check.

## Session repeat, 2f3aa5322fa9c69bd2f23a131b9bc19290f96b9a

The G6f session build matched both StudioSession input files and passed
migration, PULSE, XR and scan workflows. The rebuilt Mac targets and the
focused CTest list passed 12/12. The 29 A05s measurement tests, bundle
import and 295-entry site check passed. See the combined-5-session-refresh
JSON and log in docs/evidence. Tests in each affected feature record name
the repeated cases. Earlier device, browser and combined reports are retained
in checks.tests.evidence with their original scope. No new UI frame or
gameplay performance measurement was inferred from these checks.

The MARKUP queue delivered 2ae36fedf5467a6ebc615e9b7ffa479c34145184
on its existing branch, including main sync 746ff62fc2 and Q16 generator
compatibility 7f7ae6b468. Its own 50 Agent Bridge cases and both numeric
modes passed. The base MARKUP dependency and packaged client checks remain
open. It is separate from this integration and its CI.

## Audio parity and combined browser verification

Integration 3ea3931a921f2979d9dbd557cf2309d671fdadc4 incorporates
72c2592143a43e464987d346cee817f262c130d8 and its hardware record
060d349e4b7e12ecff8c71b6f2fbe4dfda7ec951. The four explicit vectors in
engine/audio/gen/GpuNoteRender.h preserve the 112-byte layout and avoid
the GLES harmonic indexing failure. tests/render/compute_gpu_audio_fixture.h
rejects non-finite output. See docs/compute-gpu.md and the 25 comparisons
per backend in docs/evidence/webgpu-note-phase-android.json. Vulkan, GLES,
Metal and Chrome WebGPU all passed the unchanged error and PSNR limits.

On the combined tree the rebuilt aiverse_compute_gpu_web runner used a
local pack extended with ec8bf24f4312a828. All 21 groups passed on Chrome
WebGPU over Metal with zero skips and zero misses. The synthetic chunked
case reached 0.000357 maximum error and 108.7 dB. The long chunked case
reached 2.09e-07 and 146.9 dB. Pack extension, browser flags, runner results,
twin catalog and numeric checks passed. See the JSON and log under
docs/evidence/combined-5-audio-webgpu-refresh. The test pack contains
196 programs in 193 modules (1,854,610 bytes). Regenerate and verify the
distribution pack before shipping. Keep the device and release gates open.

## REEL refresh after the shared compute documentation change

On d7bdb607de17aaba00f9dd81c8a8d234f423bbde the rebuilt Mac target
aiverse_video_clip_test passed video_clip in 12.96 seconds. See
docs/evidence/combined-5-reel-final.json and its log. The reel-video
manifest also points to the video-color group in the combined browser run.
The earlier session report remains in the history. Native Windows playback
and the overall platform matrix are still open.

### Windows recovery regression, main 387a4d7c

Run 50133761483, job 154587705365 stopped on studio_session with an
unresolved fixture ID. Of 1035 CTests, 1017 passed, 17 skipped and one
failed. The packaged WebView2 stage did not run. Direct execution of
the unchanged Mac test with a real external catalog lacking the temporary
fixture reproduced the same error. Scope the test catalog to its own
temporary root and exercise all four project inputs twice. Preserve
production lookup priority, recovery and the inherited catalog afterwards.
