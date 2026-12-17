# Stage 13 Handoff — Schism Mesh-Fracture Library, SPATIUM Broadphase, SurfaceLocomotion Hooks & 5-Weapon Multi-Archetype Range (`anatomy-damage`)

- **Branch:** `feature/anatomy-damage-dec05` (synced with `origin/main` `5050a77e6`; pre-sync backup `backup/anatomy-damage-pre-sync-41aa23c23` at `41aa23c23`)
- **Origin/Main Sync Merge SHA:** `93103cd259a30e193d97e5efd48761869c4d139c`
- **Stage 13 Code / Tests / Skills / Docs Commit SHA:** `675c3e7f417f1a838fdc73efcd51b3469e5de329`
- **Runtime, Benchmark & Vulkan Smoke Evidence Commit SHA:** `28bd22b3f62be7fa5b3a98fef6bb9a87990fa790` (`docs/evidence/anatomy-damage-stage13-msvc-runtime.json`)
- **Repository Audits Evidence Commit SHA:** `d13234c770a8622b6aec96ba6d61000cd0d95ab5` (`docs/evidence/anatomy-damage-stage13-repo-audits.json`)

## Scope Completed in Stage 13 (Schism)

1. **Engine-agnostic runtime mesh fracture library (`AIVERSE::lib_mesh_fracture`, zero `engine/render` dependency):**
   - Added `engine/geometry/fracture/`: `MeshFractureTypes.h`, `MeshConnectivity.h`, `MeshCapTriangulator.h`, `MeshPlaneSlicer.h`, `ShardProperties.h`, `VoronoiFracture.h`, `MeshFracture.h`.
   - Reuses SPATIUM (`AIVERSE::lib_spatial`: `FloatBoxHierarchy.h`, `Tetrahedralization.h`, `Delaunay2.h`, `ConvexHull3.h`, `ConvexDecomposition.h`, `OrientedBox.h`) for exact plane slicing with edge-split caching, closed-loop interior cap triangulation (with holes), union-find island splitting, 2D radial spiderweb glass shatter, 3D volumetric Voronoi fracturing, and shard mass/inertia/OBB/convex-hull calculation.
   - Registered `mesh-fracture` in `libraries/catalog.json` (167 entries), `skills/core/aiverse-mesh-fracture/SKILL.md` + `tools/skills/catalog.py` alias in `skills/catalog.json` (318 skills), `docs/agents/feature-policy.json`, and `tests/libraries/mesh_fracture_tests.cpp` (`library_mesh_fracture`).

2. **Anatomy core decomposition, SPATIUM index, 6-DOF OBB raycasts & Spider preset (`AIVERSE::lib_anatomy_damage`):**
   - Split `AnatomyPipeline.h` into `AnatomyContext.h`, `AnatomyPasses.h`, `AnatomyRepair.h`, and thin umbrella `AnatomyPipeline.h`.
   - Added `AnatomySpatialIndex.h` (per-tick derived SPATIUM `Bvh<3, uint64_t>` zone broadphase with exact brute-force parity).
   - Added optional 6-DOF `AnatomyOrientedBoxBasis` to `AnatomyHitResolver` (`AnatomyGeometry.h`), deterministic Q47.16 `Fixed` `cutOrigin`/`cutNormal`/`fractureSeed`/`fractureStyle`/`capSurfaceTag` fields on fracture/sever events, `supportRole` tags on `examples/libraries/mechanics/anatomy/combat_mech.json`, and new 8-legged `examples/libraries/mechanics/anatomy/spider_arachnid.json` (`crawlThresholdMilli: 500`).
   - Preserved exact v1 `golden_hash=4687937066034402219` and pinned v2 `v2_golden_hash=993920601994720978`.

3. **Backward-compatible `SurfaceLocomotion` extensions (`engine/render/SurfaceLocomotion.{h,cpp}`, `tests/animation/climbing.inc`):**
   - Added optional per-leg `"enabledParameter"` (scalar `<= 0` cleanly disables leg stance/swing/IK/support count) and pre-IK `"clearanceScaleParameter"` + `"bodyTiltParameter"` for asymmetric body sag/tilt while keeping surviving feet locked.
   - Added 8-legged disabled-leg + sag/tilt + support-loss regression cases to `tests/animation/climbing.inc` (`aiverse_animation_tests`: `2449 passed`).

4. **Modular 4-bay / 5-weapon Schism showcase demo (`demos/anatomy-fps-spas/`):**
   - Split oversized demo files cleanly into `IRangeTarget.h`, `DemoSceneState.h`, `SpasArmoryTypes.h`, `WeaponMeshFactory.h`, `SpasArmoryController.h`, `ProceduralPbrTextureUtil.h`, `SchismMaterialBank.h`, `OrganicGoreMeshes.h`, `ArchetypeRigBuilders.h`, `FractureMeshAdapter.h`, `SchismPhysicsWorld.h`, `ArticulatedRagdoll.h`, `SpiderLocomotionAdapter.h`, `MechPoseController.h`, `ActorHitboxSync.h`, `CombatMechActor.h`, `SpiderArachnidActor.h`, `DestructiblePropActor.h`, `RangeTargetSpawner.h`, `DemoSceneRenderer.h`, and `SpasSmokeRunner.h`.
   - Upgraded Armory to 5 `InputFlow`-bound PBR viewmodels (`[1]` 5.56 Carbine, `[2]` SPAS-12 Buckshot, `[3]` SPAS-12 Slug, `[4]` M67 Frag Grenade, `[5]` Schism Plasma Plane-Cutter with `Q`/`E` cut-plane roll) and 4-bay showcase range housing Humanoid VIVID, Combat Mech, 8-Legged Spider (`SurfaceLocomotion` + Box3D rollover), Tempered Glass Pane (radial Voronoi shatter), and Concrete Wall (45-deg plane cut with watertight cap).
   - Replaced Stage 12 guessed GPU retirement (`frameCounter + 4`) with engine-canonical `AsyncResourceRetirementQueue` / `GpuResourceRetirement`, eliminated duplicate gore textures via `SchismMaterialBank` (`borrowedTexture=true`), batched static arena geometry (`kDrawStatic` + `persistentId`), fixed `VividEnemyPose` severed-thigh skyward pitch, fixed off-origin packed-shard frustum culling, kept `StandTarget` yaw fixed for rear exit-wound inspection, and darkened venous `BloodPool` albedo/roughness.

## Verified Test, Benchmark, Visual & Audit Evidence

- **Standalone Release (`$BUILD_ROOT/standalone`, MSVC `/W4 /WX`) & Standalone Debug (`$BUILD_ROOT/standalone-portable-mul`, `-DAIVERSE_FORCE_PORTABLE_MUL=1`):**
  - `library_mesh_fracture`, `library_anatomy_damage`, `library_anatomy_example` — **3/3 PASS** in both configs with bit-identical hashes (`glass=14331296498155710334`, `wall3d=2788727662083777602`, `golden_hash=4687937066034402219`, `v2_golden_hash=993920601994720978`, `bench checksum=2310924867478234056`, `SoF=6953300818127879270`, `FLESH=7863772845122544070`, `Mech=11870731563531158407`).
- **Root MSVC Release (`$BUILD_ROOT/root-msvc`):**
  - `aiverse_mesh_fracture_tests` (**PASS**): `plane_cut_5120tri_median_ms=0.7534` (budget `<= 3.0 ms`), `voronoi16_1536tri_median_ms=12.3125` (budget `<= 15.0 ms`).
  - `aiverse_anatomy_damage_tests` (**PASS**): 256-body x 100-tick benchmark `median_ms_per_tick=1.2777` (budget `<= 2.0 ms/tick`), `checksum=2310924867478234056`.
  - `aiverse_anatomy_example`, `aiverse_ecs_cross_genre_anatomy_test` (32+ mixed entities, 100 ticks, mid-tick serialize/deserialize, COW rollback), `aiverse_animation_tests` (`2449 passed`, `Eight leg ceiling error 0.000 supports 6`) — **ALL PASS**.
- **Hard-asserted Vulkan GPU smoke scenarios (`AIVERSE_EXIT_AFTER_FRAMES=120`, 8/8 PASS, visually pixel-verified at 1280x720):**
  - `armory-weapons`: `hits=10 wounds=10 realWeapon=1 postWarmupMedianMs=0.51`
  - `humanoid-wounds-front-back`: `hits=3 wounds=6 splatters=1 postWarmupMedianMs=0.63` (rear exit wounds confirmed)
  - `cavity`: `hits=2 wounds=4 persistentPieces=0 ragdoll=1 postWarmupMedianMs=0.61`
  - `humanoid-dismember-ragdoll`: `severCount=1 persistentPieces=1 bloodPools=2 ragdoll=1 postWarmupMedianMs=0.51 p95=0.76`
  - `mech-dismember`: `hits=5 severCount=2 persistentPieces=12 splatters=7 ragdoll=1 postWarmupMedianMs=0.39 p95=0.60`
  - `spider-locomotion`: `hits=5 severCount=5 persistentPieces=5 splatters=19 ragdoll=1 postWarmupMedianMs=0.36 p95=0.53`
  - `prop-mesh-split`: `props=2 hits=2 propShards=11 persistentPieces=10 postWarmupMedianMs=0.38 p95=0.65` (radial glass shatter + 45-deg concrete wall slice + solid cap confirmed)
  - `default` (`--smoke-settle`): `targets=2 hits=3 wounds=4 severCount=1 ragdoll=1 postWarmupMedianMs=0.55 p95=0.78`
- **Repository audits (`docs/evidence/anatomy-damage-stage13-repo-audits.json`):**
  - `libraries/catalog.py check` (`167`), `skills/catalog.py check` (`318`), `tests/skills/catalog_test.py`, `tools/skills/audit.py --strict --skills aiverse-anatomy-damage,aiverse-mesh-fracture` (`0 errors / 0 warnings`), `tools/readme/check.py` (`9 READMEs, 0 problems`) — **ALL PASS**.
  - `tools/layers/check_layers.py`: **0 new violations from our changes**; 1 pre-existing violation inherited verbatim from `origin/main` (`5050a77e6`, SPATIUM Stage 45): `engine/spatial/GpuConvexQuery.h -> libraries/include/aiverselib/algorithms/GeometryEPA.h`. Left untouched outside feature scope.

## Honest Platform / Remaining Gate Status (NOT RUN on Windows host)

- `performance`: **PASS** (recorded via `tools/agents/evidence.py` at `675c3e7f417f1a838fdc73efcd51b3469e5de329`).
- `platforms`: Mac merged-tree quick gate (`./run-tests.sh --quick`), GCC, Clang, ASan and UBSan remain `not_run`.
- `publishing`: Site visual captures and web demo publication remain `not_run`.
- Inherited `origin/main` `feature_policy.py` note: 11 pre-existing unrelated repo-wide policy errors on `origin/main` (`5050a77e6`) remain outside our feature scope.

## Next Step

Run the mandatory merged-tree Mac quick gate (`./run-tests.sh --quick`) + GCC/Clang/ASan/UBSan verification, complete publishing captures/web demo gate, prune superseded historical Stages 1–11 reports from `manifest.test_reports` (keeping evidence files archived for handoffs) so `check_feature.py --ready` passes cleanly, and integrate `feature/anatomy-damage-dec05` into `main` via a single `git merge --squash` commit.
