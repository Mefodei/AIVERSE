# E7 display lifetimes

Scope under ecs-only-migration. Main integrator owns the roadmap, delivery and manifest.
Plan on 1df1d5c45f with runtime sources matching 874a1a5ab1.
Migrate only transient flashes and animated UI portrait state. Keep map light descriptions
and the immutable planet projection. Preserve draw order, expiry, generation identity,
native module ABI, Lua surface and simulation hashes. No tests yet.

## Transient lights

Stage a3d926b39bff97a58e9e566218452ce76576d5e3. engine/view/game/GameFlashLights.h
owns a presentation World. Each combat flash has its own generation-checked identity.
A bounded deque stores only the insertion order of handles. Expiration, reset and overflow
retire entities. The newest 512 emit in the old draw order even when the pool swap-removes.
GameLights.h and GameLights.cpp retain the same event classification, intensity and falloff.
MapLight entries are authored configuration, not mutable flashes.
GamePlanet.cpp reads an immutable Surface or the authored body parameters at the requested time.
No second orbit, per-body mutable clock or independent simulation state was found there.
Neither those projections nor simulation, packaged shaders or save schema were changed.
GPU-TWIN and SIMD exemption covers only UI display lifetime and submission, with unchanged light math.

Mac arm64 tests/render/game_flash_lights.inc registered in tests/tests_view.cpp ran standalone
at -O2 and with ASan + UBSan. Copy isolation, stale generation, cap, order, partial expiry,
clock reset, clearing and exact intensity, halo and radius were checked. GameLights.cpp,
GameLightsData.cpp and tests_view.cpp passed warning-as-error syntax checks.
See docs/evidence/ecs-e7-flash-lights-1217.json. Static ECS scan passed with zero findings.
No GPU output or merged-tree full pass. Internal GameLights layout changed. Rebuild consumers.
Next check the Spine portrait owner and event reentrancy.

## Animated UI portraits

Stage dabc32cdc8e68ae159e748be5ea06c7c5cc4e6b8. apps/client/ClientSpine.h and
ClientSpine.cpp keep the stable name index as entity handles only. Each view is a
presentation component containing its target, idle sequence, fit and playback data.
engine/spine/SpineSkeleton.h and SpineSkeleton.cpp separate pose and track storage
from the runtime. SpineRender.h scopes the borrowed buffers and listener to a single
operation. Script events retain their order and are now delivered after all portrait
passes. The generation check drops stale events on removal and replacement.
No changes to simulation, native module ABI, Lua surface or shaders. Rebuild consumers
of the changed internal C++ layouts. GPU-TWIN exemption covers only UI state lifetime
and callback dispatch. Existing skinning, mixing and rendering algorithms are unchanged.

Mac arm64 evidence in docs/evidence/ecs-e7-spine-1217.json and the adjacent log.
The initial focused linker needed Fixed.cpp for JSON. The first draw counter was
model-only. The standalone recorder now counts indexed Spine draws directly.
Seven cases passed with 107 checks under ASan and UBSan, including the five existing
Spine tests from tests/tests_clientkit.inc, registered tests/render/spine_playback.inc
and isolated tests/render/client_spine_portraits.inc. The latter uses real client,
renderer, animation and asset parsing with a recording device and stubbed texture
cache, UI and content access. The C++ callback replaces and removes portraits.
The Lua VM and on-screen output were not exercised. Warning-as-error syntax checks
covered enabled and disabled client, renderer, skeleton and tests/tests_gameplay_kits.cpp.
Static ECS scan passed with zero findings.

| Subsystem | Status | Remaining work |
| --- | --- | --- |
| Portrait data and frame lifecycle | implemented in source | Rebuild integrated client |
| Events and draw submission | partial | Live Lua, UI and GPU smoke |
| Platform checks | not tested | Integrator merged-tree Mac quick and platform gate |
