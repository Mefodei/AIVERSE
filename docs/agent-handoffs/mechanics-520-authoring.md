# Workshop authoring for eleven mechanics

Recorded in `codex/aiv520_authoring_skill` from `origin/5.2.0` at
`3c3272df40`. This stage covers the Studio, MCP and GameCore workflow for
all eleven opt-in map components in the Workshop. Reuse the current owners,
commands and project module. No runtime, graph or build selection changes.

Before the stage, four manifests already documented native skill checks,
four referenced native recipes without acceptance and the three physical
components had no linked recipe. The plan is one discoverable workflow with
English and Russian routing, the existing owner skills and a real disposable
map edit. Check bounds, stale edits, undo/redo, save/reopen, the linked
GameCore consumer and all nineteen commands. Keep graph work separate.

## First recording · 484f079f90379b60981d6ec6b302cc56607d8b2c

The recipe in `skills/workflow/aiverse-project-mechanics/SKILL.md`,
routing, references, all README counts, MCP discovery and editor mutations
passed. The saved Workshop map reached the GameCore consumer.
The [first recording](../evidence/mechanics-520-authoring.json)
and [log](../evidence/mechanics-520-authoring.log.txt) ended with exit 134.
The shared action executable had changed after the preliminary pass and
required a graph absent from this branch. This run does not grant acceptance.

For a matching run, compile `tests/libraries/mechanics520_actions_tests.cpp`
and `examples/native/mechanics520/native/Workshop.cpp` from this checkout
in the dedicated external directory. Reuse only compatible read-only
GameCore archives and registration objects. The isolated action test then
passed. Next repeat the recorded checks with this executable. Mac quick
and live Studio were not run.

## Verification · 7978973f50390b1a29de63934995ca4e3024496a

The source from `484f079f90379b60981d6ec6b302cc56607d8b2c` is unchanged.
The isolated action test uses the same Mac arm64 Clang C++20 flags and
link inputs as the Ninja target `aiverse_mechanics520_actions_tests`,
with both its action test and Workshop objects compiled from this branch.
The separate output was written under `$BUILD_ROOT`. No shared binary
was replaced.

Use `skills/workflow/aiverse-project-mechanics/SKILL.md` and
`examples/native/mechanics520/README.md`. The table follows the eleven
components in the map and all nineteen commands in the rules. Start by
reading the current map and revision. Apply an integer patch to the live
workspace. Save and reopen before checking the next match through GameCore.
See `docs/gameplay/mechanics-5.2.md`. No new simulation, graph, runtime
library, CMake selection or UI implementation.

Search and plan use `tools/skills/catalog.py`, `tools/skills/intents.json`
and the generated `skills/catalog.json`. The nine README counts reflect
343 recipes. Before this addition the catalog had 342 and the badges said
341. The regression in `tests/skills/catalog_test.py` reads the real map
and command names and keeps surface parallax and folder creation distinct.

### Checks on Mac

See [recorded commands](../evidence/mechanics-520-authoring-verified.json) and
[results](../evidence/mechanics-520-authoring-verified.log.txt). The run used the isolated action executable and matching MCP and GameCore
binaries in `$QA_BIN` with this checkout as the engine root. Both maps
were copied to temporary projects for the MCP tests. No interactive access to Studio.

- Skill and library catalogs, 28 intents, strict skill reference audit,
  routing regression and nine README checks passed.
- The first registry attempt exceeded 30 seconds. The retry with the full
  engine root passed. The native MCP server returned the workflow first for
  Russian intent and English search on all eleven component IDs. Reading
  the recipe through MCP returned the checked-in text.
- The stdio test checked all eleven IDs, bounds, stale writes, history,
  deletion, save and reopen. A fresh GameCore match consumed the changed
  POLARIS setting of 123 N. The linked tests exercised all nineteen cards,
  duplicate and denied commands, 27 recorded actions, three active saves
  and 160 checksums across full and copy-on-write snapshots.
- The workflow has no runtime selection, so library isolation, exports
  and the broad library suite were not rerun. No new UI, devices, live
  Studio window, other platforms or Mac quick tested here. Previous Studio
  evidence is in `docs/handoff/studio-html5/mechanics520.md`.

Next integrate on 5.2.0 and refresh combined evidence. Graph acceptance
and other unverified dimensions remain separate. Only the skill dimension
is promoted by this stage. No release or publication claim.
