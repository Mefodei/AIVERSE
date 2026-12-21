# NEXUS · 2026-12-20 · 5.2.0 · Q3

Branch feature/aiv520_nexus from eef0da6d26a079655aa55a40acb3ca79723c0ee7.
The version already tracks gameplay/nexus in progress.
Owner gameplay. See docs/handoffs/nexus-delivery.md and docs/features/nexus.json.
No implementation or format changes yet. Runtime tests and CI NOT RUN.
Next implement the opt-in single-event split and test the queue invariants.

Stage 0 commit 7d1539226a012a14b5d51c1164cb301aad27fa23 adds the delivery record, manifest,
this handoff and docs/agents/feature-policy.json. Catalog queries confirmed
aiverse-ecs-impact-damage. python3 tools/agents/check_feature.py docs/features/nexus.json
and git diff --cached --check passed. No runtime, save, network or ABI changes.

## Stage 1 · 2026-12-20 · local only

Code 0d1d88c7a25bef96b21a776249cd5802b02819cf on feature/aiv520_nexus.
The local 5.2.0 roadmap commit is the base. The first attempt to advance
the worktree was blocked by sandbox Git metadata permissions. After the
successful fast-forward, the roadmap assertions and manifest checks passed.
No changes to main, release branches or tags.

- engine/mechanics/EcsDamageSystems.h extends ecs-impact-damage 0.2.0.
  NexusDamageLink, nexusDamageAccess and enqueueNexusDamage stage an ordered
  pair in DamageQueue. A single event follows at most one edge. Reciprocal
  links do not recurse. Rounding stays on the primary. A recycled peer
  index cannot absorb damage. The transfer conserves requested damage
  before mitigation. The existing resolver owns authoritative HP writes.
  Queue v1 and legacy entry points remain compatible. The optional link
  has schema 1 and needs explicit wiring in each host's archive and hash.
- CMakeLists.txt, tests/libraries/CMakeLists.txt and
  tests/libraries/nexus_damage_tests.cpp register the same test. The root
  links the package, the standalone runner exercises its inline API.
  libraries/catalog.json, skills/gameplay/aiverse-ecs-impact-damage/SKILL.md,
  tools/skills/catalog.py and generated skills/catalog.json update routing.
  docs/ecs-mechanic-composition.md includes a usage example and exemptions.
- [Mac commands and tested SHA](../evidence/nexus-one-hop.json) and
  [results](../evidence/nexus-one-hop.log.txt). Debug standalone target
  aiverse_nexus_damage_tests via ./run-tests.sh --no-build --build-dir
  "$B/standalone" --filter '^library_nexus_damage$' passed 1/1. ASan and
  UBSan passed. Clang integer HP/queue regression passed. Catalog checks,
  strict skill audit and routing tests passed. python3.12 -B
  tools/layers/check_layers.py and python3.12 -B tools/agents/audit_compliance.py
  --base 5.2.0 --allow-partial passed. Focused coverage only.
- NOT RUN full Mac quick, root engine build, cross-host and template tests,
  network replay, standalone exports, Studio/MCP, platform matrix or CI.
  No host automatically opts in. No integration or publication requested
  from this worktree. The version roadmap remains in progress.

Next add stable event identity and bounded multi-hop routing. Test
three-way cycles, repeated deliveries and conservation after rollback
before expanding to other channels. Keep a single health writer.

## Stage 2 · 2026-12-20 · Q3

Code 8802ad6a50834c362d55e6801a7bf2a195394b46 on feature/aiv520_nexus.
Fetched origin/5.2.0 at eef0da6d26a079655aa55a40acb3ca79723c0ee7.
engine/mechanics/EcsDamageSystems.h adds routeNexusDamage, nexusRouteAccess
and the versioned NexusDamageCursor resource. Preserve a single positive
monotonic event stream per World across producers. Out-of-order packets
must be sorted by the authoritative host before delivery. A rejected
event leaves the cursor and queue intact. Up to eight edges are followed
in sequence. Stale and cyclic edges keep the residue at the last unique
receiver. The queue v1 bytes and unsequenced one-hop API remain compatible.
No automatic activation. Save the optional cursor with the ECS rows and queue.

Updated docs/ecs-mechanic-composition.md, libraries/catalog.json
(ecs-impact-damage 0.3.0), skills/catalog.json and
skills/gameplay/aiverse-ecs-impact-damage/SKILL.md. Scope, evidence and
remaining work are tracked in docs/handoffs/nexus-delivery.md and
docs/features/nexus.json. See tests/libraries/nexus_damage_tests.cpp.

[Mac reproduction commands and SHA](../evidence/nexus-routes.json) and
[results](../evidence/nexus-routes.log.txt). Built aiverse_nexus_damage_tests
in the standalone Debug tree. ./run-tests.sh --no-build --build-dir
"$B/standalone" --filter '^library_nexus_damage$' passed 1/1. ASan and
UBSan passed. Verified 18+9+8 on a ring, capacity rejection, 100% links,
generation recycling, capped paths at maximum signed damage, archive
restore, delivery after queue drain, COW and deep rollback. Clang HP/queue
regression, both catalog checks, routing tests and strict skill audit passed.
The prior one-hop report remains historical. This stage supersedes it.

CI status unknown. Mac quick, full host saves, network transport, graphics,
Studio/MCP and non-Mac targets NOT RUN. No release or main integration.
Next stage independent movement intent through the locomotion owner,
then impulse and heat through their respective owners.

## Stage 3a · 2026-12-20 · Q3

Code 309a166179a969ebef68191f08feef435e4f9bfd on feature/aiv520_nexus.
engine/mechanics/EcsLocomotionSystems.h adds an opt-in NexusMotionLink
within the existing ECS motor. A guard can follow another entity's issued
movement wish while retaining its own speed, jump, contacts and local
intent. Reciprocal links read the original wishes. An invalid or stale
source falls back to local intent. No body, pose or HP state is mirrored.
Use the same input frame on both ends. No platform input path changed.

The new link exposes schema 1. Hosts own persistence registration and legacy
migration. No global IDs or save formats changed. The two test modules in
tests/libraries/nexus_channels_tests.cpp use local test layouts in the
standard native registry. CommandHost submits a semantic command. PatrolHost
starts from its own AI wish. Both use the same movement, route and HP
systems. The 20 damage hit applies 15 to the leader and 5 to the guard.
After queue drain the duplicate does nothing, and unlinking motion leaves
the next shared hit intact. Both hosts match after COW and deep rollback,
Simulation byte saves, load and continuation. The fixture checks access
discovery, invalid input, reciprocal links and index recycling.

Updated root and tests/libraries CMakeLists.txt, libraries/catalog.json
(ecs-locomotion 0.2.0), skills/catalog.json, skills/gameplay/aiverse-ecs-locomotion/SKILL.md,
docs/ecs-mechanic-composition.md, docs/agents/feature-policy.json,
docs/features/nexus.json and docs/handoffs/nexus-delivery.md.

[Mac commands and tested SHA](../evidence/nexus-movement.json) and
[results](../evidence/nexus-movement.log.txt). Configured tests/libraries
Debug and built aiverse_nexus_channels_tests and aiverse_nexus_damage_tests.
./run-tests.sh --no-build --build-dir "$B/standalone" --filter
'^library_nexus_(channels|damage)$' passed 2/2 on x86_64. The first legacy
locomotion link tried arm64 against x86_64 objects and failed. Matching
the standalone architecture fixed it. The original locomotion cross-host
test and integer HP test passed, as did catalog checks, routing, strict
skill audit, python3.12 -B tools/ecs/check_ecs.py . and
python3.12 -B tools/layers/check_layers.py.
The legacy linker then warned about the older deployment target. Matching
15.6 and requiring an empty linker log resolved it before recording evidence.
An independent arm64 clang++ -std=c++20 -fsanitize=address,undefined
-fno-sanitize-recover=all -I. -Ilibraries/include build of
tests/libraries/nexus_channels_tests.cpp with engine/sim/Simulation.cpp,
engine/core/Fixed.cpp, engine/core/FixedMath.cpp, engine/data/Json.cpp
and engine/data/JsonCompose.cpp passed without sanitizer diagnostics.

Mac quick, network transport, application hosts, editor tooling, root CMake
build and other platforms NOT RUN. CI unknown. No release integration.
Next wire impulse through the owning body system, then thermal exchange
through the heat owner. Add independent channel tests before combining
with CHRONOS. No changes to those packages in this stage.

Hand back Q3 NEXUS for integration after stage 3a. Physical impulse and
heat require coordination with their state owners, and CHRONOS has an
independent release branch under development. The next assignee should
reuse the adapters above and add channel-specific fixtures. This frees the
active slot for A4 OATH without claiming completion or release readiness.

## Box3D impulse · 2026-12-20

Code e77d5e09e2aa84f2c1ed560b6a2231a02a8179ca on feature/aiv520_nexus.
engine/physics/NexusImpulse.h adds a one-hop opt-in pre-step share
through Scene::applyImpulse. The resolver binds a live entity to its Scene
handle. Only the dynamic partner receives a share. The primary keeps the
remainder and stale or aliased peers keep the event local. Register the
schema 1 link and cursor with the host and rebuild handles on load. The
contact fixture does not restore a full physics world.

tests/physics/nexus_impulse.cpp and CMakeLists.txt add physics_nexus_impulse.
Compiled vendored Box3D Release for arm64. The first debug consumer failed
to link b3InternalAssert. Matching NDEBUG and the deployment target fixed
the link. The direct Clang ASan/UBSan consumer passed with Scene and
Character, including unequal masses, reciprocal links, a real wall contact,
stale generations, cursor round trip and invalid input. CTest NOT RUN.
Skill and library catalogs, strict skill audit, ECS and layers passed.
See skills/gameplay/aiverse-physics/SKILL.md, docs/ecs-mechanic-composition.md,
docs/features/nexus.json, docs/agents/feature-policy.json and
docs/handoffs/nexus-delivery.md. Next connect the heat owner and test the
combined hit and linked action case with CHRONOS.

[Commands and revision](../evidence/nexus-impulse.json) and [Mac results](../evidence/nexus-impulse.log.txt).
Full merged-tree Mac quick, client deployment, networking, MCP and Studio,
web demos and other platforms NOT RUN. CI unknown. No release integration.
Hand back for the next milestone on the in-progress roadmap.
