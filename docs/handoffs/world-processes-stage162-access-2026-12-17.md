# World Processes registration audit, 2026-12-17

Code efac2de4a8cf4f649e24b506fe52338aa6adb068. The linked and map hydration hosts both failed on e1abe86374 at fracture.support. The access inventory described the components but not the stage. engine/world/FractureEcs.h and engine/world/MorphEcs.h now name their respective stages fracture and morph. The tick order, authority, saved data and access assertions are unchanged. tests/ecs_world_access_test.cpp requires both default registrations and their stages.

After rebuilding all three targets, the world access, linked and map hydration tests passed in 3.16 seconds. A second run on 8ee04e88e2c3fea7808b8d61e0d096d23eb010c3 passed all three again. See docs/evidence/release50-world-stages.json. Repeat the full Mac quick. The earlier run had 1,022 passes, seven skips and both integration failures.
