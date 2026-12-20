# Multiplayer wave four

Base 8818d40678. Configure Place snapshot delivery and inspect per-peer traffic in Studio. Verify limits, isolation, metrics lifecycle and secure sessions.

36154fdd291c0e07e5a4c591257a4089efa91ee2 — docs/features/multiplayer-wave-four.json, docs/agents/feature-policy.json, docs/devlog roadmap and feed. Whitespace and privacy checks passed. Next connect scene limits to Place and test the actual snapshot cadence.

f5f2fef89963e4335ab8afc3ca518b2cf77fc18b — apps/place/PlaceServer.cpp and PlaceProtocol.cpp, examples/place/prefabs.json, tests/place/place_tests.cpp and tests/editor/replica_fields_mcp.py. Staged checks passed, native run pending per-peer API. Scene overrides only specified fields. Next build coupled Place and Studio tests.

72d6ec4c2bb5b160d3e6f4387382edabd2a9f926 — engine/net/replica/Replica.h, ReplicaServer.cpp and tests/replica/replica_peer_tests.cpp. Syntax, whitespace and privacy checks passed. Next run the new slot lifetime and bandwidth isolation tests.

c5fb9735157f1fd0dabd323a6b168ba4c794b6a9 — apps/place/StudioSession.cpp, apps/studio-native/StudioPlaceGroup.h and StudioHost.cpp, StudioSessionTests.cpp and tests/place/studio_group.py. Staged checks passed. Next exercise real server samples and the native parser.

9b5d180b505b207919c8e45b7123fb134d21a209 — apps/studio-web types, PlaceGroup, ReplicationInspector, replicaFields and tests. Production Vite build and 15 Node tests passed. Browser component using a test file bridge saved 24 snapshots/s, 64000 B/s and 8192 B/snapshot. Next verify actual peer traffic and package the UI.

3f233f3ec0696e95fdb8fa4740371df1efefce84 — engine/net/replica/ReplicaServer.cpp and tests/replica/replica_peer_tests.cpp. Review found that the removal list could exceed the packet cap. Sort before sizing, reserve both count widths and carry unsent removals forward. Diff checks passed. Next run the 900-object regression at 512 bytes and the combined suites.

900e2b3523b199be1611ac73d1a4fa6323431677 - docs/multiplayer-wave-one.md and skills/network/aiverse-replica/SKILL.md. Initial studio_session attempts timed out in the local agent fixture during compilation. Isolated zsh profile and the original timeout passed both separately and as part of the five suites. Final [test record](../evidence/multiplayer-wave-four-900e2b3523.json) covers five native suites, 46 Replica tests, 23 delivery checks, 15 Node tests, graphical reconnect and MCP save and launch. [Inspector](../evidence/multiplayer-wave-four-budget.png) used a test file bridge. [Game component](../evidence/multiplayer-wave-four-monitor.png) replayed a real two-client sample through a test bridge. At tick 140 both connections had 31 snapshots, five relevant objects and a 32000 B/s budget. Verified the native status parser and two-client telemetry lifecycle separately. Next squash into 5.1.0. Other platforms and public release pending.
