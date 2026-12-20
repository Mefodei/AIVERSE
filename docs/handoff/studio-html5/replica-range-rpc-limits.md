# Place replication inspector · observer range and owner request limits

Branch `codex/aiv510-wave3-studio` from 0d4376b617. Shared plan 817d295929. Implementation bcb2942fc2e0fbccc724119ef231bdfb0dc6c1cb.

- `apps/studio-web/src/panels/ReplicationInspector.tsx` uses existing Studio controls for radius and priority on all visuals, cooldown in ticks and burst on RPCs. The selector excludes fields reserved by a limited method. Explanations identify refill behavior, blocked direct writes and alias conflicts. No new public components, tokens or bridge APIs.
- `apps/studio-web/src/panels/replicaFields.ts` preserves omitted defaults and explicit values. Visual settings survive shape changes and clear on visual removal. Both method orders reject conflicts with limited RPCs on the same target and field. Existing project and text conflict guards are unchanged.
- `apps/studio-web/tests/replicaFields.test.mjs` covers ranges, defaults, removal, exclusivity and scene round trips including unrelated bytes and large IDs.

Ran `node --test apps/studio-web/tests/replicaFields.test.mjs` at the implementation commit. All 12 tests passed. Focused TypeScript compiler API checks found zero diagnostics for the two changed modules. Staged diff check passed. Project build, native enforcement and screenshots were outside this branch check. Next integrate the runtime, run the full Studio checks and verify save, reload, range changes and RPC enforcement in a live Place session at desktop and narrow dock sizes.
