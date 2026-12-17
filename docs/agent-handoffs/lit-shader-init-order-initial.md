# Windows: some builds no longer start without the main lit shader

Branch `fix/lit-shader-init-order`, base `main` at cec3f65ba5. Code commit 4a7a488786.

## Problem

Some MSVC Release builds cannot start the 3D renderer: `fragment shader: ERROR: 0:49: unexpected token`. The `lit`
fragment source then holds a few garbage bytes instead of the shader. `kLitFSStorage` (the text) and `kLitFS` (a pointer
into it) were two inline variables with dynamic initializers. In such a build the pointer is taken before the text is
built, so it points into the string object itself. A given binary either always fails or never does.

## Change

`kLitFS` and `kLitMSL` own their text in a static local of their own initializer, so there is no second initializer to
order. `modelMslText()` in `ModelShaders.h` already works this way. The shader text is unchanged.

## Evidence

Windows MSVC Release, `sun_vsm_renderer_casters_vulkan`, rebuilt each time: without the fix the renderer did not start in
4 of 5 builds; with it, it started in 4 of 4, and the full test passes. `shader_source_storage`, `sun_vsm_sampling` and
`sun_shadow_slope_glsl` pass on Windows, Linux gcc and clang, and MinGW.

## Not run

macOS and Metal, the Mac quick gate, iOS, Android, the full CTest.

## Next step

Review; squash into main. `SpectraVolumeGpuShaders.h` and `SpectraVolumeRenderShaders.h` use the same two-variable pattern;
no failure was seen there and they are not changed here.

### Mac verification, 2026-12-16

Commit e819a0fe48d5674be4b83388652fd7d6daf9a23e updates
`docs/features/lit-shader-init-order.json`.
At abc54ac86e034063eb560f7ac88d5df0abdaeee6 the Mac AppleClang
probe `docs/evidence/lit-shader-mac-629.json` compared both dumped shader
sources with cec3f65ba5. The 94,255 GLSL bytes and 74,086 MSL bytes matched
exactly. The two storage runs took 248.551 and 171.982 ms including startup
and file writes. The VSM sampling test and depth atlas mock also passed.
No physical GPU or timing improvement claim.

Partial audit against cec3f65ba5 passed. The strict audit has the 210
inherited diagnostics plus four related to the pending publication,
its dependent checks and the done roadmap row. Verify release evidence,
current CI and the combined Mac quick run before squash.

### Main sync, 2026-12-16

Commit c97ea2dacf merges main 25a0faacfc. Conflicts were only in
`docs/agents/feature-policy.json` and `docs/devlog/live/site.json`; the code
of this change is the same as before the merge. The policy entry is no longer
the first one in the list, so the next entry added there does not conflict with
it. The roadmap row is `in-progress` again: the publishing check is open, so
`done` is set when the branch is squashed into main.

Checked: `tools/site/build.py check` and `tools/agents/check_feature.py`, 0
errors. NOT RUN: builds and tests on the merged tree, left to CI.
Next: CI and the Mac quick run on the merged tree, then squash.

### Integration with main e281cf2f4e, 2026-12-17

35aac1beb6e27805fa58dd8bd58a575aa301965a preserves the source storage fix against e281cf2f4e3e3b281e896bc5e2e91577bd3e31bd. Recompiled the before and after probes. GLSL (94,255 bytes) and MSL (74,086 bytes) were byte-identical. Both VSM checks passed. 47165ad7ee43b11a684379cc7d214d277b0fab08 records the hashes and timings in docs/evidence/lit-shader-mac-629-50.json. Site validation and partial audit passed. Three strict diagnostics remain around publication and readiness. No new capture or publication claimed. Verify Windows, CI and merged Mac quick.
