# Online backend: accounts, cloud saves, leaderboards, matchmaking and parties

A game gets a working online backend without writing a server: player accounts, cloud saves, leaderboards,
matchmaking that puts players into battles, and parties of friends who queue together and talk in their own voice room. The reference server ships with the engine, like the key server of the
protected build (`tools/protected_build/key_server.py`). Use it for development and small projects, and as the protocol
reference for a production backend.

| Piece | Where | What |
|---|---|---|
| Reference server | `tools/online/server.py`, `tools/online/db/*.sql` (schema migrations, applied in order) | HTTP/JSON over SQLite: accounts, saves, leaderboards, matchmaking, parties |
| C++ client | `engine/net/online/Online.h` (`AIVERSE::online`) | `OnlineClient` on the platform HTTP stack, completions on `pump()` |
| Lua | `engine/net/online/OnlineLua.h` | the `online` table of the game client's UI Lua |
| MCP / Studio | `online_project_get/set`, `online_server_config_set/get`; Online backend panel | project settings and server configuration |
| Skill | `skills/network/aiverse-online-backend` | how agents set it up |
| Tests | `tests/online/` (CTest `online_backend`), `tests/online_mcp.py` (CTest `online_mcp`) | end to end with a real battle server |

## What it reuses

The online server composes engine pieces that already exist and adds only what was missing:

- **Leaderboards, profiles, chat, economy**: the C++ meta service (`docs/meta-service.md`) through its reference host
  (`tools/meta/server.py`, `Host.dispatch`). One session token works for `/v1` and for the meta service's `/rpc`.
- **Match tickets**: `engine/net/MatchTicket.h`, issued with `aiverse_battle ticket` and sealed for the battle servers' key.
- **Battles**: `aiverse_server --battle-port ... --control-port ...` (`docs/battle-net.md`). The matchmaker allocates
  matches over the signed control channel (`BattleControl.h`) and collects their reports.
- **Party voice**: the standalone voice relay (`aiverse_voicerelay`, `engine/voice/VoiceRelayServer.h`,
  `docs/voice-chat.md`). The server issues voice tickets with `aiverse_voicerelay ticket` for the party's room.
- **Lockstep guard**: a float build's compatibility key ends in `|numeric:float` (`engine/net/LockstepMode.h`);
  lockstep queues refuse it, so float and deterministic builds never meet.

New: accounts, cloud saves, the HTTP matchmaker and parties.

## Quick start

```sh
aiverse_battle keygen > server.key; aiverse_battle keygen > control.key; chmod 600 *.key
aiverse_server --udp-port 0 --ws-port 0 --hosted-only --battle-port 27017 --server-key-file server.key \
  --control-port 27018 --control-key-file control.key --public-address play.example.com:27017
python3 tools/online/server.py --db online.sqlite init --config online/online.json
python3 tools/online/server.py --db online.sqlite authority battle-eu1     # credential for game servers, never for players
python3 tools/online/server.py --db online.sqlite serve --config online/online.json \
  --meta-binary aiverse_meta_service --meta-config online/meta-service.json \
  --battle-tool aiverse_battle --server-key-file server.key --control-key-file control.key
```

`online_server_config_set` writes both configuration files from the project and returns this `serve` command.
`aiverse_meta_service` is built with `AIVERSE_BUILD_TOOLS` (or `tests/meta`). Without `--meta-binary` the
leaderboard endpoints answer 501; without `--battle-tool` / `--server-key-file` queues that name servers cannot issue tickets.

game.json:

```json
"online": { "url": "https://play.example.com", "protocol": 1, "map": "duel", "autoJoin": true }
```

`url` must be `https://`; plain `http://` is accepted only for `127.0.0.1` / `localhost`, because the session token
travels with every request. `protocol` is the game's own network protocol number and `map` the default map id; with
the `version` of game.json they form the compatibility key `"<version>|protocol:<n>|map:<id>"`.

## Server configuration

`online.json` (validated at start; unknown keys are errors):

```json
{
  "schema": 1, "game": "com.example.game",
  "sessions": { "days": 30 },
  "accounts": { "guest": true, "passwords": true },
  "saves": { "slots": 8, "maxBytes": 1048576 },
  "leaderboards": { "rating": {}, "arcade": { "clientScores": true } },
  "queues": [{
    "id": "duel", "mode": "lockstep", "teams": 2, "teamSize": 1, "board": "rating",
    "ratingRange": 200, "ratingWidenPerSec": 10, "botFillSec": 0, "ticketSeconds": 600, "queueTimeoutSec": 300,
    "servers": [{ "address": "play.example.com:27017", "control": "10.0.0.5:27018" }],
    "allocate": { "gameId": "com.example.game", "mapId": "duel", "map": "maps/duel.json", "tickRate": 20,
                  "joinTimeoutMs": 30000, "maxDurationSec": 1800 }
  }],
  "parties": { "maxSize": 4 },
  "voice": { "relays": ["voice.example.com:27030"], "ticketMinutes": 240 }
}
```

`parties` turns parties on (2..64 players). `voice` (needs `parties`) lists the voice relays; start the server with
`--voice-tool aiverse_voicerelay --voice-key-file relay.key` (the key from `aiverse_voicerelay keygen`, shared with the
relays).

`allocate` holds the battle-allocation fields of `BattleControl.h` (map, tick rate, game data, allowed commands);
the matchmaker adds the match id, compatibility key, seed and players. A server without `control` is one that seats
players by ticket itself: the matchmaker only issues tickets for it. A queue without `servers` gives players the match
id, slot and team, and the game connects them its own way. The leaderboards' update rule (`best`, `latest`, `sum`)
lives in the meta service definition (`meta-service.json`, `boards`).

## Accounts

- **Guest**: `POST /v1/auth/guest {device}`. The device secret is random (`OnlineClient::newDeviceSecret`) and stays on
  the device; the same secret signs into the same account.
- **Name and password**: `POST /v1/auth/register {name, password}` and `POST /v1/auth/login`. Passwords are stored with
  scrypt (N 16384, r 8, p 1); names are unique without regard to case; five failed sign-ins in five minutes lock the name
  for the rest of the window (429).
- **Linking**: `register` with a guest's token turns that guest into a named account. The account id, saves and ratings
  stay; the device secret stops being a credential.
- `POST /v1/auth/logout` revokes the token; `GET /v1/me` reads the account. Sessions are SHA-256 hashed in the database.
- `server.py authority NAME` creates a trusted credential (`server:NAME`) for game and battle servers. Players never get one.

## Cloud saves

`GET /v1/saves`, `GET|PUT|DELETE /v1/saves/<slot>`. A save holds the game's bytes (base64 in JSON) and metadata:
`revision`, `numericMode` (`float` or `deterministic`, the build that wrote it), `format` (the game's save format
version), `build`, `label`, `sha256`, `size`, `updated`.

- **Compare and swap**: `PUT` carries the revision it replaces (0 for a new slot). If another device saved first the
  server answers 409 `conflict` with the current metadata. Load, merge, save again. The Lua table remembers the last
  revision it saw per slot.
- **Numeric mode**: the rule of `engine/core/Archive.h`. A build reads saves of its own mode, and a float build also
  reads deterministic saves (Q47.16 converts exactly); a deterministic build refuses float saves. `OnlineClient::loadSave`
  applies it: the reply keeps status 200, sets code `numeric_mode` and leaves the data empty. `inspectSimulationSave`
  reads the mode and version from a `Simulation::serialize()` header, and `cloudSaveFromSimulation` fills them in.
- Limits: `saves.slots` per account and `saves.maxBytes` per save (413 `too_large`, 409 `slots_full`).

## Leaderboards

`GET /v1/leaderboards/<board>?limit=` returns the top entries with display names and the caller's own entry.
Scores reach a board in three ways:

- matchmaking: a queue with `board` submits each player's new rating after a rated match;
- a game server with an authority credential: `POST /v1/leaderboards/<board>/scores {account, score, operation}`;
- the player, only on boards with `clientScores: true`. Such scores are not verified; use it for casual boards only.

`operation` makes retries safe (the meta service answers Duplicate for a repeated id). The online server creates the
player's meta profile on first use. Everything else of the meta service (economy, friends, clans, chat, tournaments) is
`POST /rpc` with the same token.

## Matchmaking

1. `POST /v1/match/queue {queue, compatibilityKey}` → `{request, state: "waiting"}`. A lockstep queue answers 422
   `numeric_mode` to a float build's key. A new request cancels the player's previous one.
2. The client polls `GET /v1/match/requests/<id>` every 1-3 s (a request nobody polled for 30 s expires).
   `DELETE` cancels it.
3. The server groups requests of the same queue and **identical compatibility key** (same version, protocol, map and
   numeric mode). The oldest request anchors a group; others join within its rating window, which widens with waiting
   time. Teams are filled strongest first in snake order (1, 2, 2, 1, …), like the room server's matchmaker. With
   `botFillSec` a group that waited that long starts with bots in the free slots.
4. The server allocates the match on the first battle server that accepts it (a full or unreachable server is skipped;
   if none accepts, the group keeps waiting), issues one ticket per player and answers
   `{state: "matched", match, server, slot, team, players, ticket}`.
5. The game joins with the ticket: `net::joinBattle(ticket, ...)` in C++, `game.joinBattle(ticket)` in Lua; with
   `autoJoin` the Lua host does it as soon as the match is found.
6. Results: the matchmaker reads the battle servers' reports (control op `reports`). Matches with consensus or a
   server-verified result and no desync or abort are rated; others are void. Other game servers report with an authority
   credential: `POST /v1/match/<id>/result {winner}` (team number, -1 draw, 0 no result). Ratings are team Elo
   (K 32, the formula of `engine/meta/Rating.h`); `GET /v1/ratings/<queue>` reads the player's rating.

The battle server's `reports` op hands each report out once, so give a battle server to one matchmaker only.

## Remote battle servers

Use **Studio → Online → Lobby settings → Remote servers** on a lockstep queue
without local managed workers or static servers. Start each battle server under
the operator's supervisor. Register its node ID, client-facing UDP address and
private TCP control endpoint. Supply compatible game content and the same server
and control keys to the trusted hosts and matchmaker. Keep control behind a
private network or tunnel. Signed BattleControl messages do not encrypt payloads.
Keep the operator configuration and keys out of client builds.

Example for the first host, with the key files supplied by the operator.

```sh
aiverse_server --hosted-only --udp-port 0 --ws-port 0 \
  --battle-port 27017 --public-address east.example.com:27017 \
  --control-port 27018 --max-matches 4 \
  --server-key-file "$SERVER_KEY" --control-key-file "$CONTROL_KEY"
```

Set the queue's `fleet` in `online/online.json` and use the normal Online serve
command with the battle tool and both keys. The following entries replace
static `servers` on an existing lockstep queue with its allocation settings.

```json
{
  "fleet": [
    {"id":"east","region":"eu-east","address":"east.example.com:27017","control":"east.internal:27018","drain":false},
    {"id":"west","region":"eu-west","address":"west.example.com:27017","control":"west.internal:27018","drain":false}
  ]
}
```

* Register up to 16 distinct nodes per queue and 32 entries overall. Use DNS
  names or IPv4 with decimal ports. Endpoints are trusted operator input.
* Restart Online when enabling or disabling fleet hosting. On an existing fleet
  queue the service rereads node lists about once a second. Changes must reach
  the matchmaker's configuration file. A missing or malformed fleet disables
  placement until repaired. An empty array keeps players waiting.
* Signed probes sample running matches, capacity, connected clients and round-trip
  time. Without usable player measurements choose the smallest running/capacity ratio, then fewer running matches,
  then node ID. Account for each successful allocation before the next probe.
  Full, draining, unreachable and stale nodes receive no new matches. Samples
  expire after five seconds. The battle server enforces the final capacity limit.
* **Drain** leaves existing matches on the node. Wait for zero running matches
  before removing or shutting it down. **Resume placement** restores eligibility.
  The service collects signed reports in the background and checks their origin
  against each match's assigned control address.
* Online atomically publishes `fleet-status.json` beside its config. Reserve
  that filename and give the service write access for monitoring. Studio reads
  the same file through `online_fleet_status` and ignores data older than ten
  seconds. With separate operator and service filesystems, synchronize the
  configuration to Online and the status file back to Studio.
* For on-demand processes and CPU/RAM telemetry use the optional agent below.
  Machine provisioning and migration of live matches require separate tooling. The local persistent actor pool
  and managed lockstep checkpoint recovery remain independent.

GPU-TWIN: exempt — configuration, signed network I/O and match scheduling.

### Regional placement

In Studio Online, register the public game address and an optional region ID
(1–64 letters, digits or `_.:-`). Leave the region blank to keep that endpoint
out of discovery. Never register the private control listener as a game address.
Only enable probes with a trusted Online service and use HTTPS in production.

Call `OnlineClient::probeRegions(queue, done)` before `joinQueue`. For parties
each player probes before ready and the leader queues after the group is ready.
A solo Lua example follows.

```lua
online.probeRegions("duel", function(result)
    -- A failed probe still permits ordinary placement.
    online.queue("duel", {map = "duel"})
end)
```

Authenticated GET `/v1/match/probes/duel` supplies `nodes` with id, region and
game address only. The native worker resolves up to 16 hosts and sends two
UDP pings per host over 480 ms, excluding DNS and HTTP. One batch per client
can run at a time. Overlap returns `busy` and browser clients return `unsupported`
through the normal pump. POST `/v1/match/latency` accepts a queue and a
`samples` array of those same objects with integer `ms` (0–999). The response
counts accepted samples in `accepted`. An empty list clears the report.

Online keeps at most 8192 account/queue reports in memory. Reports expire
for selection after 60 seconds. Within each warm or idle tier, prefer nodes
measured by all human participants at their current address and region.
Minimize the worst player RTT plus 40 ms times the occupied fraction, then
the sum of RTTs, then normal load ordering. If there is no shared measurement,
use load. The region is a label, not a geographic restriction. Client hints
cannot authorize a match, override drain or raise capacity. The Studio control
round trip measures a separate path. Old clients can continue queueing directly.

GPU-TWIN: exempt — bounded network I/O on public game ports and scheduling.

### Regional lockstep recovery

In Studio Online > Remote servers choose **Enable recovery** on at least two
updated hosts in the same queue. For MCP read `online_rooms_get`, preserve
the other fields and submit the full fleet with `online_rooms_set`, queue ID
and expected revision. Example node in a fleet array follows.

```json
{"id":"east","region":"eu-east","address":"east.example.com:27017","control":"east.internal:27018","drain":false,"recovery":true}
```

* Update Online, all participating battle binaries and any worker agents first.
  Use one Online supervisor, matching game builds, compatible ticket keys,
  private signed control links and synchronized clocks. Keep the difference
  between hosts below one second and avoid clock jumps. Test renewal latency
  under peak load before enabling. The setting is off by default. Only new
  matches allocated to enabled nodes receive protection.
* By default Online grants a six-second lease via `allocate-leased`. About once per second
  it requests a signed `renew` bound to the same owner and match. This also
  returns the latest agreed checkpoint. A relay that loses its lease closes
  the match before advancing simulation without producing a scored result.
  Slow control links, overloaded workers or a stalled supervisor can trigger
  this safeguard even when gameplay traffic is healthy.
* Online waits until one second past the last deadline **sent**, including
  requests whose replies were lost. It withdraws the old tickets and prefers
  a different region among enabled, ready spares with a different game and
  control address. A spare in the same region can serve if needed. During
  recovery clients poll the original request. A lost allocation reply is
  checked by renewing the same lease before tickets are released.
* Recovery preserves the match ID, seed, players, slots and teams. Use
  `autoJoin` or the [manual recovery flow](#lockstep-worker-recovery).
  Progress after the agreed tick may be lost. Online accepts a checkpoint
  that advanced in the last 15 seconds, including the fencing delay.
  Without one, eligible players requeue for a new match. Without capacity,
  recovery expires after 60 seconds. Neither failure awards Elo.
* Online schema 3 automatically adds a SQLite recovery journal for leased
  remote matches. The existing recovery toggle enables this without new
  client settings. Keep the same database, game configuration and keys on
  restart. Use a single Online writer. Protect the database and its backups
  like player saves and credentials. Do not copy a live SQLite file alone.
* Online records the original allocation and the last confirmed input prefix.
  Before transmitting an extension or a restore attempt it commits the latest
  possible lease expiry plus the clock margin. A restart withdraws the old
  tickets, waits for that deadline and restores on a different eligible host.
  Repeated restarts preserve the original recovery timeout. A running match
  needs a checkpoint that advanced within 15 seconds of restart. A pending
  recovery can use its stored checkpoint until its existing 60-second timeout.
  Missing, incompatible or unreadable records expire the request without Elo.
  Finished and void matches discard the journal entry.
* Studio Online and MCP `online_fleet_status` show per-node `checkpoints`
  (running matches with fresh saved progress) and `recovering` (waiting for
  replacement, attributed to the previous node). The status file contains
  counts only. Tickets and checkpoint contents stay out of telemetry.
* For each live allocation Online accepts a checkpoint only when its tick
  advances. Duplicate and older replies cannot change either the recorded
  history or its age. If a relay withdraws its checkpoint before recovery,
  a later tick is required to resume checkpointing. On supervisor restart
  the stored checkpoint establishes the initial tick.
* Local pools still keep their own checkpoints in memory. Online database
  replication, active standby and authoritative world handoff are separate.
  The tests use local processes to model two regions.

GPU-TWIN: exempt — signed control I/O, SQLite recovery journal and remote lease coordination.

### Fast regional failover

Run Online with `serve --fast-recovery` on a low-latency, monitored control network.
Keep recovery enabled on two separate ready relays. Keep clocks synchronized and
measure renewal latency at peak load. The supervisor grants 1450 ms leases, requests
renewal every 200 ms and services pending replies between regular sweeps. This costs
about five times the normal renewal traffic and increases journal write load. A slow
or stalled supervisor may lose a healthy relay. Use the default mode where these
timing requirements cannot be met. The one-second clock margin remains unchanged.
Online prepares tickets before starting the short initial lease and makes
them available only after the selected relay confirms allocation.
The latest sent deadline is persisted before transmission. An unanswered renewal
is retried with the same deadline. A retry by the same owner cannot revive an
expired lease. Keep one Online writer and protect its SQLite journal.

After 1200 ms without incoming match messages the native client polls for replacement
tickets while keeping its current session. A transient stall and an unchanged ticket
do not force a disconnect. During recovery the managed host polls at 150 ms intervals.
Clients restore the matching confirmed local snapshot from history, verify its hash
and continue from that tick. After two new steps the restored session schedules an
extra checksum alongside the regular cadence. A late input correction recomputes
it before publication. Only confirmed ticks agreed by all participating seats
can advance the checkpoint. A missing or invalid snapshot still requires replay.

On macOS build aiverse_client, aiverse_server, aiverse_battle and aiverse_online_tests
in the same deterministic build. For example, run

```sh
python3.12 -B tests/online/graphical_recovery.py "$BUILD_ROOT" --profile 4g --seed 52000 --max-seconds 5
```

Add `--min-tick 600` to delay the failure until at least 600 agreed ticks.
The acceptance window runs from termination of the primary to the first newly
agreed checkpoint beyond the restored tick. Both clients must start from the
recorded tick. The test continues for at least 60 ticks and verifies both render
loops. The optional profile affects both directions of gameplay UDP on both
relays. Online HTTP and signed control stay on loopback. A passing run is not
a bound for a WAN or a cold worker.

### Workshop transfer check

Use a deterministic Debug build with the Workshop native module linked into the
client. Build aiverse_client, aiverse_server, aiverse_battle, aiverse_online_tests
and aiverse_mechanics520_network_tests. On a Mac with a graphical session run

```sh
python3.12 -B tests/online/graphical_recovery.py "$BUILD_ROOT" --workshop
python3.12 -B tests/online/graphical_recovery.py "$BUILD_ROOT" --workshop --standard
python3.12 -B tests/online/graphical_recovery.py "$BUILD_ROOT" --workshop --profile 3g --seed 53000
```

The temporary project gives the second seat to a human. The first client sends
OATH before relay loss and NEXUS after resuming. Both views must show 90/100 HP
at recovery and converge to 75/95. The test checks the seats and match identity
before counting a fresh agreement. The native Workshop test replays the
confirmed command prefix from the primary and the longer history from the spare
and checks both hashes. With the [Workshop allocation](../examples/native/mechanics520/online/allocate.json)
the relay releases the delay prefix at startup and again at the restored tick.
The views present confirmed ticks only. The test compares each observed HP
pair with the journal and compares ticks drawn on both clients without filling
in skipped frames. Different network delays can still put two devices on
different ticks at a given instant. Other queues retain their existing policy.

Run the additional `mechanics520_recovery_loss` case with the default leases
and simulated packet loss on both paths. The original smoke test uses fast
leases. Both use local processes, including HTTP and the control channel.

For the five-second target, enable recovery on at least two remote nodes
in Studio's lobby settings and start Online with `serve --fast-recovery`
on a monitored control network. Studio configures the hosts. Only the
operator selects short leases. Run
`python3.12 -B tests/online/recovery_deadline.py "$BUILD_ROOT"` to check
two direct transfers and two with the bad gameplay profile, seed 54000.
Time runs from before primary termination to the first new agreement.
The default six-second lease alone can exceed this budget.

### On-demand battle workers

Install one agent per preconfigured process slot on a trusted host. The agent
starts an existing battle binary when Online assigns a match. It accepts no
executable, shell command, filesystem path or port from control requests.
Slots are independent. This example starts a development slot on loopback.
Generate three separate key files with the existing battle key generator.
Online uses the controller key for probes and the server key to issue tickets.
Keep the worker control key local to the agent and its child process.

```sh
python3 tools/online/worker_agent.py --port 28101 --worker-port 28102 \
  --battle-port 28100 --public-address 127.0.0.1:28100 --loopback \
  --worker-binary "$BIN/aiverse_server" --capacity 2 --idle 60 \
  --control-key-file "$CONTROL_KEY" --worker-key-file "$WORKER_KEY" \
  --server-key-file "$SERVER_KEY"
```

Register the game address and **agent** endpoint (28101 here) in the fleet
queue. Never register the child's private control endpoint (28102). For a
remote host, omit `--loopback` to expose game UDP, set the reachable game
address consistently on both sides and use a private authenticated tunnel
forwarding the agent's loopback TCP endpoint to the operator and matchmaker.
The agent always binds locally. The child's `--control-loopback` keeps its
own signed control endpoint local even when the game port is public.
Run the agent under an OS supervisor with child cleanup. Avoid overlapping
ports and keep keys outside game builds.

Send a signed command through the local or forwarded agent port:

```sh
python3 tools/online/worker_agent.py --port 28101 --control-key-file "$CONTROL_KEY" --command status
```

| Command | Behavior |
| --- | --- |
| `worker-start` | Resume admission and prewarm one process. The idle timeout still applies. |
| `worker-stop` | Pause admission, wait for running matches and clients to leave, then stop the process. |
| `worker-auto` | Resume on-demand admission without starting an idle process. |
| `status` | Read worker state, capacity, running matches and process metrics when available. |

Online fills warm slots first by utilization and starts a cold slot when no warm
capacity remains. Scaling follows complete match requests, so waiting solo players
do not launch a server. Studio's **Drain** excludes a node from new allocations.
The agent retires an unused process after the idle timeout. Its separate command
pause lasts until resume or agent restart. A stopped agent cannot protect a live
match. Drain before shutting down the agent itself.

Studio Online and `online_fleet_status` expose optional `worker`, `cpuTenths`
(tenths of a percent) and `rssKiB` fields. The agent reads the child process
using the system ps utility at most once per two seconds. CPU averaging follows
the host OS. A negative value means unavailable. These are process statistics,
not host totals. Built-in fixed servers still report their original fields.
Outstanding reports buffered during retirement are held in memory. Agent
configuration, pause state and live matches are not migrated between hosts.

GPU-TWIN: exempt — process supervision and I/O only.
SIMD: exempt — process lifecycle and signed control I/O.

## Managed local battle servers

Studio > Online > Lobby settings > Dedicated servers > Enable pool saves `managed: true`
on that queue. Restart Online to apply. Keep the existing allocation (game, map, tick rate)
and remove external servers first. This also works without parties. MCP authors can pass
`managed` in an `online_server_config_set` queue, or read `online_rooms_get` and call
`online_rooms_set` with `queueId`, boolean `managed` and `expectedRevision` alone.
The operator supplies keys and binaries. A project cannot select executables or ports.

For a local test with an existing config and two distinct key files, run

```sh
python3 tools/online/server.py --db online.sqlite serve --config online/online.json \
  --battle-tool "$BIN/aiverse_battle" --server-key-file server.key --control-key-file control.key \
  --worker-binary "$BIN/aiverse_server" --worker-count 2 --worker-port 28000 \
  --worker-capacity 4 --worker-idle 60
```

All managed queues share one loopback pool. The example reserves UDP 28000 and 28002
for matches and TCP 28001 and 28003 for signed control. Allow 1-16 processes, 1-64 matches
each and 1-86400 idle seconds. The matchmaker prefers the least occupied available worker,
starts one when needed and keeps requests waiting at capacity. Normal queue expiry applies.
The first allocation can require another poll while the listener starts. Idle workers exit.
A local worker awaiting signed confirmation of a restore stays reserved until the
supervisor resolves that allocation or recovery expires. A dead worker is still removed.
Use externally configured servers for remote clients.

### Lockstep worker recovery

In Studio select a lockstep queue in Online > Dedicated servers and enable the pool.
The Checkpoint recovery badge appears automatically. Use at least two workers for a spare
endpoint. Managed authoritative queues keep the fresh match policy. For MCP use the
same revision-checked hosting edit as above.

The relay confirms inputs. ECS runs on the lockstep clients. About once per second the
supervisor asks each managed lockstep relay for a signed `checkpoint`. It retains the
original allocation, seed, match identity, elapsed time, last agreed checksum and input
history through that tick. A signed `allocate` on a replacement process supplies the
original match with its checkpoint. The supervisor issues fresh tickets for the same
players, slots and teams. Unconfirmed actions and progress after the checkpoint can be lost.

The regional recovery regression exercises two native Online hosts on loopback. It signals transport loss after the first agreed checksum and checks the replacement tickets through the original HTTP requests.

With `autoJoin` enabled the game client polls the original request during transport
reconnection. It uses the new ticket once the endpoint is ready. Custom clients can poll
`OnlineClient::pollMatch`, read `managedLockstep`, `restoreTick` and the decimal string
`restoreHash` in the reply and use `net::joinBattle`. Keep ticket text private.
`RollbackSession::checkpoint(tick, hash)` returns a locally confirmed snapshot from the
last two checksum intervals. Pass it to `NetClient::enableRecovery` with match ID, seed and
hash before attach. Missing or mismatched state falls back to replay from tick zero.
The ECS world, RNG and pending commands use the existing Simulation snapshot path.

The pool is local and checkpoints are in memory. The supervisor accepts progress observed
within five seconds, up to 10000 commands, 400000 encoded bytes and 1000000 ticks.
Restoration waits up to 60 seconds for capacity, then expires the requests without rating.
Without a recent usable checkpoint, failure voids the match without Elo and eligible players
requeue for a fresh match. No checkpoint is exported for paused, concluding, desynced or
custom system-input simulations. Supervisor loss, hung workers and cross-host replication
are outside this recovery path.

GPU-TWIN: exempt — process supervision, signed control I/O and queue lifecycle.

## Authoritative world handoff

For persistent Actor projects, use `aiverse_actor_server` on both hosts. This path uses
`net::authority::Server` and the unified checkpoint and write-ahead log (WAL) for
finalized simulation ticks. The Online battle pool above runs its own relay protocol.
It does not start Actor authorities.

### Prepare a transfer

1. Enable `regionOwnership` in the saved project rules. Create or inspect a world in
   Studio under World persistence > Overview. The Authority handoff section prepares
   launch commands using the world UUID, original seed and inspected tick.
   MCP `world_save_status` and `world_save_checkpoint` return these as
   `handoff.worldId`, `handoff.seed` (decimal text) and `handoff.minimumTick`.
   Perform maintenance with both servers stopped.
2. Install compatible builds and identical project content on both hosts. Give them
   access to the **same private world directory** on storage with coherent file locks,
   durable flush and atomic file publication across machines. A replicated folder
   or independent copies cannot enforce one writer. Never remove the session lock.
3. Set `PROJECT`, `SHARED_WORLD`, `WORLD_ID`, `SEED`, `MIN_TICK` and a future
   `CUT` from the inspected world. Start the owner first. This example uses local
   listeners, suitable behind a separately managed gateway.

```sh
aiverse_actor_server --loopback --project "$PROJECT" --world-dir "$SHARED_WORLD" \
  --world-id "$WORLD_ID" --world-seed "$SEED" --world-min-tick "$MIN_TICK" \
  --world-checkpoint-ticks 300 --world-handoff-tick "$CUT"
```

4. Once the owner is listening, start the standby on the other host. Choose a wait
   long enough to reach the cut. For planned transfer use the cut as the minimum.
   For crash takeover use the last acceptable durable tick instead.

```sh
aiverse_actor_server --loopback --project "$PROJECT" --world-dir "$SHARED_WORLD" \
  --world-id "$WORLD_ID" --world-seed "$SEED" --world-min-tick "$CUT" \
  --world-standby-seconds 120 --world-checkpoint-ticks 300
```

The owner stops after publishing the handoff checkpoint, including any asynchronous
write receipt. The standby waits up to 1-86400 seconds for exclusive access, then
reopens the checkpoint and replays complete WAL frames under the lifetime lock.
No listener opens before content admission and the tick floor check. Missing manifests,
wrong UUID or seed, incompatible content, invalid WAL and lost lock races fail closed.
Use the normal admission file and audience on both hosts for authenticated sessions.
Route clients manually or configure automatic failover below. Transport connections,
admission files, pending input outside a committed tick and arbitrary unregistered
components are not transferred. This does not handle a partitioned lock service.

Native restart metadata v2 records each seat controller in checkpoints and WAL frames.
Upgrade both servers before writing v2. Older binaries cannot read it. When reading
v1, the engine assumes a human in slot one and computers in later slots. Custom
assignments were absent in v1 and must be checked before admitting players.

For verification compare the portable checkpoint bytes at the same tick, UUID and
retention settings. The process checksum can include local ECS handles remapped on load.
See `tests/actor/authority_handoff.py` and `authority_world_persistence`.

GPU-TWIN: exempt - host coordination and durable I/O only.

### Automatic client failover

Studio World persistence > Overview > Authority handoff generates commands for a
local actor project with an existing verified save. Choose **Recover on owner loss**
for a warm standby or **Transfer at tick** for a scheduled cut. A planned standby
rejects an earlier recovery if the owner dies before the chosen tick. The crash
mode uses the verified save tick as its minimum. Start the owner, wait for the
listener, then launch the standby and client. The wait timeout limits standby
lifetime before takeover. Restart an expired standby under your supervisor.

For example, with local UDP listeners on 27100 and 27200, use the same UUID as
both servers. The server also reserves the following port for WebSocket.

```sh
AiverseGame --project "$PROJECT" --connect udp://127.0.0.1:27100 \
  --standby udp://127.0.0.1:27200 --world-id "$WORLD_ID" --failover-ms 3000
```

With a live primary, the standby only waits for the exclusive world lock. A
network outage alone cannot promote a second authority. Configure trusted
endpoints, identical content and world seed. UUID and content checks identify
the save and project, they do not authenticate a remote server. Use a protected
network and authenticated admission for real players. Both endpoints must accept
the same audience and map each principal to the same seat. Supply
`--session-token-file` for the client and refresh it externally when needed.
The game rereads it on each dial. Use anonymous loopback for one player only.

Native hosts call `net::authority::Client::enableFailover(worldId, silenceMs, dial)`
before polling. The optional world hello requires an upgraded persistent server.
Ordinary clients still use the original hello. On close or 500–60000 ms without
an accepted snapshot (default 3000), the client stops submitting input, clears
delta history and discards unconfirmed actions. The game alternates addresses
with a 250 ms pause before each attempt. A failed dial can return null. Recovery
requires a newer tick, the original assigned slot and a nondecreasing input
acknowledgement. Input numbering resumes from the new snapshot. The client keeps
retrying while running. This does not provision servers, renew tickets, or
transfer an active connection. The Online lockstep pool has its own recovery path.

GPU-TWIN: exempt — network connection lifecycle and wall-clock timers.

### Local authority pool

In Studio open **World Persistence**, inspect an existing actor save offline and
choose **Overview → Local authority pool → Recover on owner loss**. Pick two UDP
ports from 1024 through 65534, leaving the following port free for each WebSocket
listener. **Start managed pair** launches the local owner. After its first tick
report the host launches a reserve. Use the displayed client command with the
saved project. **Restart** on an active worker deliberately transfers ownership
when a healthy reserve exists. **Stop pair** disables replacement for both
workers. Wait until the pair disappears before running offline maintenance.
Reinspect the save for current metrics after stopping.

The host embeds `editor::AuthorityPools`. The workspace owns up to four pairs
across open projects. Return to the originating project to manage its pairs.
The server executable is a fixed sibling of the host. The supervisor uses
argument arrays and opens loopback listeners only. This is a local trusted
development setup with anonymous seats, suitable for a single test client.
Use the separate manual commands for protected deployments. macOS and Linux
builds with the authority worker support process control. Status reports
`available=false` on unsupported hosts. Each standalone MCP process and Studio
workspace owns its own pool. Closing the host ends supervision and workers check
their parent. Restarting the host requires starting the pairs again.

Use the same attached workspace for these MCP calls. Replace the sample values
with the selected world's verified handoff parameters and returned pool ID.

| Operation | Example arguments |
| --- | --- |
| `world_save_pool_start` | `{"world":"00000000000000000000000000000001","seed":"1","minimumTick":0,"primary":27100,"standby":27200}` |
| `world_save_pool_status` | `{}` |
| `world_save_pool_restart` | `{"id":"1","port":27200}` |
| `world_save_pool_stop` | `{"id":"1"}` |

Start returns an asynchronous receipt. Poll for one `active` worker with advancing
finalized ticks and one `standby` before testing failover. Both roles require
the existing exclusive world lock for simulation. A stopped or crashed worker
rejoins as reserve after the peer takes over. The host checks for missing reserve
reports after eight seconds and stalled active ticks after fifteen. It allows
five seconds for graceful exit before forcing termination. Each slot backs off
for 1, 2, 4 and 8 seconds, then stops at five consecutive short failures. Review
the last stop reason, world parameters and port availability before retrying.
A busy filesystem or slow recovery can trigger timeouts. Corrupt WAL data
still requires operator intervention. No remote deployment, host redundancy,
network partition recovery or persistent pool scheduling is provided.

GPU-TWIN: exempt — local process management and health timers only.

## Parties

A party is a group of players who play and talk together. It lives on the server, so it survives restarts and works
across devices; one account is in at most one party.

| Request | What |
|---|---|
| `POST /v1/party {compatibilityKey}` | create a party (leaves the current one); the caller leads it |
| `POST /v1/party/join {code, compatibilityKey}` | join by the 8-character code the leader shares (case-insensitive); 409 `party_full`, 409 `party_busy` while the party is queued, 404 for an unknown or changed code |
| `GET /v1/party` | the party: `party, leader, code, maxSize, voice, members [{account, display, leader, ready}]`, and `request {request, queue, state}` once the leader queued it |
| `POST /v1/party/ready {compatibilityKey}` | update this member's build key (after an update or another map) |
| `POST /v1/party/leave` | leave; the oldest member leads next; the last one out closes the party |
| `POST /v1/party/kick {account}`, `/promote {account}`, `/code` | leader only: remove a member, hand over the lead, new code (the old one stops working) |
| `POST /v1/party/voice` | a voice ticket for the party's room: `{party, room, relay, ticket, expiresInSec}` |

**Queueing together.** The leader's `POST /v1/match/queue` queues the whole party; a member gets 403 `denied`. Every
member's compatibility key must equal the leader's (409 `party_not_ready` lists the others), and the party must fit one
team (422 `party_too_large`). Each member gets its own request (the same batch), finds it through `GET /v1/party` and
polls it like a solo request; each receives its own ticket. The matchmaker treats the party as one unit: it is seated on
one team, its rating is the members' average, and teams are filled biggest unit first onto the weakest team that has
room (solo-only matches keep the snake order). One member cancelling or not polling for 30 s takes the whole party out of
the queue, and nobody can join a queued party.

### Public rooms

In Studio open Online → Lobby settings. Save the project configuration and restart the online server.
For example, set `"parties": {"maxSize": 6, "publicRooms": true}` in `online/online.json`.
Public discovery defaults to off. Private codes keep working. Read `online_rooms_get {}` first,
then call `online_rooms_set` with `maxSize` (2–64), `publicRooms` and the read revision as
`expectedRevision`. Reload before retrying a conflicting edit.

Authenticated requests use the existing party and matchmaker. The leader publishes a ready party
with `POST /v1/party/listing {queue}` (empty queue withdraws it). The leader polls
`GET /v1/party` to renew the 30-second lease. Queueing, leadership changes and server restart
invalidate listings. The underlying party is persistent. `POST /v1/party/browse {queue, compatibilityKey}`
returns up to 50 compatible open rooms with opaque room ID, queue, display name, size and capacity.
Capacity is the smaller of maxSize and teamSize. Solo queues cannot host parties.
`POST /v1/party/enter {room, compatibilityKey}` rechecks availability. Refresh after a stale result.
Invite codes and account IDs stay out of the directory.

In C++ use `OnlineClient::setPartyListing`, `browseRooms` (read `Reply.data["rooms"]`) and
`enterRoom`. Read `party().listingRoom` and `listingQueue` for current publication.
In Lua the leader calls `online.setPartyListing("squad", callback)`. Another player can use

```lua
online.browseRooms("squad", function(reply)
    if reply.ok and reply.rooms and reply.rooms[1] then
        online.enterRoom(reply.rooms[1].room, onJoined)
    end
end)
```

The leader queues the group through the existing match flow. These endpoints use Online
battle tickets. They do not issue Place tickets.

GPU-TWIN: exempt — lobby control and network I/O.

**Voice.** All members get tickets for the same room on the same relay (the room picks the relay), so they hear each
other outside matches; inside a match the match server's voice takes over (lobby and team voice, `docs/voice-chat.md`).
Tickets are match tickets sealed for the relay's key with `voiceCompatHash()`: a battle server never accepts them, and
the relay never accepts a battle ticket. The game client joins the room by itself when game.json has `voice` and
`online.partyVoice` is not false: `OnlineHost` fetches the ticket (and a new one before it expires) and hands it to the
client's voice (`ClientVoice::setPartyTicket`), which connects over secure UDP and reconnects with the latest ticket.
Browsers have no UDP, so web clients have party voice only through a match server.

## Lua

The game client opens the `online` table when its UI Lua starts (`engine/net/online/OnlineLua.h` lists every function).
The session and the device secret are kept in the player's data folder (owner-only files, `online-session.json`,
`online-device.txt`); a session is sent only to the URL it was issued by.

```lua
online.signIn(function(r) if not r.ok then game.notice(r.detail) end end)
online.save("progress", game.encode(state), function(r)
  if r.code == "conflict" then online.load("progress", merge) end
end)
online.leaderboard("rating", 20, function(r) show(r.entries, r.me) end)
online.queue("duel", {map = "duel"})
game.on("online", function(e) if e.event == "matched" then showVersus(e.players) end end)
```

```lua
online.createParty(function(r) if r.ok then showCode(online.party().code) end end)   -- leader
online.joinParty(codeFromFriend, function(r) if r.code == "party_full" then game.notice("full") end end)
online.queue("squad")            -- the leader queues everyone; members get the same "matched" event
game.on("online", function(e) if e.event == "party" then showMembers(e.members, e.leader) end end)
```

Callbacks get one table: `ok`, `status`, `code`, `detail` plus the reply fields. Events: `session` (signed in or out),
`matched` / `queue` (match state changed), `joinFailed` (the ticket was refused: `reason`), `party` (members, leader,
code or the party's queue request changed; no `party` field once the player is out of a party). The host re-reads the
party every 3 s while the player is in one. `online.partyVoice(fn)` tells where the voice room is (relay, room); the
ticket itself stays in C++.

## C++

```cpp
#include "engine/net/online/Online.h"   // link AIVERSE::online
online::OnlineClient online("https://play.example.com");
online.onSession = [](const online::Session& s) { secureStore(s.toJson()); };
online.signInGuest(deviceSecret, [](const online::Reply& r) { /* r.ok(), r.code, r.data */ });
if (auto save = online::cloudSaveFromSimulation("slot1", sim.serialize(), buildId)) online.storeSave(*save);
online.joinQueue("duel", net::compatibilityKey(version, protocol, "duel"));
// every frame on the UI thread:
online.pump();
if (auto ticket = online.matchTicket()) net::joinBattle(ticket->encode(), options, &why);
meta::RemoteBackend metaBackend(online.metaTransport());   // the meta service with the same session
online.createParty(compatKey);  online.joinParty(code, compatKey);  online.refreshParty();   // party(), every 2-5 s
online.partyVoiceTicket([](const online::Reply& r, const online::VoiceTicket& t) {
    if (r.ok()) relay = std::make_unique<voice::VoiceRelayClient>(net::connectSecure(*t.decode()));
});
```

`OnlineClient` never runs in simulation ticks and touches no ECS state. Redirects are refused so the bearer token cannot
be forwarded to another host. It is network I/O and control code with no bulk computation, so it has no GPU twin.

## Running it in production

The reference server binds 127.0.0.1, handles one request at a time and keeps everything in one SQLite file. Before
players use it: TLS termination in front (reverse proxy, `--public-origin` for browser clients), rate and connection
limits per address, backups of the database, monitoring, and secret handling for the server and control keys. The
meta service part starts one native process per request (`docs/meta-service.md`). The HTTP protocol above is the
contract; a production backend can implement it on other storage and keep the engine client and Lua unchanged.

## Verification

- `tests/online/online_backend_test.py` (CTest `online_backend`): starts `aiverse_server` with battle and control
  ports, the online server with the meta service, and runs `aiverse_online_tests`: config validation, HTTP limits,
  accounts and linking, throttle, saves with conflicts and the numeric-mode rule, lockstep queue refusing a float key,
  real allocation and tickets opened with the server key, results to ratings and the leaderboard, client score policy,
  the meta service through the same session, the Lua table, and battle reports through a signed control channel.
  Parties: codes, leader-only queueing, readiness and size checks, members adopting the party request, cancel by any
  member, leader tools, voice tickets for one room that a real `VoiceRelayServer` admits (both members get a member id
  in the same room), the `OnlineHost` party voice hook and Lua table; in process with a fake clock: party seating on one
  team where snake order would split it, a silent member expiring the party, leadership hand-over, size limit, schema
  migration 1 -> 2.
- `tests/online_mcp.py` (CTest `online_mcp`): the MCP operations on a copied project.
