# Studio integration for 5.1 development

Base fe5586d3020e6fa1a766fb011a8e0fa689039de0. Source commits and
individual tests remain in the STRATA, FLiTo and VIVID handoffs.
1dac6b7232db176eb5fd99e662a588be6876b7fb combines those changes with
the shorter agent entry point and refreshed runtime flag documentation.
The flag catalog now lists the Lobby.cpp use of AIVERSE_FRAME_TRACE.
No flag values changed. The previous Windows job 156261388086 passed
CTest but timed out during WebView2 activation. Check the next run.

docs/evidence/studio51-integration-1dac6b72.json covers five linked
editor, workspace and streaming CTests, both MCP scripts, TypeScript,
dock tests and runtime flag references. The web build passed separately
with 121 panel tests. The original source reports are retained as
historical evidence for the Metal runs and import performance.
The Studio web panel used real MCP data. The dressed character used
Studio Metal in development mode and a Human Creator 0.3.0 adapter.
Import was exercised only with synthetic files. No weights or external
model execution. No new plugin was installed or published.

Owner approved integration after targeted checks and Mac quick without
a release. Keep remaining platform, representative workload, installed
Studio, actual permitted export, publication and previous shared API
acceptance items open. The roadmap separates implemented behavior from
these checks. Next verify merged-tree Mac quick and live publication.
