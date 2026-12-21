---
name: aiverse-tag-conditions
description: Reuse AIVERSE C++ all/any/none tag filters, bounded-value conditions and OATH commitments for native game projects instead of generating duplicate gameplay algorithms.
---

# tag-conditions

Read `docs/gameplay-systems.md`, `engine/toolkit/Tags.h` and this package's catalog entry.

1. Resolve type tags using Rules.tagMask; reject unknown names with resolveTags. Keep type tags separate from status/dispel tags. Missing condition inputs fail closed. Built-in EffectDef target filters remain authoritative.
2. Prefer existing engine mechanics and data settings before custom state. Keep all new outcome-affecting data in NativeState; no mutable module members.
3. Read `Persistence.h` for reservation/sequence/pity/perception adapters. Use separate keys per subsystem and validate failed loads explicitly; never silently reset a corrupt save.
4. For scalar defaults read `docs/gameplay-settings.md`; use generated readGameplaySettings and systems/Configured.h. Do not invent engine game.json keys.
5. Follow `examples/native/libraries/SystemsConsumer.cpp`, `tests/libraries/systems_tests.cpp` and `systems_engine_tests.cpp`.
6. Run catalog/generator checks, library tests, engine integration tests and external native/export tests. Verify rollback for game-specific integration; do not mutate ECS while iterating.

Pure policies link `AIVERSE::lib_tag_conditions`; EngineMechanics/Persistence adapters require
`AIVERSE::lib_tag_conditions` and the normal game host. Commands remain the only external
simulation input. Presentation previews cannot authorize mutations. Keep docs, versions,
examples and tests synchronized; describe exact coverage instead of claiming a full new engine.

Build selection: `AIVERSE::lib_tag_conditions`; native OBJECT modules call
`aiverse_native_use_libraries(target tag-conditions)`. Only this header library and its
declared dependencies are selected. See `skills/catalog.json` for dependency and responsibility routing.

## OATH conditional grants

Include `aiverselib/systems/Oath.h` from the same package. Give each
participating bearer an OathState ECS component. Use acceptOath after
validating the command owner, entry tags and current equipment. Settle
one complete batch of up to 64 inventory outcomes per bearer per tick,
even when the batch is empty. Failed or forced actions cannot break the
oath. Expiration takes precedence over breach, then cancellation.

Use oathRewardTags after settlement and combine the result with external
grants. Dispatch only the returned breach consequences, once, in order.
Archive and hash OathState using its v1 io overload. Keep all item success
decisions and damage calculations with their existing owners.
See `docs/ecs-mechanic-composition.md` and `tests/libraries/oath_tests.cpp`
for a working arrow ward. Run CTest library_oath.

For consumables use `aiverselib/systems/OathInventory.h` with
`aiverse-ecs-inventory`. Bind OathUses to the bearer, queue authorized
uses through queueOathUse, and settleOathUses immediately after inventory.
Supply trusted tags and forcing policy from the host. Never treat a generic
removal as consumption. Check the return value, declare callback writes
and save after settlement. Run CTest library_oath_inventory.

## Host barrier

Attach `OathEquipCursor` and `InventoryEquipment` to an eligible bearer. Resolve the authenticated player, gear tags and forced changes on the host in `queueOathEquip`. Use a strictly increasing request id per bearer. Settle the inventory results once with `settleOathUses` for the whole tick. A failed slot check or forced equip never breaks a vow. Save at a completed barrier and include the cursor and occupied slots in the host snapshot and hash. See `tests/libraries/rules_host_tests.cpp`.
