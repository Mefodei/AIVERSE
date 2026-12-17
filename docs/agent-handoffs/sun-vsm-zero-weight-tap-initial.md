# Sun shadows no longer drop out at a page edge because of NVIDIA rounding

Branch `fix/vsm-zero-weight-tap`, base `main` at cec3f65ba5. Code commit 6f481ce37a.

## Problem

`sun_vsm_depth_atlas_vulkan` fails on every run on Windows with an NVIDIA GPU (RTX 4080 Laptop): probe 4 gets 32 instead
of 255. The probe sits on a texel centre next to a page that is not resident. GLSL division is not correctly rounded, so
the filter centre is slightly off, a tap that should have zero weight gets a tiny positive one and asks for the missing
page, and the filter returns -1 (no shadow data). CI does not run GPU-labelled tests, so it did not show there.

## Change

`vsmFilterLevel` skips taps with a weight of 1e-4 or less instead of exactly 0. The Metal path already works around the
same rounding with `metal::precise::divide`.

## Evidence

Windows, NVIDIA Vulkan: the test fails without the fix and passes 3 of 3 with it. The other sun VSM tests pass too.
`sun_vsm_renderer_casters_vulkan` passes with the fix in one build. In other builds, with and without the fix, its
renderer did not start (a stray byte in a fragment shader source); that problem is separate and not explained yet.
Linux clang with ASan and UBSan on lavapipe: `sun_vsm_depth_atlas_vulkan` passes.

## Not run

macOS and Metal, the Mac quick gate, Android, iOS, web, the full CTest. Frame time not measured.

## Next step

Review; squash into main.

### Mac sampling verification, 2026-12-16

Commit e6f9b352b082a0c55cc88723c5b6881c18428bed updates
`docs/features/sun-vsm-zero-weight-tap.json`.
At 61207647f39878f356acf7c40d48bca15e0d79e9 the Mac AppleClang
probe `docs/evidence/sun-vsm-mac-626.json` passed sun_vsm_sampling
and the depth atlas mock. Times including startup were 261.076 and
240.851 ms. These are CPU checks only.

Partial audit passed. Strict audit returned 210 inherited diagnostics,
four publication and readiness diagnostics and an owner update required
for SunShadowSamplingShaders.h. Record the shared filter change in the
virtual sun shadow maps owner without asserting general GPU acceptance.

### Shared VSM ownership

Commit a72c244da4f28888d1d230e6919788e7b44ac1bd records the exact
filter threshold and the two CPU checks in
`docs/features/virtual-sun-shadow-maps.json`. All owner readiness states
are unchanged. Partial audit passed for both manifests. The API ownership
diagnostic is resolved. Strict audit now reports 251 diagnostics including
the outstanding shared owner checks, publication and inherited roadmap
issues. The sampling check cannot certify the renderer, authoring, devices
or the rest of the owner. Complete that work and verify the full merged
Mac tree and CI before squash.

### Main sync, 2026-12-16

Commit 8296c35597 merges main 25a0faacfc. Conflicts were only in
`docs/agents/feature-policy.json` and `docs/devlog/live/site.json`; the code
of this change is the same as before the merge. The policy entry is no longer
the first one in the list, so the next entry added there does not conflict with
it. The roadmap row is `in-progress` again: the publishing check is open, so
`done` is set when the branch is squashed into main.

Checked: `tools/site/build.py check` and `tools/agents/check_feature.py`, 0
errors. NOT RUN: builds and tests on the merged tree, left to CI.
Next: CI and the Mac quick run on the merged tree, then squash.

### Integration with main e281cf2f4e, 2026-12-17

a38f62ad29880306e2e53d828bc93df776febb08 preserves the sampling fix and integrates e281cf2f4e3e3b281e896bc5e2e91577bd3e31bd. Recompiled sun_vsm_sampling and sun_vsm_depth_atlas on Mac and both passed. The second fixture uses a mock atlas. 9b3b6a7941b4676065453e7a24bd8947f42b3470 records docs/evidence/sun-vsm-mac-626-50.json. Site check passed 310 entries, partial audit passed. Strict audit reports 40 diagnostics including publication and outstanding virtual-sun-shadow-maps checks. Physical NVIDIA validation, CI and combined Mac quick remain pending.
