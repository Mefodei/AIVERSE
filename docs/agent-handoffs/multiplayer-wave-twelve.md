
31bf9f63aea4a4173588a573d292c1298a747308 - docs/agents/feature-policy.json, docs/features/multiplayer-wave-twelve.json and docs/devlog. Feed, diff and privacy checks passed. Next implement exclusive standby and checkpoint handoff.

535f6155a1ea7871a190336f83dfaa2240827b53 - apps/actor/server.cpp. Diff and privacy checks passed. Next build actor authority targets and validate ownership, recovery and tick parity across processes.

372e0aabfe5de7f4e79aa7c70a382ce773502c5c - apps/editor/core/WorldPersistenceOps.cpp, apps/studio-web/src/types.ts, panels/WorldPersistencePanel.tsx and WorldHandoff.tsx, tests/world/world_persistence_mcp_test.py. Server built. Actor suite compilation blocked by the old baked template macro. Next use platform::templatesDir and run the suites plus browser verification.

ee3565d2779066618350d163f9f7d4626e8e4d22 - tests/actor/tests.cpp and vehicles.inc. Template macro replaced. Studio web bundle built and Node tests passed. Next check native targets and launch handoff tests.

528e5c775184f3a1fded0f2a4cf26c77c5928ee0 - tests/actor/authority_handoff.py, tests/actor/tests.cpp, engine/actor/CMakeLists.txt. Initial cold launch exceeded ten seconds, refusal timeout extended. Process-local hashes differed. Both planned and crash transfers produced byte-identical full durable checkpoints to uninterrupted tick 150. Wrong UUID/seed, missing and stale worlds rejected. Three focused CTest suites passed before adding the section check. Next verify native sections and CTest registration.

14e13d9348c9190de8ee0a75b449a8c9c1cbb988 - docs/online-backend.md, skills/world/aiverse-persistent-world/SKILL.md. Initial authority_world_persistence section check failed at sim.controllers. Legacy restart format omitted the controller. Next upgrade and retest.
6df939bc5d09cbaa01282bcd82fb059859d9d17e - engine/world/NativeRestartState.h, tests/actor/tests.cpp. Version 2 persists validated controllers, v1 uses slot defaults. Staged diff and privacy checks passed. Next run process and codec tests.

7538875b7112b36046e5adf915deb7d5956621f7 - docs/online-backend.md and skills/world/aiverse-persistent-world/SKILL.md. [Test record](../evidence/multiplayer-wave-twelve-7538875b71.json) covers five CTest suites, 28 Studio regression tests, bundle and MCP audit. [Studio panel](../evidence/multiplayer-wave-twelve-handoff.png) exercised in Chromium with a test bridge. Planned takeover at tick 96 and forced process loss matched the continuous checkpoint at tick 150. Two local server processes with separate projects and one shared directory. No physical cross-host run, interactive client migration or partition testing. Next squash into 5.1.0. Other platforms and publication pending.
