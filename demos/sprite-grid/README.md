# AX–07 sprite deformation

With the pinned Emscripten SDK active, set BUILD_ROOT on the build volume.
Run from the repository root with Playwright available to Node and Chrome installed.

```sh
bash demos/sprite-grid/build.sh
node demos/sprite-grid/check.cjs "$BUILD_ROOT/web" "$BUILD_ROOT/frames"
mkdir -p "$DEMO_ROOT/sprite-grid"
cp "$BUILD_ROOT/web/index.html" "$DEMO_ROOT/sprite-grid/"
```

Serve the directory over HTTP. Add ?lang=ru for Russian. The single HTML
page embeds the engine recipe, InputFlow, licenses and WebAssembly. WebGL 2
draws an original plate texture with the emitted triangle stream. Click
above or below the centre to push inward. Each click adds a point. Strength
and radius apply to all points. The demo has no gameplay simulation,
replication, collision or persistent state. Sliders are ordinary HTML widgets.
The check uses a cold and a cached visit, two viewport sizes, mouse, touch
emulation and keyboard. Stage with the other demos via --demo-root on the
first site build and publish. Never commit generated binaries.
