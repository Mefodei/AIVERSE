# E5 · Map objects as entities

Start 2026-12-16 on claude/project-thread-gn64qd. Fetched origin/main
d43151bdffd221e29178d9a7059c2a99e1f1d7a2 and merged in
f7862af48ed7cab2e6c188ced35be9cf2804a334. The previous branch was
squashed there. Kept projectMigrationContract and studioXrContract,
the integrated bilingual roadmap and regenerated the feed. Tree
matches origin/main exactly. No competing E5 stage in recent heads.

Own map region identities, ownership, consumers and persistence. The
Lua owner retains timers, storage, callbacks and schedule. Change only
region access in ScriptStd. E4.3b membership stays untouched in this
step. Keep existing tile data as the authored input. Test a real claim,
disk resume, corruption rollback, COW, access declarations and legacy
compatibility. Follow with the next scene component. No GPU catalog,
publication, CI, or full gate.

## E5.1 · 2026-12-16 · painted regions

Code e9574d4d1212ee3631e86e315976f547bf788cca on claude/project-thread-gn64qd,
following scope 51a352eaa7a09f5c97677ae6d0292224a1207780. In engine/game,
GameState.h holds references, GameCore.cpp builds and hashes MapRegion.
World, Originals, ComputerPlayer, Dungeon, Economy, ScriptStd and GameCoreAccess
use it. Planets.cpp selects the version, Save.cpp and engine/sim/Simulation.cpp
handle the wire layout. See docs/agents/ecs.md and ecs-only-audit.md.
Authored map JSON, commands and region slot order stay compatible. MapRegion
replaces the public parallel fields. HUD readers in apps/client/ClientUi.cpp
and apps/editor/GameHud.cpp and apps/editor/core/WorldInspect.cpp use it.
Added tests/game/map_regions.cpp and its CMake target, updated tests/tests.cpp
and tests/tests_editor.cpp. No changes to Lua timers or storage, Studio
migration, GPU catalog or CI. Maps with painted regions allocate new entities
after authored units. Dynamically spawned IDs and current hashes can change.
Earlier readers cannot load v19. Older saves verify their source hash.

Focused Mac arm64 deterministic Apple Clang build, C++20 with -O0 -g0,
one compiler at a time. Reused read-only CMake flags and libraries from the
7801d63e4e cache. Recompiled game translation units using affected headers,
MapRules, GameCoreAccess, Simulation and tests. Linked ahead of those archives.
Local helper python3 "$B/build.py" test, extra.py script, editor, syntax.
The initial claim assertion ran before the configured input delay. Now waits
until the tick returned by submit. The editor probe first lacked orderName,
fixed by linking editor_core. Both HUD files passed -fsyntax-only with client
flags after resolving RmlUi includes and two stale E1 player reads.

Clean run in docs/evidence/ecs-e51-map-regions.json and companion log.
map_regions passed claims, Lua ownership, COW and deep rewind, save resume,
access checks, invalid rows, malformed saves and synthetic legacy layout
with occupied entity index. script_data passed. Local WorldInspect probe
read the saved region name, slot, owner and position, metadata and component
bit. 77 described pools and 110 saved, including two E4.3b match pools.
python3 tests/game/script_queries.py passed 112 registrations. ECS debt check
311 known hits, none new. Structural feature check and git diff --check
passed. python3 tools/site/build.py check passed, 310 entries. The first
--ready attempt required a clean tree after creating the evidence files.
This is a stage result only. NOT RUN the full editor and monolithic tests,
GUI, float, other platforms, CI or Mac quick. Integrator owns the merged gate.

Next port named and inline trigger areas without changing Lua membership
or timers. Coordinate version allocation if another save extension lands.

### E5.2 scope · 2026-12-17

Fetched origin/main 08bcf4323df35bcc79960bf6eb946b77d1edd8e0 and merged it
in ca6a2418f453a0501574eebe0053dcf56c6e0eab. Regenerated the conflicting
live feed from merged inputs. The updated documentation-only rule does
not apply to E5. E5.1 --ready identified the shared platform gate,
unreachable E7.1 report and two handoff paths changed after the test.
Refresh E5 evidence after the last changes to these documents.

Rechecked claude/project-thread-pmoarn. Lua owns native cooldowns on v19
and changes kScriptPools, not the rectangle getters. E5 moves the provisional
region v19 to v20 with named and inline trigger areas. Preserve the Lua
>=19 branch for ioCooldowns at integration. Do not edit timer code, Lua
membership storage or callback scheduling. Keep scripts.flush owned by Lua.

## E5.2 · 2026-12-17 · trigger zones

Code 7808e60d7090de93ea012ccfe86870e293459186 after scope
35f2a28078d6053cf330c714f5b0cd99a1be7e5a, branch claude/project-thread-gn64qd.
New engine/game/MapZone.h and Save.h. See GameCore, GameCoreAccess, Save,
Planets, Effects, Campaign, MechWorld, ScriptApi, ScriptStd and ScriptEngine
in engine/game. Only the zone lookup changes in the Lua event loop.
Same schedule, timers, area membership and trigger logic. Simulation.cpp
accepts v20. GameOverlays.cpp and WorldInspect.cpp use the world. Tests
in tests/game/map_regions.cpp and tests/tests_editor.cpp. Map document
and slot order unchanged. v20 supersedes local E5.1 v19, never published.
Older native cooldowns v19 need the Lua owner code at integration.

### Mac arm64 focused checks

Reused E5.1 objects with local python3 "$B/build.py" test, extra.py editor,
script and syntax, head.py head, one compiler at a time. Clean verification
in docs/evidence/ecs-e52-trigger-zones.json reruns the E5.1 scope on this
code. Native tests pass for named and inline zones, combined legacy loads,
no-region maps, invalid saves, both rollback modes and Lua script_data.
WorldInspect probe matched both zone rows and a region, 78 described pools
and 111 saved. Both HUD files and the overlay passed syntax checks. No GUI.

Headless --seed 1 --quiet --record "$REPLAY" --verify-restore-at 2
--verify-restore-ticks 100 on tests/checksums/games/triggerlab and lua_lab.
Each passed 100 checks for snapshot, serialized and fresh serialized.
Separate --replay passed 5031 ticks, 161 commands, 251 checkpoints and
9221 ticks, 396 commands, 461 checkpoints respectively. lua_lab matched
fb4eba5b78b09493. For triggerlab seeds 1–3, separate --save-at 2 --save
and --load processes matched every remaining checksum row (250, 303, 249).
The normal logs matched an independently linked control with the probes off.

### Historical checksum investigation

All three triggerlab seeds differ from tests/checksums/baseline.txt. No
baseline, runner, fixture or tolerance changes. The 7801d63e4e cache binary
already differs from the baseline. Compared --checksum-log on this same
fixture with an isolated diagnostic executable. In a temporary build only,
put zones beyond the normal allocation range (4096) using a valid free
list before createMapZones, and use the pre-E5 archived hash layout.
This reproduced the earlier executable's complete logs on all three seeds.
Additionally moving seats above 4096 as in lua-lab-seat-indices.md restored
two historical sums, leaving an unresolved difference for seed 1. No probe
switches or allocator changes are in product code.

| Seed | Baseline | Old seat and zone order | Pre-zone control | E5.2 |
|---|---|---|---|---|
| 1 | befaa01e29864d19 | cb459e1639ad07af | bcccb40d10f42eb3 | eb9511c3dca8b0e5 |
| 2 | 7d0a75bb89849912 | 7d0a75bb89849912 | 4144167235617367 | 89ee699a4ee0c7b5 |
| 3 | dec269fd53ddf785 | dec269fd53ddf785 | 9952d71d876b3bf5 | 65cba5314d1dafd0 |

As with seats, dynamic indices affect scheduling as well as hashes.
Do not declare historical replay parity. Keep the whole-matrix gate for
the integrator. NOT RUN CI, float, full tests, full Mac quick or devices.

### Integration

Compared Lua head 037dc1974e. Keep its extra ScriptCooldowns in kScriptPools,
ioCooldowns at >=19 for non-script maps, ScriptStore hash and scripts.flush.
Use E5 pool counts by format version, nonSceneSavePoolCount() and v20
ahead of the native v19 selection. Merge the read sets in GameCoreAccess.
Rerun the combined stream on maps with both cooldowns and regions. No
combined branch edits here. Next migrate scripted waves and their progress.

### E5.3 scope · 2026-12-17

Fresh fetch remains at integrated 08bcf4323df35bcc79960bf6eb946b77d1edd8e0.
Previous handoff 7ac13cfe4e1d4c85d2f905916a57686baacd3eb0. No scripted
wave owner in active heads. Lua head 037dc1974e has no GameState.h or
ScriptStd.cpp diff. Do not edit the Lua scheduler or its storage. E5.2
--ready now reports only the shared platform gate and E7.1 unreachable
test SHA, with fresh E5 evidence accepted. Next cover wave entities.

## E5.3 · 2026-12-17 · scripted wave entities

Code ce82d8e3cc11163fa924a1e340398833c4a94003 after scope
e6b39c991938f8411f7cdb114a8f42a03fd30259 on claude/project-thread-gn64qd.
GameState.h holds authored-order handles for MapWave. In engine/game,
GameCore.cpp, GameCoreAccess.cpp and ScriptStd.cpp resolve the recipe,
route and progress on that entity. Save.h, Save.cpp, Planets.cpp and
engine/sim/Simulation.cpp add v21 when waves exist. Keep v20 for
regions or trigger zones and merge Lua's native cooldown v19 decision
after both. Unchanged map JSON, wave timing, Lua timers, lane spawners,
input and native registry. Updated WorldInspect.cpp, tests/tests_editor.cpp,
CMakeLists.txt, tests/game/map_waves.cpp, tests/game/map_wave_compat.py,
docs/agents/ecs.md, audit, manifest, RU/EN roadmap and regenerated feed.

### Focused checks

Mac arm64 deterministic Apple Clang as in E5.2. GameState.h changes require
rebuilding its consumers. Reused the same external cache, one compiler at
a time. Local build.py base and test plus extra.py wave, script, editor and
syntax, and head.py head. No full configure or full engine build.
Evidence and exact checks in docs/evidence/ecs-e53-scripted-waves.json.
Map regions, map waves, script_data, both snapshot modes, access audit,
real WorldInspect rows (79 described, 112 saved) and syntax checks passed.
Wave counts reached 3 and 1. No graphical editor run.

Run python3 tests/game/map_wave_compat.py "$OLD" "$NEW" "$BUILD_ROOT"
with deterministic E5.2 and E5.3 headless executables. Previous runner
wrote v9 (plain) and v20 (with zones and regions) after the first of
four spawns. The new runner produced three further spawns per map,
wrote v21 and resumed in a third process with all nine subsequent
checksum rows matching. New matches passed snapshot, disk and fresh
restore for 100 ticks per mode per map, and replay for 201 ticks each.
The fixture is generated entirely on the build volume.

All three unchanged triggerlab logs match the E5.2 control exactly.
The E5.2 historical golden mismatch remains, including the unresolved
old-order seed 1. No baseline edit. ECS debt 311 known hits and none
new, script queries 112 registrations, structural feature check and
local site check (310 entries) passed. NOT RUN float, GUI, other platforms,
full test matrix, Mac quick, CI or combined-tree Lua stream. No pushes,
publication or shared branch edits. Integrator must run the full gate.

Next separate the enabled, fired, edge and inside data of each trigger
from the shared trigger variables and message table. Preserve the Lua
scheduler, area callbacks, input order and old save checksum layout.

### E5.4 scope · 2026-12-17

Resumed c163c5928b79aa5faded437a8c671d0dce222acb in a separate checkout
after the old checkout changed owners. Fresh origin/main remains
08bcf4323df35bcc79960bf6eb946b77d1edd8e0, already integrated. Adjacent
AI and Lua work touches separate hunks. Own the two entity_store findings
in GameCore.h and Vision.cpp and undeclared_system in Planets.cpp.
No Lua, archive, GPU catalog or scheduler changes.

### E5.4 · 2026-12-17 · Derived rows and planet drift

Scope ff463a9523247c21469269805a8efc4318180c4e. Implementation
0c6444c723ef406c3bd8dd05eb97dcd2e7b6f65e. These commits follow
c163c5928b79aa5faded437a8c671d0dce222acb. For a combined tree that
already includes E5.3 apply only the new commits. Retain the adjoining
AI and Lua changes and regenerate the site feed and ECS limits from
the combined sources.

GameCore.h, Originals.cpp and Units.cpp use a detached Pool<uint32_t>
for the counts derived from active gather orders. Match both tick and
restore serial and invalidate on entry to the orders pass. Vision.cpp
uses a detached pool per observer with generation checks, swap removal
and the existing restore token. Keep terrain, tile and side fields.
Planets.cpp declares the actual read set and only writes Transform.
No archive, checksum layout, GPU inventory, Lua or input changes.

Built serially on the deterministic Mac arm64 cache. Recompiled the
seven affected translation units including all CoreScratch consumers,
linked the focused tests and headless with the E5.3 objects. CMakeLists.txt
registers tests/game/ecs_derived.cpp with AIVERSE_VISION=check. Ran the
binary directly. Initial shell and heightfield fixtures both placed boats
on cells closed to naval traffic. Fixed the fixtures to use authored water
and conserved sea respectively. Both now exercise actual motion.
Generation reuse, single-worker capacity, same-tick order replacement,
flat and spherical reference comparisons, drift discovery, access audit,
deep and COW restores, disk checksums and bytes passed.

See docs/evidence/ecs-e54-derived-mac.json and its log. Re-ran map_regions,
map_waves, script_data, the focused WorldInspect rows and map_wave_compat.py
using real v9 and v20 saves. Both upgraded to v21, continued with nine
matching rows each and passed fresh restore and replay. triggerlab seeds
1–3 under AIVERSE_VISION=check match all 808 checksum rows of E5.2 and
E5.3. Disk continuations match 802 remaining rows. The earlier mismatch
against historical triggerlab goldens remains. No baseline edit there.
tools/ecs/check_ecs.py --lower removed precisely three entries from
tools/ecs/ecs_debt.json (311 to 308 hits, 141 to 138 files). entity_store fell from 2 to 0 and undeclared_system from 127 to 126.
Unmodified checker, script queries, structural manifest, diff and local site checks
passed. No other owner branch was edited.

NOT RUN float, other platforms, full Mac gate, CI, publish or merged-tree
integration. The integrator still needs fresh combined E7.1 evidence and
platform checks. Continue E5 with the trigger state split described above.

### 5.0 integrated save compatibility, 2026-12-17

Reproduced on 6a32c30541. The E5.2 plain AVS5 v9 archive resumes.
The zone map v20 fails the persistent schema count check after integration
with native cooldowns. Test a bounded transactional retry for the old
native layout only. Preserve current v19–21 writes, Lua, checksum, schema
and generation validation. Never convert RTSV. Keep E9 open.

### AVS5 compatibility fix e07795a57eee85dcbd1b1ee90e687f02a49705e6

Archive.h, Save.cpp and Simulation.cpp allow one transactional retry after
reaching the ambiguous native timer slot in v20 or v21. The writer is unchanged.
The pre-wave control is e6b39c9919 with only the AVS5 generation change from
4e9892c65f applied at build time. The archived RTSV files remain unsupported.
tests/game/map_wave_compat.py passed both maps with three remaining spawns,
nine matching rows per map, snapshot and two disk restores and replay. It
also rejected eight invalid inputs. The focused native_system, map_waves and
script_data executables passed. Repeat against the full build.
