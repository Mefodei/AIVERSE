
# Multiplayer wave seventeen · 2026-12-20

Branch codex/aiv510-multiplayer-wave17 from 31db797eb7. 4cdfa9e3d1a765c51c9a442429cb1cccd2b30a34 registered docs/features/multiplayer-wave-seventeen.json, docs/agents/feature-policy.json and docs/devlog/systems.json. Site feed regenerated, staged diff clean. Next implement native probes, fleet ranking and Studio controls.

4f8b32cabf824a4b8a88a5268b0b2c244b1d2a8b adds engine/net/online/Online.{cpp,h}, OnlineLua.cpp probe support, apps/editor/core/OnlineOps.cpp region validation and the tests/online/online_client_tests.cpp assertion. Staged diff and privacy scan passed. Native build started. Next wire service endpoints and the live UDP fixture before running integration tests.

f588be7365dbf39b84feff8550612add1f426012 wires tools/online/server.py, apps/studio-web/src/panels/LobbySettings.tsx and lobbyPolicy.ts, apps/studio-web/tests/lobbyPolicy.test.mjs, tests/online/online_backend_test.py and tests/online_mcp.py. Initial TypeScript build found a missing JSX brace, corrected before commit. TypeScript + Vite passed. CTest online_backend passed (25.93s), online_mcp passed (5.18s), including native UDP and controlled group scores. Chromium fixture with mock Studio bridge registered eu-west, drained eu-east and rendered both. Next harden probe concurrency, document and run packaged checks.

b3b4724ee8863a31cb3c1c817dcb7b341a69d469 bounds engine/net/online/Online.cpp probes, updates apps/editor/core/OnlineOps.cpp schema help and strengthens tests/online/online_{client_tests.cpp,backend_test.py}. Staged diff passed. Previous tests predate this change. Next rebuild, run overlapping requests and check an expired populated report.

8020bb5bfa48b093e7f431a1999e3c8f00343cba updates docs/online-backend.md and skills/network/aiverse-online-backend/SKILL.md. The [test record](../evidence/multiplayer-wave-seventeen-8020bb5bfa.json) covers online_backend, online_mcp, studio_session, 29 Node tests, packaged web assets and MCP registry. [Studio panel](../evidence/multiplayer-wave-seventeen-studio.png) captured in Chromium with mock bridge. Native UDP ran on loopback. Regional differences used controlled reports. No live WAN, browser UDP or multi-platform validation. The feature requires explicit probes before ready or join. Existing callers retain load placement.

Next squash into 5.1.0. Before main run the merged-tree Mac quick gate, validate geographically separated deployments and complete publishing.
