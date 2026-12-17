# Renderer3D selection verification after Studio integration

The branch merged 4468e861d7 locally at 32a2c674b96e6b833db24b1ebfc56151c253652c. The native source matched eeff66fedca2fd179990a94db143e2b19449a345. Differences were confined to documentation, Studio web and the Python Studio compatibility test. The Mac build was read-only. All compilation, test registrations, captures and CTest output went to a separate directory (170720 KiB).

The four JSON reports in docs/evidence and sibling logs record each command and digest. Replay their argv in order with the matching CMake build as $B, local disposable output as $R and historical E7 fixtures as $GOLD per docs/agent-handoffs/release50-render-history-1217.md.

| Report | Tested commit | Evidence commit |
| --- | --- | --- |
| release50-render-history-cpu-645 | 32a2c674b96e6b833db24b1ebfc56151c253652c | 62befd3110dd61d5a80a53d8468104b86b2f2ba7 |
| release50-render-history-metal-645 | 62befd3110dd61d5a80a53d8468104b86b2f2ba7 | 9b5a99744fc2278d610815c47e2648b125e30d09 |
| release50-render-history-ecs-645 | 9b5a99744fc2278d610815c47e2648b125e30d09 | 530eb9e29e1daaf83d7bddba68f870bb628ef379 |
| release50-selection-control-645 | 530eb9e29e1daaf83d7bddba68f870bb628ef379 | ace46eecddcdeeee9feb5c723baaef2fe529b2ce |

CPU passed material tables, 144 RT checks, 20000 history operations, 64000 lookups and 41753 matrix comparisons. The ECS check still found 69 known hits. All seven registered cases passed, then all five repeats. Four procedural reflection modes completed. The two linked ECS cases passed 6 and 128 checks and deferred loading passed with zero skips.

The matched x86_64 control used 30 locally compiled translation units with the cd91855d00 renderer overlay. The report verified cached object hashes and relinked the historical control. Four 960 × 640 captures and 4915200 velocity bytes matched exactly. All 1622016 offscreen bytes matched the archived reference. Archived arm64 drawable differences remain at 30, 30, 24 and 24 channels by one, and 1695 velocity bytes. No claim of cross-architecture parity or production throughput.

Commit eb1f1b0d3938b20b0a8cd1085788002abef80c56 refreshed only docs/features/renderer3d-selection-pass.json. Structural and --ready checks both passed. Retain the tested commits in the integration message and verify the combined manifest after squash. No shared CTest run, site, CI or other platforms were touched.
