---
name: aiverse-webgpu
description: Ship an AIVERSE web build on WebGPU with WebGL2 fallback, record and check its WGSL shader pack, and run GPU twins or pass timers in the browser.
---

# AIVERSE WebGPU (web) — agent recipe

Read `docs/webgpu.md` first (design, stage results W0-W5, open items) and the latest
`docs/agent-handoffs/webgpu-web-w*.md` for exact SHAs and the tests that were actually run.
The web build keeps one renderer: WebGPU draws the same WebGL2 renderer tier through `engine/gfx/webgpu`.
A WebGPU-only render tier (compute GI, shadows, GPU culling) is planned for 4.2, not available.

## Choose the backend of a project

| Goal | Use | Notes |
|---|---|---|
| See / change the web backend | MCP `web_graphics` (`{}` reports, `{mode}` saves) | auto / webgpu / webgl2 in game.json `graphics.web` |
| Same in Studio | Build window, target Web, card **Web graphics** | `studio.buildWebGraphics` |
| Force a backend for one visit | URL `?gfx=webgpu` or `?gfx=webgl2` | wins over game.json |
| Ship WebGPU | put the pack at `webgpu/shaders.wgslpack` in the project | aiversebuild then builds with `AIVERSE_WEBGPU=ON` and copies it next to index.html |

`auto` = WebGPU when the project has a pack, WebGL2 otherwise. Never ship `webgpu` without a pack: the page
falls back to WebGL2 and only downloads more. Every WebGPU failure (no adapter, no pack, lost device, a shader
missing from the pack) ends on WebGL2; a lost device or a pack miss reloads the page with `?gfx=webgl2`.

## Record and check the WGSL pack

The pack is per game build: shaders are translated offline (GLSL -> SPIR-V -> Tint -> WGSL) from what the page
actually compiles. After any shader change, record again.

1. Web build of the project with `-DAIVERSE_WEBGPU=ON` (emsdk with `--use-port=emdawnwebgpu`).
2. `MOBILE=1 tools/webgpu/record_pack.sh $WEB_BUILD $CORPUS $TINT $GLSL_TOOL [query ...]` (default queries: menu
   and `&map=0&spectate`; add queries that reach the project's other scenes). `MOBILE=1` also records as a phone:
   touch devices use the mobile tier, whose programs a desktop run never compiles (phones would fall back to WebGL2).
   Each query is also recorded under `&adaptive-fake-ms=40`, so the quality governor walks its whole ladder and
   the lower shadow / light / material tiers a slow phone steps down to are in the pack too.
3. Check freshness before publishing:
   `node tools/webgpu/record_misses.mjs --dir $WEB_BUILD --corpus $CORPUS --play 1 --fail-on-miss 1 [--mobile 1] [--query ...]`
   (exit 1 while programs are missing; `settled: webgpu|webgl2` names the backend the page ended on).
4. Copy `$WEB_BUILD/shaders.wgslpack` to `<project>/webgpu/shaders.wgslpack`.

For a release build, use the scripted form of the same steps (docs/webgpu.md, "Shipping the pack"):
`tools/webgpu/build_tint.sh $TINT_DIR` (Tint with the SPIR-V reader from a pinned Dawn tag), then
`tools/webgpu/ship_pack.sh record $AIVERSEBUILD $PROJECT $TINT_DIR/tint $GLSL_TOOL $WORK [aiversebuild args]`,
the normal `aiversebuild --target web` with the same args, and `tools/webgpu/ship_pack.sh verify $OUT/web $WORK`.
The engine release workflow does this for its sample game.

Headless Chromium needs `--enable-unsafe-webgpu --ignore-gpu-blocklist --enable-features=Vulkan,WebGPU
--disable-features=SkiaGraphite --use-gl=angle --use-angle=vulkan` and a page served from localhost;
`record_misses.mjs`, `tools/webgpu/smoke.mjs` and `tools/web/smoke.mjs --webgpu` pass them.

## GPU twins and timers in the browser

- Compute on WebGPU uses the Vulkan compute ABI; kernels come from the same pack (`C` records). The CMake target
  `aiverse_compute_gpu_web` (`compute-gpu-web.html`, `?only=family,...`) runs the compute twin fixtures against
  their CPU references. Blocking readback needs `-sASYNCIFY`, so game builds keep CPU twins.
- GPU pass timers: `Device::enableGpuPassTimeline` / `setGpuPassLabel` / `takeGpuPassTimeline` work on WebGPU
  with the `timestamp-query` feature; values are quantised by the browser.

## Do not

- Do not add a second renderer or WebGPU-only shaders to make one scene work; fix the translation tools or the
  shared shader instead (docs/webgpu.md, Design).
- Do not raise twin tolerances to pass on SwiftShader; check on a real GPU first.
- Do not claim a browser or device was tested unless it was (Safari/Firefox/Android are listed as open).
