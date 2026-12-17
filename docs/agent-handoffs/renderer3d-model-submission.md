# E7 model submission ownership

The render/renderer3d-split roadmap remains in progress for 5.0.0. Base 1a28b0babf96cd2bbbbb8b1bae7525db6de5bfbd on codex/50-world-processes-planet-perf. The previous renderer worktree was inactive. Source scope is Renderer3DModels.cpp and Renderer3DSubmission.cpp plus the existing tests/render/selection_window_metal.cpp and docs/features/renderer3d-selection-pass.json.

Move the selected primitive and encoded submission diagnostics to the owner of the view queue reset. Move persistent GPU scene staging, static material and eligibility lookup, page memo and indirect layout lifetime beside their invalidation. Retain the renderer as GPU and frame owner. Preserve draw order, material validation, cache bounds, fences, shader and public types. GPU-TWIN: exempt — command metadata, diagnostic reads and sparse resource bookkeeping for existing GPU passes. SIMD: exempt — the same scalar identity and lifetime operations. No new algorithm or changed simulation data.

Require current object compilation in both renderer consumers, a matched Metal control for the offscreen and skinned captures, persistent scene tracking, real encoded primitive checks, the sun VSM and additive tests, and current ownership gates. Additional backends and the integrated Mac quick remain separate. No publication.

## Mac focused CTest

6a520b4119eec28953b9918805b1e47bc93d623b moved 12 methods and the mask snapshot helper. The new window test checks a fresh queue at each view, staged vs encoded identity and index ranges, and opt-in persistent GPU scene count. 415ba09d999a0ea93a987c744f9183e1d5e7ee09 records docs/evidence/renderer3d-submission-ctest.json and its paired log. The four relinked Metal executables and four policy or layout cases passed in isolated CTest, with zero skips. Sun VSM took 171.89 seconds with its original 180 second limit.

A supplementary audit reported the missing catalog row for the new host bookkeeping comment. Record render.model_submission in engine/compute/ComputeTwinCatalog.h and docs/agents/ecs.md. The reason is optional command diagnostics and sparse per-owner cache management on the submitting thread. No compute path or numerical algorithm changed. Next check the catalog, compare matched captures and recheck the linked recording tests.

## Focused acceptance

Commit 206f124b7f547ba883588f4ca797a90c259486df added the catalog row and its reason, leaving both extracted renderer sources and the test untouched. Commit 87cc8ed91567d45a2977c5d905377fbc452ab39a records docs/evidence/renderer3d-submission-mac.json and sibling log, and updates the manifest. Structural and strict readiness passed for renderer3d-selection-pass.

Replay the two JSON argv in order with the matching 1a28b0babf Mac Debug x86_64 build as B, isolated output S and temporary files on the build volume. The first run compiled Renderer3DModels.cpp and Renderer3DSubmission.cpp using runtime and recording flags, compiled the changed window test, linked five executables locally and ran eight CTest cases. The second report checks the actual binary hashes against the first, tests the updated catalog directly and links the current renderer into the deferred and deformed-caster fixtures. The 12 moved method bodies, helper and remaining model source match the baseline after expanding two calls to the existing transparent bit check and ignoring whitespace. No new public header, class layout, shader, draw order or cache policy.

Matched pre-change and candidate captures verified 1622016 offscreen color/depth bytes, four window images and 4915200 velocity bytes. Persistent GPU scene enabled gave the same images and velocity. Both paths observed 28819 moving skinned pixels. The two shadow batch cases, material policy, parent and upgrade fixtures passed 24, 8, 7, 128 and 6 checks respectively. Deferred loading, deformed caster, native catalog lookup, compute catalog (249), layers and genre passed. The ECS check still found 69 known hits and no new ones.

## Remaining integration

Rebuild dependents of ComputeTwinCatalog.h, both renderer compilation paths and linked executables in the integrated build. Recheck historical manifest freshness and run the merged Mac quick. The cache for this stage contains pre-change libraries. No post-catalog full rebuild, arm64 graphics, Vulkan, GLES, web, mobile, CI or site publication occurred here.

The scheduler and ten shared passes remain in place. Model pipeline selection, visibility and LOD selection, batch planning, GPU command encoding and MACRO/STRATA material bindings still share Renderer3DModels.cpp. Keep queue ordering and backend ownership intact if separating these concerns. Device resources, asset revision caches and fence retirement are renderer responsibilities. The view and command snapshots are per-view observations with no authoritative scene objects. This work does not close the general E7 roadmap or establish cross-backend visual equivalence.
