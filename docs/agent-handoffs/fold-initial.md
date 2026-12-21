# FOLD · 5.2.0 · Q4

Gameplay record on feature/aiv520_fold from
eef0da6d26a079655aa55a40acb3ca79723c0ee7. Q3 returned after the PARALLAX
handoff. See docs/gameplay/mechanics-5.2.md for the release roadmap.

1. Reuse PortalSet and its local coordinate transforms. Validate the pair,
   aperture and round trip of one point. Reject degenerate, closed, unmatched
   and out-of-bounds seams. Check fixed and floating modes.
2. Route bodies, rays and projectile crossings through the shared portal owner
   with a per-tick crossing budget. Preserve velocity magnitude and orientation.
3. Refresh navigation links and visibility. Resolve closed or unloaded exits
   without duplicating entities in transit.
4. Exercise a large room behind a small doorway, player and bot movement in
   both directions, save at the seam, replay, authoring, MCP and a web demo.

No new persistent state in this stage. GPU and SIMD exemptions cover a
single portal-pair query with no body updates or bulk geometry.

## Stage 1 · Q4 returned

Planning ad7449ba65067ee54a8a90a9167c36d82de17e86, code
c3ce8ed465226d37dc8a48d3ae64aaef62466ac2. Implementation in
libraries/include/aiverselib/mechanics/portals-rewind/Fold.h and tests in
tests/libraries/fold_tests.cpp. docs/features/fold.json lists all changes.
The portal owner supplies current links and frames. Both open apertures
must agree in size. The seam uses existing portal transforms and checks
the requested point and all four corners in each direction to 1 mm per axis.
No duplicate portal state or movement authority.

Mac Clang with ASan and UBSan passed in both numeric modes. Verified exact
local and world round trips, yaw, edge points, closure, missing peer, shape,
degenerate frames, finite bounds and reciprocal links. Exact commands and
output in docs/evidence/fold-520-stage1.json and its .log.txt. With Python
3.12 tools/skills/catalog.py check, tools/libraries/catalog.py check,
tools/skills/audit.py --strict, tools/genre/check_registry.py,
tools/layers/check_layers.py, tools/agents/check_feature.py,
tests/skills/catalog_test.py and tools/site/build.py check passed.

No CTest, broader native host suite, CI, other platforms or merged-tree Mac
quick run. No main integration or publication. Hand Q4 back to the integrator
after finishing this round of the 5.2.0 queue. Reconcile all portals-rewind
skill and catalog additions with CHRONOS and PALIMPSEST, then regenerate
the site feed on the combined branch. Next handle bodies, rays and projectile
crossings with a per-tick budget.

## Stage 2 scope

Cross one admitted seam with rays, bodies and projectiles using shared portal math and a per-tick budget.
Resume Q4 from b29e1230b1. Reuse the portal intersection predicate, preserve
the remaining segment, orientation and velocity, reject oversized objects
and verify cyclic traversal stops at the budget. Spatial ordering stays
with the authoritative owner. No navigation or rendering changes.

## Stage 2 · Q4 returned

Code 9a93a972aefd40546da2a13b01b0c2c639bd6bd9 on feature/aiv520_fold.
Updated libraries/include/aiverselib/mechanics/PortalsRewind.h and
portals-rewind/Fold.h to share the front-plane hit test across ordinary
portals and FOLD. The host chooses the nearest admitted seam and feeds back
the remaining segment. Keep a single FoldBudget per object or ray for
the entire tick and persist it with the owner as needed. The limit is eight
crossings. Tests in tests/libraries/fold_tests.cpp compare ordinary portal
results, verify velocity and orientation after a rolled and diagonal exit,
retain projectile age and bounce count, reject a closed and too-small exit
and stop a cyclic trace at its ninth attempt. See the skill, generator and
mechanics guides in the manifest. Next integrate navigation, visibility
and region availability with the movement owner's nearest collision check.

Mac Clang with ASan and UBSan passed in fixed and float modes on the recorded
commit. Exact commands and output in docs/evidence/fold-520-stage2.json
and its .log.txt. Python 3.12 skill catalog and manifest checks passed.
No full CTest, CI, linked network, other platforms, WebGPU demo or merged-tree
Mac gate in this stage. No main integration. Return Q4 to the integrator
after this increment of the 5.2.0 queue.

## Host delivery · 5.2.0

Gate a live transfer, visibility and navigation on both endpoint regions and the current seam revision. See time-host-520.md.
