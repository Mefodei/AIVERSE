# 5.1.0 verification batch

Baseline 773b14710f9c5ed8d7ec6a7343a35e13c756c2af. Strict check of
54 manifests produced 102 findings. Six passed, 47 had stale evidence.
Eight planned roadmap items still need a scope decision.

Local QA tree 1bb9b11abdf50039aba65115883ce0e9cb550cc6 combines the
reports in qa-ledger-510.md, web-startup-510.md and network-510-recheck.md.
The first combined check passed four of five refreshed manifests.
The replica-mirrors report referenced a valid local commit missing from
the squash history. Tested source 5619950b7d001a6b958e5cbb2e49a496231a20bb
differs from baseline only in the wave eleven manifest, evidence and
handoff. Preserve the source branch when publishing these records.
Repeat strict validation after collecting the remaining reports.
This batch does not authorize publication or certify hardware checks.

## Combined verification

Local candidate 97c8bb97dd43d798916f1bb1f1ce7daa240f7bd8 includes
the network, [platform](replica-platform-510.md), web, SIMD and
[Workshop](main-510-workshop.md) reports. The combined strict run
passed 23 of 54 manifests. See [the inventory](release-510-acceptance.md).
The 84 findings are 31 stale report references across 30 manifests
plus 53 unrun dimensions across 31 manifests. All 17 previously blocked
only by stale references passed. This covers evidence, not release approval.

Keep two intermittent failures visible. Authority handoff failed once
before eight successful retries. Workshop first passed 81 of 82, then
two isolated retries and the complete 82. Direct recovery took 3.477 s,
impaired recovery 15.922 s. Matching checksums do not prove the
3–5 s latency goal. Repeat under a time bound before claiming it.
The Mac check on main predates this QA branch. Recheck the integrated
tree before any main merge.

## CI on main

[All 15 jobs](https://github.com/chromealex/AIVERSE/actions/runs/50811636520)
passed on 773b14710f, including cross-platform determinism.
[Site](https://github.com/chromealex/AIVERSE/actions/runs/50811636662)
and [pose performance](https://github.com/chromealex/AIVERSE/actions/runs/50811636636)
passed separately. Windows ran studio_session but lacked the four Place
cases, as detailed in replica-platform-510.md. These runs precede the
QA-only commits and do not close missing release checks.
