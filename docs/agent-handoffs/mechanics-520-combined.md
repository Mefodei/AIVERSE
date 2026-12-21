# Combined gameplay checkpoint · 5.2.0

Branch `feature/aiv520_combined` tracks the eleven exact branch revisions
listed in [the second checkpoint](mechanics-520-progress.md). Its base is
45103a4fff759d4743f994ade0ab6d6487d0719b. Track the existing feature records,
preserve their separate evidence, and run combined consumer checks here.
Integration is experimental. No version branch or release is being changed.

## Selection and integration

The combined branch applies the feature deltas from each checkpoint's
merge base. The version roadmap already tracks all eleven activities.
Keep that source and feed intact. All original feature branches remain
published with their separate commits, records and test logs.

Each new test target is registered once in the appropriate CMake project.
The optional mechanics520_combined target requires AIVERSE_ENABLE_PHYSICS.
Its native fixture in tests/libraries/mechanics520_combined_tests.cpp
includes the public interfaces together. One World verifies same-event
delivery for a CHRONOS proposal and NEXUS, authorization of a GLYPH gate
by an OATH reward, scoped FORENSICS queries, PALIMPSEST history, FOLD
ray traversal, PARALLAX scaling and UMBRA projection. A RESONANCE impulse
enables a POLARIS pair and NEXUS sends an independent impulse through the
same Box3D Scene before exactly one step. The fixture's host explicitly
supplies the same event ID on redelivery. Other hits require distinct IDs.

Portals-rewind 0.4.0 combines CHRONOS, PALIMPSEST and FOLD. The generator,
catalog, aliases, skill and examples share the three APIs. Structural
history adds the structure-destruction dependency. Snapshot kind 176 is
ChronosClip, 177 is PalimpsestHistory. Neither changes another package's
archive. Preserve independent permission, save and world ownership from
the source branches. The combined fixture is a test host only.

## Joint verification

Code 456045bea733a94bc3fb204500a4e4a4c842f1ee on feature/aiv520_combined.
[Exact commands and reported revision](../evidence/mechanics-520-combined.json)
and [log](../evidence/mechanics-520-combined.log.txt). Each of the eleven
feature manifests references this report in addition to its original tests.
The original branch commits remain listed in [the checkpoint](mechanics-520-progress.md).

- The root CMake project configured with physics and registered all 17
  selected test names. A separate tests/libraries Debug build ran 11/11
  focused CTest cases. The root build itself was not compiled in full.
- Apple Clang arm64 direct consumers passed for POLARIS, RESONANCE, UMBRA,
  the POLARIS Scene bridge and NEXUS impulse delivery. The combined consumer
  passed in the default build and with AIVERSE_NUMERIC_FLOAT=1 under ASan
  and UBSan. The vendored Box3D static library was built in Release.
- The combined SPATIUM Metal fixture passed all three filters on Apple GPU.
  Fixed comparisons were exact. Maximum float errors were 2.754e-7 for
  normalized POLARIS force, 1.820e-8 for RESONANCE transfer, 8.289e-8 for
  RESONANCE response and 0.00032918 m for UMBRA projection. Both numeric
  modes accepted 220 of 521 UMBRA support candidates.
- The 153 paths in the code stage were checked against the exact feature
  revisions and integration additions. Single-owner source blobs matched
  the published versions. Changes to shared CMakeLists.txt files, shader
  fixture selection in tests/render/spatium_gpu_fixture.h, feature policy,
  capability status, package guides, skill generators and catalogs are
  integrated. JSON key, CMake name and state-kind collision checks passed.
  Catalogs, routing, gameplay generator, strict skill audit, 49-area registry,
  ECS, layers, site, eleven partial manifests and partial coverage passed.
  The checked version feed remains unchanged.

NOT RUN: full merged-tree Mac quick, Vulkan, GLES, web demos, live
multiplayer, production hosts, Studio, MCP, CI or release checks. No feature
is marked finished. Before any version integration, run the remaining
host-specific scenarios and verify permissions, registration, saves and
platform checks from each delivery record on the actual candidate.

## Gameplay compute registration

Scope the next integration check to the eleven gameplay modules and existing
compute catalog consumers. Compare the twin and numeric guards with the
published baseline. Require separate entries for independent kernels, preserve
the numeric debt limits and exercise automatic switching, profile lookup and
the single-world consumer in both numeric modes. No runtime host is added.

Stage 680d51edcf1c4aa7d09d27ee3deacd5f0352353d on feature/aiv520_combined.
[Commands and revision](../evidence/mechanics-520-compute.json) and
[results](../evidence/mechanics-520-compute.log.txt). The 11 gameplay
manifests and compute-profiler record this scoped verification. See
[the plan](../gameplay/mechanics-5.2.md) and
[the CPU and GPU table](../compute-gpu.md#gameplay-520).

- Ran both guards on the tracked source inputs from base
  45103a4fff759d4743f994ade0ab6d6487d0719b and on this stage.
  A first attempt to extract the baseline using tar required a nonexistent
  .hpp match and stopped before the checks. The recorded archive filter
  includes every scanned source extension, both guards and their data.
- The base had 277 rows and passed both guards. Before this correction
  12bd92b9e3cbdea1d777911bfd2417fc7f491589 failed the catalog guard for
  three GPU headers and sixteen control headers. Numeric mode already passed.
  Both revisions and this stage have the same debt of 67 representation
  uses in 18 files and 1461 Q16 bridge uses in 287 files. No changes to
  Real, the numeric limits, the guard scripts or GPU support allowlist.
- engine/compute/ComputeTwinCatalog.h now contains 298 rows. All 277
  original entries are preserved. Five new kernels use Tolerance across
  numeric modes. Sixteen Exempt entries cover ordered work, control and
  I/O. tests/compute/compute_policy_test.cpp exercises all five Auto
  transitions at safe points, deterministic CPU fallback and rejection of
  GPU availability for control paths.
- On Apple Silicon the profile, policy, catalog and numeric root CTests
  passed 4/4. The standalone library cases passed 11/11. All five physics
  binaries passed. tests/libraries/mechanics520_combined_tests.cpp passed
  with Box3D in Fixed and in Float under ASan and UBSan. The three
  SPATIUM Metal filters passed both modes, including both RESONANCE and
  UMBRA dispatches. Partial audit passed for 12 manifests and the site
  check reported zero errors.
- Additional direct Clang checks outside the recorded run compiled
  tests/compute/compute_profile_test.cpp and tests/compute/compute_policy_test.cpp
  individually with C++20, -arch arm64 -pthread -O0 -DAIVERSE_NUMERIC_FLOAT=1
  -ffp-contract=off -fsanitize=address,undefined -fno-sanitize-recover=all
  and the repository include root. Both passed, with 298 profiler entries.

Only the catalog and its policy consumers changed in this stage. No automatic
runtime dispatch, production host wiring or performance claim. The combined
checkpoint can be considered for development integration at this base, with
all mechanics still in progress. Recheck the target tree for collisions and
rerun these guards and the ECS consumer if the base changes. Production
hosts, multiplayer, Vulkan, GLES, Studio, MCP, web demos, the full root build
and merged-tree Mac quick remain open. No release or main approval.
