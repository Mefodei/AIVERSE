# Version branch rule, 2026-12-16

Branch `feature/aiv510_version_branches`, policy commit `37fce79fcd22220a840102b021ddee8a1cd23cbd`.
Base `origin/5.1.0` and `origin/main` both verified at `25a0faacfc5449aeab361aedf61a7bbc0989a699`
with `git ls-remote --heads origin main 5.1.0` after fetch approval timed out.

Changed AGENTS.md, docs/agents/contracts/{workflow-parallel.md,release-site.md,index.json},
docs/agents/feature-contract.md and the documentation note in docs/features/feature-gate.json.
Target the assigned version branch for task PRs. Keep the final release squash and Mac gate
on main. No runtime, save, tag, branch protection or CI configuration changes.

`python3 tools/agents/check_contracts.py`, `python3 tools/agents/check_feature.py docs/features/feature-gate.json`,
`python3 tools/agents/audit_compliance.py --base origin/5.1.0 --allow-partial` and
`git diff --check origin/5.1.0 HEAD` passed. Native tests, full Mac gate and CI NOT RUN
for this internal documentation change. Next propagate the rule to other release lines
through the integrator. Existing 5.1.0 tasks should target 5.1.0.
