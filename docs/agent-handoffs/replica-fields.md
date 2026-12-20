# ECS replica fields 5.1.0

Base 79a32327e2. Reuse Replica, Place and Studio game file operations. Deliver bounded integer field policies, server-only defaults, owner requests, private and public state, inspector, tests and example.

b5cb6c2a6893f4746375d61c91f593b3b143467c — docs/features/replica-fields.json and docs/devlog/systems.json. Site feed regenerated and privacy check passed. Next implement field access and native tests.

1ae8887f941dd9082d58f06450ea3bc1a74e2a38 — engine/net/replica/EcsFields.h, apps/place, tests/place/place_tests.cpp, examples/place/arena.json. Fixed const World lookup after initial compilation error. Place tests built. Next run Fast Debug tests and connect the inspector.

0a1f29ea3577e53b782a75f37479638685034053 — Studio InspectorPanel, ReplicationInspector.tsx, replicaFields.ts and web tests. Fast Debug Place passed 87 checks, secure 1260 and Replica 57561. Desktop player built. Next run web and MCP persistence checks.

12d6054538a90103fb614c0d9b6039a000d0cd1e — Place client/server and protocol, tests/place/place_tests.cpp, tests/editor/replica_fields_mcp.py. Passed 532 web tests, typecheck, bundle and real MCP edit/conflict/reopen/launch. Next verify the 32-field boundary and packaged app.

4147b5a64dca573047c0676a0b4b8bdfbdf6b221 — docs/multiplayer-wave-one.md and both network skills. Staged checks passed and Fast Debug rebuild completed. Next record final native, Studio, web and MCP evidence.

d639c04dae26c1db2581d0db10afb52c636f4e21 — final verification on macOS.
Built desktop Studio and Place. Fast Debug Place passed 90 checks, Replica
57561, Secure 1260. Native studio_session passed. Typecheck, web build and
532 tests passed. Verified the shipped inspector bundle and ran the arena
with two windows. MCP save, conflict rejection, reopen and headless group
launch passed. No manual inspector interaction or performance claim for
maximum field churn. Only dynamic signed integer data on Place players is
wired in. Upgrade both ends together. Before main test other desktop
platforms, capture inspector evidence, run the merged-tree gate and publish.
