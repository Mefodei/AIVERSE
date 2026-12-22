# Workshop acceptance after the 5.1 publication changes

Branch `codex/qa-workshop-final-510`. Tested clean candidate
`99e6ca9dee543b6f30df9d3208184c8503b4bcc4`. Evidence stage
`e79a9c1b227ddf7499e44a6144eed47400c68e4a`.

The site manifest and generated live index are in scope for the
[release inventory](release-510-acceptance.md). Updated test references
under `docs/features` for chronos-doubles, fold, forensics, glyph, nexus,
oath, palimpsest, parallax, polaris, rating-sign-520, resonance,
tests-tools-off-520, transmute and umbra. Older reports remain on disk.

## How to repeat

Use a compatible external Mac Debug build B with deterministic arithmetic,
the mechanics520 native directory, cloth, Studio HTML5 and Metal SPATIUM
targets. Set R to an isolated scratch directory on the same build volume.
Each report includes its full command. Reused the build from
`e2cb62dfcb65a730a1d382808a97c5ca3a743f6a` with unchanged relevant
sources, compiled missing targets and checked the selected registrations
before running. The commands guard source compatibility and copy CTest
files into R. Test scripts, inputs and site checks point to the candidate,
the replay and CTest results stay in R. No shared configuration was changed.

- [Shared](../evidence/pr657-shared-99e6ca9dee.json) and
  [log](../evidence/pr657-shared-99e6ca9dee.log.txt). All 25 cases passed,
  including Lua parity, RT scene, Metal forest and Prisma. The compute
  catalogue, ECS, layering and site checks passed.
- [Workshop](../evidence/pr657-workshop-99e6ca9dee.json) and
  [log](../evidence/pr657-workshop-99e6ca9dee.log.txt). All 82 cases passed,
  including Studio session and both graphics recovery runs. Also verified
  triggerlab and lua_lab, compiled replay with 160 ticks and 27 commands,
  160 checkpoints, Metal POLARIS, RESONANCE and UMBRA, MCP registration,
  authoring and input routing, sparse HP comparisons and site checks
  across 337 entries. COW on and off reached hash 6100ea97512df271 at
  6,001 confirmed ticks.

The direct run reached a fresh checkpoint in 3.213 seconds. Its two phases
had 60 and 46 paired view ticks. The bad relay dropped 607 of 2,445 and
579 of 2,442 packets. The standard lease took 15.861 seconds with 77 and
46 paired ticks. No health differences in either run. These are standard
lease regressions. The separate short-lease deadline is covered by the
[five-seed run](../evidence/workshop-bad-seeds-ba95c22557.json).

On the evidence commit both strict `tools/agents/check_feature.py --ready`
and `tools/agents/audit_compliance.py --base 99e6ca9dee --head HEAD`
verified 14 manifests with zero errors. Repeat on the integrated tree.
Full Mac quick and live publication remain with the integrator.
