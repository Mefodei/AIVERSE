# View scripts and lighting in network matches

Network follow-up to lockstep-module L4-L5, #630, based on
cec3f65ba501b99f70aa7642b6494677e40be8cb. Roadmap network-match-view.

Load view scripts and map lighting for players and spectators. Release match UI and script state on exit.
Keep the network protocol and authoritative simulation unchanged.
Record focused regressions and unverified platforms before review.
No tests run at planning time.

## Verification, 2026-12-16

Implementation ab968252985338dd2c897691ad482d0eeaddb4de.

apps/client/GameClient.h and GameClientMatch.cpp share the script UI
reset, map view scripts, lights and shadow setup. apps/client/Lobby.cpp
passes the local slot from MatchStart, including zero for spectators.
Leaving or replacing the match unloads the old VM. Client canvas buffers
are cleared so they cannot persist into a map with no view scripts.
engine/view/game/GameViewScript.h and GameViewScript.cpp add clear() for
the VM, collector, handlers, requests and queued output. The host bindings
remain in place. docs/lockstep.md describes the presentation lifecycle.
The local-order-feedback manifest records the shared header change.

Built aiverse_tests with cmake --build "$TEST_BUILD" --parallel 3
--target aiverse_tests. tests/tests_script_commands.cpp exercises real
Lua at slots 2 and 0, checks cleanup, reload and unchanged checksums.
Six cases passed 54 checks, including selection, local orders, day and
night, and map lighting. AppleClang syntax checks passed for both client
translation units. This is focused subsystem coverage. No interactive
two-browser match, visual capture or full client link was run here.

[Exact commands](../evidence/network-regression-630.json) and
[results](../evidence/network-regression-630.log.txt) at this commit.
TEST_BUILD is the deterministic Mac Debug build in the same checkout.
The site check passed 294 entries. Existing module reports describe their
own revisions. Before integration, refresh the outstanding module evidence,
verify CI and run the complete Mac quick gate on the final merged tree.

### Integration with main 25a0faacfc, 2026-12-16

Sync 1068009cb346f8f520251dcbbba6aa2460f53b95 regenerates the devlog
feed and preserves the main acceptance rows. Site validation passed
for 298 entries. Partial audit passed for both manifests. Strict audit
returned 38 diagnostics including stale Lockstep and local-order-feedback
reports. Verify native acceptance, live match startup and cleanup, CI
and the combined Mac gate before squash.

### Integration with main 08bcf4323d, 2026-12-17

0d5abc539ad45940138e9f05212b8bf0f8b07a00 incorporates 08bcf4323df35bcc79960bf6eb946b77d1edd8e0. Retained the entire view_visual_position_follows_presented_unit case in tests/tests_script_commands.cpp alongside view_match_script_lifetime. No change to the new client controls. AppleClang C++20 syntax checks for apps/client/Lobby.cpp and apps/client/GameClientMatch.cpp passed. Regenerated the feed. Site validation passed for 310 entries. Partial audit passed. Strict audit still reports 38 diagnostics for lockstep-module and local-order-feedback, including outdated reports and Studio acceptance. Earlier focused Lua results describe their own SHA. Repeat on the combined tree and verify live startup, CI and full Mac quick before integration.
