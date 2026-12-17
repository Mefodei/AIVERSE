# WebGPU twins and the Skirmish Release pack

Branch `codex/a05s-scenes-50`, base `1a28b0babf96cd2bbbbb8b1bae7525db6de5bfbd`.
No active separate WebGPU branch was found. The test target fix in
`93b620619585f52895b6833e4d0eaf986554721f` touches CMakeLists.txt,
docs/webgpu.md and tests/web/webgpu_twin_results_test.mjs. Game flags
and algorithm tolerances are unchanged.

## Test page

Emscripten 6.0.13 Release with SIMD produced four JS exception imports
with vector arguments. Chrome stopped after four families. A targeted
bake-sdf run reproduced the type error. Lowering only the test page's
LLVM LTO level removed all four imports. Neural still stopped on a null
function with the default regular stack, including in an experimental
Wasm exceptions build. A 2 MiB regular stack fixed the neural check.
The final clean CMake target matches the successful isolated link.

Evidence commit `65d3f0a48dc64955618858d98c0b30fbead54739` contains
docs/evidence/webgpu-twins-50-93b620.json and its .log.txt. Built
aiverse_compute_gpu_web with AIVERSE_WEBGPU=ON, default web exceptions,
Release and SIMD. Built aiverse_compute_gpu_metal, aiverse_wgsl_pack_test
and aiverse_web_graphics_settings_test locally with
AIVERSE_SPATIUM_METAL_GPU_TESTS=ON. Used an existing Mac aiversebuild
for the content-exclusion test only. The 195-program pack missed the
audio kernel. Reapplied the saved audio translation to recover the
196-program pack with the historical digest. Metal and all 21 Chrome
groups passed with no skipped families.

## Local Release packaging

Evidence and manifest commit `a09b78baa8b4ec8afc5198eb0f74e900427f006b`
contains docs/evidence/webgpu-skirmish-50-65d3.json, its .log.txt and
docs/features/gpu-twins-webgpu.json. The two JSON files preserve the
test commands. Reproduction requires external build inputs. WEB denotes
the Release Skirmish aiverse_client build, W the private verification
area, G the previous shader toolchain with SPIR-V-enabled Tint and GLSL
translator, AN the prior audio translation and PACK the local project's
webgpu/shaders.wgslpack. No generated package belongs in the repository.

Built the stock Skirmish template on the base sources, with WebGPU,
SIMD and AIVERSE_WEBGPU_PACK enabled and physics disabled. Its initial
CMake post-build copy carried 196 programs. The test-only target edits
above do not affect that client. Used record_misses.mjs on map 0 in
spectator mode, then with adaptive-fake-ms=40 on desktop and emulated
mobile. The initial 44 missing graphics pairs grew by 19 and 11. The
first available Tint lacked SPIR-V input. Switched to the local enabled
build and translated 74/74 pairs. Preserved all original shader mappings,
repeated the CMake copy_if_different command with the updated pack and
ran tools/web/stage_static.py. Checked the staged pack and data separately.
The final copy did not require a second game compilation.

Final local pack SHA-256
`d6562c7a7c54434a211d9495b871b94f509801a8bde2d34c7455852219224e43`,
3023029 bytes, 104 graphics pairs and 166 compute programs in 245 modules.
Separate Tint invocations produced different pack hashes, so use the
recorded final digest for this artifact only. Both menu profiles and
the quality scans passed during recording. On the final staged static
build, Chrome on Apple Metal stayed on WebGPU with zero missing shaders
through the lowest observed desktop and emulated touch gameplay quality
settings. The final staged pack separately passed 21/21 CPU comparisons.
The initial path check flagged Emscripten's virtual home in index.js.
The final scan exempts that exact virtual literal and checks real roots.
An early evidence script also failed on empty-array handling in Bash.
The corrected full script completed successfully.

Structural validation passed. Strict validation reports only platforms
not_run. Next run the native Vulkan and GLES fixtures on suitable hosts.
No physical device, other browser, publication, CI or merged-tree gate.
The packaged result covers Skirmish and the tested entry points only.
