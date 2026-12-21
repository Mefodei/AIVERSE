# AIVERSE — universal ECS mechanic composition

**Normative engineering specification (2026-11-18).** The engine is not a bundle
of isolated RTS, FPS, RPG and racing implementations. A game is a configurable
assembly of ECS **components** (state) and **systems** (behavior). A "genre" is
a preset of systems, settings and presentation, never an eligibility gate for a
mechanic.

Read with `AGENTS.md` and
`skills/workflow/aiverse-new-mechanic/SKILL.md`. This document overrides
older instructions saying every new mechanic belongs in
`modules/rts/Rts<Mechanic>.cpp` or requires `GameCore&`.

## Required shape

| Artifact | Responsibility | Contract |
| --- | --- | --- |
| Component(s) | Authoritative, persistent data | Data-only; fixed-point and integer values; stable Entity references; deterministic serialization/checksum; no world or renderer pointers |
| Policy/algorithm | Reusable calculation | Pure (or explicitly provided RNG/collision inputs); no dependency on genre modules, graphics, OS, Lua, or global state |
| ECS system(s) | Feature/stage execution | Explicit read/write/resource and structural access; deterministic order; stages and barriers; skip Entities missing required components |
| Configuration | Feature enablement and tuning | Optional validated rules; stable defaults; game can combine the feature with anything else |
| Event/command adapter | Effects on other mechanics | Typed events or deterministic deferred commands, never hidden cross-system mutations |
| Host adapter | Backward compatibility | Small bridge from legacy RTS/FPS save/net/editor APIs; no duplicated core algorithm |
| Tests and docs | Proof of reuse | Two independent GameModules, combined-systems fixture, stable checksums, rollback, save/reload, editor/native consumer and performance |

Component definitions and systems must live in a shared
`engine/` or `libraries/include/aiverselib/` API (depending on ownership).
Projects can register systems through public targets, without linking
`aiverse_game` or `aiverse_actor` merely to call a common mechanic.
`AIVERSE::libraries` and `AIVERSE::gameplay_native` are the existing
public CMake entry points. For a simple generic adapter, see
`engine/mechanics/EcsMechanicSystems.h`.

A system must **not** assume an Entity is a soldier or a player. It should
depend on `Position`, `Velocity`, `Health`, `WeaponState`, etc., and on
capabilities expressed by the presence of those components. Components such
as `Parent/LocalTransform/WorldTransform` are also available to every genre.

## Reference pattern: shooting in any game

The same shared flight system must serve a first-person rifle, an RTS artillery
piece, a turret on a racing car, a homing missile, and a magic projectile:

```text
Input / AI / trigger
  -> WeaponLaunchSystem
      Reads: WeaponConfig, WeaponState, Transform, Team, Target
      Writes: WeaponState
      Outputs: deferred SpawnProjectile(command)
  -> ProjectileFlightSystem
      Reads: ProjectileFlight, Target, Position, CollisionWorld
      Writes: ProjectileMotion, Position
      Outputs: ordered ImpactEvent
  -> ImpactResolutionSystem
      Reads: ImpactEvent, DamagePayload, Armor, Health, Team
      Writes: Health and status effects
      Outputs: ordered Hit/Kill/Explosion events
  -> DespawnAndFxSystem
      Consumes: hit/expiry events
      Writes: deferred entity destruction; presentation events only
```

**Components:** `ProjectileFlight` (speed, gravity, turn rate, lifespan,
bounce/penetration, curve/behavior), `ProjectileMotion` (position, velocity,
age, traveled distance), `DamagePayload` (amount, type, radius, status),
`ProjectileOwner` (`Entity` + team/faction), `ProjectileTarget` (optional
generation-safe `Entity` or position). Use data flags/policies for
ballistic, hitscan, rocket/homing, splash and magic effects. Never
`if (genre == FPS)` inside the shared motion algorithm.

Implemented cross-genre ECS flight adapter:
`engine/mechanics/EcsProjectileSystems.h`. It exposes
`ProjectileFlightComponent`, a pluggable `BallisticFlightPolicy`, the
`addProjectileFlightSystem` ECS system and canonical `ProjectileImpactEvent`
records. Register it through the public
`AIVERSE::lib_ecs_projectile_systems` catalog target. Test:
`tests/ecs_projectile_composition_test.cpp` (one system in a shooter host
and a strategy host with matching COW rollback checksums). **This is a flight
stage; legacy RTS/FPS shooting/damage adapters are not yet migrated.**

### Full reusable ECS shooting chain

`engine/mechanics/EcsWeaponLaunchSystems.h` adds the
missing **WeaponLaunch** and **ProjectileSpawn** systems to the existing
ballistic flight / impact / damage libraries:

| Component / resource | Purpose |
| --- | --- |
| `WeaponParametersComponent` | Muzzle speed, gravity, radius, lifetime, interval and direct damage |
| `WeaponStateComponent` | Authoritative magazine/ammo and next allowed firing tick |
| `FireIntentComponent` | One-tick request, origin and direction supplied by input, AI or trigger |
| `ProjectileSpawnQueue` | Deterministically ordered projectile spawn commands and stable shot ID counter |

Register stages in this exact order:

```cpp
#include "engine/mechanics/EcsWeaponLaunchSystems.h"
namespace lg = aiverse::lib::genre;

// Create WeaponParametersComponent, WeaponStateComponent and
// FireIntentComponent on ANY shooting Entity (unit, vehicle, player, turret).
// Create ProjectileSpawnQueue, ColliderEntityIndex and DamageQueue resources.
lg::addWeaponLaunchSystem(sim, "weapon-launch");
lg::addProjectileSpawnSystem(sim, "projectile-spawn");
lg::addProjectileFlightSystem(sim, "projectile-flight",
    [&collision](aiverse::Simulation&) -> const aiverse::world::SpatialWorld& {
        return collision;
    },
    [](aiverse::Simulation& s,const lg::ProjectileImpactEvent& hit) {
        lg::enqueueProjectileDamage(s,hit);
    });
lg::addDamageResolutionSystem(sim, "apply-damage",
    [](aiverse::Simulation& s,const lg::DamageApplied& applied) {
        // Optional ordered score, audio, visual or gameplay event.
    });
```

The launch stage updates ammo/cooldown and only **enqueues** spawn commands.
The spawn stage creates Entities in canonical submission order; the flight
stage moves them with the same `stepProjectile` fixed-point policy and stages
impacts; the damage stage applies health changes with an optional policy.
The engine does **not** inspect whether the projectile came from FPS, RTS,
artillery, a turret, a spellcaster or a drone.

Public target: `AIVERSE::lib_ecs_weapon_launch`. Full composition test:
`tests/ecs_cross_host_weapon_pipeline_test.cpp` (shooter + artillery,
ammo, shot ID, health, COW and rollback). The low-level checks remain
`ecs_projectile_composition_test` and `ecs_cross_host_projectile_test`.
Run them in CTest and in `bash tests/run_ecs_experiment_suite.sh`.

**Limits:** the reusable component pipeline is implemented and not yet used
as the authoritative firing system of existing RTS/FPS gameplay. Guidance,
spread/recoil, targeting, penetration, AoE, reload and status effects need
explicit feature components or supplied policies. Do not add genre branches
to the shared algorithm or claim old FPS/RTS save/network parity until
those adapters and tests exist.

### NEXUS shared incoming damage

Use the optional damage link in `engine/mechanics/EcsDamageSystems.h` with
`AIVERSE::lib_ecs_impact_damage`. Keep one `DamageQueue` resource in the World.
The two participants need live `HitPointsComponent` rows. For example, a guard
can take 25% of incoming damage intended for a protected character.

```cpp
namespace m = aiverse::lib::mechanics;
// During setup, with live protectedEntity and guard handles in world.
world.add<m::NexusDamageLink>(protectedEntity, m::NexusDamageLink{guard, 2500});
// In an ordered hit producer whose SystemAccess includes m::nexusDamageAccess().
const bool accepted = m::enqueueNexusDamage(world, {protectedEntity, attacker, 42, 23});
```

A successful call queues 18 for the original target and 5 for the guard in
that order. Supply each original hit once. Terminal requests never follow a
second link. Run the existing damage resolver afterwards. Each recipient's
mitigation and HP clamp may independently reduce the amount applied. The
conservation guarantee covers the requests at enqueue time. A participant
that dies before resolution is handled by the normal resolver.

A share ranges from 0 to 10,000 basis points. The peer gets the rounded-down
amount, and zero requests are omitted. An absent link, self-link, dead peer,
missing peer health or stale generation sends the full amount to the target.
A positive share needs a non-null handle. An invalid link, missing queue,
insufficient queue capacity, nonpositive hit or ineligible target returns
`false` with the queue unchanged. The caller must handle rejection.

#### Ordered delivery across several links

For repeated deliveries or longer chains, enable a single sequence for all
NEXUS damage producers in the World. Give each original event a positive
64-bit ID in canonical issue order. One option is the tick in the upper
32 bits and a positive per-tick ordinal in the lower 32 bits. Preserve the
ID on retries. Reserve a distinct ID for each hit in a multi-target attack.
The shot ID identifies credit and may be reused across several hits.

```cpp
// Once at setup, alongside the DamageQueue resource.
world.setResource<m::NexusDamageCursor>();
// Include m::nexusRouteAccess() in the ordered producer's SystemAccess.
const auto result = m::routeNexusDamage(world, hit, eventId, 8);
```

On `NexusDelivery::Queued` the cursor advances. An ID at or below it yields
`DuplicateOrStale` even after the queue is drained. Deliver in ascending
order. A later successful event closes any earlier gaps. Reorder packets
before the authoritative barrier. ID zero, a missing cursor, a hop limit
over eight or a rejected route yields `Rejected` without advancing the
cursor or emitting a partial hit. Retry before advancing this stream.

A zero-hop budget keeps the full hit at the original target. On a longer
path each peer receives the forwarded share as its next input. A cycle,
stale destination or exhausted budget leaves the remaining amount at the
current receiver. A ring A → B → C → A with 50% links turns 35 damage into
18, 9 and 8. Recipients that forward 100% still count as visited.

Include both the optional link and cursor in host archive and hash hooks
using `io` (schema 1 each). Restore the cursor, queue, entity allocator and
link rows at the same tick boundary. Existing queue v1 bytes and hosts
using `enqueueProjectileDamage` stay unchanged. No host automatically enables
NEXUS. GPU-TWIN and SIMD exemptions cover one serial event dispatch. Each
hop needs the previous target and remainder, with at most eight lookups of
an outgoing edge. There is no bulk pass. See
`tests/libraries/nexus_damage_tests.cpp`.

### NEXUS movement intent

Use the existing locomotion package independently of the damage package.
After validating authority and assigning movement from Commands or AI, add
a leader reference to the recipient at a structural barrier.

```cpp
namespace m = aiverse::lib::mechanics;
world.add<m::NexusMotionLink>(guard, m::NexusMotionLink{leader});
```

The existing `addLocomotionPolicySystem` samples the leader's original
movement wish, before its own stepMotion call for the recipient. Use the
same input frame for both entities. This transfers direction and magnitude
only. A linked guard still uses its own speed, acceleration, jump intent,
ground and ceiling contacts. Reciprocal links exchange the two original
wishes in either iteration order. Invalid or absent leader input and stale
generations fall back to local intent. Removing the link resumes the
recipient's held input and leaves damage links alone. The movement owner
still handles collision and transforms. GPU-TWIN and SIMD exemptions cover
the single conditional input lookup. No new bulk motion computation runs.

Persist each optional link using schema 1 and archive the owning motor
state, commands and contacts with the same snapshot. A host that opts into
new schema IDs must plan its own migration. The cross-host test in
`tests/libraries/nexus_channels_tests.cpp` uses test-local field layouts,
the public Simulation save pipeline and the existing damage resolver.

### OATH commitments and effect ownership

Use the tag-conditions package and `aiverselib/systems/Oath.h`. One optional
OathState row holds up to four commitments on the bearer. For example, a hero
can gain an arrow ward while remaining unarmed. The host resolves the tags
and validates who may issue the command.

```cpp
namespace o = aiverse::lib::systems;
// The host has already attached an OathState component on the hero.
auto& state = world.get<o::OathState>(hero);
o::OathRule rule{11, 7, 600, {heroTag, 0, 0}, weaponTag, weaponTag, arrowWard, 41};
const bool accepted = o::acceptOath(state, rule, tick, bearerTags, equippedTags);
// At the inventory barrier once per tick, including ticks with no actions.
const auto changes = o::settleOaths(state, tick, actions);
```

Accept before processing that tick's confirmed item actions. Reserve nonzero
group IDs for mutually exclusive commitments. Each entry freezes its accepted
terms. An expired or cancelled slot is available for reuse on the next tick.
Only committed equip or use events qualify. Forced equipment changes and
failed attempts leave the commitment intact. The host gathers up to 64 events
for one bearer per tick and passes one batch in canonical order. An invalid
batch returns an empty optional and leaves the component unchanged. Do not
advance the producer until a valid batch has been submitted.

Expiration wins on the exclusive end tick. Earlier, breach wins over
cancellation. Apply each nonzero consequence from the returned changes once,
in acceptance order, at the existing effects barrier. Derive only the oath
contribution with `oathRewardTags` after settlement. Combine with external
grants in the existing damage or stat policy. No other effect is removed.
The example ward blocks arrow damage in the test host only.

Declare OathState writes for command and settlement systems and reads for
reward consumers. Include the v1 component in the host archive and hash.
Save after settling actions and applying consequences. GPU-TWIN and SIMD
exemptions cover ordered control decisions over at most four commitments
and one bounded event batch per invocation. No new bulk simulation pass.
See `tests/libraries/oath_tests.cpp` for the native example and edge cases.

### FORENSICS investigation records

Use `aiverselib/world/SocietyForensics.h` from the existing World Processes
owner. Attach a private `society::ForensicFile` component to a tracked item.
The inventory owner validates a transfer. After IMPRINT samples the location
at the same tick, the authoritative system appends its confirmed action.

```cpp
namespace s = aiverse::society;
const bool recorded = s::recordCustody(world, item,
    {1, tick, previousHolder, thief, thief, cell, s::TransferKind::Theft});
const bool claimed = s::recordClaim(world, item,
    {topic, 1, witness, accused, s::ClaimKind::Accusation});
```

Record a planted item as a later Plant transfer. Historical handles retain
their generations. Event IDs strictly increase per item. Each event starts
with the preceding holder. Each file accepts at most sixteen transfers and
sixteen statements. A full file rejects new records without losing the old
ones. Check the return values. Resolve committed facts at a single ordered
barrier. Use custodyAccess() for recordCustody, read Person and write
ForensicFile for recordClaim, and read both for investigate.

Allocate one single-bit SOCIETY topic for every original statement, unique
across the entire host knowledge domain while it can be retained. Use
existing messages, trust and disclosure scopes for propagation. Forward
the same topic on retelling. One origin contributes at most once to an
incident and suspect pair. The host must authenticate the original witness.
The server binds the viewer to the requesting seat. The private file
and its schema 1 archive must stay outside client snapshots.

Only known accusations and contradictions influence investigate. A known
access denial contradicts the accusation. An alibi does so when the lower
travel bound from the host navigation owner exceeds the available time.
The score is 1000 times accusations divided by one plus all contributing
claims, rounded down. The extra vote represents uncertainty. A game can
use a disputed result to withhold punishment. There is no automatic verdict.
Missing knowledge and missing incidents return the same empty result.
GPU-TWIN and SIMD exemptions cover ordered admission, archive checks and
permission filtering for one bounded item. No new spatial solver or bulk
pass is involved. See `tests/libraries/forensics_tests.cpp`.

### Shared ECS impact and damage stage

`engine/mechanics/EcsDamageSystems.h` builds on the same
`ProjectileFlightComponent` and `ProjectileImpactEvent` rather than making
separate shooter/artillery damage solvers.

- `HitPointsComponent`: authoritative health; any vehicle, character,
  structure, boss or destructible can opt in.
- `ProjectileDamageComponent`: direct damage associated with a shot Entity.
- `ColliderEntityIndex`: stable collision ID → generation-safe ECS target.
- `DamageQueue`: ordered damage requests, serialized with the ECS World.
- `addDamageResolutionSystem`: deterministic apply stage, with an optional
  policy for project-specific armor, resistance, factions and immunities.

Native host registration, for either RTS-like or FPS-like gameplay:

```cpp
#include "engine/mechanics/EcsDamageSystems.h"
namespace lg = aiverse::lib::genre;

// In setup(): create projectile and target entities with their components,
// register the ColliderEntityIndex and DamageQueue world resources.
lg::addProjectileFlightSystem(sim, "projectile-flight",
    [&collision](aiverse::Simulation&) -> const aiverse::world::SpatialWorld& {
        return collision;
    },
    [](aiverse::Simulation& s, const lg::ProjectileImpactEvent& hit) {
        lg::enqueueProjectileDamage(s, hit);
    });

lg::addDamageResolutionSystem(sim, "apply-damage",
    [](aiverse::Simulation& s, const lg::DamageApplied& damage) {
        // Emit a deterministic gameplay event / score / effect command.
    });
```

The order is **flight → impact queue → damage resolution → deferred
despawn/presentation**. No genre checks, no floating-point gameplay arithmetic,
no mutable cross-thread event emission. New requests enqueued by damage
callbacks are processed at the next resolution barrier.

The public native target is `AIVERSE::lib_ecs_impact_damage`, which depends
on `AIVERSE::lib_ecs_projectile_systems`. Verify with
`ecs_cross_host_projectile_test` (shooter/artillery hosts, identical damage,
COW and replay) and `ecs_projectile_composition_test` (flight-only).

**Limits:** only direct projectile damage is implemented by default. Status
effects, area explosions, penetration, armor and team policies are separate
composable systems or host-supplied policies. Existing `fps::Module::shoot`
and RTS combat still require explicit parity-checked migration before
switching to this shared pipeline; these classes are not automatically
replaced by merely registering the library.

Existing reusable building blocks:
`engine/sim/ProjectileData.h` (projectile programs),
`engine/mechanics/Weapons.h` (trajectory, recoil, spread),
`engine/mechanics/world/SpatialWorld.h` (a collision adapter). Extract adapters
incrementally; do not pretend that existing `fps::Module::shoot` and
`GameCore` combat implementations are already one system.

**Ordering is part of behavior:** command intake; deterministic spawn IDs;
parallel read-only planning; canonical collision/hit ordering (tick, entity,
source ID); damage application; deferred structural changes; then effects.
Consume random samples on the deterministic commit phase, not in worker order.
Preserve old save versions and replay hashes through adapters until migration
parity is proven.

## Composition rules

- A weapon may be mounted on a vehicle, structure, actor or autonomous drone.
  A single Entity may have multiple optional components; it can simultaneously
  drive, shoot, carry inventory, craft, interact and use abilities.
- Avoid an ever-growing giant `Actor` or `State` with features guarded by
  genre flags. Put optional state in feature components. Host modules assemble
  enabled systems and bind project-specific configuration.
- Each component has one authoritative owner. A cached view, Inspector
  projection, rendered transform or network packet may **mirror** but must not
  silently become a second writable source of truth.
- Systems declare component/resource reads and writes and their tick stage.
  Independent work may use ECS Jobs. Structural changes, shared RNG, events and
  order-sensitive damage must be applied in deterministic barriers.
- Missing components mean "not participating", not an invalid genre. All
  systems remain opt-in, and disabling a mechanic does not change old games.
- A library function is reusable only if it accepts neutral state, parameters
  and dependency callbacks or a neutral interface; an API requiring
  `game::GameCore&` or `fps::Module&` is **an adapter**, not a reusable core.

## Native C++ usage

For project-owned components:

```cpp
struct TurretWeapon {
    Fixed cooldown;
    Entity target;
};

aiverse::lib::genre::addEcsMechanicSystem<TurretWeapon>(
    sim, "weapon.recharge",
    [](Simulation& sim, Entity entity, TurretWeapon& weapon) {
        (void)entity;
        weapon.cooldown=fxMax(Fixed{},weapon.cooldown-sim.dt());
    });
```

In a real feature, use shared `WeaponState` and launch policies rather than
creating a second turret-specific cooldown implementation. The example only
demonstrates generic system registration. The shared projectile-flight system must be bound to **both** FPS and RTS
host adapters; authoritative weapon launch and damage apply still need conversion.

## Acceptance gate for every new or migrated feature

1. Compile a public-header-only test/consumer, *without linking either
   `aiverse_game` or `aiverse_actor`* for the pure mechanic.
2. Run the **same ECS system** in at least two distinct GameModules and on
   different component sets. Include a mixed scenario (e.g. vehicle + weapon,
   strategy unit + projectile, inventory + crafting).
3. Test missing components, invalid/cyclic Entity references, insertion,
   destruction, cleanup and deterministic ordering across 0/1/N workers.
4. Verify save/load, snapshot rollback, replay hash, delayed network input
   correction (when relevant) and no new RNG-order dependency.
5. Confirm feature settings and native C++ registration work with old project
   formats. UI/Inspector should discover component metadata without
   hard-coded genre-specific field names.
6. Run normal CTest, ASan/UBSan, optional TSan, headless RTS/FPS examples and
   relevant render tests when applicable. Record actual results, not merely
   test code added to Git.
7. Update `AGENTS.md` if the invariant changes, the mechanic's skill,
   this document, and the active PR's handoff **after every implementation
   step**.

Current cross-genre proof fixture:
`tests/ecs_cross_host_mechanics_test.cpp` (same motion, recoil and capture
policies in two independent hosts). This demonstrates the pattern only once
its test is compiled and passes; it does *not* establish that all current
RTS/FPS mechanics comply.

## Migration status, do not overclaim

| Area | Current reality | Work still needed |
| --- | --- | --- |
| ECS/Parent/job infrastructure | Shared engine components and opt-in scheduler exist | Validation and safe structural lifecycle integration |
| Generic locomotion, recoil, melee, vehicle, projectile policies | Public C++ policy headers exist | Wire every concrete gameplay consumer to the same systems and state |
| Race session (vehicle-controllers `genre/RaceSession.h`) | Host-independent policy: grid/countdown, bot or player pedals, checkpoints, laps, standings, respawns, phases; same rules / map `"race"` in every project (docs/races.md); one adapter `engine/vehicles/VehicleRace.h` (state: `vehicles::RaceState`; hosts implement only `vehicles::RaceHost`) | Stage B (no-genre): one vehicle system (`engine/vehicles`), the session in the `RaceState` world resource; racers are the car entities in `RaceState::racers` (no per-racer component) |
| FPS authority | Opt-in full ECS runtime payloads at tick boundaries; direct motor partially migrated | Remove `State::actors` and dynamic workspace authority from all combat, AI, shooting, vehicles, loot, projectile, history and net paths |
| RTS mechanics | Many systems and native hooks refer to `GameCore&` | Extract neutral feature components/policies/systems, retain adapters during parity |
| Editor/serialization | Generic runtime component views exist; many genre-specific cards remain | Component registration/schema and versioned, cross-genre save/rollback |
| Shader post-processing | Rendering feature, not simulation gameplay | Keep renderer capabilities separate; validate Metal/GLES independently |

Until the cross-genre test and actual RTS/FPS refactors pass, claim only that
**the architecture supports composition**, not that every existing mechanic
has already been converted.


## Projectile motion policies: kinematic vs physical (2026-11-18)

Projectile behavior is a **capability choice**, never a genre switch. Many RTS
weapons use abstract travel, delayed impact or deterministic target tracking
without rigid-body simulation. FPS projectiles may need gravity, collision,
bounce, penetration and continuous sweeps. An RTS artillery shell can also
need physics, while an FPS hitscan weapon may not simulate a flying entity.

- **KinematicProjectileSystem** (planned): consumes `ProjectileFlight` plus
  a kinematic motion configuration, advances fixed-point trajectory/arrival
  using deterministic tick time, and emits the same `ProjectileImpactEvent`.
  Policies may choose straight interpolation, target tracking, timed arrival
  or instant arrival. Explicitly specify what happens when the target dies or
  moves; do not assume all RTS attacks are guaranteed hits.
- **PhysicsProjectileSystem** (existing shared ballistic step is a starting
  point, full rigid-body implementation not claimed): consumes physical
  trajectory/collision configuration, queries the collision world, and emits
  the same impact event. Swept collision, gravity and ricochet/penetration
  remain separately configurable; do not assume the current ballistic helper
  implements all of them.
- **HitscanSystem** (planned distinct launch-resolution path): performs
  immediate collision/raycast with optional lag compensation, and emits the
  same impact/damage event without creating a moving projectile.
- **Shared downstream pipeline:** impact identification, faction/armor rules,
  damage, effects and despawn are independent of movement policy. Preserve
  deterministic event ordering and per-tick snapshot/rollback for each.
- **Composition:** select via components/weapon configuration, not `isRTS`
  or `isFPS`. A single game can run all three policies, and a vehicle, RTS
  turret or FPS rifle can choose any of them.
- **Migration gate:** retain legacy FPS hitscan rewind and RTS targeting
  behavior until parity tests verify equivalent hit timing, target death,
  damage, saves and network replay. No new system is considered implemented
  merely because it is described here.


## NEREID: shared water ECS primitives (experimental)

Public headers: `"engine/world/nereid/NereidWaterSystems.h"` and
`"engine/world/nereid/NereidWater.h"`; package: `AIVERSE::lib_nereid_water`.
`WaterBodyComponent` defines deterministic bodies, `WaterProbeComponent`
supplies a query point, `WaterContactComponent` stores sampled water
immersion/velocity; the host registers water persistence. The same pure
`sampleWater` policy and `addWaterSamplingSystem` serve unrelated genres.
Existing `waterNetwork` / RTS baked map tiles remain unchanged. Only stage 1
fixed-point volume sampling has been implemented; rendering, polygon/spline
shape, waves and physics are future tasks. Read `docs/nereid/HANDOFF.md` and
`skills/gameplay/aiverse-nereid-water/SKILL.md`. Native test is unverified.

### NEREID stage 2: composable water forces (experimental)

`AIVERSE::lib_nereid_buoyancy` adds ECS buoyancy parameters, per-tick
velocity input and acceleration output. Deterministic
`computeWaterForces` calculates buoyancy and flow-relative drag from
NEREID's sampled contact. Integrate output through the host's canonical
physical velocity (do not create a new physics owner in NEREID).
`ecs_nereid_buoyancy_test` is authored but native execution is pending.

## Projectile segment provenance and visual lifetime

`projectile::FlightOrigin` in `engine/sim/ProjectileData.h` distinguishes
`Unknown`, `Emission`, `Split` and `Ricochet`. Shared branch construction
sets this provenance in authoritative projectile state; visual adapters must
consume it rather than infer a fresh shot from a missing animation record.
The game save stream uses version 13 for the additional provenance. The actor
durable projectile codec reads its older representation as `Unknown`, avoiding
a fabricated muzzle launch when provenance was not saved.

`view::ProjectilePresentation` supplies the shared visual sample for a segment;
its floating-point offset is presentation-only and must never feed back into
collision, damage or the deterministic hash. Model, trail and light consume
one sample. A terminal motion event can supply the final contact even when
the authoritative entity was created and retired between rendered frames.
Particle retirement finishes the distance-emission path once before the
effect is released, preserving its final endpoint.

Regression coverage includes origin archive roundtrips, shared split/ricochet
provenance, terminal motion and between-frame retirement in `tests/tests.cpp`.
Native Metal captures of imported projectile models cover straight, arc,
ricochet and timed split paths in
`docs/evidence/issues-projectile-metal-20261127`. These captures do not
establish Windows, Vulkan or OpenGL acceptance.

## AI planning stage (2026-12-04, in progress)

`AIVERSE::lib_behavior` exposes deterministic side-effect-free GOAP, HTN and reactive BT policies. Existing FSM/utility API remains unchanged. The optional native `BehaviorEcs.h` adapter uses `AiPlanningInputComponent` (definition ID, facts, goal) and `AiPlanningIntentComponent` (tick, definition, first proposed action, outcome, cost). Register v1 persistence in setup and install the planning system after facts observation and before command validation. Definitions are immutable and must be bound to the project content identity. Intent dispatch, stale proposal rejection, real-world effects and facts updates belong to existing command/observation owners, not the planner. Never run action side effects inside speculative search.

The pure policy suite was compiled and executed on Linux with GCC, Clang and ASan/UBSan. The native `ecs_ai_planning_test` fixture is registered for two independent hosts, binary state restore and deep/COW rollback; it has not yet been compiled or run. BT/HTN ECS binding, blackboard, scheduling, authoring, performance and platform gates remain incomplete. See the [feature manifest](features/universal-ai.json).

## Universal AI context stage (2026-12-04, in progress)

The shared behavior package 0.4.0 adds `BehaviorContext.h` (blackboard, integer EQS ranker, signed influence aggregation) and `BehaviorSmartObjects.h` (slot discovery and reservation adapter). The existing `systems::ReservationBook` owns leases and capacity, and existing perception/SOCIETY/navigation/spatial owners supply authorized observations and measurements. No query may inspect hidden entities or assume a missing cell is safe. These pure functions have no world side effects and refuse incomplete over-budget input.

`BehaviorBlackboardEcs.h` registers v1 board and generation-safe ref components, CAS write helper and expiry system. Attach the board once to its owning entity and reference it from participating agents. `BehaviorEnvironmentEcs.h` registers query and response components for EQS and influence; providers supply bounded, read-only snapshot inputs, results are stamped per tick and invalidated on refusal. A smart-slot entity carries a live object reference, stable capacity key and action; the validated command owner invokes the existing reservation API, then handles release on cancellation/destruction. Do not copy reservations or navigation state into a new subsystem.

The isolated policy test source passed GCC/Clang and ASan/UBSan on exact committed blobs. The cross-host native `ecs_ai_context_test` (shared board, expiry, fresh results, live slot admission, save/load, COW and recycled-generation refusal) is registered but NOT RUN. Real provider wiring, whole-world work budgets, command lifecycle, Studio/MCP and merged-tree Mac gate remain incomplete.

## Universal AI adaptive/social stage (2026-12-04, in progress)

Behavior 0.5.0 adds bounded director/adaptive difficulty (integer performance/pressure, interval, deadband, slew and cooldown), deterministic social action selection and max-min negotiation proposal ranking. Existing game owners supply observations and authorized quotes; no autonomous spawning, wallet changes or treaty application. SOCIETY retains knowledge propagation and trust ownership. The native social adapter consumes its current-tick Person component, not a copied memory graph.

Offline imitation learning uses a bounded integer multiclass perceptron with canonical sample order and clamped weights. Inference reads a single frozen model entity, verifies generation and action eligibility, and publishes only a current-tick intent. Model weights are part of registered persistent ECS state. Live learning or mid-match weight edits are prohibited by the integration contract.

`BehaviorAdaptiveEcs.h` and `BehaviorSocialEcs.h` register opt-in v1 state, input and intent schemas. The native `ecs_ai_adaptive_test` fixture composes actual SOCIETY propagation and existing diplomacy bilateral resource-deal valuation with two unrelated hosts, binary save/load and COW replay. Focused pure policy tests passed on GCC/Clang and ASan/UBSan; native fixture compilation/runtime NOT RUN. The complete AI block still requires BT/HTN binding, canonical validated command dispatch, global scheduling, real provider/owner integration, authored data and Studio/MCP, actual gameplay/performance and merged-tree Mac verification.

## Universal AI unified planning runtime (2026-12-04, in progress)

Behavior 0.6.0 replaces the draft GOAP-only owner with one opt-in planning system for GOAP, reactive HTN and BT. Definitions share the validated action vocabulary; the observation owner supplies current facts, goal, tick, monotonic semantic revision and sorted action feedback. Active selected actions produce a waiting result. HTN is freshly decomposed and does not yet retain a task cursor. A persistent scheduling resource uses the existing recurring-work visit policy and stable packed Entity IDs, reserving the maximum definition work allowance per visit. This caps declared planner credits, not actual elapsed time, world scans, validation or other AI systems.

The input/intent schemas advance to v2 (unpublished v1 draft saves are intentionally not migrated). The schedule persists its cursor and a canonical definition/budget fingerprint; incompatible serialized configuration is refused. Dispatch reads the actual Simulation tick, refuses stale generation/revision/definition or failed/active feedback, and consumes at most one attempt per monotonic revision and tick. The existing command owner atomically validates and commits permitted effects; no planner directly performs gameplay effects. Unscheduled outputs retain their old tick.

The isolated `library_behavior_runtime` source passed GCC/Clang and ASan/UBSan on six exact source blobs. Updated `ecs_ai_planning_test` and new `ecs_ai_runtime_test` are registered but NOT RUN. Other proposal channels, provider integration, data/graphs/Studio/MCP, actual performance and complete Mac acceptance remain unfinished.

## Universal AI authored data stage (2026-12-04, in progress)

Behavior 0.7.0 adds strict versioned `BehaviorData.h` readers and canonical graph/model/dataset writers over the existing engine Json parser. GOAP/HTN/BT definitions, action/method IDs, tree topology, integer limits, conflicting masks and aggregate scheduler credits are checked before setup. Director and environment tuning have separate readers. Masks and sample IDs are exact decimal strings; ordinary bounded values must be integer literals. Authored definitions feed the same `addAiPlanningSystem`; no second graph owner or runtime schema. The offline desktop `aiverse_ai_tool` validates/canonicalizes files and trains a frozen model using the existing deterministic perceptron. It writes stdout only, accepts bounded input and does not modify live models or gameplay.

Machine-readable schema fragments and five examples are under `docs/schemas/ai-authoring.schema.json` and `examples/libraries/behavior`. Optional Python schema preflight passed five positive and sixteen negative cases with seven exact blob matches. C++ reader/CLI CTests and the updated authored native runtime fixture are registered but NOT RUN. The schema is a structural preflight, not a substitute for C++ graph/semantic validation. Existing engine parser lexical grammar is unchanged. Studio/MCP, all-channel command admission and scheduling, real provider bindings and full acceptance remain incomplete.

## Universal AI shared channels and accepted-command capture (2026-12-04, in progress)

Behavior 0.8.0 adds one opt-in persistent shared budget resource, grant masks and stable recurring visits across seven decision channels. Observations publish actor epoch and enabled channel mask before the scheduler; existing planner/environment/influence/director/learned/social/negotiation systems consume one grant per channel. When shared mode is installed the planner uses its grants rather than an independent recurring budget. Blackboard expiry, SOCIETY propagation and reservation cleanup remain lifecycle work. Declared credit caps are not wall-clock or whole-world cost bounds. Missing or stale grants are refused.

All executable channels share the existing actor dispatch stamp and current tick/revision check. Environment and influence are read-only context; unknown influence cells are unavailable. Existing authority owners still arbitrate channel priority, revalidate and commit gameplay commands. PerceptionMemory adapter accepts only authorized memory and complete owner measurements. Smart-slot cleanup only releases explicit matching reservations via the canonical capacity owner. No duplicate movement, economy, diplomacy or booking authority.

Optional accepted-command capture persists bounded labelled samples with exact event IDs, duplicate refusal and immutable vocabulary. Project command owner must verify the receipt and authorized pre-action features; no automatic recording or live training. Export through the existing dataset writer outside simulation. Pure admission/capture tests passed exact-blob GCC/Clang/ASan/UBSan. Registered all-channel and updated context native fixtures remain NOT RUN. Real production host binding, shared-budget authored config, Studio/MCP, performance and full Mac acceptance remain unfinished.

## Universal AI graph authoring stage 7a (2026-12-04, in progress)

AI graph assets use the same schema-1 planning definitions and native BehaviorData loader. `AiGraphOps.h` registers dedicated project-scoped list/get/catalog/validate/set operations in Workspace. Original-document CAS and project lifetime guard protect writes through the existing graph asset transaction. Studio `ai_graph` panel uses the shared GraphCanvas, draft Undo/Redo, native validation and existing typed bridge. GOAP/HTN projections are derived; BT supports structural leaf/reparent edits. Saving is explicit and does not change live simulation. Saved-asset history, generic graph facade registration, complete visual editing and real owner/runtime binding remain unfinished. Five isolated adapter tests and strict typecheck passed; full native/MCP/Studio and Mac gates NOT RUN.

## Universal AI authored runtime settings and common graph facade (2026-12-04, in progress)

Behavior 0.9.0 adds optional `sharedBudget` and `capture` to the same planning asset, keeping schema-1 legacy files compatible and capture opt-in. The shared budget inherits the authored scheduling values and validates the aggregate and per-adapter minima. Capture label vocabulary is canonical. `installAiAuthoredRuntime` validates the document, refuses unauthorized capture, and installs the existing planning/shared budget/capture owners after observation stages. No simulation is started or mutated by Studio authoring.

The Studio AI Graph panel uses a typed settings draft adapter and native validation; the generic graph facade registers the AI domain, authored dependency edges, stable-ID definition edits and guarded save delegation. No generic property/asset-dependency or live-probe claim. Saved graph history remains unresolved because ProjectHistory owns only manifest/rules and Studio asset history is separate. No separate history store was created. Four isolated settings tests and strict TS passed; C++ loader/setup, full Studio/MCP and Mac acceptance NOT RUN.

## Universal AI visual authoring and existing Runtime Inspector diagnostics (2026-12-04, in progress)

Behavior 0.10.0 adds a read-only `inspectAiRuntime` projection over existing generation-safe ECS state. At a completed-step barrier, nextTick is distinct from completedTick; stored owner outputs retain their own tick and revision, grant usage and status. Exact 64-bit values are strings. An attempted command or evaluated proposal is not an authoritative execution receipt. Inspection never calls a planner, a provider or a command owner. Existing StudioRuntimeInspect/gameInspect adds aiDiagnostics to the selected entity; Runtime panel reads it without separate world ownership. Availability is limited to the existing inspectable hosted game. No live graph execution trace, breakpoint or mutation.

Studio AI Graph adds immutable GOAP condition/effect edges and action controls, HTN method/root and ordered subtask controls. Shared GraphCanvas and native validation/draft history are reused. Isolated TypeScript/Node 13/13 PASS on exact source blobs. Full C++/Studio/MCP native verification, saved-asset history and actual gameplay owner binding remain incomplete.

## Universal AI native waypoint demonstration (2026-12-04, stage 8a)

The opt-in project `examples/native/universal_ai` composes the existing shared planner and budget with real GameCore Transform, Orders, Mobile and command/movement ownership. Three agents use GOAP/HTN/BT for the same two-milestone task. One planner visit per tick is reserved; a task milestone is observed from actual idle arrival. The project-local persistent component contains task progress/revision/retry and accepted-order count, not duplicate movement state. The command adapter revalidates the explicitly bound computer seat and live actor, uses the shared dispatch gate, calls the existing command owner and checks the resulting Orders component. No external input submission inside a deterministic tick. The sample uses planar cells and inline planning config; not a new genre silo, navigation solver or automatic asset-to-live binding.

Focused task-progress policy passed exact-source GCC/Clang/ASan+UBSan. Registered real GameCore test covers three planners, physical route completion, peer determinism, save/load, COW and human-seat refusal, but has NOT RUN. Remaining actual gameplay bindings, saved graph history, live execution trace, native/Studio/MCP/performance and Mac release gate are open.

## Universal AI owner-backed queries (2026-12-04, stage 8b)

Behavior 0.11.0 composes live current-tick perception and existing reservation authority. The canonical `systems::canReserve` read predicate is reused by reserve; capacity-aware smart discovery uses it without creating occupancy state. The ECS slot adapter consumes explicit live references and owner authorization/measurement callbacks; neither creates a second interaction/LOS/path owner. Current-tick perception distinguishes remembered positions from authorized current targets. All actual commands still revalidate ownership and permissions. Focused exact-source policy checks passed on GCC, Clang and ASan/UBSan; native context fixture extended but NOT RUN. Prior CI architecture-layer job passed, other jobs cancelled. Production encounter/diplomacy/navigation binding and full acceptance remain incomplete.

## Universal AI encounter and treaty delivery (2026-12-04, stage 8c)

The encounter owner adds optional bounded ordinary-wave pacing; its existing wavesAllowed gate remains authoritative and combines schedule and participant rest. No boss schedule, damage or spawn mutations are introduced. A project-native director adapter uses the shared action gate and publishes native accepted-rest or admitted-challenge request events. Challenge does not automatically spawn anything; the content owner still admits and executes content. Only consumers of the existing ordinary-wave gate are affected.

BehaviorTreaty reads the actual diplomacy state/config and quotes symmetric bilateral treaty-only offers using existing utility policy. The owner passes current AI authorization and exact proposal terms, revision and turn. Prepare returns an ordinary non-forced Propose command after revalidation, and the canonical owner applies it through stepDiplomacy once per turn. No separate diplomacy state, wallet or multi-party settlement. Native fixtures exercise actual encounter owner and actual diplomacy turn policy with shared dispatch, accepted events and replay; NOT RUN. Isolated wave pacing policy passed GCC/Clang/ASan+UBSan.

## Universal AI saved asset replacement history (stage 9a)

Native Studio supplies a Workspace callback for existing AI graph replacement. It preserves graph lifetime and original-document guards and publishes graph bytes together with the existing Asset History checkpoint through the native coordinated document transaction. History entries are restricted to safe AI graph paths, validate both authored documents, and include retained file fingerprints. Graph creation and standalone headless saves retain the existing graph transaction and are not represented as reversible Asset History entries. Linked Studio MCP updates use the same publisher; graph asset history does not mutate live AI state. Source implementation only; tests deferred.

### Optional AI organization governance
Use `BehaviorOrganizationEcs.h` on an existing AI blackboard entity. Register the persistent governance component in setup and author bounded offices with topological IDs, permission masks and occupants. Membership remains the existing blackboard reference. Governance is independent of transform Parent and game Ownership; succession uses group election policy, group plans remain recommendations, and existing Tasks/ReservationBook retain claims. Shared Organization credits admit autonomous appointment proposals through the common command stamp; explicit owner lifecycle edits handle vacancies, delegation and revocation. Live generation/chain checks deny absent members. See `skills/ai/aiverse-behavior/SKILL.md` and stage handoff. Source only, verification pending.

### LIQUA pressure flow

Call `fluid::installLattice(sim)` once in setup and add initialized `fluid::LiquaLattice`
components to entities. The system writes only those components in simulation.fluid.
The `liqua.lattice` v1 archive restores population and obstacle state, independent
of particle volumes. See `docs/liqua.md` for the opt-in device runner contract.

### Lua entity state, E4.3a

A consumer ordered after scripts can read ScriptData directly with a declared component read.
Entity tables commit at the end of scripts. Use the World snapshot for rollback and keep VM cache stamps out of hashes.

### Script scheduling, E4.3b

Use the shared ScriptTimers queue and ScriptAreaMembership sets in the World. A handler's table of entity
handles is sorted by packed identity. Do not retain references across callbacks or a snapshot restore.
The first permanent seat anchors match scheduling independent of who issued a command or owns a unit.

## Anatomical damage and dismemberment (`anatomy-damage`, 2026-12-05)

`AIVERSE::lib_anatomy_damage` (`libraries/include/aiverselib/mechanics/anatomy/Anatomy.h` and optional `AnatomyEcs.h`) exposes deterministic data-driven body-zone hierarchies with layered tissue/armour mitigation, bone fractures, cross-cut severing with cascading subtree detachment, overkill gibbing, bounded active fragment budgets, limb capability loss and repair/reattachment. Register persistent `"anatomy.body"` v1 and `"anatomy.queue"` v1 via `AnatomyEcsSystem::registerPersistence(sim)`, install an immutable `AnatomyProfileRegistry`, and schedule `AnatomyEcsSystem::addSystem`. Existing health (`HitPointsComponent`), bleeding/infection (`WoundsDisease`), status timers, physics and presentation remain separate owners. Verified on Windows MSVC x64 (`library_anatomy_damage`, `library_anatomy_example`, and two-host `ecs_cross_genre_anatomy_test` covering humanoid FLESH + `WoundsDisease` and a repairable combat mech with v10 save/load and COW rollback). GCC/Clang/ASan/UBSan and the merged-tree Mac quick gate remain pending. See `skills/gameplay/aiverse-anatomy-damage/SKILL.md` and `docs/features/anatomy-damage.json`.

## TRANSMUTE · typed property exchange (5.1.0, partial)

Use [the native exchange policy](gameplay/transmute.md) inside the owner's exclusive command phase. Declare read access to the field-specific rule component and write access to the existing owner component. The rule only authorizes the operation. Preview and rejected requests leave the ECS change journal untouched. Command transport, persistence and host physics integration remain pending.

For a conservative partial transfer, also declare write access to `TransferAccess<Property>`. Authorize the source to send and the target to receive. Retain the component when permissions change. Its last accepted sequence is local to the source entity and property. The owning host supplies the ordered sequence. The policy rejects overflow and any inexact float debit or credit before touching either balance.

For reversible changes install one `Lease<Property>` slot per participant. Schedule `advance<Property>` before requests and declare lease reads on permanent operations, writes on timed operations and cleanup. An owner must honor the property lock across all writers. Copying is disabled by default and requires both the property opt-in and endpoint permissions. See [the lease contract](gameplay/transmute.md).

The opt-in [TRANSMUTE body adapter](gameplay/transmute.md) registers seven versioned ECS schemas, a cross-schema validator, the shared command handler and the return stage. Declare authorization reads explicitly. Register contact consumers after the return stage and read `BodyProperties` from the actual entities. The test hosts use the existing pair and surface collision policies. No Box3D state is sampled back into ECS.

`registerActionBudget` adds an optional eighth schema for source-local TRANSMUTE credits. Declare `ActionBudget` writes in custom command handlers. Only a successful action debits its source. A nonzero duration cap at either endpoint rules out permanent operations. See [budget examples](gameplay/transmute.md).

## CHRONOS time doubles · Q4

Use `ChronosClip` as a data-only component on the source, then copy it onto
the double at a structural barrier. The original can keep recording.
Acquire component references again after structural changes. Capture reads
accepted single-actor commands and writes the source clip. Playback reads
entity liveness and writes only the double's cursor. Route proposals through
normal validation in stable entity order. Never feed their output back into
capture. For automatic playback include
`<aiverselib/mechanics/portals-rewind/ChronosEcs.h>`. Setup registers
`addChronosPlayback` before action consumers and `addChronosCleanup` after.
Queue structural changes outside these callbacks. Capture accepted live actions
with `captureChronosAction`. Call `spawnChronosDouble` only from a trusted barrier
and initialize the actor after checking the returned handle. The limit (1..8)
comes from the host. Stable dense order resolves competing attempts against
the live device. The owner releases held devices before deferred destruction.

`GPU-TWIN: exempt — single command dispatch and bounded archive validation`.
`SIMD: exempt — scalar control and save I/O, no bulk simulation kernel`.
Persistence uses the mechanics codec and policyHash on record 176 in the
current numeric mode. The playback installer registers chronos.clip v1. Host actor
and device components must also persist. Cross-host rollback remains pending.

### NEXUS · Box3D impulse

Link `AIVERSE::physics`. The host calls `physics::applyNexusImpulse` once
before stepping, outside callbacks. For 2500 basis points a 16 N·s impact
gives the target 12 N·s and the other body 4 N·s regardless of mass. Apply
only in a shared Scene and frame. Supply an immutable live mapping from
generation-stamped entities to current Scene handles. Register the schema 1
link component and ordered cursor resource in the host archive, and restore
them consistently with the physics state. Never persist raw Scene handles.
Malformed shares reject the event. Invalid, aliased or fixed peers leave
the entire impulse on the dynamic primary. A reciprocal link cannot emit
a second event. Float tolerance in the mass fixture is 1e-5 m/s.
GPU-TWIN: exempt — one ordered pre-step dispatch to at most two bodies.

## POLARIS (5.1.0 preview)

[Pair force policy](gameplay/polaris.md) reads two typed Magnet values and one relative displacement. The scalar and RHI paths are stateless. The optional host owns ECS installation, candidate ordering and Box3D impulse submission. No new system writes Transform or velocity.

### OATH and the ECS inventory barrier

With tag-conditions 0.3.0 and ecs-inventory, attach OathUses to a bearer
alongside OathState and InventoryComponent. For a validated consumption
command call queueOathUse with trusted type tags and the forced-action flag.
It queues a removal in the existing inventory system. Trades and discards
stay on their normal path. Never enqueue the same use twice.

In the same tick run addInventoryTransactionSystem, then call settleOathUses
once per bearer with any additional equipment events. Merge oathUseAccess
and oathSettlementAccess into the appropriate producers and consumers.
Declare the dispatch callback's writes separately. Reject a false result
before advancing the tick. Save after settlement while OathUses is empty.
Persist inventory, the sequencer, OathState and the host's consequence state.
The receipt list is transient. A failed removal or forced use cannot trigger
a breach. See tests/libraries/oath_inventory_tests.cpp for both command
and bot consumers, ordered effect delivery and rollback.
GPU-TWIN: exempt — bounded matching of at most 64 ordered receipts per bearer.

## RESONANCE (5.1.0 preview)

[Receiver envelope](gameplay/resonance.md) consumes a source, receiver parameters and one prior level for a fixed tick. A host should commit the level exactly once. Structural links and durable collapse events stay with FRACTURE, audible events with ECHO and device power with CIRCUIT. This policy registers no systems.

### FORENSICS client projection

Bind a viewer to the authenticated session on the host. For a known case,
call investigationUpdate with the host's read-only authorization predicate,
the selected suspect and a monotonically increasing public refresh counter.
The counter belongs to one subscription. Emit at a fixed public cadence
even when hidden evidence changes. Deriving it from private custody would
leak the timing of events. A schema 1 refresh is always 11 bytes and carries
only the sequence and the two public counts. Missing evidence, unknown
incidents, denied requests and empty testimony have identical empty results
for a given sequence. Use applyInvestigationUpdate to replace the client's
InvestigationView. On revocation send an empty refresh before closing the
stream. On reconnect discard the old view and request a full refresh. Bind
the stream to its session so deliveries from the old session cannot enter
the new one. The host owns transport and authentication. Never serialize
ForensicFile to a client. GPU-TWIN: exempt — disclosure and archive I/O.

## UMBRA (5.1.0 preview)

[Projected contours](gameplay/umbra.md) operate on simulation coordinates for an authorized point source, triangle and horizontal receiver. No renderer lookup or shadow-map read. The host supplies one simulation tick and retains generation-safe ownership of the source and caster. No new system writes Transform or collision state.
