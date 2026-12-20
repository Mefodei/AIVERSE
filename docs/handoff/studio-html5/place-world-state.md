# Place world state in Studio

5c61b658c61e20fbebcfe61a67d3849e4a715fd1 updates apps/studio-web/src/panels/ReplicationInspector.tsx, apps/studio-web/src/panels/replicaFields.ts and apps/studio-web/tests/replicaFields.test.mjs. Under World state choose public fracture, deformation and plant channels for existing named targets. To stop sharing, turn off every channel on a target. Plant keys remain decimal strings.

The 24 Node tests in replicaFields.test.mjs passed, including round trips with maximum keys and malformed policy rejection. Staged whitespace and privacy checks passed. Next run the integrated Studio build and inspect the controls with the native scene contract.
