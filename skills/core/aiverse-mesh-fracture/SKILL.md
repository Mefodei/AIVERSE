---
name: aiverse-mesh-fracture
description: Engine-agnostic runtime mesh plane slicing, closed-loop cap triangulation with holes, connected island splitting, 2D radial glass shatter and 3D Voronoi fracture backed by SPATIUM.
---

# Mesh fracture and plane slicing

Use this skill when meshes need deterministic runtime or offline plane cuts, 2D radial spiderweb glass shatter, or 3D volumetric Voronoi fracturing with watertight interior cross-section caps, connected-island splitting, mass/inertia properties and convex hulls — without pulling `engine/render` or any graphics backend.

## Headers and build target

- Umbrella header: `engine/geometry/fracture/MeshFracture.h` (`#include "engine/geometry/fracture/MeshFracture.h"`)
- Module headers (namespace `aiverse::geometry::fracture`):
  - `engine/geometry/fracture/MeshFractureTypes.h` (`SplitVertex`, `SplitMesh`, `CutPlane`, `CapPolicy`, `SplitBudgets`, `ShardOutput`, `PlaneSplitResult`, `VoronoiFractureParams`, `VoronoiFractureResult`, `FractureStyle`, `hashSplitMesh`, `hashShards`)
  - `engine/geometry/fracture/MeshConnectivity.h` (`analyzeMeshTopology`, `splitConnectedIslands`)
  - `engine/geometry/fracture/MeshCapTriangulator.h` (`capOpenPlaneBoundary`: closed contour + interior hole bridging and exact-predicate ear clipping)
  - `engine/geometry/fracture/MeshPlaneSlicer.h` (`sliceMeshByPlane`, `clipMeshToPositiveHalfSpace` accelerated by SPATIUM `FloatBoxHierarchy`)
  - `engine/geometry/fracture/ShardProperties.h` (`computeShardMassProps`, `computeShardConvexHull`, `computeShardConvexDecomposition`, `populateShardProperties` over SPATIUM `OrientedBox`, `ConvexHull3`, `ConvexDecomposition`)
  - `engine/geometry/fracture/VoronoiFracture.h` (`fractureMeshVoronoi` for `RadialGlass` via SPATIUM `Delaunay2` and `Voronoi3D` via SPATIUM `DelaunayTetrahedralization`)
- Build target: `AIVERSE::lib_mesh_fracture` (header-only INTERFACE, depends on `AIVERSE::lib_spatial`, zero compiled link deps, zero `engine/render` dependency). Native OBJECT modules call `aiverse_native_use_libraries(target mesh-fracture)`.

## Authority and determinism boundaries

- Mesh slicing and Voronoi fracturing are presentation/geometry-cooking utilities driven by deterministic seeds and cut planes supplied by simulation (`AIVERSE::lib_anatomy_damage`, `AIVERSE::lib_structure_destruction`, or `aiverse-fracture`).
- Do not feed floating-point vertex coordinates back into authoritative lockstep simulation state.
- Pair with `render::ModelVertex` adapters on the renderer side and `box3d::box3d` convex hulls/OBBs on the physics side.

## Validation

- Unit and invariant suite: CTest `library_mesh_fracture` (`tests/libraries/mesh_fracture_tests.cpp`), verifying manifold watertightness, volume conservation, attribute/bone-weight interpolation, cap materials/UVs, radial glass shatter, 3D Voronoi fracture, degenerate/coplanar/recursive cuts, deterministic hashes, and single-threaded latency budgets.
