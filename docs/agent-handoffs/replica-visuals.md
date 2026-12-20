# Replicated visuals

From 2240d2978c. Use native Replica snapshot sampling for explicit public ECS proxies. No collision or simulation authority. Test two clients, hidden data and Inspector persistence.

2455e33dcc37e7d8a2676086a1316406138733c7 — docs/features/replica-visuals.json and roadmap registered. Feed generation and staged checks passed. Next publish optional poses through Replica interpolation.

1139d7ef41578b3edc2caaf43001157413f89120 — EcsEntities.h, EcsFields.h, PlaceView.cpp, Place regression, Arena and MCP fixture. Staged checks passed. Next compile and test the public pose channel, then add Inspector selection.

bc757ca770f93e7d1ba8623c79d1f36674ae2491 — docs/multiplayer-wave-one.md, aiverse-replica skill, examples/place/arena.json and Studio handoff for 9a3b160a2d. Native visual 17 checks and five Inspector tests passed. Next verify revised Metal frame, package, MCP and full Place suites.

70f130ccc78844d83986e745e1d6381720ed2681 — Mac Debug with AIVERSE_PLACE_FAST_DEBUG passed four suites (Replica 57561, Place 181, secure 1260 checks plus Studio group). The 523-body baseline averaged 0.791 ms per server tick. This does not measure large visual populations. Five Studio field tests, production typecheck and bundle, packaged two-window launch and reconnect, and MCP save, conflict, reopen and launch passed. See docs/evidence/replica-visuals-70f130ccc7.json. Captures in docs/evidence/replica-visuals-arena.png (Metal, real network gate) and replica-visuals-inspector.png (Chrome component using fixture bridge, 336px dock, sphere saved). No manual WKWebView edit. Next test other platforms, publish showcase and run main gate.
