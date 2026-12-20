# STRATA scene export and Metal verification

Owner STRATA, branch codex/strata51-finish. Implementation
1c5ce385abd70ccc6111d645c3656b2bbfc6ae2b follows e68a9d555dd7a6f2f47631f6177114bf1f6a355e
and its separate handoff. Compared with main cee45320b5. Three-way inspection
shows CMakeLists.txt and docs/devlog/systems.json changed on both branches,
without conflict markers. No merge or main change.

- apps/editor/core/GeometryOps.cpp extends geometry_strata_set with a separate
  per-model vertex budget edit. geometry_instances_list exposes capability and
  budget. The editor cooks compact pages for eligible sources, protects temporary
  and final paths against symlinks, and keeps the existing index archive.
- apps/studio-web/src/panels/StaticGeometryPanel.tsx uses the document-scoped bridge.
- CMakeLists.txt and tests/render/strata_metal_mesh_pages.mm add an opt-in
  offscreen Metal byte comparison. tests/strata_editor_test.cpp and
  tests/strata_cook_mcp.py extend save and read-back coverage.
- docs/strata.md, docs/agents/strata.md, docs/devlog/systems.json,
  docs/features/strata-vertex-pages.json and skills/visuals/aiverse-strata/SKILL.md
  document scope, limits and usage.

Mac Debug, AIVERSE_STRATA_METAL_GPU_TESTS=ON. MTL_DEBUG_LAYER=1 ctest -R
'^strata_(metal_mesh_pages|portable|disk_pages)$' passed all three. Metal root
blit readback matched the decoded compact vertex and index bytes exactly.
The editor operation and editor test translation units compiled. Python MCP
fixture parsed. npm run build passed including tsc in isolated staging after
adding the missing shared type-blocks.json and branding mark. Existing bundle
size warning remains. Skills catalog and structural manifest checks passed.
Strict readiness remains open. Next run the rebuilt MCP registry and editor
fixtures, inspect the installed Studio panel, test actual geometry rendering
and memory pressure on Metal and Vulkan, run Mac quick, regenerate combined
site feed and record publication evidence. Full host and MCP builds were
outside the focused build scope. No FPS, total GPU memory or image parity claim.
