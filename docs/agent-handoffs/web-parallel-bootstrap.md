# Static startup 5.1.0

From d3674b359f. Change staged startup only. Preserve isolation, package integrity and activation order. Compare first map frame on cold and repeat visits.

cf872b29136731a337875da1152171472b3160ee — docs/devlog/systems.json and feature manifest registered. Diff check passed. Next overlap downloads and compare a Release client.

3e6d5810cebe10d9472efb48e8fdecf41595e193 — platform/web/static/start.js preloads JS and WASM after isolation. tools/web/stage_static.py embeds startup metadata and optionally precompresses resources with Python gzip. No new dependencies. GPU-TWIN: exempt — deployment I/O and browser request scheduling. See docs/renderbench-walk-web.md. tests/web/stage_static_test.py and node --check platform/web/static/start.js passed.

Release Valley client, Chrome headless Metal 660×470, local HTTP with isolation headers, 20 Mbit/s and 80 ms latency via CDP. One cold and one repeat visit per deployment, fresh tabs sharing cache. Entry request to first map frame with ?map=0&spectate, 1 MiB parts. HTML revalidates, other resources cached for one hour on isolated benchmark deployments. Successful server requests and body bytes exclude headers and favicon misses.

| Build | Cold ms / requests / bytes | Repeat ms / requests / bytes |
|---|---|---|
| Original | 11647 / 11 / 23959219 | 1208 / 2 / 8481 |
| Parallel | 10960 / 10 / 23960017 | 1179 / 1 / 8501 |
| Parallel + negotiated gzip | 5804 / 10 / 10877031 | 1186 / 1 / 8501 |

JS and WASM began at 175 and 176 ms versus 2312 and 2508 ms. WASM dropped from 16089746 to 6363379 bytes with gzip. A separate run without isolation headers completed one worker reload and fetched each runtime file once. Worker traffic bypassed CDP shaping and is excluded from timings. These samples cover direct map startup, not menu interaction or other browsers. Next validate the integrated host and run the merged-tree Mac gate before main.

ac6f4552f4f0da69610daf9b48a5b9fb48761694 — docs/agents/feature-policy.json registers the missing build roadmap link and dependency list flagged at 91b0fab04e. Rechecked tools/agents/check_feature.py docs/features/web-parallel-bootstrap.json --ready, one manifest and zero errors. Next integrate the host checks.
