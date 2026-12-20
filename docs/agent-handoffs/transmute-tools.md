# TRANSMUTE · 5.1.0 authoring and native consumer

Branch `feature/aiv510_transmute_tools`, base `1a4e6ef295`, gameplay A2. Existing [plan](../gameplay/transmute.md) and [implementation log](transmute.md). The gameplay/transmute item is already in progress. This delivery slice adds a single typed body document, Inspector editing with revision guards, workspace MCP operations, a catalog entry and a native consumer. The owner of exchange and duration remains the ECS policy. Acceptance requires invalid edits to leave history untouched, stable save/reopen and independent command checks. Work pending, no runtime or platform claim.

## Authoring · 27a1640f315c9e82bcb032dc37ed2e8d940ed02b

- Added `engine/mechanics/TransmuteDocument.h`, `apps/editor/core/TransmuteOps.h`, `apps/studio-native/StudioSession.cpp`, the Studio history policy, catalog entries and `skills/gameplay/aiverse-transmute/SKILL.md`. Regression sources in `tests/libraries/transmute_document_test.cpp`, `tools/mcp/test_transmute_stdio.py` and `apps/studio-native/tests/StudioSessionTests.cpp`.
- On Mac arm64 the standalone document test passed in both numeric modes. Syntax checks of LightOps, StudioSession and StudioSessionTests passed with target flags. Library and skill catalog, layer and genre checks passed. The full MCP and Studio builds are still in progress. No process or UI acceptance yet.
- Next integrate the runtime owner, connect map placement and test the command boundary. Verify with a fresh project via stdio and native session undo/redo.

## Host integration · 0a488a5518810d440da1e5da30919eff402f8463

Incorporated the native host and reconciled `docs/agents/feature-policy.json` and `docs/devlog/live/site.json` with main at cee45320b5. Preserved main's online backend, tests and unrelated release records. The diff against that baseline contains 38 TRANSMUTE paths and passed whitespace and path checks. Next exercise real map placement, rejection of foreign owners and out-of-order operation IDs, and a mid-effect save through GameCore.

## GameCore map placement · 9abb5b7c5d039997404cfe3a1a5628c02fd6c747

Changes in `engine/game/TransmuteMap.{h,cpp}`, `engine/game/GameCore.cpp`, `CMakeLists.txt` and `tests/ecs_transmute_gamecore_test.cpp`. GPU-TWIN and SIMD exempt for one-time map decoding and single-command authorization. No new bulk computation.

The first run using the library-only stage validator failed on the existing GameCore gameplayClock system, which has no stage name. The integration test now audits writes in every system and also checks discovered reads and writes in the command phase and TRANSMUTE return system. On Mac arm64 the actual GameCore and test were compiled with the game's CMake flags and linked against the built game and simulation libraries. PASS on triggerlab for missing schemas on old maps, unauthorized and skipped operation rejection, mass transfer, copy, mid-effect disk restore on a fresh instance, expiry, duplicate and invalid map rejection. Next add editing for action budgets and run the CMake target.

## Expose TRANSMUTE budgets to maps and reject invalid or unauthorized commands · 84679f5c86a9ecd42ad2d693511c69af7e6bc0e4

Changed `TransmuteDocument.h`, `TransmuteMap.cpp`, `TransmuteOps.h`, `StudioSession.cpp`, the project skill, gameplay documentation, and their native and stdio tests. PASS on Mac arm64 for the document in both numeric modes, GameCore using the built deterministic libraries (two paid actions, permanent or overlong refusals, empty budget, restore and replay), and syntax checks for the MCP and Studio source and session test. Next verify native executables and graph bindings.

## Demo integration · c4ed5cfe2261cfd36f8e01d011be06206017f9ed

Combined the web sample in `demos/transmute/` with both host and map tests. Inspected both desktop frames and the mobile frame for content and privacy. The two sets of screenshots are identical byte-for-byte. The browser test is recorded at bb5192ea23 in `docs/evidence/transmute-demo-body-510.json`. Combined build pending.

## Planned action graph check

Reuse the Studio AI graph editor, immutable behavior tree asset and native behavior planner for the plate puzzle. Bind an intent to one command in the example project. Only GameCore authorizes the operation. Validate a cycle rejection and project roundtrip through MCP. The initial MCP executable predated the budget fields and rejected price edits, while the same process accepted a patch of mass, restitution and send, with undo/redo. Rebuild and recheck all fields.

## Drive a TRANSMUTE command from a validated behavior tree · 2cdb7a92eeb62d7bce080c2dd4d69e65ae10df70

The project example in `examples/native/transmute/` consumes an existing AI planning asset. GameCore test passed with the updated `tests/ecs_transmute_gamecore_test.cpp` on Mac arm64. False fact yields no proposal, true fact goes through the command owner. The rebuilt MCP with current LightOps and GameCore passed registry audit and `tools/mcp/test_transmute_stdio.py` including cyclic graph rejection, the full paid-body patch, stale edits, undo/redo, save, reopen and removal. Structural feature check passed. Next complete Studio and record the combined checks on the committed tree.

## Integrated gameplay · 1f2e6c619b759a2d3a35c5f5d9a91b83e2329971

The real Mac arm64 session test, command consumer and six external CMake tests, workspace MCP registry and process, catalog and dependency checks and Chrome all passed. See `docs/evidence/transmute-integration-510.json` and its log. The external CMake project uses add_subdirectory(libraries), links AIVERSE::lib_transmute for tests/ecs_transmute_test.cpp and tests/libraries/transmute_document_test.cpp in both modes, and links the engine for tests/ecs_transmute_host_test.cpp and the engine, world and InputFlow for demos/transmute/main.cpp. GameCore and Studio use the generated target flags and link lists against the built libraries, compiling the changed sources separately to avoid waiting on unrelated rendering targets.

The first browser implementation ran the engine in WASM with a browser-owned 2D view. Owner direction requires engine rendering for the web demo as well. The superseded browser captures are historical only. Next move the two scenes into AIVERSE ImGuiLayer and gfx::Device with the WebGPU backend and no WebGL fallback, then verify the published asset set. Keep the 5.1.0 roadmap item active.

## Render both TRANSMUTE scenes with AIVERSE on desktop and web · 5a75db19f0844bf91acafc0ad98e89942f7bce7b

Shared C++ rendering in demos/transmute/Scene.cpp on the AIVERSE device. NativeHost.cpp uses the engine window and WebHost.cpp requests only WebGPU. The desktop CMake targets aiverse_transmute_native and aiverse_transmute_demo_test built on arm64. Captured the actual Metal frame with background mode and inspected both panels. Native widget clicks were not automated. Verified shader keys and WGSL with shader_pack.py --verify.

The first browser check classified the engine's success diagnostics on stderr as errors. check.cjs now requires the device and shader pack notices on each load and still rejects other errors. Chrome cold load 379 ms, repeat 117 ms with zero transferred WASM bytes, English 129 ms. Mouse, Enter, Space, touch emulation, expiry, reset, narrow viewport and the missing-WebGPU path passed. No WebGL context. Real Studio over MCP passed edit, stale scope denial, undo/redo, save, reopen in a second process and removal on a temporary triggerlab copy. Next update the site bundle pins, frames and final test report.

## Pin the AIVERSE web build and show TRANSMUTE on the bilingual site · ade8ee40bae4956d3cfe4eef4455489edc71d61e

Updated site/manifest.json and site/docs.json, docs/gameplay/transmute.md, both translated guides, docs/devlog/entries/2026-12-20-gameplay-transmute.json, its three real screenshots under docs/devlog/media/ and the generated feed. The site check passed with 321 entries and no errors. All three captures reviewed. The new bundle includes the engine, WebGPU backend, shader pack, UI font and notices. No generated binary in Git.

On Mac arm64 all six registered tests passed via ctest -R transmute, including GameCore and MCP. Ran the GameCore test again on lua_lab and it passed. Captured both panels using the CMake desktop executable on Metal. Next verify the packaged site and record the clean-tree report. Publication of a new pinned bundle needs tools/site/build.py publish --demo-root with the verified external directory from a clean main checkout after integration.

## Record the combined AIVERSE TRANSMUTE checks · fb91e7acadd7aa31e19c50852598b965fff10175

Clean source fe0c660ae2. Exact command and output in docs/evidence/transmute-rhi-510.json and its .log.txt. All six registered TRANSMUTE tests and all six external consumer checks passed. StudioSession, GameCore with triggerlab and lua_lab, workspace MCP registry and authoring, catalogs, layers, shader validation, Metal desktop, static site checks and packaged Chrome interaction passed. WASM 1,408,395 bytes. Cold 1811 ms, repeat 56 ms with zero transferred WASM bytes in the recorded run. Browser timings vary with system load. Rebuilt all five source assets byte for byte and verified the locally built site.

Mac arm64 and Chrome WebGPU are the tested interactive targets. No physical mobile device, Windows/Linux build, transport soak or direct Inspector mouse automation in this run. Mac quick NOT RUN on a merged main tree. No publication or release. Next run strict feature checks and keep version integration isolated from unrelated updates in main.

## Check the shared Studio hierarchy API after Inspector changes · 09fec5354495a8b9c289a991c3c0414ede8ef9a4

The TRANSMUTE gate passed. Strict branch audit also identified the existing API owner for apps/studio-native/StudioSession.cpp. Reviewed that change against the group, MCP, Studio and skill surfaces. The Inspector adds the scoped TRANSMUTE component to existing methods. Group operations and their bridge names are unchanged. Mac StudioSession --hierarchy-groups passed on f12c600a5f. See docs/evidence/transmute-hierarchy-510.json and its log. Retained the original platform reports in the hierarchy manifest as historical evidence. Windows interaction coverage was already open in studio-hierarchy-groups-50 and is still NOT RUN. The focused regression cannot close that check.

## Main acceptance plan

The release item remains in progress. Extend tests/ecs_transmute_gamecore_test.cpp on the current main base cee45320b5 to check delayed input, a real RollbackSession correction, a repeated history batch and a reconnect during the transfer. Compare serial and concurrent independent GameCore hosts. Keep all existing tests. The full Mac quick, Windows Studio group acceptance, re-recorded feature gates, site metadata and publication follow.

## Check delayed TRANSMUTE input and history replay across GameCore peers · c2cb179218a3a6d8de88ddec6b1832b5116ab906

CMake now links the GameCore regression directly to aiverse_net. Updated docs/gameplay/transmute.md and tests/ecs_transmute_gamecore_test.cpp. The first run tried to predict on a spectator, which has a zero rollback window. Repeated with a controlled player for prediction and a separate spectator for late join. Both triggerlab and lua_lab passed deterministic Mac arm64 CMake tests with the built GameCore executable. The in-memory link uses 15 ms latency and up to 5 ms jitter. Confirmed one rollback, equal checksums before and after mass return, single charging and identical duplicate history on concurrent peers. No WAN claim. Next re-run the combined Mac gate and confirm Windows Studio acceptance.

## Version branch records

Full 5.1.0 delivery up to b56edb7491. Main carries the same feature and test sources, along with the approved main roadmap, current MIMIC work and the updated guides.

## Stage the isolated TRANSMUTE changes for 5.1.0 · 4d4cdc73154a2138feef09458f5eed06810bd1c6

Base origin/5.1.0 at 134427c88e828dda024fae7a4b4c2d47e3c38a28. Source feature/aiv510_transmute_tools at fe0c660ae2. Compared both sets of 82 paths against their respective bases. The only differences in those files concern the base versions of CMakeLists.txt, docs/agents/feature-policy.json, docs/devlog/systems.json and two generated feed files. Checked identical CMake and policy additions, regenerated the version feed, site check 321 entries zero errors, manifest structure and privacy checks passed. No unrelated main changes included.

Both scenes use the engine on Metal and in Chrome via WebGPU. The site build with the five pinned files passed the browser checks including repeat load (68 ms with no WASM transfer) and no WebGPU. Next run the isolated version consumer, headless process tests and a fresh web rebuild against the pins before squash.

## Record the failed first version asset comparison · 280a0fa8853866e52bbcbb94eaa35db70cc0f9c9

Version source 77a154c19c. See docs/evidence/transmute-version-510.json. Consumer, two maps, MCP, catalogs, site and shader checks passed. The first copy of index.html and viewer.js in the patch worktree had CRLF before the local .gitattributes took effect. JS glue, WASM and notices were identical. Confirmed LF-normalized input equals every committed blob in demos/transmute, then used the actual checked-in bytes for a clean rebuild. No change to source blobs or expected hashes. Also verify the existing hierarchy contract because StudioSession.cpp is shared.

## Verify the AIVERSE build on the 5.1.0 delivery tree · 42b6955406aa76b286fecab9902734301335f86d

Tested 8efe55fd45. See docs/evidence/transmute-verified-510.json and its log. Rebuilt all five pinned demo files from the version tree, byte-for-byte identical. Chrome 105 ms cold, 42 ms repeat with zero WASM bytes transferred, 55 ms English, WebGPU device and one shader pair confirmed in each. Explicit unsupported mode without WebGL passed. External CMake consumer 6/6 on this checkout. Matching Mac binaries exercised triggerlab, lua_lab, MCP and the Studio hierarchy regression. CMake-registered 6/6 and full StudioSession results, desktop Metal and local site build in the companion report docs/evidence/transmute-rhi-510.json on fe0c660ae2. Version differences verified above. No network transport or physical mobile device run.

The strict audit on the source integration identified an existing StudioSession API owner. Reviewed the Inspector change alongside its unchanged hierarchy operations and MCP names. Rechecked group flags, atomic failure, history and reopen. Updated docs/features/studio-hierarchy-groups-50.json with the fresh regression and preserved historical platform evidence. Windows interaction testing remains open in that pre-existing manifest. The common gate must stay open for main until that owner completes Windows and the integrator runs Mac quick on the exact combined tree. No publication or release.

## Include the shared Studio review in the version scope · ce84bfb82481f9c25cd26258f271371cf03aed49

Version feature gate check on 1790894e3f reported 29 roadmap items marked done despite pending manifest checks. Compared feature_policy.roadmap_report for the base 134427c88e and this candidate with their respective policy, roadmap and manifests. The two sets of 29 errors are identical. The TRANSMUTE source based on main passed check_feature.py --ready. The cross-feature audit on that source also reports Windows interactions pending in studio-hierarchy-groups-50. The 5.1.0 partial coverage audit passed with two manifests. No item was closed or policy relaxed to work around an inherited failure. Next reconcile the version records with the approved main roadmap, close Windows coverage and run the combined main gate before publication. Mac quick NOT RUN. The version branch is for development only.

## Bring the rollback and history checks to the 5.1.0 version branch · c8245784f53bb05c3f8dc405b3e26c463af7e2a4

Identical GameCore regression and documentation to c2cb179218. Explicit link to aiverse_net. Mac arm64 deterministic checks passed for both projects on the combined source, using the existing loopback, InputFrame, TickBatch and RollbackSession. A spectator has a zero prediction window, so the role which predicts is a player. The spectator joins using the confirmed history. Next check both projects again on version fixtures, refresh evidence and retain the branch audit baseline.

## Record the 5.1.0 loopback regression · 08df0f7bb9abfc1fe29c71847d3d31a831f7e062

Version source 9be31588ec. Commands and results in docs/evidence/transmute-net-version-510.json and its .log.txt. Both maps passed on Mac arm64 with the same GameCore binary. Independent consumer 6/6, MCP, catalog, layers, site and Chrome passed. No change to the web bundle. Next verify main and publish the pinned demo.

## Prepare TRANSMUTE site and 5.1.0 evidence for main · f72cb74752d87d2c4b530ad0acb75d2fd1b1f0e2

The 5.1.0 source and version evidence come from b56edb7491. Confirmed no demo, GameCore or TRANSMUTE regression source differences. The main candidate includes the dated roadmap item, bilingual guide and devlog, frames, pins and regenerated feed. Site check passed 321 entries. Tested both English and Russian documentation links in the local site popup with Chrome. Each opened the AIVERSE surface with only a webgpu context, mass exchange and timed floor change both passed. The published status on the release candidate is for the squash into main only. Next verify the exact candidate before pushing main, then publish the pinned package and retest the public URLs.

## Verify the combined TRANSMUTE feature and web package · c498839b1f4dad41800ad4afa8d35d4585944e94

Tested 7b8060a1b6 on the combined main base. See docs/evidence/transmute-main-510.json and its .log.txt for commands and output. All six registered Mac feature cases and six consumer cases passed, including GameCore on both projects, through the actual network codecs, in-memory transport, early and late confirmations. StudioSession and hierarchy regressions, MCP, shaders, Metal, catalogs and the static site passed. Browser checks verified a cold launch, cached repeat with zero WASM bytes transferred and the WebGPU-only failure path. The tested site opened the same AIVERSE surface from both guide pages. The next steps are the Windows Studio interaction contract, full quick run on the exact candidate and publication.

## Keep the TRANSMUTE sample optional in exported game projects · 42a6fbaf1edf5498e8a3803f7404f16fe02dabe8

Mac quick prebuild at a15c02873b was interrupted by the integrator under memory pressure. Resumed in the same Debug tree at b7a87af518 with seven build jobs. That run built the desktop test suite and exposed export_configure referencing demos/transmute/NativeHost.cpp in game exports which omit demos. CMakeLists.txt now declares the optional native target only in trees with its host. No export contents changed. The 60 second editor_shell_command test timed out under simultaneous I/O. It passed directly using the same Debug executable and under CTest in 2.08 seconds without code or timeout changes.

Rebuilt aiverse_transmute_native and aiverse_editor_shell_command_tests on Mac arm64. Sequential CTest for transmute, editor_shell_command and export_configure passed 8/8, including source-only configuration of all 11 export paths in 16.64 seconds. Next re-run the combined tests on the corrected candidate.

## Numeric mode and catalog acceptance

The full quick suite reported four uncatalogued GPU exemptions, four accesses to the fixed representation and a nested skill fixture expecting Makefiles when CMAKE_GENERATOR was exported for the outer Ninja build. Register the command, lease, document and map adapters. Compare Real thresholds using the public numeric API. Repeat the fixture with its default generator and leave the outer generator in its CMake cache.

## Catalog TRANSMUTE operations and guard numeric bounds through Real · dd7b8f73fa3e90bfb4b41f154959e893449a5d6d

In engine/compute/ComputeTwinCatalog.h and engine/mechanics/EcsTransmute.h register the four non-bulk adapters and remove the four direct representation accesses. The first combined quick run exposed both failures. The export rerun before these fixes passed, see docs/evidence/transmute-export-main-510.json. Mac combined source now passes check_twin_catalog (281), check_numeric_mode, compute profile and policy, Fixed and Float ASan + UBSan and consumer checks 6/6. With the global generator unset the unchanged library isolation test (22 selections) and native_editor_build_helpers (50 checks) passed. Next verify the exact source and repeat the main quick suite.

## 5.1.0 branch history through f03224632c

## Allow 5.1.0 source exports to omit the desktop demo · cc8c4cad4c963b059d9c8052459eb4ba939bea3a

Same CMake guard as 42a6fbaf1e. First main quick exposed the missing host in exported game sources. Mac arm64 tests/build/export_configure_test.py passed on this 5.1.0 source and the desktop target still builds on the combined source. Next capture new version evidence.

## Numeric mode and catalog acceptance

The full quick suite reported four uncatalogued GPU exemptions, four accesses to the fixed representation and a nested skill fixture expecting Makefiles when CMAKE_GENERATOR was exported for the outer Ninja build. Register the command, lease, document and map adapters. Compare Real thresholds using the public numeric API. Repeat the fixture with its default generator and leave the outer generator in its CMake cache.

## Catalog TRANSMUTE operations and guard numeric bounds through Real · 49686294c48913a083385d0e887ada6a7f75aeee

In engine/compute/ComputeTwinCatalog.h and engine/mechanics/EcsTransmute.h register the four non-bulk adapters and remove the four direct representation accesses. The first combined quick run exposed both failures. The export rerun before these fixes passed, see docs/evidence/transmute-export-version-510.json. Mac combined source now passes check_twin_catalog (281), check_numeric_mode, compute profile and policy, Fixed and Float ASan + UBSan and consumer checks 6/6. With the global generator unset the unchanged library isolation test (22 selections) and native_editor_build_helpers (50 checks) passed. Next verify the exact source and repeat the main quick suite.

## Verify the 5.1.0 numeric and export fixes · 0b78a62b0720a2639442ae84b2e5eb618d7056dd

Version source 4add2f53fb. Mac checks in docs/evidence/transmute-verified-version-510.json and its .log.txt pass for both numeric modes with sanitizers, compute consumers, two GameCore fixtures, MCP, six external consumers, site checks and Chrome WebGPU. The shared compute-profiler record keeps prior coverage. Next squash the fixes onto 5.1.0 and complete the main gate.

## 5.1.0 readiness comparison · ec2ed50e85fd9e975591b85a82cc2650eef2dbe3

Both strict checks reached only the baseline 29 pending roadmap records each. The 5.1.0 roadmap comparator found no delta, and the scoped partial audit passed for the two manifests. These are version-branch checks only. Run strict checks on the combined main candidate before delivery.

## Bring 5.1.0 export and numeric verification records into the main candidate · be1116d5556cc74090964b91c8422707b85ecd8b

Version f03224632c and combined source f744733a7c have identical TRANSMUTE engine, demo and test files. See docs/evidence/transmute-verified-version-510.json and docs/evidence/transmute-export-version-510.json for version checks. Next capture the combined source on Mac and Web.

## Verify TRANSMUTE on the combined Mac and Web source · f5e5b5c9f1815218494c15e4494207995b7b61c9

Source 406b63626a. Mac arm64 checks and commands in docs/evidence/transmute-verified-main-510.json and its .log.txt. All eight selected tests, six external consumers, StudioSession and hierarchy, MCP, Metal, shaders, catalogs, numeric and both sanitizer modes passed. The bundled AIVERSE WebGPU sample matched the five pinned assets and passed cold and repeat, English and Russian modal interaction, emulated touch and no-WebGPU checks. The first combined quick run at b7a87af518 built after reducing compile parallelism from 22 to 7 to avoid memory pressure. CTest reported 6 failures of 1050. TRANSMUTE owned export_configure, compute_twin_catalog and numeric_mode_debt. The outer generator override affected aiverse_tests (native_editor_build_helpers) and skill_library_isolation. editor_shell_command timed out at load and passed in the focused check. See the preceding fixes. Next run the full quick suite without the override and complete the Windows Studio gate.

## Verify Studio hierarchy and TRANSMUTE on Windows · 527be914b5bc638b606060098571eab0ace08695

[Windows 2022 job](https://github.com/chromealex/AIVERSE/actions/runs/50628248263/job/156220982368) at ccc22adbfe61117ef239ef1d2d6f83a07d071e79 passed with the packaged WebView2 host, Mesa llvmpipe and Road Circuit. The existing tests/studio_plugins/project_compatibility.py --hierarchy --windows-physical passed physical select, F2, Escape, drag and reverse, hide and lock 2/5, owner change, Inspector driver change, matching selection, group duplication and deletion, trigger and area edits. CTest Release 7/7 passed (six TRANSMUTE tests and studio_session). The Studio native and web, demo and Studio plugin test sources match this candidate. This Windows run predates the Real guard and extended GameCore peer fixture, which were tested on Mac. It did not exercise the unrelated Lua inspector scenario that timed out on the earlier main job 156197466034. Next rerun the complete combined Mac quick gate and publish after strict checks.
