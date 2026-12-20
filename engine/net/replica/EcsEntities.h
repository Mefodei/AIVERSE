#pragma once
#include "engine/net/replica/EcsFields.h"
#include "engine/net/replica/EcsReplica.h"

namespace aiverse::net::replica {

// GPU-TWIN: exempt — network object lifecycle and reliable message routing.
// The caller owns the World and its entities. Retiring a network binding
// never destroys the gameplay entity or its native transform.
class EcsEntities {
    struct Record {
        Entity entity;
        std::string name, ownerId, personal;
        uint64_t publishedLease = 0;
        bool initial = true;
        uint64_t predictionLease = 0;
        uint32_t ack = 0;
    };
    World& world_;
    EcsReplica& bridge_;
    ClassId cls_;
    std::map<ObjectId, Record> records_;
    std::map<std::string, ObjectId> names_;
public:
    enum { Name, Fields, Shape, Position, Orientation, Scale, Playback, Fracture, Plant, Deformation };
    static constexpr int deformationChunks=16;
    static constexpr int deformationCommit=Deformation+deformationChunks;
    enum class Visual { Hidden, Box, Sphere, Prefab };
    static ClassId define(Schema& schema) {
        ClassDef def{"entity.v4", {
            {"name",FieldKind::String},{"fields",FieldKind::String,0,0,0.01,0,false,false,true},
            {"visual",FieldKind::Int,0,3},
            {"position",FieldKind::Vec3,-1024,1024,0.005,0,false,true},
            {"orientation",FieldKind::Quat,0,0,0,11,false,true},
            {"scale",FieldKind::Vec3,0,100,0.01,0,false,true},
            {"playback",FieldKind::Bytes},{"fracture",FieldKind::Bytes},{"plant",FieldKind::Bytes}
        }, 1,0,true,-1};
        for (int i=0;i<deformationChunks;++i)
            def.fields.push_back({"deformation"+std::to_string(i),FieldKind::Bytes,0,0,0.01,0,false,false,true});
        def.fields.push_back({"deformationCommit",FieldKind::Bytes});
        return schema.add(std::move(def));
    }
    EcsEntities(World& world, EcsReplica& bridge, ClassId cls) : world_(world), bridge_(bridge), cls_(cls) {}
    Entity entity(ObjectId id) const {
        auto it = records_.find(id);
        return it != records_.end() && bridge_.object(it->second.entity) == id ? it->second.entity : kNullEntity;
    }
    ObjectId find(const std::string& name) const {
        auto it = names_.find(name);
        return it == names_.end() || entity(it->second) == kNullEntity ? kNoObject : it->second;
    }
    ObjectId bind(Entity e, const std::string& name, EcsFields policy, const std::string& ownerId = {}) {
        if (!world_.alive(e) || name.empty() || name.size() > 64 || names_.contains(name) ||
            world_.has<EcsFields>(e) || policy.empty() || !policy.sync(world_,e)) return kNoObject;
        auto id = bridge_.bind(e,cls_);
        if (!id) return kNoObject;
        if ((policy.radius_ != 0 || policy.priority_ != 1) &&
            !bridge_.setInterest(e,policy.radius_,policy.priority_,Position)) {
            bridge_.unbind(e);
            return kNoObject;
        }
        policy.playback_.clip.tick=bridge_.serverTick();
        world_.add<EcsFields>(e) = std::move(policy);
        records_.emplace(id,Record{e,name,ownerId,{}});
        names_.emplace(name,id);
        FieldUpdate field{Name,{}};
        field.value.s = name;
        bridge_.publish(e,{&field,1});
        return id;
    }
    bool unbind(ObjectId id) {
        auto it = records_.find(id);
        if (it == records_.end()) return false;
        Entity e = it->second.entity;
        bridge_.unbind(e);
        if (world_.alive(e) && world_.has<EcsFields>(e)) world_.remove<EcsFields>(e);
        names_.erase(it->second.name);
        records_.erase(it);
        return true;
    }
    bool play(ObjectId id, const std::string& clip, float speed=1, bool loop=true, float fade=0.15f) {
        auto e=entity(id);
        auto* f=world_.tryGet<EcsFields>(e);
        if (!f || f->visual_!="prefab") return false;
        ReplicaPlayback next{f->playback_.prefab,{clip,bridge_.serverTick(),speed,loop},f->playback_.clip,fade};
        if (!next.valid()) return false;
        f->playback_=std::move(next);
        f->dirty_=true;
        return true;
    }
    // Range affects the whole replica, including its public fields. The
    // authoritative ECS entity continues to simulate outside observer range.
    bool setInterest(ObjectId id, float radius, float priority = 1) {
        const auto e = entity(id);
        auto* fields = e == kNullEntity ? nullptr : world_.tryGet<EcsFields>(e);
        if (!fields || fields->visual_.empty() ||
            !bridge_.setInterest(e,radius,priority,Position)) return false;
        fields->radius_ = radius;
        fields->priority_ = priority;
        return true;
    }
    bool setOwner(ObjectId id, uint8_t slot) {
        auto e = entity(id);
        if (e == kNullEntity || !bridge_.setOwner(e,slot)) return false;
        records_.at(id).ownerId.clear(); // explicit override ends automatic reassignment
        return true;
    }
    void joined(const std::string& player, uint8_t slot) {
        if (player.empty()) return;
        for (auto& [id,r] : records_) if (r.ownerId == player) bridge_.setOwner(r.entity,slot);
    }
    std::optional<Json> value(ObjectId id, const std::string& key) const {
        auto e = entity(id);
        const auto* fields = e == kNullEntity ? nullptr : world_.tryGetConst<EcsFields>(e);
        return fields ? fields->value(key) : std::nullopt;
    }
    bool set(ObjectId id, const std::string& key, const Json& value) {
        auto e = entity(id);
        auto* f = e == kNullEntity ? nullptr : world_.tryGet<EcsFields>(e);
        return f && f->write(key,value,EcsFields::Origin::Server,&world_,e);
    }
    // Acknowledge even a refused value so the owner can discard its speculation.
    bool predict(ObjectId id, uint8_t slot, uint64_t lease, uint32_t seq,
                 const std::string& key, const Json& value) {
        return acknowledgePrediction(id,slot,lease,seq,key) && request(id,slot,lease,key,value);
    }
    bool acknowledgePrediction(ObjectId id, uint8_t slot, uint64_t lease, uint32_t seq,
                               const std::string& key) {
        auto e=entity(id);
        if (!seq || e==kNullEntity || !bridge_.accepts(e,slot,lease)) return false;
        auto* f=world_.tryGet<EcsFields>(e);
        if (!f || !f->predicted_.contains(key)) return false;
        auto& r=records_.at(id);
        if (lease==r.predictionLease && seq<=r.ack) return false;
        r.predictionLease=lease;
        r.ack=seq;
        r.publishedLease=0;
        return true;
    }
    bool request(ObjectId id, uint8_t slot, uint64_t lease, const std::string& key, const Json& value) {
        auto e = entity(id);
        if (e == kNullEntity || !bridge_.accepts(e,slot,lease)) return false;
        auto* f = world_.tryGet<EcsFields>(e);
        return f && f->write(key,value,EcsFields::Origin::VerifiedOwner,&world_,e);
    }
private:
    // Only expressly public native members may affect the presentation.
    // The existing Replica clock owns interpolation, including quaternion arcs.
    void publishVisual(Entity id, const EcsFields& fields) {
        if (fields.visual_.empty()) return;
        std::array<FieldUpdate,4> batch{{{Shape,{}},{Position,{}},{Orientation,{}},{Scale,{}}}};
        auto vec = [](Vec3 v) -> std::array<float,4> {
            return {float(v.x.toDouble()),float(v.y.toDouble()),float(v.z.toDouble()),0};
        };
        auto& rotation = batch[2].value.f;
        auto& scale = batch[3].value.f;
        scale = {1,1,1,0};
        rotation = {0,0,0,1};
        auto rotate = [&](const Rotation& q) {
            rotation = {float(q.x.toDouble()),float(q.y.toDouble()),float(q.z.toDouble()),float(q.w.toDouble())};
        };
        if (fields.localVisual_) {
            const auto& t = *world_.tryGetConst<LocalTransform>(id);
            batch[1].value.f = vec(t.position);
            if (fields.publicBinding("LocalTransform.rotation")) rotate(t.rotation);
            if (fields.publicBinding("LocalTransform.scale")) scale = vec(t.scale);
        } else {
            const auto& t = *world_.tryGetConst<Transform>(id);
            batch[1].value.f = vec(t.pos);
            if (fields.publicBinding("Rotation")) rotate(*world_.tryGetConst<Rotation>(id));
            else if (fields.publicBinding("Transform.yaw")) {
                const double half = t.yaw.toDouble() * 3.141592653589793;
                rotation = {0,float(std::sin(half)),0,float(std::cos(half))};
            }
        }
        bool valid = true;
        for (int i=0;i<3;++i) valid &= scale[i] >= 0.01f && scale[i] <= 100;
        if (fields.visual_=="prefab") {
            FieldUpdate state{Playback,{}};
            state.value.s=fields.playback_.encode();
            bridge_.publish(id,{&state,1});
        }
        if (valid) batch[0].value.i = int(fields.visual_ == "box" ? Visual::Box :
                                         fields.visual_ == "sphere" ? Visual::Sphere : Visual::Prefab);
        bridge_.publish(id,batch);
    }
public:
    void flush() {
        for (auto it = records_.begin(); it != records_.end();) {
            auto& [id,r] = *it++;
            auto* f = entity(id) == kNullEntity ? nullptr : world_.tryGet<EcsFields>(r.entity);
            if (!f || !f->sync(world_,r.entity)) { unbind(id); continue; }
            std::string shared, owner;
            if (f->project(shared,owner,r.initial)) {
                publishVisual(r.entity,*f);
                r.initial = false;
                if (!shared.empty()) {
                    FieldUpdate field{Fields,{}};
                    field.value.s = std::move(shared);
                    bridge_.publish(r.entity,{&field,1});
                }
                if (!f->predicted_.empty()) r.publishedLease=0;
                if (owner != r.personal) { r.personal = std::move(owner); r.publishedLease = 0; }
            }
            const auto lease = bridge_.lease(r.entity);
            if (!lease || lease == r.publishedLease) continue;
            Bytes payload{0}; // reserved header byte, as on Place's owner channel
            if (f->predicted_.empty()) payload.insert(payload.end(),r.personal.begin(),r.personal.end());
            else {
                // Commit the ack and authoritative values in one reliable owner message.
                // A late public snapshot cannot undo a confirmed command.
                Json data=r.personal.empty()?Json::object():Json::parse(r.personal);
                Json rules=Json::object();
                for (auto [key,rule]:f->predicted_) {
                    rule.set("value",f->entries_.at(key).value);
                    rules.set(key,std::move(rule));
                }
                data.set("$prediction",std::move(rules));
                data.set("$ack",Json::number(int64_t(lease==r.predictionLease?r.ack:0)));
                auto wire=data.dump(-1);
                payload.insert(payload.end(),wire.begin(),wire.end());
            }
            if (bridge_.publishOwner(r.entity,payload)) r.publishedLease = lease;
        }
    }
};
} // namespace aiverse::net::replica
