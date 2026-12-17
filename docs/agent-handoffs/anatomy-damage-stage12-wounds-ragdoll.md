# Stage 12 Handoff — Realistic Cutout Wounds, Universal Support Telemetry, IK Collapse & Box3D Ragdoll (`anatomy-damage`)

- **Branch:** `feature/anatomy-damage-dec05`
- **Code / Tests / Skill Commit SHA:** `7d7ed13ee9a6c10ca4eadfd33dc42af97a540ef9`
- **Runtime Evidence Commit SHA:** `486f077f292a6220c359020e8c198bcccdd99979` (`docs/evidence/anatomy-damage-stage12-msvc-runtime.json`)
- **Repo Audits Evidence Commit SHA:** `d01e53e958c58078dc6c43fa790a10edab60bce2` (`docs/evidence/anatomy-damage-stage12-repo-audits.json`)

## Scope Completed in Stage 12

1. **Core library upgrades (`AIVERSE::lib_anatomy_damage`, zero genre branches, deterministic Q47.16 `Fixed`/int):**
   - `libraries/include/aiverselib/mechanics/anatomy/AnatomyTypes.h`, `AnatomyBuilder.h`, `AnatomyData.h`, `AnatomyPersistence.h`, `AnatomyPipeline.h`, `AnatomyWoundAndSupport.h`, `AnatomyEcs.h`, `Anatomy.h`:
     - Added persistent local entry/exit wound tracking (`AnatomyWoundRecord`, `AnatomyWoundKind`, `WoundEmissionPass`, `maxPersistentWounds` FIFO budget, zone-detach/reattach cleanup) with backward-compatible v2 persistence (`kAnatomySaveVersionV2 = 2`) while preserving exact v1 binary serialization and `golden_hash=4687937066034402219` when `maxPersistentWounds == 0`.
     - Added data-driven `AnatomyDamageConfig` realism/gore policy (`allowDismemberment`, `allowGibbing`, `allowExitWounds`, `allowCavityWounds`, `severThresholdScaleMilli`, `gibThresholdScaleMilli`, `woundRadiusScaleMilli`, `maxGibChunksPerZone`), parseable via JSON and overridable at runtime.
     - Added morphology-agnostic `AnatomySupportReport` (`AnatomySupportRole::Leg/Wheel/Wing/Thruster/Arm`, `totalSupportZones`, `intactSupportZones`, `fracturedSupportZones`, `severedSupportZones`, `balanceShiftMilli`, `limpFactorMilli`, `collapseReason`, `disabledSupportZoneIds`, `lastImpactZoneId/LocalPoint/Direction/ImpulseMilli`) supporting bipeds, quadrupeds, spiders, combat mechs, winged creatures and wheeled rigs uniformly.

2. **Realistic localized wounds, mesh cutouts & gore deduplication (`demos/anatomy-fps-spas/`):**
   - Added `demos/anatomy-fps-spas/VividWoundDeformer.h`: per-actor `ModelDraw::vertexOverride` (immutable `BufferType::Storage` with deferred safe retirement) + `AlphaMode::Mask` vertex alpha cutout on `Skin`/`Outfit`/`Shoes` materials (`VividActorLoader.h`), sculpting localized blood-soaked halos and concave indentation while preserving cloth/skin textures (removed whole-limb solid-red material replacement on skinned VIVID actors).
   - Added crisp PBR entry/exit bullet-hole patches and concave recessed cavity plugs (`GoreAssetBuilder.h`) plus upright spine-aligned recessed ribs inside deep chest cutouts instead of floating exterior overlays.
   - Fixed the gib chunk multiplier bug in `VividEnemyActor.h` (deduplicating per-zone gib events instead of spawning sub-chunks/meat/blood per `AnatomySeveredFragmentEvent`), suppressed extra meat chunks on clean limb severs in Realistic Tactical mode, replaced oversized confetti blood spheres with fine velocity-aligned arterial droplets, and converted armor sparks to slim velocity-aligned streaks.

3. **Replaced cartoon leg-loss hopping with 4 selectable reaction/physics strategies:**
   - Rewrote `demos/anatomy-fps-spas/VividEnemyPose.h` to remove `HoppingGrabStump` and rigid plank fallback; added procedural asymmetric limp, zone-keyed directional impact flinch, and pelvis-drop + `render::solveTwoBoneIK` knee-buckle collapse.
   - Added `demos/anatomy-fps-spas/VividRagdoll.h` backed by native `box3d::box3d` (`CMakeLists.txt`, `engine/physics/CMakeLists.txt`) with 12 articulated capsule bodies, cone/twist-limited spherical joints, optional alive muscle springs, arena floor/wall/crate colliders, live joint break on zone detachment, and canonical pose readback via `aiverse::lib::animation::blendPhysicalPose`.
   - Exposed 3 realism presets (`Realistic Tactical` default, `Deep Wounds / FLESH`, `Arcade Brutal SoF`), 4 `InputFlow`-bound weapons (`1-4`: 5.56 Carbine, SPAS-12 Buckshot, SPAS-12 Slug, Frag Grenade), 4 reaction modes (`Hybrid: IK -> Box3D Ragdoll` default, `Biomechanical IK + Limp`, `Full Box3D Ragdoll`, `Clips / Stagger Only`), and granular toggles (`Chunks / Gore`, `Mesh Cutout Holes`, `Exit Wounds`, `Dismemberment`, `Overkill Gibs`, `Chest Armor Vest`, `Point-Blank Blast`) in `SpasDemoHud.h`, `SpasBallistics.h`, `SpasInputController.h`, and `main.cpp`.

4. **Tests & skill:**
   - Added 3 Stage 12 test suites to `tests/libraries/anatomy_tests.cpp` covering persistent entry/exit wounds + v2 persistence round-trip, `AnatomyDamageConfig` realism overrides + JSON schema, and morphology-agnostic support telemetry (6-legged spider + `combat_mech.json`).
   - Updated `skills/gameplay/aiverse-anatomy-damage/SKILL.md`.

## Verified Test, Visual & Audit Evidence

- **Standalone Release (`/W4 /WX`):** `library_anatomy_damage` + `library_anatomy_example` 2/2 PASSED, `golden_hash=4687937066034402219`.
- **Standalone Debug (`-DAIVERSE_FORCE_PORTABLE_MUL=1`):** 2/2 PASSED, `golden_hash=4687937066034402219`.
- **Root MSVC Release (`box3d::box3d` linked into demo):** `ecs_cross_genre_anatomy_test`, `library_anatomy_damage`, `library_anatomy_example` 3/3 PASSED.
- **Live Vulkan GPU multi-scenario smoke runs (all exit 0, visually inspected at 1280x720):**
  - `--smoke-scenario holes`: `hits=3 wounds=6 severCount=0 persistentPieces=0` (clean 5.56 entry/exit holes on clothing, zero flying chunks).
  - `--smoke-scenario cavity`: deep chest cutout cavity with spine-aligned recessed ribs and slim armor sparks.
  - `--smoke-scenario leg-ik`: `severCount=1 persistentPieces=1` (clean single calf detachment + grounded biomechanical IK collapse).
  - `--smoke-scenario leg-ragdoll`: `severCount=1 persistentPieces=1 ragdoll=1` (clean single calf detachment + articulated Box3D ragdoll drop onto knee/hands).
  - `--smoke-settle` (full assets + isolated exe-only fallback `externalPresets=0`): both PASS with `ragdoll=1 skyEncoded=1`.
- **All 6 repository audits:** `libraries/catalog.py check`, `skills/catalog.py check`, `tests/skills/catalog_test.py`, `tools/skills/audit.py --strict --skills aiverse-anatomy-damage`, `tools/layers/check_layers.py`, `tools/readme/check.py` — 0 errors, 0 warnings.

## Honest Platform / Remaining Gate Status (NOT RUN on Windows host)

- `platforms`: Mac merged-tree quick gate (`./run-tests.sh --quick`), GCC, Clang, ASan and UBSan remain `not_run`.
- `performance`: Dedicated multi-entity simulation benchmark remains `not_run`.
- `publishing`: Site visual captures and web demo publication remain `not_run`.

## Next Step

Run interactive Windows playtest review on the upgraded demo, optionally follow up with non-humanoid 3D targets (combat mech / multi-legged spider via `SurfaceLocomotion`) in a future stage, and run the mandatory Mac quick gate + cross-platform/benchmark/publishing checks before squashing into `main`.
