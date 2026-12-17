---
name: aiverse-building-gen
description: Generate enterable AIVERSE buildings from axis-aligned boxes - floors, slabs, outer walls with a seeded door and windows, an interior partition, switchback stairs, roof, loot spots and door points - sized for the game's agent and step height, for FPS maps, AABB navmeshes, cover maps or any box-collision world.
---

# building-gen

Use when a map needs many enterable houses without hand-placed walls (towns, raid sites, cover). The legacy
`engine/actor` map format wires it from data (`buildings`, docs/fps.md § Generated buildings); other hosts call the library
directly until the map block is shared (debt G2/G4 in `docs/no-genre-split-audit.md`).

1. Read `engine/toolkit/BuildingGen.h` (namespace `aiverse::lib::systems`).
2. Definition: `BuildingDef` or `readBuildingDef(json, "path")` - `width` / `depth` (6..200 m), `floors` 1..10,
   `floorHeight`, `wall`, `slab`, `door` [width, height], `window` [width, height, sill, spacing], `stair`
   [width, run, max rise], `partition`, `roof`. Always overwrite `agentRadius`, `agentHeight` and `maxStepRise`
   with the owner's motor so every doorway, landing and tread fits; errors name the path.
3. `generateBuilding(def, seed, origin, yaw)` (yaw in quarter turns) returns boxes in world space plus
   `lootSpots`, `door` / `doorOutside`, per-flight `stairs` (bottom, top) and `stairHalls` (open floor beside each end,
   reachable on a navmesh; walk the flight itself straight), or nullopt when it does not fit (the door moves to another
   side when the seeded one has no room).
4. Put `origin.y` at ground height minus `slab` so the ground floor is flush with the terrain (no threshold step;
   the FPS module does this). Add the boxes to the owner's static collision with ids from a reserved range (FPS: `kBuildingColliderBase`),
   rebuild navigation for the region (`skills/world/aiverse-navmesh`), spawn loot on `lootSpots` through the
   loot owner, use `doorOutside` / `stairs` as bot waypoints.
5. Determinism: Fixed math; the same definition, seed, origin and yaw give the same boxes everywhere, so a
   client can regenerate instead of downloading geometry (bind the map content hash).
6. Check: `tests/libraries/building_tests.cpp` (CTest `library_building_gen`: door and outside clear for the
   agent, supported loot spots, headroom above every tread of every flight, 40 seeded variants, yaw, invalid and
   JSON cases) and `buildings` in `tests/actor/tests.cpp` (the FPS motor walks in and climbs a floor). Not implied:
   meshes / materials (boxes only), rotated walls, furniture, destructible walls.

Close-up walls (first-person): keep these boxes as structure and add the visible shell, materials and relief on top as in
[close-up walls: piers, corners, window reveals and broken masonry](../../../docs/wall-authoring.md) — metric brick
courses, one UV strip round corners, closed backing, a broken-wall outline on the course grid.

Build selection: `AIVERSE::lib_building_gen` (depends on `aiverse_engine`); native OBJECT modules call
`aiverse_native_use_libraries(target building-gen)`.

## Capability-based building specification (current extension target)

Buildings should be assembled from **physical capabilities**, not genre or setting names. Describe a structure using the requirements actually needed by the game: wide vehicle gate, two small gates, pedestrian access, opening/closing roof, doors, windows, room connectivity, stairs, floors, loading clearance, and collision/nav affordances. A fantasy fortress, spacecraft hangar or warehouse can share these same requirements.

**Do not claim the existing `BuildingDef` understands all of those capabilities.** The baseline `engine/toolkit/BuildingGen.h` only guarantees the box/floor/door/window/stair/roof controls listed above. For any feature outside that schema, inspect the newest procedural building grammar branch, confirm the actual parser/exports and write a clear gap report before promising results. Avoid inventing JSON fields or MCP operation names.

Authoring checklist:
1. Translate the request into measurable affordances: count, opening size, clearance, access side, movement envelope and transitions.
2. Check the supported schema/API in `engine/toolkit/BuildingGen.h` and project-specific building docs, and select the smallest valid implementation.
3. Verify walkable and vehicle paths, collision shape, roof state and navigation transitions independently. For opening components verify both closed and open configurations.
4. Preserve deterministic generation, stable IDs, unrelated capabilities and existing project assets.
5. Keep setting-specific skins and materials separate from structural/collision constraints. Record unsupported requirements and the branch containing any experimental extension.

This skill remains a **building generation library** contract; new branch-local grammar capabilities must be merged and tested before documenting them as shipped in `main`.

## Combining stairs and lifts

Plan room transitions with `planBuildingRoomRoute` and pass the result to
`BuildingRouteExecutor::begin`. Each connection must join the two rooms in
either direction. A passage requires a walking acknowledgement and a stair
requires a climbing acknowledgement from the movement owner. An exterior
ladder cannot substitute for a passage. While aboard, finish the ride and
confirm exit or cancel at an open landing before submitting a replacement
route. The example in `tests/libraries/building_structure_graph_tests.cpp`
forces a transfer on the middle floor and checks both directions.

## Lift visuals

Use `makeBuildingLiftVisualAssets` once for each generated layout and
`buildingLiftVisualFrame` for the moving transforms. The cabin frame and
deck share one model and one material. The entry stays open. Only the
current landing animates and both doors stay closed in transit. A service
lift with under 2.15 m of available cabin height keeps its bare platform.
Use `runtimeLiftPlatformModel` directly for a standalone deck. The frame is
visual trim and does not enlarge the platform collider.
