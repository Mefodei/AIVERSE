# Effects camera input in Studio 5.0

2026-12-18. Initial review. The focused camera control resolves keys in
React and native FX windows dispatch device movement to camera setters.
Use one InputFlow owner per preview, keep the existing programmatic
controls, and verify cancel, isolation, remapping, zoom and orbit before
acceptance. Keep the existing native surface and rendering path.


## Studio Effects camera, 2026-12-18

Implementation `52875697045d34f865db2f1e8675e26561023e35` routes camera samples in
`apps/studio-native/StudioHost.cpp` to isolated InputFlow owners in
`apps/studio-native/StudioPreviewInput.h`. The GTK, Cocoa and Windows hosts
forward pointer samples. The focused Reset camera button in
`apps/studio-web/src/panels/EffectPlayback.tsx` forwards key codes.

Mac preview input CTest passed 1/1. Linux GCC preview input tests passed,
including cancellation and remapping. The first XTest helper failed to
compile due to a button variable scope error. The second returned a reserved
error field to MCP. After correcting both test harness issues, GTK under Xvfb
reported yaw 0.6 to 0.3 and pitch 0.42 to 0.56 on drag, then distance 10 to
8.1 on wheel. Reset, keyboard orbit and zoom, Tab focus loss and identical
file contents passed. See `docs/evidence/studio-effects-input-52875697.json`
and `docs/evidence/studio-web-52875697.json` for the focused run and web
checks. Next verify native Windows interaction and complete the remaining
Studio parity checks before retiring the legacy editor.
