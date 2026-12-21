# Workshop save compatibility

Implementation `8840ca56cdca064d2ff9131f5926f6159bb92bbe` in
`codex/aiv520_persistence` from `6693d65b73487f31e2851a8e62374f3304c92dd4`.
This stage covers only `checks.persistence` in the eleven Workshop manifests.
[Commands and tested SHA](../evidence/mechanics-520-persistence.json) and
[results](../evidence/mechanics-520-persistence.log.txt).

## Compatibility boundary

The previous revision was `3c3272df409baab18add0cabddad1b748dc05a0f`.
The engine core, simulation, GameCore, mechanic owners, project bindings,
native module, rules and Workshop map on the two revisions are unchanged.
`engine/sim/Simulation.cpp` recognizes AVS5 revisions 4 through 21 in this
checkout. Actual acceptance depends on the enabled module and schemas.
These six archives use format 10 in Fixed and 15 in Float, module
`project_mechanics` v1 and 32 component/resource schemas at v1. The previous
layout is still supported directly. No migration reader, schema bump or
implicit conversion of a missing schema was needed.

The first exploratory run expected Float to accept every Fixed save.
The tick 31 case exposed an intentional limit. Two recorded clips in
`libraries/include/aiverselib/mechanics/portals-rewind/Chronos.h` retain
their numeric mode, as documented by `aiverse-portals-rewind`. Float imports
the earlier Fixed snapshots with empty clip pools and rewrites them at
version 15. The reader rejects the two-clip save and preserves the current
match. Fixed refuses all three Float snapshots. Same-mode restores verify
the original checksum. Cross-mode tests compare converted values through
a second Float save and reload, without claiming matching numeric hashes
between modes.

## Regression and reproduction

- See [fixture provenance](../../tests/libraries/fixtures/mechanics520/README.md)
  and `capture.py` in that directory. The old action driver was taken from
  Git, with file output at its existing save boundary. Both capture executables
  reproduced all six raw files byte for byte. No paths or external assets
  are stored in the snapshots.
- `tests/libraries/mechanics520_actions_tests.cpp` includes
  `tests/libraries/mechanics520_persistence.inc`. The real game reopens at
  ticks 8, 13 and 31, reserializes the exact same bytes and advances already
  queued commands to tick 160. Each same-mode tick matches uninterrupted play
  in both full and copy-on-write worlds. The 19 Workshop cards, 27 recorded
  actions and graph-driven run still passed.
- A resident match at tick 8 rejected future and pre-ECS archive headers,
  an incompatible module, invalid kind and versions 0 and 2 on every
  schema, truncation, trailing bytes and a bad checksum. A fresh save after
  each rejection matched the resident bytes. Commands then ran to tick 160
  with the expected checksums.
- Mac Clang C++20 with the existing GameCore libraries. Rebuilt only the
  necessary test and Workshop objects outside the shared build. Fixed used
  arm64. Float used x86_64 with matching native registry, native command and
  script command objects. Output directories stayed on the build volume.
  Run the existing `mechanics520_actions` CTest in both numeric modes.

No claim for older project layouts with a different map or unknown schema,
other platforms, changed rules or unrelated save formats. Mac quick NOT RUN
by this agent. Next integrate the version branch, repeat the action tests
on the combined sources and refresh the common test reports before release.
