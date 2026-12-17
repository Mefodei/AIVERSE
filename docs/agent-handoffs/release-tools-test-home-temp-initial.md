# The release_tools test passes when the temporary folder is inside the home folder (Windows)

Branch `fix/release-tools-test-home-temp`, base `main` at affc2c4b13. Code commit 5dcb37f7e2.

## Problem

CTest `release_tools` fails on Windows with the default `TEMP`, which is inside the user profile. The test writes a
build path into a fake binary. That path also starts with the home path, so `release_assets.scan` reports
`Game.app/Game: build, home path`, while the test expects `Game.app/Game: build path`. Windows CI passes.

## Change

The assert looks for `Game.app/Game: build`. The scan is unchanged.

## Evidence

`tools/release/test_release.py` on Windows: fails before the change with the default temporary folder; after it passes
with the temporary folder inside and outside the home folder.

## Not run

Linux, macOS, the Mac quick gate.

## Next step

Review; squash into main.

### Main sync, 2026-12-16

Commit 8137e11c0c9615c3a5f11e2fe25c4220cc91a1a9 brings main cec3f65ba5 into
2f075de97b8ca6968a67c312b16d5821943fc301. Verified that docs/agents/feature-policy.json
and docs/devlog/systems.json preserve the PR records and add the PhysicalSky
entry unchanged. Regenerated docs/devlog/live with python3 tools/site/build.py
feed. The site check passed 294 entries with no errors. The partial compliance
audit against origin/main passed. No runtime edits were made to resolve conflicts.

The earlier test with both temporary-directory placements applies to 2f075de97b. The larger Linux x64 GCC job failed the PULSE first-checkpoint test, tracked separately in #620. No release utility source change in this sync.

Before integration, verify strict readiness, CI and the Mac quick gate against
the current merged tree.

### Mac verification, 2026-12-16

Commit a84e36c4789ad6163ef86cdccd6e22d3cb1344d9 updates
`docs/features/release-tools-test-home-temp.json`.
The probe in `docs/evidence/release-home-temp-623.json` tested
805a1b1c1175e83f899a5746c51d10ecfbc28b90 with Python on Mac.
It verified the resolved temporary directory and ran the release tools
test suite for each layout. Both passed, in 0.554 seconds inside the
fixture home and 0.736 seconds outside. These are test script wall times.
The release tools themselves have no code changes.

Partial audit against cec3f65ba5 passed. Strict audit retains the same
208 pending roadmap entries and two duplicate mappings as main. Resolve
these in #619 and verify current CI and the merged-tree Mac quick run
before squash.

### Main sync, 2026-12-16

Commit 3101560213 merges main 25a0faacfc. Conflicts were only in
`docs/agents/feature-policy.json` and `docs/devlog/live/site.json`; the code
of this change is the same as before the merge. The policy entry is no longer
the first one in the list, so the next entry added there does not conflict with
it. The roadmap row is `in-progress` again: the publishing check is open, so
`done` is set when the branch is squashed into main.

Checked: `tools/site/build.py check` and `tools/agents/check_feature.py`, 0
errors. NOT RUN: builds and tests on the merged tree, left to CI.
Next: CI and the Mac quick run on the merged tree, then squash.

### Integration with main e281cf2f4e, 2026-12-17

9042890fa8640097a1cab77fe3951c9d18b84f58 incorporates e281cf2f4e3e3b281e896bc5e2e91577bd3e31bd. No changes to the release tool fix. Repeated the Mac tests with the fixture temporary directory both under and outside the fixture home. Both passed in 0.588 and 0.390 seconds. 3ea2a5b7df8e89892a35b6f15bacb2bda8fdf8b2 records docs/evidence/release-home-temp-623-50.json. Site check passed 310 entries, feature readiness and strict audit passed. Combined Mac quick and CI still required.
