# 5.1.0 asset ledger QA

Tested main 773b14710f9c5ed8d7ec6a7343a35e13c756c2af using the macOS
arm64 quick build. Evidence commit 3eae5e6e5c38f15c1983642870c55b8f7899cfe8
updates docs/features/asset-license-ledger.json. The replayable command
and measured output are in docs/evidence/ledger-example-773b14710f.json
and docs/evidence/ledger-example-773b14710f.log.txt. Set Q to the matching
build and TMPDIR to its scratch space.

| Case | Expected from docs/asset-licenses.md | Result |
|---|---|---|
| Declared fixture with computed digest | Accept | PASS |
| Change file bytes | Block | PASS |
| Restore file and mark denied | Block | PASS |
| Five native process launches, 1000 small files each | Exploratory | OBSERVED median 143.48 ms, max RSS 6823936 bytes |

The fixture exercises declarations only. No rights inference, artwork import,
Studio interaction or real model verification was involved. Temporary files
were scoped to the run. The strict check still reported four issues after
this change. Repeat the combined integration suite, measure realistic assets
against agreed budgets, verify other platforms and complete publication.
