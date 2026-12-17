# Schism Showcase Range — Anatomy Damage & Mesh Fracture FPS Demo

Opt-in interactive 3D first-person showcase exercising `AIVERSE::lib_anatomy_damage` and `AIVERSE::lib_mesh_fracture` inside a 4-bay industrial tactical range built on AIVERSE's native subsystems.

## Native AIVERSE Technologies Used
- **VIVID Digital Humans (`VividActorLoader.h`, `VividEnemyActor.h`):** Automatically detects and loads rigged CC0 `VividActors` (or any custom glTF/GLB via `--vivid-actor <path>`) with native VIVID portrait shader graphs, 14-zone skinned mesh slicing (`ModelDraw::nodeMask`), procedural mesh-cutout bullet holes/exit wounds (`VividWoundDeformer.h`), CMU BVH mocap retargeting (`BvhWalkStanceLock`), and articulated Box3D ragdoll handover (`ArticulatedRagdoll.h`).
- **Multi-Archetype Targets & Destructible Props (`CombatMechActor.h`, `SpiderArachnidActor.h`, `DestructiblePropActor.h`):**
  - **Bay A:** VIVID Humanoids (`humanoid_sof.json`, `humanoid_flesh.json`).
  - **Bay B:** Tempered Glass Pane (2D `RadialGlass` Voronoi shatter) & Destructible Concrete Wall (3D `Voronoi3D` rubble & arbitrary-plane Schism Slicer splitting with watertight interior caps), routed through SHATTER (`engine/destruction/`, `engine/physics/DestructionDebris.h`; owner contract `docs/agents/destruction.md`) via thin demo adapter `ShatterPropBridge.h`.
  - **Bay C:** Heavy Combat Mech (`combat_mech.json`, Voronoi armor-plate shatter, glowing reactor flare, strut-loss topple) & 8-Legged Spider (`spider_arachnid.json`, native `SurfaceLocomotion` over floor + climb pad, leg-loss limp & `SupportLost` rollover).
  - **Bay D:** Open patrol & M67 frag grenade blast yard.
- **5-Weapon PBR Armory (`SpasArmoryController.h`, `WeaponMeshFactory.h`):** Articulated multi-node PBR viewmodels for `[1]` 5.56 Tactical Carbine (ADS + brass ejection), `[2]` SPAS-12 Buckshot & `[3]` SPAS-12 Heavy Slug (sliding pump forend + color-coded 12ga hulls, optional `--weapon-model <glb>` override), `[4]` M67 Frag Grenade (animated pull-pin + short lob), and `[5]` Schism Plasma Plane-Cutter (rotating laser cut-plane preview).
- **Procedural PBR Materials & Gore (`SchismMaterialBank.h`, `OrganicGoreMeshes.h`, `VividGoreSpawner.h`):** Shared PBR textures/materials, character-matched detached limbs and sub-chunks, sculpted bone/flesh stumps, and projected wall/floor splatters (`ImpactMarkBuffer`).
- **4-Bay Tactical Range (`SofArenaBuilder.h`, `SofArenaLevel.h`):** Per-material batched props, `RuntimeBuildingGenerator` buildings, `TerraWeaveArbor` trees, `Prisma` HDR + `PhysicalSky` (Daylight, Golden Dusk, Night Floodlights), and startup pipeline prewarming (`DemoSceneRenderer.h`).
- **Procedural 3D Audio (`SpasAudioSystem.h`):** Self-contained 44.1 kHz PCM synthesis on `aiverse::audio::AudioEngine` with 3D spatialization and courtyard reverb.
- **Canonical Input (`SpasInputController.h`):** All gameplay, armory, spawner, and menu controls route strictly through `InputFlow`.

## Build (external `$BUILD_ROOT`)
```sh
cmake -S . -B $BUILD_ROOT/anatomy-fps -DAIVERSE_BUILD_ANATOMY_FPS_DEMO=ON
cmake --build $BUILD_ROOT/anatomy-fps --config Release --target aiverse_demo_anatomy_fps_spas
```

## Controls (`InputFlow`)
- **Click 3D Viewport** or **"Play / Lock Mouse"** — Capture mouse and shoot (`Esc` unlocks cursor for the Control Menu)
- `WASD` / `Mouse` — Move / Aim
- `1`–`5` or `Mouse Wheel` — Select weapon (5.56 Carbine, SPAS Buckshot, SPAS Slug, M67 Grenade, Schism Slicer)
- `LMB` — Fire / Throw Grenade / Plasma Plane-Cut
- `RMB` — Hold for ADS (Carbine / SPAS), Short Lob (Grenade), or 45-deg Angle Snap (Schism Slicer)
- `Q` / `E` / `Mouse Wheel` (on Slicer) — Rotate cut plane smoothly or in 15-deg steps
- `R` — Reload | `G` — Quick-throw Frag Grenade | `Tab` — Cycle Damage Preset (Realistic / FLESH / SoF)
- `F5` — Spawn active target | `F6` — Reset range | `F7` — Clear debris & splatters | `F8` — Cycle target archetype | `F9` — Spawn full 5-target Showcase Lineup
- `T` — Slow-Mo (0.25x) | `H` — Toggle 3D anatomy hitboxes
