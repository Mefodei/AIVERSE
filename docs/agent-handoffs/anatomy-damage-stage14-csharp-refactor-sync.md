# Stage 14 Handoff — origin/main 4.1.0 Sync, C#-Readability Modular Refactor & Governance Cleanup (`anatomy-damage`)

- **Branch:** `feature/anatomy-damage-dec05`
- **Pre-sync backup branch:** `backup/anatomy-damage-pre-sync-56dd69697` at `56dd69697e042a2ab222a75ba8df8ff509fc7d07`
- **origin/main synced:** `2c4a54278b7a49aa726cc219b4499af3fb37e072` (+459 commits since `5050a77e6`)
- **Sync merge commit:** `92ee8d9638f590ce081a7ce8ff5f19dc1bb91f79` (`Merge origin/main (2c4a54278) into feature/anatomy-damage-dec05`)
- **Stage 14 code commit (tested SHA):** `d3f4d5eb830bec1e02b7cdcbbaf7892c8080885e`
- **Runtime / benchmark / Vulkan smoke evidence commit:** `1a0ee670192b7bbffb44cc450330f3b2368a0a41` (`docs/evidence/anatomy-damage-stage14-msvc-runtime.json`, recorded at `d3f4d5eb830b`)
- **Repository & governance audit evidence commit:** `197b822e7a09b1a365956674c5b32004c5a7bff2` (`docs/evidence/anatomy-damage-stage14-repo-audits.json`, recorded at `1a0ee670192b`; only evidence records differ from the code commit)

## 1. origin/main sync (merge `92ee8d963`)

- Upstream delta: release 4.0.0 shipped, next 4.1.0; new AGENTS.md rules (GPU twin for computational algorithms with optional fixed point, merged-to-main site update); new area docs `docs/agents/destruction.md` (SHATTER), `docs/agents/xr.md`, `docs/agents/liqua.md`, `docs/agents/using-aiverse.md`; new governance checks `tools/genre/check_engine_genre_free.py`, `tools/numeric/check_numeric_mode.py`, `tools/compute/check_twin_catalog.py`, `tools/layers/engine_tiers.json`. The inherited `engine/spatial/GpuConvexQuery.h -> libraries/` layer edge was fixed upstream.
- Resolved 13 additive conflicts: `CMakeLists.txt` (kept upstream `ecs_cross_host_*` / `library_puzzles` renames plus our anatomy / mesh-fracture targets), `docs/agents/feature-policy.json`, `docs/capability-status.json` (upstream `library_production_survival` rename plus our tests), `docs/devlog/systems.json` (upstream entries plus our in-progress entry), all 9 `README*.md` (now `333` skills / `166` libraries). Regenerated `skills/catalog.json`.
- Registered `engine/geometry` in the `simulation-core` tier of `tools/layers/engine_tiers.json` (it includes only `engine/spatial/*`).

## 2. Stage 14 refactor (code commit `d3f4d5eb830b`, behavior- and golden-hash-preserving)

Public APIs, include paths and umbrellas (`Anatomy.h`, `MeshFracture.h`) are unchanged.

| Area | Before → after (lines) | New headers | Max function length |
|---|---|---|---|
| `engine/geometry/fracture/` | 2857 → 3148 (6 modified + 2 new) | `MeshPolygon2D.h` (339), `MeshSliceHelpers.h` (246) | ≤ 58 (`capOpenPlaneBoundary` was 371) |
| `libraries/include/aiverselib/mechanics/anatomy/` | 3404 → 3494 (9 modified + 1 new) | `AnatomyDamagePolicy.h` (199) | ≤ 53 (`parseZone` was 104) |
| `demos/anatomy-fps-spas/` | 14,509 → 13,563 over the 46 touched files (23 modified, 20 new, 3 deleted) | 20 focused headers | per worker reports ≤ 55 (`fireBallisticWeapon` 424 → 18, `drawSpasDemoHud` 355 → 30, `renderFrame` 219 → 36, `step` 227 → 19, `applyAnatomyOutcome` 274 → 5 helpers) |

- Fracture: `MeshCapTriangulator.h` 726 → 513, `MeshPlaneSlicer.h` 597 → 393, `VoronoiFracture.h` 456 → 512 (`fractureMeshVoronoi` → `generateRadialGlassShards` / `generateVoronoi3DShards` / `finalizeShardOutputs`), `ShardProperties.h` 311 → 347 (`computeShardMassProps` split), `MeshConnectivity.h` 280 → 306, `MeshFractureTypes.h` 487 → 492.
- Anatomy: `AnatomyPasses.h` 616 → 474 (+ `AnatomyDamagePolicy.h`), `AnatomyData.h` 474 → 478, `AnatomyBuilder.h` 496 → 521, `AnatomyPipeline.h` 146 → 164; `AnatomyGeometry.h`, `AnatomySpatialIndex.h`, `AnatomyWoundAndSupport.h` migrated from `Fixed::raw/fromRaw/kFracBits/kOne` to `Real` / `bits()` / `fromRatio`; one genre word each removed from `AnatomyEcs.h` and `AnatomyTypes.h`.
- Demo: deleted dead `VividRagdoll.h` (444), `GoreAssetBuilder.h` (32), `SpasWeaponView.h` (389). Largest splits: `VividEnemyActor.h` 1095 → 484 (+ `VividEnemyAiLocomotion.h` 364, `VividEnemyOutcomeHandler.h` 305), `SpasBallistics.h` 850 → 566 (+ `SpasProjectileSim.h` 319), `ArticulatedRagdoll.h` 806 → 399 (+ `RagdollArchetypeSpecs.h` 345, `RagdollBox3dHelpers.h` 136), `WeaponMeshFactory.h` 792 → 247 (+ `WeaponPbrMaterialUtil.h` 350), `SchismMaterialBank.h` 727 → 275 (+ `SchismProceduralTextures.h` 260, `SchismDomainTextures.h` 258), `SchismPhysicsWorld.h` 726 → 320 (+ `SchismPhysicsTypes.h` 194, `SchismShardPhysicsPool.h` 329), `VividActorLoader.h` 715 → 383 (+ `VividMeshSlicer.h` 361). Every demo header is ≤ 484 lines.
- Upstream 4.1.0 compile fixes in the demo: removed spurious `override` on `CombatMechActor::isToppling()` / `SpiderArachnidActor::isCollapsed()`, designated `ModelDraw` field assignment instead of positional init, and explicit `PipelineWarmForms` in `DemoSceneRenderer::warmStartupPipelines`.

## 3. Verified evidence (actually run)

- **Standalone Release** (`$BUILD_ROOT/standalone`, MSVC `/W4 /WX`) and **standalone Debug portable-mul** (`$BUILD_ROOT/standalone-portable-mul`, `-DAIVERSE_FORCE_PORTABLE_MUL=1`): `aiverse_mesh_fracture_tests`, `aiverse_anatomy_damage_tests`, `aiverse_anatomy_example` 3/3 PASS in both configurations with bit-identical hashes: `glass=14331296498155710334`, `wall3d=2788727662083777602`, `golden_hash=4687937066034402219`, `v2_golden_hash=993920601994720978`, bench `checksum=2310924867478234056`, `SoF=6953300818127879270`, `FLESH=7863772845122544070`, `Mech=11870731563531158407`.
- **Root MSVC Release** (`$BUILD_ROOT/root-msvc`): all 6 targets built; `aiverse_mesh_fracture_tests` (plane cut 0.758 ms, Voronoi16 11.51 ms), `aiverse_anatomy_damage_tests` (1.081 ms/tick), `aiverse_anatomy_example`, `aiverse_ecs_cross_genre_anatomy_test`, `aiverse_animation_tests` (2449 passed) — ALL PASS.
- **Vulkan GPU smoke** (`AIVERSE_GFX=vulkan`, `AIVERSE_EXIT_AFTER_FRAMES=120`, `AIVERSE_VK_CACHE_DIR=vk-cache` so the log records only a relative cache path): 8/8 PASS — `armory-weapons` (hits=10 wounds=10), `humanoid-wounds-front-back` (wounds=6 splatters=1), `cavity` (wounds=4 ragdoll=1), `humanoid-dismember-ragdoll` (severCount=1 bloodPools=2), `mech-dismember` (severCount=2 persistentPieces=12), `spider-locomotion` (severCount=5 splatters=19), `prop-mesh-split` (propShards=11 persistentPieces=10), `default --smoke-settle` (targets=2 severCount=1); steady-state CPU median 0.42–0.65 ms, p95 ≤ 1.07 ms.
- **Repository & governance audits** (all PASS): `libraries/catalog.py check` (166), `skills/catalog.py check` (333 skills, 25 intents), `tests/skills/catalog_test.py`, `tools/skills/audit.py --strict --skills aiverse-anatomy-damage,aiverse-mesh-fracture` (0/0), `tools/readme/check.py` (9 READMEs, 0 problems), `tools/layers/check_layers.py` (layers OK, 0 layer edges, tier debt 72/72), `tools/genre/check_engine_genre_free.py` (0 hits in our files), `tools/numeric/check_numeric_mode.py` (ok), `tools/compute/check_twin_catalog.py` (175 algorithms OK).
- Privacy scan of every Stage 14 file and evidence log: 0 local paths. A first runtime-evidence attempt printed the absolute Vulkan pipeline-cache path; it was discarded before commit and re-recorded with the relative `AIVERSE_VK_CACHE_DIR`.

## 4. Remaining gates (NOT RUN on this Windows host)

- `platforms`: Mac merged-tree quick gate (`./run-tests.sh --quick`), GCC, Clang, ASan and UBSan remain `not_run`.
- `publishing`: site captures and web demo remain `not_run`.
- GPU twins for the mesh-fracture algorithms (new AGENTS.md rule) are not yet implemented or exempted; this is the main open architecture item before `main`.

## Next step

Decide GPU twin vs `GPU-TWIN: exempt` per mesh-fracture algorithm (plane slice, cap triangulation, Voronoi, shard mass props) and anatomy broadphase, record it in the area doc and `tools/compute` twin catalog, then run the Mac merged-tree quick gate.
