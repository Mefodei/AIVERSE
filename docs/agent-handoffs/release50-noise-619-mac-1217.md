# Noise and eight #619 Mac regressions, 2026-12-17

Evidence commit `3273cdb83987cd6a38e25bfe949ff5f26c15b627` records clean `e70ff79f0ff33d0a3a07eb46a790b4efa1e7f08c`. Code matches `4412f941cb7e3615a29ba7c3eb36533d44fe319f` with only documentation changes. The Mac cache stayed read-only. The older noise and PR619 branches were already integrated. Current owners retained the guard, wizard search and layer suites.

## Evidence

`docs/evidence/release50-noise-619-mac-1217.json` contains both commands, and its sibling `.log.txt` contains the full benchmark CSV and individual outcomes. For replay, export `$B` pointing to the matching Mac build, `$N` pointing to a fresh scratch directory on the build volume, and the same compiler environment. Run from the evidence commit

```sh
python3.12 -B -c 'import json,subprocess; subprocess.run(json.load(open("docs/evidence/release50-noise-619-mac-1217.json"))["argv"],check=True)'
```

- **fixed-math-spatial-algorithms**. The x86_64 CTest executable for library_noise passed. The native arm64 test and benchmark compiled at -O3 with AppleClang 17. The current headers also require the repository include root for HashPrimitives.h, absent from the old standalone example. The replay includes it. All 48 combinations of 2D/3D, AoS/SoA, 17/1024/65536 points, periodic flag and invalid-input policy matched across Scalar, Auto and NEON. Seven timed trials per available backend followed one warmup. SSE2 and AVX2 are unavailable in that arm64 binary. Timings cover valid inputs, without a speedup or power-mode claim.
- **fixed-parse-range, json-unicode-escape, wizard-unmatched-idea-reason, wizard-utf8-idea-cut, ui-geometry-buffer-reuse**. Filtered aiverse_tests passed 14, 8, 17, 38 and 264 checks respectively, including the two Cyrillic truncation boundaries and buffer ownership.
- **system-access-stage-default**. All eight ECS tests passed. Each corresponding test translation unit additionally passed AppleClang syntax checking with -Werror and -Wmissing-field-initializers. The cached build itself was not compiled with blanket -Werror.
- **nav-raycast-corner-exit**. Unmodified nav_corridor, nav_links and nav_search binaries passed via CTest. No GPU validation was run.
- **motionweave-review-metrics-open**. A directory at metrics.json caused the native review tool to identify the filename and exit 1. A writable destination produced parseable JSON and nonempty blend, blend-sync and motion-matching CSV files. No animation or visual-quality claim.

The corresponding nine files in `docs/features/` keep the previous logs as historical references and bind current tests to this Mac rerun. No production, test, gate or publication changes. No current Windows, Linux or CI run was performed. Historical platform observations, including the four unrelated Windows failures, do not establish current cross-platform parity. Repeat those checks on their respective hosts before claiming it.
