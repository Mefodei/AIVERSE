# Chrome WebGPU after typed registration

Engine a905100422d6bd200dc67c6007eb02e26f724b90 on codex/50-world-processes-planet-perf.
Evidence 6d42303f76a847841140a41178725a0132520371 in docs/evidence/webgpu-abi3-a905.json
and its adjacent .log.txt. Strict provenance passed against gpu-twins-webgpu plus the ORCA fixture,
GameCore.h and SystemRegistration.h. No change to engine, shader, thresholds or shared manifests.

## Reproduction

Use an isolated build root G, an isolated copy of the Emscripten 6.0.13 cache including emdawnwebgpu,
Chrome and Playwright. Prev denotes the previous 965387a577 stage containing static/shaders.wgslpack,
fix-wgsl and fix-shaders.wgslpack. The default SDK here was 3.1.74 and configuration correctly
refused it. The fresh tree below used the tested em++ 6.0.13 with no unsupported SDK override.

```sh
export EMCC_CORES=2 BINARYEN_CORES=2 EM_CACHE="$G/cache6"
emcmake cmake -S . -B "$G/wasm" -DCMAKE_BUILD_TYPE=Release -DAIVERSE_WEBGPU=ON -DAIVERSE_FETCH_TEMPLATES=OFF -DAIVERSE_BUILD_TESTS=OFF -DAIVERSE_BUILD_TOOLS=OFF -DAIVERSE_BUILD_EDITOR=OFF -DAIVERSE_BUILD_STUDIO_HTML5=OFF -DAIVERSE_BUILD_CLIENT=ON -DAIVERSE_BUILD_SERVER=OFF -DAIVERSE_BUILD_HEADLESS=OFF -DAIVERSE_WEB_SIMD=ON -DAIVERSE_WEB_OPTIMIZE_SIZE=ON -DAIVERSE_WEB_EXCEPTIONS=off >"$G/config.log" 2>&1
cmake --build "$G/wasm" --parallel 2 --target aiverse_compute_gpu_web >"$G/compute.log" 2>&1
cmake --build "$G/wasm" --parallel 2 --target aiverse_webgpu_orca >"$G/orca-build.log" 2>&1
cat "$G/config.log" "$G/compute.log" >"$G/build.log"
```

The report contains the verification commands. Run from a clean checkout with G and Prev exported.
The pack was reconstructed from existing WGSL and compared byte-for-byte, with 270 original
mappings retained, six added compute entries, 276 mappings and 251 modules. No fresh Tint translation.
The rebuilt compute page WASM matches the previous digest. The separately linked ORCA page uses
the typed GameCore lookup and SystemRegistration.h. WebAssembly does not load desktop native DLLs.

## Results

- Two Chrome runs on Apple Metal returned 21/21 families, zero skipped and zero shader misses.
  ORCA velocities for 2,616 agents matched bitwise, including 304 infeasible projections.
  Catalog checks covered 249 entries. Pack extension, script interpreter selection, Chrome flags
  and strict verdict tests passed.
- Browser ORCA used 96 agents and 240 ticks at one tick per three browser frames per case.
  Normal operation had 238 batches and 238 submissions. The recorded run applied 237 on GPU
  with no CPU solve. An earlier run applied 236 on GPU with one CPU solve.
  Skipping every fifth submission gave 190 submissions, 189 GPU applications and 48 CPU solves.
  Both modes compared all tick checksums against the pipelined CPU reference without a difference.
- On the ORCA page served as index.html the stock forced-adapter-null test aborted one pending
  pack fetch and opened WebGL2. The stock success probe without Metal flags got a null adapter
  and failed. An isolated copy using tools/webgpu/chrome_flags.mjs and identical assertions
  completed one pack download on WebGPU with no abort or page errors. The evidence includes
  the launch-only adjustment. Follow up by sharing the Mac Chrome flags in the stock probe.

No Skirmish relink, physical device, native Metal, Mesa, Windows, CI or site publication in this stage.
The integrator owns current manifests and the merged build. This report covers browser compute,
the async ORCA game fixture and the indicated HTTP pack paths only.

## Shared browser launch flags

Change 4785e544e4b4d96961116e46b6c9aaedde4fa565 replaces only the WebGPU success launch flags in
tests/web/webgpu_pack_abort.mjs with the existing chromeFlags(process.platform). The forced
null-adapter SwiftShader fallback branch and all network, page and rendering assertions are unchanged.
The stock success probe previously returned null for the Mac adapter when given the generic flags.

Receipt docs/evidence/webgpu-pack-chrome-abi3.json and .log.txt at 001a8bdf809bab9682d7bf112565ba978cbb4d64.
Stock Mac Chrome with the same ORCA HTML staged as index.html passed both modes. Forced fallback
opened WebGL2 and aborted its only download. Real WebGPU completed its only download. No page errors.
The cross-platform Chrome flags unit test (Mac Metal, Windows D3D11 and FXC, Linux Vulkan),
strict twin verdict tests and JS syntax checks passed. No Windows or Linux browser launch in this stage.
