# Two graphical clients recovering a hosted match · 2026-12-20

Scope from [the recovery contract](../online-backend.md#regional-lockstep-recovery). Test commit 7b229542fb9346be848c9f8d19ac1da500d4ac63 on 5.1.0 base ae427e45d835da005cfa2cc9581ceeb15cde6271. The test commit adds only tests/online/graphical_recovery.py. The Mac Debug deterministic binaries were built from the same runtime sources. See [command](../evidence/graphical-online-510.json) and [binary digests and observations](../evidence/graphical-online-510.log.txt).

Run on macOS with a graphical session. Build aiverse_client, aiverse_server and aiverse_battle in the same deterministic build. Run `python3.12 -B tests/online/graphical_recovery.py "$BUILD_ROOT"`. The isolated Training Range fixture mounts the engine UI assets and removes commands for the demo-only selection module. The Lua startup script signs two guests in and queues them once. All subsequent requests, timeouts, transport loss detection, rejoining and rendering use the stock clients.

| Case | Expected | Observed | Result |
| --- | --- | --- | --- |
| G1 | Two separate players in one match | Two Metal processes, distinct guest profiles, slots 1 and 2, agreed tick 60 | PASS |
| G2 | Killing the active relay causes automatic failover | The spare took the same match ID and seed. Both clients received restore tick 80 with unchanged seats and teams | PASS |
| G3 | Both views keep rendering and simulation advances | Frame counters advanced in each process after autoJoin. The spare recorded agreed tick 140 | PASS |

Two early fixture attempts lacked shared UI assets and the demo extension respectively. A separate capture run exited before meeting the observation window at 2700 frames. Normal runs use real time without this frame cap. The test covers local loopback with two independent relays. Real WAN, other OSes and recovery after simultaneous loss of both relays remain outside this check.

## Main integration

Owner authorized a one-time exception to strict acceptance and Mac quick for transferring ongoing development to main without a release. The quick build was stopped at 21% before CTest. No gate settings changed. Of 40 changed manifests, 34 had pending publication and 17 pending platform work. FLiTo, STRATA vertex pages and VIVID still have open implementation checks. Follow up on release evidence and the full merged-tree Mac gate before release. No version bump or tag.
