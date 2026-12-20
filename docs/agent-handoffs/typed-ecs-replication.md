# Typed ECS replication 5.1.0

Base b6d3c04823. Extend Replica and Place for arbitrary bound ECS entities, typed fields, native transform members, inspector, MCP, access control, lifecycle and regression evidence.

3419d3f93d2e933c4a61a79d6048e92b96467ed2 — docs/devlog/systems.json, docs/features/typed-ecs-replication.json. Feed generation and staged privacy check passed. Next implement type and binding checks.

d4bec25b2da20031be0056d9c12f1debc799fdff — engine/net/replica/EcsFields.h and EcsEntities.h, apps/place, tests/place/place_tests.cpp. Initial filter selected no tests. Full test name exposed an invalid vector assembled by chaining Json::push. After fixing this, 37 checks passed for real native storage, type guards, owner transfer, removal and reuse. Next connect the inspector and verify the combined suite.

018b82c9661e1e29283cf3f753dd0256b4b68d96 — ReplicationInspector.tsx, replicaFields.ts and web tests. Four focused native suites passed (Place 127 checks, Secure 1260, Replica 57561 and headless groups). Next verify typecheck, packet budgets, sample scene and persistence.

e3745f38858da88184d8b69c5a38c691655b8b51 — EcsEntities.h, EcsFields.h, PlaceServer, arena sample and tests. The mirror and malformed-number probe passed 43 checks before adding four checks for typed server reads and already projected entities. Studio typecheck, bundle and 534 web tests passed. Next run the final combined gate.

fd560246d06028f17339c1f504c8dd9317e177d4 — docs/multiplayer-wave-one.md and Replica and Place skills. Fast Debug rebuilt, Studio web assets staged and privacy check passed. Next record combined evidence on this revision and check release branch.

7bb5e9eb5ba9113a4db8c5a221ae868c857a4aa4 — macOS combined verification.
Built Place and Studio, passed Place 137 checks, Replica 57561 checks, secure
1260 checks, group and Studio session tests. Verified native mirror, owner
revocation, replacement entity safety and invalid requests. Web typecheck,
bundle and 534 tests passed. Verified shipped inspector assets, two real
windows, concurrent headless groups and MCP save/conflict/reopen/launch.
No manual inspector clicks or high-frequency field stress test. Named entities
are ECS state, with no automatic render or physics object. Before main test
other platforms, capture inspector evidence, run the main gate and publish.
