# fxBisect did not compile when called (2026-12-22)

Branch `feature/fix_fxbisect`, base `773b14710f`, code commit `a2167a07dc`.

**Problem.** `fxBisect` in `engine/core/FixedNumerical.h` passed the `std::optional<Real>` of the callback to `q16`,
which takes a `Real`. It is a template, so the error appeared only for a caller, and there was none.

**Change.** Three places read the value inside the optional; each is reached only after the check for an empty one.
The other functions of the header had no such error. API and formats are unchanged.

**Tests.** `tests/numeric_mode_test.cpp` now calls every function of the header. With the old header it does not compile.
On an arm64 Mac, Release, `ctest -R '^numeric_mode'`: `numeric_mode`, `numeric_mode_float` and `numeric_mode_debt`
passed, 3 of 3.

**Integration.** The owner chose `main` (22 December). The change was rebased on `27eb30dddd` as `969dc7ec02`
(branch `integrate/fxbisect-main`), and Mac quick (`run-tests.sh --quick`, x86_64, Debug) ran on that exact tree on
23 December: 1087 tests, 1080 passed, 0 failed, 7 skipped by the suite itself (`museum_range_assets`, `video_clip_ops`,
`material_technique_frame`, `model_triplanar_frame`, `prisma_compositor_metal`, `quake3_bsp_frame`, `lens_metal_frame`).
Record: `docs/evidence/fxbisect-mac-quick-969dc7ec.json`.

**Evidence of the manifest.** The new record replaces `r50-noise-619-mac-1217` as the test report, which was stale:
shared files changed after it. The noise benchmark was not run again; its figures are still those of that older record.

**NOT RUN.** Windows and Linux.
