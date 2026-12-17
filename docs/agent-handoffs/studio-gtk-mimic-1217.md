# MIMIC in Linux GTK Studio

Verified 0bdc697abfbb531967ec5f6d7773b71d388483e6 using the linked
Linux package built for 4770a736b9820e8f4b0d99fbc5ac139a42569dce.
See docs/evidence/studio-gtk-mimic-1217.json for the complete invocation
and docs/evidence/studio-gtk-mimic-1217.log.txt for the output. The
container, compiler, Studio packaging and LVP_ICD settings are described
in studio-gtk-1217.md. Sources and preparation of the two test files and
the model are described in studio-mimic-real-1216.md.

Only the two silent MOV excerpts and pose.onnx were copied into the
offline test environment. The recorded test checks all three SHA-256
values, creates a new project with no take files, runs mocap_estimate
in Studio and requests the video_mocap panel through MCP. No phone,
microphone, camera or personal media. No model or source movies in Git.

| Subsystem | Status | Remaining work |
|---|---|---|
| RTMPose-m Halpe26 | implemented in source | Found a person on all six sampled frames. Labeled reference data needed for accuracy. |
| WebKit playback and overlay | implemented in source | Linux and Mac passed. Native Windows WebView remains. |
| Motion Director | implemented in source | Mac reference round trip in studio-gtk-1217. Combined gate remains. |
| Performance | partial | No controlled comparison or real-time acceptance. |
| Devices | not tested | File-only scope. |
| Publishing | partial | RU and EN site materials checked locally. Publication belongs to the integrator. |

All three runs on ARM64 Linux went through the same two short inputs.
Initial MCP durations 23.196 s and 23.799 s. A second pass at 26.270 and 25.968 s
included trailing whitespace in a diagnostic. Repeated without the
extra print to keep the raw output verifiable. Recorded run 21.755 s
and 22.786 s. These include task and host overhead on a shared machine.
The reviewer switched cut, wide, cut, scrubbed 1, 2, 1, 3 each time and
compared the entire displayed image in 8192-character chunks against
mocap_frame at 0.100000, 0.166666 and 0.233333 seconds. Twelve image
comparisons passed with joints present. All three playbacks stopped
on sample three, 0.13 s on the local ruler.

## Integration notes

- Mac report c556eb3bf266e2128e54045385010aeed1dc1c6a and Linux report
  4770a736b9820e8f4b0d99fbc5ac139a42569dce cover the GTK and MCP fixes,
  the five catalog migrations and Harbor. The API is 5.0. The product
  version in this branch remains 4.2.0 pending release integration.
- Preserve the other owner's save and replay changes and RU and EN
  migration guides from 4e9892c65fec117b821706b1eb87a8c5dbfd68e7.
  They link to the rename table in docs/api-versioning.md. Combine both
  sets of manifest, roadmap and breaking-change entries by meaning and
  regenerate the feed. Keep the 4.x import boundary for old catalog
  data and external player profiles. The legacy-models module remains.
- No edits to the integration branch, ECS, Lua, CI or main. Physical
  Vulkan, Windows WebView, unverified editor workflows and the combined
  quick gate remain open. No publication or editor deletion.
