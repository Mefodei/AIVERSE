# Studio key hints name Ctrl, Alt and Shift on Windows and Linux

Branch `fix/studio-shortcut-labels`, base `main` at e281cf2f4e. Code commit cd456250e0.

## Problem

Studio shows Mac key symbols on Windows and Linux: the welcome tour, the tips on the project splash, the play, pause
and step buttons, the frame and bookmark buttons of the scene toolbar, the agent panel, and two menu entries. The
shortcuts themselves work with Ctrl and Alt there. The main menus already use `menuShortcut()`.

## Change

`keyLabels()` in `keyboard.ts` keeps the text on macOS and names the keys elsewhere: "Step one tick (Ctrl+Alt+P)". The
visible hints go through it. Shortcut handling does not change.

## Evidence

Windows: a new test in `tests/keyboard.test.mjs`; type check and production build pass; all interface test groups pass
except one test in `test:dock`, which fails on `main` too because it builds a wrong path on Windows. In packaged
Studio the tour and the button hints show the Windows keys.

## Not run

macOS and Linux Studio, the Mac quick gate.

## Next step

Review; squash into main.
