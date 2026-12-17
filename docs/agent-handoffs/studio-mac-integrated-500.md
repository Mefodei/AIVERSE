# Studio 5.0.0 integrated Mac verification

Local merge a4db8ce38d15a6eb0c9f3fd5cc9c350f23c785a0 has the same source
tree as 42a1c27eafcd113f2191be2b94f8d84a192f2053. Only the Vision evidence
and handoff differ. Captured HEAD and tree before the build. They matched
before and after testing, with a clean checkout each time. The [report](../evidence/studio-mac-integrated-500.json)
and this handoff were written afterwards.

The dedicated Debug cache was reconfigured with project version 5.0.0.
Retained 243 old object files outside the target directories before
rebuilding, including dependencies of MapDoc and GameState, objects with
missing compiler dependency files and the Studio and MCP targets. Compiled
306 translation units with two jobs. Two WebKit process pool deprecation
warnings remain. No source changes.

~~~sh
cmake --build "$T/build" --parallel 2 --target aiversemcp aiverse_studio aiverse_studio_session_tests aiverse_studio_metal_lighting_tests
~~~

Both CFBundleShortVersionString and CFBundleVersion are 5.0.0. The live
MCP initialize call returned version 5.0.0 with API 5.0. Executable
SHA-256 digests are recorded in the report. The focused run passed the
three CTest cases studio_metal_lighting, studio_scene_utf8_labels and
studio_session. The registry audit and real WKWebView Road Circuit
--hierarchy check passed in isolation, including owner and type changes,
flags, Inspector and selection of the two matching trucks.

The integrator owns the separate --window-inventory check. This targeted
Mac verification does not cover the full merged-tree gate, release
packaging or other platforms. No CI, publication or tag.
