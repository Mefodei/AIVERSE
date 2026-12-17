# Studio recovery in a host with a package catalog

d1d2791e207bee91341be71bff2374677b18326a changes only the CTest environment
of studio_session in apps/studio-native/CMakeLists.txt. A package catalog
exported by the parent process took precedence over the test engine's own
templates folder. The first 73-case Release arm64 run passed 72 tests.
The remaining case threw a not-found exception when opening fixture by ID
after exercising directory, manifest and project file recovery.

The new configuration unsets AIVERSE_TEMPLATES_DIR only inside studio_session.
The other tests inherit the installed packages. The resolver, recovery code
and all ID-based assertions stay intact.

On macOS, with a populated external catalog and no fixture in it, all 73
Studio cases passed. The same session test passed another three times in a
row. The host used the Release arm64 binaries and bundle at
26c351b2e53e2c718d2050094e5544f44c2d7170. Before CTest, the app was staged
with ditto from the build's apps/studio-native folder into the corresponding
folder in the new test tree. The new configuration used the existing web
assets and a fresh CTest inventory. The report script checks the Mac source
delta before linking the built executables into the test tree.

- docs/evidence/release50-studio-73-d1d2791e.json
- docs/evidence/release50-studio-recovery-d1d2791e.json
- docs/evidence/release50-studio-package-49856829.json

The packaged CLI ran five template migrations. Six project copies passed in
standalone MCP and six in the linked WebView. Play, Pause, single tick,
selection, Inspector, Resume, Stop and Metal SpectraFX readback passed.
Windows WebView2, physical interaction and Vulkan remain pending on main.
