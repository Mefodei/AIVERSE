# Agent Handoff — `anatomy-damage` Stage 10 (PBR SPAS-12 GLB, CMU BVH Mocap & Character-Matched PBR Gore)

- **Branch:** `feature/anatomy-damage-dec05`
- **Stage 10 Code Commit SHA:** `097e724945d07e00133d57563ad4520964992c65`
- **Stage 10 Runtime Evidence Commit SHA:** `26ad08dfd2745c5c456896523a70297bc1fc5a78` (`docs/evidence/anatomy-damage-stage10-msvc-runtime.json`)

## Summary of Stage 10 Changes

1. **External PBR SPAS-12 Viewmodel Loader (`demos/anatomy-fps-spas/SpasWeaponView.h`, `demos/anatomy-fps-spas/main.cpp`):**
   - Added automatic discovery and loading of an external glTF/GLB shotgun (`models/spas12.glb` beside the executable or `--weapon-model <path>`) via `render::loadModel` + `render::uploadModel`.
   - Automatically normalizes weapon length (`0.88 m`), detects the narrower barrel tip vs. stock/grip end to align barrel forward along `-Z`, positions muzzle flash & dynamic muzzle `PointLight` directly at the measured barrel tip, and animates recoil kickback, reload dip, and pump-rack roll/kick.
   - Keeps the procedural SPAS-12 mesh + sliding pump as a zero-dependency fallback when no external weapon `.glb` is staged next to the executable (third-party `.glb` assets stay outside git in `$BUILD_ROOT`).

2. **Real CMU Motion Capture BVH Locomotion & 20-Bone Articulated Trauma (`demos/anatomy-fps-spas/VividEnemyActor.h`):**
   - Added `VividMocapLibrary` loading optional MotionBuilder BVH clips from `mocap/` next to the executable (or `--mocap-dir <dir>`), retargeted per cached `VividModelBundle` via `vivid::humanMocapWalk`.
   - Synchronizes yard locomotion speed to `mocap.speed * modelScale`, strips linear root forward drift while preserving pelvis bob/sway/surge, and applies `render::BvhWalkStanceLock` two-bone IK foot locking on curves and turns.
   - Added `applyModelSpaceJointDelta` across all 20 humanoid rig bones (`pelvis`, `spine_01..03`, `neck_01`, `head`, `clavicle/upperarm/lowerarm`, `thigh/calf/foot`) for directional hit-stagger flinch, articulated 0.70 s one-leg hop & stump-clutching reaction, gravity-eased back collapse with writhing/bent knees while alive, and natural limp splayed death poses.

3. **Character-Matched Textured Sub-Chunks & Sculpted Organic PBR Gore (`demos/anatomy-fps-spas/GoreAssetBuilder.h`, `demos/anatomy-fps-spas/VividEnemyActor.h`, `demos/anatomy-fps-spas/main.cpp`):**
   - Extended `sliceSkinnedModelByAnatomyZone` to split every anatomy zone (`1..14`) into 3 spatial sub-chunk nodes (`anatomy_sub_<zone>_<0..2>`) sharing the actor's exact vertices, skinning, clothing, and skin textures while remaining masked out (`subChunkNodeFlags`) on intact living bodies.
   - Shredding a whole severed limb (`pieceKind == 0`) on the floor with buckshot/slug/grenade or gibbing a torso/limb (`frag.isGib`) spawns up to 3 character-matched textured sub-chunks (`pieceKind == 3`) recentered accurately at their own 3D geometry centroids, paired with sculpted PBR meat+bone chunks.
   - Added `GoreAssetBuilder.h` generating procedural 256x256 PBR textures (albedo + tangent-space normal + metallicRoughness) and noise-sculpted organic `render::Model` assets: 3 torn-muscle + snapped-bone gib variants, organic torn-flesh stump collar, jagged marrow-cored snapped bone shaft, curved 8-rib exposed chest cavity, and ragged alpha-masked venous crimson blood splatter pools (replacing untextured box/sphere/cylinder gore primitives).
   - Slimmed the FLESH tactical chest armor vest mesh to fit closely against `VividActors` torso proportions and documented the new asset flags in `demos/anatomy-fps-spas/README.md`.

## Verified Evidence (Windows x64 MSVC 19.51)

- **Build:** `$BUILD_ROOT/root-msvc` Release (`aiverse_demo_anatomy_fps_spas`, `aiverse_anatomy_damage_tests`, `aiverse_anatomy_example`, `aiverse_ecs_cross_genre_anatomy_test`) — **PASS** (0 errors).
- **Runtime evidence (`docs/evidence/anatomy-damage-stage10-msvc-runtime.json`, SHA `097e724945d07e00133d57563ad4520964992c65`):**
  - `aiverse_anatomy_damage_tests` (root Release, standalone Release `/W4 /WX`, standalone Debug `-DAIVERSE_FORCE_PORTABLE_MUL=1`): `golden_hash=4687937066034402219`, `ALL PASSED`.
  - `aiverse_anatomy_example`: `[SoF] hash=6953300818127879270`, `[FLESH] hash=7863772845122544070`, `[Mech] hash=11870731563531158407`.
  - `aiverse_ecs_cross_genre_anatomy_test`: `ALL PASSED`.
  - `aiverse_demo_anatomy_fps_spas.exe --smoke-settle` (with external `VividActors/`, `models/spas12.glb`, and `mocap/*.bvh` staged beside `.exe` in `$BUILD_ROOT`): `enemies=2 hits=8 severCount=2 floorHits=3 persistentPieces=18 texturedChunks=6 bloodPools=24 skyEncoded=1 realVivid=1 realWeapon=1 realMocap=1 externalPresets=1` (`exit 0`).
  - Isolated `.exe`-only fallback smoke (zero external files/folders): `smoke PASS: enemies=2 hits=11 severCount=3 floorHits=4 persistentPieces=20 texturedChunks=0 bloodPools=5 skyEncoded=1 realVivid=0 realWeapon=0 realMocap=0 externalPresets=0` (`exit 0`).
  - Visual 1280x720 Vulkan GPU captures inspected: startup view with PBR SPAS-12 GLB + `VividActors` + `PhysicalSky`, live CMU BVH patrol stride (`--behavior patrol`), and combat/shredding frame showing one-leg hop agony pose, shredded character-matched denim/boot sub-chunks, sculpted PBR meat & snapped bones, dark ragged crimson blood splatter pools, and slim FLESH plate carrier vest.
- **Repository audits:** All 6 Python audits (`tools/libraries/catalog.py check`, `tools/skills/catalog.py check`, `tests/skills/catalog_test.py`, `tools/skills/audit.py --strict --skills aiverse-anatomy-damage`, `tools/layers/check_layers.py`, `tools/readme/check.py`), `check_feature.py`, `audit_compliance.py --base main --allow-partial`, and case-sensitive local-path privacy scan **PASSED (0 errors / 0 leaks)**.

## Not Run / Remaining Before `main`

- **NOT RUN** on this Windows host: Mac merged-tree quick gate (`./run-tests.sh --quick`), GCC/Clang builds, ASan/UBSan, multi-entity performance benchmark, and site/web-demo publishing captures.
- **Next step:** Interactive Windows playtest with SPAS-12 PBR, CMU BVH mocap, and character-matched PBR gore, followed by the mandatory Mac merged-tree quick gate before squashing into `main`.
