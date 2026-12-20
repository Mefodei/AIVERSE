# Grass growth and inheritance

Reuse the rooted ecosystem lifecycle for explicit grass clumps. Share one aggregate model, no per-blade ECS, woody falls or deadwood. Test recruitment, replay, Studio and MCP.

Planning 09153987e862898afb870ffb852c7c076abcccb3. Updated docs/devlog/systems.json, generated site feed and registered docs/features/grass-ecosystem-traits.json. Manifest validation passed. Next extend planetary ecology and presentation.

Implementation b1595ad4d043a624a96fc3279741262e1f15f99d. Planetary clump birth, lineage, death, slot reuse and rollback passed in tests/world_processes_gamecore_native_test.cpp. See docs/terrain/AGENT_HANDOFF.md for visual fixture details.

Grass removal correction 45cdbf6fa1c4a149cf96af322fc710dee1b7ff56. EvolvePlanetForestEcology now restores the next stable identity after compaction. The three-clump single-site budget regression passed in world_processes_gamecore_native_test. Native Studio built. Next run the release gates before main.
