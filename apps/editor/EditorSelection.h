#pragma once
#include "core/MapDoc.h"

namespace aiverse::editor {

// What the Inspector shows. Hierarchy/Project/Scene set it.
struct Selection {
    enum Kind { None, Entity, Player, Area, Region, Wave, Trigger, Type, Resource, Tech, Faction, MapProps, GameProps,
                Live,       // an object of the world tree that is not a map entity being edited (ref): created by the game, or play mode
                MapBlock,   // a block of the map document's extra JSON (key = path: "lights[2]", "gridFields")
                Road,       // map road (document stamp and ref)
                ActorObject,  // FPS document collider/spawn, stable source key in ref
                ActorActor,   // FPS runtime actor ECS identity, slot index for editor UI
                ActorRuntimeObject, // FPS projectile, loot or vehicle ECS entity; stable kind/id key in ref
                Body } kind = None;   // planet map body (document stamp and ref)
    int index = -1;          // entity / player (0-based) / wave / trigger / road / body
    std::string key;         // area name, region letter, rule id, map block path
    uint64_t ref = 0;        // Live: worldRef (packed + 1) of an entity of the world tree (Editor::world())
    uint64_t documentStamp = 0;
    bool mapObject() const { return kind == Road || kind == Body; }
    bool operator==(const Selection& o) const {
        if (kind != o.kind) return false;
        if (mapObject() && ref) return ref == o.ref && documentStamp == o.documentStamp;
        return index == o.index && key == o.key && ref == o.ref;
    }
};

// A row number is a hint for drawing. A different map or a recycled ECS
// slot must never inherit an old selection, even at the same row number.
inline Selection selectMapObject(const MapData& map, Selection::Kind kind, size_t index) {
    auto bind = [&](const auto& rows) -> Selection {
        if (index >= rows.size()) return {};
        return {kind, int(index), {}, rows.entityAt(index).packed() + 1, map.objectStamp()};
    };
    if (kind == Selection::Road) return bind(map.roads);
    if (kind == Selection::Body) return bind(map.bodies);
    return {};
}

inline int resolveMapObject(const MapData& map, const Selection& selection) {
    if (!selection.mapObject() || !selection.ref || selection.documentStamp != map.objectStamp()) return -1;
    const auto id = Entity::fromPacked(selection.ref - 1);
    auto lookup = [&](const auto& rows) {
        const auto i = size_t(selection.index);
        return i < rows.size() && rows.entityAt(i) == id ? selection.index : rows.indexOf(id);
    };
    return selection.kind == Selection::Road ? lookup(map.roads) : lookup(map.bodies);
}

} // namespace aiverse::editor
