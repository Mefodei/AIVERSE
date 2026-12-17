// Runtime identity for named map areas and inline trigger rectangles.
// TriggerSet is immutable input. Callers use the World for live shape queries.
#pragma once
#include "Triggers.h"
#include "../core/ECS.h"
#include <stdexcept>

namespace aiverse::game {

struct MapZone {
    uint32_t slot = 0;
    std::string name;
    TrigArea bounds;
};

struct MapZoneIndex { std::vector<Entity> bySlot; };

inline const MapZone& mapZone(const World& world, size_t slot) {
    const auto* index = world.resourceConst<MapZoneIndex>();
    if (!index || slot >= index->bySlot.size()) throw std::out_of_range("map zone slot");
    const auto* zone = world.tryGetConst<MapZone>(index->bySlot[slot]);
    if (!zone || zone->slot != slot) throw std::logic_error("missing map zone entity");
    return *zone;
}

// Also used after restoring a pre-E5 allocator, which can reuse setup indices.
inline void createMapZones(World& world, const TriggerSet& input) {
    if (input.areas.empty()) return;
    auto& slots = world.setResource<MapZoneIndex>().bySlot;
    slots.reserve(input.areas.size());
    for (size_t i = 0; i < input.areas.size(); ++i) {
        const Entity entity = world.create();
        world.add<MapZone>(entity) = {uint32_t(i), input.areaNames.at(i), input.areas[i]};
        slots.push_back(entity);
    }
}

} // namespace aiverse::game
