# POLARIS · Magnetic interactions

5.1.0 preview, [gameplay plan](mechanics-5.2.md#polaris--магнитные-взаимодействия--q3). The pair policy also has an optional Box3D host bridge.

| Policy | Scalar reference | GPU twin |
|---|---|---|
| Bounded pair force | `engine/mechanics/Polaris.h` | `engine/mechanics/GpuPolaris.h` using GpuReal and SPATIUM kernels |

## Native call

```cpp
#include "engine/mechanics/Polaris.h"

using namespace aiverse;
using namespace aiverse::lib::mechanics::polaris;
Magnet north{Pole::North, 1_fx, 2_fx, 12_fx};
Magnet steel{Pole::Passive, Real::fromRatio(1,2), 4_fx, 8_fx};
const Vec3 delta{1_fx, {}, {}};
const Vec3 onA = force(north, steel, delta);
const Vec3 onB = Vec3{} - onA;
```

Fields are pole, susceptibility (0 to 1), radius (0.001 to 10000 m) and pair force limit (0.001 to 1000000 N). Default material has zero response. Reject bad authoring with `valid`. Invalid fields or a nonfinite displacement yield zero force. Unlike poles attract. Equal active poles repel. A passive susceptible material follows either pole. Two passive materials have zero interaction.

Use the displacement from A to B in metres, in the same frame and from one tick. For radius R and force cap F use the smaller value on either body. Write u = delta / R and g = max(0, 8191/8192 − dot(u,u)). Multiply 2 g u by F and both susceptibilities. Reverse the sign for repulsion. This compact gameplay model softens to zero at coincidence and at the edge, with a continuous peak below 0.77 F before quantization. The small inset covers normalized coordinate rounding at diagonal boundaries in Q47.16. Apply component signs after rounding, then negate the whole result for the partner. SIMD: exempt — the scalar API reads one pair at a time with no traversal. A future batched CPU path needs independent SIMD review.

## GPU

For each candidate call `GpuPolaris<>::appendPair` to validate and append seven packed reals to one input vector. Each call reserves one output triple, including rejected pairs. Create distinct RHI storage buffers sized to 7 and 3 reals per pair (`compute::kGpuRealWords<Real>` words per real). Initialize once, dispatch inside the existing device frame, retain the buffers to the completion fence, then shut down the kernel set. Keep the CPU fallback on unsupported devices and failed dispatch. The twin shares validation and polarity admission with the scalar reference and evaluates the same force law with one shader body across Metal, Vulkan and GLES.

CTest `polaris_pairs` covers both modes. The SPATIUM GPU runners also execute both modes. For focused parity set `AIVERSE_SPATIUM_GPU_ONLY=polaris`. Deterministic output must match every component bit for bit. Float maximum absolute component error divided by max(1 N, F) must be at most 0.000002. See [handoff](../agent-handoffs/polaris.md) for backend results.

## Integration boundary

No component schema or new system is installed at this stage. Bind one Magnet per participating Entity. Read only current-generation endpoints. The optional Box3D host can apply equal and opposite impulses before its existing Scene step. Float trajectories cannot become lockstep input. CIRCUIT power routing, host scheduling, map editing, MCP and live demos remain subsequent work.

## Stage 2 · Box3D host

Enable `AIVERSE_ENABLE_PHYSICS` and link `AIVERSE::physics`. The bridge in `engine/physics/PolarisBox3D.h` reads one Magnet per participating gameplay Entity. Create one `physics::PolarisPass` resource in the gameplay World during setup. Pair this World with one authoritative Scene. Resolve a fresh list of `PolarisBinding` values between steps and pass the expected Scene tick. Never copy native handles into a portable save. Rebuild bindings after replacing or restoring a scene.

```cpp
// Setup once in the gameplay World.
world.setResource<aiverse::physics::PolarisPass>();
// At the host's pre-step barrier, after structural edits.
const auto pass = aiverse::physics::applyPolaris(world, scene, expectedTick, bindings);
if (!pass) return false;
scene.step(); // the existing scene owner does this once
```

Declare gameplay accesses through `polarisAccess()` before the existing ordered Scene step. One owner thread must retain exclusive access to the Scene during the call. Missing components, duplicate owners or bodies, invalid settings, stale generations and wrong or repeated ticks fail before dispatch. The host resolves identity, authorization and shared local axes. Both bodies must be discoverable through the non-sensor Scene overlap query. Shape proxies should contain their body origins. A maximum of 65536 candidate pairs bounds temporary storage. The pass prepares all commands before mutation. The native Scene accepts one central impulse per dynamic endpoint per active pair, with the opposite impulse on a free partner. A fixed endpoint remains stationary. No new position writer. Native scene motion is float in both builds. A deterministic force policy does not provide deterministic Box3D trajectories.

The ordered ECS and native Scene bridge is exempt from a separate GPU kernel and SIMD loop because it dispatches existing scattered queries and serial commands. Force evaluation retains its existing shared GPU twin. The test target `aiverse_polaris_scene_test` registers `polaris_scene` when physics is enabled. Automatic installation and a save schema remain pending.

## Stage 3 · Powered arm

With optional physics enabled include `aiverselib/world/PolarisHost.h`. At setup install both `physics::PolarisPass` and `polaris::Grip` resources in the gameplay world. Declare `actuatorAccess()` and submit one `stepActuator(world, scene, confirmedTick, actuator)` per confirmed Scene tick after CIRCUIT device sampling and before Scene stepping. The actuator consumes the Scene's one POLARIS pass. It supports one controlled arm and one dynamic part. Use the plain pass for multiple independent pairs. Run the actuator even on power loss or after a binding goes stale.

The power and optional reversing devices require fresh samples. Unavailable inputs fail closed and release the weld. Reversal changes the arm's effective pole only. In this API the devices own polarity, overriding binding flags. A positive `captureM` attaches an attracting part within range using a native weld at the current relative pose. Read `Grip::joint` for the actual attachment. The Scene retires it when either body dies. Recreate runtime bindings, grip and pass together with a fresh Scene.

A positive per-binding `maxAcceleration` up to 10000 m/s² limits magnetic impulse only. The force limit uses native mass and divides available headroom between all potential peers. Below the supported minimum force the endpoint is disabled. Zero retains the authored force cap. Contact, weld and external impulses remain the solver's responsibility. The new host dispatches device state and native serial commands, exempt from separate SIMD and GPU work.
