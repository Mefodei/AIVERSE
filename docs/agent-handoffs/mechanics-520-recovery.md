# Workshop regional recovery on 5.2.0

2026-12-20. The [previous run](../evidence/mechanics-520-qa/README.md) recorded failures before the first checkpoint, after relay loss and when validating the restore tick. Start at 3c3272df409baab18add0cabddad1b748dc05a0f. Bring forward only the shared networking owners and their coverage from main fe5586d3020e6fa1a766fb011a8e0fa689039de0. Preserve both lease profiles, one Online writer and ECS as the only gameplay authority.

Reproduce reordered snapshots with the journal. Keep the highest confirmed history and do not refresh its age on stale delivery. Repeat real client recovery with Workshop actions. Record actual client resume, both identities, damage before and after the switch, agreement and continued rendering. Limit claims to measured network conditions.

## Plan recovery and snapshot ordering checks for Workshop · 6bc2195c8553e14b818c35ac4e800b361e21f77d

Updated docs/gameplay/mechanics-5.2.md and docs/features/{multiplayer-wave-nineteen,lockstep-module,rollback-view-clock}.json. All three passed structural validation. Earlier synthetic ordering probe on the 5.2.0 base persisted 20 after 60. Next apply the existing regional recovery changes from main to the 5.2.0 clients and servers.

## Sync regional recovery clients and services from main for 5.2.0 · 0d015dee2ffaba5752d81431899c9cb8f53d7350

Verified the 18 incoming paths against fe5586d3020e6fa1a766fb011a8e0fa689039de0 with git diff. The two apps/client hosts, engine/net clients, Lua, Rollback and relay, tools/online/server.py, tests/online, COW and battle tests, docs/online-backend.md and skills/network/aiverse-online-backend/SKILL.md match the existing main implementations. Existing main handoff docs/agent-handoffs/graphical-online-510.md on that revision records earlier measurements.

Python fixture import and config_checks, catalog check (342 skills) and partial compliance passed. Reproduced older tick 20 replacing 60 in memory and SQLite on the synchronized service. Build in progress. Next fix snapshot ordering and extend tests/online before the native repeat.

## Keep the latest agreed tick across delayed renewals and withdrawals · 878171d257d310cc74f6343975551258b15c2f00

tools/online/server.py advances the tick watermark only for fresh agreements. Tests in tests/online/online_backend_test.py failed before the change (20 replaced 60) and passed afterward including SQLite, duplicate age, withdrawal and a spare. docs/online-backend.md documents lifetime. Mac Debug deterministic network tests passed 9/9 with online_backend, online_mcp, lockstep_mcp, aiverse_net_tests, aiverse_battle_tests, ecs_cow_rollback_session_test, numeric_mode, numeric_mode_float and compute_twin_catalog. The first external Workshop test resumed both peers at 60 and reached a fresh agreement in 3.138 seconds. Next extend the graphical fixture and the Workshop network test listed in docs/features/multiplayer-wave-nineteen.json with native replay of both recorded command prefixes.

## Replay transferred Workshop inputs against both relay checksums · bb9d8692d6ab6edbdee7b81bca554987ef4c14d7

See docs/online-backend.md for commands. tests/online/graphical_recovery.py checks the identity before restore and ignores an inherited journal entry. tests/online/workshop_recovery.py uses a temporary native project, two human seats and two commands. tests/libraries/mechanics520_network_tests.cpp decodes the real TickBatch payloads and replays the commands in GameCore.

The first assertion counted only player commands. Two server-owned seat assignments at tick zero were present too. Checking them and comparing the full prefix fixed the test. The next local accelerated run passed. OATH at 11 and NEXUS at 76, matching confirmed hashes 6084623479477800814 at 60 and 16606567220764044568 at 120. Both Metal clients resumed at 60. Next test the combined candidate with the RU/EN HUD and simulate impaired game links.

## Integrate the Workshop localization candidate for combined checks · 9b6dd35d57894f8dc6bdfcb9c2c3141cfdb3639e

Source d4d0c880a1f86206e6ca577d8cb04ef8400e90ad on codex/aiv520_locale. ClientScriptCmd.cpp and engine/i18n/SourceStrings.cpp share localization keys for hints and labels. Project strings in examples/native/mechanics520/lang/ru.json. Agent verified 43 of 43 keys and the CLI. Metal tests in tests/render/mechanics520_controls_frame.cpp building, no acceptance claimed yet. Follow up with language-specific results.

## Plan authored behavior tree coverage for the eleven Workshop mechanics · 09233d1245597e343b91d337ddc740d7dac90234

Updated docs/gameplay/mechanics-5.2.md, all eleven gameplay manifests and planned integration paths. Reuse BehaviorData and BehaviorRuntime with the existing script command registry and simulation. Verify offers against the existing tests/libraries/mechanics520_actions_tests.cpp, then exercise tools/mcp/test_mechanics_stdio.py.

## Select Workshop commands through authored AI priorities and verify MCP edits · 564cb56d581aff5a20f67e414c1f4518b5ba8709

examples/native/mechanics520/{WorkshopIntent.h,ai/workshop.json,README.md} provide an opt-in tree and command adapter. tests/libraries/mechanics520_actions_tests.cpp matched the direct stream for all 19 cards and 160 ticks with COW. Replays, negative arguments, foreign ownership and duplicate delivery stayed on the native command path. tests/ai_graph_mcp_test.py passed the reorder, stale/cycle refusal, reopen and changed selection using ai_graph_list for projectLifetime after an initial missing-field error in the probe. CMakeLists.txt also registers the graphical Workshop recovery fixture in deterministic Mac native builds. All 11 manifests updated. Locale run passed 6/6 including both input paths in both languages on d4ac14abdc. Next adjust apps/client/ClientUi.cpp so the hint background stays clear of the scoreboard at smaller widths.

## Position the targeting hint below the measured scoreboard · 2a2ee6d78ffdd5b7ee94f6c022100731df8b5c65

apps/client/ClientUi.cpp uses the actual RmlUi bar border, including wrapped translations. tests/render/mechanics520_controls_frame.cpp verifies separation on mouse movement near the top edge. The first test moved the pointer early and scrolled the map before a fixed-coordinate selection. Moved this assertion to the end and repeated the suite. CTest passed 6/6 in both languages and both input modes including client_controls_frame and i18n_text. The two 1024 x 640 images in docs/evidence/mechanics-520-recovery show the change. Next combine the other tested features and rerun their checks.

## Record localized Workshop frames and restore the tools-off test configuration · fb5931cc476cfbbf56c8d99caad1b249749bc5b9

Integrated codex/aiv520_locale 6f22b853c4 and codex/aiv520_tools_off cc2f430d8d. See docs/agent-handoffs/workshop-locale-520.md and tests-tools-off-520-initial.md. 43/43 strings, 6/6 CTest, both text and target labels in Russian. tests/tests_editor.cpp registers 131 cases without tools and 153 with tools. Next import the CPU benchmark and authoring workflow.

## Combine the idle and active Workshop benchmark with replay coverage · 1313f465c6f7c23207b6cb2f77eb50563248939b

Integrated codex/aiv520_perf dfc5a51f0f. CMakeLists.txt registers tests/libraries/mechanics520_bench.cpp and the actions fixture. The agent recorded a passing 2/2 CTest run, a matching 160-tick replay and 20 pairs of trials. docs/agent-handoffs/mechanics-520-perf.md describes limitations. Repeat on the combined executable after importing authoring coverage.

## Integrate Workshop authoring guidance and the bilingual discovery test · 12b046c13652a03c1d6a289d4f3507a945dacf13

Integrated codex/aiv520_authoring_skill b14d1ba019. The shared skill, tests/skills/catalog_test.py, generated catalog and nine README translations now cover all eleven mechanics. The original action test mismatch and the successful isolated repeat remain recorded in docs/agent-handoffs/mechanics-520-authoring.md. Catalog check and partial audit on the combined tree passed. Next rebuild consumers, run the focused quick suite and replace stale report pointers with combined evidence.

## Use the supported rating loss sign in all client languages · 9c38a6199b09c819a1c693a96675421bad06ca5d

Integrated codex/aiv520_rating_glyph 9954fe6a3d. The nine engine/assets/lang tables and tests/net_tests.cpp now use the same supported sign. A mixed-header run failed, the matching binary passed 1199 checks including the new table assertions. The additional missing CJK glyphs in the built-in font are separate from this rating change. See docs/agent-handoffs/rating-sign-520-initial.md. Next run the combined network and game suites.

## Document recovery observations and measured GPU parity · 5175565f696d43d1459ad766cca062da8e37052b

`docs/gameplay/mechanics-5.2.md` records six local two-client recoveries and the corrected 1024 × 640 targeting overlay. `docs/compute-gpu.md` distinguishes real Metal and MoltenVK dispatch from GLES offline compilation. All three Metal Fixed comparisons returned zero error, FloatReal projection reached 0.00032918 m on Metal and 0.00038293 m via Vulkan. Next run the 73 selected CTests on the assembled revision and attach the separate transport and shader observations.

## Retain the first integrated Workshop run and its two failures · e0e08e127d8f42f23b052ba01c03587a48af628c

On d3e868a4fa2a5db4349cadb9d8086e0caac7e35d the first 73-test selection passed 71. `mechanics520_project_stdio` exceeded the 60 s subprocess deadline during a patch request. `online_backend` did not see one candidate within eight seconds after draining host 0 at tests/online/online_backend_test.py:357. Both passed immediately in separate invocations with the same executables, flags and deadlines after concurrent compilation ended. This does not establish a root cause. Core 280927/280927, network 1199/1199 and graphical recovery passed. See `docs/evidence/mechanics-520-recovery.json` for the nonzero exit. Next rerun the full selection unchanged and refresh the compute prerequisite.

## Verify the integrated 73-test Workshop selection without changing deadlines · db5ac4400ed2f32ac292a5c2dce0bc1eaee4e142

The unchanged selection passed 73/73 on 1129296a955eca64f0d2bc6dd5c849f57d077ad3. See `docs/evidence/mechanics-520-recovery-verified.json` for commands and digest. MCP project edits completed in 30.45 s and online_backend in 40.81 s. Core 280927/280927, network 1199/1199. The 27-command recording kept all 160 checksums and matched the earlier artifact byte for byte. Confirmed Metal transfer and the mouse and touch HUDs in both languages. Next repeat the shared compute gate because the documentation is in its declared scope.

## Attach Workshop transfer diagnostics and refresh shared Metal evidence · c2f462ac1889cd706d0a7bc057336fed618fc5eb

`docs/evidence/mechanics-520-recovery/README.md` records 73/73 on 1129296a95, separate diagnostic failures for predicted HP on lossy links (4/6 frame equality, 6/6 transfers and converged results), the original two timeouts, 24 compiled objects and remaining limits. `docs/evidence/mechanics-520-twins.json` covers the 9/9 Mac repeat and exact Metal comparisons for POLARIS, RESONANCE and UMBRA at 908d759d5fe5576c2b248747a782bc46ed790115. Updated the eleven mechanics and their network, compute, configuration and translation records under `docs/features`. Next validate scoped provenance, publish the branch and squash it on 5.2.0. Production host, migration, platform, performance and publication remain pending.
