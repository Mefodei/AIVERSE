---
name: aiverse-persistent-world
description: Use AIVERSE persistent world sessions, durable ledger WAL, checkpoints, recovery, retention and independent backup forks.
---

# Persistent world

Use engine/world/PersistentWorldSession.h for genre-independent durable region ownership. The current implementation persists RegionEntityLedger only, not arbitrary ECS components or full gameplay state. Never claim a complete game save from this API.

## Workflow

- Create an existing private empty directory and supply a unique nonzero 16-byte world UUID. Call create(dir,uuid,initialLedger) or open(dir,uuid,maxCheckpointBytes,repairIncompleteTail).
- Check every result. Hold the session for the entire authoritative lifetime; do not unlink lock files or bypass the session using low-level writers.
- Call transactFinalized(callback) only at an authoritative finality barrier, never on speculative rollback ticks. Callback uses transaction methods only, returns false on refusal, and must not reenter or publish external side effects.
- On ambiguous write or rotation failure, stop simulation, close and recover. Never blindly retry a transaction.
- checkpoint(unusedIncreasingGeneration) rotates the WAL and retains older generations.
- backups(maxBytes,validate) lists metadata or performs expensive full verification. Metadata alone is not proof of recoverability.
- retentionPlan(policy) previews deletion; cleanupRetention(policy) removes eligible older pairs. keepPrevious is a minimum; maxBytes is a soft budget. Active and orphan files are protected.
- forkGeneration(generation,destination,newUuid,maxBytes) copies recovered ledger into an existing empty private directory. Original remains unchanged.

## Unified ECS checkpoint and WAL (experimental)

Use `engine/world/UnifiedWalSession.h` for the managed UWT1 session, not the ledger-only session above. Supply a private existing empty directory, unique nonzero UUID, checkpoint budget, three explicit section adapters (entities, components, resources), a private-state factory, durable component codecs and a materializer. Register stable entity IDs and contextual codecs; never persist raw runtime Entity handles. The factory, readers, materializer and validator must not publish side effects.

- `create` starts a new world at generation 1 and sequence 0; `openCheckpoint` restores the active checkpoint and replays WAL. Check every return code. Use `commit` only at finalized barriers, then `checkpoint` with an unused increasing generation.
- `backups(budget, adapters, factory, codecs, materializer, validator, verify)` lists UWT1 generations. MetadataOnly means no full replay was performed; Recoverable means checkpoint plus complete WAL restored privately. Listing future or orphan candidates is not authorization to activate them.
- `retentionPlan(policy, budget, adapters, factory, codecs, materializer, validator)` previews deletion; `cleanupRetention` revalidates independently before removal. Invoke explicitly at a quiescent barrier after a successful checkpoint; never clean on an ambiguous result. Only fully recoverable older same-world pairs with sequence/revision no newer than the active checkpoint are eligible. Active, foreign, damaged, future, symlink and orphan files stay protected. keepPrevious is the retained eligible backup count; maxBytes is a soft target and protected files may exceed it. Byte accounting is for canonical regular checkpoint/WAL files, not total directory disk usage.
- `forkGeneration` recovers a selected current or older generation and creates an independent world in a separate private empty directory with a new UUID. The new WAL starts at sequence 0. It does not mutate the original.
- For resource WAL use `DurableResourceTransaction::Policy{&registry, selectedResourceIds}` with the same explicitly selected durable resource schemas as `UnifiedResourceSection::adapter(policy, budget)`. Registry outlives all adapters and calls. Use `captureChanges(registry, policy.selected, beforeWorld, afterWorld, records)` at the finalized barrier; only changed schemas are emitted as full resource values (including absence), not field-level deltas. Never select a resource that duplicates authoritative ledger state or embeds raw runtime Entity handles.
- Encode resource records with `UnifiedWorldTransaction::encode(tx, componentRecords, resourceRecords, sequence, frame)`. Resource-only frames are supported. Version 1 remains byte-identical for resource-free frames; version 2 adds a bounded resource section. Pass the same policy as the final argument to commit, open/openCheckpoint, backups (when verifying), retentionPlan, cleanupRetention and forkGeneration. Resource-bearing replay without a matching policy fails closed. Older binaries cannot replay version 2.
- Production ActorHost finality wiring, crash injection and native acceptance remain outstanding. No assertion that arbitrary game state is durable.

## Native finalized tick boundary (experimental)

Use `engine/world/NativeWorldFinality.h` only from an explicitly authoritative non-rollback native tick owner. Construct it with the live Simulation, managed UnifiedWalSession, selected durable component codecs, resource policy from an explicit native or host-owned codec registry, and a private-state materializer. The initial durable projection must match the live world. Call its `step()` instead of the owner's ordinary Simulation::step(). Never install it as a gameplay system or use it for predicted/replayed ticks.

- Committed: selected changes are durably appended. NoChanges: tick completed without selected changes; no WAL frame. WaitingForContent: native readiness refused the tick without selected changes. NeedsRecovery: stop the owner; never blindly step again or publish the tick. Live Simulation is not rewound automatically.
- RegionEntityLedger::MutationCapture observes chronological mutators, including repeated changes to one ID; aborted ledger transactions remove their captured suffix. The capture is thread-confined, bounded, host-only, and not copied or serialized. Missing capture due to resource replacement/COW/worker mutation is rejected by private replay and exact ledger comparison.
- The coordinator compares stable entity materialization and selected component/resource bytes before and after replay. It is a correctness-first full projection, not a dirty-only performance solution. Cold/wake changes with no corresponding replayable operation fail closed. Resource selection must exclude the region ledger itself.
- Optional restart-aware mode: populate the initial durable State.restart with `NativeRestartState::capture(sim, ledger, contentIdentity, commandPolicy, bytes)` before creating the session. Pass the same nonempty contentIdentity and command policy as the final constructor arguments of NativeWorldFinality. Every finalized tick then emits a v3 WAL frame, including ticks that change only the number or RNG. Checkpoint v2 contains a fifth restart section. Older checkpoint/WAL formats remain supported for worlds without restart metadata; older binaries cannot read the new formats.
- Restart data includes tick, RNG state/increment, seed, tick rate, players, command sequences and queued commands. Unit/target references are remapped through stable IDs. The host must approve each pending command type and certify that opaque param/args contain no transient handles. Commands accepted between durable ticks are not guaranteed durable until the next successful commit. Executed command history is intentionally excluded.
- On reopen use `NativeRestartState::stage(sim, recoveredWorld, recoveredLedger, restartBytes, contentIdentity, commandPolicy, snapshot)` with a fully rebuilt private World, then publish through the host's normal restore barrier (including derived cache invalidation). Refuse mismatched content/seed/rate and unresolved commands. The content identity must bind actual rules/map/schema compatibility, not just a display name.
- This does not automatically restore unselected components, arbitrary module state or host-local services. ActorHost ownership now allocates IDs independently of Entity::packed() and resolves movement by stable tags. Portable restoration now has an opt-in actor projection and private shell materializer; active projectile/race codecs are available, but production host validation/publication still require work. The opt-in authoritative Server loop is now wired in W1.24f; client prediction remains unchanged.

## Portable actor component projection (W1.24d)

Use `engine/world/ActorDurableComponents.h` as an experimental host adapter over the shared world persistence API. Register its component codecs and a separate explicit PersistentEcsRegistry with `registerResources`; seal the registry and obtain `resourcePolicy(registry)`. This registry is codec metadata only, not a second gameplay state store. Use the same policy for checkpoint/WAL. Build entity/component/resource adapters with UnifiedEntitySection::adapter(spawnShell), UnifiedComponentSection::adapter and UnifiedResourceSection::adapter. Use materialize for private WAL replay.

The shared `engine/world/DurableVehicleComponents.h` codecs translate driver/vehicle links to stable identities. Seat occupant numeric IDs must already be persistent host-level IDs (ActorHost uses player slots); do not pass transient Entity indices as seat IDs. Derived CharacterIndex is rebuilt only after complete component restoration and validates the seat graph. Resource restoration provides a temporary ledger view for native validators and removes it before publishing the private persistence state.

Actor projection covers the eight core character components, optional gear/bot/locomotion, vehicles, loot, match/rewind resource and move/dirty resources. Dirty notifications must be drained. W1.24e adds active projectile components and shared race session resource support; arbitrary extra gameplay state is not covered. The opt-in server owner now has content checks and a restore barrier; asynchronous IO and native acceptance remain outstanding. Do not enable as a complete game-save implementation. See stage24d/24e handoffs.

## Active projectiles and race sessions (W1.24e)

ActorHost region ownership reconciles active projectile entities at the finalized structural barrier; the projectile's own position and component remain canonical. The allocator preserves stable IDs across movement and tombstones on retirement. Projectile program hit/target keys are semantic ActorHost identities (player slot + life or vehicle object ID encoded by the host), NOT runtime ECS handles; preserve these historical keys without resolving them through the live allocator. See `engine/actor/ActorDurableProjectile.h`. Immutable weapon definitions still require matching content validation.

Use `engine/world/DurableRaceState.h` for the shared race resource codec. It preserves ordinal racer order and complete mechanics session state while mapping racer vehicle references through stable identities. The generic registry supports `registerContextualResource<T, Transfer>` for world-aware resource encoding. The actor projection policy now includes `aiverse.vehicles.race_state` even when absent. Previous experimental W1.24d checkpoints with the smaller explicit resource selection are not directly compatible with this policy; no migration has been run. Native ordinary save layout is unchanged; opt-in region ownership checksums can change when active projectiles are present.

The persistent ledger retains recent projectile tombstones; W1.25d permits checkpoint-bound compaction without identity reuse. W1.24f adds an opt-in authoritative server loop, content-specific checks and a publication barrier; native acceptance remains outstanding. No native execution evidence yet.

## Authority handoff (5.1.0)

Use Studio World persistence > Overview or offline world_save_status for verified handoff parameters.
Only use a single shared world directory with cross-host lifetime locking and durable filesystem semantics.
Pass the original --world-seed to both aiverse_actor_server processes. Start the owner with a future
--world-handoff-tick, then the standby with --world-standby-seconds and --world-min-tick. A planned
handoff uses the target tick as the minimum. Crash recovery can use an earlier acceptable floor.
For automatic client recovery set --connect PRIMARY --standby SECONDARY --world-id UUID --failover-ms 3000.
Use Studio Recover on owner loss for unscheduled outages. Transfer at tick refuses earlier saves.
Configure trusted endpoints and keep admission slots stable. Supply --session-token-file for
authenticated clients. No automatic endpoint discovery, ticket renewal or server provisioning.
The native Client::enableFailover factory supplies a fresh connection per attempt. Verify
recovery using authority_server_handoff and actor_transport, including new input acknowledgements.
Upgrade both hosts together for restart metadata v2. Check custom seats after loading v1,
which defaults to a human in the first slot and computers elsewhere.
See docs/online-backend.md for commands, storage requirements and recovery limits.

For a supervised local test on macOS or Linux, inspect a saved world and choose
World Persistence > Overview > Local authority pool > Recover on owner loss > Start managed pair.
The same workspace exposes world_save_pool_start with world, seed, minimumTick, primary and standby.
Poll world_save_pool_status for advancing active ticks and a standby. Use world_save_pool_restart
with id and port, or world_save_pool_stop with id before maintenance. Never assume a start receipt
means readiness. Only the launching host owns these loopback processes. Pair configuration is
session-local. For recovery checks run world_persistence_mcp_stdio with a packaged worker.

## Authoritative server persistence (W1.24f, experimental)

Use `net::authority::Server::enablePersistence(directory, uuid, resume, budget)` before attaching any peer, with `rules.regionOwnership={}` and either static inline map content or a verified hashed streamed manifest. The authority owns `ActorPersistentSession`; it checks an explicit active ECS component/resource allowlist and rejects unmaterialized entities, unknown storage and undrained structural notifications. The ordinary client and rollback paths are not persistence owners. The content identity includes the existing canonical rules/map hash and an explicit portable schema tag. W1.25c enables hashed streamed manifests after full declared-asset audit and admission.

Native server CLI: `aiverse_actor_server --project DIR --world-dir DIR --world-id 32HEX [--world-checkpoint-ticks N]`. The UUID is a nonzero 128-bit hex identifier. A new directory starts a world; an existing manifest is reopened before network listeners bind. Nonempty incomplete directories are refused, not overwritten. No automatic repair of corrupt or truncated WAL. An optional positive interval rotates checkpoints on finalized tick multiples; zero disables rotation. `--ticks` remains an absolute simulation tick ceiling.

Every completed tick in synchronous mode appends its WAL frame before network snapshot publication; optional W1.25a async mode preserves the same acknowledgement barrier. Failed persistence closes peers and prevents future step/broadcast; the CLI exits nonzero. Only the finalized server step may broadcast. Network input queues not yet accepted into a committed simulation tick are volatile; reconnect from the last durable acknowledgement. Do not mutate the live simulation between durable ticks via ad hoc external calls. Call `checkpointWorld()` at a quiescent finalized boundary, not from speculative or client code.

This is source-only integration, not an accepted production deployment. Full native builds, restart parity with clients, fault injection, asynchronous persistence, long-duration ledger capacity and native verification remain outstanding.

## Asynchronous durable IO (W1.25a, experimental)

The shared `engine/world/AsyncPersistenceIo.h` mailbox has one owner and one native worker, with a single outstanding operation (queued, writing or receipt awaiting consumption). It enforces an encoded-byte capacity and poisons the worker after a failed operation. A successful job must return only after durable flush; enqueue is NOT commit. stop() drains and joins before IO dependencies are destroyed.

For managed UnifiedWalSession, call `enableAsync(byteBudget)` after successful startup. Prepare a validated frame with `queueCommit` or a checkpoint with `queueCheckpoint`; Pending means accepted, Busy means another operation is outstanding. Poll `pollIo()` until Committed or Checkpointed; Failed requires recovery. State, manifest, retention and fork are unavailable while a job is outstanding. All ECS capture, materialization, validation and checkpoint encoding occur on the owner thread. Only append/flush, encoded checkpoint publication and WAL reopen run on the worker. Encoded-byte limits do not bound the full ECS snapshot working set. The owner must not mutate or close dependencies concurrently.

NativeWorldFinality returns WaitingForDurability after queueing a completed tick and until the owner consumes the receipt. Do not simulate another tick or publish results before Committed. Server's `enablePersistence(..., budget, true)` enables the mode. CLI adds `--world-async`; `--ticks` counts acknowledged finalized ticks. `checkpointWorld()` accepts a checkpoint request; `pollWorldCheckpoint()` acknowledges it and the next tick waits for the barrier. Network gameplay reads and input consumption pause while the tick is outstanding; transport updates continue. The ordinary synchronous mode remains default.

This is single-flight backpressure, not speculative multi-tick simulation, group commit, or background ECS serialization. The owner remains responsible for orderly stop and recovery after ambiguous writes. No async native compile, performance benchmark or crash acceptance has run.

## Background world recovery (W1.25b, experimental)

For an unopened managed UnifiedWalSession call `beginRecovery(dir, uuid, budget, adapters, factory, codecs, materializer, offlineValidate, resourcePolicy)`. Loading means accepted, not recovered. The owner acquires the world lifetime lock before launching a worker; it remains held through checkpoint decode, WAL replay, writer reopen and publication. No repair/truncation occurs in this path. Codecs, registry, adapters and callbacks must be immutable, worker-safe and outlive the task. Never capture a live Simulation or mutable host in worker validators.

Use `recoveryProgress()` for phase, checkpoint bytes/total, accepted WAL bytes, frame count and last recovered sequence. Counters are approximate concurrent progress observations, not a transactional snapshot or percent of total recovery time. `requestRecoveryCancel()` is cooperative: checked between checkpoint read chunks, before validation and at WAL frame boundaries; a codec, digest or writer-open scan in progress may need to finish. Owner `pollRecovery(ownerValidate)` consumes the result and performs final validation before publishing; cancellation/failure discards the private state and releases the lock. close()/destruction cancels and joins before releasing worker dependencies.

ActorPersistentSession captures immutable identity, seed, tick rate and player slots/teams for offline checks, then runs configured ActorHost validation and stages NativeRestartState on the owner before loading live Simulation. Server API: beginPersistenceRecovery, persistenceRecoveryProgress, cancelPersistenceRecovery, pollPersistenceRecovery. While Loading, step/poll/attach/broadcast/checkpoint are blocked. Use a new Server instance after failed or cancelled startup. CLI: add `--world-background-load` to an existing world's command; progress is printed before listeners bind. May be combined with `--world-async`. New world creation remains synchronous.

Offline structural/schema checks run per replay frame; configured host-specific validation runs on the recovered final state. Checkpoint reads are chunked, but the full encoded checkpoint/private ECS and replay working set must fit memory. No hot swap of a running server; W1.25c adds hashed streamed asset support. Native builds/tests and performance measurements have not run.

## Streamed world persistence (W1.25c, experimental)

The existing WorldAssets manifest already declares SHA-256 for each external asset. Use WorldAssets::verifyAll with the independent project reader before creating or recovering a persistent streamed world; this includes nonresident assets. It is a synchronous, one-file-at-a-time audit (reader limit 32 MiB per file), not a full resident asset cache. WorldAssets::persistenceIdentity binds length-delimited rules/map JSON, including the manifest and its expected hashes, to SHA-256 with an explicit portable schema tag. Static-world identity stays unchanged.

Server enables persistence for opted-in streamed worlds using this identity. The existing CollisionStream verifies each asset again on load and records sticky read/hash failure. Persistent authority fails closed on content integrity, collision budget/preparation or navigation readiness failure; ordinary nonpersistent streaming retains its retry behavior. After successful ECS recovery, Server::pollPersistenceContent must complete the real ActorHost::readyToStep admission barrier before attaching peers or advancing a tick. CLI waits before binding listeners. No substitute Transform, collision or navigation owner is introduced. Derived navigation is invalidated after restore.

Supported content is the existing hashed WorldAssets catalog and immutable rules/map. The startup audit verifies declared bytes, not every possible future semantic collision seam or arbitrary external assets outside the catalog. Files must remain immutable for the session; cached verified geometry can stay resident, while subsequent reads are checked. The audit is synchronous even with --world-background-load. No full native test or performance acceptance has run.

## Tombstone compaction (W1.25d)

RegionEntityLedger v2 preserves two watermarks: retiredFloor seals the identity prefix, historyFloor is the latest removed record revision. Missing IDs at or below retiredFloor are permanently unavailable (including previously unused gaps), but existing live records remain valid. nextIdentity uses the maximum of the sealed prefix and remaining records. Native resource schema v1 is explicitly migrated; the ledger archive reader also accepts v1. Old binaries cannot read v2.

Only compact at a quiescent checkpoint barrier on a private candidate. UnifiedWalSession::checkpoint/queueCheckpoint accept optional compactThrough and compactLimit; zero cutoff disables compaction. The new ledger is published only after checkpoint/WAL rotation succeeds, and the authority adopts the identical compacted ledger before another tick. This does not increment gameplay revision or WAL sequence. Do not mutate the live ledger independently. No ID reuse or standalone compaction WAL frame.

Before delivering incremental changes, check ChangePage::resetRequired or RegionChangeCursor::requiresBootstrap. If stale, replace the observer's projection from a full live snapshot and reset its cursor to that snapshot revision; do not just advance the cursor. since() refuses compacted history. PersistentEntityReferences classifies missing sealed IDs as retired. Older backup generations preserve their own ledger state; a fork must use its own world identity.

Server checkpointWorld(retainRevisions) defaults to 65536 recent revisions. CLI --world-retain-revisions N sets the window at configured --world-checkpoint-ticks rotations; 0 removes all eligible tombstones, UINT64_MAX disables compaction. Configure periodic checkpoints for high-churn worlds. The per-ledger record cap still applies between rotations; live entity cap, full ECS snapshot memory and disk retention of old checkpoint/WAL generations remain separate concerns. No native performance or long-duration acceptance has run.

## Studio/MCP offline maintenance (W1.26a)

The shared Workspace registry provides world_save_list, world_save_create, world_save_status, world_save_page, world_save_checkpoint, world_save_backups, world_save_retention_preview, world_save_retention_apply and world_save_fork. Use saved project documents only. The current supported host adapter is ActorPersistentSession, but public operations are genre-independent. World folders are confined to project/world-saves/<32 lowercase hex UUID>; symlink/nonregular entries are refused. For a server-managed world use that same directory and UUID in server CLI. An active server owns the lifetime lock; offline maintenance must refuse, never stop or bypass it.

All counters that may exceed JS integer precision are decimal strings (UUIDs are hex). seed defaults to "1"; use the original seed for existing saves. status reports actual finalized tick, sequence, generation, region ownership counts, materialized counts, tombstones, floors and encoded ledger bytes (not RSS and not collision residency). world_save_page accepts after, limit, bootstrap and expectedRevision. In delta mode after is revision; in bootstrap mode after is stable ID. On resetRequired, discard observer data, read a fresh status revision, fetch all bootstrap pages using that revision and then resume deltas at it. Do not skip stale history. Preview/live editor world_regions_status explicitly does not claim disk durability.

backups verify=false returns metadata, not recoverability. verify=true privately recovers each generation. retention preview returns removeGenerations; apply requires the exact same ordered expectedGenerations array plus the same policy and revalidates under lock. Fork requires explicit different destination UUID and never overwrites source or destination. These calls recover offline synchronously and can be expensive. Never auto-delete or call retention apply on a refresh. Studio native allowlist group world_persistence exposes the same operations via studio.op; the dedicated HTML5 panel is a separate integration task on feature/studio-html5. No remote live authority control, live memory profiler or visual map is claimed.

## Background operator jobs (W1.26c)

In Studio, pass the active project directory as `expectedProject` on the outer
`studio.op` request for every world job, including discovery, polling, cancellation
and release. After switching projects, discard outstanding requests from the old
panel and rediscover the active slot. Check the project on the returned receipt
before interpreting any results. A direct workspace MCP call uses its own
connection context.

Use `world_job_start` with {"operation":"world_save_status","params":{"world":"<uuid>","seed":"1"}} (or another registered world_save operation). The returned decimal-string id is a receipt of submission, not a durable result. Poll `world_job_status` with id, or omit id to discover the current Workspace slot. Status includes project, operation, phase, actual checkpoint bytes/total, accepted WAL bytes/frames/sequence and asset reads where available. Progress is phase-specific, not an estimated overall percentage.

One outstanding job per Workspace, including terminal result. `world_job_cancel` requests cooperative cancellation only when cancelAllowed; once creation/checkpoint/fork/retention apply enters the irreversible barrier, cancellation is refused. A read-only backup scan can finish its current synchronous operation before cancellation is observed. `world_job_release` releases only a terminal result; inspect the result before releasing (retention apply can return ok=false and a partial removed list). A succeeded job means the callback returned, not that every nested operation succeeded. Do not repeat mutations after ambiguous transport errors; rediscover the slot instead.

Saved rules/map and project root are captured on the Workspace owner thread. Worker owns its private simulation and session, never accesses live Workspace. Existing synchronous operations are blocked while the slot is occupied. External assets must remain immutable; startup snapshot preparation and final result transfer are still synchronous. Shutdown cancels where possible and joins; results are in-memory, not a durable job journal. Studio frontend is on feature/studio-html5; integrate both branches before acceptance. No native or MCP tests have run yet.

## Implementation

RegionWalFrame/Reader/Writer/Transaction/Commit/Finality provide bounded CRC frames, contiguous sequences, durable append and atomic ledger replay. RegionCheckpointManifest/Publish/Load/Archive bind generation and SHA256 to checkpoint and WAL prefix. RegionWorldSessionLock provides local cooperating-process exclusivity, not distributed consensus.

Native Archive and pack SHA256 are reused; link the existing SHA256 implementation. POSIX and Win32 paths are source implementations, not validated platform guarantees. WebGL is unsupported. Do not use pageSince or coalesced ECS dirty journals as a lossless WAL.

## Acceptance

PR #116 remains Draft. W1.21–22 native builds and crash-injection tests have not run. Unified ECS checkpoint/component WAL source exists but native compilation and verification are outstanding, as are actual ActorHost finality integration, async writes, editor and MCP. Read stage21–23 handoffs. Keep per-stage handoffs and report actual validation only.
