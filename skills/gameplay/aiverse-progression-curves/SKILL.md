---
name: aiverse-progression-curves
description: Reuse AIVERSE C++ nonnegative integer step/linear progression tables and cli preview for native game projects instead of generating duplicate gameplay algorithms.
---

# progression-curves

Read `docs/gameplay-systems.md`, `engine/toolkit/Curves.h` and this package's catalog entry.

1. Author strictly increasing nonnegative x and nonnegative y. Endpoints clamp; linear rounding is toward the left value, including descending segments. Unsafe intermediate products return failure. Use aiverse_app_tools curve to preview exact runtime results; use engine/meta progression owners for built-in experience/rewards.
2. Prefer existing engine mechanics and data settings before custom state. Keep all new outcome-affecting data in NativeState; no mutable module members.
3. Read `Persistence.h` for reservation/sequence/pity/perception adapters. Use separate keys per subsystem and validate failed loads explicitly; never silently reset a corrupt save.
4. For scalar defaults read `docs/gameplay-settings.md`; use generated readGameplaySettings and systems/Configured.h. Do not invent engine game.json keys.
5. Follow `examples/native/libraries/SystemsConsumer.cpp`, `tests/libraries/systems_tests.cpp` and `systems_engine_tests.cpp`.
6. Run catalog/generator checks, library tests, engine integration tests and external native/export tests. Verify rollback for game-specific integration; do not mutate ECS while iterating.

Pure policies link `AIVERSE::lib_progression_curves`; EngineMechanics/Persistence adapters require
`AIVERSE::lib_progression_curves` and the normal game host. Commands remain the only external
simulation input. Presentation previews cannot authorize mutations. Keep docs, versions,
examples and tests synchronized; describe exact coverage instead of claiming a full new engine.

Build selection: `AIVERSE::lib_progression_curves`; native OBJECT modules call
`aiverse_native_use_libraries(target progression-curves)`. Only this header library and its
declared dependencies are selected. See `skills/catalog.json` for dependency and responsibility routing.
