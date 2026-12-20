---
name: aiverse-transmute
description: Author and validate mass and restitution exchanges, conservative transfers and temporary effects between two living ECS entities.
---

# TRANSMUTE

Use the gameplay package `transmute` for exchanges of a compatible property between two entities. Keep the existing component as sole owner. See [the plan](../../../docs/gameplay/transmute.md).

1. Open a project and saved map. Resolve the map entity through `scene_entity_list`. In Studio use Inspector → Add Component → Gameplay → TRANSMUTE.
2. Call `transmute_get` with the returned entityId. Send its map, revision and entityId to `transmute_set` with a nonempty patch. Read again before each write. Use remove=true alone for removal. Check the result, undo, redo, map_save, reopen and read again.
3. Set massKg in 0.001–10000 kg and restitution in 0–1. Both must stay inside their own minimum and maximum. Enable only the intended properties. A transfer requires send on the source and receive on the destination. Copying is restricted to restitution and requires bilateral permission.
4. Link `AIVERSE::lib_transmute`. Include `engine/mechanics/EcsTransmute.h` to exchange typed fields and `engine/mechanics/TransmuteDocument.h` to decode components.TransmuteBody. The host must explicitly install and drive the ECS policy. Preview is advisory. Validate ownership and recheck all constraints at the authoritative tick.
5. Check the two numeric modes, stale handles, duplicates and rollback. See `tests/ecs_transmute_test.cpp`, `tests/libraries/transmute_document_test.cpp` and `tools/mcp/test_transmute_stdio.py`. Registration alone does not demonstrate a playable scene.

GameCore installs authored bodies automatically for map entities. Its player commands require two living units owned by the issuer. Use game::kCmdTransmute from engine/game/TransmuteMap.h. The next sequence is lastSent + 1 for that source and field. Cancellation reuses the active sequence. Set credits, cost and maxDurationTicks as unsigned 32-bit integers. A nonzero cap at either endpoint forbids permanent operations. Other hosts supply their own rights and may registerActionBudget after installBodies.

For a behavior-driven action, load examples/native/transmute/ai/transmute.json with the existing Studio AI graph tools. Validate with ai_graph_validate, preserve stable definition and action IDs, and map a proposal through examples/native/transmute/TransmuteIntent.h. Submit via Simulation. Keep planner costs separate from source credits. See demos/transmute for playable mass and rebound experiments.
