# Simulation SDK on Linux Studio 5.0.0

AIVERSE source 42a1c27eafcd113f2191be2b94f8d84a192f2053.
Evidence 0f04216f5409b69ac482bf2df34f425403cd1592 in
docs/evidence/studio-gtk-50-simulation-e92.json and its .log.txt.
Simulation SDK 1a531c22b1e7de981c5d7fc41b14ac389f7bd2a2 in the separate SDK
repository. Matched both plugin entries to local ZIP 0.3.1, SHA-256
0ace34f59774c0ec04f3efff8c31319c25c769eebf735129c13c30d7a07a9e90.

Reused the isolated Linux ARM64 Debug cache. Verified 11,202 files and
the bundled web assets. The two-job Ninja build stalled near GameClient
under memory pressure. Stopped the build container and resumed with one
job. A 5700 MiB limit killed the compiler. With 6950 MiB the client
compiled. The first MCP link found an old member sysVision reference
left during the source update. Compared all six Vision source hashes
inside and outside the container, rebuilt the affected early game objects
and verified the free function in the resulting archive. Compiling
StudioHost and StudioScene also hit memory limits. Applied more frequent
GCC garbage collection to StudioHost, StudioScene and StudioSession via
the scratch CMake cache. No source or optimization changes. Both targets
linked and the final one-job Ninja verification succeeded.

The offline Xvfb check used a disposable triggerlab copy and an isolated
plugin profile. A temporary Linux adapter of the SDK native smoke harness
asserted the MCP initialization response (version 5.0.0, shared API 5.0),
three tool registrations, and the running sandbox state in WebKitGTK
2.50.6. simulation_sdk_examples supplied baseline and extra_counter.
simulation_sdk_run and simulation_sdk_compare matched full CLI results
at seed 7 with 20 comparison repeats. This replaces the earlier 4.2.0
package-version limitation for this specific Linux host.

No publication or CI. Release integration still owns the final package
and checks on other platforms. Recheck if the plugin or host changes.
