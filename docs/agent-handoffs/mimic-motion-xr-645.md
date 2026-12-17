# MotionWeave, XR and file-backed MIMIC in 5.0

Integrated 5bf078ca32 as f9ebd820170a3d23d972a69ea42d45722d3de840 in the A05s verification checkout.
Only reports and this handoff were added after integration. The ARM64 Mac
runs replay the original 1217 commands in isolated build scratch, using
the cached archives read-only for the focused XR run. See the fixture
instructions in studio-mimic-real-1216.md and ecs-motion-xr-1217.md.
The two MOV files were silent. No camera, microphone or headset was used.

- 186c8f8200fe97197f78d233a171e8291c52b773 records
  docs/evidence/mimic-performance-645.json. Both test clips and the Halpe26
  model matched their SHA-256 values. After warmup, 144 sampled pictures
  produced 144 detections. The six full runs yielded median throughputs
  of 0.891 and 0.869 pictures per second on the CPU. Peak process RSS was
  290045952 bytes. The detector is too slow for live 30 FPS on this path.
- e24331c339a85b562715f5804a91fd4e4294bf43 records
  docs/evidence/mimic-allocations-645.json. Four three-frame probes each
  counted 115 scalar allocation calls. The arena stayed stable and tracked
  bytes after closing the reader returned to baseline on all four passes.
  This counter does not measure total process memory.
- 6cfd65311ccf8db4358a74bd6e2b9a090973100e records
  docs/evidence/ecs-motion-xr-645.json. The graph, Unity and MotionWeave
  core checks passed 2449, 42 and 292 assertions respectively. AR session
  fixed and float, WebXR fixture, mapping, ARKit syntax, native access
  checks, offline neural gait, file-only MJPEG and 18 of 18 detections
  per real clip passed. Detection is not a labeled pose accuracy score.

The integrator updates the manifest report links. Live acquisition,
headset runtime, other platforms and full release verification remain open.

## Combined release verification

Commit 89fcd440f9a6df7ad6f7114d622054d381df2cda records the rerun on
edca205fcd0660b3a4131da7dcff6d3764ccf007 in docs/evidence/mimic-files-50-final.json
and its companion log. docs/features/video-mocap.json points to the new run.
Both hashed clips completed with 18 sampled frames apiece, stable signatures
and 26 finite keypoints. The decoder allocation probe returned to baseline
after both closes on both trials. Peak process RSS was 288161792 bytes
during the separate inference run. Shared Mac load makes throughput
unsuitable for a release performance guarantee. File input only. Device
capture and labeled pose accuracy remain unverified.
