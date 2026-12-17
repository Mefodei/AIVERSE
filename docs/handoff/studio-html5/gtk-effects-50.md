# Studio 5 Linux GTK · Road Circuit

Evidence commit dca12ef325c6618fa60dded4410828937cb22f66. Each ID below refers to
the JSON and log.txt pair in docs/evidence. Local checks only, no CI or publication.

- 0de4a67e522f6d867a3ba666e2b1b7960d6e98a3, studio-effects-50-web-0de4.
  Typecheck and 552 web tests passed with the collaboration host available.
- Offline Linux ARM64 image 4674059c7439, two CPUs, GCC 13.5, Debug,
  WebKitGTK 2.50.6, Xvfb 1440 × 900 with software graphics. Copied an
  isolated previous Ninja build. After a compiler process was killed
  with two jobs, one job completed aiverse_studio and aiversemcp.
  Checked 11,191 source files and compared packaged web assets and MCP.
- studio-gtk-50-windows-0de4 passed project_compatibility.py
  --window-inventory on a disposable road_race template. All 51 windows
  plus the FpsWindow alias routed into 47 panel IDs.
- studio-gtk-50-effects-0de4 failed after the UI save because the extra
  test driver passed name twice. studio-gtk-50-effects-retry-0de4 used
  the MCP tools/call request directly and passed seven module edits,
  exact save and reload, invalid ribbon rejection and a conflicting
  external edit with draft preservation. Driver included in report argv.
- studio-gtk-50-hierarchy-0de4 failed waiting for two hidden rows. The
  first owner flag changed but the ordinal map rows were skipped.
  Rebuilt on the same base with only apps/studio-native/StudioSession.cpp,
  apps/studio-native/tests/StudioSessionTests.cpp and
  tests/studio_plugins/hierarchy_groups.py from
  e9131878dd647a5e7a02162975e52dcfdf2cf929. studio-gtk-50-hierarchy-e913
  stopped at CRLF differences in the three overlaid sources before launch.
  studio-gtk-50-hierarchy-retry-e913 verified those files after LF
  normalization and passed --hierarchy, including owner reassignment,
  release of group flags, type change, inspector refresh and select alike.

Next, rerun these checks on the final packaged release candidate. This covers
the revisions above, not a full e9131878dd build or other desktop platforms.
