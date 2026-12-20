---
name: aiverse-replica
description: Build a server-authoritative multiplayer host on AIVERSE replica (engine/net/replica) - schema and quantization design, interest radius / 3D grid / byte budget tuning, input frames with Predictor reconciliation, remote messages, render clock and adaptive delay, testing over loopback and SimNet - and decide between replica, rollback lockstep and the city / FPS hosts.
---

# Replica: server-authoritative objects for many players

This is an existing-engine reference recipe. Runtime library provided by this skill: none; link the engine target
**`aiverse_net_replica`** (depends only on `aiverse_net`). Contract: `engine/net/replica/Replica.h`. Behaviour,
wire format, numbers and limits: `docs/replica.md`. Tests: `tests/replica` (`aiverse_replica_tests`,
`--bench` for the load bench). A complete host: `apps/place` (physics sandbox; schema in
`apps/place/PlaceProtocol.cpp`, server loop in `apps/place/PlaceServer.cpp`, prediction in
`apps/place/PlaceClient.cpp`).

## Typed ECS fields in Place

Use Inspector → Network · Place replication, or use `game_file_read` on
`place/arena.json` and `game_file_write` with the original `expectedText`.
Preserve all unrelated scene data. Group rows by target and remove target/owner before validating each group
with `EcsFields::read`. Each row has key, min, initial, max, read and write.
Use type int, float, bool, string, vec2, vec3 or quat. For named targets
select an optional Transform, LocalTransform or Rotation member binding.
Only bind existing components in the host World. For automatic updates,
call PlaceClient::trackMirror(id, trustedLocalPolicy) once fields arrive.
Read mirrors().entity(id) and mirrors().world() after polling. Reacquire
the handle after ownership changes and register again after visibility
loss or reconnect. Use applyToMirror for one-off updates to a separate
client world. Verify owner transfer, reused IDs and component removal.
Keep writes server-only unless any in-range choice by the owner is safe.
See `docs/multiplayer-wave-one.md` and `tests/editor/replica_fields_mcp.py`.
Verify another observer cannot read personal values, reconnect, then check
the former owner loses access. Run both ends with character.v4 and entity.v4.
For a model or sprite hierarchy use examples/place/prefabs.json with matching
content/network assets on each peer. Choose Prefab on the public bound position,
set clip, loop, speed and fade and save replication. Pass --scene to standalone
clients. Change tracks with server.entities().play. RPC methods target a single
owner-writable field. Drain takeRpc on the client and takeRpc(slot) on the server.
See docs/multiplayer-wave-one.md for Lua registration and owner-only events.
Keep the reliable public delta option identical on both peers.
For an interpolated Place primitive set visual to box or sphere on one
public native position per entity with bounds inside ±1024. Use only public
rotation and scale for presentation. Check two clients and disappearance
after unbind. Collision is independent. See examples/place/arena.json.

Set radius (0 global or 0.1 to 1024 units) and priority (0.1 to 10)
on the public visual position to control an entire named replica. Runtime
changes use server.entities().setInterest(id, radius, priority). Check an
owner and observer across exit and re-entry. Re-register retired mirrors.
For limited RPCs use cooldownTicks (1 to 3600) and burst (1 to 16).
Use callRpc instead of direct requests on those fields. Inspect the reply
and server.stats().rpcRateLimited. See examples/place/prefabs.json.

Use Network / Place replication / Snapshot budget for the scene's optional
network object (snapshotRate, bytesPerSecond, maxSnapshotBytes). Restart the
Place group and inspect Network in Game. Compare changes in per-connection
counters over time. Reliable payload is separate from the snapshot budget.
Use server.replica().peerStats(slot) and setPeerBudget(slot, bytesPerSecond)
on the host thread. Zero restores the configured budget. Verify isolation,
a reconnect, and cleanup when the group stops.

## Replicate selected world state

In Studio use Network · Place replication → World state on named targets only. Choose public FRACTURE member flags, sprite or mesh deformation controls and a TerraWeave plant by species ID and full decimal string key. Read [native world streams](../../../docs/multiplayer-wave-one.md#public-world-state-in-place) for the JSON, 1023-point wire limit, and server fixture. The host must supply live ECS state. Capture on the existing entity, never rerun the authoritative simulation on a client. Use `trackWorldMirror` or a regular native mirror. Verify late join, removal, invalid shapes and ID lifetime with `place_world_streams_late_join_and_clear` and `place_world_stream_validation`.

## Check predicted Place contacts

Set `place.bodyPredictionRadius` (0–25 m) and `place.push.lagCompensationMs` (0–250 ms) under Network physics. Start a new group. Both default to zero. Test with one impaired client and one clean client. Compare `PlaceClient::predictedBodyPose` against the server's settled pose and check `PlaceServer::stats().compensatedBodies`. Use the [network physics guide](../../../docs/multiplayer-wave-one.md#place-network-physics) and the Place tests for predicted contact transfer, expiry and delayed pushes. The server compensates push actions only.

## Predict an owner assignment

Use `prediction:true` only on an owner-writable named ECS row with an owner and no RPC. In Studio select Owner sync → Predict and reconcile. Call `requestValue`, read `fieldValue` and check `predictionStats()`. Validate the confirmed server state after pending commands drain. See [owner prediction](../../../docs/multiplayer-wave-one.md#owner-prediction-for-named-ecs-fields) for the lease, replay and budget rules. Test unequal links with the group profile off and different profiles on clients 1 and 2. Run `ecs_owner_prediction_under_asymmetric_load` to check throttling and adaptive interpolation.

## Check a local Place session under loss

In desktop Studio launch the two-client prefabs example. Open Game → Network after join. Select Poor link, wait for the server to confirm, then verify the group drop counter grows. Switch to Off, let queued traffic drain and check both slots resume snapshot delivery. Reconnect client 2 and verify identity. The group profile covers both clients and directions. Additional client profiles apply independently. Do not write it into scene JSON. For automation run `tests/place/studio_group.py` with the Place executable and scene as arguments. See the [profile table](../../../docs/multiplayer-wave-one.md#live-network-simulation-in-studio).

## Choose the model first

| Need | Use |
|---|---|
| Small PvP, every client simulates deterministic `Fixed` state | lockstep + rollback: `engine/net/server`, `engine/net/Rollback.h`, `skills/network/aiverse-online-battles/SKILL.md` |
| City mirror of a lockstep world | `engine/net/city`, `skills/network/aiverse-city-server/SKILL.md` |
| Directly controlled actors with lag compensation (`engine/actor` host) | `engine/net/authority`, `docs/fps.md` |
| Many players, server-only float simulation (Box3D, Lua), join any time, objects of game-defined classes | **replica** |

Replica never runs game code on clients except the owner's prediction. Do not replicate RTS sim state with it.

## Design the schema

1. Both sides build the same `Schema` (hash checked in the hello; any field change is a protocol change). Keep
   the game's field indices as constants next to the schema and assert them (`schema.field(cls, "name")`).
2. Pick the quantization from what the player can see: positions `Vec3` with a range that covers the world and
   `precision` 0.01 (1 cm), rotations `Quat` with `bits` 10-12 (yaw-only characters: a `Float` angle or a Quat
   of yaw), counters `Int` with a tight `[min, max]` (bits come from the range), flags `Bool`. A change below
   `precision` costs nothing; a range wider than needed costs bits on every create.
3. `interpolate = true` only for fields drawn smoothly (pos, rot). Names, colours, models: `String` /
   `reliable` fields (sent on change over the reliable stream, kept per object generation).
4. Per class: `positionField` (the Vec3 used for interest; -1 = always relevant), `radius`, `priority`
   (players above props), `alwaysRelevant` for game state. Classes ≤ 65535, fields per class ≤ 63.

## Run the server

```cpp
using namespace aiverse::net;            // Bytes, Conn
using namespace aiverse::net::replica;
Server server(schema, opts);                      // opts: ServerOptions (below)
server.onJoin = [&](uint8_t slot) { auto id = server.create(player); server.setOwner(id, slot); };
server.onInput = [&](uint8_t slot, uint32_t seq, const Bytes& in) { /* step that slot's character once */ };
// each tick (tickRate):
server.poll(now);                                 // hellos, acks, inputs in order, messages
/* step the world; server.set(id, field, value) for what changed; server.setViewers(slot, {camera, ...}) */
server.tick();
server.broadcast(now);                            // reliable fields now, snapshots to clients that are due
```

- Attach only authenticated connections (`server.attach(conn)`): the host checks tickets
  (`engine/net/MatchTicket.h`, `engine/net/SecureUdp.h`). A client never names a slot or an object.
- Call `set()` only for real changes and skip sleeping bodies; unchanged objects then cost nothing per client.
  `setViewers` every tick is fine (a viewer moving less than ~4 % of the smallest radius costs no grid pass).
- Hidden information: `setVisibleTo(id, slot, false)`; `resetVisibility` returns to interest.

## Tune interest and budget

- `defaultRadius` / class `radius`: what a player must see; `cellSize` ≈ radius / 2. `interest3d` (default on)
  for towers, multi-floor buildings, space; off keeps x/z columns (same result, more distance tests).
- `bytesPerSecond` per client (default 48000) and `snapshotRate` (20): what does not fit waits and rises by
  accumulated priority × distance; read `ServerStats::starved`. Owned objects go first.
- Measure, do not guess: `aiverse_replica_tests --bench [near|crowded|latency|all|rest|still]` and the stats
  `evaluated / relevant` (work share), `entries`, `creates`, `deltaFields`, `snapshotBytes`.

## Input, prediction, messages

- Client: `sendInput(bytes)` returns the sequence; pack input small (a few bytes per tick). `inputRedundancy`
  5 (default) .. 8 for bad links; server delivers frames in order, at most `maxInputsPerTick` per poll.
- Owner prediction: `Predictor<State, Input>` with the same step function the server runs; on each new
  snapshot (`latestTick()` changed) `reconcile(latest owned state, lastAppliedInput(), diff)`; smooth the
  correction with `engine/net/Smoothing.h`. Predict against static geometry only unless the client has more.
- Remote events: `client.send(channel, payload)` / `server.onMessage` (size- and rate-limited, reliable);
  `server.send(slot or 0, channel, payload)`. Validate every payload on the server; reply with refusals.

## Client rendering

- Draw remote objects from `sample(id, field)` (render time), the owner from the predictor, game state from
  `latest()`. React to `onCreate` / `onDestroy` / `onReliableChange`.
- Render time is a slewed clock (`renderTimeMs()`, `renderTick()`, never backwards). Prefer
  `ClientOptions::adaptiveDelay = true` on mobile links (follows `jitterMs()` and `snapshotLoss()`; 4g ≈ 180 ms)
  and a fixed `interpolationDelayMs` (100) on LAN. Watch `ClientStats::underruns` / `underrunMs`.

## Build and verify

```sh
cmake -S . -B build/.temp/replica -G Ninja -DCMAKE_BUILD_TYPE=Release   # Mac: + -DCMAKE_OSX_ARCHITECTURES=arm64
cmake --build build/.temp/replica --target aiverse_replica_tests
build/.temp/replica/aiverse_replica_tests          # or: ctest --test-dir build/.temp/replica -R aiverse_replica_tests
build/.temp/replica/aiverse_replica_tests --bench
```

- Test the game's host like `tests/replica/ReplicaTest.h` (`LoopWorld`: server + N loopback clients on a virtual
  clock) for logic, and like `tests/replica/replica_net_tests.cpp` (`SimWorld`: secure UDP over
  `engine/net/SimNet.h` presets `4g` / `bad`) for loss, jitter, late join. Check convergence (every client field
  equals the server's quantized value after a quiet period), owned state vs `lastAppliedInput`, bytes per client,
  hostile input (random / truncated packets must never crash).
- A change to `engine/net/replica` must keep `aiverse_replica_tests` and `aiverse_place_tests` (needs
  `-DAIVERSE_ENABLE_PHYSICS=ON`) green, with `-Wall -Wextra` clean, and once under ASan + UBSan.
- Report what you measured (tick ms, bytes per client, underruns) and what you did not run (real devices,
  WebSocket path, web build: `SecureUdp` and listeners are native).

## ECS owner data

Use `engine/net/replica/EcsReplica.h` to bind a live ECS entity or attach an
existing replica. Publish only public fields through the schema. Reserve a
reliable channel for `publishOwner` and `EcsReplicaCache::receive`. Recheck
the sender slot and grant lease with `accepts` at command application.
Rebuild bindings after restore, prune destroyed entities before broadcast,
clear client caches on disconnect and republish the owner projection after
authenticated reconnect. Cover two clients, hidden updates, cancelled
removal, slot reuse and stale commands with `tests/replica/replica_ecs_tests.cpp`.
See `docs/replica.md` for ownership and visibility ordering.
