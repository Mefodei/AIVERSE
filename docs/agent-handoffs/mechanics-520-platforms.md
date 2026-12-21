# Mechanics Lab platform verification for 5.2.0

## Plan and delivery record · 2026-12-20

Start from `6693d65b73487f31e2851a8e62374f3304c92dd4` on `codex/aiv520_lab_platforms`.
This stage covers the platform checks in the [5.2 roadmap](../gameplay/mechanics-5.2.md)
for CHRONOS, NEXUS, POLARIS, PALIMPSEST, OATH, RESONANCE, PARALLAX, FORENSICS,
UMBRA, FOLD and GLYPH. The eleven existing manifests retain their open platform status.

The unmodified Fixed test in WebAssembly failed on its first CHRONOS run at
`tests/libraries/mechanics520_lab_tests.cpp:90`. The test expects access auditing on,
while `demos/mechanics520/Runtime.cpp` deliberately skips enabling it under Emscripten.
An external test copy confirmed the diagnosis. Enable auditing from the Emscripten
test after every simulation selection before its first command. Keep the desktop check
independent of test setup. Leave production code, command routing, saved data and exports unchanged.

Rebuild the Lab fixture with the revised source. Run Fixed and Float in WebAssembly,
on the isolated iOS simulator and on the desktop. Include both rollback snapshot modes
only in Fixed. Verify Windows, Linux and Android links separately from execution.
Keep device, rendering and GPU limitations explicit in the handoff.

## Integrated verification plan

Include this audited fixture in the Workshop branch. Execute the revised test on
both hosted runners, and compare the three existing GPU fixtures with their CPU
references through the GLES backend under software Mesa on Linux. Treat exit 77
as missing evidence. Keep real mobile hardware coverage separate.
## Verification · 2026-12-20 · test on base 6693d65b73487f31e2851a8e62374f3304c92dd4

The working tree of `codex/aiv520_lab_platforms` changes the Lab fixture
`tests/libraries/mechanics520_lab_tests.cpp` (blob `0ab538337765315e0a79b2e3fdae7a626591d2bc`),
the plan `docs/agent-handoffs/mechanics-520-platforms.md` and only `checks.platforms` in the eleven manifests under `docs/features/`
(`chronos-doubles`, `nexus`, `polaris`, `palimpsest`, `oath`, `resonance`, `parallax`,
`forensics`, `umbra`, `fold`, `glyph`). `checkSceneAccess` enables the audit only on
Emscripten. Every platform must supply the command access declaration. Each fresh
simulation, including reset, navigation, comparison and rollback instances, passes this
check before input. No runtime, public API, saved format, build target or CI change.

### Actual results

| Environment | Fixed | Float |
| --- | --- | --- |
| macOS arm64, Apple Clang 17, assertions enabled | 11/11 and 44 rollback, exit 0 | 11/11, exit 0 |
| iOS Simulator 26.2 arm64, iPhone 16 Pro, SDK 26.2 | 11/11 and 44 rollback, exit 0 | 11/11, exit 0 |
| WebAssembly, Emscripten 6.0.13, Node 26.14.0 | 11/11 and 44 rollback, exit 0 | 11/11, exit 0 |
| Windows x86-64, MinGW GCC 16.2.0 | 27 units linked, PE32+ | NOT RUN |
| Linux x86-64, Zig 0.17.1 | 27 units linked, ELF64 | NOT RUN |
| Android arm64, NDK 27.0.12077973, API 26 | 27 units linked, ELF64 | NOT RUN |

Each of the six executable runs exercised all eleven exhibits through the four
InputFlow channels (mouse, touch, Enter, Space), both actions, reset, invalid input,
scene switching, localized status changes, simulation access and ImGui draw data.
The harness checks the vault, gate and denied crossing outcomes explicitly.
Each Fixed run also confirmed delayed and duplicate TickBatch handling for two actions
and both full and incremental snapshots across the eleven exhibits. Float omits
lockstep by design. This exercises the Lab owners without a live renderer or network.

The original Emscripten Fixed test stopped before any action. The corrected test above
ran directly from the working tree with all assertions retained. A separate macOS Fixed
negative control linked the same test object against a scratch copy of Runtime.cpp
with its native audit disabled. A terminate handler matched the expected
`sim.accessAudit() && sim.commandAccess()` exception on CHRONOS and exited 42.
The native test therefore detects missing runtime activation.

### Reproduction

The following Bash arrays describe the 27 inputs and shared options used for the
focused direct builds. Keep build outputs and temporary files on the designated
volume. Set the compiler, target flags and linker flags per row below.
The runs used separate compilation and linking, with compatible unchanged objects
reused when testing the revised fixture.

```bash
src=(demos/mechanics520/{Runtime,Canvas,Chronos,Nexus,Polaris,Palimpsest,Oath,Resonance,Parallax,Forensics,Umbra,Fold,Glyph}.cpp
     engine/core/{Fixed,FixedMath}.cpp engine/sim/Simulation.cpp engine/data/Json.cpp
     engine/world/{SpatialWorld,TriangleCollision}.cpp
     third_party/imgui/{imgui,imgui_draw,imgui_tables,imgui_widgets}.cpp
     engine/net/{Loopback,Rollback,Protocol}.cpp tests/libraries/mechanics520_lab_tests.cpp)
common=(-std=c++20 -O0 -DNDEBUG -ffunction-sections -fdata-sections -ffp-contract=off -fno-fast-math
        -ffile-prefix-map="$PWD"=. -ffile-prefix-map="$BUILD_ROOT"=build
        -I. -Ilibraries/include -Ithird_party/imgui)
```

For each mode use its own `$out` under `$BUILD_ROOT`. Fixed uses the default
numeric mode. Append `-DAIVERSE_NUMERIC_FLOAT=1` for Float. Omit `-DNDEBUG` on macOS.

```bash
mkdir -p "$out"
objs=()
for file in "${src[@]}"; do
    obj="$out/$(basename "$file" .cpp).o"
    "${compiler[@]}" "${common[@]}" -c "$file" -o "$obj" || exit 1
    objs+=("$obj")
done
"${compiler[@]}" "${common[@]}" "${objs[@]}" "${link[@]}" -o "$out/$binary"
```

| Target | Compiler and options | Link and run |
| --- | --- | --- |
| macOS | `xcrun --sdk macosx clang++ -arch arm64` | `-Wl,-dead_strip`, execute the test directly |
| iOS | `xcrun --sdk iphonesimulator clang++ -target arm64-apple-ios17.0-simulator -isysroot "$(xcrun --sdk iphonesimulator --show-sdk-path)"` | `-Wl,-dead_strip -framework Foundation`, then `xcrun simctl --set "$SET" spawn "$DEVICE" "$out/$binary"` |
| WebAssembly | `em++ -fwasm-exceptions` | `-sENVIRONMENT=node -sALLOW_MEMORY_GROWTH=1 -sSTACK_SIZE=1048576 -sEXIT_RUNTIME=1`, then `node "$out/$binary"` with a .js output |
| Windows | `x86_64-w64-mingw32-g++` | `-Wl,--gc-sections -static -s` |
| Linux | `zig c++ -target x86_64-linux-gnu -g0` | `-Wl,--gc-sections -s` |
| Android | `aarch64-linux-android26-clang++` | `-Wl,--gc-sections -s -static-libstdc++` |

The isolated simulator set was empty before and after the run. Only its temporary
device was created, booted without UI, shut down and deleted. The three cross-linked
targets were inspected with `file -b`. Native execution there is **NOT RUN**.
No Windows runtime or Linux VM was available and the Android SDK lacked an emulator
image. No physical device was used. All tests built from repository sources, without
installing dependencies or scheduling CI.

### Scope and follow-up

The [earlier QA](../evidence/mechanics-520-qa/README.md) records browser and
device coverage including the unavailable WebGPU backend in simulator Safari.
Node and the iOS simulator exercise CPU behavior. They cannot establish browser
rendering, real touch delivery or physical iPhone performance. The
[compute catalog](../../engine/compute/ComputeTwinCatalog.h) records exemptions
for the eight control paths. For POLARIS, RESONANCE and UMBRA, see the earlier
[Metal results](../evidence/mechanics-520-twins.json) and
[Vulkan and GLES report](../evidence/mechanics-520-recovery/vulkan-gles.txt).
GLES compilation and linking do not establish execution. No GPU dispatch repeated here.

Next run the same fixture on native Windows and Linux runners, then verify the
mobile device and GLES gaps before reassessing `platforms`. All eleven checks
remain `not_run`. CI and the merged Mac quick gate are **NOT RUN** in this focused stage. Structural checks passed for all eleven manifests.
