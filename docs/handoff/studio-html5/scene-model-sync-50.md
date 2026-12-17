# Model preload and hierarchy frames in Studio 5.0

Test commit 0b04767c65b897efe0282252636ccbf7189e4034 updates
`tools/studio/test_reference_pin_zoom.py`. The previous contract failed once in 85
cases. It expected a four-argument call in the frame drawing path. In
`apps/studio-native/StudioScene.cpp`, preload uses that overload and drawing
passes a fifth argument controlling inclusion of hierarchy models. The new
assertions cover both sites, check the ordering of proxy creation, model sync
and draw-list rebuild, and check both picking paths. No renderer or input
behavior changed.

On macOS, the repeat passed all 85 Studio tools tests, 552 web tests and
10 history tests. Type checking, Vite build and the history MCP registry audit
passed. See `docs/evidence/release50-history-web-0b04767c.json`. The first
repeat completed the tests but its summary script had a shell quoting error.
The recorded run started again in an empty scratch directory.

The Release session binary at 26c351b2e53e2c718d2050094e5544f44c2d7170
passed project migration and history with 4096 files in 32 folders and 31
linked queries. See `docs/evidence/release50-history-native-26c351b2.json`.
The four CP1252 cases, workflow syntax and bundle tooling on Mac passed in
`docs/evidence/release50-windows-fixtures-0b04767c.json`. Windows MSVC still
needs to build and run the actual WebView2 workflows on main. Keep the legacy
editor until parity is confirmed.
