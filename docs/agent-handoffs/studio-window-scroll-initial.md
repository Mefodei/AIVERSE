# Studio window scrolling

On 498dd6762e the small standalone window expanded to 650 by 480 at
600 by 400 in both Chromium and WKWebView. The browser demo did not
reproduce the native Road Circuit overflow at 1440 by 900.
Keep the window chrome stationary and scroll long content inside docks.
Verify a tall positioned descendant and the status bar after resizing.
The change is confined to the Studio shell and its regression test.

Chromium before the fix showed a 1440 by 1140 document in a 1440 by 900
window with an absolutely positioned overflow probe. After the fix the
document matched the window at 1440 by 900, 960 by 620 and 600 by 400.
Run tests/windowScroll.mjs after building apps/studio-web. WKWebView
verified the same sizes with the built browser demo. The status bar
stayed at the lower edge and the inner panel scrolled by 50 pixels at
both smaller sizes. No native game content or Metal surface was tested.

## Linux native follow-up

bbf8021c765b58852866a619be6e287d30e7d506 contains the ARM64 WebKitGTK
Road Circuit check on 0c24bffef2. See docs/evidence/studio-gtk-window-645.json
and its companion log. In the 1280 by 800 window, document, body, root,
shell and status bar bottom were all 800. The page stayed at y=0 after
the scroll attempt. Project scrolled to 42 with 295 pixels available.
The hidden plugin frame took zero height after activation. All three
paths tracked by docs/features/studio-window-scroll.json match the
integration checkout at d06f4b8a2f. Windows interaction still needs a run.
