# Web transfer

From d7206580d0. Compare early raw player downloads and precompressed Brotli variants against existing raw and gzip Release deployments. Verify repeat visits and absence of duplicate payloads.

7db4c690da9c342710342cc3b43c0155ae18a9e6 — docs/features/web-transfer.json, build roadmap and policy. Staged checks and feed passed. Next compare raw and negotiated release loads.

9f205661c00bc719518cab5ee99cdbf281ef982e — CMakeLists.txt, cmake/WebPlayerShell.cmake, tools/web/{serve,stage_static}.py, tests/web/{serve,stage_static}_test.py, docs/renderbench-walk-web.md. Preview and staging scripts passed before final HTTP/1.1 regression assertion. Chrome repeat raw HTTP/1.0 re-downloaded WASM, HTTP/1.1 reused it. Next verify final staged assets and CTest.

b3787ba96bfc0dc55f6b049d72e9253304476d9a — Mac configure and CTest 2/2 (docs/evidence/web-transfer-b3787ba96b.json). Chrome 159 headless Metal, 660x470, CDP 20 Mbit/s and 80 ms, Release Valley direct ?map=0&spectate, first map frame console event. Existing linked binary and HTML with CMake shell transformation, no fresh web link. Local preview, one cold visit after cache clear and one fresh tab with the cache retained. HTTP/1.1 performance resource transferSize sums below exclude the entry document, include browser header estimates and the favicon miss. No other maps selected. Each startup requested JS and WASM once, staged variants never requested index.data.

| Preview | Cold ms | Repeat ms | Cold resource bytes | Repeat resource bytes |
|---|---:|---:|---:|---:|
| Raw baseline HTTP/1.0 | 11027 | 11084 | 23949926 | 23949291 |
| Raw HTTP/1.1 | 10980 | 1331 | 23949926 | 1200 |
| Raw with hints HTTP/1.1 | 10913 | 1288 | 23949926 | 1200 |
| Staged gzip HTTP/1.1 | 5968 | 1423 | 10871932 | 1200 |
| Staged Brotli HTTP/1.1 | 4947 | 1442 | 8565567 | 1200 |

Raw requests started at 101 vs 283 ms. The raw cold timing difference is small and within possible noise. The staged deployments use 1 MiB parts. Brotli 10 compressed WASM to 4829531 vs gzip 6363379 bytes. A final restage after adding temporary-file handling measured 5021/1455 ms and the same resource bytes. On repeat, HTTP/1.1 returned 304 for the runtime, data and shader pack. Before main run the full web build, additional browsers and the merged-tree Mac gate.
