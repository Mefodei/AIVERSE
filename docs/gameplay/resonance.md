# RESONANCE · Mechanical response

5.1.0 preview, [gameplay plan](mechanics-5.2.md#resonance--механический-резонанс--f3). A source drives a receiver once per fixed tick. The normalized envelope represents the level of mechanical excitation. It omits carrier phase and sound synthesis.

| Policy | Scalar reference | GPU twin |
|---|---|---|
| One receiver tick | `engine/mechanics/Resonance.h` | `engine/mechanics/GpuResonance.h` via GpuReal and shared SPATIUM kernels |

```cpp
#include "engine/mechanics/Resonance.h"

using namespace aiverse;
using namespace aiverse::lib::mechanics::resonance;
Drive motor{80_fx, 1_fx};
Resonator beam{80_fx, 5_fx, Real::fromRatio(1,4), Real::fromRatio(3,4)};
Real prior{};
const Response response = advance(motor, beam, prior);
```

A drive supplies a frequency in Hz and normalized intensity from 0 to 1. Zero intensity switches it off. Active frequencies and the natural frequency must be positive and at most 20000 Hz. Half-width is 1 to 20000 Hz. Damping and threshold are greater than zero and at most 1. Use `valid` before storing authored values. Invalid input preserves the prior level and produces no rising edge.

Let δ be the drive frequency minus the natural frequency, and w the half-width. The target level is intensity times w²/(w² + δ²). At either half-width offset, the response is half the tuned response. Every tick removes the damping fraction of the remaining error, with a minimum step of 1/65536 that stops exactly at the target. An unpowered source therefore settles to zero. A threshold crossing requires the previous level below the threshold and the new level at or above it. Persist only the committed level in the ECS host. Replaying a transition with the same prior level reproduces the edge. The host must consume it once per confirmed tick.

The CPU reference takes one input state and returns one response. SIMD: exempt — there is no CPU batch traversal. `GpuResonance<>::appendSample` validates the input and packs five reals per accepted sample. The caller owns separate input and output storage buffers, with one result per receiver, using `compute::kGpuRealWords<Real>` words per real. Dispatch inside a device frame and retain storage through the completion fence. On failure apply the CPU policy. Compute rising edges on the host from the accepted result and previous level. Use the same authority for a whole simulation. The float error tolerance does not ensure the same threshold decision near equality.

Tests cover scalar excitation and release in both modes. SPATIUM runners with `AIVERSE_SPATIUM_GPU_ONLY=resonance` compare Fixed results bit for bit and FloatReal with maximum absolute error 0.000002. See [handoff](../agent-handoffs/resonance.md) for backend results. Automatic ECS installation, durable event delivery and editor workflows remain subsequent stages.

## Stage 2 · Structural propagation

Include `engine/world/ResonanceLinks.h` at the world assembly boundary. Run `propagate(world, sourceEntity, drive, retention, hopLimit)` after `fracture.support` for one drive in one confirmed tick. `linkAccess()` declares reads of the existing Member and Bond pools. The host chooses the pulse and consumes each arrival via `advance`. Missing arrivals use a silent source to let the envelope decay. Invalid source, gain or bounds return an empty optional. An admitted pulse with zero energy has no arrivals.

The read-only bridge rebuilds a temporary graph of live, attached members. It rejects severed links and stale generations. Parallel links use the highest remaining strength fraction. Existing `lib::bfs` chooses a shortest-hop tree with packed generation IDs in sorted adjacency order. This tree models one propagation path per receiver, with no reflection or reinforcement on cycles. Truncate at the hop limit. At each vertex divide incoming energy equally between its local response and its children. Each outgoing share is scaled by the supplied retention and the bond's undamaged fraction, both within [0,1]. Fixed divisions truncate. Any remainder dissipates. Never combine independent pulses under the same budget.

The graph and output are transient. Endpoint admission, existing BFS and event ordering are orchestration (GPU twin exemption). The scalar propagation walks parent-dependent scattered connections (SIMD exemption). Independent edges at one level can use `GpuResonance<>::appendLink` and `dispatchLinks`. An accepted packet contains four packed reals, and each edge produces one packed real. Retain the same fence, fallback and exact or 0.000002 tolerance rules as the receiver. The CPU bridge does not dispatch a device or read back in the simulation. Automatic host wiring remains pending.

## Stage 3 · Threshold outputs

Include `aiverselib/world/ResonanceHost.h` and add a `Receiver` to a dedicated CIRCUIT switch. Bind one generation-safe member. A positive damage amount requires a SHATTER chunk. Declare `receiverAccess()` and call `stepReceiver(world, switchEntity, confirmedTick, pulse)` on the confirmed support graph before the next switch synchronization and SHATTER apply stage. Use a silent pulse on idle ticks. One channel evaluates one source and one member. Each call computes a fresh route for that receiver, suitable for a small number of channels.

The switch follows the threshold level. Only a rising edge queues damage. Rejected damage leaves the switch, envelope and tick unchanged so the host may retry. A missing source decays normally. A detached or deleted receiver target clears the level and releases the switch. No command enters ECHO. This ordered delivery uses existing graph and envelope kernels, exempt from additional GPU and SIMD implementations. Durable channel registration is pending.
