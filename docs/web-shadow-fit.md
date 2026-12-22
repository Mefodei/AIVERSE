# Directional shadows for a moving inspection camera

Start from the receiver patch in renderer units every frame. Include the
complete transformed bounds of each nearby caster that can shadow the patch.
Keep off-camera casters in the shadow draw list. Before scene submission use

```cpp
using namespace aiverse::render;
SunShadowFit fit{receiverMin, receiverMax};
fit.sunward = lightDepth;
if (!fit.includeCaster(localMin, localMax, world) || !renderer.setSunShadowFit(fit))
    return false;
camera.zNear = SunShadowFit::inspectionNear(orbitRadius, minimumClearance);
```

For an aerial orbit call `fit.setSurvey(target, target-eye, sunDirection, orbitRadius)`
before including casters. It assumes Y up. Supply the yaw heading at vertical
pitch where the projected view direction is undefined. With constant yaw and
radius the projected receiver does not change on tilt. The forward shift
is 0.34 radii and half-width is 1.48 radii. Allow extra light depth for
distant terrain. A single map has finite reach.

Choose positive lengths in one coordinate system. Compute the smallest
sunward depth covering upstream ridges (0.01 to 40000 units). Large depth
intervals lose precision. Keep distant ridges out of the lateral fit when
they only extend depth. A rejected fit preserves the last renderer settings.
Reapply the regular bounds and precision on leaving inspection mode.
The conventional map uses these settings. SunVSM has its own coverage policy.

Use the guaranteed minimum clearance across the orbit. A changing near plane
on tilt can invalidate temporal history. For a radius of 0.617 and clearance
of 0.02 the near plane stays at 0.012. At radius 0.02 the same clearance still
gives 0.012. Include foreground geometry in the guaranteed clearance.
The near plane uses 60% of the smaller of clearance and radius.
Retain normal projection cut handling.
For a High quality HDR PRISMA view supporting temporal resolve, try

```json
{"hdr":"on","effects":[
  {"type":"temporalResolve","historyWeight":0.92,"jitterPixels":0.5,"reconstructionSharpness":0.0,"minQuality":"high"},
  {"type":"smaa","threshold":0.065,"searchSteps":16},{"type":"fxaa"}]}
```

Check temporalResolved and temporalJittered while tilting, then inspect thin
edges, low sun, an offscreen caster and a zoom across a distant ridge.
Emscripten starts with the mobile filter (8/12 fixed samples at Medium/High,
one compare at Low). Temporal shadow resolve and explicit tap overrides take
priority. Use setMobileShadowFilter(false) for the desktop sample budget.
GPU-TWIN exemption applies to per-view setup of an existing GPU pass.
No per-object simulation or persisted input is introduced.
