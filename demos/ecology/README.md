# TerraWeave · Ecology

Build with Emscripten 6.0.13 on the selected build volume using
`bash demos/ecology/build.sh`. Serve the resulting `$BUILD_ROOT/demos` directory
over HTTP, with the correct MIME type for WebAssembly. Visit `ecology/?lang=ru`
or `ecology/?lang=en`. No project assets, network service or GPU are required.

The C++ example drives the shared EVOLVE planet ecology on an ECS World.
The field is a schematic view of up to 20 roots. With water on, advance
eight times to compare the founding plant and one of its offspring.
In Grass mode advance once more to see the founder's site released.
Try drought, then reset for a repeatable comparison.

With Chrome installed and Playwright on the Node module path, run
`node demos/ecology/check.cjs "$URL" "$FRAMES"` with the demo directory
URL (ending in a slash) and an existing output directory. The test records
first confirmed input on cold and repeat visits, checks lineage, changing
water supply, site release and reset, and captures desktop and mobile views.
