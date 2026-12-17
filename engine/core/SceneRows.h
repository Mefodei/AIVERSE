// Presentation-only ECS storage outside the saved simulation World.
#pragma once
#include "engine/core/ECS.h"
#include <initializer_list>
#include "engine/core/HashPrimitives.h"
#include <algorithm>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <vector>
#include <type_traits>
#include <utility>

namespace aiverse::view {
// A source identity lives on the same presentation entity as its data.
// Bucket heads are only handles into that World. Hash chains compare all
// 64 bits, including simultaneous generations and anonymous preview IDs.
// Scanning the linked order survives dense swap removal. Small ordered
// snapshots (parents, rollback and scene slots) retain native key order.
// SIMD: exempt — dependent handle traversal and sparse structural changes.
// Host identity and lifetime control belongs to render.scene_history.
// See the exemption at engine/view/SceneHistory.h and docs/agents/ecs.md.
template<class Key>
class SceneSourceIndex {
    struct Source {
        std::pair<Key, Entity> identity;
        Entity collision, previous, next;
    };
    std::vector<Entity> heads_;
    Entity first_, last_;

    size_t bucket(Key key) const {
        if constexpr (std::is_integral_v<Key>) return splitMix64(key) % heads_.size();
        else return splitMix64(key.first ^ splitMix64(key.second)) % heads_.size();
    }
    const Source& source(Entity e) const { return *rows.tryGetConst<Source>(e); }
    Source& source(Entity e) { return rows.get<Source>(e); }

public:
    World rows;

    // Exchange the linked order and bucket heads with their backing World.
    // Reacquire iterators after the swap: each cursor stores its owner.
    friend void swap(SceneSourceIndex& a, SceneSourceIndex& b) noexcept {
        static_assert(std::is_nothrow_swappable_v<World> &&
                      std::is_nothrow_swappable_v<Entity> &&
                      std::is_nothrow_swappable_v<decltype(heads_)>);
        using std::swap;
        swap(a.rows, b.rows);
        swap(a.heads_, b.heads_);
        swap(a.first_, b.first_);
        swap(a.last_, b.last_);
    }

    struct iterator {
        const SceneSourceIndex* owner;
        Entity handle;
        using value_type = std::pair<Key, Entity>;
        using reference = const value_type&;
        using pointer = const value_type*;
        using iterator_category = std::forward_iterator_tag;
        using difference_type = std::ptrdiff_t;

        reference operator*() const { return owner->source(handle).identity; }
        pointer operator->() const { return &**this; }
        iterator& operator++() { handle = owner->source(handle).next; return *this; }
        iterator operator++(int) { auto copy = *this; ++*this; return copy; }
        bool operator==(const iterator&) const = default;
    };
    using const_iterator = iterator;
    iterator begin() const { return {this, empty() ? Entity{} : first_}; }
    iterator end() const { return {this, {}}; }
    size_t size() const { return rows.countExisting<Source>(); }
    bool empty() const { return size() == 0; }

    iterator find(Key key) const {
        if (!heads_.empty())
            for (Entity e = heads_[bucket(key)]; e.valid(); e = source(e).collision)
                if (source(e).identity.first == key) return {this, e};
        return end();
    }
    void reserve(size_t n) {
        if (n <= heads_.size()) return;
        heads_.assign(std::max({n, size_t(8), heads_.size() * 2}), Entity{});
        rows.eachExisting<Source>([&](Entity e, Source& link) {
            Entity& head = heads_[bucket(link.identity.first)];
            link.collision = head;
            head = e;
        });
    }

    std::pair<iterator, bool> acquire(Key key, bool ordered = false) {
        auto it = find(key);
        if (it != end()) return {it, false};
        if (empty()) first_ = last_ = {};
        reserve(size() + 1);
        auto& head = heads_[bucket(key)];
        Entity previous = last_;
        if (ordered && first_.valid()) {
            if (source(first_).identity.first > key) previous = {};
            else while (source(previous).identity.first > key) previous = source(previous).previous;
        }
        const Entity next = previous.valid() ? source(previous).next : first_;
        const Entity e = rows.create();
        try {
            rows.add<Source>(e, Source{{key, e}, head, previous, next});
        } catch (...) {
            rows.destroy(e);
            throw;
        }
        head = e;
        (previous.valid() ? source(previous).next : first_) = e;
        (next.valid() ? source(next).previous : last_) = e;
        return {{this, e}, true};
    }

    iterator erase(iterator it) {
        const Entity e = it.handle;
        const Source link = source(e);
        Entity* cursor = &heads_[bucket(link.identity.first)];
        while (*cursor != e) cursor = &source(*cursor).collision;
        *cursor = link.collision;
        (link.previous.valid() ? source(link.previous).next : first_) = link.next;
        (link.next.valid() ? source(link.next).previous : last_) = link.previous;
        rows.destroy(e);
        return {this, link.next};
    }
    void clear() {
        heads_.clear();
        first_ = last_ = {};
        rows.clear();
    }
};

using SceneSources = SceneSourceIndex<uint64_t>;

// A column borrowed by key is valid until the next structural change.
// Move-only provider slots stay pinned. Their table is never copied.
template<class T, bool Ordered = false, class Key = uint64_t>
class SceneRows {
    SceneSourceIndex<Key> ids_;
    static constexpr bool pinned = !std::is_copy_constructible_v<T>;
    using Storage = std::conditional_t<pinned, std::shared_ptr<T>, T>;
    static auto& value(auto& storage) {
        if constexpr (pinned) return *storage;
        else return storage;
    }
    T& row(Entity e) { return value(ids_.rows.template get<Storage>(e)); }
    const T& row(Entity e) const { return value(*ids_.rows.template tryGetConst<Storage>(e)); }

    // The existing script bridge reads and erases by source iterator. Resolve
    // the component on dereference, including after dense swap removal.
    template<class Owner> struct Cursor {
        Owner* owner;
        typename SceneSourceIndex<Key>::const_iterator pos;
        struct Reference {
            Key first;
            std::conditional_t<std::is_const_v<Owner>, const T, T>& second;
            const Reference* operator->() const { return this; }
        };
        Entity entity() const { return pos->second; }
        Reference operator*() const { return {pos->first, owner->row(pos->second)}; }
        Reference operator->() const { return **this; }
        Cursor& operator++() { ++pos; return *this; }
        bool operator==(const Cursor&) const = default;
    };

public:
    using iterator = Cursor<SceneRows>;
    using const_iterator = Cursor<const SceneRows>;

    SceneRows() = default;
    SceneRows(const SceneRows&) requires (!pinned) = default;
    SceneRows& operator=(const SceneRows&) requires (!pinned) = default;
    SceneRows(SceneRows&&) = default;
    SceneRows& operator=(SceneRows&&) = default;

    friend void swap(SceneRows& a, SceneRows& b) noexcept {
        static_assert(std::is_nothrow_swappable_v<decltype(ids_)>);
        using std::swap;
        swap(a.ids_, b.ids_);
    }
    SceneRows(std::initializer_list<std::pair<Key, T>> init) {
        for (const auto& [key, value] : init) emplace(key, value);
    }
    // Accept existing ordered native frame and rollback inputs.
    template<class Range> requires (!pinned && requires(const Range& r) {
        r.begin()->first; r.begin()->second;
    })
    SceneRows(const Range& input) {
        for (const auto& [key, value] : input) emplace(key, value);
    }

    size_t size() const { return ids_.size(); }
    bool empty() const { return ids_.empty(); }
    size_t count(Key key) const { return ids_.find(key) != ids_.end(); }
    void reserve(size_t n) { ids_.reserve(n); }
    void clear() { ids_.clear(); }

    iterator begin() { return {this, ids_.begin()}; }
    iterator end() { return {this, ids_.end()}; }
    iterator find(Key key) { return {this, ids_.find(key)}; }
    const_iterator begin() const { return {this, ids_.begin()}; }
    const_iterator end() const { return {this, ids_.end()}; }
    const_iterator find(Key key) const { return {this, ids_.find(key)}; }
    const T& at(Key key) const {
        auto* entry = get(key);
        if (!entry) throw std::out_of_range("unknown view source");
        return *entry;
    }
    T& at(Key key) { return const_cast<T&>(std::as_const(*this).at(key)); }
    const T* get(Key key) const {
        auto it = ids_.find(key);
        return it == ids_.end() ? nullptr : &row(it->second);
    }
    T* get(Key key) {
        auto it = ids_.find(key);
        return it == ids_.end() ? nullptr : &row(it->second);
    }

    template<class... Args>
    std::pair<iterator, bool> emplace(Key key, Args&&... args) {
        auto [it, fresh] = ids_.acquire(key, Ordered);
        if (fresh) {
            try {
                if constexpr (pinned)
                    ids_.rows.template add<Storage>(it->second, std::make_shared<T>(std::forward<Args>(args)...));
                else
                    ids_.rows.template add<T>(it->second, std::forward<Args>(args)...);
            } catch (...) {
                ids_.erase(it);
                throw;
            }
        }
        return {{this, it}, fresh};
    }
    T& operator[](Key key) { return emplace(key).first->second; }
    iterator erase(iterator it) {
        return {this, ids_.erase(it.pos)};
    }
    size_t erase(Key key) {
        auto it = find(key);
        if (it == end()) return 0;
        erase(it);
        return 1;
    }
    template<class Fn> void each(Fn fn) {
        ids_.rows.template eachExisting<Storage>([&](Entity, Storage& data) { fn(value(data)); });
    }
};

template<class T> using OrderedSceneRows = SceneRows<T, true>;
template<class T, class Slot> using SceneSlotRows = SceneRows<T, true, std::pair<uint64_t, Slot>>;
} // namespace aiverse::view
