# Handoff: animation-notifies-lua (initial)

Branch `claude/project-thread-qpkj4e` (PR #628), code commit `46a8fadaaf5553ce96bbbda8e105ec8cb782bb6e`.

## What it is

Graph clip notifies (`"notifies"` on `kind:"clip"`) existed but never left `AnimationGraphInstance`. View scripts can
now read them: `view.animation_notifies(entity)` returns `{{node, name}, ...}` crossed since the previous call and
clears the list. Use: footsteps and other sound / VFX cues timed by the animation.

## Architecture / API

- `EntityAnimationEntry::notifies` (`engine/view/game/EntityFx.h`), at most `kNotifyKeep` = 64 (oldest dropped).
- `GameAnimate.cpp`: after `st.graph.update(dt)` the graph's notifies are appended when the entity has an entry
  (an entry exists once a view script called `view.animation` / `animation_use` for it).
- `GameAnimationLua.inc`: `vAnimationNotifies`, registered in `GameViewScript.cpp`.
- Not covered: graphs drawn through the generic View pose path (only plain bind/clip single-state graphs) do not
  report notifies.
- A `blend` with `sync` fires the notifies of all children whatever the weight; scripts filter by `node`.

## Tests (real runs)

- Linux client build of this tree compiled (`AiverseGame`), Taiga demo run: 233 footstep sound starts from paw
  notifies (`docs/evidence/animation-notifies-lua-2026-12-16.log.txt`).
- `animation_notifies_lua_drain` (tests/animation/view.inc, part of `aiverse_tests`): authored, NOT RUN locally.

## Risks / next

- Run `aiverse_tests` (CI Linux jobs) and the merged-tree Mac quick gate before main.
