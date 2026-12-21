# FORENSICS · 2026-12-20 · A4

feature/aiv520_forensics from origin/5.2.0 eef0da6d26a079655aa55a40acb3ca79723c0ee7.
Gameplay area A4 follows the OATH hand-back fd84cf20c8.
See docs/handoffs/world-processes-stage-forensics.md and docs/features/forensics.json.
Next implement private trace capture and scoped testimony with the existing owners.

Stage 0 fd4d210fa5c58aeb7c564c0c4030780d479d23b0. Updated docs/devlog/systems.json,
docs/devlog/live/site.json, docs/agents/feature-policy.json and records above.
python3.12 -B tools/site/build.py feed regenerated 24 files. Site check
passed 320 entries and python3.12 -B tools/agents/check_feature.py
docs/features/forensics.json passed. Runtime tests and CI NOT RUN.
No API or save changes.

## Trace and testimony · 2026-12-20 · A4

Code 25439a599d07cd1138e6a5f47b1cbaccdec4d533 on feature/aiv520_forensics.
libraries/include/aiverselib/world/SocietyForensics.h adds a private
history for each item and a separate set of independent accounts.
IMPRINT provides trace samples and SOCIETY controls permitted knowledge.
Give each account a unique reserved topic in the host. A repeated rumor
cannot compound the original claim. Only a scoped assessment for a known
incident and suspect may go to the authenticated viewer. Never send
unfiltered entries or share the underlying custody chain with the client.
When either 16-entry record fills, the host must handle the rejected append.
The native io fixture does not change any existing host save schema.

See docs/ecs-mechanic-composition.md for usage, skills/world/aiverse-society/SKILL.md
for the recipe, tools/skills/catalog.py and skills/catalog.json for routing.
CMakeLists.txt and tests/libraries/CMakeLists.txt register tests/libraries/forensics_tests.cpp.

[Commands and revision](../evidence/forensics-native.json) and
[results](../evidence/forensics-native.log.txt). Built aiverse_forensics_tests
with tests/libraries Debug. ./run-tests.sh --no-build --build-dir
"$B/standalone" --filter '^library_forensics$' passed 1/1 on Mac x86_64.
The arm64 ASan/UBSan fixture passed. Scenarios include a planted item,
stale references, a secondhand claim, restricted disclosure, an alibi,
serialization and rollback. Catalog checks, routing, strict skill audit,
python3.12 -B tools/ecs/check_ecs.py . and python3.12 -B tools/layers/check_layers.py passed.

Hand back A4 for later integration. Inventory, travel and network adapters
are pending. Next connect authoritative transfers and server-filtered
queries in two hosts and verify redaction across reconnect. Mac quick,
host saves, actual network replay, MCP/Studio, graphics and other platforms
NOT RUN. CI unknown. Keep in progress on the roadmap.

## Viewer projection · 2026-12-20

Code 50b0d8309572909cd4e01588d0d4121ae02ed38d on feature/aiv520_forensics.
libraries/include/aiverselib/world/SocietyForensics.h adds a schema 1
public archive. investigationUpdate evaluates a host permission predicate
and sends only public refresh sequence and counts. applyInvestigationUpdate
replaces an InvestigationView on a newer valid refresh. Session identity
and cadence are host obligations. Reconnect starts a separate stream.
No full trace file or case key appears in the 11-byte update.

tests/libraries/forensics_tests.cpp passed library_forensics 1/1 in Mac
Debug, and a direct Clang ASan/UBSan run. A revoked view clears immediately
and a late update cannot restore it. Checked equality of denied, unknown
and uninformed payloads before and after the hidden alibi. Tested malformed
input, stale and duplicate updates, reconnect through a fresh local view,
save and rollback. Both catalogs and strict skill audit passed.
See docs/features/forensics.json, docs/handoffs/world-processes-stage-forensics.md,
skills/world/aiverse-society/SKILL.md and docs/ecs-mechanic-composition.md.
Next wire the inventory and the host's authenticated session layer.
The reconnect fixture exercises local bytes without a live transport.

[Commands and revision](../evidence/forensics-view.json) and [Mac results](../evidence/forensics-view.log.txt).
Full merged-tree Mac quick, client deployment, networking, MCP and Studio,
web demos and other platforms NOT RUN. CI unknown. No release integration.
Hand back for the next milestone on the in-progress roadmap.
