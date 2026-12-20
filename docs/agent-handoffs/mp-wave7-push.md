# Place push compensation

31ee67dd9828cb59f2e2f745386b93cad19fb541 in apps/place/PlaceServer.cpp and apps/place/PlaceServer.h adds server-selected, bounded dynamic contact history. Existing Box3D overlap queries provide up to 32 historical handles per player per tick. The live query still applies once per body. Only missed contacts count toward compensatedBodies. No client time, pose or handle can select the historical sample. Zero RTT or a disabled policy uses only current contacts. GPU-TWIN: exempt — bounded per-connection contact bookkeeping with existing Box3D queries.

Staged whitespace and local path checks passed. Native compilation and loopback tests are pending in the integrated wave seven worktree. Check absent and fractional options, delayed exits from reach, current contact deduplication, cooldown, stale generations and reconnect.
