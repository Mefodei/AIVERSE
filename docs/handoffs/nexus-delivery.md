# NEXUS · 5.2.0 · Q3

Follow [the implementation plan](../gameplay/mechanics-5.2.md) and
[feature manifest](../features/nexus.json). Owner is gameplay. Stage 1
uses the existing ecs-impact-damage package, which has no separate
prerequisite feature manifest. No changes to the health owner or
projectile order. Add one optional link per target and route original
events through the canonical queue. Conserve the raw amount before
mitigation, keep the remainder on the target, preserve shot credit and
reject insufficient queue space without a partial write.

The first slice needs a C++ focused test of rounding, generation safety,
cycle handling, queue limits, COW replay and archive consistency. Other
channels, multi-hop budgets, replay deduplication, Studio and MCP editing,
network and host integration, performance, publishing and acceptance are
outstanding. Do not mark the roadmap item done on a feature branch.

## 2026-12-20

[Stage 1](../agent-handoffs/nexus-initial.md) implements a one-hop shared
damage request and a typed archive field. The focused Mac test and
sanitizers passed. Host save integration and the remaining stages are open.

## Stage 2 scope

Keep the existing single-hop entry point for unsequenced producers. Offer
ordered producers a bounded multi-hop path with a World-owned delivery
cursor, no extra health state and no queue format change. A repeated event
must fail after a queue drain, load or replay. Restore both the cursor and
queue on rollback. Check reciprocal and three-way links, truncation,
capacity rejection, recycled handles and a full-share path.

[Stage 2](../agent-handoffs/nexus-initial.md) implements bounded ordered
delivery. The Mac fixture restores the link and the delivery cursor in
separate checks. Full host saves and cross-channel wiring remain open.

## Stage 3a scope

The recipient may copy an issued movement wish from another entity. Keep
the recipient's jump edge and collision samples local. Preserve its own
input for immediate fallback at unlink and on stale handles. The existing
locomotion policy still owns speed and the damage resolver still owns HP.
Exercise the two channels together in command and autonomous hosts with
access discovery, COW rollback and matching checksums. No hard dependency
between the locomotion and damage packages.

[Stage 3a](../agent-handoffs/nexus-initial.md) adds the optional motion
channel. The two-host Mac scenario verifies motion and damage together
through save, load and rollback. Other channel integrations remain open.

## Stage 3b · independent impulse channel

On the physics owner thread, split one live interaction between dynamic
Scene bodies. Validate a generation-safe mapping, handle stale peers, cap
the route to one hop and reject redelivery independently of the damage
cursor. Confirm momentum and contact using real Box3D bodies. Keep the
host's floating-point scene separate from deterministic gameplay.

## Host integration checkpoint

Share one heat event through utility-networks and protect the heat cursor independently of damage, movement and body impulse. See [host checks](../agent-handoffs/rules-host-520.md).

| CPU | GPU | Exemption |
|---|---|---|
| `aiverselib/mechanics/NexusHeat.h` | - | Ordered dispatch of a single pulse into the existing heat owner. Two endpoint checks and one state commit do not form a SIMD batch. |

Provide one HeatState resource and two reserved, zero-power devices with
no thermostat in separate rooms. Pass a per-tick network to stepNexusHeat
instead of another stepHeat. The host issues ascending ids per emitter.
Persist its generation-checked peer, share and cursor. A disabled or stale
peer keeps the full pulse local. A blocked source rejects the action.
Conservation applies to signed device energy before room capacity and
temperature clamping.
