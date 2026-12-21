# POLARIS · Delivery record

Gameplay, 5.2.0, `feature/aiv520_polaris` from `origin/5.2.0` (`eef0da6d26`). [Plan](../gameplay/mechanics-5.2.md#polaris--магнитные-взаимодействия--q3) and [manifest](../features/polaris.json). Work starts with the native pair policy. Test unlike and like poles, susceptible material, inert pairs, coincidence, range and bounds. Compare the shared RHI twin with the scalar reference in deterministic and floating modes.

Existing pickup attraction only collects XP. Keep this interaction independent. SPATIUM owns candidate queries, the host ECS owns magnetic parameters, Box3D owns rigid motion in the optional authoritative host. No private integrator, device, solver or persisted native handles. Future stages connect scene pairs, consume completed CIRCUIT device outputs and demonstrate three playable setups. Preserve full ECS generation and save/restore semantics. Studio authoring, inspector, MCP, skill, platform checks and real captures remain open before release.

## Stage 2

Base 01fa4bfbf16488748b38a06a4a71ed3accc115f7. Synced the in-progress gameplay roadmap and the live feed from origin/5.2.0. Apply pair impulses once through the existing optional Box3D Scene, test generation checks, moving pairs and an anchored magnet. Keep one motion authority, both numeric modes and the AIVERSE-only WebGPU demo boundary. No demo delivered by this native stage.

## Stage 3 · confirmed gameplay host

Confirm CIRCUIT power and polarity once before Scene stepping, limit acceleration and weld or release a live part. Test in Fixed and Float using `tests/libraries/mechanics520_physics_host_tests.cpp`, including duplicate delivery and entity destruction. Keep gameplay opt-in and use existing native owners.

## Stage 4 · AIVERSE interactive exhibit

Compare magnetic sled motion after reversing polarity and changing field strength on a guided track. Use the common AIVERSE Canvas, InputFlow commands and a 60 Hz simulation. Exercise both actions repeatedly in Fixed and Float. Browser integration, capture and publication belong to the combined lab.
