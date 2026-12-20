# Place · live link simulation

Branch `codex/aiv510-wave5-studio` from 709f5693e1. Shared plan 2fc4dcfb17. Implementation 72ab37d06dd5f8c9cd5abdaddb738e732f8b30f9.

- `apps/studio-web/src/types.ts` adds a generation-scoped simulate action and optional group simulation counters to the existing Place method.
- `apps/studio-web/src/panels/PlaceGroup.tsx` uses StudioSelect under Game → Network for both directions of both clients. A single status poll confirms the server setting. Command dispatch excludes overlapping writes and stale status reads. A pending selection unlocks after ten unconfirmed ready samples with no automatic retry. Reconnecting can temporarily hide the counters. Expanded state is scoped to the group generation. Older hosts retain the original statistics. No new UI primitives, tokens or bridge methods.
- `apps/studio-web/src/panels/replicaFields.ts` describes SimNet profiles, builds the session command and presents cumulative group attempts, drops, deliveries and duplicates. Scene serialization is unchanged.
- `apps/studio-web/tests/replicaFields.test.mjs` covers the profile allowlist, legacy replies, exact generation IDs, confirmation, timeout, temporary disconnect and replacement groups.

Ran `node --test apps/studio-web/tests/replicaFields.test.mjs` on the implementation commit. All 18 passed. Focused TypeScript compiler API checks reported zero errors for the changed modules. Staged diff checks passed. Full Studio build, screenshots and native session verification are with integration. Next verify profile activation and counters during reconnect in a narrow Game panel and at desktop width.
