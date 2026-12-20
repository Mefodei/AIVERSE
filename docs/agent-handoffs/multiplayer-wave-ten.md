
0963ccb29107ac6da0e538c7fc0fc31e0d28df08 - docs/features/multiplayer-wave-ten.json, docs/agents/feature-policy.json, docs/devlog/systems.json and live/site.json. Feed generation and privacy checks passed. Next implement managed worker routing and recovery.

bbfeaf6582f343eb8be852ace4aa7ade2c89766b - apps/editor/core/OnlineOps.cpp and tests/online_mcp.py. Diff and privacy checks passed. Next build MCP and verify managed routing against the updated backend.

c147e1d24e9a661cc61040c1a735323aed1972e6 - apps/studio-web/src/panels/LobbySettings.tsx, lobbyPolicy.ts and tests/lobbyPolicy.test.mjs. 28 Node tests passed. Isolated web builds lacked type-blocks.json then mark.png. Retry with both source dependencies and stage the bundle.

edff75a1bfee2aba27b1e0f28bcb25cf305a1848 - tools/online/server.py and tests/online/online_backend_test.py. Default interpreter lacked scrypt. Python 3.12 online_backend_test passed real worker demand, crash, rematch, idle shutdown before startup and shutdown cleanup refinements. Web bundle built with both dependencies. Initial staging rejected a non-package folder name, corrected by copying the build to CMake input. Next retest final sources via CTest.

2a5eedd70d7884ca11115293fff1871e6329182a - docs/online-backend.md and skills/network/aiverse-online-backend/SKILL.md. [Test record](../evidence/multiplayer-wave-ten-2a5eedd70d.json) covers native Online, MCP and Studio suites and 28 web tests. [Dedicated servers](../evidence/multiplayer-wave-ten-pool.png) used a Chromium test bridge. Native operations and worker crash recovery were tested separately. Local loopback only. Requeue after worker loss restarts simulation. No supervisor failover. Next squash into 5.1.0. Other hosts and release pending.
