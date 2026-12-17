# Seasonal cover on Mac

Branch `claude/taiga-engine-hooks`, implementation `0fa0ea161a5df0ccde2337f667c00bcec7734cf1`.
Main was integrated in `a893e0e4bb` before this stage. No runtime or save schema change.

- `tests/physis_integration_test.cpp` uses PHYSIS external snow and ice on distinct
  cells. A fresh simulation matches the saved checksum and the next two ticks.
  The host reapplies derived NEREID water rise. The external writer remains available.
- `tests/render/season_cover_frame.cpp`, `CMakeLists.txt` add the native
  `season_cover_frame` test. Two fixed threshold fields use four uniform
  SeasonSurface states. At each of low, medium and high quality, 28,800 land pixels
  changed and zero water pixels changed on snow. Ice changed 28,800 water pixels
  and zero land pixels. The thaw readback matched the starting frame byte for byte.
  The sample is synthetic terrain drawn by the production renderer on Metal.
- `skills/world/aiverse-terraweave/SKILL.md`, `docs/terrain/AGENT_HANDOFF.md`,
  `docs/features/terrain-season-cover.json`, `docs/devlog/systems.json` and
  `docs/devlog/live/site.json` describe the actual PHYSIS and NEREID contracts.
- `docs/evidence/terrain-season-metal.json` records the native rerun and checks.
  The focused executables used existing Mac build flags and libraries with the
  updated test translation units in a separate directory. Initial isolated links
  needed the game view library and replacement of the correct entry point object.
  The new CMake target still needs the combined build. Catalog and site checks passed.

Next: run both CTests in the merged build. Verify the editing path in Studio and MCP,
measure larger maps, capture the real WebGL demo and complete publishing review.
Do not mark this item done on the strength of the flat native fixture.

## 2026-12-16 · TerraWeave · terrain-season-cover

Local branch `claude/taiga-engine-hooks` merged origin/main `25a0faacfc` in
`59c7c45151860db648e56e04d26ed0e701167438`. Kept both seasonal wording and
the other roadmap items in docs/devlog/systems.json. Regenerated
docs/devlog/live/site.json with python3 tools/site/build.py feed after
switching from Python 3.10 (f-string syntax error) to 3.15. git diff --check
against origin/main passed. No API or save changes. Runtime checks NOT RUN
at sync. This continues the same coverage work included at 8db5cf18de in
codex/verify-5-stages-1216. No new capability area.

Next verify the implicit ice surface on a raised lake and the bounded
NEREID rise against a low shore with a PHYSIS freeze and thaw. The existing
flat test overrides ice.top, masking lost water levels during publication.

## 2026-12-16 · Elevated lake regression · terrain-season-cover

Local branch `claude/taiga-engine-hooks`, implementation
`a8c496424c751a59a11e7d640fd408956f1bcb27`, following main sync
`59c7c45151860db648e56e04d26ed0e701167438`. No public API, ABI layout,
save format, PHYSIS authority, NEREID writer or gameplay water mask change.

- `engine/view/game/GameTerrainRender.cpp` and `GameTerrainRender.h` keep
  the default water elevation through full builds and prepared map publication.
  The first private draw receives the levels, rise and cover bytes, charged
  to the existing preparation budget. Staging uses the incoming cover for
  dynamic texture uploads. `engine/view/game/GameTerrainDetailMesh.cpp`
  keeps the same data in the incremental path.
- The existing shared water layout includes the last sloped bank cell when
  its shared edge is submerged. The dry centre still stops propagation.
  This changes presentation geometry only. The published ground mask remains
  authoritative. Raised ice follows the original water cells; newly wetted
  land remains open water. The default top still uses the lowest lake level
  for maps with multiple levels.
- `tests/render/season_cover_frame.cpp` uses real PHYSIS writes, grid fields,
  NEREID rise and sceneFromSim on a synthetic 64 by 64 elevated basin. It
  checks 11 Metal frames, transaction equality, simulation checksum, map
  flags and a dry ridge above a lower hollow. `docs/game-format.md`,
  `docs/terrain/AGENT_HANDOFF.md` and `docs/features/terrain-season-cover.json`
  record the scope.

### Reproduction and results

The first GameCore setup lacked a required type. Adding a fixture marker
allowed the baseline run. Before the fix, snow changed 28,800 land pixels
but freezing changed 0 lake pixels and failed the ice assertion. The first
link after changing the private dynamic upload signature exposed the
incremental detail caller through duplicate terrain symbols. Updated and
recompiled that translation unit. The initial flood readback also showed
a stepped bank. Extending the final quad to the slope corrected the margin.

Focused Mac build used the x86_64 C++20 flags and retained objects and
libraries from a3dfff6ca4 (no differences under engine, libraries or
platform at the sync baseline). Compiled both updated terrain units and
the two test units separately on the external volume. Linked separate
executables there using the existing unit and PHYSIS link commands and
the client controls frame link with the seasonal entry point. The build
cache and combined verification branch were not modified.

Ran `python3 tools/agents/evidence.py --id terrain-season-bank-metal -- bash -ec …`.
The exact command, tested SHA and log digest are in
`docs/evidence/terrain-season-bank-metal.json`. Results are in
`docs/evidence/terrain-season-bank-metal.log.txt`. PHYSIS integration passed,
including load and two further ticks. Six aiverse_tests filters passed
450 checks (41 + 9 + 35 + 324 + 29 + 12), zero failures. Low, medium and
high terrain runs each changed 28,800 land pixels on snowfall, 28,800
water pixels on freeze and 14,933 shore pixels on flood. The opposite
control regions and high ridge were unchanged. Thaw and recession matched
the original frame exactly. A 3 m input matched the capped 1 m rise.
Staged frames matched direct draws. Raw high setting PNGs are under
`docs/evidence/terrain-season-frames/` (bare, snow, frozen and flood).
The fixture uses the legacy mesh with NEREID level state, no material packs
or alternate NEREID surface renderer. It is not a game or WebGL capture.

Partial compliance and manifest validation passed. Strict readiness remains
open. For the 5.0 notes, mention ice at the correct height on elevated
terrain and smoother flood margins. Next run the registered CMake targets
and merged-tree Mac quick suite in the integration queue, then check Studio,
MCP, large maps, the alternate water renderer, web and mobile. No release
acceptance, publication, push or PR. This verification stage is handed back.

## 2026-12-16 · Studio and browser continuation

`claude/taiga-engine-hooks` merged origin/main 67f600ec70 in
`b323ed8343047651c93b41bcef8aef5d3609b58f`. Regenerated docs/devlog/live/site.json
from docs/devlog/systems.json. No runtime, public API or persistence change at sync.
Existing MCP binary passed tools/list and mcp_registry (726 registrations)
via tools/mcp/audit_registry.py. Updated SIMD contract reviewed. The new stage
adds authoring and verification to the same TerraWeave area. Next verify native
Terrain ops, Studio, browser shader rendering and prepare mobile checks.
No phone access until the integrator gives the slot.

## 2026-12-16 · Terrain authoring and WebGL2

Code and local site stage `51076d5fc0895b836a8b44863c1dcb215dcaf76a` on
`claude/taiga-engine-hooks`, based on `67f600ec70`. No new simulation writer,
input mapping or compute kernel. New code handles project data, validation,
test readbacks and replay. The existing per-cell CPU packing cost is measured
below. No SIMD speedup or GPU-equivalence claim for the CPU packing step.

- Editing paths, native background capture and submit test are in
  `docs/handoff/studio-html5/terrain-season-cover.md`. The two MCP operations
  are documented in `docs/game-format.md` and the TerraWeave skill.
- `engine/view/game/GameTerrainLook.cpp` honors an explicit amount source
  per layer and preserves an inherited water renderer and mode when only
  the maximum rise is supplied. `engine/world/NereidWaterScene.h` corrects
  the source comment. PHYSIS owns snow and ice, NEREID owns map water rise.
  Flooding stays visual and keeps navigation and simulation queries intact.
- `tests/render/season_cover_frame.cpp` exports the real terrain corners,
  composed bytes, lake indices, PHYSIS levels and clamped NEREID rise from
  eleven native stages when AIVERSE_SEASON_WEB names an output file. See
  `docs/evidence/terrain-season-frames/season.json`. The same test checks
  inherited settings, the partial bank and the 1024 × 1024 CPU rebuild.
- `tests/render/season_webgl.html` draws a synthetic elevated lake using
  the unmodified tier-zero terrain ES 3.00 pair from TerrainGlslVariants.
  The replay uploads the native data, uses an orthographic view and draws
  a plain second pass for water. It does not rerun the simulation, exercise
  NEREID surface optics or ship a full WebAssembly game. The two localized
  demo captures are under `docs/evidence/terrain-season-frames/`.
- Local article `docs/devlog/entries/2026-12-16-terraweave-seasonal-cover.json`
  and generated feed use three checked native PNGs plus the Studio capture.
  The roadmap stays in progress for integration. The integrator should
  regenerate the combined feed when resolving concurrent generated files.

### Reproduce desktop and prepare mobile

Use an isolated output directory on the designated build volume. Set GLSL_DUMP
to the built aiverse_terrain_webgl_glsl_test. Node needs Playwright and its
Chromium, or SEASON_CHROMIUM pointing to a compatible executable. The native
frame test can regenerate season.json in place of the recorded file.

```sh
mkdir -p "$OUT/web" "$OUT/shaders"
"$GLSL_DUMP" --dump "$OUT/shaders"
cp "$OUT/shaders"/es300-terrain-t0-nogrid.* "$OUT/web/"
cp docs/evidence/terrain-season-frames/season.json "$OUT/web/"
cp tests/render/season_webgl.html "$OUT/web/index.html"
node tests/render/season_webgl.mjs "$OUT/web" "$OUT/browser"
```

For a manual preview, use `--serve 8176` in place of the browser output
directory. Default language is English. Use `?lang=ru` for Russian.
The replay auto-advances. Only the diagnostic query enables readbacks.

Only after an explicit device allocation, use a fresh loopback HTTP port
reversed to the allocated device and a dedicated local CDP port forwarded
to its Chrome debugging socket. Use a port pair owned by this test, without
replacing existing forwards. Run:

```sh
node tests/render/season_webgl.mjs "$OUT/web" "$OUT/mobile" --android "$CDP_PORT" "$HTTP_PORT"
```

The runner opens its own tab and checks Android and hardware rendering.
Require a non-software renderer, summer / snow / freeze / thaw / flood /
recession PNGs, a clamped peak and visible raised ice. Verify a cold load,
cached revisit, no overflow and both languages. Close the test tab and
remove only its two mappings. Record actual model, backend, browser version,
transfers, region counts and frame inspection. This is a mobile browser
test only. Native Android GLES and a full client remain separate checks.

### Verification and handback

`docs/evidence/terrain-season-50.json` records the command on the clean code
commit, with output and digest. The focused run reused cached Mac objects
and library flags. Fresh sources include the frame, terrain look, renderer,
detail mesh, editor ops and StudioSession. Frontend typecheck and production
build passed in an isolated mirror. Vite warned about the main bundle size.
An earlier link read a library while another build was replacing it. The
subsequent link succeeded without writing to that build tree.

- PHYSIS persistence and deterministic continuation passed. Six filtered
  native runs made 450 checks with zero failures. Metal low, medium and high
  each changed 28,800 land pixels on snow, 28,800 lake pixels on freeze and
  14,933 bank pixels on flood. The controls stayed unchanged. Thaw, recession,
  staged publication and rise cap comparisons passed. Four high PNGs matched
  the previously committed native captures byte for byte.
- Uncached amount packing in the debug executable took 64.219–64.777 ms
  for 1,048,576 bytes across three runs. This is a rebuild measurement only.
  No large-map GPU or mobile frame budget is established.
- The fresh dumper checked 148 variants. glslangValidator compiled and linked
  238/238 programs across ES 3.00, ES 3.10 and GL 3.30. Chromium 160 with ANGLE
  SwiftShader changed 28,800 land, 28,800 lake and 15,101 shore pixels, with
  zero in control regions. No cross-backend pixel identity is implied. Cold
  transfer was 135,051 bytes, repeat transfer zero. Diagnostic readbacks under
  disk load took 11.1 s and 9.6 s through verification, not interactive FPS.
  The normal demo skips those readbacks. RU and EN automatic cycling and a
  narrow viewport passed. Studio, MCP and the site validator (299 entries,
  zero errors) passed in the same recorded run.

The Galaxy A05s slot had not been handed over at recording time. No device
access. Mobile hardware, native Android, alternate NEREID water surface
rendering, full client builds, owner review and the integrator's merged-tree
Mac quick remain unverified. The E4.3a commit `112732ecdb` arrived on
origin/main during the run, outside this branch's files. Include that change
in the integrator's combined-tree test. The browser fixture and tests are
ready for the next allocated device slot. Keep 5.0 acceptance open. No push,
PR, CI, main edit or publication.

## 2026-12-16 · Galaxy A05s allocation

The integrator released the device slot after mobile sky. At branch HEAD
`e85930c1a54357485cf034d0451a6d611eec2cba` (code `51076d5fc0`) a read-only
ADB check found a single authorized Galaxy A05s. Window policy reported
`showing=true`, `occluded=false`, `inputRestricted=false` and
`screenState=SCREEN_STATE_OFF`. Power reported `mWakefulness=Dozing`.
The keyguard was showing and the screen was off. The explicit condition
for running the graphics test was an already unlocked device.

Stopped at that check. No wake, unlock attempt, port mapping, browser or
game launch, install, screenshots or measurements. Mobile result **NOT RUN**.
The previous Chromium captures remain desktop-only evidence. Resume the
procedure above when the device is already unlocked and allocated again.

## 2026-12-16 · Desktop replay after mobile cancellation

Source branch `claude/taiga-engine-hooks`, checkout
`1846360c3edfff4dd07f6d7d73f83170df816fd6`, code `51076d5fc0`.
The user withdrew the device run. The readiness wait was stopped before the
browser test started on the phone. No mobile screenshots or results.
There is no outstanding phone reservation or request to unlock it.

### Chromium on Mac

Ran `node tests/render/season_webgl.mjs "$OUT/web" "$OUT/desktop-frames"`
without Android flags. The HTML, recorded map and GLSL sources were compared
with the repository and the shader dump. Chromium 160 with ANGLE SwiftShader
rendered all six phases in WebGL2. Cold transfer was 135,051 bytes. The cached
revisit transferred zero bytes. Both runs changed 28,800 land pixels for snow,
28,800 lake pixels for ice and 15,101 bank pixels for flooding in the test
regions. Control regions stayed unchanged. English and Russian automatic
playback and the narrow viewport passed. The log and six canvas screenshots
are in `docs/evidence/terrain-season-frames/desktop/`. Bare, thaw and receded
PNGs compared byte for byte. The desktop software renderer provides no
Android GPU coverage.

### Metal on Mac

A repeat launch of the cached High binary produced no capture within the
120-second CTest budget. It was stopped after three minutes (exit 143).
The earlier complete Metal run remains in `docs/evidence/terrain-season-50.json`.
A second attempt in a separate capture directory, with an explicit 120 s
deadline, passed. See `docs/evidence/terrain-season-metal-repeat.json`.
Eight images including raised ice matched the previous High captures
byte for byte. All four published-in-branch native stills matched as well.
Snow changed 28,800 land pixels, ice 28,800 lake pixels and flood 14,933
bank pixels. The controls stayed unchanged. The uncached 1024-square CPU
rebuild took 85.604 ms in this debug run.

The extra native frame `desktop/metal-raised-ice.png` shows the limitation
of the static water mask. Ice rises above the lake, but newly flooded land
remains open water. The shoreline of the ice follows the original cell mask.
Dynamic freezing of the floodplain and the alternate NEREID surface are
outside these results. The integrator still owns the combined-tree Mac gate.
No mobile acceptance, publication, CI or push.
