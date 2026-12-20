# Place network physics in Studio

0a364cff89338dc0aaea62363d03e263d3a86158 adds the Network physics section to `apps/studio-web/src/panels/ReplicationInspector.tsx`. The two integer settings are optional and default to zero. `apps/studio-web/src/panels/replicaFields.ts` patches only the relevant properties, preserving unowned numeric tokens and nested scene data. The existing Studio file bridge saves with a source precondition.

`node --experimental-strip-types --test apps/studio-web/tests/replicaFields.test.mjs` passed 22 tests including both bounds, malformed settings, unchanged legacy scenes, native-sized IDs and simultaneous edits. Removed a trailing blank line flagged by the diff check. Staged whitespace and privacy checks passed. Next run the integrated frontend build, inspect the controls and exercise scene loading on the native host.
