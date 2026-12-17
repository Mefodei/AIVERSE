# Legacy removal 5.0 · L1

Owner build. Continued the release plan on claude/project-thread-3z25bf.
Merged origin/main 5e16bb0805 as 2fbe0779f0f1a2c11bb2ba7ecf8db2fbb199b065.
The only conflict was the generated site feed. Regenerated it and checked
294 entries with zero errors. No competing branch, open PR or active
checkout changing the selected targets was found. The old local Studio
legacy branch dealt with opening document types in November.

Remove deprecated build target aliases and replace them in real CMake
link declarations during project migration, preserving unrelated names.
Retire two Vulkan A/B environment overrides and use the existing production
default for every pass. Names in the ECS authority migration, the old editor,
InputFlow host fallbacks, WebGPU experiments and the legacy-models module
are out of this stage. No new simulation or bulk GPU algorithm.
Paths and remaining checks are in docs/features/legacy-removal-5.json.

Implementation 8552380ff9f823a965f4edcc9079e6be2872e7ad. Checked the full
CMake configuration, Mac CLI dry run/apply/repeat on six old names,
strict-warning project_migrate_test (0 failures), Vulkan C++ syntax
in Clang and MinGW, MinGW Windows PE32+ migration test build, and the
runtime flag catalog (381 flags, 0 problems). Studio and standalone MCP
both passed on the updated three-link fixture. A repeat report failed
after all assertions, when WebKit wrote a last profile entry while the
test was cleaning up. Corrected cleanup retries only ENOTEMPTY on its
own unique temporary directory. Windows and GPU execution not run.

## L1 acceptance

Repeated from clean 8a82ac0b58c10c04cf1626a7591560688876a44c.
docs/evidence/legacy-removal-5.json records CLI-independent native planner,
MCP, native WebView, site and catalog results. Ran aiversebuild on an
isolated project separately, checked dryRun with six planned revisions,
applied, then verified an empty follow-up plan. No external publication.
The 4.x alias reader remains in actor runtime because the active
fps_survival template uses old mode and block names across two files.
Project::load validates actor rules before Studio can show migration.
The 4.x topDown rule also remains in use by four installed templates.
The next stage must exercise the installed project on a disposable copy.

## L3 shared worker pool and test isolation

Move the six experimental headers into tests. Retire the optional RTS transform path and keep the shipped dense order. Use the existing host WorkerPool for immutable reports and verify serial, automatic, forced and exception paths. Keep the 4.x pre-review import boundary.
