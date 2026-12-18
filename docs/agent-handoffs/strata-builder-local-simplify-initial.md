# strata-builder-local-simplify — handoff

Owner: strata. Branch `claude/strata-builder-local-simplify` from `origin/5.1.0`.

Problem: `strata::build` passed the whole source vertex array to
`meshopt_simplify*` for every cluster group. meshoptimizer clears and scans
per-vertex tables of that size on each call, so building a hierarchy was
O(groups x vertices). A 4.2M-vertex terrain grid spent over 30 minutes in
`memset` inside `meshopt_simplifyEdge` without finishing.

Fix: `simplifyGroup` remaps each group's indices to a compact local vertex set
(positions and optional attributes copied), simplifies there, and maps the
result back. Topology, locked borders and absolute errors are unchanged.

Tests (Linux x86_64, GCC, Release, real runs): aiverse_strata_builder_tests,
cooked, seams, source_seams, model_adapter, portable, disk_pages all exit 0.
Genesis lunar flight with the 2049² region grid: STRATA 157,312 clusters,
whole run about 2 minutes on Vulkan lavapipe. Not run: Mac quick gate.

## Stage 1b: larger primitive caps

Commit c7e87d3ab1938e8407a824c8eb9a06b2d461f2f3. `strata::build` accepts up to
128M indices and 40M vertices per primitive (was 30M / 16M). With the local
group simplifier a 4097-square terrain grid (100M indices, 16.8M vertices)
built in about 5 minutes on 4 cores (626,672 clusters). Not run: Mac.
