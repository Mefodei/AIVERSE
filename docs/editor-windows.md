# AIVERSE editor windows

For new HTML Studio panels, follow the [Studio UI implementation guide](studio-ui-agent-guide.md) and the [shared design system](studio-design-system.md).

## Game preview in HTML Studio

1. Open the Game tab. To keep Scene visible alongside it, choose **Open in New Window** from the Game dock menu.
2. Choose a device in the Game panel. Use the **Landscape** or **Portrait** button to rotate it and **Safe area** to toggle the inset preview. The dimensions are logical screen points.
3. Choose **Project menu** to start from the project's menus. Click the viewport to give it input focus. The title bar contains the playback controls.

## ImGui windows removed in 5.0

The Dear ImGui editor (`aiverse_editor`, `apps/editor/*.cpp`, `apps/editor/windows/`) was removed in 5.0. Write
new editor windows as HTML Studio panels: generate one with `python3 tools/studio/new_panel.py`, then follow the
guides linked above. Expose editor operations to agents from `apps/editor/core/<Subsystem>Ops.cpp` (see
[MCP coverage](agents/mcp-coverage.md)). The former window IDs still open their Studio panels; the mapping is in
[the parity inventory](studio-html5-parity.md#window-inventory).
