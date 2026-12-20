
# Multiplayer wave eighteen · 2026-12-20

Branch codex/aiv510-multiplayer-wave18 from 6ba1a2e3de. 4f1987163218267a19262c8a88acd961bb5cf156 registered docs/features/multiplayer-wave-eighteen.json, docs/agents/feature-policy.json and docs/devlog/systems.json. Site feed regenerated and staged diff passed. Next extend BattleControl and Online lockstep recovery to remote nodes.

b13c451c76023353c26f7dc73cb6e6d2bcbeff11 adds expiring hosted matches in engine/net/server/{BattleControl.cpp,BattleControl.h,Server.h,ServerHosted.cpp}, apps/server/main.cpp and the recovery field in apps/editor/core/OnlineOps.cpp. Privacy and staged diff passed. Build started. Next wire Online renewal, Studio and failure tests.

308dd663a74b5a2e8ba5a4cb4179a3b58cf7c94c wires tools/online/{server,worker_agent}.py, apps/studio-web/src/panels/{lobbyPolicy.ts,LobbySettings.tsx} and tests/online/online_backend_test.py, tests/online_mcp.py and apps/studio-web/tests/lobbyPolicy.test.mjs. Native online_backend (43.52 s) and online_mcp (4.82 s) passed. Two secure peers recovered from a killed relay on a cold agent. Late renewal refused after lease expiry. TypeScript, Vite, 29 Node tests and Chromium fixture with both toggles passed. Next review lost acknowledgements and supervisor restart, document and verify package.

a90ed0aa56fa0f7c2447927312808a42ef6eb42d updates tools/online/server.py and tests/online/online_backend_test.py. On lost restore acknowledgement the supervisor proved ownership by signed renewal without allocating a second copy. Online restart expired orphan tickets. online_backend passed (43.03 s) and online_mcp passed (3.68 s). Next document deployment prerequisites and verify packaged Studio.

58f92d11d96216b4d376157f2b34b11cefa4e150 updates docs/online-backend.md and skills/network/aiverse-online-backend/SKILL.md. The [test record](../evidence/multiplayer-wave-eighteen-58f92d11d9.json) covers online_backend, online_mcp, studio_session, 29 Node tests, packaged web assets and MCP registry. [Studio panel](../evidence/multiplayer-wave-eighteen-studio.png) captured in Chromium with mock bridge. Two local secure peers continued the same match on a second region label using an ECS checkpoint and replay. The peers were supplied replacement tickets by the test harness. No real WAN, capacity benchmark or end-to-end graphical autoJoin run. Use synchronized clocks with less than one second difference. Supervisor loss expires orphaned requests. Progress since last agreement can be lost.

Next squash into 5.1.0. Before main run the merged-tree Mac quick gate, validate deployment across physical regions and complete publication.
