# Studio acceptance on Windows: the harness waited less than Studio needs

- Base: main `19dd1e35d`. Paths: `tests/studio_plugins/project_compatibility.py`, `tests/studio_plugins/windows_physical.py`.
- Failure: "linked Studio activation" (run 51205196761), "reopen from Project panel" (run 51237294425),
  "MCP rejected reviewer_controls" (0dd4c0dcb). All 1088 other Windows tests passed in the first two runs.
- Cause: hosted Windows machines have no GPU. Logs of 11 runs show that Studio does not answer for 46 to 84 s after its start.
  The first Scene frame in software is the likely reason (inferred from the timing, not traced). The harness limit was 70 s.
- Change: time blocked for more than 5 s inside one call does not count against a wait (hard cap: four times the limit).
  An expired answer is requested once more, only for calls that read. Presses and steps are never repeated.
  The window asks for the foreground again while it waits.
- Checked on the 5.1.0 package with a temporary branch workflow, run 51305220148: four parallel jobs, three passed.
  The fourth failed once in `--panel-batch two` with an expired **read**; the repeat did not cover the reads of the panel batches.
  It does now. That last change has not run on Windows yet. The main run of this commit checks it.
- Next: read the Windows MSVC job of this commit, then the 5.1.0 tag.
