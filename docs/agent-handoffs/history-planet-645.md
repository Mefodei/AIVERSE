# Native ECS view and planet verification, 2026-12-17

The idle, clean codex/50-world-processes-planet-perf checkout integrated 5bf078ca32 locally at 3f734d7e36a0b10b1f661086dbe90cf33f92c47e. This stage touched reports and manifests only. The read-only native build at eeff66fedc differed in documentation and Studio web only. The temporary build used 146784 KiB.

## ECS

Commit ee9c205adcc68b41cd840ad2b28856fb73f53028 records docs/evidence/ecs-view-645.json and its log on 3f734d7e36a0b10b1f661086dbe90cf33f92c47e. It updates docs/features/ecs-appearance-history.json and docs/features/structure-upgrade-appearance.json. Both passed check_feature.py --ready.

The linked Mac tests passed upgrade projection (6 checks), parent frames (128), prediction (7), deferred loading, functional volumes, camera LOD and authority. The focused arm64 probes recompiled current simulation and supporting sources against cached static libraries. They verified restored readers, demo access, 64000 lookups and 41753 bit-identical matrices against d53ed77c5b. Linking emitted deployment target warnings for newer archive objects. This rerun used the linked tests in place of historical reduced drivers and consumer syntax logs. Collision coverage here was limited to the reader fixture. The ECS check still counts 69 known virtual_sim hits in five engine headers, none under engine/view. Layer, twin catalog and genre checks passed.

## Planet

Commit 783d5a7ca631dd3090b31e7e1d06bfb490726ab3 records docs/evidence/world-processes-planet-645.json and its log on ee9c205adcc68b41cd840ad2b28856fb73f53028. Inspector, authoring, hydration, linked and native GameCore tests ran and passed. Each forest size used 50 measured snapshots after five warmups at one tick. JSON and checksum remained stable. The 4096 plant fixture returned 128 rows in 65623 bytes, with median process CPU 103.349 ms and p95 105.889 ms. This x86_64 unoptimized probe measures snapshot cost under concurrent load. It gives no frame rate or sustained simulation guarantee.

Replay the argv in each JSON with the original build exported as B, isolated output W, focused drivers D and arm64 libraries P. Both reports include exact commands and use the sibling log.txt files. No device, UI, CI, full Mac gate or publication was run here.

All three structural checks passed. The one remaining --ready error in docs/features/world-processes-planet-authoring.json concerns release50-mac-quick-4412.json. Studio CSS, Archive.h, Save.cpp and Simulation.cpp changed. The integrator must supply a fresh full report and rerun --ready. Retain the tested SHAs in the squash message.
