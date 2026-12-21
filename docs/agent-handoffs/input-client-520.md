# Workshop command cards · 5.2.0

Base `3ee970e796`, branch `feature/aiv520_input_client`. Stage commit `65f88a7ce01be007043940a791ea5a72b71c6869`. Focused verification complete on 2026-12-20.

## Routing

The client reads the same command definitions and cooldowns as GameCore. Script hotkeys, competing visible HUD bindings and the built-in order shortcuts share InputFlow. The active page, selection, text capture and spectator state restrict dispatch. An eligible script retains first refusal. Key repeat cannot issue an additional card command. An existing Action or rebind survives a refresh.

After the card callback, immediate orders use the live selection. For a targeting order the client records the selection, waits for the mapped Select press or a single touch release and checks the selection again. Focus loss and touch cancellation disarm targeting. A stale selection, missing point, stale target, dead unit or foreign own-only target is rejected. Point coordinates use Q16 slots and entity arguments carry packed generations. The simulation sees only `kCmdScript` and performs authoritative validation.

## Changed paths

- `apps/client/ClientInputRouting.h`
- `apps/client/ClientScriptCmd.cpp`
- `apps/client/GameClient.h`
- `apps/client/GameClientInput.cpp`
- `apps/client/ScriptCommandInput.h`
- `tests/libraries/mechanics520_input_tests.cpp`
- `docs/agent-handoffs/input-client-520.md`
- `docs/enhanced-input-agent-handoff.md`
- `docs/gameplay/mechanics-5.2.md`
- `docs/features/polaris.json`
- `docs/features/resonance.json`
- `docs/features/umbra.json`

## Verification

PASS on Mac arm64 deterministic Debug. Compiled the new C++20 test with Apple Clang and `-Werror`, reused matching GameCore archives and the link line of `aiverse_mechanics520_actions_tests` with the test object and output replaced. Compiled and ran the existing units input test directly. Checked both client translation units with `-fsyntax-only -Werror` using the client compilation database and this stage's sources. An initial const-world error was fixed using read-only component access. Both translation units passed on rerun. Three feature manifests passed structural validation.

Reproduction after the integrator registers the test with `AIVERSE::gameplay_native`, `aiverse_game` and `AIVERSE::InputFlow`

```sh
cmake --build "$BUILD_ROOT" --target aiverse_mechanics520_input_tests aiverse_enhanced_units_input_tests --parallel 2
"$BUILD_ROOT/aiverse_mechanics520_input_tests" examples/native/mechanics520
ctest --test-dir "$BUILD_ROOT" -R '^library_enhanced_units_input$' --output-on-failure
python3 tools/agents/check_feature.py docs/features/{polaris,resonance,umbra}.json
```

The existing Workshop rules have no hotkeys. The first run starts at the HUD callback boundary and confirms targets with normalized touch events. The second adds keyboard defaults in memory and rebinds one script key and Select. Both runs verify acceptance of all 19 distinct cards and ECS effects for the magnet, shadow and resonator. Additional checks cover captured and canceled events, held keys, shared shortcuts, page changes, disabled contexts and rejected targets.

NOT RUN for rendered HUD hit testing, camera ray casts, physical mobile devices, full application linking, Float, other platforms or the merged-tree gate. The fixture supplies the results of `groundAt` and `pick`. The integrator owns CMake and the client build. Next verify actual HUD clicks in `GameClient::event` on Workshop, then lose focus while aiming and confirm that returning to the map cannot execute the canceled order.
