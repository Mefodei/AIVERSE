# Optional editor tests on 5.2.0

## Internal build plan and scope

Base `3c3272df409baab18add0cabddad1b748dc05a0f`. The Workshop QA run stopped in `tests/tests_editor.cpp` when the test target had no editor core. Apple Clang reproduced six undeclared references in `editor_sim_event_names_cover_boss_events`. Its three functions belong to `apps/editor/core/SimTools.cpp`.

In progress. Use the same `AIVERSE_TESTS_EDITOR_CORE` guard as the header and the link dependency. Keep the event assertions unchanged and all unrelated tests registered. Compile the translation unit with and without editor core. Check symbols in both objects. Record the stage SHA and results here.

This fixes the existing test dependency only. The build manifest and roadmap track this correction separately from the mechanics. No engine, runtime or configuration changes.

## Isolate event-name registration · b149a34fcfe04b1f4a137b4d8e828615de908058

Completed the focused build check. The guard in `tests/tests_editor.cpp` uses the existing condition in `CMakeLists.txt` for the optional editor core. All six assertions remain intact. Added the build-only manifest `docs/features/tests-tools-off-520.json`, policy link and build roadmap entry in `docs/agents/feature-policy.json`, `docs/devlog/systems.json` and `docs/devlog/live/site.json`.

Recorded with `python3.12 -B tools/agents/evidence.py --id tests-tools-off-520 -- python3.12 -B -c …`. See [the full command](../evidence/tests-tools-off-520.json) and [output](../evidence/tests-tools-off-520.log.txt). Set `COMPILE_DB_OFF` and `COMPILE_DB_ON` to the compile databases of two arm64 Debug configurations with tests enabled, Studio disabled and tools off and on respectively. `BUILD_ROOT` holds the isolated objects. The command rewrites the source root to this checkout and invokes Apple Clang directly, followed by `nm` and `c++filt`.

Without tools the object contained 131 registrations and no external editor references. With tools the object retained all 131 and added 22, including the scenario test and all three event API calls. The neighboring texture packaging test remained in both. No shared build cache was modified. Full linking, runtime tests and other platforms were outside this focused check. Next run the complete Mac gate on the integrated tree.
