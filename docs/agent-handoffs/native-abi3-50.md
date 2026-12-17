# Native module registration and binary layout revision 3

Source 94c3fea2ed6e8a8671385852c40dff15c37df6c7 on the 60d89b8406 integration snapshot.
The two intervening Vulkan review commits d2eef0e03d and 4cf5d2721a contain a fixture
and its handoff only. The integrator owns public documentation, SDK packaging, shared
records and the replacement of Simulation::module() in tests.

- engine/game/Native.h, Native.cpp and NativeSystem.h register static logic and access
  declarations. NativeModule::bind<Logic>() supports NativeState in World. Logic supplies
  static setup, optional tickAccess and optional operations. Command filters, scene projections
  and live configuration support are inferred from the operations. NativeSystem factories
  register typed World resource operations directly. There is no module inheritance or RTTI
  dispatch. Resource persistence, store indices and wire format are unchanged.
- engine/game/NativeLua.h and NativeLua.cpp retain the C++ descriptor and replace the four
  Lua-capable operations. The twin VM is auxiliary. Match state stays in ECS.
- engine/game/NativeAbi.h and NativeHotReload.cpp retain the lookup export
  aiverse_native_module_abi_v1 so obsolete libraries get an explicit diagnostic before
  creation. ABI 1 and 2 require a rebuild against the 5.0 SDK after porting source.
  CMakeLists.txt and tests/livepatch/{native_hot,old_native_abi}.cpp exercise the refusal
  with aborting factories. Module version 2 of Pulse remains a valid ABI 3 library.
- Converted tools/agent_bridge/native_module.py, tools/libraries/native_codegen.py,
  tests/livepatch/generated, examples/native/income, game, world, ECS, script-command,
  environment and match-mode test registrations. The environment probe now reads the scene
  flag from ECS instead of mutating the module during setup.

## Mac checks

docs/evidence/native-abi3-mac-1217.json records fresh dynamic libraries for ABI 1, 2 and 3
loaded through NativeHotReload, 11 passing generator tests and syntax checks covering
13 translation units. The first manual syntax pass omitted Lua and template flags. Retrying
with the correct include path and definition passed. Compiling tests_editor.cpp exposed a
stale HookProbe construction, corrected before the recorded run. Separately,
python3.12 -B tests/libraries/toolkit_tools.py passed including external CMake compilation.

## Mac Debug integration

All four initial CTest cases passed. A second run on the identical code at
3147b890401b90b29a1fb80ada5b4202df7e82f1 passed all seven tests in
docs/evidence/native-abi3-ctest-mac-1217.json. This covers native_system,
livepatch_native, livepatch_lua_twin, livepatch_hot, ecs_ai_director_encounters_test,
ecs_native_unit_integration_test and region_gamecore_integration_test.
Run the recorded commands with T set to an isolated build workspace on the build volume,
T/build configured for the Mac test targets and T/native645 reserved for temporary outputs.
The merged Mac gate and release packaging remain with the integrator.
No CI, publication or external project changes.
