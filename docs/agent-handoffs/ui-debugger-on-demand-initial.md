# The UI debugger no longer costs frame time until it is opened

Branch `fix/ui-debugger-on-demand`, code commit 36e6a1f2e4 on `main` 67f600ec70, then merged with `main` 08bcf4323d.

## Problem

Since the update to RmlUi 6.3 (f849173574) the game needs about 1 ms more per frame on a Lenovo TB-X306X. A CPU
profile shows `Rml::Context::Update` at 2.58 ms per frame, 0.68 ms before the update. `UiLayer::init` created the
RmlUi debugger at every start. Its windows are hidden but still updated every frame, and the data models panel, new in
6.3, holds an element for every bound value: 1753 elements in a skirmish.

## Change

The debugger is created in the first `UiLayer::toggleDebugger()` call (F8) and shut down only if it was created.

## Evidence

Skirmish APKs of 67f600ec70 and 36e6a1f2e4, map 0, spectator mode.

Lenovo TB-X306X (PowerVR GE8320), second launch, mean over twelve 5 s windows, from about 5 s to 65 s: CPU time 17.37,
17.42, 17.40 ms before, 16.32, 16.43 ms after; frame time 17.78, 17.84, 17.83 ms before, 16.99, 17.08 ms after. Four
rounds were planned; the last ones could not be installed, so there are three runs before and two after.

Galaxy S7 (Mali-T880 MP12), three rounds: 16.74 ms per frame in both, the 60 fps limit.

`ui_viewport` checks that the context has no debugger documents before the first toggle. On Windows MSVC it fails
without the fix and passes with it. It passes on Linux gcc and clang. These runs are from before the merge with `main`
08bcf4323d, which does not change `engine/ui/UiLayer.cpp`.

## Limits

The debugger's log window does not show messages from before the first F8. Once opened, its documents stay until the
next start.

## Not run

macOS, the Mac quick gate, iOS, Web, the full CTest.

## Next step

Review; squash into main.
