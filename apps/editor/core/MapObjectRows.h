#pragma once
#include "engine/core/ECS.h"
#include <algorithm>
#include <atomic>
#include <initializer_list>
#include <iterator>
#include <utility>

// Authoring-only ECS. Row order is part of the map format. Dense storage order
// is not, and changes on removal. No local handle is written to JSON or history.
namespace aiverse::editor {

template<class Body> class MapObjectStorage;

template<class T>
class MapObjectRows {
    template<class> friend class MapObjectStorage;
    World& world_;
    std::vector<Entity> order_;
    explicit MapObjectRows(World& w) : world_(w) {}
    MapObjectRows(const MapObjectRows&) = delete;
    MapObjectRows& operator=(const MapObjectRows&) = delete;

    template<class Rows> struct Cursor {
        using iterator_category = std::forward_iterator_tag;
        using value_type = T;
        using difference_type = std::ptrdiff_t;
        using reference = std::conditional_t<std::is_const_v<Rows>, const T&, T&>;
        using pointer = std::remove_reference_t<reference>*;
        Rows* rows = nullptr;
        size_t index = 0;
        decltype(auto) operator*() const { return (*rows)[index]; }
        Cursor& operator++() { ++index; return *this; }
        Cursor operator++(int) { auto previous = *this; ++*this; return previous; }
        bool operator==(const Cursor&) const = default;
    };

public:
    MapObjectRows& operator=(std::initializer_list<T> items) {
        clear();
        for (const auto& item : items) push_back(item);
        return *this;
    }
    bool operator==(const std::vector<T>& values) const {
        return size() == values.size() && std::equal(begin(), end(), values.begin());
    }
    size_t size() const { return order_.size(); }
    bool empty() const { return order_.empty(); }
    Entity entityAt(size_t i) const { return order_.at(i); }
    int indexOf(Entity e) const {
        if (!world_.alive(e) || !world_.has<T>(e)) return -1;
        const auto it = std::find(order_.begin(), order_.end(), e);
        return it == order_.end() ? -1 : int(it - order_.begin());
    }
    T& operator[](size_t i) { return world_.get<T>(order_[i]); }
    const T& operator[](size_t i) const { return *world_.tryGetConst<T>(order_[i]); }
    T& at(size_t i) { return world_.get<T>(order_.at(i)); }
    const T& at(size_t i) const { return *world_.tryGetConst<T>(order_.at(i)); }
    T& front() { return (*this)[0]; }
    const T& front() const { return (*this)[0]; }
    T& back() { return (*this)[size() - 1]; }
    const T& back() const { return (*this)[size() - 1]; }
    auto begin() { return Cursor<MapObjectRows>{this, 0}; }
    auto end() { return Cursor<MapObjectRows>{this, size()}; }
    auto begin() const { return Cursor<const MapObjectRows>{this, 0}; }
    auto end() const { return Cursor<const MapObjectRows>{this, size()}; }

    template<class... Args> T& emplace_back(Args&&... args) {
        const auto id = world_.create();
        try {
            auto& row = world_.add<T>(id, T{std::forward<Args>(args)...});
            order_.push_back(id);
            return row;
        } catch (...) {
            world_.destroy(id);
            throw;
        }
    }
    void push_back(T row) { emplace_back(std::move(row)); }
    void eraseAt(size_t i) {
        world_.destroy(order_.at(i));
        order_.erase(order_.begin() + std::ptrdiff_t(i));
    }
    template<class Predicate> bool eraseIf(Predicate remove) {
        return std::erase_if(order_, [&](Entity id) {
            if (!remove(world_.get<T>(id))) return false;
            world_.destroy(id);
            return true;
        }) != 0;
    }
    void clear() {
        for (auto id : order_) world_.destroy(id);
        order_.clear();
    }
    void swap(MapObjectRows& other) {
        if (&other == this) return;
        std::vector<T> buffer;
        buffer.reserve(size());
        for (auto& row : *this) buffer.emplace_back(std::move(row));
        clear();
        for (auto& row : other) push_back(std::move(row));
        other.clear();
        for (auto& row : buffer) other.push_back(std::move(row));
    }
};

// The owner rebinds both row views on every snapshot operation. A new
// in-memory document stamp prevents handles crossing load/undo boundaries.
template<class Body>
class MapObjectStorage {
    World objects_;
    static uint64_t freshStamp() {
        static std::atomic<uint64_t> next{1};
        return next.fetch_add(1, std::memory_order_relaxed);
    }
    uint64_t stamp_ = freshStamp();
public:
    MapObjectRows<std::pair<int, int>> roads{objects_};
    MapObjectRows<Body> bodies{objects_};

    MapObjectStorage() = default;
    MapObjectStorage(const MapObjectStorage& src) : objects_(src.objects_) {
        roads.order_ = src.roads.order_;
        bodies.order_ = src.bodies.order_;
    }
    MapObjectStorage(MapObjectStorage&& src) noexcept : objects_(std::move(src.objects_)) {
        roads.order_ = std::move(src.roads.order_);
        bodies.order_ = std::move(src.bodies.order_);
        src.stamp_ = freshStamp();
    }
    MapObjectStorage& operator=(const MapObjectStorage& src) {
        if (this != &src) *this = MapObjectStorage(src);
        return *this;
    }
    MapObjectStorage& operator=(MapObjectStorage&& src) noexcept {
        if (this != &src) {
            objects_ = std::move(src.objects_);
            roads.order_ = std::move(src.roads.order_);
            bodies.order_ = std::move(src.bodies.order_);
            stamp_ = freshStamp();
            src.stamp_ = freshStamp();
        }
        return *this;
    }
    uint64_t objectStamp() const { return stamp_; }
    void removeRoadEndpoint(int index) {
        roads.eraseIf([&](auto& road) {
            auto& [a, b] = road;
            if (a == index || b == index) return true;
            if (a > index) --a;
            if (b > index) --b;
            return false;
        });
    }
};

} // namespace aiverse::editor
