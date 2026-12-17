# E5.5 Scenario handler runtime

Base ebd137f8ac564056f53f54f3f360c1a86c9d4323, ecs-only-migration.
The integrator owns roadmap, delivery and manifest. Continue E5.4 with a
detached component pool in the GameState resource. Rules and map handlers
are immutable definition slots under one Lua scheduler. Actual area objects
remain on MapZone in the simulation. Preserve the existing AVS5 layout, the
enabled-only hash order and the packed, sorted occupants. Check snapshot
isolation, bytes and malformed input. No implementation tests yet.

Stage 7aa7105ed2a28ba66f2d9a3865a85b053e84b5d3. engine/game/Triggers.h
and GameState.h retain one owner in GameState.trig. The handler rows contain
enabled, 256 fired and edge bits each, and sorted inside handles. ScriptStd.cpp
and ScriptApi.cpp access rows by fixed definition slot. No new gameplay entity
allocation, scheduler, map geometry, Lua action routing or configuration owner.
TriggerArchive.h, Save.cpp and GameCore.cpp preserve old column order and
enabled-only hash order. The order and width of all other fields are unchanged.
GPU-TWIN and SIMD exemption covers only registration, bit access and I/O.

GameCoreAccess.cpp already declares GameState writes and ScriptStore for
triggers and scripts, with TriggersConfig and MapZoneIndex/MapZone reads.
There is no new top-level pool access. A source scan found no previous direct
references to the four removed columns. Script query audit passed 113 bindings.
Before the last invalid-enabled check, both numeric modes ran 22 checks
under ASan and UBSan in tests/game/trigger_runtime.inc. Mac arm64 syntax
passed for the five runtime files and tests/tests_world.cpp. Re-record on the
committed version. The integrator will run the new full simulation case
trigger_scheduler_snapshot_and_save_continuation in tests/tests_mech.inc
after rebuilding against the updated GameState layout.

Verification at a82c971fbfef393489c58b50ba41b76569da3b16 is captured in
docs/evidence/ecs-e5-handlers-1217.json with its adjacent log. Use D for
a private scratch directory on the designated build volume and SDK for the
Emscripten SDK root. On Mac arm64 the two focused cases passed 23 checks
each in deterministic and float mode under ASan + UBSan. Verified old bytes,
enabled prefix and archive hashes, empty columns, malformed lengths and flags,
unsorted occupants, ordinary and COW rollback and generation reuse.
ScriptStd.cpp, ScriptApi.cpp, GameCore.cpp, Save.cpp and Triggers.cpp passed
-Wall -Wextra -Werror syntax checks on Mac and wasm32. tests_world.cpp passed
the Mac syntax check. Script registrations and ECS report passed again.
No linked simulation run, platform execution, Windows, Linux or full Mac quick
in this branch. The integration case above remains for the combined gate.
