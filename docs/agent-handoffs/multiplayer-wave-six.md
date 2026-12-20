# Multiplayer wave six

Planned on 5.1.0: owner field prediction and reconciliation, adaptive presentation, Studio controls, independent link profiles, and load tests.

74e29335d60901b650339ea10bc6fa50f91f65aa - docs/agents/feature-policy.json, docs/devlog, docs/features/multiplayer-wave-six.json. Default Python rejected the feed script syntax. Python 3.12 feed generated 22 files. Diff and privacy checks passed. Next integrate runtime and Studio.

0303cf8ce7f4be3e49e68b35f9e662cbc812a936 - examples/place/arena.json, tests/editor/replica_fields_mcp.py and tests/place/place_tests.cpp. Added 240 consecutive writes with unequal latency and datagram loss plus a scene round trip. Diff and privacy checks passed. Awaiting prediction API for execution.

e491cea3ee90d9bf2d7ca5bba75c07b2de8cbc5f and 1f8d4de43fbed30f43754d7b58ca1994f2f176fd - apps/studio-web, apps/studio-native and apps/place/StudioSession.cpp plus tests. 20 Node tests and Vite passed. Native compile found ambiguous client number.

9bf7549a0effdf1f85217f72d22ac800800f8dfb, 1543e94a040d1eab9b83ade0792a537c0b3bd5b3 and 619aa246f6afc4bc111da1b41bc60e15bf758dfd - apps/place prediction, engine/net/replica/Ecs* and tests/place/place_tests.cpp. Initial native builds failed ambiguous Json::number calls in StudioPlaceGroup.h and load checks. Integer casts fixed. Place build passed. Owner mirror and lease test passed 50 checks. Asymmetric load failed 2 of 968 checks: final request exceeded the 30 messages/s allowance and remained predicted. Next handle refused assignments and rerun.

d8d835b63a88cd9d6910827e09d277f34f4c5ff3 - engine/net/replica/{Replica.h,ReplicaServer.cpp,EcsEntities.h,EcsFields.h}, apps/place/{PlaceClient.*,PlaceView.cpp,PlaceServer.cpp}, tests/place/place_tests.cpp. Rate-limited assignments now retire in the reliable owner projection without running the request. Public owner visuals use the predicted pose. The asymmetric test passed 972 checks with 14 requests outstanding before drain and 156.4 vs 75.0 ms interpolation. The mirror, visual and lease test passed 52 checks. Next verify Studio policy limits and packaged clients.

7fb5f12da58a50bc6787fc44728a5f42e9987645 - apps/studio-web/src/panels/replicaFields.ts, replicaFields.test.mjs, docs/multiplayer-wave-one.md and skills/network/aiverse-replica/SKILL.md. Vite and 20 Node checks passed. Browser fixture initially picked the wrong field container. Scoped to Gate.open, confirmed save. CTest 4/5 suites passed. Place exposed a duplicate mirror regression. Evidence recorder discarded this failed run because the checkout advanced while tests were running.

bed43c9f1e11c85de3fc975b00927f1eeb50d5e0 - apps/place/PlaceClient.cpp. Preserve kNullEntity on duplicate tracking. Diff and privacy checks passed. Next rerun the mirror test and all five suites with unchanged checkout.

5171b29990fcd5f9223f8ba8e32cc8ce387dbd50 - final verification of the implementation through bed43c9f1e. Duplicate mirror regression passed all 57 checks. [Test record](../evidence/multiplayer-wave-six-5171b29990.json) covers five native suites, 20 Node tests, graphical reconnect and MCP policy save and launch. [Inspector](../evidence/multiplayer-wave-six-policy.png) saved Gate.open through a browser file fixture. [Game component](../evidence/multiplayer-wave-six-links.png) used a browser test bridge to control a real secure group. Client 1 dropped 6 of 154 attempts while client 2 dropped none. These passive clients had no predicted writes. The separate native load test exercised corrections and replays. Native command and status handling tested separately. Next squash into 5.1.0. Other hosts and public release pending.
