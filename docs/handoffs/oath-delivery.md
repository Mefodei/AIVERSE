# OATH · 5.2.0 · A4

[Stages and acceptance](../gameplay/mechanics-5.2.md). Extend the existing
tag-conditions package. Model active obligations in one optional ECS
component per bearer. Reuse tag predicates. Compute reward tags from
active entries. The existing host owns damage calculation, equipment
success and modifiers. Keep no parallel buff stack. No feature-manifest
prerequisite is needed for the existing tag predicate header.

First implement acceptance, conflicts and a bounded per-tick transition
for committed, attempted and forced item actions. Then check revocation,
ordering and a single breach consequence under restore and replay. Later
work includes native hosts, game authoring, Studio, MCP, network checks,
performance, visual acceptance and publication.

## Native lifecycle · 2026-12-20

[Focused Mac evidence](../agent-handoffs/oath-initial.md) covers admission,
violation, consequence ordering and removal of the oath reward. The native
fixture also restores the bearer immediately before a breach. Real host
equipment events, effect dispatch and release acceptance remain open.

## Confirmed consumption

Bind forbidden use to an authorized inventory removal, settle only matching committed results and dispatch the breach once. Verify rejected and forced requests, interleaved commands, two adapters and rollback.

## Host integration checkpoint

Bind equipment to committed inventory results, including failed and forced actions and once-only revocation. See [host checks](../agent-handoffs/rules-host-520.md).
