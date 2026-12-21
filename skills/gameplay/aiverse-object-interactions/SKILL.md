---
name: aiverse-object-interactions
description: Reuse AIVERSE C++ stable action previews plus native built-in interaction commands and GLYPH language puzzles for native game projects instead of generating duplicate gameplay algorithms.
---

# object-interactions

Read `docs/gameplay-systems.md`, `libraries/include/aiverselib/systems/Interactions.h` and this package's catalog entry.

1. Use interactions for sorted preview options and disabled reasons. Build actual Smart/PickItem/UseItem/Load/ToggleLock Commands with EngineMechanics.interactionCommand, then submit through Simulation. For ToggleLock actor is the selected gate; PickItem uses point. Custom actions use generated native commands and revalidate at execution.
2. Prefer existing engine mechanics and data settings before custom state. Keep all new outcome-affecting data in NativeState; no mutable module members.
3. Read `Persistence.h` for reservation/sequence/pity/perception adapters. Use separate keys per subsystem and validate failed loads explicitly; never silently reset a corrupt save.
4. For scalar defaults read `docs/gameplay-settings.md`; use generated readGameplaySettings and systems/Configured.h. Do not invent engine game.json keys.
5. Follow `examples/native/libraries/SystemsConsumer.cpp`, `tests/libraries/systems_tests.cpp` and `systems_engine_tests.cpp`.
6. Run catalog/generator checks, library tests, engine integration tests and external native/export tests. Verify rollback for game-specific integration; do not mutate ECS while iterating.

Physical carrying, throwing, pushing, ropes, doors, moving platforms and breakables are a separate
package: `skills/gameplay/aiverse-physical-interactions` (`AIVERSE::lib_physical_interactions`).

Pure policies link `AIVERSE::lib_object_interactions`; EngineMechanics/Persistence adapters require
`AIVERSE::lib_object_interactions` and the normal game host. Commands remain the only external
simulation input. Presentation previews cannot authorize mutations. Keep docs, versions,
examples and tests synchronized; describe exact coverage instead of claiming a full new engine.

Build selection: `AIVERSE::lib_object_interactions`; native OBJECT modules call
`aiverse_native_use_libraries(target object-interactions)`. Only this header library and its
declared dependencies are selected. See `skills/catalog.json` for dependency and responsibility routing.

## GLYPH contextual language puzzles

Use `libraries/include/aiverselib/systems/Glyph.h` for spoken two-sign
interactions. Bind immutable GlyphVocabulary and GlyphRule data to one
revision. Keep the vocabulary on the authority. Place a GlyphBook on each
learner. Feed observeGlyph only trusted visible events, ordered by learner.
Show the owner only possible and refuted interpretations in that book.
Use shareGlyph only with an authorized source, recipient and sign. It
copies a resolved word, without exposing other hypotheses. Never allow
clients to submit meanings, masks, notebooks, target rules or event IDs.
Resolve the phrase in the authorized simulation handler with glyphCommand.
Check player ownership, distance and the selected interaction at execution.
The command constructor does not change the world. Follow the example in
`docs/gameplay-systems.md` and run the library_glyph test. Register the
archive in host saves, verify the revision, and test replay in the host.

For a gate phrase set the authored GlyphRule lockMode to 2 for unlock,
1 for lock and 0 for an intentional toggle. Never accept it from a client.
Explicit modes keep retries idempotent on an unchanged gate. Recheck
authority at the command barrier. The shared GameCore handler checks the
current unit type, owner, completion and footprint before changing occupancy.

## Host barrier

Attach `GlyphGateCursor` to each speaking entity. During a command barrier call `demonstrateGlyphGate` with an authored explicit lock mode, a trusted global event sequence, the host observer list and visibility predicate. Only a confirmed gate change teaches both signs. Recheck the seat and access policy with `executeGlyphGate`. Include the cursor in snapshots and hashes. The host owns the grid and must serialize edits. See `tests/libraries/rules_host_tests.cpp`.
