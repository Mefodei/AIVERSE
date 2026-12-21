# PALIMPSEST · 5.2.0 · Q4

Branch feature/aiv520_palimpsest, base eef0da6d26a079655aa55a40acb3ca79723c0ee7.
Gameplay delivery record. The Q4 queue resumes after CHRONOS stage 2 and
the TRANSMUTE browser handoff. See docs/gameplay/mechanics-5.2.md.

1. Reuse portals-rewind for a bounded opt-in history on a live ECS entity.
   Start with a single structural piece. Whitelist its presence, health,
   armour and anchor flag. Exclude all debris, actors, clocks, inventory and
   counters. Resolve exact ticks only. Check stale handles, gaps, eviction,
   overflow, invalid values and persistence.
2. Check occupancy and resource ownership before a proposed restore. Reject
   missing supports, claimed debris or unsafe geometry without partial writes.
3. Commit through structure, collision and navigation owners. Keep unrelated
   objects and their clocks unchanged. Register opt-in native persistence.
4. Verify the bridge scenario across save and replay, independent hosts,
   Studio, MCP, graph authoring, performance, captures and a web demo.

The first stage is read-only with respect to the source component and world
time. GPU and SIMD exemptions cover one sparse snapshot and archive I/O per
call. No geometry solver, support traversal or batch simulation is introduced.

## Stage 1 · Q4 returned

Planning c6e0706e72ad1d7f5821b142b3130f3ad9a04585, code
66c0e9f488c8e24b28cbffbd6b7e6c133734d7ae. Implementation in
libraries/include/aiverselib/mechanics/portals-rewind/Palimpsest.h, age
overflow correction in PortalsRewind.h, tests/libraries/palimpsest_tests.cpp.
See docs/features/palimpsest.json for the full file list. Reuses structure
ownership and RewindHistory. Snapshot kind 177. Piece IDs must remain unique
within the tracked structure's lifetime. Initially the piece must exist.
The caller samples after damage. A missing tick cannot fall back to an older
observation. Source state, energy and neighbours are unaffected by queries.

Mac Clang Release CTest library_palimpsest passed 1/1 plus standalone float
ASan and UBSan on the same commit, including expiry around UINT32_MAX,
stale generations, unavailable ticks, a removed bridge piece, rollback of
rejected samples, save/load and malformed data. Exact argv and output in
docs/evidence/palimpsest-520-stage1.json and its .log.txt. With Python 3.12,
tools/skills/catalog.py check, tools/libraries/catalog.py check,
tools/skills/audit.py --strict, tools/genre/check_registry.py,
tools/layers/check_layers.py, tools/agents/check_feature.py and
tests/skills/catalog_test.py passed. tools/site/build.py check initially
detected a stale generated roadmap. Ran feed and check, with no publication.
Pulling multiple roadmap branches requires regenerating the merged feed.

Restore, ownership checks, world integration, broader regressions, other
platforms, CI and merged-tree Mac quick remain pending. No main integration.
Hand Q4 back to the integrator to advance the agreed 5.2.0 queue before
preparing Q3. Next implement admission against claimed debris and occupancy.

## Stage 2 scope

Preflight links, debris ownership, support and occupied volume before structural restoration.
Resume Q4 from 671a2c9921. Use the existing structural owner and a collision adapter
for a single intact source piece, retaining exact ticks and generational ownership.
A preview must never consume the debris or mutate live collision. Commit is stage 3.

## Stage 2 · Q4 returned

Code d2b9eddc64f2cb66982f08752f829f51f323c9ac on feature/aiv520_palimpsest.
Added checkPalimpsestRestore in libraries/include/aiverselib/mechanics/
portals-rewind/Palimpsest.h, extended tests/libraries/palimpsest_tests.cpp
and test linkage in both CMake files. Documentation, catalog and skill
sources are listed in docs/features/palimpsest.json. Verified a real
stepStructure collapse and the WorldCollision adapter. The live piece,
history, collision version and debris remain untouched after each request.
Checks cover a missing snapshot, duplicate piece, missing or ambiguous
debris, collected resources, occupied space and a removed support.
The host supplies an immutable matching template and verifies the current
inventory ledger. This first permission check covers an intact piece
with one surviving debris record. Recheck under world exclusion before
implementing atomic structural, collision and navigation changes.

Mac Clang with ASan and UBSan passed in fixed and float modes on the recorded
commit. Exact commands and output in docs/evidence/palimpsest-520-stage2.json
and its .log.txt. Python 3.12 skill catalog and manifest checks passed.
No full CTest, CI, linked network, other platforms, WebGPU demo or merged-tree
Mac gate in this stage. No main integration. Return Q4 to the integrator
after this increment of the 5.2.0 queue.

## Host delivery · 5.2.0

Recheck a surviving debris claim and atomically restore one piece, collision and navigation. See time-host-520.md.
