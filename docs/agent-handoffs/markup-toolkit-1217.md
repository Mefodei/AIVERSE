# MARKUP after toolkit integration

Tested revision `f214f6857e7d459130128eeba7c2e53137248aba`.
Evidence revision `ca6393f1e5d1846ac2d5ee8b3d41ee6f74c01a89`.
All non-documentation inputs match the integrated quick build candidate
`4eb594bf5ff519863ee5a28bf2237303830ee5f2`. No source changes,
shared CTest, Docker, mobile device, hosted CI or publishing.

## What was rerun

The eight `docs/evidence/markup-toolkit-*-1217.json` reports have matching
logs. Each ran from a clean checkout in a private scratch directory.
`docs/features/aiverse-markup.json` passed structural validation.

- modes replaces the fixed/float report with its original command.
  Numeric debt, layers, site, both numeric builds, Lua syntax, MARKUP
  causes and replay passed. optimized repeats the separate ARM64 -O1
  checks with simulation profiling and both generated PULSE versions.
- mcp and bridge together replace the Workspace and Bridge report.
  The copied Workspace binary is from `a4db8ce38d`. Its recorded digest
  was checked before and after the audit. MCP, Bridge and MARKUP sources
  match. The C++ comparison allows toolkit include relocation and three
  unrelated compute exemptions. This was not a new binary build.
  Registered 729 tools and checked all 25 declared references. Both
  invalid Release combinations and missing SDK were rejected as expected.
  Five registry regressions, synthetic role and isolation tests, 50 bridge
  tests, 28 package license digests, Studio web build, 50 web tests,
  catalog, site, layers and ECS passed. Use a copy of the exact Workspace
  executable in MBUILD, a matching local SDK in SDK, its host interpreter
  in PYBRIDGE and compatible Studio dependencies in NODEDEPS.
- standalone checks 24 portable MARKUP cases and an isolated bridge session.
  portable checks both Studio readback variants (80 each), panel input,
  scene capture generation, Node and MCP audit regressions. metal uses the
  fresh modes objects in the same TMPDIR for simulation profile, syntax
  checks and real offscreen MARKUP causes. deps rechecked local wheel
  metadata and notices, portable packaging, six store and five notices tests.
  Corrected scratch environment selection for the cached wheel, empty
  Bash array handling and separation of the optimized build from CTest.

## Outstanding verification

Strict validation returned 12 errors. Nine unrun dimensions remain unchanged.
Three reports still need their complete integrated workloads.

1. markup-studio-current-50 requires a matching native Studio and WebKit
   interaction with current capture owners. The older private binary has
   a different StudioGameSurface. Verify refusal when the target is unknown.
2. markup-integration-50 needs the packed Debug trace fixture and loopback
   gateway with current client libraries, build identity and original plus
   rebound input tests. The dependency and portable runs cover only part.
3. markup-native-modes-50 still needs the 35 integrated tests. The original
   also isolated Lua replay and watch reruns. Preserve their coverage.
   Compare the JUnit output with the script below after the Mac gate finishes.
   Do not use partial output to certify the full build.

## Read-only JUnit verification for the integrator

Set LOG_DIR to the completed run-tests.sh log directory from the macOS Debug
candidate above with AIVERSE_BUILD_TESTS and AIVERSE_GAME_WITH_USER_SCRIPTS
enabled, the skirmish valley template available and Metal active. Record this
check with a new evidence id from a clean checkout and keep the original
JUnit private. The reference digest and set of 35 names were checked.
The current merged JUnit was not yet available during this stage.

```bash
set -euo pipefail
git diff --quiet 4eb594bf5ff519863ee5a28bf2237303830ee5f2 HEAD -- ':!docs'
python3.12 -B - <<'PY'
from pathlib import Path
import hashlib, json, os, xml.etree.ElementTree as ET
archive = Path("docs/evidence/markup-native-modes-50.log.txt")
digest = json.loads(archive.with_name("markup-native-modes-50.json").read_text())["sha256"]
assert hashlib.sha256(archive.read_bytes()).hexdigest() == digest
line, = (s for s in archive.read_text().splitlines() if s.startswith("CTest passed 35 "))
expected = set(line.split()[3:])
assert len(expected) == 35
junit = Path(os.environ["LOG_DIR"]) / "ctest.xml"
root = ET.parse(junit).getroot()
for name in sorted(expected):
    rows = [t for t in root.iter("testcase") if t.get("name") == name]
    assert len(rows) == 1, (name, len(rows))
    row = rows[0]
    assert row.get("status") == "run", name
    assert all(row.find(k) is None for k in ("skipped", "failure", "error")), name
    if name == "markup_causes_game":
        assert "Both Lua stores flushed before checksum. Replay matched." in row.findtext("system-out", ""), name
print("PASS", len(expected), "MARKUP and related cases, including Lua replay")
print("JUnit SHA256", hashlib.sha256(junit.read_bytes()).hexdigest())
PY
```
