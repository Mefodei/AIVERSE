// Presentation-only ECS storage. Handles belong to the simulation. These pools
// never allocate entities and are deliberately outside the saved World.
#pragma once
#include "engine/core/ECS.h"

namespace aiverse::view {
template<class T> struct SceneSample {
    uint32_t tick = 0, seen = 0;
    T prev{}, cur{};
};

// Reacquire on every call. Pool growth and removal can move existing rows.
// SIMD: exempt — an individual sparse handle lookup with a generation check.
// No GPU twin (control code, out of the twin rule): sequential presentation history and entity lifetime control.
template<class T>
const SceneSample<T>& sampleScene(Pool<SceneSample<T>>& rows, Entity e, const T& now,
                                  uint32_t tick, uint32_t frame, bool snap = false) {
    if (!rows.hasEntity(e)) {
        rows.remove(e.index); // discard a previous generation before installing the dense handle
        return rows.emplace(e, SceneSample<T>{tick, frame, now, now});
    }
    auto& row = rows.get(e.index);
    if (row.tick != tick) {
        row.prev = snap ? now : row.cur;
        row.cur = now;
        row.tick = tick;
    }
    row.seen = frame;
    return row;
}

// SIMD: exempt — swap removal changes the dense rows during traversal.
// No GPU twin (control code, out of the twin rule): infrequent host-side eviction, no simulation work.
template<class T>
void pruneScene(Pool<SceneSample<T>>& rows, uint32_t frame) {
    for (size_t i = rows.size(); i-- > 0;)
        if (frame - rows.dataAt(i).seen > 256) rows.remove(rows.entityAt(i).index);
}

template<class... Rows>
void beginSceneHistory(uint64_t revision, uint64_t& previous, uint32_t& frame, Rows&... rows) {
    if (revision != previous) {
        (rows.clear(), ...);
        previous = revision;
    }
    if (++frame % 256 == 0) (pruneScene(rows, frame), ...);
}
} // namespace aiverse::view
