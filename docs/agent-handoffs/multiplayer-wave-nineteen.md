
# Multiplayer wave nineteen · 2026-12-20

Branch codex/aiv510-multiplayer-wave19 from 1ef5e0c06f. e5ec9f623230cb46c18ffd797789ca55e685e249 updated docs/features/multiplayer-wave-nineteen.json, docs/agents/feature-policy.json and docs/devlog/systems.json. Site feed regenerated and staged checks passed. Next persist confirmed relay checkpoints and lease deadlines and test restart between worker failure and restoration.

c59c548000afa606d65d6cc87066fb7a2948de03 added tools/online/db/003_recovery.sql, tools/online/server.py and tests/online/online_backend_test.py. online_backend failed at 18.86 s on the first cold reopen because captured_ms was absent when saving the agreed checkpoint. Next fix capture time, assert its persistence before shutdown and rerun.

542d3cc942e539ae51c26a9b2626027ea472f66c corrects agreement timestamps, adds counters in tools/online/server.py, apps/editor/core/OnlineOps.cpp and apps/studio-web/src/panels/LobbySettings.tsx with tests/online/online_backend_test.py and tests/online_mcp.py. online_backend passed (38.80 s), including two cold database reopens and a dropped acknowledgement. Studio TypeScript/Vite passed. Chromium initially sampled before registration. With longer waits it registered two hosts, enabled recovery and verified the displayed counts using a mock bridge. Next strengthen restart validation and check the package.

1a4cfab2d331c649b2af23873749215156e2b54a hardened tools/online/server.py and tests/online/online_backend_test.py. online_backend passed in 38.01 s with a separate Online HTTP process killed after a verified waiting response, actual fleet telemetry, subsequent cold reopen and two peers recovering through a cold agent. online_mcp passed in 4.95 s including the checkpoint counters. Next update the deployment guide, then run the combined evidence check.

cfa67f0f14b7cc252fb04b6f3646859cc6910096 updates docs/online-backend.md and skills/network/aiverse-online-backend/SKILL.md. The [test record](../evidence/multiplayer-wave-nineteen-cfa67f0f14.json) covers online_backend, online_mcp, studio_session, Node tests, packaged web assets and MCP registry. [Studio panel](../evidence/multiplayer-wave-nineteen-studio.png) captured in Chromium with mock bridge. The peers were supplied replacement tickets by the test harness. No real WAN, capacity benchmark or end-to-end graphical autoJoin run. Use one supervisor on a trusted database and keep clocks synchronized. Checkpoint loss remains possible outside the recovery window.

Next squash into 5.1.0. Before main run the merged-tree Mac quick gate, validate deployment across physical regions and complete publication.

70a1e5b428ebcab68256697a811750df14e9f2e9 registered net control exemptions in engine/compute/ComputeTwinCatalog.h. The initial readiness check detected the changed catalog. Repeated the full [focused run](../evidence/multiplayer-wave-nineteen-70a1e5b428.json) with that catalog. Three CTest suites and web tests passed. Next integrate the version tree.

## Native autoJoin follow-up

691a60763b93ba951bafb9b19e65f924980f66e7 updates tests/online/online_backend_test.py and tests/online/online_client_tests.cpp, docs/online-backend.md and docs/features/multiplayer-wave-nineteen.json. The regional test now supplies only guest sessions. Both native hosts queue through HTTP. During recovery both keep the original request and match IDs, see waiting without tickets, then deliver fresh tickets via autoJoin. The peers verify the restore tick and hash, join the new relay and compare confirmed ECS checksums after 20 ticks.

Mac deterministic build of aiverse_online_tests passed. CTest online_backend passed in 45.90 s and online_mcp in 3.87 s. The structural manifest check passed. The test signals transport loss through lostBattle and uses loopback HTTP. The local worker scenario retains the manual ticket path. Next exercise the graphical transport disconnect and deployed regions. Mac quick NOT RUN on this version branch.

b1f53617744422b2b59e261f8ad980d5a6b770ab completed two missing fields in docs/agents/feature-policy.json for ECS and the licence ledger. dfa2d2f4a2b021565aa78b7a6f49b17f2c770213 links the [fresh report](../evidence/online-host-recovery-510.json) with all three suites passing including studio_session. The full audit against ce157244d5 still reports 32 errors. There are 29 done roadmap items with pending checks, plus publishing and dependency readiness messages for wave nineteen. Reconcile platform and performance evidence before main. Release tag membership alone cannot close those checks.
