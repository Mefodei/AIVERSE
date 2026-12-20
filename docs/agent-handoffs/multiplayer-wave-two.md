# Multiplayer wave two

From ed349ad757. Integrate registered prefabs, model and sprite children, replicated clip playback, bounded remote events and binary deltas through Place and Studio. Check host and observer, invalid data, late join, Studio and real rendering.

1b60926b19e339998e40722bdbe264698c404fe2 — docs/features/multiplayer-wave-two.json, roadmap and policy. Staged checks passed. Replica agent owns delta transport, events agent owns RPC routes. Next wire up Studio and presentation.

d08be351873c2cb939a7844c607f0e2035ab0215 — engine/net/replica/{EcsEntities,EcsFields,EcsReplica,ReplicaPrefab}.h, apps/place/{PlaceView,StudioSession,PlaceProtocol,PlaceServer,main}.cpp, PlaceLink.h and PlacePrefabs.h. Diff checks passed. Next integrate agents and compile the client.

52bf16f21baefd36a04f7e101094fade7a519893 — Studio ReplicationInspector.tsx, replicaFields.ts and tests. Production TypeScript/Vite build and nine field tests passed. Next integrate transport.

d0f8b7df58442eb5d45f05585e1d8a4cd24ed234 — engine/net/replica and apps/place/PlaceProtocol.cpp enable public field deltas. Combined Replica test executable built. Next run traffic comparison.

04aee4f35976dceab837ca875570a92242e95ae5 — EcsRpc.h, EcsRpcLua.h and Place client/server. Combined build passed. Next verify owner calls.

0aa72627ff6f126f674c298628bbf76e1477727a — examples/place/prefabs.json and examples/content/network. Secure local Metal client rendered two mills and both child signs. Next test late join.

4c645d95a7e168360e22903310b8ebbfe199ed1f — tests/place/place_tests.cpp and tests/editor/replica_fields_mcp.py. Focused prefab_playback_late_join (16 checks) and owner_rpc_replies_events_and_lua (34 checks) passed. Next run packaged client, Studio, MCP and combined suites.

bfdebed5161124c44586028eefff710e8c7c1d81 — docs/evidence/multiplayer-wave-two-bfdebed516.json. Four CTest suites passed on macOS with Place fast Debug, nine Node tests passed, secure two-window reconnect and MCP stale-write rejection passed. Studio component test with a mock bridge confirmed loop=false after fixing the test selector. Metal client and inspector captures are in docs/evidence. Scope is native Place with local matching assets and single-field owner RPCs. Next integrate 5.1.0, track release separately.

8a80b966c1f40c74cbe860215bb5d93c0cde2d02 — final guide and skill included. Repeated all four suites, nine UI tests, reconnect and MCP launch successfully. See docs/evidence/multiplayer-wave-two-8a80b966c1.json. Next squash into 5.1.0 and publish the network progress note separately from engine release.
