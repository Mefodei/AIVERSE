# MIMIC compute catalog

On codex/pr653-654-51, Mac quick test 544 failed because CaptureSkeleton.h
declared an input exemption missing from engine/compute/ComputeTwinCatalog.h.
Commit f1081ce8c8b204978c0bba043624c4c48ae82901 registers only flipHandRows,
documented in docs/video-mocap.md. The finger solver retains its GPU twin.
Clang C++20 syntax and static assertions passed. The standalone CTest passed
and the [combined repeat](../evidence/pr653-654-acceptance-f1081ce8.json)
verified 277 algorithms and 40 support headers, Metal and recorded hands.
See pr653-654-recheck.md for scope. Full combined gate and platform coverage
still need review before main.
