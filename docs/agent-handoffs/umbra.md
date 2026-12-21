# UMBRA · 5.2.0

## Delivery · 2026-12-20

feature/aiv520_umbra at 644e3679465d29bf3e780cce99289d526ff75a00 from origin/5.2.0 (eef0da6d26a079655aa55a40acb3ca79723c0ee7). Changed docs/devlog/systems.json and docs/devlog/live/site.json for gameplay/umbra, docs/agents/feature-policy.json for API scope, docs/features/umbra.json and docs/agent-handoffs/umbra-initial.md for delivery.

Ran python3.12 -B tools/site/build.py feed (24 files), python3.12 -B tools/site/build.py check (320 entries, zero errors), python3.12 -B tests/site_web_demos.py (11 passed, 1 skipped) and python3.12 -B tools/agents/check_feature.py docs/features/umbra.json (partial, 0 errors). Only gameplay/umbra changed status. Runtime and merged-tree Mac quick NOT RUN. No public publication. Next implement the scalar policy and GPU parity fixtures.

## Stage 1 · Native policy · 2026-12-20

Implementation `cc4b5d8a18e1331a76eea0378fe96838bcdf0e1e` on `feature/aiv520_umbra`. [Delivery](umbra-initial.md), [manifest](../features/umbra.json), [composition](../ecs-mechanic-composition.md), [algorithm and usage](../gameplay/umbra.md). `engine/mechanics/Umbra.h` provides the CPU policy. `engine/mechanics/GpuUmbra.h` uses GpuReal with the common SPATIUM RHI kernel. One triangular primitive in a bounded local frame, one point light and a horizontal receiver (scalar query, SIMD exemption). No ECS registration or persistent IDs yet.

- [Recorded commands](../evidence/umbra-stage1.json) and [output](../evidence/umbra-stage1.log.txt). Apple Clang C++20 with warnings as errors, ASan and UBSan passed `tests/physics/umbra.cpp` for Fixed and FloatReal. `tests/render/umbra_gpu_fixture.h` runs through `tests/render/spatium_gpu_fixture.h` on each SPATIUM backend. Apple M3 Ultra Metal. Checked known coordinates, motion, raised receiver, invalid depth and scale, degeneracy and replay. 4099 triangles in each mode. Fixed matched bit for bit. Maximum absolute float error 0.00032918 m (limit 0.0015 m). Layer check zero inversions. Genre registry 49 areas.
- CMakeLists.txt registers the CPU test. Focused binaries built directly. CTest and live client/server sessions NOT RUN for this stage. Vulkan, GLES, full SPATIUM, Mac quick, Studio, performance, CI and non-Mac targets NOT RUN. No release claim.
- Next bind generation-safe scene selections and compare client/server contours with shadow quality off and high. Then resolve support contacts, intersections and rider motion through existing owners.

## Stage 2 · 2026-12-20

Implementation `f820b8fc7a766dde149c3e22acb0d8a60f70d93e` on `feature/aiv520_umbra`. Merged the common gameplay roadmap from `dbbf6c8f6c` and kept its identical generated feed. [Delivery](umbra-initial.md), [implementation notes](../gameplay/umbra.md), [manifest](../features/umbra.json), API coverage in docs/agents/feature-policy.json. Changed engine/mechanics/UmbraSupport.h, engine/mechanics/GpuUmbra.h, tests/physics/umbra.cpp and tests/render/umbra_gpu_fixture.h.

One-way locomotion admission, complete square footprint and barycentric movement. Single-contact SIMD and ordered arbitration GPU exemptions are documented. CPU ASan and UBSan passed in both numeric modes, including narrow support, a quarter-turn light orbit, deformation, drop-through, overlapping live owners, blocked sweep and stale generations. Apple M3 Ultra Metal admitted 220 of 521 support candidates in each mode. Acceptance matched CPU, deterministic displacement was exact, float displacement within 0.001 m. Projection regression passed for 4099 triangles per mode.

- [Recorded commands](../evidence/umbra-stage2.json) and [log](../evidence/umbra-stage2.log.txt). Apple Clang arm64. Layers and registry checked. Direct focused builds only. CTest, merged-tree Mac quick, Studio, network sessions, non-Mac targets, Vulkan, GLES, WebGPU demo and CI NOT RUN. No release or site publication.
- The host supplies authorized contours with a stationary horizontal receiver and handles vertical landing. No live locomotion, graphics-quality comparison or character network session. Next integrate owner lifetime and pinning, then test release on removal.

## Stage 3 · Confirmed host · 2026-12-20

Implementation `7beaad9fd473e43a94010136803286bf5e87f331` on `feature/aiv520_physics_host` from `5aa63c4ea151d1dcf14af63e6e1d81c7af050ac7`. Changed `engine/mechanics/UmbraSupport.h`, `tests/libraries/mechanics520_physics_host_tests.cpp`, [delivery](umbra-initial.md), [manifest](../features/umbra.json), [plan](../gameplay/mechanics-5.2.md) and [usage](../gameplay/umbra.md).

Confirmed a single sweep and actual motor suppression on a rotated projection. Verified wrong and duplicate ticks, overlapping lights, loss of one light without pin transfer, blocked carry, gravity, caster recycling and deleted rider. The host supplies admitted contours, a collision sweep and one exclusive locomotion pass. Next test the moving support across save/load and a live chase with graphical shadows off.

[Recorded commands](../evidence/mechanics520-physics-host.json) and [output](../evidence/mechanics520-physics-host.log.txt). Apple Clang C++20 with warnings as errors, ASan and UBSan on the C++ host passed Fixed and Float using the unchanged Release Box3D archive from POLARIS stage 2. ECS and layer audits passed. Genre registry checked. Feature checks remain partial. The standalone compute catalog check flagged the two new host exemption records. The integrator owns these entries, feature policy and CMake test registration. No new compute kernel. CTest, full Mac quick, Studio, network, non-Mac targets, device backends, CI and AIVERSE demos NOT RUN for stage 3. No release claim.

## Stage 4 · AIVERSE interactive exhibit

Implementation `5e3184428a5e63dac020ec24ac00e88cee2af1c9` on `feature/aiv520_physics_lab` from `3a6fcad1607661c1fc0476952de7a6cc9f80df3a`. Changed `demos/mechanics520/Umbra.cpp`, [delivery](umbra-initial.md), [manifest](../features/umbra.json) and [plan](../gameplay/mechanics-5.2.md).

The moving lamp projects a screen with project. stepRider moves a walking character and suppresses walking while pinned. Moving the lamp took the shadow from right to left, pinning and releasing changed the motor state, and a second move returned the shadow. The lab track is unobstructed. A live chase, obstacle integration and moving support save/load remain open.

Standalone test against the integrator's common Lab.h with a temporary recording Canvas and a real Simulation. Apple Clang `-std=c++20 -Wall -Wextra -Werror -O0 -ffp-contract=off -DAIVERSE_SIM_PHYSIS=0`, `AIVERSE_NUMERIC_FLOAT=0` and `=1`. Linked the three exhibit files with `engine/core/Fixed.cpp`, `engine/core/FixedMath.cpp`, `engine/data/Json.cpp`, `engine/sim/Simulation.cpp` and a temporary host. Each mode and language (RU, EN) passed ten submitted commands at 60 Hz with order 0,1,1,0,1,0,0,1,0,1 and 180 ticks each. Status changed by tick 60 on every attempt. Zero reported ECS access violations. Checked Canvas bounds, labels of at least 24 units and bilingual text limits. The temporary host, previews and shared header are excluded from this branch.

`python3.12 -B tools/agents/check_feature.py docs/features/polaris.json docs/features/resonance.json docs/features/umbra.json` passed partial validation. The combined lab owns Lab.h, input, WebGPU, browser verification and durable integration evidence. Browser, merged-tree Mac quick, Studio, CI, capture and publication NOT RUN in this branch. Next integrate the shared host and check cold and repeat browser startup and controls before release.
