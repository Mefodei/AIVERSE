# agent-51-merge-main: merge main (5.0.0) into 5.1.0

Merge commit 75c579976 (`origin/main` f537b3ef, tag v5.0.0 = dd994f3c, into `5.1.0` 5c337ff18). Ordinary merge, no force-push.

## Resolutions
- 33 textual conflicts resolved; both sides kept wherever they were independent (AGENTS.md, ToolPanel, StudioMethod union, audit_registry terrain tuple, feature-policy, strata/terrain handoffs, Studio session/tools/tests, ComputeTwinCatalog rows).
- `docs/devlog/systems.json` 3-way merged by id/title; `docs/devlog/live/site.json` regenerated with `tools/site/build.py feed`.
- GameModule is now a type-erased value: `tests/mp_execution.cpp`, `tests/online/online_client_tests.cpp` drop the base/`override`; `tests/render/object_deformation.cpp` uses `sim.module().as<GameCore>()`.
- GameCore: 5.1.0 deformation-contact code in Combat/Units/ProjectilePrograms/GameCoreAccess ported to `const Rules& rules` and `core.*` host access.
- Physics: 5.1.0 mesh CCD ported onto main's ECS `Scene` as a `MeshSweepState` component (`engine/physics/Scene.h`, `Scene.cpp`, `SceneMeshSweep.inl`); `Scene::Slot` keeps main's shape.
- Simulation: `setCommandSink` / `readyToStep` combine 5.1.0 session rules with main's module hooks.

## Checked (Linux, this merged tree)
- `-fsyntax-only -Werror` (gcc) of the 73 changed TUs in the CI compile database: pass after fixing Units.cpp and tests/render/object_deformation.cpp.
- gcc `-Werror -Wall` of engine/physics/Scene.cpp, tests/physics/*.cpp, DeformationMesh.cpp, StudioSession.cpp, StudioSessionTests.cpp, Rts2DView.cpp and the runtime-building example, with generic include flags (not the CI database): pass after a sign-compare fix in SceneMeshSweep.inl.
- clang syntax check only of Units.cpp and Combat.cpp.
- `check_ecs` zero findings; `check_layers` OK; `check_twin_catalog` OK (271); site `build.py check` 0 errors; README check 0 problems; `runtime_flags --update` applied; contracts, skills catalog and numeric-mode checks OK.

## Not checked
- No full build, no ctest, no Mac quick gate, no clang over the whole set, no Windows/Android/web builds. Physics Scene port and Studio/Place files were only syntax-checked, not run.
- The Mac quick gate is queued as job `gate`; its result is not known.

## Next
Read the gate result and fix failures; then run CI once.
