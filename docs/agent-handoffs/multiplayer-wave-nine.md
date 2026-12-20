# Multiplayer wave nine

Plan: reuse Online parties, codes and team matchmaking. Add opt-in queue-specific lobby discovery, native and Lua client actions, Studio and MCP configuration, real server tests.

d6c7801aa74ff4ab11a90caf31047fa4747e3fbe - docs/features/multiplayer-wave-nine.json, docs/agents/feature-policy.json, docs/devlog. Python 3.12 feed, whitespace and privacy checks passed. CTest lists online_backend and online_mcp. Next wire Studio and MCP to the online party configuration.

ebbd409145ffb8a3ab5f6d01bc7555f5459d3afa - apps/editor/core/OnlineOps.cpp, apps/studio-native/StudioTools.h, tests/online_mcp.py. Revision-checked lobby settings. Diff and privacy checks passed, native verification pending.
5cb9f15039ac47f66b66492408f0b830e2d5f8a0 - engine/net/online/Online.* and OnlineLua.* and tests/online/online_client_tests.cpp. C++ and Lua adapters. Next run online_backend.
89115ee8712958e9aa4579c017e1f9a81a503ebd - apps/studio-web/src/panels/LobbySettings.tsx, ToolPanel.tsx, lobbyPolicy.ts and tests. Three Node lobby policy tests passed. Next browser fixture.
623a51aee105791349be794728131a7828c86f25 - tools/online/server.py and tests/online/online_backend_test.py. Standalone room checks passed with the server agent. Next integrated CTest and real battle allocation.

c6a5a4fe0d41af73ba4dd97060de22ac34f83001 - docs/online-backend.md, skills/network/aiverse-online-backend/SKILL.md and Online manifests. [Test record](../evidence/multiplayer-wave-nine-c6a5a4fe0d.json) covers native Online, MCP and Studio suites and Studio web tests. [Lobby settings](../evidence/multiplayer-wave-nine-lobby.png) used a browser test bridge. Native operations and server were tested separately. The initial dependency build used an invalid voice target, corrected to aiverse_voice_relay_app. Online parties issue battle tickets only. Next squash into 5.1.0. Other hosts and public release pending.
