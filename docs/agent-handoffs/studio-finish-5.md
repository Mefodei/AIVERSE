# Studio 5.0 delivery, 2026-12-16

Resumed claude/project-thread-fqlwc9 at aae9f8f41b04867b33389adb09511e2230c1c8bb.
Sync 55ffc121a0a63562f2ab23daadd2bea4e72b0f81 incorporates fetched main
67f600ec70bdb2fa0ddcb474bcec596bf4272d1b. Preserved both sets of entries
in docs/agents/feature-policy.json and rebuilt docs/devlog/live/site.json.
tools/site/build.py check passed, 299 entries. No workflow changes.

## Plan before changes

Follow the Studio queue. Move the old topDown key to directControl for
manifests, composed rules and per-map patches, keep the 4.x import boundary
usable before review and verify the four catalog examples on disposable
copies. Keep simulation and input handling unchanged. Test the API contract
on the available desktop hosts and check the parity inventory before any
editor retirement. Native and Lua ABI work stays with E4. Use only the
two named public Mixkit fixtures and the official RTMPose-m Halpe26 ONNX
for the real-model check. Update the bilingual site with verified captures.
Parsing, project I/O and metadata only. No computational or gameplay changes.
No CI, publishing, devices, main integration or full Mac run.

## InputFlow follow-up before client edits

The required review of ClientDirectControl found that removing a context
still enabled hardcoded actions. Address the legacy-removal-5 fallback
item in the existing Units contexts, including the matching possession,
planet and touch branches. Keep published mapping IDs, authored action
names and simulation commands stable. Cover rebinding, omitted actions
and capture loss in enhanced_units_input_tests. No changes to ECS or Lua.

## 7a89f0f5b3063172f4b3677df36cf80ecae229c8

Migration and client stage. See engine/data/ProjectKeys.h,
tools/migrate/ProjectMigrate.cpp, engine/game/MapRules.cpp,
engine/platform/EnhancedInputPresets.h and apps/client. The reviewed
keys include settings, transitive rules and map overrides. Existing
descriptors retain comments and unrelated fields. Project keys are
normalized before mixing maps and base rules. Save formats and the
authority model are unchanged. No new bulk computation.

- ARM64 Clang project_migrate_test passed after limiting composition
  to candidates. The earlier unconditional parse broke an unrelated
  actor fixture containing a block comment. Executed the new mixed-map
  case from tests/tests_maprules.inc separately against MapRules.cpp.
  Unit routing and profile/schema round trips passed strict Clang.
  Fixed the initial test dereference after cancelAll cleared its state.
- MinGW linked x64 PE executables for the planner, plugin loader, op
  calls, frame policy and both fake DLLs. No Windows execution.
- Linux ARM64 GCC in a networkless test container passed the planner,
  CTest studio_plugin_loader and CLI migration of five real template
  copies. 108, 7, 11, 5 and 6 input files. Exactly three changes each
  and byte-stable second pass. The extended linked test failed to parse
  at tests/studio_plugins/project_compatibility.py line 283. Fix the
  missing quote and run standalone and linked acceptance again.
- 94 web tests and 77 Studio tool tests passed, with 51 old windows,
  5148 ImGui calls and no new native calls. Strict skills audit,
  340 skills, 26 intents, numeric debt and 219 twin records passed.
  Site feed and validation passed at 300 entries.
- docs/devlog/entries/2026-12-16-mimic-video-review.json and both
  captures use the isolated Mac Studio from studio-mimic-files-1216.md
  with real RTMPose-m Halpe26 on Mixkit 4855 and 32743 excerpts.
  Three poses each, twelve byte comparisons and three final stops.
  The initial large plugin response was unreliable. A repeat with
  8192-byte slices completed. No live input or device use.

The first Linux build exceeded the container memory budget. Reused the
objects with one job, GCC heap collection and a local precompiled header.
Omitted the separate player target. Full native host acceptance pending.
No CI, main or publish actions.

## Follow-up before the MCP fix

A linked Mac Studio run on 761ebe9b5683111acbfbea36cbf67e1a0656a1f0
reported a ready SpectraFX Graph v2 starter as an MCP failure. The
preview status always carries an error string. Restrict the transport
exception to typed preview status with an empty message. Verify a
rejected v1 load, a valid v2 starter, a step and a native JPEG readback
in the Game and Hierarchy parity run. No change to FX simulation.

## Linux WebKit dispatch before the GTK change

At 95aac54d6dbdc3db835a57f41944f15d51918dc2 the six Linux migrations
passed. On Play, native play_status confirmed the game was running,
but a reviewer plugin request timed out after 60 seconds. With the
same binaries except linux/Main.cpp, a default-idle GLib tick priority
let WebKit answer between slow frames. Keep the 16 ms interval and
the original timeout. Repeat all plugin and migration checks and the
two focused scenarios on software Vulkan. No renderer or binding edits.
