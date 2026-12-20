# Multiplayer wave 5 · Simulated datagram port

Commit `b9aea7a8d11b023351434950a05954f535df47ce` on `codex/aiv510-wave5-sim`, based on `709f5693e1`. The integrator owns plan `2fc4dcfb17` and the shared gate.

- `engine/net/SimNet.h` adds the single-threaded native `SimulatedPort` adapter. It owns a `DatagramPort` and uses an explicit seed. Advance the monotonic millisecond clock before polling the listener, including after switching off a profile.
- `engine/net/SimNet.cpp` shares loss, burst, delay and duplication logic with SimNetwork. New datagrams bypass scheduling under an empty profile. Queued packets keep their original delivery times. Incoming delay starts when advance reads the underlying datagram. Counters aggregate both directions, including direct traffic.
- Each direction queues up to 2048 packets and 4 MiB of payload. A full queue drops excess packets. One advance processes at most 512 outgoing and 512 incoming datagrams.
- `tests/replica/replica_simulated_port_tests.cpp` covers native UDP loopback with profile disable, loss and duplicates in both directions, equivalence to a seeded mobile endpoint, queue bounds and per-call work limits.

Passed `clang++ -std=c++20 -Wall -Wextra -fno-modules -fsyntax-only -I. engine/net/SimNet.cpp tests/replica/replica_simulated_port_tests.cpp`, staged whitespace and privacy checks. No executable suite run in this branch.

Next step is to reconfigure for the new tests, run `aiverse_replica_tests` and exercise live Studio profile changes on the shared integration build.
