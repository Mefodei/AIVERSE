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

## STRATA archive naming

The initial build on 5f966efcc1 was stopped before CTest to link the pending
manifests to acceptance items. Mac quick at a43c2a5b27504d2f6af8f3d60bf7d5188f3bc759
failed only compute_twin_catalog. The existing GPU-TWIN file I/O exemption
in engine/render/StrataDiskPages.cpp was absent from the shared registry.
b4e2cbc737a3468de579cba955e4d6d9e141f959 added render.strata_archive_name
to engine/compute/ComputeTwinCatalog.h. docs/strata.md explains the file hash.
docs/evidence/studio51-compute-repeat.json covers catalog, policy, profiler,
five Studio and import CTests, two MCP checks, type checking, panel tests and
runtime flag references. Repeat full Mac quick before integration.
