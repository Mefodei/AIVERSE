# Five 5.1.0 web demos drawn by the engine in 3D

- User rule 2026-12-23: a demo is a 3D scene and the engine draws it. No page-side WebGL or Canvas viewer, no flat scheme.
- Paths: `demos/shared` (stage, solids, page, build, check runner), `demos/{grown-trees,ecology,sprite-grid,transmute,mechanics520}`,
  `tests/libraries/mechanics520_lab_tests.cpp`, `engine/render/TerraWeaveGrownTreeModel.h` (builds without threads on the web).
- Removed: page viewers `viewer.js`, `page.html`, `template.html`, `shader_pack.py`, the ImGui canvas hosts of the Workshop and TRANSMUTE.
- The rules of all five demos are unchanged. `render::Renderer3D` draws through WebGL 2, input goes through InputFlow.
- Found by the page check: Space, Enter and arrows on page buttons never reached the button, because the engine handled the key first.
  `demos/shared/stage.js` now lets a focused control keep its keys.
- Results: see the evidence named in `docs/features/engine-3d-demos.json`. Cold start there is measured in Chromium with a
  software GPU on a 4-core machine. Real GPUs, Safari and phones are not measured.
- Other pages that still draw by themselves: `arbor-bark`, `arbor-shoot`, `engine-splash`, `geometry-clipmap`, `macro-sand-grass`,
  `physical-sky-night`, `subsurface-leaf`. They are not part of this change.
- Next: publish with `python3 tools/site/build.py publish --demo-root "$DEMO_ROOT"`, then the 5.1.0 release.
