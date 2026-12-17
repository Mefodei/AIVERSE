# Round-trip time in browser matches

Network follow-up to lockstep-module L4-L5, #631, based on
cec3f65ba501b99f70aa7642b6494677e40be8cb. Roadmap network-pong-rtt.

Use echoed pings for clock pacing when the transport reports no round-trip time. Reset measurements on reconnect.
Keep the network protocol and authoritative simulation unchanged.
Record focused regressions and unverified platforms before review.
No tests run at planning time.

## Verification, 2026-12-16

Implementation 8afc3146b6fc91f7fd5f474e21e9d2e423f3fc94.

engine/net/NetClient.h and NetClient.cpp use the existing server echo
only when the connection has no native timing. The estimate feeds both the
lobby and the live and buffered TickBatch and ClockRate paths. Disconnect
drops the outstanding ping and estimate. docs/lockstep.md describes the
two-second sampling window and 1/8 smoothing. No protocol change.

Built aiverse_net_tests with cmake --build "$TEST_BUILD" --parallel 3
--target aiverse_net_tests. The new test in tests/net_tests.cpp failed
11 of 30 checks before the change. All 30 passed after it, at 50, 100 and
200 ms simulated round trips. It checks delayed, mismatched, duplicate
and truncated replies, the early and live clock samples, native priority
and reconnect reset. Three existing cases added 25 passing checks. The
Emscripten 6.0.13 command below also passed.

```sh
em++ -std=c++20 -I. -fsyntax-only engine/net/NetClient.cpp
```

These are virtual transport timings and a Web translation-unit check.
A live two-browser match through a latency proxy remains unverified.

[Exact commands](../evidence/network-regression-631.json) and
[results](../evidence/network-regression-631.log.txt) at this commit.
TEST_BUILD is the deterministic Mac Debug build in the same checkout.
The site check passed 294 entries. Existing module reports describe their
own revisions. Before integration, refresh the outstanding module evidence,
verify CI and run the complete Mac quick gate on the final merged tree.

### Integration with main 25a0faacfc, 2026-12-16

Sync 873f693d1e6b054dae612237d738a0de9922b463 preserves the revised
acceptance rows and regenerates the feed. Site validation passed for 298
entries. The partial audit passed. Strict audit returned 36 diagnostics
including stale Lockstep reports, Studio, platform and publication work.
At 4accedfddc the Android emulator smoke failed on launch. The log shows
a configuration change and APP_CMD_DESTROY before initialization, then
aiverseMain returned 0. No crash trace was present. Check the new CI
run, native acceptance, a live browser match and the Mac gate.

### 5.0 network regression, 2026-12-17

0de9830107032d98d5f27cdfe9c98824305be72f merged 08bcf4323df35bcc79960bf6eb946b77d1edd8e0. d26490fdbd92fa25977662616810511590e2b897 records docs/evidence/network-pong-50.json. Six network cases passed 184 checks including the new interpolation controls. The full Mac Debug aiverse_net_tests run then failed one of 1,175 checks at tests/net_tests.cpp line 639. net_server_decides_when_nobody_reports passed three isolated runs (5/5 each). The suite shared a replay directory. The previous 1264-byte replay and this 1840-byte replay had identical filesystem modification times, and verifyLatestReplay chose the first. Isolate each case and repeat the entire suite. No change to production timeouts, match decisions, replay format or the clock.

908b91372272404e7da373a3b03b44b4e294e4d9 gives each network case a separate replay directory under an atomically allocated run root. The previously failing replay test passed in both full executions. The first execution failed two assertions in the independent LAN discovery case. It passed three isolated runs at 7/7 checks each. Without any code or timeout change the repeated complete aiverse_net_tests run passed 1175 checks, zero failures. 256a5483e8bec1278ae7215c3a807a8812edefcd records docs/evidence/network-repeat-50.json and the log. Partial audit passed. Feature readiness reports eight errors and strict audit reports 34 diagnostics for the wider Lockstep module. Repeat live browser tests, Studio acceptance, CI and combined Mac quick before squash.

### Integration with main e281cf2f4e, 2026-12-17

a9b097f490328d884591355610c15709db44a31e keeps all upstream sphere step mask changes. Only NetClient, the network test source and delivery records differ from this base. Site validation passed for 310 entries, partial compliance passed. The full 1175-check Mac result above was obtained at 908b91372272404e7da373a3b03b44b4e294e4d9 before the sphere sync. Check the refreshed hosted jobs, browser match and merged Mac gate. No wider module acceptance is claimed.
