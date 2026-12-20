# WebGPU pack and optional FX client checks

Code 893ef3999df2f1156eb02a03e16437e06b8038d6 from cee45320b515dd0de3ffa27cdb9a57053e67d2a3
on codex/webgpu655. See docs/features/webgpu-web.json and docs/features/spectrafx-functional-volumes.json.
Paths include .github/workflows/ci.yml, apps/client/GameClient.cpp, docs/devlog/systems.json,
docs/webgpu.md, tools/webgpu/record_misses.mjs, tools/webgpu/record_pack.sh,
tests/web/webgpu_record_pack_python_test.py and tests/web/webgpu_ship_pack_test.py.

Issue 655 reproduced with Apple Clang and cached client target flags using
-fsyntax-only -DAIVERSE_CLIENT_NO_FX=1 on the original GameClient.cpp. The stub
had no particles() accessor. The edited unit passed with the same flags and with
the normal FX configuration. CI adds an Emscripten compile of the affected object.

Job 156141996675 compiled the WebGPU backend. Eight passes saw zero misses
without a pack, and the empty corpus failed translation. The old filter hid
the selected backend. The precise browser failure cannot be established from
that log. CI pins Playwright 1.59.1 and explicitly selects SwiftShader for
recording, playback and twins. Capture now rejects fallback, including with a
stale corpus, and rejects an empty initial capture before translation.

Local checks passed
- bash -n tools/webgpu/record_pack.sh
- node --check tools/webgpu/record_misses.mjs
- node tests/web/webgpu_chrome_flags_test.mjs and node tests/web/webgpu_twin_results_test.mjs
- python3.12 -B tests/web/webgpu_record_pack_python_test.py and webgpu_ship_pack_test.py
  (stubbed browser and translator)
- python3.12 -B tests/web/webgpu_pack_extend_test.py (5 cases)
- Feature manifest structure for both files and git diff --check.

CI 50615286311 was pending when checked. Next run the complete web and web-webgpu jobs
on the new revision. Actual Linux browser, Emscripten, release and Mac quick are pending.

## Linux WebGL confirmation

[Run 50617299653](https://github.com/chromealex/AIVERSE/actions/runs/50617299653/job/156186868786)
on 95a805799375beb5db9d16f6305947e60a71e412 passed the Emscripten GameClient.cpp
object build with AIVERSE_CLIENT_WITH_FX=OFF. Both Chromium smoke tests ran on
the standard build. No claim of running the no-FX configuration in Chromium.
The WebGPU job is tracked separately. The owner permits integration after
focused checks and full Mac quick. Earlier feature readiness stays open.

## First canvas and missing shaders across reloads

3fb0405edc574425beda74c0dce6bef57fcc2b09 from 0786d65015.
Job 156186868709 selected SwiftShader, created a device and reported the first missing
graphics program. Device destruction and two external Instance errors preceded WebGL2
fallback. [Chromium 575926500](https://issues.chromium.org/issues/575926500) documents
matching canvas loss without Emscripten. The CI job selects software ANGLE and Vulkan
together in tools/webgpu/chrome_flags.mjs instead of forcing only the WebGPU adapter.
The real canvas remains in all passes. No C++ instance lifetime or player fallback changes.

engine/gfx/webgpu/GfxWebGPU.cpp emits misses to the optional recorder binding.
tools/webgpu/record_misses.mjs keeps the original polls and validates keys before
writing. .github/workflows/ci.yml runs the browser regression before game recording.
Updated docs/features/webgpu-web.json and docs/webgpu.md.
Mac Node checks passed for tests/web/webgpu_chrome_flags_test.mjs,
tests/web/webgpu_twin_results_test.mjs and tests/web/webgpu_miss_reload_test.mjs.
The last test executed both EM_ASM snippets in local Chromium with Playwright, navigated
before the first poll, recovered both shader records and still reported WebGL2.
Python 3.12 tests/web/webgpu_record_pack_python_test.py and tests/web/webgpu_ship_pack_test.py
passed with their existing stubs. Manifest structure and git diff --cached --check passed.
Next run the full WebGPU browser job including real shipped playback and twins on Linux.

## Linux macro regression — ee3d40ce155b512272a42d94e31f551e935bc9bd

Run 50621306137 failed compiling the EM_ASM calls in engine/gfx/webgpu/GfxWebGPU.cpp. Parenthesized both object literals. tests/web/webgpu_miss_reload_test.mjs now checks C++ preprocessing before execution. The assertion failed before this change and passed afterwards. Local Chromium retained both records and detected fallback. Repeat the Linux job before integration.

## WebGL2 route in Linux smoke — 33062a2aab66f73825f90f1b6ba82dfd86a843f3

Run 50623836517 produced a 1042481 byte pack and verified the WebGPU default and fallback without the pack. The independent WebGL2 test attempted WebGPU first and failed on the missing adapter. .github/workflows/ci.yml selects gfx=webgl2 through platform/web/smoke.mjs argument 5, retaining spectate and map settings. No console error exclusions added. Node syntax check passed. Repeat Linux smoke and twins.

## Wait for the browser verdict — f7c4fbf74585beaca8d30b6740175e7c8fcb5ff9

Run 50635454397 passed shipped WebGPU, fallback and WebGL2 smoke. A recording round returned zero before the strict check found five missing kernels. tools/webgpu/record_twins.sh now waits for the summary or skip marker used by the verifier. Local Chromium passed tests/web/webgpu_miss_reload_test.mjs with a delayed compute miss after the device banner, and webgpu_twin_results_test.mjs passed. Repeat the empty-pack Linux check for all nine software families.
