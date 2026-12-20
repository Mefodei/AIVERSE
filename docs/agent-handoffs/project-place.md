# Project Place scenes

Base d665fbac83. Studio owns scene selection and launch validation. Reuse Place without a second physics host. Test sample compatibility, project change, traversal, missing files, reconnect and stop.

4dba4a27d181b3288aec3d82c41c79cdbc7627ee — docs/features/project-place.json and docs/devlog/systems.json. Site feed regenerated, staged diff and privacy scan passed. Next implement Studio group discovery and project validation.

d69f4dd36ec39ac337a3348fffc7b31c967583b5 — StudioPlaceGroup.h, StudioHost.cpp and StudioSessionTests.cpp. Staged diff and privacy scan passed. Native build started. Next connect Game panel, run session tests and exercise a real project launch.

17edd0541f076ddb1ffbd53fc44326ecc01f541f — GamePanel.tsx, PlaceGroup.tsx and typed bridge/mock. Diff and privacy checks passed. Next typecheck, bundle and run web tests plus the project scene fixture.

260f8e67c6242042f7cd35741635a910acd40b8b — examples/place/arena.json, docs/multiplayer-wave-one.md and Place skill. Headless launch passed concurrent sessions, reconnect and cleanup. Web typecheck and bundle passed. Next check desktop packaging and native test fixture.

bd1ba02b3edf08498a4d13d3de82617ce17415ee — StudioHost.cpp, StudioPlaceGroup.h and StudioSessionTests.cpp. Previous revision passed Studio session, graphical project controller, typecheck, bundle and 530 web tests. Removed deprecated u8path use and directory scans during play. Next repeat native verification with non-ASCII project names.

b466608dd8cea398bbf5176465a374cd049ab8e1 — final project launch verification.
Built macOS Studio, ran studio_session including a UTF-8 project directory,
typechecked and bundled Studio web with 530 passing tests. Verified the
packaged selector and Place assets. The native controller harness selected
arena.json from examples/place, checked the scene argument and drove two
windows through reconnect and stop. Headless simultaneous groups passed.
No manual UI click test. Only regular Place JSON files are supported.
Next verify Linux and Windows, capture the UI, run the main gate and publish.
