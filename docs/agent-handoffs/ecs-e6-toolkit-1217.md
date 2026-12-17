# E6.4.4 · Shared engine headers

Base `42a1c27eafcd113f2191be2b94f8d84a192f2053`. Implementation
`827a11105e8290935c9632ddd14a5d211e7a5f2e` on codex/50-world-processes-planet-perf.

All 46 shared headers now live under `engine/toolkit/`. External C++ projects
must replace the prefix `engine/systems/` in their includes. Namespaces,
algorithms, relative structure, source of state and ABI are unchanged.
The library-specific `aiverselib/systems/` paths still apply. The two
focused workflow path filters, building checks, tier inventory, numeric debt,
catalogs, active guides, ownership records and manifests follow the new prefix.
The initial tier check detected the old unqualified systems entry. Its replacement
preserves the simulation tier. Dated historical logs and old reports retain
their original paths.

## Verification

`docs/evidence/ecs-e6-toolkit-1217.json` and its log record an exact comparison
of all 103 changed C++ files after prefix substitution, five compiled Mac tests
(gear, systems, voxel, building style and bridge generator), 166 libraries,
342 skills, 27 intents, layers, numeric debt, ECS, contracts and 12 structural
manifest checks. Building tests included 16 bridge schemes and five materials.

Strict readiness is blocked. Comparing each of the 17 existing reports in
the 12 manifests against its declared scope with evidence.py freshness_paths
showed nonempty source diffs before and after the move. Some path counts grew.
The manifests also contain unrun checks. Preserve all original reports and
statuses. The integrator must review readiness and run the merged Mac gate.

## External consumers

Medical SDK `60c2181902c0cfeb9b6522f94a3eea2433785a27` on
codex/medical-toolkit-compat-1217 adds two compile-time path checks.
The engine pin remains `78c8b660945627e04f0d2ea17ec678a91e88b6ba`.
Apple Clang C++20 compiled Hospital.cpp and FacilityFlow.cpp against the pin
and the moved headers with warnings as errors. Dependency files verified
selection of both prefixes. The corresponding synthetic hospital test linked
and ran twice, covering lift clearance, invalid topology, queues, priorities,
resource balance, ten placement cases and 1000 simultaneous arrivals.
Both used the existing VIVID, modeling and model support archives with matching
source interfaces. The initial standalone link lacked those support symbols.
After matching macOS deployment 15.6 the repeated links emitted no warnings.
Hospital SDK native/lift_host_smoke.cpp compiled on both trees and dependency
files confirmed the building header paths. No linked Hospital SDK lift run,
full plugin package, browser, device, CI or release publication in this stage.

## Integration follow-up

Merge `e4319b083e06ca5a410f0e530ad506a71e920bc7` includes
`4eb594bf5ff519863ee5a28bf2237303830ee5f2` and the earlier handoff.
Feed and verification revision `dcd2f1a775d6e9a5aea28707404e948f351fa342`.
Evidence and both migration guides landed in `4a0e997a83d79658bc8b7264449803a3e64159c0`.
Use Python 3.12 for tools/site/build.py. The older system interpreter cannot
parse a site renderer f-string. Feed regeneration changed only live/site.json.
Site check passed 315 entries again after the guide updates.

Eight new docs/evidence/toolkit-*-1217 reports passed validate_report with
Git verification against their manifest scopes. Historical evidence is intact.
The 12 structural checks passed. No check status changed. The refreshed graph,
room-route and runtime-module manifests have six remaining not_run items
together, all in graph and runtime modules. Across the 12 manifests, 48
not_run items and ten stale reports remain. The integration included one new
core-order report beyond the original 17, also repeated here.

- Contract routing, catalog and strict skill audit repeated unchanged.
- Standalone route graph passed default and optimized builds, timing,
  catalogs, skill audit and site. Building functional modules ran the same
  source in a new x86_64 binary linked to the isolated engine, SpatialWorld,
  TriangleCollision and Model. Collision, nav, replay, disk, obstruction,
  window and speed all passed. A first arm64 link did not match the archive.
- Strict engine build used a private CMake directory with tests disabled.
  The same build rejected a new violation without reconfiguration. Core order
  and all companion audits passed. The same directory supplied x86_64 audio,
  speech, vehicle and engine archives for five rebuilt focused executables.
  The original vehicle script also ran fresh arm64 deterministic and float
  tests. Offline speech counted 67 passing checks. No shared Mac cache used.

### Remaining verification

1. engine-layer-ownership requires the full merged Mac quick. engine-layers-5
   also requires the layer, genre, flags, numeric, compute, skill, ECS and site
   checks plus engine_layers, view_genre_boundary, i18n_text, speech_lua,
   world_streaming, ecs_native_persistence_test, library_snapshot_delta,
   library_voxel and pulse_client on that code.
2. ECS reports for motion/XR, zones/native, bots, world installers,
   issues/world and native lockstep/render require matching binaries. Preserve
   file-only pose tests, migration save and hash comparisons, replay and
   rollback, Lua baseline, world hydration and experimental COW coverage.
   Old source equality assertions cannot certify the new build.
3. SPATIUM and SIMD include Metal, Linux GCC, Wasm, x86_64, ARM and
   cross-compiler AVX2 checks. Retain the old device measurements as history.
   An ordinary desktop CTest pass cannot replace this matrix.
