# Verification records for existing features

Tested clean main at `affc2c4b13399ef2a48d1397e686e646b932b2d8` in
`feature/aiv210_evidence`. Only the test records and their references change.
No roadmap status, policy, runtime or test expectation changes.

- `agent-feature-reach` and `agent-onboarding-discovery` share
  `docs/evidence/catalog-wizard-210.json`. All six catalog sections passed.
  The catalog check validated 339 skills and 26 intents. C++20 syntax checking
  passed on WizardAgent.cpp. No interactive editor session.
- `docs/evidence/discovery-mcp-210.json` runs the onboarding cases over
  stdio with a prebuilt native Debug server, the editor disabled and the
  checked-out tree as the engine root. Contact shadows matched by intent.
  Physical sky ranked first and returned the expected document. Reading
  an unknown skill returned a tool error. The initial local probe looked
  for an id field on an intent. The recorded probe checks the actual
  intent field and passed all four cases.
- `ci-perf-regress` has the passing fake-renderbench regression in
  `docs/evidence/pose-regress-210.json`. This checks the tool, leaving
  the walk-regression-poses dependency and physical captures separate.

Each JSON file contains the exact command, tested commit, exit status and
digest of its adjacent log. Next, rerun the native editor regressions
against a matching build and check the remaining platform evidence.

## Additional runs at 2a34c8d685f73da683b3addfd38f0cd81b04ef23

The first batch left 205 roadmap entries with pending evidence and two shared mappings.
Its strict audit also surfaced the pending walk-regression-poses dependency.
All runs below used clean source at the commit above.

- `docs/evidence/window-presence-and-export.json` compiles the three named
  test bodies and their check macros directly from the repository using a
  standalone AppleClang driver. All 24 window-presence checks, four runtime
  packaging checks and seven parallel-build checks passed. This checks
  the Windows command generation source on Mac. The platform measurements
  come from the original Windows handoffs, including the cold Release build
  at 7.1 minutes and the Debug PDB idle timeout check. No new MSVC run.
- `docs/evidence/layer-and-genre-checks.json` records a clean dependency
  scan with zero inversions. AppleClang accepted the compute header,
  compatibility include and cube-sphere header with warnings as errors.
  The naming scan found one file with five recorded word hits. The checker
  accepted a neutral fixture and rejected a new identifier and a game
  reference. The fixtures ran outside the checkout with an empty baseline.
- `docs/evidence/walk-poses-verification.json` covers the named poses, stale
  geometry and scene validation. WALK_BIN contains the three standalone
  AppleClang C++20 test executables built from tests/render/WalkStart.cpp,
  tests/render/GeometryInputs.cpp and tools/renderbench/scene_check.cpp.
  Link Json, Fixed and FixedMath for geometry. The recipe validator also
  needs ShaderGraph and PrismaData, PrismaVolumeData and PrismaCompositor.
  The first link without ShaderGraph failed. The native walk translation
  unit needed the same include roots and build definitions as CMake.
  The recorded run passed all three tests and compiled the translation unit.
  Site data validation passed with 293 entries. The old devlog contains
  the four-pose capture. A fresh browser demo and native end-to-end run
  are still pending.
- The same report includes a one-file 64 MiB input scan, 20 memo hits
  and a same-size edit. First scan took 45.75 ms wall, repeat scans
  averaged 117.33 µs, and rehashing took 38.29 ms. Process peak RSS was
  5,308,416 bytes. The file was freshly written and may have been cached
  by the OS. Other builds ran concurrently. This is a startup file I/O
  measurement with a 1 MiB scratch buffer per hash. No GPU work or
  frame-loop allocation was measured.

Next, verify browser and native walk execution and check Mac quick on
the actual integration tree. Keep unrelated records and gates unchanged.

## Independent roadmap entries

Commit `15cac459c8b34551b711f2cba979cc70cfa1b7c0` updates the mappings in
`docs/agents/feature-policy.json`, the bilingual roadmap in
`docs/devlog/systems.json` and the generated `docs/devlog/live/site.json`.
The original XR overview still owns InputFlow XR. Fourteen separate
entries follow the stages in `docs/agents/xr.md` from OpenXR input
through the sample room. Each uses the overview's display system and
5.0.0 target. The Mac render verification in
`docs/agent-handoffs/mac-acceptance-dec05-round2.md` gets its own ongoing
item under render. Its checks extend beyond the completed glass shading
item. All fifteen new items are in progress. Existing statuses, API
paths, dependencies and validation rules remain unchanged.

Checked unique feature mappings and one corresponding roadmap entry per
new ID. Regenerated the feed. Site check passed (293 entries), compute
catalog passed (204 algorithms) and numeric mode check passed. The first
strict audit found zero duplicate mappings and 198 pending roadmap records.
The regenerated site data also made two reports stale. Reran their exact
commands at the commit above. The new logs in `docs/evidence`
(windows-commands-roadmap and pose-regress-roadmap) match the previous
logs byte for byte. Continue with the remaining evidence before integration.

## Host tests and CI comparison, 2026-12-16

Record commit `45f8a89ed8019dcebefe2a50eca702b2d7eb76ce` on
`feature/aiv210_evidence` adds `docs/evidence/host-and-ci-619.json`
and its log at `eb76d63ef1ac284b9e0dc967fbbd3c892a18fa0b`.
It updates seven files in `docs/features/`. No code, API, save format,
validation rule or roadmap status changes. Older reports remain in
`docs/evidence/` as historical results.

- android-bench-python, webgpu-record-pack-python, webgpu-tools-windows-flags,
  content-pack-skip-wgslpack and export-sources-configure passed locally
  on Mac. The two Python selection tests use stubs and the flags test
  uses Node. The pack test used an already linked Mac aiversebuild from
  320d6b6c44 with matching sources, without reusing its CMake cache.
  The export test configured 11 symlinked paths. Windows results are
  historical. No fresh Windows build or loose copy export.
- skill-search-gameplay passed all six catalog sections locally.
  The full aiverse_tests target includes tests/tests_editor.cpp.
  That target, skill_catalog and all five host tests passed in both
  [Clang](https://github.com/chromealex/AIVERSE/actions/runs/49753943690/job/153271944833)
  and [GCC](https://github.com/chromealex/AIVERSE/actions/runs/49753943690/job/153271946596).
  Each Linux x64 job reported zero failures out of 992 on 9dbdaecc.
  That tree combined 320d6b6c44 with affc2c4b13 and differs from the base
  only in citation metadata. This result is scoped to the named jobs.
- web-exceptions-test-err-aborted passed the
  [original browser job](https://github.com/chromealex/AIVERSE/actions/runs/48562974965/job/149209994076)
  for 05c95a3562 on #383 in both off and wasm modes. The current browser
  script matches the squash f047f857d2. Node syntax passed locally.
  No new browser session.

The JSON records the exact command. Set AIVERSEBUILD to the matching
executable and CI_LOGS to a folder containing the three raw GitHub job
logs as job-<id>.log. Each download uses the Actions jobs logs endpoint.
Only test names and results are in the recorded log. The historical CI
comparison depends on upstream log retention.

Partial audit passed for 17 manifests. Strict audit returned 191 pending
roadmap records plus six diagnostics for walk-regression-poses and its
dependent ci-perf-regress. Next, check the missing real walk demo,
publication and host coverage before integration.

## Mac and WebGL2 walk poses, 2026-12-16

Record dcf9fe23dcbfd89684dc0484b36138fe85e708cc on feature/aiv210_evidence
updates docs/features/walk-regression-poses.json. The check in
docs/evidence/walk-hosts-619.json reads actual run outputs from the clean
source 067030245013b656d2fa9d48d2f079163f10ab00. Its log records both
PPM digests per pose, startup times and native comparison results.
No runtime, source scene, API, save format or publishing status change.

- [Mac arm64 Release](https://github.com/chromealex/AIVERSE/actions/runs/49721831834/job/153186761220)
  at 1bd874ccf6fba6be38d0b3322132cb2d87fb186d passed all four poses with
  identical images. The report checks that apps/renderbench, the starter,
  pose_regress.py and walk_regress.mjs have not changed since that run.
  POSE_CI_LOG is the downloaded job log.
- On Mac copied make_room.py and scene.json from examples/web-walk-project/scene
  to WALK_CONTENT on the build volume. Ran python3 "$WALK_CONTENT/make_room.py".
  Used a separate Emscripten 6.0.13 installation after the existing compiler
  reported 3.1.74. The first SDK checkout had CRLF scripts. Checked out the
  same SDK revision with LF. Commands for the successful web build

```sh
emcmake cmake -S . -B "$WALK_WEB" -G 'Unix Makefiles' -DCMAKE_BUILD_TYPE=Release \
  -DAIVERSE_ENABLE_PHYSICS=ON -DAIVERSE_BUILD_RENDERBENCH=ON -DAIVERSE_BUILD_CLIENT=OFF \
  -DAIVERSE_BUILD_EDITOR=OFF -DAIVERSE_BUILD_TOOLS=OFF -DAIVERSE_BUILD_TESTS=OFF \
  -DAIVERSE_CONTENT_DIR="$WALK_CONTENT"
cmake --build "$WALK_WEB" --target aiverse_renderbench --parallel 2
cp site/favicon.ico "$WALK_WEB/favicon.ico"
python3 tools/web/serve.py "$WALK_WEB" --port "$PORT"
```

The first smoke run without the site icon logged one HTTP 404 for favicon.ico.
With the icon, both smoke runs reached an isolated WebGL2 canvas on each visit
with zero errors. Chrome 159.0.8154.60, SwiftShader, Playwright 1.48.2.
Use the served URL, Chrome executable and output variables below. Ran once
with FRAMES=30 under WALK_RESULTS/playwright and once with FRAMES=120 under
WALK_RESULTS/playwright-120. RESULTS denotes the corresponding output folder.

```sh
node tools/web/smoke.mjs --url "$URL" --size 640x360 --chromium "$CHROMIUM" \
  --timeout 180 --json "$RESULTS/smoke.json"
common=(--url "$URL" --poses entry,corner,back-wall,left-wall --size 640x360 \
  --frames "$FRAMES" --timeout 180 --chromium "$CHROMIUM")
node tools/web/walk_regress.mjs "${common[@]}" --out "$RESULTS/first"
node tools/web/walk_regress.mjs "${common[@]}" --out "$RESULTS/repeat" --compare "$RESULTS/first"
```

All sixteen captures completed without page errors. At 30 frames the entry
and corner matched. Back-wall changed 1.27% (38.38 dB) and left-wall 0.76%
(42.68 dB). At 120 frames all four pairs were byte-identical. Cold and repeat
startup took 13.469 and 8.537 seconds in the latter run. Other builds ran
concurrently. These are local software-rendering observations only.
Next, provide the standalone site demo before marking publication complete.

## Hosted builds and focused cases, 2026-12-16

Commit 411fe24f7d4563af1ad9c121968c63ac98b688ec updates 25 existing
records. It changes only platforms, tests and test_reports in those manifests.
Tested revision cce5bab9e3e262cf063a54dc85184947b6b61c21. Each JSON under
docs/evidence contains the command for tools/agents/evidence.py and the digest
of its adjacent log. The reporting commands check previously executed tests.

- [Windows MSVC](https://github.com/chromealex/AIVERSE/actions/runs/49781113300/job/153364482479)
  compiled the PCH, linked aiversebuild and built the process, interest and
  navigation targets. The job failed four other cases (online_backend,
  online_mcp, speech_mcp and video_clip_ops) out of 980. The report
  host-builds-619.json checks 32 specific passing CTest results on Windows and
  [Linux x64 GCC](https://github.com/chromealex/AIVERSE/actions/runs/49781113300/job/153364482489).
  The Linux run had no failures in 992. No fresh sanitizer measurements.
- [Web](https://github.com/chromealex/AIVERSE/actions/runs/49781113300/job/153364482123)
  built with Emscripten 6.0.13 and passed Chromium smoke with the default
  options and with parallel shader compilation disabled (web-build-619.json).
  For both hosted reports, download each job log via gh api with
  --allow-escape-sequences to CI_LOG_DIR as job-<id>.log. The probes check the
  head, job and step metadata and compare the log bytes with GitHub.
- metal-source-619.json compiles a marker with AppleClang and em++ 6.0.13
  and checks its presence in only the native object. No size claim.
- focused-mac-619.json verifies the following commands on Mac arm64 in
  the clean checkout of 39652de4781b3f79080ad5b765e470ec949a43f1 with
  its own quick build. Outside docs, that tree differs only in the PULSE
  client writer and its standalone test. The tests below use identical sources.
  Mac individual check counts do not establish Windows-specific behavior.
  See the original handoffs for the MinGW file seek, MSVC resume and Python
  importer before-and-after observations.

```sh
for t in fixed_parse_range json_unicode_escape game_wizard_plan_picks_a_template_by_the_idea game_wizard_makes_a_playable_project ui_spare_buffers road_and_shore_kits_are_generated_only_for_a_network road_view_partial_gpu_kit_retains_ownership_until_idle_recovery shore_view_partial_gpu_kit_retains_ownership_until_idle_recovery road_kit_is_generated_for_a_ghost_without_a_network pack_file_source_over_2gib fx_unity_importer; do
  "$MAC_BUILD/aiverse_tests" "$t" >"$FOCUSED_LOG_DIR/$t.log" 2>&1 || exit 1
done
"$MAC_BUILD/aiverse_remote_tests" >"$FOCUSED_LOG_DIR/remote.log" 2>&1
```

All eleven filters passed, including 33 checks in the two Unity importer cases
and two checks reading past 2 GiB. The remote suite passed 112 checks including
the large resume case with no skips. Detailed counts are in the log.

With the original base affc2c4b13, audit_compliance.py --base origin/main
--allow-partial passed 42 manifests. Strict audit returned 166 pending
roadmap records and four diagnostics for walk-regression-poses publication
and its dependent. The next step is to sync the PhysicalSky squash, recheck
report freshness and retain any outstanding publication and platform gaps.

### Main sync, 2026-12-16

Report refresh 8677de38d08dfb71c9b2328867cd80eea6624890 follows 7cd8f184d6cb7cec48db5e4e7fd263e0a85be082. Verified that docs/agents/feature-policy.json
and docs/devlog/systems.json preserve the PR records and add the PhysicalSky
entry unchanged. Regenerated docs/devlog/live with python3 tools/site/build.py
feed. The site check passed 294 entries with no errors. The partial compliance
audit against origin/main passed. No runtime edits were made to resolve conflicts.

The merge commit is 7cd8f184d6cb7cec48db5e4e7fd263e0a85be082, with
65104f4916b4611dfe842638194b203adb02812a as its first parent.
The follow-up above refreshes five reports tested at 7cd8f184d6. The site
feed, docs/agents/lighting.md and engine/render/Renderer3D.cpp changed
in main. The first strict audit correctly flagged five stale reports.

- Repeated the original commands for windows-commands-sky-sync,
  pose-regress-sky-sync, walk-poses-sky-sync and walk-hosts-sky-sync.
  All passed. This checks the earlier image files and their provenance.
- Rebuilt aiverse_renderbench with em++ 6.0.13 in the existing WALK_WEB
  build with three workers. The linker warned about pthread memory growth.
  Set NODE_PATH for Playwright 1.48.2 and CHROMIUM to the browser executable.
  The command in docs/evidence/web-walk-sky-sync.json serves that build
  locally. It uses tools/web/smoke.mjs and adds the no-KHR init script
  from platform/web/smoke.mjs to a temporary copy for the second pair.
  Default cold and repeat visits took 25.305 and 6.978 seconds. Without
  KHR_parallel_shader_compile they took 14.211 and 6.764 seconds.
  All four visits reached an isolated 640 x 360 WebGL2 canvas with zero
  errors on Chrome 159 and SwiftShader. These timings under concurrent
  load do not establish a performance improvement or GPU parity.
- After refreshing, all 42 manifests passed partial compliance. No stale
  reports remain in the audit. Strict compliance still reports 166 pending
  roadmap records plus four diagnostics for the unpublished standalone
  walk demo and the dependency on it. No status or gate policy was changed
  to suppress a diagnostic.

Before integration, verify strict readiness, CI and the Mac quick gate against
the current merged tree.

## Linux, Web and Mac at 6c49eb99eee0b227743882935affcf8ca648f302

Stage 456c2971ec05369eea3fb2a5f41862c0bf8c8869 updates thirteen
`docs/features/` records and three reports under `docs/evidence/`.

- `linux-web-regressions-619.json` verifies the job metadata and complete
  log bytes for [Linux GCC](https://github.com/chromealex/AIVERSE/actions/runs/49802371052/job/153437631274),
  [Linux Clang](https://github.com/chromealex/AIVERSE/actions/runs/49802371052/job/153437631826)
  and [Web](https://github.com/chromealex/AIVERSE/actions/runs/49802371052/job/153437631810).
  The source comparison against 42516ebad4 permits only two changes outside
  docs, the PULSE writer and its standalone test. Both Linux runs had zero
  failures out of 992 and passed all 23 named tests. These cover the video
  clock and demo frames, golden values, ECS and compiler regressions, naming,
  Studio kits and the suite containing the shared UTF-8 helper. The private
  clip function was not run through a live agent. Both Chromium smoke tests
  passed on the Emscripten Release build with warnings treated as errors.
- `view-regressions-619.json` checks the named Mac results on binaries
  built at 42516ebad4. The offscreen shafts test passed 48 checks, and
  the invalid field color test passed two. No physical GPU claim.
- `warmup-settings-mac-619.json` compiles the workflow sources with AppleClang
  17 and warnings treated as errors. The packaging settings test passed.

Partial audit passed for 55 changed manifests. Strict audit has 153 pending
roadmap records and four diagnostics for the walk demo and dependent CI tool.
No duplicate mapping or stale evidence diagnostics. The next steps are
standalone demo publication, remaining acceptance work and a full Mac quick
run on the merged tree. The untested voxel refusal and touchscreen device
paths remain pending.

## Published captures and mobile sky

Commit 2c5a4b97870c0ef3bb6a9ae467ac7ff51d058580 updates
`docs/features/walk-regression-poses.json` and
`docs/features/physical-sky-mobile-limit.json`. The owner excluded a
standalone demo from this review. `docs/evidence/published-walk-sky-619.json`
at d92b04fa9a43ea1779c2f4c407592d9700128165 verifies [Site](https://github.com/chromealex/AIVERSE/actions/runs/49799735763)
on cec3f65ba5. The Russian and English entries point to byte-identical
PNG files in gh-pages at 2df454238e8abd0bb4c7a142032248e8ca59e3dd.
No separate web demo was published. The Mac quick result at c917ea6e0f
(same tree as cec3f65ba5) was 981 passed, seven skipped, zero failures.
It includes physical_sky and lighting_lighting_luma_mobile_fallback.
The device results are from the Android GLES3 handoff in #616.

Partial audit passed for 56 records. Strict audit removed the walk
dependency diagnostics but found 152 pending roadmap records and two
diagnostics for the old sky report because docs/devlog/live/site.json
changed. Rerun the physical sky test and site validation on the new feed.

## Sky report refresh

Commit a8298b4d97b8c776270d0306ac3c4e62654b0ab1 updates
`docs/features/physical-sky-mobile-limit.json` with
`docs/evidence/sky-policy-feed-619.json` and its log. At 2c5a4b9787
both public headers matched the pre-fix base. AppleClang rebuilt the
physical sky test and its configuration, quality, GPU lifetime and
failure checks passed. Site validation reported 294 entries and zero
errors. Partial audit passed for 56 manifests. Strict audit returned
152 pending roadmap records and no other diagnostics. No policy change.
Resolve the pending checks and run the Mac gate before integration.

## Native editor, navigation and tools

Commit f190b7672ac778d48d829428e202b0dab9696d21 updates ten records
in `docs/features/` and three reports in `docs/evidence/` at
38b4ce3374c708ef1bb28eab545fe75e82feca28.

- `mac-tools-lua-gl-619.json` verifies the named native Mac filters for
  Lua ratios, pending GL program deletion, directory removal and edit
  diagnostics (1, 6, 5 and 4 checks), plus six selected CTest results.
  The Mac directory fixture uses the short path. AppleClang built and
  ran all ten Studio history checks including UTF-8 label truncation.
- `rules-mcp-619.json` verifies registration and runs a native server
  on a disposable project. A first registry invocation rejected the
  draft filename. With the matching filename the registry and both
  edits passed. The missing map type is reported by rules_set,
  rules_merge and map_validate. No unrelated keys were flagged. The
  final manifest passed a separate registry audit with all three names.
- `host-tools-gl-619.json` verifies job metadata and log bytes for MSVC
  (153364482479), GCC (153437631274) and Clang (153437631826). The
  Windows run predates mobile sky and still failed four other cases.
  livepatch_hot is absent on Windows and passed on Linux and Mac.
  The STRATA editor and light shader checks passed on all three CI hosts.
  Release cleanup and two test configuration changes have no runtime
  performance requirement. Their manifests document the exclusions.

Partial compliance passed for 66 changed manifests. Strict audit returned
142 inherited pending roadmap records and no other diagnostics. Public
done states were retained. Complete the remaining acceptance checks and
the combined Mac quick run before squash.

## MinGW, MotionWeave and browser tools

Commit ca28db24432a2bf06417d0b057444a2a27205ee0 updates four
`docs/features/` records with four reports under `docs/evidence/`.
The tested revision was 98a9ad8cb9d18e17ca6d828a836b456a9c194990.

- `mingw-wine-619.json` verifies the [MinGW build and Wine tests](https://github.com/chromealex/AIVERSE/actions/runs/49802371052/job/153437631069).
  The job used the checked toolchain and passed 279,964 checks. The change
  only affects toolchain search paths and carries no runtime budget.
- `motion-metrics-mac-619.json` checks the native Mac locomotion review
  tool from 42516ebad4. A directory at the output filename triggered the
  expected error message and exit code 1. The successful run wrote valid
  metrics JSON and three nonempty CSVs.
- `optional-user-scripts-619.json` compiles ScriptEngine.cpp with warnings
  as errors in the default configuration and with optional modules off.
  The first manual command lacked StdLua.h. After generating it with the
  normal CMake script both AppleClang and Emscripten 6.0.13 passed both
  configurations. No packaged runtime or performance claim.
- `relative-web-paths-619.json` verifies the real walk build in Chrome
  through record_misses.mjs. A symlinked browser exited before creating a
  page. Launching the installed browser directly with SwiftShader worked.
  The relative and absolute runs reached observed frames 73 and 66 with
  no page errors or reported 404s. The backend label was unknown in both
  cases. This verifies path serving only.

Partial audit passed for 70 manifests. Strict audit returned 138 pending
roadmap records without other diagnostics. Retain the published statuses,
continue the remaining verification and run the merged Mac gate before squash.

### Integration with main 25a0faacfc, 2026-12-16

Sync f19dbf3ac8e7f014818e4bf5abb1ebfeeb09d941 adopts the integrated
roadmap, XR stages, acceptance links and feed from main unchanged.
The new main already distinguishes published delivery from pending
acceptance. The original staging commit is retained in history. Site
validation passed for 298 entries. The first combined audit found 48
stale report diagnostics across 18 of 70 manifests.

Commit 51a4ac985b50ffd21a9af1663963ac90fb45be2b refreshes the window
and layer checks with `docs/evidence/window-main-619.json` and
`docs/evidence/layers-main-619.json`. All 35 window and Windows export
checks passed on the standalone Mac runner. The layer, header and genre
checks passed. The other 16 manifests retain the current main records.
Earlier observations remain available as historical evidence only.
Their changed inputs include build configuration, client and view files,
the web walk and the site feed. Repeat those checks against the relevant
builds before promoting them.

The final diff changes 54 manifests. Strict audit and check_feature.py
--ready each reported zero errors for those 54. No release or roadmap
status was modified. Current CI and merged Mac quick remain pending.

### Integration with main 67f600ec70, 2026-12-16

Sync 3a0a5878ab5d80de2adf988e52d29a23eb094138 preserves the new SIMD
entry and all upstream roadmap decisions. On this tree all six catalog
sections passed, 340 skills and 26 intents validated, and WizardAgent.cpp
passed syntax checking. With a prebuilt Mac Debug MCP executable from
ed9f4e53b0 and this checkout as engine root, the four discovery calls
passed with the editor disabled. The standalone window and packaging
checks passed 24 + 4 + 7 assertions. The layer and genre checks passed
and the negative fixtures were rejected.

e0568d0d11ce74790b70553d834e2e5e997eecb1 refreshes the five affected
manifests in docs/features and their simd-{wizard,discovery,windows,layers}-619
records in docs/evidence. All 54 manifests passed --ready, partial and
strict compliance with zero errors. No platform or interactive Studio
results were inferred. The combined Mac quick run and current CI remain
to be checked before integration.

### Integration with main 08bcf4323d, 2026-12-17

46751b97cd0de8af2f4b4497f375716d8c248b36 incorporated 08bcf4323df35bcc79960bf6eb946b77d1edd8e0 with no changes to roadmap status, policy or validation. Strict audit identified 60 diagnostics across 22 of 54 previous records. 9c00ea3f6173440492f38630a89b911540229964 records the three v50-simd reports in docs/evidence and refreshes four docs/features manifests. Catalog and WizardAgent syntax passed with 340 skills and 26 intents. Window and packaging checks passed 24 + 4 + 7 assertions. Layer and genre fixtures passed. The scalar ScriptEngine check failed in GridStepMasks.h with both Emscripten 3.1.74 and 6.0.13. See #636 for the separate fix. The Metal marker was retained on Mac and excluded by em++, but this alone does not establish a full web build.

The 18 records awaiting current build, MCP or CI evidence retain main's values. Their historical results are not assertions about 5.0. Feature readiness, partial audit and strict audit passed for the remaining 36 manifests with zero errors. Repeat the deferred checks on their actual targets. Hosted CI and combined Mac quick pending.
