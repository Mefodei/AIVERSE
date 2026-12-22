# MIMIC on Windows WebView2

Verified the Windows playback part of docs/features/video-mocap.json.
The [hosted job](https://github.com/chromealex/AIVERSE/actions/runs/50871551259/job/157019462415)
passed on 4427f558c0faaa13f6209ba532a45ee4e75bebbd. The packaged MIMIC
step completed at 2026-12-21 20:14:43 UTC. The verification branch
codex/mimic-webview-510 has the same product sources as
16a91f03b481ae200ec13ceb3d7c1fbc4f826fca. It changes only the disposable
workflow and test harness. Keep that branch out of main.

To repeat, dispatch ci.yml at that verification branch. The workflow
builds the Studio frontend and native Release targets on windows-2022,
checks the standalone package and gives a disposable copy verified Mesa
software OpenGL libraries. It runs tests/studio_plugins/project_compatibility.py
with the road_race template and the mimic batch. No Vulkan registry changes.

[Fixture and assertions](https://github.com/chromealex/AIVERSE/blob/4427f558c0faaa13f6209ba532a45ee4e75bebbd/tests/studio_plugins/windows_batch_mimic.py)
use the repository REEL writer to synthesize a rotated 15-frame clip
and the native estimate test to generate a 17-point SimCC test graph.
The modeling CLI creates two takes, each with three samples at stride 2
and different start times, then decodes reference PNGs using mocap_frame.
The package opens the copied clip and takes in a disposable project.
No physical camera, microphone, personal media or third-party weights.
No raw screen or image uploads.

In the real WebView2 panel the reviewer selected cut, wide and cut again.
Each pass scrubbed 1, 2, 1, 3 and returned to sample 1 before Play.
At the final sample the transport returned to Play. All 18 checks found
a viewport-intersecting SVG, joint markers, the expected sample index,
a stopped transport and the complete expected PNG in the image href.
Three automatic stops passed. These checks cover panel playback and
image binding. They do not compare final compositor pixels or establish
pose estimation accuracy. Physical camera capture remains NOT RUN.
Keep the overall platforms check open until that separate acceptance.
Mac quick NOT RUN for this documentation-only record.
