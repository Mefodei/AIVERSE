# Living ecosystem traits for 5.1.0

Implementation `ae2f42d428edd36547abf4e7a9f43b7ffb5e7b30` on feature/aiv510_ecosystem_traits. See [authoring](../terrain/forest-inheritance.md), [typed evidence](../evidence/ecosystem-traits-ae2f42d428.json) and [Studio checks](../handoff/studio-html5/510-ecosystem-traits.md).

The new fields are opt-in. The shared lifecycle owns maturation and inherited water needs, and Planet Forest maps those fields onto existing species. The first active site sample fixes maturity. Later weather still drives appearance, stress, eligibility and mortality. This models one-parent lineages for rooted woody plants. The saved lineage starts at the first opt-in evaluation for legacy roots. No simulated pedigree for cosmetic grass.

Initial portable GameCore build failed because the test assumed a baked template path. It now resolves installed packages with the platform helper and CTest supplies runtime locations. The cold MCP initialize timed out once. Repeating the original test passed, including invalid input, history, save and reopen. CTest terraweave_review_fixes and world_processes_gamecore_native_test passed. The former covers two generations, 96 vs 183 ticks, drought threshold 459, legacy state and a corrupt factor. The latter covers ECS rollback.

Before main, measure high-population performance, run cross-platform and merged-tree gates, verify representative live forest visuals and complete release publishing. No public release or main integration in this stage.

The first native Studio edit failed on the disabled-module fixture. See [Studio checks](../handoff/studio-html5/510-ecosystem-traits.md) for the next step.

### Verification d40675508fbf2adeb9c56a5861c3c2e7748c4d5a

Enabled world_processes in the test project in `apps/studio-native/tests/StudioSessionTests.cpp` and tested repeatable birth variation in `tests/terraweave_review_fixes_test.cpp`. Mac Studio built. All four CTests passed together (terraweave_review_fixes, world_processes_gamecore_native_test, planet_forest_mcp_stdio, studio_session). During evidence recording the GameCore template override hid a Studio fixture. Unsetting those variables before Studio restored the normal CTest environment. All four passed again, recorded in `docs/evidence/ecosystem-traits-d40675508f.json`. Next verify live visuals and performance before main.

The final verification on 055f3892ada8afd6d1c4d96dc0c5e816ad5d82d5 includes the area handoff. All four checks passed again. See docs/evidence/ecosystem-traits-055f3892ad.json.
