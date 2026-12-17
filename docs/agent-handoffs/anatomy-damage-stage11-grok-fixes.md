# Agent Handoff — `anatomy-damage` Stage 11 (Cross-Model QA Fixes, Animated Hitboxes, Modular Demo Split & Regression Tests)

- **Branch:** `feature/anatomy-damage-dec05`
- **Stage 11 Code Commit SHA:** `a6e006e5547e925ad9db2025f4519db3937369c5`
- **Stage 11 Runtime Evidence Commit SHA:** `a4069d801dd7f540390b79ac65704bbf31993483` (`docs/evidence/anatomy-damage-stage11-msvc-runtime.json`)
- **Stage 11 Repo Audits Evidence Commit SHA:** `df404d5c046107046a588e093e2e27d0e590b62f` (`docs/evidence/anatomy-damage-stage11-repo-audits.json`)

## Summary of Stage 11 Changes

Addresses all valid defects identified by independent cross-model QA review against Stage 10 without regressing real rigged `VividActors`, CMU BVH mocap, external PBR SPAS-12 GLB, or character-matched PBR gore:

1. **Core Library Contracts (`libraries/include/aiverselib/mechanics/anatomy/AnatomyTypes.h`, `AnatomyPipeline.h`):**
   - Wired `AnatomyHitInput::cutNormal` into `SeverAndGibPass` for `Slash` hits: cross-cut sever bonuses now require both a perpendicular swing `direction` and (when `cutNormal` is non-zero) a cut-plane normal aligned with `localBoneAxis` (`alignment >= 1000 - cutAngleCosMaxMilli`), while preserving backwards compatibility for zero or default `cutNormal` and the pinned `golden_hash=4687937066034402219`.
   - Clarified the `dead == true` contract in `VitalAndCapabilityPass` and `SKILL.md`: post-mortem corpse dismemberment/gibbing remains permitted while `dead == true`, and repairing/reattaching all `vital` zones to alive with positive structural integrity clears `dead = false`.

2. **Exact Embedded vs. JSON Preset Parity (`demos/anatomy-fps-spas/EmbeddedAnatomyPresets.h`):**
   - Replaced the hand-maintained C++ fallback builder (which had drifted on fracture ratios, FLESH scales, sever thresholds, and head-skin ballistic response) with verbatim JSON string literals parsed through `AnatomyJsonReader::parseText`, split cleanly to respect MSVC string literal limits.
   - Enforced bit-exact field-by-field parity between embedded profiles and `examples/libraries/mechanics/anatomy/humanoid_sof.json` + `humanoid_flesh.json` in CTest.

3. **Pose-Synchronized Hitboxes, Smoke Left-Calf Aim, VRAM Pruning, Blast Toggle & Pause-Only Menu (`demos/anatomy-fps-spas/`):**
   - Added `VividEnemyActor::buildAnimatedHitboxProfile` and `animatedZoneCenterWorld`, transforming every zone's `CombatShape` from live rendered bone matrices (`modelToBody * nodeWorld[anchor] * bindWorld[anchor].inverse() * bodyToModel`) for shotgun rays, radial grenades, and `H` wireframe overlays.
   - Fixed smoke frame 2 to aim at `animatedZoneCenterWorld(activeProfile(), 12)` (`calf_l`, `+X`) instead of hardcoded `-0.11` (`calf_r`), visually confirmed severing the actor's left calf.
   - Added `pruneUnusedBundles(device)` releasing GPU resources (after `device.waitForResourceIdle()`) for any `VividModelBundle` no longer referenced by active enemies or floor pieces on `Reset (F6)` and `Clear Pieces & Blood (F7)`.
   - Gated the `< 3.5 m` point-blank explosive shockwave behind an explicit opt-in checkbox (`Point-Blank Shock Blast (<3.5m)`, OFF by default) so SoF vs. FLESH stay mechanically distinct while `G` Frag Grenade tests radial explosive blasts.
   - Hid the right-side `Demo Control Menu (Esc)` while actively aiming in FPS mode (leaving only a compact non-interactive `ESC: Pause / Menu` corner hint).

4. **Archon-Style Modular Decomposition of Demo Files (`demos/anatomy-fps-spas/`):**
   - Split `SofArenaLevel.h` into `SofArenaTextures.h` (procedural PBR textures), `SofArenaBuilder.h` (yard geometry, procedural buildings, Arbor trees), and `SofArenaLevel.h` (lighting/sky, draw, AABB physics/raycast).
   - Split `VividEnemyActor.h` into `VividEnemyTypes.h`, `VividActorLoader.h`, `VividEnemyPose.h`, `VividGoreSpawner.h`, and `VividEnemyActor.h`.
   - Split `main.cpp` into `SpasDemoPaths.h`, `SpasDemoHud.h`, `SpasBallistics.h`, and `main.cpp`.

5. **Five New Regression Suites & Skill Update (`tests/libraries/anatomy_tests.cpp`, `skills/gameplay/aiverse-anatomy-damage/SKILL.md`):**
   - Added unit tests for: (1) 9 same-zone hits in 1 tick (1 `StumpCap`, 1 fragment, zero post-detach `totalBodyDamage`) plus `9x220` vs `1x1980` SoF/FLESH delta, (2) full field-by-field embedded vs JSON preset parity, (3) `cutNormal` alignment on `Slash`, (4) rotated `Box` (45°/90°), zero-length ray, and degenerate `Capsule` (`a == b`), and (5) post-mortem corpse hits + regrowable vital-zone `ReattachZone` recovery clearing `dead`.
   - Updated `skills/gameplay/aiverse-anatomy-damage/SKILL.md` to document 14-zone FLESH parity, `cutNormal`, `dead` contract, animated hitboxes, and demo architecture while leaving unrun Mac/GCC/Clang/ASan/UBSan statuses strictly `not_run`.

6. **Visual Verification Note on Earlier Color Report:**
   - Independent inspection of Stage 10 and Stage 11 1280x720 Vulkan captures verified true vivid red blood pools/droplets/stumps (12,399 red-dominant pixels in the lower half on frame 36), bright yellow lane stripes, and blue sky with sunlit clouds; the earlier report of blue blood/green sky/purple stripe was an exact cyclic `(G, B, R)` byte-offset bug in the external reviewer's PPM reader rather than a renderer defect.

## Verified Evidence (Windows x64 MSVC 19.51)

- **Builds:** `$BUILD_ROOT/standalone` Release (`/W4 /WX`, 0 warnings), `$BUILD_ROOT/standalone-portable-mul` Debug (`-DAIVERSE_FORCE_PORTABLE_MUL=1`, 0 warnings), and `$BUILD_ROOT/root-msvc` Release (`aiverse_anatomy_damage_tests`, `aiverse_anatomy_example`, `aiverse_ecs_cross_genre_anatomy_test`, `aiverse_demo_anatomy_fps_spas`) — **PASS**.
- **Runtime evidence (`docs/evidence/anatomy-damage-stage11-msvc-runtime.json`, SHA `a6e006e5547e925ad9db2025f4519db3937369c5`):**
  - `aiverse_anatomy_damage_tests` (root Release, standalone Release `/W4 /WX`, standalone Debug portable-mul): `golden_hash=4687937066034402219`, `ALL PASSED`.
  - `aiverse_anatomy_example`: `[SoF] hash=6953300818127879270`, `[FLESH] hash=7863772845122544070`, `[Mech] hash=11870731563531158407`.
  - `aiverse_ecs_cross_genre_anatomy_test`: `ALL PASSED`.
  - `aiverse_demo_anatomy_fps_spas.exe --smoke-settle`: `enemies=2 hits=8 severCount=3 floorHits=4 persistentPieces=22 texturedChunks=6 bloodPools=29 skyEncoded=1 realVivid=1 realWeapon=1 realMocap=1 externalPresets=1` (`exit 0`).
  - Isolated `.exe`-only zero-asset fallback smoke (`externalPresets=0`): `enemies=2 hits=10 severCount=2 floorHits=4 persistentPieces=16 texturedChunks=0 bloodPools=23 skyEncoded=1 realVivid=0 realWeapon=0 realMocap=0 externalPresets=0` (`exit 0`).
- **Repository audits (`docs/evidence/anatomy-damage-stage11-repo-audits.json`, SHA `a4069d801dd7f540390b79ac65704bbf31993483`):**
  - All 6 Python checks (`tools/libraries/catalog.py check`, `tools/skills/catalog.py check`, `tests/skills/catalog_test.py`, `tools/skills/audit.py --strict --skills aiverse-anatomy-damage`, `tools/layers/check_layers.py`, `tools/readme/check.py`) — **PASS (0 errors, 0 warnings)**.
  - Feature manifest check, compliance audit (`--base main --allow-partial`), and case-sensitive local-path privacy scan across `git diff main...HEAD` — **PASS (0 errors, 0 leaks)**.

## Not Run / Remaining Before `main`

- **NOT RUN** on this Windows workstation: Mac merged-tree quick gate (`./run-tests.sh --quick`), GCC/Clang builds, ASan/UBSan, multi-entity performance benchmark, and site/web-demo publishing captures.
- **Next step:** Run the mandatory Mac merged-tree quick gate and cross-compiler/sanitizer verification before squashing `feature/anatomy-damage-dec05` into `main`.
