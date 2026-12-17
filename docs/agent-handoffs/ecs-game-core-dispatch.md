# Remove virtual game system and script adapters

Base 60d89b8406. E3/E4 continuation for the ECS migration. Replace GameHost
and ScriptHooks dispatch with the existing GameCore and ScriptEngine owners.
Keep the ECS data sources, command semantics, Lua behavior and serialization.
The integrator owns module dispatch, manifests, roadmap and the debt baseline.

## Delivery

Implementation ea54890a567eedd9e1aeaffd050ce922f9d87cb8 on
60d89b84065d4e25a9133865316ad4f700290701. Evidence 502c6a46bc2601d9497e7596ade0d314b237c87a
at docs/evidence/ecs-game-core-dispatch-645.json and .log.txt.

- Removed engine/game/GameHost.h (25 virtual declarations) and
  engine/game/ScriptHooks.h (4). The rules and script owners are GameCore
  and ScriptEngine directly. No substitute vtable or callback table.
- engine/game/GameCore.h retains the ECS GameState accessor, weapon damage
  query and bounty accounting unchanged. Its projectile initialization entry
  is public for existing arsenal and direct-control callers. The remaining
  overrides belong to GameModule. hostOf currently checks the concrete
  GameCore through the existing module API. The integrator will migrate
  this lookup with the other module consumers.
- engine/game/Script.h defines ScriptEngine without a scripting base.
  engine/game/Systems.h and the active and disabled implementations now
  accept concrete GameCore references. This covers Arsenal, Commerce,
  DirectControl, Driving, Encounters, Environment, FieldOps, GridFields,
  Progression, Prompts, Raid, Sensors and Traffic, including shared queries
  and helper headers. The comments in ModesData.h and RoutesData.h follow
  the new ownership. No algorithm, numerical policy, shader, serialization
  or new GPU exemption. No authoritative state moved out of ECS.
- This is an incompatible C++ ABI change. Rebuild consumers and external
  modules. Remove old host includes and use GameCore.h or Script.h.
  Forward declare GameCore in declaration-only code.

## Checks

Mac x86_64 Debug. B points to the read-only 0a52274acc Mac cache with
native sources verified against the base. H is the isolated staging directory
on the build volume. The evidence argv compiles or verifies hash-stamped
objects and relinks a local game archive and three registered tests.
All 124 game units, nine disabled adapter units and the four test inputs
compiled. Disabled modules were checked individually, without packaging.
script_data, native_system and aiverse_systems_engine_tests passed in
isolated CTest (3/3, 9.89 s). tests/game/script_data.cpp checks the concrete
type, ECS resource identity, named Lua veto and missing-veto fallback.

A separate local driver used tests/UnitTests.h with the original test
registrations from tests/tests_{direct_control,progression,encounters,
driving,arsenal,commerce,traffic,fields,fieldops,raid}.inc. Initial driver
attempts lacked shared helpers, platform and animation declarations and
the procedural animation link dependency. Including the same headers as
the test suite, unitNear and mechRoundTrip from tests/tests_mech.inc,
and linking the DirectControls object and models archive resolved these.
The driver used the newly built game archive. All 146 cases passed with
32703 checks, including paid bounty metadata and raid script vetoes.
This supplemental run is separate from the three CTests in the JSON.

Layers, twin inventory and genre registry passed. The ECS report identifies
40 virtual_sim occurrences in Native.h, Simulation.h and HostSystems.h.
The ordinary ECS guard still fails solely on the two removed counts (25
and 4). The integrator owns the baseline, manifests, module handoff and
combined rebuild. Check docs/features/direct-control-naming.json for
the retired header in changed_paths. No merged-tree Mac quick, platform
checks, SDK rebuild, CI or external publication in this stage.
