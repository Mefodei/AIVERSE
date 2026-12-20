#pragma once
#include "engine/core/ECS.h"
#include "engine/net/replica/Replica.h"
#include "engine/sim/Command.h"
#include <algorithm>
#include <map>

namespace aiverse::net::replica {

// GPU-TWIN: exempt — session-local identity, authorization and message I/O.
// The World owns simulation state. Recreate bindings after restoring a World.
// Only one bridge manages each object. Host calls unbind before destroying an
// entity, or prune before broadcasting after an ECS structural flush.
class EcsReplica {
    struct Binding { ObjectId id; uint64_t birth; };
    Server& server_;
    const World& world_;
    uint16_t channel_;
    std::map<uint64_t, Binding> bindings_;
    std::map<ObjectId, uint64_t> entities_;

public:
    EcsReplica(Server& server, const World& world, uint16_t privateChannel)
        : server_(server), world_(world), channel_(privateChannel) {}
    EcsReplica(const EcsReplica&) = delete;
    EcsReplica& operator=(const EcsReplica&) = delete;

    uint32_t serverTick() const { return server_.serverTick(); }
    ObjectId object(Entity e) const {
        auto it = bindings_.find(e.packed());
        if (!world_.alive(e) || it == bindings_.end()) return kNoObject;
        auto [id, birth] = it->second;
        return server_.incarnation(id) == birth ? id : kNoObject;
    }
    bool attach(Entity e, ObjectId id) {
        uint64_t birth = server_.incarnation(id);
        if (!birth || !world_.alive(e) || bindings_.contains(e.packed()) || entities_.contains(id)) return false;
        bindings_.emplace(e.packed(), Binding{id, birth});
        entities_.emplace(id, e.packed());
        return true;
    }
    ObjectId bind(Entity e, ClassId cls) {
        if (!world_.alive(e) || bindings_.contains(e.packed())) return kNoObject;
        auto id = server_.create(cls);
        if (attach(e, id)) return id;
        if (id) server_.destroy(id);
        return kNoObject;
    }
    bool unbind(Entity e) {
        auto it = bindings_.find(e.packed());
        if (it == bindings_.end()) return false;
        auto [id, birth] = it->second;
        bindings_.erase(it);
        entities_.erase(id);
        if (server_.incarnation(id) == birth) server_.destroy(id);
        return true;
    }
    void prune() {
        for (auto it = bindings_.begin(); it != bindings_.end();) {
            Entity e = Entity::fromPacked((it++)->first);
            if (!object(e)) unbind(e);
        }
    }
    bool setInterest(Entity e, float radius, float priority, int positionField) {
        const auto id = object(e);
        return id && server_.setInterest(id,radius,priority,positionField);
    }
    bool setOwner(Entity e, uint8_t slot) {
        auto id = object(e);
        if (!id) return false;
        if (slot) {
            auto slots = server_.clients();
            if (std::find(slots.begin(), slots.end(), slot) == slots.end()) return false;
        }
        server_.setOwner(id, slot);
        return true;
    }
    uint64_t lease(Entity e) const { return server_.ownerLease(object(e)); }
    bool accepts(Entity e, uint8_t slot, uint64_t token) const {
        auto id = object(e);
        return slot && token && server_.ownerOf(id) == slot && server_.ownerLease(id) == token;
    }
    bool publish(Entity e, std::span<const FieldUpdate> fields) {
        auto id = object(e);
        if (!id) return false;
        server_.setFields(id, fields);
        return true;
    }
    bool publishOwner(Entity e, const Bytes& payload) {
        return server_.sendOwner(object(e), channel_, payload);
    }
};

struct OwnerState {
    uint64_t lease = 0;
    Bytes payload;
};

// Reserved reliable channel only. Clear on disconnect before reusing a cache.
// An ordered revoke leaves a tombstone so delayed old grants stay invalid.
class EcsReplicaCache {
    struct Entry { OwnerState state; bool revoked = false; };
    std::map<ObjectId, Entry> entries_;
public:
    const OwnerState* get(ObjectId id) const {
        auto it = entries_.find(id);
        return it == entries_.end() || it->second.revoked ? nullptr : &it->second.state;
    }
    void clear() { entries_.clear(); }
    bool receive(const Bytes& message) {
        ByteReader r(message.data(), message.size());
        ObjectId id = r.u32();
        uint64_t lease = r.u64();
        uint8_t grant = r.u8();
        if (!r.ok() || !id || !lease || grant > 1) return false;
        Bytes data;
        if (grant) {
            uint32_t n = r.u32();
            if (!r.ok() || n > 4096) return false;
            data.resize(n);
            for (auto& b : data) b = r.u8();
        }
        if (!r.ok() || !r.atEnd()) return false;
        auto& entry = entries_[id];
        if (lease < entry.state.lease || (lease == entry.state.lease && entry.revoked)) return false;
        entry = {{lease, std::move(data)}, !grant};
        return true;
    }
};

} // namespace aiverse::net::replica
