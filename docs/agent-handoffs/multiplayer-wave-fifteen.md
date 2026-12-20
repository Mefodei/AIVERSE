
3fc9d162977930bd3cd34f4a6a7a04d645e6ce76 - docs/features/multiplayer-wave-fifteen.json, docs/agents/feature-policy.json and docs/devlog. Feed and staged checks passed. Next implement signed fleet monitoring and Studio authoring.

b036255e83e55c766b39579e3f85e287c1c9b1b1 - apps/editor/core/OnlineOps.cpp and apps/studio-native/StudioTools.h. Staged checks passed, built network server and ticket tools. Next test registry and implement signed load placement.

10de0b0be70f40067b35b95f977452da551c7713 - tools/online/server.py, tests/online/online_backend_test.py and tests/online_mcp.py. Python CLI and staged checks passed. Next verify two real hosts, dynamic drain, invalid configuration and Studio MCP authoring.

91f654b4036c1f5d48bc9e02f57bf3db4be132c6 - apps/studio-web/src/panels/LobbySettings.tsx, ToolPanel.tsx, lobbyPolicy.ts and tests/lobbyPolicy.test.mjs. online_backend and online_mcp passed. Chromium fixture registered a second host and drained the first. Added visible match counts after capture review. Next verify refreshed UI, asynchronous reporting and final package.

d33da451949ca334961a55f890eceae08d7a0481 - apps/editor/core/OnlineOps.cpp and tests/online_mcp.py. Staged checks passed and Chromium verified two node load rows. Next verify native status freshness and aggregate cap in the final build.

dbe7828861df1b21a3107002f30040cb3c4952d3 - tools/online/server.py and tests/online/online_backend_test.py. online_backend and online_mcp 2/2 passed including asynchronous signed reports from both nodes and fresh/stale telemetry. Next document deployment and verify packaged Studio.

bb5a32314029b8d18054db4643f20cc86017b068 - docs/online-backend.md and skills/network/aiverse-online-backend/SKILL.md. [Test record](../evidence/multiplayer-wave-fifteen-bb5a323140.json) covers four CTest suites, 29 Studio regression tests, bundle and MCP audit. [Studio panel](../evidence/multiplayer-wave-fifteen-fleet.png) exercised in Chromium with a test bridge. Two local battle server processes verified signed placement, drain, capacity limits, loss and resume. No separate physical hosts, automatic host provisioning or remote match migration tested. Next squash into 5.1.0. Other platforms and publication pending.

## 2026-12-17 — Wave 15 integrated into 5.1.0

Remote refs verified with `git ls-remote --heads origin 5.1.0 codex/aiv510-multiplayer-wave15`.
The feature tip eff679b185887ba2d4efa9dbf643b1e17bf193c8 and the release squash c3fc0ee1c02054089e3c8c294a37acfbf1573c61 had identical trees before this handoff. The source branch retains the individual stages.

- Wave 12, 516df87938cf85bcda21e6c8da23a22bb6a0f254, added durable authority transfer.
- Wave 13, 53a71e08af81ff9f0d1c0399eb77813931e1e137, added client failover.
- Wave 14, 055de48ec046b8da7c18c9196350378c8f6355b9, added supervised local actor pairs.
- Wave 15, c3fc0ee1c02054089e3c8c294a37acfbf1573c61, added load-based placement for new remote lockstep matches.

### Implementation and compatibility

`tools/online/server.py` reads opt-in fleet arrays and polls signed BattleControl endpoints. `apps/editor/core/OnlineOps.cpp` and `apps/studio-native/StudioTools.h` expose online_rooms_get, online_rooms_set and online_fleet_status. The controls live in `apps/studio-web/src/panels/LobbySettings.tsx` and `lobbyPolicy.ts`. See [operator instructions](../online-backend.md#remote-battle-servers) and [skill](../../skills/network/aiverse-online-backend/SKILL.md). Wave 15 leaves the world save format, game client protocol and database schema unchanged. Existing queues keep their existing hosting policy. Restart Online for hosting mode changes. Keep fleet-status.json available to Studio and synchronize online.json to the service.

### Verification and next task

On macOS, `ctest --test-dir "$B" --no-tests=error -R "^(online_backend|online_mcp|aiverse_battle_tests|studio_session)$" -V --timeout 400` passed 4/4. `node --experimental-strip-types --test apps/studio-web/tests/lobbyPolicy.test.mjs apps/studio-web/tests/replicaFields.test.mjs` passed 29/29. [Evidence](../evidence/multiplayer-wave-fifteen-bb5a323140.log.txt) includes packaged UI checks and the MCP registry audit. The [Chromium capture](../evidence/multiplayer-wave-fifteen-fleet.png) used a simulated bridge. Two real server processes ran on one machine. GitHub Actions returned no push runs for the release squash at handoff time. The merged-tree main gate and site publication were NOT RUN on this version branch. The feature readiness check still lists publishing.

Next implement a host agent for trusted, authenticated remote worker lifecycle and CPU/RAM telemetry. Start with the process lifecycle in `apps/editor/core/AuthorityPools.h` and the placement policy in `tools/online/server.py`. Keep remote lockstep workers separate from persistent actor ownership. Verify on two physical hosts before claiming cross-host behavior. Automatic remote provisioning, autoscaling and migration of running remote matches remain open.
