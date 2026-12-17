# Windows CTest fixtures

Build owner. Branch `codex/windows-ctest-fixtures` at `affc2c4b13399ef2a48d1397e686e646b932b2d8`.
[First main run](https://github.com/chromealex/AIVERSE/actions/runs/49716274626/job/153162082558),
[second main run](https://github.com/chromealex/AIVERSE/actions/runs/49721831810/job/153226038236)
and [#565](https://github.com/chromealex/AIVERSE/actions/runs/49755269159/job/153276405442)
all failed speech_mcp on a non-ASCII write, online_mcp on a JSON read,
online_backend on removal of a busy SQLite file and video_clip_ops
at the 60-second subprocess limit. Test explicit UTF-8, scoped connections
and a clip-only batch timeout inside the existing 600-second CTest budget.
No changes to runtime code, MCP operations, assertions or credentials.

## 2026-12-16, first verification

Plan 17886701aad9228261aa877a2e6db4d50ad94f69.
Commit 0e180615fa94e967eee09447c6df5133410b0e06 on codex/windows-ctest-fixtures
uses explicit UTF-8 in tests/speech/{speech_mcp,fake_tts_provider}.py and
tests/online_mcp.py. tests/online/online_backend_test.py closes SQLite
handles on exit. tools/mcp/workspace_stdio.py has a keyword-only timeout,
60 seconds by default. tests/video/video_clip_ops.py requests 540 for its
four operations. All assertions and the CTest limit of 600 seconds remain.
No runtime, public API or save changes.

Mac tests with Debug tools and a prebuilt MCP server
- tests/online/online_backend_test.py passed the client, Lua and party
  scenarios after an initial server startup timeout. tests/online_mcp.py
  passed. The six changed Python files compiled and a mocked subprocess
  received 60 seconds by default and 540 on explicit request.
- tools/skills/audit.py --strict passed. tools/mcp/audit_registry.py
  timed out at startup twice. Real clip test pending.
- PYTHONIOENCODING=cp1252 python3 tests/speech/speech_mcp.py failed on
  speech_lines. The fixture now writes UTF-8 correctly, but the separate
  bake_lines.py process still writes raw Cyrillic JSON to a locale-dependent
  stream and encodes the provider input with the host locale. Next, fix
  those two pipe boundaries and rerun. Windows and Mac quick pending.

## 2026-12-16, speech provider and live video

Commit 72f0f912f5bb62e83340b3b04f1ce63ae24bf355 on codex/windows-ctest-fixtures
updates tools/speech/bake_lines.py. Provider text uses UTF-8. JSON stdout
escapes non-ASCII characters so a Windows pipe can transport the same
decoded strings. Files on disk stay UTF-8. The provider test decodes
the input bytes explicitly. No change to MCP schemas or game formats.

The [Windows check on #617](https://github.com/chromealex/AIVERSE/actions/runs/49749747641/job/153257932069)
also failed just these four tests. That run did not contain the fixes.

Mac verification on the source commit above
- docs/evidence/windows-ctest-fixtures-repeat.json records the exact
  commands with TEST_BIN and AIVERSE_TEMPLATES_DIR pointing to the Debug
  tools and templates for 320d6b6c44 (matching native sources). MCP_TEST_BIN
  was an existing Debug server with a game client. AIVERSE_PYTHON selected
  Python 3. No cache sharing or rebuild of the GUI editor.
- A cold server startup hit the unmodified wait_port limit again on
  the first recording attempt. After running aiverse_server --help,
  the full online backend test passed including in-process party data.
  Both MCP tests passed, including speech with PYTHONIOENCODING=cp1252.
  Registry and strict skill audits passed. The Python probe checked
  the default and opt-in timeout and compiled all seven changed scripts.
- A separate run of python3 -B tests/video/video_clip_ops.py
  "$MCP_TEST_BIN" . passed with a real game client. ffprobe reported H.264
  with 45 video frames at 480 by 270 and AAC. The replay contained
  31 frames and lasted 1.033 s. The unchanged out-of-project rejection
  also passed. Site check passed with 293 entries.

Next, check all four CTest results on a Windows runner. Native MSVC
and the merged-tree Mac quick gate have not been verified on this branch.

## 2026-12-16, software OpenGL for the Windows clip test

[Hosted Windows job 153348982293](https://github.com/chromealex/AIVERSE/actions/runs/49776678996/job/153348982293)
on 1c07d8b968 passed speech_mcp (0.51 s), online_backend (4.93 s)
and online_mcp (0.65 s). Only video_clip_ops failed out of 980 tests.
The batch reached 540.10 s. Increasing the timeout alone was insufficient.
PlatformWin32.cpp shows a modal dialog when WGL context creation fails.
The CI log did not prove that the dialog was open.

Commit 0af93d7976b9339642ceddbbf28e8ca7166ae347 on
codex/windows-ctest-fixtures updates .github/workflows/ci.yml and
tests/video/video_clip_ops.py. Windows CI downloads the
[MSVC Mesa build](https://github.com/pal1000/mesa-dist-win/releases/tag/26.3.1)
and checks its SHA-256 before extraction. A temporary copy of the real
client and server uses only the two x64 OpenGL DLLs with llvmpipe.
No global driver install or change to packaged files, APIs, CTest
selection or video assertions. The driver is used only for the clip test.

Mac verification
- Parsed the Windows job with Ruby YAML and checked its new Bash step
  with bash -n. Downloaded the exact archive, checked SHA-256 and
  extracted x64/opengl32.dll and x64/libgallium_wgl.dll.
- docs/evidence/clip-ci-driver-622.json exercises the Windows staging
  code with placeholder executables and the verified DLLs. MESA_CHECK_DIR
  contains driver.7z and deps/x64. The test checks all four copies and the
  original directory. The Windows DLLs were not executed here.
- The same report records real macOS client and MCP runs. The clip had
  45 H.264 frames and replay lasted 1.033 s. Both MCP checks passed.
  The earlier Mac quick on 1c07d8b968 hit nav_sparse_hierarchy at 240 s.

Next, inspect the Windows run on the refreshed branch. A rendering
or codec failure must still fail the test.

### Main sync, 2026-12-16

Commit 26643a04f2a8fe2a005de2f4134bba4411c4b50d brings main cec3f65ba5 into
cd56e425300a2f8e7d2d814863e3a08dad747725. Verified that docs/agents/feature-policy.json
and docs/devlog/systems.json preserve the PR records and add the PhysicalSky
entry unchanged. Regenerated docs/devlog/live with python3 tools/site/build.py
feed. The site check passed 294 entries with no errors. The partial compliance
audit against origin/main passed. No runtime edits were made to resolve conflicts.

The first Mac attempt at 1c07d8b968 timed out only in nav_sparse_hierarchy. The second at cd56e42530 passed that test in 168.06 seconds with two CTest workers. Neither run covers this new main. No thresholds or test selection changed.

Before integration, verify strict readiness, CI and the Mac quick gate against
the current merged tree.

### 2026-12-16, hosted MSVC CTest and refreshed fixture evidence

Commit 3ad1381b68710e678134d1bcf51d6aa216441464 updates the two pending
fixture checks after testing cde6689ef545a9309819b8cb9475ccf30abbe182.
[Hosted Windows job](https://github.com/chromealex/AIVERSE/actions/runs/49796406730/job/153417098042)
at cd56e425300a2f8e7d2d814863e3a08dad747725 used identical workflow,
test and tool files. Its build, Mesa preparation, CTest and bot matches
passed. Of 980 CTest entries, 963 passed and 17 were skipped. All four
affected tests ran. The clip case took 193.78 seconds. This records the
test steps only, independently of the packaging result.

The Mac quick run at cd56e42530 failed only sun_vsm_renderer_casters_metal,
which timed out at 180.15 seconds. The isolated CTest repeat passed in
123.17 seconds. Neither result establishes the final merged-tree Mac gate.

[Commands](../evidence/windows-msvc-622.json) and
[log](../evidence/windows-msvc-622.log.txt). Repeated the Mac driver
staging, live clip, speech and online MCP probes using MESA_CHECK_DIR
and MCP_TEST_BIN as above. Verified the hosted SHA, steps and CTest log
against GitHub. All four scenarios passed. The strict check for this
manifest now reports only the 210 inherited registry diagnostics on
cec3f65ba5. Next, check the synced CI and full Mac gate before squash.

## Main 25a0faacfc

The Mac quick run at b6664a1b88e2e6e30b997bb2602d5a3b0e1773ff
(tree b5b1a6d47d2362a076886e40dc5fa712a8f49d2f) passed all three
stages. CTest took 3045.41 s, with 981 passes, seven skips and no
failures. The previously timed-out Metal caster test passed in 156.36 s.
Main changed while this run was in progress.

Sync ac7b74b64eb48673e5ec5e55d036a1a761b7cfa9 preserves the receipt
for each main roadmap row, adds the Windows test entry and regenerates
the feed. Site validation passed for 298 entries. At that revision the
Windows workflow and fixture sources still matched job 153417098042.
Commit 43ec37fab2ee14807704a8ec089e7e9fa3156f72 updates
`docs/features/windows-ctest-fixtures.json` with
`docs/evidence/windows-main-622.json` and its log.

The first video run could not find a client beside a symlinked MCP
binary. A separate copy of the Mac Debug server from b6664a1b88 next
to the Release client from 4461d48082 ran both clips, speech and online
MCP successfully. These binaries predate the latest main. This checks
the fixtures independently of the combined Mac gate. No global DLL
changes. Both strict feature readiness and audit against 25a0faacfc
passed with zero errors. Verify CI and the combined Mac quick run before
squash.

## HTTP 415 delivery on Windows, 2026-12-16

At a3dfff6ca441a6f23a928d23e12d945584012a6a the
[MSVC run](https://github.com/chromealex/AIVERSE/actions/runs/49839846248/job/153570449131)
passed speech_mcp (0.79 s), online_mcp (0.79 s) and video_clip_ops
(262.14 s). online_backend failed at the text/plain POST with WinError
10053 reading the response status. Check bounded consumption of the
rejected request body in tools/online/server.py with a deterministic
regression and keep the original live 415 assertion. Do not retry the POST.

The first Mac quick run hit a host stall and timed out in skill_library_isolation
(4454.18 s). The second passed that test in 358.61 s and the main unit
suite in 1963.86 s. It timed out in nav_sparse_hierarchy at 240.13 s
and animation_video_mocap_ops received one frame instead of three.
Both runs were stopped after failure. The Android emulator job recorded
APP_CMD_DESTROY before initialization and a zero return code, with an
empty crash log. Recheck all three platforms on the updated revision.

Plan 6f7f8274275e03c94a7dc6cb41018409a747fe45 covers the newly
observed HTTP disconnect. At bb76da5d198964f5bea2306f64064654b4580bd6
tools/online/server.py sends the same 415 before draining at most the
declared, size-checked body. The total read budget is one second and
the connection closes afterwards. No JSON decode or route executes.
The pre-existing 413 limit still fires before reading an oversized body.

The new POST and PUT assertions in tests/online/online_backend_test.py
failed on the old handler with unread bytes. Both passed on the fix.
On Mac 100/100 real loopback requests received HTTP 415 without retries.
speech_mcp, online_backend and online_mcp passed in 53.42 s combined.
See docs/evidence/windows-http-415-622.json. Recheck after merging the
SIMD changes and require a hosted Windows result for the new version.

### Integration with main 67f600ec70, 2026-12-16

523d511b157f907ab36a95a39be38f37a77898ce retains the first HTTP
verification. Merge 521957eb7d016c97867d96623a2b687a8c652dc3 keeps
both roadmap entries and the new upstream SIMD policy. On this tree
the boundary regression and 100 loopback requests passed again, as
did the skill catalog (340 skills) and site validation (298 entries).
4b4cc23db2a7c622e33ecfe74ebcd1ca9b1edf45 records this in
docs/evidence/windows-415-simd-622.json, its log and
docs/features/windows-ctest-fixtures.json. Partial compliance passed.
Strict validation reports five diagnostics for the pending Windows and
test results. Run the new hosted jobs and the complete Mac quick suite
before integration. No test threshold or test selection has changed.

At a0e7ab3955c0d50fecff4f2bff87abbe00f36885 preserved the Windows workflow, speech, MCP, clip tests and database lifetime changes in d43151bdffd221e29178d9a7059c2a99e1f1d7a2. Only tools/online/server.py and tests/online/online_backend_test.py now differ outside the delivery records. The remaining delta covers bounded request draining for HTTP 415. The updated roadmap and feature record track this reduced scope. Regenerated the feed and verified the diff. Repeat the boundary checks and live probe after the documentation sync. New Windows and Mac quick verification pending.

### Integration with main 08bcf4323d, 2026-12-17

3514dc5aab73fa5518919ed1355ecf2331dd79c4 integrates 08bcf4323df35bcc79960bf6eb946b77d1edd8e0. 05b0c4b7d718567ed0e63167c87f7eab7051e3d5 records docs/evidence/windows-415-50.json with the direct POST and PUT checks and 100/100 HTTP 415 responses on Mac. [Windows MSVC](https://github.com/chromealex/AIVERSE/actions/runs/49874506842/job/153693349171) at a533df0d9e63a4800c2966c2a6269f3958b34888 finished successfully, zero failures out of 986 CTest cases. Confirmed speech_mcp (0.92 s), online_backend (5.16 s), online_mcp (0.64 s) and video_clip_ops (262.89 s). The HTTP server and rejected_body_checks are identical. The newer SQLite connection cleanup is retained from 5.0.

1cc7bd0f47ffc92faf20fc541d1b5b2cba997ac8 records that scoped result. Feature readiness and strict audit passed. Verify the full updated tree in CI and Mac quick before squash.
