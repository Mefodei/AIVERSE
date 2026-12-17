# Sky dome and model snow — Metal batch regression

## Revisions and ownership

Isolated integration of main 336d4b37e874347a9f4dff92b8ccdd59a9cd5268 and PR #647 f4cdc9f8984c30b8aca3cdef34a80ff69d037a05, then the two local source changes identified by SHA-256 in the log. The source patch had no commit at test time.

- `engine/render/Renderer3DModelPass.cpp` uses one split mask for ordinary sorting, repeated rigid buckets and the final instancing comparison. The snow flag affects that mask only for positive snow. A per-batch material row can no longer override a neighbouring model’s exclusion.
- `tests/terraweave_metal_forest.mm` uses the existing Arbor prototype, Renderer3D and Metal readback. The sky-only pair checks the gradient and its orientation. Two trees with the same geometry and material then exercise all-on, all-excluded and both mixed orders against individual draws. It restores lighting and instancing before the existing GPU-idle barrier.
- The change concerns draw grouping only. PHYSIS remains the simulation owner. No ECS, persistence, shader layout, GPU compute algorithm, generation, input or public API changes in this follow-up.

## Results and next checks

See [CPU and Metal evidence](../evidence/sky-dome-snow-coat-metal-1217.log.txt). The existing forest comparison counts pixels where any RGB channel changes by more than 16/255. The original grouping failed both mixed controls by 2,250 pixels each. The corrected renderer matched both RGB captures byte for byte. The independent controls differed by 12,163 pixels. This confirms the two sides actually swap their snow response.

Rebuild `aiverse_terraweave_metal_forest_test` in the integrated Mac tree and run `ctest --test-dir "$BUILD_ROOT" -R '^terraweave_metal_forest$' --output-on-failure`. For PPM frames set `AIVERSE_TERRAWEAVE_FOREST_CAPTURE` to an output filename prefix. Run the full Mac gate and record fresh evidence against the clean integrated SHA. The original Linux report remains historical. Updated GL, Vulkan, mobile, web, feature readiness and site publication remain open. The experimental nine-row ICB path still has no model snow.
