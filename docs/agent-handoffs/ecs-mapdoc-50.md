# E5.6 Map document roads and bodies

Base 1d52406d337e8f41e74884f907ccf2d019f8775c, ecs-only-migration.
Integrator owns roadmap, delivery and manifest. One document World with
ordered typed Entity lists. Keep old JSON, asset sidecars and history wire
format, and keep the simulator road graph and planetary geometry unchanged.
Validate copies, endpoint remaps, old maps, Undo/Redo and epoch-bound selection.

## Document ownership

3ae64a30fbe4bcd75a032c08a5344325f1bfc678 on codex/50-world-processes-planet-perf.
apps/editor/core/MapObjectRows.h and MapDoc.h use one document World and
two typed handle sequences. MapDoc.cpp, TerrainScatterOps.cpp, Workspace.cpp,
apps/editor/EditorWorld.cpp and apps/studio-native/StudioSession.cpp remove
handles and remap surviving endpoints in place. WorldInspect.cpp copies
body components to preview. Copy and move rebind both sequences to the new
document's World and issue a new stamp. Existing JSON, sidecars and history
streams still use the authored IDs and order. The C++ layout changed.
No positional MapData initializer was found in the repository. External
positional aggregate initializers and code assuming vectors may need changes.
GPU-TWIN and SIMD exemption covers document identity and editing only.

tests/editor/map_object_rows.inc registered by scene_entity_adapter_tests.cpp
passed 22 checks on Mac arm64 in a focused executable with MapDoc,
MapDocPlanet, MapHistoryPersistence, MapGrid, GameTerrainDetail, Json and
Fixed. Repeated under ASan + UBSan. Initial link omitted the two terrain
codecs. Initial Workspace syntax needed the CMake AIVERSE_BATTLE_OPS flag.
StudioSessionTests required initializer-list assignment and vector comparison,
now supported without a second data store. StudioSession syntax passed.
Remaining tasks are generation-safe selection, complete syntax checks and
integrated rebuilding. No public module ABI, MCP schema, input or UI styling
changes. No linked host or rendered frame in this stage.

## Document selection

d7d84fa3fc0afb94d9fde504e8f099fdd0a92120 on codex/50-world-processes-planet-perf.
apps/editor/Editor.h moves Selection to EditorSelection.h. EditorWorld.cpp,
windows/HierarchyWindow.cpp and windows/InspectorWindow.cpp use a document
stamp and a generation-bearing packed Entity ref. An index is only a hint.
A surviving selection resolves after endpoint removal. Replacing the document,
loading the same JSON, undo/redo and recycling a slot cannot transfer the old
selection to a different object. No event bindings, MCP schemas, JSON keys,
simulation projections or input handlers changed.

tests/editor/map_object_rows.inc ran linked with the real document parser,
writers and history. Mac arm64 ASan + UBSan passed 32 checks and the ECS
scan passed. See docs/evidence/ecs-e5-mapdoc-1217.json with adjacent log.
Use D for a private scratch directory on the designated volume. Apple Clang
-std=c++20 -Wall -Wextra -Werror -fsyntax-only passed for EditorWorld,
HierarchyWindow, InspectorWindow, SceneWindow, Editor and
tests/editor/scene_entity_adapter_tests.cpp. Generated aiverse_type_blocks.h
from the repository JSON using the same raw delimiter as CMake. Before
the ImGui-only selection stage the same syntax check passed MapDoc,
MapDocPlanet, MapHistoryPersistence, WorldInspect, Workspace with
AIVERSE_BATTLE_OPS, TerrainScatterOps, PlanetOps, StudioSession and
StudioSessionTests. StudioTerrainGeometryTests initially failed on the existing
line 100 jointPalette aggregate warning. Rechecked this TU, StudioPreviewSessionsGpuTests,
StudioHost and StudioScene with -Wno-error=missing-field-initializers. All four
compiled, with one warning from StudioTerrainGeometryTests only.

NOT RUN full editor/Studio launch, MCP registry and mutating UI calls, GPU,
persistent history file I/O or integrated CTest. Rebuild aiverse_editor_core
and consumers, including aiverse_editor, aiversemcp, aiverse_studio,
aiverse_editor_scene_adapter_tests and the Studio session and preview tests.
The integrator owns this merged-tree check. No CI or publication.
