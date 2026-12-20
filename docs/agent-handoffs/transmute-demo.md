# TRANSMUTE · Web demo delivery · 5.1.0

Branch feature/aiv510_transmute_demo is based on origin/5.1.0 and includes
feature/aiv510_transmute stage 3 at 2288cdea4cd5431588a651b5bedfd70d2d5082a1.
Same gameplay/transmute release target and owner. Use real ECS rules for a coin,
weight, plate, floor and spring, with a ball simulated by the engine's projectile
policy. Test the mass threshold, rebound height, expiry, reset and browser input.
No changes to site metadata, publishing, runtime versions or main.

## Stage 1 — playable browser scenario

Code 73e0d6d81b833ee54808c5f51b910f14387cfc87 on feature/aiv510_transmute_demo.
See demos/transmute/{main.cpp,index.html,viewer.js,build.sh,check.cjs,README.md},
CMakeLists.txt and docs/features/transmute.json.
Mac Clang C++20 with warnings as errors ran the native scenario with ECS
access audit. Emscripten built the same C++ module and the portable asset check
passed. Playwright drove local Chrome with mouse, touch and keyboard at 1140×840
and 390×844, including the 5 kg gate threshold, 20% to 90% floor rebound,
six-second return, reset and both locales. Observed one cold visit at 250 ms
and a repeat at 44 ms with zero WASM bytes transferred on repeat. These are
loopback observations, including the browser readiness check.
Evidence is docs/evidence/transmute-demo-510.json and its .log.txt plus
docs/evidence/transmute-demo-{before,after,mobile}.jpg. The UI shows the plate
signal as a gate, and the ball uses engine motion. No persistent demo session.
Next, adopt the shared body component from the parallel host stage and retest.
Full merged-tree gate, publication and non-Chrome browser checks remain open.

## Stage 2 scope

After merging 0a488a5518 into this branch, switch both experiments to
TransmuteDocument BodyConfig and EcsTransmuteBody installBody. Scope is
demos/transmute/main.cpp, docs and CMake link metadata. Recheck the original
two interactions on a fresh WebAssembly build and capture the integrated scene.

## Stage 2 — shared TRANSMUTE bodies

Code bb5192ea23f335d68a6464a09b0bb55c940d3ef3 after d074587930983c303383cd216289d21d0646f574.
CMakeLists.txt links AIVERSE::lib_transmute for the demo. demos/transmute/main.cpp
uses TransmuteDocument.h plus EcsTransmuteBody.h for both properties and checks
the transfer sequence. No parallel live values. See demos/transmute/README.md
and docs/features/transmute.json.

Mac Clang syntax passed for AIVERSE_NUMERIC_FLOAT=0 and 1. Default-mode native
execution with ECS access audit and the rebuilt 259593-byte WASM in local Chrome
passed. One cold load measured 136 ms, repeat 46 ms with cached WASM. Mouse,
touch, Enter and Space exercised the gate, rebound, expiry, reset, and both
locales. The web bundle passed the portable path scan. Evidence in
docs/evidence/transmute-demo-body-510.json, its .log.txt and
docs/evidence/transmute-demo-body-{before,after,mobile}.jpg. Initial stage
report retained under checks as history. Structural compliance passed against
0a488a5518. No CTest build, full Mac quick, non-Chrome browser or publication
claim. Hand back to the 5.1.0 integrator for merged-tree verification, release
capture selection and website publication after main.
