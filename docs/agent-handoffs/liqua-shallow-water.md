# LIQUA and the NEREID flood heightfield

## F18 · plan · 2026-12-16
Branch claude/project-thread-tf8bqe at 659626e8e75e0cb44b91be0026804bddacb35926.
Origin/main 5e16bb0805 already included after merge check. NEREID owns terrain,
flow and sorted cells through WaterFloodResource. Reuse its finite external
store and boundary ports to receive particles and return water to LIQUA.
Add persistent sub-column accounting and compare a batched GPU intake mask
with both CPU numeric modes. Scope and planned paths in the feature manifest.
Tests NOT RUN. No second surface water solver or automatic scene migration.

## F18 · 2026-12-16 · native bridge

Plan 2ae92f8e576f14ec7683f9e72dcc3ef88ab7f144.
Implementation 6b30e489cb9d7d7abcb77af8fd5c706b123cec9a.
All paths are recorded in `docs/features/liqua-shallow-water.json`.
`engine/fluid/LiquaFlood.h` registers the opt-in v1 link and transfers
discrete volume through the existing NEREID reservoir. `GpuLiquaFlood.h`
classifies world positions. The CPU owns the stable commit and material rules.

- `tests/fluid/liqua_nereid_test.cpp` preserved all seven particles worth of
  water across intake, routing down a terrain step, return, save and replay.
  Strict Clang syntax passed with AIVERSE_NUMERIC_FLOAT=0 and =1.
- `docs/evidence/liqua-shallow-f18-mac.json` records four LIQUA CTests, the
  narrow Metal fixture (385 classifications exact in each numeric mode),
  Vulkan SPIR-V and GLES 3.1 syntax and repository audits.
- Native-only. Existing NEREID routing was not ported. All ports share its
  external store. No heat or momentum transfer. Millimetre spacing limit,
  link lifetime requirements and callback semantics in `docs/liqua.md`.
  No full Mac, CI, second device backend, Studio or MCP tests for this adapter.

Next add authored ports to existing scene owners, schedule classification on
real compute hosts, measure whole-map costs, and test the full target matrix.
Keep the roadmap in progress.

### 2026-12-16 · F30 · cross-backend verification

F26 added authored ports through the existing NEREID body binding.
The final liqua_nereid, liqua_gamecore, liqua_mcp and studio_liqua_session
checks passed. The two-port case conserved 8 L and reproduced ten ticks.
Metal and browser WebGPU matched 385 classification masks in both
numeric modes. Routing and storage remain with NEREID on the CPU.

On `claude/project-thread-tf8bqe` the final test tree was
0f6259213206b77ce80d189b7c8889188847e7ef. Evidence commit
73b40971df7089cf144f71e598fedcb4d81e8b8e. See the commands and logs in
`docs/evidence/liqua-{neighbors,optics,game,session}-f30.json` and
the F30 entries in `docs/agent-handoffs/liqua-mesh-surface.md`.
No format or API change in this verification. CI and full Mac quick
NOT RUN here. The integrator owns the merged-tree checks.
