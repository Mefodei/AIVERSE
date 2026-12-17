# Feature Gate MCP server ownership

## 2026-12-17 — Internal audit repair plan

Branch `codex/markup-accept-1217`, after MARKUP handoff
`429431b9e72a5b1cd04083258f2da087fa7a2514`. Existing `origin/main`
78c8b66094 is an ancestor. The feature-gate owner is agents. No concurrent
changes to these paths were found in active worktrees or the MCP check PR.

1. Reproduce the Workspace-only registration failure in the MARKUP baseline
   and repair the missing Studio preview restriction in McpAuditTest.
2. Keep the existing Workspace audit and default ownership. Require a real
   scoped Agent Bridge stdio audit for exact Bridge tool IDs. Check actual
   names after the existing role and isolation exercises. Reject missing
   owners, incomplete responses, collisions and malformed tool listings.
3. Test the positive and negative paths and run the actual mixed audit for
   aiverse-markup, aiverse-agent-bridge and aiverse-livepatch. Keep separate
   registration, runtime and overall feature readiness results.

This internal verification fix adds no product capability. Keep readiness
policy, manifest schema and feature declarations unchanged. No engine,
Studio, site, device, CI or publishing work in this step.

## 2026-12-17 — Mixed registry and Studio preview verification

Code `ce041fb55ac2b7082a5d1f858b905763f97ef2e3`, evidence
`08c2f80e924e53af6bde5390406ffb972799c5e7`, same branch.
`tools/mcp/audit_registry.py` retains all Workspace family checks,
registry equality and Studio refusal checks. Exact Bridge ownership is
independent of the requested manifests and server replies. All other
tool names still require Workspace. A mixed audit invokes the sibling
`tools/agent_bridge/audit_markup.py --registry-json` once with the same
Python interpreter. Install the pinned optional SDK into that interpreter
before auditing Bridge manifests. Scoped calls, temporary synthetic
sessions and role checks run before any observed name is returned.
Registration does not promote runtime_verification or override readiness.
No manifest IDs, policy, engine, runtime APIs or save formats changed.

`tests/feature_gate_test.py` now models all linked preview operations.
The original McpAuditTest had two failures because studio_preview_session
lacked refusal metadata. Mixed and Bridge-only fixtures cover each owner,
a missing name on each side, a wrong owner, duplicate/malformed responses,
process failures and timeout. `python3.12 -B tests/feature_gate_test.py`
passed 26/26 locally before the code commit, including tiny native fixture
builds. After that commit ran `python3.12 -B tools/agents/evidence.py --id markup5-mcp-owners -- bash -ec …`.
The exact command and log are in `docs/evidence/markup5-mcp-owners.json`
and `docs/evidence/markup5-mcp-owners.log.txt`. MBUILD points to the
integration Mac build, SDK to the isolated Python package environment
and D to private scratch on the build volume.

* Five McpAuditTest cases passed again. The real mixed audit verified 729
  Workspace names, 36 families and 19 scoped Bridge names. SHA256 of the
  existing Workspace executable remained unchanged throughout.
* All 25 references registered with their owners. MARKUP used 1 Workspace
  and 5 Bridge operations, Agent Bridge used 1 and 11, LivePatch used 0
  and 7. Running without the SDK returned 2 as required. The standalone
  SDK exercise and both invalid build_start requests passed.
* Updated `docs/features/feature-gate.json` and
  `docs/features/aiverse-markup.json`. The latter retains the pre-fix
  failure in its evidence lists. The current report replaces that
  diagnostic in test_reports because the reproducer expects the old
  failure. Only the MARKUP MCP dimension passed this step. The two
  other server manifests still need their own actual operation checks.
* Structural checks for all four manifests and
  `python3 -B tools/agents/audit_compliance.py --base 2a6189b520 --allow-partial`
  passed. The strict `python3 -B tools/agents/check_feature.py --ready`
  check on these four manifests exited 1 with 62 errors. MARKUP has nine
  open dimensions and four stale earlier reports. Agent Bridge and
  LivePatch each have 18 open dimensions. Feature Gate has architecture
  and platforms open plus 11 stale historical reports. Neither updated
  manifest flagged the new mixed audit evidence.

Next, run the earlier interactive MARKUP procedure with a fresh packaged
client and collect current evidence from the separate owners. Full Mac,
CI, phone and publication were outside this step and were NOT RUN.

## 2026-12-17 — Repeat on the rebuilt integration binary

Branch `codex/markup-mcp-4191`, source `4191498559d678e80d99510ec64b5ed5297c657c`,
report commit `115cf9b71c26b44947b33657313e4dee48c2c900`. Checked
CMAKE_HOME_DIRECTORY against the worktree of `codex/50-integrate-prs`,
verified its HEAD and waited for `Built target aiversemcp` in r650quick5.log.
Workspace SHA256 remained
`c7478e80e92273ecfad48d02410a2b9da0c4e7ea4b340fc92eef72f63f0c1b0c`.

Ran `python3.12 -B tools/agents/evidence.py --id markup5-mcp-integrated -- bash -ec …`
with the same isolated SDK and identical command arguments to markup5-mcp-owners.
The new report and checked log are `docs/evidence/markup5-mcp-integrated.json`
and `docs/evidence/markup5-mcp-integrated.log.txt`. Workspace registered
729 names and all 36 required families. The scoped Bridge registered
19 names. All 25 declared references across the three manifests passed.
Five Bridge calls, session isolation, role refusal, both incompatible
build_start combinations and all five McpAuditTest cases passed.
With no SDK the audit correctly refused with code 2.

Only the corresponding test_reports entry changed in
`docs/features/feature-gate.json` and `docs/features/aiverse-markup.json`.
Both structural checks and `audit_compliance.py --base 4191498559 --allow-partial`
passed. `validate_report` with Git checking and each manifest's full
changed_paths scope returned zero errors for this report. No overall
readiness claim. No source, API, save format or status changes. No
full build, CI or publication in this stage. Next integrate the evidence
and check freshness again if the feature's code changes.
