# Studio 5.0 Scene labels

Stage fa0d6bfd7c29994a0208c7fc00cb989475daabbc on codex/50-world-processes-planet-perf, based on 1747cd4b49.
The roadmap owner keeps studio-only-editor in progress. This closes only the native gizmo label defect.

An extension can return a label from editor/extensions.lua.

```lua
function scene_gizmos(ctx)
    return {{kind="label",x=1,y=0.5,z=3,text="Скала • Café 42"}}
end
```

StudioHost.cpp admits the label within the existing 256-shape and 4096-byte Lua conversion budgets.
StudioScene.h and StudioScene.cpp route extension and World Processes labels through setOverlayShapes.
StudioCaptionFont.h limits each submitted label to 64 Unicode code points with RmlUi.
Combining marks count separately. Rendering depends on glyphs in the packaged UI font.
An absent font retains the bitmap fallback, one replacement per non-ASCII code point.
The existing erosion caption path and the new overlay path share a render-thread font and glyph cache.
Only gizmo text receives the cap. A text change invalidates the idle frame signature.

No changes to project data, ECS, input handling, plugin ABI or public scripting interfaces.
GPU-TWIN: exempt — native editor display and existing glyph layout only.
SIMD: exempt — bounded UI labels use the existing text iterator and rasterizer.

## Verification

- Compiled StudioHost.cpp, StudioScene.cpp and tests/StudioMetalLightingTests.mm with candidate headers on Mac arm64.
- For real Metal readback the isolated executable used matching 78c8b66094 SDK headers, build flags and static
  dependencies with the modified Scene and test sources. The original Scene, Host, caption, Lua,
  World Processes gizmo, Metal test sources and UI font are identical between that base and 1747cd4b49.
  No ABI 3 object was linked to the earlier libraries. This is native Scene coverage, not a packaged Studio run.
- The focused test in apps/studio-native/tests/StudioSceneLabelsTests.h uses a real Lua panel and World Processes
  makeLabel. The fixture extracts Lua kind/text and supplies the shape directly to Scene. It does not drive
  StudioHost polling or the web panel. In two 640×360 captures, changing Скала to Почва changed 599 magenta
  pixels while 538 cyan World Processes pixels remained. Clean export had zero pixels matching either label.
  Checked distinct masks and the final character at position 64 with 1, 2, 3 and 4 byte UTF-8.
  Idle redraw skipped unchanged text and drew the renamed label immediately.
- The first recorded frame included cold Metal pipeline creation. The log reports 30 ms in the overlay pass,
  with two labels and other editor overlays together. No steady-state performance claim or stress result.
- Report docs/evidence/studio-scene-utf8-labels-1217.json. Frames in docs/evidence/studio-scene-utf8-{labels,renamed,clean}.png.
  Early scratch compilation needed the matching native Studio include directory. It passed after restoring that include.

## Integration

Build aiverse_studio_metal_lighting_tests and run CTest studio_scene_utf8_labels
in a reconfigured Mac Studio test tree. Its additional argument is the engine assets directory.
The original studio_metal_lighting invocation is unchanged. Windows, packaged Studio, full merged-tree Mac and
new ABI integrated runtime remain for the integration owner. No web demo for a native editor overlay.
Regenerate the shared devlog feed with the remaining Studio stages on integration.

The independent Python 3.12 site feed and check passed for 314 entries using a scratch copy of live data.
Initial site checks required Python 3.12 and caught a disallowed internal link. The entry now links to
docs/studio-scene-labels.md. The shared feed intentionally remains for the integrator.

Verification follow-up c98f45f59a6f1090b847c968c8c11a2c50a7b645 added the missing
docs/agents/feature-policy.json entry for this stage. The first strict gate at fe9cbede9a
reported unknown dependencies and missing roadmap mapping. The repeated check
`python3.12 tools/agents/check_feature.py docs/features/studio-scene-utf8-labels.json --ready`
passed with one manifest and zero errors. This mapping to studio/studio-only-editor
does not mark the remaining Studio migration complete. Run the new CTest on the final ABI 3 build.
