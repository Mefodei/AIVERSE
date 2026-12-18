# AIVERSE 5.0 combined verification

On 0807c35b10c5a563cc9fac4e926316030d70b46c the map and native lifecycle stages share the archive. Keep the optional native cooldown stream at 19, and select 20 for a map with zones or regions even if it has native commands. Include bot input memory in the registered pool count without writing it into the simulation stream. Verify slot closures over disk and rollback with and without Lua.

Add the three existing exemptions for ordered map decoding, archive I/O and dependent hashes to the compute catalog. The combined gate is pending.

## PR inventory on 2026-12-17

Base 78c8b660945627e04f0d2ea17ec678a91e88b6ba. Local combined candidate 8c8501ec51. All 25 heads matched the remote PR refs at verification.
Every head below was verified with git merge-base --is-ancestor on the local candidate. These are source identities, not approval, platform results or GitHub closure. Keep stage branches when squashing the integration branch.

| PR | Input | Scope |
|---|---|---|
| [#645](https://github.com/chromealex/AIVERSE/pull/645) | `c9b5cb364f5e6b16080314b9baa3e85aad3c2e08` | Read AVX2 query masks before the MSVC transition |
| [#644](https://github.com/chromealex/AIVERSE/pull/644) | `c55756905013ef0dd3811eea0d2286b842b3d01d` | Make the matrix alignment regression portable to MSVC and MinGW |
| [#642](https://github.com/chromealex/AIVERSE/pull/642) | `df817da2dcc1b13cb6cac35edb1cc67b64d7a368` | Display platform modifier names in Studio |
| [#641](https://github.com/chromealex/AIVERSE/pull/641) | `79abe73063c394d0ae466b28a6d0d8ced04bf69f` | Resolve Studio contribution test paths from file URLs |
| [#640](https://github.com/chromealex/AIVERSE/pull/640) | `dad811f7ce5c583fa10ed0f28a87cebda84c0e03` | Distinguish trace data from fixed-point storage |
| [#639](https://github.com/chromealex/AIVERSE/pull/639) | `21ebe87071d129b15e7d0a1883e3ca72ad51cc9f` | Use the archive inventory in the editor world tree test |
| [#638](https://github.com/chromealex/AIVERSE/pull/638) | `348e0e3f871bccf89109113ccf4b02baba893b8c` | Initialize the UI debugger on demand |
| [#637](https://github.com/chromealex/AIVERSE/pull/637) | `366bdd4f468d3cafda3d23508d95cdaadfc24018` | Preserve View rounding and SIMD parity |
| [#636](https://github.com/chromealex/AIVERSE/pull/636) | `d762c1f4d71d92aeae9b3f992f7f1c14818a02bf` | Register runtime flags and compile the scalar grid fallback |
| [#635](https://github.com/chromealex/AIVERSE/pull/635) | `065ce07d121540f6ccd308b52b654a8d21c5ba1b` | Wait for the second agent link client |
| [#634](https://github.com/chromealex/AIVERSE/pull/634) | `788a86a34802589d3f61969273e39453145202cc` | Write one roadmap row per line |
| [#633](https://github.com/chromealex/AIVERSE/pull/633) | `cfc1e1be37600ec4d60fc0647e73e426cb696a4e` | Load view scripts and lighting in a network match (#630) |
| [#632](https://github.com/chromealex/AIVERSE/pull/632) | `e1d29c44995a53ae63bd3fdea7b2d6e0b2a5a0af` | Measure application RTT when the transport has no estimate (#631) |
| [#629](https://github.com/chromealex/AIVERSE/pull/629) | `0533516b874d0022b8066880380b8c28cec558f4` | Initialize shader text independently of compiler order |
| [#628](https://github.com/chromealex/AIVERSE/pull/628) | `da35f4169d3fb1168b6940c266657637e3988225` | Render terrain ground cover and expose animation notifications |
| [#626](https://github.com/chromealex/AIVERSE/pull/626) | `22cae4bd8f6329560b9761ba23ddb00ee4f930b2` | Skip zero-weight VSM taps |
| [#625](https://github.com/chromealex/AIVERSE/pull/625) | `10778e3a769ea8e48d2dc4ad1738d905997e3bf6` | Display How to Play above focused menus |
| [#623](https://github.com/chromealex/AIVERSE/pull/623) | `1180511832a8385d2454951f9124d35ad2009319` | Support home-relative temporary directories in Windows packaging tests |
| [#622](https://github.com/chromealex/AIVERSE/pull/622) | `95f9bc75bfde58831de7dbbf3c723204ff7bc126` | Check HTTP 415, preserve UTF-8 and isolate Mesa in the clip test |
| [#621](https://github.com/chromealex/AIVERSE/pull/621) | `6d4f907bc766ddcd5fac32467f09158daa1446b4` | Raise the native module ABI to 2 |
| [#619](https://github.com/chromealex/AIVERSE/pull/619) | `fb25cea071f04475252df53d826f700fff41b48a` | Refresh registry and performance evidence |
| [#618](https://github.com/chromealex/AIVERSE/pull/618) | `e3645015d9b9b3be3bb4a7315749cd230905fd03` | Measure the STRATA prefilter on Metal and Vulkan (#545) |
| [#617](https://github.com/chromealex/AIVERSE/pull/617) | `6224e8260b9419db7310ee37625db44f9861471c` | Route weather requests to PHYSIS |
| [#612](https://github.com/chromealex/AIVERSE/pull/612) | `320d6b6c443830a510692c32d2251ed1e0e384c0` | Add citation and Zenodo metadata |
| [#565](https://github.com/chromealex/AIVERSE/pull/565) | `5835cfe18b1a431d6f1ef4b41d9fa766bfc836b9` | Integrate Schism fracture and anatomy libraries |

## Verification and conflicts

- #631 and #630 share the lockstep manifest. Preserve both regressions, including the previous visual position test. On ac081260a7, a partial link against a stale game library aborted both the RTT case and the unrelated command sink case. After the game library rebuilt, the same tests passed 30 and 3 checks. Replay v3 passed 24 checks. The GameClientMatch, Lobby, GameViewScript and script command test translation units passed syntax checks. No browser match on the reporting project was run.
- #545 remains opt-in. The two-device benchmark in #618 favored plain selection on CPU in 16 of 16 pairs and GPU in 15 of 16. The GPU win increased CPU time. No production switch without a measured benefit.
- #622 retains the newer UTF-8 readers, SQLite lifetimes, platform-specific timeout and Metal assertions. The refreshed PR preserves the main Windows test workflow and clip fixture. The rejected-body Python regression passed locally. A Windows result is pending.
- #628 already registers the six existing exemptions covered by local a1aa6688b5. Retain the PR entries and #636 descriptions. The additional map, save and script entries bring the catalog to 238 algorithms. The compute check passed.
- #565 includes follow-up a9159d4194. See docs/evidence/anatomy-damage-565-validator.log.txt for the local timings and validation parity. Windows timing is still required.
- The combined site check passed 311 entries, 11 web tests passed and the device-dependent sky test was skipped. Layer audit passed with zero inversions. ECS reported 305 known hits in 140 files, none new. The 65 changed manifests passed structure checks. Strict readiness remains separate.
- Mac quick on d43151bdff and its hosted workflow cannot certify this candidate. Rerun after outstanding agent changes. No tag or packages published.

## Fresh Mac evidence

On b5350d12f3, reran the original wizard and skill routing checks, strict header compilation and layer and genre checks, and HTTP 413/415 fixture including 100 loopback requests. All four commands passed. The integrated reports retain the exact arguments of the earlier reports. Refresh the five referencing manifests only. These checks do not replace the Windows suite or Linux plugin acceptance.

## Schism timing on the local candidate

6a473adbeb. The Release harnesses for mesh fracture and anatomy passed on macOS, including the original 2 ms limit. Median 0.216875 ms for 256 bodies over 100 ticks, checksum 2310924867478234056. See docs/evidence/release50-schism-local.json for both compiler and test commands and its companion log for golden hashes. This run does not establish Windows performance.

## Integration review on fb3267e02f

Verified the 19 source heads in the table against the combined history. #628 also avoids a Windows macro collision. #638 adds a regression for the first debugger toggle. Neither change has a Windows result on this revision yet.

The repeated #545 benchmark matched all 1,008 selections. On the Vulkan case with 1,024 offscreen instances, the 13.54 microsecond GPU saving required 1,499.17 extra CPU microseconds. The plain selection path remains the default. See docs/evidence/strata-gpus-50-618.json.

Preserved the map waves, zones and presentation history roadmap entries while integrating typed module state and recycled scene generation checks. Compared the roadmap ID inventory against main and both incoming branches. No missing IDs. The network match and WebSocket cases still require live verification. No issue was closed by this review.

## ECS control and I/O in the GPU twin catalog

| Catalog ID | CPU entry | Reason for exemption |
|---|---|---|
| `game.seat_dispatch` | `engine/game/AIControllers.h` | Single-seat input dispatch and sidecar I/O. |
| `game.native_archive` | `engine/game/NativeSystem.h` | Ordered archive I/O dispatches one field at a time. |
| `render.motion_frame` | `engine/render/MotionFrame.h` | Host bookkeeping for the existing GPU motion passes. |
| `game.attachment_order` | `engine/view/game/EntityHierarchy.h` | Host attachment ordering and cycle rejection depend on the parent chain. |
| `game.sprite_lifetime` | `engine/view/game/Game2DView.h` | View lifetime decisions precede sprite submission. |

## Candidate verification on d53ed77c5bb99cba9aa8ff40fec7e7dfb44ee3e3

The GPU twin catalog accepted 243 entries. Runtime flags had 387 entries and zero problems. The layer audit found no inversions. The ECS check reported 296 known findings across 137 files. The structural check accepted 73 manifests. Strict verification returned 155 diagnostics across 43 manifests, 83 incomplete checks and 72 reports with differing source files. This is the result before refreshing the two reports below.

Replayed the three window and Windows build policy cases on macOS, 35 checks passed. The layer, forwarding header and genre fixtures passed. See docs/evidence/release50-window-checks.json and docs/evidence/release50-layer-genre.json. Native Windows acceptance is separate.

The earlier 4d56599072 checkout passed map_regions and native_system. On published d43151bdff the aiverse_tests suite failed world_tree_describes_every_component_pool at tests/tests_editor.cpp line 141. The candidate uses nonSceneSavePoolCount() there. Repeat that case on the complete editor build along with the match view tests and full Mac quick gate.

## Combined PR refresh

The updated #622 includes the MSVC run with 986 passing tests at a533df0d9e. Its scope is that PR revision. #632 gives each test its own replay directory. #636 and #628 use the same adjacent-level mask semantics. The Windows macro fix now covers sphere and planar navigation. The clock, Pong and replay v3 regressions remain together.

The F8 follow-up to #638 uses InputFlow and releases secondary RmlUi render managers. The branch regression on 52297d0d87 reproduced six failures on the old control and none on the fix. On ae54b9ee42 the maps, waves and native_system tests passed together. On a217db3121 the physics_scene case passed. Repeat those checks after the appearance and sphere changes. Both the combined Mac gate and hosted acceptance remain pending.

On a217db3121 the optional physics and cloth build passed animation_ragdoll_asset, building_lift_collision_fixture, building_lift_authored_ecs, physics_scene and cloth_runtime. The E5.4 and E7.6 deltas in this candidate still need combined regression coverage.

## Local combined checks on 9ed5184135e05ac71c04788c186c6e4f4feb1d33

The prior a217db3121 checkout passed 11 of 11 selected CTest cases in 149.03 seconds. An additional network run passed 1,181 checks, including net_pong_rtt_fallback and both render alpha tests. The update to 9ed5184135 adds the latest PR records and the subsequent sphere, MARKUP, appearance and derived ECS row changes. Repeat the focused run including ecs_derived and simd_nav_step_mask.

Regenerated the site feed. Site verification returned 311 entries and no errors. Of 12 demo tests, 11 passed and one was skipped. The compute catalog accepted 243 entries, runtime flags accepted 387, numeric representation checks passed, and the layer audit reported zero inversions. ECS reported 288 known findings in 131 files, none new. Structural verification accepted all 73 affected manifests. Strict readiness, the final merged-tree Mac quick run and live network verification remain outstanding.

## Editor and numeric mode regressions

On ab4d355d42 the inspector already shared nonSceneSavePoolCount() with the save path. #639 counted two script pools on main. The combined code also includes ScriptCooldowns and computer input memory, so the common inventory remains authoritative. #640 renames the trace field. The combined MARKUP change uses components consistently in the same four files. The numeric mode checker passed without changing the baseline. Both incoming fixes are represented in the table and their original reports are retained. The final editor result is pending.

The earlier d43151bdff Mac run had 1,003 passes, six skips, three failures and two timeouts. The candidate addresses the GPU catalog and numeric checks. The editor pool test needs a fresh result. On repeat, difficulty_curve_mcp passed in 18.59 seconds and sun_vsm_renderer_casters_metal exceeded 180 seconds again. No timeout or selection was changed.

## 21 PR verification

43e6246ae4 includes the refreshed feed and two adapted PR records. Every difference from ab4d355d42 is under docs. All 75 affected manifests passed the structural check. The preceding strict run on 73 manifests reported 160 diagnostics across 42 files, split between 80 incomplete checks and 80 evidence mismatches. Do not treat a structural pass as acceptance.

The 13 selected cases passed in 207.80 seconds, including generation-sensitive observer and harvesting rows, sphere masks and network regression coverage. Repeated the same cases with the evidence recorder at 43e6246ae4, 13 of 13 passed in 321.02 seconds. See docs/evidence/release50-integration-focused.json and the matching log. CTest includes the lift collision fixture automatically. Remaining checks include the editor inventory, live network startup and WebSocket latency, the complete Mac gate and release platforms.

## Difficulty preview integration

At ab4d355d42 the Mac build stopped in apps/editor/core/BalanceOps.cpp. The preview treated the ECS wave index as a list of WaveDef values. Use mapWave to resolve each slot in the simulation world and keep the first matching opponent wave. Test both seats with distinct timings and sizes in tests/difficulty_curve_mcp.py. The pre-change MCP registry matched tools/list on the previous host. Rebuild and verify the combined host.

### Mac wave preview result

At 5fa85975613314313216e0fe9feceed203fcc540 the rebuilt aiversemcp passed the registry audit and difficulty_curve_mcp passed in 12.41 seconds with the unchanged 90-second limit. Both opponent sides now have distinct timings, intervals and counts. Strict skills audit had no errors or warnings. The local feed check accepted 311 entries. The feature record and both roadmap files accompany the code and regression. Resume the full Mac build and check the remaining editor and Metal cases.

## Studio, alignment and late main updates

On d5fb1d70f3 all 23 PR heads were checked as ancestors, including #641 and #642. At 20ad966d60 node tests for the keyboard and contribution paths passed 10 of 10. The full Studio web suite passed 545 of 545 on macOS using the matching package dependencies and the native Studio sources. The first attempts lacked React and then the native source fixtures. Windows execution is still required.

Integrated main through 78c8b66094 including the GCC alignment and ARM64 contraction corrections. The script pool count is three, checked at compile time. Kept the shared inspector inventory. The combined #636 and #637 path passed eight optimized Mac runs with contraction on and off, including the matrix alignment, frustum, migration and spatial SIMD fixtures. See docs/evidence/release50-frustum-alignment.json.

For #630, the combined Mac tests passed script lifetime and visual position. For #631 the network suite covered Pong fallback. Live network and browser acceptance remain open. For #545 keep diagnostic selection opt-in based on the recorded CPU and GPU timings. The ongoing Mac run covers an earlier revision and cannot certify this final tree.

### Studio acceptance at 2a6189b520

Exported apps/studio-web, apps/studio-native, apps/editor/core/type-blocks.json and the branding mark from the tested tree into WEB_STAGE. Used a dependency tree matching the Studio package manifest. The Mac evidence in docs/evidence/release50-studio-web-mac.json covers 10 focused checks and 545 full interface checks. The contribution tests overlap. No physical Windows or Linux session was performed for this combined revision. #641, #639 and #640 have no new visible behavior. The user-visible #642 still requires platform verification and publishing.

### Issue #631 on c177411a5c6a232fa1705fdf85b8d1bdf0be2d57

The native Mac socket fixture in tests/net_tests.cpp ran against the candidate networking library with a temporary wrapper around the actual WebSocket connection. The wrapper withheld incoming application frames for 100 ms and returned zero for transport RTT. The real server and the UDP peer remained unchanged. The WebSocket client measured 104 ms, reached tick 150 confirmed and stayed within three ticks of the UDP client. All ten checks passed. The reproducer in docs/evidence/release50-delayed-websocket.json uses RC_BUILD for the compatible Makefiles build and CHECK_STAGE for an isolated scratch directory. This covers the application Pong path. BrowserWsConn itself still needs a browser run.

### Trace field rename at 06cb7c20c9

Compared tests/markup/markup_causes.cpp, engine/markup/MarkupCauses.h and engine/sim/ExecutionTrace.h with the parent of 1e55ef247f using the same Clang flags and dependencies. An initial mixed include failed. Raw Mach-O objects differed by 16 bytes, including differences in addresses. Repeated with the consumer header in the same include tree and compared compiler assembly directly. Filtering by the change kind alone also picked up a third assertion, so the final check selects only the two expressions accessing the renamed field. Their four new member names add 28 characters. Every other assembly line matched, including allocation calls. See docs/evidence/release50-trace-object.json. Windows and Linux remain open.

### #639 inventory cost at 844ab62279

The first disassembly reader included a partial return line. The corrected llvm-objdump check on the rebuilt Save.cpp.o confirms a constant return of 38 in the Mac x86_64 Debug configuration. The complete helper takes five instructions, no calls and no allocation. See docs/evidence/release50-pool-count.json. The value is specific to this build, not a new invariant for the editor.

### Issue #631 in a browser on 1b80db18f7fa94927b9c8fab31d07427c8803c05

The browser verifier ran headless Chromium 160.0.8195.19 on loopback with Emscripten 3.1.74, C++20 deterministic, -O1 -DNDEBUG and -lwebsocket.js. WebSocket.cpp, NetClient.cpp, Protocol.cpp, BattleProtocol.cpp, Rollback.cpp and Simulation.cpp were compiled without transport stubs. Test WASM SHA-256 c9d9d33c77f1628ed09b42019dbad22e5f13d488438a9f9c149d65ee5f99d900.

| Requested delay (ms) | First hold (ms) | First RTT (ms) | Repeat hold (ms) | Repeat RTT (ms) |
| --- | --- | --- | --- | --- |
| 50 | 59.98 | 64 | 59.94 | 64 |
| 100 | 108.76 | 112 | 106.10 | 108 |
| 200 | 210.18 | 212 | 209.81 | 211 |

All six independent connections returned zero transport RTT. Each received an old timestamp and a truncated reply before the correct Pong, then a duplicate 40 ms later. The application RTT remained unchanged at the 90 ms check. This exercise covers the browser lobby. The separate native fixture above covers a running match.

### Issue #630 in a live network match on de11fcaa18

Rebuilt apps/client/main.cpp and ClientSplash.cpp with the client_controls_frame compilation settings, linked against the quick build hosted client and runtime with aiverse_splash. The first link without ClientSplash lacked the boot symbols. The rebuilt server, hosted client, game, view and runtime use 2a6189b520 sources, unchanged in this checkout. See docs/evidence/release50-live-match-view.json. RC_BUILD selects the Mac test build, T the templates root and CHECK_STAGE the isolated client directory containing the resulting match executable.

Two background Metal runs of a temporary skirmish project used game.connect on loopback. The server confirmed a matchmaking room with one player and one bot. A map-only combined VSM request with seven jobs reached lighting. The view script logged seat 1 on frames 1 and 20, at ticks 0 and 115 on the first run, 0 and 117 after relinking. No view errors, client exited cleanly. This verifies activation of the map setting, not shadow image quality or the reporter's private project.

### Combined client checks on c6ace3e800

On the completed 2a6189b520 Mac build, with no later native source changes in this checkout, all eight targeted cases passed (94 checks). See docs/evidence/release50-focused-view-editor.json. This includes the animation notification drain, inspector world inventory, view script callbacks and bot continuation. Earlier reports remain in history. This does not cover subsequent ECS integrations or the whole platform matrix.

### Eight ECS branches on 6f68ffd7d4d8fb3865b80a0326f1ef39665cfd6a

Mac quick on 2a6189b520 completed configure, build and CTest. 1,018 passed and zero failed in 2,415.41 seconds. Six tests returned skip (museum_range_assets, material_technique_frame, model_triplanar_frame, prisma_compositor_metal, quake3_bsp_frame and lens_metal_frame). The museum fixture reported missing external assets. This run covers all 23 PRs, before the next ECS integrations.

Combined the host, library, world, runtime, View, FX, vehicle/audio and animation/XR branches. Reconciled the shared inventories and retained the branch evidence. Runtime access scanning now understands insertSystem positions separately from the declaration. After combining world registrations with the checker, four more old declarations left the baseline. tools/ecs/check_ecs.py passed with 69 remaining virtual declarations in five headers. GameHost, Native, ScriptHooks, HostSystems and Simulation still block a zero-debt release. Preserve ABI v2 while compatibility is unresolved.

Rebuilt aiverse_game and aiverse_tests from the combined checkout. All eight targeted cases passed again, 94 checks in docs/evidence/release50-ecs-view-editor.json. Studio Web type checking and 545 tests passed using the exported sources from 0dd23132a5 with compatible dependencies. Site check passed 311 entries and the web demo suite passed 11 with one skip. Strict readiness for 80 manifests still reported 56 open checks and 109 stale references before the latest focused repeat. Next run the full gate on the new native code and refresh applicable evidence.

### World Processes integration failure at e1abe86374c8a79f1e23847a69cf47f8a0935d61

The Mac quick configured and compiled. world_processes_map_hydration_test and world_processes_linked_test aborted at fracture.support because the discovered system had no stage. MORPH has the same registration gap. The ongoing ECS roadmap item and its manifest cover both owners. Add explicit stages, check the installed names and preserve the original access audit, then repeat both failures and the wider gate.

### Lockstep, Studio and validation refresh after 4191498559

On the same native code, cdae9e5267 recorded successful policy guards, 26 feature tests, the native project checks and 77 Studio contract tests. d95949205f repeated both type checks and 545 Studio web tests from a clean source export with matching dependencies. 67f6198df6 recorded 238 checks across twelve client and network cases. 28cff02d99 integrated the mixed MCP registry report (25 references). No earlier evidence file was rewritten.

The old replay_v2 and protocol name filters no longer identify standalone tests. A repeat stopped at replay_v2 because it ran zero checks. The new report requires positive counts, runs replay_v3_records_numeric_mode_and_build including explicit v1 and v2 rejection, the lockstep compatibility key and optional rate messages, rollback, snapshots, reconnect and server verdicts. Also verified MCP, startup checks, catalogue, COW rollback and invalid replay refusal. See docs/evidence/release50-lockstep-integrated.json. The full aggregate and net results still need to be recorded separately.

### Mac quick after the Lockstep panel change

At 4412f941cb7e3615a29ba7c3eb36533d44fe319f the complete Mac quick passed configure, build and CTest (2,315.46 seconds for CTest, 1,025 passed, six skipped and zero failed). The six skips are museum_range_assets, material_technique_frame, model_triplanar_frame, prisma_compositor_metal, quake3_bsp_frame and lens_metal_frame. The REEL video clip test ran with the separately linked client from the same gameplay and capture sources. The public report docs/evidence/release50-mac-quick-4412.json verifies the existing summary and JUnit and lists individual results. It does not launch a second CTest. No raw private logs are published.

The change in 8029754285 updates the Studio file action label without marking the map changed. Native StudioSession and WKWebView evidence is in docs/evidence/lockstep-wk-1217.json. Subsequent commits update reports only. Web types, 545 web tests, twelve network and client cases, replay v3, previous-version refusal, lockstep tools and the registry were repeated on the combined code. The latest 23 GitHub heads still match the ledger. The site source contains the network and Studio entries and remains unpublished. Platform CI, strict readiness, ABI compatibility and release publication remain open.

### PR and issue verification on the combined tree

At 3f805d8877 the regression batch recorded in f6219db275 passed all 35 window/build assertions, SCHISM fracture and anatomy, 100 rejected HTTP requests, the search and Wizard checks, layer and genre checks and all eleven guard commands. The wrapper emitted a NameError after evidence.py had finished because of a trailing heredoc delimiter. The persisted command exited zero and the log digest was checked independently. The 256-body median was 0.205584 ms per tick across 100 ticks. The ECS check allows 69 known findings in five headers. It does not certify full migration.

The readiness reader in FeatureGateOps.h serves the Workspace report with pagination, size and schema checks. Its freshness label explicitly disclaims verification. StudioTools.h routes requests through the same operations. The 26 policy regressions passed. The strict check on the eight updated manifests returned four findings at 048dc4c374, consisting of three platform or publishing gaps and an older MCP report. 3e4631106c contains the current 25-owner MCP run plus registry and refusal cases. The new reference covers the owners only.

The local site built at 048dc4c374 passed the nine-language Chromium comparison, live update and failed-fetch cases in 69fbbee954. This is a local check for #634. No deployment took place.

GitHub showed 21 open PRs and three open issues on recheck. Both #639 and #640 are closed without a GitHub merge. Their fixes are represented in main 78c8b66094 and reconciled with the 5.0 script pool and trace changes here. All 23 recorded PR tips remain in the local integration history. The three issue results are documented under #630, #631 and #545. No issue was closed remotely.

Next steps include another strict check on the combined manifests, remaining device coverage, ABI compatibility and publication. Keep the final CI run reserved for main.

### STRATA on 0520e3c6b3 and package verification

Rebuilt aiverse_strata_spatial_benchmark from the combined sources, Release arm64 on Metal and Vulkan (Android API 28). The Android diagnostic was stripped and recompiled with source prefix mapping before device transfer. The verified hash matched the temporary device executable. docs/evidence/strata-final-50.json records 48 measured pairs from the two devices. All 1,008 selections including warmups agreed with the reference. Plain won on CPU for all 16 cases and on GPU for 15. With 1,024 instances offscreen on the A05s, reuse saved 10.52 microseconds of GPU time but added 1,496.72 microseconds on the CPU. The production switch requested conditionally in #545 remains unjustified.

For #623 the package test first rejected the alternate checkout because its source root was not compiled into the binary. Ran tools/release/test_release.py again from the build source checkout 4412f941cb with TMPDIR under a temporary HOME. The index, macOS architectures, release helpers and extracted aiversemcp passed with 729 tools. This is a local tools-only fixture. All nine README checks passed. The full strict check at 0cde4b53df reported 122 diagnostics for 80 manifests, including 44 open requirements. Subsequent targeted checks have separate scope.

### Combined candidate after #643

The Vulkan binding fix is in 68be948368. The original issue failed at line 142 on Galaxy A05s. The same device passed the extended negative and positive checks. See docs/agent-handoffs/vulkan-geometry-bindings-643.md. The Windows configuration from the report is outstanding. No remote closure was requested from the reporter.

The renderer and gameplay sources are unchanged from 68be948368 through 9b693244ce. The following updates are for focused acceptance.

* 56a57f2feb recorded native persistence and replay, match files and both numeric modes of the trace value regression at 6cf1eceea6. The aggregate strict check at 56a57f2feb reported 102 findings in 37 of 83 records, including 45 open requirements. This predates the following targeted repeats.
* 162ea57ee5 verified rt_material_tables from current arm64 sources and 144 scene checks.
* faf7c6819e verified the MinGW compile, scalar and SIMD WebAssembly, arm64 parity, migration and plane alignment for #636 and #637. It does not claim Windows runtime.
* 34eac24bb6 compared native samples and original Lua at 601497adf9 against the same committed baseline, with all 33 matching on each side.
* 9b693244ce repeated the Release UI hit test at 34eac24bb6. Mac arm64 took 1.01 seconds. The #625 publication gate is still open.

For the next check use the full Mac run at 68be948368 and the current combined manifest inventory. Keep platform, release, site and ABI status separate.

### Combined Mac verification including issue #643

On 68be94836869597d844c9917d57c3733d5115c45 configure, build and CTest passed. The command was ./run-tests.sh --quick --debug-info none --build-dir "$RC_BUILD" --jobs 4 --ctest-jobs 2. CTest took 2441.71 seconds, with 1,025 passes, zero failures and six skips. The skipped tests are museum_range_assets, material_technique_frame, model_triplanar_frame, prisma_compositor_metal, quake3_bsp_frame and lens_metal_frame. The passing tests include rt_deform_visibility_caster and lumaweave_hybrid_ao_gpu_layout. See 592dbb6b3a and docs/evidence/release50-mac-quick-68be.json for the verified summary and per-test durations.

The last full strict check at 074cd5ed66 covered 83 manifests and found 98 diagnostics in 35. Of those, 53 concern stale report references and 45 concern open requirements. After attaching the new quick report, the targeted strict check at 592dbb6b3a passed local-order-feedback, rt-materials-gbuffer, simd-hot-loops, site-feed-row-lines and strata-spatial-prefilter. This is not a full readiness pass.

Final GitHub recheck at this stage showed the same 23 recorded PR tips, 21 still open, and issues #545, #630, #631 and #643. The base is 78c8b66094. Only documentation and evidence changed since the Mac run. No remote PR mutation, main update, deployment, CI dispatch or tag in this stage. Next resolve the outstanding SDK ABI decision, then complete acceptance before final integration.

### MARKUP on the post-Vulkan candidate

At 1dd9fc03aa the replay matched after both Lua stores were flushed. The ARM64 fixed and float checks, simulation profile and generated module syntax passed in 305bd07afd. At that revision 35 native tests ran under CTest, followed in the report set by two directly compiled Studio programs for input ownership and scene capture generation. Both passed. See fb1d1a6e14.

The Node 26 default reporter produced 50 passing web tests, but the original recorder searched for TAP output. Retained the unsuccessful recording in 364dbcf9a5. With an explicit TAP reporter the web run passed and test_gateway.test_4_full_flow failed because the server child could not import mcp from the parent PYTHONPATH. See 99443584ef. Tested again in a separate Python 3.12 virtual environment with the host SDK in its site-packages search path. Confirmed that an isolated interpreter imports MCPServer. The full gateway case then passed. No change to the server environment policy.

In 9be302e409 the web build, 50 web tests, 50 Python tests, isolated MCP round trip, 28 package license checks, site, skill, layer and ECS baseline checks passed. The two-manifest strict check still reported nine unfinished MARKUP requirements with transitive failures for entity trace. It no longer reported stale test references. Device, inspector, performance, other host distributions and production acceptance remain open. No source changes since 68be948368.

### Studio and Metal refresh on the combined sources

At bd828d430d the native build from 68be948368 still matched the application, engine, library, test and build inputs. The Metal depth atlas and Renderer3D caster checks passed with STRATA enabled. Static reuse, move, remove, split mode, page limits and recovery passed. The governor passed 35 assertions. Lighting control serialization, the registry and both MCP scene save and reopen cases passed. See 8675bb8d4a.

23823a024e records the synthetic profile at 8675bb8d4a. In the 4096-light Luma case the median GPU time was 9.094935 ms. The separate 1024-light legacy case measured 0.286458 ms. These synthetic tests exercise different workloads. Neither establishes the frame budget of a complete game.

An initial WebKit preflight stopped at the source check before compiling (ebc2626d3b). Verified both source trees with the repository Git settings and kept the temporary home for the actual inspector runs. On ae93f290e3 four runs passed using a freshly built StudioSession. The saved map retained split shadows with eight page jobs on reopen and preserved the project defaults. The strict check for virtual-sun-shadow-maps still reports implementation, platforms and publishing. Production host coverage, the LENS game workload and independent visual acceptance remain open.

d264f21a06 records the Studio terrain regression on ae93f290e3. Compiled the current StudioSession, StudioHumanCreator, session test and WebKit harness against the matching 68be948368 build. The native session contract passed. The actual ToolPanel exercised save, history, intervening edits, clear and undo. A new WebKit and StudioSession instance reopened the two models with radius 21 and loam density 0.375. Captures remained local. No production source edits were required for these checks.

### ECS verification with the 5.0 generation marker

On 0e7a3effde the complete audit covered 83 manifests. It returned 94 diagnostics in 34 records including transitive MARKUP findings. The following evidence supersedes several references.

* 3c75838cfd rechecked map regions, zones, waves, derived state, world inventory, script queries and all 808 triggerlab checksum rows from retained E5.2, E5.3 and E5.4 controls. All 802 remaining rows matched across fresh disk loads. The older checked-in golden discrepancy remains unresolved. The original map_wave_compat invocation with the former E5.2 runner failed. That runner emits RTSV, and current 5.0 correctly refuses both the plain revision 9 and the valley revision 20. No saves were converted. Check intra-generation archive upgrades separately.
* 4bb4eb1f13 verified the E8 computer player, three seeds, sidecars and 900-tick replays. All archived payload bytes beyond the four-byte signature matched the retained pre-migration saves. The test checks both signatures explicitly, rejects RTSV, then restores the fresh AVS5 file. Snapshot, serialized and fresh serialized checks matched for 300 ticks each.
* 608f466cdc reran native lifecycle, unit integration and script regressions. Compiled the idle goal from 9300a19aad under a distinct factory name with the combined engine and compared the current typed factory over seven alternating pairs of 600 ticks including checksums. Serialization and bidirectional reload matched. Median times were 122128 and 121695 microseconds respectively in the local Debug configuration. Do not compare directly with the earlier native arm64 timings.

The strict ECS baseline still admits 69 findings. None of these test-only steps removes the public ABI dependency.

### Windows fixes and save compatibility

bb8f01adf1 covers nine physics, cloth, ragdoll and lift tests. A retained
x64 seed could not be restored on ARM. The matching ARM comparison built
World.cpp from 00172ae743, stepped through tick 180 and restored into the
integrated engine. All 121 trajectory hashes through tick 300 matched.
Incompatible occupied lift saves left the current trip intact.

PR 644 entered the candidate in 6a32c30541. b65f633f9d records four Apple
Clang runs at O0 and O2 across arm64 and x86_64. The PR author's Windows
evidence is separate. 1164514f11 records integrated tooling checks including
100 HTTP 415 responses, 26 feature tests and 77 Studio Python tests.
One web demos case skipped. The strict check at b65f633f9d returned
108 diagnostics in 40 of 84 manifests after the archive update.

PR 645 entered in 8c8501ec51. Site generation resolved the feed conflict.
aba550da66 records nine-language browser coverage. The Mac run started on
e07795a57e predates PR 645. Recheck the combined sources before release.
The fixes for issues 545, 630, 631 and 643 remain in the candidate.

## Studio window and integrated checks after PR 645

eeff66fedc constrained the Studio shell. b00db0b45c corrected the hidden
plugin iframe rules in apps/studio-web/src/styles.css and
apps/studio-web/src/panels/PluginWindowPanel.css. See
docs/handoff/studio-html5/window-scroll-645.md for the native Road Circuit
baseline and acceptance. 396fc704a8 records 545 passing web cases with the
collaboration host enabled and site checks across nine languages.
4468e861d7 incorporates the paused tick regression test. 9eff6cf19d records
native module, Lua save, replay, trace and lockstep checks on that tree.

5c1d07ff4e includes ECS view, World Processes and Renderer3D reports for
3f734d7e36, ee9c205adc, 32a2c674b9, 62befd3110, 9b5a99744f and 530eb9e29e.
See docs/agent-handoffs/release50-render-history-645.md for the arm64
archive differences. 5fed6e6e93 and e3d218f4c7 include motion and offline
video checks. No camera, microphone or headset acceptance. b801a351b8
records SIMD parity and direct mask checks after regenerating the report
without machine-specific cache notices.

The Mac quick run on eeff66fedc predates the final iframe rules and test
changes. Repeat on the combined tree. The 69 virtual_sim findings in five
public headers, the ABI decision, device acceptance and the single final
main CI run remain open. No release tag or publication in this stage.

## Integrated host, gameplay and rendering checks

The Mac quick run on eeff66fedc finished with configure, build and CTest
passing. JUnit contained 1031 cases, 1025 passed and six skipped. It
predates the iframe fix and Studio test updates. The six cases require
explicit capture destinations, validation flags or external content.

* 105ecca8a5 verified the Workspace registry and 50 Agent Bridge cases
  using the SDK-aware Python environment. The first attempt failed when
  the isolated subprocess did not inherit the SDK search path.
* df24472af8 brought in Studio reports for 7fd21a4c5f, dac46143af and
  564cf30e03. 7fdbc79d70 reran portable capture and the private Studio
  relink. Its interaction checks cover the matching capture sources.
* c074ff1be8 relinked a private Debug test client using the integrated
  hosted objects, current main and splash files and the documented local
  trace fixture. Both mappings retained the pending annotation. MCP
  submission and retry returned the same task and images. 67e7fd06b5
  reran 35 native cases, fixed and float repro and Lua causes.
* 3669452de1 includes Metal and ARM64 GCC SPATIUM results. Android
  comparisons use historical logs. e5305e13cd adds static APK inspection
  on 3669452de1. Local authoring symbols were absent. The multiplayer
  network handlers remain. No current device run or package approval.
* 1a7d07a296 includes the tuning checks at 916f0a4f8a, 0bfb27d20c and
  5c20a06610. 18df08d05e verified network issues, ECS, world, FX and
  cabin restores. The first attempts failed at Python 3.10 parsing the
  site template and at missing test executable links. The repeat used
  Python 3.12 and isolated CTest files with the actual built targets.
  See docs/evidence/ecs-issues-world-50.json. 69 known virtual_sim
  detections remain. Repeat quick with four opt-in Metal cases.

## External SDK compatibility branches

3481238ec3 records the local package checks on d5171eb369 in
docs/evidence/release50-sdk-compatibility.json and its text log. The
published branch is `codex/studio-5-compat-1217` in each repository.
Remote branch heads matched local commits. Each default branch stayed
at its prior commit. No push workflows were listed for these six SHAs.

| Repository | Candidate | Verified scope |
| --- | --- | --- |
| AIVERSE-SDK-HumanCreator | fb34bba28a6c | 0.2.1, 35 bundle and web checks, Studio manager and upgrade from 0.2.0 |
| AIVERSE-Simulation-SDK | 1aca9d7b21b0 | 0.3.1, 10 native tests, rebuilt WASM, Chromium frame Run and Compare against CLI, upgrade from 0.3.0 |
| AIVERSE-Vision-SDK | 0e7f72825fa2 | 0.7.41, 168 Node cases, browser panel, 120 synthetic frames, upgrade from 0.7.40 |
| AIVERSE-SDK-Medical | 4b162be008a3 | 1.5.4, arm64 assembly, 14 native tests on public engine, 26 translation units checked against candidate, install and update |
| AIVERSE-SDK-Hospital | 0d69bcef7bde | 0.2.1, road linkage and BIM pin, lift smoke, 89 synthetic ward commands with matching traces using Medical 1.5.4 |
| AIVERSE-PACKAGES | 2b944bd90440 | 46 packages and catalog self-test, original downloads and signatures preserved |

Shared source pin 78c8b66094 is publicly available. Integrated 5.0 checks
used 1a28b0babf sources and the corresponding build inputs. The Hospital
lift fixture used pinned kernels and integrated engine libraries.
Medical's candidate checks used the public engine libraries. The three
panel upgrade checks used disposable profiles and the Studio manager's
stage, verify, place and remove operations. They do not prove trust of
future release signatures or interactive acceptance on all platforms.

GENESIS is owned separately and was left untouched. No SDK tag or package
was published. The existing Human Creator and Simulation archives still
declare Studio below 5.0. Before promotion, revalidate the final engine
pin and ABI, sign and deliver the approved SDK builds, then refresh
catalog downloads and verify them against the final Studio distribution.

## Combined Mac and replay results before the presentation rebuild

1c02e754c87c8c815120bbca25ec05892173ae93 records the Mac quick JUnit
for 1a28b0babf96cd2bbbbb8b1bae7525db6de5bfbd, 1029 passed, zero failed.
docs/evidence/release50-mac-quick-metal-1a28.json verifies the additional
triplanar, material, PRISMA and LENS cases. Museum weapon files and
OpenArena Egyptian Trouble were unavailable and their tests skipped.
This does not validate later renderer translation units or ECS changes.

d5264076106b51d3ef2529400b8f808dbdd7b97c records
docs/evidence/native-lockstep-render-50.json on 36babf07cb, using
the same cached Mac binaries for unchanged simulation inputs. The
report compares existing Lua interval logs. An additional execution
of aiverse_headless --project tests/checksums/games/lua_lab --quiet
with --seed 1, 2 and 3 and a fresh --checksum-log for each matched
all 463, 1528 and 641 rows of the respective controls byte for byte
and each final tests/checksums/baseline.txt hash. The scene rebuild
at 0a52274accae8cb55947dff7f77869adfaf2a645 still needs its own gate.
No platform CI, main push or tag was performed.

### Hospital compatibility follow-up for typed hosts

Hospital branch codex/studio-5-compat-1217 now ends at
326a82a49d82fdb1ad4949c97e40faec840276d6. d160517 adapts native/lift_host_smoke.cpp
to both registrations. native/CMakeLists.txt uses the engine and Zstd dependencies
already linked by aiverse_models. The final combinations linked without duplicate
library warnings on Mac Debug arm64 with PHYSIS enabled, using the pinned
78c8b66094 and typed c159678825 engines. Each ran one synthetic trip and two
recorded repeats. JSON and GLB matched byte for byte, including the two earlier
typed control recordings. Each trace spans 207 ticks (100–306) with 92 ticks
in the cabin, 1 to 4 m elevation and a confirmed exit. This validates the static
host only. Package archives and tags remain unchanged. Next verify release
artifacts when available.

### Windows Studio in the main MSVC run

7af13ab83c12661b376846d1bb59d733e0223106 extends the existing windows-msvc
job in .github/workflows/ci.yml on pushes to main. It builds the HTML assets,
enables the native Studio target and reuses the project launch check from
.github/workflows/studio-html5-web.yml. apps/studio-native/tests/stage_windows_launch.ps1
validates a clean staged bundle before creating an isolated launch copy with the
already checked Mesa DLLs. The standalone Studio workflow keeps its own clean
distribution. The smoke exercises project loading, Scene dock sizing and player
launch. It does not certify physical GPU behavior or full tool parity.

docs/evidence/ci-studio-msvc-main-50.json records four local workflow tests in
tools/studio/test_preview_workflow.py, YAML parsing, Bash syntax, isolated Plugin
Manager imports, site checks and manifest structure. PowerShell and Windows
were not run locally. Inspect the MSVC step on the single main CI run.

### Studio window inventory

ed7f6b6cf3734e922b7f2e5c7152940ec68cf329 adds --window-inventory to
tests/studio_plugins/project_compatibility.py, with routing and request tests
in tools/studio/migration_audit.py and tools/studio/test_migration_audit.py.
Corrected the actor row in docs/studio-html5-parity.md, updated the migration
manifest, roadmap and live feed, including the UTF-8 entry from c5df5a0770.

Four migration audit unit tests passed. First linked trial in the earlier Mac
Effects QA bundle activated 51 registrations and the FpsWindow alias but
reported new files. Repeated and identified 22 generated files, all inside
Builds/.temp/estimate. The Build panel starts this estimate automatically.
The next run compared all authored files and passed 52 requests across 47
distinct panels. This was an exploratory run on a QA WebView, not the current
ABI 3 host. Repeat on the rebuilt package, including separate workflow tests.
The site check reported 314 entries and zero errors.

### Studio Effects integration and earlier Mac result

27f031e4a775121ae3b27a09f4f817b972a53f6d adds the Effects JSONC suite to apps/studio-web/package.json, the studio-effects-modules-50 feature mapping, and the localized devlog with reviewed Chrome frames. All 21 field tests passed in the staged web tree, including five module tests. Site validation passed for 315 entries. Windows, Linux and publication remain pending.

The retained Mac JUnit report for 0a52274accae8cb55947dff7f77869adfaf2a645 is verified in docs/evidence/release50-mac-quick-scene-0a52.json. It predates ABI 3. Of 1031 tests, 1029 passed and two skipped for external fixtures. Repeat with the fixtures on the typed build.

### MARKUP on typed hosts

a905100422d6bd200dc67c6007eb02e26f724b90 was used for the focused
docs/evidence/markup-fixed-float-abi3-50.json run. In both fixed and float
modes the MARKUP gameplay translation unit passed a syntax check, and
markup_causes and markup_repro passed at runtime. The two manifests keep
the larger historical suites for separate linked, Metal and Studio checks.

### Hierarchy and Effects integration

0de4a67e522f6d867a3ba666e2b1b7960d6e98a3 brings the Hierarchy changes
from 5ef9a64d84 into the same Studio as Effects and UTF-8 labels. Resolved
tests/studio_plugins/project_compatibility.py so --hierarchy and --window-inventory
are distinct tests with separate project copies. Combining them is rejected.
The Hierarchy manifest passed structural validation. An initial field test run
could not load jsonc-parser from a shared dependency staging tree. A retry
and a private dependency copy passed all 21 cases. The full Studio web build
and native runs are the next checks.

### Integrated Studio web regression

9d30d5363fd2d93ec08ec1ce372c3604d1ffc125, docs/evidence/studio-full-web-abi3-50.json.
Compared the staged source, tests and package definition with the checkout.
The private dependency tree passed typechecking, all 552 web tests with the
native collaboration helper, production build and four window scroll passes.
The Python tooling suite ran 80 cases with one skip. Site validation passed
for 315 entries. Separate native host and platform checks remain required.

### ABI 3 and Lua cross-load

033fc74fd9d817caaa4281bb8f50860a3b698149, docs/evidence/abi3-lua-cross-50.json.
Compared engine, native libraries, headless and fixture sources with the
336ef9d4c29947163c197df4bbdee6cb370eeead build. Native hot reload rejected
ABI 1 and 2. Both executables exchanged identical two-second saves. Three
full Lua checksum logs matched controls and the baseline. All three restore
paths passed 100 ticks each, replay verified 9221 ticks, 396 commands and
461 checkpoints. This does not cover subsequent system extractions.

### Combined Studio activation and migration

e9131878dd647a5e7a02162975e52dcfdf2cf929, docs/evidence/studio-abi3-activation-50.json.
The local signed copy used the c39e73f47a hierarchy host and integrated
production web assets. Verified 51 window registrations plus FpsWindow,
unchanged authored files, group visibility, lock, owner, type and Inspector,
then migrated topdown_arena, played, paused, stepped, resumed and stopped.
Harbor and five template copies passed migration conflict and repeat checks.
The host predates the subsequent E3, Spine and UTF-8 changes. This test
does not certify every operation in those windows or retire ImGui.

### Android fixtures and Hospital SDK integration

edfc181ff3e855061c669ab599123206bfa60e6b. Android engine and client sources
match ebd137f8ac564056f53f54f3f360c1a86c9d4323, before the next trigger
and encounter changes. docs/evidence/android-ebd137-packages-50.json
verifies the second ARM64 Release link and the library, DEX and RPAK
digests in five local test APKs. The phone was locked. No FPS result.

Hospital SDK codex/studio-5-compat-1217 advanced from 326a82a to
d4014383ae9a24c6abf9a9a51469dbb4b3de1f2c, verified on the remote.
The SDK handoff docs/agent-handoffs/hospital-e91-integration.md records
17 synthetic suites on both the engine pin and 0f92c7538a, with two-way
task, bed, clock and device migration checks. No SDK tag or package.

### Local versioned candidate

97ea2bbbe7 includes the E4 typed generator. Simulation SDK integration
c9d1fc13811fbc6e418ebcef3f74991369e14f8c was verified on the remote
codex/studio-5-compat-1217 branch. See its ecs-scenarios-e92 handoff for
two sets of 12 native tests, 13 Wasm comparisons and the three GTK MCP
operations. The application still identified as 4.2.0, shared API 5.0.
Set project(AIVERSE VERSION) to 5.0.0 locally for actual version admission,
MCP and packaging checks. The release page remains upcoming until tagging.
No SDK tags or package publication.

### ABI 3 Mac quick run

The configure, build and test stages at 336ef9d4c29947163c197df4bbdee6cb370eeead
passed. docs/evidence/release50-mac-quick-abi3-336e.json verified the JUnit
digest, 1032 passed, zero failed and zero skipped, including Museum and BSP.
The CTest run took 2549.80 seconds. Repeat after the final registrations,
editor records, typed generator and version change.

### Studio diary and SDK compatibility

d228b7e1cc937dc28bdfe0dfdf8d769f2ba08eb5 adds the bilingual Studio
Hierarchy and scrolling entry and updates the Effects Linux result under
docs/devlog/entries. See docs/handoff/studio-html5/native-window-scroll-645.md
for the measured change from 1140 to 900 in a 900-pixel window. See
docs/agent-handoffs/studio-hierarchy-groups-50.md and the WebKitGTK reports
in dca12ef325 for the group actions and Effects rerun. Windows remains
open. Regenerate the shared feed with the toolkit entry before publication.

Medical SDK compatibility branch codex/studio-5-compat-1217 reached
60c2181902c0cfeb9b6522f94a3eea2433785a27, including support for the
toolkit header layout and the synthetic 1000 simultaneous arrivals case.
The compatibility branches do not change production package signatures,
tags or download URLs. GENESIS is outside this update.

### First platform failures on main 8d99dcb7f6

- Android plugins job 154381087783 could not open tools/ecs/check_ecs.py.
  Fix 028f1a87fedaf6cff4e9658fb59619c9ffb9d35f exports the required script
  in tools/aiversebuild/main.cpp and covers both relocated library fixtures
  and tests/tests_services_build.inc. A locally linked aiversebuild generated
  the skirmish Android project. The checker was byte identical. The arm64
  Android Debug CMake target passed with tests off, rejected an entity map
  in a disposable source file, and passed again after removing the fixture.
  The APK with all plugins still needs CI.
- Genre libraries job 154381087758 rejected zero-argument optional emplace
  at three sites in engine/game/NativeSystem.h. Reproduced using Clang
  targeting Linux arm64 with libstdc++ 12. Fix
  bfe8cac0512c1219de8aa918537f1217f233f665 passes an initialized ResourceOps
  aggregate. WorldProcessesNativeModule.h then compiled on Mac with warnings
  as errors and on the Linux cross target with four unrelated deprecated
  standard-library warnings demoted. The ECS checker passed. Repeat the
  full public-header matrix in main CI.
- The combined local Mac test on 4eb594bf5f still uses the original Income
  fixture. The corrected test is in main through 85d22bab34. Do not use
  that previous gate as a release verdict.

### 5.0 main follow-up, December 17

- 579e128cc4301e40816171b91807029488767537 moved all six experimental headers to tests/ecs/experiments, removed the optional RTS switch in CMakeLists.txt and engine/game/Units.cpp and moved WorldProcessReportJobs.h to the shared WorkerPool. tests/ecs/strict_gate.py and tools/ecs/check_ecs.py passed with the old exclusion removed. All 37 groups in tests/run_ecs_experiment_suite.sh passed. The linked World Processes test passed with zero, one and three workers, auto, sequential, forced, exception and reuse cases. For the gameplay comparison, recompiled Units.cpp, linked it before the unchanged ae10f3f9b6 archive and ran the runtime section of tests/run_ecs_gameplay_compare.sh twice with the existing actor binaries. Both 200-tick RTS runs matched, including deep vs COW and 40 restore checks each. Actor and transport passed on both runs and FPS motor and combat hashes matched. Full reconfiguration remains part of the next main gate.
- 923493e158284f3d99d12d834983a0db988b4e73 restored the View reference in tests/view/frustum.cpp. Run 50075251269 failed only view_frustum_culling among 1032 Linux ARM64 tests and among 1004 Mac tests. Reproduced the sphere failure with GCC 13.5 AArch64 at -O3 -fno-fast-math -ffp-contract=fast. The test reference alone forced unfused arithmetic. After correction all 12 invocations passed across GCC fast/off and AppleClang on/off on ARM64, with -O3 -DNDEBUG. In each mode tests/view/frustum.cpp passed the original exact comparisons, tests/libraries/spatium_migration.cpp passed 2025 integer and 51005 plane cases, and tests/simd/spatial_query_simd_tests.cpp passed 40104 NEON comparisons. GCC emitted a vector-insertion array bounds warning in the pre-existing two-child PLOC specialization. No tolerance or production math changed.
- 4d1a5bb9f67e0509732ec680a5c36c4dbad364f5 added packaged Windows checks in apps/studio-native/tests/stage_windows_launch.ps1. tools/studio/test_preview_workflow.py passed 5/5, test_migration_audit.py 4/4. tests/studio_plugins/project_compatibility.py --rules passed against a migrated road_race copy on Mac. --play passed on topdown_arena including the paused 13 to 14 tick transition, both orientations, all four insets, disabling and restoring guides, free size, live selection and return to Edit. The integrated Mac staging copy also passed --play --fx, --rules and --window-inventory (52/52 including alias). These widget checks do not certify physical Windows input.
- 47be9b5c814cf37771ff8f1392a937a0b1630f51 records the 87 tested source commits in the 295e7f7702 squash interval for which the reports had zero exit codes and matching log hashes. Updated eight manifests only where the non-document paths were unchanged. The earlier strict audit of ae10f3f9b6 returned 270 diagnostics over 105 manifests, including 156 missing squash links, 107 unrun checks and seven stale reports. Recheck against clean main. Establishing provenance alone does not establish freshness.
- 4805761486eb2bff3a91ec4f83bcbda6f0f6cefa updated docs/devlog and its generated live feed. Verified the deployed liqua-optics HTML with unversioned_index and versioned_index and both JavaScript and Wasm against site/manifest.json. The ae10f3f9b6 mesh, lattice, FLIP, NEREID, data, GameCore, game view and ECS executables passed individually. Site validation passed for 317 entries. The published demo uses WebGL2 and Wasm. Physical mobile results are separate.

Next verify the main platform matrix and Studio workflows. Keep the ImGui editor until parity and keep the release tag on hold.

### Studio integration 092e7d590b98644873eb8f15be1743fd52de59bd

The native StudioSession, Scene, Host, InputFlow panel adapter, Hierarchy and Lua inspector changes are integrated together. See docs/agent-handoffs/studio-hierarchy-groups-50.md and docs/handoff/studio-html5/lua-inspector-50.md for paths and coverage. The joint studio_session failed on a retained object lock. The corrected test requires refusal before unlocking the fixture. The rebuilt full session and focused hierarchy groups both passed. The sandbox passed, as did 24 inspector and bridge checks and 552 Studio Web tests. The browser component used an isolated bridge. Native WKWebView inspector interaction, Windows and the full release gate remain separate checks. Rebuild consumers of StudioSession after its class layout change.

### Studio verification at d151bd81e65f3dbe8eab45c0267d8fa157a82804

The Mac Studio checks in tests/studio_plugins/project_compatibility.py and apps/studio-native/tests/StudioMetalLightingTests.mm covered the Lua inspector, external edit protection, project panel scrolling within a stationary document at 1440 × 900 and generated models. See docs/handoff/studio-html5/lua-inspector-50.md and docs/handoff/studio-html5/window-scroll-645.md. Windows interaction checks remain open. The Studio web suite at 336d4b37e874347a9f4dff92b8ccdd59a9cd5268 passed all 552 cases (docs/evidence/studio-release-checks-336d.json). The separate mobile sky browser run passed 12 cases including cold and repeat visits. Physical mobile measurements remain separate.

Provenance for #628: source 569c558a3e7912bdf33e343996bbad9781206f80 is an ancestor of 59200e0c1a. Verified docs/evidence/direct-control-action-buttons-2026-12-17.log.txt SHA-256 3710fd0ba573cc15ae7de4e644234f9a247cd3b07d241672da7a753b063dcfa7. This identifies the original test tree only.

### Sky and snow integration 2e637dacc697dcd2fecf6e49f842f3b5bc3be539

Squashed #647 at 04df26f43a4eef38556cf4cbbf38891ba6e93b8a with the mixed Metal regression documented in sky-dome-snow-coat-metal.md. Both corrected files match the tested SHA-256 values there. Skill catalog and structural feature checks passed. The original Linux commit 7bb7539160f104c3b6a3c96e9ff0c8eb42246d48 was fetched separately. Its SkyDomeShaders.h, ModelShaders.h, Renderer3DSkyDome.cpp and GameLightsData.cpp match the PR tip. The Linux log digest is bbc4097894e3efe1560d09c0bd475444e1e6ce3540a32cdaf144e2a0a0423529. That run predates the mixed batch correction.

The Mac quick run at ae10f3f9b64a1e49daecce1262afcdaaef357afd finished with 1032 tests passed, zero failures in 2661.81 s. A separate integrated Mac run started at 2e637dacc6. Platform verification and live publication remain open.

### Windows interactions fe893c38553f8169671d9474a515ae59bd7d0a8c

apps/studio-native/tests/stage_windows_launch.ps1 adds --windows-physical to the packaged hierarchy and play scenarios on GitHub-hosted Windows. tests/studio_plugins/project_compatibility.py and windows_physical.py target the launched Studio window. They exercise selection, F2 and Escape, reorder and undo by reverse drag, the device overlay in both orientations, foreground focus and capture release. The other scenarios retain --no-focus. Local tools/studio/test_preview_workflow.py passed 6/6 and the CLI rejected physical input outside hosted Windows. WebView2, native overlay pixels and real Windows input remain pending. Keep the legacy editor until parity is confirmed.

A scratch WebGL 2 shader check at 2e637dacc6 used the source strings from SkyDomeShaders.h and ColorSpace.h plus the snow branch from ModelShaders.h with controlled normals and albedo. Chromium SwiftShader on first and second navigation produced LDR bottom/top RGB (230,102,26)/(25,76,230) and HDR shader output in an RGBA8 test buffer (201,34,3)/(3,19,201). All four combinations of colour prefix and alpha mask changed 4096 of 4096 samples for full snow and zero when excluded. This isolates fragment logic, with no integrated game or hardware claim.

### Windows build, layers and WebGPU fallback

12631ce2012cc27050eda0e25f1d020e48ade2a6 refreshed the compute report with the optional nine-test Metal configuration. 0318f73d3298975c1260a8ed9e9a5ed634433231 removed the empty experiments directory from tools/layers/engine_tiers.json after the move into tests. Git archive of tree 629ae3450500a74770ccd2dd4883ff07bea629b8 passed tools/layers/check_layers.py with zero inversions, 9/9 subsystem tests and the runtime flags check (387 listed, zero problems).

e626e9d86699a470d638c03511dc86f5887a37a8 changes engine/core/ECS.h, SceneRows.h, the GameView, sprite and light owners and tests/deferred_loading.cpp and tests/tests_view.cpp. The patch passed the ECS scan. On Mac, Clang syntax checks covered GameView.cpp and deferred_loading.cpp. Scratch tests exercised the presentation source and appearance histories, 40 lighting checks and 6000 swaps with zero allocations observed. Verify on MSVC and rerun Mac quick on the final code.

Browser fallback on Skirmish 2e637dacc6 with the combined 303-program pack is recorded in docs/evidence/webgpu-fallback-647.log.txt. Firefox 159 exposed WebGPU but blocked the adapter. Playwright WebKit 27.2 and Safari 18.6 lacked navigator.gpu. Each entered the game through WebGL2. SafariDriver checked both cold and repeat visits with console collection added to the test page. This is fallback evidence, not native WebGPU verification on those browsers. Android Chrome remains pending.

### Studio and API follow-up

7264b7656f0939378740f9058e34788a61720db3 recorded Firefox, Safari and WebKit fallback. 26c351b2e53e2c718d2050094e5544f44c2d7170 corrected create-only publication in apps/editor/core/ProjectDocumentJournal.h. Linux shared mounts previously failed to read a newly linked file after removing its staging alias (76/100 in a reduced case). With the isolated fix the native journal passed 80/80 on each filesystem and the GTK Lua Inspector passed 3/3 on each. On the integrated Mac arm64 tree five Studio tests passed, including move journal and session, plus the history scale check (23 owner, 6 asset and 2 agent list measurements).

b7d6bf421eb68676bc37d211e23bef74ff62745c added three groups of panel actions, isolated Vulkan staging and LivePatch API corrections. Mac WKWebView passed 15, 15 and 16 panel routes including the alias. Nine workflow tests passed. Windows WebView2, physical interaction and Vulkan execution remain pending. The initial local runtime flags check detected the new Studio verification flag. Registered it and regenerated docs/runtime-flags.md. The ongoing Mac build began at b7d6bf421e. Only flag metadata and documentation changed before CTest.

### Integrated Mac runs and remaining platform checks

The Release arm64 Studio test configuration fix is d1d2791e207bee91341be71bff2374677b18326a.
See docs/handoff/studio-html5/release50-recovery-catalog.md for the failed
fixture lookup and retest. See docs/handoff/studio-html5/scene-model-sync-50.md
for the corrected source contract and 85 tools checks.

- 26c351b2e53e2c718d2050094e5544f44c2d7170 passed 1031 quick cases on arm64.
  video_clip_ops skipped without a game client. It passed separately with the
  Release client and MCP from the same commit. The two logs remain distinct.
- The x86_64 quick build started at b7d6bf421eb68676bc37d211e23bef74ff62745c.
  Documentation and flag registration landed at 4e1b95a0a9a713832e1a99ab3e2e67ca134d9f78
  before CTest. All 1032 passed without skips in 2699.83 seconds. The quick
  configuration excludes the HTML5 host. Studio-only test harness changes
  during CTest were exercised separately. The quick tree already had a game
  client, so the freshly linked arm64 clip check above is the client evidence.
- The two deterministic builds produced identical AVS5 saves, cross-loaded
  them, matched 2629 checksum rows across three Lua seeds and played 9221
  ticks with 461 checkpoints. See release50-ecs-lua-4e1b95a0 in docs/evidence.
- The optional Metal suite passed 11 tests. The 400-player and 1024-level
  trials, both campaign rollbacks, 76 PULSE tests and three pipeline checks
  passed. See release50-twins-metal-4e1b95a0 and release50-tuning-4e1b95a0.
- The new active reports cover rerun checks. Older reports remain in the
  tests evidence lists for their original revisions. Linux, MSVC and Apple
  release CI still need the integrated main revision. Run 50088599994 on
  336d4b37 failed two MSVC assertions in GameView.cpp, the layer check on
  three Linux configurations and standalone, and the Apple linker.
  Verify the fresh main and Site workflows before closing #647 or publishing.

The strict check on 8f861eb7063510bb4e34ef89b284a07bd224be5f found three
historical reports still active on the shared difficulty-curve dependency.
The same current tuning, quick and Metal reports cover that dependency and
the PULSE manifests. All 18 PULSE cases in the quick suite passed. This does
not supply in-game Galaxy A05s GPU timestamps. Those remain open.

261c8bdb655c90aa39204b6d9fc1023c62658cc0 includes the updated Studio CTest
environment. The PULSE scope includes that CMake file. Reran the 18 cases
from the quick build, pulse_studio in the reconfigured arm64 inventory,
76 Python checks, three pipeline tests and nine web checks. All passed.
See docs/evidence/release50-pulse-261c8bdb.json. The earlier compute and
tuning reports remain in the history. No additional device results claimed.

### Local release evidence 8f53227e4ac92faf3ca59895155283f2217f6701

The 13 report pairs in docs/evidence/ ending in -387a4d7c cover main
387a4d7c70697c83053e43e685641571d0ef4716. The 11 edited records in
docs/features/ keep all prior check statuses. Historical F30 reports stay
in the tree. Five LIQUA records now cite the current Metal solver, neighbour
grid, view and optics checks. The first solver link selected arm64 against
x86_64 objects and failed. Its wrapper ran a separate render check and hid
the error. Discarded that run. Repeated with explicit x86_64 and fail-fast
shell options. Eight neighbour tests, ten Mac LIQUA cases, seven runner
tests and the standalone Metal render and solver checks passed. WebGL2
matched six saved frames. Nine WebGPU comparisons repeated the archived
F29 fixture only. All 19 deployed demo assets matched their pins after
undoing site versioning on HTML.

The site suite passed 42 browser checks. The source-only guard run skipped
two tests. Separate runs with the compiled mobile sky and Studio bundle
passed all 12 and 85 tests respectively. The hierarchy scale report covers
native session work only. PULSE recorded 1804 matched Mac gameplay frames
across two scan and two reference runs. No Galaxy FPS inference.

Network timer and late-input regressions passed 129 assertions. View tests
passed 91, including 17 Lua assertions. The initial strict check of these
11 manifests left 18 findings across a05s-30fps, anatomy-damage and
rollback-view-clock. One was a stale combined session report. Repeating
the four Studio session modes at 8f53227e with the matching session sources,
29 budget tests, bundle tools, site validation and 12 CTests passed. The
first invocation used an incomplete SHA and the second expected output
from a silent success path. The final check uses the complete SHA and
process exit status. See docs/evidence/session-refresh-8f53227e.json.

Next check the remaining device matrix, Windows test results and publishing
evidence. Keep the ImGui editor until replacement workflows pass.

### Native ABI verification 66a6d3678bee4bc1bd3045443d104759b7a42fa4

See docs/features/native-module-abi-bump.json and the report pair
docs/evidence/native-abi3-e109dc09. The initial Linux archive guard
rejected working copies with CRLF. Verified the four inputs against Git
blobs and archive bytes, with newline normalization of working copies
only. Repeated all seven registration CTests, eleven generator cases,
syntax checks and 120 warm loads per ABI per host. Mac and Linux ARM64
rejected ABI 1 and 2, accepted ABI 3 and completed 41 registration batches.
Strict readiness still requires remaining platform coverage. Windows
results and checks of packaged modules are separate from these probes.
The previous 11-manifest repeat at e109dc095ddd30ab6abecc1a9215951ec4283718
had zero evidence errors and 17 open checks across three manifests.

### Studio evidence 111599798f02046d449502e926005f511d2893ea

The studio-web, studio-native, studio-effects and studio-versioned report
pairs ending in 739e19f0 cover the current frontend and the 26c351b2 arm64
host with unchanged Mac sources. See docs/features/studio-hierarchy-groups-50.json
and docs/features/studio-effects-modules-50.json. Staging used an isolated
ad hoc signature for QA. It has no distribution signature or notarization.

Passed 552 web, 10 history, 85 tooling and 73 Studio tests. WKWebView
preserved the draft and external edits on conflict. All seven effects
forms survived save and reload. All 52 panel routes opened, including
the alias. The group workflow included a real Road Circuit edit and undo
has separate native timing evidence up to 10000 rows. Published English
and Russian entries each reference the verified pair of Studio frames.
The strict gate left only platforms open on both records. Collect the
Linux and Windows action results before reviewing ImGui retirement.

### Native panel workflows 0dc1c4beb080334a9e9ad3b03ca7086730f7b693

See docs/features/studio-window-scroll.json, studio-hierarchy-groups-50.json
and studio-effects-modules-50.json. Report pairs in docs/evidence/ use
studio-gtk-387a4d7c, studio-effects-gtk-387a4d7c, studio-panels-mac-8a362575
and studio-geometry-8a362575. The Linux runner built the main archive with
GCC 13.5.0 on ARM64. Three parallel compilers exhausted memory. A single
worker completed the build. The first run failed batch two waiting for
Shader Graph Validate. The isolated action, diagnostic group, two unchanged
group repeats and the full clean-profile retry passed. Cause of that first
timeout remains unknown. The final Linux run completed all 20 cases and
the Vulkan preview test on Lavapipe. The seven effect forms passed in a
separate test with an isolated plugin and a disposable project.

The Mac walk recorded 52 route captures with 47 distinct panel targets.
The selected tab and positive visible area were checked for every route.
Hierarchy was already visible alongside Generate. Two FX names map to the
same target. This checks activation, not keyboard focus or full parity.
The separate action run covered Rules, Lua and three panel groups. The
private frames stay outside the repository. Reports contain digests only.
Both native hosts kept the outer document at viewport size while Project
scrolled. All three strict manifests now require platform results only.
Next verify the Windows interaction logs and the remaining acceptance rows.

### MARKUP and simulation trace evidence 81a680561e1e7ae87063bb5db8e2c4b1af2381ff

See docs/features/markup-entity-trace.json and trace-value-field-name.json.
The report pairs ending in c56ecb35 in docs/evidence/ cover 30 MARKUP
tests, 11 related cases including 33 Lua comparisons, 26 lockstep
assertions, two numeric modes, profiling, MCP and Agent Bridge.
The first old-field comparison failed to compile because the old fixture
inherited the removed gameplay base. Keeping the current ECS fixture on
both sides isolated the rename. Optimized assembly differed only by two
assertion literals. The dependency-aware audit still reports the larger
aiverse-markup prerequisite with 9 pending checks and 11 stale reports.
The field rename remains pending on platforms. Next gather the remaining
native, device and interaction evidence without changing those statuses.

### MARKUP local acceptance on 2026-12-17

Stage 806d02938076ad3c7796b5a8be1a54456fdef9d3 updates
docs/features/aiverse-markup.json and docs/evidence/markup-{native,junit,studio}-a90879f0
(report and log pairs). The native run passed 24 standalone cases and
the JUnit runs passed 35 plus 2 plus 1. The Release probe failed its
same-tick expectation with refresh disabled. StudioGameSurface gates it
on Debug. With the Debug target rebuilt, the same WebKit fixture passed
redaction on both surfaces, same-tick refresh, pause and restart checks,
and history without submission. No certified selection was available.
The strict manifest check still fails on nine pending checks and two
stale reports. Recheck dependencies and packed integration next.

### MARKUP packaged host and Bridge

Stage eccff2e0c83f885db548e91efee8861126c13e8f updates
docs/features/aiverse-markup.json and docs/evidence/markup-{deps,integration,perf}-b1656e04
(report and log pairs). On the Debug packed player the two pending
loopback checks, local MCP retry and trace, 24 native cases, 50 web
tests and 11 store and notices tests passed. The unmodified measurement
fixture retained all 995 frames across three 30 s off/on pairs.
Recording added 7.628 to 7.902 ms per frame on translated Intel Debug.
The test-only build configuration was restored. Strict readiness has
zero stale reports and nine pending checks. Next verify a separate
Release player and the missing interactive authoring cases.

### Standalone Release baseline

Stage cae39ad08e9a001a8dc04a5b7ee6c5eae6a6b99b updates
docs/features/aiverse-markup.json and docs/evidence/markup-release-b31bb670
(report and log). The native arm64 Release application mounted the same
content pack. After warmup, 3240 frames averaged 8.757 ms each across
27 complete sampling intervals. GPU samples averaged 0.640 ms. No
shortcut events were injected. Next verify F9 and F10 exclusion at
runtime. This sample cannot isolate recording overhead across architectures.

### Studio, UI and video evidence refresh

Stage 53b0d0ad7f2b5b51ca4230d86478b6b0448b52ab adds the
docs/evidence/{world-pools,studio-keys,mimic-files,rmlui-mac,rmlui-linux,live-media}-218a45b1
reports and logs and updates ten manifests in docs/features.
The initial web run skipped five native collaboration cases. With the
local host enabled all 552 passed, including relay. The 10 focused
keyboard and contribution cases overlap. The original CTest selector
missed ui_sprites. The corrected selector passed both UI tests on Mac
Release and Linux Debug. Five Linux notices tests passed. Both pool
cases passed 19 checks. MIMIC used only the two digest-checked files,
with stable signatures and zero live allocation delta after closing.
Verified nine live bilingual entries and all 23 images by digest.
This does not establish interactive demo coverage. The strict check for
webgpu-note-phase passed with the integrated Metal and numeric reports.
The ten-manifest check still has 31 diagnostics, including stale reports
for seasonal hardware, splats and two REEL reports. Next repeat those
and collect the platform checks before considering release readiness.

### REEL codec, recording and cross-build evidence

Stage e78bf4977376922455bbb6f259ebecc4715c024e updates
docs/features/reel-video.json and docs/evidence/reel-{interop,metal,mingw}-ecb4a5db
(report and log pairs). Mac arm64 Release passed the four native tests,
FFmpeg and codec checks including 275 identical frames across 11 clips,
both Metal drawable modes and the two-screen demo. The five Windows
translation units compiled and linked with the expected imports. There
was no Windows execution here and no live camera. The strict gate now
reports eleven open checks with no stale test reports. Next collect
native platform evidence and verify the remaining authoring workflows.

### Studio scan placement and inspector replay

Stage f2e750740fa1d3afe6a0abcad8ed9b7923265b01 updates
docs/features/gaussian-splat-scenes.json and docs/evidence/scan-{host,webview}-026f142a
(report and log pairs). The older fixture failed a hit test behind the
project migration dialog. Dismissing the tour first and choosing Later
restored the interaction. Placement, proxy (5110 triangles), ambient
probe, inspector, undo, redo, save and reopen passed on a private copy.
The first image matched. The reopened frame differed by 287 pixels in
the size label only. Its 530 KB agreed with 543013 bytes on disk.
During undo the bridge rejected a stale hierarchy read. A follow-up
repeated the scenario with a 3300 ms wait after save and reopen and
verified entity:0 remained visible with no .hier__error alert both times.
No claim of a byte-identical reopened frame or complete visual parity.
The strict gate reports four pending checks. Next verify in-game
lighting, streaming, hardware and web delivery separately.

### In-game ambient probe comparison

Stage 9348a651ef05037ec7ad2832c75f9988e1a53091 updates docs/splats.md,
docs/features/gaussian-splat-scenes.json and docs/evidence/scan-ambient-3310b087
(report, log and four PNGs). Removing the soldier changed the whole frame,
so that first control was unsuitable. Moving it instead left the camera
and match intact. With a fixed camera the probe changed 593 pixels on
the soldier, then 571 in a disjoint region after the move. Both repeated
frames matched exactly. All four PNGs were visually inspected and pixel
checked against the client PPMs. The documentation edit invalidated three
reports. Recheck the host, Studio controls and game frames at this commit
before replacing their manifest references.

### Committed scan fixtures verified

Stage d595fca37606ebda6a59534b54aab04388bd803e refreshes the report list
in docs/features/gaussian-splat-scenes.json with docs/evidence/scan-{ambient,host,webview}-9348a651
and the accompanying logs. Rebuilt the isolated observer, passed both
Studio save and reopen cases with hierarchy assertions, and compared the
four new game captures against the committed PNGs. All decoded pixels
matched. The strict check has no stale reports. Implementation, performance,
platforms and publishing remain open. Next address mobile measurements,
web delivery, camera-dependent residency and mesh shadows.

### Renderer3D model pass and ECS recheck

Stage 2f6e1e4a30a0d6a8150a260f088bbfa55dc7149d updates
docs/features/renderer3d-selection-pass.json and
docs/evidence/renderer-model-{tests,metal,sources}-029ee254 (reports and logs).
All 11 registered CTests ran without skips and the five groups passed
173 checks. Metal in both staging modes reproduced all six reference
digests, including 12 color/depth frames and the velocity data. The
original split was traced at e2a1191a and the subsequent snow changes
were checked with the forest test. Both generated targets list all
seven source files once. Strict ECS, layers and the selection pass
manifest passed. Retain the distinct platform checks for the release.

### Snapshot Diff system file selection

Stage 187c4dc32690fa268a37119072ea3516f7105517 updates the Snapshot
Diff row in docs/studio-html5-parity.md and adds the
docs/evidence/studio-snapshot-gtk-4d1b7505 report and log.
The offline Linux ARM64 packaged host used a private Xvfb desktop and
a disposable copy of Road Circuit. Native GTK cancel retained the
project path, and opening a separate JSON file changed one name.
Swap reversed the result. Both input byte sequences were unchanged.
Mac WKWebView opened its real sheet but the helper could not select
the item in NSRemoteView. The sheet returned cancellation. Mac selection
and Windows interaction remain separate checks. No system-wide input
was used on the host. Next verify native selection on those platforms.

### Studio hierarchy on Linux ARM64

Stage `a6211e3af09813e99a3654452acb09517f40a936` updated
`docs/studio-html5-parity.md` and `docs/evidence/studio-hierarchy-gtk-280fa610.{json,log.txt}`.
On the packaged WebKitGTK host in isolated Xvfb, XTest mouse and keyboard
events exercised the five road_race rows, focus, F2, Escape, insertion
marker, reorder and reverse. The authored file stayed byte-identical.
The Windows hosted-runner guard stayed intact. Next verify the Windows
interaction run and remaining Game workflows before editor retirement.

### Studio Game on Linux ARM64

Stage `4f5f847b12e36cca3e0bfba13afe6abaf10a19f4` updated
`docs/studio-html5-parity.md` and `docs/evidence/studio-game-gtk-d6331b0c.{json,log.txt}`.
Two packaged WebKitGTK runs under Xvfb exercised topdown_arena migration,
Play, paused step, device insets, free size, live selection, Inspector,
Resume and Stop. The second added XTest drags at 169 × 365 and 722 × 333.
XGrabPointer returned AlreadyGrabbed during each drag and GrabSuccess
before and after. This checks X11 state only. The Windows focus and capture
owner checks remain necessary. Next inspect the main MSVC test results.

### Debugger ownership and main platform contracts

Stage `cdcd08a5739310c666431653fe562f59f76b0988` refreshed
`docs/features/ui-debugger-on-demand.json` with
`docs/evidence/ui-debugger-907c3db8.{json,log.txt}` and
`docs/evidence/release50-ci-contracts-387a4d7c.{json,log.txt}`.
Rebuilt both UiLayer variants with the same four current test files.
The old layer failed the expected ownership checks and render lifetime
assertion. The current build passed, including syntax and site checks.
Verified all twelve named CTests in each of four main job logs by run,
commit, job result and explicit Passed lines. The CLI initially declined
raw terminal sequences. The final collector parses the bytes in memory
and emits only selected names and counts. Strict readiness still reports
platforms and publishing for this fix. Next check Windows and refresh
the Studio plugin and migration reports after the parity document changes.

### Isolate Studio recovery from a foreign catalog

Stage `928f408aad8079250df8f524db8ebc3725d128cf` changed
`apps/studio-native/tests/StudioSessionTests.cpp`, the ci-windows-5
manifest, verify-5-stages-dec16 handoff and systems.json with its live feed.
The recovery test temporarily clears the catalog override and restores
it on scope exit. The four inputs, journal checks and production resolver
remain intact. Under docs/evidence see the paired logs and JSON reports
studio-catalog-before-3675c5af, studio-catalog-928f408a and
release50-msvc-contracts-387a4d7c. The direct Mac test reproduced the
missing ID before and passed with the same external catalog after.
Three CTest repeats passed in 122.86 seconds. Site check passed.
The MSVC report verifies the original failed job and twelve independent
passes only. It does not establish a Windows fix. The first local ARM64
suite staged an empty configured application skeleton, so bundle validation
failed. Next verify the real Studio bundle, complete the merged Mac gate,
then test the correction and hosted interactions on main.

### ARM64 Studio and Lua cross-load after the recovery fix

Stage `dc1831acb78af8d24326c432d7d569b1353e8c89` updated
docs/features/{api-version-policy,legacy-removal-5,project-migrate-5,
ecs-only-migration,ecs-appearance-history,native-lua-api-v2,ui-debugger-on-demand}.json.
The docs/evidence pairs studio-migrate-928f408a, studio-packaged-928f408a,
studio-arm64-928f408a and release50-ecs-lua-3ade7260 record the runs.
The initial empty CMake .app and a missing headless control in the Studio
build were setup failures. Retested using the actual packaged app, the
rebuilt Release session target and the verified ARM64 headless control.
All 73 Studio CTests passed. The two architectures matched Lua saves,
cross-loads, all three control logs and replay over 9221 ticks.
Strict checks on the seven manifests reported 12 findings including
four obsolete full Mac reports. Replace those only after the new run.
Windows hosted Studio, physical Vulkan and UI debugger coverage remain open.

### Refresh reports after the Windows roadmap entry

Stage `96feb83ec474b7e4dcf7153041ccea9d3a4b463a` refreshed 23 records
under docs/features and added 26 JSON and log pairs under docs/evidence
with suffix 14bc1acc. The exact paths are in the stage diff. The new
reports cover real Metal and WebGL2 seasonal checks, LIQUA and PULSE,
MIMIC test clips, REEL, MARKUP, Studio scans, Renderer3D and site checks.
Isolated CTest indices copied the generated files byte for byte to keep
the full Mac run's logs separate. A stale SHA assertion in the balance
harness, a broken shell quote in the PULSE runner and a missing MCP SDK
in the Bridge child interpreter were corrected before successful repeats.
The Bridge environment used the pinned 28 packages. All 50 Bridge tests
passed. No physical Android run was performed. Sky probe checks validate
historical artifacts only. Strict readiness passed for 10 of 23 records.
The remaining 53 diagnostics include 34 pending checks, 17 stale references
and two dependency findings. Refresh the full Mac and underlying MARKUP
reports and retain the outstanding device and Windows requirements.

### Mac quick after the catalog test correction

Stage `4a5976b33d392e314f11504fb0b337590c04300a` refreshed the 15
affected records in docs/features with docs/evidence/release50-quick-mac-928f408a,
release50-render-six-7ba7833c and seven markup-*-7ba7833c pairs.
The quick run on 928f408a completed in 2695.10 seconds with 1093 passed,
six opt-in skips and no failures. All six passed separately with the three
museum models, BSP and opt-in frame checks. studio_session passed in 58.58 s.
The original MARKUP observer refused a concurrent run. Repeating after
CTest passed with no map or executable change. Supplying the Bridge SDK
fixed the standalone test harness. Debug sampling retained 989 requests
across three runs with no discards or timeouts. No shortcut injection
or external submission. Of 22 strict findings across 16 manifests,
19 are open checks and three refer to older tests. Re-run the two
Windows fixture reports. A current phone run is still needed separately.

### Windows workflow evidence before main

Stage `031ff6b57df4ea4d2bf7fb1135009b11b04afe68` refreshed
docs/features/ci-windows-5.json and the two docs/evidence pairs
release50-windows-fixtures-4a5976b3 and release50-history-web-4a5976b3.
Mac passed four cp1252 cases, workflow syntax, isolated bundle imports,
typecheck, ten history tests, 552 web tests, build, 85 Studio tooling
tests and the history registry. Strict readiness now reports only the
platform check. Next inspect the automatic Windows job after pushing
main. Neither the release nor the editor removal is approved by these tests.

### 2026-12-18 release decision for Galaxy A05s

The owner confirmed the Samsung device is unavailable and requested
skipping it for 5.0.0. Do not wait for, poll or schedule this device.
The release decision excludes new A05s runs, including FPS, GPU timings,
GLES and Vulkan probes, terrain, mobile sky and STRATA. Record the device
as skipped by owner request. Retain historical measurements and failures
with their original revisions. No current 30 FPS claim is supported.
Keep Android builds, emulator checks and all other platform requirements.
The Windows hosted workflows and Studio parity still gate editor removal.

### Runtime flag catalog after Studio recovery change

Main run 50180381710, job 154751399338 reported a stale catalog.
Stage `6972f8ed08ab17b6a5b1f6994396f2507c088cfb` regenerated
docs/runtime-flags.md with python3 tools/flags/runtime_flags.py --update.
Only the AIVERSE_TEMPLATES_DIR row gained the test source reference.
The JSON registry had no content change. Local verification with
python3 tools/flags/runtime_flags.py counted 388 flags and zero problems.
python3 tools/layers/check_layers.py found zero tier inversions and
zero debt. Include this fix in the next main update after CI triage.

### 2026-12-18 Android throttling and Studio verification

Commit `e8c7df80ed41df9ce7b0a3c2bd4442d43eb6f0b2` adds
`.github/scripts/retry-maven.py` to Android APK and bundle calls in
`.github/workflows/ci.yml` and `.github/workflows/release.yml`.
Main job 154751398757 stopped on Maven Central HTTP 429 after the NDK
build. The diagnostic matched the retry condition. The eight scenarios
in `.github/scripts/test-retry-maven.py` passed locally. Both workflow
files parsed and the affected Bash steps passed syntax checks. No hosted
Android success is implied. Next check APK, emulator and plugins on main.

Mac runs at 7dd034593b used the rebuilt Studio bundle. See
`docs/evidence/studio-panels-mac-7dd03459.json` for Rules, Lua inspector
and all three panel batches, including zero document overflow, and
`docs/evidence/studio-effects-7dd03459.json` for all seven Effects forms.
The same forms passed on Linux in
`docs/evidence/studio-effects-gtk-e8c7df80.json`. Both site languages
had all ten checked entries with 24 matching files in
`docs/evidence/site50-public-e8c7df80.json`. Next check the camera with
native Windows input in the isolated hosted runner. Keep parity open.

### 2026-12-18 Release candidate checks and outstanding work

Evidence commits `5ef184d093010be8eb822f12da2d65a5da160b4c` and
`5e62e8883bfc267c210ea3efd903d9d005fba31b` update the report references
under `docs/features/`. The staged digests in `docs/evidence/` were
verified before committing. No status was promoted by the refresh.

- `release50-quick-mac-52875697.json` covers the implementation behind
  the new camera controls. All 1099 cases passed, including six opt-in
  cases. It began before changes to the hosted desktop tests and CI.
- `release50-ecs-lua-a9b87a8c.json` covers two-way arm64 and x86_64 saves,
  2632 checksum rows across three seeds, 9221 replay ticks and 461
  checkpoints. The ECS check reported zero findings and the tier check
  zero inversions. The three restore paths each checked 100 ticks.
- `studio-arm64-a9b87a8c.json` and `studio-packaged-a9b87a8c.json`
  cover 73 Studio tests and all six standalone and six linked migrations.
  The first versioned test printed a hardcoded architecture label. The
  retained repeat checks the binary directly. The GTK and Metal captures
  in this stage are distinct from Windows input and physical Vulkan.
- `studio-scene-x11-5ef184d0.json` covers physical XTest events on a
  disposable virtual display. The first fixed-delay modifier test read
  the previous selection. Waiting for the actual Hierarchy state passed
  full marquee, empty click, picked object ID, Ctrl complement, Shift
  union and Ctrl clear, with the original map unmodified.
- MARKUP Studio first refused to run during the quick gate. After that
  gate ended, its separate isolated WKWebView check passed. The XR host
  test initially used an older Python for the site check. The repeat
  with Python 3.12 passed. The STRATA benchmark ran on Metal after fixing
  the architecture check argument order. No Galaxy A05s run was requested
  or performed. The phone is skipped by owner instruction.
- The full manifest audit still has outstanding platform checks. Keep
  pending statuses for unverified acceptance. Next verify the complete
  merged tree, inspect Windows MSVC and keep the ImGui editor until
  transfer and functional parity are demonstrated. No tag or release.

### 2026-12-18 STRATA evidence scope

`158fd912bb066cd1811a0c580d884e8ff02a2f1d` corrects the overly broad
platform reset in `docs/features/strata-spatial-prefilter.json`.
`docs/evidence/strata-scope-699261a5.json` verifies the historical log
digests and unchanged CMake benchmark registration and selection sources.
The current Metal run had 24 measurements. The Galaxy A05s measurement
is historical and a new one is explicitly skipped. Strict checks for
STRATA, LIQUA FLIP/APIC and LIQUA mesh surface passed together with zero
errors. Next inspect the complete quick run and the remaining Windows
and dependency checks. Keep the approved device skip separate from the
Android package and emulator gates.

## December 18. Desktop capture and relative browser paths

Stage 5e57f44b1c2ae3ff90c1c507832d2422b3cb074a updates docs/features/reel-capture-game-clock.json and docs/features/webgpu-tools-relative-dir.json with four report pairs in docs/evidence. Both passed tools/agents/check_feature.py --ready with zero errors.

The REEL checks cover video_player in the two Mac runs, Windows job 154587705365 and Linux jobs 154751399357, 154751399507 and 154751399532. All three Linux jobs also passed video_demo_frames. Windows still failed a separate Studio check on that revision. The source paths in scope match the tested revisions.

The webgpu-relative reports on 48f56a0e cover six smoke cases and two recorder runs per desktop using a dedicated WGSL test pack. On Linux ARM64 the initial Node 18 installation could not run Playwright. With Node 22 the default graphics configuration lost the device after initialization. An isolated retry lacked browser dependencies. With the dependencies installed and the bundled SwiftShader Vulkan ICD selected explicitly, both directory forms passed. No claim about the default Linux adapter or production shader pack.

Next verify the combined main build including Windows interaction and the final Mac gate. The approved Galaxy A05s omission remains untested.

## December 18. Browser compute retest

Stage 08153059c57a7cc665633121ca466bcbdc613362 updates docs/features/gpu-twins-webgpu.json and docs/features/webgpu-web.json using docs/evidence/webgpu-twins-metal-212e07e5.json and the associated log. The current Release SIMD page ran 21/21 groups on Chrome Metal with the retained extended 276-program pack. Zero skips or missing shaders. LIQUA APIC fixed mode was exact over 12 steps and float maximum error was 6.50114e-07 over four steps. No distribution or Android results are inferred.

The two-manifest strict check still reports four linked findings for the existing webgpu-web physical Android check. The Galaxy A05s is excluded from this release by the owner. Do not retry it or record a physical pass. The combined 57-manifest audit before this evidence refresh yielded 87 findings, including deferred scope, dependency duplicates and two reports pending the Mac rerun. Next check the Mac quick run and the Windows job. Preserve the separate Android package and emulator gates.

## December 18. Mac quick and first universal preflight

Stage bd0a348269920ae19bffc46dddeb4bd0347dfa88 links docs/evidence/release50-quick-mac-699261a5.json from project-migrate-5 and video-mocap. The 699261a5 code passed all 1099 Mac tests without skips in 2757.25 seconds. The two-manifest strict check now reports four pending checks and no source mismatch. The pending checks cover migration platforms and mocap implementation, platforms and publishing. Only recorded video is authorized.

The six macOS tools and apps built with both CPU slices. The initial lipo invocation used the wrong argument order. The corrected verification and both ad hoc signature checks passed. The local package contained nine universal Mach-O files. Its 26226 entries passed ZIP reads but included historic machine paths in 57 internal documentation files. Do not distribute that archive. Next keep those files in the Git checkout and verify a fresh source archive and packaged binary set. No source or report content needs rewriting.

## December 18. Universal archive recheck

Stage f3c8ad8c5e25b8f42584b9897a817aa83e99ab8e adds 57 exact export-ignore entries to .gitattributes. Archive exports omit those historical records. Referenced verification files remain available from the full Git checkout. No test logs, checksums, code or user documentation were edited. Use a checkout to validate historical feature reports.

The local preflight used python3.12 tools/release/package_engine.py --platform macos --bin "$D" --mac-arch universal --out "$OUT" after verifying six binaries with lipo and both bundles with codesign --verify --deep --strict. All nine Mach-O files had both slices. Local ad hoc signatures only. SHA-256 8b474c21bf092b21ed0a0f265048a7b727ddf61a3597d551a03048c221ede481. All 26171 ZIP entries read successfully, were unique and relative, and no excluded file was present. All 57 originals remained on disk. No current account, checkout or build root matched. Nine remaining generic matches were examples, test fixtures or tool defaults outside the historical documentation. This preflight is not a distributable release or a substitute for the tagged build.

Next confirm the post-attribute Mac run and Windows Studio interaction. No extra CI dispatch.

## December 18. Windows startup regression plan

Main job 154751399262 in run 50180381710 passed studio_session in 25.63 s with zero failures across the 1035 CTest entries. The packaged UI Automation test saw the project title but timed out on the Scene dock. demos/order-upgrade has no format field. ProjectMigrate.cpp treats it as format 4. StudioSession sets migrationLifetime and ProjectMigration shows the same title before the workspace is accessible. Verify a visible Later action without mutation, then wait for the real dock. Preserve the existing resize, restore and standalone checks. The host scenario remains unverified until the next combined main run.

## December 18. Windows launch and migration review

The post-archive Mac check was interrupted by a temporarily unavailable build volume during playtest_headless. Only two results had been written. The volume returned, the checkout was clean and verification restarted. The interrupted run is not a pass.

Windows MSVC job 154751399262 had 1018 passing and 17 skipped CTest cases. The following packaged launch could not see Dock dock-center. Stage 5a43a834f8ed887fe5640f2c9d073e64a0199544 updates apps/studio-native/tests/windows_project_launch.ps1, windows_project_launch_test.ps1 and stage_windows_launch.ps1, the Windows manifest, roadmap and this record. Wait for the tour and Later, check the game.json digest, project visibility and positive dock width, then run the original resize and player tests. This is a startup hypothesis pending a real hosted run. The first local suite failed the stale site feed. Stage f9a02ef8ce4a6181973c9183dade62f5f4a4d840 regenerated docs/devlog/live/site.json.

Stage 18290ff8e8cf788d881037b7b28ca9d52b5430c0 adds docs/evidence/studio-windows-startup-f9a02ef8.json and links it in docs/features/ci-windows-5.json. PowerShell 7.7.1 passed the state machine cases and script parsing, four isolated CP1252 CTests and ten workflow tests passed on Mac, 319 site entries had no errors. The strict check has one pending platforms result. Next run the complete latest tree through Mac quick, then verify the combined main including Windows. No ImGui removal or release until the missing workflows pass.

## December 18. Combined Mac result for main

Base 6c3922fa7b94ca5256d9d13ed6dd1cafa746b213. The interrupted run was repeated with two CTest workers and passed all 1099 tests in 2533.54 seconds while the Windows-only launch script changed. A fresh complete run on clean 50ca0c8491d6c4f1aa13b4200b4627cbdb69a777 passed 1099/1099 with zero skips and all three stages successful in 1136.01 seconds. Command and individual results in docs/evidence/release50-quick-mac-50ca0c84.json and its paired log. Only this record and evidence added after that run. Next verify main CI, in particular Android Gradle retries, layer catalog and Windows Studio launch. Do not tag or retire the legacy editor on Mac results alone.
