# Linux standalone and linked Studio on the 5.0 branch

Tested 4770a736b9820e8f4b0d99fbc5ac139a42569dce after the Mac record
95aac54d6dbdc3db835a57f41944f15d51918dc2. See docs/evidence/studio-gtk-1217.json
and its log. Compared linux/Main.cpp, tools/mcp/main.cpp and the Python
fixture with the checkout before the run. The matching Mac report is
studio-parity-mac-1217.md on c556eb3bf266e2128e54045385010aeed1dc1c6a.

## Reproduction and limits

- Temporary offline ARM64 Debian 12 container. GCC 13.5, GTK 3,
  WebKitGTK 2.50.6, Xvfb 1440 by 900, Mesa software Vulkan.
  LVP_ICD selects lavapipe. No devices or network required. Build
  Studio HTML5 with the old editor off, plugin fixtures, project
  migrator, aiversebuild, aiversemcp and hosted client. The separate
  player was excluded. The build used the compiled web distribution
  and CMake staging targets. Packaging was tested with an empty engine
  directory and a temporary project and profile.
- Memory limits stopped several earlier GCC runs. Reused CMake's Ninja
  commands with one job for the largest objects, GCC heap collection,
  no debug metadata, a GameClient precompiled header on the hosted
  client and an external archive for inactive objects. CMake supplied
  all final compile and link inputs. The Linux Studio package contains
  the updated MCP executable, verified by comparison.
- Full-quality software Vulkan exhausted the test VM during some scene
  and Play runs. Low lights and shadows, HDR off, shader compilation
  without LLVM optimizations and bounded glibc arenas kept the test
  within memory. With this profile all six migrations passed, but the
  Play plugin operation still timed out. Native play_status already
  reported the game running. This reproduced without another OOM.
- apps/studio-native/linux/Main.cpp schedules the 16 ms GTK tick with
  G_PRIORITY_DEFAULT_IDLE. This lets WebKit and GTK service pending
  messages even when frames take longer than the interval. The
  original 60 s reviewer timeout and test criteria are unchanged.
  Recompiled the Linux entry point, relinked, replayed the same
  workflow and verified it on a clean commit. No simulation, renderer
  or raw input changes.
- CLI passed on all five catalog templates with exactly three reviewed
  edits each. Harbor and five templates passed on standalone MCP,
  packaged MCP and native Studio with trusted, legacy and sandboxed
  plugins. All six native tests exercised Later, project panel reopen,
  conflicts, stale confirmation and exact bytes. Game passed Pause,
  one tick, Live Hierarchy, Inspector, Resume and Stop. A separate
  SpectraFX run rejected a bad graph and returned a 173 by 256 JPEG
  with Vulkan provenance, 4003 bytes. No physical Vulkan claim.
- The 94 web tests, 77 Studio tool tests, strict inventory, 20 video
  web tests and local site check with 300 entries passed. The RU and
  EN materials are in docs/devlog/entries/2026-12-16-studio-project-migration.json
  and 2026-12-16-mimic-video-review.json. No publication.

| Subsystem | Status | Remaining work |
|---|---|---|
| RTMPose file results | implemented in source | Rechecked the model hash and both prior 18-frame reports. |
| Motion Director | implemented in source | Both saved take references passed again on Mac. Combined gate remains. |
| Native playback | partial | Check the new Linux host against the same public fixtures. Windows remains. |
| Timing and devices | not tested | Controlled performance and live input outside this run. |

Next verify Windows WebView and physical Vulkan. Keep the ImGui editor
until all remaining workflows in docs/studio-html5-parity.md pass.
Check the integrated tree with the main owner. No CI or shared branch
changes. No duplicate ECS or Lua implementation.
