# Web startup recheck for 5.1.0

Tested main 773b14710f9c5ed8d7ec6a7343a35e13c756c2af.
Stage a52101fc0e8d5dff9329a45a375356dcdbd65a66 refreshed the reports for
docs/features/web-map-ready.json, docs/features/web-transfer.json and
docs/features/web-parallel-bootstrap.json. All three failed provenance
before the repeat and passed check_feature.py --ready afterwards.

See docs/evidence/web-startup-773b14710f.json and its companion log.
On macOS, node syntax, Python preview server and staging tests passed,
including Brotli and validators. Both splash executables from the matching
Mac quick build passed in a separate scratch directory. The earlier Chrome
figures remain historical. Next check a cold and repeat visit using the
Release game-web artifact from Actions run 50811636520.

## Release Chrome recheck after 9b880d30500603e6cae72a2d6819adc1479dcf5f

Run 50811636520, job 156811000148, game-web artifact, same revision
773b14710f. Staged with tools/web/stage_static.py --part-size 1 --brotli
and served through tools/web/serve.py with isolation headers. Chrome
159.0.8154.110 headless Metal at 660 by 470, CDP 20 Mbit/s, 80 ms latency.
One cache-cleared visit and a fresh tab in the same context. Direct
?map=0&spectate, from navigation to the first map frame console event.

| Visit | Milliseconds | Resource transferSize sum in bytes |
|---|---:|---:|
| Cold | 6488 | 8249022 |
| Repeat | 1488 | 900 |

Resource sums exclude entry HTML and include Chrome header estimates and
a cold favicon 404. No page exceptions. Each tab requested index.js and
index.wasm once. All five startup parts showed zero transfer on repeat.
The server returned four 304 responses on revisit. No index.data or
additional map requests. This measures a direct spectated match only.
It does not establish menu selection latency or coverage of other browsers.
Next check the combined candidate with the release integrator.
