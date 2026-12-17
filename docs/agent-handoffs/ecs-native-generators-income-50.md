# E4 Typed scaffolding and Income

Base 4dc8aaa2c9917241579f963afc2c5c17be6fb345, ecs-only-migration.
Integrator owns delivery, manifest and roadmap. Use NativeSystem::encoded for
the strict schema scaffold. Offer opt-in typed Income while keeping LivePatch
logic, Lua twin and ABI 3 side module on the existing compatible factory.
Check canonical wire data, guard refusals and generated builds.

Stage c7ac451cf84bafa221c2122625b0c96c0a640dfe on codex/50-world-processes-planet-perf.
tools/libraries/native_codegen.py builds NativeSystem::encoded with a typed
State resource, no idle tick and no legacy store. Existing command codecs and
offline migration helpers stay available. Tests in tests/libraries/toolkit_tools.py
compare the legacy byte stream and reject non-canonical or invalid restores.
tools/agent_bridge/native_module.py keeps its arbitrary LOGIC regions, cfg.*
live edits, twins and NativeState contract. Its help points to the typed tool.

examples/native/income/Income.cpp shares validation and grants. Choose either
createTypedIncomeModule via ENTRY (NativeSystem::ported, pinned amount and
resource) or the default createIncomeModule (LivePatch, existing Lua twin,
modTwin and ABI 3 side module). Only one owns state in a match. Native.cpp,
NativeLua.cpp, ABI descriptors, example registration, Lua and LivePatch
guards are unchanged. GPU-TWIN and SIMD exemption covers only factory
registration, archive codecs and scalar configuration. Grant logic is shared.
See docs/native-toolkit.md and docs/native-modules.md.

Mac arm64 generator checks passed including an external CMake object build.
11 LivePatch generator tests passed. Direct Income codec checks linked the
real factory in both numeric modes. The wasm side module exported
aiverse_native_module_abi_v1. CMakeLists.txt adds Income.cpp to the existing
native_system target. tests/game/native_system.cpp passed syntax only. Its
new dual-simulation case covers both directions of hot-code refusal, ordinary
code offers, typed Lua refusal, per-tick checksums, byte equality, fresh load
and mismatched configuration. The integrator runs this linked target after
the full game rebuild. No browser code swap, device, CI or release here.

Verification at `2a77a28b5bfffac5ee239c6940ab72d7bfa065cc` is recorded in
`docs/evidence/ecs-e4-income-1217.json` and `docs/evidence/ecs-e4-income-1217.log.txt`.
Both numeric modes passed the independent Income settings, bytes, hash and refusal checks.
The side module linked and exported the ABI entry point. The generated external native build,
11 bridge tests, ECS scan and numeric debt check passed. The linked simulation integration
test remains with the merged build owner. Browser hot swap was not exercised.

### Integrated Income failure on b536790ccebb0becf990a131598ea26a84d713f3

The focused Mac CTest run against 4eb594bf5f binaries passed 12 of 13.
native_system stopped at tests/game/native_system.cpp line 88. The raw
trace has local paths and remains private. On the original empty map the
player was alive at tick 0 and eliminated by tick 1. Stock stayed at 17
through tick 20. The same test with one owned pawn kept slot 1 alive and
stock reached 19.5 by tick 1. It passed the remaining save and access checks.
Use a surviving player and assert exact income at both scheduled ticks.
No runtime behavior change is needed.

### Surviving Income fixture, 0cdc12e7dd3440520166b3032d2f6123648360f4

tests/game/native_system.cpp gives slot 1 one pawn and checks the exact
balance after every step through both grants. The isolated executable
uses the current test source with flags and unchanged engine libraries
from 4eb594bf5f. docs/evidence/ecs-income-surviving-player-50.json passed
both adapters, byte equality, load and rejected swaps, and the rest of the
native_system suite. The already running Mac quick has the original test
binary. Repeat the merged-tree gate with the corrected source.
