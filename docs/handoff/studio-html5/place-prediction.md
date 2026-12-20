# Place prediction and independent client links

Stage 21c768dfc1547a5d4e319fdf09792718ad9fb2a2 for 5.1.0.

- `apps/studio-web/src/panels/ReplicationInspector.tsx` and `apps/studio-web/src/panels/replicaFields.ts` enable owner prediction on eligible named ECS fields through the existing scene file bridge. Predicted fields are excluded from RPC choices.
- `apps/studio-web/src/panels/PlaceGroup.tsx` and `apps/studio-web/src/types.ts` add two independent client links to the group control when available. They show confirmed network profiles, counters and pending, corrected and replayed owner updates. Each pending request is scoped to its group generation and client.
- `node --experimental-strip-types --test apps/studio-web/tests/replicaFields.test.mjs` passed 20 tests. The initial new test used a prefab fixture without the prefab asset. Replacing it with a standalone bound field fixed that setup. Staged whitespace and local path checks passed.
- Next run integrated Studio typechecking, packaging and session checks with the native host and Place client.
