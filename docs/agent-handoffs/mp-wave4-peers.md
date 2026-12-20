# Multiplayer wave 4 · Replica peer stats and budgets

Commit `1ec0f22d14bb97081952921b5c1ff8d02dff30a0` on `codex/aiv510-wave4-peers`, based on `8818d40678`. Integration plan `36154fdd29` is managed by the integrator.

- `engine/net/replica/Replica.h` adds `PeerStats`, `Server::peerStats(slot)` and `Server::setPeerBudget(slot, bytesPerSecond)`. Both methods require a welcomed, non-closing peer.
- `engine/net/replica/ReplicaServer.cpp` tracks payload bytes including Welcome, snapshot count and budget misses per connection. The latest relevant count reuses the tracked and leaving list sizes in constant time. Server-wide counters retain their cumulative semantics. Slot reuse starts with a fresh peer.
- The effective snapshot budget defaults to the server setting. A live override accepts 4096–10000000 bytes/s and zero restores the server setting. Changes preserve debt and cap retained credit. Reliable messages remain independent, and owned objects may use the hard snapshot cap.
- `tests/replica/replica_peer_tests.cpp` adds two Loopback cases for budget isolation and updates, agreement with aggregate stats, latest relevance, slot reuse and closing inside a callback.

Passed `clang++ -std=c++20 -Wall -Wextra -fno-modules -fsyntax-only -I. engine/net/replica/ReplicaServer.cpp tests/replica/replica_peer_tests.cpp`, staged diff checks and private path scan. Executable suites were left to the shared build.

Next step is to reconfigure for the new test file, run `aiverse_replica_tests` and verify Place and Studio display the current per-connection values.
