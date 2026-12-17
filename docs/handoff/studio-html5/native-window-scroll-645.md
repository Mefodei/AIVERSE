# Native Studio migration and window bounds, 2026-12-17

## Road Circuit

Baseline fd5315690b records the comparison on 8b03cd25a8 with the
retained pre-fix web distribution. 0f969878c3 records the final run on
59104b466c86417b8a857f2c9b840cf9974c6a66 with the web files built from
b00db0b45c. Both logs identify the same native executable by SHA-256.
The host was linked against e07795a57e before PR 645. These tests cover
the web shell on that host. They do not certify new engine binaries.

Reproduction uses tests/studio_plugins/project_compatibility.py with a
disposable road_race template and isolated offline profile. The test
plugin activates the real sandbox in WKWebView. After Later and Project
the temporary probe measures the direct children of body, attempts
window.scrollTo(0,120), scrolls the Project content by 42 CSS pixels and
returns both offsets to zero. No synthetic overflowing element was added.

| Measurement | Before | After |
| --- | ---: | ---: |
| Window | 1440 × 900 | 1440 × 900 |
| Document height | 1140 | 900 |
| Hidden plugin iframe height | 240 | 0 |
| Window scrollY | 120 | 0 |
| Status bar bottom | 780 | 900 |
| Project scrollTop / range | 42 / 84 | 42 / 84 |

The hidden bootstrap iframe was a direct body child. The visible panel
style forced display block and min-height 240 on it. The final CSS
excludes hidden frames. The editor root and body both retain 900 pixels.
The temporary fixed-shell revision also kept the window stationary but
left the frame in layout and collapsed the root to zero.

Both retained runs also verified plugin API negotiation, preview, refusal
of invalid writes, conflict handling, confirmed migration, exact controls,
new descriptor and empty second plan. A separate final-shell attempt
timed out waiting for linked Studio activation. It passed unchanged on
retry. In a combined attempt the Road Circuit migration passed before
the topdown_arena one-tick wait timed out after Metal readback. Two
subsequent batch commands failed at shell quoting before launching.
Earlier pre-fix attempts included Road Circuit activation and conflict
timeouts. Keep these timing failures visible when assessing stability.

## Migration checks

- 04c1669d7f, Linux ARM64 GCC 13.5, focused native tests and Plugin Manager.
- b5a753872c, InputFlow, 94 web tests, 77 Python tests, six MinGW
  cross-links. No Windows execution.
- d4c158a7c1, five Linux CLI template copies and byte-stable second run.
- 421576d482, WebKitGTK component bridge and migration writes with six
  inputs. The previous full Linux Studio container was unavailable.
  The component run excludes StudioHost, full StudioSession and Linux MCP.
- 9d5fc2432c, 19 Studio object inputs, native Session, loader, CLI and
  standalone MCP on isolated Mac fixtures. The 4.2 engine version in
  the diagnostic predates final version stamping. Project format and
  migration API in this branch are 5 and 5.0 respectively.

Full GTK integration, Windows execution, final host packaging and CI
remain open. Keep the historical GTK manifest reference until an
equivalent full run is available.


## Linked rerun 33123394a0

The final Mac fixtures used the same shell CSS digest as the Road Circuit
record. Harbor, fps_survival, perk_arena and boss_arena passed. The
topdown_arena run timed out a second time waiting for one simulation
tick. The unchanged repeated run passed Play, Pause, Step, Live
Hierarchy, Inspector selection, Resume and Stop. Both captures were
187 by 256 pixels with 4119 JPEG bytes from Metal. See
docs/evidence/studio-native-linked-645.log.txt for both attempts.
The one-tick wait is flaky and warrants independent investigation.
For the window comparison, use
docs/evidence/studio-native-scroll-baseline-645.log.txt and
docs/evidence/studio-native-window-645.log.txt. Their JSON records
include the actual in-memory probe and launcher. Older broad Mac
and GTK records also cover other domains. They remain historical
until their entire scope is verified.

## Single-step verification follow-up, f7aaaadac4

The header acknowledges Pause using the studio.gameControl response.
GamePanel.tsx separately polls studio.gameState every 300 ms. The old
test read the first tick in Game without confirming the Game panel
had displayed the pause. It could also read a second value between
the wait and the assignment. In three fresh topdown_arena runs, a
temporary in-memory diagnostic observed the footer when Step became
available, waited for the Paused footer, then checked exactly one step.

| Step enabled | Actual paused tick | After Step |
| --- | ---: | ---: |
| Running 13 | 14 | 15 |
| Paused 12 | 12 | 13 |
| Running 15 | 16 | 17 |

The first and third observations explain why the old predicate could
time out even after a correct step or accept the pause update itself.
The diagnostic launcher first hit a Python newline escaping error
before the three runs. No change to a project, engine or plugin was
needed. The old timeout logs do not themselves contain tick values.

In tests/studio_plugins/project_compatibility.py the test now captures
the Game footer state and tick in one match, takes the exact successful
poll as the baseline and requires another Paused observation exactly
one tick later. The same timeout, polling interval, controls and Live
Inspector assertions apply. docs/evidence/studio-native-step-645.json
and its log record the diagnostic log digests and three consecutive
unmodified fixture runs with --fx --play, no retries. They passed
13 to 14, 8 to 9 and 15 to 16. The separate linked plugin activation
timeout remains outside the scope of this change.

## Linked plugin activation follow-up

Stage bd5b1a29f14461e8b0aa3e2febf45a73eb4d4df6 records only changes to
the state of the three expected plugins in
tests/studio_plugins/project_compatibility.py. It keeps the original
70 s deadline, polling interval, three running requirements and API
checks. Plugin text and errors are excluded from the new log lines.
No product code changed.

The earlier Road Circuit failure only recorded a timeout after package
admission. StudioPlugin.cpp attaches page states when an ID and version
match a report sent by pluginHost.ts. Before that report, a ready package
can have no page state. The trace distinguishes that case from failed,
skipped and off. The cause of the earlier timeout remains unknown.

Evidence in docs/evidence/studio-native-activation-645.json and its log
includes digests of the earlier failure and two sequential Mac WKWebView
activation probes at aa78c339df. These used a temporary in-memory test
variant that traced state transitions and ended after API negotiation.
Each launch used an isolated profile. The first 12 alternated Road Circuit
and Harbor. The next 18 cycled Road Circuit, Harbor and topdown_arena,
alternated empty and normal MCP engine roots, and deferred MCP startup
by one second for the last nine. All 30 passed. Eleven lacked page state
on the first poll. All three plugins reported running within 0.397 s of
starting activation polling. This excludes app launch time.

The evidence command also ran the complete updated test on all three
projects, including topdown_arena with --fx --play. Three passes, no
retries, all transitioned from awaiting-page to running. On recurrence,
keep the transition log and inspect the native report delivery if all
three stay pending, or investigate the specific plugin if it fails.

## Focused migration and API recheck

The three reports below cover Studio inputs for api-version-policy,
legacy-removal-5 and project-migrate-5. The tested source was identical
across the three commits. The later commits added evidence only.

- 7fd21a4c5f00d006ff80d47c05f66fcf4a19d326,
  docs/evidence/studio-mac-migrate-645.json. Checked the local web
  source copy and shipped files in the test bundle. Reused the Mac
  verification binaries described above with matching native Studio
  and migration sources. The CLI identifies itself as engine 4.2.0,
  API 5.0 and format 5. This run does not cover final packaging or
  the separate SpatialSimd AVX2 change. Planner, StudioSession,
  plugin manager, loader, operation calls, frame policy, bundle,
  five CLI copies, six standalone and six linked migrations passed
  without retries. Scrapyard Arena stepped from tick 17 to 18.
  SpectraFX returned a 187 by 256 Metal capture of 4120 bytes.
- dac46143af03b4ed03b8ad85d1908214bcdb8ed6,
  docs/evidence/studio-linux-migrate-645.json. Offline ARM64 GCC
  13.5 and WebKitGTK 2.50.6. Recompiled the planner, CLI, plugin
  loader, fake modules, operations, frame policy and component
  harness. All five CLI copies and six GTK component cases passed.
  The first attempt selected the wrong template root. The second
  passed CLI but Xvfb could not open a display on read-only storage.
  A separate scratch launch used the wrong shell for a mount argument.
  Bash and an isolated writable tmpfs for display sockets worked.
  Shader caching was disabled on the read-only container filesystem.
- 564cf30e03ac30b665a5df2669c924e3a16f1945,
  docs/evidence/studio-web-migrate-645.json. The 729-tool registry,
  strict migration inventory, 94 web tests, 77 Python Studio tests,
  plugin manager, skills, numeric mode, twin and genre checks passed.
  Both InputFlow tests and twelve mixed-version map assertions passed.
  Six Windows x64 targets cross-linked. No Windows execution.

The earlier full GTK container was absent. The local image supplied
build tools without a Studio executable. No measurement of Linux
window scroll was made with the component harness. Retain the old
studio-gtk-1217 reference as stale until StudioHost, StudioSession,
MCP, Game and FX run together on Linux. Check root scrolling and
Project scrolling there with Road Circuit and a sandbox plugin.
The original broad Mac and GTK reports remain in tests evidence.
Media inference and take readback are outside the focused migration
rerun. Platform gates and trace migration remain with their owners.

## Full native GTK recheck

Base 7fdbc79d704ca84330aa88ea7e7174d259d3b519. The isolated offline
ARM64 Linux build used Debian, GCC 13.5, WebKitGTK 2.50.6, Xvfb,
GTK 3, SQLite and Mesa lavapipe. Ninja -j2 with Debug, -g0, no PCH
or compiler cache. Editor and separate client off, HTML5 Studio,
Vulkan, tools and tests on. The host links the actual hosted client.
CMake staged the web assets and MCP. The CLI ran from the build tree.
The template catalog, web input and checkout were read-only mounts.
Reused the current Mac test web distribution after checking sources.

The first two runs stopped at the disk guard and resumed from their
objects. Compiling GameClient.cpp concurrently with GameClientMatch.cpp
exhausted the VM's 7.7 GiB RAM and 1 GiB swap. The same happened to
linux/Main.cpp alongside StudioHost.cpp. Reran the heavy targets
individually with Ninja -j2 and GCC collection parameters
ggc-min-expand=12 and ggc-min-heapsize=32768. No source patches.
The CLI still reports engine 4.2.0, API 5.0 and project format 5.

docs/evidence/studio-gtk-standalone-645.json on the base commit covers
the planner and plugin loader, the bundle's isolated Plugin Manager,
five CLI migrations, six standalone MCP and six packaged MCP cases.
Each CLI template changed exactly three reviewed files and had a
byte-stable second run.

docs/evidence/studio-gtk-window-645.json on
0c24bffef20da34512014a995a5387c07c386008 used the real packaged
AiverseStudio with the Road Circuit copy and the same in-memory
reviewer measurement as the Mac check. On a 1440 by 900 Xvfb screen
the GTK window opened at its default 1280 by 800. The document,
body, root, shell and status bar bottom were all 800. Attempting to
scroll the window by 120 left its offset at zero. Project moved by
42 of 295 available pixels. The sandbox iframe remained a real body
child with hidden, display none and zero height.

docs/evidence/studio-gtk-linked-645.json on
bbf8021c765b58852866a619be6e287d30e7d506 used the same executable,
MCP and web CSS digests. All six linked projects passed including
conflicts and a second empty migration. Play, Pause, step 10 to 11,
live entity selection, Inspector, Resume and Stop passed. The separate
SpectraFX test returned a 174 by 256 Vulkan JPEG of 3982 bytes.
The three GTK reports used unchanged source and passed on their first
test runs. The topdown_arena host log still warned about an unknown
base shape for core. Mesa software rendering had slow frames. No
hardware Vulkan performance, Windows execution or release verdict.

The GTK references in the three migration manifests now point to
these full host reports. Keep studio-gtk-1217 as historical evidence,
including its other media and site checks. The integrated gate remains
with the main owner.
