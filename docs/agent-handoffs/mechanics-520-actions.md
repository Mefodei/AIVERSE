# Workshop actions · 5.2.0

Branch feature/aiv520_actions from 7f9be4534d160579fe18ef64a7ddc5c6c96b6b9b. Continuing the existing gameplay mechanics area. Groups own action handlers for time and space, physics and rules. Integration owns the shared native installer, player command route, Workshop authoring, replay and save checks. Scope is native projects on the version branch. The version is in development.

## Plan project actions and replay coverage for the eleven mechanics · f81743f9313cb53cc6065875d79fb8a40b511cc0

Updated docs/gameplay/mechanics-5.2.md, docs/features and this delivery record. The structural check passed all 11 manifests. Next implement native script command routing and verified active saves. No runtime verification claimed for the plan.

## Run nineteen Workshop command cards through native GameCore and persist active effects · f12a5dc071908ec309e1199ae8e1ad626840430b

Combined feature/aiv520_time_actions 5b42fd9526e7ab26c4c9d0c898ee4dca45c52b80, feature/aiv520_rules_actions 6589b5c0dde747c742daa1b6cfcf1e9ee95d4663 and feature/aiv520_physics_actions 4d7e30da3e7a303bbe7b854b08e436a57924cf8e from the same 5.2.0 base. The three action headers and group tests match the remote trees. Per-group details are in docs/agent-handoffs/{time,rules,physics}-actions-520.md.

engine/game/NativeSystem.h binds optional typed installer commands. engine/game/Script.h and ScriptCommands.cpp expose the shared Point argument decoder. libraries/include/aiverselib/mechanics/project/ProjectActions.h and ProjectMechanics.h check player, tick, selection, target and per-seat command identity. The cursor persists as mechanics.action.cursor v1. Projects that only load initial components do not allocate action state. Active saves require matching commands and schemas. examples/native/mechanics520 defines 19 cards on the existing GameCore route. No new physical input handler. CMake and tests/libraries/mechanics520_actions_tests.cpp exercise that route with real ECS effects, disk restore and replay. The group header catalog exemptions cover sparse, ordered control through existing owners.

An early ad hoc link lacked the generated registry for the new target. Both an incremental link and the focused build exposed scriptCommandPoint in the internal namespace. Moving the definition beside the public declaration's other helpers and rebuilding ScriptCommands.cpp fixed it. Mac arm64 deterministic Debug passed 10/10 CTests, the separate headless run replayed 27 commands over 160 ticks with 160 matching checkpoints. The combined x86_64 Float fixture also passed using the updated script decoder and headers with compatible GameCore archives. The prior 5.2.0 Studio and MCP binaries edited a temporary copy and the rebuilt consumer accepted it. ECS, layers, numeric, compute, genre, library, skill and site checks passed.

Next record a clean rerun. Outstanding work includes native client rendering of local geometry and the movement echo, device tests and end-to-end network rollback with all cards. The current guide uses synchronous paths on flat maps. No full release gate or main integration.

## Verify the combined Workshop command replay and active saves · a9459b8033adafb645cf72d417a997135c3a3398

Clean revision 4da835e436aa3e6ffa4d2c2a21a353a835ed5dbf includes the implementation f12a5dc071908ec309e1199ae8e1ad626840430b. See docs/evidence/mechanics-520-actions.json and docs/evidence/mechanics-520-actions.log.txt. On Mac arm64 deterministic Debug ten targeted CTests passed. The linked headless executable replayed 27 commands over 160 checkpoints. The test rejected wrong-seat and invalid-target requests, protected repeated damage and resumed snapshots and saves at ticks 8, 13 and 31 under both copying modes. The combined Float, Studio and MCP checks are separate from this report and recorded above.

Next verify the exact version tree after squash and leave client presentation, hardware inputs, cross-version migration and integrated network sessions open. No release sign-off.
