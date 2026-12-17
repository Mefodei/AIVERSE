# E2 Encounter casts

Base c5df5fce49ae844132cf809607ff217afb17d75d. Roadmap, manifest and delivery
are coordinated by the integrator. Follow E2.2 with one local ECS entity per
attack in the registered EncounterCasts resource. Attack lifetime can exceed
caster lifetime. Preserve t.id order, AVS5 and old checksums. Verify source
death, overlapping attacks, slot reuse, restore and rollback. No tests yet.

Stage 5632cd4d852d334605c223d117966a36b1e8e1e0. engine/game/Encounters.h and
Encounters.cpp give each attack a local, generation-checked World entity.
EncounterStore now owns only schedule and nextCast. EncounterCasts stores
one World and its ordered handle list. Casting never allocates a simulation
unit ID. Hit resolution reads the initial batch and reacquires the cast after
callbacks. EncounterCastArchive.h streams fields in ascending t.id exactly
as before, and preserves packed source identity across source death. The
private slot IDs do not appear in gameplay, save data or Lua.
GameCoreAccess.cpp declares the resource alongside the encounter store and
for Lua and ability users. DirectControl.cpp, EncountersApi.cpp and
engine/view/game/EncounterDecals.cpp read the same ordered handles.
GPU-TWIN and SIMD exemption covers identity, lifetime and archive handling.
Telegraph geometry, strike logic and decal algorithms are unchanged.

tests/game/encounter_cast_pool.inc is registered by tests/tests_encounters.inc.
Before the last guard against exhausted nextCast IDs, the focused test passed
31 checks per mode on Mac arm64 under ASan and UBSan. Both client and disabled
encounter translation units passed syntax checks. Record final source checks
and rerun the encounter suite on the integrator's updated game build.

Verification at d8cb78c4c830620b36883f3031913ac7431ef8b4 in
docs/evidence/ecs-e2-casts-1217.json with adjacent log. Use D for scratch
and SDK for the Emscripten root. Mac arm64 ASan/UBSan 31 checks in each
numeric mode passed. Cases cover three active attacks, caster death with
both cancellation policies, ordered removal, generation reuse, legacy bytes
and hash, malformed IDs and archive truncation, restore and COW rollback.
Mac and wasm32 warning-as-error syntax passed six translation units
including engine/game/disabled/Encounters.cpp. Mac also checked
tests/tests_gameplay_kits.cpp. Script registration audit and ECS zero
findings passed. No linked full game, actual GPU capture, CI or production
platform tests in this branch. Integrator to run the encounters tests.
