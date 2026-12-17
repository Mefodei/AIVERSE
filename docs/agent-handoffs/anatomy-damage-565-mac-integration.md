# PR #565 · macOS integration · 2026-12-16

Branch `feature/aiv565_integration` merged main `affc2c4b13399ef2a48d1397e686e646b932b2d8`
into the contributor's `bdefcf0f84` at `3d832eea81e9c74c663ae76580073de56bad3382`.
The nine root README files now reflect 341 skills and 166 library packages.
`engine/compute/ComputeTwinCatalog.h` retains both the speech entry and all seven
Schism entries. `docs/devlog/systems.json` targets 5.0.0 since 4.2.0 has shipped.
Regenerated `docs/devlog/live/site.json`. This merge adds no new API or save
format changes to the proposed branch. SHATTER remains the destruction owner
under `docs/agents/destruction.md`.

Built `tests/libraries` with AppleClang, Debug, -O1, ASan and UBSan enabled with
recovery disabled. Built targets aiverse_mesh_fracture_tests,
aiverse_anatomy_damage_tests and aiverse_anatomy_example.
`./run-tests.sh --no-build --build-dir "$BUILD_ROOT/aiv565-review/check" --filter "^library_(mesh_fracture|anatomy_damage|anatomy_example)$"`
passed 3/3 on the combined tree. The committed rerun also passed 3/3.
See `docs/evidence/anatomy-damage-565-mac-sanitizers.json` and its log.
Summary and logs remain under the external build tree's test-reports.

Also passed with Python 3 on the combined tree:
`tools/compute/check_twin_catalog.py` (211), `tools/readme/check.py` (9),
`tools/layers/check_layers.py`, `tools/site/build.py check` (293),
`tools/skills/catalog.py check` (341), `tools/libraries/catalog.py check` (166),
`tools/skills/audit.py --strict`, `tests/skills/catalog_test.py`,
`tools/agents/check_feature.py docs/features/anatomy-damage.json` and
`tools/agents/audit_compliance.py --base origin/main --allow-partial`.

CI for the refreshed branch is pending. The previous run predates this merge.
NOT RUN here: full merged-tree Mac quick gate, native demo, GPU checks,
Windows, Linux, Android and web. The shared build volume lacks room for a
second full Debug tree. Recheck CI and evidence freshness after the merge,
then run the full gate and complete capture and web demo work before integration.

## CTest benchmark scheduling, 2026-12-16

Commit `7a0c97c274f033997f305ba25928dcf99c6f70c9` on
`feature/aiv565_integration` marks library_anatomy_damage RUN_SERIAL
in CMakeLists.txt and tests/libraries/CMakeLists.txt. The
[Windows run](https://github.com/chromealex/AIVERSE/actions/runs/49755269159/job/153276405442)
measured 2.9804 ms under CTest -j4. The test now runs without other tests
from the same CTest invocation. External workloads can still affect it.
The 2 ms limit, number of iterations, checksum, assertions, API,
runtime and save formats are unchanged.

Configured tests/libraries for AppleClang arm64 Release. CTest JSON
confirmed RUN_SERIAL. Before the commit, ctest -V -R '^library_anatomy_damage$'
--repeat until-fail:5 -j4 passed with medians of 1.75638, 0.991583,
1.98775, 1.24638 and 1.02658 ms. On the clean source commit the Release
rerun passed at 1.04888 ms with the same checksum 2310924867478234056.
Reconfigured the Debug sanitizer tree. Three tests passed with ASan
and UBSan. See docs/evidence/anatomy-damage-565-serial.json and its log.
The earlier sanitizer report remains available for the pre-scheduling tree.

Pending a fresh Windows measurement, full Mac quick and publication.
The four other Windows failures also occur on main and are tracked in
[#622](https://github.com/chromealex/AIVERSE/pull/622). The intermittent
Linux recovery failure is tracked in
[#620](https://github.com/chromealex/AIVERSE/pull/620). Neither fix is
included here. Next, check the isolated timing in CI.

### Main sync, 2026-12-16

Commit 38f5db41af56239fdbf3e56bfe2a04cd69e8e2e3 brings main cec3f65ba5 into
9980c7a80c41c98ecf81cd06b98c9377c3a26512. Verified that docs/agents/feature-policy.json
and docs/devlog/systems.json preserve the PR records and add the PhysicalSky
entry unchanged. Regenerated docs/devlog/live with python3 tools/site/build.py
feed. The site check passed 294 entries with no errors. The partial compliance
audit against origin/main passed. No runtime edits were made to resolve conflicts.

On 9980c7a80c, the hosted Windows run still measured 2.6508 ms above the 2 ms limit with serial execution. The checksum remained 2310924867478234056. No benchmark or threshold change. PULSE and Windows fixtures remain separate in #620 and #622.

Before integration, verify strict readiness, CI and the Mac quick gate against
the current merged tree.

### 2026-12-17 · PR tip verification and follow-up scope

On `codex/schism-565-budget`, merge 548f37773876b26ef0c905adc304dc392d1265d7
combines PR fc74ec20b20116c82434a1d69426a58ea6cce0ec and main
08bcf4323df35bcc79960bf6eb946b77d1edd8e0. Retained the anatomy and
LIQUA/ECS sections in docs/ecs-mechanic-composition.md. Ran
`python3 tools/site/build.py feed`, `python3 tools/skills/catalog.py check`
(342 skills) and `git diff --cached --check`. The 2.6508 ms hosted
failure predates f3c8356f328f3f4dda625d279055f381af5ad842.
The contributor already measured 0.2807 and 0.2813 ms on local MSVC
after the allocation fix. See anatomy-damage-stage15-2-msvc-runtime.

Next measure remaining validator work in AnatomyBuilder.h on the unchanged
256 × 100 workload. Preserve invalid-input rollback and diagnostics for
sparse IDs, cycles and missing links, keep the 2 ms ceiling, check exact
hashes and sanitize the standalone library. No API or format change.
No new CI or full Mac quick here. The integrator owns the release gate.

### 2026-12-17 · #565 validator budget results

Use just **c6ab4926baac6ae5e93580c1ccf8691cbcd78fe9** for the runtime and
regression tests on top of the current PR. This is the two-file change
on `codex/schism-565-budget`. The branch retains fc74ec20b20116c82434a1d69426a58ea6cce0ec,
main 08bcf4323df35bcc79960bf6eb946b77d1edd8e0 and planning record
bf32dc6896718437bcb0598b8d6198d43757b0e2. Evidence and manifest commit
a9159d4194402c2521d5b2d47fc2d6ba7af783a2. Earlier reports remain
historical references. Only the local report tests this follow-up.

**Cause and scope.** The 2.6508 ms Windows measurement was from before
Stage 15.1. That stage removed most per-body allocation and copy work.
In `libraries/include/aiverselib/mechanics/anatomy/AnatomyBuilder.h`
the PR tip still looked up each parent once to check existence, then
repeated binary searches on the whole path for each child. It also
built a temporary std::set for disarm slots on every validation.
The follow-up resolves links once, directly indexes contiguous IDs
and uses lower_bound for sparse IDs. Two 64-bit masks track the current
path and links already proven to reach a root. Bounded prefix checks
preserve slot diagnostic order without allocating. This is scalar
validation with dependent links and early errors. Nothing is cached
across calls. Public APIs, persistence, tick ordering and GPU code are
unchanged. No modification to CI, RUN_SERIAL or the benchmark function.

**Tests.** Configured `cmake -S tests/libraries -B "$B/rel" -DCMAKE_BUILD_TYPE=Release`.
Built only `cmake --build "$B/rel" --target aiverse_anatomy_damage_tests -j1`.
Ran `ctest --test-dir "$B/rel" -j1 -V -R '^library_anatomy_damage$'`.
Repeated in the san tree with Debug flags
`-O1 -g0 -fno-omit-frame-pointer -fsanitize=address,undefined -fno-sanitize-recover=all`.
Both passed. AppleClang arm64 Release and sanitizers preserved v1
4687937066034402219, v2 993920601994720978 and checksum 2310924867478234056.

Six interleaved process runs per variant, 256 bodies × 100 ticks, same
2.0 ms Release median limit. Used the PR test with the 902be9a4cf
anatomy headers for the old case and reused the three Release objects
for JSON and fixed arithmetic. The PR build used the merged source
before the validator edit. `tests/libraries/anatomy_tests.cpp` adds
64-zone, large ID, sparse, cycle and slot cases outside timed work.
The benchmark source was checked against fc74ec20b2 byte for byte.

| Header version | Median of medians (ms) | Min–max (ms) |
| --- | ---: | ---: |
| 902be9a4cf | 1.029540 | 1.020120–1.176960 |
| fc74ec20b2 | 0.276563 | 0.267416–0.565166 |
| c6ab4926ba | 0.220480 | 0.218292–0.242417 |

All 18 passed. The follow-up median was 20.28% lower than the PR tip
on this host. No Windows timing inference. A separate comparison with
the PR validator checked all 524,288 six-zone assignments with dense
and sparse IDs, including absent references. All outcomes and diagnostic
strings matched, with 33,614 accepted. MinGW GCC 16.2 compiled the
test translation unit to Windows x64 COFF with C++20, -O2 -DNDEBUG
-Wall -Wextra -Werror -Wno-misleading-indentation -pedantic.
See `docs/evidence/anatomy-damage-565-validator.{json,log.txt}`.

**Integration checks.** Library and skill catalogs and the site check
passed (166 packages, 342 skills, 310 entries). Structural manifest
check and `python3 tools/agents/audit_compliance.py --base origin/main --allow-partial`
passed. Strict audit returned six errors for platforms, publishing,
dependency readiness and the PR's ComputeTwinCatalog.h additions requiring
Compute Profiler verification. The first combined verification stopped
at `python3 tools/compute/check_twin_catalog.py`. The six missing rows
cover Lanes.cpp, Routes.cpp, ScriptApi.cpp, GridStepMasks.h,
MobileGlslPolicy.h and SceneHistory.h. All six sources and the check are
identical to main and its catalog also lacks these rows. The focused
report records the other checks separately. No unrelated catalog edits.
`git diff --check 548f37773 HEAD` passed. The full PR whitespace report
against main had 1,568 output lines before and after the follow-up.

**Remaining.** Native MSVC runtime, full Mac quick and CI NOT RUN for
the local change. No push or publication. The existing
[Windows job](https://github.com/chromealex/AIVERSE/actions/runs/49885711004/job/153733155415)
was running CTest at handoff time. It covers the PR tip only. Next check
`library_anatomy_damage` on the merged Windows Release candidate with
the unchanged 2 ms ceiling and checksum.

### Integration with main e281cf2f4e, 2026-12-17

ae036eba0987903992d46d5dabd4e0d867770b7a incorporates e281cf2f4e3e3b281e896bc5e2e91577bd3e31bd. Kept both appended sections of docs/ecs-mechanic-composition.md verbatim, preserving the LIQUA and Lua notes. Regenerated the feed. Site validation passed for 310 entries, the catalog validated 342 skills and 26 intents, layer checks passed with no inversions, partial audit passed. Strict audit reports ten diagnostics including platform and publication work. This sync has no new runtime, sanitizer, device or publication result. Complete the outstanding verification and combined Mac quick before squash.
