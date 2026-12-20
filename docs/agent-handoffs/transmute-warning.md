# TRANSMUTE browser compatibility message

Implementation `e3bf3972e2aab4317a1da27d24882d88f618b5e9` on
`codex/transmute_unsupported` from `origin/main` at `fe5586d302`.
The original gameplay/transmute release stays shipped. This follow-up affects
the published demo, with no change to rendering, input, ECS or saved state.

## Change and regression

In `demos/transmute/index.html`, the existing localized status moves above
the two experiment descriptions only when WebGPU startup fails or a device
is lost. Hide the empty canvas, slots and placeholder readings. Keep the
licence link below and the successful layout unchanged. The new checks in
`demos/transmute/check.cjs` reproduced the previous off-screen warning at
320 × 568 before the fix. See `demos/transmute/README.md`,
`docs/gameplay/transmute.md` and `docs/features/transmute.json`.

`tools/site/web_demos.py` accepts a checked-in page only when the HTML matches
the digest in `site/manifest.json`. An explicit local bundle still takes
priority. Unbuilt templates continue using pinned Pages assets. The other
four demo assets are byte-identical to the previous publication. See
`tests/site_web_demos.py`, the bilingual entry and updated mobile frame
in `docs/devlog` for `2026-12-20-gameplay-transmute`, and the regenerated feed.

## Verification on Mac

- [Recorded commands](../evidence/transmute-warning-web.json) and
  [output](../evidence/transmute-warning-web.log.txt) from a clean checkout.
  `python3.12 -B tests/site_web_demos.py` passed 11 tests. An unrelated optional
  sky rendering fixture was skipped. The five assets passed their pins.
  Unversioning the staged page recovered the exact source bytes.
- `CHECK_WEBKIT=1 node demos/transmute/check.cjs "$BUILD_ROOT/verified/demos/transmute" "$BUILD_ROOT/verified-frames"`
  exercised the full WebGPU flow in Chrome, including exchange, drop, expiry,
  reset, mouse, touch and keyboard. One loopback visit reached readiness in
  110 ms. Repeat visit 57 ms with no WASM transfer. Chrome with WebGPU
  masked and Playwright WebKit 27.2 without a usable default WebGPU device
  both showed the message above the panels without scrolling at 320 × 568 and
  1140 × 840 in both languages. [Chrome](../evidence/transmute-warning-chrome.jpg)
  and [WebKit](../evidence/transmute-warning-webkit.jpg).
- Safari on a disposable iPhone 16 Pro simulator with iOS 26.2 opened both
  languages from the same staged output over loopback. The first screen
  showed the entire notice even with Safari’s onboarding tip. The isolated
  device was shut down and deleted. [English frame](../evidence/transmute-warning-simulator.png).
  No physical iPhone test, no gameplay on WebKit or simulated Safari.
- `python3.12 -B tools/site/build.py feed`, `check` (321 entries, zero errors)
  and `build --out "$BUILD_ROOT/site"` succeeded without a demo override.
  The built page matched the browser and simulator candidate byte for byte.
  `node tests/site_live_parity.mjs "$BUILD_ROOT/site"` passed all 42
  checks including the baked and live versions across nine languages.

The previous integrated engine report remains historical evidence in the
manifest. This follow-up only retests the affected demo and publishing paths.
Mac quick NOT RUN by this agent. The main integrator owns the merged-tree
Mac gate and publication. After squash, verify the Site run and the live
TRANSMUTE warning on the published URL.

## Main refresh 2026-12-20

The first squash f04d5bf9e30a1af740638e269bdc425d417b7633 passed the build and manifest checks. Stopped the Mac test run after main advanced by nine commits. The updated candidate 8df4d5489fa0fba02cd292e9271ef6fa7ede44aa regenerates docs/devlog/live from the combined main including the three Studio entries. Its original evidence was stale in four paths. Repeated the actual tests/site_web_demos.py, site build check, five pins, Chrome and WebKit checks. See docs/evidence/transmute-warning-combined.json and its log. Both languages passed on both view widths, with WebGPU gameplay in Chrome and visible unsupported status on WebKit. Next run the complete Mac quick on the refreshed squash and verify live publication.
