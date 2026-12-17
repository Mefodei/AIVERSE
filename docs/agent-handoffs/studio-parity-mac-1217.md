# Native Studio migration after 4.x import

Tested c556eb3bf266e2128e54045385010aeed1dc1c6a on claude/project-thread-fqlwc9.
See docs/evidence/studio-parity-mac-1217.json and its log.
Source sync and the earlier stages are recorded in studio-finish-5.md,
studio-project-linux-1216.md and studio-mimic-real-1216.md. The focused
ARM64 build reused the private cache and offline test bundle described
in studio-compat-1216.md. Updated the compilation inputs for the new
client code, main SIMD sync, GameCoreAccess.cpp and SplatGltf.cpp. The
bundle is for local verification. Release packaging and signing remain
with the integrator.

## Results

- tools/mcp/main.cpp treats an empty error string on a typed
  fx_graph_preview status as a success. The old server failed with
  ready=true and an empty message. An invalid v1 load still returns
  isError. The valid v2 Starter FX is allowed to use CPU. The explicit
  additive sprite case required the GPU, advanced the tick and returned
  a 185 by 256 JPEG, 4112 bytes on the recorded Metal run, including
  matching runtime generation and GPU provenance.
- tests/studio_plugins/project_compatibility.py adds --fx and --play.
  The first combined run timed out on Inspector because the preceding
  graph could occupy its dock. Explicitly opening Inspector and Hierarchy
  passed twice. Scrapyard Arena ran through Pause, one tick, live entity
  selection, Resume, Stop, edit hierarchy and byte comparison of authored
  files. See docs/studio-html5-parity.md. The external topdown_arena
  template still logs an unknown core view shape called base. GameLook
  uses its existing structure fallback. Both topdown_arena and perk_arena
  contain this spelling. No guessing a replacement in unrelated art data
  or writing to installed templates.
- All six standalone and six WebView runs passed, including signed
  catalog availability, plugin minimum rejection, legacy numeric API,
  trusted and sandboxed 5.0, Later, review, conflict, failed writes,
  apply, second pass and exact changed files. Five catalog copies also
  passed the CLI. Harbor covers versioned inputs and CMake names.
- Strict ImGui inventory, MCP registry, 94 web tests, 77 Studio tool
  tests, skills, numeric mode and GPU twin checks passed. Windows x64
  PE checks only on this machine. No Windows host or physical Vulkan
  device. The ImGui editor remains available. Keep the 4.x data readers
  before review. No ECS, Lua, CI, device or integration branch changes.
- docs/devlog/entries/2026-12-16-studio-project-migration.json includes
  four genuine Mac Studio frames in docs/devlog/media/2026-12-16-studio-project-migration.
  The separate capture run omitted the three malformed dryRun requests
  which intentionally appear in Console. All rejection tests stayed in
  the recorded suite. The RU and EN feed passed with 300 entries. No
  publication or full Mac run.

| Subsystem | Status | Remaining work |
|---|---|---|
| RTMPose on two test files | implemented in source | The earlier real inference reports and model hash matched. Longer labeled clips for accuracy. |
| Motion Director | implemented in source | Reopened both solved takes, 42 keys each. Combined-tree gate remains. |
| Video overlay | implemented in source | See studio-mimic-real-1216.md for Mac. Other native WebViews remain. |
| Timing | partial | No controlled benchmark during shared builds. |
| Devices | not tested | File-only scope. |

Next exercise the Linux linked host in the offline container. GCC ran
out of memory on StudioHost.cpp. Inactive object cache archived, direct
dependencies preserved. Repeat the Windows UI and physical Vulkan tests
on the appropriate machines before declaring platform parity.
