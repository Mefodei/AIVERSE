# Studio Hierarchy group operations

Owner Studio. Branch codex/terrain-season-hardware-50-1217 updated to 1747cd4b49 before implementation.
No competing worktree changes in HierarchyPanel, hierarchyFilter or StudioSession.
The feature record is docs/features/studio-hierarchy-groups-50.json.
The [workflow](../handoff/studio-html5/hierarchy-groups-50.md) describes the user-facing behavior.

## Stage 1 — e703f363b8dfd6f2a082626980ec3a589ad47db7

StudioSession.cpp and StudioSession.h under apps/studio-native resolve all IDs
before one EditorWorldEdit commit. StudioHost.cpp classifies the mutation.
apps/studio-web/src/panels/HierarchyPanel.tsx and hierarchyFilter.ts reuse
the shared reference drag and InputFlow widget-selection owner. No change
to the runtime or shared map format. Registered one in-progress roadmap
item, feature policy and the Hierarchy inventory reference.

[Web evidence](../evidence/studio-hierarchy-groups-50-web.json) reports TypeScript
and Vite success, 542 Web passes with 5 skips, Python tooling 76 passes with
1 skip. Structural manifest validation succeeded. The native rebuild is in
progress. Next run apps/studio-native/tests/StudioSessionTests.cpp and the
Road Circuit scenario in tests/studio_plugins/hierarchy_groups.py via
project_compatibility.py --hierarchy. Physical drag, platform interaction
and merged-tree acceptance remain open.

### Initial native failure on e703f363b8dfd6f2a082626980ec3a589ad47db7

The focused run stopped on an expected refusal. A diagnostic copy identified
entity:0 as the accepted ID. The fixture omitted Transform so the canonical ID
was ordinal, despite the entity's name. Review also exposed that the group
projection excluded such ordinary rows. Retest both forms with the same map.

## Stage 2 — b63b03da9d34eefb85fe134f1a50176717ccee72

StudioSession.cpp now projects predicates to ordinary ordinal rows as well
as stable IDs. StudioSessionTests.cpp covers both. The focused case passed
on the revised source. The first full studio_session run then failed at
humanCreatorPreview. CMake had an empty compiler_depend.make and retained
an old StudioHumanCreator object despite the StudioSession layout change.
Recompiling its consumers without source edits restored the full suite.
When sharing a cache check header dependencies and rebuild stale consumers.

[Native evidence](../evidence/studio-hierarchy-groups-50-native.json)
records --hierarchy-groups, studio_session, studio_panel_input and the MCP
registry audit on Mac Debug. The audit verifies the existing entity_update
and editor_select registrations. It does not expose a new public batch MCP
command. Next run the Road Circuit WebView check after Studio links.

## Stage 3 — 964cf9ede66c3761f9bb11ea649b6e86672ad01a

The first Studio link referenced the old Simulation constructor in the
cached actor/client.cpp object. Recompiling the consumer without source
edits fixed the link. The [Mac WebView run](../evidence/studio-hierarchy-groups-50-road.json)
passed twice on a disposable Road Circuit copy with a clean profile.
Run tests/studio_plugins/project_compatibility.py with --studio, --mcp,
--template pointing to the road_race template and --hierarchy. Its trusted
fixture invokes the actual controls in the linked host. Two of five rows
followed hide and lock, regained visibility and picking after reassignment
to Neutral, then changing driver to truck_red updated Inspector and selecting
all matching objects selected both trucks.

No physical drag or keyboard rebind was automated in the WebView. Rules
navigation was checked for menu presence only. No Windows or Linux GUI run
or large-scene benchmark. Keep the inventory partial pending remaining host
checks, the merged-tree Mac gate and release integration.

## Stage 4 — 653d89297158248b40ed0e70fbb8697de5637718

Integrated c5df5a0770 locally after the Hierarchy stage. Rebuilt the
aiverse_studio_metal_lighting_tests target on Mac, then ran the two
[Metal CTest cases](../evidence/studio-hierarchy-50-metal-utf8.json).
studio_metal_lighting and studio_scene_utf8_labels passed. No other
platform or broader merged-tree gate is implied by these two checks.
