---
name: aiverse-reservations
description: Reuse AIVERSE C++ transactional reservation, release and consumption of custom capacities for native game projects instead of generating duplicate gameplay algorithms.
---

# reservations

Read `docs/gameplay-systems.md`, `engine/toolkit/Reservations.h` and this package's catalog entry.

1. Use ticket and owner IDs > 0. Repeating an identical live reservation is Duplicate; conflicting payload/owner fails. Commit validates aggregate capacity before changing stock; release does not consume. Keep built-in Inventory.reserved under its existing owner. Persist tickets with Persistence.h; handle cancellation and owner destruction.
2. Prefer existing engine mechanics and data settings before custom state. Keep all new outcome-affecting data in NativeState; no mutable module members.
3. Read `Persistence.h` for reservation/sequence/pity/perception adapters. Use separate keys per subsystem and validate failed loads explicitly; never silently reset a corrupt save.
4. For scalar defaults read `docs/gameplay-settings.md`; use generated readGameplaySettings and systems/Configured.h. Do not invent engine game.json keys.
5. Follow `examples/native/libraries/SystemsConsumer.cpp`, `tests/libraries/systems_tests.cpp` and `systems_engine_tests.cpp`.
6. Run catalog/generator checks, library tests, engine integration tests and external native/export tests. Verify rollback for game-specific integration; do not mutate ECS while iterating.

Pure policies link `AIVERSE::lib_reservations`; EngineMechanics/Persistence adapters require
`AIVERSE::lib_reservations` and the normal game host. Commands remain the only external
simulation input. Presentation previews cannot authorize mutations. Keep docs, versions,
examples and tests synchronized; describe exact coverage instead of claiming a full new engine.

Build selection: `AIVERSE::lib_reservations`; native OBJECT modules call
`aiverse_native_use_libraries(target reservations)`. Only this header library and its
declared dependencies are selected. See `skills/catalog.json` for dependency and responsibility routing.

## Read-only capacity discovery

`systems::canReserve(book,stock,requested)` checks whether a **new** ticket can reserve the requested positive quantities from the owner's current total capacity (including outstanding reservations). It is side-effect-free and shares the admission predicate used by `reserve`. It does not allocate a ticket or guarantee later acceptance. Existing-ticket duplicate/conflict rules still belong to `reserve`; revalidate at the actual command barrier. AI callers can use `queryAvailableSmartObjects` with a bounded ticket scan. Focused new-ticket parity tests passed 252 small capacity combinations on GCC/Clang/ASan+UBSan; native integration not yet run.
