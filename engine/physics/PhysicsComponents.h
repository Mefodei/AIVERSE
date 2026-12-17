#pragma once
#include "engine/sim/SystemAccess.h"
#include <box3d/box3d.h>

namespace aiverse::physics {
struct Collider { b3ShapeId shape{}; };
struct Joint { Entity a{},b{}; };
struct Box3DBackend {
    b3WorldId world{};
    uint64_t tick=0;
    int tickRate=60,substeps=4;
};
} // namespace aiverse::physics
