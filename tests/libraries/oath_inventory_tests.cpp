#include "tests/ecs_library_access_check.h"
#include "aiverselib/systems/OathInventory.h"
#include <iostream>
using namespace aiverse;
using namespace aiverse::lib::systems;
namespace m=aiverse::lib::mechanics;
static void check(bool result,const char* why){if(!result)throw std::runtime_error(why);}

struct Consequences { int count=0; };
template<bool player>
struct Host {
    Entity hero{};
    std::string name()const{return player?"consume.command":"consume.bot";}
    void setup(Simulation& sim,const Json&,const Json&) {
        auto& world=sim.world();
        hero=world.create();
        world.add<OathUses>(hero);
        world.add<Consequences>(hero);
        auto& state=world.add<OathState>(hero);
        check(acceptOath(state,{10,0,9,{},0,8,2,41},0,0,0),"admission");
        world.add<m::InventoryComponent>(hero).items={{5,3}};
        world.setResource<m::InventoryCatalog>().byType.emplace(5,lib::gameplay::ItemType{5,5,1,0});
        world.setResource<m::InventoryCommandQueue>();
        world.setResource<m::InventoryResultQueue>();
        if constexpr(!player)sim.addSystem(SystemAccess::named("bot").include(oathUseAccess()).stage("use"),
            [this](Simulation& current){use(current);});
        m::addInventoryTransactionSystem(sim,"inventory");
        sim.addSystem(SystemAccess::named("oaths").include(oathSettlementAccess())
            .write<Consequences>().stage("settle"),[this](Simulation& current) {
            auto& w=current.world();
            auto dispatch=[&](Entity e,OathTermination end) {
                check(e==hero && end.id==10 && end.consequence==41,"consequence identity");
                ++w.get<Consequences>(e).count;
            };
            check(settleOathUses(w,hero,current.tick(),dispatch),"missing barrier");
            check(!settleOathUses(w,hero,current.tick(),dispatch),"duplicate settlement");
        });
    }
    void use(Simulation& sim) {
        auto& w=sim.world();
        const auto tick=sim.tick();
        if(tick>2)return;
        check(queueOathUse(w,hero,tick,{5,tick==0?4:1},8,tick==1)!=0,"queue");
        if constexpr(player)check(!settleOathUses(w,hero,tick,[](Entity,OathTermination){}),"early settlement");
        if(tick==2) {
            check(m::enqueueInventoryAction(w,{0,m::InventoryOperation::Remove,hero,kNullEntity,{5,9}})!=0,"other action");
            check(queueOathUse(w,hero,tick,{5,1},8,false)!=0,"second use");
        }
    }
    void applyCommand(Simulation& sim,const Command& c) {
        if(player && c.player==1 && c.type==17 && c.target==hero)use(sim);
    }
    void hashState(Simulation&,Hasher&){}
    int result(Simulation&){return 0;}
};

template<bool player>
void run(bool cow) {
    auto host=std::make_unique<Host<player>>();
    auto* h=host.get();
    Simulation sim(SimConfig{67,20,0,true},std::move(host));
    sim.setup(Json::object(),Json::object());
    auto& world=sim.world();
    world.enableCowSnapshots(cow);
    const auto hero=h->hero;
    auto step=[&](int count,bool active) {
        if constexpr(player) {
            Command c;
            c.player=1;c.type=17;c.target=hero;
            c.tick=sim.tick();
            sim.submit(c);
        }

        test::auditedLibraryStep(sim);
        const auto& items=world.tryGetConst<m::InventoryComponent>(hero)->items;
        check((count==0?items.empty():items.size()==1 && items.front().count==count),"inventory");
        check(oathRewardTags(*world.tryGetConst<OathState>(hero))==(active?2u:0u),"grant");
        check(world.tryGetConst<Consequences>(hero)->count==(active?0:1),"breach multiplicity");
    };
    step(3,true);
    step(2,true);
    SimSnapshot before;
    sim.saveState(before);
    step(0,false);
    sim.loadState(before);
    step(0,false);
    step(0,false);
}
int main() {
    run<true>(false);run<true>(true);run<false>(false);run<false>(true);
    std::cout<<"PASS OATH inventory rejection, forced use, two consumers, breach and replay\n";
}
