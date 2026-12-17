# Native modules: C ABI version 2 after the gameplay hooks were removed

Branch `fix/native-module-abi-bump`, base `main` at affc2c4b13. Code commit 922179f8a3.

## Problem

`NativeAbi.h` says to raise `kNativeModuleAbi` when the virtual interface of `NativeModule` changes. c9f5d38fc4 (E4.2)
removed eight virtual functions between `filterCommand` and `sceneBodies`; the number stayed 1. `sizeof(NativeModule)`
did not change in that commit, so the layout check does not see it.

Affected: libraries built from main between 3835d6acd6 (E4.1) and c9f5d38fc4. Libraries built before E4.1 have
another `sizeof(NativeModule)` (E4.1 added `tickAccess_`).

## Change

`kNativeModuleAbi` 1 -> 2.

## Evidence

- Reproduction, Linux clang, fork branch `debug/native-abi-repro` (the test library keeps the eight functions):
  - ABI 1: the library is accepted, the host calls `viewSnapshot`, the module runs `upgradeOrder` (https://github.com/VirtualMaestro/AIVERSE/actions/runs/49771285990).
  - ABI 2: refused, `native module ABI version differs` (https://github.com/VirtualMaestro/AIVERSE/actions/runs/49771294285).
  Both runs are red by design: the test expects its library to load.
- The fix, Linux gcc and clang: `livepatch_hot`, `livepatch_native`, `mods_logic` pass (https://github.com/VirtualMaestro/AIVERSE/actions/runs/49771300261).

## Not run

macOS, the Mac quick gate, the full CTest. `livepatch_hot` does not exist on Windows.

## Next step

Review; squash into main.

### Main sync, 2026-12-16

Commit 6790c027370c42b33db9eb29999ea989ee5b7c99 brings main cec3f65ba5 into
a2ef8e8f12efecc7255d18c115278131bc0e66f6. Verified that docs/agents/feature-policy.json
and docs/devlog/systems.json preserve the PR records and add the PhysicalSky
entry unchanged. Regenerated docs/devlog/live with python3 tools/site/build.py
feed. The site check passed 294 entries with no errors. The partial compliance
audit against origin/main passed. No runtime edits were made to resolve conflicts.

The earlier loader probe applies to a2ef8e8f12. The larger Linux x64 GCC job failed the PULSE first-checkpoint test, tracked separately in #620. No loader source or ABI change in this sync.

Before integration, verify strict readiness, CI and the Mac quick gate against
the current merged tree.

### Mac verification, 2026-12-16

Commit 1903848af5d6cbf62d8d125844b23319e3467dd4 updates
`docs/features/native-module-abi-bump.json`.
The clean probe in `docs/evidence/native-abi-mac-621.json` tested
dd51670823ab93dc9caa8cb2b7245f7faa18949b. AppleClang built two local
dynamic libraries from one module source. With the NativeAbi.h header from
cec3f65ba5, the loader returned the expected ABI version mismatch (165.613 ms).
With the current header, the same loader created a live instance and verified
its id and version (195.509 ms). Times include staging and loading each file.
No performance comparison is inferred from individual wall times.

Partial audit against cec3f65ba5 passed. Strict audit retains the same
208 pending roadmap entries and two duplicate mappings as main. Resolve
these in #619 and verify current CI and the merged-tree Mac quick run
before squash.

### Main sync, 2026-12-16

Commit 79d076333f merges main 25a0faacfc. Conflicts were only in
`docs/agents/feature-policy.json` and `docs/devlog/live/site.json`; the code
of this change is the same as before the merge. The policy entry is no longer
the first one in the list, so the next entry added there does not conflict with
it. The roadmap row is `in-progress` again: the publishing check is open, so
`done` is set when the branch is squashed into main.

Checked: `tools/site/build.py check` and `tools/agents/check_feature.py`, 0
errors. NOT RUN: builds and tests on the merged tree, left to CI.
Next: CI and the Mac quick run on the merged tree, then squash.

### Integration with main e281cf2f4e, 2026-12-17

7af636dd08a0ad5e0d639df2274799c8329a2b12 incorporates e281cf2f4e3e3b281e896bc5e2e91577bd3e31bd. Recompiled both Mac dynamic modules. The loader rejected ABI 1 with the expected version mismatch and instantiated ABI 2. cf074d023e41d1ce9c5639458ac1ae5f2898c53d records docs/evidence/native-abi-mac-621-50.json. Observed timings include storage delays under concurrent builds and are not benchmark claims. Site check passed 310 entries, feature readiness and strict audit passed. Combined Mac quick and CI still required.
