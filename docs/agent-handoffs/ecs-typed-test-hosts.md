# Typed ECS test hosts

Base fe43dbdd5e5064ca7ca53350b7bc071d97337751 joined this branch at
c2934e5dd58e792ec42c4a4c8186991f0ebf1824. Test adaptation is isolated in
00bfad2f7c0c20a1d86c5e02ee13c8f9ca447d61. Its complete file list is
available with git show --name-only 00bfad2f7c.

- 49 tests/ecs_*_test.cpp files. Removed GameModule inheritance from
  53 concrete fixtures and 296 override specifiers. Kept each method,
  setup order, command, hash, save and result behavior.
- Replaced 27 host reference casts with checked module().as<T>() calls.
  tests/ecs_real_host_replay_test.cpp already creates game::GameCore
  in both branches. Its staging pointer now retains the concrete type.
- tests/ecs_shared_static_components_test.cpp has a fixture locally named
  NativeModule that used to derive from GameModule. The tests deriving
  from game::NativeModule belong to the separate native migration.
  tests/ecs_cow_rollback_session_test.cpp was already migrated.

## Verification

Applied individual class and access edits in small groups. For each file,
used Apple Clang -fsyntax-only with that file's own CMake test target flags,
C++20 x86_64 on macOS, redirecting only the source checkout and temporary
directory to isolated locations. No fallback target flags. The first
tests/ecs_nereid_native_pipeline_test.cpp probe failed at four dependent
lookups. Changed those to module().template as<Host<Tag>>() and repeated.
All 49 probes passed on final sources. Checked the SHA-256 of every final
file against the successfully compiled input. A read-only comparison with
fe43dbdd5e ignored the specified type and syntax changes, line comments
and whitespace. Remaining tokens matched in every file. git diff --check
passed. No NEREID algorithm or implementation changes.

The integrator owns the manifests and the combined build. Link and run
the migrated tests there with the matching simulation ABI. No linked
executables, CTest, runtime measurements, CI or external publication here.
