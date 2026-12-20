# Plant replication

8bdb64d90935ebfc45e2eecf9d8adeffd6b280b0 adds engine/net/replica/PlantReplica.h. A stable species ID and 64-bit plant key select a single record from the sorted ecology and rooted snapshots. The evaluated and rooted flags distinguish growth before the first ecology tick from retained records after root removal. Plant habit includes rooted grass. GPU-TWIN exempt for reliable I/O.

Standalone C++20 clang syntax, whitespace and staged privacy checks passed. Next integrate in the Place entity channel and exercise live updates, invalid input and late join.
