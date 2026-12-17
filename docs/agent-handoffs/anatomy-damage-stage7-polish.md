# Agent Handoff — `anatomy-damage` Stage 7 (Escape/Menu Fix, HDR PhysicalSky, Back-Fall Leg Loss, FLESH Armor/Bones & Shootable Floor Gore)

- **Branch:** `feature/anatomy-damage-dec05`
- **Stage 7 Code Commit SHA:** `00e688cdb6e18b84911bb3ada933b8d0c58ac8cb`
- **Stage 7 Runtime Evidence Commit SHA:** `b95cc001bfa6e2dd605f0439c6ab17e3aa220dbd` (`docs/evidence/anatomy-damage-stage7-msvc-runtime.json`)
- **Stage 7 Repo Audits Evidence:** `docs/evidence/anatomy-damage-stage7-repo-audits.json`

## Summary of Stage 7 Fixes & Polish

1. **Escape / Menu Re-entry Bug Fixed (`demos/anatomy-fps-spas/SpasInputController.h`, `demos/anatomy-fps-spas/main.cpp`):**
   - Root cause fixed: entering FPS mode by clicking the 3D viewport left Dear ImGui with `io.MouseDown[0] == true` because `MouseUp` arrived after `gameplayActive_` became `true` and was skipped; after pressing `Esc`, ImGui treated menu hovers as a background drag (`WantCaptureMouse == false`), so clicking menu buttons leaked to `engage_viewport` and immediately re-locked FPS mode.
   - `setGameplayMode(bool)` now releases mouse buttons in ImGui on every mode transition, `MouseUp` is forwarded even during FPS mode so no button state is ever orphaned, `Key::Escape` always passes through `SpasInputController` regardless of ImGui keyboard capture while ignoring OS key-repeat events, `swallowNextEngageFrame_` blocks stale click re-locks, and pointer events inside the menu rect or open popups are always captured by UI.

2. **Real HDR `PhysicalSky` Skybox Enabled (`demos/anatomy-fps-spas/main.cpp`, `demos/anatomy-fps-spas/SofArenaLevel.h`):**
   - Root cause fixed: `Prisma` was initialized with `PrismaQuality::Medium` and default `HdrMode::Auto`, for which `hdrAtQuality()` returns `false`, skipping `PhysicalSky` and showing flat blue clear color.
   - `main.cpp` now configures `PrismaQuality::High` + `PrismaSettings{enabled=true, hdr=HdrMode::On}`; `SofArenaLevel.h` tunes Daylight Yard, Golden Dusk, and Night Floodlights (`clouds`, `godRays`, `stars`, `moon`). Verified live via `prisma_.stats().physicalSkyEncoded == 1` (`skyEncoded=1`) and 1280x720 GPU captures showing volumetric clouds and atmospheric scattering.

3. **Leg-Loss Hop & Collapse Flat Onto Back (`demos/anatomy-fps-spas/VividEnemyActor.h`):**
   - Replaced the previous awkward 61-degree forward crouch/spin behavior with `EnemyFallState` (`Standing -> HoppingGrabStump -> FallenOnBack`).
   - Losing either leg (`thigh_l`, `calf_l`, `thigh_r`, `calf_r`) triggers a `0.55 s` one-leg hop/stumble with arms procedurally reaching down toward the severed stump, followed by collapsing flat onto the enemy's back (`pitchAngle = -1.52 rad`, `offsetY = 0.15 m`) with yaw locked so fallen enemies never spin toward the player.

4. **Clear Visual & Gameplay Distinction Between `SoF` and `FLESH` + Protruding Bones (`demos/anatomy-fps-spas/VividEnemyActor.h`, `demos/anatomy-fps-spas/main.cpp`):**
   - Added a destructible dark tactical ballistic chest vest (`armorVestMesh_`) rendered while FLESH `spine_03` `Armor` layer is intact; shattering it blasts 5 flying ceramic/Kevlar armor shards (`pieceKind == 2`) with sparks and armor-hit audio.
   - Added exposed bloody chest cavity + protruding white ribs (`exposedRibsMesh_`) when FLESH chest armor/flesh are stripped or fractured, open-fracture protruding white bone shards on living fractured limbs, and prominent bone shafts on every severed joint and detached limb.
   - Added inline SoF vs FLESH mode explanations under the radio buttons and live exposed-layer tags (`[ARMOR]`, `[SKIN]`, `[FLESH]`, `[BONE]`, `[ORGAN]`) in the Zone Integrity Inspector.

5. **Shootable Floor Gore, More Chunks & Organic Blood Pools (`demos/anatomy-fps-spas/main.cpp`, `demos/anatomy-fps-spas/VividEnemyActor.h`):**
   - Shooting detached VIVID limbs lying on the floor (`pieceKind == 0`) shreds them into 5 chunky meat+protruding-bone gib pieces with blood bursts, expanding pools, and 3D `gib_splat` audio; shooting gib chunks or armor shards kicks them across the yard; frag grenades also shred/launch floor gore within `4.5 m`.
   - Clean limb severs now also burst 4 extra meat+bone chunks from the tear seam (piece budget raised to `260`); blood pools now use a darker organic 5-lobe splatter mesh (`{0.16, 0.005, 0.006}`) clamped to `0.18..0.56 m`.

6. **Tree-Building Clearance & Botanical Foliage (`demos/anatomy-fps-spas/SofArenaLevel.h`, `demos/anatomy-fps-spas/VividEnemyActor.h`):**
   - Shifted surrounding buildings outward and repositioned all 8 `TerraWeaveArbor` trees with `>= 4.5 m` clearance from building walls/windows; replaced blob leaf cutouts with botanical twig + pointed leaf/needle alpha textures.
   - Grounded VIVID procedural face DNA proportions (`eyeScale`, `cheekFullness`, `browHeight`, `irisRadius`, `pupil`).

## Verified Evidence (Windows x64 MSVC 19.51)

- **Build:** `$BUILD_ROOT/root-msvc` Release `aiverse_demo_anatomy_fps_spas` — **PASS** (0 errors; stages `presets/`, `styles/`, `ui.ttf` beside `.exe`).
- **Runtime evidence (`docs/evidence/anatomy-damage-stage7-msvc-runtime.json`, SHA `00e688cdb6e18b84911bb3ada933b8d0c58ac8cb`):**
  - `aiverse_anatomy_damage_tests`: `golden_hash=4687937066034402219`, `ALL PASSED`
  - `aiverse_anatomy_example`: `[SoF] hash=6953300818127879270`, `[FLESH] hash=7863772845122544070`, `[Mech] hash=11870731563531158407`
  - `aiverse_ecs_cross_genre_anatomy_test`: `ALL PASSED`
  - `aiverse_demo_anatomy_fps_spas.exe --smoke` (direct from build output dir, no `--presets`): `enemies=2 hits=5 severCount=2 floorHits=2 persistentPieces=14 bloodPools=3 skyEncoded=1 externalPresets=1` (`exit 0`)
  - `aiverse_demo_anatomy_fps_spas.exe --smoke-settle`: `enemies=2 hits=5 severCount=2 floorHits=4 persistentPieces=18 bloodPools=23 skyEncoded=1 externalPresets=1` (`exit 0`)
  - Isolated `.exe`-only fallback smoke (zero external files): `smoke PASS ... skyEncoded=1 externalPresets=0` (`exit 0`)
  - Visual 1280x720 GPU captures verified: Daylight `PhysicalSky` clouds + building-clear trees + free-cursor menu, and settled gore frame showing Enemy #1 fallen backward onto back with white stump bone, 18 meat+bone floor pieces, dark multi-lobe blood pools, floor-limb shredding summary, and Enemy #2 wearing FLESH chest armor vest.
- **Repository audits (`docs/evidence/anatomy-damage-stage7-repo-audits.json`):**
  - All 6 audits passed (`libraries/catalog.py check` 164 OK, `skills/catalog.py check` 315 OK, `catalog_test.py` PASS, `skills/audit.py --strict` 0 errors/0 warnings, `check_layers.py` OK, `readme/check.py` 9 files 0 problems).

## Not Run / Remaining Before `main`

- **NOT RUN** on this Windows host: Mac merged-tree quick gate (`./run-tests.sh --quick`), GCC/Clang builds, ASan/UBSan, `tests/libraries/run.py` / `native_consumer.py`, multi-entity performance benchmark, and site/web-demo publishing captures.
- **Next step:** Interactive Windows playtest of Stage 7 fixes, followed by the mandatory Mac merged-tree quick gate before squashing into `main`.
