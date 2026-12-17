# Typed simulation fixtures in world tests

Code `4903896ff01a39a070fbb3c4a48c001088361d60` on `codex/a05s-scenes-50`, based on fe43dbdd5e. The integrator owns manifests, debt baselines and the combined SDK rebuild.

Mac Clang C++20 syntax checks passed for all 37 changed translation units, in small groups. Read-only comparison against the parent checked all 316 changed lines. Removed 39 GameModule bases and 236 matching override specifiers, and replaced 41 casts on module() by checked as<T>() access to the same concrete type. Assertions, fixture inputs, ECS declarations, ordering and algorithms are unchanged. The previously migrated physis_live_edit_test.cpp is untouched.

- 18 PHYSIS files in `tests/physis_*_test.cpp` covering admin journal, field runtime, remote edit, firestorm, tornado, fracture outbox, integration, project config, parallel, streaming, nature runtime, fall host, stress, NEREID contacts, TerraWeave fall bridge, snow contacts, snowpack and planet snowpack.
- Eight `tests/destruction_*_test.cpp` files covering adapters, Box3D, core, debris, load, network, shards and split.
- Five `tests/fluid/liqua_*_test.cpp` files covering data, ECS, FLIP, lattice and NEREID.
- Three `tests/world/region_*_test.cpp` files covering cold store, ECS bridge and entity ledger.
- Three `tests/world_processes_*_test.cpp` files covering native GameCore, linked systems and map hydration.

The initial standalone checks lacked the AIVERSE library include root for the three World Processes tests and Box3D headers for destruction_box3d. Rechecking with the target includes resolved these errors. The following reproduces the combined include set from the repository root with B pointing to a dedicated scratch directory on the build volume.

```sh
export TMPDIR="$B" CLANG_MODULE_CACHE_PATH="$B/module-cache"
git diff --name-only fe43dbdd5e 4903896ff0 -- tests | while read -r src
do
    clang++ -std=c++20 -O0 -g0 -pthread -I. -Iengine -Ithird_party -Ilibraries/include \
      -Ithird_party/box3d/include -DAIVERSE_SOURCE_DIR='"."' -DAIVERSE_TEMPLATES_DIR='"."' \
      -fsyntax-only "$src" || exit 1
done
```

Git whitespace checks passed. This stage checked compilation only. Run linked fixtures on the combined tree with configured templates, optional physics settings and the merged Mac gate. No CI, external submissions or device access.
