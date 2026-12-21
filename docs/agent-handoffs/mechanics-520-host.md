# AIVERSE 5.2.0 · host integration

Base 5aa63c4ea151d1dcf14af63e6e1d81c7af050ac7. Q3 and Q4 share a replay scenario in tests/libraries/mechanics520_replay_tests.cpp. A4 and F3 join the host checks on the integration branch. Run both numeric modes. Keep the 11 mechanics in progress and isolate the new tests from projects that do not opt in.

Check the live player and double against the same authoritative event. Refuse unauthorized requests, persist HP, links, clips, queue and cursor, then compare an uninterrupted run, byte restore and rollback. Check that the next independent event still applies. Recheck all combined and per-owner consumers after integration.

## Exercise a linked impact across CHRONOS playback and ECS restore · edfb002e76ae0a2fc33fee9ccef527e171f5d6f2

CMakeLists.txt registers tests/libraries/mechanics520_replay_tests.cpp. A first Float build requested the new target before the baseline project configuration had picked it up. Reconfiguring the same tree resolved that. Mac x86_64 CTest mechanics520_replay 1/1 passed separately in deterministic and float modes. Clang arm64 -O0 -ffp-contract=off -Wall -Wextra -Werror -pedantic with ASan and UBSan passed both modes. Initial library_chronos_ecs and mechanics520_combined passed 2/2 per mode. Tested live command authority, shared damage, duplicate double delivery, independent same-shot impacts, byte restore and rollback with and without COW. Next confirm delayed history with the native lockstep peer.

Network plan. Attach RollbackSession to a byte-restored world with an active double, replay a delayed TickBatch and a duplicate through loopback. Keep Float on local save and rollback only.

## Replay delayed impact history across double cleanup on a lockstep peer · 0438949bacec35cbf0599e484e17817872c1570e

tests/libraries/mechanics520_replay_tests.cpp links the existing aiverse_net target in CMakeLists.txt. A fresh Simulation resumes at tick 1. Two predicted ticks remove the double before the confirmed TickBatch arrives through Loopback. The first delivery restores and resimulates both ticks. The second leaves the rollback count at one. Both peers end with matching checksums and no duplicate damage. Mac x86_64 CTest mechanics520_replay passed 1/1 per mode. Clang arm64 ASan + UBSan passed both modes. Only Fixed ran lockstep, with COW on and off. No external server or WAN claim. Next integrate the host owner changes.

## Common host registration plan

Register the new physics and rules host consumers in the root CMake project. Extend the API registry and the non-bulk catalog for NEXUS heat delivery, CIRCUIT control of POLARIS and RESONANCE event routing. Keep all existing simulation owners and numeric mode limits. Rerun the root consumers and compute checks in both modes.

Host guidance. Keep the generated portals-rewind instructions in sync with their source and explain exclusive placement in physical-interactions. Verify catalog consistency and library isolation. No change to public skill names or runtime dependencies.

## Integrate confirmed host actions for all eleven 5.2 mechanics · 14ab85debd1bf7c01fdc142d41c7fe40a7d24f32

From origin/5.2.0 at 5aa63c4ea151d1dcf14af63e6e1d81c7af050ac7. The source branches retain separate stages and evidence. Compared every path before commit. All implementation and test files match the respective branches.

- Time and space at 28bc6d0f3d, implementation 61f77e64e4. See docs/agent-handoffs/time-host-520.md. The six combined replay and time CTests passed in each numeric mode before the last two groups joined.
- Physics at c50e9c58c3, implementation 7beaad9fd4. See docs/evidence/mechanics520-physics-host.json. CMakeLists.txt registers the physics consumer with Box3D enabled. One grip per scene and a host-provided sweep for UMBRA. RESONANCE queries the existing route for each receiver.
- Rules at 0272e9fc85, implementation d339bd50d6. See docs/agent-handoffs/rules-host-520.md. CMakeLists.txt links aiverse_game for the real MapGrid owner. One confirmed NEXUS heat step per network and tick. Evidence transfer requires an authenticated unique item.
- engine/compute/ComputeTwinCatalog.h, docs/compute-gpu.md and docs/agents/feature-policy.json cover the three control headers. The previous missing catalog entries are resolved. tools/compute/check_twin_catalog.py passed with 301 rows. Numeric mode debt remained 67 fixed representation and 1461 Q16 bridge uses. Skills and libraries validated 342 and 166 entries respectively, strict skill audit was clean, layers and genre passed and the site reported 320 entries with no errors. See tools/skills/policy_packages.py for the generated portal instructions.

Next finish the root Fixed and Float matrix, recheck native consumers and attach clean-tree reports. No main or release approval.

## Record delayed correction and shared package checks after integration · 6868bd9943c117654028f02ae5ac80fc240887ab

Source 84ca04af23. See docs/evidence/mechanics-520-host-replay.json for commands and the matching .log.txt for output. Mac arm64 ASan/UBSan, both numeric modes, Fixed delayed peer, ECS access checks, skill and library catalogs, architecture, compute and partial audit of all twelve records passed. Additional Mac checks outside this report: tests/skills/catalog_test.py passed, tests/skills/isolation.py verified 22 selections with the default generator and the root deterministic CTest run passed 24/24. Next complete the Float root pass and repeat the matrix with cross-host inventory and physics regressions.

## Physics access regression

The expanded deterministic run at 6d2b330a5d passed 26 of 27. The existing physics_scene case failed at the scene writes assertion in ECS lifecycle and atomic joint import. Scene::step was borrowing SceneBody for mutation when only its native handle and motion were read. Step access omitted the separate mesh CCD bookkeeping pool. Fix the access contract at the owner without changing collision math or relaxing the original audit. Cover mesh scenes and ordinary joints.

## Use read-only body metadata and declare mesh history at the physics step · c39533052018799daa9d57c82bb1b36242caa1e4

At 6d2b330a5d the expanded deterministic matrix exposed physics_scene failing its original scene writes check. engine/physics/Scene.cpp now reads SceneBody through const access during guard selection, sweep setup and mesh replacement. engine/physics/Scene.h declares the actual MeshSweepState write beside the Box3D backend. tests/physics/scene_tests.cpp keeps the joint assertion intact and checks mesh access on the three-rebound fixture. No numerical or collision response changes. Mac x86_64 Debug with Box3D enabled passed 27/27 in deterministic mode, including physics_scene, physics_runtime and ecs_cross_host_inventory_test. Rebuild Float and rerun both modes from the clean commit.

## Record the complete 5.2 host matrix in Fixed and Float · 437eb2c921563d943c81410797443f4cc4a6ebbb

Source 7946d1267b11f7d3881957b9ca63574613d4eb78. Mac x86_64 Debug, AIVERSE_ENABLE_PHYSICS enabled. See docs/evidence/mechanics-520-host-matrix.json and .log.txt. All 27 selected root tests passed in both numeric modes, including the original physics_scene assertion, added mesh access regression, cross-host inventory, rules and physics consumers, network replay, and the eleven-mechanic world. Float used local snapshots only. No changes to the site feed or main. The 11 mechanics remain in progress. Next integrate this development checkpoint into 5.2.0. Full product hosts, remote sessions, save coverage, editor surfaces, platform parity, AIVERSE web demos and merged-tree Mac quick remain open.
