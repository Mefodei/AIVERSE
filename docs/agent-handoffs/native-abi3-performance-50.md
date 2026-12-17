# Native module ABI 3 loader and registration measurements

Measured c891f8f21c516b5f57a7fe5c2b9da44c9667e87a, production source 94c3fea2ed.
Reproduction, embedded fixture and command in docs/evidence/native-abi3-performance-1217.json.
Use its argv from the measured checkout with T exported to an isolated build workspace.
The Linux step uses an existing offline ARM64 image, one CPU, a 1600 MiB memory limit and
a private 480 MiB tmpfs. The Mac run uses local build storage. Both use C++20 with -O2
and NDEBUG. Mac uses Apple clang 17, Linux uses GCC 13.5.0. No CI or publication.

## Observations

| Platform | ABI and result | Bytes | First call ms | Repeat p50 ms | Repeat p95 ms |
| --- | --- | ---: | ---: | ---: | ---: |
| Mac ARM64 | 1 refused | 50792 | 893.520 | 0.364 | 0.496 |
| Mac ARM64 | 2 refused | 50792 | 656.623 | 0.362 | 0.573 |
| Mac ARM64 | 3 accepted | 73304 | 730.237 | 0.504 | 0.674 |
| Linux ARM64 | 1 refused | 70224 | 0.779 | 0.649 | 0.941 |
| Linux ARM64 | 2 refused | 70224 | 0.711 | 0.651 | 0.936 |
| Linux ARM64 | 3 accepted | 81536 | 0.934 | 0.754 | 0.990 |

One process per platform. For each binary the first call uses a fresh staging directory
and is reported separately. The following 120 calls per binary rotate order. Each times
the production loadNativeCode with steady_clock, including file read, SHA-256, staging
check, dlopen, entry lookup, ABI checks and either refusal diagnostic or factory and
shared ownership. Loaded libraries remain mapped by design. Repeats reuse the staged
copy. Validation and destruction are outside the timer. Every old ABI fixture has an
aborting factory, matching remaining guards and a checked rebuild diagnostic. Every
successful call checks the ID, version, hash consistency and descriptor.

First calls are single observations with unflushed OS caches. Mac first calls varied
widely during setup retries (ABI 3 also observed at 185 and 180 ms). These measurements
do not establish a startup budget or the isolated cost of the ABI guard. Binary sizes,
filesystems, compiler and platform differ. They cannot establish a speedup over ABI 2.

## Factory registration

ABI 3 uses a small real shared module registered with NativeModule::bind<Probe>() and
static setup, tick, command filter and scene output callbacks. For an already resolved
entry, time a batch of 1024 calls to the exported table's create pointer, including
heap allocation, descriptor construction, operation binding and storing each returned
pointer. Check both inferred hook bits and the descriptor then destroy all instances
outside timing. Discard one warm-up batch. Across 41 measured batches (41984 registrations
per platform), the nearest-rank p50/p95 of integer batch nanoseconds per registration
were 31/33 ns on Mac and 80/92 ns on Linux. Descriptor sizes were 464 and 480 bytes.
These are batch averages. Individual latency, simulation setup, NativeModules::load,
ECS scheduling, gameplay ticks, reload activation and save migration were not timed.

## Validation notes

A first direct Docker source mount presented truncated files. A separate extraction
failed under the default tmpfs permissions. Repeating with a private writable tmpfs
and Git archive without line-ending conversion passed SHA-256 checks on the loader,
both ABI and registration headers and refusal fixture. Both final builds and all
measurements succeeded. Raw nanoseconds, ranges and sample counts are in
docs/evidence/native-abi3-performance-1217.log.txt. Earlier linked gameplay and
LivePatch checks remain in docs/agent-handoffs/native-abi3-50.md.
Next step is integrator review against the final merged tree and its release checks.
