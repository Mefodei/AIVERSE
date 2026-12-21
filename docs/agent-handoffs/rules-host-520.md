# Rule hosts · 5.2.0

Branch feature/aiv520_rules_host starts at
5aa63c4ea151d1dcf14af63e6e1d81c7af050ac7.
Scope is the four gameplay checkpoints in [the plan](../gameplay/mechanics-5.2.md).
Reuse the existing heat, inventory, equipment, IMPRINT, gate and navigation
owners. Bind only trusted host actions, keep state in ECS and run the
native Simulation consumer in both numeric modes. Deployment, authoring
and live network checks remain open.

## Native barriers

Stage d339bd50d6c6dfeba5741cc14bcf53afdb5d02f3.
[Exact commands](../evidence/rules-host-520.json) and
[results](../evidence/rules-host-520.log.txt). Header paths are relative
to libraries/include/aiverselib. Host permissions, stable event sequencing
and catalog bindings remain server responsibilities.

- NEXUS, mechanics/NexusHeat.h. At most one explicit pulse for the network
  on a heat tick. An authorized share goes to a reserved second device.
  Preserve signed energy before the existing room-capacity division and
  temperature limits. Use the existing heat owner for ordinary ticks.
- OATH, systems/OathInventory.h and mechanics/EcsInventorySystems.h.
  InventoryOperation::Equip calls gameplay::equipItem with one stack unit.
  Bind a distinct request cursor to each bearer. Commit consequences from
  matching equipment and use receipts only after inventory settlement.
- FORENSICS, world/SocietyForensics.h. transferEvidence runs synchronously
  after IMPRINT at an ordered host boundary. Only an authenticated,
  uniquely bound single-unit inventory type can change bags and private
  custody together. Do not enqueue a second inventory action for the item.
- GLYPH, systems/Glyph.h. Resolve visibility before a resident opens a gate.
  Commit both signs only on a real transition. Recheck the speaker, seat
  and owner on execution. Keep monotonic command ids per speaker and
  globally ordered observations per notebook. Serialize grid edits.
- Package changes are scoped to libraries/catalog.json, matching skills,
  generated skills/catalog.json and tools/skills/policy_packages.py.
  See docs/handoffs/{nexus-delivery,oath-delivery,glyph-delivery,
  world-processes-stage-forensics}.md and docs/features for each manifest.

On Apple Silicon, compiled tests/libraries/rules_host_tests.cpp directly
with Clang C++20 and ASan/UBSan in both numeric modes. A real Simulation,
including command submission, runtime access auditing and ordinary/COW
snapshots, exercised each owner. Checked positive and negative heat,
stale generations, equipment rejection, forced and voluntary equip,
once-only consequence dispatch, spoofed custody, capacity rejection,
a planted item, private history, two notebooks, actual MapGrid paths,
redelivery after relock and archive round trips of equipment and cursors.
The direct fixed-mode regressions covered ECS inventory across two hosts,
OATH consumables, FORENSICS disclosure, GLYPH localization and NEXUS
movement. Initial direct link attempts missed supporting MapGrid,
sphere HPA, flow and Localization objects. Including those owners fixed
the links. Regenerated the skill index after a stale-catalog warning.
Numeric mode, ECS, layers, catalog, skill and four partial manifest
checks passed.

The version integrator owns CMake registration of rules_host_tests.cpp
against aiverse_game with libraries/include. This target contains MapGrid
and links aiverse_engine publicly. The integrator also owns the
gameplay.nexus_heat Exempt entry in
engine/compute/ComputeTwinCatalog.h. The standalone catalog guard still
reports this one new header until that row is added. No shared guard was
disabled. Next verify those registrations on the combined tree. This
stage covers opt-in adapters and a native host fixture. No shipping game
configuration or live client/server session was enabled. Full host save
registration, network transport, production deployments, Studio, MCP,
web demos, CTest, CI and merged-tree Mac quick remain open.
