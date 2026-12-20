# Client ECS mirrors

From f2bea34774. Track live named objects using trusted local component policies in an isolated client World. Test changes, stale identity, owner clearance and retirement.

f52bcd7e463872675a943170c996938a6bde60cc — docs/features/replica-mirrors.json and network roadmap registered. Feed generation and staged checks passed. Next connect the isolated mirror lifecycle to PlaceClient poll.

e7f0f507ce5ba1034eecdf6891551a201f846d10 — engine/net/replica/EcsMirrors.h, EcsFields.h, apps/place/PlaceClient.cpp and .h, tests/place/place_tests.cpp. Staged checks passed. Next run Place and Replica with owner transfer and invalid snapshots.

ed127b7f8e15f34ae27d9dfde7ee094a0967ae35 — Replica.h and ReplicaClient.cpp expose a local lifetime counter for EcsMirrors.h and PlaceClient.cpp. Added visibility and 180-tick mutation checks in tests/place/place_tests.cpp. Initial Replica run passed 57561 checks. Next verify Place under its performance configuration.

5a26e2813811c1274a81210162811decc8aa936b — docs/multiplayer-wave-one.md and skills/network/aiverse-replica/SKILL.md. Catalog check passed (339 skills). Next confirm tests with the configured Place performance gate.

52e45272af65376f92c379cd0c1e8dba802a883f — docs/multiplayer-wave-one.md now matches the preceding host example. Initial Debug run failed the 523-body server tick budget at 8.150 ms vs <5 ms. AIVERSE_PLACE_FAST_DEBUG enabled, focused mirror test passed 17 checks. Next verify the four network suites without concurrent load.

ba843e8d72fd1ce7e374c9825c455782b56679b6 — Mac Debug with AIVERSE_PLACE_FAST_DEBUG passed all four suites. Replica 57561, Place 164, secure 1260 checks plus Studio headless group. Place 523 bodies average server tick 1.011 ms, worst 10.097 ms, 28780 bytes/s per client. The server benchmark is separate from the 180-tick mirror regression. Arena headless groups passed concurrent launch, independent stop and reconnect. See docs/evidence/replica-mirrors-ba843e8d72.json. Next run cross-platform and main quick gates before release. No new UI or automatic rendering.
