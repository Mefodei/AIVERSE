# Multiplayer wave five

Base 709f5693e1. Simulate mobile network conditions on real local secure sessions and inspect datagram counters. Test live changes, isolation, reconnect and cleanup.

2fc4dcfb1756c2fb6ed52e9f259d271e100758f9 — docs/features/multiplayer-wave-five.json, docs/agents/feature-policy.json, roadmap and feed. Whitespace and privacy checks passed. Next integrate the shared SimNet adapter under the secure Studio listener.

c2de0f27d460b59e63cae80f41446172afd21093 — apps/place/StudioNetwork.h and StudioSession.cpp, tests/place/studio_group.py. Python AST, staged whitespace and privacy checks passed. Next integrate SimNet, status decoder and Studio UI and verify profile changes on secure UDP.

0f70af7bcfb43471391c8c77ba9c50b43f002f49 and 5d00c04874cd3a2d35eef8c37f55ee8f6296bc75 — apps/studio-native/StudioPlaceGroup.h StudioHost.cpp and tests, agent handoff. Staged checks passed, native run pending.

27012cbf2e8d01e072f425040b149395416058f9 — engine/net/SimNet.{h,cpp} shared mobile datagram adapter and tests/replica/replica_simulated_port_tests.cpp. Replica passed 50 tests, 65979 checks. Headless group passed profile changes, measured loss and recovery.

998c76b8006533881946201eb3573049dee9c865 — apps/studio-web types, PlaceGroup, replicaFields and tests. Production Vite build and 18 Node tests passed. Next exercise the live selector.

4333b52af1f4b06be5141103e75cf80b646f47e9 - docs/multiplayer-wave-one.md and skills/network/aiverse-replica/SKILL.md. [Test record](../evidence/multiplayer-wave-five-4333b52af1.json) covers five native suites, 50 Replica tests, 18 Node tests, graphical reconnect and MCP scene launch. [Game component](../evidence/multiplayer-wave-five-simulation.png) used a browser test bridge to control a real secure group. At tick 525 the server confirmed Poor link with 1269 attempts and 22 drops. Native command handling and status parsing tested separately. Next squash into 5.1.0. Other hosts and public release pending.
