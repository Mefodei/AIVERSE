# Agent Handoff — `anatomy-damage` Stage 9 (Real Rigged `VividActors` Integration & 14-Zone Skinned Dismemberment)

- **Branch:** `feature/anatomy-damage-dec05`
- **Stage 9 Code Commit SHA:** `5573f452c9eb2116db27a79eb2c6ec3d721e3ae0`
- **Stage 9 Runtime Evidence Commit SHA:** `2b3a9200aeeff44c97cfb35a4a1282d92805c4d1` (`docs/evidence/anatomy-damage-stage9-msvc-runtime.json`)

## Summary of Stage 9 Changes

1. **Automatic Real `VividActors` (CC0) & Custom glTF/GLB Loader (`demos/anatomy-fps-spas/VividEnemyActor.h`, `demos/anatomy-fps-spas/main.cpp`, `CMakeLists.txt`):**
   - Linked `AIVERSE::vivid_render` (`MorphBinding`) into `aiverse_demo_anatomy_fps_spas`.
   - Added automatic discovery of an external `VividActors/` directory beside the executable (or via `--vivid-actors <dir>` / `--vivid-actor <file.gltf|.glb>`), generated outside the git repository via `tools/vivid-dna-import/build_head_library.py --actors` (no third-party binaries or assets are committed into the repository).
   - Added GPU bundle caching (`bundleCache_`) across 6 distinct realistic archetypes (`Luca`, `Omar`, `Kofi`, `Mateo`, `Iris`, `Ama`) so spawning multiple enemies or detaching limbs shares immutable GPU textures/buffers with zero extra VRAM cost.
   - Runs AIVERSE Studio's canonical VIVID portrait pipeline on loaded `VividActors`: `vivid::addHumanHairFringes`, `vivid::applyHumanFaceShape` (`VIVID_ID_<name>` identity targets + canonical eye UVs/cornea), `vivid::applyHumanAppearance` (Skin SSS, layered Eye optics, Hair/Brows/Lashes/Teeth/Cloth), `vivid::syncHumanHairFringes(..., FittedQuarterAtlas)`, and `vivid::MorphBinding::compile` over `namedMorphRoutes` for live 31-channel ARKit facial blinks and pain expressions.
   - Retains clean automatic fallback to procedural `vivid::generateHumanFigure` whenever `VividActors/` is absent.

2. **14-Zone Skinned Mesh Slicing for Zero-Stretch Dismemberment (`sliceSkinnedModelByAnatomyZone`):**
   - Splits skinned `VividBody` triangles at load time by dominant skin-weight anatomy zone (`1..14`, mapping MakeHuman/UE5/Mixamo bone names) into 14 per-zone skinned sub-meshes sharing the exact same vertex buffer, skin palettes, textures, and materials, while keeping `Portrait` (`VividHead` + morph targets) intact as `head` (`id=4`).
   - Live bodies hide severed/gibbed zones cleanly in both color and shadow passes via `ModelDraw::nodeMask` with **zero stretched triangles**.
   - Detached 3D `SeveredLimbPiece` instances keep recentered skin joint matrices (`recenter * facePose_[i]`), `piece.nodeMask` selecting only the detached zones, and `piece.frozenPose` (preserving facial morphs on decapitated heads) so realistic textured arms, legs, and heads fly across the yard and remain shootable on the asphalt.

## Verified Evidence (Windows x64 MSVC 19.51)

- **Build:** `$BUILD_ROOT/root-msvc` Release `aiverse_demo_anatomy_fps_spas` (with `AIVERSE::vivid_render`) — **PASS** (0 errors).
- **Runtime evidence (`docs/evidence/anatomy-damage-stage9-msvc-runtime.json`, SHA `5573f452c9eb2116db27a79eb2c6ec3d721e3ae0`):**
  - `aiverse_anatomy_damage_tests`: `golden_hash=4687937066034402219`, `ALL PASSED`.
  - `aiverse_anatomy_example`: `[SoF] hash=6953300818127879270`, `[FLESH] hash=7863772845122544070`, `[Mech] hash=11870731563531158407`.
  - `aiverse_ecs_cross_genre_anatomy_test`: `ALL PASSED`.
  - `aiverse_demo_anatomy_fps_spas.exe --smoke-settle` (with external `VividActors` pack beside `.exe` in `$BUILD_ROOT`): `enemies=2 hits=5 severCount=2 floorHits=3 persistentPieces=18 bloodPools=21 skyEncoded=1 realVivid=1 externalPresets=1` (`exit 0`).
  - Isolated `.exe`-only fallback smoke (zero external files/folders): `smoke PASS ... skyEncoded=1 realVivid=0 externalPresets=0` (`exit 0`).
  - Visual 1280x720 GPU captures verified: realistic `VividActors` `Luca` standing under volumetric-cloud `PhysicalSky`, and settled combat frame showing cleanly severed left forearm + left calf with zero stretched triangles, enemy fallen backward onto back, 18 scattered meat+bone chunks, dark organic blood pools, and a second realistic `VividActors` enemy wearing the FLESH tactical chest armor vest.

## Not Run / Remaining Before `main`

- **NOT RUN** on this Windows host: Mac merged-tree quick gate (`./run-tests.sh --quick`), GCC/Clang builds, ASan/UBSan, multi-entity performance benchmark, and site/web-demo publishing captures.
- **Next step:** Interactive Windows playtest with real `VividActors`, followed by the mandatory Mac merged-tree quick gate before squashing into `main`.
