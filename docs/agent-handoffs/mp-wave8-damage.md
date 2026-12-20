# Place damage snapshots

b5d7048fdfb12808573970a75e6f2329b6af4e46 added engine/net/replica/DamageReplica.h for FRACTURE member flags and ObjectDeformation controls. The 65536-byte ceiling admits 1023 points per snapshot. Missing components return empty bytes. Invalid or oversized shapes throw std::invalid_argument. The reader rejects noncanonical flags, incompatible sprite or numeric modes and incorrect lengths before publishing a value. GPU-TWIN: exempt — bounded snapshot I/O.

Clang C++20 standalone header inclusion passed with -fsyntax-only. Staged whitespace and privacy checks passed. Next integrate the reliable stream and run Place lifecycle and malformed payload tests.
