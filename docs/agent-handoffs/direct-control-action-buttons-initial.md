# Handoff: direct-control-action-buttons (initial)

Branch `claude/project-thread-qpkj4e` (PR #628), code commit `569c558a3e7912bdf33e343996bbad9781206f80`.

## What it is

Touch buttons of `game.json` `directControl` (`topDown`) could only cast hero abilities or switch weapons. A game whose
actions a native module implements (`moduleActions`) had keys but no touch buttons. Now:

- `buttons[].action`: a project InputFlow action. Tap / press sends the module commands `moduleActions` bind to it
  (the same commands as its key); `"TopDownFire"` with `"mode": "hold"` holds fire while the finger stays (run).
- `icon` (content image drawn inside), `color` (inner disc), `id` (default: the action), `shown` (false: hidden).
- `view.control_button(id, shown)` (view scripts): contextual buttons; hidden ones are not drawn and take no touches,
  hiding a held one releases it.

## Paths

`engine/view/game/DirectControls.{h,cpp}` (config, setShown / shown / actionHeld, icon batches),
`engine/view/game/GameViewScript.{h,cpp}` (`view.control_button`, `takeControlButtons`),
`apps/client/ClientDirectControl.cpp` (action button events, held fire), `apps/client/GameClient.cpp` (applies the
requests), docs `docs/direct-control.md` "Action buttons", `docs/scripting.md`, skill `aiverse-special-modes`.

## Tests (real runs)

- Linux client build of this tree (`AiverseGame`) with the Taiga demo and `AIVERSE_TOUCH_CONTROLS=1`: run button drawn
  with its icon, contextual buttons hidden until shown; HUD driven by clicks, no Lua errors
  (`docs/evidence/direct-control-action-buttons-2026-12-17.log.txt`).
- `direct_control_action_buttons_show_hide_and_hold` (tests/tests_direct_control.inc) and
  `view_control_button_requests` (tests/tests_script_commands.cpp): authored, NOT RUN locally.

## Exemptions

GPU-TWIN: exempt (UI event plumbing). SIMD: exempt (no hot loop).

## Next

Run `aiverse_tests` in CI and the merged-tree Mac quick gate before main.
