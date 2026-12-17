# SPATIUM exact View comparison on ARM64

On 482ab96959bd21b7e2f6d0530452719a6f6ff656 the unchanged
tests/view/frustum.cpp failed line 44 with AppleClang -O3 -DNDEBUG
-ffp-contract=on, but passed with contraction off. Linux ARM64 GCC
reported the same assertion in jobs 153740231694, 153695188996,
153693349765, 153726785355 and 153723034067. The SIMD stage 1
attribute applied to both branches of planeRejectsAabb. Only
the conservative GPU query reference participates in SIMD parity.
Keep the original View expression and move strict evaluation to
the conservative computation. Verify both modes with the unchanged
tests and rerun SIMD parity. Keep the broader SPATIUM checks pending.

Plan 9a13b6a9d31537a05a10b92169a2f7b454139947 keeps the shipped roadmap
status and expands the separate acceptance item. Implementation
8f5c3f0b15fd68a93e88e88b87e65421e0e0a8eb in
engine/spatial/SpatialPredicates.h leaves support point selection shared
and moves the strict evaluation into the conservative helper. No kernel
or shader expression changed. The margin and exact comparison are intact.
See docs/spatium-migration.md.

259ceec98b425850e8569eae82ce13a79158f0c0 records the AppleClang -O3
ARM64 results in docs/evidence/frustum-contract-arm64.json and its log.
In each mode (FP contraction on and off) the unmodified View test passed.
SPATIUM migration passed 2025 integer queries and 51005 plane queries.
The NEON check passed 40104 spatial comparisons in each mode. Layer and
site checks passed. Partial compliance passed. Strict compliance reports
37 pending owner diagnostics for the full spatium-adaptive-queries
manifest. No broad acceptance status was changed. Verify Linux ARM64 GCC
and the combined Mac gate and complete the owner checks before squash.

Merged d43151bdffd221e29178d9a7059c2a99e1f1d7a2 at 486c2f4bab5046732c8861e26bcdfb2f52b3aed5. Evidence commit de1e98561799fb0b23b82a96a7a6d11e3a5baecf records docs/evidence/frustum-arm64-50.json. Repeated the same AppleClang matrix on both contraction settings. Each passed the unchanged View test, 2025 integer and 51005 plane cases and 40104 NEON comparisons. Layer and site checks passed. Partial audit passed. The same 37 strict diagnostics remain. Linux ARM64 GCC and the full Mac run are pending.

### Integration with main 08bcf4323d, 2026-12-16

Reconciled the generated feed with 08bcf4323df35bcc79960bf6eb946b77d1edd8e0 at 6cc92f71b4d7866fe2696120a6221ce0e782bb38. The original tests are unchanged. Repeated the six AppleClang runs from docs/evidence/frustum-arm64-50b.json in 3850d2b4e1019278ddbeee1312fcebbf46b3c4d5, all passed. Layers and site passed. Partial audit passed. Feature readiness reports 18 errors and strict audit reports 37 for the full SPATIUM scope. Keep this branch in draft pending the owner checks, Linux ARM64 CI and the combined Mac gate.

### 5e9f500248 integration failure

At d65fb3ea3223afb99a0320ad30cc1b743bbe44a3 the new main requires
strict evaluation for both exact SPATIUM boxes and spheres. AppleClang
-O3 -DNDEBUG -ffp-contract=on failed tests/view/frustum.cpp at the sphere
comparison on line 46 and failed tests/libraries/spatium_migration.cpp
on exact box parity. NEON passed all 40104 checks. With contraction off
all three passed. Preserve the strict defaults of the public SPATIUM
predicates. Make the View caller use its original arithmetic for both
shapes, sharing the support point and side-plane calculation. Repeat
both modes without changing any test or tolerance.

### Shared corner and separate evaluation contracts

Plan eaf67805ffa79e5cd36379568c375737d9662d68. At
2a2f54a07eba6c766dde6e6ae1ddb1c7c752440d engine/spatial/SpatialPredicates.h
shares planeSupportPoint and keeps strict exact, conservative and sphere
predicates. engine/view/Frustum.h calls viewPlaneRejects for boxes and
spheres with the existing camera arithmetic. See docs/spatium-migration.md.
This preserves the existing scalar comparison and SIMD batch implementation.
No test edits, tolerance changes or global compiler options.

b96b178bf019a097f6428ecd54b6055bc11d1d05 records docs/evidence/frustum-strict-50.json
and its log in docs/features/spatium-adaptive-queries.json. AppleClang
-O3 -DNDEBUG, with -ffp-contract=on and off, passed all three unchanged
tests from 5e9f500248 in each mode. View passed its full boundary sweep,
SPATIUM passed 2025 integer and 51005 plane cases, NEON passed 40104
comparisons per mode. Layers and site passed. Partial compliance passed.
Strict audit reported 37 diagnostics. The new report had no diagnostics.
Repeat hosted Linux ARM64, complete SPATIUM acceptance and run the merged
Mac gate before squash. No broad acceptance status changed.

### 5.0 Linux ARM64 integration

Run 50075251269 failed at tests/view/frustum.cpp:52. GCC 13 ARM64 reproduced the failure with contraction enabled. The reference added by #628 disables contraction while View retains caller arithmetic. Restore the independent pre-integration reference. Keep strict public SPATIUM predicates and exact comparisons unchanged.
