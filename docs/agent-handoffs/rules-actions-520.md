# Workshop rule commands · 5.2.0

Branch feature/aiv520_rules_actions starts at 7f9be4534d160579fe18ef64a7ddc5c6c96b6b9b.
Extend [project bindings](rules-project-520.md) with authorized commands
for NEXUS, OATH, FORENSICS and GLYPH per the [plan](../gameplay/mechanics-5.2.md).
Exercise native GameCore damage, equipment, scoped disclosure and gate occupancy.
Verify no effect on maps without those commands, then save and restore
active state. The version integrator owns routing, project examples,
common catalog registration, CMake and combined acceptance.

## 2026-12-20 · b473e1afaff645a1f726ffd67168b4a8a18111e3

`libraries/include/aiverselib/mechanics/project/RulesActions.h` adds
`rulesAction`, `rulesActionAccess` and `installRulesActions` after
`installRules`. The dispatcher validates seat, tick, selector, target
encoding and duplicate identity before calling these functions. All five
actions require a matching native project_mechanics command definition.
No additional input resolver. GPU-TWIN and SIMD exemptions cover sparse
authorization, ordered owner calls and closing one-shot contact slots.

* `nexus_pulse` uses the selected unit and reciprocal map link. Split 20
  through the native NEXUS cursor and GameCore environmental damage.
  No interception of unrelated combat or client-provided damage.
* `oath_equip` offers one forbidden item while the vow is active. The
  Workshop owns its own equipment pool only when no external pool is in
  use. A bearer with an existing bag is skipped. Commit equipItem and
  settleOaths together. Effect 1 causes 10 environmental damage, 0 disables
  damage. Other effect IDs require another host policy and are rejected.
* `forensics_interview` asks the target witness for permissioned knowledge.
  SOCIETY applies trust and topic scopes through one tick of contact.
  Private custody and claim records stay in ForensicFile. No new incident
  is inferred from an interview. Existing Contact slots remain untouched.
* `glyph_learn` reads the next sign on the target gate. `glyph_toggle`
  resolves both signs through executeGlyphGate, including gate occupancy
  in MapGrid. Gates need one setup tick to finish opening.
* All targets and the NEXUS partner must be live, on the map, under the
  same player's control and within six horizontal map units.

The existing project settings and public bindings are unchanged. Active
maps opt into v1 project.oath.equipment, project.forensics.interview and
project.glyph.gate where applicable. These schemas supplement the existing
GameCore gate, NEXUS cursor, SOCIETY contacts, notebook and vow. Restore
into a simulation with the same map and command definitions. No migration
from other project configurations was tested.

### Verification

Ran `tests/libraries/RulesActions.cpp` directly against matching cached
GameCore libraries on Mac. Actual compile/link invocation below uses
`$dir` for the mode's cache and `$B` for the dedicated output directory.
Fixed used `opts=(-arch arm64)` and Float used
`opts=(-arch x86_64 -DAIVERSE_NUMERIC_FLOAT=1)`.

```sh
clang++ -std=c++20 "${opts[@]}" -g0 -O0 -ffp-contract=off -fno-fast-math -ffile-prefix-map="$PWD"=. -I. -Ilibraries/include -Wall -Wextra -Werror -pedantic tests/libraries/RulesActions.cpp -o "$B/rules-$mode" -Wl,-no_warn_duplicate_libraries -L"$dir" -L"$dir/engine/actor" -L"$dir/games/voxel-sandbox" -laiverse_game -laiverse_voxelgame -laiverse_actor -laiverse_vehicles -laiverse_roads -laiverse_lua -laiverse_net -laiverse_world -laiverse_engine -laiverse_pack -framework Foundation -laiverse_crypto -laiverse_zstd -laiverse_native_registry
"$B/rules-$mode"
```

Both modes passed before and after the code commit. A test NativeSystem
records each accepted request after Simulation submission, kCmdScript
validation and execution. Checked unrelated maps, preexisting equipment,
occupied slot, unknown effect, private or low-credibility testimony,
unauthorized and distant gates, unlearned speech and changed peer owner.
A 75/25 pulse reduced HP to 85 and 95, breach left 75 and 95, the second
pulse after reload left 60 and 90. Restored a locked gate and its blocked
cell, then unlocked it. Verified saved equipment, topic permissions, a
truncated save rejected without state change, equal resumed checksums
and access audit. Tests exercise the native API directly through a fixture
module. Duplicate wire handling belongs to the integrator's dispatcher.

Numeric mode, ECS-only, layers, four partial feature checks and privacy
scan passed. The isolated compute catalog check reports one missing
RulesActions.h exemption. Next add that entry, link the test to
aiverse_game and run the combined Workshop commands with replay filtering.
Shared catalog, CMake, client input and project files remain with the
integrator. CI, full Mac quick and web build NOT RUN for this scoped stage.
