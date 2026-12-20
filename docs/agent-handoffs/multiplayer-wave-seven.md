# Multiplayer wave seven

Planned on 5.1.0: predicted dynamic presentation, bounded authoritative push compensation, Studio policy and load checks.

5f77e3683b4d8f148b5edb8f19dfff3988e6d45a - docs/features/multiplayer-wave-seven.json, docs/agents/feature-policy.json, docs/devlog. Python 3.12 feed, whitespace and privacy checks passed. Next integrate physics, client presentation, Studio and verification.

8f11ed5580bc211183b3382a0268fea78cb1ed74 - tests/place/place_tests.cpp, examples/place/arena.json and tests/editor/replica_fields_mcp.py. Added both opt-ins, policy bounds, historical versus live push coverage, presentation lead and convergence. Diff and privacy checks passed. Next compile with runtime APIs.

87120af32744227d85679158cbe04022bb263839 - apps/place/PlaceServer.{cpp,h} server history and bounded compensation. Native policy (10 checks) and historical push (40) passed.
339bdabd0885fb0a78160cc93412073ac3a9f70e - apps/studio-web replication inspector and policy tests. Vite build and 22 Node tests passed. Browser fixture saved 12 m and 150 ms while preserving the original spawn policy.
8cd8917d90091396bd2790e13c3c7636696f4a7e - apps/place/PlacePredict.*, PlaceClient.*, PlaceView.cpp. The client pose test passed 17 checks. The simulated crate moved 0.375 m before server receipt. Next exercise impulse transfer between two bodies and stale snapshot fallback.

fcc3f85f8104da4592faa3a20246433c9a8992ae - tests/place/place_tests.cpp. All eight contact-transfer checks passed. The second crate moved 0.059 m from the first crate before the server push. Convergence and fallback after a snapshot stall passed. Next run the 16-client 4G scenario with both opt-ins enabled.

dc2f3644f8fd3c8b07e30665e930508e2c22e939 - docs/multiplayer-wave-one.md, docs/replica.md and the network and physics skill references. [Test record](../evidence/multiplayer-wave-seven-dc2f3644f8.json) covers five native suites, 22 Node tests, 16 clients on simulated 4G plus late join with the new options, graphical reconnect and MCP policy save and launch. [Inspector](../evidence/multiplayer-wave-seven-physics.png) saved 12 m and 150 ms using a browser file fixture. Native tests measured predicted pose and actual body contact independently. The packaged game used the arena defaults of 8 m and 120 ms. Next squash into 5.1.0. Other hosts and public release pending.
