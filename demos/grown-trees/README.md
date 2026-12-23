# TerraWeave · Grown trees

The page grows a tree with the engine's own code (`engine/world/TerraWeaveArborGrowth*.h`, `TerraWeaveSprigAtlas.h`) compiled to
WebAssembly, in a worker, and draws it with a small WebGL2 viewer. No assets, network service or engine renderer are needed.
Guide: `docs/terrain/terra-plants.md`.

`bash demos/grown-trees/build.sh` (Emscripten 6.0.13, `OUT` selects the working folder) puts `Tree.cpp`, `page.html`, `viewer.js`
and the licences into one self-contained `index.html`. That file is checked in: the site publishes it by its digest in
`site/manifest.json`. Rebuild it and update the digest after any change here or in the headers above.

Serve the folder and run `node demos/grown-trees/check.cjs URL FRAMES` with Playwright on the Node module path.
