# UMBRA · Delivery record

Gameplay, 5.2.0, `feature/aiv520_umbra` from `origin/5.2.0`. [Plan](../gameplay/mechanics-5.2.md#umbra--материальные-тени--q3) and [manifest](../features/umbra.json).

Start with projection of an authorized triangular occluder from a point source onto a horizontal plane in simulation coordinates. Compare headless and client contour output with different graphics settings. Preserve existing entity, light, collision and support owners. Later stages add walkable contours, character handoff and pinning.

Compare the Real policy and the shared RHI twin in both numeric modes. Studio authoring, inspector, MCP, skill, platform checks and real captures remain open before release.

## Stage 2

Base f9a1e854db13c7e04b64ec3b15dae0628b2080c3. Synced the in-progress gameplay roadmap and the live feed from origin/5.2.0. Test one-way support, footprint clearance, overlapping contacts and swept rider carry for a moving contour. Keep one motion authority, both numeric modes and the AIVERSE-only WebGPU demo boundary. No demo delivered by this native stage.

## Stage 3 · confirmed gameplay host

Filter horizontal locomotion on one proven contact per tick and release a generation-bound pin on light or caster loss. Test in Fixed and Float using `tests/libraries/mechanics520_physics_host_tests.cpp`, including duplicate delivery and entity destruction. Keep gameplay opt-in and use existing native owners.

## Stage 4 · AIVERSE interactive exhibit

Carry an ECS rider on the projection of a moving light and compare walking with a pinned shadow. Use the common AIVERSE Canvas, InputFlow commands and a 60 Hz simulation. Exercise both actions repeatedly in Fixed and Float. Browser integration, capture and publication belong to the combined lab.
