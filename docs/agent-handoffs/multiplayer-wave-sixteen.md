
# Multiplayer wave sixteen · 2026-12-20

Branch codex/aiv510-multiplayer-wave16 from f8eda93f01, including v5.0.0. e473704c2f6ead2379ed7aced3f9e877dde29ac7 - docs/devlog, docs/agents/feature-policy.json and docs/features/multiplayer-wave-sixteen.json. Site feed regenerated, staged checks passed. Next isolate worker control and expose process telemetry.

a5a8b9fdb2a6ee14fc8ce1b8429958a0fd515506 - apps/server/main.cpp, apps/editor/core/OnlineOps.cpp, apps/studio-web/src/panels/LobbySettings.tsx. New --control-loopback option and optional process fields on online_fleet_status. Staged checks passed. Next verify native worker and Studio packaging.

872d0656133c518d4303b1825d9a1466772a36b2 - tools/online/worker_agent.py and tools/online/server.py. Agent CLI, Studio web compilation and staged checks passed. Next test signed allocation, scaling and graceful idle retirement with two processes.

4701e2c3eeb271d2f12cc8309250c152243d9084 - tests/online/online_backend_test.py and tests/online_mcp.py. Python 3.12 agent_checks smoke with existing macOS game tools passed two signed workers, wrong key refusal, warm placement, capacity spillover, CPU/RSS and restart. Studio Chromium fixture showed both process metrics. Fresh post-merge CTest pending.

2eefe34bf2e3009f2bebd691bdeb160555f7b418 - docs/online-backend.md and skills/network/aiverse-online-backend/SKILL.md. The [test record](../evidence/multiplayer-wave-sixteen-2eefe34bf2.json) includes the exact commands. Three CTest suites online_backend, online_mcp and studio_session passed plus 29 web tests, packaged binary checks and tools/mcp/audit_registry.py. The [Studio capture](../evidence/multiplayer-wave-sixteen-agent.png) used a Chromium fixture. Live CPU/RSS and scaling used two local agents and battle processes. No client protocol or save format changes. The new signed operator verbs are limited to fixed worker slots. No separate physical hosts, OS provisioning, cross-host recovery or Windows verification. Main quick gate and publication NOT RUN on this version branch. No push runs returned for the base SHA. Next verify two separately hosted slots over private forwarding, including host loss and report delivery before enabling production scaling.
