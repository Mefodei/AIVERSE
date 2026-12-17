# The editor world tree test counts the script component pools

Branch `fix/script-pools-editor-test`, base `main` at e281cf2f4e. Code commit cccb755729.

## Problem

`aiverse_tests` fails on `main` since d43151bdff: `world_tree_describes_every_component_pool`,
tests/tests_editor.cpp:141. That commit added the pools `ScriptTimers` and `ScriptAreaMembership` to every game world
(`kScriptPools` in Save.cpp). The test adds up the known pool groups and did not know this one.

## Change

`kScriptComponentCount` next to the counts of the side and module components, a `static_assert` in Save.cpp that
compares it with `kScriptPools`, and the new term in the test. No behavior change.

## Evidence

`aiverse_tests` passes on Linux gcc and clang at cccb755729 in a fork run (run 49920247411).
Without the change it fails on Linux arm64 gcc in the CI of #638, which does not touch this code.

## Not run

Windows, macOS, the Mac quick gate, iOS, Android, Web, the full CTest.

## Next step

Review; squash into main.
