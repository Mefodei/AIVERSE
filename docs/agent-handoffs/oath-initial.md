# OATH · 2026-12-20 · A4

feature/aiv520_oath from origin/5.2.0 eef0da6d26a079655aa55a40acb3ca79723c0ee7.
Gameplay area A4 follows the written hand-back of NEXUS Q3 in 6b387b7f77.
See docs/handoffs/oath-delivery.md and docs/features/oath.json.
The existing tag-conditions package owns matching. No runtime changes yet.
Next add the authoritative oath lifecycle and a focused native test.

Stage 0 39b955848fbb6b95cab83af97d1b847eb4bcef23. Updated docs/devlog/systems.json,
docs/devlog/live/site.json, docs/agents/feature-policy.json and the records above.
python3.12 -B tools/site/build.py feed regenerated 24 files. Only the site
index changed. Site check passed 320 entries with no errors and
python3.12 -B tools/agents/check_feature.py docs/features/oath.json passed.
Runtime tests, CI and publication NOT RUN. No API or save changes.

## Native lifecycle · 2026-12-20 · A4

Code 2123fe098e1800f935266be8e01bf5f38e147c24 on feature/aiv520_oath.
libraries/include/aiverselib/systems/Oath.h provides the bounded OathState
component and acceptOath, settleOaths and oathRewardTags. The host resolves
entry tags and authoritative equipment facts. Up to four commitments
freeze their terms. Process one complete inventory event batch per tick.
Only committed equip or use actions count. Expiration takes priority over
breach, then cancellation. The transition returns a single consequence
per broken commitment for the host to dispatch. Removing a grant preserves
all independent sources. A versioned schema 1 io archive supports native
serialization and checksums. No existing game save schema changed.

The implementation extends tag-conditions 0.2.0. See libraries/catalog.json,
skills/core/aiverse-tag-conditions/SKILL.md, tools/skills/catalog.py and
skills/catalog.json. The public example is in docs/ecs-mechanic-composition.md.
CMakeLists.txt and tests/libraries/CMakeLists.txt register
tests/libraries/oath_tests.cpp. It tests a native arrow ward using the
existing HP helper. Actual built-in games do not adopt the ward automatically.

[Mac commands and tested SHA](../evidence/oath-lifecycle.json) and
[results](../evidence/oath-lifecycle.log.txt). Configured tests/libraries
Debug and built aiverse_oath_tests. ./run-tests.sh --no-build --build-dir
"$B/standalone" --filter '^library_oath$' passed 1/1. ASan and UBSan passed.
Covered conflicting entry rules, invalid attempts, forced actions, breach
and cancellation on one tick, exact expiry, bounded slots, use events,
overlapping effects, archive corruption, save/load and COW rollback.
Catalog checks, routing, strict skill audit, python3.12 -B tools/ecs/check_ecs.py .
and python3.12 -B tools/layers/check_layers.py passed.

Mac quick, native host adoption, master save integration, end-to-end inventory,
network replay, MCP/Studio, graphics and other platforms NOT RUN. CI unknown.
No release integration. Next use two hosts to wire confirmed item events
and effect dispatch, register OathState in the host archive, and verify
the action barrier on a real inventory. Preserve the active roadmap status.

Hand back A4 OATH for host integration. The remaining event and effect
adapters require a concrete host inventory and cross-module acceptance.
This frees a work slot for FORENSICS without marking OATH complete.

## Confirmed inventory use · 2026-12-20

Code 6b81a5a433fc43300f3026d2f422acc14cea7915 on feature/aiv520_oath.
libraries/include/aiverselib/systems/OathInventory.h ties OathUses on
the bearer to ordered inventory receipts. queueOathUse is for consumables
only. settleOathUses issues each breach once after confirmed removal.
Save at a completed barrier. The host still owns permissions, the catalog
mapping, equipment results and persistent consequences. Next add the
equipment owner and full host load/continuation checks.

CMakeLists.txt and tests/libraries/CMakeLists.txt register
tests/libraries/oath_inventory_tests.cpp. A first build without regeneration
could not see the new target. Reconfigured tests/libraries Debug. CTest
library_oath and library_oath_inventory passed 2/2. Audited adapters use
a submitted command and a bot. Checked rejected removal, forced use, two
commits separated by an unrelated request, revocation, effect multiplicity
and both ordinary and COW rollback. Both catalog checks and strict skill
audit passed. No sanitizer rerun for this stage. Updated libraries/catalog.json
(tag-conditions 0.3.0), skills/core/aiverse-tag-conditions/SKILL.md,
docs/ecs-mechanic-composition.md, docs/agents/feature-policy.json,
docs/features/oath.json and docs/handoffs/oath-delivery.md.

[Commands and revision](../evidence/oath-inventory.json) and [Mac results](../evidence/oath-inventory.log.txt).
Full merged-tree Mac quick, client deployment, networking, MCP and Studio,
web demos and other platforms NOT RUN. CI unknown. No release integration.
Hand back for the next milestone on the in-progress roadmap.
