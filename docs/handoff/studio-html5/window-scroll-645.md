# Studio document overflow

Source eeff66fedc, apps/studio-web/src/styles.css and
apps/studio-web/tests/windowScroll.mjs. A fixed inset shell keeps positioned
content inside the window. Dock containers keep their own overflow settings.
No bridge, physical input or renderer changes.

On the previous code a 240 px positioned child produced a 1140 px document
at 1440 by 900. With the new CSS, Chromium matched the requested size at
1440 by 900, 960 by 620 and 600 by 400, then again at the largest size.
The Project body still scrolled. WKWebView hosting the built web demo also
stayed at zero document offset with the status bar at the window bottom.
See docs/evidence/studio-scroll-645.json for the run on eeff66fedc.
Check the native Road Circuit workspace separately before release.

## Plugin host correction b00db0b45c

The native Road Circuit reproduction identified a hidden bootstrap iframe
appended to body by pluginHost.ts. PluginWindowPanel.css forced it to
display as a 240 px block. This exactly accounted for the extra height.
The first shell correction alone still left that frame participating in
layout. Both plugin frame selectors now exclude hidden frames. The Studio
shell stays in flow at 100vh with a relative positioning context so root
height is preserved. No plugin runtime changes.

The new windowScroll.mjs check failed on eeff66fedc with a hidden frame
measuring 240 px. On b00db0b45c it measured zero under body and in the
slot. The visible slot frame measured 48 px and the normal visible frame
retained its 240 px minimum. The existing document and inner scrolling
checks passed again. See docs/evidence/studio-scroll-plugin-645.json.

## Road Circuit, Mac native host

The native WKWebView at 1440 by 900 showed a hidden block iframe 240 px
tall at y=900 before the plugin CSS change. The document scrolled to 120.
With the final code the frame is hidden with display none, the root and
document both measure 900 and the window stays at y=0. The Project panel
moved by 42 px of an available 84 px. The plugin activated and the migration
preview, conflict, confirmation and second plan passed. See the baseline
and final logs in docs/evidence/studio-native-{scroll-baseline,window}-645.log.txt.
One intermediate activation timed out. Native Windows and Linux window checks
remain outstanding.

On 336d4b37e8, native Mac Road Circuit at 1440 by 900 passed two signed host checks. The hidden plugin frame had zero height. The document stayed at (0,0), the bar bottom stayed at 900 and Project moved 42 of 84 pixels. Linux ARM64 on f37fff2d97 at 1280 by 800 passed with 42 of 295 pixels and zero document scroll. Windows is pending. The --rules test now checks the same boundaries before migration.

docs/evidence/studio-release-checks-336d.json records the independent check on clean main. D is an empty build folder, DEPS is the compatible Studio Web dependency tree, PW the Chromium executable and C the Mac CMake cache. The first isolated export lacked type-blocks.json and the second lacked native handler sources. The final git archive includes both, the shared branding mark and Studio Web. All 552 web tests passed without skips. The mobile sky browser test was skipped in this combined script and passed separately with the freshly built demo.
