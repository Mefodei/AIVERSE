#pragma once
// AIVERSE mesh-fracture umbrella header (AIVERSE::lib_mesh_fracture).
// Engine-agnostic, zero-render-dependency mesh slicing, cap triangulation,
// island splitting, Voronoi/radial-glass fracture, and shard mass/hull analysis
// backed by SPATIUM (engine/spatial/).

#include "MeshFractureTypes.h"
#include "MeshConnectivity.h"
#include "MeshCapTriangulator.h"
#include "MeshPlaneSlicer.h"
#include "ShardProperties.h"
#include "VoronoiFracture.h"
