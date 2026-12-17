#pragma once
// ARCHON Bridges — Strategy interface (direct C++ equivalent of C# `interface IBridgeScheme`).
#include "BridgeBuilder.h"

namespace aiverse::lib::systems::bridgeDetail {

class IBridgeScheme {
public:
    virtual ~IBridgeScheme() = default;
    virtual const char* familyName() const noexcept = 0;
    virtual void build(BridgeBuilder& builder) const = 0;
};

} // namespace aiverse::lib::systems::bridgeDetail
