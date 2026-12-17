# Agent Handoff — `anatomy-damage` Stage 6 (Standalone Launch, Full VIVID Quality, SoF Yard, 3D Audio & Persistent Severed Limbs)

- **Branch:** `feature/anatomy-damage-dec05`
- **Stage 6 Code Commit SHA:** `12d0db2c2ef19ad465d5c9c7b4adcd375306caad`
- **Stage 6 Runtime Evidence Commit SHA:** `a9fb33a35` (`docs/evidence/anatomy-damage-stage6-msvc-runtime.json`)
- **Stage 6 Repo Audits Evidence:** `docs/evidence/anatomy-damage-stage6-repo-audits.json`

## Summary of Stage 6 Improvements & Bug Fixes

1. **Direct Double-Click Standalone Launch (zero missing preset crash):**
   - Root cause fixed: launching `aiverse_demo_anatomy_fps_spas.exe` directly from its build output folder previously exited with code 1 because `examples/libraries/mechanics/anatomy/humanoid_sof.json` was not found relative to CWD.
   - `CMakeLists.txt` now runs a `POST_BUILD` step staging `presets/*.json`, `styles/{industrial-steel,modern}.json`, and `ui.ttf` directly beside the executable.
   - `demos/anatomy-fps-spas/EmbeddedAnatomyPresets.h` adds a complete 14-zone `AnatomyProfileBuilder` fallback (and `SofArenaLevel.h` embeds a building-style fallback) so even an isolated copy of the `.exe` launches cleanly with zero external files.
   - Removed automatic `setPointerLock(true)` from `init()` (`demos/anatomy-fps-spas/main.cpp`, `demos/anatomy-fps-spas/SpasInputController.h`): the demo starts with a free cursor and on-screen menu, locks mouse only via `InputFlow` click-to-engage or the Play button, swallows the locking click so it never misfires, and cleanly releases cursor on `Esc`, `FocusLost`, and `shutdown()`.

2. **Full Native VIVID Digital Human Pipeline (`demos/anatomy-fps-spas/VividEnemyActor.h`):**
   - Upgraded from `GroomQuality::Low` / `HumanMaterialQuality::Medium` to `GroomQuality::High` + `HumanMaterialQuality::High`, `Renderer3D::setMaterialQuality(High)`, and `Renderer3D::setShadowQuality(High)`.
   - Rebuilt draped VIVID groom cards in real-world head scale (`GroomShape::unitsPerMeter = 1 / modelScale`, `drape = true`) and fixed hair attachment using `vivid::humanRigidMatrix(facePose_[head])`. Fixed float golden-angle precision loss caused by oversized `HumanDNA::seed`.
   - Enabled live `vivid::FaceController` + `vivid::humanIdleFace` (blinks, saccades, pain grimaces on hits, eye close on death) composed via `HumanRigBinding::compose`.
   - Added 6 distinct VIVID character archetypes (`Neutral Operative`, `Warm Mercenary`, `Cool Specialist`, `Heavy Bruiser`, `Tactical Recon`, `Grey Veteran`).

3. **Persistent 3D Severed Limbs & Gibs + Exact Inclined Hitboxes:**
   - Clean dismemberments now spawn `SeveredLimbPiece` rendered directly from the enemy's actual VIVID `render::Model` node subtree (retaining clothing, skin, face, and properly scaled hair on detached heads) via shared `VividModelBundle` ownership, complete with bloody flesh + bone-tip cut caps, cover/wall bounce physics, 3D impact sounds, and expanding floor blood pools.
   - Overkill gibs render 3 asymmetric chunky meat-and-bone meshes instead of tiny uniform spheres; pieces persist on the floor until explicitly cleared.
   - Incoming rays and blasts transform through `inverseBodyFrameMatrix()` into local anatomy coordinates before calling `AnatomyHitResolver::resolveRayHits` / `resolveBlastHits`, giving 1:1 hitbox alignment even while enemies stagger, crawl, or lie dead on the floor. Added live 3D hitbox wireframe toggle (`H`).

4. **Soldier-of-Fortune Industrial Tactical Yard (`demos/anatomy-fps-spas/SofArenaLevel.h`):**
   - Built on native AIVERSE subsystems: `RuntimeBuildingGenerator` + `runtimeTexturedBuildingModel` (`industrial-steel` and `modern` PBR facades), `TerraWeaveArbor` (`makeArborModel` + `botanicalTreePresets` oak/pine/birch with procedural bark and alpha-cutout foliage), `Prisma` + `PhysicalSkySettings` (3 selectable sky/lighting presets: Daylight Yard, Golden Dusk, Night Floodlights), floodlight `PointLight`s, textured asphalt yard, shipping containers, concrete jersey barriers, military crates, steel barrels, and solid ray/body/fragment AABB collisions.

5. **Procedural 3D Audio (`demos/anatomy-fps-spas/SpasAudioSystem.h`):**
   - Linked `aiverse_audio` (`aiverse::audio::AudioEngine`, miniaudio/WASAPI) with self-contained 44.1 kHz in-memory PCM synthesis for buckshot, slug, SPAS-12 pump rack, shell reload, dry fire, flesh/armor impacts, bone fractures, dismemberment, gib bursts, 3D severed-limb ground thuds, ricochets, grenade blasts, and footsteps.

6. **Single-Enemy Spawn & On-Screen Control Menu + Library/Preset Fixes:**
   - Demo now spawns 1 VIVID enemy by default with a compact right-side Demo Control Menu (`+ Spawn 1 Enemy (F5)`, `Reset to 1 (F6)`, `Clear Pieces & Blood (F7)`, SoF/FLESH toggle, VIVID archetype selector, AI behavior Stand/Patrol/Advance, Infinite Ammo, Hitboxes `H`, Slow-Mo `T`, Frag Grenade `G`, Sky & Light, Volume/Mute, and collapsible 14-zone integrity inspector).
   - Aligned `examples/libraries/mechanics/anatomy/humanoid_flesh.json` to 14 zones (`spine_01`, `hand_l`, `hand_r` added to match `humanoid_sof.json` and VIVID joints).
   - Removed fragile internal `detail::pointCoreSq` dependency in `libraries/include/aiverselib/mechanics/anatomy/AnatomyGeometry.h`.

## Verified Evidence (Windows x64 MSVC 19.51)

- **Build trees (0 errors, 0 warnings in `anatomy/` and `demos/anatomy-fps-spas/`):**
  - `$BUILD_ROOT/root-msvc` Release: `aiverse_anatomy_damage_tests`, `aiverse_anatomy_example`, `aiverse_ecs_cross_genre_anatomy_test`, `aiverse_demo_anatomy_fps_spas` — **PASS**
  - `$BUILD_ROOT/standalone` Release (`/W4 /WX`): `aiverse_anatomy_damage_tests`, `aiverse_anatomy_example` — **PASS**
  - `$BUILD_ROOT/standalone-portable-mul` Debug (`-DAIVERSE_FORCE_PORTABLE_MUL=1`): `aiverse_anatomy_damage_tests`, `aiverse_anatomy_example` — **PASS**
- **Bit-identical determinism hashes (Release vs Debug `-DAIVERSE_FORCE_PORTABLE_MUL=1`):**
  - `anatomy_tests golden_hash=4687937066034402219`
  - `[SoF] hash=6953300818127879270`
  - `[FLESH] fractures=1 severed_children=3 fatal=1 hash=7863772845122544070`
  - `[Mech] hash=11870731563531158407`
- **Direct standalone demo GPU smoke (launched from build output dir with NO `--presets`):**
  - `[anatomy-fps-spas] smoke PASS: enemies=2 hits=8 severCount=2 persistentPieces=2 bloodPools=3 externalPresets=1` (`exit 0`)
  - Isolated `.exe`-only fallback test (zero external files): `smoke PASS ... externalPresets=0` (`exit 0`)
  - Visual 1280x720 captures verified: starting yard + 1 VIVID enemy + menu, and settled gore frame showing decapitated body, persistent severed VIVID head with hair, detached arm, bone stumps, and asphalt blood pools.
- **Repository audits (`docs/evidence/anatomy-damage-stage6-repo-audits.json`):**
  - `tools/libraries/catalog.py check` (164 OK), `tools/skills/catalog.py check` (315 OK), `tests/skills/catalog_test.py` (PASS), `tools/skills/audit.py --strict --skills aiverse-anatomy-damage` (0 errors/0 warnings), `tools/layers/check_layers.py` (`layers: OK`), `tools/readme/check.py` (9 files, 0 problems).

## Not Run / Remaining Before `main`

- **NOT RUN** on this Windows host: Mac merged-tree quick gate (`./run-tests.sh --quick`), GCC/Clang builds, ASan/UBSan, `tests/libraries/run.py` / `native_consumer.py`, multi-entity performance benchmark, and website/web-demo publishing captures.
- **Next step:** Live interactive playtest by the user on Windows desktop, followed by any requested tuning and the mandatory Mac quick gate before squashing into `main`.
