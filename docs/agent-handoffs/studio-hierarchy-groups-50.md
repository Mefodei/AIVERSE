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

## Main working tree, map records and group commands

The integrator owns the final commit. Changes started at `8d99dcb7f6`. The current
native units and their tests were rebuilt against `ae10f3f9b64a1e49daecce1262afcdaaef357afd`.
No clean-tree acceptance report is claimed for a working diff.

- `HierarchyPanel.tsx`, `types.ts`, `locale.ts` add scoped group duplicate/delete,
  owner properties, map ID editing, named area, player, scenario and road commands,
  region painting and preview row options. Rows reuse the panel selection context,
  ordinary form controls, existing editor operations and document scopes.
- `StudioSession.cpp` validates all canonical map IDs before scoped batch edits.
  A partial duplicate (e.g. exhausted water surface IDs) aborts the compound edit.
  Entity renaming goes through `entity_update` after uniqueness and link checks.
  Scenario append, trigger ID collision checks and road removal share MapDoc undo.
- Rebuilt `StudioSession.cpp` and `tests/StudioSessionTests.cpp` in isolation from the
  native Studio target flags with the existing Debug libraries at `f37fff2d97`.
  Both `aiverse_studio_session_tests --hierarchy-groups` and the full session binary
  exited 0 on macOS, including stale group rejection, undo and redo, partial-copy
  rollback, map ID collision, trigger ID collision, scenario append and road undo.
- In an isolated Studio Web copy, typecheck, Vite build, 9 hierarchyFilter tests
  and all 552 `npm run test:web` checks passed without skips. The last native-only
  edits were tested by repeating both native runs. The manifest structure passed.
- `tests/studio_plugins/hierarchy_groups.py` extends the Road Circuit
  `project_compatibility.py --hierarchy` path. Both WKWebView passes are detailed below.

The first pass exposed visibility in Hierarchy only. See the second pass for
Scene rendering and keyboard commands. The prior evidence files describe
the previous stage. Refresh them from the landed tree before release acceptance.

## Main working tree, second pass at ae10f3f9b6

This pass extends the scoped group commands above. Both the first and second
Mac runs used a disposable Road Circuit project, an ad-hoc-signed host with
the rebuilt units, offline extensions and the packaged MCP executable. Run
`tests/studio_plugins/project_compatibility.py --hierarchy --packaged` with
the Studio binary, its MCP helper and the road_race template.

- The two WKWebView runs passed plugin activation, owner flags, assignment,
  change type, two matching objects, duplicating the neutral group (5 to 7),
  removing that group (7 to 3), and adding, copying and removing both a trigger
  and an area. The second host includes the shared Lua inspector changes.
- `StudioPanelInput.h` and `StudioPanelInputHost.h` resolve Rename, Focus and
  Duplicate for the Hierarchy command viewport. Existing bindings remain valid
  for other panels. The native panel input test passed focus loss, owner isolation,
  Ctrl and Cmd, rebinding and the existing pointer and MARKUP suite.
- `StudioHierarchyFrame.h`, `StudioSession`, `StudioHost` and `StudioScene`
  hand off immutable generated rows to renderer-owned models. Preview rows stay
  outside the authored map and picking targets. The full StudioSession binary
  and the focused groups case passed. A generated ECS row remained readable
  in an old frame after disabling display and was unavailable on a stale revision.
- `HierarchyPanel.tsx` now toggles generated objects in Scene. It uses the
  existing area picker, region brush and a scope-checked camera command for
  starts, waves, named areas, block entries and movement roads. InputFlow routes
  keyboard commands to the focused record. The first typecheck exposed different
  event unions in the bridge and adapter. Sharing the bridge type in
  `ui/panelInput.ts` fixed it. Repeated typecheck, Vite, 9 hierarchyFilter tests
  and all 552 Studio Web tests passed without skips.
- The builds use the compatible Studio cache and targeted replacements.
  These checks do not constitute a release build, a fresh clean-tree evidence
  record or a complete visual equivalence audit. No physical input injection,
  generated-model pixel comparison, large-scene benchmark or Linux/Windows
  verification was performed in this pass.

A third pass linked the concurrent Lua-inspector changes with a private copy
of the editor library, recompiling its journal consumers and affected Studio
objects. The focused hierarchy test passed. The full suite then failed at
the new Lua inspector publish assertion. The fixture had left the second object locked.
After restoring the intended unlocked state, the inspector owner confirmed
both the full shared StudioSession run and the focused hierarchy case exited 0.
The combined WKWebView recheck passed the Rules workflow, 52 window activations
without authored file changes, Play and FX on topdown_arena, pausing and stepping
from tick 13 to tick 14, device profiles, live selection, resume and stop.

The integrated 336d4b37e8 Metal test captured a 160 by 160 frame with generated rows visible and hidden. 346 pixels changed by over 12 in an RGB channel. The stale revision changed zero pixels and authored JSON stayed unchanged. The full StudioMetalLightingTests executable passed on the test copy.
