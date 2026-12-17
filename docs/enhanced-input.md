# AIVerse InputFlow — action-based input for all game genres

**AIVerse InputFlow** (short: **InputFlow**) is AIVERSE's genre-independent, action-based **presentation input** system. It uses a device → mapping context → action → trigger pipeline, inspired by Unreal Engine's Enhanced Input without copying its C++ API or binary asset format.

The canonical native C++ header is `#include "engine/platform/input/InputFlowCore.h"`. Use `aiverse::lib::gameplay::inputflow::InputFlow` to create the runtime and `inputflow::InputAction`, `inputflow::InputContext` and `inputflow::InputValue` to describe input. The old `"engine/platform/input/EnhancedInputCore.h"` and `aiverse::lib::gameplay::enhanced::InputSystem` remain source-compatible aliases. Existing `input/actions.json` paths, profile file names and command layouts remain unchanged. New native consumers should link `AIVERSE::InputFlow` (or `AIVERSE::lib_inputflow`); `AIVERSE::lib_input` is preserved as an alias to the same header-only library.

## Runtime pipeline

\`\`\`
platform::Event / GamepadState
  -> platform::EnhancedInputAdapter (keyboard, pointer, wheel, touch, pads)
  -> lib::gameplay::inputflow::InputFlow
       active Mapping Contexts, sorted by priority
       physical Control -> mapping Modifiers -> mapping Triggers
       Action Value aggregation -> action Modifiers -> action Triggers
       Started / Ongoing / Triggered / Completed / Canceled
  -> gameplay presentation code and UI
  -> validated / tick-stamped integer or Fixed Commands
  -> ECS systems / authoritative simulation
\`\`\`

Input processing is **not** ECS authoritative simulation. Never feed float device state directly to deterministic ECS. ECS systems consume semantic commands and own the rules; UI and remapping stay local. A single \`Fire\` action can be converted into FPS, RTS, vehicle, turret or UI commands without duplicating physical-key handling.

Files:
- \`engine/gameplay/Input.h\`: legacy \`InputPhase\`, \`Binding\`, \`resolveInput\`, \`deadzone\` and selection helpers (unchanged).
- \`engine/platform/input/EnhancedInputCore.h\`: header-only pure C++20 core, target \`AIVERSE::lib_input\` / native \`aiverse_native_use_libraries(target input)\`.
- \`engine/platform/EnhancedInputAdapter.h\`: OS event and gamepad conversion; requires platform hosting.
- \`engine/platform/EnhancedInputConfig.h\`: strict JSON action assets and per-user rebinding profiles; requires the engine \`Json\` type, so native modules link engine interfaces if they need it.
- \`apps/actor/client.cpp\`: FPS reference use; maps action state to the unchanged \`fps::Input\` command.
- \`docs/enhanced-input-agent-handoff.md\`: stage-by-stage implementation and continuation record; **read this before modifying**.

## Unified conditional consumption and deep chord dependencies (Stage 54)

Mapping **and Action-level** `Chord`/`NotChord` gates now participate in
the same effective-control preview and priority arbitration. A high-priority
Action that is disabled by its own Action-level chord no longer blocks a
lower-priority mapping of the same physical control. Both the recursive
Action resolver and the main event-dispatch pass use identical chord
eligibility for Mapping consumption.

Conditional refinement is no longer artificially limited to eight passes:
the bound scales with the number of Actions (capped at 512 to prevent
unbounded work for malformed native configurations), with deterministic
fallback on a repeated/non-convergent state. A normal acyclic Action
prerequisite chain can therefore exceed eight levels without a declaration
order dependency. Cyclic JSON/native graphs remain rejected.

The dedicated core tests for Action-level priority fallback and a
12-Action positive chain are authored, **not executed**. Performance under
thousands of live conditionally consuming mappings and native compiler
behavior still need measured validation before release.

## Direct editor GameWindow pointer Action parity (Stage 53)

The editor's **direct RTS play-test** now samples keyboard, supported mouse
buttons, mouse X/Y motion and horizontal/vertical wheel channels into its
own InputFlow each frame **before** script-card and viewport interactions.
It de-duplicates repeated controls across contexts and cancels its
presentation Action state when Game loses focus or text input takes ownership.
Hosted-client mode remains separate: its `ClientHost` continues forwarding
platform events to the game's own InputFlow and must not double-sample
editor pointer input.

`GameWindow` uses `actionDefinition(name)` (a new read-only public
`InputFlow` getter) and mapping trigger declarations to determine whether
a mouse Action should take effect on the first physical click or on a
semantic `Triggered` event. This supports remapped Select/Command with
Pressed/Tap/Hold/DoubleTap/Pulse and Chord/NotChord gates, while drag
completion continues to follow the physical button's release. It also
reads the authored `CameraZoom` Action for wheel scaling/rebinding rather
than bypassing it with raw `ImGuiIO::MouseWheel`.

Bindings to *non-mouse* devices are intentionally not converted into fake
cursor clicks; Action semantics require a meaningful pointer location for
selection, placement and drag. GameWindow still relies on ImGui's pointer
ownership and world picking and sends the same validated RTS Commands
rather than writing raw input to ECS.

The core `actionDefinition` unit assertion is authored. Direct GameWindow
ImGui behavior (script card, box select, rebinding and wheel/pinch modes)
has **not yet been compiled or manually exercised**; these remain explicit
release validation tasks.

## RTS UI capture and legacy presentation key mirrors (Stage 52)

`ClientInputRouting::onEvent(e, gameplayAllowed=false)` now cancels the
keyboard, pointer or touch device **corresponding to the captured event**,
rather than treating every RmlUi pointer interaction as an OS FocusLost.
It also advances `InputFlow::update(0)` to settle cancellation phases
without dispatching captured input to gameplay. Holding keyboard camera
movement while clicking an unrelated HUD panel therefore retains the
keyboard Action; text/modal capture still suppresses gameplay keys.

The Units client keeps key history for the overlay. Text and modal capture
clear its highlights. The controller reads the InputFlow state for movement,
look and interactions. Omitting an action in a complete project asset
leaves it unbound, including after a focus change.

The focused `enhanced_units_input_tests.cpp` scenario is authored but not
executed. Validate real editor-hosted focus and text input in the later
GUI smoke pass. The separate direct editor GameWindow still uses
physical mouse-button lookup for Select/Command and does not execute all
advanced mapping triggers; see the Stage 53 follow-up in the handoff.

## No phantom input edges on context activation (Stage 51)

When a Mapping Context is enabled or its bindings are replaced **after** a
physical key was already pressed, InputFlow marks the affected Mapping and
Action runtimes as `suppressUntilRelease`. Until the actual key goes up,
edge and timed triggers (`Pressed`, `Released`, `Tap`, `DoubleTap`,
`Hold`, `HoldAndRelease`, `Pulse`) do not treat that old hold as a new
interaction. Continuous input (`Down`, pure `Chord`/`NotChord`, or no
mapping triggers) remains readable, allowing gameplay to resume movement
with an already held key when the owning context returns.

Once the physical source releases, the suppression flag clears and the next
genuine KeyDown works normally. This applies to both Mapping triggers and
Action triggers; it prevents a newly opened modal from accidentally
accepting a button that originally opened the modal. Global FocusLost
still clears all raw controls; the host must not replay stale KeyDown
events on FocusGained.

The additional same-frame activation cases in
`enhanced_input_tests.cpp` are authored but not executed. Backend
event ordering and GUI input capture require later native smoke tests.

## Multi-local-user device ownership and scoped cancellation (Stage 50)

`InputFlow::cancelDevices({Device::Keyboard, ...}, deviceIndex = -1)`
removes only the listed device families from the raw input buffer and resets
their Mapping runtimes. It leaves other owned device channels untouched. A
subsequent `update(0)` or the next normal presentation update emits
`Canceled` when an affected Action no longer has a live source; an Action
also mapped to an unaffected held device remains active. Unlike global
`cancelAll()`, device cancellation is **deferred to the next update**, not
an immediate Action event.

`platform::InputFlowAdapter` exposes `cancelKeyboard()`,
`cancelPointer()`, and `cancelTouch()` (which also clears tracked fingers
and gesture baselines). `InputFlowUsers::setKeyboardOwner`,
`setPointerOwner`, `setTouchOwner`, and `assignGamepad` now cancel only
the transferred device class, preserving unrelated held actions from a
different controller, keyboard or pointer. Owners can be unassigned with
`clearKeyboardOwner`, `clearPointerOwner`, and `clearTouchOwner`. A UI
capture event `onEvent(e, false)` cancels only the captured event's class,
while `FocusLost` still globally cancels all devices.

`InputFlowUsers::pollGamepads()` remains one physical poll per frame with
per-user logical pad index 0. `InputFlowAdapter::pollGamepads()` is for
single-user clients and must not be called on the same hardware frame as
the multi-user router. Local users may have independent mapping schemes and
profiles but still share one presentation input backend.

Stage 50 routing tests are authored, **not yet executed**. Device removal
is intentionally a presentation-layer operation, never an ECS state write.

## Action lifetime across focus, gating and context changes (Stage 49)

An Action's `active` flag now reflects its **effective** Action-level
`Chord`/`NotChord` eligibility, not just the unmodified physical key. When
a required prerequisite disappears, the Action returns a zero value and emits
`Canceled` rather than remaining active until the held key is released.
Mappings interrupted by a higher-priority consuming context likewise cancel
their existing Action. Ordinary physical release of a successfully triggered
Action still completes normally.

A blocked Mapping or failed Mapping/Action chord gate clears its Hold/Pulse/
DoubleTap timing history. Restoring the chord while the key stays physically
down restarts a timed Hold from the newly eligible interval; it does not
inherit time from behind a modal. When a context is activated or a mapping
is replaced while a key is already held, InputFlow initializes its mapping
history from the current persistent control sample instead of inventing a
new physical key-down transition. FocusLost through InputFlowAdapter still
uses `cancelAll()` and clears all raw controls.

The new lifecycle regression tests are authored but **not yet executed**.
Interaction edges that occur *before the very first update of a newly
activated context* still depend on host event ordering and must be
verified in the macOS/Windows editor smoke phase.

## Chord dependencies and deterministic evaluation (Stage 47)

`Chord("Aim")` and `NotChord("Aim")` are **level predicates** on an effective
Action, not simple tests of whether the underlying key is physically down. On
every presentation update, InputFlow takes a non-mutating control snapshot in
Mapping Context priority order, applies mapping modifiers, then resolves Action
modifiers, ValueType constraints and transitive chord dependencies. For example,
if `Finisher` requires `Stance` and `Stance` requires `Shift`, holding the
Stance control without Shift cannot activate Finisher, even if Finisher's control
was pressed in the same frame. The evaluation does not depend on Action names
or declaration order.

**Cycles are invalid**, including loops involving `NotChord`. JSON v1 assets
reject direct and transitive dependency cycles without modifying the loaded
configuration; the native `InputFlow::defineAction` and
`InputFlow::registerContext` APIs likewise reject a proposed cycle before
changing the live Action/Context. Forward references to Actions are allowed
during native definitions, and JSON validates them after reading the complete
asset. Temporal trigger conditions (`Tap`, `Hold`, `Pressed`, etc.) still
control phase/events; a held Action need not emit `Triggered` in the current
frame to satisfy a chord's level predicate.

The first snapshot respects context priorities and consumption. Starting in
Stage 48, InputFlow refines that snapshot against the effective chord gates:
a higher-priority mapping whose `Chord` condition is false no longer hides a
lower-priority binding of the same key. Chained prerequisites can then resolve
from the lower Action in the same presentation frame. This is a bounded
fixed-point refinement (up to the declared Action count plus one, capped at
512 passes for pathological native graphs); when mutually dependent
priority/consumption patterns have no consistent fixed point, it
deterministically falls back to the conservative original priority snapshot.
For intentional simultaneous sharing, prefer `consume=false`; do not rely on
feedback cycles where a high-priority binding consumes the very control needed
by its own prerequisite in a lower context. Action-level timing gates still
control phases rather than the mapping's consumption policy.

Stage 47–48 tests are authored, but compilation and runtime execution have
**not** yet been confirmed.

## Stage 56 — validation evidence and remaining release gate

The implementation branch has now entered the validation phase. At commit
`cf26d02d0343`, GitHub Actions scheduled targeted InputFlow builds on
Linux, macOS and Windows; **those jobs were still queued when inspected**,
so they do not establish a PASS.

One *full CI* Linux ARM64 job reached compilation and failed in unrelated
ECS regression tests, because `assert(...)` checks in
`tests/ecs_wave_executor_test.cpp` and
`tests/ecs_experiments_test.cpp` disappeared in Release with `-DNDEBUG`,
leaving check-only variables unused under `-Werror`. Stage 56 replaced
those asserts with always-on `CHECK` assertions, preserving execution and
test validity in Release instead of weakening compiler warnings.
**The fixed commit has not yet received a green full CI verification.**

The agent handoff contains exact failing job IDs, correction commits and the
final build/test matrix. InputFlow remains a Draft PR pending successful
CTest, editor/FPS/RTS native builds, multi-device input smoke and integration
with the newest inspector branch. A queued or pending CI job is never
evidence of a passing test.

## C++ basics

\`\`\`cpp
#include "engine/platform/input/InputFlowCore.h"
namespace ei = aiverse::lib::gameplay::inputflow;
ei::InputFlow input;
input.defineAction({"Move",ei::ValueType::Axis2D,{ei::Modifier::normalize()}});
input.defineAction({"Fire",ei::ValueType::Boolean});
ei::MappingContext game{"Gameplay"};
game.bind("Move",{ei::Device::Keyboard,int(aiverse::platform::Key::W)},
          {ei::Modifier::swapXY()});
game.bind("Move",{ei::Device::Keyboard,int(aiverse::platform::Key::S)},
          {ei::Modifier::swapXY(),ei::Modifier::negate()});
game.bind("Fire",{ei::Device::MouseButton,0},{},{ei::Trigger::pressed()});
input.registerContext(std::move(game));
input.activateContext("Gameplay",0);
aiverse::platform::InputFlowAdapter adapter(input);
// In the platform event callback:
adapter.onEvent(platformEvent);
// Once per presentation frame (if the app owns gamepad polling):
adapter.pollGamepads();
for(const auto& e:input.update(float(dt))) {
    if(e.action=="Fire" && e.phase==ei::Phase::Triggered) { /* queue a command */ }
}
const auto* move=input.state("Move");
if(move && move->active) { /* quantize move->value.x/y to a Command */ }
\`\`\`

\`Control\` is \`{Device,code,deviceIndex=0}\`. Gamepad index 0..3. The mouse axis is relative motion (X/Y), mouse wheel (X/Y) is a one-frame pulse. Axis values can exceed 1 for mouse deltas; add \`normalize\` intentionally to a movement action. Supported action types: Boolean, Axis1D, Axis2D, Axis3D. Mapping and Action modifiers: Scale, Negate, DeadZone (rescaled), Swizzle, Normalize. Triggers: Down, Pressed, Released, Hold(seconds), Tap(seconds), Chord(action name).

A single update may deliver multiple lifecycle events for one action (Started + Triggered; later Triggered + Completed). A tap entirely between updates can still produce a one-frame Triggered pulse. Hold is one-shot per press and needs \`update(dt)\` to advance. Multiple triggers on a mapping are AND-gated. Contexts are ordered by descending numeric priority; equal priority context names are ordered lexicographically, with mapping declaration order inside a context. Active higher-priority bindings consume controls by default; use \`consume=false\` for intentional sharing. \`deactivateContext\`, \`cancelAll\`, pointer lock changes and lost focus must not leave held input.

## Project-defined action assets

The optional FPS asset lives at \`<project>/input/actions.json\`. If it is absent the FPS reference client uses its built-in default FPS mapping. If present and valid it **replaces** those defaults completely. Do not ship an incomplete asset unless you intentionally omit those actions.

Example:
\`\`\`json
{
  "version": 1,
  "actions": [
    { "name": "Move", "type": "axis2D", "modifiers": [{ "type": "normalize" }] },
    { "name": "Aim", "type": "bool" },
    { "name": "Fire", "type": "bool" }
  ],
  "contexts": [
    {
      "name": "Gameplay", "priority": 0, "active": true,
      "mappings": [
        { "id": 1, "action": "Move", "control": { "device": "keyboard", "code": "W" },
          "modifiers": [{ "type": "swizzle", "order": [1, 0, 2] }] },
        { "id": 2, "action": "Move", "control": { "device": "keyboard", "code": "S" },
          "modifiers": [{ "type": "swizzle", "order": [1, 0, 2] }, { "type": "negate" }] },
        { "id": 3, "action": "Aim", "control": { "device": "mouseButton", "code": "right" } },
        { "id": 4, "action": "Fire", "control": { "device": "mouseButton", "code": "left" },
          "triggers": [{ "type": "pressed" }, { "type": "chord", "action": "Aim" }] }
      ]
    }
  ]
}
\`\`\`

\`device\` values: \`keyboard\`, \`mouseButton\`, \`mouseAxis\`, \`mouseWheel\`, \`gamepadButton\`, \`gamepadAxis\`, \`touch\`. Keyboard codes follow \`platform::Key\` names (\`W\`, \`LeftShift\`, \`Num1\`, etc.); mouse buttons: \`left\`, \`right\`, \`middle\`, \`x1\`, \`x2\`; mouse axis and wheel: \`x\`/\`y\`; pad buttons: \`A\`, \`B\`, \`X\`, \`Y\`, \`LB\`, \`RB\`, etc.; pad axes: \`LX\`, \`LY\`, \`RX\`, \`RY\`, \`LT\`, \`RT\`. \`deviceIndex\` defaults to 0, max 3 for pads. Numeric codes are accepted but string codes are preferred for editor usability.

Action \`type\`: \`bool\`, \`axis1D\`, \`axis2D\`, \`axis3D\`. Modifiers: \`scale\` with \`x/y/z\` numbers, \`negate\`, \`deadzone\` with \`threshold\` (0..0.999), \`swizzle\` with \`order\` (3 source indices), \`normalize\`. Triggers: \`down\`, \`pressed\`, \`released\`, \`hold\` or \`tap\` with \`seconds\`, \`chord\` with \`action\`. Each mapping may have \`consume\` (default true). Mapping \`id\` should be a stable positive integer for rebinding profiles. Strict schema rejects unknown fields, duplicate names/ids, missing actions, unsupported codes, invalid ranges and unresolved chord actions. Asset loading is transactional: a bad asset must leave the current \`InputSystem\` intact.

## Rebinding profiles

The user profile is independent of the project's authored asset and **only** stores mapping-id overrides:

\`\`\`json
{
  "version": 1,
  "rebindings": [
    { "context": "Gameplay", "id": 1,
      "control": { "device": "keyboard", "code": "Up" } }
  ]
}
\`\`\`

Use \`platform::enhanced_config::readProfile\`, \`applyProfile\`, \`writeProfile\` and \`InputSystem::rebind(context,id,Control)\`. A profile validates all context/ID targets before applying anything. The FPS sample reads/writes local profiles in \`platform::userDataDir()\` under \`enhanced-input-<stable-project-hash>.json\`; this never mutates project assets. \`App::rebindInput\` is the reference persistence hook for a future input-settings UI. When manually saving user settings on Web, call \`platform::syncUserData()\`.

## Reusing in other genres

- **RTS:** \`Select\`, \`AttackMove\`, \`CameraPan\` actions become local selection or validated RTS Commands. Separate \`UI\`, \`Modal\`, \`Gameplay\`, \`BuildingPlacement\` mapping contexts. Do not leak UI clicks into the world.
- **FPS:** fixed-tick \`fps::Input\` still handles sequence/viewTick/weapon actions; input device read and modifiers stay presentation-side.
- **Vehicles:** \`Steer\`, \`Throttle\`, \`Brake\`, \`Interact\` can combine digital keys, pedals and pad axes using actions, without a genre-specific platform backend.
- **Editor:** viewport, gizmo, text fields, modal dialogs and play-test should each own a mapping context. Respect ImGui/RmlUi capture before gameplay and preserve text composition.

## Validation and outstanding work

Run:
\`\`\`bash
cmake -S tests/libraries -B $BUILD_ROOT/input-tests -DCMAKE_BUILD_TYPE=Debug
cmake --build $BUILD_ROOT/input-tests --target aiverse_enhanced_input_tests aiverse_enhanced_input_adapter_tests aiverse_enhanced_input_config_tests
ctest --test-dir $BUILD_ROOT/input-tests --output-on-failure -R 'library_enhanced_input'
python3 tools/libraries/catalog.py check
python3 tests/libraries/native_consumer.py
\`\`\`

Plus FPS build and sample matches on all supported platforms, plus engine full tests per \`AGENTS.md\`. Do not mark any platform verified without a successful build and tests.

Remaining before release: complete RTS camera/selection (legacy paths intentionally preserved), high-level pinch/two-finger gesture recognizers, multiplayer split-screen routing, advanced chord/conflict policies, scripted-game rebinding UI, and verified cross-platform CI / manual editor focus/pointer-lock checks. Basic editor action authoring, FPS player rebind, RTS semantic command actions, hosted focus edges and touch delta axes are implemented. These should be tracked in \`docs/enhanced-input-agent-handoff.md\` after each stage.

## Authoring mappings in AIVERSE Editor

Open **Logic → Input Actions** (window ID `input`) for any native project. The dockable editor window reads and writes `<project>/input/actions.json`. It shows editable Actions (Bool/Axis1D/2D/3D, Action modifiers and triggers), Mapping Contexts (enabled/priority), and their bindings (Action, device, code, device index, consume, mapping modifiers/triggers). Keyboard bindings support click-to-capture; Escape cancels without modifying the binding. A conflict warning appears for duplicate physical controls within a context. The window is registered automatically through `AIVERSE_EDITOR_WINDOW`.

**Save** validates the entire asset using the strict `readAsset` parser before writing. It writes a temporary JSON file and creates `.bak` before replacing an existing asset; a failed validation leaves the original untouched. The FPS sample regards this as an entire mapping override — creating an incomplete FPS asset can disable unmapped actions. Use **Reload** to abandon unsaved edits. Project-owned mappings and per-user rebinding profiles are intentionally separate. The current window edits authored project assets, **not** a running player's saved profile.

Capture temporarily suppresses global editor shortcuts (e.g. F5) and cancels when the window is no longer the selected dock tab. The editor's own viewport/tool shortcuts and the hosted game's legacy input routing are not yet fully converted; do not claim complete input capture arbitration until the RTS/hosted client stage is validated.

In the HTML5 Studio **Input** panel, each context reports shared controls while you edit.
This works for inactive contexts such as `XR.UI` too. InputFlow checks a temporary active
copy of just that context. The first three pairs are shown with their mapping IDs.
Choose the other hand to distinguish two XR controls with the same code. **Check conflicts**
compares active contexts together. **Revert** reloads your last saved asset. **Save**
writes the draft without activating disabled contexts.

## RTS client integration

The generic RTS client uses `apps/client/ClientInputRouting.h` for `AttackMove`, `Patrol`, `Repair`, `Reclaim`, `Stop`, `Hold` and `FocusCamera`. Each action resolves from `Units.Gameplay` Mapping Context; optional project `input/actions.json` overrides the complete default shortcut set, as in FPS. RmlUi/Modal capture runs first and semantic shortcuts cannot pass through captured UI. Scripted command hotkeys retain first refusal, followed by semantic Actions -> existing `issue(Command)` calls. Numeric control groups and client pointer gestures remain backward-compatible.

## In-game input rebinding (FPS example)

Press **F10** while playing the FPS sample to open Input Settings and release pointer lock. Select **Rebind** beside any mapping and press a new keyboard key, mouse button or gamepad button; moving a pad axis past 0.8 can bind that axis. The UI displays duplicate-control warnings within each context. Changes use the existing `rebindInput` and `platform::syncUserData` profile persistence; they do **not** change the project's authored `input/actions.json`. Escape cancels active capture. Close Settings and click the viewport to resume locked-pointer gameplay. Editor-side binding authoring remains in the Logic → Input Actions window.

## Complete default mapping presets

The shared engine header `engine/platform/EnhancedInputPresets.h` provides `enhanced_presets::characterReference()` and `unitsReference()`, returning editable full assets with stable mapping IDs. Both reference clients use these presets, and **Logic → Input Actions → Use FPS defaults / Use RTS defaults** fills the editor buffer with the corresponding complete scheme. Save to write `<project>/input/actions.json`. Existing user rebinding profiles continue to apply by mapping ID. Avoid removing/reordering mapping IDs in a published project without planning a profile migration.

## Mobile touch controls

`EnhancedInputAdapter` supports up to 32 simultaneously tracked touches, each with a stable/recycled `deviceIndex` (0..31). For `Device::Touch`, numeric control code `0` is finger pressed (Boolean level); `1` is relative horizontal motion in logical points, `2` is relative vertical motion. The motion channels accumulate between events and clear after `InputSystem::update(dt)`, just like mouse deltas. Add `Modifier::scale` or `normalize` as appropriate for your touch gesture. Repeated TouchBegin and excess fingers are ignored. TouchEnd/TouchCancel release finger-down; FocusLost cancels all active touches. This is a low-level gesture foundation; pinch, two-finger swipes and gesture recognizers are not yet exposed as named high-level actions.

## Editor-hosted Game focus

Game window forwards keyboard input only while focused. Switching from Game to Inspector, Input Actions or another tab forwards synthetic `FocusLost` to the hosted client and cancels Enhanced Input and legacy RTS held keys/pointer capture. Returning to Game forwards `FocusGained`; the embedded client still preserves HostedView and ImGui context isolation.

## User-profile file integrity

`engine/platform/EnhancedInputProfileIO.h` implements validated `loadProfileFile` and `saveProfileFile`. A profile must pass the JSON schema before disk replacement; a temporary file is written first, with backup+restore handling where atomic rename-overwrite is unavailable. The FPS Settings UI applies a rebinding to a staged `InputSystem` copy and commits live input only **after** successful persistence. A write error leaves the old binding and profile active.

## Two-finger gesture inputs

The platform adapter also exposes gesture channels under `Device::Touch`, `deviceIndex: 0`: numeric `code: 3` is the change in distance between two fingers (pinch, logical pixels), `code: 4` is the horizontal change in their midpoint, and `code: 5` is the vertical change. They are relative deltas, accumulated per frame and cleared on `InputSystem::update(dt)`. No pulse is generated when contacts enter or leave the two-finger gesture. Bind these to semantic Actions such as `Zoom` and `CameraPan`, with project-specific scales; never process raw float controls inside ECS.

### RTS camera Actions

Default RTS mapping includes `Units.Camera` context with `CameraPan` (arrow keys) and `IdleCameraPan` (WASD when there is no unit selection). Both actions are Axis2D and do not consume the underlying key, so other RTS hotkeys continue to work. Arrow and WASD input are combined with edge scrolling and legacy gamepad camera pan in the presentation layer, and never written directly to ECS. Set `game.json.edgeScroll` to tune the desktop pointer zone (`zonePx`), dwell time (`delaySeconds`) and relative speed (`speed`). Old `Units.Gameplay` mapping IDs remain stable.

### Editor GameWindow camera bindings

In the editor's direct RTS play-test, the Game window uses the same semantic `CameraPan` and `IdleCameraPan` mappings through its own presentation `InputSystem`. It samples bound keyboard keys only while the Game window owns focus and no text field is active. It reads optional project `input/actions.json` and refreshes the mapping shortly after it changes. Unlike the standalone RTS client, the editor retains historical always-available WASD camera navigation even while a unit is selected. In hosted-client mode, the embedded game uses its own action routing and the synthetic focus-loss bridge.

### Project asset file safety

`enhanced_config::loadAssetFile` / `saveAssetFile` in `engine/platform/EnhancedInputFileIO.h` validate the entire version-1 action/context schema before committing project-authored `input/actions.json`. Project files and per-user profiles now share the same temporary-file and backup/restore writer. The editor no longer deletes its existing project asset before an unverified rename. Invalid actions and controls leave existing project data unchanged.

### RTS pointer Actions and camera zoom

Default `Units.Pointer` context provides `Select` (left click), `Command` (right click) and `CameraZoom` (mouse wheel Y). The generic RTS client now evaluates these through the normalized input adapter after RmlUi pointer ownership has been decided; its zoom uses the semantic Axis1D value. Drag selection, smart orders, touch ownership, garrison gestures and authored scripts remain their existing high-level handlers. CameraDragHold and CameraDrag follow the three original pointer bindings. The pointer context has non-consuming bindings so shared RTS mechanics can coexist with the new Actions.

### Hidden Game tabs cannot capture input

When the embedded Game tab is hidden behind another dock tab, `Editor::event` now stops forwarding ordinary input into its client and calls `ClientHost::suspendInput()`. This sends a hosted `FocusLost` and clears any captured keyboard/pointer/touch interaction, including during a rebind operation in Input Actions. Global OS focus loss is still forwarded. Restoring the Game tab re-establishes focus through the existing `ClientHost::place` lifecycle.

### Modifier-to-trigger ordering

Action-level modifiers run before the final action value determines lifecycle. For example, an Axis1D action with an Action `DeadZone(0.3)` is inactive for stick values below the threshold and cannot emit a normal `Triggered`; moving past the threshold starts it, dropping below completes it. Mapping-level Pressed/Tap/Released pulses retain their momentary event behavior.

## Input-specific CI

`.github/workflows/enhanced-input.yml` checks standalone input core, platform adapter, JSON/profile persistence and RTS routing on Linux, macOS and Windows. It is a focused cross-platform gate, **not** a substitute for full `aiverse_editor`, `aiverse_client`, `aiverse_client` (AiverseGame), mobile/web builds or interactive editor validation. Review the workflow run itself before claiming these tests have passed.

## Conflict-aware rebinding

`InputSystem::rebind(context,id,control,policy)` accepts `RebindPolicy::Allow` (default), `Reject` (same-context duplicate forbidden) and `Swap` (exchange with exactly one colliding mapping). Existing mapping IDs stay stable. `InputSystem::conflicts(activeOnly=true)` returns ordered conflicts describing the shadowed Action when the earlier mapping consumes the key; duplicate controls may still be intentional (e.g., different triggers and modal contexts).

### Advanced triggers

`DoubleTap(window)` triggers on a second press within the allowed period after release. `HoldAndRelease(seconds)` fires after holding long enough and then releasing. `Pulse(interval)` repeats periodically while held. `NotChord(action)` blocks its mapping while that named action is actuated. JSON trigger names: `doubleTap`, `holdAndRelease`, `pulse`, `notChord`; the corresponding editor trigger fields are editable. These are all presentation events; projects convert them to existing deterministic Commands.

## Multiple local players

`engine/platform/EnhancedInputUsers.h` exposes `platform::EnhancedInputUsers`, a per-local-user ownership router. Register one `InputSystem` per user with `addUser(id,scheme)`; assign keyboard, pointer, touch independently or a physical pad with `assignGamepad(pad,id)`. Forward the captured platform event through `onEvent(e, gameplayAllowed)`, call `pollGamepads()` **once** per frame, then `update(id,dt)` for each player. Each user's gamepad mappings use logical index 0 regardless of the physical pad. Reassigning devices or losing focus cancels held Actions, so controls do not leak between split-screen players. The router is an opt-in library for multi-player native projects and does not change existing single-user projects.

## Top-down shared Action scheme

The optional `Units.DirectControl` context activates when the player controls a hero.
Published action identifiers such as `TopDownMove` and `TopDownEnter` remain stable
for existing assets. The game and rules block is `directControl`.
`DirectControlInteract` opens a prompt and `DirectControlChoice1` through
`DirectControlChoice9` select options. They are appended after the existing
camera bindings. An open prompt gets first use of its numbered choices.
The rendered HUD still owns its on-screen button hit tests.

### Editor/FPS rebinding collision policies

The project Input Actions editor and FPS F10 Settings each expose Allow duplicate, Reject duplicate and Swap keys. Swap exchanges controls between exactly two colliding mappings while preserving their mapping IDs; a three-way collision is intentionally rejected. The FPS user profile persists **both swapped mapping overrides** transactionally, and the UI shows conflicts across mapping contexts, including whether an earlier binding consumes input and shadows a later Action. Trigger-based shared buttons remain valid when Allow is chosen.

## Project-specific per-user profiles

`engine/platform/EnhancedInputUserProfiles.h` exposes `UserProfiles` for any local user ID. It saves validated, atomic profile overrides per project and player, including both mappings changed by Swap. `load` applies them transactionally, `rebind` persists and commits atomically, and `reset(userId,system,projectDefaults)` restores the project binding scheme without editing it. Player 0 uses the original FPS profile filename for compatibility; other local users receive separate `-user-<id>` files. FPS F10 Settings now uses this shared service and includes Restore project defaults.

### Haptic preference in the profile

The profile carries the player's vibration preference as an optional `"haptics"` object
(`{"enabled": true, "strength": 1, "gamepad": true, "phone": true}`, strength 0..2;
`engine/platform/HapticsData.h` `Settings`). Profiles without it load unchanged and are written back without
it; an invalid value rejects the whole profile like any other field. `UserProfiles::setHaptics(user, settings)`
saves it, `hapticSettings(user)` reads it (defaults when absent) and `reset` keeps it, because it is a
preference, not a binding. Output devices and rules are in [docs/haptics.md](haptics.md); FPS F10 Settings
shows Vibration, Gamepad, Phone and strength.

### RTS camera gesture Actions

Default `Units.Gestures` context maps touch slot-zero relative drag to `CameraTouchDrag` Axis2D, two-finger centroid motion to `CameraTouchPan` Axis2D and two-finger pinch to `CameraPinch` Axis1D. The RTS client now uses these semantic values for camera pan/zoom while preserving terrain-ground projection and existing touch-selection behavior. Scale the values through authored Action modifiers rather than rebuilding the device gesture algorithm. A complete custom asset must supply the gestures it uses.

### RTS Select/Command mouse rebinding

`Units.Pointer` controls now affect the actual world gesture entrypoints, not merely Action event notifications. The native event is delivered unchanged to the UI first; after UI capture, `ClientInputRouting::logicalMouseButton` translates an authored mouse button to logical Select (0), Command (1) or camera pan (2) for the world handler. Unbound buttons do not select/order. The pointer's position, drag-box geometry, garrison logic and existing validated Commands remain unchanged.

### Generated top-down ability mappings

Top-down's game-specific button definitions in `game.json.topDown.buttons` are registered at runtime as `DirectControlAbility0`, `DirectControlAbility1`, etc., in the optional `RTS.DirectControlAbilities` context. Their press/release is routed through semantic Actions; UI touch-stick buttons and the actual ability Commands remain the responsibility of the top-down module. A project can author a custom context with that name in `input/actions.json` to override generated keys without altering engine code.

### Action updates and timers

Game clients must call the input pipeline every presentation frame, even when no keyboard/mouse events arrive. RTS now combines immediate `onEvent(e)` evaluation with `advance(dt)` for Hold/Pulse and other timed triggers, routing both through the same validated gameplay Command handler. Top-down custom ability Actions also handle delayed triggers and release on context cancellation. Modal/text capture cancels held actions, while script-author-defined hotkeys still take precedence over generic RTS bindings.

### Editor direct-play pointer bindings

The editor Game window's direct RTS play-test now uses `Units.Pointer` for mouse Select/Command, just like the standalone game client. This affects box selection, scripted map clicks and building placement while retaining editor viewport coordinates. Middle-mouse camera panning yields if that button is explicitly bound to Select or Command. Project bindings are reloaded before script-card hit testing.

### Two-finger twist

Touch gesture control code 6 (deviceIndex 0) is a signed relative rotation in radians, wrapped to ±π and reset on finger-count changes or focus loss. The default RTS input scheme maps it to `CameraTwist` Axis1D, allowing per-project sensitivity modifiers for planetary/camera rotation. It complements codes 3/4/5 for pinch/centroid pan and stays separate from world-space camera math.

## Planet and possessed-unit Actions

The default RTS preset now includes two additional optional contexts: `Units.Planet` with `PlanetRotate`, `PlanetPitch`, `PlanetNextBody`, and `Units.Possession` with `PossessedMove`, `PossessedFire`, `PossessedWalk`. The engine activates each only in its corresponding client mode. Planet view uses common camera pan/zoom/touch gesture Actions—including pinch, two-finger pan and twist—while keeping orbital projection/planet selection client-owned. Possession uses an Axis2D camera-relative direction and mouse-held fire/walk Actions, still issuing the original deterministic simulation Commands. The appended PossessedCrouch and PossessedLook bindings follow the same capture and cancellation rules. Custom assets must define the actions they use.

### Chord condition evaluation

`Chord` and `NotChord` constraints are evaluated inside the same iteration over the mapping's trigger list. This preserves combined positive/inverted chord semantics and fixes a C++ variable-scope error found during the implementation audit. Automated compilation has not yet been run.

### Chord priority and deadzones

Chord/NotChord presence checks use a preview of active mapping values in normal context-priority order. A control consumed by an earlier active context cannot also act as a lower-priority chord modifier; mapping/Action modifiers and typed dimensions are applied before determining whether the referenced Action is actuated. This preview does not independently evaluate recursive chained trigger dependencies.


## Voice commands (Stage 66)

Spoken commands are ordinary InputFlow controls. `engine/platform/input/VoiceInput.h` (also exported from
`InputFlowCore.h`) adds `Device::Voice`, a `VoiceGrammar` and a `VoiceInput` bridge. A platform recognizer (OS speech
service, browser, phone) delivers text; InputFlow never records audio.

```cpp
namespace ei = aiverse::lib::gameplay::inputflow;
ei::VoiceGrammar grammar;
grammar.add({7, "stock_use", {"use {qty:number} {item:text}", "списать {qty:number} {item:text}"}});
grammar.add({8, "call_nurse", {"call nurse", "вызвать медсестру"}});
context.bind("UseStock", {ei::Device::Voice, 7, 0});         // code = command id, deviceIndex = local user
ei::VoiceInput voice(input, grammar, 0.6f /*min confidence*/, 0 /*local user*/);
// Recognizer callback:
voice.heard(text, confidence, isFinal);   // Matched / NoMatch / Partial / LowConfidence
voice.unavailable();                      // microphone missing or denied: nothing fires
voice.canceled();                         // user aborted: a pending voice pulse is dropped
// When "UseStock" is Triggered, its value is the first number slot (3 for "use 3 gloves") and the slots are in
// voice.last(7)->slots ("qty" = "3", "item" = "gloves").
```

- Patterns: literal words and slots `{name:number}`, `{name:word}`, `{name:text}` (text must be last, takes the
  rest). The whole utterance must match. Commands are tried in registration order.
- Normalization: lower case for ASCII and Cyrillic, `ё` → `е`, punctuation becomes spaces. Numbers: digits, English
  and Russian number words 0–99 (`twenty one`, `двадцать пять`, `две`).
- A match injects a one-frame pulse (like the mouse wheel) with the number slot as value, so Actions, contexts,
  priorities, consumption, triggers and rebinding work unchanged. Partial results, low confidence, an unavailable
  microphone and a canceled utterance never reach InputFlow.
- JSON assets: `{"device": "voice", "code": <command id>, "deviceIndex": 0..3}`; string codes are refused because
  command names live in the grammar, not in the control.
- Voice is presentation input: confirm risky actions (for example a stock write-off) in the UI before sending a
  Command; never feed recognized text to ECS.
- Studio panels (Stage 67): `createPanelVoice(invoke, {panel, viewport, onEvents})` from `studio-ui`;
  `grammar([{id, name, patterns}])` once, then push-to-talk `start(language)` / `stop()` / `cancel()`. The native host
  (`studio.panelInput.voice`) runs the OS recognizer (`apps/editor/EditorSpeech.h`, macOS `SFSpeechRecognizer`; other
  systems report `supported:false`) for one focused panel at a time and returns only InputFlow `voice` events
  (`name`, `amount` = number slot, `slots`). Focus loss or another owner cancels. Not yet: Android/iOS/Windows
  recognizers and a push-to-talk key preset.

## XR controllers and hands (Stage 69, 4.2.0)

Headset controllers and tracked hands are ordinary InputFlow controls. `engine/platform/input/XrInput.h` (exported
from `InputFlowCore.h`) adds `Device::XrButton` and `Device::XrAxis` with canonical codes and `deviceIndex` = hand
(0 left, 1 right). An XR host (OpenXR, WebXR or the simulator) samples devices once per frame and calls
`XrInput::submit(frame)` before `InputFlow::update()`.

```cpp
namespace ei = aiverse::lib::gameplay::inputflow;
context.bind("GrabRight", ei::xrButton(ei::XrButton::Grab, ei::XrHand::Right));
context.bind("Move", ei::xrAxis(ei::XrAxis::ThumbstickY, ei::XrHand::Left), {ei::Modifier::deadZone(0.15f), ei::Modifier::swapXY()});
ei::XrInput xr(input);              // options: gesture thresholds, handsDriveControllerControls
xr.submit(frame);                   // XrFrame: head pose, 2 controllers (grip/aim poses, buttons, axes), 2 hand skeletons
input.update(dt);
xr.tracking().head;                 // poses stay tracking data for the rig, hand meshes and pointers
xr.pointer(ei::XrHand::Right);      // controller aim, or a ray from the tracked hand
xr.focusLost();                     // headset off / XR focus lost: Canceled for every held XR action
```

- Buttons: `trigger`, `grip`, `primary` (A/X), `secondary` (B/Y), `menu`, `thumbstick`, `trackpad`, touch sensors
  (`triggerTouch`, `thumbstickTouch`, `primaryTouch`, `secondaryTouch`, `thumbrestTouch`) and hand gestures `pinch`,
  `grab`, `point`. Axes: `trigger`, `grip`, `thumbstickX/Y` (+1 = right/forward), `trackpadX/Y`, `pinch`, `grab`.
- Hands: 26 joints in OpenXR `XR_EXT_hand_tracking` order (`XrHandJoint`). `evaluateHandGestures()` derives pinch
  (thumb tip ↔ index tip), grab (middle, ring, little curl) and point (index straight, others curled) with hysteresis;
  a fist is grab, not pinch, and pointing is not grab. With no active controller, pinch also drives `trigger` and
  grab drives `grip`, so controller bindings work with bare hands. Controllers report their trigger and grip as
  `pinch` and `grab`, so hand bindings work with pads.
- Poses never become actions and never reach authoritative ECS: interactions send validated Commands.
- JSON assets: `{"device": "xrButton", "code": "grab", "deviceIndex": 1}`, `{"device": "xrAxis", "code": "thumbstickY"}`.
- Preset `inputflow_presets::xrReference()`: contexts `XR.Locomotion` (Move, Turn, TeleportAim), `XR.Interaction`
  (GrabLeft/Right, UseLeft/Right, amounts, Menu, primary/secondary) and inactive `XR.UI` (non-consuming pinch, priority
  10). Studio's Input panel offers it as "Use XR defaults".
- Simulator (`engine/platform/XrSimulator.h`): its own InputFlow and rebindable `XR.Simulator` context. WASD/QE move
  the head, right mouse + drag looks, IJKL/UO move the active hand, Tab switches left → right → both, H toggles
  controllers ↔ tracked hands, left mouse = trigger/pinch, middle mouse or G = grip/grab, P = point, Z/X = primary/
  secondary, M = menu, arrows = thumbstick. `step(dt)` returns an `XrFrame` for `XrInput::submit`.
  `XrSimulator::syntheticHand()` builds test skeletons.
- OpenXR (stage X2): `engine/xr/OpenXrInput` suggests bindings for khr/simple, oculus/touch, valve/index,
  htc/vive, microsoft/motion, pico4 and hand_interaction profiles (table in `engine/xr/OpenXrBindings.h`), reads
  `XR_EXT_hand_tracking` joints and vibrates controllers (`vibrate(hand, amplitude, seconds, hz)`). With LENS
  OpenXR output, call `OpenXrStereo::attachInput(&xr)`; every `frame()` then submits controllers, hands and the head
  pose, and focus loss cancels held actions.
- Rig (stage X3, `engine/xr/XrRig.h`): ECS `XrRig` + `Transform` moves only through validated `XrRigCommand`s;
  `XrRigDriver` turns `Move`/`Turn` into commands, keeps head and hand poses in rig space, recenters and reports
  a comfort vignette.
- Grab and throw (stage X4, `engine/xr/XrGrab.h`): `XrGrabbable` entities are held through validated
  `XrGrabCommand`s; `XrGrabDriver` turns GrabLeft/GrabRight into commands and estimates throw velocity; physics
  follows the held target by velocity (`driveHeldBodies`) and launches throws (`applyXrThrows`).
- Teleport (stage X5, `engine/xr/XrTeleport.h`): `XrTeleportDriver` reads TeleportAim, draws a ballistic arc
  checked for slope, range and an optional navigation snap, fades out and emits an `XrTeleportCommand` that
  `applyXrTeleportCommands()` validates in the tick (range, cooldown, server check).
- In-world UI (stage X6, `engine/xr/XrWorldUi.h`): `XrWorldPanel` entities; `XrWorldUiDriver` points with the aim
  ray (UiSelectLeft/UiSelectRight in the XR.UI context, active only while pointing at a panel) or pokes with the
  fingertip, and emits ordinary pointer events for the panel's `UiLayer`.
- Not yet (next stages, see the 4.2.0 roadmap item `xr-ar` and `docs/agents/xr.md`): Android OpenXR host, WebXR
  input sources, drawing in-world panels and native AR backends (the AR core with recorded sessions is in
  `engine/xr/ArSession.h`, stage X7).

## Canonical InputFlow native API

New game code uses the branded API; old EnhancedInput* includes remain available.

```cpp
#include "engine/platform/InputFlow.h"

namespace flow = aiverse::lib::gameplay::inputflow;

int main() {
flow::InputFlow input;
input.defineAction({"Jump", flow::ValueType::Boolean});
flow::InputContext gameplay{"Gameplay"};
gameplay.bind("Jump",
    {flow::Device::Keyboard, int(aiverse::platform::Key::Space)},
    {}, {flow::Trigger::pressed()});
input.registerContext(gameplay);
input.activateContext("Gameplay");
aiverse::platform::InputFlowAdapter adapter{input};
// Event callback: adapter.onEvent(e); frame: input.update(dt);
// Route semantic ActionEvent into validated project Commands.
(void)adapter;
return 0;
}
```

The public platform facade `engine/platform/InputFlow.h` exports
`InputFlowAdapter`, `InputFlowUsers`, `InputFlowUserProfiles`,
`InputFlowAsset`, `InputFlowProfile`, `inputflow_config` and
`inputflow_presets`. FPS/RTS/editor now use the canonical namespace.
The FPS UI is **InputFlow Settings (F10)**; the editor window is
**InputFlow Actions**. The target `AIVERSE::lib_input`, file
`input/actions.json`, legacy `enhanced::InputSystem` and existing
profile filenames are preserved for compatibility.

CI is displayed as **AIVerse InputFlow targeted checks**, but the
existing test target names remain unchanged for test-runner compatibility.

**Canonical implementation types:** `aiverse::lib::gameplay::inputflow::InputFlow`, `aiverse::platform::InputFlowAdapter`, and `aiverse::platform::InputFlowUsers` are now the actual C++ class names. The older `enhanced::InputSystem`, `platform::EnhancedInputAdapter` and `platform::EnhancedInputUsers` remain type aliases for source compatibility. Headers and other host integration paths are not renamed to avoid disrupting existing projects.

## 2D Studio Web panels (`studio.panelInput`)

List widgets may send an isolated activation to `studio.panelInput` with `widgetSelection: true`, a
dedicated viewport for that widget and one sample carrying the currently held modifier codes. The host resolves
`Command` and `Shift` in InputFlow and returns `selection` as `replace`, `toggle`, `range` or `extend`.
It cancels the widget owner immediately afterwards. An unfocused sender receives `focused: false` and no
selection intent. Keep the range anchor, ordering and selected records in the widget. Cancel pending replies
when focus or project changes. See the Assets folder list in `components/AssetsPanel.tsx`.

Plans, schematics and site maps drawn in HTML or SVG by Studio or by an installed package use one shared
native owner, `apps/studio-native/StudioPanelInput.h`. The browser side, `createPanelInput` from the Studio UI
library (`apps/studio-web/src/ui/panelInput.ts`, imported as `studio-ui`), only captures pointer, wheel and key
codes on one element, converts the position to element pixels and forwards batches of at most 64 samples to the
host method `studio.panelInput {panel, viewport, samples}`. The host keeps one InputFlow per
(WebView, panel, viewport), at most 64 owners, and returns resolved events in order:

| Event | InputFlow source (context `PanelControls`) |
|---|---|
| `select` | Primary press and release within 4 px |
| `dragStart`, `drag`, `dragEnd` | Primary held beyond 4 px; `dragStart` reports the press point, `drag` the delta |
| `dragCancel` | Cancel action, Secondary or Middle during a drag, focus or capture loss |
| `pan` | Middle chord with pointer motion |
| `zoom` | Wheel, with the pointer position |
| `hover` | Motion without buttons (coalesced per batch) |
| `rotate`, `delete`, `cancel` | Rebindable keys (mapping IDs 101–104: R, Delete, Backspace, Escape) or Secondary release; Rotate and Delete do not fire while Command (Ctrl or Cmd) is held |
| `undo`, `redo` | Command+Z, Command+Shift+Z or Command+Y (mapping IDs 105–107, fixed in Stage 2) |

Every event carries `shift` when a Shift key is held. A blurred WebView or a `{cancel:true}` sample cancels
the gesture. `studio.panelInput.get` and `studio.panelInput.set {keys:[4 DOM codes]}` read and write the user
profile `studio-panel-input.json` beside the preview profile; changes apply to open panels and cancel held
gestures. Panels map events to their own document edits; they never interpret physical buttons or keys.

### Studio tab gestures

The desktop shell captures one tab gesture through `PanelInput.captureWidget` using the existing
`studio.panelInput` endpoint with panel `workspace` and viewport `dock-tabs`. The transport sends
window coordinates, resets between presses, restores an omitted WebKit button mask from the
press and clears capture on release, blur or cancellation. InputFlow supplies selection, movement
and the configured Cancel action. Dock placement consumes these events and owns only layout geometry.
The browser preview uses the standard draggable widget and the same placement rules.

### Studio dividers and reference transfers

Desktop dividers and project reference sources use `PanelInput.captureWidget` with dedicated owners.
The optional `latestPosition` transport coalesces queued consecutive moves with identical button state.
It preserves the press, key boundaries and the final held position before release. Never enable it for
drawing or travel-dependent tools that need every sample. Studio previews split ratios on the affected
DOM container and commits once. A browser without a host uses only the range widget's coordinate updates.

Reference drags use the host's resolved select, drag, dragEnd and cancellation events. Hit-test in
window coordinates on release. Route a model dropped on the scene to `studio.viewportInput` with
`kind=placeAsset`, project identity, content path, viewport-relative point and size. The host checks
visibility, coordinates and project before using the same placement method as a native drop.

## Touch scrolling in game UI (RmlUi)

`UiLayer` scrolls every `overflow: auto | scroll` box with a finger, as native lists do on iOS and Android. The
primary touch that lands on the UI is forwarded to a private InputFlow owned by the layer (context
`UI.TouchScroll`: `UiScrollContact` = Touch code 0, `UiScrollPan` = Touch codes 1/2 as Axis2D, mapping IDs 1-3,
non-consuming). The gesture (`engine/ui/UiTouchScroll.h`, `aiverse::ui::TouchScroll`) reads only those action
values:

- A finger that moves less than 8 dp is a tap: the press goes to the widget under it as before.
- Past 8 dp it becomes a pan of the nearest ancestor that scrolls along the finger's main axis (the other axis if
  only that one scrolls). The press is cancelled, so a swipe over a button never clicks it. Content follows the
  finger 1:1 with sub-pixel offsets.
- On release the velocity of the last 100 ms becomes a fling with exponential friction (frame-rate independent:
  the distance is v / 2.6). It stops at the box's edge, on a mouse wheel, or when a finger touches the gliding
  box; that catching touch is not a tap. A finger that rested 80 ms before lifting does not fling.
- Scrollbars, sliders, text fields, `select` and elements with `drag` keep the finger: they are never panned.
- A box that cannot scroll leaves the gesture to its widgets (a sloppy tap on a plain button still clicks).

`UiLayer::touchScrolling()` is true while a box is panned or gliding. Engine menus (`#menu`, `#lobby`, `#modal`)
have a `max-height` and `overflow-y: auto`, so they scroll on landscape phones instead of running off the screen.
Tests: `aiverse_ui_viewport_tests` (touch scroll section). There is no rubber-band overscroll yet: the content
stops at its edges.

## RmlUi debugger shortcut

The game client owns the keyboard context `UI.Debugger`. Its action
`UI.ToggleDebugger` uses a Pressed trigger with mapping ID 1, default F8.
Use `UiDebuggerInput::system().rebind` to replace the key. It works in
menus independently of gameplay bindings. Text entry, UI capture,
the help modal, loading and full-screen video block the shortcut.
Focus loss cancels a held press. Only the main layer can create and
toggle the RmlUi debugger. Failed initialization leaves the active
plugin untouched and allows retry on the next press.
