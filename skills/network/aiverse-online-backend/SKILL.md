---
name: aiverse-online-backend
description: Give an AIVERSE game a ready online backend - player accounts, cloud saves with the numeric-mode mark, leaderboards, matchmaking that hands out battle tickets and parties with their own voice room - using the reference server, the engine client and the Lua online table.
---

# Online backend

For regional lockstep fleets set optional `region` per node in Studio Online
or `online_rooms_set`. Only label public game addresses. On trusted native
clients run `online.probeRegions(queue, callback)` before ready or queue.
Keep queueing on failure. All players need fresh measurements for group
ranking. Verify the gameplay UDP path separately from control RTT. See
[regional placement](../../../docs/online-backend.md#regional-placement).

References: `docs/online-backend.md` (guide and HTTP protocol), `engine/net/online/Online.h` (C++ client), `engine/net/online/OnlineLua.h` (Lua `online.*`), `tools/online/server.py` (reference server), `docs/meta-service.md` (leaderboards and the meta game), `docs/battle-net.md` (battle servers and tickets), `docs/lockstep.md`.

1. Reuse, do not rebuild. Leaderboards, profiles, chat and economy are the meta service; tickets are `engine/net/MatchTicket.h` (`aiverse_battle ticket`); battles run on `aiverse_server --battle-port ... --control-port ...`. The online server only adds accounts, cloud saves and the HTTP matchmaker on top. Never write a second leaderboard, ticket format or battle allocator.
2. Project settings: `online_project_set {url, protocol, map, autoJoin}` writes `game.json` `online`. The URL is `https://` (plain `http://` only for localhost tests). `online_project_get` shows the compatibility key this build sends and whether lockstep queues are allowed.
3. Server configuration: `online_server_config_set {queues, leaderboards, saves}` writes `online/online.json` and `online/meta-service.json` from the project. Lockstep queues are refused unless `simulation.numericMode` is explicitly `deterministic` (`lockstep_project_set {mode: "lockstep", setDeterministic: true}`); server-authoritative games use `mode: "authoritative"` and may stay float. A queue with `board` puts each player's rating on that leaderboard after every rated match.
4. Run it: `aiverse_battle keygen` twice (server key, control key), start the battle servers with those keys, create a credential for game servers with `server.py --db online.sqlite authority NAME`, then `server.py serve` with the command `online_server_config_set` returns. Behind the internet put TLS (reverse proxy) and rate limits in front; the reference server binds 127.0.0.1.
5. Game UI (Lua): `online.signIn()` (guest bound to the device), `online.register(name, password)` links the guest; `online.save(slot, data)` / `online.load(slot, fn)` with automatic revision tracking (a `conflict` code means another device saved first: load, merge, save again); `online.uploadMatch(slot)` / `online.downloadMatch(slot)` move the saves of the game's match files; `online.leaderboard(board, fn)`; `online.queue(queue, {map=})` then the `matched` event, and the client joins the battle by ticket. Results come as `game.on("online", fn)` events and callback tables with `ok`, `code`, `detail`.
6. Native code: link `AIVERSE::online`; `OnlineClient` completions run in `pump()` on the UI thread, never in simulation ticks. Persist `Session` through `onSession` in secure storage; the token is a secret. `saveReadable` is the save rule: a float build reads deterministic saves, a deterministic build refuses float ones (`loadSave` answers code `numeric_mode`).
7. Trust: player clients never submit match results or rated scores. Game or battle servers report results with an authority credential (`POST /v1/match/<id>/result`), or the battle server's own reports are collected. Only boards with `clientScores` accept scores from players; say so to the user when enabling it.
8. Parties: `online_server_config_set {parties: {maxSize}, voice: {relays: ["host:port"]}}`; run `aiverse_voicerelay serve --key-file relay.key` and the online server with `--voice-tool aiverse_voicerelay --voice-key-file relay.key`. Lua: `online.createParty()` (show `online.party().code`), `online.joinParty(code)`, the leader's `online.queue(q)` queues everyone onto one team (all members need the same build: `party_not_ready`; party must fit a team: `party_too_large`); `party` events carry members. With game.json `voice` the client joins the party voice room by itself outside matches (`online.partyVoice=false` turns that off). Web clients have no party voice (no UDP).
9. Verify with CTest `online_backend` (real battle server allocation, tickets, Elo, leaderboard, Lua) and `online_mcp`; report what ran against the reference server versus a production deployment.

For remote lockstep battle servers use Studio Online > Lobby settings > Remote servers.
Read online_rooms_get, then online_rooms_set with queueId, expectedRevision and fleet
(a list of {id,address,control,drain,region?,recovery?} entries). Only use trusted operator endpoints.
Use online_fleet_status for match load, capacity, clients and control latency. A stale
snapshot is not proof of a stopped node. Drain before removing, wait for zero matches.
Use fleet=[] to pause placement and managed=false on an empty fleet to return to game hosting.
Restart Online on hosting mode changes. Live edits to existing fleets require the matchmaker
to read the updated online.json and Studio to see its sibling fleet-status.json.
For regional lockstep failover, enable recovery on at least two updated nodes in
one queue with distinct game and control addresses. Keep clocks within one second,
monitor renewal load and enable autoJoin. Test a relay crash, a lost restore reply
and lease expiry. Keep one Online writer with the same SQLite database, game and keys.
Schema 3 persists fresh remote checkpoints and fences old leases before restoring
on a spare. Verify checkpoints and recovering counts in online_fleet_status. Test
restart with connected peers and invalid records. Local pools remain memory-only.
Use `serve --fast-recovery` only with warm spares, synchronized clocks and
a measured low-latency control network. Test actual clients using
`tests/online/graphical_recovery.py "$BUILD_ROOT" --profile 4g --max-seconds 5`.
Check that both local simulation start ticks match the restore tick. The
deadline includes the first fresh agreed checkpoint. Slow control paths
should keep the default lease duration.
See [regional recovery](../../../docs/online-backend.md#regional-lockstep-recovery).

For demand-based remote capacity, run tools/online/worker_agent.py per preconfigured slot.
Register the forwarded agent control port in the fleet. Keep the child control port private.
Use distinct controller, ticket and local worker keys. Check online_fleet_status for worker,
cpuTenths and rssKiB. Use worker-stop to pause and drain, worker-auto to resume demand or
worker-start to prewarm. See docs/online-backend.md for commands and trust boundaries.
Validate with online_backend and online_mcp before deployment.

For local dedicated workers enable the pool per queue in Studio Online or use online_rooms_set with
queueId, managed and expectedRevision. Remove external endpoints first. Supply --worker-binary,
battle tool and both key files at serve time. Managed lockstep uses signed input checkpoints and
verified ECS snapshots. Keep autoJoin enabled for ticket refresh during reconnection. With manual join,
poll the original request and use the fresh ticket for the same match. Without a recent checkpoint
eligible requests requeue for a fresh match. See docs/online-backend.md.

For opt-in discovery open Studio Online → Lobby settings or read online_rooms_get and pass its revision
as expectedRevision to online_rooms_set with maxSize (2–64) and publicRooms. Restart the server.
Publish with setPartyListing(queue), renew from the leader within 30 seconds, browseRooms and enterRoom
using matching build/map keys. Use an empty queue to withdraw. Never expose private invite codes.
See docs/online-backend.md for callbacks and capacity rules.

Runtime: `AIVERSE::online`, `aiverse_online_lua` (game clients). Studio: Online backend panel (gameplay group). MCP: `online_project_get`, `online_project_set`, `online_server_config_set`, `online_server_config_get`.
