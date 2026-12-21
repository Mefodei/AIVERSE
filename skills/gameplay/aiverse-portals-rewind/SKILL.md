---
name: aiverse-portals-rewind
description: Linked portals with FOLD traversal, bounded rewind, CHRONOS command playback and PALIMPSEST structural history.
---

# Portals and time rewind

Header: `<aiverselib/mechanics/PortalsRewind.h>`. Library catalog id `portals-rewind`, CMake target `AIVERSE::lib_portals_rewind`.
Capability area Q4 in `docs/capability-status.json`. Tests: `tests/libraries/policy_mechanics_tests.cpp`.

Deterministic policy: Fixed/integer math, ascending ids, strictly increasing ticks; repeated or invalid input returns nullopt and leaves state untouched. Works in any project: the owner reports facts and applies outputs.

## Use

1. Portals: define pairs (`Portal`: center, normal, up, half size, link). Each tick call `crossPortals(portals, cooldowns, tick, previous, bodies)` after movement and apply the crossings.
2. FOLD: include `<aiverselib/mechanics/portals-rewind/Fold.h>`. Call `mapFoldPoint(portals, id, local)` with metre coordinates (right, up, zero). Use the returned surface ID, local and world points. Reject an empty result.
3. Use reciprocal open surfaces with equal apertures, half extents 0.01 to 1000 m, orthonormal frames and speed scale 1. Both directions must match the portal transforms to within 1 mm per axis. For an admitted crossing use `foldRay`, `foldBody` or `foldProjectile`. Resolve the nearest surface before each call and trace the returned remainder. Retain one `FoldBudget` per object or ray for the entire tick. Stop after eight crossings or a refusal. The host owns collisions, region availability and movement authorization.
4. Rendering recursion: apply `portalTransformPoint/Direction` to the camera once per depth level.
5. Rewind: `recordRewind(config, history, tick, snapshotBytes)` every tick (use mechanics::save output or a world snapshot); `rewindTo(history, tick)` returns the snapshot to restore and spends energy.
6. PALIMPSEST: include <aiverselib/mechanics/portals-rewind/Palimpsest.h>. Attach PalimpsestHistory{owner, pieceId, windowTicks} to one live entity with StructureState. Use stable piece IDs and 1 to 3600 ticks.
7. After damage call history.record(world, owner, tick). The first sample requires a live piece. Query history.at(world, owner, pieceId, tick) for an exact observation. An absent piece differs from an unavailable tick. Neither call changes the structural owner or world clock. Persist with mechanics::save/load (kind 177).
8. This is gameplay rewind; engine/actor rewind history stays lag compensation.
9. Persist PortalCooldowns (kind 203); RewindHistory (kind 204) only for small histories (save limit 1 MB).

## Limits

CHRONOS proposes one action per tick for host validation (kind 176). No portal-in-portal physics for bodies larger than the opening; PALIMPSEST: call `checkPalimpsestRestore(world, owner, tick, original, config, collision, authorize)` with a trusted template and the live collision adapter. The read-only inventory callback checks the current debris ID. Invalid or ambiguous debris, missing support and occupied volume reject the whole proposal. Repeat checks at commit. World mutation remains with the host.

## Example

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
a two-lever vault.

## Host commands

- For delayed spawns, add a persistent `ChronosAdmission` component to
  the recording owner and declare its command write. Submit a
  `chronosSpawnRequest` with the original tick and the next serial.
  Invoke `confirmChronosSpawn` from the live handler with the current
  seat authorization and a trusted copy limit. A rejected request leaves
  the serial available. Keep the receipt on save and restore.
- A double can replay an already confirmed hit. Retain the original
  world event identity for a retry. The native example in
  `tests/libraries/mechanics520_replay_tests.cpp` uses NEXUS, restores a
  saved double and corrects delayed input through Fixed lockstep.
- For PALIMPSEST, issue a `PalimpsestRequest` using the spatial mutation
  version and claimed debris. Call `confirmPalimpsestRestore` under
  exclusive access with the live collision adapter, trusted template,
  reserved collider and disabled navigation link. Rebuild requests after load.
- For FOLD, call `refreshFoldLink` on seam or residency changes and use
  `visibleFoldPoint` for line of sight. Check `confirmFoldBody` with the
  current revision and resident endpoints before consuming a crossing.
  The host still owns collision queries and travel permissions.
