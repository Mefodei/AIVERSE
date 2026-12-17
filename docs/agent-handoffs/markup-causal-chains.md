# MARKUP causal chains, 5.0.0

Branch feature/aiv202612161_markup_trace, extension base 70a91a606458a2dac6ca3d510c69b04935b510fa.
Use the shared roadmap item markup/markup-causal-chains instead of the preliminary trace row.
The existing manifest docs/features/markup-entity-trace.json covers both the passive references
and the opt-in watch, with public headers in docs/agents/feature-policy.json and LF evidence policy
in .gitattributes. Scope is an explicitly armed, generation-safe local watch. Compare field
reader values at verified execution boundaries and trace event deliveries and queued commands to
their producers. Keep history separate from causal edges. Surface unavailable origins and bounds
in MARKUP and local replay evidence. No world writes, gameplay behavior or changes to network state.
Tests NOT RUN for this extension. Next add execution scopes and validate the observer independently.

Planning commit 953a21890e352d93b8ccd7f2b3349cb07e31a97f. The manifest structure check
(`python3 -B tools/agents/check_feature.py docs/features/markup-entity-trace.json`) reported
zero errors. No native implementation test at this checkpoint.

## Observer, viewer and verified local replay

Code 282ad7c08df1641c6377d55b7eadb63f18847d3e on feature/aiv202612161_markup_trace.
The local standalone client uses its own paused match, existing MARKUP picker and
LiveEdit reader registry. Open **Trace field changes** in the More menu, use the last
mark and pick a field. Resume and pause again to expand the history. Mark the same
generation and save with **Include repro** to preserve the chain in `repro.json`.

- `engine/sim/ExecutionTrace.h`, `engine/sim/Simulation.h`, `engine/sim/Simulation.cpp`
  and `engine/game/ScriptEngine.cpp` sample real command, system, local edit and
  event delivery boundaries. A queued command must have a unique observed submission.
  Only an instrumented delivery gets an event edge. Other system inputs remain unknown.
  Previous values are historical links. Intermediate writes inside a boundary and
  changes smaller than the reader precision can be missed. Restore or network
  handoff clears observation. GPU-TWIN: exempt — optional sequential diagnostics.
- `engine/markup/MarkupCauses.h` and `engine/markup/MarkupRepro.h` snapshot the watch
  before previews and export only reachable evidence. System and field labels and values
  are scrubbed. The optional original replay contains sensitive inputs and stays local.
- `apps/client/GameClient.h`, `apps/client/main.cpp`, `apps/client/MarkupDebugHost.h`,
  `apps/client/MarkupCausesView.h`, `engine/assets/lang/en.json`, `engine/assets/lang/ru.json`
  add ordinary localized controls. No input action changes, new Studio RPC or MCP surface.
- `CMakeLists.txt`, `tests/markup/markup_causes.cpp`, `tests/markup/markup_causes_game.cpp`
  and `tests/markup/markup_causes_metal.mm` exercise the widget, real GameCore,
  local replay persistence and Metal rendering. API impact notes belong to
  `docs/features/ecs-only-migration.json` and `docs/features/studio-simulation-profiler.json`.
- Instructions in `docs/markup.md` and `skills/workflow/aiverse-markup-bridge/SKILL.md`.
  Local site data in `docs/devlog/systems.json`, `docs/devlog/entries/2026-12-16-markup-causal-chains.json`,
  `docs/devlog/live/site.json`, `docs/devlog/live/entries/2026-12-16.json` and
  `docs/devlog/media/2026-12-16-markup-causal-chains/history.png`. The real offscreen
  Metal widget capture was visually reviewed and reproduced byte-for-byte after
  localization. This standalone debugging tool is excluded from a standard web game.
  No public deployment, playable web sample or changes to the common checkout.

Clean Mac arm64 evidence from `python3.12 -B tools/agents/evidence.py --id markup-causal-mac -- bash -ec …`
in `docs/evidence/markup-causal-mac.json` and `docs/evidence/markup-causal-mac.log.txt`.
The recorded argv uses `b=$BUILD_ROOT/aiv202612161_markup_trace` and `ndk` for the
installed Android NDK. Compiler temporary files and module caches use the build volume.

- All 12 CTests passed. The ImGui harness presses the real mark and field widgets with
  a picker callback, checks missing selection and draws at 320 and 720 pixels.
  The two-tick delivery fixture traces the queued command to its earlier event.
  Tests include loss and recycling of the watched entity, reader failure, unknown
  writer, duplicate and dropped keys, nested scope overflow, event overflow, stop,
  restore, network refusal, profile window, edit command and scrubbed export.
- GameCore with Skirmish rules and a test command passes an actual captured event to
  a Lua handler. Owner.player goes from 2 to 1 in scripts at tick 1. Saving and
  reopening a MatchFiles replay slot reproduces the checksum and complete cause JSON.
  The control without observation agrees. Separately, all 36 installed templates
  ran with seed 3. Skirmish and Mushrooms both verified restore at second 1 plus
  20 ticks and reached winners. The other 34 ran up to 20 simulated seconds.
- One recorded sample for 601 ticks, two systems and a single field took 11/110 us
  off/on with deterministic numbers and 13/58 us in float mode. The deque keeps
  512 nodes of 128 bytes each before allocator and dynamic name storage. Nodes and
  strings can allocate while watching. The scratch reader vector is reused. There is
  no per-step trace allocation while disabled. The fixture exported 46,661 compact
  JSON bytes against a 256 KiB test bound. No claim for full-game frame budgets.
- Debug host syntax with and without bridge, Release with MARKUP enabled, ScriptEngine
  and client entry point passed. Clang iOS arm64, iOS Simulator arm64, Intel Mac,
  Android arm64 API 26 and MinGW Windows syntax checks passed for the simulation
  and widget fixture. Android also checked the client entry point. Runtime checks
  are Mac arm64 only. No packaged client, device, Linux, Vulkan/GLES or browser run.
- Catalog validated 339 skills, strict skills and layer checks passed, site checked
  294 entries. Additional local `tools/agent_bridge/audit_markup.py` against the pinned
  MCP SDK 2.2.0 passed all five MARKUP tools, synthetic roundtrip, roles and isolation.
  The separate `python3.12 -B -m unittest discover -s tests/agent_bridge -p 'test_*.py'`
  run passed 48 of 49. The pre-existing `test_golden_module_matches_generator` mismatch
  is between legacy raw field access in `tools/agent_bridge/native_module.py` and
  `q16` in `tests/livepatch/generated/PulseModule.cpp`. Both files and the Python
  test are identical to 5e16bb0805. No unrelated generator changes.

The feature-specific checks are scoped to this local diagnostic. The pre-existing
`docs/features/aiverse-markup.json` prerequisite remains pending with 14 incomplete
dimensions including architecture, interactive focus/rebinding and native linked
transactions. The global policy also flags unrelated roadmap mappings and unresolved
owner evidence. Keep the 5.0.0 item in progress. Before integration, review those
open owner requirements, verify a packaged interactive host and run the merged-tree
Mac quick gate. No push, squash or publication.

### Gate results on 42ca6928a58084b0a7410a64a0189cac29cec3a2

The isolated manifest validator with `ready=True, verify_git=True` returned no local
errors for `docs/features/markup-entity-trace.json`. This alone does not pass readiness.
`python3.12 -B tools/agents/check_feature.py docs/features/markup-entity-trace.json --ready`
failed with 226 policy and dependency errors. The registry has 208 done roadmap items with
pending checks and two duplicate mappings. The watch is blocked by the base MARKUP manifest.
`python3.12 -B tools/agents/audit_compliance.py --base 5e16bb0805 --allow-partial` passed
with three manifests. The strict run without that flag returned 235 errors, including the
current ECS migration evidence gaps and stale Studio profiler report. Neither the existing
owners' statuses nor their historical test reports were replaced. `git diff --check`
against the branch base passed. No final release readiness, integration or CI claimed.

## E4.2b integration plan

`feature/aiv202612161_markup_trace` at
`746ff62fc201b86bf65209414f71808539ee3165` includes main `cec3f65ba5`.
Preserve the audited `commands` phase, keep per-command scopes after
boundary deduplication and exercise them together with a deliberately
undeclared component write. The feature registry includes both owner
entries and the feed has been regenerated from merged sources.
Check the pre-existing Agent Bridge integer and fixed parameter code
against the two C++ golden modules in both numeric modes. Keep the
existing in-progress roadmap, field sampling and replay contracts.
No linked remote bridge, full gate, publication or readiness claim.

## E4.2b compatibility verification

Plan `dca6fba3099a5f8d9dc8c0802be1a91b7bee1f98`.
Code `7f7ae6b468ad1d4897903ece7a7d9d8a0738022d`.
The merge kept the E4.2b `runSystem(commandSystem_)` in
`engine/sim/Simulation.cpp` and the trace state in `Simulation.h`.
Each command begins observation only after duplicate boundary edits
are discarded. `tests/markup/markup_causes.cpp` deliberately writes a
read-only Meter in a command. Both the observed and unobserved match
report the same violation, the trace identifies the command and both
checksums match. A declared write gives no violation and the same state.

Before the fix one of ten native module tests failed on the C++ golden.
`tools/agent_bridge/native_module.py` now emits Real, q16 and kQ16One,
matching both unchanged Pulse C++ goldens. Negative parameter coverage
added in `tests/agent_bridge/test_native_module.py`. All 50 Agent Bridge
unit tests passed, including regeneration and carry-over in disposable
projects. No bridge connection or delivery to another device.

`docs/evidence/markup-causal-e42b.json` records the clean-commit rerun.
Built only the standalone markup_causes, markup_repro and simulation
profile fixtures with current Simulation, Replay, JSON, Localization
and Fixed sources and the existing unchanged ImGui objects. Both numeric
modes passed, including Clang syntax checks of both Pulse versions.
ECS audit passed with 313 known hits and no new debt. Regenerated site
passed 295 entries. No full Mac, packaged client or CI run.

Follow-up found two unregistered existing GPU-TWIN exemptions in
`engine/sim/ExecutionTrace.h` and `engine/markup/MarkupRepro.h`.
Next register both in `engine/compute/ComputeTwinCatalog.h` and rerun
the catalog guard. Keep the existing MARKUP prerequisite open.

## Diagnostic catalog verification

Commit `aa4102d3d8db0f4d81ef106e6db27215241c8a08` registers
`markup.repro_export` and `sim.execution_trace` in
`engine/compute/ComputeTwinCatalog.h` as exempt bounded export
and sequential observer control. No algorithm or shader change.
The guard now passes with 206 algorithms, 91 exemptions and 39 support
headers. `docs/evidence/markup-causal-catalog.json` records this guard
and the replay, causal trace, simulation profile, ECS audit, generator
golden and Q16 regression reruns. The preceding report still records
the full 50-test bridge suite. No release readiness claimed.
Before integration check the base MARKUP manifest requirements and
verify the packaged interactive client and merged-tree Mac gate.

## 2026-12-16 · packaged trace and Bridge scope

On feature/aiv202612161_markup_trace, merge
`0dc5e0ceadb1d73b3106ec23e15ad8e392e38e42` incorporates origin/main
`25a0faacfc5449aeab361aedf61a7bbc0989a699`. Kept both sets of LF
rules and policy entries. Regenerated docs/devlog/live/site.json and
entries/2026-12-16.json from combined inputs. Site check passed 299 entries.
The MARKUP system had two roadmap keys, so the planned row masked the
active one. Keep one in-progress row in docs/devlog/systems.json.
The strict check on docs/features/markup-entity-trace.json found five
paths stale since the catalog report. The prerequisite aiverse-markup
has 14 open checks including an architecture failure. Keep the dependency.
Next run a background packed client on an isolated local fixture, exercise
two captures and the local replay, compare the permitted feedback with the
Bridge MCP readback and repeat both numeric modes. No public API or save
change. Packaged and numeric checks NOT RUN at this checkpoint. CI and
merged-tree quick gate reserved for integration.

Plan and roadmap repair `5dd864995fff4b4e078f1138ad5651fcd9c11a02`.
`python3.12 -B tools/site/build.py feed`, `python3.12 -B tools/site/build.py check`
and `git diff --check` passed. The generated feed now retains the active status.

### Post-sync access discovery and packed fixture, 2026-12-16

Implementation `381f822b12987e6f1640766f48595cbf99f93290` after sync
`0dc5e0ceadb1d73b3106ec23e15ad8e392e38e42`. The control comparison in
`tests/markup/markup_causes.cpp` failed before the fix at
`actual.reads==baseline.reads`. E4.2b commands and nested callbacks counted
the field inspector's component and resource reads as system accesses.
`engine/sim/ExecutionTrace.h` now restores the two read lengths after the
sample while keeping the write audit attached. The regression checks both
discovery lists, intentional undeclared writes and simulation checksums.

`docs/evidence/markup-causal-observer.json` and its log cover the two arm64
optimized numeric builds (deterministic and float). Causes, replay and
simulation profiling passed in both. The catalog checks passed for 207
algorithms and 339 skills. ECS had no new debt, layers and site passed.
Both Pulse generations passed syntax checks separately in both modes.

`CMakeLists.txt`, `apps/client/MarkupDebugHost.h` and
`tests/markup/trace_host.{inc,py}` add a dedicated Debug test. See
`docs/markup.md` and `skills/workflow/aiverse-markup-bridge/SKILL.md`.
The packager produced a 3,274,023-byte fixture. Client runtime pending.
Bridge audit passed on retry after a cold timeout. Initial Bridge discovery
had one failure in 50 because the stdio gateway subprocess could not import
the pinned SDK. A test venv referencing that SDK passed all five gateway
tests. Repeat the full suite with that interpreter and run the packed client
before closing local checks. The prerequisite aiverse-markup remains open.
No CI, device, publication or merged-tree gate.

### Bridge regression rerun

On `01ec58e6a11c5b526f3b3f7c72775894d397fd8a` with the pinned SDK
available to the gateway subprocess, the 50 tests in `tests/agent_bridge`
passed in 225.022 s. `tools/agent_bridge/audit_markup.py` passed five-tool
coverage, feedback readback, session isolation and role refusal. See
`docs/evidence/markup-causal-discovery.json` and its log. The tests used
loopback and synthetic sessions. No physical device or live agent.
Next verify the bundled client and its actual exported feedback.

### Packed capture failure on df527ab818f2ffea28aded610b1a271e538fd504

The arm64 Debug float client mounted the exact fixture pack and rendered
Valley for 20 frames. Exit 0, Metal created 61 pipelines with no failures.
The dedicated test then failed at the first pause with "missing same-frame
scene" at both 30 and 160 frames. Metal can defer a tagged readback to a
later drawable when the current one is framebuffer-only. A later image
cannot use the earlier scene. Keep serial validation, prepare a copyable
drawable before the paused submission with the existing graphics API and
preserve linear UI ownership. Recheck both captures and feedback.

### Metal capture correction and refreshed verification

`84e841773384b613f536a07f464b825b95ad07ec` updates
`apps/client/main.cpp`, `apps/client/GameClient.h`,
`apps/client/MarkupDebugHost.h` and `docs/markup.md`.
Acquire a copyable Metal drawable before submitting the paused game frame.
Restore the UI policy after the pass and require the tagged serial to match
when the backend provides an in-frame serial. The first direct test after
the change selected the same projected candidate twice, observed six script
writes to Unit.hp at the second pause (tick 11), saved a local replay and
passed feedback equality plus idempotent retry over MCP stdio. Repeat with
the rebuilt final entry point, including late acquisition.

`docs/evidence/markup-causal-synced.json` and its log supersede the earlier
reports for readiness. All 11 filtered CTest cases passed, including Metal,
InputFlow, repro and the real command to Lua event. Both numeric modes
passed causes, repro, profiling and syntax for both generated Pulse versions.
Deterministic command 28763 led to the captured event and scripted change
of Owner.player from 2 to 1 with matching replay. All 36 installed templates
ran with seed 3, 34 capped at 20 seconds, two verified restores and winners.
All 50 Bridge tests and the MCP audit passed. Catalog, ECS, layers, skills and
site checks passed. No changes to prerequisite manifests.

### Packed acceptance and CTest interpreter, 2026-12-16

Tested `df96203c892c52b73cce478f88514878f435212b`. With translated
CTest the universal interpreter tried to load the pinned arm64 extension
as x86_64. This closed the MCP stream during initialization even though
the native run passed. `CMakeLists.txt` selects arm64 Python for the
dedicated single-architecture arm64 test. No production flags changed.

`docs/evidence/markup-causal-packed.json` contains the exact commands.
Its log is the current evidence for `docs/features/markup-entity-trace.json`.
The Debug float application loaded the fixture pack. CTest paused twice,
observed writes from scripts on the same entity generation and saved
the private replay locally. The projected candidate path was exercised.
The local MCP harness submitted the task and PNG pair, repeated the same
submission and verified the agent's readback byte for byte. The late
Metal drawable check also saved a trace. The session was disposable.
This is programmatic capture and feedback verification. Manual InputFlow
interaction, live device pairing and native Send UI remain outside this
test. No raw causal data or replay was submitted to the agent.

The final run also repeats the 11 targeted CTests, deterministic command
replay, 36 sample matches, both numeric checks, Bridge audit and 50 tests.
The base aiverse-markup and integration audit still require separate
work. No push, main integration, CI changes or publication.

### Integration status on f31f68814cd5c34c6c3c12b9d0abc05449f7d248

Clean tree against `origin/main` at `25a0faacfc5449aeab361aedf61a7bbc0989a699`.
`check_feature.validate(..., ready=True, verify_git=True)` found zero errors
in the trace record itself. The actual `check_feature.py --ready` command
is **blocked** by aiverse-markup (16 diagnostics, comprising the two
dependency statuses and 14 prerequisite issues). The base record has one
architecture failure and 13 unrun checks. Next verify native and Studio
InputFlow focus, rebinding and gesture behavior plus the remaining base
obligations with the owners. Keep the prerequisite intact.

`audit_compliance.py --base origin/main --allow-partial` passed (3 records).
The strict branch audit has 26 diagnostics, also covering ECS-only migration,
stale Studio simulation profiler evidence and compute-profiler API coverage
for the twin catalog. The added-line privacy scan and `git diff --check`
passed. No integration gate or release action attempted.

### Numeric guard on the 5.0 trace value, 2026-12-17

At e281cf2f4e3e3b281e896bc5e2e91577bd3e31bd the numeric_mode_debt check reports three uses of the diagnostic integer array as Fixed representation accesses. The numeric checker explicitly recommends a descriptive name for non-Fixed fields. Update the trace observation and display code and the direct regression consumers. Keep the integer element type, width, order and all comparisons. Run the numeric guard and the MARKUP fixtures with float and deterministic builds. Do not edit the numeric baseline.

Plan d0b07d0879f0a036107ced6e11e66d2cb8e2c6c8 records the two failing files and both verification modes.

### Local 5.0 integration fix, 2026-12-17

On codex/markup-trace-components at 1e55ef247f2455a89dd71d67ef4379a6b3910922 the three signed integer values are named components in engine/sim/ExecutionTrace.h, engine/markup/MarkupCauses.h and the two tests/markup/markup_causes fixtures. Direct C++ users of ExecutionTrace::Value::raw must switch to components. Element type, order and layout stay the same. No change to serialization, input or simulation authority. The numeric scanner and baseline are unchanged.

89527430d921ed88f58427b86e918eead0817ab5 records docs/evidence/markup-components-50.json. On Mac, both numeric configurations passed markup_causes and markup_repro. The game test compiled in syntax-only mode for both. The numeric guard passed with 67 fixed representation uses, 1476 bridge uses. Layers and site passed. Partial audit passed. Feature readiness and strict audit report 16 diagnostics on the aiverse-markup prerequisite, including historical reports that are unreachable from the current integration branch. Do not treat this as packaged or interactive acceptance. Verify prerequisites, fresh CI and combined Mac quick before squash.
