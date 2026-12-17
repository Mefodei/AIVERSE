# SPATIUM release check on ARM64

Branch `codex/a05s-scenes-50`, tested tree
`916f0a4f8a709392cf7fe2cefed1b0fe0e56fd9a`, evidence commit
`744ecb9ecb3212d6cbee4937551ed89baf1169a9`.
The commands in `docs/evidence/spatium-acceptance-50-916.json` produced
`docs/evidence/spatium-acceptance-50-916.log.txt`. The updated
`docs/features/spatium-adaptive-queries.json` passed the normal feature
check and `python3 tools/agents/check_feature.py docs/features/spatium-adaptive-queries.json --ready`
reported zero errors on the evidence commit.

Mac passed the nine CPU fixtures, SpatialHash archive check and seven
Metal comparisons across stages 47–49. The warmed bounds check recorded
zero ordinary new/new[] calls and checksum 794624 over 32 × 65536 bounds.
Mac and local Linux ARM64 GCC 13.5.0 each passed View, migration and NEON
with FP contraction on and off, 40104 NEON checks per mode and zero failures.
Docker used a local image without networking or pulling. A preliminary
unconditional GCC -Werror build stopped on the libstdc++ vector insertion
diagnostic from Bvh.h:208. Both recorded builds used the project's GNU
warning policy and retained the array-bounds warning in the log.

No Android device was available. Rechecked the SHA-256 of the historical
stage 645 log, the two Android binaries and the 14 Vulkan/GLES result
rows against the archived evidence from
`8c8501ec51d3ec22a960dc60dbb82c9e8ff29676`. Engine, libraries and
the listed test directories were unchanged. To repeat, set
`SPATIAL_CHECK` to an isolated build directory with the original
android.json, aiv_spat_gles and aiv_spat_vulkan available there.
The 48 archived timing rows also remain historical.

Next run the integrated Mac gate and the single planned main CI run
with the release owner. This focused check ran neither.
