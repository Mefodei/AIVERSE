#include "tests/RuntimeAccess.h"
#include "engine/mechanics/EcsLocomotionSystems.h"
#include "engine/mechanics/EcsDamageSystems.h"
#include <iostream>
#include <memory>
#include <stdexcept>

using namespace aiverse;
namespace m=aiverse::lib::mechanics;

// Fixture-owned field layouts. No built-in game schema is changed.
namespace aiverse::lib::mechanics {
void io(Archive& a,HitPointsComponent& hp){a(hp.current,hp.maximum);}
void io(Archive& a,LocomotionParametersComponent& p) {
    auto& v=p.value;
    a(v.groundSpeed,v.airSpeed,v.acceleration,v.braking,v.gravity,v.jumpSpeed,
      v.coyoteTicks,v.bufferTicks,v.maxJumps);
}
void io(Archive& a,LocomotionStateComponent& s) {
    auto& v=s.value;
    a(v.velocity,v.lastTick,v.lastGround,v.jumpTick,v.jumps,v.initialized,v.hasGround,v.buffered);
}
void io(Archive& a,LocomotionInputComponent& i) {
    auto& v=i.value;
    a(v.wish,v.grounded,v.jumpPressed,v.ceiling);
}
void io(Archive& a,LocomotionOutputComponent& o) {
    a(o.value.velocity,o.value.jumped,o.tick,o.accepted);
}
}

static void check(bool result,const std::string& reason) {
    if(!result)throw std::runtime_error(reason);
}

struct Pair {Entity leader,guard;};

static Pair install(Simulation& sim) {
    sim.registerPersistentComponent<m::HitPointsComponent>("test.health");
    sim.registerPersistentComponent<m::LocomotionParametersComponent>("test.parameters");
    sim.registerPersistentComponent<m::LocomotionStateComponent>("test.motor");
    sim.registerPersistentComponent<m::LocomotionInputComponent>("test.input");
    sim.registerPersistentComponent<m::LocomotionOutputComponent>("test.output");
    sim.registerPersistentComponent<m::NexusMotionLink>("test.motion_link");
    sim.registerPersistentComponent<m::NexusDamageLink>("test.damage_link");
    sim.registerPersistentResource<m::NexusDamageCursor>("test.cursor");
    sim.registerPersistentResource<m::DamageQueue>("test.queue");
    auto& w=sim.world();
    Pair pair{w.create(),w.create()};
    for(auto e:{pair.leader,pair.guard}) {
        w.add<m::HitPointsComponent>(e);
        w.add<m::LocomotionParametersComponent>(e);
        w.add<m::LocomotionStateComponent>(e);
        w.add<m::LocomotionOutputComponent>(e);
        w.add<m::LocomotionInputComponent>(e).value.grounded=true;
    }
    auto& local=w.get<m::LocomotionInputComponent>(pair.guard).value;
    local.wish.x=-1_fx;
    local.jumpPressed=true;
    w.add<m::NexusMotionLink>(pair.guard,m::NexusMotionLink{pair.leader});
    w.add<m::NexusDamageLink>(pair.leader,m::NexusDamageLink{pair.guard,2500});
    w.setResource<m::NexusDamageCursor>();
    w.setResource<m::DamageQueue>();
    m::addLocomotionPolicySystem(sim,"motion");
    sim.addSystem(SystemAccess::named("strike").include(m::nexusRouteAccess()),
        [pair](Simulation& current) {
            // Tick 1 redelivers the same hit after the queue was drained.
            const uint64_t id=current.tick()==0?1:current.tick();
            const auto outcome=m::routeNexusDamage(current.world(),{pair.leader,kNullEntity,9,20},id,4);
            check(outcome==(current.tick()==1?m::NexusDelivery::DuplicateOrStale:m::NexusDelivery::Queued),
                  "unexpected event delivery");
        });
    m::addDamageResolutionSystem(sim,"resolve",[](Simulation&,const m::DamageApplied&){});
    return pair;
}

struct CommandHost {
    Pair pair{};
    std::string name()const{return "command";}
    void setup(Simulation& sim,const Json&,const Json&){pair=install(sim);}
    void applyCommand(Simulation& sim,const Command& c) {
        if(c.type==17 && c.player==1 && c.target==pair.leader)
            sim.world().get<m::LocomotionInputComponent>(pair.leader).value.wish.x=1_fx;
    }
    void hashState(Simulation&,Hasher&){}
    bool serializeState(Simulation&,Archive& a){return a.ok();}
    int result(Simulation&){return 0;}
};

struct PatrolHost {
    Pair pair{};
    std::string name()const{return "patrol";}
    void setup(Simulation& sim,const Json&,const Json&) {
        pair=install(sim);
        sim.world().get<m::LocomotionInputComponent>(pair.leader).value.wish.x=1_fx;
    }
    void applyCommand(Simulation&,const Command&){}
    void hashState(Simulation&,Hasher&){}
    bool serializeState(Simulation&,Archive& a){return a.ok();}
    int result(Simulation&){return 0;}
};

template<class Host>
static uint64_t exercise(bool cow) {
    Simulation sim(SimConfig{23,20,0,true},std::make_unique<Host>());
    sim.setup(Json::object(),Json::object());
    runtime_test::traceAccess(sim);
    auto& w=sim.world();
    w.enableCowSnapshots(cow);
    const auto pair=sim.module().as<Host>().pair;
    if constexpr(std::is_same_v<Host,CommandHost>) {
        Command c;
        c.player=1;c.target=pair.leader;c.type=17;
        sim.submit(c);
    }
    sim.step();
    const auto hp=[&](Entity e){return w.get<m::HitPointsComponent>(e).current;};
    const auto output=[&](Entity e){return w.get<m::LocomotionOutputComponent>(e).value;};
    check(hp(pair.leader)==85 && hp(pair.guard)==95,"wrong split");
    check(output(pair.guard).velocity.x>Real{} && output(pair.guard).jumped &&
          !output(pair.leader).jumped,"movement or jump authority lost");
    check(w.get<m::LocomotionInputComponent>(pair.guard).value.wish.x==-1_fx,"overwrote local wish");
    const auto save=sim.serialize();
    check(!save.empty(),"save failed");
    SimSnapshot snap;
    sim.saveState(snap);
    auto resume=[&]() {
        sim.step();
        check(hp(pair.leader)==85 && hp(pair.guard)==95,"duplicate after restore");
        const auto speed=output(pair.guard).velocity.x;
        check(speed>Real{},"link missing after restore");
        w.remove<m::NexusMotionLink>(pair.guard);
        sim.step();
        check(output(pair.guard).velocity.x<speed,"unlink did not resume local wish");
        check(hp(pair.leader)==70 && hp(pair.guard)==90,"unlink disabled damage");
        return sim.checksum();
    };
    const auto expected=resume();
    sim.loadState(snap);
    check(resume()==expected,"rollback mismatch");
    std::string error;
    if(!sim.deserialize(save,&error))throw std::runtime_error(error);
    check(resume()==expected,"save continuation mismatch");
    runtime_test::checkAccess(sim,{"motion","strike","resolve"});
    check(sim.accessViolations().empty(),"unexpected access violations");
    return expected;
}

static void edgeCases() {
    Simulation sim(SimConfig{},std::make_unique<PatrolHost>());
    sim.setup(Json::object(),Json::object());
    auto& w=sim.world();
    const auto pair=sim.module().as<PatrolHost>().pair;
    w.add<m::NexusMotionLink>(pair.leader,m::NexusMotionLink{pair.guard});
    sim.step();
    check(w.get<m::LocomotionOutputComponent>(pair.leader).value.velocity.x<Real{} &&
          w.get<m::LocomotionOutputComponent>(pair.guard).value.velocity.x>Real{},
          "reciprocal links should see the two original wishes");
    const auto link=w.get<m::NexusMotionLink>(pair.guard);
    m::MotionInput local;
    local.wish.x=-1_fx;
    local.ceiling=true;
    auto effective=m::nexusMotionInput(w,local,link);
    check(effective.wish.x==1_fx && effective.ceiling && !effective.grounded,
          "copied contact flags from leader");
    w.get<m::LocomotionInputComponent>(pair.leader).value.wish.x=2_fx;
    check(m::nexusMotionInput(w,local,link).wish.x==-1_fx,"accepted invalid wish");
    w.remove<m::LocomotionInputComponent>(pair.leader);
    check(m::nexusMotionInput(w,local,link).wish.x==-1_fx,"missing input lost local wish");
    w.destroy(pair.leader);
    const auto recycled=w.create();
    check(recycled.index==pair.leader.index && recycled!=pair.leader,"recycle fixture");
    w.add<m::LocomotionInputComponent>(recycled).value.wish.x=1_fx;
    check(m::nexusMotionInput(w,local,link).wish.x==-1_fx,"followed stale leader");
    const std::string bad(3,'\0');
    Archive read(bad);
    auto previous=link;
    read(previous);
    check(!read.ok() && previous.leader==link.leader,"truncated link changed destination");
}

int main() {
    edgeCases();
    const auto checksum=exercise<CommandHost>(false);
    check(exercise<PatrolHost>(false)==checksum && exercise<CommandHost>(true)==checksum &&
          exercise<PatrolHost>(true)==checksum,"host or COW mismatch");
    std::cout<<"PASS NEXUS motion and damage, two hosts, access, save and rollback\n";
}
