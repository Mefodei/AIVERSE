
47704444e941feba2922779e9f0f1d54c5fe2436 - docs/features/multiplayer-wave-fourteen.json, docs/agents/feature-policy.json and docs/devlog. Feed and staged checks passed. Next add managed worker lifecycle and Studio packaging.

98f2858ef901c046e32f748df817fa488f96a303 - apps/actor/server.cpp and engine/actor, apps/studio-native CMakeLists.txt. Existing makefiles did not yet expose aiverse_authority_worker. Reconfigure via existing server target, then check packaging and supervision.

e727423f0991a717ceabd4604340b5c52d363619 - apps/editor/core/AuthorityPools.h, WorldPersistenceOps.cpp and apps/studio-native/StudioTools.h. Existing server target reconfigured and built successfully. Next verify native worker packaging, crashes and operator controls.

814b9acfd2ba66199311cbb22deeb25751ebec63 - apps/editor/core/AuthorityPools.h. Initial MCP build failed on three ambiguous Json::number calls. Explicit int64_t conversion applied. Next run MCP operator test.

2583cbfeedb3335b74d986f08fcb6aceb1e8c53d - tests/world/world_persistence_mcp_test.py. Rebuilt aiversemcp and sibling worker. Stdio test passed collision refusal, kill and promotion, reserve replacement, manual restart, stop, offline reopen and wrong-seed retry exhaustion. Next check Studio controls.

4e21ac4ca8a5c39470a539783d7b6dcbb28842dd - apps/studio-web/src/panels/WorldHandoff.tsx, WorldPersistencePanel.tsx, types.ts and apps/studio-native/tests/StudioSessionTests.cpp. TypeScript, Vite and Chromium fixture with start/restart/stop and active address switch passed. Next check a frozen standby and native session project guards.

b64d8fa64b8ec23ef34356ff5bbeedf251af0ddd - apps/actor/server.cpp, apps/editor/core/AuthorityPools.h and tests/world/world_persistence_mcp_test.py. Added periodic wait reports and SIGSTOP acceptance test. Staged checks passed. Next rebuild, run full focused gate and verify packaging.

81031cff5892d5a7fe921fc04726e73394da2821 - docs/online-backend.md and skills/world/aiverse-persistent-world/SKILL.md. [Test record](../evidence/multiplayer-wave-fourteen-81031cff58.json) covers five CTest suites, 28 Studio regression tests, bundle and MCP audit. [Studio panel](../evidence/multiplayer-wave-fourteen-pool.png) exercised in Chromium with a test bridge. The stdio host started local workers, replaced a killed owner and a frozen standby, performed operator restart and stop and reopened the save offline. No multi-host deployment, Windows support or remote provisioning. Next squash into 5.1.0. Other platforms and publication pending.
