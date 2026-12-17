# E6 runtime ownership / 2026-12-17

## Bind runtime Scene bodies and incident joints to ECS entities

Code aa99469416f11cc86f24fc8ba480e3cecf617b02

engine/physics/Scene.{cpp,h}, PhysicsComponents.h, World.h and tests/physics/scene_tests.cpp. Focused Mac scene_tests with examples/physics/scene.json passed all 22 cases, including rollback between existing endpoints, reload and dead handle rejection. Prediction divergence 0 m over 1500 ticks. Existing missing-braces warning in orientation case. Scene reloads authored data only. Solver seed restore belongs to physics::World. Next: ragdoll bindings.

## Resolve ragdoll bones on live physics entities across seed restore

Code ed8f34031a4b985c4e4cbc2ff5524e04972b25e8

PhysicsRagdollBridge.h and engine/physics/World.h. Mac tests/animation/ragdoll.cpp built with AIVERSE_TEST_RAGDOLL_PHYSICS, passed sparse skeleton, binding, rejected seed and restored identity/pose. CMakeLists.txt enables these checks only with physics. Next: lifts.

## Keep live lift cabins and ordered passenger lookup in the attached ECS world

Code a25894079a782b095d17c4e9643e19d67879599b

BuildingCirculationEcsScene binds BuildingLiftCabin in the caller World. The first cabin holds BuildingLiftRiderIndex, rebuilt from a checkpoint validated against BuildingLiftPassenger. Detached previews copy state. BuildingWorldRuntime preserves identity on recovery. BuildingLiftCheckpointPersistence adds building.lift.cabin v1 for identity, with existing checkpoints for values. Older native saves without that schema are incompatible with strict schema-count validation. Mac building_lift_authored_ecs passed access, preview isolation, detach, occupied snapshot and resume. building_authored_world passed native occupied save, restore, deterministic resume and unload. runtime_building_model_compile.cpp passed syntax. Next: cloth.

## Step presentation ClothState components through the existing XPBD solver

Code 7384af169dc6dc555091907f1abc8a8b19eafe08

engine/cloth/Cloth.h and Cloth.cpp share the same stepState code between ClothSystem and the standalone batch adapter. Snapshot storage uses a capsule count and owned array. tests/cloth/tests.cpp passed ECS access, COW rollback, exact positions, sleep/wake, destruction and reuse. Mac cloth sleep and lod passed. GPU path unchanged and not run. Next: save compatibility and combined evidence.

## Combined checks and handle regression

Code d33bf67676c8d536a2c8fe59e5c72ec24cb0f52d on origin/main baseline 08bcf4323d. Integrate the complete branch including E6.1 and E6.2 if absent from the target. Preserve unrelated manifest entries and regenerate the site feed after combining roadmap changes.

engine/physics/Scene.cpp retained the generation on a failed allocation in the last slot. The new one-slot degenerate triangle test failed on the previous object with “failed allocation preserves generation”, then passed with the fix. Scene.h, World.h and PhysicsRagdollBridge.h declare access. tests/physics/scene_tests.cpp and tests/animation/ragdoll.cpp audit solver writes and pose reads. BuildingCirculationRuntime.h borrows the current cabin during its movement loop. tests/building_lift_authored_ecs.cpp checks stale entity rejection and safe detach after replacement.

Mac focused x86_64 builds ran sequentially against the existing compatible libraries and vendored Box3D. docs/evidence/ecs-e6-runtime.json and its log cover eight binaries on this SHA. Physics runtime, all 22 scene cases, ragdoll, authored lift ECS, authored building world, cloth runtime, sleep and LOD passed. The existing orientation test still emits one missing-braces warning. ECS audit counted 310 existing hits and no new ones. Manifest structure, partial compliance and local site checks passed. docs/devlog/systems.json and docs/devlog/live/site.json contain RU/EN progress.

Limit for integration: pre-cabin native building saves lack the building.lift.cabin identity schema. PersistentEcsRegistry::serialize checks schema count before version migration. No compatibility bypass or global registry change was made. Keep the existing checkpoint and BLCP checks. Verify any required legacy conversion separately. Audit item 4.4 (directory naming) remains outside the four runtime stages. No full Mac gate, CI, device, publication or push. The integrator owns the merged-tree gate.
