# MARKUP opt-out in Android arm64 Release packages

Branch `codex/a05s-scenes-50`, tested tree
`3669452de1ffeafe05c204f25afde6e25584da72`, report commit
`622057c7822833ce6d8b85e143d58490f0a596b0`.
See `docs/evidence/markup-android-off-366945.json` for the recorded
command and `docs/evidence/markup-android-off-366945.log.txt` for the
checks. For local reproduction set APK_AUDIT_ROOT to the original
A05s build area and ANDROID_SDK_ROOT to the installed SDK.

## What passed

Compared the source scopes in the report to the original native build
at `65007c4f952de52e16a9340c7d2b3c700fd85db1`. Reused that build's
objects and archives. All 35 client compile commands carry NDEBUG.
The Release cache has MARKUP OFF. No opt-in or Bridge identity defines
appear in the target commands. Adding a linker map to a private relink
reproduced the exact original native binary. Applying the packaging
strip step reproduced the exact library embedded in the three
non-debuggable testOnly castle, skirmish and spheres APKs. Hashes of
the packages, native code, DEX and RPAK match
`docs/evidence/a05s-50-build-65007.json`.

No selected MARKUP host, overlay, local LivePatch editor or Agent
Bridge client symbols appeared in the link map. The selected Bridge
endpoint and relaunch strings were absent from the library and DEX.
The manifests requested no permissions and had no network security
config. This supports the host and transport boundary in docs/markup.md.

## What remains

The map still contains multiplayer pause, server edit handling,
client edit application and Simulation::applyAgreedLiveCommands.
See engine/net/NetClient.cpp, engine/net/server/ServerMatch.cpp and
engine/net/Protocol.h. The compute catalog also retains MARKUP
metadata. Do not claim that Release excludes every LivePatch path.
No multiplayer behavior was tested.

These are isolated test packages with reused content and DEX.
No production distribution build, interactive runtime, phone, opt-in
positive control, other platform or CI run. Next verify the shipping
package and review the intended multiplayer policy with its owner.
No product, feature manifest or site edits.
