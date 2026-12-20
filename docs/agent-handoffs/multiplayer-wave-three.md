# Multiplayer wave three

Base 0d4376b617. Add optional per-visual interest and priority, server tick RPC limits and Studio editing. Verify ownership, re-entry and late join, malformed policies, direct writes, token refill, Studio persistence and secure client sessions.

817d295929b388e4119c89c5161d22e1e3264fa8 — docs/features/multiplayer-wave-three.json, docs/agents/feature-policy.json and docs/devlog roadmap. Regenerated the feed. Staged whitespace and privacy checks passed. Next connect public visual policy to the existing Replica grid.

b100738fc7c6f754e75a5544638a89b8771ddfcf — EcsEntities.h, EcsReplica.h, EcsFields.h, examples/place/prefabs.json and tests/editor/replica_fields_mcp.py. Staged whitespace and privacy checks passed. Native build awaits the Replica interest API and RPC limits. Next integrate Studio controls.

a7d8d37889b656fce00e1c6d44979d9f77f65b39 — apps/studio-web inspector and replicaFields. Node 12/12 and production TypeScript/Vite build passed. The browser component with a test bridge saved radius 35, priority 2.5, cooldown 45 and burst 3 at 336 px width.

1698560cf7154661800c5022d2280e2e56d735c3 — EcsRpc.h and PlaceServer. Diff checks passed. Both typed and legacy direct owner commands are blocked for limited fields. Next run owner_rpc_server_tick_limits.

9a02df75e452014872baabdfcfe974810a3287d4 — tests/place/place_tests.cpp. Added owner, mirror, re-entry and invalid policy coverage. Staged checks passed, native run pending.

88c75aa8aa89b64055f73e75b605301152687610 — Replica.h, ReplicaServer.cpp and tests/replica/replica_interest_tests.cpp. Agent syntax check passed. Next run the combined native build, focused cases and all network suites.

6d13cbc018b336f6385924a6c3adc05caf8b8a29 — guide, skill and Studio hints. Final TypeScript/Vite and packaged Studio build passed. See [automated results](../evidence/multiplayer-wave-three-6d13cbc018.json). Four CTest suites, 43 Replica tests, 103 focused Place checks, 12 Studio tests, packaged reconnect and MCP save and launch passed on macOS. Studio component with mock file bridge saved [range](../evidence/multiplayer-wave-three-range.png) and [RPC limits](../evidence/multiplayer-wave-three-rpc.png). Real secure native Metal client studio-1 saw [both mills](../evidence/multiplayer-wave-three-wide.png) with the sample defaults and [its own mill only](../evidence/multiplayer-wave-three-near.png) with both server radii set to 2. Next squash into 5.1.0. Public release and other platforms remain pending.
