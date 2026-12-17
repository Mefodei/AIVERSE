#include "tests/ecs_library_access_check.h"
#include <aiverselib/BehaviorBlackboardEcs.h>
#include <aiverselib/BehaviorEnvironmentEcs.h>
#include <aiverselib/BehaviorPerception.h>
#include "tests/AlwaysCheck.h"
#include <array>
#include <iostream>
#include <memory>

using namespace aiverse;
using namespace aiverse::lib;
struct WorkerContextTag {std::uint32_t marker{1};};
struct ExplorerContextTag {std::uint32_t marker{1};};
inline void io(Archive& a,WorkerContextTag& t){a(t.marker);}
inline void io(Archive& a,ExplorerContextTag& t){a(t.marker);}

template<class Tag>
class Host final {
public:
    Entity agent=kNullEntity,peer=kNullEntity,board=kNullEntity,slot=kNullEntity;
    std::string name() const {return "shared-ai-context-test";}
    void setup(Simulation& sim,const Json&,const Json&) {
        registerAiBlackboardComponents(sim);
        registerAiEnvironmentComponents(sim);
        registerAiSmartSlotComponent(sim);
        sim.registerPersistentComponent<Tag>("test.context.role",1);
        auto& world=sim.world();
        agent=world.create();peer=world.create();board=world.create();slot=world.create();
        world.add<Tag>(agent);
        world.add<AiBlackboardComponent>(board);
        world.add<AiBlackboardRefComponent>(agent,AiBlackboardRefComponent{board});
        world.add<AiBlackboardRefComponent>(peer,AiBlackboardRefComponent{board});
        world.add<AiSmartSlotComponent>(slot,AiSmartSlotComponent{board,1,7,1});
        world.add<AiEnvironmentQueryComponent>(agent,AiEnvironmentQueryComponent{1,{},16});
        world.add<AiEnvironmentResultComponent>(agent);
        world.add<AiInfluenceQueryComponent>(agent,AiInfluenceQueryComponent{1,16,11});
        world.add<AiInfluenceResultComponent>(agent);
        addAiBlackboardExpirySystem(sim,"ai.context.expire");
        addAiEnvironmentSystem(sim,SystemAccess::named("ai.context.rank").read<AiBlackboardComponent,AiBlackboardRefComponent>(),
            [](const World& w,Entity e,const AiEnvironmentQueryComponent&,std::uint32_t tick)
                ->std::optional<std::vector<AiQueryCandidate>> {
                const auto* b=resolveBlackboard(w,e);
                if (!b || !readBlackboard(*b,1,tick)) return {};
                systems::PerceptionMemory memory;
                const systems::MemoryConfig config{16,2};
                AIVERSE_TEST_CHECK(systems::observe(memory,config,{2,0,0,0,0,tick}));
                AIVERSE_TEST_CHECK(systems::observe(memory,config,{1,0,0,0,0,tick}));
                const auto measured=sampleCurrentAiPerception(memory,config,tick,16,
                    [](const systems::Observation& o){return o.entity==1 || o.entity==2;},
                    [](const systems::Observation& o)->std::optional<AiQueryCandidate>{
                        return AiQueryCandidate{static_cast<std::uint64_t>(o.entity),1,5,2,10,true};
                    });
                if (measured.status!=AiQueryStatus::Complete) return {};
                return measured.candidates;
            });
        addAiInfluenceSystem(sim,SystemAccess::named("ai.context.influence"),
            [](const World&,Entity,const AiInfluenceQueryComponent&,std::uint32_t)
                ->std::optional<AiInfluenceSample> {
                return AiInfluenceSample{{{1,100,10},{2,-60,5}},{{1,11,0},{2,11,4}}};
            });
    }
    void applyCommand(Simulation&,const Command&) {}
    void hashState(Simulation&,Hasher&) {}
    bool serializeState(Simulation&,Archive& a) {return a.ok();}
    int result(Simulation&) {return 0;}
};
template<class Tag>
std::uint64_t exercise(bool cow) {
    auto owner=std::make_unique<Host<Tag>>();
    auto* host=owner.get();
    Simulation sim(SimConfig{73,20,0,true},std::move(owner));
    sim.setup(Json::object(),Json::object());
    if (cow) sim.world().enableCowSnapshots(true);
    auto& w=sim.world();
    const World& read=w;
    const auto allowed=[&](Entity agent,Entity board,std::uint32_t key){
        return agent==host->agent && board==host->board && key==1;
    };
    AIVERSE_TEST_CHECK(!writeSharedBlackboard(w,host->peer,0,1,{42,2},0,allowed));
    AIVERSE_TEST_CHECK(writeSharedBlackboard(w,host->agent,0,1,{42,2},0,allowed));
    const auto* shared=resolveBlackboard(read,host->peer);
    AIVERSE_TEST_CHECK(shared && readBlackboard(*shared,1,0)==42);
    systems::ReservationBook book;
    const systems::Quantities capacity{{1,1},{2,1}};
    const auto admit=[&](Entity a,Entity slot,Entity object,std::int64_t id,std::uint64_t action){
        return a==host->agent && slot==host->slot && object==host->board && id==10 && action==7;
    };
    const std::array<Entity,1> candidates{host->slot};
    unsigned measurementCalls=0;
    const auto visible=[&](Entity agent,Entity slot,Entity object,std::uint64_t action){
        return agent==host->agent && slot==host->slot && object==host->board && action==7;
    };
    const auto measure=[&](Entity,Entity,Entity)->std::optional<AiQueryCandidate>{
        ++measurementCalls;
        return AiQueryCandidate{1,1,1,0,10,true};
    };
    const auto discover=[&](Entity agent){
        return queryEcsSmartSlots(read,agent,candidates,book,capacity,{},1,1,4,visible,measure);
    };
    AIVERSE_TEST_CHECK(discover(host->peer).ranked.empty() && measurementCalls==0);
    const auto free=discover(host->agent);
    AIVERSE_TEST_CHECK(free.status==AiQueryStatus::Complete && free.ranked.size()==1 && free.ranked.front().id==1);
    AIVERSE_TEST_CHECK(book.tickets.empty() && measurementCalls==1);
    using R=systems::ReserveResult;
    AIVERSE_TEST_CHECK(claimEcsSmartSlot(read,host->agent,host->slot,book,capacity,1,10,admit)==R::Ok);
    AIVERSE_TEST_CHECK(claimEcsSmartSlot(read,host->peer,host->slot,book,capacity,2,20,admit)==R::Invalid);
    AIVERSE_TEST_CHECK(discover(host->agent).ranked.empty());
    AIVERSE_TEST_CHECK(systems::release(book,1,10)==R::Ok);
    AIVERSE_TEST_CHECK(discover(host->agent).ranked.size()==1);
    aiverse::test::auditedLibraryStep(sim);
    const auto* ranked=read.tryGetConst<AiEnvironmentResultComponent>(host->agent);
    AIVERSE_TEST_CHECK(ranked && ranked->status==AiQueryStatus::Complete && ranked->best==1 && ranked->score==3);
    const auto* influence=read.tryGetConst<AiInfluenceResultComponent>(host->agent);
    AIVERSE_TEST_CHECK(influence && influence->status==AiQueryStatus::Complete && influence->value==60);
    SimSnapshot snap;sim.saveState(snap);
    const auto serialized=sim.serialize();
    const auto checksum=sim.checksum();
    AIVERSE_TEST_CHECK(!serialized.empty());
    const auto finish=[&]() {
        aiverse::test::auditedLibraryStep(sim);aiverse::test::auditedLibraryStep(sim);
        const auto* result=read.tryGetConst<AiEnvironmentResultComponent>(host->agent);
        AIVERSE_TEST_CHECK(result && result->tick==2 && result->status==AiQueryStatus::Invalid && !result->best);
        const auto* b=resolveBlackboard(read,host->peer);
        AIVERSE_TEST_CHECK(b && b->revision==2 && b->values.empty());
        return sim.checksum();
    };
    const auto expected=finish();
    sim.loadState(snap);
    AIVERSE_TEST_CHECK(sim.checksum()==checksum && finish()==expected);
    std::string error;
    AIVERSE_TEST_CHECK(sim.deserialize(serialized,&error));
    AIVERSE_TEST_CHECK(sim.checksum()==checksum && finish()==expected);
    // Generation-safe references: destroying the object and recycling its
    // slot must not grant access to either a board or a smart-object lease.
    AIVERSE_TEST_CHECK(claimEcsSmartSlot(read,host->agent,host->slot,book,capacity,3,10,admit)==R::Ok);
    AIVERSE_TEST_CHECK(systems::reserve(book,capacity,4,20,{{2,1}})==R::Ok);
    const std::array<AiSmartLeaseRef,1> leases{{{3,10,1,host->agent,host->slot}}};
    const auto keep=[](const AiSmartLeaseRef&,Entity,std::uint64_t){return true;};
    auto invalid=leases;invalid[0].owner=20;
    AIVERSE_TEST_CHECK(!cleanupAiSmartReservations(read,book,invalid,1,keep).valid && book.tickets.size()==2);
    const auto live=cleanupAiSmartReservations(read,book,leases,1,keep);
    AIVERSE_TEST_CHECK(live.valid && live.released==0);
    w.destroy(host->board);
    const auto recycled=w.create();
    AIVERSE_TEST_CHECK(recycled.index==host->board.index && recycled.gen!=host->board.gen);
    w.add<AiBlackboardComponent>(recycled);
    AIVERSE_TEST_CHECK(!resolveBlackboard(read,host->peer));
    AIVERSE_TEST_CHECK(!writeSharedBlackboard(w,host->agent,0,1,{1,0},3,allowed));
    AIVERSE_TEST_CHECK(claimEcsSmartSlot(read,host->agent,host->slot,book,capacity,3,10,admit)==R::Invalid);
    const auto beforeDiscover=measurementCalls;
    const auto staleQuery=discover(host->agent);
    AIVERSE_TEST_CHECK(staleQuery.status==AiQueryStatus::Complete && staleQuery.ranked.empty() && measurementCalls==beforeDiscover);
    const auto stale=cleanupAiSmartReservations(read,book,leases,1,keep);
    AIVERSE_TEST_CHECK(stale.valid && stale.released==1 && book.tickets.size()==1 && book.tickets.contains(4));
    const auto repeated=cleanupAiSmartReservations(read,book,leases,1,keep);
    AIVERSE_TEST_CHECK(repeated.valid && repeated.released==0);
    return expected;
}
int main() {
    const auto baseline=exercise<WorkerContextTag>(false);
    AIVERSE_TEST_CHECK(exercise<ExplorerContextTag>(false)==baseline);
    AIVERSE_TEST_CHECK(exercise<WorkerContextTag>(true)==baseline);
    AIVERSE_TEST_CHECK(exercise<ExplorerContextTag>(true)==baseline);
    std::cout<<"PASS shared AI context ECS, save/restore, COW and generation safety\n";
}
