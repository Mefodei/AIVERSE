# Lockstep multiplayer module

Deterministic input lockstep for AIVERSE games: every machine runs the same simulation from the same confirmed
inputs, the server compares checksums, and replays are just the input log. The module packages what the engine
already had (rollback session, room server, replays, desync detection) behind one include and one CMake target,
and adds the numeric-mode guard, desync diagnosis, client recording and replay seeking.

Include `engine/net/lockstep/Lockstep.h`; link `AIVERSE::lockstep`. Skill: `skills/network/aiverse-lockstep`.

## Connection timing

`NetClient::rttMs()` uses the transport estimate when available. Browser
WebSockets do not expose control-frame timing, so the client also measures
the existing application Ping/Pong exchange. Only a complete reply for the
latest outstanding ping within its two-second interval supplies a sample.
The first measurement seeds the estimate. Later samples have weight 1/8.
Disconnecting clears the estimate. Both live and queued clock updates use
the same RTT as the lobby. The wire format and simulation state are unchanged.

## Match presentation

Local and network matches share view script setup and map lighting. The
network client loads the embedded view scripts with the assigned local slot
(zero for a spectator), attaches the read-only event collector and configures
map lights and shadow settings before the first frame. Ending the match
clears the script VM, scripted UI, queued commands and canvas batches.
Host callbacks stay available for the next match.

## When to use it

| Game | Mode | Numeric mode |
|---|---|---|
| Many units, input-only networking, input replays, cross-machine checksums | `lockstep` | `deterministic` (required, explicit) |
| Server-authoritative action games, MMO-style worlds | `authoritative` (`engine/net/authority`, `engine/net/replica`) | float (default) or deterministic |
| Single player | none | float (default) |

Owner rule (2026-12-12): fixed point is optional and only lockstep needs it (`docs/numeric-mode.md`).

## Project setting

```json
{ "multiplayer": { "mode": "lockstep" }, "simulation": { "numericMode": "deterministic" } }
```

`checkProjectMultiplayer()` (`engine/net/lockstep/ProjectMultiplayer.h`) refuses `lockstep` unless
`simulation.numericMode` is `"deterministic"` **explicitly**: the project default is float. `aiversebuild` stops
on that error; MCP `lockstep_project_set {mode, setDeterministic}` and the Studio Lockstep panel set both keys.

## Pieces

| Piece | Where | What |
|---|---|---|
| Mode guard | `engine/net/LockstepMode.h` | float build: `RollbackSession` throws `LockstepModeError`, `NetClient::attach` reports `net.error.numeric_mode`, the server answers Hello with `ErrorCode::NumericMode`, `compatibilityKey` gets `|numeric:float` |
| Session | `engine/net/Rollback.h` | input delay, rollback window, prediction, checksums every `checksumInterval` ticks, `confirmedChecksums()` |
| Client | `engine/net/NetClient.h` | lobby, matchmaking, reconnect, late join, spectators |
| Server | `engine/net/server/Server.h` | confirms input per tick, desync detection, verdict re-simulation, `.rpl` replays |
| Replays | `engine/sim/Replay.h` (v2: numeric mode + build id), `engine/net/lockstep/MatchRecord.h`, `engine/sim/ReplayKeyframes.h` | record (server, client), verify, seek |
| Desync diagnosis | `engine/core/Hash.h` (`Hasher::section`), `Simulation::checksumSections`, `engine/net/lockstep/Desync.h` | per-section hashes, reports, diff |

## Rendering between network ticks

Use `RollbackSession::renderAlpha()` after advancing a network match, including
frames where no tick completed. The session owns elapsed time, rate and
drift correction. It steps the simulation directly, leaving the local
`Simulation::alpha()` clock untouched. The render fraction saturates at 1
during stalls or backlog and never feeds back into prediction or checksums.
A replayed tick consumes no extra wall time. GPU-TWIN: exempt — reading a
clock and selecting one visible follow target are host presentation control.

## Desync diagnosis

The server knows the tick of a desync, not the cause. Each game module marks parts of its `hashState` with
`h.section(name)` (and, at detail 2, `h.section(name, entity.packed(), 2)` per entity). A normal checksum ignores
the marks, so checksums and old replays stay valid. `Simulation::checksumSections(detail)` runs the same pass
split into those parts.

When the server reports a desync, the game client (`apps/client/Lobby.cpp`) replays its own confirmed recording on
the same machine to the desync tick and saves `desync/tick<T>-slot<S>.rpl` and `.desync` in the game's save folder.
Compare two machines' reports:

```sh
aiverse_headless --desync-diff a.desync b.desync          # exit 0 same, 1 differ, 2 not comparable
aiverse_headless --replay m.rpl --desync-report out.desync --at 4000 [--detail 1|2] [--with-state]
```

MCP: `lockstep_desync_report`, `lockstep_desync_diff`, `lockstep_replay_verify`, `lockstep_project_get/set`.
The differing sections are listed in hashing order (`game.unit #<entity>` at detail 2).

## Replays and seeking

- Server replays: `aiverse_server --replays DIR`; a desync replay has the `-desync` suffix.
- Client recording: `lockstep::recordMatch(sim, session, source, checksumInterval)` stops at the newest checksum the
  client sent, so it never contains predicted ticks and verifies bit for bit.
- Replay v3 records the numeric mode and `Replay::currentBuildId()`; deterministic replays play on any
  deterministic build of the same data, float replays only on the same build. Open v1 and v2 files in the original game version. See [migration](migration-5.0.md).
- Seeking: `ReplayKeyframes` keeps bounded `SimSnapshot` keyframes; the game client exposes Lua
  `match_files.seek(tick)`.

## GPU twin

Exempt (control / IO): hashing passes on demand, report comparison and snapshot bookkeeping
(`GPU-TWIN: exempt` comments in `Desync.h` and `ReplayKeyframes.h`). The simulation the module drives keeps its
own twins.

## MARKUP pause

A player's MARKUP pauses the whole match (LivePatch Stage 47, docs/markup.md "Multiplayer"). The client sends
`Msg::MarkupPause`; the server picks a stop tick past every client's reach (its horizon), confirms input up to it and
then freezes the match clock (`Match::frozen`). Every `RollbackSession` stops at that tick (`setStopTick`,
`atStop()`), so every player sees the same state, and every client shows "<name> opened MARKUP". Only the pausing
client resumes (`Msg::MarkupPause` 0); the server re-bases the clock at the stop tick. If the pausing client drops,
the pause becomes orphaned and any remaining player may take it over through its own MARKUP and resume. A client
that reconnects gets the current pause state with the resume delta. Older peers ignore both messages.

The pausing client may change the match in MARKUP (LivePatch Stage 50): its accepted live commands go to the server
(`Msg::LivePatchCommit`), which keeps them as the first input of the stop tick and relays them
(`Msg::LivePatchApply`); every client runs them at the stop tick before the match goes on, so checksums, replays and
the arbiter see the same commands. The server acknowledges them to the pauser; its resume waits for that.

## Limits

- The in-client desync report replays the match from tick 0 synchronously, once, on the desync frame.
- In-client playback of a network match from the replay slots is not wired; its `.rpl` verifies with
  `aiverse_headless` and `lockstep_replay_verify`.
- In a float build (4.1.0, `docs/numeric-mode.md`) the lockstep suites are disabled and the refusal is tested through
  `lockstepSupported(NumericMode::Float)` and the `lockstep_mcp` check of the build's mode.
