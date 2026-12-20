# Video mocap (MIMIC): animation from ordinary video

MIMIC turns ordinary footage (a phone video, a webcam, a recording) into skeleton animation for any humanoid model.
You don't need a suit or markers. It ships in release 4.2.0: the CMake flag `AIVERSE_VIDEO_MOCAP` is ON by default
once the engine version is 4.2.0. In earlier builds, configure with `-DAIVERSE_VIDEO_MOCAP=ON` to get the operations
and the Studio panel.

## Native streams in 5.0

Register the neural estimator at startup. createPoseEstimator returns a stream
record with its landmark set, crop and inference resources. Pass it by reference
to captureFromVideo or call estimatePose(state, image, result, error) for one
picture. A cut resets state.next. Register another kernel at startup using
registerPoseEstimator(name, description, setup, estimate). Repeating an
identical registration is safe. A conflicting operation for a live ID is rejected.

The optional file regression uses the Halpe26 model and both silent Mixkit
excerpts described in the MIMIC acceptance handoff. Run the estimate test with
the arguments below. It checks all 36 timestamps, detections and keypoint counts.

```sh
"$BUILD_ROOT/aiverse_video_mocap_estimate_tests" --halpe26-pair "$POSE_MODEL" "$CLIP_4855" "$CLIP_32743"
```

## Pipeline

1. **Keypoints.** There are two ways to get them:
   - Estimate them inside the engine from a project video. The in-engine estimator `neural` runs the project's own
     ONNX pose model through SYNAPSE. Layout presets: `rtmpose-coco17`, `rtmpose-halpe26`, `rtmw-wholebody133`
     (face and hands too) and `vitpose-coco17`.
   - Import a keypoint file. Supported files are MediaPipe output, the raw-set files written by
     `tools/mocap/mediapipe_landmarks.py`, OpenPose JSON and the native `aiverse.landmarks` format.

   Nothing is downloaded: the model and the video are files in your project.
2. **Clean up.** This step removes outliers, fills short gaps and smooths the track. Offline smoothing uses LOESS;
   live smoothing uses a One Euro filter. Bone lengths are made constant.
3. **Lift to 3D** (2D tracks only). Each frame is lifted along perspective rays using the subject's height and the
   camera's field of view or focal length.
4. **Feet.** The ground plane is found, then foot contacts are detected and feet are locked while planted (knee IK).
   For hip-centred data (MediaPipe world landmarks), the root path is rebuilt from the steps.
5. **Solve.** The track becomes rotations on any humanoid rig. Roles are suggested from bone names, or you give
   them. The clip is written into the authoring model as an undoable edit and can join a Motion Director sequence as a
   reference clip. Face blendshapes (52 channels) and 21-point hands drive VIVID faces and finger chains.

Every heavy step has a GPU twin (Vulkan, GLES and Metal) that is checked against the CPU code within a stated
tolerance. Details are in [docs/agents/motionweave.md](agents/motionweave.md), section "Video mocap (MIMIC)".

## Finger tracks

Use a WholeBody estimator (for example `rtmw-wholebody133`) or import raw `wholebody133`
frames. The capture keeps the original 26 body joints. When hand observations are
available, the optional `hands` field in `aiverse.landmarks` v1 has one entry per
frame, left hand first. Each side is a flat array of 21 groups of x, y, z and confidence,
in wrist, thumb, index, middle, ring and little finger order. Confidence zero means
an absent observation. `handSpace` is `world` (metres) or `image` (display pixels),
with Y up in both. The body lift and cleanup preserve the original hand observations.
`flipHandRows` converts display rows to Y-up coordinates for two hands.
This fixed-size input conversion is exempt from a GPU twin.
An image track stays planar after lifting the body. Projected fingers cannot recover
occluded motion, depth or contact between hands.

- Request `mocap_get` with `{"name":"take","from":0,"count":1,"includeHands":true}`
  to inspect `frameData[0].hands`. Without the flag, frame pages stay compact.
- Run `mocap_solve` with `dryRun: true` and inspect the clip channels before writing.
  Set `fingers: false` for the previous body-only result. A rig needs hand roles and
  recognisable index, middle and little finger chains to establish a palm frame.
  Prefer explicit finger names. Incomplete or collapsed observations skip that hand
  for that frame, leaving the fingers at bind pose.
- Native callers can use `solveTrackWithFingers` in `FingerSolver.h`. The original
  `solveTrack` remains body-only. Old recordings without observations must be
  reimported or re-estimated to animate fingers. Older writers can drop the extra fields.

## 5.0 file workflow

To process a short take from a longer file, set **Start (s)** and **End (s)**
in Studio. Both bounds are inclusive. Leave the end empty to continue to the
last frame. **Frame step** 2 keeps the first picture inside the range and then
every second picture. **Frame limit** counts only kept pictures. An empty limit
or zero keeps them all.

A matching MCP request looks like this.

```json
{"name":"walk_cut","video":"video/take.mov","start":1.2,"end":3.8,"stride":2,"maxFrames":20,
 "options":{"model":"models/rtmpose.onnx","preset":"rtmpose-coco17"}}
```

Pass it to `mocap_estimate`, then use `mocap_get` with `name`, `from` and
`count`. Each returned frame has the capture time `t` in seconds from the
requested start. For new file estimates, `videoTime` is the actual source
presentation time in seconds. Pass that value to `mocap_frame` as `time`.
The native reader keeps exact microseconds in `VideoCaptureResult::videoPtsUs`.
The saved track stores these as an optional `videoPtsUs` array alongside
`frames`. Range settings are in `mimic` and returned as `meta`.
Validation and timestamp serialization are I/O and control work, exempt
from a GPU twin. The kernels and their tolerances are unchanged.

When paused, Studio retrieves the picture for the selected pose even on
variable-rate movies. The timeline starts at the first saved pose. The ruler
steps through saved poses in order. With the slider focused, use the arrow
keys to advance or go back one pose. The counter starts at 1 and the time
comes from the saved timestamps, so steps may span different intervals.
Playback
hides the still picture while the skeleton advances. For external keypoints
and older tracks without source timestamps, the overlay uses `t`. Re-estimate
old trimmed tracks to recover their original file alignment.

To check the file workflow without opening a device, run the following
commands from the repository root in an enabled Mac build.

```sh
"$BUILD_ROOT/aiverse_video_mocap_estimate_tests" --files-only
python3 tests/animation/video_mocap_ops.py "$BUILD_ROOT/aiverse_modeling" . \
  "$BUILD_ROOT/aiverse_video_core_test" "$BUILD_ROOT/aiverse_video_mocap_estimate_tests" --files-only
```

These checks use generated MJPEG, a rotated test movie and the synthetic
REEL demo. The SimCC test graph checks the file and timestamp workflow.
Evaluating accuracy on people requires separate pose weights and footage.

## In Studio

Open the **Video mocap** panel from the animation windows. The panel lets you:

- Pick a capture.
- Import a keypoint file, or estimate keypoints from a video with a pose model.
- Check the skeleton over the video picture. Colour shows confidence: green is sure, amber is doubtful, red is weak.
- Read the per-joint coverage.
- Follow the timeline lanes: planted feet, frames without a person, frames with few joints.
- Run **Clean up**, then **Put on a model**, starting with a dry run. Roles the capture can't drive are listed.
- Preview a **Webcam** through the same pose model and record a take as a new capture.

## From an agent or MCP

| Operation | What it does |
|---|---|
| `mocap_estimators` | Backends, model layout presets, keypoint sets |
| `mocap_import` | Keypoint file (`file`) or inline document (`document`), optional face file |
| `mocap_estimate` | Project video and `estimator: "neural"` with `options.model` and `options.preset`; range and stride |
| `mocap_get` | Summary, frames for overlays (at most 600 per call), `contacts: true` for planted-foot flags |
| `mocap_process` | Clean, lift, feet, with a report for each step |
| `mocap_solve` | Onto a model (`expectedModelRevision`, `dryRun`), optional `sequence` |
| `mocap_frame` | A video picture as PNG (display orientation) |
| `mocap_estimate_picture` | One PNG or JPEG picture (webcam preview); writes nothing |
| `mocap_record_camera` | Records a capture live from a camera (`device` from `camera_list`, or `file:<video>` to replay a clip as a camera) for `seconds` |

Captures are stored as `mocap/<name>.landmarks.json` and `mocap/<name>.face.json` in the project.

Typical session:

```
mocap_import   {"name": "walk", "file": "capture/walk.json"}
mocap_process  {"name": "walk"}
mocap_solve    {"name": "walk", "model": "hero", "dryRun": true}
mocap_solve    {"name": "walk", "model": "hero", "expectedModelRevision": 4, "sequence": "scene", "expectedSequenceRevision": 2}
```

## Live camera in a game

`engine/animation/capture/LiveCapture.h` turns a REEL camera into live keypoints. Ask for camera permission first
(`engine/platform/CameraPermission.h`, `"camera": true` in game.json), then each tick:

```cpp
video::CameraCapture cam;                       // cam.open({.device = "", .width = 1280, .height = 720}, &err)
capture::LiveMocap live(*estimator);            // estimator from createPoseEstimator("neural", {...})
if (capture::pumpCamera(cam, live) && live.hasPerson())
    drive(live.current());                      // image-space joints, One Euro smoothed, never blocks
```

`live.startRecording()` / `live.stopRecording()` give an image-space track with the unsmoothed estimates; process and
solve it like any other capture. Camera pictures are presentation-side input and never enter the deterministic
simulation directly.

## MediaPipe sidecar

```
pip install mediapipe
python3 tools/mocap/mediapipe_landmarks.py --model pose_landmarker_full.task --video take.mp4 --out capture/take.json
python3 tools/mocap/mediapipe_landmarks.py ... --image    # pixel landmarks, to be lifted by mocap_process
```

The `.task` model comes from Google's MediaPipe model page.

## Good footage

- One person, the whole body in frame, a camera that doesn't move.
- Side or three-quarter views give the best depth. Facing the camera works, but the step length is less certain.
- Upper-body footage drives the arms and head without root motion. A head-and-shoulders shot has nothing to drive
  the body, so `mocap_solve` refuses it with that reason.

## Limits

- Only Apache-2.0-class models are supported (RTMPose / RTMW, MediaPipe). SMPL-based models are not.
- The in-engine estimator follows one person. It has no person detector; the crop follows the previous frame.
- The webcam preview runs at a few pictures per second through the operation bridge. It is for checking poses and
  recording short takes.

### Replaying recorded hand motion

The optional Mac acceptance uses the TensorFlow.js
[ASL fixture](https://github.com/tensorflow/tfjs-models/tree/master/hand-pose-detection/test_data).
Place `asl_hand_3d.full.json` in `$FIXTURES`. With MIMIC enabled, run

```sh
python3 -B tests/animation/video_mocap_asl.py "$BUILD_ROOT/aiversemcp" "$FIXTURES"
```

For fresh inference add `--detect`, place `asl_hand.25fps.mp4` from the same
source and the [MediaPipe hand model](https://storage.googleapis.com/mediapipe-models/hand_landmarker/hand_landmarker/float16/1/hand_landmarker.task)
in that folder, and provide FFmpeg, NumPy and MediaPipe (tested with 1.5.0).
The test checks file hashes before use. It reads a file and never opens a camera.

The clip supplies one hand. The fixture anchors its 21 points to a stationary
body at 25 fps, leaving the other hand absent. MCP imports the WholeBody track,
bakes finger rotations, saves the clip and verifies undo and redo across opens.
This exercises the external keypoint import workflow. It does not assess ASL
meaning, a full-body detector or physical camera behavior.
