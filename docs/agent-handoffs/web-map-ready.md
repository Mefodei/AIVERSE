# Web map readiness

Base d3674b359f. Reuse existing map loading, shader readiness and progress smoothing. Avoid repeated view footprint calculations and stop waiting for progress easing after web resources finish. Verify map progress timing on CPU and compile the client.

c98a1cc85551b1baa041b60734763f0a02fd5423 — docs/features/web-map-ready.json and docs/devlog/systems.json. Feed generation and staged privacy check passed. Next remove the progress tail and test under frame budgets.

f9001a74b15a94565873498ad3c0dca69583fb86 — apps/client/ClientLoading.cpp, engine/splash/SplashScreen.h, tests/splash/boot_steps.cpp. Staged checks passed. Next run splash tests and build client, verify release timings separately.

8169153cb38f2694d7c80a8b015aff7b6ade79fb — tests/splash/boot_steps.cpp. First run at f9001a74b1 failed (1/2), CPU shader unsupported. Check that specific headless result and exercise the real clocks. Mac splash_choice and splash_boot_steps passed 2/2. Progress tail from 90 percent removed 5/11/23 frames at 30/60/120 Hz. Next verify preview delivery with compressed files and cache revalidation.

99ff590a8c89ae2ccdf65d815ee63cc24d7e8c76 — tools/web/serve.py, tests/web/serve_test.py, CMakeLists.txt. Loopback preview tests passed including 304, identity, HEAD, stale sidecar and isolation. Mac aiverse_client built. Emscripten wrapper selected an incompatible Python, retry with SDK Python override before combining the browser verification.

4969eaa57eab744716ba77b1c96b762631de4599 — combined web-parallel-bootstrap and web-map-ready. Diff and privacy checks passed. Emscripten Release flags with Python 3.12 and em++.py compiled apps/client/ClientLoading.cpp to a WebAssembly LTO object. No new full web link. Next run combined CTest suite and feature checks.

06aac71d1458f5819914f17f8dafcd847d82c3e6 — combined verification. Node syntax and CTest web_preview_server, web_stage_static, splash_choice, splash_boot_steps passed 4/4 (docs/evidence/web-map-ready-06aac71d14.json). Local preview Release Valley JS, WASM and startup parts alone: 20925062 raw bytes, 9925369 transferred, decoded bytes identical, all conditional repeats 304. Browser first frame timings in web-parallel-bootstrap.md use the previous client binary. Next run a full Release web link and merged-tree Mac quick gate before main.

bfbe73fb41b56355ce2857345947ef33878dc453 — initial compliance flagged uncovered policy mapping and pre-integration documentation in the older staging report. Both manifests now reference the combined test report. Keep the original staging evidence for benchmark provenance. Next verify release tree equality.
