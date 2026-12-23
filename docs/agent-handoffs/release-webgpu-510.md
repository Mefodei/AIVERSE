# Release web sample verification

The [previous run](https://github.com/chromealex/AIVERSE/actions/runs/50490771753)
reported zero shader pairs and an empty corpus. Commit
c4d89bb169cef0d80c9d5862de9f942c8fba9299 aligns the web job in
.github/workflows/release.yml with the CI browser and SwiftShader settings.
The WebGPU verification still requires a real pack and fallback without it.
The separate WebGL2 smoke now requires a match at 640x380.

Local checks passed on macOS with Playwright 1.59.1 and Chromium 147.
The first reload check lacked Playwright. After installing it, the two
callbacks survived reload and the device banner did not stop recording.

- node tests/web/webgpu_chrome_flags_test.mjs
- node tests/web/webgpu_miss_reload_test.mjs
- python3.12 -B tools/release/test_release.py
- YAML comparison of the adapter setting, browser steps and smoke options
- git diff --check

Next verify the [dry run](https://github.com/chromealex/AIVERSE/actions/runs/51034391016)
with publish=false. The version is still 5.0.0. This run does not publish
a tag, replace the previous release or qualify versioned 5.1.0 artifacts.

## Completed dry run

Package helper evidence was refreshed in
a02ce010a5b297ff89af1c405aa4938e76ba17c1. Strict compliance against
9ab57827cf passed with one manifest and no errors. The workflow at
c4d89bb169cef0d80c9d5862de9f942c8fba9299 is unchanged since dispatch.

[Release 51034391016](https://github.com/chromealex/AIVERSE/actions/runs/51034391016)
passed all eight jobs. The [web check](https://github.com/chromealex/AIVERSE/actions/runs/51034391016/job/157568718668)
reported 1,168,009 pack bytes, WebGPU on every checked profile and WebGL2
without the pack. The web artifact was finalized. The platform completeness
check passed and both GitHub release and builds branch updates were skipped.
Repeat on the versioned candidate after integration.
