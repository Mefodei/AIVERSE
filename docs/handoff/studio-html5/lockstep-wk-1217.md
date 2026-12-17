# Lockstep Studio verification

Candidate `28cff02d99` and the read-only library build `4191498559` have identical sources.
Test the actual floating Lockstep panel through a private WKWebView and StudioSession.

1. Check rejected and accepted deterministic mode changes, project history and reopen.
2. Record a headless match, verify checkpoints and compare reports from equal and different ticks.
3. Correct the read badge on report export. Verify that the output file is written without
   changing the open document, its revision or history. Keep replay verification and diff read-only.

## Results

Code `802975428542643eb0c03a6b588963b5d852a66b` classifies the report as a
file write for Studio. The previous generic suffix rule incorrectly showed
Read. Only an observed document change can now invalidate the map during
report export. The operation retains the existing shared Workspace handler.

Both native WKWebView processes passed. See the [native report](../../agent-handoffs/lockstep-wk-1217.md)
for exact coverage, screenshots, the session test and excluded platforms.
