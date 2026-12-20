# Place replication inspector · RPC and prefab editing

Branch `codex/aiv510-wave2-inspector` from ed349ad757, implementation 8106fdf00364a53c944adb95e297276acdd1aba3. Shared feature plan in 1b60926b19.

- `apps/studio-web/src/panels/ReplicationInspector.tsx` adds RPC target and field selectors, prefab IDs and parts JSON, visual selection and playback controls to the existing inspector. Uses StudioTextarea, StudioInput, StudioSelect and StudioButton. No new public UI components, tokens or bridge methods.
- `apps/studio-web/src/panels/replicaFields.ts` validates the three root arrays together, checks owner writes and prefab references, and replaces only changed array spans. Existing scene and project guards use expectedText and expectedProject. Existing scenes need no migration.
- `apps/studio-web/tests/replicaFields.test.mjs` covers legacy content, nested and escaped keys, unrelated bytes and large IDs, limits, assets, controls, animation and permissions.

Ran `node --test apps/studio-web/tests/replicaFields.test.mjs` with nine passing tests and checked the staged diff. Focused TypeScript compiler API diagnostics for the two changed modules returned zero errors. No production bundle, native save, full project checks or screenshots in this branch. Parts use JSON. Asset existence and clip playback require a running project. Next integrate the runtime and verify owner RPC dispatch, reopening a saved scene, external edit conflicts, narrow docks and desktop screenshots in Studio.
