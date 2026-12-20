#pragma once
#include "Workspace.h"
namespace aiverse::editor {
void registerPhotoFoliageOps(Workspace& ws);
void registerModelingOps(Workspace &ws);
void registerModelingGeneratorOps(Workspace &ws);   // ModelingGeneratorOps.cpp (generators, seeded variants)
}
