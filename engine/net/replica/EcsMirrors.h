#pragma once
#include "engine/net/replica/EcsEntities.h"

namespace aiverse::net::replica {

// GPU-TWIN: exempt — session lifetime, field validation and message I/O.
// No simulation runs here. Only the local application supplies component bindings.
class EcsMirrors {
    friend class WorldReplica;
    struct Record {
        EcsFields policy;
        Entity entity = kNullEntity;
        std::string shared;
        Bytes personal;
        uint64_t lease = 0;
        bool usesOwner = false;
        uint64_t incarnation = 0;
        std::string member{}, plant{}, commit{};
    };
    World world_;
    std::map<ObjectId, Record> records_;

    bool update(Record& r, const std::string& shared, const OwnerState* grant) {
        if (!r.usesOwner) grant = nullptr;
        const uint64_t lease = grant ? grant->lease : 0;
        if (r.entity != kNullEntity && lease == r.lease && r.shared == shared &&
            (!grant || grant->payload == r.personal)) return true;

        // A new grant must never inherit any previous owner's components.
        if (lease != r.lease && r.entity != kNullEntity) {
            world_.destroy(r.entity);
            r.member.clear(); r.plant.clear(); r.commit.clear();
            r.entity = kNullEntity;
        }
        const bool initial = r.entity == kNullEntity;
        if (initial) r.entity = world_.create();
        try {
            const Json common = shared.empty() ? Json::object() : Json::parse(shared);
            const Json personal = grant && grant->payload.size() > 1 ?
                Json::parse(std::string(grant->payload.begin()+1, grant->payload.end())) : Json::object();
            for (const auto& [key,field] : r.policy.entries_) {
                if (field.binding.empty() || field.read == "server" || (field.read == "owner" && !grant)) continue;
                Json value = (field.read == "public" ? common : personal)[key];
                if (!EcsFields::normalize(field,value)) return false;
                if (!initial && EcsFields::sample(world_,r.entity,field.binding) == value) continue;
                if (!EcsFields::apply(world_,r.entity,field,value,initial)) return false;
            }
        } catch (const JsonError&) { return false; }
        r.shared = shared;
        r.personal = grant ? grant->payload : Bytes{};
        r.lease = lease;
        return true;
    }

public:
    const World& world() const { return world_; }
    Entity entity(ObjectId id) const {
        auto it = records_.find(id);
        return it == records_.end() ? kNullEntity : it->second.entity;
    }
    Entity track(ObjectId id, uint64_t incarnation, EcsFields policy, const std::string& shared, const OwnerState* grant) {
        bool visible = false, owner = false;
        for (const auto& [key,field] : policy.entries_) if (!field.binding.empty()) {
            visible |= field.read == "public";
            owner |= field.read == "owner";
        }
        if (!id || !incarnation || (!visible && !owner)) return kNullEntity;
        auto [it,inserted] = records_.emplace(id,Record{std::move(policy),kNullEntity,{},{},0,owner,incarnation});
        if (!inserted) return kNullEntity;
        if (!update(it->second,shared,grant)) { untrack(id); return kNullEntity; }
        return it->second.entity;
    }
    Entity trackWorld(ObjectId id, uint64_t incarnation) {
        if (!id || !incarnation || records_.contains(id)) return kNullEntity;
        auto& r=records_[id];
        r.incarnation=incarnation;
        r.entity=world_.create();
        return r.entity;
    }
    void untrack(ObjectId id) {
        auto it = records_.find(id);
        if (it == records_.end()) return;
        if (it->second.entity != kNullEntity) world_.destroy(it->second.entity);
        records_.erase(it);
    }
    void clear() {
        while (!records_.empty()) untrack(records_.begin()->first);
    }
    // A missing projection or failed validation retires the whole record, so
    // the caller never observes a partially applied update.
    template<class ReadShared, class ReadOwner>
    void sync(ReadShared shared, ReadOwner owner) {
        for (auto it = records_.begin(); it != records_.end();) {
            auto& [id,r] = *it++;
            const auto* data = shared(id,r.incarnation);
            if (!data || !update(r,*data,r.usesOwner ? owner(id) : nullptr)) untrack(id);
        }
    }
};

} // namespace aiverse::net::replica
