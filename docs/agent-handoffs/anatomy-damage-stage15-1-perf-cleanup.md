# Handoff: anatomy-damage Stage 15.1 — Hot-Path Optimization & Manifest Stale-Report Cleanup

- **Branch:** `feature/anatomy-damage-dec05` (PR #565)
- **Built on top of integrator tip:** `902be9a4cfcab96c5b5a4408708c34d249e3f463` (all integrator commits `38f5db41af`..`902be9a4cf` and `docs/agent-handoffs/anatomy-damage-565-mac-integration.md` preserved untouched)
- **Stage 15.1 code commit:** `f3c8356f328f3f4dda625d279055f381af5ad842`
- **Stage 15.1 runtime evidence commit:** `7d2ecc6e730d5d2a88df0f509e4a42270f68dd1b`
- **Stage 15.1 repo audits evidence commit:** `f6a5af0780484e83744b969d4506fb1187c5d9a0`
- **Owner contracts respected:** `docs/agents/destruction.md` (SHATTER), `docs/agents/contracts/architecture-common.md`, `docs/agents/feature-contract.md`

## Why this stage exists

At `902be9a4cf`, 17 of 18 PR #565 CI checks passed, and the only Schism-owned failure on hosted `Windows MSVC` was the `library_anatomy_damage` performance assertion (`tests/libraries/anatomy_tests.cpp:1699`, `medianMs <= 2.0`, measured `2.65 ms` on a noisy runner even with `RUN_SERIAL`). In addition, strict `tools/agents/audit_compliance.py --base origin/main` reported 44 stale-report errors because `docs/features/anatomy-damage.json` still listed 22 historical stage evidence files inside `test_reports`.

Rather than relaxing the `<= 2.0 ms` threshold or modifying the benchmark workload, Stage 15.1 eliminates the real per-tick heap allocation bottleneck inside `AnatomyDamagePipeline::step`.

## Changes made (`f3c8356f328f3f4dda625d279055f381af5ad842`)

1. `libraries/include/aiverselib/mechanics/anatomy/AnatomyBuilder.h`:
   - Replaced heap-allocating `std::set<int32_t>` in `validateZoneLayers` (bounded by `kAnatomyMaxLayersPerZone = 8`) and `validateZoneCapabilities` (bounded by `kAnatomyMaxCapabilitiesPerZone = 16`) with stack `std::array` duplicate checks. In the 256-body x 100-tick benchmark, this removes ~1.8M per-tick `malloc`/`free` calls.
   - Replaced `std::map` lookups in `validateHierarchy` with a stack `std::array` of sorted zone IDs + `std::lower_bound`, and switched `validateStateZones` to lockstep iteration over `(profile.zones, state.zones)` plus a stack `detachedIds` array.
2. `libraries/include/aiverselib/mechanics/anatomy/AnatomyPipeline.h`:
   - Removed the redundant per-tick deep copy `AnatomyBodyState working = state;` (inputs and state are fully validated before the non-failing mutation passes).
   - Skipped the duplicate `computeCapabilitySlots()` pass on empty (`hits.empty() && repairs.empty()`) ticks by reusing `report.slotsMilli`.
3. `libraries/include/aiverselib/mechanics/anatomy/AnatomyPasses.h`:
   - Updated `VitalAndCapabilityPass::finalize` to accept nullable `const std::map<int32_t, int32_t>* previousSlots` and converted `collectHiddenZonesAndVitalFailure` to lockstep iteration over `(profile.zones, state.zones)`.
4. `libraries/include/aiverselib/mechanics/anatomy/AnatomyContext.h`:
   - Converted `computeCapabilitySlots` to lockstep iteration over `(profile.zones, state.zones)`.
5. `libraries/include/aiverselib/mechanics/anatomy/AnatomyWoundAndSupport.h`:
   - Replaced heap `std::vector<int64_t>` + `std::map::find`/`at` lookups in `AnatomySupportEvaluator` with a stack `std::array<SupportZoneRef, kAnatomyMaxZones>` and lockstep scan.
6. `docs/features/anatomy-damage.json`:
   - Trimmed `test_reports` to the two fresh Stage 15.1 reports (`docs/evidence/anatomy-damage-stage15-1-msvc-runtime.json`, `docs/evidence/anatomy-damage-stage15-1-repo-audits.json`) while preserving all historical evidence files on disk and in prior handoffs.
   - Added Stage 15.1 files and integrator `anatomy-damage-565-serial.{json,log.txt}` to `changed_paths`.

## Verification evidence

All commands below were executed cleanly via `tools/agents/evidence.py` using `$BUILD_ROOT` cached trees on Windows x64 MSVC (no private paths recorded):

- **Runtime evidence:** `docs/evidence/anatomy-damage-stage15-1-msvc-runtime.json` (`docs/evidence/anatomy-damage-stage15-1-msvc-runtime.log.txt`, recorded at `f3c8356f328f3f4dda625d279055f381af5ad842`, 10/10 PASS):
  - `standalone-release-anatomy` (`/W4 /WX`): `median_ms_per_tick=0.3265` (down from `1.05–1.44 ms/tick`, ~3.5x speedup; budget `<= 2.0 ms/tick` unchanged), `checksum=2310924867478234056`, `golden_hash=4687937066034402219`, `v2_golden_hash=993920601994720978`.
  - `root-release-anatomy`: `median_ms_per_tick=0.3144`, `checksum=2310924867478234056`.
  - `standalone-portable-mul-anatomy` (Debug `-DAIVERSE_FORCE_PORTABLE_MUL=1`): `median_ms_per_tick=7.2877`, `checksum=2310924867478234056`.
  - `standalone-release-mesh-fracture` / `root-release-mesh-fracture`: `plane_cut_5120tri_median_ms=0.721–0.7634`, `voronoi16_1536tri_median_ms=11.0553–12.0016`, `glass=14331296498155710334`, `wall3d=2788727662083777602`.
  - `standalone-release-example`, `standalone-portable-mul-example`, `root-release-example`: bit-identical SoF/FLESH/Mech hashes.
  - `root-release-ecs`: `ecs_cross_genre_anatomy_test: ALL PASSED`.
- **Repo audits evidence:** `docs/evidence/anatomy-damage-stage15-1-repo-audits.json` (`docs/evidence/anatomy-damage-stage15-1-repo-audits.log.txt`, recorded at `7d2ecc6e730d5d2a88df0f509e4a42270f68dd1b`, 11/11 PASS):
  - `libraries/catalog.py check` (166 entries), `skills/catalog.py check` (341 skills, 26 intents), `tests/skills/catalog_test.py`, `skills/audit.py --strict --skills aiverse-anatomy-damage,aiverse-mesh-fracture` (0 errors, 0 warnings), `readme/check.py` (9 READMEs, 0 problems), `layers/check_layers.py` (0 tier inversions), `genre/check_engine_genre_free.py`, `numeric/check_numeric_mode.py`, `compute/check_twin_catalog.py` (212 algorithms OK), `site/build.py check` (298 entries, 0 errors), `ecs/check_ecs.py` (`schism_ecs_hits=0`).

## Post-sync update (`origin/main` `67f600ec70`)

- **Merge + site feed regeneration commit:** `40b4752337c1a59380383acd9c8a9db933516560` (resolved `docs/devlog/live/site.json` via `python tools/site/build.py feed`).
- **Post-sync MSVC runtime evidence commit:** `770444b8cfc88251f136de3c3267953d91d5bce6` (`docs/evidence/anatomy-damage-stage15-2-msvc-runtime.json`, 10/10 PASS; `anatomy_bench` `0.2807 ms/tick` standalone / `0.2813 ms/tick` root, bit-identical hashes).
- **Post-sync repo audits evidence commit:** `4541a0dd15d4e4a3a2fbea289c0dd6755a6da2ac` (`docs/evidence/anatomy-damage-stage15-2-repo-audits.json`, 11/11 PASS; 342 skills, 166 libraries, 0 errors, `schism_ecs_hits=0`).

## Honest status & next step

- **Not run on this Windows workstation:** merged-tree macOS quick gate and AppleClang ASan/UBSan rerun on `f3c8356f328f`, site devlog captures, and web demo publication (`platforms` and `publishing` remain `not_run` in `docs/features/anatomy-damage.json`).
- **Next step:** Re-run CI on PR #565 (`Windows MSVC` `library_anatomy_damage` now has ~6x headroom under `<= 2.0 ms/tick`) and proceed with the integrator's macOS quick gate for `5.0.0`.
