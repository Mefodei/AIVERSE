# Weather skill discovery (#443)

## 2026-12-16 · Plan

Branch `feature/aiv443_weather_search` starts at `1bd874ccf6fba6be38d0b3322132cb2d87fb186d`.
The agents area owns this correction in `tools/skills/intents.json` and
`tests/skills/catalog_test.py`. No runtime or public API changes.

On the base, `python3 tools/skills/catalog.py check` validated 339 skills and
26 intents. For “want rain and snow and wind rolling through, changing things
in the world over time”, catalog.search ranked PHYSIS 13th. The CLI returns
12 results and plan reported no unambiguous match.

Use the shared glossary to return PHYSIS first in English and Russian and
exercise intent, search and plan. Keep presentation and unsupported service
requests out of the new intent. Regression tests pending.

## 2026-12-16 · Regression coverage and delivery

- Plan commit `21af590fd38ec12296e7c886b40ef7c04777bc83` added the agents roadmap
  in `docs/devlog/systems.json`, regenerated `docs/devlog/live/site.json`,
  registered `docs/agents/feature-policy.json` and started the feature manifest.
- Tested commit `24d2de51ca403682eabcc08b456dad67bb2dbf3c` adds one glossary entry
  in `tools/skills/intents.json` and extends `tests/skills/catalog_test.py`.
  No score, cutoff, recipe, native API, MCP schema or save format changed.
  The new phrases describe weather simulation. Visual showers and gusts can
  still use the presentation timeline. Prefix matching remains heuristic.
- The new assertion failed on the reported phrase before the glossary edit.
  `python3 tools/agents/evidence.py --id skill-weather-search-443 -- python3 tests/skills/catalog_test.py`
  then passed on the clean implementation commit. All nine positive requests
  select PHYSIS first with only that root in plan. Three negatives avoid the
  new intent. See `docs/evidence/skill-weather-search-443.json` and its log.
- On macOS, `cmake -S tests/meta -B "$BUILD_ROOT/aiv443-weather-search" -DCMAKE_BUILD_TYPE=Debug`
  followed by `./run-tests.sh --no-build --build-dir "$BUILD_ROOT/aiv443-weather-search" --filter "^skill_(catalog|routing)$"`
  passed 2/2. Summary and logs remain in the build tree under test-reports.
  `python3 tools/skills/catalog.py check` validated 339 skills and 27 intents.
  `python3 tools/skills/audit.py --strict` returned zero errors and warnings.
  `python3 tools/site/build.py check` checked 293 entries with zero errors.
- NOT RUN here: full private corpus (unavailable), live Studio/MCP, native
  rendering, Android and web (no runtime changes). CI pending PR creation.
  Next, review the change and run the merged-tree Mac quick gate before
  squash. Keep #443 open for the wider discovery work. For 5.0.0, note the
  improved discovery of weather simulation in Russian and English.

### Pre-push checks

At `e12517142a07ac21c53f6f842230fd269232efe2`,
`python3 tools/agents/check_feature.py docs/features/skill-weather-search.json --ready`
and `python3 tools/agents/audit_compliance.py --base origin/main` both reported
210 errors. Compared the complete error multiset with feature_policy.readiness_errors
using the base policy, roadmap and skill catalog from Git and the unchanged base
manifests. All 210 were present on the base, with zero additions or removals.
208 completed roadmap entries have pending checks and two mappings are duplicated
(inputflow/xr-ar and render/rt-shading-complete). The new manifest passed individual
validation including provenance. The audit with `--allow-partial` passed. Strict
repository readiness remains blocked. No unrelated policy entries were changed.

### Main sync, 2026-12-16

Commit 22352964dee7677dd046891eb8bd3d29b4a7e0c1 brings main cec3f65ba5 into
d2a437ef3b2fcee5c48eb581859f7e9376c7b6a3. Verified that docs/agents/feature-policy.json
and docs/devlog/systems.json preserve the PR records and add the PhysicalSky
entry unchanged. Regenerated docs/devlog/live with python3 tools/site/build.py
feed. The site check passed 294 entries with no errors. The partial compliance
audit against origin/main passed. No runtime edits were made to resolve conflicts.

The earlier Mac quick gate passed 981 tests with 7 skips and no failures at 86d4b4ed14. The new main includes a renderer change and needs a fresh gate. The earlier skill corpus and MCP results remain scoped to d2a437ef3b.

Before integration, verify strict readiness, CI and the Mac quick gate against
the current merged tree.

### 2026-12-16, verification after the site feed changed

Commit a2b6cf06b72fa543a75fa6bb47277dab0486a944 refreshes the report
for 2e5815ff1ef48aa5d555487ded1844bbac18b5c1. The updated main changes
docs/devlog/live/site.json, a declared feature input. Repeated python3
tests/skills/catalog_test.py with tools/agents/evidence.py on a clean
checkout. All seven log entries in docs/evidence/weather-search-sky-sync.log.txt
passed, including the weather routing and intent corpus regressions.
[Linux GCC](https://github.com/chromealex/AIVERSE/actions/runs/49802399044/job/153437722500)
passed skill_catalog and skill_routing. Its sole failure in 992 tests was
pulse_recovery, tracked in #620. Another job failed during package download
with HTTP 504. Next, check the fresh CI, strict readiness and merged Mac gate.

### Integration with main 25a0faacfc, 2026-12-16

Sync 7938478c3cc9584ca81bc16a8eebb51a7ac6b4c retains the new acceptance
links and the weather search record and regenerates the feed. Site data
passed for 298 entries. The old report was stale because the feed changed.
7bb124faec0218d5919898667094f444ad430b7b refreshes
`docs/features/skill-weather-search.json` and
`docs/evidence/weather-search-main-617.json`. All catalog regression
groups passed, including the intent corpus. Both --ready and strict audit
passed with zero errors. The broader questions in #443 were independently
answered on main. Verify current CI and the exact combined Mac tree before
squash.

### Integration with main 67f600ec70, 2026-12-16

ee1dc5e7cd0616d34c6df1610a20e30f89c59929 preserves both the SIMD
catalog and weather routing. On Mac all seven tests in
tests/skills/catalog_test.py passed, including weather simulation
routing. The catalog validated 340 skills and 27 intents. Site
validation reported 298 entries and zero errors.
60510e3e9d7a6678627f253537b536b419971364 adds the report and log
docs/evidence/weather-simd-617.* and updates the manifest. Both
--ready and strict compliance returned zero errors. The Windows job
153574047597 at cd8f80aacb failed only the four tests tracked in #622.
Verify hosted CI and Mac quick on the final tree before squash.

### Integration with main 08bcf4323d, 2026-12-17

0ff98730afd45aef0d99363bdee5f33cff5553d0 incorporates 08bcf4323df35bcc79960bf6eb946b77d1edd8e0. Preserved all upstream catalog and policy entries. Site validation passed for 310 entries. All seven catalog checks passed including weather routing in tests/skills/catalog_test.py. The catalog validated 340 skills and 27 intents. 390eab0b88e4aafc78d1e78f01c571a3dd3f9683 records docs/evidence/weather-50-617.json and the log in the skill-weather-search manifest. Feature readiness and strict audit passed. Verify hosted CI and combined Mac quick before squash.
