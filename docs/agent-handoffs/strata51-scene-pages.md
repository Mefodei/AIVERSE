# STRATA scene mesh pages, 5.1.0

Branch codex/strata51-finish from b0723e838a0060c29691a10ad2c9c2a37d8172ea.
Implementation e68a9d555dd7a6f2f47631f6177114bf1f6a355e.

- engine/render/StrataModelAdapter.h, engine/render/StrataDiskPages.{h,cpp}
  provide single-source compact export and shared naming by all prepared vertex bytes.
- tools/strata/cook.cpp cooks compact and legacy archives side by side.
- engine/render/GeometrySceneData.cpp validates strata.streaming.vertexBudgetMB.
  engine/render/GeometryScene.cpp computes names before upload and opts into
  incremental mesh pages with original buffers retained for fallback.
- tests/render/strata_disk_pages.cpp checks validation, both archives, decoded
  root records and color invalidation. Updated docs/agents/strata.md, docs/strata.md,
  docs/devlog/systems.json and docs/features/strata-vertex-pages.json.

Mac Debug with STRATA and tests enabled. Built aiverse_strata_disk_pages_tests,
aiverse_strata_portable_tests, aiverse_strata_cook and the aiverse_runtime
GeometryScene.cpp object. CTest strata_disk_pages and strata_portable both
passed. Cooked a generated 512-triangle OBJ with vertexBudgetMB 4. Both
archives and hierarchy present. Repeated cook with --check reported CURRENT.
Manifest structural check and git diff --check passed.

Next integrate editor cook and inspect real Metal/Vulkan scenes under pressure.
No full renderer link, hardware run, performance claim, Mac quick or release
acceptance. Integrator should regenerate the combined site feed before main.
