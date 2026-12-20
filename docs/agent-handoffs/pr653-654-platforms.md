# Platform and publication review for PR 653 and PR 654

Candidate 9447a84d26654913267f0bbafddce9efc399bdeb on codex/pr653-654-51.
Both source heads still match pr653-654-51.md. No release tag is part of this integration.

## Native host

Read the successful CTest rows in the [Windows MSVC job](https://github.com/chromealex/AIVERSE/actions/runs/50288044496/job/155110879344)
and [Linux clang job](https://github.com/chromealex/AIVERSE/actions/runs/50288044496/job/155110879299)
on PR 653. native_project_build, native_system and livepatch_native all passed.
The project selection tests took 10.52 and 0.79 seconds respectively.
Compared engine/game/native, tests/native_project_build.py and tests/livepatch/native_module.cpp
to d946edc311458b2f1f42cb7725c784ac52abd296 with git diff. No differences.
No native host target wiring changed in the combined patch.
The [Linux clang run on main](https://github.com/chromealex/AIVERSE/actions/runs/50592473191/job/156141996799)
also passed those three tests. See [combined Mac gate](pr653-654-mac-quick.md)
for bac7490bb1. The same three passed there in 6.17, 5.94 and 3.90 seconds.
No mobile runtime coverage inferred from these desktop tests.

## Studio and hosting

The Windows code and nine tests described in [finger tracks](mimic-finger-tracks.md)
match this candidate for engine/animation/capture, apps/editor/core/MocapOps.cpp,
video_mocap_estimate.cpp, video_mocap_ops.py and video_mocap_hands.py.
The Windows check exercised authenticated Studio MCP. It did not exercise
the visual WebView. The owner authorized integrating both PRs with exactly
two MIMIC checks deferred until before 5.1.0 release. Keep platforms open.
Verify Windows WebView playback and scrubbing, then verify capture with
a physical camera. Recorded input does not establish hardware coverage.

Read the public English and Russian daily feeds at https://chromealex.github.io/AIVERSE/
for 2026-12-13, 16 and 20. Matched both titles, all media references and
SHA-256 of all seven images against the candidate for 13-video-mocap,
16-mimic-video-review and 20-online-recovery (three, two and two frames).
Under docs/agents/contracts/release-site.md the native Studio tool
uses Studio frames. The hosted recovery process requires Online and server
workers outside the browser. The process lifetime fix itself has no UI.
The articles now describe these boundaries. Check Site after integration.
