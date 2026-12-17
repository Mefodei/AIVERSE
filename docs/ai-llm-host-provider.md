# AIVERSE AI LLM — local provider host integration (stage 6e1)

This is a host-only optional adapter, not an ECS system or a second planner.
The deterministic bridge still owns request IDs, expiry, context and recorded
reply admission. Ollama is the initial provider; another process may implement
the same strict spool protocol. No Python or HTTP dependency in the simulation.

## Components

- `BehaviorLlmHostPump.h`: bounded per-completed-tick request export and
  completion routing. Explicit sorted fixed actor scope (max 32), monotonic
  host session, one export attempt and one completion per request. A new
  session is required on rollback, load, scope/project/authority change or
  replay transition; a decreasing tick also fails closed.
- `BehaviorLlmSpoolTransport.h`: host-side private fresh spool directory,
  bounded pending queue (default 8, max 32), deadline (default 30 seconds),
  atomically published request and reply files. Exact job/session/actor are
  retained only by host. Poll drops malformed/late replies. Cancellation
  removes the job directory, preventing late publication; it does not
  forcibly interrupt a worker's already running inference.
- `tools/ai-llm-ollama-worker.py`: Python 3 standard library only, one worker
  per spool, loopback /api/chat, structured choice enum, no tool calls,
  no proxies or redirects, bounded bytes and subprocess wall-clock deadline.
  Valid request + provider failure returns explicit abstention (choice 0).
  No actor identity, request ID or fingerprint sent to model. The trusted
  wrapper attaches request identity to the validated choice.

## Host owner wiring

Create the spool under a private trusted directory outside project assets.
In 5.0, `AiLlmHostTransport` is a C++20 concept. Provide `enqueue(job)`,
`poll()` and `cancelSession(session)` on the host transport. Remove base
inheritance and override specifiers. Use `AiLlmHostPump<Transport>` for a
member or let the constructor deduce the type for a local variable.

The path must not exist; keep transport and pump alive in that order. The
owner must install the existing reply-command decoder with a collision-free
command type and authenticate server-owned player-zero inputs through its
canonical recorded command ingress. Do not expose that command to clients.

```cpp
#include <aiverselib/BehaviorLlmSpoolTransport.h>
#include <aiverselib/BehaviorLlmHostPump.h>

// Application code, outside the deterministic simulation step.
// Example path must be fresh; parent directory already private.
aiverse::lib::AiLlmSpoolTransport transport(privateSpoolPath);
aiverse::lib::AiLlmHostPump pump(transport);
pump.reset(sessionGeneration);

// At a completed authoritative barrier, using owner-supplied callbacks:
auto report = pump.pump(sim, sortedAuthorizedActors, reservedReplyCommand,
    futureExecutionTick, isAuthoritative, isReplay,
    authorizeExport, describeApprovedCatalog, submitRecordedSystemCommand);
```

The submit callback returns true only after successful admission into the
existing recorded future command stream. It must not directly apply a
command. The export callback checks current scope and disclosure; the catalog
callback provides only approved labels. Do not export raw ECS, personal data,
secrets or arbitrary text. No automatic SDK/provider setup.

Start the sidecar after the host has created its private directory:

```sh
python3 tools/ai-llm-ollama-worker.py \
  --spool /path/to/private/fresh-host-spool \
  --model YOUR_INSTALLED_LOCAL_MODEL --timeout 20
```

Use a genuinely local installed model and disable any cloud forwarding in
the Ollama server configuration if local-only inference is required. The
worker connects only to 127.0.0.1 (default port 11434); it cannot guarantee
what a separately administered local server does with its input. The first
adapter targets trusted POSIX local hosts; Windows filesystem ACL and
deployment acceptance are pending. Keep the spool private, never point it at
an existing/shared directory; terminate the worker before replacing the
host. A crash may leave a stale private spool; use a new directory next run.

## Protocol

Each job directory is named job-N, with an atomic request.json from the host,
renamed working.json by the single worker. The worker writes reply.tmp and
renames it to reply.json. The host validates the bounded JSON against its
retained exact AiLlmRequest, then routes a recorded future Command. Removing
a job invalidates publication; no job ID is reused within a transport.
The model sees only the approved purpose, facts and options, with choice 0
for abstention. It cannot define executable actions or generate dialogue
text. Host session and fingerprint are correlation, not authentication.

Reference: https://github.com/ollama/ollama/blob/main/docs/api.md
(structured output and non-streaming chat).

## Acceptance and next

Source only; no live Ollama request, host build, integration run, security
audit or deterministic replay acceptance yet. The pump is an opt-in host
API, not automatically installed in GameClient, server, Studio or Gather
Lab. Stage 6e2 binds actual dialogue/strategy observations and bounded
recorded ingress in an existing authoritative host, with local AI fallback.

## Local authoritative community host (stage 6e2)
Stage 6e2 source: opt-in real community dialogue uses a bounded curated snapshot (trust, sociability, authorized firsthand delivery-memory counts and legal authored choices), one pending request, stable observation revision, deterministic expiry and local dialogue fallback. Valid recorded reply biases existing Dialogue scoring; current permissions and Narrative owner still govern dispatch. Dedicated local authoritative headless host pumps Ollama spool outside simulation and submits only scoped future player-zero reply commands into the existing recorded stream; replay mode has no provider. Network server integration and acceptance pending.

Default rules set community.llmReplyTicks=0. Copy rules.json to a new file beside it and set nativeModules[0].config.community.llmReplyTicks to 600 (30 simulated seconds at 20 Hz); do not change the file during recording/replay. The shipped planning cap llmBridge=128 and tickCredits=93964 already cover this optional feature. Use an installed local Ollama model. Build with AIVERSE_BUILD_HEADLESS=ON on macOS/Linux:

```sh
cmake --build BUILD_DIR --target aiverse_community_llm_host -j
BUILD_DIR/aiverse_community_llm_host --live /absolute/path/rules-llm.json /absolute/path/maps/gather.json /private/path/fresh-spool /absolute/path/community.rpl 3000
```

In another terminal, after the host prints its spool path:

```sh
python3 tools/ai-llm-ollama-worker.py --spool /private/path/fresh-spool --model YOUR_INSTALLED_LOCAL_MODEL --timeout 20
```

After the run, use the same binary and original exact authored files:

```sh
BUILD_DIR/aiverse_community_llm_host --replay /absolute/path/community.rpl
```

The host paces only the waiting speaker's simulated deadline at 20 Hz and runs other periods without pacing. It is a standalone local demonstration with no socket listener and no command sink. Model startup should precede the run. The existing worker supports one structured choice, not arbitrary dialogue text. If unavailable, stale or abstaining, local Dialogue chooses; other NPCs continue normally. No actual run or replay verification yet. General authenticated network/server ingress, strategy advice, generated text, UI and provider performance remain pending.

### Optional strategy advice (stage 6e3)
Stage 6e3 source: opt-in LLM strategy requests run during an already accepted GOAP gather trip without blocking gameplay. Authorized historical firsthand success/failure counts and curiosity inform a choice between two authored resource preferences. A recorded reply may cache a model-bound, expiring advisory preference for a later unscored trip; it can only select a current validated Creativity plan and never overrides Evolution trials or GameCore admission. Dialogue takes precedence over pending strategy; both share the existing per-actor bridge and monotonic request sequence. Local headless host routes both catalogs; network host and acceptance pending.
Set `nativeModules[0].config.community.llmStrategyTicks` to 600 in a separate authored rules copy to enable strategy advice. Default is zero. The fixed first speaker must use creative definition 4; existing llmReplyTicks independently enables dialogue. Both use the same 128-credit cap. Only a known, externally approved two-node choice vocabulary is exported. Strategy request lifetime is 1–1200 simulated ticks; accepted preference expires after 3600 ticks. A request still pending when the trip ends or dialogue begins is cancelled. Local host paces pending inference at 20 Hz outside the simulation; a moving worker continues normally. No request waits for the model before movement or resource delivery. The host command stream records replies; replay uses no provider. No live execution or measured benefit yet.

### Dedicated lockstep server LLM extension (stage 6g1)
Stage 6g1 source: optional server-owned system input producer in the existing lockstep relay, with a reserved system command type, confirmed-only reference simulation, bounded catch-up, and canonical command history routing. Dedicated Gather Lab server extension runs the existing LLM host pump and private spool outside simulation, admits only the authored match/content and fixed speaker, and locks the starting scripted bot slot against peer commands. Reference checksum mismatch or producer failure disables external advice. No new wire protocol; clients and replays use recorded commands without model calls. This is server-authoritative advice ingress, not a fully authoritative thin-client world server. Acceptance deferred.
Build a project-native `aiverse_server` with `AIVERSE_BUILD_SERVER=ON` and `AIVERSE_CONTENT_DIR` pointing to Gather Lab. Use a dedicated server config whose `games` map contains only `org.aiverse.universal_ai.gather` and a nonempty `replays` directory. The exact server and client authored rules must enable `llmReplyTicks` and/or `llmStrategyTicks`; default remains zero. Set `community-llm.json` to `{"spoolParent":"/absolute/private/existing-directory"}` (owner-only permissions). Start:

```sh
BUILD_DIR/aiverse_server --config server.json --extension community-llm=community-llm.json
```

Start a match on `maps/gather.json`, seat 1 human and seat 2 bot, 20 Hz. After the server prints the fresh room spool path, start the existing Ollama worker in a separate process:

```sh
python3 tools/ai-llm-ollama-worker.py --spool /absolute/private/existing-directory/room-N --model YOUR_INSTALLED_LOCAL_MODEL --timeout 20
```

The extension supports one reference match at a time, max 6000 observed ticks, one outstanding spool job, at most eight catch-up reference steps per relay update and 256 cached checksum checkpoints. It uses exact data hashes, existing secure/normal match admission and the existing confirmed command stream. The reserved 0x7ffe command and player-zero commands are rejected from peer input frames; the scripted bot seat is protected once the producer starts. If an eligible match cannot start the producer, it falls back to original relay behavior and autonomous AI. Provider failure, reference step failure, or a reported checksum mismatch disables further advice; this can be triggered by an incorrect peer checksum (availability tradeoff, not authority to generate advice). The reference simulation is a bounded extra CPU cost; filesystem I/O and model work are outside ECS, but host polling and reference stepping occur on the server thread. No inference waits or sleeps in that thread. The lockstep relay still determines confirmed input and existing replay/arbiter behavior; it does not gain authoritative thin-client replication. No network test, security audit, real provider execution or performance measurement has been run.
