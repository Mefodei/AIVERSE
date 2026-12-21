# UMBRA · Simulation contours

5.1.0 preview, [gameplay plan](mechanics-5.2.md#umbra--материальные-тени--q3). The native policy projects one authorized triangle under a point light onto a horizontal receiver. The result is a geometric contour. The second stage adds one-way support. Pinning remains pending.

| Policy | Scalar reference | GPU twin |
|---|---|---|
| Project one triangle | `engine/mechanics/Umbra.h` | `engine/mechanics/GpuUmbra.h` via GpuReal and shared SPATIUM kernels |

```cpp
#include "engine/mechanics/Umbra.h"

using namespace aiverse;
using namespace aiverse::lib::mechanics::umbra;
Projection p;
p.source = {0_fx,2_fx,0_fx};
p.caster = {{{0_fx,1_fx,0_fx}, {1_fx,1_fx,0_fx}, {0_fx,1_fx,1_fx}}};
p.receiverY = 0_fx;
const auto outline = project(p);
```

Select the active source, authorized caster and receiver from the same committed simulation tick. Use metres in one local frame with every input coordinate in [−128,128]. Do not sample render meshes, shadow maps, quality settings or the camera. The light must be above the receiver, every vertex on or above it and at least 0.001 m below the source. When any vertex would require magnification above 16, reject the whole primitive. Split or rebase larger scenes in the host.

For each vertex, multiply its XZ displacement from the source by the ratio of light height above the plane to light height above the vertex, then add the source XZ. The output preserves input vertex order. A contour with twice its projected area below 0.001 m² is rejected. An empty optional means no usable contour. The example produces (0,0), (2,0), (0,2). SIMD: exempt — single primitive without CPU batch traversal.

`GpuUmbra<>::append` stores twelve packed reals per eligible primitive. A rejected input adds no packet. The caller owns separate RHI storage buffers and retains them to the completion fence. Dispatch within a device frame. Decode six reals in XZ pairs per primitive and apply `checkedContour` before use. Each real uses `compute::kGpuRealWords<Real>` words. Use the scalar fallback when compute is unavailable. SPATIUM runners with `AIVERSE_SPATIUM_GPU_ONLY=umbra` compare Fixed coordinates bit for bit and FloatReal with maximum absolute error 0.0015 m per axis. The host must keep one simulation authority. Floating-point classification near the minimum-area boundary can differ across devices.

The headless and device fixtures cover geometry. Live server/client sessions with different graphics settings, scene binding, ECS installation, editor workflows and support transitions remain pending. See [handoff](../agent-handoffs/umbra.md).

## Stage 2 · One-way support

Include `engine/mechanics/UmbraSupport.h`. A host can opt a live ECS owner into support by passing two consecutive projected contours of the same primitive with matching vertex order. Keep the receiver height fixed. Pass the rider's XZ point and square half-width (0.01 to 16 m). `carry` requires all four corners inside every edge, preserves the rider's barycentric position during deformation, and rejects a collapsed or reversed primitive or loss of clearance. Interpolate displacement to avoid accumulating stationary drift.

Initialize an empty optional `Contact` for each rider each tick. For every eligible contour, call `consider` with that owner's generation, receiver height, previous and current feet heights, vertical velocity and the motor's drop-through flag. The existing `oneWaySupports` policy gates each offer. The highest candidate wins, then the lowest packed live entity. One owner per primitive. Apply the winning contact once with `applySupport` before normal locomotion. The collision owner must sweep the proposed horizontal delta, return false without movement on blockage, and resolve ordinary vertical landing at the chosen height. Existing ground takes precedence. No replacement Transform writer or support cache. Complete scene hydration and live-client checks are pending.

The scalar API tests one contact (SIMD exemption). Ordered ECS admission and arbitration are control flow (GPU twin exemption). The geometric twin packs fifteen reals per accepted `appendSupport`. Use `dispatchSupport` with a separate three-real output per candidate containing delta X, delta Z and an accepted flag. Retain the same fence and fallback rules as projection. The fixture checks decisions and deterministic coordinates exactly. Floating displacement tolerance is 0.001 m. Use one authority for contacts near edge tolerances.

## Stage 3 · Confirmed rider

Add `umbra::Pin` alongside the four ECS locomotion components. For these riders use `stepRider(world, rider, confirmedTick, dt, frame, sweep)` as the sole motion policy at the movement barrier. Declare `riderAccess()` and the collision owner's sweep dependencies. The host supplies validated command edges, current collision feedback, and one live projected layer per caster and light combination. The sweep callback must return false without moving on obstruction, and must leave the rider's ECS components and all referenced entities intact.

Existing ground wins. The highest eligible shadow wins remaining ties by packed caster and then light ID. A pin edge locks horizontal movement and jumps to this contact while carry can still move it. Releasing, dropping, losing the specific light or caster, or a failed sweep removes the lock. A different valid shadow can support the rider without inheriting the pin. The held wish survives for immediate resumption. The ECS motor owns tick admission, velocity and output. Arbitration and command selection are sequential control, exempt from GPU and SIMD duplication. No renderer shadow resource is involved.
