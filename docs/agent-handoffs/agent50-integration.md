# 5.0 integration (MAIN, 2026-12-18)

Squashed into `main` on top of 4f8862a3, one commit per branch:

| Commit | Branch | Scope |
|---|---|---|
| 3c443207 | agent-50-windows-player | Windows packaged Studio launch test runs the standalone player on demos/construction-preview |
| 1bc88354 | PR #649 | STRATA hierarchy builds linear in source vertices |
| 58fe25f7 | agent-50-renderer-webgpu | Renderer3D pass split (shadows, translucent, overlays, MACRO finalize), shipped WGSL packs |
| c9e685e5 | agent-50-port | 15 ImGui-only MCP tools served by HTML5 Studio; ImGui editor removed |
| d3c2f39b | agent-50-ecs-zero | E3 tail, E5.5/E5.6, E7 Spine, captured_host / gamestate_list bans |
| 97bc07f8 | MAIN | Rest of E5 moved to 5.1 (`ecs-planet-surface-lights`) |
| 36c8ea4f | agent-50-renderer-webgpu | Main opaque pass leaves `render()` |
| fcd91360, this commit | MAIN | Roadmap: FLiTo for 5.1, Renderer3D split done, this record |

## Mac quick gate

`./run-tests.sh --quick --build-dir $BUILD_ROOT/agent50/gate/all-tests` on the exact tree 36c8ea4f (macOS arm64,
Apple M3 Ultra): configure, build and CTest passed, 1035/1035 tests. Later commits change documentation and site
metadata only. An earlier run on c9e685e5 failed only `grid_fields_perf_256` (25.7 ms vs 25.0 ms) while two other
builds ran on the same machine; it passed on the idle rerun above.

## Not covered before main CI

- Windows, Linux, Web (incl. the new `web-webgpu` job: Tint build, pack recording, SwiftShader twins), Android, iOS:
  first run is this main CI.
- Windows Studio parity checks for the ImGui removal are being automated (branch agent-50-win-parity); the
  `imgui-editor-removal` roadmap item stays in progress until they pass.

Next: main CI, then the v5.0.0 tag and release from `main`; afterwards merge `main` into `5.1.0`.
