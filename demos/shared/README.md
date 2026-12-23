# Shared part of the small web demos

Every demo here is a 3D scene drawn by the engine's `Renderer3D`. The page holds buttons and text only.

| File | What it gives |
|---|---|
| `Stage.h` | renderer, sun and sky, PRISMA, orbit camera and taps on InputFlow, open ground or meadow, `run()` for the browser and for scripted native frames |
| `Shapes.h` | a frame as a list of solids in metres, without a device, so tests read the same picture |
| `ShapeView.h` | draws that list, and the paved place under the scene |
| `stage.css`, `stage.js` | panel, buttons, sliders, two languages |
| `build.sh DEMO EMSCRIPTEN_BUILD OUT` | links `demos/DEMO/*.cpp` with the engine libraries of the web client and writes the page |
| `check.cjs` | opens the page in Chromium: cold, repeat and phone visits |

A weak GPU gets a cheaper picture after a few slow frames: lower shadows, no PRISMA, less grass. It does not go back.

## Build and check

Activate the Emscripten version of `platform/web/emscripten-version.txt`, configure the web build of the engine once and
build `aiverse_client` in it. Then:

```sh
bash demos/transmute/build.sh "$WEB_BUILD" "$DEMO_ROOT/transmute"
python3 -m http.server 8520 --bind 127.0.0.1 --directory "$DEMO_ROOT" &
node demos/transmute/check.cjs http://127.0.0.1:8520/transmute/ "$FRAMES"
```

Playwright must be on the Node module path. A software GPU works and takes minutes. A third argument, such as `cold,mobile`,
selects visits.

## Publish

Put the SHA-256 of every built file into `webDemos` of `site/manifest.json`, land the change, then run
`python3 tools/site/build.py publish --demo-root "$DEMO_ROOT"`. Built files stay outside Git.
