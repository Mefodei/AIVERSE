# Issue #643 — Vulkan geometry binding plan

Branch `codex/vulkan-geometry-643` from `3e4631106c`, includes main.
The rendering owner retains the existing Device interface. An SSBO
allocation flag alone must not grant write access to Vertex or Index.
Recheck at dispatch, preserve Storage and the supported Indirect
layouts, and use the read-only interface for the opaque and cutout
indexed gathers. No shader, asset format or scene behavior change.
Targets planned are rt_deform_visibility_vulkan and
lumaweave_hybrid_ao_gpu_layout. Tests pending. The manifest lists paths.

The storage-source variant of RtDeform also consumes the captured
vertex stream. Cover it in the same recording-device matrix and keep
device-address RT and native non-Vulkan bindings unchanged.
