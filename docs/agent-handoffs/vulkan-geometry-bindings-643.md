# Vulkan compute geometry access — issue #643

Stage `5dbd81219621425259e395e42a4cdec7f4d3837b` on
`codex/vulkan-geometry-643` from `3e4631106c`, with main included.
Implementation `bd869ae2a161ef79d8cca1a8bd9b996f9fafd3b9` and
`0142b63484096c216bece2ff9c1ec3a2e1fd078c`. Tests were recorded
at `409765e14d8a2828c950643a7f3431b687c25f4f`.

## Contract and scope

The storage usage flag describes the native allocation. Vulkan also
checks the declared buffer role. The shared write admission predicate in
`engine/gfx/vulkan/VkCompute.cpp` admits Storage and supported Indirect
layouts at binding and submission. A dedicated Vertex or Index binding
poisons ordinary dispatch. Explicit geometry reads continue to check
immutable sources and limits. Read-only access relies on the existing
trusted shader qualifiers. No new SPIR-V reflection or shader fork.

`engine/render/LumaWeaveHybridAoGpuBuild.h` and
`engine/render/LumaWeaveHybridAoAlphaGather.h` use the same checked
input pair for opaque and cutout gathers.
`engine/render/RtDeform.cpp` also routes the storage-source capture
variant through slot 2. Device-address RT, Metal and GLES keep their
existing native paths. WebGPU already describes access in WGSL
bindings. No other backend was changed or tested on hardware here.
No new compute algorithm, GPU buffer, pass, upload or readback.

See `docs/vulkan.md`, `docs/luma-native-lighting.md` and
`docs/terrain/geometry-clipmap.md`. Plan in
`docs/agent-handoffs/vulkan-geometry-bindings-initial.md`,
manifest in `docs/features/vulkan-geometry-bindings.json`.

## Checks

* `python3.12 -B tools/agents/evidence.py --id vulkan-geometry-643 -- bash -ec …`
  recorded the complete command and log in
  `docs/evidence/vulkan-geometry-643.json` and its matching .log.txt.
  Clang C++20 with warnings as errors accepted VkCompute and
  `tests/render/rt_deform_visibility_vulkan.cpp`. The latter now checks
  both prohibited roles before the real positive pose and BVH dispatch.
* `tests/render/lumaweave_hybrid_ao_gpu_layout.cpp` with RtDeform
  passed 12477/12477 checks in Debug and NDEBUG on a recording device.
  A denied slot 0 or 1 prevented dispatch for each gather, a fresh
  encoder succeeded, and the Vulkan pose source used a read binding.
* Standalone two-source linking of `rt_deform_visibility_caster` failed
  because the test also uses model, renderer and runtime owners. The
  existing 4412f941cb caster object and CMake link recipe with the
  updated RtDeform object linked privately. That binary passed twice.
* Structural and partial audits passed. Strict readiness returned 1
  solely for platforms. Integration owns the independent Vulkan
  device report. Rerun `rt_deform_visibility_vulkan` on the reported
  Windows RTX 4080 if available. No Windows, full Mac, CI or release
  claim from this branch.

### Galaxy A05s integration

On e4d432359d the actual Vulkan test compiled all shaders but failed the assertion at line 142, which required rejection of the writable Vertex binding. On 1114e3df7b the revised Vertex and Index negative cases passed three times. After the additional source read fix the same test passed three times at 68be948368. The last three runs at 028d35bc20 cover the complete documentation scope, with matching host and device SHA-256 recorded in 55e241d84d.

Android arm64 Release, API 28. Built the Vulkan library and its shader compiler dependencies with CMake. Linked the regression translation unit directly with the resulting flags and libraries, RtDeform, Model, Animation, TextureCodec and the non-entry objects of the STRATA benchmark. A tiny main forwarded argc and argv to aiverseMain and translated thrown exceptions to failure. The first link identified missing model and codec owners. Recompiled those sources, stripped debug information and mapped source paths before checking and transferring the temporary executable. Ran with --require-device, preserving rejection of unavailable capabilities. The device reports the existing UByte4 fallback and no GPU timing for this test. No timings are inferred.

Reports are docs/evidence/vulkan-643-android.json, docs/evidence/vulkan-643-final-android.json and docs/evidence/vulkan-643-integrated.json. The separate STRATA rerun in docs/evidence/strata-vulkan-access-50.json also passed. Windows on RTX 4080 remains open.
