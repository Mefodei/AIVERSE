# Compute catalog consumers in PR 654

Branch codex/pr653-654-51, tested e7b52ff961e72d7cfa25e00af64ad481ef12e63e.
[Mac repeat](../evidence/motion-catalog-e7b52ff9.json) covers the new hand
input exemption in engine/compute/ComputeTwinCatalog.h. Recompiled and ran
tests/compute/compute_profile_test.cpp and tests/compute/compute_policy_test.cpp
using Clang C++20. The catalog guard passed. Repeated the Motion Director
checks described in pr654-motion-director.md with the same native fixtures.
The Studio web build and 580 tests passed with no skips. This check covers
registration and consumers, with no new profiler performance benchmarks.
Next review combined Mac results and remaining platform requirements.
