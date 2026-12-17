# E7 · MotionWeave and XR · 2026-12-17

Branch `codex/ecs-motion-xr-1217`, integration base
`c177411a5c6a232fa1705fdf85b8d1bdf0be2d57`, source
`eace74ee01e78c2fa11cbda353a7081791d92957`.
The source commit contains the exact inventory in the changed_paths block
following this handoff in docs/features/ecs-only-migration.json.
`git diff --name-only c177411a5c eace74ee01` includes docs and tests.

## Ownership and migration

- engine/render/AnimationGraph.h and AnimationGraph.cpp separate compiled data
  from the graph compiler and store contact capability once. AnimationGraphPlayback
  owns every node and clock by value with recursive copy of sparse node records.
  Motion and controller state live in AnimationMotion and AnimationController.
  Standalone preview and ECS share the update and evaluation functions.
- engine/animation/EcsAnimationSystems.h removes the redundant active asset
  and owns optional playback, montage slots, recovery and compiled face data.
  AnimationMontage.h, PoseInertialization.h, FacialControlRig.h and
  engine/render/Animation.h separate operation inputs from processors.
  libraries/include/aiverselib/animation/AnimationCrowdSystems.h uses AnimatorPlayback.
  View candidates clear unpinned profiling after the World copy.
- engine/core/ECS.h records existing typed writable pool borrows on the owner
  before worker dispatch. No component is added. No tracked changes or hashes
  are synthesized. The serial, hybrid, graph rebind, baked and AR sync paths
  declare separate SystemAccess sets. tests/PresentationAccess.h compares the
  actual full fixture with each set and rejects a deliberately missing write.
- engine/animation/director/MotionProvider.h holds process-level generation
  operations. The external process protocol and project JSON are unchanged.
  engine/animation/capture/PoseEstimator.h binds a named setup and frame
  operation at startup. A stream owns its tracking crop and inference resources.
  Conflicting registrations are rejected. Update native plugins and rebuild.
  SIMD and GPU exemptions cover registration and host IO only. See
  docs/motionweave.md and engine/compute/ComputeTwinCatalog.h.
- engine/xr/ArSession.h consumes an input queue, a sorted timeline or
  statically linked ARKit/ARCore routines. Recorded and WebXR frames share
  local anchor handling. Native SDK state stays outside ECS. The AR scene
  reads ArAttached and mutates Transform, ArPlane, ArAnchor and structure.
  No device or input bindings were added. See skills/ui/aiverse-xr/SKILL.md.

## Validation

tools/ecs/check_ecs.py identified exactly five reductions before --lower.
The old and new JSON maps were compared before and after the write.
The only changes in tools/ecs/ecs_debt.json remove 5 + 3 + 9 virtual_sim
and 6 + 1 component_object hits. No scanner, thresholds outside the five
files or audit exclusions changed. 288 to 264 total, zero new hits.

The Mac arm64 command, source SHA and output digest are recorded in
docs/evidence/ecs-motion-xr-1217.json with its sibling .log.txt.
D is private build scratch on BUILD_VOLUME. LIB_ROOT holds the existing
Mac model, neural, codec and engine archives. Changed and dependent graph
objects, Fixed and Json were compiled directly. The shared cache was read only.
Initial direct links missed Fixed, AnimationDocument, model dependencies and
platform frameworks. The first graph run used an outdated SurfaceLocomotion
object and failed the disabled-leg fixture. Rebuilt SurfaceLocomotion, rig,
contacts and IK from the integration tree. The fixture and limits are intact.
The actor compile exposed a missed montage call, now migrated. Earlier syntax
commands lacked the target's ImGui include path and source directory define.
A stale header copy assignment was replaced with a deep copy followed by move.

| Subsystem | Status | Focused evidence and remaining work |
| --- | --- | --- |
| Graph, controller, presentation | implemented in source | 2449 graph, 292 MotionWeave core, 42 Unity assertions. Deep and COW copies, jobs, view preparation, facial rig, overlays and access audit. Integrated host rebuild pending. |
| Crowd | implemented in source | Baked clock and blend copy, missing-texture guard and phase handoff. No GPU draw or benchmark. |
| Motion Director | implemented in source | Stub, external runner and trained neural gait fixture. No live external service. |
| MIMIC | implemented in source | Synthetic video and two silent 18-frame Mixkit excerpts. Detection and timestamps only, no labeled accuracy claim. |
| AR | partial | Session in both numeric modes, anchor sync, tools, retry, depth, WebXR fixture, native mapping and ARKit syntax. No SDK runtime or hardware. |

The file-only run uses the fixtures from studio-mimic-real-1216.md.
POSE_MODEL is the RTMPose-m Halpe26 ONNX with SHA-256
`26f3a19e61304a600dfb82d1001d41d24343b89fc70a33ffc84657e0b0bf2ecf`.
CLIP_4855 and CLIP_32743 are the silent 768 by 432 Motion JPEG test cuts.
Only test files were read. No camera, microphone, phone or headset access.

The synthetic MJPEG fixture measured a maximum error of 1.23 px. Each real
clip returned 18 detections in 18 frames with 26 points per frame and
strictly increasing presentation times. SYNAPSE also ran the gait ONNX.
The direct links emitted deployment target warnings for cached objects built
for newer macOS. No other warnings were found in the focused build logs.
The scratch directory stayed below 80 MiB. No Android NDK or ARCore headers
and no Emscripten compiler were available. ARKit was syntax checked only.

The structural feature check passes. The shared --ready check on the source
commit still reports platforms marked not_run and 16 previous reports whose
tested trees differ from the current ECS scope. Keep their history. Refresh
that evidence and complete the platform checks before release.

## Integration

Rebuild native dependents, regenerate the combined roadmap feed and refresh
the shared ECS gate on the integrated tree. Do not copy this branch's entire
debt file over another agent's reductions. Preserve the union of deletions.
No full Mac run, CI, main changes, publication or push.
