# Agent rules: ECS mechanics inventory, FPS ECS authority migration, ECS 2.0, native ECS state registration

Moved verbatim from AGENTS.md on 2026-11-21 (AGENTS.md keeps the cross-cutting rules; this file is
mandatory reading before working in this area). Newest entries are at the end.

## Genre-independent ECS mechanics contract (2026-11-18)

**Full feature-by-feature migration inventory:** `docs/ecs-all-features-migration-plan.md`
(baseline 120 catalog packages, RTS tick stage map, FPS authority backlog, migration
waves and acceptance checks). Keep the inventory and handoff updated as packages
are added. A generic public library is NOT equivalent to converting existing
gameplay; track library publication and actual RTS/FPS adoption separately.

New reusable opt-in ECS packages:
- `AIVERSE::lib_ecs_timed_mechanics` — reload/fire gate, health/energy regen,
  despawn by tick; `skills/gameplay/aiverse-ecs-timed-mechanics/SKILL.md`.
- `AIVERSE::lib_ecs_locomotion` — component-based input/state/output around
  existing shared fixed-point `stepMotion`; `skills/gameplay/aiverse-ecs-locomotion/SKILL.md`.
- `AIVERSE::lib_ecs_inventory` — ordered, transactional inventory add/remove/
  transfer using the shared inventory policies;
  `skills/gameplay/aiverse-ecs-inventory/SKILL.md`.
All have cross-genre CTest/standalone experiment runner entries but **native
results remain unverified** until the suite executes. Keep the legacy FPS/RTS
systems in place until explicit one-writer authority, save/network and replay
parity tests pass. Continue annotating every code stage in
`docs/editor-unification-handoff.md`.

AIVERSE is **a composable game-mechanics engine**, not a collection of
hard-coded RTS/FPS implementations. Every new gameplay feature, library or
mechanic MUST follow the **Components + Systems** model:

1. **ECS component contracts.** Define minimal, reusable data-only components
   describing state, inputs, configuration and outputs. Place shared components
   in engine/libraries rather than a genre module. Do not own authoritative
   gameplay state in duplicated per-genre arrays or custom singleton worlds.
   Components should have stable IDs and deterministic save/rollback semantics.
2. **Independent systems.** Implement behavior as small, configurable systems
   operating on declared ECS component read/write sets and resources, with
   explicit update order, event/command outputs and structural barriers.
   A mechanic can be enabled/disabled or composed with other mechanics by
   registering systems/components; no genre-specific engine forks.
3. **Reuse one shared mechanic across genres.** RTS bullet, FPS projectile,
   missile, rocket, grenade and spell should use the **same** trajectory,
   collision query, impact/penetration/splash, lifetime and damage primitives.
   Genre adapters provide components, target selection, input and tuning, not
   duplicate projectile solvers. Extend this rule to locomotion, vehicles,
   health/damage, inventories, economy, navigation, physics and AI.
4. **Configuration instead of inheritance by genre.** Prefer capability-based
   feature flags, typed rules/assets and composition to `isFPS`/`isRTS`
   branches. Different projects can combine any mechanics regardless of genre.
5. **Native C++ and agent reuse.** Libraries must be callable from the native
   game/project module via public headers, without modifying engine core.
   Deliver corresponding AI skill documentation, stable interfaces and usage
   examples; reference them here and in the relevant handoff to prevent agents
   regenerating equivalent mechanics.
6. **Determinism first.** Fixed-point sim math, stable iteration/command merge,
   explicit RNG ownership, versioned persistence, per-tick replay/rollback
   and multi-worker checksum tests. Keep presentation/float effects out of
   authoritative systems. Confirm parity between old and new integrations
   before removing a legacy path.
7. **Migration without parallel source-of-truth copies.** Transitional adapters
   may support old FPS/RTS saves/netcode but must state the owner of canonical
   data, the barrier where mirrors are updated and when compatibility buffers
   can be deleted. Move one system at a time; preserve gameplay ordering.
8. **Required artifacts for every mechanic:** component schemas, system
   implementation, registration/configuration sample (RTS+FPS or two distinct
   host games), tests (including native linkage and save/rollback), matching
   skill, and update to living handoff. Do not mark production-ready without
   compiling and running applicable checks.

**Required shared shooting package:** use
`AIVERSE::lib_ecs_weapon_launch` (public
`"engine/mechanics/EcsWeaponLaunchSystems.h"`), composed with the existing
`ecs-projectile-systems` and `ecs-impact-damage` packages, for new
weapon/shot/impact gameplay. Do not implement separate projectile
trajectory/collision/damage math in `modules/rts` and `modules/fps`.
The native shooter/artillery cross-genre fixtures are
`ecs_cross_host_weapon_pipeline_test` and
`ecs_cross_host_projectile_test`. Existing RTS/FPS gameplay has NOT
yet been fully redirected to this package: preserve legacy deterministic
save/replay until actual parity tests pass.

The ongoing universal FPS/RTS migration must gradually consume these generic
mechanic libraries, not create new genre-specific gameplay engines.

**Real integer damage migration checkpoint (2026-11-18):** `fps::Module::damage`
and `addDamageResolutionSystem` both call
`lib::genre::applyIntegerHitPointDamage` after host mitigation.
The generic World `DamageQueue` exports v1
`saveDamageQueue/loadDamageQueue/hashDamageQueue`, which native hosts must
wire into their own GameModule byte save/checksum, not just COW snapshots.
Use `ecs_integer_health_commit_test` plus actual FPS ECS ON/OFF,
save v9 and rollback parity. This does **not** make `HitPointsComponent`
canonical for live FPS: the canonical FPS owner remains `ActorRuntime`
until a versioned migration. Do not create parallel mutable health copies.
See `skills/gameplay/aiverse-ecs-impact-damage/SKILL.md`.


**Optional queued ECS impact barrier:** for games that deliberately separate
motion from damage resolution, use `AIVERSE::lib_ecs_impact_queue`
(`<aiverselib/mechanics/EcsImpactQueueSystems.h>`,
`skills/gameplay/aiverse-ecs-impact-queue/SKILL.md`).
`OrderedImpactQueue` and its monotonically increasing sequence are World
resources that MUST be saved/hashed/rollbacked; callbacks retain independent
armor/faction/shield rules, and queued impacts run in canonical submission
order. The queue swaps pending requests at the barrier: callback-generated
hits run on the next invocation. Existing RTS immediate projectile damage
and same-tick shield/script side effects MUST NOT be moved into a single
end-of-tick queue without a golden parity test. The native cross-genre
fixture is `ecs_cross_host_impact_queue_test`; compilation and real
RTS/FPS integration remain pending.

**Implemented hitscan capability split (2026-11-18):** Use
`AIVERSE::lib_ecs_hitscan` (`EcsHitscanSystems.h`) to select the nearest
valid fixed-point ray hit over current or rewound poses. For games that can
stage hits after a source ECS traversal, compose
`AIVERSE::lib_ecs_hitscan_resolution`
(`EcsHitscanResolutionSystems.h`, `HitscanIntentComponent`,
`addHitscanResolutionSystem`) with
`AIVERSE::lib_ecs_impact_damage` and its `DamageQueue`/resolution barrier.
Skills: `skills/gameplay/aiverse-ecs-hitscan/SKILL.md`,
`skills/gameplay/aiverse-ecs-hitscan-resolution/SKILL.md`.
Test: `ecs_hitscan_resolution_test` exercises two independent GameModule hosts,
invalid/blocked fire requests, stable multi-shooter order, full ECS health
reduction and deep/COW snapshot replay. As of this entry native execution
has **not** been verified.

**Do not silently change live FPS timing:** `engine/actor/ActorSystems.cpp`
still resolves authoritative hits synchronously within the legacy tick,
including rewind, armor, head/limb multipliers and kill/loot hooks. It reuses
shared hitscan and ordered-impact policies, but the independent hitscan
resolution system stages hit events until after traversal. Switching the live
FPS to it requires same-tick damage ordering golden tests and network/save
checksum parity. The kinematic no-physics RTS path and physical-ballistic
path remain independently composable; no `isFPS`/`isRTS` motion flag.

**Actual shared projectile collision adoption (2026-11-18):** the live FPS
`ActorProjectiles.cpp` programmed-projectile stage now calls
`selectSweptProjectileContact` in
`AIVERSE::lib_ecs_projectile_systems` (`EcsSweepQuerySystems.h`).
Selects nearest dynamic target with fixed-point swept bounds, endpoint
fraction=1 and stable semantic-ID ties. It keeps the older wall, penetration,
damage and projectile-program side effects in the original order. Its
existing `tests/actor/projectiles.inc::ecsProjectileProgramStageParity` tests
legacy/ECS actor and projectile state plus save v9 and deep/COW snapshots;
`ecs_projectile_composition_test` additionally covers swept contact
selection in independent genre hosts. Neither has been executed in this
workspace.

`ActorSystems.cpp::traceShot` now synchronously calls the **same**
`resolveHitscanIntent` pure policy as the standalone
`addHitscanResolutionSystem`, and uses the generic ray selection policy for
vehicles too. The live FPS damage still commits immediately and uses
`applyIntegerHitPointDamage` after gear/armor and knockdown rules.
For any future conversion to queued impacts or scheduled FPS fire, first run
`tests/actor/tests.cpp::ecsSimultaneousHitscanRollbackParity` and network
rollback/parity tests. The standalone resolution system uses deferred callback
order and must not silently replace synchronous FPS multi-pellet execution.
Select physical sweep, non-physical pursuit or instant hitscan per *weapon
capability*, never per genre.

**FPS projectile state migration, current branch:** in
`actor.ecsAuthority=true`, `actor.compat.projectilePrograms` now runs
`Module::stepProgrammedProjectile` directly against authoritative
`ProjectileRuntime` components, sorting by recorded `order`/ID and applying
immediate hits before actor updates. The default FPS mode calls that **same**
solver from the legacy source vector. New branches/expiry are committed to
the ECS World at a structural barrier and projected into
`State::projectiles` for remaining legacy game mode/save/network readers.
**Live accepted weapon shots, Frag/Smoke/Flash actions, and bomb-round reset
now use direct `Module::spawnProjectile` / `clearProjectiles` ECS
Entity creation/deletion when `ecsAuthority` is enabled.**
The State array remains a compatibility workspace for other FPS systems;
do not reintroduce legacy-only spawns or a second solver. See
`tests/actor/projectile_spawn.inc` for deep/COW, v9 and reset parity.
**Do not switch a second projectile solver or reintroduce a writable State
source into this phase.** Mixed nonprogrammed objects, Entity-generation
recycling, COW, v9 saves, rewind and synchronous damage order must retain
parity; see `ecsProjectileProgramStageParity` and
`ecsProjectileBranchAuthorityParity` in `tests/actor/projectiles.inc`.
Native test execution is still pending.

**Live FPS ordinary projectile ECS stage (2026-11-18):**
When `actor.ecsAuthority=true`, both the programmed and ordinary
projectile flight stages now advance **canonical ProjectileRuntime ECS
components**. Ordering is `actor.ecsHydrate -> fps.compat.projectilePrograms
-> fps.compat.ordinaryProjectiles -> fps -> fps.ecsMirror`.
The ordinary-stage `stepOrdinaryProjectile` solver is reused by the
legacy mode and ECS mode, preserves exact instantaneous hit/fuse/smoke
order and uses shared `stepBouncingProjectile` from
`AIVERSE::lib_ecs_projectile_systems` for physical grenade motion.
RTS abstract missiles use separate kinematic motion without physics.

Do not treat the compatibility `State::projectiles` array as canonical
between ECS flight barriers. Other FPS round/actor systems can still
write that array in the main tick; the mirror reconciles it until those
systems migrate. Preserve FPS v9 save/net format and simultaneous-damage
ordering. Run `ecsOrdinaryProjectileAuthorityParity` (real FPS bullets,
grenades, timed smoke, ECS-only edits, deep/COW snapshots, cross-v9
reload), `ecsProjectileProgramStageParity`, `ecs_projectile_composition_test`,
`fps` and `actor_transport` before merging or enabling by default.
All these native results are currently unverified.

**Critical FPS projectile single-writer rule (2026-11-18):**
When `actor.ecsAuthority=true`, the **entire live FPS projectile lifecycle**
(accepted weapon and grenade spawn, programmed/ordinary flight, impacts,
smoke expiry and bomb-round reset) now writes canonical
`ProjectileRuntime` ECS components. `actor.ecsMirror` must use
`syncDynamicEntities(sim,true)` to derive `State::projectiles` as a
one-way legacy/save/network representation, **never** copying stale
State values back onto Runtime. Preserve the original
`syncDynamicEntities(Simulation&)` overload for legacy v9 load/setup,
which is intentionally State→Runtime. New projectile features must
write ECS components/commands, not the State vector. Native proof is
still required; `tests/actor/projectile_spawn.inc` includes a
Runtime=17 / stale-State=777 mirror regression plus deep/COW save and
round-reset fixtures.

## FPS ECS authority migration (PR #7, in progress)

**Current working branch:** `feature/universal-entity-inspector-fps`. PR #8
has been merged as an ancestor into PR #7; do not restore outdated FPS
`ActorModule.cpp` or Inspector sources from the standalone PR #8 branch.

**Mandatory living handoff:** `docs/editor-unification-handoff.md`,
latest FPS stages A–S. After EVERY implementation commit, append the exact
SHA, changed files, behavior, verification status and next action to the
handoff in a separate documentation commit before taking another action.

`actor.ecsAuthority` is an experimental default-OFF storage migration gate.
When ON, full `ActorRuntime`, `ProjectileRuntime`, `LootRuntime` and
`VehicleRuntime` components are canonical between ticks and define
checksum/save v9 entity payloads. `actor.ecsHydrate` creates the ordered
legacy tick workspace; old algorithms not yet migrated still read/write it.
`actor.ecsMirror` commits the tick results to ECS and refreshes read-only
Editor projections. Commands, actor motor and centralized damage already
have direct ECS code paths. **Do NOT call the migration complete.**

Next migrate direct gameplay systems one by one, verify same-tick side-effect
ordering and byte-identical checksums to the default mode, then remove the
temporary State arrays once all uses are gone. Legacy save v9 and network
format must remain compatible until an explicitly versioned migration.
Run `aiverse_actor_tests`, `actor_transport`, checksum replay, sanitizer and
universal Editor tests on the integrated branch before main merge.

## ECS 2.0 experimental work (PR #8)

**Parallel migration coordination (2026-11-18):** another agent is actively
moving RTS and FPS to a universal ECS architecture. Do not concurrently
rewrite RTS/FPS gameplay systems or change legacy world-space `Transform`
semantics from the ECS architecture PR. Keep `Parent`, `LocalTransform`,
`WorldTransform` and `SceneHierarchy` generic under `engine/sim`. Share
the integration contract in `docs/ecs-agent-handoff.md`, and merge/cherry-pick
only verified core changes into the genre migration. Both agents must avoid
overlapping edits to `modules/rts` and `modules/fps`.

For nested gameplay entities and native project object hierarchies, read
`docs/ecs-scene-hierarchy.md` and use `Parent` / `LocalTransform` /
`WorldTransform` with `SceneHierarchy`. Do not reinterpret RTS
`Transform` as local space, or feed float presentation transforms into
deterministic simulation. Keep hierarchy topology generation-safe; rebuild
the derived graph on save/load and update only dirty branches.

For any ECS storage, scheduler, rollback or parallelism change, **first read**
`docs/ecs-agent-handoff.md`. This is the continuously updated handoff for
`feature/ecs-architecture-benchmarks` and PR #8. It contains prior benchmark
results, verified tests, exact commits, limitations and remaining work.
Update it after **each** ECS development step, preserving a clear distinction
between code pushed and tests actually run. Production ECS remains deterministic
Sparse Set; new scheduler/guarded interfaces are opt-in experiments. Do not
enable arbitrary existing RTS/FPS gameplay systems in parallel or merge PR #8
without complete test and lockstep/replay validation.

## Native ECS state registration (2026-11-18)
Native authoritative ECS components/resources MUST register during setup via `Simulation::registerPersistentComponent<T>` / `registerPersistentResource<T>` with stable namespaced ID and positive schema version, plus portable ADL `io(Archive&, T&)`. Save v10 is enabled only when needed; v9 projects remain unchanged. Version mismatches fail closed. See `docs/native-ecs-persistence.md` and `tests/ecs_native_persistence_test.cpp`. Verify native builds and rollback before production adoption.

### Native schema upgrades and transactional load (2026-11-18)
Register exact-version legacy component/resource readers only through `registerPersistentComponentMigration<T>` and `registerPersistentResourceMigration<T>`. Native ECS migration validates the ORIGINAL source field stream against the recorded checksum; never bypass checksums for an upgraded save. Do not hash registered ECS data twice in GameModule::hashState. Disk deserialize now restores Simulation-owned World/RNG/commands/players on invalid input; game-module private derived caches must use `addStateRestoredHook` and remain outside authoritative simulation state. See `docs/native-ecs-persistence.md` and `tests/ecs_native_persistence_test.cpp`. Native execution still requires CI proof.


## Building functional modules (2026-12-05)
Runtime open/close/toggle with speed for doors, gates, operable windows and the sliding roof is ECS state of
`BuildingWorldRuntime`: canonical "building.scenes" v2 (direction + speed added, v1 migration), lockstep
"building.lockstep" v2, derived per-tick `BuildingModuleEventLog`. Do not add a second door state store or
mirror entity; read `moduleStates`/events and issue `makeModuleCommand`. Docs: docs/building-functional-recipes.md
(Runtime functional modules), skill skills/world/aiverse-building-modules, manifest docs/features/building-runtime-modules.json.

## Entity collider shapes (2026-12-14)

`engine/game/ColliderShape.h`: `game::ColliderShape`, a per-entity circle / capsule collision shape for units that
modules create at run time (feature `entity-collider-shape`). Query it through GameState's unit hash
(`forEachColliderNear`, `nearestColliderGap`); do not add another spatial index for it. GPU-TWIN: exempt — per-query gap
of the few shapes the hash returns, no bulk work.

## ECS-only migration E0: declared system access and debt guard (2026-12-14)
Production systems declare access with `engine/sim/SystemAccess.h` (the experimental wave runner in
`engine/experiments` now uses the same type). `Simulation::addSystem(SystemAccess, fn)`, `systemAccess(i)`,
`dependencyWaves()` (report only; step() stays sequential) and the opt-in access audit (`setAccessAudit`,
`accessViolations()`; World records mutable API access through `WorldAccessAudit`, direct `Pool` access is not
seen). The Studio simulation profiler shows declared/undeclared per system. Building `aiverse_engine` requires a Python 3 interpreter and runs `aiverse_ecs_check` even without CTest.
CTest `ecs_only_engine` fails on every finding.
`ecs_strict_gate` verifies all five rejection cases without an allowance file. First adopters: `engine/mechanics/EcsTimedMechanics.h` (5 systems, audited in
`ecs_cross_host_timed_mechanics_test`). Plan E1-E9 and the audit: `docs/agents/ecs-only-audit.md`; manifest
`docs/features/ecs-only-migration.json`.


## ECS-only migration E1.1: player seats are entities (2026-12-14)
`Simulation` keeps no player vector: every seat is an entity with `PlayerInfo`, and the `PlayerRoster` resource maps
slot to entity (`Simulation::playerEntity(slot)`). `players()` returns a non-copyable view in slot order (index,
iterate, `toVector()`; converts to `std::vector<PlayerInfo>`), so existing callers are unchanged. Seat entities are
created before `GameModule::setup`, so module entities start after them. The save stream still writes the seat list;
a load writes it back into the same seat entities. `SimSnapshot::players` is now only an override for staged worlds
(`NativeRestartState`); `saveState` leaves it empty. Module savers count `Simulation::kCorePools` as known pools; the
actor region checkpoint accepts the seat pool and entities beside the ledger. Live edit refuses to remove a seat.

## ECS-only migration E1.2: side economies are components (2026-12-14)
`GameState` has no `players` vector. `PlayerEconomy` is a component on the side entities: the Simulation's seat
entities (slots 1..N); the neutral side (slot 0) owns no seat and keeps its economy in the `NeutralSide` World
resource, so no extra entity shifts module entity indices. `SideRoster` (World resource) maps slot to entity (null for 0). Read and write through `game::sideEconomy(world, slot)`, `game::sideEconomySlots(world)` and
`for (auto& eco : game::sideEconomies(world))` (slot order). The save stream still writes the slot-ordered list
(`ioState(a, w, gs)`); `kSidePools` counts the pool. Editor world tree skips side entities.

## ECS-only migration E1.3: per-side match data are components (2026-12-14)
The per-slot vectors `vision`, `visibleCells`, `fogMemory`, `autoBuilt`, `territoryCells`, `roomCells`, `hand`,
`possessed`, `playerAbilities` left `GameState`. Each is a `Side*` component on the seat entities (`GameState.h`), the
neutral slot's value is the `NeutralSideOf<T>` resource. A feature is active after `assignSides<T>(w, value)`
(`sideCount<T>(w)` = side slots) and off after `clearSides<T>(w)` (count 0), matching the old sized/empty vectors.
Access with `sideOf<T>(w, slot)`. Save streams and hashes keep the old slot-ordered layout through
`gatherSides(w, &T::member)` / `scatterSides`. `Save.cpp` touches the side pools (`kSideComponentCount`).
New per-side match data: add a `Side*` component, never a per-slot vector in a resource.

## ECS-only migration E1.4: per-slot module stores are components (2026-12-15)
`CareerStore::players` → `SideCareer`, `PromptStore::players` → `SidePrompt` (dense, `assignSides`/`sideOf`).
`RaidStore::players`/`receipts` → `RaidPlayer` component (with `receipt`) only on the seats of raid players;
`ServiceLedger::players` → `CustodyPlayer` on the held player's seat, created on first use by `custodyOf(w, seat)`
(persistent component `traffic.custody_player`, ledger v2). Sparse access: `sideIf<T>(w, slot)` (null for slot 0 or a
seat without T) and `sidesWith<T>(w)` (seats with T in slot order). The Career, Prompts and Raid save streams and
hashes keep their former layout. `Save.cpp kSidePoolList` lists SideCareer, SidePrompt and RaidPlayer
(`kSideComponentCount` = 13).

## ECS-only migration E1.5: more per-slot lists are components (2026-12-15)
`EnvState::fogSeen` → `SideFogSeen` (Environment.h), `MechState::decks` → `SideDeck`, `MechState::allyRequest`
→ `SideAllyRequests{to}` (row of the old [a][b] matrix on side a), `ProgressionStore::magnet`/`kills` →
`SideProgression` (Progression.h). The Mech, Environment and Progression save streams and hashes keep their former
slot-ordered layout (`Save.cpp ioMech` takes the World for that). `kSideComponentCount` = 17.

## ECS-only migration E1.6: match-mode state per side is a component (2026-12-15)
`ModesState` per-slot lists (zone, ruleOn, level, decayTimer, lastStock, lastGain, stats, abilityUses, outcome)
are one `SideMatch` component on the seat entities (ModesData.h), neutral side in `NeutralSideOf<SideMatch>`.
Active when the rules have modes (`sideCount<SideMatch>` > 0; was `stats.empty()`). `ioModesState` and
`hashModes` keep the former layouts ([slot], [rule * slots + slot], [levels entry][slot], [slot][stat]).
`kSideComponentCount` = 18.

## ECS-only migration E1.7: hero pilots are components on the seats (2026-12-15)
`DirectControlStore::pilots` → `DirectControlPilot` component on every seat entity (neutral slot 0 in
`NeutralSideOf<DirectControlPilot>`); `DirectControlStore` stays as the active marker. Access with
`sideOf<DirectControlPilot>(w, slot)` / `sideCount`; dense loops over all slots with `allSides<T>(w)` (GameState.h).
Hash and save keep the slot order. `kSideComponentCount` = 19. E1 is complete; the strategic layer
(`Strategic::treasury_`, an object outside the World) moves to E3, trigger fired/edge to E5, Commerce to E2.

## ECS-only migration E2.1: field-operation unit state is components (2026-12-15)
`FieldOpsStore` sorted lists `selfDestruct`, `stocks`, `runs` → `FieldSelfDestruct`, `FieldStockpile`,
`FieldAttackRun` components on the units; the store keeps only the wind. Order-sensitive passes, hashes and saves use
`entitiesByIndex<T>(w)` (entity index order = the old sorted order) and `ioByIndex<T>(a, w, fields)` (GameState.h).
`Save.cpp kModulePoolList` counts module per-unit pools (`kModuleComponentCount`). New per-unit module state: a
component, never a "sorted by entity" vector in a store.

## ECS-only migration E2.2: encounter bosses, adds and mobs are components (2026-12-15)
`EncounterStore::bosses/adds/mobs` (sorted by packed handle) → `EncBossState`, `EncAdd{boss, phase, wave}`,
`EncMobState` components on the units, without the mirrored `entity` field; the store keeps casts and the schedule.
Ticks, hash and save walk them with `entitiesByPacked<T>(w)` (the former order). `kModuleComponentCount` = 6.

## ECS-only migration E2.3: raid interactions, progression units and blizzard health are components (2026-12-15)
`RaidStore::uses` → `RaidUse` on the interactable, `ProgressionStore::units` + `find()` → `ProgUnit{player, slot,
bearer}` on the unit, `EnvState::units` (by entity index with a generation check) → `EnvBlizzard{blizzard, resist}`
on the unit (it dies with the unit, so the generation check is gone). Raid and progression hash / save walk
`entitiesByPacked<T>`, the blizzard `ioByIndex<EnvBlizzard>`. Look up with `world.tryGet<ProgUnit>(e)`.
`kModuleComponentCount` = 9.

## ECS-only migration E2.4: arsenal crates and nature-fall plant bindings are components (2026-12-15)
`ArsenalStore::crates` → `ArsenalCrate{kind, respawnAt}` on the pickup unit (save `ioByIndex`, hash per entity
index). `NatureFallHostState::bindings` → persistent component `NatureFallPlant` ("world.physis_nature_fall_plant"
v1; resource "world.physis_nature_fall" is v2 without the bindings); a load validator rejects one plant bound to two
entities. Look up with `natureFallPlantOf(world, e)`. `kModuleComponentCount` = 10.

## ECS-only migration E2.5: traffic cars, people and used cars are components (2026-12-15)
`TrafficStore::cars/people/used` → `TrafficCar`, `TrafficPerson`, `TrafficUsedCar{since}` components on the vehicles
and pedestrians. `TrafficCar` / `TrafficPerson` keep `e` (their own entity) because the records are passed alone to
many helpers; `gatherByIndex<T>` / `scatterByIndex<T>` (GameState.h) stream them in the former list layout, and
`byIndex<T>(w)` walks them in ascending entity index, re-fetching each step. A car record used to outlive its
destroyed entity so that the next traffic tick dropped its call: now the death pass calls `Traffic::unitDied`, which
keeps a copy in `TrafficStore::gone` until that tick. `kModuleComponentCount` = 13.

## ECS-only migration E2.6: mode point counters are components; E2 closed (2026-12-15)
`ModesState::pointProduced/pointKills` (by entity index, no generation: a reused index inherited the old counts) →
`ModePointStats{produced, kills}` on the garrison point, added on first count (pointStats controllers only), reset
on capture, gone with the point. Save `ioByIndex`, hash per entity index. `kModuleComponentCount` = 14.
Left for E3 (derived caches inside the GameCore host, rebuilt from the world): `GameCore::gatherCount_` and the
incremental Vision cache entries. Commerce accounts are records by account id, not per entity: no move needed.

## ECS-only migration E3.1: sensors and prompts leave GameCore (2026-12-15)
First GameCore split step. The `Sensors` and `Prompts` subsystem objects (owned by GameCore, reached through
`GameHost::sensors()/prompts()` virtuals) are gone. Sensor rules are the resource `SensorRules` (set only when the
rules enable sensors, erased otherwise); radar, sonar and jammer sources are gathered per query as `SensorContacts`.
Use free functions from `engine/game/Sensors.h`: `setupSensors`, `sensorRules(world)`, `onRadar`, `radarBlips`,
`radarTargeting`, `radarTracked`, `weaponHitsTarget`, `anyWeaponHitsTarget`. Prompts are free functions in
`engine/game/Prompts.h` over the existing prompt store resource: `setupPrompts`, `promptStore`, `promptCommand`,
`hashPrompts`, `ioPrompts`, `promptOf`, `promptPicks`, `showPrompt`, `closePrompt`. Save layout and hash are unchanged.
GameHost virtual count 39 → 37.

## ECS-only migration E3.2: careers leave GameCore (2026-12-15)
The `Career` subsystem object (GameCore `career_`, `GameHost::career()` virtual) is gone. The rules are the resource
`CareerRules` (set with `CareerStore` only when the rules have "careers"); progress stays `SideCareer` on the seats.
Free functions in `engine/game/Career.h`: `parseCareers`, `setupCareers`, `careerRules(world)` (null: no careers),
`careerCommand`, `hashCareers`, `ioCareers`, `careerIndex`, `careerProgress`, `careerRank`, `careerHasPerk`,
`careerJoin`, `careerLeave`, `careerAdd`, `careerSave`, `careerLoad`, `careerClear`. Save layout and hash unchanged.
GameHost virtual count 37 → 36.

## ECS-only migration E3.3: commerce leaves GameCore (2026-12-15)
The `Commerce` subsystem object (GameCore `commerce_`, `GameHost::commerce()` virtual) is gone. The rules are the
resource `CommerceRules` (set with `CommerceStore` only when the rules have "commerce"). Free functions in
`engine/game/Commerce.h`: `parseCommerce`, `setupCommerce`, `commerceRules(world)` (null: no commerce),
`commerceStore`, `commerceCommand`, `tickCommerce` (the "commerce" system), `hashCommerce`, `ioCommerce`, and the
`commerce*` queries / actions. Functions that pay money, spawn a car or ask the hero / arsenal take the `GameHost`
(`commerceRefusal`, `commerceAct`, `commerceFine`, `commerceSellOut`, `commerceVisit`) until those subsystems leave
GameCore too. Save layout and hash unchanged. GameHost virtual count 36 → 35.

## ECS-only migration E3.4: arsenal, field operations and raids leave GameCore (2026-12-15)
The `Arsenal`, `FieldOps` and `Raid` subsystem objects and their `GameHost` virtuals are gone (35 → 32).
- Arsenal: resource `ArsenalRules` (now also holds the derived `preciseCadence`), functions `setupArsenal`,
  `arsenalRules`, `arsenalStore`, `arsenalHand`, `arsenalIsCrate`, `arsenalCommand`, `tickArsenal`, `hashArsenal`,
  `ioArsenal`, `arsenalNeutralKill`.
- Field operations: the former members are the resource `FieldOpsRules` (present only when a repair / reclaim /
  selfDestruct / ambient / type block is used); functions `setupFieldOps`, `fieldOpsRules`, `fieldOpsDef`,
  `fieldOpsCommand`, `tickFieldOps`, `fieldOpsEconomy`, `fieldOpsAssistMult`, `fieldOpsCastReady`, `fieldOpsOnCast`,
  `fieldOpsRunReclaim`, `fieldOpsStockpile`, `fieldOpsSelfDestructAt`, `fieldOpsWind`.
- Raid: resource `RaidRules` is set at setup even without the "raid" block (raider queries use it); `raidActive(w)`
  says whether raids run. Functions `setupRaid`, `tickRaid`, `raidCommand`, `isRaider`, `raidersOf`, `raid*`.
Functions that pay, damage, spawn or ask other GameCore subsystems take the `GameHost`. Save layout and hash unchanged.

## ECS-only migration E3.5: progression, encounters, environment, grid fields, traffic, driving, direct control leave GameCore (2026-12-15)
The seven subsystem objects and their `GameHost` virtuals are gone (32 → 25). Each keeps its parsed rules in a world
resource present only when the game uses the block: `ProgressionConfig`, `EncounterConfig`, `EnvironmentConfig`,
`GridFieldsConfig`, `TrafficConfig`, `DrivingConfig`, `DirectControlConfig` (read through `progressionConfig`,
`encounterConfig`, `environmentDef`, `gridFieldsData`, `trafficData`, `drivingData`, `directControlRules`; null when
off). Heavy read-only data is behind `shared_ptr` so snapshots share it. Logic is free functions named after the
subsystem (`setupX`, `tickX`, `hashX`, `ioX`, `xQuery`). Save layout and hash unchanged.

## ECS-only migration E3.6: GameCore keeps no world data (2026-12-15)
Routes and the multiscreen view are `RoutesConfig` (`routesData(w)`), the map's placed entities are `MapPlacement`
(`mapPlaced(w)`, replaces `GameCore::mapPlaced()`), the GameCore systems' working buffers are `CoreScratch`
(`coreScratch(w)`, never hashed or saved), and the match rules are also the world resource `RulesConfig`
(`gameRules(w)`; GameCore shares the same object, live tuning swaps in a copy). Save layout and hash unchanged.
The strategic campaign (`Strategic.h`) is its own World: provinces, armies and factions are entities
(`CampaignProvince` / `CampaignArmy` / `CampaignFaction`), campaign data is the `CampaignState` resource, and the
former `StrategicGame` methods are free `campaign*` functions; campaign JSON and checksum unchanged.


## ECS-only migration E3.9: access discovery, GameCore systems declared (2026-12-15)
`Simulation::setAccessDiscovery(true)` (or `AIVERSE_ECS_ACCESS_DISCOVERY=<file>` for every Simulation in a process)
records per system name what it really touched, declared or not: `discoveredAccess()` gives reads, writes, resource
reads/writes and `structural` (create/destroy/add/remove). `WorldAccessAudit` now also sees const reads
(`has`/`tryGetConst`/`eachExistingConst`/`countExisting`/`resourceConst`), structural calls, `setResource` /
`eraseResource`, and keeps typeid names while attached. `tools/ecs/declare_access.py <file> --undeclared` merges the
file and prints the `SystemAccess` builder per system; review it against the code (rare branches the runs missed) and
keep the access audit on in a test. A mutable call that only reads (`resource<T>()`, `get<T>()`, `each<T>()`) counts
as a write: switch it to the const API to declare it as a read. CTest `ecs_system_access` covers discovery.

## ECS-only migration E3.10: triggers, modes, AI seat rules, vision cache leave GameCore (2026-12-15)
World resources: `TriggersConfig` (`triggerSet(w)`), `ModesConfig` (`modesRules(w)`), `AIPlayersConfig`
(`aiPlayerRules(sim, slot)`), `VisionScratch` (derived, never hashed or saved). Read-only config is shared with
GameCore's Lua bridge through one `shared_ptr`. New per-seat data that is not saved goes in a resource: every
component pool must be listed in the save's pool lists (`Save.cpp`). Handoff `docs/agent-handoffs/ecs-only-migration-e3-10.md`.

## ECS-only migration E4.1: each native module tick is a declared system (2026-12-16)
`NativeModules::load` registers one system `native.<id>` per module (rules.json order) instead of the undeclared
`nativeModules`. Its access is `NativeModule::tickAccess()` (a `std::optional<SystemAccess>` member set in the module's
constructor, not a virtual: `virtual_sim` debt must not grow) plus the host's `NativeStore` write and ordered effects;
`nativeOpsAccess(NativeOps)` builds the sets of GameCore operations (`World` = union of the orders, scripts, triggers,
weapons, projectiles and death declarations). No declaration = `NativeOps::All`. Lua twins copy the C++ module's
declaration. `lua_port_parity` runs every ported genre/demo project with the access audit on. Handoff
`docs/agent-handoffs/ecs-only-migration-e4-1.md`.

## ECS-only migration E4.2: native gameplay hooks become data and events (2026-12-16)
The eight gameplay hooks of `NativeModule` (speed, send, damage, death, assault, defeat, garrison growth, upgrade
order) are gone. Game code writes components the built-in systems read: `SpeedModifier` (stat), `SendGate`
(`canSend`), `DamageTaken` (`dealDamage`), `DefeatGuard` on a seat entity (`defeatAllowed`), `GarrisonGrowthMod`
(garrison growth), `UpgradeModifier` (upgrade orders); deaths and assaults are events (`kEvDied`, new `kEvRemoved` for
silent removals, `kEvAssault`). The six components are at the end of `Save.cpp` kPools (save version 18, written only
while used: `usesGameplayData`) and in the state hash section `game.gameplayData` (only when used: other games keep
their checksums). Lua: `game.set_speed_modifier/set_send_gate/set_damage_taken/set_defeat_guard/set_garrison_growth/
set_upgrade_modifier`. A Lua twin defining a retired hook function is refused. Left: `kHookScene` (presentation, E7)
and `kNativeHookCommand` (E4.2b, command phase as systems). Handoff `docs/agent-handoffs/ecs-only-migration-e4-2.md`.

## ECS-only migration E4.2b: the command phase is a declared system (2026-12-16)
`Simulation::stepWithInput` runs the tick's command loop (player commands, rules commands, native `filterCommand`,
LivePatch replays, shared commands) through `runSystem` as the system `commands`, before the tick systems. The game
module declares its access with `Simulation::setCommandAccess` (GameCore: `coreSystemAccess("commands")` = every
GameCore operation, `NativeOps::All` plus orders); `commandAccess()` returns it. The access audit and discovery now
cover the command phase, the last world mutation path outside systems in a GameCore match. Hosts that declare nothing
(HostSystems games) run it undeclared. Handoff `docs/agent-handoffs/ecs-only-migration-e4-2b.md`.

## ECS-only migration E4.3a: Lua state lands in components every tick (2026-12-16)
Games with their own scripts get the system `scripts.flush` right after `scripts` (GameCore.cpp, access in
GameCoreAccess.cpp: write `ScriptData`, resource `ScriptStore`). It runs `ScriptEngine::flush` each tick, so the
`state` table and every touched `game.data(h)` table are in `ScriptStore` / `ScriptData` at the end of the tick: the
components are the authority and the VM's tables are a cache (the epoch stamp still reloads them after rollback /
load). The flush before checksums, snapshots and saves stays for observers outside a tick and finds nothing to do.
Test `script_g3_state_flushed_every_tick` (replaces `script_g3_state_lazy_flush`). See E4.3b and E4.3c below.
Handoff `docs/agent-handoffs/ecs-only-migration-e4-3a.md`.

## Native and Lua API v2 · component key lookup (2026-12-16)

The first query is game::hasScriptDataKey(const World&, Entity, const char*) in engine/game/Script.h.
Declare a ScriptData read. Lua consults the live table only for pending edits. No new state or ABI change.
See tests/game/script_data.cpp. Existing NativeModule lifecycle signatures remain in use.

## E4.3b · Timer queue and area membership (2026-12-16)

ScriptTimers and ScriptAreaMembership are match components. The first permanent player seat is the storage
anchor, even after defeat. It has no authority over the callbacks. A world without seats uses singleton
resources of the same types. Setup installs one storage location for each type. ScriptStore.scheduleSeat
is a derived handle. No entity is allocated for a timer, handler or script. This keeps unit indices stable.
Script systems declare timer writes where game.after can run. Only scripts updates area membership.
Save.cpp ioScripts streams both components in their original positions. ScriptStore::hash reads them in
the same order. No new bulk computation. Existing timer insertion and area set difference are unchanged.
See tests/game/script_data.cpp and docs/agent-handoffs/ecs-only-migration-e4-3b.md.

## Native and Lua API v2 · Player reads (2026-12-16)

game::playerInfoAt in engine/game/Script.h reads PlayerRoster and PlayerInfo from a const World.
Lua player, player_alive, team and player argument validation use this lookup. players iterates
ConstPlayerList in seat order. game.player reads the optional economy through the const overload.
Tests in tests/game/script_data.cpp cover a read-only system, wide integers, recycling, snapshots
and disk. Existing hostility rules and native lifecycle signatures stay with their owners.

## Native and Lua API v2 · Query surface, 2026-12-16

GameQueries.h exposes match rules, side relationships, map, territory, ability and lane queries.
ScriptCommandsConfig shares the immutable definitions with ScriptEngine. Cooldowns now live on player seats. Bound queries do not dereference Vm::module. Stats, commerce and raid operations
still call GameHost for their existing modifiers and policy. Actions and native lifecycle are separate.
Use tests/game/script_queries.py for the registration audit and paired headless benchmark.
The queryBindings fixture calls the game table from two VMs with no game module pointer.

SIMD and GPU scope. Unit filtering joins sparse handles, pending Lua keys and ordered bucket writes.
Lane matching produces variable-length, offset-ordered results and a single polyline uses an ordered Real sum.
These are synchronous lookups and VM control with data-dependent ordering. No new numerical kernel.
The match probe at 120 seconds on Mac arm64 used seven alternating pairs, 430 ms vs 427 ms median
at checksum 5f5331f70130c008. This is within run-to-run variation.

## E7 · Presentation history, 2026-12-16

The adapter in engine/view/game/GameView.cpp uses engine/view/SceneHistory.h for two detached ECS
pools. Their keys are the existing simulation entities. No duplicate entity allocator or authoritative
view state. Pool::hasEntity checks dense generation before reuse. An observed restore revision resets
both histories, even on a same-tick rewind. Keep one GameScene per simulation. Renderer3D and its
selection, scheduling and GPU lifetime remain with the independent render owner.
SIMD and GPU exemptions are sparse per-handle updates, sequential history and infrequent swap removal.
Position interpolation, facing normalization, wheel pose calculation and shaders are unchanged.
The Mac arm64 storage benchmark compared a map and a pool over 8192 entities for 64 ticks. Nine pairs
gave 2268 and 1757 microseconds median. This measures storage only.

## E6.1 · Voxel world ownership, 2026-12-16

VoxelHost::setup installs one voxelgame::State in the match World. Its world member owns the chunks.
Resolve the resource again after loadState. Snapshot, disk restore and host checksum all use this owner.
Both the command phase and the voxel tick declare ordered State writes. The tick consumes simulation RNG.
Server replication reads State. The client's VoxelWorld is a local mirror used by lighting and prediction.
Do not register a second chunk owner. Host content and the generator are setup data. The resource still
contains players and mobs as records. This stage only covers voxel world ownership and system access.
No archive, message format, bulk kernel or SIMD/GPU implementation changed.
See games/voxel-sandbox/tests/game_tests.cpp and docs/agent-handoffs/ecs-only-migration-e6-voxel.md.

## E6.2 · Fixed-manifest Box3D scene, 2026-12-17

The standalone physics::World owns one registry for its fixed scene. Its RigidBody and Collider
share one entity. Joint endpoints use entity handles. JointInfo shares the joint entity.
Box3DBackend holds the native world handle and clock. The solver retains contact caches.
World::readPool reads existing dense order. Pool::contiguousData returns null for paged snapshots.
The physics registry never switches to paged storage. Scene order and the recording format stay
unchanged. Read engine/physics/World.h and docs/physics.md before borrowing IDs across restores.
This stage changes storage and handle binding only. The solver, joint arithmetic and SIMD/GPU
paths are unchanged. See docs/agent-handoffs/ecs-only-migration-e6-physics.md.

## E4.3c and E4.1b · command state and typed systems

The only scheduled publication is scripts.flush immediately after scripts. Both run while gameplay is
paused. A new dirty interval has its own stamp, including callbacks in the same tick. The Lua stream
still writes slot zero and every seat in order. ScriptCooldowns starts on all seats together. Only
games without a user Lua stream need v19 once a cooldown starts. The old native-only stream had no
deadlines. Loading it clears any existing deadlines. No allocator change.

NativeSystem.h binds static handlers to the existing native factory. Typed state belongs to the
persistent ECS registry. The generated resource goals project their old immutable settings on demand.
Mixed games keep legacy module indices. Typed systems have no legacy twin or hot code target.
Tests in tests/game/native_system.cpp and tests/game/script_data.cpp cover both paths.
SIMD and GPU exemptions apply to setup, callback dispatch, serialized IO and the sequential hash.
The victory test reads a single seat and a single stock value. No bulk solver or rendering change.

### E5.1 · Painted regions · 2026-12-16

A painted letter yields one permanent MapRegion entity after authored placements.
MapGrid::region stores the slot or −1. GameState::regions contains only ordered
entity handles. Read through mapRegion(world, state, slot) or regionsOwned.
Claims, capture, supply, construction, AI, triggers and HUD share the component.
The editor exposes a read-only world row. Authored map JSON is unchanged.

Save v19 appends MapRegion after the gameplay pools on painted maps. On load
validate the tile partition, names, neighbours, ownership and slot coverage,
then rebuild handles. In older archives the allocator can already use the
indices seen at setup. Allocate fresh entities and verify that archive with
its owner-only hash. The current checksum includes identity and topology.
The legacy test constructs the previous wire layout in memory and occupies
a setup index before loading. No historical binary or golden was replaced.

GPU-TWIN and SIMD scope covers no new bulk kernel. This is setup parsing with
ordered, irregular adjacency inserts, archive I/O, and lookups for at most
256 region keys. Existing tile processing, simulation cadence, Lua timers and
area membership are unchanged. See tests/game/map_regions.cpp.

### E5.2 · Trigger rectangles · 2026-12-17

MapZone owns each named or inline trigger rectangle, MapZoneIndex holds
slot-ordered references. Resolve runtime geometry through mapZone(world,
slot). TriggerSet stays immutable as parsed input for name resolution and
validation. Lua filters and area events, campaign actions, hazards, target
filters and the overlay read the entity. The zone component is independent
of the per-handler lists of occupants and the Lua scheduler.

Save v20 supersedes the internal E5.1 v19 draft. The parallel Lua change
reserves v19 for native command cooldowns. Maps with neither scene component
keep the previous version selection. Both pools participate in the hash,
the generic archive and WorldInspect. The v20 reader validates names,
bounds, slot ownership and entity generations before installing the index.
For legacy saves it allocates zones after restoring units and regions and
checks the former hash. nonSceneSavePoolCount() exposes the archive's count
of pools intentionally omitted from the scene tree.

This is setup, persistence and indexed lookup. Existing rectangle tests
and ordered event dispatch are unchanged. No new bulk or simulation kernel.

### E5.3 · Scripted waves · 2026-12-17

The authored map list now creates one MapWave entity per entry, after the
units and painted regions. GameState::waves holds handles in authored order.
Read mapWave(world, state, slot) or query MapWave directly. The waves system
writes the progress field on that same entity. Authored routes, spawn
recipes, slot, owner and repeat settings survive rollback and disk loading.
GameState::wavePlayers still identifies sides excluded from normal defeat,
including explicit player flags without scripted spawns. Lane spawners and
Lua event timing are unchanged.

Maps with scripted waves select save v21, ahead of the v20 region and zone
selection. Earlier lists are decoded after restoring the allocator. The
new archive hashes the wave handle, recipe, route and progress. Source
verification for old saves excludes the new wave section. A bad roster,
definition mismatch, impossible finite repeat count or cross-type handle
fails the whole load. Repeated reads in the inspector share the same world.
The new code is archive I/O, setup and ordered control flow, with no new
bulk algorithm. See tests/game/map_waves.cpp.

## E4.4–E4.5 · Local input and project rules · 2026-12-17

ComputerPlayerState on the E8 seat owns the extension by value. makeAIController binds a typed
update and archive operation to the registered kind. Validate without a World during rules parsing.
On setup install immutable configuration into the World. A match snapshots the kind descriptor,
so further registrations do not invalidate borrowed pointers in a running match. Keep the producer
outside the simulation tick. Only submitted commands enter lockstep, checksums and replays.
Keep v4 local sidecars separate from v19 native command deadlines and v20 region and zone records.

NativeSystem::ported exposes the old ordered scalar fields only during archive IO and hashing.
Only bounded fields can be restored. Configuration must agree with setup. Modules that already
register systems and persistence can use NativeSystem::installer and keep the empty v1 payload.
GPU-TWIN and SIMD exemptions cover registration, one-seat dispatch, archive IO and ordered hashing.
The decision algorithms, event order and numeric operations remain unchanged.

## E6.3–6.6 · Runtime ownership, 2026-12-17

Dynamic Scene resolves wire generations to live SceneBody and Collider entities.
Box3DBackend holds the solver and clock. Joint teardown follows its endpoints.
A failed JSON load also removes new joints between pre-existing endpoints.
Scene supports authored reload. Use fixed-manifest World for solver seed restore.
RagdollBone indexes the immutable binding on the same entity as RigidBody.
Sample after stepping or restoring. Never retain a native body handle across restore.

BuildingCirculationEcsScene binds controllers to BuildingLiftCabin entities in the
caller World. Detached controllers serve standalone hosts and isolated preflight.
BuildingLiftPassenger lives on the actor. BuildingLiftRiderIndex on the lowest
feature is an ordered lookup rebuilt from checked passenger bindings on load.
Only recovery preserves cabin IDs during detach. Native saves add the registered
building.lift.cabin v1 identity alongside the existing checkpoint payload.
Pre-registration saves have a different schema count and fail strict native load.
The registry checks schema count before invoking any per-version migration.
The existing authored BLCP envelope is unchanged.

ClothSystem updates ClothState only in a presentation World. Immutable grids are
shared and the capsule history owns its values. Both standalone and ECS CPU
paths call the same XPBD step. External GPU state remains with the GPU solver.
No physics arithmetic or shader ports are part of this ownership change.
See docs/agent-handoffs/ecs-only-migration-e6-runtime.md for focused checks.

## ECS control and I/O in the GPU twin catalog

| Catalog ID | CPU entry | Reason for exemption |
|---|---|---|
| `game.vehicle_dispatch` | `engine/vehicles/VehicleSystems.h` | Input selection and collision dispatch run in entity order. Earlier contacts can alter later input. |
| `audio.emitter_lifetime` | `engine/audio/AudioEmitter.h` | Emitter lifetime and position updates issue individual host mixer commands. |
| `audio.speech_queue` | `engine/audio/SpeechPlayer.cpp` | Serial queue control and asset recency updates. The speech renderer is unchanged. |
| `game.seat_dispatch` | `engine/game/AIControllers.h` | Single-seat input dispatch and sidecar I/O. |
| `game.native_archive` | `engine/game/NativeSystem.h` | Ordered archive I/O dispatches one field at a time. |
| `render.motion_frame` | `engine/render/MotionFrame.h` | Host bookkeeping for the existing GPU motion passes. |
| `game.cast_lifetime` | `engine/game/Encounters.h` | Allocate and retire cast handles in stable order. Attack evaluation is unchanged. |
| `game.trigger_registration` | `engine/game/Triggers.h` | Initialize fixed handler slots and read indexed flags. |
| `game.flash_lifetime` | `engine/view/game/GameFlashLights.h` | Maintain up to 512 live flash handles and submit existing lighting parameters. |
| `render.model_submission` | `engine/render/Renderer3DSubmission.cpp` | Optional per-draw command diagnostics and sparse cache lifetime checks run on the submitting thread. |
| `game.attachment_order` | `engine/view/game/EntityHierarchy.h` | Host attachment ordering and cycle rejection depend on the parent chain. |
| `game.sprite_lifetime` | `engine/view/game/Game2DView.h` | View lifetime decisions precede sprite submission. |

### E4.5 · structured compatibility records

NativeSystem::encoded uses the existing module's version. Decode to a copy and require exact
re-encoding before installation. Keep one typed runtime state. An optional hashEncoded streams
the same keys in sorted order. The v4 strategy example uses the binary library codecs directly.
The v8 workshop only projects its live fields and merges them with immutable startup records
for checksums. GPU-TWIN and SIMD exemptions cover archive IO, sorted map traversal and serial
hash dependencies. This stage preserves existing library algorithms and changes storage only.

| `render.scene_history` | `engine/view/SceneHistory.h` | View and SpectraFX share the source join in `engine/core/SceneRows.h`. Full source keys and optional slots identify private presentation entities. Host lifetime and lookup control is scalar. Existing lighting, animation and overlay computations are unchanged. |

### E5.4 · Derived entity rows and planet drift · 2026-12-17

Orders remain authoritative for harvesting. CoreScratch uses a detached
Pool<uint32_t> keyed by the node handle. Count only live targets in the
harvesting state. Rebuild on demand after a tick or restore, including
loads at the same tick. The orders pass invalidates pre-step observations
and records each newly admitted worker immediately. A field harvest
without a target has no node occupancy.

VisionScratch holds a detached observer pool. Generation changes discard
the prior row and its lists. The existing token invalidates shared cache
contents on divergence after a restore. Tile dirtiness, ground height,
blockers, rays, and visible-cell order retain their original semantics.
Neither pool allocates simulation entities, participates in the hash or
adds a disk section. These are sparse handle lookups and cache lifetime
control. No new or moved SIMD or GPU kernel.

Planet drift reads GameState, RulesConfig, Mobile, Unit, WaterDrifterComponent,
WaterSphereComponent and WaterSphereWavesComponent. It writes only Transform
and keeps the original boat and debris passes before the probe system.
See tests/game/ecs_derived.cpp and the E5 handoff.

## E6.4.4 · Shared toolkit include paths

The building, ARCHON, voxel and gameplay helpers move together to `engine/toolkit/`.
Replace the include prefix only and preserve namespaces, algorithm owners and relative
includes. Verify the pinned Medical and Hospital sources as well as current consumers.
