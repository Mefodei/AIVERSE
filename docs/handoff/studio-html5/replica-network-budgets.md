# Place replication · snapshot settings and server statistics

Branch `codex/aiv510-wave4-studio` from 8818d40678, shared plan 36154fdd29. Implementation 0cde1b249e23f6ed8638da0cae2ba0368c3c8b78.

- `apps/studio-web/src/panels/ReplicationInspector.tsx` adds Snapshot budget in the scene inspector using StudioInput. Blank values restore defaults. Native project and text conflict checks remain unchanged.
- `apps/studio-web/src/panels/replicaFields.ts` validates optional network settings and edits only changed root sections. Legacy scenes remain untouched when settings are omitted. Server timings, per-slot counts and budgets use separate units.
- `apps/studio-web/src/types.ts` extends the existing Place group result with optional PlaceNetworkStatus. `apps/studio-web/src/panels/PlaceGroup.tsx` displays Network in the Game toolbar on active groups with status data. It shares the one-second status request and hides stale counters after errors. No new public UI components, theme tokens or bridge methods.
- `apps/studio-web/tests/replicaFields.test.mjs` covers range boundaries, malformed input, nested and escaped keys, unrelated bytes, legacy scenes, two peers and replacement slots.

At the implementation commit, `node --test apps/studio-web/tests/replicaFields.test.mjs` passed 15/15. Focused diagnostics using the TypeScript compiler API reported zero errors for the four changed modules. Staged diff checks passed. Full production bundle, live Studio sessions and screenshots remain with integration. Next verify native status counters, reconnect and scene save in desktop and narrow docks.
