# MIMIC recorded hand regression and MCP audit

Branch codex/pr653-654-51. Tested 73edb2bfefac91507f2613cbd176d0a2b0a81df5 after
the roadmap repair in a5004c699e41b3220cbe3b64d57c17f109839515. The native
sources are unchanged since a30aefdcad8aef7870495d43991b89c07e932118. See
[build scope](pr653-654-51.md) and [recorded commands and results](../evidence/pr653-654-acceptance-73edb2bf.json).

- tests/feature_gate_test.py now returns the linked editor ports and standalone
  device list in the mock, with negative cases for missing and unfiltered lists.
  The live MCP registry passed independently. All 27 gate tests passed. The
  earlier 26-case suite failed three fixture tests. No production rule changed.
- tests/animation/video_mocap_asl.py imports a hand track at 25 fps using the
  [TensorFlow.js fixture](https://github.com/tensorflow/tfjs-models/tree/master/hand-pose-detection/test_data).
  The reference track and a fresh MediaPipe 1.5.0 decode each passed 325 frames
  through a stationary WholeBody rig. The 15 right finger rotations changed
  and were normalized, the body remained identical, and save, reopen, undo
  and redo matched. Median landmark difference from the reference was 0.128 mm.
  This measures agreement with a second estimator output, not ground truth.
  See docs/video-mocap.md for fixture setup. No recording or model in the tree.
- The Metal CTest video_mocap_gpu_metal passed on the native GPU, and its
  executable passed again during evidence capture. Its separate 240-frame test
  measured a maximum finger error of 0.0000393 degrees against a 0.01 degree limit.
  The web UI suites videoMocap.test.mjs and motionDirector.test.mjs passed all
  20 cases with Node 22. Site validation passed and the optional mobile sky test
  was skipped. The combined Mac quick was running when this record was written.

The earlier Windows and Mac reports retain their original scope. This run covers
external hand observations with a synthetic body, not a physical camera,
a new installed Studio WebView or verification on all release platforms.
Complete that coverage and publication before integrating the draft.
