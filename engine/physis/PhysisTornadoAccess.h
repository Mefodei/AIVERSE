#pragma once
#include "engine/sim/SystemAccess.h"

namespace aiverse::physis {
// Setup-only metadata supplied by hosts whose environmentDamage or
// environmentWaterDepth hooks touch ECS data. Never saved or hashed.
struct TornadoHookAccess { SystemAccess access; };
}
