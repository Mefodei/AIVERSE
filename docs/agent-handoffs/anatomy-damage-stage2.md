# anatomy-damage — Stage 2 handoff

- **Branch:** `feature/anatomy-damage-dec05`
- **Code Commit SHA:** `bdbc170fc48388abbcadc22bc28a29f657c6e0f8`
- **Changed paths:**
  - `libraries/include/aiverselib/mechanics/anatomy/AnatomyEcs.h`
  - `tests/ecs_cross_genre_anatomy_test.cpp`
  - `CMakeLists.txt`
  - `libraries/catalog.json`
- **Implemented:**
  - Opt-in ECS adapter (`AnatomyProfileRegistry`, `AnatomyBodyComponent`, `AnatomyCommandQueue`, `AnatomyTickEventLog`, `AnatomyEcsSystem::registerPersistence`, `enqueueHit`, `enqueueRepair`, `addSystem`).
  - Registered `anatomy-damage` in `libraries/catalog.json` (`AIVERSE::lib_anatomy_damage`, linking only `aiverse_engine` + `combat-actions` / `wounds-disease`).
  - Registered `ecs_cross_genre_anatomy_test`, `library_anatomy_damage` and `library_anatomy_example` in root `CMakeLists.txt`.
- **Tests actually run (Windows MSVC x64, external `$BUILD_ROOT`):**
  - `ctest -C Release -R anatomy`: **3/3 PASSED** (`ecs_cross_genre_anatomy_test` 0.02s, `library_anatomy_damage` 0.01s, `library_anatomy_example` 0.01s).
  - Covers two independent `GameModule` hosts (`HumanoidFleshHost` + `WoundsDisease`, `CombatMechHost` + hangar reattachment), dead-entity rejection, binary v10 save/deserialize and COW snapshot rollback parity.
  - Mac quick gate, GCC, Clang and sanitizers: **NOT RUN**.
- **Next step:** Stage 3 — author English `skills/gameplay/aiverse-anatomy-damage/SKILL.md`, add EN+RU aliases to `tools/skills/catalog.py`, regenerate `skills/catalog.json`, update `docs/mechanics-packages.md`, `docs/capability-status.json`, `docs/ecs-mechanic-composition.md`, and `README*.md`, then run all Python audits.
