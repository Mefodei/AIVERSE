# Cross-genre C++ gameplay packages: first batch

These are reusable deterministic policies for project-native/host code. They compose with engine
mechanics; they do not silently replace existing FPS movement, RTS abilities/damage or match rules.

| Package | Implemented API | Boundaries |
|---|---|---|
| character-locomotion | MotionConfig/State/Input, stepMotion: ground/air speed, acceleration/braking, gravity, jump buffer, coyote time, bounded extra jumps, ceiling response. LocomotionModes.h (0.2.0): stepLocomotion mode machine Ground/Air/Ledge/Ladder/Swim/Climb/Mantle with slopes, ledge grab/shimmy/climb-up, ladders, buoyant swimming, stamina-limited wall climbing and timed mantle/vault; 0.3.0 adds Dash (air dash count, cooldown), WallSlide, WallRun, Grapple (pull or swing with reel) and one-way platform drop-through | Returns velocity, mode and events; collision owner reports grounded/ceiling, ground normal, ledges, ladders, water depth, climbable walls and obstacles, and applies movement. No physics queries, root motion or animation controller. |
| melee-combat | AttackSet/State, phase evaluation, input buffering, allowed combo cancels, authorization callback, once-per-swing hit bookkeeping, evade/parry/block outcome | Geometry/target validation and actual damage/stamina belong to the existing combat owner. No parallel health/status system. |
| combat-actions | Frame-keyed hitboxes + hurtboxes (sphere/capsule/yaw box) with overlap tests, self/team filtering and once-per-swing hits; dodge i-frames + cooldown; directional guard arc + perfect-parry window with re-arm; poise damage/break/recovery and hit/block/parry stun; deterministic lock-on acquire/switch/break | Composes melee-combat. Returns contacts/outcomes; damage, stamina, health and statuses stay with the existing combat owner. No per-tick sweep, animation-driven boxes, ragdoll or camera presentation. |
| weapon-policies | Deterministic recoil recovery, seeded spread, swept projectiles with gravity, lifetime and bounded ricochets; 0.2.0: material-layer penetration, radial explosions with owner LOS, ammo feeds (magazine/belt/per-shell/energy + overheat), charge tiers, attachment stat stacking, ballistic launch and lead solving (see [Weapons and ballistics](#weapons-and-ballistics-weapon-policies-020)) | Existing FPS ammo/reload/fire cadence remain authoritative for built-in FPS weapons. No automatic replacement of hitscan, no damage/health owner, no presentation. |
| action-bots | Melee bot (spacing band, phase-aware openings, hit-confirmed combos, telegraph dodge/parry timing, lock-on), shooter bot (turn-limited aim, seeded aim error, solveIntercept lead, recoil bursts, reload/overheat, cover choice), squad roles + formations, objective choice hook (see [Genre bots](#action-bots-action-bots-010)) | Returns player-equivalent inputs only; perception, cover, objectives and navigation come from owners. No pathfinding, match rules, senses or sports/racing/card bots. |
| stealth-senses | Sight cones (near/focus/peripheral) with owner light/cover/stance/visibility multipliers and LOS callback, hearing with occlusion callback and noise/query budgets, decaying footprint/scent markers, per observer-target suspicion meters (Unaware/Suspicious/Searching/Alert), delayed ally alerts sharing last known positions, deterministic search points with give-up, disguises, hiding spots (see [Stealth and senses](#stealth-and-senses-stealth-senses-010)) | Perception records and events only. Owner supplies poses, multipliers, raycasts/occlusion and search candidates and moves agents. Not RTS fog of war. No sound propagation, navmesh routes or presentation. |
| physical-interactions | Pick up/carry (hold point, mass limit, carry speed penalty, drop when blocked), charged throws with an arc preview from the same integrator and swept landing, push/pull (free or grid, friction/mass resistance, cooperative pushing, blocking), XPBD ropes with a fixed iteration count, attach/detach and breaking force, hinged/sliding doors (locks/keys, one-way, timing, auto-reverse), waypoint moving platforms with per-rider carry deltas, breakables (damage types, thresholds, stages, debris requests) (see [Physical interactions](#physical-interactions-physical-interactions-010)) | Authoritative kinematic policies over owner collision (engine/world). Box3D stays presentation-only (debris). No rigid-body stacking, rotation of props/platforms, rope-world collision or rendering. |
| match-rules | Warmup/live/overtime/intermission/finished, team score events, best-of rounds, draws and capture points. MatchObjectives.h (0.2.0): capture/hold zones with contest rules and decay, king of the hill, payload, elimination with lives/respawn waves, extraction, bomb/defuse, ordered route gates, contested overtime clock, spectator transitions (see [Match objectives](#match-objectives-match-rules-020)) | Native extension policies returning events/scores for the match owner; existing built-in victory modes stay owned by their modules. Presence, deaths, pickups and gate crossings come from the authoritative owner. No cart physics, bomb/HUD presentation or network spectating. |
| last-standing | Phased safe zone (seeded nested circles, wait/shrink, per-phase damage, authored centres), bombardment strikes inside the safe circle, supply drops, air insertion (seeded carrier path, door, forced eject, free fall / dive, manual and automatic parachute, landing), last-team-standing standings (knockdowns, revives, wipes finish knocked mates, kill credit, damage, shared same-tick placements, winner or draw, kill feed), pre-match lobby countdown with bot fill (see [Last standing](#last-standing-last-standing-010)) | Owner reports downs/outs/revives/damage and the ground height under skydivers, decides who a shell or the zone hits, spawns crate loot and hands landed actors back to its motor; health, collision, HUD and bots stay with their owners. |
| narrative-graphs | JSON/localization-key graphs, conditional choices, fact set/add transactions, visits, command deduplication and endings; 0.2.0 social scenes: typed facts, relationship meters, knowledge, AND/OR/NOT conditions, flags, chapters/acts, deferred consequences, speakers, cue requests, barks, VN backlog/skip-read/auto-advance (see [Narrative scenes](#narrative-scenes-narrative-graphs-020)) | Project UI/cinematics consume committed nodes, CueRequest records and bark lines. No scene playback, audio, QTE or online reward grant. |

| narrative-graphs | JSON/localization-key graphs, conditional choices, fact set/add transactions, visits, command deduplication and endings | Project UI/cinematics consume committed nodes. No automatic scene playback, audio, QTE or online reward grant. |
| match-progression | Perk/modifier packages with an ordered stat pipeline, hero xp + level table/curve, seeded level-up offers (recruit / slot perk / player perk, explicit picks, rerolls, revisions), stacking/prerequisite/exclusion/upgrade rules, xp orb pickups (radius, magnet, attraction, budget), summon circles + charges + summoned ally lifecycle, pre-match battle deck limits (see [Match progression](#match-progression-match-progression-010)) | Values, events and requests only: the owner applies stats to units, spawns recruits/summons, moves units and renders cards/rings. Not meta progression (engine/meta) and not RTS hero xp/StatMods. |
| cinematic-gameplay | Integer-ratio time-scale domains with stacked priority requests and hit-stop/slow-motion presets, scene timelines of tracked cues with play/pause/skip/seek, sync waits on host-reported line/marker/in-position facts with timeouts, QTE press/mash/hold/sequence with difficulty and accessibility, interaction staging (marks, teleport fallback, input locks), checkpoint requests and resume at sync points, narrative cue triggers (see [Cinematic gameplay](#cinematic-gameplay-cinematic-gameplay-010)) | Authoritative scene flow only. Audio/animation/camera playback, navigation and teleports are host work reported back as tick-stamped input. No renderer, cutscene editor, lip sync or root motion. |
| puzzle-solvers | Match-3 (swap validation, line/L/T matches, data-driven specials, seeded gravity/refill, ordered cascades, no-move detection, always-solvable shuffles, goals, hints), flood fill/regions, color flood with IDA*, pipe connectivity with leak checks, N-puzzle parity/shuffle/IDA*, sliding blocks (BFS), polyomino packing (exact cover, solution counting), Sokoban sessions over grid-puzzles (deadlocks, A*, undo), small-grid CSP (AllDifferent/Sum/Count/Runs: sudoku, nonogram) with propagation and uniqueness, puzzle bot (see [Puzzle solvers](#puzzle-solvers-puzzle-solvers-010)) | Rules, solvers and commands only; every search has a node budget and reports Unknown when it runs out. No rendering, input mapping, level generator/editor or meta progression. |

| card-games | Data-defined cards and rule variants, seeded shuffles, draw/mulligan, phases, legal action generation, LIFO effect stack with priority passing, counters and fizzling, guard, per-seat hidden information (`cardViewFor`, redacted/reveal events) (see [Cards and turn strategy](#cards-and-turn-strategy-card-games-010-tactics-grid-010-cards-turns-bots-010)) | Composes card-runtime zones. No deck builder, trigger/replacement language, collection or confidential transport. |
| tactics-grid | Square/hex grids, weighted reachable sets and paths, half/full cover with flank angle, line of fire and hit-chance previews, AP, initiative with speed modifiers and delay, overwatch reaction fire, per-team views, WeGo simultaneous resolution | turn-scheduler stays the fixed-order reaction queue. Units do not block fire; no elevation, destructible cover or campaign. |
| cards-turns-bots | Card evaluator (real-rules simulation on a view-rebuilt state, bounded lookahead) and tactics turn planner (bounded deterministic destination/attack/overwatch scoring), both from the player's own view | Player-equivalent actions only; no RNG; stateless. |

| vehicle-controllers | Wheeled arcade-sim (torque curve, auto/manual gears, per-wheel traction with slip/grip curves, handbrake, drift), tracked, hover and flight controllers; damage zones with performance penalties; driver/passenger/gunner seats with enter/exit validation and exit-point search; ordered checkpoints, laps, race positions, wrong-way and respawn; race bot; race session from grid to results (see [Vehicles](#vehicles-vehicle-controllers-020)) | Kinematic Fixed controllers over owner-reported contacts (per-wheel surfaces), opt-in per-wheel spring/damper suspension and step telemetry; the owner resolves collisions (shared car-pair rule) and teleports. No rigid-body simulation, motorcycle model, force feedback, Box3D authority, rendering or audio. |
| sports-rules | Ball possession with possession lock, seeded tackle contests, passes/shots with leading and seeded accuracy error, interception at the closest approach, goals, out of bounds and generic restarts, periods with stoppage and golden goal, fouls/penalties, role formations, positioning bot (see [Sports](#sports-sports-rules-010)) | Rules and bot decisions only; player bodies and movement are the owner's. No ball height/spin, offside, referee UI or animation. |

| settlement-production | Colonist needs/mood bands/breaks, hour-block schedules, work preferences 1..4 with deterministic job assignment (lib::claim + per-stockpile reservations), recipes/bills at powered workstations, hauling, build/gather orders, disaster alerts with response jobs and preemption, power/fluid graphs with priority shedding + hysteresis, colony planner bot (see [Settlement and production](#settlement-and-production-settlement-production-010)) | Owner supplies alerts, gather availability, mood modifiers and positions/navigation; buildings/rendering/pathfinding stay with their owners. Instant factory links: production-networks. |
| survival-ecology | Body model (core temperature from environment, clothing, shelter, heat; wetness; hunger/thirst/stamina; condition), weather modifiers, population ecosystems (logistic growth, K, predation, starvation, migration), animal wander/graze/flee/hunt/sleep from PerceivedTarget records, renewable resource nodes (see [Survival and ecology](#survival-and-ecology-survival-ecology-010)) | Owner supplies weather, shelter, clothing, eaten food/drink and perception; health/damage, inventory, grid fields (fire/heat) and navigation stay with their owners. |
| anatomy-damage | Data-driven anatomical zone hierarchy with layered tissue/armour mitigation (`Armor`/`Skin`/`Flesh`/`Bone`/`Mechanical`), damage-type multipliers and pass-through trauma, bone fractures, cross-cut severing with cascading subtree detachment, overkill gibbing, bounded active fragment budgets, limb capability loss (crawling, knockdown, disarming), `CombatShape` ray-penetration and radial blast resolution, `wounds-disease` bridge, zone repair/reattachment and optional ECS persistence (see [Anatomy damage](#anatomy-damage-anatomy-damage-010)) | Pure deterministic simulation (`Fixed`/integer). Does not own `HitPoints`, `WoundsDisease`, `StatusEffects`, ragdoll physics, mesh slicing or GPU rendering; emits read-only presentation cues (`hiddenZoneIds`, stump caps, severed fragments, surface cues). |


## Save record kinds (genre::save/load)

One registry for every package that stores state through `genre/Persistence.h`; a new package reserves the next free
block of eight here before using it.

| Kinds | Owner |
|---|---|
| 1..7 | genre core (motion, melee, recoil, projectile, match, capture, story) |
| 16..18 | weapon-policies (feed, charge, loadout) |
| 20..23 | character-locomotion (20 = 0.2.0 locomotion modes, still loads; 21 = 0.3.0 with moves) |
| 32..36 | combat-actions |
| 40..47 | match-rules objectives |
| 48..55 | stealth-senses |
| 56..63 | action-bots |
| 64..71 | narrative-graphs scenes |
| 72..79 | cinematic-gameplay (76 = NarrativeCueQueue bridge) |
| 80..87 | physical-interactions |
| 88..95 | vehicle-controllers, sports-rules and their bots |
| 96..103 | card-games, tactics-grid, cards-turns-bots |
| 104..111 | settlement-production, survival-ecology |
| 112..119 | puzzle-solvers |
| 120..127 | last-standing (own `lastStandingSave` / `lastStandingLoad`, engine/mechanics/laststanding/Persistence.h) |
| 128..135 | vehicle-controllers race sessions (128 `RaceSessionState`) |
| 136..143 | anatomy-damage (136 `AnatomyBodyState`, 137 `AnatomyBodyComponent`, 138 `AnatomyCommandQueue`) |
| 144..175 | free |
| 176..183 | portals-rewind (176 ChronosClip, 177 PalimpsestHistory, 178..183 reserved) |
| 184..199 | free |

## Native/host integration

Include `<aiverselib/mechanics/Configured.h>`, the needed policy header and `genre/Persistence.h`.
Executable hosts link `AIVERSE::mechanics`; registered OBJECT modules call
`aiverse_native_use_mechanics(aiverse_native_<id>)` after `aiverse_native_module(...)`. The helper puts collision
backend dependencies on the owning aiverse_game target, avoiding object-library linkage cycles.
For header-only policies without projectile collision, `AIVERSE::gameplay_native` is sufficient.

See `examples/native/libraries/ActionBotsConsumer.cpp` for validated settings and NativeState storage.
The library_demo native module now initializes these records in setup (module VERSION 7: adds the stage 1-4 genre records, including puzzles, cards/tactics, vehicles/sports and settlement/survival).
`tests/libraries/action_bots_tests.cpp` runs trajectories, combos, world collision, round transitions,
choice transactions and restoration checks. No engine source edit is required in a consuming project.

External input must arrive as validated Commands. Use these helpers inside the owning authoritative
system/handler, not from presentation. Keep immutable definitions separately from dynamic state.
Use integer ticks and Fixed dt. Save every outcome-affecting state and do not update the same controller
twice per tick. Motion, melee and match policies reject repeated/backwards ticks. Recoil/projectile
steppers are per-step primitives; their owner is responsible for exactly one update per simulation tick.

## Configuration

Scalar defaults are in `libraries/spec/gameplay.json` (configuration package 0.3.3): sections
`locomotion`, `melee`, `projectile`, `matchRules`. Run generate_gameplay.py after spec changes.
Load through `readGameplaySettings`, then `motionConfig`, `locomotionModeConfig`, `attackConfig`, `projectileConfig`,
`matchConfig`. The locomotion mode keys are optional (`maxSlopeMilliDegrees`, `ledge*`, `ladder*`, `swim*`,
`buoyancyMilli`, `climb*`, `mantle*`, `vault*`); relations such as swimExit <= swimEnter <= swimFloat <= swimDive
and mantleMin <= vaultMax <= mantleMax are rejected with readable errors. Metres/seconds use integer milli-units in JSON; C++ converts directly to Fixed.
Tick durations are literal ticks at the project's tick rate. Existing settings remain optional.

`examples/libraries/mechanics/settings.json` configures a double-jump controller, attack timing,
a ricocheting projectile and best-of rounds. Attack definitions are typed AttackSet entries:
set stable positive IDs, allowed combo IDs and cancelFrom explicitly. Graph validation rejects
unknown combo edges. `attackConfig(settings,id)` cancels into combos from recovery start by default.
RecoilConfig is a typed public settings struct; angles use turns and recovery is per simulation step.

Narrative JSON uses `readStory` and the example `examples/libraries/mechanics/story.json`. Every node and
choice has a localization key. Choice `next:0` ends the graph; conditions reference integer fact IDs.
Missing facts fail their conditions. Define an explicit ending choice even for a final dialogue node.
Unknown fields, duplicate IDs, broken edges and invalid integer values are rejected during loading.

## Locomotion modes

`genre/LocomotionModes.h` adds `LocomotionModeConfig/State/Input/Result` and `stepLocomotion`. It wraps
`stepMotion` for Ground/Air (behaviour is bit-identical on flat ground) and adds modes driven only by
`LocomotionEnvironment`, the per-tick report of the collision owner:

- **Slopes:** ground normal with `normal.y >= cos(maxSlope)` is walkable and the velocity follows the
  plane; steeper ground slides along the downhill tangent (slideAcceleration, capped at slideSpeed),
  with no jump. Events SlideStart/SlideEnd.
- **Ledge:** while falling (or on grab) next to a reported ledge whose top is ledgeMin..ledgeMax above
  the feet: hang, shimmy with wish.x along cross(up, normal), jump/up climbs (timed LedgeClimb phase),
  drop/down releases. A released ledge is ignored for ledgeRegrabTicks.
- **Ladder:** grab attaches, vertical*ladderSpeed; ladderTop + up runs a timed exit phase onto the top,
  ladderBottom/grounded + down exits to Ground; jump pushes off along the ladder normal.
- **Swim:** immersion >= swimEnterDepth enters (not while rising), < swimExitDepth leaves. Buoyancy
  drives the body to floatDepth; vertical input dives/surfaces (Dived/Surfaced at diveDepth); a jump
  with the head above water leaves the water at waterJumpSpeed.
- **Climb:** grab on a climbable wall (climbEnabled); moves along the wall, consumes stamina per tick
  (built-in counter or the owner's pool through `stepLocomotionWithStamina`), wall-jumps, reaches a
  reported ledge at the top or falls with StaminaDepleted.
- **Mantle/vault:** jump next to an obstacle mantleMin..mantleMax high starts a timed phase: rise for
  the first half, move over obstacleDepth for the rest. On the ground, obstacles up to vaultMaxHeight
  taken at >= vaultMinSpeed vault in vaultTicks and keep momentum. A ceiling during the rise aborts.
- **Dash (0.3.0):** `dashPressed` dashes along wish (or `facing` when there is no wish) at dashSpeed for
  dashTicks with no gravity, then leaves at dashEndSpeed. Ground dashes are free; airborne ones use one of
  `airDashes`, refilled on landing or touching a wall move. dashCooldownTicks after the dash ends; a wall
  ahead (`wallContact`, normal against the dash) stops it with no momentum. Events DashStart/DashEnd.
- **Wall slide (0.3.0):** airborne, falling, `wallContact` reported and wish pushing into the wall: fall
  speed is capped at wallSlideSpeed; jump wall-jumps (contactNormal*wallJumpPush + jumpSpeed). Stops when
  grounded, the contact ends or the push stops.
- **Wall run (0.3.0):** airborne with `wallContact` and speed along the wall >= wallRunMinSpeed: runs
  along the wall tangent at wallRunSpeed (same direction as before), vertical speed starts at max(vy,0)
  and falls with gravity*wallRunGravityScale, up to wallRunTicks. Ends on ground, lost contact, drop or
  timeout (then wallRunCooldownTicks before the next run); jump leaves with push + run speed + jumpSpeed.
- **Grapple (0.3.0):** the owner aims (raycast) and reports `grappleAnchor` + `grappleOffset` (anchor minus
  body) every tick; `grapplePressed` attaches when the offset is grappleArrive..grappleMaxLength. Pull
  (default) flies to the anchor at grappleSpeed and lets go within grappleArrive. Swing (`grappleSwing`)
  keeps gravity and light air control, the rope only pulls (outward radial velocity is removed when taut,
  stretch is corrected at up to grappleSpeed) and `vertical` reels at grappleReelSpeed. Jump, `grappleReleased`,
  a lost anchor or grappleTicks let go. Events GrappleAttach/GrappleRelease.
- **One-way platforms (0.3.0):** the owner sets `groundOneWay` when standing on one; drop on it leaves
  the ground (DropThrough) and `LocomotionResult::ignoreOneWay` stays true for oneWayDropTicks so the
  collision sweep lets the body fall through. `oneWaySupports(top, previousFeet, feet, vy, ignoreOneWay)`
  is the owner's landing test: only from above, not while rising, not during drop-through.

- **Glide (0.3.0):** airborne, falling, no wall, `jumpHeld` (a level, not the jump press): fall speed is capped at
  glideFallSpeed and the body moves at glideForwardSpeed along wish (or `facing`). Ends on release, ground or a wall.
- **Same wall (0.3.0):** `env.wallId` (0 = unknown) blocks the wall the body just jumped off for wallReattachTicks and
  a wall whose run timed out until the body lands; `env.wallRunnable=false` walls only allow sliding.
- **Actor host:** rules `locomotion` drives engine/actor characters through this machine with client prediction
  (docs/fps.md § Locomotion modes). The earlier separate traversal-moves package was folded in here (one owner).

All moves need their own input edge or environment report, so 0.2.0 callers behave bit-identically; the
0.2.0 configuration hash and state hash are unchanged while the new fields keep their defaults (the
test pins the 0.2.0 configuration hash).

The owner keeps dt constant (phase velocities are computed at entry), calls once per tick, and moves the
body with swept collision. Invalid config/state/input, dt outside (0,1] and repeated/backwards ticks
return nullopt with the state untouched. All state (including the nested MotionState and mantle phase)
is persisted by `genre::save/load` (state kind 21; 0.2.0 kind 20 records still load) and hashed by `locomotionHash`; bind
`locomotionConfigHash` in the save envelope. Presentation climbing/IK (surface-locomotion.md) reads the
mode and events; it does not decide them. Network prediction/rollback is the owner's concern: restore
the saved record and replay the same inputs.

## Runtime contracts

**Motion:** `jumpPressed` is an input edge, not a held button. The physics owner must provide the actual
collision result on the next tick. Walking off a ledge consumes the ground jump once the coyote window
expires. A buffered press may fire on landing before expiry. The policy clamps terminal falling speed
at 1000 units/second and accepts dt in (0,1]. It does not add extra jumps to the FPS motor automatically.

**Melee:** one active attack owns a sorted list of already-hit target IDs. Use stable packed entity IDs
that fit positive int64 (or project-owned IDs). `recordMeleeHit` records only active-window contacts;
call it after the authoritative spatial/team check. `stepMelee` calls authorization only when an attack
can start; make spending atomic in that callback and issue resulting effects through the existing owner.
`resolveMeleeContact` prioritizes invulnerability, then parry, then block, then normal hit. It does not
compute another damage formula. Input buffering expires; no hit may be emitted twice for one swing.

**Weapons:** use `sim.rng()` with `sampleSpread`; invalid spread consumes no RNG. Sampling uses uniform
integer yaw/pitch offsets, not a uniform solid-angle cone. Persist recoil if it changes authoritative aim.
Projectile movement uses the world's real swept AABB collision (radius as equal half-extents), avoiding
fast-projectile tunneling through boxes. One impact is handled per tick; leftover travel after bounce is
discarded. Every impact is returned for the damage/effects owner to process. Lifetime counts completed
steps, so lifetime=1 moves once. Projectiles leaving +/-100000 world bounds are clamped and terminated.
No physics position, velocity, ammunition or damage is silently copied into the existing FPS actor state.

**Matches:** initialize unique positive team IDs with makeMatch. `awardScore` accepts nonnegative points
only during live/overtime, with strictly increasing event IDs per team. Persist those IDs across rounds;
never reuse them while delayed commands can arrive. Step evaluates score/clock transitions. Overtime
ends on a sole leader or its limit; tied rounds may draw. Match win uses round wins. Capture points
freeze while contested, decay progress by one per empty tick, and commit ownership at the threshold.
The caller validates presence and awards associated score/rewards. Presence counts are not trusted input.

**Narrative:** available choices are stable by ID. `chooseStory` rechecks conditions, applies all fact
changes to a copy, rejects integer overflow, commits the next node and records the command ID atomically.
One explicit choice produces one transition; loops are allowed without recursive auto-execution.
Only project-owned story facts are mutated. For rewards/inventory, use an existing transactional owner
and an idempotent event from the committed story transition; do not treat a fact increment as a wallet.

## State and verification

`genre::save/load` provides version-1 Archive records for MotionState, MeleeState, RecoilState,
ProjectileState, MatchState, CaptureState and StoryState. Each subsystem needs its own key;
records include a state-type discriminator. Load validates limits and canonical encoding, rejects
truncation/trailing data without replacing destination. Bind the exact immutable configuration and
definition versions in the project save envelope. `storeBytes/loadBytes` reuse runtime/NativeBytes.h
to bridge records to NativeState arrays. Bot persistence uses the same byte bridge.

Run catalog.py check, generate_gameplay.py --check, tests/libraries/run.py and native_consumer.py.
Run root `aiverse_library_action_bots_tests` and the standalone test under ASan/UBSan. For engine wiring, add
real gameplay acceptance and replay/save checks. Current tests exercise the C++ policies and real
collision; they are not a claim that a complete platformer/fighting/story UI is shipped. No rendering
changes in this batch. Windows, Metal presentation, mobile and web runtime paths remain unverified.

The broader proposed scope is in [genre-mechanics-roadmap.md](genre-mechanics-roadmap.md).

## Verified integration snapshot (2026-11-11)

AIVERSE namespace/targets/includes were used for the final integration. All 5771 engine checks,
9 standalone library suites, native/export consumer builds and all three 200-tick native restore
modes passed. Separate RTS/FPS controller tests compare 300 ticks after a fresh restore. Real
library-controlled matches completed: skirmish at tick 8081 (217 commands), FPS arena at tick 264
(2640 commands, 58 shots, 5 deaths). All 30 templates ran without process errors; fourages reached
its 1800-second limit, and the four FPS reference-template runs were 30-second smoke tests without
winners. ASan/UBSan passed the genre and navmesh regression scenarios. Cross-platform runtime and
rendered UI remain outside this verification.

## Combat actions (combat-actions 0.1.0)

Header `genre/CombatActions.h` (+ `CombatConfigured.h` settings adapters, `CombatData.h` hitbox JSON).
Target `AIVERSE::lib_combat_actions` (depends on `lib_melee_combat`, `aiverse_engine`); native OBJECT
modules call `aiverse_native_use_libraries(target combat-actions)`. Skill: `skills/gameplay/aiverse-combat-actions`.

**Shapes and hits:** Fixed metres; yaw in turns around +Y (yaw 0 faces +Z, +X is right). `CombatShape` is a
sphere (centre a), capsule (segment a..b) or box (centre a, half extents, yaw-only rotation, radius 0).
`overlaps` is exact for sphere/box/box-box (SAT) and uses a deterministic integer ternary search over the
segment parameter for capsules; touching counts. `HitboxDef{id,from,to,shape}` is live for attack ages
`[from,to)` which must lie inside the attack's active window. `collectMeleeHits` transforms hitboxes by the
attacker pose and hurtboxes by each target pose, skips self, same nonzero team (unless friendlyFire) and
targets already hit this swing, and records hits through `recordMeleeHit`. Contacts are sorted by target ID
and name the first overlapping hitbox/hurtbox by ascending IDs. Invalid data or duplicate target IDs return
nullopt without touching state. Overlaps are sampled per tick (no sweep between ticks).

**Defense:** `stepDodge` (authorize callback, cooldown counted from the dodge end) and `dodgeInvulnerable`
(`[invulnFrom,invulnTo)` from the start). `stepGuard` raises/lowers; raising opens a `parryTicks` window
unless the previous raise was less than `rearmTicks` ago. `insideGuardArc` compares the attacker bearing with
the defender yaw (`halfArc` turns each side). `resolveCombatContact` feeds Melee.h `resolveMeleeContact`
(invulnerable > parry > block > hit); `unblockable` skips the guard.

**Poise:** integer milli-units. `stepPoise` once per tick (initializes to maximum, refills
`recoveryPerTick` after `recoveryDelay` since the last poise damage, resets to full after a break stun).
`applyPoiseHit` on the same tick: Hit drains full damage + hit-stun, Blocked drains `blockScaleMilli/1000`
+ block-stun, Parried/Evaded drain nothing. Reaching 0 breaks poise (`breakStunTicks`); while broken further
hits add nothing. `applyParryStagger` stuns the parried attacker; `interruptMelee` cancels the swing.

**Lock-on:** `lockScore = distance/range*distanceWeight + |angle|/halfAngle*angleWeight`; lower wins,
ties by smaller ID. `stepLockOn`: break on missing/untargetable/beyond `breakRange`; toggle releases or
acquires; switch picks the nearest angular neighbour on that side among scorable candidates (no wrap),
then distance, then ID. Candidate visibility (`targetable`) comes from the owner's authorized senses.

**Settings:** optional `combat` section in `libraries/spec/gameplay.json` (configuration 0.3.2):
dodgeTicks/dodgeInvulnFrom/dodgeInvulnTo/dodgeCooldown, blockHalfArcMilli (milli-turns), parryTicks,
parryRearmTicks, poiseMilli, poiseRecoveryMilli, poiseDelayTicks, blockPoiseMilli, hit/block/break/parry
stun ticks, lockRangeMilli/lockBreakMilli (milli-metres), lockHalfAngleMilli (milli-turns), lock weights.
The loader rejects `dodgeInvulnFrom > dodgeInvulnTo`, `dodgeInvulnTo > dodgeTicks` and
`lockRangeMilli > lockBreakMilli`. Hitboxes: `readHitboxes(json, attacks)`, see
`examples/libraries/mechanics/hitboxes.json`; unknown keys/attacks, frames outside the active window, bad shapes
and non-ascending IDs fail with path-qualified messages.

**State:** `CombatActorState{dodge,guard,poise,lock}` and each member are `genre::save/load` records
(kinds 32..36 reserved for this package), canonical and validated on load. `combatHash` / `hashCombatState`
hash the canonical bytes for the simulation checksum. All steppers reject repeated/backwards ticks.
`ActionBotsConsumer.cpp` runs one swing into a defender, resolves the contact, applies poise and stores
`genre.combat`, `genre.combat_swing` and `genre.combat_hash` in NativeState. Verified only with g++ 11
(Linux VM): header syntax checks, `aiverse_library_action_bots_tests` sources built by hand (also ASan/UBSan) and
the consumer function in a standalone driver. Full engine build, aiverse_tests, CMake isolation tests,
native module export and headless restore matches were not run for this package.

## Weapons and ballistics (weapon-policies 0.2.0)

New headers compose `Weapons.h` without changing it: `genre/Ballistics.h` (penetration, explosions,
aiming), `genre/WeaponMods.h` (ammo feeds, charge, attachments), `genre/WeaponData.h` (settings
adapters, weapons JSON) and `genre/WeaponPersistence.h` (save/load, hashing). All math is Fixed/integer;
invalid input returns `std::nullopt` (or `false`) without calling owner callbacks or mutating state.

**Penetration.** `traceLayers(world, start, delta, materialOf)` returns every collider crossed by the
segment in (entry, collider id) order with geometric thickness (box entry/exit from two swept casts;
triangles are zero-thickness sheets). Overlapping colliders are separate layers. `resolvePenetration`
walks the layers with a `MaterialTable`: each layer costs `resistance * thickness` power
(thickness at least `minThickness`), damage and speed are multiplied by `1 - falloff * thickness`
(floored at 0). It stops on unknown/impenetrable material, exhausted power, `minDamage`, `minSpeed`
or `maxLayers`, reporting `PenetrationStop` and per-layer `damageIn` (damage for that layer's occupant)
and exit values. Applying damage to occupants remains the combat owner's job.

**Explosions.** `resolveExplosion(config, center, targets, exposure)`: full effect inside `innerRadius`,
linear falloff to `edgeScale` at `outerRadius`, nothing beyond. Distance is to the target's bounding
sphere (radius). Targets need unique positive IDs. The owner-supplied `exposure(target)` (LOS/cover, 1
visible, 0 occluded, clamped) is called once per in-range target in (distance, id) order, never for
out-of-range ones, and stops at `maxTargets` exposed hits. Occluded targets are omitted. Results carry
damage, impulse magnitude and direction (up for a coincident target), in the same order regardless of
input order.

**Ammo feeds.** `stepFeed(config, state, tick, {fire, reload, cancel}, draw)` is a per-tick state machine
(one call per weapon per tick, strictly increasing ticks). Kinds: Magazine (whole reload, optional longer
empty reload), Belt (each shot draws from the owner's reserve), PerShell (one round per `shellTicks` after
`reloadStartTicks`), Energy (no ammunition). Optional heat on every kind: overheat at `heatCapacity`,
locked at least `overheatTicks` and until `heat <= recoverHeat`; cooling `coolPerTick` per elapsed tick.
`intervalTicks` and `spinupTicks` (held-trigger ticks before the first shot) are optional cadence rules.
`draw(n)` must atomically remove up to n rounds from the owner's reserve (inventory, meta wallet, ...)
and return the granted count; it is only called after validation, so the step always commits. Order per
tick: cooling/recovery, reload cancel/interrupt, reload start (explicit or auto on dry fire), reload
progress, fire. Firing with rounds left interrupts an interruptible reload: magazine progress is lost,
inserted shells stay. These records are separate from `modules/fps` actor ammo: never mirror one magazine
in both owners.

**Charge modes.** `stepCharge(config, state, tick, {held, cancel})` (level input, one call per tick).
Release before `minTicks` cancels (or fires tier 0 with `fireBelowMin`); held ticks are capped at
`maxTicks`; `tier` counts reached thresholds, `fraction` is min-to-max progress, `scale` is the tier's
scale (or `baseScale`). `autoReleaseTicks` fires automatically and latches until the trigger is released.

**Attachments.** `WeaponFrame` (stats with base/min/max, allowed slots) + `AttachmentSet` (one slot each,
add/mul modifiers). `equipAttachment` validates slot/ID and returns the replaced attachment;
`resolveStats` applies base, then every Add, then every Mul (slot id ascending, authored order,
sequential Fixed rounding), then clamps. Equip order never changes the result. Intermediates are clamped
to +/-1e10 so no data overflows.

**Aiming.** `solveLaunch(delta, speed, gravity)` returns 0, 1 or 2 launch solutions (low/high arc,
gravity along -Y as in `ProjectileConfig`). It solves for flight time, so the analytic trajectory passes
through the target up to Fixed rounding and |velocity| approximates `speed`; a power-of-two scaled
discriminant keeps large ranges inside Q47.16. `solveIntercept(config, origin, target, velocity, ...)`
leads a constant-velocity target with at most `maxIterations` solves; `converged` reports consecutive
flight times within `tolerance` seconds. `found=false` when the predicted point becomes unreachable.

**Configuration.** Generated sections `penetration`, `explosion`, `ammoFeed` (`kind`: 0 magazine, 1 belt,
2 perShell, 3 energy), `charge` (`tiers` evenly spaced from minTicks to maxTicks, scales from minScale
to maxScale) and `aimSolver`, all milli-units/ticks and optional. Adapters: `penetrationConfig`,
`explosionConfig`, `feedConfig`, `chargeConfig`, `aimConfig`; `weaponSettingsErrors` reports readable
cross-field problems (ammoPerShot vs capacity, shellTicks, recoverHeat, autoRelease, tier spacing).
Tables use `readWeaponDefinitions` (`examples/libraries/mechanics/weapons.json`): `materials`, `frame`,
`attachments`; unknown keys, duplicates, unknown slots/stats, bad ops and ranges throw
`JsonError("weapons.<path>: ...")`. Example settings: `examples/libraries/mechanics/weapon-settings.json`.

**State.** `FeedState`, `ChargeState` and `LoadoutState` use `genre::save/load` (version 1, kinds 16-18;
canonical encoding, invalid records rejected). Store each in its own NativeState key and bind the
immutable configs/definitions in the project save envelope. `hashWeapon(hasher, value)` / `weaponHash`
fold the canonical encoding of states and of per-call outcomes (penetration, explosion hits, launch,
feed/charge steps) into the owner's checksum. `ActionBotsConsumer.cpp` validates settings and definitions,
runs each policy once and stores initial feed/charge/loadout records.

Verified: header syntax checks (g++ 11, `-Wall -Wextra -Werror -pedantic`), `action_bots_tests.cpp` with g++
(also under ASan/UBSan) covering penetration chains, explosion ordering/falloff/occlusion, feed/reload/
overheat sequences, charge tiers, attachment stacking, aim accuracy, save/restore and invalid data, and a
standalone run of the ActionBotsConsumer function. Not verified in that change: CMake/full engine build,
`aiverse_tests`, headless matches, MSVC/clang, platform runtimes.

## Match objectives (match-rules 0.2.0)

New headers compose `Match.h` without changing it: `genre/MatchObjectives.h` (policies, scoring bridge,
persistence), `genre/MatchObjectivesConfigured.h` (settings adapters) and `genre/MatchObjectivesData.h`
(layout JSON). Every stepper takes integer ticks, rejects repeated/backwards ticks and invalid config/state/
input with `std::nullopt` without mutating state, and returns `ObjectiveEvents` (`kind`, `team`, `subject`,
`value`; team 0 is informational, e.g. a draw). Distances are Fixed metres. The owner supplies only
validated facts: `Occupants` (team -> bodies present, e.g. counted with `insideZone`), cart pushers/defenders,
deaths, bodies inside an extraction zone, bomb carrier/defusers/pickups and gate crossings (`crossesGate`).

- **Zones / KotH.** `stepZone`: one present team captures at `min(bodies, maxCapturers)` per tick; another
  team first drains existing progress; empty zones decay by `decayPerTick`; the owner's presence reverts enemy
  progress at its own rate. `ContestRule::Freeze` freezes on any second team, `Majority` advances the strict
  majority by the body difference (ties freeze). `neutralizeFirst` makes an owned zone neutral at the threshold
  before it can be captured. `ZoneContested` fires when contest starts; `state.contested` is the current flag.
  Hold scoring: `ZoneHoldTick` every `holdScoreInterval` ticks while the owner controls the zone (or merely owns
  it with `holdRequiresPresence=false`); the capture tick counts. `kingOfTheHill(captureTicks, interval)` is the
  preset; `activeHill(HillRotation, start, tick)` gives the rotating hill index (reset the zone on rotation).
  Match.h `stepCapture` is unchanged (simple variant: resets instead of drains).
- **Payload.** `makePayloadTrack(points, checkpoints)` (polyline, strictly ascending checkpoints inside the
  length), `payloadPoint` maps progress to a position. `stepPayload(config, track, state, attackers, defenders,
  tick)`: pushers move the cart at `pushSpeed * (1 + extraPusher * (n - 1))`, n capped by `maxPushers`;
  defenders block when `contestBlocks`; after `reverseDelayTicks` without attackers it rolls back at
  `reverseSpeed`, never behind a reached checkpoint with `checkpointLock`. `PayloadCheckpoint` carries
  `checkpointBonusTicks` for `extendClock`; `PayloadDelivered` is terminal.
- **Elimination.** `makeElimination(config, roster)`; `stepElimination(config, state, tick, deaths)` (unique
  living players only). `lives` counts the first life (0 = unlimited). Respawn at the first wave
  (`start + k * respawnWaveTicks`) not earlier than death + `respawnDelayTicks` (wave 0: individual timer).
  A team with no lives left (or every member dead at once with `wipeEliminates`) emits `TeamEliminated`; when
  at most one team remains, `LastTeamStanding` (team 0 and `lastStanding = -1` for a mutual wipe).
- **Extraction.** `stepExtraction(config, state, tick, inside)`: from `opensAtTicks` after the first step,
  each body carrying `requiredItems` progresses one tick, frozen while another team is inside
  (`contestBlocks`); leaving resets (`resetOnLeave`) or freezes progress. `Extracted` once per player.
- **Bomb / defuse.** `makeBomb(attackers, defenders, carrier)`; `stepBomb` with `BombInput{plantSite,
  defusers, pickups, carrierDown}`. Only the carrier plants (switching site restarts); releasing interrupts
  (`plantResets`); a downed carrier drops the bomb; the lowest attacker ID among pickups takes it. Once
  planted (`BombPlanted.value` = explosion tick) the current defuser keeps priority, else the lowest defender
  ID; a kit uses `kitDefuseTicks`; switching/releasing interrupts (`defuseResets`). The fuse is checked first,
  so a defuse finishing on the explosion tick loses. `bombPending` reports a planted bomb for overtime.
- **Route gates.** `makeRoute(racers)`; `stepRoute(config{gates, laps}, state, tick, crossings)` applies
  crossings per racer in given order and ignores out-of-order gates: `GatePassed`, `LapCompleted`,
  `RouteFinished` (value = place). `routeStandings`: place, then lap/gate progress, earlier last gate, ID.
- **Clock and overtime.** `startClock(config, tick)` (limit = `matchRules.roundTicks` via
  `objectiveClockConfig`), `extendClock` (bounded by `maxDeadlineTicks` from the start; leaves overtime),
  `stepClock(config, state, tick, contested)`: at the deadline a contested objective (owner-defined:
  `zone.contested`, attackers on the cart, `bombPending`, ...) starts overtime, which ends `graceTicks` after
  the last contested tick or at `maxOvertimeTicks` (0 = uncapped) with `OvertimeEnded` + `TimeExpired`.
- **Spectators.** `spectatorDied(config, state, killer, tick)` then `stepSpectator(config, state, tick,
  candidates, cycle)`: kill cam on a living killer for `killCamTicks` (cycling ends it), then follow: keep the
  current target while eligible, else the first eligible after it in the order teammates by ascending ID then
  enemies by ascending ID (`allowEnemies`), wrapping; nobody eligible -> `Free`. `cycle` +1/-1 walks the order.
- **Scores.** `awardObjectiveEvents(match, scoring, events, nextEvent)` awards points per event kind through
  `awardScore` with the owner's strictly increasing event counter; all awards commit or none. 
  `awardObjectiveWin(config, match, team, nextEvent)` makes the team the sole leader with at least
  `scoreToWin`, so the next `stepMatch` closes the round. Built-in victory modes keep their own owners.

**Configuration.** Optional generated section `objectives` (configuration package 0.3.2 spec): zone*,
holdScoreInterval/holdRequiresPresence, hillRotateTicks/hillCount, payload* (milli-metres per tick),
eliminationLives/respawnDelayTicks/respawnWaveTicks/wipeEliminates, extraction*, bomb*, overtimeEnabled/
overtimeGraceTicks/overtimeMaxTicks/clockMaxTicks, spectator*, routeLaps. The loader rejects
`zoneDecayPerTick > zoneCaptureTicks` and `bombKitDefuseTicks > bombDefuseTicks`; `objectiveSettingsErrors`
reports hill rotation without a period, clockMaxTicks below roundTicks, waves with a single life, grace
beyond the overtime cap and kit defuses that cannot beat the fuse. Adapters: `zoneConfig`, `hillRotation`,
`payloadConfig`, `eliminationConfig`, `extractionConfig`, `bombConfig`, `objectiveClockConfig`,
`spectatorConfig`, `routeConfig(settings, gates)`. Layouts: `readObjectiveLayout` (zones with kind
capture/hill/extraction/bombSite, payload path + checkpoints, route gates); unknown keys, duplicate IDs, bad
kinds, short/repeating paths, checkpoints outside the path, non-ascending gate IDs and short normals throw
`JsonError("objectives.<path>: ...")`. Examples: `examples/libraries/mechanics/objectives.json`,
`examples/libraries/mechanics/objective-settings.json`.

**State.** `ZoneState` 40, `PayloadState` 41, `EliminationState` 42, `ExtractionState` 43, `BombState` 44,
`RouteState` 45, `ObjectiveClockState` 46, `SpectatorState` 47 (kinds 40..47 reserved for this package;
version 1, canonical, validated on load). Store each in its own NativeState key; bind settings and layout
versions in the save envelope. `hashObjective(hasher, state)` / `objectiveHash` fold the kind + canonical
bytes into the checksum; `hashObjective(hasher, events)` hashes per-tick outcomes. `ActionBotsConsumer.cpp`
(`libraryMatchObjectivesConsumerExample`) validates settings and a layout, steps a zone, cart and clock
once, awards events through the match and stores six records.

Verified with g++ 11 only (Linux VM): header syntax checks (`-Wall -Wextra -Werror -pedantic`),
`action_bots_tests.cpp` built by hand and run (also under ASan/UBSan) covering every mode, contest/decay/
interruption edge cases, a multi-mode 80-tick match restored mid-way with identical hashes, invalid
records/settings/layouts, and the ActionBotsConsumer chain in a standalone driver. Not verified: CMake/full engine
build, `aiverse_tests`, native module export, headless matches, clang/MSVC, platform runtimes.

## Stealth and senses (stealth-senses 0.1.0)

Headers `genre/Senses.h` (policy), `genre/SensesConfigured.h` (settings adapters), `genre/SensesData.h`
(disguise/hiding JSON) and `genre/SensesPersistence.h` (save/load, hashing). Target `AIVERSE::lib_stealth_senses`
(depends on `aiverse_engine`); native OBJECT modules call `aiverse_native_use_libraries(target stealth-senses)`.
Skill: `skills/gameplay/aiverse-stealth-senses`. This is a generic per-agent perception policy for guards, monsters and
bots; RTS fog of war stays in `modules/rts` (RtsVision). Long-term memory/threat ranking can compose `ai-perception`.

**Tick.** `stepSenses(config, defs, state, tick, input, los, occlusion)` once per authoritative tick, strictly
increasing ticks; invalid config/definitions/state/input (duplicate or non-positive IDs, out-of-range
multipliers 0..4000, unknown disguise/spot IDs, bad noise radius) or a repeated/backwards tick return nullopt and
leave the state untouched. Input lists may arrive in any order; they are processed by ascending ID. Order inside a
tick: expire markers, deliver due alerts, disguise equip/blow, hiding exits, sight, hiding entries, hearing,
trail detection, marker deposits, suspicion, alert broadcasts, search, records. Observers absent from the input
are frozen (no decay, no search progress); alerts addressed to them are dropped (`AlertDropped`).
`stepSensesOpen` uses always-visible / unoccluded callbacks (tests, open fields).

**Sight.** Fixed metres; yaw in turns around +Y (yaw 0 faces +Z). Eye = position + eyeHeight. Zones: Focus
(|bearing| <= halfAngle, distance <= range; strength nearMilli inside nearRange falling linearly to farMilli at
range), Near (any bearing within nearRange, nearMilli) and Peripheral (|bearing| <= peripheralHalfAngle,
distance <= peripheralRange, peripheralMilli); the strongest applies. Strength is then multiplied by the
target's light/cover/stance/visibility and the observer's sightMilli (milli, capped at 1000). Only samples
>= `sight.minMilli` reach `los(agent, target)`, called in (observer id, target id) order, at most
`sight.maxQueries` per tick (`losSkipped` counts the rest). Self and same nonzero team are never sensed.

**Hearing.** `NoiseEvent{id, source, team, position, radius, loudnessMilli}`; source 0 = anonymous disturbance
(capped at Searching). Strength = loudness * (radius - distance)/radius * occlusion/1000 * hearingMilli/1000.
At most `hearing.maxNoises` events per tick are processed, loudest first then smaller ID (`NoiseDropped`
events for the rest). `occlusion(agent, noise)` (milli 0..1000, clamped) runs in that noise order then listener
ID, only for listeners whose unoccluded strength reaches `thresholdMilli`, at most `hearing.maxQueries` per tick.
Same-team noises are ignored; hidden targets still make noise.

**Trails.** `SenseTarget::leaveTrail` deposits a marker (strength trailMilli) after this tick's detection.
Markers decay linearly to zero over `trail.lifetime` and are removed then; beyond `maxMarkers` the oldest goes.
Observers sense the strongest marker per owner within `trail.range` (scaled by distance and trailMilli,
>= minMilli; ties by smaller marker ID) without LOS.

**Suspicion.** One `AwarenessRecord` per (observer, target): gain per tick = (sight*sightGain + hearing*hearingGain
+ trail*trailGain)/1000, scaled by an active disguise. Levels: >= alertAt Alert, >= searchingAt Searching,
>= suspiciousAt Suspicious (1 <= suspiciousAt < searchingAt < alertAt <= maximum). Without stimulus the meter
decays by decayPerTick per tick starting decayDelay ticks after the last stimulus (exact across skipped ticks),
never below searchingAt for the active search target; records at 0 are dropped. The last known position follows
sight > hearing > trail; alerts update it when newer.

**Alerts.** A sensed transition into Alert (or any transition with `alert.relay`) schedules `PendingAlert`s to
allies of the same nonzero team within `alert.radius` of the sender that are not already Alert about that
target, delivered `alert.delay` ticks later (bounded by `maxPending`). Receipt raises the receiver's meter to
`receivedMilli` and shares the sender's last known position and its tick.

**Search.** When the strongest Searching/Alert record is not sensed this tick, the observer starts one search:
points = last known position, then owner `SearchCandidate`s within `candidateRadius` by (distance, ID), up to
`maxPoints`. `searchGoal(state, observer)` is the current point; reaching it (horizontal distance <=
pointRadius, one point per tick) emits `SearchPointReached`. A new stimulus (or a newer shared position)
re-plans and extends the deadline; seeing the target at Alert ends with `SearchFound`. Visiting every point or
`giveUpTicks` without contact ends with `SearchGaveUp` and drops the meter to `suspiciousAt`.

**Disguises.** `DisguiseDef{id, factions, zones, blownBy, scaleMilli, trespassScaleMilli}`: observers of the
listed teams scale gains from the wearer by scaleMilli inside the zones (empty = everywhere), by
trespassScaleMilli elsewhere. Any action in blownBy blows it (`DisguiseBlown`) for everyone until the owner
equips again (`equipDisguise` > 0; 0 removes).

**Hiding.** `enterHiding` succeeds within `hiding.enterRange` of the spot and below its capacity, otherwise
`HidingRefused`. Observers whose LOS succeeded on the entry tick keep seeing the target (`revealedTo`); all other
observers cannot see it (no LOS call) until their search reaches a candidate carrying that spot
(`HidingRevealed`). `exitHiding` or moving beyond enterRange exits (`HidingExited`, extra 1 when automatic).

**Outputs for bots.** `PerceivedTarget{observer, target, level, suspicion, lastKnown, lastKnownTick, lastSense,
sensedNow, visibleNow, strengthNow, searching}` sorted by (observer, target), one per record of present
observers. This is the contract for action bot policies: chase/engage on `visibleNow && level==Alert`, investigate
`lastKnown` or `searchGoal` when Searching, idle otherwise. `SenseEvent{kind, observer, target, value, extra}`
lists transitions in tick order. Callers convert records to `ai-perception` observations if they need TTL memory.

**Settings.** Optional `senses` section (configuration 0.3.3): sight* / peripheral* (milli-metres, milli-turns,
milli strengths, sightQueryBudget), hearingThresholdMilli, noiseBudget, occlusionBudget, noiseMaxRadiusMilli,
trail*, suspicion thresholds/gains/decay, alert*, alertRelay, search*, hideEnterRangeMilli. The generated loader
rejects relation violations (`senses.sightNearMilli: must not exceed sightRangeMilli`, ...);
`sensesSettingsErrors` adds strict threshold order. Example: `examples/libraries/mechanics/senses-settings.json`.
Definitions: `readSenseDefinitions` (`examples/libraries/mechanics/senses.json`); unknown keys, duplicate IDs,
empty factions, bad positions/capacities/scales throw `JsonError("senses.<path>: ...")`.

**State.** `SensesState` (kind 48) holds observers (records + search), markers, pending alerts, disguises and
hiding; `ObserverState` 49, `SearchState` 50, `DisguiseState` 51, `HidingState` 52 are also records. Kinds 48..55
are reserved for this package. Records are canonical and validated on load. `sensesHash` hashes states and
reports; `sensesConfigHash` binds the config. `removeSenseAgent` drops a destroyed entity everywhere.
`ActionBotsConsumer.cpp` (`librarySensesConsumerExample`) runs one tick for a guard pair and an intruder and stores
`genre.senses`, `genre.senses_hash` and `genre.senses.config`.

Verified only with g++ 11 (Linux VM): header syntax checks (`-Wall -Wextra -Werror -pedantic`),
`action_bots_tests.cpp` built by hand (also under ASan/UBSan) covering cones/ranges, LOS order and budget, noise
occlusion/budget, suspicion thresholds/decay, alert delay/relay, search planning/give-up/re-plan, disguises,
hiding/reveal, trails, save/restore determinism and invalid data, and the ActionBotsConsumer chain in a standalone
driver. Not run: CMake/isolation, `aiverse_tests`, native module export, headless restore matches, clang/MSVC.

## Genre bots (action-bots 0.1.0)

Headers under `bots/`: `ActionBotCommon.h` (difficulty, perception record, target pick), `MeleeBot.h`, `RangedBot.h`,
`ObjectivePolicy.h`, `SquadRoles.h`, `ActionBotPersistence.h`, umbrella `ActionBots.h`, settings adapters
`ActionBotConfig.h`. Target `AIVERSE::lib_action_bots` (depends on `combat-actions`, `weapon-policies`,
`configuration`); native OBJECT modules call `aiverse_native_use_libraries(target action-bots)`. Skill:
`skills/ai/aiverse-action-bots`. Namespace `aiverse::lib::bots`; the policies are independent of genre labels.

**Contract.** Each policy is a pure decision step: one call per bot (or squad) per strictly increasing tick
(repeated/backwards ticks and invalid input return nullopt with state untouched). It reads an owner-supplied
snapshot and returns the same input a player produces; the owner applies it through its ordinary authorization
(`stepMelee`/`stepDodge`/`stepGuard`/`stepLockOn`, `stepFeed`/`stepRecoil`, navigation, `Command`s). Bots never
write health, poses, ammunition, cooldowns or match state, and difficulty never changes stats. Run them on the
authoritative host only; replays record the resulting commands. Randomness only through the passed `Random&`
(`sim.rng()` or an RNG saved with the simulation); draws happen only for chances strictly inside (0,1000) and for
aim error > 0, so the stream is reproducible.

**Perception.** `PerceivedTarget{id,team,position,velocity,yaw,visible,guarding,vulnerable,healthMilli,threat}` is the
minimal hand-off from the owner's senses (LOS/FOV/hearing). Only visible hostile targets are engaged (same nonzero
team and the bot itself are skipped); the current lock/target is kept while visible, else nearest by distance then id.
`meleeThreat(attacks,meleeState,tick,reach)` derives the telegraph (attack id, start, windup, active, reach) from the
visible attack phase. A senses package can adapt its output to this struct without changing the policies.

**Difficulty.** `BotDifficulty{reactionTicks,decisionTicks,aimError,misreadMilli}`; presets `difficultyPreset(0..2)`
(easy 20/8/1/40 turn/600, normal 5/4/1/200/150, hard 2/2/1/2000/0). Reaction delays acting on a newly perceived
target and reading a telegraph (counted from the swing start); the decision interval re-plans movement and
re-samples aim error; misreads ignore a read swing.

**Melee bot.** `stepMeleeBot(config, attacks, dodge, guard, state, tick, self, seen, rng) -> MeleeInput`.
Spacing band `[minRange,maxRange]`: approach beyond, retreat inside, strafe within (side flips every strafeTicks;
outside `attackRange` the strafe also closes in). Openings: when idle and within `attackRange` it requests `opener`
with `openMilli` chance per tick (avoids mirrored trades), never into a raised guard when `respectGuard` unless the
target is `vulnerable` (recovery/stagger: always punished). Combos: only after a hit confirm on this swing, requested
when `age + bufferTicks >= cancelFrom` so stepMelee starts the follow-up at the cancel frame. Defense: a swing in
reach is read once after the reaction delay; the answer is Dodge (start at `activeStart - invulnFrom`, so the
i-frames cover the first active frames), Guard (raise at `activeStart - parryTicks/2`, perfect-parry window straddles
the first active frame; hold until the swing ends), Ignore (misread) or Retreat (no dodge ready and unblockable).
`dodgeMilli` biases dodge vs guard. Lock-on: toggles to acquire once reacted. Stagger/committed swings hold position.

**Shooter bot.** `stepRangedBot(config, feed, state, tick, self, seen, cover, rng) -> RangedInput`. View turns at
most `turnPerTick` per axis towards the solution plus seeded aim error, minus `recoilCompensationMilli` of the current
recoil. Hitscan aims at the reported position; projectile weapons (`projectileSpeed > 0`) lead through
`genre::solveIntercept` with `aim` (AimConfig) and do not fire when no solution exists. Fire (held trigger level) only
when aligned within `fireTolerance`, recoil settled under `recoilTolerance` (burst control), in `maxRange`, round
available and the feed Ready. Reload when the magazine cannot fire and reserve remains, or with no target below
`reloadIdleMilli`; never while engaging with rounds left. Heat hysteresis: stop at `heatStopMilli`, resume at
`heatResumeMilli` of capacity (or while Overheated). Cover: while hurt (`retreatHealthMilli`), reloading or cooling
with a target, choose the reachable candidate with the best `protectionMilli - distance*coverDistanceWeight` (ties by
id), keep it until the next decision, move towards it (still firing when possible). Band: approach beyond
`preferredRange`, retreat inside `minRange`, strafe between. Decisions Idle/Engage/Reload/Cool/Cover are diagnostics.

**Squad roles.** `stepSquad(config, state, tick, objective, stance, members) -> SquadPlan`. Counts per role from the
stance mix (`offense`/`defense` weights, largest remainder, ties by role index). Reassignment on the first call,
when the alive composition (ids, capability masks, stance) changes, or every `intervalTicks`; otherwise stored roles
and heading keep goals stable. Fill order Support, Flanker, Defender, Attacker; per slot the unassigned member with
the smallest key (cannot take the role, keep: same previous role < new or surplus role < other, squared distance to
the role anchor, id), so survivors keep roles after a death when counts allow. Goals: attackers in `attackShape` at
the objective, defenders on a ring of `defendRadius`, support in a line `supportDistance` behind, flankers in a
column `flankDistance` to the right of the heading. Orders are goals for each member's own controller/navigation.

**Objective hook.** `chooseObjective(weights, team, from, objectives, current) -> ObjectiveChoice{id,score,stance}`
over owner-supplied `ObjectiveInfo{id,kind(Capture/Hold/Escort/Attack/Defend),position,owner,valueMilli,progressMilli,
allies,enemies,active}`. Integer score: value, minus distance cost, plus neutral/enemy-owned bonus and this team's
progress for points it does not hold, threatened/ownedIdle for its own points and Defend objectives, escort + progress
for its own payload, contested bonus, stickiness for the current choice; ties by smaller id. Stance Defense for own
points/payloads and Defend objectives. Feed `ObjectiveInfo` from the match/objective owner (capture state, payload
progress); the policy does not evaluate any rules itself.

**Settings.** Optional `actionBots` section (configuration 0.3.3): reaction/decision ticks, `aimErrorMicro` (micro-
turns), misread, melee band/attack range/opener/strafe/dodge preference/use flags, shooter band, projectile speed and
gravity (milli), turn/fire/recoil tolerances (micro-turns), recoil compensation, reload/heat/retreat thresholds,
cover distance weight, squad interval, offense/defense role weights, formation spacing/support/flank/defend radius,
`attackShape` (0 line, 1 wedge, 2 column, 3 ring) and objective weights. The loader enforces the relations
`meleeMin <= meleeMax`, `shooterMin <= shooterPreferred <= shooterMax`, `heatResume <= heatStop`;
`actionBotSettingsErrors` adds readable cross-field errors (attack range below the band, projectile speed outside
0 or 63..1000000, gravity without speed, all-zero role weights). Example: `examples/libraries/mechanics/bot-settings.json`.

**State.** `MeleeBotState`, `RangedBotState` and `SquadState` are `genre::save/load` records (version 1, kinds 56,
57, 58; 59..63 reserved for later bot adapters), canonical and validated on load; `actionBotHash` /
`hashActionBot` fold them into the simulation checksum. Store each in its own NativeState key and bind configs,
attack sets and weapon definitions in the save envelope. `ActionBotsConsumer.cpp` (`actionBotConsumerExample`) runs one
tick of each policy and stores `bots.genre.melee`, `bots.genre.shooter`, `bots.genre.squad` and `bots.genre.hash`.

**Verification.** `tests/libraries/action_bots_tests.cpp` (`actionBots`) runs a melee bot-vs-bot duel over combat-actions
(hitboxes, dodge, guard/parry, poise, lock-on) and a hitscan duel over the weapon feed/recoil/spread with a small owner
simulation inside the test: reruns give equal hashes, a mid-fight save/restore continues bit-identically, and hard
beats easy over seeds with swapped sides. Unit checks cover spacing, reaction delay, dodge/parry timing, hit-confirmed
combos, lead, reload, heat hysteresis, burst control, cover, role stability, formations, objective scoring,
persistence and invalid settings/data. Verified only with g++ 11 (Linux VM): header syntax checks, the genre tests
built by hand (also ASan/UBSan) and a standalone run of the ActionBotsConsumer function. Not verified: CMake/full engine
build, `aiverse_tests`, CMake isolation, native module export, headless restore matches, MSVC/clang, platform runtimes.

**Perception from stealth-senses.** `bots/SensesPerception.h` `perceivedFromSenses(records, observer, facts,
filter)` converts `genre::PerceivedTarget` (stealth-senses) into bot `PerceivedTarget`. A target that is
`visibleNow` at `engageFrom` (default Alert) is engageable and gets the owner's `TargetFacts` (team, pose,
velocity, guard, telegraphed attack); a target at `rememberFrom` (default Searching) or above is kept at its
`lastKnown` position with `visible=false`, so bots approach but never shoot or lock it. Anonymous disturbances
(target 0) are skipped; steer search with `genre::searchGoal`. Results are sorted by target id. `facts` returning
nullopt drops a target. This makes `stealth-senses` a package dependency of `action-bots`.

## Match progression (match-progression 0.1.0)

In-match progression for hero-squad shooters, survivors/bullet-heaven runs and roguelites (reference port: Drone
Fall — per-player experience, level-up recruit/perk cards, modifier packages per deck slot or player, summon
circles restoring fallen robots, battle deck unlock flags from the match start payload). Headers:
`genre/Perks.h` (definitions, stat pipeline, xp, offers), `genre/XpPickups.h`, `genre/Summons.h`,
`genre/BattleDeck.h`, `genre/PerksData.h` (JSON), `genre/PerksConfigured.h` (settings), `genre/PerksPersistence.h`.

**Modifier pipeline.** A perk is one package of `ModEffect{stat, op, value, stage, bearer}`; well-known stats are
`perk_stat::IncomingDamage, OutgoingDamage, MoveSpeed, FireInterval, FireCount, AttackRange, MaxHealth,
SplashRadius, PickupRadius, PickupXp, CritChance, CritDamage, SummonCharges, SummonCooldown, HealthRegen`, games add
their own ids in `stats` (with min/max clamps). `evaluateStat(defs, progress, stat, base, slot, bearer, &steps)`
orders effects by stage (default Set 0, Add 1, Multiply 2; explicit 0..15), then slot-scoped before player-scoped
packages, then occurrence id and effect index; Multiply is milli and truncates per step (sequential packages, not a
folded product); the result is clamped; `steps` lists every applied effect with the value after it (explainable
builds). Slot-scoped perks reach only queries for that deck slot, player-scoped perks reach every slot; a bearer
(owner kind: robot/weapon/bullet/hero...) filters effects. `scaleAmount` applies damage multipliers with saturation;
`rescaleHealth` keeps the health fraction when max health grows and clamps when it shrinks. Built-in GameCore
stats keep their own owner: this pipeline is for native/host games and custom stats.

**Stacking and selection.** `maxSelections` (0 = unlimited) counts per player or per slot; `requires` /
`excludes` look at the same slot and the player scope; `units` restricts slot perks to deck units; `minLevel` gates
by the level being chosen; `upgrades` makes tier chains (selecting replaces one occurrence of the previous tier;
loops rejected). `offerable=false` perks are only granted (initial abilities). `grantPerk` applies a perk under the
same rules without xp (console, scripted rewards); `clearPerks` removes selected perks (optionally keeping initial
ones); occurrence ids stay monotonic.

**Experience and offers.** `xpToNext` reads the per-level table (`xp.toNext`, by current level), past its end adds
`xpGrowthPerLevel` or caps; without a table the linear `xp.curve` (progression-curves `systems::curve`) is used;
`maxLevel` caps both. `grantXp` adds kill/objective xp; with `pickupBonus` the player's `PickupXp` stat scales it and
keeps the fractional remainder. Levels are banked: `availableLevels`, `levelProgressMilli` (HUD ring).
`openOffer` builds the next level's offer from `offers.levels[level]` or `offers.default` (variant types recruit,
slotPerk, playerPerk, anyPerk; explicit `perk` picks are reserved first), with the count from the battle deck
(`choiceCount`, else `deck.choices` by tech level, else the variant count / `offerChoices`). Candidates are
enumerated in ascending slot/perk order, filtered by the rules and an optional `PerkHooks::weight` hook, then drawn
with the state's own PCG32 stream (`seedPerks`); unavailable positions are skipped without substitutes; an empty
offer closes without spending xp. `preferNewRecruitAtLevel` narrows recruit picks to slots not yet recruited.
`rerollOffer` spends one of `offerRerolls`, keeps explicit picks and avoids repeating items when alternatives exist.
Every change bumps `offer.revision`; `selectOffer(revision, index)` re-validates, spends the level's xp, applies the
perk (PerkSelected / PerkReplaced events with the perk's `hook` string, e.g. a Lua function name) or reports a
Recruit for the owner to spawn, and opens the next banked offer. `closeOffer` cancels (stations). `botOfferChoice`
picks the lowest `aiPriority` (recruits: `recruitAiPriority`; `aiPriorityLowHealth` when the bot is low on health).

**Battle deck.** `readBattleDeck` parses the match start payload (player, techLevel, choiceCount, enforceUnlocks,
slots with unit, level, opened, inTeam, perks). `battleDeckError` checks slot numbering, known units/perks,
`maxSlots`, `maxSameUnit`, cost `budget` and the hero in slot 0. A slot is recruitable when `opened && inTeam`
(unless `enforceUnlocks=false`, e.g. sandbox/AI); locked slots keep their index. `addPlayer` grants unit + slot
initial perks once (player-scoped ones deduplicated) and marks the hero slot active. `maxSquad` and
`maxRecruitsPerSlot` limit recruits.

**XP pickups.** `stepPickups(config, state, tick, {spawns, collectors})`: orbs land after `pickupLandingTicks`,
expire after `pickupLifetimeTicks` (0 = never), belong to anyone or to one player; a collector picks up orbs within
its radius (owner passes the `PickupRadius` stat, 0 = `pickupRadiusMilli`) on the ground plane, or within
`pickupMagnetRadiusMilli` on a magnet tick. With `pickupAttractSpeedMilli` 0 collection is instant (Drone Fall);
otherwise orbs home in with acceleration up to `pickupMaxSpeedMilli` and are collected at `pickupGrabRadiusMilli`;
a missing collector releases its orbs. `pickupMaxOrbs` bounds the field: an extra spawn merges into the nearest free
orb of the same owner, else evicts the oldest. Ties go to the nearest collector, then the lower player id.

**Summons.** `stepSummons(config, points, state, tick, {presences, died, removed})`: the lowest player id inside a
point's radius that may summon there (team filter, owner gate `canSummon`, point not used/pending/cooling down,
squad below `summonMaxAllies`, a dead acquired ally to restore or a recruit action, a charge when `summonCharges`
> 0) fills progress one per tick (`progressTicks`, else `summonProgressTicks`); leaving resets it
(`summonResetOnExit`). Completion emits a `SummonRequest` (restore: the dead ally with the lowest slot; recruit:
the owner picks the slot) and marks the point pending; `confirmSummon` registers the new ally (restores replace
the dead record) and consumes (`singleUse`) or cools down the point; `cancelSummon` frees it and refunds the
charge. Allies record owner, unit, slot, spawn tick and optional lifetime; expired allies are listed in `despawn`;
non-acquired allies are forgotten on death; `removeSummoner` returns live allies of a leaving player.
`summonPointView` gives Ready / Progress (with milli progress) / Pending / Used / Cooldown / SquadFull / Blocked for
circle visuals and hints. `useSummonCharge` spends a charge for non-point summon abilities; charges recharge every
`summonChargeRechargeTicks`.

**Data and hooks.** `examples/libraries/mechanics/perks.json` (Drone Fall-like units, perks, xp table, offers, summon
points), `perks-deck.json` (payload with a locked and an out-of-team slot), `perks-settings.json`. Perk `hook` names
and `PerkHooks::weight` are the scripting seams: a Lua bridge maps events to functions and may veto/reweight
candidates; hooks must be deterministic and must not read wall clock or per-client state.

**State.** `PerkState` (players: deck, xp, remainder, level, offer, occurrences, recruits; PCG32 stream),
`PickupState`, `SummonState` are `genre::save/load` records (version 1, kinds 104, 105, 106; 107..111 reserved),
canonical and validated on load; `progressionHash` folds them into checksums; bind `perkDefinitionsHash` and
`progressionConfigHash` in the save envelope. `examples/native/libraries/ProgressionConsumer.cpp` runs a kill ->
orb -> pickup -> offer -> choice chain and stores `genre.perks`, `genre.pickups`, `genre.summons`.

**Verification.** `tests/libraries/perks_tests.cpp` (`aiverse_library_progression_tests <repo>`) covers JSON
errors, deck limits and choice counts, the pipeline order/clamps/bearers/upgrades/health rescale, xp table/curve/
growth/pickup remainder, offers (recruit-only levels with locked slots, preferred new recruits, explicit picks,
rerolls, stale revisions, hooks, exhausted pools, bot choice), pickups (landing, ownership, magnet, merge budget,
expiry, homing/release), summons (progress/reset, restore/confirm, single use, cooldown, squad full, cancel,
expiry, charges, owner removal), persistence and settings. `aiverse_progression --root <repo> --verify` plays a
5400-tick scripted bot run (kills, orbs, offers, recruits, deaths, summon restores) and requires identical
checksums for a replay and for a mid-match save/restore. Verified only with g++ 11 on the Linux VM (headers with
-Wall -Wextra -Werror -pedantic, tests and the headless run built by hand). Not verified: MSVC/clang, CMake isolation,
native module export, platform runtimes, performance at bullet-heaven densities, UI/VFX integration.

**Engine integration.** RTS games use the package without native code through the rules block `progression`
([progression.md](progression.md), `modules/rts/RtsProgression*`): kills of real units drop orbs, offers are chosen by
`kCmdProgression` (UI / bot / Lua), perk stats feed `GameCore::stat`, `dealDamage` and the shot hooks, bullet perks
extend projectile programs, summon circles spawn real allies, and the battle deck comes from the map's
`players[i].deck` (match start payload). The library headers are unchanged.

## Narrative scenes (narrative-graphs 0.2.0)

Headers `genre/NarrativeScenes.h` (policy), `genre/NarrativeCues.h` (the `CueRequest` record shared with cinematic owners),
`genre/NarrativeSceneData.h` (JSON), `genre/NarrativeScenePersistence.h` (save/load, hashing) and `genre/NarrativeConfigured.h`
(settings). Target `AIVERSE::lib_narrative_graphs` (now declares `aiverse_engine`). The legacy `Story` / `readStory` /
`chooseStory` / `StoryState` API and record kind 7 are unchanged; `readNarrativeWorld` also loads the legacy
`examples/libraries/mechanics/story.json` (without `facts`, referenced keys become persistent int facts over the full int64
range starting at 0; without `scenes`, scene 1 enters the first node; legacy add changes clamp instead of rejecting overflow).
Example: `examples/libraries/mechanics/story-social.json`.

**Definitions.** All IDs are positive integers, all text is localization keys. `facts`: `int` (min/max/initial), `bool`
or `enum` (`values` names; JSON uses the names, C++ the index), `persistent` (world state kept across scenes; others reset
to `initial` at every StartScene). `characters`: `nameKey` and `meters` `affinity`/`trust`/`fear` with min/max/initial
(defaults from `narrative.meter*`). Character 0 is the player/narrator (speaker and knower only). `flags`: one-shot flags
(set once, never cleared by effects; `persistent:false` flags clear at StartScene). `chapters`: `act`, `titleKey`;
`initialChapter`; a scene's `chapter` is entered at StartScene. `scenes`: `entry` node. `nodes`: `textKey`, `speaker`,
`participants`, `cues`, `onEnter` effects and either `choices` or `next` (a linear line; `next:0` ends the scene) plus
optional `autoTicks`. `choices`: `textKey`, `next` (0 ends the scene), `once`, `conditions`, `effects`, `cues`.
`consequences`: `conditions` (checked when due), `effects`, `cues`. `barks`: `trigger`, `speaker`, `textKey`, `priority`,
`cooldown` (default `narrative.barkCooldownTicks`), `once`, `conditions`, `cues`.

**Conditions** (a list is AND): `{"all":[...]}`, `{"any":[...]}`, `{"not":{...}}`; `{"fact":id,"op":..,"value":..}` (int:
eq/ne/lt/le/gt/ge/between with min/max; bool/enum: eq/ne; a bool fact without value means true);
`{"meter":"trust","character":id,"op":"ge","value":n}` (default op ge: relationship thresholds); `{"knows":fact,"character":id}`
(default 0 = player); `{"flag":id}`; `{"visited":node}` (default ge 1); `{"chapter":id}` / `{"act":n}` (with op);
`{"chose":choice,"node":node}`; legacy `{"key","minimum","maximum"}`. Depth <= 16, <= 256 terms per list.
**Effects:** `{"set":fact,"value":v}`, `{"add":fact,"value":d}` (int facts, clamped), `{"meter":m,"character":id,"add"|"set":n}`
(clamped to the bounds), `{"reveal":fact,"to":[ids]}`, `{"forget":fact,"from":[ids]}`, `{"flag":id}`, `{"chapter":id}`,
`{"schedule":consequence,"afterTicks":n | "afterScenes":n}` (n >= 1), `{"cancel":consequence}`; legacy `{"key","value","add"}`.
**Validation:** unknown keys, wrong types, duplicate IDs, unknown characters/facts/flags/chapters/nodes/consequences, out-of-domain
values, broken edges and every line that cannot reach an ending (cycles without exit, graph-wise ignoring conditions) throw
`JsonError("narrative.<path>: reason")`. Parse errors use JSON array indexes (`narrative.nodes[0].choices[1]: unknown key 'nxt'`),
definition checks use IDs (`narrative.nodes[id=4].choices[id=2].next: unknown node 99`); `narrativeWorldError` returns the same
ID paths for C++-built worlds.

**Tick.** `beginNarrative(world, config, overrides)` initializes every fact and meter. `stepNarrative(world, config, state,
tick, input)` once per authoritative tick with strictly increasing ticks (repeated/backwards ticks, invalid config, duplicate
or zero command/request IDs return nullopt and leave the state untouched). Order: tick-delayed consequences due at this tick
(by due tick, then scheduling order), commands by ascending ID, skip-read / auto-advance, bark requests by ascending ID.
Commands: `StartScene(scene)` (resets scene-local facts/flags, enters the scene chapter, fires scene-delayed consequences,
enters the entry line), `Advance` (linear line), `Choose(choice)` (re-checks conditions and `once`), `SetAuto(0/1)`,
`SetSkip(0/1)`. Each command is a transaction on a copy; an ID <= the last accepted one or an invalid command emits
`CommandRejected` (extra 1 for duplicates) and changes nothing. Effects of a choice apply before its next line's onEnter.

**Cues.** `CueRequest{sequence, cueId, nodeId, choiceId, sceneId, speaker, barkId, consequenceId, tick, delayTicks, source}`
with `source` NodeEnter / Choice / Consequence / Bark. Order inside a tick: consequence cues, then per command the choice
cues before the next line's enter cues, then bark cues. `sequence` is persistent and strictly increasing; the cinematic owner
(playback, timing, skipping, QTE) deduplicates by it. This package never plays or waits for a cue.

**Barks.** For each `BarkRequest{id, trigger, speakers}` the candidates are barks of that trigger whose speaker is listed
(empty = any) and not already used by an earlier request this tick, not `once`-spent, past their own cooldown and the
speaker cooldown (`speakerCooldownTicks`), with passing conditions. Highest priority wins, then never-spoken, then least
recently spoken, then the smaller ID. Output `BarkLine{request, bark, speaker, textKey}` + `BarkSpoken`, or `BarkNone`.

**Visual novel.** Every entered line is appended to `state.backlog` (`node, speaker, choice taken, tick, scene`, newest
`backlogLimit` kept). `state.read` counts reads across scenes; `lineWasRead` / `canSkipLine` / `lineRead` expose skip-read
detection. Skip mode advances up to `skipLinesPerTick` read linear lines per tick and stops (and turns off) at an unread
line or a choice (`SkipStopped`, extra 1 for a choice). Auto mode advances a linear line `autoTicks` (or
`autoAdvanceTicks`) after it was shown; `autoAdvanceTick` reports when.

**Settings.** Optional `narrative` section (configuration 0.3.4): `autoAdvanceTicks`, `skipLinesPerTick`, `backlogLimit`,
`barkCooldownTicks`, `speakerCooldownTicks`, `maxPendingConsequences` (beyond it `ConsequenceDropped`), `maxBarkRequests`,
`meterMinimum <= meterInitial <= meterMaximum`. Example: `examples/libraries/mechanics/narrative-settings.json`.

**State.** `NarrativeState` is record kind 64 (`BarkMemory` 65); kinds 64..71 are reserved for this package. The record
body starts with format 1 for future migrations. `genre::load` checks structure and canonical bytes; then call
`narrativeStateError(world, config, state)` to bind it to the definitions. `narrativeHash` hashes states and reports;
bind `narrativeWorldHash` and `narrativeConfigHash` in the save envelope. `ActionBotsConsumer.cpp`
(`narrativeSceneConsumerExample`) runs one tick of a tiny social scene and stores `genre.narrative`, `genre.narrative.legacy`,
`genre.narrative.world`, `genre.narrative.config` and `genre.narrative.cue`.

Verified only with g++ 11 (Linux VM): header syntax checks (`-Wall -Wextra -Werror -pedantic`), `action_bots_tests.cpp` built by
hand (the narrative-scene tests also standalone under ASan/UBSan) covering legacy loading, relationship thresholds and clamping, knowledge-gated and once choices, scene- and
tick-delayed consequences, scene-local reset vs persistent world state, chapter/act, cue ordering and sequences, bark
priority/cooldowns/once/tie-break, backlog limits, skip-read and auto-advance, save/restore mid-scene with identical
continuation, rejected ticks/commands and invalid data paths, and the ActionBotsConsumer chain in a standalone driver.
Not run: CMake/isolation, `aiverse_tests`, native module export, headless restore matches, clang/MSVC.

## Physical interactions (physical-interactions 0.2.0)

Headers under `genre/`: `PhysicalInteractions.h` (umbrella + `InteractionDefinitions`), `Carry.h`, `Push.h`, `Ropes.h`,
`Doors.h`, `Platforms.h`, `Breakables.h`, shared `PhysicalCommon.h` (events, `WorldCollision`, swept move) and
`InteractionConfig.h`, settings adapter `InteractionConfigured.h`, JSON `InteractionData.h`, records
`InteractionPersistence.h`. Target `AIVERSE::lib_physical_interactions` (depends on `configuration`, `aiverse_engine`,
`aiverse_world`); native OBJECT modules call `aiverse_native_use_libraries(target physical-interactions)`. Skill:
`skills/gameplay/aiverse-physical-interactions`. Separate from `object-interactions` (action menus and built-in engine
interaction commands): a preview there never authorizes these mutations.

**Determinism and network model.** These policies are the authoritative gameplay state for interactions. They use
Fixed math, integer ticks and ascending-ID order, call only owner-supplied pure collision queries and keep every
outcome-affecting value in versioned records. Run them on the authority (server or lockstep peers) from validated
Commands, once per tick each; clients predict by running the same steps and roll back by restoring the records and
replaying inputs. The optional Box3D module (`docs/physics.md`) is not deterministic across builds/CPUs and is
**non-authoritative** here: it may simulate debris from `DebrisRequest` (seeded) or cosmetic motion, but nothing is
read back from it. If a game makes Box3D authoritative instead, it needs its own command/save/network integration.

**Collision.** Any object with `sweep(start,delta,half,ignore) -> InteractionHit` and
`overlapping(box,ignore) -> ascending ids` works; `WorldCollision(spatialWorld)` adapts `engine/world::SpatialWorld`
(sorted candidates, ties by smaller id). Moves use `physSweep`: the box shrunk by `skin` is swept over the move extended
by `skin` and stops so the real box touches the contact. Touching bodies can slide or separate; pressing into a
surface reports a hit without creeping; starting inside blocks. Overlap tests are strict (touching faces do not block).

**Common contract.** Each step validates config, definitions, state and input first; invalid data, dt outside (0,1]
or a repeated/backwards tick return nullopt with the state untouched. Inputs may arrive in any order; they are
processed by ascending ids. Outputs are the updated state plus `InteractionEvent{kind, object, actor, value, collider,
position}` (value = reason code, impulse/tension in milli-units, stage id, ...) and per-mechanic status lists. No
rendering, audio or animation. Units: metres, kilograms, seconds, newtons; yaw/pitch in turns (yaw 0 faces +Z).

**PARALLAX preview.** `Parallax.h` adds `previewParallax(prop, pose, from, to, depth, limits)`.
Supply the approved eye positions, yaw, pitch and vertical FOV in turns. Depth in metres is
measured along the view axis. The result places the centre on the new ray, scaling half
extents by the ratio of the two visible heights at the object centre. This preserves the
apparent size of a camera-facing slice. It does not depend on pixels or viewport resolution.
Views outside 10–160 degrees, clipped centres, invalid extents or out-of-range scale return
an empty optional. Recheck visibility, occupancy, ownership and support before any mutation.
The preview has no persistent state. Test with `library_parallax`.

For a world-aware preview use `checkParallaxPlacement(space, generation, prop, pose,
from, to, depth, limits, supportGap)`. Supply the live box collider generation.
Both centres must be visible. The centre of the base must be supported
within supportGap (default 1 cm) by a surface with normal.y at least 0.7.
The shared collision adapter checks strict overlap against indexed bounds.
Triangle bounds can conservatively reject a proposal. On success retain
the support ID and generation. Recheck all queries and permissions before
applying changes. A preview never moves a collider.

**Carry/throw.** `stepCarry` processes flights first (ascending object), then carriers (ascending id): drop, throw
when the `charge` level falls, pickup, hold update. Pickup is refused (`PickupRefused`: TooHeavy above `maxMass`,
OutOfReach beyond `reach` from the hold anchor = feet + `holdHeight`, Busy when held/flying). The held object follows
`carryHoldPoint` (anchor + forward*`holdDistance`) at most `followSpeed` per second with a swept move ignoring itself
and the carrier; blocked and farther than `breakDistance` from the hold point -> `DroppedBlocked` (collider set).
`CarrierStatus::speedMilli = max(minSpeedMilli, 1000 - mass*speedPenaltyMilli)` is the carrier speed multiplier for
the movement owner. Throws: impulse grows linearly from `throwMinImpulse` to `throwMaxImpulse` over `chargeTicks`;
velocity = forward*impulse/mass + carrier velocity. `stepFlight` (v.y -= g*dt, swept move by v*dt) runs once per tick
from the tick after the throw; `previewThrow` runs the identical step, so `points[k]` equals the flight position k+1
ticks after the throw and the landing (`Landed`, collider/normal) matches exactly. `maxFlightTicks` ends with
`FlightExpired`. Free objects are the owner's (it reports their poses for pickup); `releaseCarried` forgets a prop.

**Push/pull.** `addPushable` registers a body. Per object the forces of all commands add up (horizontal part only);
motion needs |F| > friction*mass*g (`PushResisted` TooWeak on the rising edge; pulling a non-pullable object ->
NotPullable). Free mode: a = (|F| - resistance)/m along F, capped at `pushMaxSpeed`; without enough force kinetic
friction (friction*g) slows it; the swept move slides along walls (`PushBlocked` on the rising edge, `PushStarted` /
`PushStopped`). Grid mode: one cell along the dominant axis after a swept clearance test, linear over `gridMoveTicks`,
`PushArrived` exactly on the cell; commands during a move are ignored. Pushables never fall: the owner keeps them on
the ground. Pull = the actor gives the direction toward itself; its own collider is not ignored, so step it back first.

**Ropes.** `makeRope(def, a, b)` creates `segments+1` particles. Ends: Free, Point (world point), Body (follows the
owner pose in `RopeInput::bodies`, keeps the last pose when missing) and Load (a hanging mass simulated by the rope).
Each tick: attach/detach commands (`RopeAttached`/`RopeDetached`), gravity + damping prediction, then
`ropeIterations` Gauss-Seidel XPBD passes over the distance constraints (stretch only, `compliance` in m/N, 0 = rigid).
Tension = max segment force (lambda/dt^2); with a fixed iteration count a heavier load stretches the rope slightly
more, and more iterations converge closer to the rest length. Above `breakForce` (0 = unbreakable) the rope breaks
(`RopeBroken`, value = tension in milli-newtons) and stops simulating. `RopeStatus::pullA/pullB` is the force on a Body
end for its own controller. dt must be >= 1/1000 s. No rope-vs-world or self collision.

**Doors.** `addDoor` from `DoorDef` (closed panel box, Hinged: vertical pivot + `openAngle` in turns, Sliding:
`slide` offset). Opening takes `openTicks`, closing `closeTicks` (exact integer progress), `autoCloseTicks` after
`DoorOpened` start closing. Each tick the next pose (conservative AABB for hinged doors) is tested with `overlapping`
ignoring the door's collider: a blocked closing door reverses (`DoorReversed`, autoReverse) or holds (`DoorBlocked`),
a blocked opening door holds. Locked doors refuse opening (`DoorRefused` Locked) unless the actor's `keys` contain
`key` (then `DoorUnlocked` + opening); Lock/Unlock need the key (NoKey); one-way doors open only from `oneWay` side of
the panel's thinner axis (WrongSide); `scripted` commands bypass keys and sides. Update the door collider from
`DoorStatus::bounds` after every tick; give the door query the bodies (characters, props), not its static frame.

**Moving platforms.** `addPlatform`; constant `speed` along `waypoints` (Loop, PingPong, Once), stationary for exactly
`waits[i]` ticks after arriving at waypoint i (`PlatformArrived`/`PlatformDeparted`, value = waypoint index); the rest
of the travel in an arrival tick is discarded; `PlatformCommand` starts/stops. Translation only. The collision owner
reports `RiderContact{rider, platform}` from its ground test (the same contact that sets `LocomotionEnvironment::
grounded`); the report lists `RiderCarry{rider, platform, delta, velocity}` in ascending rider id
(`RiderBoarded`/`RiderLeft`). Owner order per tick: contacts -> `stepPlatforms` -> add `delta` to the rider (swept) ->
`stepLocomotion` with `env.grounded` -> move by the locomotion velocity -> update the platform collider. The
locomotion velocity stays relative to the platform; add `velocity` once on leaving for momentum inheritance.
Platforms never stop for obstacles; crushing is the owner's rule.

**Breakables.** `addBreakable`; `DamageInput{id, object, type, amount, source, position}` in ascending (object, id).
Scaled damage = amount * scaleMilli/1000 for the type (`defaultScaleMilli` otherwise; 0 = immune), ignored below the
type's `threshold`, repeated/older ids and broken objects (`DamageIgnored` with reason). Stages (ascending ids,
decreasing health) fire `StageReached` once when health drops to them; health 0 -> `Broken`. Each stage / the break
emits `DebrisRequest{object, stage (0 = break), kind, count, position, seed}`; seeds hash (object, stage, damage id).

**Settings.** Optional `interaction` section (configuration 0.3.3): gravity, skin, carry* (mass, reach, hold
distance/height, follow speed, break distance, speed penalty/minimum), throw impulses/charge, flight ticks, push
speed / grid ticks, rope iterations/damping (milli-units). The loader enforces throwMin <= throwMax;
`interactionSettingsErrors` adds `interactionConfigError`. Example `examples/libraries/mechanics/interaction-settings.json`.
Definitions: `readInteractionDefinitions` (`examples/libraries/mechanics/interactables.json`), errors such as
`interaction.platforms[0].waitTicks: expected one value or one per waypoint`.

**State.** Records (version 1): `CarryState` 80, `PushState` 81, `RopeState` 82, `DoorState` 83, `PlatformState` 84,
`BreakableState` 85; kinds 80..87 are reserved for this package (narrative takes 64..71, cinematic 72..79). Load checks
structure; each step re-checks the records against the definitions. `interactionHash` folds canonical bytes into the
checksum, `interactionConfigHash` / `interactionDefinitionsHash` bind the immutable data in the save envelope.
`ActionBotsConsumer.cpp` (`physicalInteractionConsumerExample`) runs one tick of carry, door, platform and breakable steps
and stores `genre.interaction.{carry,doors,platforms,breakables}` plus hashes.

**Verification.** `tests/libraries/action_bots_tests.cpp` (`physicalInteractions`): throw preview points/landing equal the
simulated flight tick by tick, mid-flight restore continues bit-identically, mass/reach refusals and carry speed
penalty, drop when carried into a wall; cooperative push, friction refusal, blocked free push without creeping, grid
move/arrival/blocking and restore; hanging rope tension within 10% of the weight, less stretch with more iterations,
breaking, detach/attach to a body with pull output, restore; door key/lock/scripted rules, auto-reverse on a body,
hold without auto-reverse, one-way side, hinged bounds, restore; platform rider deltas fed through `stepLocomotion`
for 90 ticks (exact offset when idle, relative walking), ascending rider order, waits, restore; breakable thresholds,
immunity, duplicates, stages, debris seeds; invalid JSON/settings/inputs. Verified only with g++ 11 (Linux VM): header
syntax checks, the genre tests built by hand, the physical tests also under ASan/UBSan, and the full ActionBotsConsumer
chain in a standalone driver. Not verified: CMake/isolation, `aiverse_tests`, native module export, headless restore
matches, MSVC/clang, platform runtimes, any Box3D debris presentation.

## Cinematic gameplay (cinematic-gameplay 0.1.0)

Headers `genre/CinematicTime.h` (time-scale domains), `genre/CinematicQte.h` (QTE judging),
`genre/CinematicScene.h` (definitions, state, validation), `genre/CinematicRunner.h` (`stepScene`), umbrella
`genre/Cinematic.h`, `genre/CinematicData.h` (scene JSON), `genre/CinematicConfigured.h` (settings adapters) and
`genre/CinematicPersistence.h` (save/load, hashing). Target `AIVERSE::lib_cinematic_gameplay` (depends on
`aiverse_engine`); native OBJECT modules call `aiverse_native_use_libraries(target cinematic-gameplay)`. Skill:
`skills/gameplay/aiverse-cinematic-gameplay`. Composes with the animation system (clips/markers are referenced by ID and
reported back; `docs/animation-graphs.md` stays the playback owner) and with `narrative-graphs` (cue triggers).

**Determinism model.** Authoritative, saved and hashed: time-scale requests and per-domain accumulators
(`TimeState`), timeline position, cue emission bookkeeping, wait and QTE outcomes, staging status, input locks,
queued triggers and QTE options (`SceneState`). Host/presentation, never authoritative: audio and animation
playback progress, camera, navigation, teleport execution. Host facts enter only as `SceneInput` stamped with an
authoritative tick (`LineReport`, `MarkerReport`, `ParticipantPose`/`arrived`, `QteInput`), validated against the
cue's emission tick and the current tick, so replays and peers see the same inputs and outcomes. Every sync point
and staging move has a timeout in authoritative ticks (never domain steps), so a slow device, a missing report or
a frozen domain cannot stall the simulation. Integer math only (Fixed for mark positions), strictly increasing
ticks; invalid input or repeated/backwards ticks return nullopt with state untouched; stale command sequence
numbers are ignored (`CommandIgnored`). Presentation reads `SceneEvent`s; it never writes into either state.

**Time-scale domains.** `TimeConfig` lists domains (default world 1, player 2 with parent world, ui 3,
cinematic 4; custom ids allowed, parent id < child id). Scales are `TimeRatio{num,den}` with 0 <= num/den <= 16
and den dividing 720720 (all denominators 1..16 are exact); values are held in 1/720720 step units and each domain
keeps an integer accumulator, so a domain advances exactly floor(N*num/den) whole steps over N ticks (tested over
300000 ticks). Requests (`TimeRequest{tag, domain, scale, priority, duration, blend}`) are applied per domain in
(priority, id) order: `Override` replaces the running value, `Multiply` scales it (rounded down in step units when
not exact); a child domain is multiplied by its parent. `duration` is authoritative ticks from the start tick
(0 = until cancelled), so a hit-stop (scale 0) always ends. `stepTime` order at a tick: cancel ids, cancel tags,
expire, add (ids assigned in input order), evaluate, accumulate; tick gaps are integrated exactly with expiries
inside the gap. `DomainTick{steps, units, local}` per domain; at most 256 active requests (`Rejected` beyond).
Presets: `hitStop(domain, ticks)`, `slowMotion(domain, ratio, ticks)`, library `timePresets` used by `timeScale`
cues (tagged with the scene id and cancelled on skip/seek/resume/end).

**Scene timelines.** A scene advances by the steps of its time domain (`domain` 0 = one step per tick). Cues
(`dialogue`, `animation`, `camera`, `sound`, `event`, `timeScale`, `move`, `inputLock`, `inputRelease`) are sorted
by (at, track, id) and emitted in that order when the position reaches `at`. Essential cues (events by default,
always move/input) fire exactly once per scene run, also while skipping (`flags` 1); presentation cues fire once
per pass and are recorded as skipped when skipped. Sync points and QTEs ("stops") hold the timeline at their
position before cues at that position; held time is not banked. Commands (`SceneCommand{seq, kind, value,
bindings}`): `TriggerScene`, `TriggerCue`, `Pause`/`Unpause` (all deadlines shift by paused ticks), `Skip` (to the
next sync point, or the end), `SkipScene`, `Seek` (forward = skip semantics and requires `skippable`; backward
re-arms stops and presentation cues), `Abort`, `ResumeCheckpoint`. Skipping teleports movers and resolves QTEs in
between as `Skipped` without branching. Order in a tick: options, commands by seq, reports, then unless paused:
start a scene triggered on an earlier tick, staging, QTE judging, sync waits, timeline advance. Call every tick:
with tick gaps a released hold consumes the whole gap's steps.

**Sync waits.** `SyncDef{id, at, timeout, checkpoint, waits}`; waits: `lineFinished{cue}` (dialogue/animation cue
reported finished), `marker{cue, marker}` (animation marker reported, or the clip finished), `inPosition{participants}`
(empty = all; InPosition or Teleported). Waited cues must start before the sync point. A wait on a skipped cue is
satisfied. Release when all are met or at `timeout` ticks (`SyncReleased` value 1 = timed out; play continues).

**QTE.** `QteDef` kinds: `press` (window [open, close] ticks after the prompt, optional `perfect` sub-window, early
press fails), `mash` (`count` presses before close), `hold` (press before close, keep down `hold` ticks, early
release fails), `sequence` (ordered `steps`, each window from the previous success). Wrong buttons are ignored
unless `strict`. Judged on `QteInput.tick` in (prompt tick, current tick]. `QteOptions{windowScaleMilli
(difficulty), accessibleWindowMilli (extended windows, 1000 = off), mashScaleMilli, holdScaleMilli, autoSucceed}`
scale windows symmetrically around their centre (>= 1 tick, opening at >= 1) and are applied at the prompt;
`autoSucceed` resolves `AutoSuccess` at the prompt. Outcomes (Success, Perfect, Fail, AutoSuccess, Skipped) are
stored in `SceneState::results` and emitted as `QteResolved`. Branches: `onSuccess` must jump forward to a sync
point (skip semantics), `onFail` may jump back to retry; `failAborts` aborts the scene.

**Staging.** `MarkDef{id, position (milli-metres in JSON), toleranceMilli}`, `ParticipantDef{id, mark, lockInput,
timeout, fallback teleport|proceed|abort}`. On start, locked participants get `InputLocked`, participants with a
mark get `MoveToMark` and stay `Moving` until a pose within tolerance or an `arrived` report (`InPosition`), or
their timeout: `TeleportRequested` (the host teleports; counted as in position), `StagingLate`, or abort. `move`
cues re-stage mid-scene. Play starts when nobody is moving. `inputLocked(state, participant)` /
`lockedEntities(state)` gate player commands; every end path (finish, skip, abort) releases all locks. Trigger
bindings map participants to entities (events carry both).

**Checkpoints and narrative.** `checkpointBefore` emits `SnapshotRequested` value 0 on the trigger tick while the
scene is `Pending` (it starts on the next tick), checkpoint sync points emit value 1 when reached, `checkpointAfter`
value 2 on completion. After loading any save, send `ResumeCheckpoint`: the timeline rewinds to the last sync point
reached (or the start), re-arms its wait and replays presentation cues from there; essential cues never repeat.
A narrative `CueRequest{cueId,...}` maps to `cueTrigger(seq, cueId, bindings)`; a scene's `trigger` cue id is
indexed in `SceneLibrary::triggers` (`indexTriggers`, `sceneForCue`), unknown cues give `TriggerIgnored`, triggers
during a scene are queued (8). This package does not include the narrative header; MAIN bridges the event type.

**Data and settings.** `readSceneLibrary(json)` (`examples/libraries/mechanics/scene.json`): unknown keys, wrong types,
out-of-range integers, unsorted/duplicate IDs, unknown marks/participants/presets/domains/cues, waits on later cues,
backward `onSuccess`, timeouts of 0 and duplicate triggers throw `JsonError("cinematic.<path>: ...")` with index
paths for syntax (`cinematic.scenes[0].cues[2].kind: unknown value 'x' ...`) and id paths for references
(`cinematic.scene 10.sync 1.wait[0].cue: unknown dialogue/animation cue 9`). Optional `cinematic` settings section
(configuration 0.3.4): `hitStopTicks` (>= 1), `hitStopPriority`, `slowMotionNumerator`/`Denominator` (<= 1),
`slowMotionTicks`, `slowMotionPriority`, `qteWindowScaleMilli`, `qteAccessibleWindowMilli`, `qteMashScaleMilli`,
`qteHoldScaleMilli`, `qteAutoSucceed`; adapters `qteOptions`, `hitStopRequest`, `slowMotionRequest`,
`cinematicSettingsErrors`. Example `examples/libraries/mechanics/cinematic-settings.json`.

**State.** `TimeState` kind 72, `SceneState` 73, `QteProgress` 74, `ParticipantState` 75; kinds 72..79 are reserved
for this package (narrative uses 64..71). Records are canonical and validated on load; `stepScene` rejects a state
whose scene id/version, cursor or stop indices do not match the library. `cinematicHash` hashes states, reports and
definitions; bind `sceneLibraryHash(lib)` in the save envelope. `ActionBotsConsumer.cpp`
(`libraryCinematicConsumerExample`) starts a scene from narrative cue 42 through two ticks of time domains and stores
`genre.cinematic.time`, `genre.cinematic.scene`, `genre.cinematic_hash` and `genre.cinematic.library`.

Verified only with g++ 11 (Linux VM): header syntax checks (`-Wall -Wextra -Werror -pedantic`), `action_bots_tests.cpp`
built by hand covering time-scale exactness over 300000 ticks, gaps, nesting, stacked/cancelled/expiring requests,
cue order with skip/seek, sync timeouts/pause/frozen domains, QTE judging per kind with difficulty and
accessibility, in-scene branches, staging fallbacks and input locks, checkpoint resume, queued narrative triggers,
save/restore mid-scene on the example library and invalid data; the cinematic tests also under ASan/UBSan, and the
ActionBotsConsumer function in a standalone driver. Not run: CMake/isolation, `aiverse_tests`, native module export,
headless restore matches, clang/MSVC.

**Narrative cues.** `genre/NarrativeCinematicBridge.h` connects narrative-graphs to scenes. Each tick the owner passes
the narrative report's `CueRequest`s to `queueNarrativeCues(queue, cues)` and calls `releaseNarrativeCues(queue, tick,
nextCommandSeq, bindings)` once before `stepScene`. Cues become due at `tick + delayTicks` and are released as
`TriggerCue` commands ordered by (due tick, narrative sequence), using the owner's monotonic `SceneCommand` counter.
Sequences at or below the last accepted one are ignored, so re-feeding a report after a restore never starts a scene
twice. Unknown cue IDs reach the runner and produce `TriggerIgnored`. `NarrativeCueQueue` is saved as record kind 76
(within this package's 72..79).

## Puzzle solvers (puzzle-solvers 0.1.0)

`genre/PuzzleSolvers.h` (headers `Puzzle{Common,Match3,Flood,Sliding,Constraints,Sokoban,Data,Persistence}.h`) and the
bot policy `bots/PuzzleBot.h`; target `AIVERSE::lib_puzzle_solvers` (depends on `grid-puzzles`, whose
`strategy/Puzzles.h` 0.2.0 adds `pushDeadCells`, `pushDeadlocked`, `solvePushAStar` and `pushHint`). Executable
example: `examples/libraries/mechanics/puzzles` (CTest `library_puzzles_example`).

**Determinism model.** Integer-only; cells are row-major; neighbours are visited left, right, up, down; candidate
moves, colors, pieces and values are tried in ascending order; ties always go to the earlier candidate. Randomness
only through the caller's `aiverse::Random&` (match-3 generation/refill/shuffles, `puzzleTilesShuffle`, bot
mistakes). Every stateful puzzle takes one command struct with a `move` number strictly greater than
`state.lastMove`; `*Apply` re-validates the command against the level and leaves the state untouched on rejection,
so player input and bot output share one authoritative path.

**Budgets.** Every solver and hint takes `PuzzleBudget{nodes}` (at most 2,000,000) and returns `PuzzleSearch`:
`Solved`, `Unsolvable` (exhaustive: a proof), `Unknown` (budget exhausted: no claim either way) or `Invalid`.
Search is iterative where depth is unbounded; nothing loops without consuming budget.

| Family | API | Notes |
|---|---|---|
| Match-3 | `match3Begin`, `match3Apply(Match3Swap)`, `match3Legal`, `match3Moves`, `match3HasMove`, `match3Groups`, `match3Shuffle`, `match3Generate`, `match3Hint(First/Best)` | Specials are rules `{shape: line4/line5/corner, special: stripe/stripeRow/stripeColumn/bomb/colorBomb}`; `stripe` clears across the run that made it. A ColorBomb may swap with any tile (`colorBombSwap`). Cascade steps: groups by lowest cell, specials spawn at crossing / swap destination / swap source / lowest cell, cleared specials activate in discovery order, score `tileScore * chain`, gravity past holes, refill column by column top to bottom. At most 64 cascade steps per move. Shuffles try `shuffleAttempts` permutations (multiset kept), then a three-color pattern that `valid(Match3Rules)` proves has a move. Goals: move limit, score, per-color collection. |
| Flood / connectivity | `puzzleFloodFill`, `puzzleRegions`, `puzzleFloodSolve` (IDA*, bound = colors left), `puzzleFloodApply`, `puzzleFloodHint`; `puzzlePipeReach`, `puzzlePipeSolved`, `puzzlePipeSolve`, `puzzlePipeApply`, `puzzlePipeHint` | Flood `Unsolvable` = no solution within the move limit. Pipe masks are bits `1<<direction`, rotation is clockwise; `noLeaks` requires every opening on the grid to meet a partner and the solver checks it edge by edge. |
| Sliding / packing | `puzzleTilesSolvable`, `puzzleTilesShuffle`, `puzzleTilesSolve` (IDA*, Manhattan), `puzzleTilesApply`, `puzzleTilesHint`; `puzzleBlocksShift`, `puzzleBlocksSolve` (BFS), `puzzleBlocksApply`; `puzzlePieceOrientations`, `puzzlePackSolve(fixed, limit)`, `puzzlePackApply`, `puzzlePackHint` | N-puzzle parity: odd width -> inversions even; even width -> inversions + blank row from the bottom odd. Shuffles are uniform permutations with a parity fix (always solvable). Same-size interchangeable blocks share visited states. Packing anchors the first uncovered cell (row-major) and counts solutions up to `limit` (2 = uniqueness). |
| Sokoban | `PuzzleSokobanLevel/Session`, `puzzleSokobanApply(Move/Undo/Redo)`, `puzzleSokobanDeadlocked`, `puzzleSokobanSolve`, `puzzleSokobanHint` | Movement, history and search are grid-puzzles; deadlock checks are sound (simple dead cells by reverse pushes, freeze deadlocks of box clusters) but not complete. A deadlocked hint is `Undo`. |
| Constraints | `PuzzleCsp{domains, constraints}`, `puzzleCspSolve(values, limit)`, `puzzleCspUnique`, `puzzleCspViolations`, `puzzleCspApply`, `puzzleCspHint`, `puzzleSudokuCsp`, `puzzleNonogramCsp` | Domains are bit masks of values 0..31. Constraints: AllDifferent (naked + hidden singles, pigeonhole), Sum (bounds), Count (exactly k cells take v), Runs (nonogram line DP). Propagation runs to a fixpoint in constraint order (one budget node per revision); search picks the smallest domain, lowest cell, values ascending. Hints repair the first wrong cell, else fill the most constrained empty cell. |

**Data.** `genre/PuzzleData.h`: `readMatch3Level`, `readSokobanLevel`, `readSudoku`, `readNonogram`, `readCsp`,
`readFloodLevel`, `readPipeLevel`, `readTilesLevel`, `readBlocksLevel`, `readPackLevel` (formats in the header;
example `examples/libraries/mechanics/puzzles/levels.json`). Errors are path-qualified `JsonError`s such as
`puzzle.match3.rows[2][4]: expected '#', '.' or a color digit` or `puzzle.csp.constraints[0].cells[1]: must be in 0..8`.
No generated settings section: everything tunable is level data.

**Bot.** `bots::puzzleBotMatch3 / Flood / Pipes / Tiles / Blocks / Pack / Csp / Sokoban(level, state, skill, rng)`
return the next player command (`lastMove + 1`). `PuzzleBotSkill{budget, mistakeMilli, match3}`; presets 0..2.
With probability `mistakeMilli` the bot plays a random legal move instead (CSP: the hinted cell with a guessed value,
repaired later; Sokoban: a random step, undone once it is a proven deadlock or no solution is found). A perfect bot
never draws from the RNG. The bot is stateless.

**State.** Record kinds 112..119 (all used): `Match3State` 112, `PuzzleFloodState` 113, `PuzzlePipeState` 114,
`PuzzleTilesState` 115, `PuzzleBlocksState` 116, `PuzzlePackState` 117, `PuzzleCspState` 118,
`PuzzleSokobanSession` 119 (grid-puzzles `PushHistory` keeps strategy record 5). `genre::save/load` checks shape-free
invariants; after loading re-check against the level (`match3Compatible`, `puzzleFloodCompatible`,
`puzzlePipeCompatible`, `puzzleSokobanCompatible`, ...). Hash with `puzzleHash(state)`; bind the level data revision
in the save envelope. `examples/native/libraries/PuzzlesConsumer.cpp` plays match-3 and Sokoban through bot
commands, proves a 4x4 sudoku unique, applies a hint and stores `genre.puzzles.*` plus `genre.puzzles_hash`.

**Example results** (`aiverse_puzzles_example levels.json`, both runs identical): match-3 won after 20 moves (score
2520, 4 specials, 14 cascading moves), Sokoban solved by A* in 14 moves / 9 pushes (165 nodes) and replayed through
commands including undo/redo, sudoku unique (30 givens) and filled by the bot in 51 moves; final hash
`0b6d45dc43315a37`.

Verified only with g++ 11 (Linux VM): header syntax checks, all genre/bots headers in one TU, the
`library_puzzles` and `library_puzzles_example` CTests (also under ASan/UBSan), `strategy_libraries`,
and the consumer in a standalone driver. Not run: the full `tests/libraries/run.py`, native module export,
`aiverse_tests`, headless matches, clang/MSVC.

## Cards and turn strategy (card-games 0.1.0, tactics-grid 0.1.0, cards-turns-bots 0.1.0)

Headers `genre/CardGame.h` (definitions, rule variants, state, views, legal actions), `genre/CardGameRunner.h`
(`cardGameSetup`, `stepCardGame`), `genre/CardGameData.h`, `genre/CardGameConfigured.h`, `genre/CardGamePersistence.h`;
`genre/TacticsGrid.h` (grids, movement, cover, line of fire), `genre/TacticsTurns.h` (AP/initiative turns, views),
`genre/TacticsWeGo.h`, `genre/TacticsData.h`, `genre/TacticsConfigured.h`, `genre/TacticsPersistence.h`; bots
`bots/CardBot.h`, `bots/TacticsBot.h`. Targets `AIVERSE::lib_card_games` (depends on `lib_card_runtime`),
`AIVERSE::lib_tactics_grid`, `AIVERSE::lib_cards_turns_bots` (depends on both); skills `aiverse-card-games`,
`aiverse-tactics-grid`, `aiverse-cards-turns-bots`.

**Relation to the strategy runtimes.** `card-runtime` (`strategy/Cards.h`) and `turn-scheduler` (`strategy/Turns.h`)
are unchanged, including their `strategy/Persistence.h` records (kinds 3 and 4). card-games reuses card-runtime's zone
vocabulary (Deck, Hand, Board, Discard, Exile; `cardRuntimeZone`) and adds the Stack, data-defined effects, targets,
rule variants and hidden information that the bounded duel deliberately leaves out. turn-scheduler keeps its fixed
initiative order with host-applied nested reactions; tactics-grid owns a per-round dynamic order (speed modifiers,
delay) and resolves movement, cover and shots itself, so extending the scheduler in place would have changed its
saved format and contract.

**Determinism model.** All state is integer; randomness only from the passed-in `aiverse::Random` (card shuffles at
setup and mulligan, one draw per shot). Every mutation goes through one function that takes a command with a
strictly increasing sequence number (`CardCommand`, `TacticsCommand`, the WeGo `seq`) and validates it against the
legal action list; an invalid, repeated or out-of-turn command returns nullopt with the state and RNG untouched.
Iteration is by stable id (card instance ids, unit ids, stack ids); ties break by id. Player and bot inputs share
the same path.

**Cards.** `CardDef` kinds unit/spell/instant, `cost`, unit `power`/`health`/`guard`/`rush`, `target`
(none/player/unit/character/stackItem) with `side` (any/enemy/friendly), ordered `effects` (damage, heal, draw, energy,
buff, counter, reveal, mill) applied to the chosen target, the controller, opponents, enemy or friendly units.
`CardRules` variants: seats 2..4, starting hand, max hand (overdraw burns), starting health, energy start/gain/max,
draw per turn, first-player skips draw, fatigue (growing damage from an empty deck), board limit, turn limit (then
highest health wins, ties draw), deck size, mulligan none/partial (choose cards by hand position, shuffle back,
redraw)/full (with penalty), separate combat phase, units attack immediately. Turn flow: start (energy, untap,
draws) -> Main -> (Combat) -> next living seat. Playing a card or declaring an attack puts an item on the stack and
passes priority; instants may respond while holding priority; all living seats passing in a row resolves the top
item (LIFO) and returns priority to the active seat. At resolution an item whose target left (unit gone, player
eliminated, stack item countered) fizzles; an attack whose attacker died fizzles. Guard units must be attacked
before their player. Dead units, eliminations and the winner are checked after every change.

**Hidden information.** `CardGameCard::known` is a per-seat mask: decks are known to nobody (counts only), hands to
their owner plus seats a reveal showed them (cleared when the card returns to the deck), public zones and the stack
to everybody. `cardViewFor(lib, state, seat)` (seat -1 = spectator) never contains hidden cards, and legal actions
are computed from that view (`cardLegalActions(lib, view)`), so neither can depend on hidden cards (tested by
altering the opponent's hidden cards: the view and the bot choice are unchanged). `cardEventsFor(events, seat)`
strips card identities from draws and reveals the seat may not see. RTS lockstep replicates the full state; only an
authoritative server that sends projections keeps hands confidential.

**Tactics grids.** Square boards move in 8 directions (orthogonal 2 half-units x cell cost, diagonal 3, no corner
cutting); hex boards use axial coordinates in a parallelogram (2 per step). `tacticsReachable` is Dijkstra settling
in (cost, cell) order and replacing a parent only on a strictly cheaper route, so paths are identical everywhere.
Occupancy: allies pass through, enemies block, nobody stops on an occupied cell. Lines of fire sample one cell per
grid step with a fixed nudge; intermediate `blocksSight` cells block (units never do). Cover: an adjacent cover cell
protects against attackers within `coverCosMilli` (cosine of the half-angle, default 707 = 45 degrees, inclusive) of
its direction; a target next to cover but outside every arc is flanked (+`flankBonusMilli`, +`flankDamage`), with no
adjacent cover it is exposed. `tacticsPreviewShot` hit chance = aim - half/full cover - range penalty beyond optimal
range - overwatch penalty (+ flank), clamped to [min, max]; 0 when blocked or out of range.

**Turns.** Round order: effective initiative (base + active `tacticsSetSpeedModifier` deltas, applied from the next
round) descending, ties by ascending unit id. The active unit gets full AP; Move costs ceil(path cost / (mobility x 2))
AP; Attack rolls one RNG draw and ends the turn (`attackEndsTurn`); Overwatch ends the turn and arms a reservation
that fires once at the first enemy entering a visible cell within range (reservations in unit-id order; a killed
mover stops); Delay (with full AP, once per round) re-queues the unit at the end of the round; EndTurn. Overwatch
expires at the reserving unit's next turn. Win: last team standing; at the round limit the team with more total
health (ties draw, winner 0).

**WeGo.** `tacticsSubmitOrders` (once per team per round; own living units; move within 1 AP; attack a target the team
sees now; overwatch alone), then `tacticsResolveWeGo` when every living team has submitted: (1) overwatch armed;
(2) lockstep movement, a contested cell goes to the higher effective initiative then lower id, head-on swaps and
moves into a cell whose occupant does not leave stop (`Bumped`), reaction fire after each step in mover-id order;
(3) shots rolled in unit-id order from post-movement positions, all damage applied together (mutual kills),
shots without line/range `Fizzled`; (4) deaths, winner, next round. Pending `TacticsOrders` are saved (kind 99).

**Visibility.** `tacticsViewFor(scenario, state, team)`: own units (dead with hp 0) and enemies some living own unit
sees (sight range + clear line); order and active unit only when visible. `tacticsEventsFor(view, events)` drops
movement of unseen units and blanks cells of unseen targets.

**Bots.** `cardBotChoose(lib, view, config)`: legal actions from the view, each simulated with the real rules on
`cardStateFromView` (others pass until the stack is empty; fatigue off since unknown decks are empty), scored by
health/board/hand weights, then a bounded follow-up ply split evenly over candidates (`nodeBudget`, `depth`);
mulligan replaces cards above a cost. `tacticsBotChoose(scenario, view, objectiveCell, config)`: destinations from a
reachable set where only seen units block, in (cost, cell) order, scored by expected damage and kill chance of shots
it enables, seen threats on the cell, cover, distance to the nearest seen enemy or to the objective cell (map data,
never an unseen enemy position); overwatch only when a seen enemy could walk into range; `searchBudget` bounds
evaluations. Both consume no RNG and keep the earlier candidate on ties. A move into a cell held by an unseen unit
is rejected by `stepTactics`; the owner then ends the turn.

**Data and settings.** `readCardLibrary(json, defaults)` / `readCardDecks` and `readTacticsScenario(json, defaults)`
validate strictly with path-qualified `JsonError`s (`cards.cards[0]: unknown key 'foo'`,
`cards.card 1.effects[0]: counter needs a stackItem target`, `tactics.grid.rows[1][0]: unknown cell 'x'`,
`tactics.units[0].at: cell is impassable`). Optional generated settings sections (configuration 0.3.5): `cardGame`
(`startingHand` <= `maxHand`, `startingHealth`, `turnLimit`, `botNodeBudget`, `botDepth`) and `tactics`
(`roundLimit`, `halfCoverMilli` <= `fullCoverMilli`, `flankBonusMilli`, `rangePenaltyMilli`, `overwatchPenaltyMilli`,
`minHitMilli` <= `maxHitMilli`, `coverCosMilli`, `botSearchBudget`); adapters `cardRulesFromSettings`,
`tacticsRulesFromSettings`, `cardBotConfig`, `tacticsBotConfig`.

**State.** Record kinds 96..103 are reserved for this batch: `CardGameState` 96, `TacticsState` 98, `TacticsOrders` 99
(97 and 100..103 reserved). Hash with `cardGameHash` / `tacticsHash` (states, events, views, definitions) and bind
`cardLibraryHash` / `tacticsScenarioHash` in the save envelope. Bots are stateless.

**Example and tests.** `examples/libraries/mechanics/cards-turns/` (`duel.json`, `skirmish.json`, `main.cpp`): a two-seat
duel with hidden hands, responses and guard, and a hex skirmish of two three-unit squads with AP, initiative, cover
and overwatch, both bot-vs-bot, each played twice; CTest `library_cards_turns_example` passes only with winners and
identical hashes. Seed 7 (g++ 11): duel won by seat 1 on turn 9, skirmish won by team 2 in round 3, final hash
`4f6976405a5c23b1`. `tests/libraries/cards_turns_tests.cpp` (CTest `library_cards_turns`) covers data errors,
stack order/counter/fizzle, guard, separate combat, mulligans, fatigue/burn/turn limit, effects, hidden information
and reveal, bot games across seeds with restore, grid costs/paths/lines/cover/hit chance, initiative/delay/speed
modifiers/AP/overwatch, rejected commands, views and event filtering, WeGo conflicts/simultaneous fire/overwatch and
persistence. `examples/native/libraries/CardsTurnsConsumer.cpp` stores `genre.cards.state`, `genre.tactics.state`,
`genre.cards_turns_hash`, `genre.cards.library` and `genre.tactics.scenario` (module VERSION unchanged).

Verified only with g++ 11 (Linux VM): header syntax checks, all genre/bots headers in one TU, the test file and the
example built by hand (tests also under ASan/UBSan), ActionBotsConsumer/CardsTurnsConsumer syntax checks and the consumer
function in a standalone driver. Not run: CMake/CTest registration, isolation, native module export, headless
restore matches, clang/MSVC.

## Vehicles (vehicle-controllers 0.2.0)

Headers `genre/VehicleControllers.h` (controllers), `genre/VehicleDamage.h` (damage zones), `genre/VehicleSeats.h`
(seats), `genre/RaceCourse.h` (checkpoints, laps, positions), `bots/RaceBot.h` (race bot), `genre/RaceSession.h` (grid to results), umbrella `genre/Vehicles.h`,
`genre/VehicleData.h` (JSON), `genre/VehicleConfigured.h` (settings adapters), `genre/VehiclePersistence.h` (records,
hashing). Target `AIVERSE::lib_vehicle_controllers` (depends on `match-rules`, `configuration`, `aiverse_engine`); native
OBJECT modules call `aiverse_native_use_libraries(target vehicle-controllers)`. Skill: `skills/gameplay/aiverse-vehicle-controllers`.

**Determinism and network model.** The controllers are kinematic, authoritative gameplay state: Fixed math, integer
ticks, ascending-id order, no floating point and no physics backend in the loop. The collision owner reports contacts
(`VehicleContacts{grounded, groundHeight, groundNormal, grip, wheels[]}`) before the step and resolves collisions after it
(`vehicleResolveCollision(state, position, normal, restitution)` removes the approaching velocity and returns the
impulse per unit mass, the input for damage rules). `VehicleState` holds the pose too, so prediction is: run the same
step with the same inputs; rollback restores the record and replays. A Box3D world (docs/physics.md) is not deterministic
across builds and may only mirror poses for presentation; nothing is read back from it. Every stepper validates config,
state and input first; invalid data, dt outside (0,1] or a repeated/backwards tick return nullopt with the state untouched.

**Wheeled (arcade-sim).** Axes X/Z ground, Y up, yaw in turns (0 faces +Z, positive yaw turns right). Steering
approaches `steer * maxSteer` at `steerRate`, reduced with speed (`steerFalloffSpeed`). Engine rpm follows the driven
wheels (`speed / radius * gear * finalDrive`), clamped to idle..redline; torque comes from the piecewise-linear `torque`
curve (rpm -> Nm), zero at the limiter. Gearbox: automatic upshifts at `shiftUpRpm`, downshifts at `shiftDownRpm`, braking
at a standstill engages reverse (brake drives backward, throttle brakes); manual uses `shiftUp`/`shiftDown` edges down to
neutral (0) and reverse (-1). A shift cuts drive for `shiftTicks`. Tyres: static load plus longitudinal weight transfer
(`cgHeight`, last tick's acceleration), drive/brake demand above `friction * load * grip` slides along the
`longitudinalGrip` curve (demand ratio -> grip), lateral force follows the `lateralGrip` curve over the slip angle
(turns), both clipped by the friction circle; brakes and lateral forces never reverse a wheel's velocity within a tick.
The handbrake locks the handbrake wheels and scales their lateral grip by `handbrakeGrip`: rear slip above `driftEnter`
at `driftMinSpeed` starts a drift (`DriftStarted` / `DriftEnded` below `driftExit`). Yaw uses the summed tyre torque
over an inertia from the wheel layout. Slopes add gravity along the ground normal; without ground the body falls
(`Airborne` / `Landed` with the vertical speed in milli-m/s).

**Suspension (opt-in, `wheeled.suspension`).** `VehicleSuspensionConfig{stiffness N/m per wheel (0 = off), damping
N*s/m, travel m, bumpStop multiplier past travel, antiRoll N/m per mirrored axle pair}`. The sprung body has heave,
pitch and roll (point masses at the wheels for inertia); each wheel's compression is `heave - z*pitch + x*roll + road
height` and its spring load `stiffness*compression + damping*rate` (+ bump stop, + anti-roll) is that tyre's normal force,
replacing the quasi-static transfer. Acceleration squats, braking dives, corners roll, kerbs (`VehicleWheelContact::height`)
load one wheel; airborne the springs extend to full droop and the landing speed goes into the heave rate. The body is
integrated in sub-steps of at most 1/240 s (more for stiff setups, at most 64), so 30/60/120 Hz agree within millimetres.
State: the wheeled body uses the VehicleState slots of the other kinds (`vehicleBody` / `setVehicleBody`: sink = heave,
airspeed = heave rate, pitch/trackLeft, roll/trackRight), so records, host saves, hashes and region transfers keep their
layout; zero without suspension. `makeVehicleState` starts at the static sag (`vehicleStaticSag`). A definition without
suspension keeps its earlier `vehicleDefinitionHash`.

**Surfaces (`mechanics/VehicleSurfaces.h`).** The host reports per-wheel `grip` (friction-limit multiplier), `rolling`
(rolling-resistance multiplier, mean of the grounded wheels) and `surface` (id, telemetry). `VehicleSurfaceTable`
(`defaultVehicleSurfaces()`: default, asphalt, concrete, wet_asphalt, gravel, dirt, grass, sand, mud, snow, ice;
`readVehicleSurfaces` / top-level `surfaces` of the vehicles JSON override or add names), `VehicleSurfaceZone` rectangles
(`readVehicleSurfaceZones`, later zones win) and `vehicleWheelSurfaces(def, state, table, zones, contacts)` fill the
contacts. Neutral surfaces give the legacy result bit for bit. Weather grip (wetness, snow, ice) stays a PHYSIS output a
host may map to these names.

**Telemetry.** `VehicleStepResult::telemetry` (`VehicleTelemetry`): per wheel load, compression, longitudinal / lateral
force, slip angle, surface, grounded / braking / locked / slipping; vehicle speed, longitudinal / lateral acceleration,
applied brake force, body motion, braking / skidding / drifting. Presentation and tools only (hashable through
`vehicleHash` for replay checks). Engine hosts get it through `VehicleHost::stepped`.

**Car against car.** `vehicleResolvePair(a, b, normal, restitution, massA, massB)` exchanges the closing speed (equal
masses: half each way) and returns a's velocity change for crash damage; the owner finds the overlap and pushes the
bodies apart (grid-map host and FPS host `actor.vehicleCollisions`).

**Tracked, hover, flight.** Tracked: each track approaches `throttle*maxSpeed +- steer*pivotSpeed` (pivot turns at zero
throttle), yaw rate = track difference / trackWidth, sideways sliding damped by `lateralGrip`. Hover: altitude hold
`(groundHeight + height - y) * stiffness - vy * damping` while the owner reports ground below (else gravity), thrust
along the heading, quadratic drag, lateral drift damped by `lateralDamping`, yaw rate eased by `yawResponse`. Flight:
airspeed from thrust, quadratic drag and the pitch component of gravity; pitch/roll/yaw rates with roll limits and
auto-levelling, banked turns scale with lift; lift = min(1, (airspeed/stallSpeed)^2) and missing lift accumulates a
sink; below `stallSpeed` the plane stalls (`Stalled`, reduced authority, nose drops) until `recoverSpeed`. On the ground
it rolls with `groundFriction` braking and takes off once the climb leaves the reported ground.

**Damage zones.** `VehicleZoneDef{id, local box, health, armor, critical, penalties{stat, atZero}}`. Damage inputs are
applied in ascending id (an id <= the last accepted one is `DamageIgnored`), scaled by armor; zone 0 locates the zone by
local point (`vehicleZoneAt`: containing box, else nearest). Each penalty scales its stat (engine, grip, steering,
brakes, lift) linearly from 1 at full health to `atZero`; multiple zones multiply. A critical zone at 0 disables the
vehicle (engine 0) until repaired (negative amounts). `vehiclePerformance(def, state)` feeds `stepVehicle`.

**Seats.** Roles driver/passenger/gunner; requests in ascending id: Enter (speed <= maxEnterSpeed, actor within
`enterRadius` of the seat entry, seat free, same team as the occupants or unlocked; seat 0 = first free seat of the
preferred role, then any), Exit (speed <= maxExitSpeed, first exit point the owner's `clear(point, actor)` accepts: the
seat's exits, then the other seats' exits by id; none -> `ExitBlocked`), Eject (ignores speed), Switch, Lock/Unlock
(occupants). `vehicleDriver` names the occupant whose input drives the vehicle; exits return world positions.

**Races.** `RaceCourse{checkpoints (RouteGate + respawn pose), laps, grid}` reuses match-rules route gates: the racer's
segment from its last reported position crossing its next gate plane in the normal direction (`crossesGate`) feeds
`stepRoute` (out-of-order gates ignored). The last checkpoint is the finish line; the grid lies just after it.
Standings: finished by place, then lap, checkpoint, planar distance to the next checkpoint, earlier last checkpoint,
id. Wrong way: velocity along (previous -> next checkpoint) below `-wrongWaySpeed` for `wrongWayTicks`; auto respawn
after `respawnWrongWayTicks` wrong-way ticks or `stuckTicks` below `stuckSpeed`, plus owner requests. Respawns go to the
last passed checkpoint (finish line after a lap, grid slot before the first) and reset the tracked position so the
teleport never counts as a crossing.

**Race bot.** `makeRaceLine(points)` (closed loop; curvature per point), `stepRaceBot(config, line, state, tick, view)`
returns a `VehicleInput`: pure-pursuit steering toward a lookahead point (`lookahead + speed * lookaheadTime`) offset by
the current lane; target speed = min over corners within `brakeHorizon` of sqrt(vCorner^2 + 2 * brakeDecel * distance)
with vCorner = sqrt(cornerAccel / curvature) (braking points); traffic: an opponent alongside pushes to the other lane,
the nearest slower opponent ahead inside `overtakeDistance` is passed on the side away from it, a car right in front
within `followDistance` caps the speed. Difficulty: `skillMilli` scales pace; `rubberBandMilli` adds pace for the last
place and removes it from the leader, on straights only (cornering never exceeds the authored grip). No randomness.

**Race session.** `genre/RaceSession.h` runs one race from the grid to the results for any host. `makeRaceSession(course,
config, racers{id, bot}, line, startTick)`; per tick `raceSessionInputs(config, line, state, tick, drivers)` before the
vehicles step (Countdown, a finished racer and a finished race hold the brakes; computer racers get `stepRaceBot` with
their place and every other racer as an opponent; players keep their own pedals), then `stepRaceSession(course, config,
state, tick, samples, respawnRequests)` after the host's collisions (stepRace, respawns, phase). Phases: Countdown for
`countdownTicks` (stuck / wrong-way counters start with the race) -> Running -> Finished when everybody finished,
`finishGraceTicks` after the first finisher or `timeoutTicks` after the start; `raceSessionWinner` = place 1. Record kind
128. Data for every project: rules / map `"race"` (`genre/RaceSessionData.h`: `readRaceRules`, `readRaceTrack`), see docs/races.md.

**Configuration.** Optional generated `vehicles` section (configuration 0.3.5): seat speed limits, `raceLaps`,
wrong-way/stuck/respawn rules and race-bot knobs (`bot*`). `vehicleSettingsErrors` rejects a respawn delay shorter
than the wrong-way delay and stuck ticks without a stuck speed. Data: `readVehicleDefinitions`; errors such as
`vehicles.vehicles[0].wheeled.gearsMilli[1]: ratios must be strictly descending`.

**State.** Record kinds 88..95 are reserved for vehicle-controllers and sports-rules: `VehicleState` 88,
`VehicleDamageState` 89, `VehicleSeatState` 90, `RaceState` 91 (embeds the match-rules `RouteState`), `SportsState` 92,
93 reserved, `bots::RaceBotState` 94, `bots::SportsBotState` 95; `RaceSessionState` 128. Canonical, validated on load. `vehicleHash` hashes
states and per-tick reports; bind `vehicleDefinitionHash`, `raceCourseHash` and `bots::raceLineHash`.

## Sports (sports-rules 0.1.0)

Headers `genre/SportsRules.h` (rules), `genre/SportsFormation.h` (formations), `bots/SportsBot.h` (positioning bot),
umbrella `genre/Sports.h`, `genre/SportsData.h`, `genre/SportsConfigured.h`, `genre/SportsPersistence.h`. Target
`AIVERSE::lib_sports_rules` (depends on `configuration`, `aiverse_engine`). Skill: `skills/gameplay/aiverse-sports-rules`.

**Contract.** `stepSports(rules, field, state, tick, dt, players, actions, rng)` once per strictly increasing tick. The
owner moves the bodies and reports every `SportsPlayer{id, team, position, velocity, tackle/control/accuracy skills,
active}`; actions (`Pass` with a target point or a receiver, `Shoot` at a point, `Tackle`) come from player commands or
the bot through the same struct, at most one per player. Randomness only from the passed engine `Random` (tackle,
foul, interception and face-off rolls, kick error); invalid input leaves state and RNG untouched. Order per tick:
restart taking, actions by player id, ball motion (dribble offset along the holder's velocity, or free roll with
friction), pickups and interceptions, goals and boundaries, clock.

**Possession and contests.** A free ball is taken by the player whose closest approach to this tick's ball path lies
within `pickupRadius` (earliest along the path, then nearest, then id); the kicker cannot retake it for
`kickLockTicks`; above `controlSpeed` control needs an `interceptMilli` roll adjusted by the control skill. A new
holder cannot be tackled for `possessionLockTicks`. Tackles need `tackleRange` and no stun; the chance is
`tackleBase + (tackle - control)/2` (5..95%); a failed tackle stuns for `tackleCooldownTicks`. Fouls: a tackle from
behind the holder's running direction rolls `behindFoulMilli`, a failed one `failFoulMilli` -> free kick at the spot,
or a penalty from the penalty spot when the spot lies in the fouling team's penalty area.

**Kicks.** Pass speed `passSpeedMin..Max` and shot speed `shotSpeedMin..Max` by `powerMilli`; passes to a receiver lead
it (two iterations of distance/speed); the direction is rotated by a seeded error up to `passError`/`shotError` turns
scaled by `(1000 - accuracy)/1000`. `sportsInterceptPoint` predicts the earliest reachable ball position for a runner.

**Field and restarts.** Goals at x = +-halfLength inside `goalHalfWidth`; team index 0 attacks +x in odd periods.
`Lines`: sidelines -> throw-in to the other team, goal lines -> corner (last touch by the defenders) or goal kick;
`Walls`: the ball rebounds with `restitution` (a dribbled ball is clamped); `FaceOff`: any exit -> face-off at the
nearest spot, contested by the nearest player of each team (`faceoffBiasMilli`). A goal restarts with a kickoff for the
conceding team. Restarts wait `restartDelayTicks`, then the nearest available player of the awarded team takes them.

**Clock.** `periods` of `periodTicks`; `clockMode` Running (dead ball counts), Stopped (only live ticks count) or Added
(dead ticks add stoppage time, capped by `maxStoppageTicks`). Ends swap each period (`swapEnds`), each period starts with
a kickoff alternating teams. A tie after regulation goes to overtime when `overtimeTicks > 0` or `goldenGoal`
(`goldenGoal` with `overtimeTicks == 0` plays until the next goal); the first overtime goal ends a golden-goal match.
`MatchEnded` carries the winner (-1 for a draw).

**Formations and bot.** `SportsFormation` slots: role, base/attack/defend fractions of the half field in the attacking
frame, `ballPull`. `sportsSlotTarget` mirrors by attack direction; `sportsAssignSlots` keeps previous assignments and
fills free slots by role, then distance, then id. `bots::stepSportsBot` per team per tick: phase from the perceived
holder (after `reactionTicks`), slot targets for everyone, keeper on the ball-goal line, holder shoots inside
`shootRange` with an open lane (`laneWidth`, seeded side choice), passes to the best progress-minus-pressure teammate
along an open lane or dribbles away from pressure (re-decided every `decisionTicks`); defending: nearest player presses
and tackles (`tackleMilli` roll), the next non-keeper marks the opponent nearest to its goal; a free ball is chased by
the player with the earliest interception. Output: move target, sprint flag and `SportsAction` per player.

**Configuration and state.** Optional generated `sports` section (configuration 0.3.5) with relations
`passSpeedMin <= passSpeedMax`, `shotSpeedMin <= shotSpeedMax`; `sportsSettingsErrors` adds cross-field checks.
Data: `readSportsDefinitions` (`sports.field.goalHalfWidthMilli: must not exceed halfWidthMilli`, ...). Records:
`SportsState` 92, `bots::SportsBotState` 95 (93 reserved); save the RNG state with them. `sportsHash` hashes states and
reports; bind `sportsDefinitionsHash(field, rules, formations)`.

**Executable example and verification.** `examples/libraries/mechanics/vehicles-sports/VehiclesSportsExample.cpp` loads
`vehicles.json`, `sports.json` and `settings.json`, runs a 3-lap race of four bot-driven cars (seats, damage from
car-to-car contacts, positions, respawns) and a 3v3 golden-goal football match between two bot teams, saves and reloads
every record mid-run and prints the results and a final hash. CTest `library_vehicles_sports_example` runs it twice
(`tests/libraries/vehicles_sports_example.cmake`) and requires a race winner, a match winner and equal hashes;
`library_vehicles_sports` runs `tests/libraries/vehicles_sports_tests.cpp`. `VehiclesSportsConsumer.cpp` is the
library_demo native consumer. Verified only with g++ (Linux): header syntax checks, all genre/bots headers in one TU,
the tests and the example built by hand (also ASan/UBSan). Not verified: CMake/isolation, `aiverse_tests`, native
module export, headless restore matches, MSVC/clang, platform runtimes.

## Settlement and production (settlement-production 0.1.0)

Headers `genre/ColonyTypes.h` (definitions, state, commands, validation), `genre/ColonyRunner.h` (`stepColony`, setup
helpers `colonyAddColonist/Stockpile/Workstation`, `colonySchedule`), `genre/ColonyPower.h` (`stepPower`, `powerAddNode`,
`powerLink`, `powerComponents`), `genre/ColonyData.h` (JSON), `genre/ColonyConfigured.h` (`colony` settings),
`genre/ColonyPersistence.h`, umbrella `genre/Colony.h`; bot `bots/ColonyPlanner.h` + `bots/ColonyPlannerData.h`.
Target `AIVERSE::lib_settlement_production` (tasks, reservations, graphs, configuration, `aiverse_engine`); native OBJECT
modules call `aiverse_native_use_libraries(target settlement-production)`. Skill: `skills/gameplay/aiverse-settlement-production`.

**Authority split.** Authoritative, saved and hashed: colonists (needs, mood, band, activity, job, schedule, priorities,
skills), stockpiles with their reservation books, workstations and bills, jobs (lib::Task + progress), alerts, id
counters and the last command sequence (`ColonyState`); the power/fluid graph with storage charge, powered flags and
reconnect ticks (`PowerGridState`); the planner's cooldowns and command counter (`ColonyPlannerState`). Owner/host: positions,
navigation and walking time (work amounts include it), building placement, rendering, the hazard simulation (fire in grid
fields, floods, raiders), inventory of individual items. Integer only: needs and mood 0..100000 (mood ±100000), work in
"ticks at 1000 speed", speeds in milli. Strictly increasing ticks; malformed owner input returns nullopt with the state
untouched; invalid or stale player/bot commands are ignored and reported (`CommandIgnored`), never asserted.

**Tick order (`stepColony`).** 1 commands in ascending seq (`SetPriority`, `SetSchedule`, `SetBill`, `ClearBill`,
`OrderBuild`, `OrderGather`, `CancelJob`); 2 owner facts (incapacitation, alerts cleared then raised: a raise creates
min(severity, maxResponseJobs) response jobs); 3 needs decay and restore by the current activity (`restores`: sleeping,
leisure, working), NeedLow/NeedCritical/NeedRecovered events; mood = base + first matching mood step per need + active alert
moods + owner modifiers, bands Breaking/Low/Content/High (MoodBand events); 4 activity per colonist in id order: eat when a
meal need is at or below `lowAt` (one unit from the lowest-id stockpile with an unreserved unit, busy `ticks`; responders only
when critical), mental break (Breaking, not before `calmUntil`), rest critical -> sleep anywhere, keep sleeping until
`recoveredAt` outside work blocks, Sleep/Leisure blocks unless an `ignoreSchedule` alert applies to the colonist, otherwise
work; 5 job generation: one open recipe job per billed workstation while the first output is below the target (0 = repeat),
one open haul job per haul rule while `to` holds less than `keep`; 6 assignment: preemption by `preempt` alerts (response jobs
only), then `lib::claim` per preference tier 1..4 over pending jobs with effective priority = base + sum of active alert
priorities for the work type, ties by lowest job id; recipe/build inputs are reserved on claim (`systems::reserve`, ticket =
job id, owner = colonist), haul jobs shrink to the unreserved stock; 7 work: progress += skill * band speed / 1000, recipe jobs
at unpowered workstations (`input.unpowered`) and outputs that do not fit the stockpile capacity block (`JobBlocked`);
completion commits the reservation and emits Produced / Hauled / Built (new structure id, workstation created when the
blueprint has a workstation type) / Gathered (clamped to `gatherAvailable[node]` minus what this tick already took) /
AlertWorked; an alert whose response jobs are all done is resolved (AlertResolved).

**Power and fluids (`stepPower`).** Nodes have a medium (1 power, 2 water, ...); links only join equal media; each connected
component (breadth-first over a `lib::Graph`, components ordered by lowest node id) balances alone. Supply = producer
output scaled by `PowerInput::outputMilli` (weather: `SurvivalWeatherEffects::windPowerMilli/solarMilli`, fuel); storage adds
up to `min(charge, rate)`; consumers are kept in (priority desc, id asc) order while they fit, later smaller consumers still
fit (skip-fit); a consumer that loses power stays off for `restoreDelayTicks` (hysteresis; Shed/Restored events). Shortage is
drawn from storage in id order, surplus charges it in id order (StorageEmpty/StorageFull). `PowerReport::unpowered` feeds
`ColonyInput::unpowered`; cross-medium coupling (a pump consuming power to produce water) is owner wiring through
`outputMilli`, as the example shows.

**Planner bot.** `bots::planColony(config, defs, colony, facts, state, tick)` runs once per `intervalTicks`, evaluates rules
in (priority desc, id asc), each with AND-ed conditions over metrics (`stockPerColonist`, `stock`, `powerDeficit`,
`coldColonists`, `needLow`, `structures`, `openJobs`, `alerts`, `colonists`, `custom`) and an action: `build` (affordable,
at most `maxOpen` open), `bill` (lowest idle workstation of the recipe's type), `gather` (owner gather option with most
available, lowest node id), `priority` (all colonists that differ). At most `maxCommands` commands, per-rule cooldowns, no RNG.
Output = `ColonyCommand`s with the bot's own increasing seq, passed to `stepColony` exactly like player input.

**Data and settings.** `readColonyDefinitions(json, colonyConfig(settings))`, `readPowerGrid(json)`,
`bots::readColonyPlanner(json, defs)`: unknown keys, fractions, out-of-range integers, duplicate ids and unknown references
throw `JsonError` with index paths (`colony.recipes[0].outputs[1][0]: duplicate id 1`) or id paths
(`colony.recipe 5.workType: unknown work type 9`, `planner.rule 1: unknown blueprint or missing stockpile`). Optional `colony`
settings section (configuration 0.3.5): `ticksPerHour`, `moodBase`, `moodBreakAt` < `moodLowAt` < `moodHighAt`
(`colonySettingsErrors`), `breakTicks`, `lowSpeedMilli`, `contentSpeedMilli`, `highSpeedMilli`, `maxResponseJobs`.

**State.** Record kinds 104..111 are reserved for settlement-production + survival-ecology: `ColonyState` 104,
`PowerGridState` 105, `bots::ColonyPlannerState` 110 (survival-ecology uses 106..109, 111 is free). Records are canonical and
validated on load (references between jobs, colonists, reservations and stockpiles included). Hash with `colonyHash`,
`powerHash`, `bots::colonyPlannerHash`; bind `colonyDefsHash(defs)` in the save envelope.

## Survival and ecology (survival-ecology 0.1.0)

Headers `genre/Survival.h` (body model, `survivalWeatherEffects`, `survivalMood`), `genre/Ecology.h` (populations),
`genre/EcologyAnimals.h` (behavior), `genre/EcologyResources.h` (renewal), `genre/EcologyData.h` (JSON),
`genre/SurvivalConfigured.h` (`survival` settings), `genre/SurvivalPersistence.h`, umbrella `genre/SurvivalEcology.h`.
Target `AIVERSE::lib_survival_ecology` (stealth-senses for `PerceivedTarget`, configuration, `aiverse_engine`); native OBJECT
modules call `aiverse_native_use_libraries(target survival-ecology)`. Skill: `skills/gameplay/aiverse-survival-ecology`.

**Body model (`stepSurvival`).** Per body and tick: wetness (water sets it to full; precipitation on exposed bodies times
(1 - waterproof); drying by `dryPerTick` plus warmth above comfort); felt temperature = air, shelter pulls it toward
`shelterMilli` by `shelterInsulationMilli` (no wind/rain inside), wind chill times (1 - windproof) outside, wetness chill,
plus heat sources; the core (micro-degrees) cools by `coolingMicro` per milli-degree below the comfort band times
(1 - insulation), heats above it (insulation makes heat worse) and drifts back to normal inside it (half speed when unfed);
exertion adds heat. Hunger decays faster with exertion and shivering, thirst with heat; stamina drains with exertion,
regenerates idle (double resting, halved when hungry/thirsty, zero when starving) and is capped by hunger. Condition takes
starvation/dehydration/severe cold/heat damage and regenerates when fine; 0 -> Died (body frozen). Status bits Cold,
Freezing, Hot, Overheating, Hungry, Starving, Thirsty, Dehydrated, Exhausted, Wet, Soaked emit StatusOn/StatusOff.
`survivalMood(body)` converts discomfort into a colony mood modifier. Projects whose colony/inventory owns hunger set
`survival.hungerPerTick` 0 (the example does). Food/drink actually consumed comes from the inventory owner as `eatHunger` /
`eatThirst`; the health/damage owner may mirror condition instead of using it directly.

**Weather.** `survivalWeatherEffects(config, SurvivalWeather{temperature, wind, precipitation, sun})` returns ambient, wind
chill, wetting rate, `solarMilli`/`windPowerMilli` (power producer factors), `growthMilli` (0 outside the growth band,
peak at `growBestMilli`, rain bonus) and `activityMilli` (storms/rain slow animals). Weather state itself is the owner's.

**Ecosystems (`stepEcology`).** Populations per (region, species). Harvests apply on arrival (clamped). On ticks divisible by
`periodTicks`: births/deaths from logistic growth r*N*(K-N)/K (ratio clamped to ±1, herbivore growth scaled by
`growthMilli`, K scaled per region by `capacityMilli`), base mortality, predation attack*Npred*Nprey/(Nprey+half) with prey
shared in predator id order, predator births = eaten * conversion, starvation when eaten < need, then migration of
`migrateMilli` of the excess over K to neighbours (even split, remainder to lower ids, Arrived events). Fractions are carried
in per-population milli accumulators; optional `noiseMilli` birth noise draws from the passed `Random`. Extinct events.

**Animals (`stepEcologyAnimals`).** Per animal (id order) from this tick's `PerceivedTarget` records (observer = animal) and
owner facts (`species` 0 = humans): flee the nearest feared target within `fleeDistance` (keep running `fleeCalmTicks`), sleep
in the hour window or when exhausted, hunt the nearest visible prey when hungry (gives up after `huntGiveUpTicks`, cooldown),
graze while hungry and the region has vegetation, else wander to RNG goals around home. Kinematic XZ movement clamped to
bounds; `poses` let the collision owner correct positions. Events Behavior, Killed (prey removed if it is an animal of this
state), Grazed, Starved; the owner routes kills/grazing to `EcologyInput::harvests` / renewal nodes.

**Renewal (`stepEcologyResources`).** Harvests sorted by (node, requester) and clamped; depletion starts `regrowDelayTicks`;
regrowth every `periodTicks` by `regrowPerPeriod` times weather/region growth (milli carry). Events Harvested, Depleted,
Regrowing, Full.

**Data and settings.** `readEcologyDefinitions`, `readEcologyAnimals` (speeds/distances in milli-metres),
`readEcologyResources`; errors `ecology.species 1.diet: ...`, `ecology.species[0]: unknown key 'speed'`,
`resources[0].amount: must be in 0..5`. Optional `survival` settings section (configuration 0.3.5): core/comfort/cold/hot
thresholds (cross-checked by `survivalSettingsErrors`), cooling/heating/recovery rates, hunger/thirst/stamina rates,
`lowAt`, wetness chill/drying, damage/regeneration, `windChillMilli`, `wetPerTick`.

**State.** `SurvivalState` 106, `EcologyState` 107, `EcologyAnimalState` 108, `EcologyResourceState` 109 via
`genre::save/load`; `survivalHash`; bind `survivalConfigHash`, `ecologyDefsHash`, `ecologyAnimalDefsHash`. Save the RNG
(`Random::state/inc`) with the simulation.

**Executable example.** `examples/libraries/mechanics/production-survival` (`colony.json`, `power.json`, `ecology.json`,
`planner.json`, `settings.json`, `production_survival.cpp`, CTest `library_production_survival_example`): 10 colonists with two
sleep shifts and individual work preferences survive 20 days (24000 ticks at 50 ticks/hour) of cooling autumn weather with
rain and wind; the planner sets cooking bills, gathers berries and wood, enables hunting when raw food runs low, builds two
wood generators after night-time brownouts and a second kitchen; a fire on day 8 knocks out the heater until responders
put it out; a pump couples the power grid to the water graph the colonists drink from; deer and wolves live in two regions
(population model) and as individual animals that flee colonists and wolves or hunt deer. The run checks: all 10 alive,
average condition >= 50%, fire resolved, >= 60 meals cooked, deer and wolves extant, a generator built, planner active; it is
then repeated and rerun with a save/load of every record at day 10, all three must give the same hash. Reference output
(g++ 11, Linux VM): alive 10, 144 meals, fire 10100 -> resolved 10159 (6 response jobs), 2 generators, 2 kitchens, 171 shed
events, deer 56 / wolves 14 (25 hunted by colonists, 9 killed by wolf agents), 128 planner commands, final hash
`f94e6eee34f3619f` (identical across both runs and the restored run). The native consumer
`examples/native/libraries/ProductionSurvivalConsumer.cpp` runs two ticks of the same owner order and stores the records.

Verified only with g++ 11 (Linux VM): all headers individually (`-Wall -Wextra -Werror -pedantic`; the new headers are also
clean without `-Wno-misleading-indentation`) and all genre/bots headers together; `production_survival_tests.cpp` and the
example built by hand and run, also under ASan/UBSan; the native consumer function in a standalone driver; ActionBotsConsumer.cpp
syntax. Not run: CMake/ctest (no cmake in the VM), isolation tests, native module export, headless restore matches,
clang/MSVC.
## Boss encounters (boss-encounters 0.1.0)

Headers under `genre/`: `Telegraphs.h` (ground areas + telegraphed attacks), `StatusEffects.h`, `BossEncounter.h`,
`BossSchedule.h`, `MobBehaviour.h`, `EncounterData.h` (JSON), `EncounterPersistence.h`, `TelegraphDecals.h`
(presentation), `EncounterScenario.h` (headless reference fight). Target `AIVERSE::lib_boss_encounters` (depends on
`combat-actions` for the yaw convention and `AttackPhase`); native OBJECT modules call
`aiverse_native_use_libraries(target boss-encounters)`. Skill: `skills/gameplay/aiverse-boss-encounters`. Tool:
`aiverse_encounter validate|simulate <file>`. Built for the Drone Fall port (ME.BECS `DelayedAttackSystem`,
`TelegraphSystem`, `BossAttackUtils`, `MobsHuntSystem`, `MobAvoidanceJob`, `BossRotationUtils`, personal boss
requests); generic for any top-down action game.

**Contract.** Every step is a pure decision on Fixed math and integer ticks: one call per object per strictly
increasing tick (repeated/backwards ticks and invalid input return nullopt with the state untouched), targets and
neighbours are processed in ascending id, RNG only through the passed `Random&`. The owner applies damage through
its own health owner, applies statuses (this package's `StatusActorState` or the engine's), moves bodies, spawns
bosses/adds and draws views. Presentation reads `TelegraphView` / `StatusViewEvent` and never writes back.

**Areas** (`AreaDef` on the XZ plane, `Vec2{x,z}`, yaw in turns, 0 faces +Z, +X right). `areaHits(area, pose, p, r,
reach)` tests a target circle; touching counts. Circle: `|p-o| <= R+r`. Ring: overlaps `inner..R` (a body inside
the hole is safe unless it reaches the inner edge). Cone: apex inside the body, or within `R+r` and inside the half
angle, or touching an edge segment (as Drone Fall's `AttackAreaGeometry.IntersectsCone`). Line: rectangle
`0..length` forward and `±halfWidth`; `reach` shortens it for sweeps. `areaFalloffMilli` is 0 at the centre / apex /
line start and 1000 at the edge (Ring 0).

**Telegraphs.** `TelegraphDef`: area, anchor (`Source`: at the caster plus a caster-local `offset` [right, forward],
e.g. a fist slam; `Aim`: at the aimed point clamped to `[minRange, maxRange]`, e.g. a thrown rock 7..15 m),
`windup/active/recovery` ticks, `interval` (0: one strike at release; >0: burning ground strikes every interval),
`sweep` (line charges: reach grows over the active window, hit once per target, `sweepReach` tells the owner how far
to move the caster), `trackAim` (re-aim during windup; frozen at release), `falloff` from `damage` to `damageMin`,
`oncePerTarget`, `friendlyFire` (team 0 = unaffiliated), `cancelOnSourceDeath` (windup / sweep only: a released area
still resolves, as Drone Fall's circles), `cooldown` (read by the boss brain) and `statuses`. `beginTelegraph` freezes
origin and yaw; `stepTelegraph` returns events `Started, Released, Strike, Ended, Cancelled`, the hits of this tick
(target, damage, falloff, status ids) and a `TelegraphView` (`progressMilli` = windup fill, then 1000;
`activeMilli`). The strike lands on the first active tick; a step that jumps over the active window still strikes
once. `telegraphLocksMovement` holds the attack pose through windup and recovery (not during a sweep).

**Statuses.** `StatusEffectDef{kind Slow|Root|Stun|Burn, duration, tickInterval, speedMilli, damagePerTick,
stacking Independent|Refresh|Reject, maxStacks, anchor Ground|ModelTop}`. Defaults follow Drone Fall: burn
independent (several fires at once), stun reject (no re-stun while stunned) with a ModelTop visual, slow refresh.
Burn hits `ceil(duration/interval)` times, the first one interval after application, the last on expiry. Aggregate
per tick: lowest slow, 0 when stunned or rooted, `stunned` blocks attacks. `setStatusImmunity` by kind mask or ids
(bosses: stun/push immune, burn allowed). `applyStatus` returns Applied / Refreshed / Rejected / Immune / Invalid
and a view event; `clearStatuses` ends all (death). `gameStatusRules` writes the same definition as a `rules.json`
status (+ the effect duration) for games on the RTS simulation, where the engine statuses stay authoritative.

**Boss brain.** `BossDef{phases, enrage, archetype}`. Phase 0 starts the fight; phase i>0 starts when
`hp <= hpBelowMilli/1000 * maxHp` or at `afterTicks` encounter age, entered in order even when HP skips several.
Patterns: `ByRange` (first entry whose `[minRange,maxRange]` band holds the target distance — list the closer bands
first, as cone <= 3 m / slam <= 7 m / rock <= 15 m), `Sequence` (cursor, waits for its entry), `Weighted` (one rng
draw when two or more entries are ready). `alternate` swaps every second use (left/right fists) and shares the
cooldown key. The owner reports `busy` while the attack runs; the attack's own cooldown and the phase's shared
`globalCooldown` start when it ends (Drone Fall: full animation, then 1 s). `transitionTicks` pause attacks after a
phase change. Multipliers (`damageMilli`, `speedMilli`, `cooldownMilli`) stack with enrage (`afterTicks` or
`hpBelowMilli`); `bossDamage(step, damage)` scales a hit. Add waves (`unit, count, maxAlive, every, radii`) emit
`SpawnAdds` on phase entry and every `every` ticks, capped by the living adds the owner reports.

**Schedule.** `ScheduleDef{windows, personal, rotation, archetypes}`; a window `{start, end, breather, variants,
excludePrevious, pauseWaves}`. When a window opens one variant is chosen for the whole map (weighted; rotation shows
every archetype once before repeating and never the last one twice, as `BossRotationUtils`; persist `BossRotation`
in the profile). Personal mode creates one request per participant (one success each, no respawn after an early
kill), shared mode one request. `Pending` events repeat until `markBossSpawned`; requests not placed by `end` expire.
`markBossDefeated` (kills only) starts the breather; `cancelBossRequests` (left / removed) is never a win.
`ordinaryWavesAllowed` is false while an own boss is pending or alive (pauseWaves) and during the breather;
`bossesDefeated` counts personal wins (trophies).

**Mob behaviour.** `stepMob(config, state, tick, self, candidates, neighbours, rng, walkable)`. Order: leash return
home (targets ignored until back), flee at `hpMilli <= fleeBelowMilli` from the nearest hostile within `fleeRange`
until `fleeRecoverMilli`, the timer or no threat; hunt the committed target (attack in progress) > `priority` target
(personal boss -> its hero) > current target within `loseRange` unless another is closer by `switchMargin` >
nearest within `aggroRange` (ties by id); stop at `stopDistance`; `movementLocked` keeps the target with a zero
direction. Otherwise wander: a point in the `[wanderMin, wanderMax]` ring around `anchor` that `walkable` accepts
(up to `wanderAttempts`, two `rng.unit()` draws each), leg ends on arrival, overshoot or `wanderLegTicks`, then
`wanderDelay`. Swarm pressure (`swarmCorrection`) is Drone Fall's crowd separation + look-ahead side-step: nearest
`maxNeighbours`, spacing `(r1+r2)*spacingMilli`, coincident pairs split by id without RNG, correction capped at
`correctionMilli` of the desired speed, final direction length <= 1. `MobDecision{mode, target, desired, goal,
approach}`: steer with `desired`, or issue a flow-field / navmesh move to `goal`.

**Data.** `readEncounterData` reads `{"ticksPerSecond", "statuses", "attacks", "bosses", "schedule", "mob"}` with
integer milli units (`radiusMilli`, `halfAngleMilli` in milli-turns, `offsetMilli: [right, forward]`) and tick
times; unknown keys, wrong shape keys, unknown status/attack/boss ids and inverted ranges fail with a path
(`attack 1.halfAngleMilli: required for this shape`). Example: `examples/libraries/mechanics/boss-encounter.json` — a
three-phase giant (cone + stun, alternating fist slams + slow with falloff, tracked rock + burn, sweeping charge,
ring shockwave, add waves, enrage at 150 s), a weighted boss with burning ground and a sequence boss with a timed
phase, three personal boss windows at 3:00 / 6:00 / 9:00 with rotation. Bind `encounterDataHash` in saves.

**Views.** `telegraphDecal(view, groundY, own, colors)` returns x, y, z, rgba triangles: background shape plus a fill
growing with `progressMilli` (circle / ring outward, cone from the apex, line from its start), own vs enemy colours
as Drone Fall's `TelegraphColorConfig`. Feed them to `GameGroundCanvas` (`ViewGroundBatch`) or a Lua
`view.draw_ground` list. Status visuals: one view per `StatusViewEvent` serial (Started / Refreshed / Ended) at the
Ground or ModelTop anchor.

**State and checks.** Record kinds 112..119 (112 TelegraphInstance, 113 StatusActorState, 114 BossState,
115 ScheduleState, 116 MobState, 117 BossRotation); `encounterHash` folds canonical bytes into checksums.
`tests/libraries/encounter_tests.cpp` (`library_encounters`) covers boundary hit tests of every shape, strike ticks,
late release, cancel, aim clamp/tracking, periodic and sweep strikes, stacking/immunity/burn timing, phase entry by
HP and time, alternation, cooldowns from the attack end, transitions, enrage, add caps, weighted determinism, rotation
order, personal requests / breathers / expiry, every mob mode and swarm splitting, data errors, save/load of every
state and the reference fight. `aiverse_encounter simulate examples/libraries/mechanics/boss-encounter.json` runs
it: with the default 4-tick reaction the hero beats the giant through all three phases (tick 1897, 15 dodged
telegraphs); with `--reaction 100000` (no dodging) the hero dies — the telegraphs decide the fight.

**Not covered.** Projectiles in flight (weapon-policies), knockback/push physics, navigation, loot and rewards,
HUD banners and network authority (wiring into GameCore units: below).

**RTS games** use the package through rules `encounters` (`modules/rts/RtsEncounters.*`): bosses, mobs, telegraphs
and the schedule on real units with rules statuses, orders, flow fields, events, saves and checksums; see
[encounters.md](encounters.md) and `templates/boss_arena`.

## Last standing (last-standing 0.1.0)

Headers in `engine/mechanics/laststanding/` (the first package in its own folder, no aggregate
includes): `SafeZone.h`, `Bombardment.h`, `SupplyDrops.h`, `Insertion.h`, `Standings.h`, `Lobby.h`, `Data.h`
(JSON), `Persistence.h` (records), `LastStanding.h` (all). Target `AIVERSE::lib_last_standing` (aiverse_engine only).
Recipe: `skills/gameplay/aiverse-last-standing/SKILL.md`; example data: `examples/libraries/mechanics/last-standing/last-standing.json`.

**Safe zone.** `SafeZoneDef` = playable bounds, initial circle, start tick, `centerPull` (0 concentric .. 1 anywhere
that fits) and up to 32 phases (`wait`, `shrink`, target `radius`, `damage` every `interval` ticks, optional authored
`center`). Each phase is announced, waits, then shrinks linearly; the next centre is a seeded point in the disc of
radius `(current - next) * centerPull` around the current centre, clamped to the bounds, so circles nest unless an
authored centre or the clamp says otherwise. `stepSafeZone` crosses any number of stage boundaries in one call
(zero waits / shrinks, coarse callers); `safeZoneCircle(tick)` interpolates, `safeZoneTarget` is the announced
circle, `safeZoneTicksLeft` drives HUD timers, `safeZoneDamage(tick)` is the hit for an outside actor this tick.

**Bombardment and supply drops.** `stepBombardment` warns `warningTicks` ahead, picks the area uniformly inside the
current safe circle, then emits volleys of `Shell` circles with damage until `duration` ends; repeats every
`interval` up to `maxStrikes`. `stepSupplyDrops` announces crates at seeded points inside a circle (usually the
announced target, minus `edgeMargin`) every `interval`, lands them after `fall` ticks; `supplyDropPosition` gives
the descent for views and hit tests.

**Air insertion.** `planInsertionFlight` draws a heading over the full turn and a crossing point in the
`crossRadius` disc around the bounds centre; the path starts and ends `margin` beyond the bounds at `altitude`.
`stepSkydiver` moves one actor: Aboard follows the carrier, jumps when the door is open (`doorOpen` ticks after
take-off) or is ejected at the end; Freefall approaches `fallSpeed` (or `diveFallSpeed` while diving) and steers
toward `move * glideSpeed`; the chute opens on request above `minDeployHeight` (after `chuteDelay`) or by itself at
`autoDeployHeight` above the reported ground; Parachute glides at `chuteSpeed` / `chuteFallSpeed`; Landed clamps to
the ground. Units are metres per tick.

**Standings.** Competitors join teams before `startLastStandingStandings`. `reportDown` knocks a victim while a teammate
stands (with `knockdowns`), otherwise it is out; a knocked victim reported again is out. When no member of a team
stands, its knocked members are finished (credited to their knocker with `finishKnocked`), the team takes placement
`teams still in + 1`, earlier same-tick outs share the better place, and at one team left the match finishes with a
winner. `reportOutTogether` settles several outs at once: if the last teams all go out there it is a draw
(`winner = -1`). `reportRevive`, `reportDamage` (enemy damage only) and `lastStandingRanking` complete the table; every
call returns kill-feed events (Knocked, Eliminated, Revived, TeamOut, Winner, Draw).

**Lobby.** `stepLastStandingLobby` starts a countdown when `fillPlayers` joined or `maxWait` passed with `minPlayers`,
cancels it when the count drops below `minPlayers`, and reports `botFill` seats on Started.

**State and checks.** Record kinds 120..126 (120 SafeZoneState, 121 BombardmentState, 122 SupplyDropState,
123 InsertionFlight, 124 SkydiverState, 125 LastStandingStandings, 126 LastStandingLobbyState); `hashLastStanding` folds canonical bytes
into checksums; bind `lastStandingDataHash` of the JSON. `tests/libraries/last_standing_tests.cpp` (`library_last_standing`) covers
nesting and interpolation of circles, multi-stage steps, damage intervals, authored and concentric centres,
bombardment and drop schedules, flight geometry, jump / dive / manual and automatic chutes / forced eject / landing,
knock / revive / wipe / credit / tie / draw, lobby countdown and cancel, JSON errors, save/load of every state and
golden hashes of the seeded circle and flight path (identical with the portable 64-bit multiply and on gcc / clang).

**Not covered.** HUD, minimap and models; loot tables (spawn through the loot / inventory owner); zone-aware bot
behaviour; vehicles; replication (the owner's snapshots carry the circles and phases).

<!-- policy-packages:start -->

## Policy packages added 2026-11-22

Header-only deterministic policies registered by `tools/skills/policy_packages.py`; each has a skill and the tests in `tests/libraries/policy_mechanics_tests.cpp`. Status per capability area: `docs/capability-status.json`.

### Third-person follow camera (follow-camera 0.1.0, P2)

`libraries/include/aiverselib/gameplay/ThirdPersonCamera.h`, target `AIVERSE::lib_follow_camera`, skill `skills/gameplay/aiverse-follow-camera/SKILL.md`.

Third-person camera boom: orbit, shoulder offset and swap, obstacle avoidance by owner sphere sweep, recenter behind the target, profile stack with blends.

- Presentation only (float). Never feed camera values into the simulation.
- Each frame: `updateBoom(state, baseProfile, stack, input, sweep, pose)`; `sweep(origin, dir, maxDistance, radius)` returns the first hit distance (ignore the followed body).
- The boom pulls in at once when blocked and eases back out (`pullInResponse` / `pushOutResponse`).
- Push temporary profiles (aim, vehicle, cinematic) with `pushProfile(stack, state, base, id, profile)` and pop them by id; changes blend over `stack.blendSeconds`.
- Use `pose.eye`, `pose.lookAt`, `pose.fov` for the host camera.

Limits: LENS (engine/render/CameraBehavior.h, docs/camera-behaviors.md) owns view cameras: register this boom as a LENS body (`shoulder`) and an ECS rig mode before using it in a game - not done yet. No collision with moving bodies unless the sweep reports them.

### Off-mesh navigation links and cover generation (nav-links 0.1.0, F2)

`libraries/include/aiverselib/bots/NavLinks.h`, target `AIVERSE::lib_nav_links`, skill `skills/ai/aiverse-nav-links/SKILL.md`.

Off-mesh navigation links (jump, drop, ladder, climb, door, teleport) planned together with any walking mesh, link traversal over ticks, cover spot generation from boxes.

- Describe links as data (`NavLink`: from, to, kind, cost, bidirectional, traverseTicks, arcHeight, enabled).
- `planWithLinks(links, start, goal, meshCost)` - `meshCost(a, b)` returns the walking distance on your mesh (bots/NavMesh.h, engine/nav) or nullopt; the result is a list of Walk/Link legs.
- Drive a link with `beginLink` + `stepLinkTraversal(links, traversal, tick, doorOpen)`; doors make the agent wait until open.
- `generateCover(boxes, config, standable)` returns cover spots (half/full by box height) around box obstacles; map them to `bots::CoverCandidate` for RangedBot.
- Persist LinkTraversal with mechanics::save/load (kind 201).

Limits: Links are not extracted from geometry automatically; the planner calls meshCost for node pairs (fine for hundreds of links).

### Volumetric 3D navigation (volume-nav 0.1.0, R5)

`libraries/include/aiverselib/bots/VolumeNav.h`, target `AIVERSE::lib_volume_nav`, skill `skills/ai/aiverse-volume-nav/SKILL.md`.

3D navigation for flyers, ships and swimmers: occupancy grid from boxes, deterministic 26-neighbour A* with smoothing, flock avoidance and 3D formation slots.

- Build a grid with `buildVolumeGrid(area, cellSize, agentRadius, obstacleBoxes)`; rebuild when obstacles change.
- `findVolumePath(grid, start, goal, maxExpanded)` (NAV `engine/nav/VolumeNavigation.h`, re-exported here; optional off-mesh links) returns smoothed waypoints; `partial` when the expansion budget ran out.
- `flockSteer(config, self, neighbours, goal, obstaclePush)` gives a bounded acceleration for fleets and swarms (NAV `engine/nav/Flocking.h`, re-exported here).
- `formationSlot3D(leader, yaw, pitch, offset)` rotates formation offsets in 3D for ships and aircraft (NAV `engine/nav/Formations.h`, re-exported here).

Limits: Dense grid (up to 4M cells); no hierarchical or streamed volumes yet.

### Destructible structures (structure-destruction 0.1.0, F3)

`engine/mechanics/StructureDestruction.h`, target `AIVERSE::lib_structure_destruction`, skill `skills/gameplay/aiverse-structure-destruction/SKILL.md`.

Destructible structures of box pieces: area damage, fracture into fragments, support graph collapse, authoritative debris and dirty regions for collision/navmesh/visibility.

- Add pieces with `addPiece` (anchored pieces hold the structure; optional fracture grid and threshold).
- Every tick: `stepStructure(config, state, tick, dt, damage)`. Apply `report.removed` / `report.added` to collision, rebuild navmesh and visibility inside `report.dirty`.
- Debris bodies are authoritative (gravity, bounce, rest, lifetime): replicate `report.spawned` or the whole state; Box3D may add visual detail only.
- Use with PHYSIS fracture events (engine/physis/PhysisFractureOutbox.h) and physical-interactions breakables for single objects.
- Persist with mechanics::save/load (kind 202).

Limits: Box pieces only (no arbitrary mesh slicing); support is connectivity, not stress analysis; no soft bodies.

### Portals and time rewind (portals-rewind 0.4.0, Q4)

`libraries/include/aiverselib/mechanics/PortalsRewind.h`, target `AIVERSE::lib_portals_rewind`, skill `skills/gameplay/aiverse-portals-rewind/SKILL.md`.

Linked portals with FOLD traversal, bounded rewind, CHRONOS command playback and PALIMPSEST structural history.

- Portals: define pairs (`Portal`: center, normal, up, half size, link). Each tick call `crossPortals(portals, cooldowns, tick, previous, bodies)` after movement and apply the crossings.
- FOLD: include `<aiverselib/mechanics/portals-rewind/Fold.h>`. Call `mapFoldPoint(portals, id, local)` with metre coordinates (right, up, zero). Use the returned surface ID, local and world points. Reject an empty result.
- Use reciprocal open surfaces with equal apertures, half extents 0.01 to 1000 m, orthonormal frames and speed scale 1. Both directions must match the portal transforms to within 1 mm per axis. For an admitted crossing use `foldRay`, `foldBody` or `foldProjectile`. Resolve the nearest surface before each call and trace the returned remainder. Retain one `FoldBudget` per object or ray for the entire tick. Stop after eight crossings or a refusal. The host owns collisions, region availability and movement authorization.
- Rendering recursion: apply `portalTransformPoint/Direction` to the camera once per depth level.
- Rewind: `recordRewind(config, history, tick, snapshotBytes)` every tick (use mechanics::save output or a world snapshot); `rewindTo(history, tick)` returns the snapshot to restore and spends energy.
- PALIMPSEST: include <aiverselib/mechanics/portals-rewind/Palimpsest.h>. Attach PalimpsestHistory{owner, pieceId, windowTicks} to one live entity with StructureState. Use stable piece IDs and 1 to 3600 ticks.
- After damage call history.record(world, owner, tick). The first sample requires a live piece. Query history.at(world, owner, pieceId, tick) for an exact observation. An absent piece differs from an unavailable tick. Neither call changes the structural owner or world clock. Persist with mechanics::save/load (kind 177).
- This is gameplay rewind; engine/actor rewind history stays lag compensation.
- Persist PortalCooldowns (kind 203); RewindHistory (kind 204) only for small histories (save limit 1 MB).

Limits: CHRONOS proposes one action per tick for host validation (kind 176). No portal-in-portal physics for bodies larger than the opening; PALIMPSEST: call `checkPalimpsestRestore(world, owner, tick, original, config, collision, authorize)` with a trusted template and the live collision adapter. The read-only inventory callback checks the current debris ID. Invalid or ambiguous debris, missing support and occupied volume reject the whole proposal. Repeat checks at commit. World mutation remains with the host.

Use `<aiverselib/mechanics/portals-rewind/Chronos.h>` and the same target
(`aiverse_native_use_libraries(target portals-rewind)`). Record approved single-actor
commands only, one per tick or an explicit idle. Exclude opaque arguments, grants,
spawn actions, system commands and all output from doubles at the host boundary.
Use a real simulation tick rate of 1..120. Clips retain at most 30 seconds.

```cpp
namespace m = aiverse::lib::mechanics;
// source and actor are distinct live handles. accepted belongs to source.
auto& recording = world.add<m::ChronosClip>(source);
recording.source = source;
recording.player = accepted.player;
recording.firstTick = accepted.tick;
recording.tickRate = 20;
if (!m::recordChronos(recording, world, accepted.tick, &accepted)) return;
auto copy = recording;
if (!m::startChronos(copy, world, actor, playbackTick)) return;
auto& clip = world.add<m::ChronosClip>(actor, std::move(copy));
auto result = m::stepChronos(clip, world, playbackTick);
```

Record consecutive ticks using nullptr during pauses. Start after capture ends.
Call stepChronos on consecutive ticks until cursor reaches frames.size().
Rejected leaves the cursor unchanged. Idle and StaleTarget consume one slot.
Proposed carries a fresh command with seq zero. The authoritative host rechecks
ownership, allowed type and payload, resources and current geometry, then
assigns sequence and dispatches once. Self targets follow the double.
The policy never submits external input. Persist and hash the ECS row through
save/load and policyHash (kind 176, same numeric mode). See
`tests/libraries/chronos_tests.cpp` and CTest library_chronos.
For scheduled ECS playback include `<aiverselib/mechanics/portals-rewind/ChronosEcs.h>`.
During setup register `addChronosPlayback(sim, dispatch, actionAccess)` before
movement and `addChronosCleanup(sim, release, releaseAccess)` after all consumers.
Both callbacks take Simulation& followed by const Command& or Entity respectively.
Declare their World dependencies. Dispatch runs the ordinary checked gameplay
action directly, with no external input submission. Keep clip changes and
structural changes out of both callbacks. Release held items before removal.

Include `chronosCommandAccess()` alongside command owner access. At a trusted
barrier use `beginChronosRecording(sim, source, player)`. Call
`captureChronosAction(sim, accepted)` after successful live actions only.
The first eligible receipt per tick wins. Playback fills idle slots.
Call `spawnChronosDouble(sim, source, player, limit)` at a structural barrier,
check the returned handle and install only permitted host components. Use one
trusted limit of 1..8 per source. A copy starts after the last recorded tick.
The ECS clip uses the native schema chronos.clip v1. The host must persist
actor and device state too. See `tests/libraries/chronos_ecs_tests.cpp`.
Player commands run first. Competing doubles then dispatch in ascending packed
entity order. Let the existing action owner accept or refuse each request.
At an authorized command boundary use `cancelChronosDouble(sim, source, actor, player)`
instead of destroying the actor directly. Cleanup releases held devices
before removal. See `tests/libraries/chronos_vault.inc` for stepMotion and
a two-lever vault. Network replication and authoring are pending.

### Item affixes, sockets and reactions (item-affixes 0.1.0, A2)

`libraries/include/aiverselib/mechanics/ItemAffixes.h`, target `AIVERSE::lib_item_affixes`, skill `skills/gameplay/aiverse-item-affixes/SKILL.md`.

Seeded item generation with prefix/suffix affix pools, tiers, groups and item level, crafting rerolls, coloured sockets and gems, elemental auras and reactions, item migration.

- Data: `AffixData` (affixes, item bases with socket colours and implicit stats, gems, version).
- `rollItem(data, id, base, itemLevel, prefixes, suffixes, seed)` is deterministic; crafting: `addAffix`, `removeAffix`, `rerollAffix`, `rerollValues` with their own seeds.
- `socketGem` / `unsocketGem`; `itemStats` sums values per stat id for attribute-modifiers.
- Reactions: `applyElements(reactionData, auras, tick, hits)` keeps auras per target and emits reactions with damage multipliers.
- Content updates: `migrateItem(data, item, migration)` renames, removes and rescales affixes.
- Persist ItemInstance (kind 205) and AuraState (kind 206).

Limits: No UI; affix text and balance are content.

### Quest journal (quest-journal 0.1.0, A4)

`libraries/include/aiverselib/mechanics/QuestJournal.h`, target `AIVERSE::lib_quest_journal`, skill `skills/gameplay/aiverse-quest-journal/SKILL.md`.

Quests as data: stages, counted and optional objectives, branches, prerequisites, time limits, abandon/fail/repeat, tracked quest, bounded journal and versioned migration.

- Define `QuestDefs` (stages with objectives listening to event keys, branches, nextStage, time limits).
- Each tick `stepQuests(defs, log, tick, commands, events)`; events are (key, amount) facts from the game (kills, items, places, dialogue).
- Commands: Start, Abandon, Fail, Choose (branch), Track. The returned entries are new journal lines for the UI; `log.journal` keeps the last 512.
- After loading a save with newer definitions call `migrateQuests(defs, log, tick)`.
- Persist QuestLog (kind 207). Combine with narrative-graphs for dialogue and objectives for markers.

Limits: No quest UI widgets yet; journal text is content.

### Wounds and diseases (wounds-disease 0.1.0, S1)

`engine/mechanics/WoundsDisease.h`, target `AIVERSE::lib_wounds_disease`, skill `skills/gameplay/aiverse-wounds-disease/SKILL.md`.

Wounds by type and body part with bleeding, pain, healing, infection and treatments; diseases with incubation, symptoms, contagion, cures and immunity.

- Data: `HealthData` (wound types, diseases, seed).
- Each tick `stepHealth(data, state, tick, newWounds, treatments, contacts)`; contacts are pairs of bodies close enough to infect this tick.
- Outputs per body: blood, pain, penalty (0..1000), bleeding and death; feed them into Survival.h and movement/work speed.
- Rolls are hashed from (seed, tick, body, id): results do not depend on processing order.
- Persist HealthState (kind 208).

Limits: No per-limb loss of function; medical UI is not included.

### Herds and taming (herds-taming 0.1.0, S2)

`libraries/include/aiverselib/mechanics/HerdsTaming.h`, target `AIVERSE::lib_herds_taming`, skill `skills/gameplay/aiverse-herds-taming/SKILL.md`.

Herds with leader, cohesion, spreading panic and succession, off-screen aggregate herds, and taming by trust with follow/stay/guard orders.

- `addHerd(state, herd)` with member ids; each tick pass `MemberFact` for on-screen members and the ids of off-screen herds.
- `stepHerds(config, tamingDefs, state, tick, facts, commands, offscreen)` returns desired directions/speeds; steer bodies with navmesh or flow fields.
- Taming commands: Feed (preferred food gives more trust), Scare, Order. `tamedOwner(state, animal)` returns the owner.
- Off-screen herds move their home and change size by daily birth/death rates.
- Persist HerdState (kind 209). Single-animal decisions stay in EcologyAnimals.h.

Limits: No breeding of tamed animals or saddles/riding.

### Colonist relations (colonist-relations 0.1.0, C1)

`libraries/include/aiverselib/mechanics/ColonistRelations.h`, target `AIVERSE::lib_colonist_relations`, skill `skills/gameplay/aiverse-colonist-relations/SKILL.md`.

Colonist families, memories with decay and stacking, opinions, friendships and rivalries with hysteresis, partnerships, item ownership and social mood.

- Each tick `stepSocial(config, memoryDefs, state, tick, commands)`; commands add colonists, family links, memories, proposals, claims and item use.
- `opinion(config, defs, state, a, b)` and `moodOf(config, defs, state, a)` feed the colony mood and job choices.
- Using an item owned by another colonist emits ItemUsedByOther and the configured memory for the owner.
- Persist SocialState (kind 210).

Limits: Births and ageing belong to the owner; no conversation generator.

### Pipes with pressure and heat (utility-networks 0.1.0, C2)

`libraries/include/aiverselib/mechanics/UtilityNetworks.h`, target `AIVERSE::lib_utility_networks`, skill `skills/gameplay/aiverse-utility-networks/SKILL.md`.

Pressure-driven pipe networks with sources, sinks, tanks, pumps and valves, and heat exchange between rooms with doors, outdoor boundary and thermostats.

- Fluid: `FluidNetwork` (nodes, pipes); each tick `stepFluid(network, state, tick)`; valves in `state.valves`; report has flow per pipe, delivered/shortfall per sink, spill.
- Heat: `HeatNetwork` (rooms, links, devices); each tick `stepHeat(network, state, tick, outdoorMilliDegrees)`; doors in `state.doorOpen`, devices in `state.deviceOn`.
- Electricity stays in ColonyPower.h; item transport in production-networks.
- Persist FluidState (kind 211) and HeatState (kind 212).

Limits: Pressure is a relaxed approximation, not a hydraulic solver; no gas mixing.

### Railways and block signals (railways 0.1.0, C2)

`engine/mechanics/Railways.h`, target `AIVERSE::lib_railways`, skill `skills/gameplay/aiverse-railways/SKILL.md`.

Trains on a track graph with block signalling, acceleration and braking, looping routes and station stops with dwell times.

- Segments carry length, speed limit, block and station. `placeTrains(network, trains)` reserves starting blocks.
- Each tick `stepRail(network, trains, state, tick, dt)`; trains enter the next block only when it is free (lowest id first), brake in time and wait at the signal.
- Arrived/Departed events at stations are where the owner loads and unloads cargo.
- Persist RailState (kind 213).

Limits: No junction pathfinding (routes are explicit), no chain signals, no train length.

### City economy and politics (city-policy 0.1.0, C3)

`libraries/include/aiverselib/mechanics/CityPolicy.h`, target `AIVERSE::lib_city_policy`, skill `skills/gameplay/aiverse-city-policy/SKILL.md`.

City economy and politics: zoned lots that grow by demand, residents and jobs, taxes, service coverage, budget with loans, policies, faction approval and elections.

- Zone lots with commands (`CityCommand::Zone` with a position); each tick `stepCity(config, data, state, tick, commands)`.
- Demand per zone comes from jobs, workers and taxes; lots grow or shrink one level per review day; services cover residents within their radius.
- Daily budget: taxes in, service and policy upkeep and loan interest out; `bankrupt` when the balance stays negative with a loan.
- Factions rate service coverage, taxes and policies; elections every `electionDays` return the winner.
- Persist CityState (kind 214). Traffic stays in city-traffic, transit in transit-schedules.

Limits: Aggregated lots (no individual citizens); land value is data the owner sets.

### Transit schedules (transit-schedules 0.1.0, C4)

`libraries/include/aiverselib/mechanics/TransitSchedules.h`, target `AIVERSE::lib_transit_schedules`, skill `skills/gameplay/aiverse-transit-schedules/SKILL.md`.

Public transport and freight lines with timetables, earliest-arrival route planning with transfers, boarding by capacity and stop congestion diagnostics.

- Lines: stops, travel ticks, first departure, headway, capacity. `planTransit(network, from, to, time)` returns legs with transfers.
- Each tick `stepTransit(network, demand, state, tick)`: groups spawn at their origin, board in FIFO order up to capacity, transfer and arrive.
- The report lists waiting units and the oldest wait per stop and the peak load of each line: use it for congestion overlays.
- Persist TransitState (kind 215).

Limits: Vehicles are timetable entities (the owner moves bodies along roads/rails); no fares.

### Multi-level tactics boards (tactics-levels 0.1.0, T2)

`libraries/include/aiverselib/mechanics/TacticsLevels.h`, target `AIVERSE::lib_tactics_levels`, skill `skills/gameplay/aiverse-tactics-levels/SKILL.md`.

Multi-storey tactical boards: stacked tactics-grid levels with stairs and ladders, movement across levels, sight through open floors, height advantage and undoable move plans.

- Build a `LevelBoard` (levels of the same size, floor slabs per level, connectors).
- `levelReachable` / `levelPath` for movement, `levelCanSee` and `levelPreviewShot` for line of fire with height bonus.
- Plans: `planStep`, `planUndo`, `planCancel`, `planCommit` keep previews and the final order consistent.
- Persist TacticsPlan (kind 216). Square/hex boards, cover and WeGo stay in tactics-grid.

Limits: Destructible floors are left to structure-destruction plus a board rebuild.

### Diplomacy and strategy AI (diplomacy 0.1.0, T3)

`libraries/include/aiverselib/mechanics/Diplomacy.h`, target `AIVERSE::lib_diplomacy`, skill `skills/gameplay/aiverse-diplomacy/SKILL.md`.

Relations from decaying modifiers, treaties with truce and break penalties, defensive alliances that join wars, deal evaluation and a strategy advisor for AI factions.

- Each turn `stepDiplomacy(config, state, turn, commands, facts, values)`; commands add factions, modifiers, proposals, breaks and war declarations.
- AI factions accept a deal when `dealUtility` >= 0 (relation, power, threats, value of items).
- `adviseStrategy(state, config, facts, faction)` gives a stance and proposals for the AI turn.
- Persist DiplomacyState (kind 217).

Limits: No espionage or vassal tribute flows; the economic value of items comes from the owner.

### Turn search bots (turn-search 0.1.0, T4)

`libraries/include/aiverselib/bots/TurnSearch.h`, target `AIVERSE::lib_turn_search`, skill `skills/ai/aiverse-turn-search/SKILL.md`.

Generic game-tree search for any turn rules: iterative-deepening alpha-beta with a node budget and seeded MCTS, both explaining the chosen move.

- Write a rules adapter with actions, apply, side, terminal and evaluate (see the header).
- `alphaBeta(rules, state, maxDepth, nodeBudget)` or `mcts(rules, state, playouts, seed)`.
- `result.why` holds the score of every root action and the principal variation for move explanations.

Limits: Two-sided games; hidden information needs determinization by the owner (see card-games CardBot).

### Hero match (draft, shop, credit) (hero-match 0.1.0, M1)

`libraries/include/aiverselib/mechanics/HeroMatch.h`, target `AIVERSE::lib_hero_match`, skill `skills/gameplay/aiverse-hero-match/SKILL.md`.

Hero match rules: pick/ban draft with timeouts, in-match shop with recipes, sell-back and courier delivery, recall channel, last hits, denies, assists, bounties and respawn timers.

- Draft: `DraftRules` turns, `stepDraft(rules, state, tick, actions)`; timeouts pick or ban the lowest free hero.
- Match: `stepHeroMatch(config, state, tick, commands)` with Buy, Sell, Recall, Damage, UnitKilled and HeroKilled commands.
- Recipes consume owned components; courier deliveries arrive after `courierTicks`.
- Persist DraftState (kind 218) and HeroMatchState (kind 219).

Limits: Lanes, creeps and towers are ordinary units of the host; no MMR here (see meta-matchmaking).

### Boats, ships and aircraft (watercraft 0.1.0, V2)

`libraries/include/aiverselib/mechanics/Watercraft.h`, target `AIVERSE::lib_watercraft`, skill `skills/gameplay/aiverse-watercraft/SKILL.md`.

Boats and ships from assembled hull blocks with point buoyancy, water drag, thrust and rudder, capsize and sinking, plus an aircraft model with lift, drag, stall and control surfaces.

- `assembleHull(blocks)` builds mass, centre of mass and buoyancy points; reassemble after a block is destroyed.
- Each tick `stepBoat(config, hull, state, input, tick, dt, water)`; `water(point)` returns the NEREID surface height and current.
- `stepAircraft(config, state, input, tick, dt, wind)` for planes; arcade aircraft stay in vehicle-controllers.
- Seats and passengers use VehicleSeats.h; persist BoatState (kind 220) and AircraftState (kind 221).

Limits: Simplified rigid model (no wave slamming, no propeller wash); multi-seat network play is not verified here.

### Secret state and commit/reveal (secret-state 0.2.0, K2)

`libraries/include/aiverselib/mechanics/SecretState.h`, target `AIVERSE::lib_secret_state`, skill `skills/network/aiverse-secret-state/SKILL.md`.

Hidden information for authoritative servers: zones with visibility rules, per-seat opaque handles re-keyed on shuffle, reveal events, SHA-256 zone commitments, per-seat delta transport and reconnect snapshots over engine/net, and FNV or SHA-256 commit/reveal rounds.

- Server: `addZone`, `placeObject` (collect RevealEvents), `shuffleZone`; each seat only ever receives `projectForSeat(state, seat)`.
- Clients refer to hidden objects by handle; the server maps them with `resolveHandle`.
- Transport: `SecretSeatSender::packet(state, seat)` encodes that seat's view as an engine/net snapshot-delta packet (send it over `Conn::sendLatest`); the client decodes with `SecretSeatReceiver::receive` and acks the sequence, the server calls `acknowledge(seat, sequence)`.
- Reconnect: server `reconnect(seat)` and client `reconnect()`; the next packet is the full `snapshotForSeat`. Projections never modify SecretState, so RNG input, deck order and version stay unchanged.
- Hidden zones carry a SHA-256 `commitment` in each seat view. Keep the `revealZone(state, zone)` opening (e.g. right after a shuffle) and publish it at match end; clients check it with `verifyZoneReveal`.
- Simultaneous decisions: `CommitRound` (FNV, trusted server) or `SecureCommitRound` (SHA-256 bound to round id and seat, 32-byte client salt from engine/net `secureRandom`) with `submitCommit`, `submitReveal`, `resolveRound`.
- Persist SecretState (kind 222, server only; set `secret` from a cryptographic source), CommitRound (kind 223) and SecureCommitRound (kind 224).

Limits: Connection encryption belongs to engine/net (SecureUdp); the default FNV CommitRound and the 64-bit handle key are not cryptographic, use SecureCommitRound and zone commitments when the server is not trusted.

### Lip-sync from audio or text (lip-sync 0.1.0, A3)

`libraries/include/aiverselib/animation/LipSync.h`, target `AIVERSE::lib_lip_sync`, skill `skills/visuals/aiverse-lip-sync/SKILL.md`.

Lip-sync viseme tracks from recorded speech (loudness, zero crossings, band energy, closed-lip gaps) or from text, with attack/release smoothing and sampling for the face rig.

- Audio: `analyseSpeech(pcm, sampleRate)`; text: `visemesFromText(line, seconds)`.
- Each frame `sampleVisemes(keys, time)` returns weights; drive VIVID `Face::setViseme(static_cast<vivid::Viseme>(i), weight)`.
- Presentation only; keep the keys with the dialogue line asset.

Limits: Energy/spectral heuristics, not a phoneme recogniser; Latin text only.

### Touch controls and accessibility (touch-accessibility 0.1.0, U1)

`libraries/include/aiverselib/gameplay/TouchAccessibility.h`, target `AIVERSE::lib_touch_accessibility`, skill `skills/ui/aiverse-touch-accessibility/SKILL.md`.

Touch controls (fixed and floating sticks, hold/toggle buttons, tap, double tap, long press, swipe, pinch, rotate, pan) and accessibility settings (colour vision, scales, subtitles, reduced motion, remapping with conflicts).

- Touch: define a `Layout`; each frame `updateTouch(layout, state, touches, dt)` gives stick vectors, button states and gestures; map them to InputFlow actions.
- Accessibility: keep a `Settings` per player; `validate` names the first bad field; `bindingConflicts` and `rebind` for remapping.
- `compensate(colorVision, rgb)` for UI/palette colours, `shakeScale` / `flashScale` for camera shake and flashes.

Limits: No on-screen widgets (draw them with the UI layer); colour compensation is per colour, not a post-process pass.

<!-- policy-packages:end -->

## Anatomy damage (anatomy-damage 0.1.0)

Headers under `libraries/include/aiverselib/mechanics/anatomy/` (`Anatomy.h` umbrella, `AnatomyTypes.h`, `AnatomyBuilder.h`, `AnatomyGeometry.h`, `AnatomySpatialIndex.h`, `AnatomyContext.h`, `AnatomyPasses.h`, `AnatomyRepair.h`, `AnatomyPipeline.h`, `AnatomyWoundAndSupport.h`, `AnatomyData.h`, `AnatomyPersistence.h`, `AnatomyWoundsBridge.h`, optional `AnatomyEcs.h`). Target: `AIVERSE::lib_anatomy_damage` (depends on `combat-actions`, `wounds-disease`, `aiverse_engine`). Skill: `skills/gameplay/aiverse-anatomy-damage/SKILL.md`. Companion presentation/geometry-slicing package: `AIVERSE::lib_mesh_fracture` (`engine/geometry/fracture/MeshFracture.h`, skill `skills/core/aiverse-mesh-fracture/SKILL.md`, zero `engine/render` dependency, backed by SPATIUM).

- **Model:** arbitrary rooted zone tree (`<= 64` zones, `<= 8` ordered layers per zone), damage-type multipliers and `passThroughMilli` across `Slash`/`Blunt`/`Pierce`/`Ballistic`/`Explosive`/`Thermal`/`Acid`/`Custom0..3`. Supports single-layer zonal presets (`examples/libraries/mechanics/anatomy/humanoid_sof.json`), multi-layer tissue presets (`humanoid_flesh.json`), repairable modular vehicles (`combat_mech.json`), and multi-legged creatures (`spider_arachnid.json`).
- **Outcomes:** `AnatomyFractureEvent` (`result.fractures`) on structural threshold, clean zone severing (`AnatomyZoneState::detached`) with perpendicular `Slash` angle bonus and cascading child subtree detachment (`AnatomyStumpCapEvent` in `result.stumpCaps` + `AnatomySeveredFragmentEvent` in `result.severedFragments` carrying deterministic `cutOrigin`/`cutNormal`/`fractureSeed`/`fractureStyle`/`capSurfaceTag` cues for `AIVERSE::lib_mesh_fracture`), overkill gibbing (`AnatomyZoneState::gibbed` + `isGib = true` fragments) with PCG32 scatter impulses, FIFO fragment budget retirement (`AnatomyFragmentRetiredEvent` in `result.retiredFragments`), persistent local entry/exit wounds (`maxPersistentWounds`), and morphology-agnostic support/capability telemetry (`slotsMilli`, `crawling`, `knockedDown`, `disarmedSlots`, `staggered`, `fatal`, `AnatomySupportReport`).
- **Geometry and bridges:** `AnatomyHitResolver` reuses `CombatShape` (`engine/mechanics/CombatActions.h`) with optional 6-DOF `AnatomyOrientedBoxBasis` for ray through-penetration (skipping detached zones) and radial blasts, accelerated optionally by `AnatomyZoneSpatialIndex` (per-tick derived SPATIUM `Bvh<3, uint64_t>`); `AnatomyWoundsBridge` maps events to `NewWound` for `engine/mechanics/WoundsDisease.h`; `AnatomyRepairService` supports `HealLayer`, `RepairArmor` and `ReattachZone` (gated by `regrowable`).
- **Persistence and ECS:** `saveAnatomy`/`loadAnatomy`/`anatomyHash` reserve record kinds `136..143` (v1 preserved when `maxPersistentWounds == 0`, v2 for persistent wounds). `AnatomyEcsSystem` registers persistent v1 `"anatomy.body"` and `"anatomy.queue"` for save v10 and COW rollback.
- **Verification:** `library_mesh_fracture`, `library_anatomy_damage`, `library_anatomy_example`, `ecs_cross_genre_anatomy_test`, and `aiverse_animation_tests` pass on Windows MSVC x64 (including `-DAIVERSE_FORCE_PORTABLE_MUL=1` golden hash parity). GCC/Clang/ASan/UBSan and Mac quick gate remain pending.
