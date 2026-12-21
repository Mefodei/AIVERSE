#include "engine/mechanics/EcsDamageSystems.h"
#include <iostream>
#include <limits>
#include <stdexcept>

using namespace aiverse;
using namespace aiverse::lib::mechanics;

static void check(bool result,const char* message) {
    if(!result)throw std::runtime_error(message);
}

static void archiveTest() {
    NexusDamageLink link{{8,3},5000};
    std::string bytes;
    Archive write(&bytes);
    write(link);
    check(write.ok() && bytes.size()==11,"v1 link size");
    NexusDamageLink restored;
    Archive read(bytes);
    read(restored);
    check(read.ok() && !read.remaining() && restored.peer==link.peer &&
          restored.shareBps==link.shareBps,"link roundtrip");
    for(int i=0;i<3;++i) {
        auto malformed=bytes;
        if(i==0)malformed.pop_back();
        if(i==1)malformed[0]=2;
        if(i==2)malformed.back()=127;
        NexusDamageLink previous{{7,2},7500};
        Archive bad(malformed);
        bad(previous);
        check(!bad.ok() && previous.peer==Entity{7,2} && previous.shareBps==7500,
              "bad data changed a valid link");
    }
    Hasher a,b;
    Archive first(a),second(b);
    first(link);
    ++link.peer.gen;
    second(link);
    check(a.value()!=b.value(),"generation missing from checksum");
}

static void stageTest(bool cow) {
    World world;
    const auto target=world.create(),peer=world.create(),source=world.create();
    world.add<HitPointsComponent>(target);
    world.add<HitPointsComponent>(peer);
    world.add<NexusDamageLink>(target,NexusDamageLink{peer,5000});
    world.add<NexusDamageLink>(peer,NexusDamageLink{target,5000});
    const DamageRequest hit{target,source,73,35};
    check(!enqueueNexusDamage(world,hit),"missing queue");
    world.setResource<DamageQueue>();
    world.enableCowSnapshots(cow);
    const World start=world;

    WorldAccessAudit audit;
    world.setAccessAudit(&audit);
    check(enqueueNexusDamage(world,hit),"reciprocal link");
    world.setAccessAudit(nullptr);
    const auto access=nexusDamageAccess();
    check(!audit.structural && audit.components.empty() && access.orderedSideEffects,
          "unexpected structural or component writes");
    for(auto id:audit.reads)check(access.mayRead(id),"undeclared component read");
    for(auto id:audit.resources)check(access.mayWriteResource(id),"undeclared resource write");
    for(auto id:audit.resourceReads)check(access.mayWriteResource(id),"undeclared resource read");

    const auto& batch=world.resourceConst<DamageQueue>()->pending;
    check(batch.size()==2 && batch[0].target==target && batch[0].amount==18 &&
          batch[1].target==peer && batch[1].amount==17,"split order, rounding or cycle");
    for(auto req:batch)check(req.source==source && req.shotId==73,"lost credit");
    check(world.get<HitPointsComponent>(peer).current==100,"early health write");
    const auto bytes=saveDamageQueue(*world.resourceConst<DamageQueue>());
    check(!bytes.empty() && start.resourceConst<DamageQueue>()->pending.empty(),"snapshot isolation");
    world=start;
    check(enqueueNexusDamage(world,hit) && saveDamageQueue(*world.resourceConst<DamageQueue>())==bytes,
          "replay differs");

    auto& pending=world.resource<DamageQueue>()->pending;
    pending.clear();
    auto& link=world.get<NexusDamageLink>(target);
    link.shareBps=10001;
    check(!enqueueNexusDamage(world,hit) && pending.empty(),"invalid ratio");
    link.shareBps=10000;
    check(enqueueNexusDamage(world,hit) && pending.size()==1 && pending[0].target==peer &&
          pending[0].amount==35,"full redirect");
    pending.clear();
    link.shareBps=9999;
    constexpr int32_t max=std::numeric_limits<int32_t>::max();
    check(enqueueNexusDamage(world,{target,source,74,max}) && pending.size()==2 &&
          pending[0].amount==214749 && int64_t(pending[0].amount)+pending[1].amount==max,
          "overflow or loss");
    pending.resize(DamageQueue::kMaxRequests-1);
    check(!enqueueNexusDamage(world,hit) && pending.size()==DamageQueue::kMaxRequests-1,
          "capacity lost one half");
    pending.clear();
    auto fullHit=[&] {
        check(enqueueNexusDamage(world,hit) && pending.size()==1 &&
              pending[0].target==target && pending[0].amount==35,"direct fallback");
        pending.clear();
    };
    link.shareBps=0;
    fullHit();
    link={target,5000};
    fullHit();
    link={peer,5000};
    world.get<HitPointsComponent>(peer).current=0;
    fullHit();
    world.destroy(peer);
    const auto replacement=world.create();
    check(peer.index==replacement.index && peer!=replacement,"test needs a recycled index");
    world.add<HitPointsComponent>(replacement);
    fullHit();
    world.remove<NexusDamageLink>(target);
    fullHit();
    check(!enqueueNexusDamage(world,{target,source,75,-1}) && pending.empty(),"negative hit");
    world.destroy(target);
    check(!enqueueNexusDamage(world,hit) && pending.empty(),"stale target");
}

static void routeTest(bool cow) {
    World world;
    Entity ring[3];
    for(auto& entity:ring) {
        entity=world.create();
        world.add<HitPointsComponent>(entity);
    }
    for(size_t i=0;i<3;++i)
        world.add<NexusDamageLink>(ring[i],NexusDamageLink{ring[(i+1)%3],5000});
    world.setResource<DamageQueue>();
    const DamageRequest hit{ring[0],world.create(),19,35};
    constexpr uint64_t id=(uint64_t(71)<<32)+1;
    using Result=NexusDelivery;
    check(routeNexusDamage(world,hit,id,8)==Result::Rejected,"missing event cursor");
    world.setResource<NexusDamageCursor>();
    world.enableCowSnapshots(cow);
    const World before=world;
    auto save=[&] {
        std::string bytes;
        Archive write(&bytes);
        write(*world.resource<NexusDamageCursor>(),*world.resource<DamageQueue>());
        check(write.ok(),"cursor and queue save");
        return bytes;
    };
    const auto initial=save();
    check(routeNexusDamage(world,hit,0,8)==Result::Rejected &&
          routeNexusDamage(world,hit,id,kNexusMaxHops+1)==Result::Rejected &&
          save()==initial,"invalid identity or hop limit");
    WorldAccessAudit audit;
    world.setAccessAudit(&audit);
    check(routeNexusDamage(world,hit,id,8)==Result::Queued,"three-way route");
    world.setAccessAudit(nullptr);
    const auto access=nexusRouteAccess();
    for(auto type:audit.resources)check(access.mayWriteResource(type),"undeclared route write");
    for(auto type:audit.resourceReads)check(access.mayWriteResource(type),"undeclared route read");
    const auto& result=world.resourceConst<DamageQueue>()->pending;
    check(result.size()==3 && result[0].amount==18 && result[1].amount==9 &&
          result[2].amount==8,"cycle remainder");
    for(size_t i=0;i<3;++i) {
        check(result[i].target==ring[i] && result[i].source==hit.source &&
              result[i].shotId==hit.shotId,"route order or credit");
    }
    const auto accepted=save();
    check(routeNexusDamage(world,hit,id,1)==Result::DuplicateOrStale &&
          routeNexusDamage(world,hit,id-1,8)==Result::DuplicateOrStale &&
          save()==accepted,"duplicate changed queue");
    world=before;
    check(save()==initial && routeNexusDamage(world,hit,id,8)==Result::Queued &&
          save()==accepted,"route replay after rollback");

    world=before;
    Archive read(accepted);
    read(*world.resource<NexusDamageCursor>(),*world.resource<DamageQueue>());
    check(read.ok() && !read.remaining() && save()==accepted,"route restore");
    auto& pending=world.resource<DamageQueue>()->pending;
    pending.clear();
    check(routeNexusDamage(world,hit,id,8)==Result::DuplicateOrStale && pending.empty(),
          "duplicate after restore and drain");
    check(routeNexusDamage(world,hit,id+1,1)==Result::Queued &&
          pending.size()==2 && pending[0].amount==18 && pending[1].amount==17,
          "one-hop cutoff or reused shot id");
    pending.clear();
    check(routeNexusDamage(world,hit,id+2,0)==Result::Queued &&
          pending.size()==1 && pending[0].amount==35,"zero-hop delivery");
    pending.resize(DamageQueue::kMaxRequests-2);
    check(routeNexusDamage(world,hit,id+3,8)==Result::Rejected &&
          pending.size()==DamageQueue::kMaxRequests-2,"capacity partially committed");
    pending.clear();
    world.get<NexusDamageLink>(ring[1]).shareBps=10001;
    check(routeNexusDamage(world,hit,id+3,8)==Result::Rejected && pending.empty(),
          "malformed downstream link partially committed");
    for(auto entity:ring)world.get<NexusDamageLink>(entity).shareBps=10000;
    check(routeNexusDamage(world,hit,id+3,8)==Result::Queued &&
          pending.size()==1 && pending[0].target==ring[2] && pending[0].amount==35,
          "full transfer cycle or failed retry");
    pending.clear();
    world.destroy(ring[2]);
    const auto recycled=world.create();
    world.add<HitPointsComponent>(recycled);
    check(routeNexusDamage(world,hit,id+4,8)==Result::Queued &&
          pending.size()==1 && pending[0].target==ring[1] && pending[0].amount==35,
          "stale downstream peer swallowed damage");
    for(auto bad:{accepted.substr(0,8),std::string(9,'\0')}) {
        NexusDamageCursor cursor{id};
        Archive broken(bad);
        broken(cursor);
        check(!broken.ok() && cursor.lastEventId==id,"bad cursor mutated destination");
    }
}

static void maxRouteTest() {
    World world;
    world.setResource<NexusDamageCursor>();
    auto& queue=world.setResource<DamageQueue>();
    auto original=world.create(),previous=original;
    world.add<HitPointsComponent>(original);
    for(size_t i=0;i<=kNexusMaxHops;++i) {
        Entity next=world.create();
        world.add<HitPointsComponent>(next);
        world.add<NexusDamageLink>(previous,NexusDamageLink{next,5000});
        previous=next;
    }
    constexpr auto amount=std::numeric_limits<int32_t>::max();
    check(routeNexusDamage(world,{original,kNullEntity,1,amount},1,kNexusMaxHops)==NexusDelivery::Queued,
          "maximal route rejected");
    int64_t total=0;
    for(const auto& hit:queue.pending)total+=hit.amount;
    check(total==amount && queue.pending.size()==kNexusMaxHops+1 &&
          queue.pending.back().target!=previous,"hop cap or damage conservation");
}

int main() {
    archiveTest();
    routeTest(false);
    routeTest(true);
    maxRouteTest();
    stageTest(false);
    stageTest(true);
    std::cout<<"PASS NEXUS one-hop and ordered multi-hop damage, generation safety, queue limits, access, archive and replay\n";
}
