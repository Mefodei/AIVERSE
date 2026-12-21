---
name: aiverse-society
description: Use AIVERSE SOCIETY for FORENSICS witness accounts, trust-based NPC knowledge propagation and replay-safe triggers for existing AI, quests and dialogue.
---
# SOCIETY — AIVERSE skill

## When to activate
Trust-based NPC knowledge propagation and replay-safe triggers for existing AI, quests and dialogue.

Typical requests: NPC memories, rumors, trust, information, quest triggers. Use this skill only for this mechanic; for multi-system orchestration see `skills/world/aiverse-world-processes/SKILL.md`.

## Canonical code and API
- **Gameplay headers:** `libraries/include/aiverselib/world/SocietyEcs.h`, `libraries/include/aiverselib/world/SocietyNpcTriggers.h`.
- **Authoritative ECS:** `society::Person, Contact, Message, NpcTrigger`.
- **Lifecycle:** `aiverse::lib::worldprocess::installSuite(sim,flags) with flags.society=true`; per-tick behavior: `society.knowledge -> society.npc_reactions`. Install once in the authoritative `Simulation::setup` phase, before the persistence registry seals; don't install the same system twice via suite and direct calls.
- **CMake target:** no dedicated `AIVERSE::lib_*` target for this skill. This is an opt-in existing-native-module gameplay recipe (`runtime: none` in `skills/catalog.json`). The actual project links its established `AIVERSE::libraries` and any optional host owners (Box3D, Renderer3D, PHYSIS, TerraWeave) only when needed.
- **Studio-authored components:** `SocietyPerson, SocietyContact, SocietyMessage, SocietyNpcTrigger`. These are map authoring fields, not a writable duplicate of live ECS output.
- **Adjacent adapters:** `examples/world/world_processes_native/SocietyNpcHost.h`, `WorldProcessGameplayHost.h`, `WorldProcessesExtendedLinks.h`. Native project integrations are optional; include only in the target that already owns those subsystems.

## Minimal C++20 usage pattern
```cpp
#include "aiverselib/world/SocietyEcs.h"
aiverse::lib::worldprocess::SuiteFlags flags;
flags.society=true;
aiverse::lib::worldprocess::installSuite(sim,flags);
// Configure an NpcTrigger against Person and a nonzero knowledge topic.
// Native SocietyNpcHost dispatches project actionId to existing AI/quest.
```

If using normal GameCore map projects instead of a custom module, prefer the compiled opt-in `world_processes` native module and Studio. Example fragments: `examples/native/world_processes/authoring-examples.json`; native setup/lifecycle: `examples/native/world_processes/README.md`.

## Do not cross these ownership boundaries
Never duplicate quest graph, dialogue manager or NPC AI blackboard. 64-bit topic mask is a compact mechanic, not a full language model/memory store. Host must deduplicate authoritative actions.

## Acceptance checklist (execute when user lifts test deferral)
- Directed trust threshold, one-hop-per-tick, one-shot vs repeating triggers, actionId ownership, event idempotence after rollback, case-sensitive stable refs.
- Verify C++ compilation, CTest source and actual run outcome; include GCC/Clang, ASan/UBSan where supported.
- Check authoritative tick order, World snapshot/COW, persistent schema IDs, clean reload, rollback/replay checksums, malformed input rejection, and expired Entity generation references.
- If the feature is visually observable, capture **real** native Studio/game screenshots with source SHA and platform/backend provenance; do not use fabricated renders as QA proof.
- Stage13/24–25 NPC behavior, replay and Studio tests not executed.

## Handoffs and current verification
- Read matching `docs/handoffs/world-processes-stage13-granular-evolve-society-2026-11-23.md`, `docs/handoffs/world-processes-stage24-society-npc-actions-2026-11-23.md`, `docs/handoffs/world-processes-stage25-gameplay-host-2026-11-23.md` (some stage handoff names contain extra suffixes; search `docs/handoffs/world-processes-stage*` when needed).
- The PR is **DRAFT**; latest source changes have **not** been verified by a completed full native build or end-to-end scene test. Do not infer production readiness from the presence of API/docs.

## Cross-cutting contract
- Read `AGENTS.md`, `docs/agents/ecs.md`, `docs/ecs-mechanic-composition.md`, and `skills/world/aiverse-world-processes/SKILL.md` only as necessary for system boundaries.
- All live game state must be ECS-owned: `World` + `Simulation`. C++20, stable packed-generation `Entity` links in memory; map authoring stores only stable document ID strings. Never serialize ephemeral ECS slot numbers.
- Integration is opt-in. For regular GameCore maps, compile `examples/native/world_processes/WorldProcessesModule.cpp`, enable `{"id":"world_processes"}` in the project's `rules.json` `nativeModules`, and use the existing `StudioSession` map component authoring. Actual adapter: `aiverselib/world/WorldProcessesNativeModule.h` consumes `GameCore::matchMap()` + `mapPlaced()`.
- Shared standalone/linked map schemas: `aiverselib/world/WorldProcessesAuthoring.h`, `WorldProcessesLinkedAuthoring.h`, `WorldProcessesExtendedAuthoring.h`, `WorldProcessesExtendedLinks.h`. `WorldProcessesMapHydration.h` resolves live ECS owners with strict validation before installing/creating components.
- In Studio use existing Add Component, reference picker, Scene gizmos and native `MapDoc` Undo/Redo. For live observation use `WorldProcessesInspector.h`/`WorldProcessesExtendedInspector.h`, never writable runtime clones.
- After each implementation step add a new `docs/handoffs/world-processes-stage*.md` describing code paths, API, ownership, branch/commit, actual tests/results, missing features and exact next action. Update agent guidance; do not merge unverified code into main.
- Current source is in draft PR #112 on `feature/world-processes-experimental`. New Stage11+ features are **source-only, not confirmed compiling or passing runtime tests**. The user deferred testing; do not describe old Stage05 successful tests as proof of these newer files.

## Stage 82: optional budgeted reports
Include `aiverselib/world/WorldProcessBudgetedQueries.h`; `lib::worldprocess::prepareSocietyReports` accepts a pure owner position resolver returning optional world::Cell; missing position fails HOT. Use same coordinate grid as authoritative observers. No new social position store. Shared EntityBudgetState/Options support cap and wake; returned knowledge snapshots have request/sample ticks and may be stale. Do not throttle `society::advance` or NPC trigger delivery: one-hop-per-tick semantics must remain intact. Caller owns cache and staged next state. See stage82 handoff; tests not run.

## Stage 116: planetary live SOCIETY knowledge and NPC triggers

Enable Live 3D overlay and the independent SOCIETY knowledge / trust checkbox during local Play current map. Read canonical Person knowledge, credibility, acceptance, enabled state, directed Contact configuration, configured Message topics and actual NpcTrigger output. Person knowledge and trigger active/fired/transition require exact completed-tick stamps. Topic masks are decimal strings to preserve all 64 bits through JavaScript; population count is numeric. No interpretation of topic meaning or social identity.

Current contact eligibility uses enabled endpoints and trust * source credibility >= destination acceptance, the existing solver's threshold. Source-only topics are the difference of current sampled masks, not measured transfers or historical message delivery. Trigger output is the actual ECS result and action ID; fired is not confirmation of external AI/quest execution. No repeated propagation, trigger evaluation, dispatch or persistence.

Native Scene renders real body-local Transform positions, directed contact edges, current trust eligibility, configured message markers and trigger state. Blue people (size based on known-topic count), green eligible contacts, interrupted muted blocked contacts, amber configured messages, green active and purple fired triggers, grey unavailable. Unplaced rows remain numeric; cross-body logical relationships remain intact and numeric, not drawn across bodies. Stable packed-ID order and owner budgets, up to 256 people, 512 contacts, 128 messages and 128 triggers. Counts describe sampled candidates. Existing local Play/map/revision guards and renderer reused; planar ecology unchanged.

Source regression covers one-hop across two ticks, low trust rejection, high-bit topic mask, cross-body logical propagation, one-shot trigger transition, stale output and cap. Build, CTest, browser typecheck, interaction, captures and performance NOT RUN.

## Optional topic disclosure filtering
For fictional secret-topic mechanics, explicitly call `society::registerDisclosurePersistence(sim)` once during setup and attach `society::DisclosureScope` to owner-selected people. `shareTopics` defaults to zero on a scoped source; `receiveTopics` defaults to all bits. Existing `advance` intersects those masks before contact propagation. Missing scope preserves legacy behavior; this is not retroactive knowledge revocation and does not restrict direct owner-authorized Message intake. For bounded conflicting-report assessment use the AI Espionage section in `skills/ai/aiverse-behavior/SKILL.md`, not another rumor engine. Native acceptance pending.

## FORENSICS item histories and witness claims

Include `aiverselib/world/SocietyForensics.h` with the existing
`AIVERSE::libraries` target. Add a private ForensicFile to the item.
recordCustody consumes a confirmed transfer and the sampled IMPRINT
cell at that tick. Supply custodyAccess() to the owner system. Call
recordClaim with a distinct reserved SOCIETY topic per original account.
Use the normal message and contact path to share a topic. For a retelling,
reuse the original bit. Never reassign it while anyone retains knowledge.

Use investigate only for a server-authorized viewer, passing the item,
suspect and incident. Return only that viewer's aggregate. Never send the
private file, trace cells or raw source handles to clients. Use io schema 1
with server-private saves. See `docs/ecs-mechanic-composition.md` and
`tests/libraries/forensics_tests.cpp`. Run CTest library_forensics.

For a viewer stream call investigationUpdate with the server-resolved
identity and authorization predicate. Supply a public refresh counter and
use fixed cadence. Apply via applyInvestigationUpdate to an InvestigationView.
Keep different subscribers, sessions and cases separate. Send an empty
update on revocation and discard the view on disconnect. See the FORENSICS
client projection example in `docs/ecs-mechanic-composition.md`.

## Host barrier

At an ordered host barrier after IMPRINT, call `society::transferEvidence` for a privately bound, unique, single-unit inventory type. Pass an authenticated resolver that checks the actor, endpoints, kind, cell and item identity and returns the bound type or zero. Use increasing event ids. This synchronous transaction replaces the ordinary queued transfer for that item. Never replicate the private file. See `tests/libraries/rules_host_tests.cpp`.
