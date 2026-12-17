# E5.3 integration with difficulty previews

ECS and editor integration on codex/verify-rc50-21-prs. The Mac Debug
aiverse_tests target on 43e6246ae4acd6c3b8b5cc650c1b16347b899b54
failed to compile apps/editor/core/BalanceOps.cpp lines 227 to 231.
GameState::waves now holds entity references. Reading player, tick, every
and spawn directly from an Entity fails. The later 96079795ba changes
only verification records.

Use the existing checked mapWave accessor for read-only inspection.
Keep the mirrored seat order and read the first opposing wave only.
Exercise unequal wave settings through tests/difficulty_curve_mcp.py
and the actual aiversemcp binary. No implementation or passing result
at this stage. Full combined Mac quick remains pending.

## Balance and E7.6 consumer check

Plan 8185f86a7fdb75fddc2c5a5fc3a2ff4bf90be1bc.
0b3b6d05396d800376371c7e123396d6f912fd0f updates
apps/editor/core/BalanceOps.cpp to call mapWave in slot order and
tests/difficulty_curve_mcp.py to distinguish both starts. The Mac Debug
aiversemcp target built. tools/mcp/audit_registry.py accepted tools/list,
mcp_registry and linked-only metadata. Check the real trial separately.

Building aiverse_tests now stops in tests/tests_script_commands.cpp
at line 1000. The E7.6 SceneRows cursor returns a proxy by value.
Bind the inspected proxy for the loop iteration and exercise
view_entity_fx_script_api without changing the container or assertion.
