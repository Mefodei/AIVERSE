# STRATA compact pages under pressure

Branch codex/strata51-finish. Code and capture 8fd15cdd2f54632f6df2c54416e75698038c148e.
Changed tests/render/strata_metal_mesh_pages.mm, docs/agents/strata.md,
docs/devlog/systems.json, docs/features/strata-vertex-pages.json and the frame
docs/evidence/strata51-studio-vertex-pages.png.

Mac Debug. With MTL_DEBUG_LAYER=1 the Metal RHI drew 64 offscreen 32 by 32
frames alternating a root quad and two compact child pages. All 64 RGBA
images matched byte for byte. Every frame covered exactly the expected
16 by 16 square. There were 62 page evictions, no failed transfers or disk
failures. The vertex and index arenas held 600 and 48 bytes respectively.
This synchronous pressure check waits for each frame and measures no FPS.
See docs/evidence/strata51-metal-studio-8fd15cdd.json for this checkout's
three CTests and headless MCP round trip. The integrated run reported by
the integrator at 149186e830c3ea6d83a35096f6735d863fed5071 also passed
strata_editor and strata_cook_mcp. A second registry audit and standalone
MCP test used the shared binary after verifying its build source at
439112843e. GeometryOps.cpp, StaticGeometryPanel.tsx and the MCP fixture
matched the branch. Registration matched tools/list and mcp_registry.

The Studio production build passed in stage 4. In isolated jsdom the real
StaticGeometryPanel and bridge received simulated host responses, showed a
custom 24 MiB value, submitted 16 and 0, preserved modes and hid unavailable
controls. The PNG is a separate headless Chrome render of that panel in the
shared StudioPanel using the actual geometry_instances_list result after
saving and reopening a three-instance fixture via MCP. It is not a native
host screenshot. No local paths appear in the frame.

Remaining work includes running the installed Studio host, measuring real
scene latency and memory pressure, and drawing on a supported Vulkan host.
The macOS build has AIVERSE_VULKAN off and the local MoltenVK library is
arm64-only while this build is x86_64. The Vulkan test uses a recording
device. Complete Mac quick and publication on the integrated revision.
