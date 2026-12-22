# 5.1.0 integration into main

Base a1055bd6f3500e154adba30ae43a425160dac2f7, incoming 0299a50d482af3b0d9f11998d30b4cb68c5fb607. Earlier deliveries already include the version through f03224632c, as recorded by b0723e838a and b7e28d2e52. Keep subsequent main changes, merge the remaining Workshop and inspection shadow work, then squash this candidate once. No release tag or binary publication.

The two branches already share the rollback, lockstep client and match clock implementation. Keep their newer main acceptance records and separate pending platform work intact. Integrate the confirmed server delay prefix, checkpoint ordering and Workshop-specific tests. Preserve the existing main publication record for the regional service. Update the eleven gameplay roadmap items, the two supporting checks, inspection shadows and the public lab.

## Combine 5.1.0 with current main and update Workshop site assets · b3cbbe051837d77591cae2bfd776632fa4060b08

The 501 paths since the previous integration were compared with main. All changed network files match the version, including the regional restart test. CMakeLists.txt and engine/compute/ComputeTwinCatalog.h retain the newer main entries. Updated the release plan and 14 roadmap records. Metadata checks passed for all 18 changed feature records. The compute catalog has 318 entries, the library catalog 167 and the skill catalog 344. Site checks passed 325 entries.

Rebuilt demos/mechanics520/build.sh against main WebGPU, then ran demos/mechanics520/check.cjs. All eleven scenes, mouse, touch, keyboard, reset, Russian and English, direct links and the unavailable state passed. First visit 158 ms, cached 76 ms with zero Wasm transfer. Both reviewed screenshots are byte-identical to the earlier 5.1.0 captures. Updated site/manifest.json and the existing bilingual article. Next run the combined native checks, strict manifest checks and full Mac quick on the exact candidate.

## Record combined Workshop and shared API regression results · 2ffc45cf1a26bce73e4636814a17b1f9ccd7442e

Tested 7e465ccd2e53745e25b6ec74abc7a6828efa95ee. The [Workshop report](../evidence/main-510-workshop.json) and [log](../evidence/main-510-workshop.log.txt) include 82 of 82 Mac tests passing with Studio, client and the native project. The two clients agreed on 84 + 46 paired ticks with 1188 of 4873 packets dropped, then on 62 + 46 ticks in the regular transfer. The comparison rejected the former five-tick divergence and three other broken cases. Both COW modes matched after 6001 confirmed ticks, 9 rollbacks and 34 resimulations. All 36 scale cases passed. The [5.1.0 portable suite](https://github.com/chromealex/AIVERSE/actions/runs/50689357549) passed on Windows, Linux and Mesa GLES on 0299a50d482af3b0d9f11998d30b4cb68c5fb607.

The [shared API report](../evidence/main-510-shared.json) and [log](../evidence/main-510-shared.log.txt) cover 25 of 25 Mac tests including native Lua parity, ECS ownership, Metal forest, RT contracts, additive blending, shadows and layers. The built server registered all declared MCP tools across 19 manifests via tools/mcp/audit_registry.py. Registry membership alone cannot establish runtime behavior. Site parity passed 42 checks across nine languages. The web tests passed 11 cases with one mobile sky case skipped. All 27 feature gate unit tests passed.

Updated docs/features for 18 delivery records, nine additional shared API owners and two prerequisites. Previous reports remain as historical evidence. All 29 manifest shapes passed. No new platform or publication result for the older Lua port, native API, ECS migration or sky and snow is inferred from this run. Next verify strict compliance and run the complete merged Mac quick before any main push.

## Sync PR 657 with main · 76408780595c6bfce29e4709714281ad6ea1d0da

The review branch codex/landing_510_main now includes main da6e0ff3e10c588e2f2d99bf83b3a6e7c18594ed after d011ecd3aa875a9f0612274baf4a682764b8b996. The test driver tests/studio_plugins/project_compatibility.py retains both the independent Workshop scenario and the Windows Lua inspector desktop argument. Driver help and both source checks passed. No changes to the Workshop runtime in this sync. Mac quick on d011ecd3aa875a9f0612274baf4a682764b8b996 passed 1075 with seven skips, all seven passed separately. The [full CI](https://github.com/chromealex/AIVERSE/actions/runs/50702694249) reported a SOCIETY contact collision, GCC allocation diagnostics, Clang checkpoint construction and MSVC structure commit constraints. Next correct the four diagnostics, verify the release checks and repeat Mac quick before squashing into main. The owner authorized carrying the six historical platform and publishing checks open for this integration.

## PR 657 portability checks

Keep the atomic structure commit, the SOCIETY component type and the allocation counter intact. Exercise MSVC, Clang and optimized GCC with the affected translation units. Repeat native project, restore, allocation and replay checks. No change to serialization or command behavior.

## Fix Workshop compilation on GCC, Clang and MSVC · 93b8d65d0c27879539b348bc89f4cda480dcfe41

On codex/landing_510_main, Palimpsest.h uses checked nonthrowing assignment after spatial publication. RulesActions.h names society::Contact even with WoundsDisease.h included first by mechanics520_project_tests.cpp. The isolated benchmark keeps free behind a non-inlined GCC backend. The hosted restore test passes an explicit MatchAllocation::Checkpoint to optional. No gameplay, save, wire format or allocator accounting changes. The Workshop workflow now exercises these four translation units, including a separate MSVC compile.

Mac clang++ -std=c++20 -fsyntax-only passed on tests/libraries/palimpsest_tests.cpp, tests/libraries/mechanics520_bench.cpp, tests/libraries/mechanics520_project_tests.cpp and tests/net_mobile/battle_tests.cpp. Site validation passed for 325 entries, three focused feature records passed structure checks. Next verify native CTests, the hosted compiler checks and the rebuilt AIVERSE demo before refreshing reports.

## Pin the rebuilt AIVERSE Workshop WebAssembly for 5.1.0 · bb4a25667cfab24923c25d1065e7f98c4da26c8b

On codex/landing_510_main, bash demos/mechanics520/build.sh regenerated the bundle after the PALIMPSEST change. Only index.wasm differed, now 1739981 bytes. Updated site/manifest.json. The path scan and python3.12 tools/site/build.py check passed. Chrome via demos/mechanics520/check.cjs passed all eleven exhibits, Russian and English, direct links, touch, mouse, keyboard, reset and the unavailable state. Local startup took 214 ms cold and 83 ms cached with zero Wasm transfer on the repeat. Rebuilt the five focused Mac targets. Next run the native and shared API regression suites on the revised tree and check the Windows and Linux workflow.

## Verify the final Workshop and shared API build on updated main · 5ede9146d6cee897b69a0277004aa1850261d910

Tested c084059162123fc84cc4271cbe993b4dce3a548f on codex/landing_510_main. The [82 integration tests](../evidence/pr657-workshop.json) and [25 shared API tests](../evidence/pr657-shared.json) passed. Their paired logs record the exact selection, 36 scale cases and the replay and networking outcomes. With 1329 of 5429 packets dropped, both clients matched on 90 + 46 paired ticks. Both COW modes matched after 6001 confirmed ticks, 9 rollbacks and 34 resimulations. All 29 feature records passed structural validation.

The [expanded portable workflow](https://github.com/chromealex/AIVERSE/actions/runs/50727722205) passed on Windows and Linux including optimized GCC, MinGW, MSVC structure restore, Clang checkpoint compilation, both numeric modes and Mesa GLES. Site build with the new demo root passed all 42 parity checks in nine languages. The five pinned demo files passed digest and portability checks. The GameCore optional-module job still hits pre-existing GCC indentation errors in unchanged vehicle headers. No warning flags or historical statuses were relaxed. Next run the complete Mac quick on the exact squash, retain the approved six historical checks, verify the deployed demo and Site after integration.

## Workshop acceptance on main, 2026-12-21

On codex/workshop-qa-510 commit ab3fe75a1a58b86dae46318fb996c735615949d7
refreshes [the shared report](../evidence/pr657-workshop.json) and
[log](../evidence/pr657-workshop.log.txt) for clean main
773b14710f9c5ed8d7ec6a7343a35e13c756c2af. The existing quick build lacked
Workshop and Metal targets. Use an isolated external build root B with
mac, check, logs, tmp and modules directories. Configure mac with Ninja,
Debug, AIVERSE_DEBUG_INFO=none, deterministic numeric mode, native directory
examples/native/mechanics520/native and AIVERSE_SPATIUM_METAL_GPU_TESTS=ON.
The first target selection lacked studio_session. Enabling
AIVERSE_BUILD_STUDIO_HTML5 and AIVERSE_ENABLE_CLOTH matched the original
profile. The report contains the target list and exact commands.

First filtered quick ran 81/82 successfully. In mechanics520_recovery
the clients agreed through tick 1260 but the initial checkpoint wait
expired before the server was stopped. The trace did not distinguish
missing frames from missing Workshop observations. The loss case passed.
Two consecutive isolated repeats of the direct case passed in 42.51 s
total. Without source changes the full rerun passed 82/82, including
Studio, HUD touch and mouse, Metal client recovery, compiled replay and
networking. The extra Metal, benchmark, MCP and policy checks passed.
Direct first fresh checkpoint took 3.477 s. The bad profile took 15.922 s
with 1445 drops out of 6090 and no differences over 73 + 46 paired ticks.
The test did not specify --max-seconds. Investigate initial observations
and the 3–5 s latency goal under loss separately.

Strict check_feature.py --ready passed chronos-doubles, fold, forensics,
glyph, nexus, oath, palimpsest, parallax, polaris, resonance and umbra.
Diff check and compliance passed. This refresh covers the shared Mac
suite only. Mac quick NOT RUN on the evidence commit. Run the full gate
on the final integration tree before main.
