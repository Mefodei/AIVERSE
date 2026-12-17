# Virtual sun shadows in the 5.0 candidate

Reviewed 2026-12-17 on `codex/50-vsm-owner-audit`. The branch started at
`2a6189b5203e6234e02f8a9a416e73398c946109` and already contained the
fetched main and the #626 review tip `22cae4bd8f`. The verification records
are in `8f386cb235ff6f22d0588b9e14faa6997ca03ebe`. This stage updates
`docs/features/virtual-sun-shadow-maps.json` and records acceptance evidence.
It changes no runtime, thresholds, tests, release state or roadmap.

## Filter and scope

The only code change in `6f481ce37a` was in
`engine/render/SunShadowSamplingShaders.h`. Its contents match the candidate.
The shared PCF filter discards a tap when its weight is at most 1e-4. This
avoids a lookup of a missing neighbour when division rounding displaces a
texel centre. Larger contributions still require a valid slot and depth,
including the second domain for split mode. A missing required tap rejects
the level. The renderer can try a coarser level or use conventional shadows.
This patch adds no API, dependency, GPU allocation or simulation owner.

`engine/render/SunShadowCascadeSettings.h` parses the existing lighting
block. A map overrides each project key independently. The defaults are
off and 32 page jobs. Auto requests a combined atlas on eligible hosts.
A zero job cap stops new work. The native renderer still owns source
certification and admission. Studio writes the request and its preview
can remain conventional. The Lighting panel owns map-wide mode and budget.
The per-light shadow mode is a separate setting.

## Verified on the candidate

All reports were recorded with `tools/agents/evidence.py` on clean
`2a6189b5203e6234e02f8a9a416e73398c946109` before editing the manifest.
For reproduction, set `B` to the compatible Mac CMake build, `LOG` to its
build log and `D` to an isolated writable directory. Each JSON gives the
command and log digest. Before executing a cached test or server the command
checks the configured checkout, its tracked sources, the completed target
in that run and timestamps of the linked objects and archives. The logs
identify the binaries by SHA-256. No build target was rebuilt in that cache
by this review.

- [Controls](../evidence/vsm-50-owner-dec17-controls.json) covers all six
  CPU tests for clipmaps, receiver feedback, caster rosters, sampling,
  mock atlas and cascade settings. Studio validation and actor document
  serialization passed, including rejection of invalid input without
  mutation. The ten web lighting schema tests passed. The native parser
  read the actual Stage 14 example from `aiverse-lighting` and produced
  auto, combined policy and 16 jobs. The skills catalog, layer check and
  compute catalog passed.
- [Metal](../evidence/vsm-50-owner-dec17-metal.json) covers the production
  offscreen atlas and Renderer3D caster tests. The atlas passed in 2.70 s.
  Renderer3D passed in 156.27 s with 32 resident pages, split RGBA8
  parity, zero-budget invalidation, the 8-job cap and recovery.
  Neither test reported a skipped case.
  The atlas fixture checks all eight RGB samples within one byte, including
  sample 4 at 255, bit-identical depth on the untouched page and depth
  error below 1e-6 after the partial clear. The caster binary had STRATA
  enabled. The original 90 s and 180 s limits were enforced sequentially.
- [MCP](../evidence/vsm-50-owner-dec17-mcp.json) checks the real tool registry
  (729 registered tools, 36 required families)
  and `tests/editor/scene_entity_mcp.py` over stdio with the editor disabled.
  Both map fixtures accepted `combined` and 16 jobs, rejected an unknown
  mode and 33 jobs without mutation, and passed the 8-job edit, undo, redo,
  save and reopen checks. The registry saw the previous manifest status
  because the report predates this status update.

## Remaining acceptance

1. Complete production host and source coverage and the workload and image
   checks in [the owner plan](../virtual-shadow-maps-lumaweave-plan.md).
   Fixture elapsed time includes startup and assertions. Measure matched
   CPU and GPU frames, memory and hot-path allocations separately.
2. Run the actual Studio Lighting panel and inspect mode, integer cap,
   inheritance, refresh and undo on both document kinds through the live
   bridge. Unit tests covered the schema and native document layer only.
3. Recheck the device matrix. [The original #626 report](sun-vsm-zero-weight-tap-initial.md)
   documents NVIDIA Vulkan and Linux lavapipe on earlier code and a
   separate intermittent Vulkan renderer initialization issue. This stage
   did not rerun Vulkan, mobile, web rendering, CI or the merged Mac gate.
4. Obtain owner-approved frames and an interactive demo or document a valid
   exception before publication. This review leaves strict readiness open.
