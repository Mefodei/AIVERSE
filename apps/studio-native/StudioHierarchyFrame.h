#pragma once
#include "apps/studio-native/StudioSceneDocument.h"
#include <string>
#include <vector>

namespace aiverse::studio {
// Read-only projected ECS rows. The render thread never owns or reads the preview world.
struct StudioHierarchyFrame {
    struct Item {
        std::string id,type;
        int owner=0;
        float x=0,z=0;
        bool operator==(const Item&) const = default;
    };
    StudioSceneDocument document;
    std::vector<Item> items;
    bool operator==(const StudioHierarchyFrame&) const = default;
};
}
