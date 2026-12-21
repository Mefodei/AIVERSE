# Workshop and TRANSMUTE · 5.1.0

## Delivery plan

The release target has moved to 5.1.0. Integrate the twelve Workshop changesets from cee45320b515dd0de3ffa27cdb9a57053e67d2a3 through 4554c13c3f9ed2cd961b90f34b9077ac1d4f5df4 on cf91e9fd11df87a76c8bb95a3aa0161ce8545f7b. Keep the existing 5.1.0 TRANSMUTE document operations and regional service changes. Preserve mechanics520 project IDs, test labels, demo URL and historical reports. Carry the eleven mechanic targets and the supporting tools-off and rating fixes together. The already published preview is a separate main snapshot.

Check both Studio property paths in one session, catalog generation, MCP registration, map persistence, native project and confirmed network transfer on the combined tree. Check every source path against the fork, including binary assets. Validate the preview and release metadata on the version branch. Leave main, deployment, tags and binary release to the separate release process.

## Combine the eleven Workshop mechanics with TRANSMUTE on 5.1.0 · 56da74705d54eff37fbed4198d33ddff9c4d48b1

Ported the complete Workshop delta across 487 source paths. Two TRANSMUTE export files were identical and docs/gameplay/transmute.md retained the more complete 5.1.0 record. Resolved 14 concurrent edits including apps/studio-native/StudioSession.cpp, its tests, both MCP registries, engine/compute/ComputeTwinCatalog.h and the roadmap. The 5.1.0 base was missing the protected worker and test during unconfirmed restore. Retained the 5.2.0 service, test and docs intact. Initial compute catalog check flagged the pre-existing unregistered SunShadowFit exemption, registered the existing per-view policy. Catalog check passed with 316 entries. All 19 manifest structure checks, site, libraries and skill catalogs passed. Next run the combined native and web suites and refresh test scopes before version integration.

## Verify the combined 5.1.0 Workshop and TRANSMUTE tree · c7ccb3887a6547e27e8bb8009b121e5e562db506

Tested b29b23e48ed7ba2df88ee125ac57f8df7eb96185. The [82-test Mac selection](../evidence/workshop-510-combined.json) and [log](../evidence/workshop-510-combined.log.txt) include studio_session, both MCP integrations, six TRANSMUTE cases, Workshop commands, persistence and recovery, compute checks and sun_shadow_cascade_settings. Both real Metal clients agreed on 89 + 46 ticks under loss of 1131/4620 packets. The 27-command recording matched the previous 160-tick digest. All 36 CPU scale cases passed. The [hosted checks](https://github.com/chromealex/AIVERSE/actions/runs/50685021904) passed Windows, Linux and software GLES.

Rebuilt demos/mechanics520/build.sh with Emscripten 6.0.13. The first headless Chrome launch stalled creating a page and was stopped. With a fresh temporary profile, demos/mechanics520/check.cjs passed all eleven RU/EN exhibits, direct links, mouse, touch, keyboard, reset and the missing WebGPU state. Local cold 99 ms, repeat 70 ms with zero Wasm transfer. The binary, main JS and notices match the published preview exactly, only the shell label and line endings changed. The 5.1.0 site metadata is staged for a future main integration. No production deployment here.

All 19 structural checks passed. Next enforce strict checks for the twelve mechanics and four supporting records. The separate lockstep, view clock and online service still have their own broader open checks. This selection is not the full merged main Mac quick gate.

## Restore pending acceptance records from the shared Workshop base · 551fb87b3c4bc144610e28bad84f3a4f5e48be92

Strict verification of e221206065bb197be1df599ba0cef36aa57b0769 reported the same 29 earlier deliveries for each of 16 features (464 errors). On the 5.1.0 base the feature registry still mapped unfinished checks to completed release history. Restored the 29 planned rows and mappings already present in cee45320b515dd0de3ffa27cdb9a57053e67d2a3 and 4554c13c3f9ed2cd961b90f34b9077ac1d4f5df4. Verified the same mapping in main. Existing roadmap records are unchanged. Site feed regenerated and checked, 321 entries and zero errors. Next repeat the combined suite on the new feed, then validate strict evidence on the resulting version tree.

## Verify the combined tree with the restored acceptance records · d7c196188040db2780eb8e53414931f9d56133e2

Repeated all 82 tests on d37a1d85f01ba3de456652ab894658a2db74daca. See docs/evidence/workshop-510-verified.json and docs/evidence/workshop-510-verified.log.txt. No executable sources changed since the first suite. Site check passed 321 entries. Registry analysis returned zero policy errors and no ownership conflicts after restoring the 29 planned records. The prior 82-case run and first strict failure remain in the branch record. Next check strict readiness for the selected 16 records and publish the verified tree as one 5.1.0 commit.
