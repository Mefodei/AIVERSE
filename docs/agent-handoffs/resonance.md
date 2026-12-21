# RESONANCE · 5.2.0

## Delivery · 2026-12-20

feature/aiv520_resonance at ba5dc0d45047c8027ea85f292f57bccb3a71d5cb from origin/5.2.0 (eef0da6d26a079655aa55a40acb3ca79723c0ee7). Changed docs/devlog/systems.json and docs/devlog/live/site.json for gameplay/resonance, docs/agents/feature-policy.json for API scope, docs/features/resonance.json and docs/agent-handoffs/resonance-initial.md for delivery.

Ran python3.12 -B tools/site/build.py feed (24 files), python3.12 -B tools/site/build.py check (320 entries, zero errors), python3.12 -B tests/site_web_demos.py (11 passed, 1 skipped) and python3.12 -B tools/agents/check_feature.py docs/features/resonance.json (partial, 0 errors). Only gameplay/resonance changed status. Runtime and merged-tree Mac quick NOT RUN. No public publication. Next implement the scalar policy and GPU parity fixtures.

## Stage 1 · Native policy · 2026-12-20

Implementation `6d436a211ee957e0c8fbcdad6d84cf5588409f74` on `feature/aiv520_resonance`. [Delivery](resonance-initial.md), [manifest](../features/resonance.json), [composition](../ecs-mechanic-composition.md), [algorithm and usage](../gameplay/resonance.md). `engine/mechanics/Resonance.h` provides the CPU policy. `engine/mechanics/GpuResonance.h` uses GpuReal with the common SPATIUM RHI kernel. Single normalized mechanical response envelope without a CPU traversal (SIMD exemption). No ECS registration or persistent IDs yet.

- [Recorded commands](../evidence/resonance-stage1.json) and [output](../evidence/resonance-stage1.log.txt). Apple Clang C++20 with warnings as errors, ASan and UBSan passed `tests/physics/resonance.cpp` for Fixed and FloatReal. `tests/render/resonance_gpu_fixture.h` runs through `tests/render/spatium_gpu_fixture.h` on each SPATIUM backend. Apple M3 Ultra Metal. Checked tuning, half-width, detuning, threshold crossing, release and invalid input. 4099 samples in each mode. Fixed matched bit for bit. Maximum absolute float error 8.28843e-8 (limit 2e-6). Layer check zero inversions. Genre registry 49 areas.
- CMakeLists.txt registers the CPU test. Focused binaries built directly due to long CMake generation on the shared build volume. CTest NOT RUN for this stage. Vulkan, GLES, full SPATIUM, Mac quick, Studio, performance, CI and non-Mac targets NOT RUN. No release claim.
- Next use existing structural links and a bounded energy budget to propagate drive, check cuts and cycles before connecting device, fracture and hearing owners.

## Stage 2 · 2026-12-20

Implementation `68c1291ea133866355ee0bc509d89fcb70dcaaad` on `feature/aiv520_resonance`. Merged the common gameplay roadmap from `dbbf6c8f6c` and kept its identical generated feed. [Delivery](resonance-initial.md), [implementation notes](../gameplay/resonance.md), [manifest](../features/resonance.json), API coverage in docs/agents/feature-policy.json. Changed engine/mechanics/Resonance.h, engine/world/ResonanceLinks.h, engine/mechanics/GpuResonance.h, tests/physics/resonance.cpp and tests/render/resonance_gpu_fixture.h.

One normalized pulse over live FRACTURE Member and Bond components using existing lib::bfs. Ordered parent dependence and ECS admission exemptions are documented. ASan and UBSan passed in both numeric modes. Checked attenuated propagation, cuts, disabled links, duplicate links, bounded rings, hop limits and recycled endpoints. Apple M3 Ultra Metal matched Fixed exactly over 4099 link transfers and 4099 receiver samples. Maximum absolute float errors 1.81913e-8 and 8.28843e-8 (limit 2e-6).

- [Recorded commands](../evidence/resonance-stage2.json) and [log](../evidence/resonance-stage2.log.txt). Apple Clang arm64. Layers and registry checked. Direct focused builds only. CTest, merged-tree Mac quick, Studio, network sessions, non-Mac targets, Vulkan, GLES, WebGPU demo and CI NOT RUN. No release or site publication.
- One pulse at a time, no phase interference or automatic system. Next send threshold edges through existing device and fracture owners without adding a separate hearing model.

## Stage 3 · Confirmed host · 2026-12-20

Implementation `7beaad9fd473e43a94010136803286bf5e87f331` on `feature/aiv520_physics_host` from `5aa63c4ea151d1dcf14af63e6e1d81c7af050ac7`. Changed `libraries/include/aiverselib/world/ResonanceHost.h`, `tests/libraries/mechanics520_physics_host_tests.cpp`, [delivery](resonance-initial.md), [manifest](../features/resonance.json), [plan](../gameplay/mechanics-5.2.md) and [usage](../gameplay/resonance.md).

Confirmed a bonded target with 100 health took 35 damage once, held at 65 under continuous drive, and reached 30 after release and retrigger. Verified switch power, exhausted SHATTER keys with retry, stale and duplicate ticks, deleted target replacement and independent ECHO audibility. One pulse per channel per tick. Next batch shared routes where needed and test selective destruction against a neighbouring support.

[Recorded commands](../evidence/mechanics520-physics-host.json) and [output](../evidence/mechanics520-physics-host.log.txt). Apple Clang C++20 with warnings as errors, ASan and UBSan on the C++ host passed Fixed and Float using the unchanged Release Box3D archive from POLARIS stage 2. ECS and layer audits passed. Genre registry checked. Feature checks remain partial. The standalone compute catalog check flagged the two new host exemption records. The integrator owns these entries, feature policy and CMake test registration. No new compute kernel. CTest, full Mac quick, Studio, network, non-Mac targets, device backends, CI and AIVERSE demos NOT RUN for stage 3. No release claim.

## Stage 4 · AIVERSE interactive exhibit

Implementation `5e3184428a5e63dac020ec24ac00e88cee2af1c9` on `feature/aiv520_physics_lab` from `3a6fcad1607661c1fc0476952de7a6cc9f80df3a`. Changed `demos/mechanics520/Resonance.cpp`, [delivery](resonance-initial.md), [manifest](../features/resonance.json) and [plan](../gameplay/mechanics-5.2.md).

Two forks on one branching FRACTURE graph use propagate and advance. The 160 Hz signal raised the right fork above threshold, disconnecting the common bond dropped both below threshold, reconnecting restored the response and 80 Hz excited the left fork. The display is mechanical and silent. Selective destructive tests and cavity detection remain open.

Standalone test against the integrator's common Lab.h with a temporary recording Canvas and a real Simulation. Apple Clang `-std=c++20 -Wall -Wextra -Werror -O0 -ffp-contract=off -DAIVERSE_SIM_PHYSIS=0`, `AIVERSE_NUMERIC_FLOAT=0` and `=1`. Linked the three exhibit files with `engine/core/Fixed.cpp`, `engine/core/FixedMath.cpp`, `engine/data/Json.cpp`, `engine/sim/Simulation.cpp` and a temporary host. Each mode and language (RU, EN) passed ten submitted commands at 60 Hz with order 0,1,1,0,1,0,0,1,0,1 and 180 ticks each. Status changed by tick 60 on every attempt. Zero reported ECS access violations. Checked Canvas bounds, labels of at least 24 units and bilingual text limits. The temporary host, previews and shared header are excluded from this branch.

`python3.12 -B tools/agents/check_feature.py docs/features/polaris.json docs/features/resonance.json docs/features/umbra.json` passed partial validation. The combined lab owns Lab.h, input, WebGPU, browser verification and durable integration evidence. Browser, merged-tree Mac quick, Studio, CI, capture and publication NOT RUN in this branch. Next integrate the shared host and check cold and repeat browser startup and controls before release.
