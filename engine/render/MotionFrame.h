#pragma once
#include "../core/ECS.h"
#include <cstdint>
#include <map>
#include <stdexcept>
#include <utility>

namespace aiverse::render::detail {

// One immutable snapshot after submission. A source may contribute several
// nodes and primitives. Their full keys, including the source generation,
// index detached components, never simulation slots. Local entities neither
// escape nor recycle within the frame. Only borrow poses after collection.
// SIMD: exempt — sparse identity and component lifetime management.
// GPU-TWIN: exempt — CPU bookkeeping for the existing GPU motion passes.
template<class Key, class Pose>
class MotionFrame {
public:
    const Pose* find(const Key& key) const {
        auto it = ids_.find(key);
        return it == ids_.end() ? nullptr : poses_.tryGet(it->second.index);
    }

    // Rigid primitives share their first transform. AO rejects duplicates.
    bool insert(const Key& key, Pose&& pose) {
        return record(key, std::move(pose), false);
    }

    // The last sample wins when a palette is submitted more than once.
    void replace(const Key& key, Pose&& pose) {
        record(key, std::move(pose), true);
    }

    void clear() {
        ids_.clear();
        poses_.clear();
    }

private:
    bool record(const Key& key, Pose&& pose, bool overwrite) {
        auto [it, fresh] = ids_.try_emplace(key);
        if (!fresh) {
            if (overwrite) poses_.get(it->second.index) = std::move(pose);
            return false;
        }
        try {
            if (poses_.size() == UINT32_MAX) throw std::length_error("Motion frame exhausted");
            it->second = Entity{static_cast<uint32_t>(poses_.size()), 0};
            poses_.emplace(it->second, std::move(pose));
        } catch (...) {
            ids_.erase(it);
            throw;
        }
        return true;
    }

    std::map<Key, Entity> ids_;
    Pool<Pose> poses_;
};

} // namespace aiverse::render::detail
