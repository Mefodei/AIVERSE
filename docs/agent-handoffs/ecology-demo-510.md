Plan 92a12ae1dfccc499016e539c40c666ab0d642df1 updates docs/devlog/systems.json,
the three TerraWeave publishing notes and docs/terrain/AGENT_HANDOFF.md.
Diff and path checks passed. Next exercise the real ECS in WebAssembly.

79a2bcda2a21c320e4da7a42d262c1fb545c6d38 adds demos/ecology and pins
its four files in site/manifest.json. Native clang++ sampled both modes
after adding the required CubeSphere object and initializing the field
before reading its first record. Emscripten 6.0.13 produced 163535 bytes
of WASM. The site portability check passed on all four files.

Chrome 159.0.8154.113 with 80 ms latency and 20 Mbps took 594 ms cold
and 416 ms repeat to confirm tick 28 from a button click. A 390×844
touch viewport took 465 ms. Single runs on a local server. The first
visit transferred 182744 bytes including HTTP overhead and a missing
favicon request. Repeat HTML, JS and WASM were revalidated.
The Playwright check passed wet/dry, parentage, changed trait, grass
site release, rewatering, mouse, keyboard, touch and reset. No deploy.
Next attach tested captures and bilingual copy.

627e3827717ec4b48ba4e2a1b06fea32d1754c06 contains the two TerraWeave
entries for 2026-12-22 in docs/devlog/entries, their nine images in
docs/devlog/media, the regenerated feed and a line-ending guard for
index.html. The planning note is maintained here so the older terrain
handoff remains unchanged from 3570cfa870. The initial site check detected
the missing feed update. After feed generation, check, build with the
verified ecology directory and check --site passed (327 entries, 0 errors).
Chrome against the output of the site build passed the same checks at
427 ms cold, 411 ms repeat and 432 ms touch. These are individual samples.

The isolated Studio React panel captures replay the real responses from
the test fixtures using a component harness. No claim of testing a live
WebView session in these frames. The native demo field was advanced by
four 24-tick actions. Its read-only Studio snapshot requires initialized
planet deadwood. A first local harness failed to compile due to name
ambiguity, then stopped with uninitialized deadwood. Calling
initializePlanetDeadwood before sampleStudioPlanetForest produced the
active tick 100 sample with three plants. The reader shows mature ages
57 for key 1 and 52 and 61 for two children with parent key 1.

The photo fixture was an original transparent poppy drawing. Reusing the
test project from tests/terraweave_photo_mcp.py, aiversemcp preview and
import used alpha, 120 cm, 7 degrees, 34% bloom and 512 px limit.
Studio controls reproduced those exact parameters including preview
revision. The imported texture is 212×506 and the LOD counts are
358 / 84 / 20. The saved map contains 13 plants. Studio on macOS captured
the field using the Metal wind shot runner, with the same camera for
calm and wind. Frames contain no project paths or private photos.

No push or deployment. Local site hashes and images are ready for
integration. Regenerate the shared feed once and repeat affected
evidence against that tree. The feature gate flags the generated
docs/devlog/live/site.json in all three manifests.

d88b15871218ed09b12a34dfd09715373023683f links the three local
publishing checks. The strict gate reported nine stale reports from
the generated feed. d3ec2889427479f67b10c5fd36b80d7a22332abf includes
all five demos/ecology files and site/manifest.json in changed_paths
for both features that use the demo. Photo import is Studio-only.
Structural validation passed for three manifests. The integration
owner is rerunning reports on the combined tree with these sources.
This branch does not claim release readiness or a published site.
