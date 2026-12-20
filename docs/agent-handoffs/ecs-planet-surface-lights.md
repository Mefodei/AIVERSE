
# ECS planet and light migration

04da1d35bcb64b9babe99736af538007c6d8a1e7 — docs/features/ecs-planet-surface-lights.json, docs/agents/feature-policy.json, docs/devlog/systems.json, initial handoff. Diff check passed. Next move planet bindings and authored lights, preserve AVS5 and verify compilation.

92df398a3ca380a8cdd4f038b51ade852c529c7f — engine/game/GameState.h, PlanetSurfaceState.h, GameCore.cpp, Planets.cpp and Save.cpp use a World resource with shared immutable geometry and grid/hash bindings. Updated consumers and ECS declarations in libraries/include/aiverselib/world. engine/view/game/GameLights* imports authored Light entities in a presentation World. apps/editor/core/LightBakeCapture.h and apps/studio-native/StudioAuthoredLights.h query the same component schema. The manifest lists all touched paths.

[Recorded native checks](../evidence/ecs-planet-light-92df398a3c.json) on Mac arm64 passed ECS audit, compiled and ran StudioAuthoredLightsTests.cpp including bake selection and source keys, and syntax checked Planets.cpp and Save.cpp. Separately clang++ -Werror -fsyntax-only passed for 22 changed translation units with local include roots. An initial compile database replay used stale includes and failed. Corrected the include roots before repeating. The standalone smoke linked after adding Fixed.cpp and the Studio fixture after adding MapHistoryPersistence.cpp. Smoke checked isolated World copies, matching grid/hash bindings and source order. Catalog validation flagged two pre-existing missing exemptions in Online.cpp and BattleControl.cpp, reported to integration owner. No new catalog errors.

Next run linked ECS surface access, planetary rollback, AVS5 and full Studio tests on the integrated version tree. Other platforms, Mac quick, visual capture and publication NOT RUN. No new widget, action mapping, simulation algorithm or save format.
