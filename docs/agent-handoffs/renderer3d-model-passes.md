# Renderer3D model passes (E7)

Continuation of the in-progress renderer3d-split roadmap item for 5.0.0.
From b1ea4dcc49, move queue construction, caster capture, batching, replay,
GPU preparation and the render loop into separate implementation files.
Keep the Renderer3D class, shader sources and pass scheduling unchanged.
Verify both consumers and compare Metal captures with the previous stage.

## Delivery

Base b1ea4dcc49e327c3f594f60a60f6468332ac5771. Implementation
e2a1191a0d6281d471f80e7a0c3d9747ee6dcb7f. Evidence 7b8861ecb0bccfcc508659f2419e6206e8e292e9
in docs/evidence/renderer3d-model-passes-mac.json and its .log.txt,
declared by docs/features/renderer3d-selection-pass.json.

CMakeLists.txt now shares AIVERSE_RENDERER3D_MODEL_PASSES across runtime
and recording-device tests. Both generated dependency lists contained
these seven engine/render source files exactly once.

- Renderer3DModels.cpp retains model pipelines, GI bindings, material
  quality, model device lifetime and warm-up. 8060 lines became 1204.
- Renderer3DModelQueue.cpp builds model items, applies wind and resolves
  CPU visibility and LOD.
- Renderer3DModelShadows.cpp captures and checks sun caster submissions.
- Renderer3DModelBatches.cpp packs instances and draws direct and indirect batches.
- Renderer3DModelReplay.cpp owns MACRO tile and temporal receiver replay.
- Renderer3DModelGpu.cpp owns STRATA staging, ordered LOD runs and GPU preparation.
- Renderer3DModelPass.cpp owns renderModels, occlusion and geometry draws.

Private headers Renderer3DModelDetails.h, Renderer3DModelShadowChecks.h
and Renderer3DModelStrata.h keep uniform packing, the single shared MDI
threshold, caster certificates and request layout in one place. Initial
compilation caught missing model sampling and ICB declarations, incomplete
tile and surface types, and the staging request needed by the render loop.
Explicit includes and the shared request definition resolved them.
The control checked all original implementation regions, including the
shared helpers with their new inline linkage. No shader, numerical kernel,
GPU twin implementation or CPU fallback changed. No new exemption.

## Verification

Mac x86_64 Debug on Metal. Replay the evidence argv with B pointing to the
unchanged 1a28b0babf96cd2bbbbb8b1bae7525db6de5bfbd Mac cache and S to
an isolated build directory on the build volume. Generate S/configure
first using cmake with Unix Makefiles, Debug, x86_64, tests enabled and
compiler cache, Assimp fetch, templates fetch and Studio HTML5 disabled.
The two intervening non-render code changes affect WebGPU test logic and
the Web build. The prior compute catalog is checked from current sources.
The script verifies the read-only base, compiles or verifies stamped
renderer objects and window fixture, and links or verifies eight local
executables. Four unchanged policy/contract binaries come from B.

All 11 isolated CTests passed without skips. Five aiverse_tests filters
passed 173 checks in total. ECS reported 69 known debt hits in five files and none new. Layers, twin catalog and genre checks passed.
The 12 raw RGBA8/RGBA16F color and depth captures, four skinned frames and
velocity buffer matched both the original cache and the previous submission
stage exactly. The persistent GPU scene variant also matched the four
skinned frames and velocity. No performance inference from these runs.

Additional local controls used the same target flags with -arch arm64
-Werror -fsyntax-only for the seven model files on both targets. All 14
passed. For each x86_64 target, nm -gmU on the prior submission-stage model
object and the seven new model objects gave identical sorted lists of 69
strong external text symbols. Renderer3D.h stayed byte-identical.
This does not certify external plugin ABI on other platforms.

## Boundary

Renderer3D.cpp owns one render scheduler, including pass ordering.
Renderer3D.h still holds private device state, model queues, caches and
retirement fences. renderModels and drawModelImpl remain ordered functions
inside their dedicated files. Further extraction inside either would need
explicit lifetime and ordering contracts and new frame controls.
This split leaves GameView presentation adapters untouched. In particular
engine/game/Native.h defines NativeModule::Body without an entity, and
engine/view/game/GameView.cpp still projects kHookScene bodies without a
source entity. This is separate from the renderer split and requires a
decision from the native ABI owner.

Next run the merged-tree Mac quick gate and platform checks at integration.
No full quick suite, non-Metal rendering, mobile device run, CI, main
integration or publication in this stage.
