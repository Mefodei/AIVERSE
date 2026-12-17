# MIMIC file inference on Mac ARM64

The timed run used `325fae1ad5156505fcb952483b1b53f385305fc7`. The timing evidence
commit `577882005276edea3d7173456467af03d891f6d3` is the input to the allocation test.
Allocation evidence commit `7a0228ce3aa1626230a686952fbd8a1ba0a24b30`.
The source is unchanged since the combined Mac quick at
`4412f941cb7e3615a29ba7c3eb36533d44fe319f`. All eight animation_video_mocap
tests passed there. This stage updates `docs/features/video-mocap.json` and
records the two reports and this handoff. No production changes.

## Reproduce

Use the external model and two silent test cuts described in
`docs/agent-handoffs/studio-mimic-real-1216.md`. Place references named
`pose.onnx`, `4855.mov` and `32743.mov` under private scratch `$M` on
the build volume. Use a private TMPDIR there. Run the recorded argv from the
repository root. Each command verifies SHA-256 of all inputs before running.
The report and its sibling .log.txt contain the source, compiler flags and data.

- `docs/evidence/mimic-performance-1217.json` measures wall and process CPU
  time, activation storage and process high-water RSS.
- `docs/evidence/mimic-allocations-1217.json` counts scalar operator new
  calls and bytes in a separate executable. The allocation probe stays
  outside the timing measurements.
- The first attempt to link a cached video archive failed on architecture
  mismatch. Both successful probes compile the native file reader, built-in
  Motion JPEG decoder and optimized CPU neural units from source. They use
  the production captureFromVideo and registered neural estimator with the
  RTMPose-m Halpe26 model, a single SYNAPSE calling thread and no worker pool.
  The input is two 18-frame 768×432 MOVs at 30 Hz. Audio tracks are rejected.

## Timings

A single process loads the model once and reuses the session. Capture resets
the tracking crop at every cut. One three-picture warmup per clip precedes
the timed runs. The order alternates within each pair. The C12 selection
starts at 81 ms, ends at 300 ms, strides by two and stops after three samples.
Every selected source PTS must agree with the 30 Hz grid within 1 µs.
The full runs use all 18 frames. The test checks one detection on every
kept frame, 26 finite keypoints with finite scores, and unchanged signatures
of timestamps, coordinates and scores across repeats of each input and range.
This measures repeatability. Labeled joint accuracy remains unverified.

Model setup took 156.206 ms with file data already read for hash validation.
Reader opening took 39–198921 µs across timed trials.
Both are excluded from capture time. The table includes seeking, decoding,
image conversion, crop, inference, keypoint decoding and track assembly.
CPU share is aggregate process CPU time divided by wall time per group.
This measures scheduling effects on a shared host without assuming exclusivity.

| Mixkit | Pictures | Trials | Median ms | Range ms | Median CPU ms | Pictures/s | CPU share |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 4855 | 3 | 6 | 3383.412 | 3373.197–3405.142 | 3340.331 | 0.887 | 98.67% |
| 32743 | 3 | 6 | 3385.196 | 3367.969–3443.252 | 3341.532 | 0.886 | 98.64% |
| 4855 | 18 | 3 | 20845.387 | 20742.069–20942.128 | 20376.347 | 0.864 | 97.71% |
| 32743 | 18 | 3 | 20913.113 | 20320.074–20930.894 | 20382.965 | 0.861 | 97.89% |

The timed runs covered 144 estimated pictures. The sustained CPU rate is
below the source frame rate. Keep this workflow offline. Whole Studio or MCP
requests include different work, so previous Mac and Linux measurements
cannot establish a speedup here.

## Memory

The neural activation arena held 7667712 bytes. Peak sampled
process RSS reached 280.3 MiB. The following independent short-take
probe measures scalar C++ allocation traffic inside captureFromVideo.
Peak and return deltas compare against the opened reader. The last column
compares live bytes after dropping the capture and reader with the count
before opening the reader. Both passes retained the same neural arena.
The counters exclude direct C allocations, over-aligned allocation calls,
allocator metadata and OS caches. Traffic is cumulative over the call. Tracked live bytes returned to their
initial level after each short take. This does not imply a drop in process RSS.

| Clip | Repeat | Calls | Requested bytes | Peak delta | At return | After close |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 4855.mov | 0 | 115 | 8181435 | 2768802 | 117170 | 0 |
| 32743.mov | 0 | 115 | 8317269 | 2859358 | 207726 | 0 |
| 4855.mov | 1 | 115 | 8181435 | 2768802 | 117170 | 0 |
| 32743.mov | 1 | 115 | 8317269 | 2859358 | 207726 | 0 |

## Scope

Prior Mac Studio and Linux GTK checks retain their original revisions.
Current reports cover file-only CPU performance and the combined Mac tests.
No camera, microphone, mobile device, physical GPU benchmark, Windows
WebView, live latency, longer labeled footage, publication or CI in this stage.
Implementation, platform and publishing acceptance remain open. No model,
video, keypoints or user-specific paths were added to Git.
