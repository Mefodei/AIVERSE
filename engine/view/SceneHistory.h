#pragma once
// GPU-TWIN: exempt — render.scene_history includes the shared SceneRows
// source join. Sparse host identity and lifetime management only.
#include "engine/core/SceneRows.h"
#include <initializer_list>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

namespace aiverse::view {
// One presentation entity per occurrence, including anonymous sources.
// Frame handles are local to this owner. Copying a snapshot preserves its
// handles. Clearing a frame retires every handle before reusing dense slots.
// Append only: render order, index-based overlays and first/last joins agree.
// Never enable paging or expose structural mutation through the borrowed range.
template<class T>
class SceneComponents {
public:
    SceneComponents() = default;
    SceneComponents(const SceneComponents&) = default;
    SceneComponents& operator=(const SceneComponents& other) {
        if (this != &other) *this = SceneComponents(other);
        return *this;
    }
    SceneComponents(SceneComponents&& other) noexcept
        : rows_(std::move(other.rows_)), generation_(other.generation_) { other.clear(); }
    SceneComponents& operator=(SceneComponents&& other) noexcept {
        if (this != &other) {
            rows_ = std::move(other.rows_);
            generation_ = other.generation_;
            other.clear();
        }
        return *this;
    }
    SceneComponents& operator=(std::initializer_list<T> items) {
        clear();
        for (const auto& item : items) push_back(item);
        return *this;
    }

    void clear() noexcept {
        rows_.clear();
        ++generation_;
    }
    void push_back(const T& value) { append(value); }
    void push_back(T&& value) { append(std::move(value)); }

    size_t size() const { return rows_.size(); }
    bool empty() const { return size() == 0; }
    Entity entityAt(size_t i) const { return rows_.entityAt(i); }
    const T* find(Entity local) const {
        return rows_.hasEntity(local) ? rows_.tryGet(local.index) : nullptr;
    }
    T& operator[](size_t i) { return rows_.dataAt(i); }
    const T& operator[](size_t i) const { return rows_.dataAt(i); }
    T& front() { return rows_.dataAt(0); }
    const T& front() const { return rows_.dataAt(0); }
    auto begin() { return components().begin(); }
    auto end() { return components().end(); }
    auto begin() const { return values().begin(); }
    auto end() const { return values().end(); }

    // Compatibility for read-only native FX, events and splat consumers.
    const std::vector<T>& values() const & { return *rows_.contiguousData(); }
    operator const std::vector<T>&() const & { return values(); }

private:
    template<class U> void append(U&& value) {
        if (size() == UINT32_MAX) throw std::length_error("Presentation frame exhausted");
        rows_.appendSequential(Entity{uint32_t(size()), generation_}, std::forward<U>(value));
    }
    std::span<T> components() {
        return empty() ? std::span<T>{} : std::span<T>{&front(), size()};
    }
    Pool<T> rows_;
    uint32_t generation_ = 1;
};

template<class T> struct SceneSample {
    uint32_t tick = 0, seen = 0;
    T prev{}, cur{};
};

// Reacquire on every call. Pool growth and removal can move existing rows.
// SIMD: exempt — an individual sparse handle lookup with a generation check.
// GPU-TWIN: exempt — sequential presentation history and entity lifetime control.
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
// GPU-TWIN: exempt — infrequent host-side eviction, no simulation work.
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
