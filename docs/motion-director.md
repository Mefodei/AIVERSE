# Motion Director: guided animation

Motion Director builds an animation clip from what the character must do rather than from keys. You draw where the
character walks, place targets for the hands, feet or pelvis, add key poses and prompts on a timeline, and a **motion
provider** turns that into an ordinary clip on your skeleton. Studio then measures how well every target was met.
Available from release 4.1.0 (CMake option `AIVERSE_MOTION_DIRECTOR`, on by default).

## The sequence

A sequence is a file `motion/<name>.motion.json` in the project. It holds:

- **Root path**: a spline (Catmull-Rom or linear, open or closed), timing keys (time → distance along the path) and
  facing (along the path, fixed yaw or look at a point).
- **Targets** (effectors): a bone or a humanoid role (`RightHand`, `LeftFoot`, `Hips`, `Head`…), keys with a position,
  an optional rotation and weight, world or root space, a fade, and contact hold for planted feet.
- **Key poses**: bone rotations (and translations) at a time with a hold, or a pose sampled from an existing clip.
- **Prompts**: text over a time range, for providers that understand text.
- **Reference clips** with start, offset, speed, weight and loop; **events** (notifies) that end up in the clip.
- **Provider** id and its parameters.

## Studio

Open the **Motion Director** panel (Animation group). Pick or create a sequence, choose the skeleton model and the
provider. The sequencer timeline shows one lane per track; click a key to edit it, arrows nudge it by a frame
(Shift: ten frames), Delete removes it. The top and side views show the path, the targets and the pose at the
playhead; drag a path point or a target to move it (the top view keeps the height, the side view keeps the depth).
Pointer gestures go through InputFlow, so they follow the user's bindings. Edits stay a draft until **Save**.

**Check (dry run)** runs the provider and lists every constraint with its error; **Write clip** stores the clip in the
model (the model's revision is checked, undo works), and **Open in Animation** shows it in the Animation panel.

## Providers

| Provider | What it does |
|---|---|
| `director.stub` | Built in. Plays the reference clips, blends key poses, follows the root path and solves targets with the engine's two-bone IK. Deterministic. |
| `neural.locomotion` | Built in (SYNAPSE). A small on-device network trained on your walk/run clips makes a gait for any speed. Parameters: `model` (an `.onnx` inside the project), `speed`, `phase`. |
| External | Your own program: a local model server, a Python script, a client for a cloud service. |

Clips from any provider except the built-in stub are measured by Studio itself, so a target reported as met really
is met (the report says "measured by Studio").

### Writing an external provider

1. Write a program that reads one JSON request on stdin and prints one JSON reply on stdout (protocol
   `aiverse.motion/1`). The request has the sequence document, the skeleton (node names, parents, bind pose, clip
   names), humanoid roles and the sequence's provider parameters. The reply is
   `{"ok": true, "clip": {"id", "channels": [{"node", "path", "interpolation", "times", "values"}]}}` or
   `{"ok": false, "error": "..."}`.
2. Describe it in a manifest `<id>.provider.json`:
   `{"id": "studio.mymodel", "name": "My model", "command": ["python3", "/path/to/provider.py"], "capabilities": {"prompts": true, "rootPath": true}, "timeoutSeconds": 120}`.
3. Put the manifest in your provider folder: the folder named by `AIVERSE_MOTION_PROVIDER_HOME`, otherwise
   `~/.aiverse/MotionProviders` (macOS, Linux) or `%LOCALAPPDATA%\AIVERSE\MotionProviders` (Windows). Press
   **Rescan** in the panel.

A project never carries provider commands, so opening someone else's project cannot start a program; Studio's safe
mode loads no external providers. Ids starting with `director.` or `neural.` are reserved. A complete example that
walks the root path and sways the spine is in `examples/animation/motion-provider/`.

## Agents and MCP

Operations: `motion_list`, `motion_create`, `motion_get`, `motion_set`, `motion_undo`, `motion_redo`,
`motion_validate`, `motion_providers` (`reload` rescans external providers), `motion_sample`, `motion_generate`
(`dryRun` first, then with `expectedModelRevision`), `motion_retarget` (humanoid or bone-path mapping onto another
rig). The workflow and rules are in the `aiverse-motionweave` skill.

## Native API

Headers in `engine/animation/director/`: `MotionSequence.h` (document, sampling, validation, JSON), `MotionPath.h`,
`MotionProvider.h` (operation registry, `generateMotion`), `StubMotionProvider.h`, `ExternalMotionProvider.h`,
`NeuralLocomotionProvider.h`, `ClipBake.h`. Batch frame evaluation has a GPU twin, `GpuMotionEval.h` (Vulkan, GLES,
Metal from one shader body), checked against the CPU within 1e-4 m and 0.02°.

In 5.0 register a native generator with MotionProviderRegistry::add(info, generate).
The function takes a const MotionRequest reference and an optional MotionProgress
pointer. Registration rejects duplicate IDs and empty functions. Lookup copies
the operation under the registry lock and generation runs after release.
Use registerExternalMotionProvider(registry, manifest, runner) for a process.
The external JSON protocol remains aiverse.motion/1.
