#include "engine/sim/ScenarioTimeline.h"
#include "tests/AlwaysCheck.h"
#include <fstream>
#include <iostream>
#include <thread>

using namespace aiverse;
using namespace aiverse::timeline;
namespace {
struct Counter { int64_t value=0; };
void io(Archive& a, Counter& c) { a(c.value); }
struct Host final {
    std::string name() const { return "scenario-counter"; }
    void setup(Simulation& s,const Json&,const Json&) {
        s.registerPersistentResource<Counter>("scenario.counter",1);
        s.world().setResource<Counter>(Counter{});
        Command pending; pending.tick=4; pending.param=12;
        s.inject(pending);
        s.addSystem("counter",[](Simulation& sim){
            sim.world().resource<Counter>()->value+=sim.rng().next()%10;
        });
    }
    void applyCommand(Simulation& s,const Command& c) {
        s.world().resource<Counter>()->value+=c.param;
        SimEvent e; e.type=19; s.emit(e);
    }
    void hashState(Simulation&,Hasher&) {}
    int result(Simulation&) {return 0;}
    bool serializeState(Simulation&,Archive& a) {return a.ok();}
};
auto make() {
    auto sim=std::make_unique<Simulation>(SimConfig{},std::make_unique<Host>());
    sim->setup(Json::object(),Json::object());
    return sim;
}
void rejects(auto fn) {
    try {fn();} catch(const std::runtime_error&) {return;}
    throw std::runtime_error("expected rejection");
}
}
int main() {
    Options opts{321,1<<20,1,4};
    Branch base(make,opts,"Original");
    for (uint32_t t=0;t<16;++t) {
        Command c; c.tick=t; c.param=2; c.args={1,2};
        AIVERSE_TEST_CHECK(base.step(t==1||t==6 ? std::vector{c} : std::vector<Command>{}));
    }
    AIVERSE_TEST_CHECK(base.checkpoints().at(1).delta);
    base.note(3,"start review",true);
    auto original=base.encode();
    auto a=base.fork(6,"A"), b=base.fork(6,"B");
    for (uint32_t t=6;t<16;++t) {
        Command c; c.tick=t; c.param=5;
        AIVERSE_TEST_CHECK(a.step(t==6?std::vector{c}:std::vector<Command>{}));
        AIVERSE_TEST_CHECK(b.step());
    }
    AIVERSE_TEST_CHECK(base.firstDifference(a)==7 && b.firstDifference(a)==7 && base.firstDifference(b)==7);
    AIVERSE_TEST_CHECK(a.find("review")->bookmark && base.find("event",4)->tick==5);
    AIVERSE_TEST_CHECK(base.encode()==original);
    auto loaded=Branch::decode(make,opts,original);
    for(uint32_t t=0;t<=16;++t) {
        AIVERSE_TEST_CHECK(loaded.at(t)->checksum()==base.recording().checksums[t].second);
        AIVERSE_TEST_CHECK(a.at(t)->checksum()==a.recording().checksums[t].second);
    }
    auto corrupt=original; corrupt[corrupt.size()/2]^=1;
    rejects([&]{Branch::decode(make,opts,corrupt);});
    rejects([&]{Branch::decode(make,opts,original.substr(0,20));});
    rejects([&]{Branch::decode(make,Options{322},original);});
    rejects([&]{base.at(17);});
    rejects([&]{base.step({Command{}});});
    AIVERSE_TEST_CHECK(base.encode()==original);
    const auto caller=std::this_thread::get_id();
    auto write=base.writeAsync([caller](const std::string& bytes){
        std::ofstream f("scenario-test.atb",std::ios::binary);
        f.write(bytes.data(),std::streamsize(bytes.size())); f.close();
        return bool(f) && std::this_thread::get_id()!=caller;
    });
    AIVERSE_TEST_CHECK(base.step() && write.get());
    std::ifstream f("scenario-test.atb",std::ios::binary);
    std::string saved{std::istreambuf_iterator<char>(f),{}};
    AIVERSE_TEST_CHECK(saved==original);
    AIVERSE_TEST_CHECK(!base.writeAsync([](const auto&){return false;}).get());
    opts.checkpointBytes=base.checkpoints().front().bytes.size()+sizeof(Frame)+64;
    Branch small(make,opts,"Bounded");
    for(int i=0;i<40;++i) AIVERSE_TEST_CHECK(small.step() && small.retainedBytes()<=opts.checkpointBytes);
    AIVERSE_TEST_CHECK(small.checkpoints().front().tick>0 && !small.checkpoints().front().delta);
    AIVERSE_TEST_CHECK(small.at(1)->checksum()==small.recording().checksums[1].second);
    Cursor c; c.advance(100,20,16); AIVERSE_TEST_CHECK(c.tick==0);
    c.paused=false; c.speedPercent=50; c.advance(50,20,16); c.advance(50,20,16);
    AIVERSE_TEST_CHECK(c.tick==1); c.advance(3000,20,16); AIVERSE_TEST_CHECK(c.tick==16 && c.paused);
    c.seek(3,16); AIVERSE_TEST_CHECK(c.tick==3 && c.paused);
    std::cout<<"Timeline checkpoint, replay, isolation, clock, archive and journal passed\n";
}
