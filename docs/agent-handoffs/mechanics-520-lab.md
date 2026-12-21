# AIVERSE 5.2.0 · interactive mechanics lab

Start from 3a6fcad1607661c1fc0476952de7a6cc9f80df3a. Gameplay Q3, Q4, F3 and A4. Each group supplies native C++ exhibits. One host owns Simulation, input, accessible presentation, WebGPU and tests. The browser only supplies the shell and activated widgets. Test in Fixed and Float on Mac, build WASM, run the browser checks and review actual frames. Keep the 11 mechanics in progress. No publication from a feature tree.

## Define the shared AIVERSE exhibit interface for 5.2.0 · 9a3a70acb39d269315dfa81b15b250ff42f1c576

Updated docs/gameplay/mechanics-5.2.md and eleven docs/features manifests. demos/mechanics520/Lab.h passed a Mac arm64 C++20 standalone header check. Next implement InputFlow, Simulation and the WebGPU surface.

## Run eleven interactive ECS mechanics in one AIVERSE WebGPU application · 269acaff98c4a8ff5e0d250937c4ca58ce60f9a4

Integrated C++ scenes and stage histories from feature/aiv520_time_lab 54efff8e63516d4038d659a5f3454a8690fcff42, feature/aiv520_physics_lab c82e58be1a74a5062dcfd0bce7c5acd223f6fc40 and feature/aiv520_rules_lab b1bc3142253afc063ce2686566f8ddff858c1d06. All eleven C++ scene sources match those branches after line-ending normalization. Preserved previous evidence in each manifest. Reused the existing demos/transmute/shader_pack.py from main unchanged.

CMakeLists.txt, demos/mechanics520, tests/libraries/mechanics520_lab_tests.cpp, docs/gameplay/mechanics-5.2.md, docs/features and group handoffs. Mac Debug CTest mechanics520_lab passed in deterministic and float modes, covering 11 exhibits × four InputFlow channels with command audit, reset and navigation. The preliminary build passed RU/EN and action checks in Chrome. The first rules snapshots lacked command access declarations, fixed before native integration. Final build passed the portable asset scan and both WGSL modules passed Naga and engine pair validation. Re-run the clean checkout with all direct links, inspect actual captures and record the results before delivery.

## Browser check failed · b7bcaae324ffdf4e4c9fadc3d0cbbd77086ecae0

In the clean build both native modes and both shader checks passed. The RU browser check timed out at OATH reset. In demos/mechanics520/viewer.js the old PALIMPSEST result remained present until the new simulation's first frame. The test read that result as the initial value for OATH. Clear stale results synchronously on navigation and wait for the first new value. The unaccepted report is kept in the external build logs. Recheck all scene transitions and deep links after correction.

Next also run delayed TickBatch and duplicate delivery on each action in the native Fixed lab with both snapshot strategies. Compare the result after correction and over the following 150 ticks against an on-time host.

## Clear stale scene results and exercise delayed commands in every exhibit · 9e6834e0dfd9d09cf3586d639cc1bb4a9230100b

demos/mechanics520/viewer.js clears the old output in describe before accepting the next frame. The failed PALIMPSEST to OATH transition and eleven direct links passed on Chrome with the updated bridge. demos/mechanics520/check.cjs now allows bridge debris and the courier to settle for capture.

CMakeLists.txt, demos/mechanics520/Runtime.h, docs/gameplay/mechanics-5.2.md and tests/libraries/mechanics520_lab_tests.cpp add a loopback check. Fixed completed 44 combinations of eleven scenes, two actual InputFlow actions and two rollback storage strategies. Prediction initially disagreed, then one correction replayed two ticks. The duplicate caused no further rollback. Localized status matched the on-time host and English status stayed aligned over 150 more ticks. Float runs the offline tests only. No claim of full-world equality, real WAN or production multiplayer support. Next record the clean checkout, inspect the frames and update the manifests.

## Verify the AIVERSE lab in Chrome and record thirteen WebGPU frames · 9a7a713779c1df35e21c91d08532c743b065e7d9

Tested 549bb54659831298a2d978676e952c4b191ba451. See docs/evidence/mechanics-520-lab.json and its log for the exact commands and portable file digests, and [the gallery](../evidence/mechanics-520-lab/README.md) for all eleven desktop and two narrow frames. Built with bash demos/mechanics520/build.sh and the pinned SDK. Verified the 1,740,019-byte WebAssembly file and the matching shell on loopback. Chrome desktop cold and repeat observations were 100 ms and 64 ms with zero repeat WASM transfer. These are local observations. Narrow touch mode was emulated at 390 × 844. Physical devices, production hosting and cross-platform performance are unverified.

Mac Debug CTest mechanics520_lab passed in Fixed and Float. Both WGSL shader modules validated. Chrome used WebGPU with no WebGL requests, checked both actions and reset across the eleven exhibits, all direct links, RU and EN, touch, mouse, keyboard and unsupported-device handling. Reviewed all 13 browser captures and scanned them for private strings and metadata. No binaries from the web build are tracked. The older host matrix remains linked as historical evidence. Only the current source report is used for freshness checks.

Next deliver a single development checkpoint to 5.2.0. Keep all eleven mechanics open. Remaining acceptance includes real game consumers, authoring, Studio and MCP, persistence, platform coverage, the merged-tree Mac quick gate and publication from main.
