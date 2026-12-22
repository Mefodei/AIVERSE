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

## Fast regional recovery on main

Local working tree based on b0723e838a0060c29691a10ad2c9c2a37d8172ea. See
docs/online-backend.md for deployment and tests/online/graphical_recovery.py
for reproduction with --max-seconds 5. The final row adds --min-tick 600.
Debug deterministic Mac, two real Metal processes, two warm regional relays,
Online with --fast-recovery. SimNet affected gameplay UDP in both directions.
HTTP and the signed control path stayed local. Drops include both relay links.

| Profile | Seed | Restore tick | Both attached (s) | New agreement (s) | Drops / packets |
| --- | ---: | ---: | ---: | ---: | ---: |
| wifi | 51000 | 60 | 2.993 | 3.258 | 28 / 2508 |
| 4g | 52000 | 60 | 3.223 | 3.694 | 316 / 3339 |
| 3g | 53000 | 60 | 3.567 | 4.161 | 603 / 3869 |
| bad | 51000 | 60 | 3.669 | 4.309 | 904 / 3625 |
| 3g | 52000 | 60 | 3.519 | 4.109 | 719 / 3748 |
| 3g | 53000 | 600 | 3.548 | 4.141 | 2843 / 17576 |

Time starts before killing the primary. Both local simulations started at the
agreed restore tick. Match, seed, slots and teams survived. First new agreement
was two ticks later. All six runs also recorded regular checkpoints at +20,
+40 and +60 and continued rendering. The first iteration with regular checks
alone took 4.658 to 5.277 s and missed the deadline in four of five runs.
The final implementation keeps the 1450 ms lease and 1000 ms clock margin.
See engine/net/Rollback.cpp for the early confirmation, engine/net/server/ServerMatch.cpp
for the quorum and tools/online/server.py for renewal handling.

After a partial build crashed in the battle suite, rebuilding dependencies
resolved it. Final CTest passed ecs_cow_rollback_session_test, aiverse_net_tests
(1181 checks), aiverse_battle_tests (141 checks), online_backend and online_mcp.
Next steps include WAN and loaded fleet measurements, full Mac quick and
strict release checks on a clean tree. These local runs establish no WAN bound.

## Recovery candidate 7e44f775a823cbae7a16cf22fb3c82780f6ee69c

Based on cee45320b515dd0de3ffa27cdb9a57053e67d2a3, codex/fast-recovery-510.
Five focused suites passed. A repeat with numeric modes and lockstep MCP
failed online_backend during initial regional startup. Both peers reported
Disconnected before attaching (exit 9). The failed report is preserved as
docs/evidence/recovery-fast-7e44f775.json. It cannot certify acceptance.
Inspect synchronous ticket generation after the short lease starts.

The two graphical peers continued from tick 60 under 4g/52000 and bad/51000,
with new agreement after 3.837 and 4.288 seconds respectively. Under 3g/53000
with --min-tick 600 both started at 600 and agreed at 602 in 4.228 seconds.
All three continued 60 ticks with unchanged seats. UDP loss simulation used
both relay links. HTTP and control remained local. See tests/online/graphical_recovery.py.

## Short initial lease

Commit 2a006a01feaf1f4364d8c54fe1de10f77fff91c7 moves regional ticket
creation before the initial lease. The order regression failed with
leased then issued on 021f9b0680. The changed online_backend test passed,
including signed renewal and regional failover. In the eight-suite repeat
all regional tests passed but local managed recovery reused the same address.
See docs/evidence/recovery-fast-2a006a01.json for the failed repeat.
Clearing the retry backoff after the primary exited reproduced that failure
in worker_checks. Check the spare selection independently of elapsed time.

## Managed worker selection

Commit dcbafe068591494e0225ba6527d701bf846a6cdd on codex/fast-recovery-510.
tools/online/server.py preserves the lost control address for the local pool.
tests/online/online_backend_test.py forces expired backoff. The original code
failed the spare address assertion and the new code passed with both ECS peers.
All eight native suites passed. In the combined measurement 4g and bad passed
in 3.992 and 4.775 seconds. The 3g setup stopped at tick 340 before the kill.
No time was measured for that attempt. The failed aggregate is recorded in
docs/evidence/recovery-fast-dcbafe06.json. Repeat separately with diagnostics.

## Final focused acceptance

Tested 3234f5a6686d87056fee301c49158f36a4fdbe83 on codex/fast-recovery-510.
[Recorded repeat](../evidence/recovery-fast-3234f5a6.json) passed all eight
suites and the three graphical runs using the original five-second limit.
The 3g setup also passed independently in 4.578 seconds after the earlier
incomplete attempt. Native clients and relay binaries used the same changed
C++ sources as this branch. Python services used the current candidate.
Both modes of numeric primitives were tested. The match used deterministic
simulation. The single-machine UDP tests do not establish WAN latency.

| Profile and seed | State loaded by both | First new agreement | Drops / packets |
|---|---:|---:|---:|
| 4g 52000 | 60 | 3.803 s | 322 / 3354 |
| bad 51000 | 60 | 4.289 s | 915 / 3700 |
| 3g 53000 | 600 | 4.588 s | 2452 / 15261 |

Integration requires a full Mac quick. The owner explicitly allowed prior
acceptance debt for lockstep-module, rollback-view-clock and numeric-mode
to stay open. No old readiness dimensions are being marked passed.

## TRANSMUTE base and restart test

At 668e820d58ab41aa337627eae0809b5078d6b181 the Mac quick online_backend
case could observe the matched state while checking the second restart.
The test did not drain the spare until after both restarts. On a slow
runner the persisted fence can already have elapsed by then.
04553032d334c120de00cc49f8d024649fd6c0f9 keeps the spare draining across
the test restarts in tests/online/online_backend_test.py and verifies its
reported state before enabling the lost-ack test. A 2.6 s injected startup
delay passed. No timing or service changes. All nine targeted checks
passed including the new compute catalog. The combined graphical repeat
in docs/evidence/recovery-sync-04553032.json passed 4g in 3.457 s but
stopped at the second profile after tick 60 without a fresh agreement.
Do not count that attempt as a successful run. Repeat with the same seeds.

## Repeat on 117870ffb176bbd565e6b0cae7d3d749803a4c29

docs/evidence/recovery-sync-repeat.json records nine checks and two
graphical clients on each profile. The clients used the existing Mac build
of the recovery sources. The synchronized tree supplied the service,
fixtures, catalog and incremental native test programs. The same seeds
as before yielded 3.770 s at tick 60 (4g), 4.417 s at tick 60 (bad)
and 4.206 s at tick 600 (3g) to first new agreement, all within 5 s.
The earlier incomplete run remains in the history. These are local
measurements with impaired game traffic and loopback control.
Next run full Mac quick on the integration tree with the revised test.

## Workshop recovery deadline, 2026-12-21

On 16a91f03b481ae200ec13ceb3d7c1fbc4f826fca keep the standard-lease
Workshop case and separately measure direct and bad seed 54000 with
fast leases. Reuse the confirmed snapshot and verify identical journals.
Parallelize independent work before allocating the spare. Keep the
clock margin and the persisted fence unchanged.

### Measurements on 7804f3ba56e006dc96376b62aa34003f1ab110e6

In codex/workshop-loss-510 the [profile report](../evidence/workshop-loss-510.json)
and [log](../evidence/workshop-loss-510.log.txt) cover two pairs of real
Mac Metal clients, then online_backend, online_mcp, mechanics520_network
and mechanics520_recovery_loss with default leases. All four CTests passed.
Used the deterministic Workshop Debug binaries from 773b14710f, unchanged
native sources, and the current tests and Online server. The first direct
run overlapped a separate build at startup. The second was isolated.

| Gameplay | Spare visible (s) | Both resumed (s) | New agreement (s) | UDP drops |
|---|---:|---:|---:|---:|
| Direct 1 | 2.918 | 2.918 | 3.135 | — |
| Bad 1 | 2.901 | 3.856 | 4.179 | 806/3340 |
| Direct 2 | 2.915 | 2.965 | 3.187 | — |
| Bad 2 | 2.901 | 3.769 | 4.199 | 805/3400 |

The original default-lease run reached the spare at 12.929 s and fresh
agreement at 15.922 s. Standard leases remain six seconds plus the
one-second margin. On 16a91f03b4 the same bad seed 54000 on fast leases
reached the spare at 3.171 s and agreement at 4.461 s. The fast path in
tools/online/server.py now issues independent seats with at most two
concurrent subprocesses before starting a replacement lease. A local
four-seat mock checked ordered results, concurrency, the serial default
and failure of the batch on one failed seat. No lease, retry deadline,
authority, simulation or packet loss setting changed.

Studio lobby settings enable recovery per remote node. The server operator
selects serve --fast-recovery on a monitored control network. Keep both
hosts ready. The 1450 ms lease, 200 ms renewals and one-second margin still
apply. HTTP and control stayed on loopback. tests/online/recovery_deadline.py
uses the existing clock from before the primary kill. Both clients loaded
the confirmed snapshot at tick 60, agreed at 62 and matched the independent
journal replay through 120 in all four trials. Standard recovery remains
separately tested without the five-second target. Follow up with a full
integration quick and loaded fleet measurements. No WAN guarantee.

### Failure before allocation

On fb53548aba84e898271f1f2fe6325db8509adb43 the
[interruption checks](../evidence/workshop-loss-interruption-510.json)
recorded in 5cb126a140c6b856c9a776d7ef9f44aff74478e4 covered fast and
standard recovery using the production supervisor with mocked ticket
subprocesses and allocation endpoints. Before the fence elapsed neither
seat was prepared. With one seat prepared, an OS error, timeout or rejection
on the other left the entire entry and confirmed checkpoint unchanged.
No new lease, allocation, ticket publication or database writes occurred.
The fast branch required both workers to reach a barrier. The default
branch used serial preparation. The SQLite checkpoint ordering fixture
also passed, including revocation, stale history, age and the spare's
prefix. This fault injection complements the live runs above. It does
not measure real process termination during signing. Strict readiness for
multiplayer-wave-nineteen and branch compliance passed. Preserve the source
SHA references in any squash and run the merged-tree Mac quick.
