# Multiplayer in 5.1.0

## Run the desktop sample

Open **Game** in Studio. Choose **Place · Bundled sample** or a project
scene from **Place scene**, then press **Place · Dedicated + 2 clients**. Wait for
both numbered windows and the UDP port badge. Move a character, then select
**Reconnect client 2**. The second player resumes its existing character while
the first stays connected. **Stop all · Place** closes only this group.

To add a project scene, copy `examples/place/arena.json` into `place/arena.json`
in the project root. Add more regular JSON files directly in that folder for
additional rooms. Use the Place physics scene format from `docs/replica.md`.
GameCore maps and scripts are not automatically converted. Save before launch.
The server reads the chosen file on start. To apply edits, stop and start again.
Switching projects leaves an active group running with its original scene.
The selector refreshes while idle. The host checks the active project, lifetime
and filename again at launch. Subfolders and symbolic links are excluded.
Each group runs one authoritative server and two client processes on loopback.
The server issues separate short-lived local ticket files and deletes them on
consumption. The session itself is transient. Closing Studio ends the group.
The typed desktop bridge method `studio.placeGroup` accepts `start`, `status`,
`reconnect` and `stop`. Pass the current generation for either mutating action
on a running group. The browser mock cannot launch native processes.

## Choose a role before creating the simulation

Set `SimConfig::role` in host code. Offline and Authority own their world.
LockstepPeer routes input to its session and advances from session frames.
ReplicaClient and Mirror route player intent out. Replay consumes recorded
commands. Network data cannot grant local authority. An unspecified legacy
role can narrow on attachment only with an empty pending queue.

## Publish from ECS

See `apps/place/PlaceServer.cpp` for the working example. Construct
`net::replica::EcsReplica` with the server, ECS world and a reserved reliable
channel. Bind a live entity to a schema class, set its authenticated owner
slot and publish public fields with `publish`. Use `publishOwner` for private
bytes. Place uses this for the player's remaining spawn budget. A spawn
request carries the current lease. The server verifies slot, entity, lease
and budget independently. Old clients need the updated character.v4 schema.

Unbind before entity destruction. Rebuild bindings after world restore.
Clear the private cache on disconnect. The server keeps player state during
the configured reconnect grace period. Network slots, tickets, leases and
local process handles are session data and must never be saved as world state.
The general ECS bridge requires explicit field selection by each host.

## Player and entity fields in Studio

Stop the Place group. In **Inspector → Network · Place replication** choose a
project scene. Add a field, enter its range and initial value, and save.
Launch that same scene from Game. A change to the file takes effect at the
next group start. If another editor saved first, reload before editing again.
The editor uses the existing 2 MiB game text file operations.

Each configured entity gets an ECS component for its typed fields.
Names such as `Stats.score` are data keys. They do not expose native C++
members, physics state or scripts. Configuration is stored at the root of
the Place JSON scene. Here is a minimal section.

```json
{
  "replication": [
    {"key":"Stats.score","read":"public","write":"server","min":0,"max":1000,"initial":0},
    {"key":"Bag.slot","read":"owner","write":"owner","min":0,"max":5,"initial":1}
  ]
}
```

Use at most 32 unique keys per entity, each up to 64 ASCII characters with two nonempty
parts separated by a dot. Letters, digits and underscores are accepted.
Rows without a type remain signed 32-bit integers. Each audience
has a 4095-byte projection budget checked against worst-case encoded sizes. The server may always
write within bounds. A server-only field cannot accept requests from its owner.

| Read | Who receives the value |
|---|---|
| server | Only the authoritative host |
| owner | The current visible owner via its reliable lease channel |
| public | Observers to whom Replica exposes the player |

Use `PlaceServer::setPlayerField(slot, key, value)` and
`PlaceServer::playerField(slot, key)` for trusted gameplay code. On the client,
`requestField(key, value)` only queues a request. Read the resulting value
with `PlaceClient::playerField(object, key)`. Unknown or inaccessible values
are absent. Requests cannot supply a target player. Keep scores, currencies
and progression server-written. Owner writes are suitable for choices like a
selected slot where any in-range value is valid.

Values live for the lifetime of the ECS player, including the reconnect grace
period. A new character starts from the authored defaults. The scene sent
to clients omits the replication definitions. Local project files themselves
are visible to their users, so never put credentials in the scene.

The shared component in `engine/net/replica/EcsFields.h` handles authorization
and message projection on the CPU. These are control and I/O operations.
Hosts decide when to publish changes and must verify ownership before using
`VerifiedOwner`. Place coalesces changes once per server tick. Use matching
character.v4 builds on both ends even for scenes without custom fields.

## Named entities and native components

A blank **Entity** applies a field to each player. Enter a name such as
`gate` to create a separate ECS entity in the Place server world. Fields
with the same target share one entity and one owner. Use a unique ASCII
name of up to 64 letters, digits, underscores or hyphens. **Owner ID** is
the authenticated player identity, for example `studio-1` in the local
group. Leave it empty for a server-controlled entity. The server assigns
the lease on login and renews it on reconnect. Names are public. The server
strips all replication definitions from the scene sent to clients.

Choose **Dynamic field** for gameplay data. To bind a real component,
choose a member under **Binding**. The inspector selects the matching type.
Changing the type or binding resets the initial value and bounds. Save and
restart the group. The example `examples/place/arena.json` includes a gate
with a native position, orientation and scale plus four dynamic fields.

### Interpolated visuals

In Studio Inspector → Network · Place replication, select a named
`Transform.pos` or `LocalTransform.position` binding visible to **All observers**.
Choose **Visual shape** → **Box** or **Sphere**, then save and restart the
group. **None** keeps the entity data-only. For native and MCP scene authoring
add `"visual":"box"` or `"visual":"sphere"` to one public position row per
entity. Use position limits within ±1024. This creates no collision body.

With LocalTransform the position is interpreted directly in scene space.
Public LocalTransform.rotation and LocalTransform.scale supply optional
orientation and dimensions. Each axis must be 0.01–100 or the shape hides.
With Transform.pos the public Rotation component takes precedence over
public Transform.yaw. Missing or private members give identity orientation
and unit dimensions. A unit sphere has diameter one.

Both peers require the entity.v4 schema. The network sends the display pose
through the existing interpolated snapshot channel alongside reliable typed
values. Use `client.replica().sample(id, replica::EcsEntities::Position)`
and the Orientation, Scale and Shape fields for custom presentation. The
render clock blends positions and scales and interpolates quaternions.
GPU-TWIN: exempt — network field routing and existing Replica sampling.

| Type | Representation | Native bindings |
|---|---|---|
| int | Signed 32-bit integer | Dynamic |
| float | Finite single-precision number | Transform.yaw, in turns [0,1) |
| bool | JSON true or false | Dynamic |
| string | Up to 256 encoded JSON bytes including quotes | Dynamic |
| vec2 | [x,y] | Dynamic |
| vec3 | [x,y,z] | Transform.pos, LocalTransform.position, LocalTransform.scale |
| quat | Nonzero [x,y,z,w], normalized on receipt | Rotation, LocalTransform.rotation |

Use min and max for each scalar or vector axis. Keep the two numeric
properties for the other types too, where they are ignored. Each member
can be bound once. Native transforms require a named entity. Only the
listed members can be addressed. The server checks authorization and
representability before applying a request. Native Real precision depends
on the project's numeric mode. Bounds should include its rounded values.
These reliable change messages are intended for state updates. Place keeps
its dedicated snapshot interpolation for fast physics bodies.

### Bind an existing entity

In a Place host with an existing entity in `server.world()`, use a policy
without the scene grouping keys `target` and `owner`. Binding preserves the
existing components. Only the authored scene creation path initializes
new members from defaults.

```cpp
namespace replica = aiverse::net::replica;
auto policy = replica::EcsFields::read(aiverse::Json::parse(R"({
  "replication": [
    {"key":"Pose.pos","binding":"Transform.pos","type":"vec3",
     "min":-100,"max":100,"initial":[0,0,0],"read":"public","write":"server"}
  ]
})"));
auto id = server.entities().bind(existing, "crate", policy);
if (id) server.entities().set(id, "Pose.pos", aiverse::Json::parse("[2,3,4]"));
```

A host with its own World registers `EcsEntities::define` on both schemas,
constructs `EcsEntities` with that World and its EcsReplica bridge, then
calls `flush()` after simulation before broadcast. Bind only live entities
with all selected components. A missing component, destroyed entity or
out-of-range native value retires the network binding at the next flush.
Explicit `unbind(id)` leaves the gameplay entity intact. Use `setOwner(id, slot)`
to override the login assignment, or slot zero to revoke it. An explicit
override ends automatic owner assignment. Rebind after restoring the World.

Use `PlaceClient::entityByName` and `fieldValue(id,key)` on a client.
`requestValue(id,key,value)` queues an owner request. Only fields opted into prediction show a speculative value. The server verifies object identity, authenticated slot, lease,
write policy, shape and bounds. `entities().value` reads the last synchronized
state. Use `playerValue` and `setPlayerValue` for player data. The integer
helpers remain available. Client games may apply a received value to an
existing local component with `policy.applyToMirror(world, entity, key, value)`.
Use a trusted local policy, and a separate mirror world. Do not copy
client data to the authoritative simulation through this helper.

## Automatic client components

Use a trusted local subset of the Inspector rows for one named target. Strip
`target` and `owner` before calling `EcsFields::read`. Do not distribute a
server scene containing private defaults. The client never accepts component
bindings from a packet. For example, after the public position has arrived:

```cpp
auto policy = replica::EcsFields::read(aiverse::Json::parse(R"({"replication":[
  {"key":"Pose.pos","type":"vec3","binding":"Transform.pos","read":"public",
   "write":"server","min":-100,"max":100,"initial":[0,0,0]}
]})"));
auto id = client.entityByName("crate");
if (client.fieldValue(id,"Pose.pos")) client.trackMirror(id,policy);
```

Register once per live object. `trackMirror` returns the new Entity or
`kNullEntity` for a duplicate, absent object, unsupported policy or missing
required data. Each subsequent `poll` or `update` refreshes the selected
native members in an isolated World. After polling, reacquire the handle
and read the component before the next network update:

```cpp
const auto& mirrors = client.mirrors();
auto local = mirrors.entity(id);
if (const auto* t = mirrors.world().tryGetConst<Transform>(local)) {
    // Read t->pos and t->prevPos for presentation.
}
```

Private fields require the current grant. A lease change replaces the local
entity if its policy uses owner bindings. A hidden object, invalid projection,
disconnect or explicit `client.untrackMirror(id)` retires the subscription.
Track again after re-entry. `Client::incarnation` is local to one client
and distinguishes successive objects behind a recycled ID. It conveys no
authority. No extra physics body or render proxy is spawned. Continue to
use `fieldValue` for unbound fields and `requestValue` for server approval.
GPU-TWIN: exempt — session lifetime tracking, validation and network I/O.

## Animated Place entities and owner RPCs in 5.1.0

Copy `examples/place/prefabs.json` into the project's `place/` and
`examples/content/network/` into `content/network/`. In Studio open
**Network · Place replication**, choose the scene and expand **Visual prefabs**.
Each of up to 64 local definitions has an ID and 1–32 ordered parts.
Use one model or sprite per part. Optional parent indices refer to earlier
parts, starting at zero. Offset, rotation (xyzw) and scale are local to
that parent. On a public bound position choose **Prefab**, select the ID,
set clip, speed (0–8), loop and fade in seconds (0–5). Click **Save replication**
and relaunch the group. The example runs the same Run clip at two speeds.

Studio supplies the local scene automatically. Standalone clients must pass
`--scene place/prefabs.json` and have matching trusted content installed.
Only the ID and playback state travel over the network. The model parts
share one track per entity. Part attachment uses transforms, not bone sockets.
These visuals create no colliders. Call
`server.entities().play(id, "Run", 0.8f, true, 0.25f)` to change tracks.
Late joiners receive current and previous tracks and server start ticks.
Keep both peers on the same build because the schema hashes changed.

In **RPCs** choose an owner-writable field. For example, add this array
under `rpc` in the arena scene.

```json
[{"name":"openGate","target":"gate","field":"Gate.open","event":"gateChanged"}]
```

Omit target for a player field. Each of up to 32 methods takes a single
typed value. The server verifies the owner lease, target and field constraints.
`client.callRpc(id, "openGate", Json::parse("true"))` returns the request ID
or zero for a local refusal. Drain `client.takeRpc()` for replies and private
events. An accepted write produces an event for the owner and enters the
server ECS inbox for `server.takeRpc(slot)`. Drain regularly because the
inbox drops the oldest entry after 64 messages. Use
`server.emitEvent(id, "gateChanged", value)` to notify without writing.
For Lua, register `replica::openRpcClient(L, client)` or
`replica::openRpcServer(L, server)` from EcsRpcLua.h in the host VM.
Use `rpc.call(id, "openGate", true)` and `rpc.take()` on the client,
`rpc.emit(id, "gateChanged", true)` and `rpc.take(slot)` on the server.

Public player and entity field updates use a binary replacement of the
changed byte range when smaller than the full JSON value. A checksum
checks the previous value. Initial visibility uses a full baseline.
Private owner data travels separately. The application still reads JSON.

[Metal client](evidence/multiplayer-wave-two-prefab.png) · [Studio inspector](evidence/multiplayer-wave-two-inspector.png)

## Replication range and command limits

In **Network · Place replication** choose a named entity's public visual
position. **Radius** defaults to 0 for global replication. A positive radius
(0.1 to 1024 world units) applies to the whole replica, including its fields.
**Priority** defaults to 1. Higher values (0.1 to 10) give snapshot updates
more weight under bandwidth pressure. Reliable messages have a separate path.
Save replication and restart the group. In `examples/place/prefabs.json`,
mill1 uses 24 units with priority 2 and mill2 uses 16 units with priority 1.

On the server call `server.entities().setInterest(id, 24, 2)` at runtime.
Pass 0 as the radius to restore global visibility. The generic API is
`replica::Server::setInterest(id, radius, priority, positionField)`.
Positive radii need a snapshot Vec3. Explicit visibility overrides take
precedence over ownership, and owners remain relevant regardless of distance.
Range filtering saves traffic. Use field permissions for confidential values.

A viewer enters at the configured radius and leaves past 115% of that radius
to reduce flicker. The grid can defer small viewer movements up to 3.75% of
the smallest effective radius. The server entity stays alive. An observer
loses its local mirror on exit and receives a fresh baseline on re-entry.
Register the mirror again for the new client incarnation.

Under **RPCs**, set **Cooldown** in server ticks (0 to 3600) and **Burst**
in calls (1 to 16). Zero cooldown disables limiting and requires burst 1.
For example, the sample uses this player command.

```json
{"name":"selectSlot","field":"Loadout.slot","event":"slotChanged","cooldownTicks":30,"burst":2}
```

At 60 ticks per second each owner can make two calls immediately and regain
one every half second up to two. The server tracks each method per caller
and ownership lease. A new lease starts full. A refusal returns
`accepted=false`, leaves the field unchanged and emits no success event.
Inspect `server.stats().rpcRateLimited` to count exhausted requests.
A limited field accepts only its one declared client method. Legacy integer
writes and direct typed requests are blocked even with calls available.
Server gameplay writes remain authoritative. Lua and C++ share the policy.

## Snapshot delivery and live traffic

Choose a project scene under **Network · Place replication** and expand
**Snapshot budget**. Save replication and restart the group. The optional
top-level `network` object in `examples/place/prefabs.json` uses these settings.

```json
{"snapshotRate":15,"bytesPerSecond":32000,"maxSnapshotBytes":4096}
```

| Studio field | Valid integers | Default | Scope |
|---|---|---|---|
| Snapshots/s | 1 to 120 | 20 | Target sends per second per client, capped at the simulation tick rate |
| Budget (B/s) | 4096 to 10000000 | 48000 | Snapshot payload budget per connection |
| Snapshot (B) | 512 to 120000 | 16000 | Hard payload limit for one snapshot |

Blank fields inherit the host's options. The defaults above apply to the
standard Place host. The server sends reliable messages separately.
Owner updates and removals can exceed the soft budget while respecting
the per-snapshot limit. Large removal batches span multiple snapshots.

Start the dedicated server and two clients in **Game**, then expand **Network**.
The host samples every half second and Studio polls about once per second.
The panel shows the server tick, mean time per tick since startup and
the number of rate-limited RPCs. Each slot shows the most recent count of
relevant objects and the configured bytes per second. Snapshot counts,
snapshot bytes, reliable bytes and deferred updates are cumulative for
that connection. Payload bytes exclude transport overhead. Deferred
updates indicate bandwidth pressure and can count an object more than once.
A reconnect starts new counters for that client. The panel hides when
the group stops or no sample is available.

Trusted C++ host code can change a single connection without restarting.

```cpp
auto& replica = server.replica();
if (auto sample = replica.peerStats(slot)) {
    const auto previous = sample->bytesPerSecond;
    if (previous > 24000) replica.setPeerBudget(slot, 24000);
}
// Later, restore this server's configured value.
replica.setPeerBudget(slot, 0);
```

Read and update the peer on the server thread. Only welcomed, active
connections accept changes. Reusing a slot starts with the server budget.
Per-connection changes last until disconnect and do not edit the scene.

## Public world state in Place

Use matching entity.v4 builds. In **Network · Place replication → World state**, choose channels on an existing named target. Save, restart the group and register client mirrors after the replica appears. The same top-level array is editable through `game_file_read` and `game_file_write` with the previous text as a precondition. Settings select live data from the server. They do not spawn plants, run FRACTURE, or author a deformation.

```json
{
  "worldReplication": [
    {"target":"gate","fracture":true,"deformation":"mesh"},
    {"target":"meadow","plant":{"speciesId":7,"key":"18446744073709551615"}}
  ]
}
```

Declare both names in `replication` when using this example. The arena scene opts in only the gate. Use at most 64 distinct targets. Every selected channel is public to observers of the corresponding network object, including late joiners. Private fields on that object remain separate. Remove a channel from the row to disable it, and remove empty rows. No client command grants write access to these streams.

* **Fracture** reads `fracture::Member` on the bound entity. Clients receive anchored, broken and detached flags. The support graph and damage decisions stay on the host. Individual debris trajectories and SHATTER shard meshes are outside this stream.
* **Deformation** reads `game::ObjectDeformation`. Choose `sprite` or `mesh`. The shape includes control points, radii, displacement, strength, grid dimensions and the health-scaling flag. Publish changes through `game::setObjectDeformation` with a fresh immutable shape. The wire format checks numeric mode. One shape fits 1023 controls in 16 reliable 4 KiB fields. Length and checksum guard against partial updates. An invalid or oversized replacement clears the remote shape and increments `server.worldStreams().rejectedShapes()`. Derived render buffers and physics colliders stay local.
* **Plant** selects one rooted TerraWeave plant per target by positive uint32 species and positive uint64 key. Store the key as a decimal string to preserve precision. A `replica::PlantReplica` exposes the rooted environment (age, maturity, light, water and nutrients), habit including grass, fall state and the evaluated forest record including death, stress and lineage. Check `rooted` and `evaluated` independently. Neither the full forest nor cosmetic grass blades are broadcast.

Include `engine/net/replica/WorldReplica.h` for the native types. For a minimal server fixture, attach state to the same entity selected by the gate policy before the next Place update.

```cpp
auto gate = server.entities().entity(server.entities().find("gate"));
auto& world = server.world();
if (!world.has<fracture::Member>(gate)) world.add<fracture::Member>(gate);
world.get<fracture::Member>(gate).broken = true;
game::DeformationShape shape;
shape.points.emplace_back();
game::setObjectDeformation(world, gate, std::move(shape));
```

On the client, call `trackWorldMirror` once for a data-only projection. A regular `trackMirror` with a transform policy already receives these updates on the same local entity. Re-register after leaving and re-entering range. Destroyed replicas retire their mirrors and removed components disappear on the next received update.

```cpp
auto id = client.entityByName("gate");
auto local = client.trackWorldMirror(id);
const auto& view = client.mirrors().world();
auto* member = view.tryGetConst<fracture::Member>(local);
auto* deformation = view.tryGetConst<game::ObjectDeformation>(local);
```

Resolve the mirror entity again when ownership changes. For one-off reads use `replica::WorldReplica::read(client.replica(), client.schema().entity, id)`. An absent result indicates an unavailable object or incomplete sample. The application consumes the projected components for its visuals. The stock Place primitive renderer does not generate debris, rebuild meshes or render a forest from this data.

GPU-TWIN: exempt — bounded snapshot I/O, component copying and lifetime checks. The existing simulation owners remain authoritative.

## Owner prediction for named ECS fields

In the Studio replication inspector select a field on a named target, supply its owner, choose **Server + owner** for writes, and select **Owner sync → Predict and reconcile**. Save and restart Place. **Wait for server** is the default. The arena example enables prediction for the private label of the gate. The same row can be saved through MCP with `game_file_read` and `game_file_write` using the previous text as the write precondition.

```json
{"target":"gate","owner":"studio-1","key":"Gate.label","prediction":true,"type":"string","read":"owner","write":"owner","min":0,"max":0,"initial":"North gate"}
```

Once the client has the owner grant, issue assignments from game code.

```cpp
auto id = client.entityByName("gate");
if (id && client.requestValue(id, "Gate.label", Json::string("West gate"))) {
    auto displayed = client.fieldValue(id, "Gate.label");
    auto stats = client.predictionStats();
}
```

The client validates the assignment against the granted type and bounds, then updates reads and tracked native mirrors immediately. Box, sphere and prefab visuals overlay predicted public pose bindings on the owner's interpolated sample. Other clients still see the public server stream. RPC fields and player rows do not support this option. Use matching Place builds for predicted scenes.

A reliable owner update pairs the authoritative values with a cumulative sequence number for that object and ownership lease. The client discards the acknowledged prefix, restores the server values, and reapplies later absolute assignments in order. Even a rate-limited command retires without executing. Revocation clears pending changes. This rollback covers field values only. It cannot rewind arbitrary game code, physics or external effects. At 128 outstanding assignments the client refuses more predictions until space becomes available. The metadata and confirmed values share the 4095-byte owner budget. GPU-TWIN: exempt — bounded command bookkeeping and transport I/O.

Place now enables Replica's adaptive delay by default. Remote presentation follows measured snapshot jitter and loss up to 300 ms. A custom `ClientOptions` can still request fixed delay.

## Place network physics

Open **Network · Place replication → Network physics** in the Studio inspector. Choose the arena scene, save and start a fresh Place group. Both settings are optional integers. Zero disables each option independently and is the default for older scenes. The arena uses this configuration inside its existing `place` object.

```json
{"bodyPredictionRadius":8,"push":{"lagCompensationMs":120}}
```

**Prediction radius (m)** accepts 0–25. The Place client draws nearby dynamic bodies from the same Box3D proxies it already steps when replaying movement and pushes. The pose blends toward normal interpolation over the outer metre. The renderer falls back to Replica samples for distant, kinematic or unavailable proxies and beyond 24 predicted steps since the last snapshot. Reconciliation smooths corrections with a 50 ms half-life and snaps offsets over 3 m. The server remains authoritative. Custom clients call `advanceSmoothing(dtMs)` each frame and use `predictedBodyPose(id, position, rotation)` only when it returns true. `bodyPredictionStats()` counts position corrections over 1 cm and simulated push impulses including replays.

**Push compensation (ms)** accepts 0–250. Each server tick records up to 32 dynamic bodies overlapping the player's push volume, ordered by stable handle. At the push action the live query takes precedence. The server also checks one earlier tick based on half the connection RTT plus one buffered input tick, capped at the configured window rounded down to whole ticks. A missing RTT or sub-tick window uses only live contacts. Historical impulses require a valid handle, facing dot product of at least 0.9 and displacement of both the push centre and the body within the configured push radius. Cooldown and mass limits still apply. `PlaceServer::stats().compensatedBodies` counts these historical hits within `pushedBodies`.

This compensates the explicit push action. Ordinary contacts run at the current server tick. The server never restores the whole world to a past state. GPU-TWIN: exempt — bounded per-connection contact bookkeeping and presentation smoothing reuse existing Box3D queries and the prediction world.

To compare links, set only client 1 to 4G under Game → Network. Push a crate into another crate and compare the immediate local pose with the delayed view on client 2. Repeat with both options set to zero.

## Live network simulation in Studio

Launch the local Place group with `examples/place/prefabs.json` in desktop Studio. After both clients join, expand **Game → Network**. Select **Poor link**, watch dropped packets increase and compare each slot's snapshots. Switch to **Off** to observe recovery without restarting. Reconnecting client 2 retains the group's profile. A new group starts with simulation off and zero counters. These choices do not edit the scene.

| Profile key | Added one-way delay | Loss chance | Burst chance and extra drops | Duplicate chance |
| --- | --- | --- | --- | --- |
| off | 0 ms | 0 | 0 | 0 |
| lan | 1 ms | 0 | 0 | 0 |
| wifi | 20–30 ms | 1% | 0 | 0 |
| 4g | 40–70 ms | 3% | 1% + 4 | 0 |
| 3g | 75–135 ms | 10% | 1% + 6 | 0 |
| bad | 75–115 ms | 20% | 1% + 5 | 1% |

For an asymmetric test, leave group simulation off, set client 1 to Poor link and client 2 to LAN. Compare each client's packet counts and pending assignments, corrections and replays under Game → Network. A correction counts a difference from the final local assignment in an acknowledged batch. Replays count later assignments to that field. Without game-issued predicted changes these counters stay at zero. Client controls add impairment to the shared server profile. Reconnecting reapplies the client profile with fresh client counters.

Both clients share a server-side adapter for incoming and outgoing UDP. These are synthetic packet conditions. Poll cadence adds scheduling delay. Group totals are cumulative across switches. Packets still queued retain their deadlines, so fresh packets can overtake them. Delivery here measures local transport activity, not remote application acknowledgement.

The native `studio.placeGroup` method accepts `{action:"simulate", generation:group.generation, profile:"wifi"}` for the ready group. Add numeric `client:1` or `client:2` to target that client's adapter. Wait for the active profile in the next matching network status before treating the change as applied. Older version 1 telemetry has no simulation controls. MCP file operations can prepare the scene but cannot change a running group's profile.

For C++ hosts, wrap the UDP port in `net::SimulatedPort` with a seed, call `setProfile(net::linkPreset("wifi"))` or `setProfile({})` to disable, and call `advance(nowMs)` with a monotonic clock before every transport poll. Read `stats()` on the same thread. Each direction is bounded to 2048 queued packets and 4 MiB, with up to 512 queued packets pumped per advance. GPU-TWIN: exempt — bounded transport I/O and test controls outside the authoritative simulation.

## Verification

Run the Place, Replica, execution and Studio session tests. For the packaged
sample use `python3 tests/place/studio_group.py "$PLAYER" "$SCENE"` and repeat
with `--windows`. The headless run also exercises concurrent isolated groups.
Use AIVERSE_PLACE_FAST_DEBUG for the Debug load budget. Process control,
admission and field routing are CPU control and I/O. Physics stays with Box3D.
