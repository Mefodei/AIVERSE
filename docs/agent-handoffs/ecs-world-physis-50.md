# World and PHYSIS system access · 5.0.0

2026-12-17. Branch codex/50-ecs-world-physis, clean start at
c177411a5c6a232fa1705fdf85b8d1bdf0be2d57 including fetched main
78c8b660945627e04f0d2ea17ec678a91e88b6ba. Existing PHYSIS branches
are older. No concurrent world/PHYSIS access migration in recent heads.
Own only the engine/world and engine/physis registration and worker
debt, plus its direct host bindings and regression tests. No changes
to physics hosts, library adapters, saved data or shared GPU catalog.

## System declarations and shared lanes · 2026-12-17

Scope 059fff3225a6d58e73f9935da2f37ca9669762ef.
Implementation a35b8354d8b80dbe827da2fc9265706bfd2bbfd0.
The manifest docs/features/ecs-only-migration.json lists paths. Use
`git diff --name-only 059fff3225 a35b8354d8` for the precise stage subset.

* engine/world covers NEREID direct, indexed, adaptive and sphere water,
  interactions, buoyancy, banks and flood, TerraWeave terrain and ecology,
  Caverns navigation, planet snow, MORPH and FRACTURE. Preserve registration
  order, motor ownership and the direct follower alternative. Capture includes
  the inputs used by the frozen navigation environment. A custom position or
  sampling callback must contribute its own component and resource reads
  through providerAccess, positionAccess or samplerAccess.
* engine/physis declares conditional climate, streaming, tornado, force,
  nature, snow and field transactions. PhysisParallel.h now calls the existing
  WorkerPool directly. No virtual cell executor, replacement polymorphic
  dispatch, numerical, archive, GPU registry or shader changes. Direct pool
  writes notify the World and temporary transaction worlds retain its audit.
* engine/game/GameCore.cpp and GameCoreAccess.cpp supply tornado host
  effects at setup, including Lua only for an installed before_damage hook.
  Planets.cpp declares the terrain-aware sampler. PhysisTornadoAccess.h is
  setup metadata only. No timer or simulation scheduler changes.

### Verification

Mac deterministic, C++20 with NDEBUG, one target at a time. The clean code
commit and command are recorded in docs/evidence/ecs-world-physis-50-mac.json
and its log. Reused the focused Simulation, PhysisAutoInstall, Json, Fixed,
FixedMath, Surface, CubeSphere and TriangleCollision objects built from this
checkout. All eleven standalone tests passed.

* tests/ecs_world_access_test.cpp (also registered in CMakeLists.txt) observed
  35 systems in a combined world including a test motor and three in a second
  host. Checked declared versus discovered reads, writes, structural edits,
  motor order, direct Transform writes, command commit and COW replay hash.
  ecs_system_access_test also exercised the negative audit and discovery.
* terraweave_caverns_planet_authority_test checked capture, repair, steering
  and motor through snapshot and disk restore. physis_tornado_test checked
  a resource-reading damage host over 500 ticks, save/load and replay.
  physis_planet_snowpack_test and physis_snow_contacts_test passed.
* physis_parallel_test, physis_project_config_test, physis_firestorm_test,
  ecs_nereid_native_pipeline_test and ecs_nereid_sphere_water_test passed.
  Standalone syntax passed for GameCore, GameCoreAccess, Planets and
  TerraWeaveCavernsRuntimeFrame. No linked GameCore runtime run here.
* Separate float rebuild with AIVERSE_NUMERIC_FLOAT=1 of the simulation,
  auto-installer, numeric and JSON objects passed ecs_world_access_test and
  physis_parallel_test. Site check passed with 311 entries and zero errors.
* Earlier standalone attempts failed with a stale auto-install archive,
  a missing ecology include, missing cube-sphere and triangle collision
  link inputs and missing Box3D include root. Corrected these inputs before
  the recorded run. No full build or platform gate.

### Integration order and audit

Branch checker is unchanged. Before lowering, the old counts failed the
ratchet as expected. Running `python3 tools/ecs/check_ecs.py --lower` and
comparing all keys against the base reduced only assigned entries in
tools/ecs/ecs_debt.json. The branch checker passed at 246 known hits in 103
files across the repository. Virtual methods here fell from 3 to 0.
The base checker counts four declared insertSystem calls with nonliteral
positions as undeclared, leaving 4 of 43 in the branch baseline. These are
two in CaveEcsSteering.h and one each in CaveSimulationNavigation.h and
TerraWeaveCavernsPlanetEnvironmentEpoch.h. The runtime tests exercise all
four insertions. No exceptions or gate edits were made here.

Verified the unmodified checker from codex/ecs-runtime-strict at
5378d4f4da5a06c2bd44a464ecf7693b1ea6fc13 against these sources with a
separate temporary copy of the debt JSON. After --lower the checker passed
at 242 hits in 100 files. A key-by-key comparison with c177411a5c confirmed
exactly 43 undeclared_system and 3 virtual_sim removals, zero remaining
in both categories under engine/world and engine/physis, no other changes.
The totals apply only to this source tree.

Integrator should combine the runtime checker and this stage, regenerate
the combined baseline, verify the three Caverns entries are gone and run
the regular gate. Keep the independent host edits in GameCore.cpp and
GameCoreAccess.cpp. Check GameCore with real map damage hooks and the final
Mac quick on the combined tree. The view owner should forward the new
positionAccess argument through TerraWeaveCavernsPlanetNativeHost.h when
installing custom callbacks such as PlanetCavernsDemo.cpp's ActorPosition.
The standalone planet fixture supplies a captured constant position.
No push, CI, device access, publication or main integration performed.
