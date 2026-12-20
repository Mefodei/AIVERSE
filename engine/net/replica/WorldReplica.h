#pragma once
#include "engine/core/HashPrimitives.h"
#include "engine/net/replica/EcsMirrors.h"
#include "engine/net/replica/DamageReplica.h"
#include "engine/net/replica/PlantReplica.h"
#include <charconv>
#include <set>

namespace aiverse::net::replica {

// Read-only presentation data. Never install a second gameplay simulation on the peer.
struct WorldSample {
    std::optional<fracture::Member> fracture;
    std::optional<PlantReplica> plant;
    std::optional<game::DeformationShape> deformation;
    bool sprite=false;
};

// GPU-TWIN: exempt — bounded reliable snapshot I/O. The component owners run the simulation.
class WorldReplica {
    static constexpr size_t chunkBytes=4096;
    static_assert(DamageReplica::maxBytes==chunkBytes*EcsEntities::deformationChunks);
    struct Subscription {
        Entity entity=kNullEntity;
        ObjectId object=0;
        bool fracture=false, deformation=false, sprite=false;
        uint32_t species=0;
        uint64_t key=0;
        std::shared_ptr<const game::DeformationShape> previous;
        size_t chunks=0;
    };
    const World& world_;
    EcsEntities& entities_;
    EcsReplica& bridge_;
    std::vector<Subscription> subscriptions_;
    uint64_t rejected_=0;

    static void require(bool ok) {
        if (!ok) throw JsonError("Invalid worldReplication policy for named entities");
    }
    void publish(Subscription& sub) {
        std::vector<FieldUpdate> fields;
        auto put=[&](int index,std::string bytes) {
            FieldUpdate field{index,{}};
            field.value.s=std::move(bytes);
            fields.push_back(std::move(field));
        };
        if (sub.fracture)
            put(EcsEntities::Fracture,DamageReplica::captureFracture(world_,sub.entity));
        if (sub.species)
            put(EcsEntities::Plant,PlantReplica::capture(world_,sub.species,sub.key));
        if (sub.deformation) {
            const auto* component=world_.tryGetConst<game::ObjectDeformation>(sub.entity);
            auto shape=component ? component->shape : nullptr;
            if (shape!=sub.previous) {
                std::string bytes;
                try { bytes=DamageReplica::captureDeformation(world_,sub.entity,sub.sprite); }
                catch (const std::invalid_argument&) { ++rejected_; } // clear the previous pose, never truncate
                const size_t count=(bytes.size()+chunkBytes-1)/chunkBytes;
                for (size_t i=0;i<count;++i)
                    put(EcsEntities::Deformation+int(i),bytes.substr(i*chunkBytes,chunkBytes));
                for (size_t i=count;i<sub.chunks;++i) put(EcsEntities::Deformation+int(i),{});
                ByteWriter commit;
                if (count) {
                    commit.u8(uint8_t(sub.sprite));
                    commit.u32(uint32_t(bytes.size()));
                    commit.u64(fnv1a64(bytes));
                }
                put(EcsEntities::deformationCommit,std::string(commit.buf.begin(),commit.buf.end()));
                sub.chunks=count;
                sub.previous=std::move(shape);
            }
        }
        if (!fields.empty()) bridge_.publish(sub.entity,fields);
    }
public:
    WorldReplica(const World& world,EcsEntities& entities,EcsReplica& bridge,const Json& scene)
        : world_(world),entities_(entities),bridge_(bridge) {
        if (!scene.has("worldReplication")) return;
        const auto& policies=scene["worldReplication"];
        require(policies.isArray() && policies.size()<=64);
        std::set<std::string> seen;
        for (const auto& row:policies.items()) {
            Subscription sub;
            const auto target=row.getStr("target");
            require(row.isObject() && !target.empty() && seen.insert(target).second);
            sub.object=entities.find(target);
            sub.entity=entities.entity(sub.object);
            require(sub.entity!=kNullEntity && row.size()>1 &&
                    row.size()==1u+row.has("fracture")+row.has("deformation")+row.has("plant"));
            if (row.has("fracture")) {
                require(row["fracture"].type()==Json::Type::Bool && row.getBool("fracture"));
                sub.fracture=true;
            }
            if (row.has("deformation")) {
                auto mode=row.getStr("deformation");
                require(mode=="sprite" || mode=="mesh");
                sub.deformation=true;
                sub.sprite=mode=="sprite";
            }
            if (row.has("plant")) {
                const auto& plant=row["plant"];
                const auto key=plant.getStr("key");
                const auto species=plant["speciesId"].toDouble();
                require(plant.isObject() && plant.size()==2 && plant["speciesId"].isNumber() &&
                        species>=1 && species<=UINT32_MAX && std::floor(species)==species &&
                        !key.empty() && key.size()<=20 && key.front()!='0');
                auto [end,error]=std::from_chars(key.data(),key.data()+key.size(),sub.key);
                require(error==std::errc{} && end==key.data()+key.size() && sub.key!=0);
                sub.species=uint32_t(species);
            }
            subscriptions_.push_back(std::move(sub));
        }
    }
    uint64_t rejectedShapes() const { return rejected_; }
    void flush() {
        std::erase_if(subscriptions_,[&](const auto& s){return entities_.entity(s.object)!=s.entity;});
        for (auto& s:subscriptions_) publish(s);
    }

    // The local host deliberately opts a replica into its presentation World.
    // Reuse existing transform mirrors and their incarnation/lease cleanup.
    static void syncMirrors(EcsMirrors& mirrors,const Client& client,ClassId cls) {
        for (auto& [id,r]:mirrors.records_) {
            if (r.entity==kNullEntity || r.incarnation!=client.incarnation(id)) continue;
            const auto& member=client.latest(id,EcsEntities::Fracture).s;
            const auto& plant=client.latest(id,EcsEntities::Plant).s;
            const auto& commit=client.latest(id,EcsEntities::deformationCommit).s;
            if (member==r.member && plant==r.plant && commit==r.commit) continue;
            auto sample=read(client,cls,id);
            if (!sample) continue; // wait for complete reliable fields
            auto& world=mirrors.world_;
            auto apply=[&]<class T>(const std::optional<T>& value) {
                if (!value) world.remove<T>(r.entity);
                else if (auto* existing=world.tryGet<T>(r.entity)) *existing=*value;
                else world.add<T>(r.entity)=*value;
            };
            if (member!=r.member) apply(sample->fracture);
            if (plant!=r.plant) apply(sample->plant);
            if (commit!=r.commit) {
                if (sample->deformation)
                    game::setObjectDeformation(world,r.entity,std::move(*sample->deformation),sample->sprite);
                else world.remove<game::ObjectDeformation>(r.entity);
            }
            r.member=member;
            r.plant=plant;
            r.commit=commit;
        }
    }

    // A peer may see only part of an ordered multi-field update in one poll.
    // Reject mixed chunks until the final digest and exact byte count agree.
    static std::optional<WorldSample> read(const Client& client,ClassId cls,ObjectId id) {
        if (!client.connected() || !client.exists(id) || client.classOf(id)!=cls) return {};
        auto bytes=[&](int field)->const std::string& {return client.latest(id,field).s;};
        WorldSample result;
        const auto& member=bytes(EcsEntities::Fracture);
        if (!member.empty() && !(result.fracture=DamageReplica::decodeFracture(member))) return {};
        const auto& plant=bytes(EcsEntities::Plant);
        if (!plant.empty() && !(result.plant=PlantReplica::decode(plant))) return {};
        const auto& commit=bytes(EcsEntities::deformationCommit);
        if (commit.empty()) return result;
        ByteReader reader(reinterpret_cast<const uint8_t*>(commit.data()),commit.size());
        const auto mode=reader.u8();
        const auto size=reader.u32();
        const auto digest=reader.u64();
        if (!reader.ok() || !reader.atEnd() || mode>1 || !size || size>DamageReplica::maxBytes) return {};
        std::string shape;
        shape.reserve(size);
        for (int i=0;shape.size()<size;++i) {
            const auto& chunk=bytes(EcsEntities::Deformation+i);
            if (chunk.size()!=std::min(chunkBytes,size-shape.size())) return {};
            shape+=chunk;
        }
        if (fnv1a64(shape)!=digest) return {};
        result.sprite=mode!=0;
        result.deformation=DamageReplica::decodeDeformation(shape,result.sprite);
        if (!result.deformation) return {};
        return result;
    }
};
} // namespace aiverse::net::replica
