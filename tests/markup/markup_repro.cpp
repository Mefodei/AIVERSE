// MARKUP Stage 6A: repro bundle determinism and developer edit payloads
// against the real LivePatch Object owner parser. CPU only.
#include "engine/markup/MarkupRepro.h"
#include "engine/markup/MarkupEdits.h"
#include "engine/livepatch/ObjectPatch.h"
#include "engine/sim/CommonComponents.h"
#include <array>
#include <cstdlib>
#include <iostream>
#include <memory>

using namespace aiverse;

namespace {
int failures=0;
void check(bool ok,const char* what) {
    if(!ok){std::cerr<<"FAIL: "<<what<<'\n';++failures;}
}
struct Score { Real value{}; };

// Deterministic module with RNG-driven drift and registered writers.
class ToyModule final {
public:
    std::string name()const {return "toy";}
    void setup(Simulation& sim,const Json&,const Json&) {
        for(int i=0;i<3;++i) {
            const Entity e=sim.world().create();
            sim.world().add<Transform>(e,Transform{{Real::fromInt(i),{},{}},{},{}});
            sim.world().add<Score>(e,Score{Real::fromInt(10*i)});
        }
        sim.addSystem("toy.drift",[](Simulation& s) {
            s.world().each<Transform,Score>([&](Entity,Transform& t,Score& sc) {
                t.pos.x=t.pos.x+Real::fromRatio(1,4);
                sc.value=sc.value+t.pos.x+Real::fromInt(int64_t(s.rng().next()%3));
            });
        });
        sim.registerLiveEditField({"Score","value","Score",LiveEditValue::Fixed,
            [](Simulation& s,Entity e,std::span<const int64_t> v) {
                auto* sc=s.world().tryGet<Score>(e);
                if(!sc)return false;
                sc->value=fromQ16(v[0]);return true;
            }});
        sim.registerLiveEditField({"Transform","pos","Position",LiveEditValue::Vec3,
            [](Simulation& s,Entity e,std::span<const int64_t> v) {
                auto* t=s.world().tryGet<Transform>(e);
                if(!t)return false;
                t->pos={fromQ16(v[0]),fromQ16(v[1]),fromQ16(v[2])};t->prevPos=t->pos;
                return true;
            }});
    }
    void applyCommand(Simulation&,const Command&) {}
    int result(Simulation&) {return 0;}
    void hashState(Simulation& sim,Hasher& h) {
        sim.world().each<Transform,Score>([&](Entity e,Transform& t,Score& sc) {
            h.u32(e.index);h.u32(e.gen);h.v3(t.pos);h.fx(sc.value);
        });
    }
};
std::unique_ptr<Simulation> toy() {
    auto sim=std::make_unique<Simulation>(SimConfig{7,20,0,true},std::make_unique<ToyModule>());
    sim->setup(Json::object(),Json::parse(R"({"players":[{"name":"a"}]})"));
    return sim;
}
markup::EditSchema schemaOf(const Simulation& sim) {
    markup::EditSchema s;
    for(const auto& f:sim.liveEditFields())
        s.fields.push_back({f.component,f.field,f.title,f.kind==LiveEditValue::Integer?markup::FieldKind::Integer:
            f.kind==LiveEditValue::Vec3?markup::FieldKind::Vec3:markup::FieldKind::Number});
    s.spawn=sim.liveEditCanSpawn();s.remove=sim.liveEditCanRemove();
    return s;
}
Entity firstEntity(Simulation& sim) {
    Entity first=kNullEntity;
    sim.world().each<Score>([&](Entity e,Score&){if(!first.valid())first=e;});
    return first;
}
// Developer edit exactly as the MARKUP inspector authors it, parsed and
// applied by the LivePatch Object owner (paused, between ticks).
bool developerEdit(Simulation& sim,double score,std::array<double,3> pos) {
    const auto schema=schemaOf(sim);
    const auto target=markup::entityTarget(firstEntity(sim).packed());
    if(!target)return false;
    markup::ObjectEditBuilder b(schema,*target);
    const std::array<double,1> v{score};
    if(!b.set("Score","value",v)||!b.set("Transform","pos",pos))return false;
    const auto payload=b.payload();
    if(!payload)return false;
    std::string why;
    const auto edits=livepatch::parseObjectPatch(sim,*target,
        std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(payload->data()),payload->size()),&why);
    if(!edits){std::cerr<<"owner refused MARKUP payload: "<<why<<'\n';return false;}
    for(const auto& e:*edits)if(sim.applyLiveEdit(e)!=LiveEditResult::Ok)return false;
    return true;
}
} // namespace

int main() {
    const markup::ReproSource src{"toy","rules.json","maps/toy.json",0x1234};
    check(markup::reproPath("maps/a.json")&&!markup::reproPath("/abs/a.json")&&!markup::reproPath("../a.json")&&
          !markup::reproPath("maps/../a.json")&&!markup::reproPath("C:/a.json")&&!markup::reproPath("maps//a.json")&&
          !markup::reproPath("maps\\a.json")&&!markup::reproPath(""),"logical content paths only");

    auto live=toy();
    for(int i=0;i<5;++i)live->step();
    check(developerEdit(*live,12.5,{3,0,1.25}),"MARKUP payload accepted by the Object owner");
    for(int i=0;i<4;++i)live->step();

    // Marked frame captured, then a further edit at the same paused tick.
    const auto entity=firstEntity(*live);
    const Entity recycled{entity.index,entity.gen+1};
    SimEvent event;
    event.a=entity;event.b=Entity{32,5};event.type=29;
    for(int i=0;i<65;++i)live->emit(SimEvent{});
    live->emit(event);
    event.a=recycled;event.type=30;live->emit(event);
    const auto before=live->checksum();
    const auto marked=markup::reproPoint(*live);
    check(marked.checksum==before&&live->checksum()==before,"event capture is read-only");
    check(marked.eventTail.size()==64&&marked.skippedEvents==3,"last 64 events only");
    event.a=entity;event.type=31;live->emit(event);
    check(developerEdit(*live,-2,{0,0,0}),"edit after capture");
    check(live->checksum()!=marked.checksum,"edit changed the authoritative state");
    auto replay=markup::reproReplay(*live,src,marked);
    check(replay.has_value(),"repro replay built");
    if(replay) {
        check(replay->endTick==marked.tick&&replay->finalChecksum==marked.checksum&&
              replay->commands.size()==marked.executedCount,"replay ends at the marked frame");
        Replay decoded;std::string err;
        check(decoded.decode(replay->encode(),&err),"replay encoding round trip");
        auto fresh=toy();
        check(markup::reproReaches(*fresh,decoded),"repro reaches the marked tick and checksum");
        const auto manifest=markup::reproManifest(*replay,{3,41,1280,720},2,"repro.rpl");
        char hex[24];std::snprintf(hex,sizeof hex,"%016llx",static_cast<unsigned long long>(marked.checksum));
        check(manifest.find(hex)!=std::string::npos&&manifest.find("\"tick\": "+std::to_string(marked.tick))!=std::string::npos&&
              manifest.find("\"serial\": 41")!=std::string::npos,"manifest names tick, checksum and frame");
        check(!Json::parse(manifest).has("entityTrace"),"no trace without selection");
        Replay quoted=decoded;
        quoted.mapPath="maps/\"entityTrace\".json";
        check(Json::parse(markup::reproManifest(quoted,{3,41,1280,720},2,"repro.rpl")).getStr("map")==quoted.mapPath,
              "escaped content path cannot change trace structure");
        const auto traced=markup::reproManifest(decoded,{3,41,1280,720},2,"repro.rpl",&marked,
            markup::ReproSelection{entity.packed(),false});
        const auto root=Json::parse(traced);
        const auto& trace=root["entityTrace"];
        check(trace.getStr("entity")==*markup::entityTarget(entity.packed())&&
              trace.getStr("selection")=="opaquePixel"&&trace.getStr("evidence")=="referencesOnly",
              "generation-safe mark and evidence source");
        check(trace["commands"].size()==2&&trace["commands"][0].getInt("tick")==5&&
              trace["commands"][0].getStr("field")=="value"&&trace["commands"][1].getStr("component")=="Transform"&&
              trace["commands"][1].getStr("edit")=="setField"&&trace["commands"][1].getInt("index")==1,
              "only replay edits before capture in execution order");
        check(trace["captureEvents"].size()==1&&trace["captureEvents"][0].getInt("type")==29&&
              trace["captureEvents"][0].getStr("other")=="entity:32:5"&&trace.getInt("eventsSkipped")==3,
              "event buffer frozen before later events, no generation aliasing");
        const std::vector<std::string> terms{"score","pos"};
        const auto scrubbed=markup::reproEntityTrace(decoded,marked,{entity.packed(),true},terms);
        check(scrubbed.getStr("selection")=="projectedCandidate"&&
              scrubbed["commands"][0].getStr("component")=="[redacted]"&&
              scrubbed["commands"][1].getStr("field")=="[redacted]","scrubbed labels on projected candidate");
        auto stale=marked;++stale.checksum;
        check(markup::reproEntityTrace(decoded,stale,{entity.packed(),false}).isNull()&&
              markup::reproEntityTrace(decoded,marked,{kNullEntity.packed(),false}).isNull(),
              "stale capture and null handle refused");
        Replay many;
        many.commands.resize(4300);
        auto point=markup::ReproPoint{0,0,many.commands.size(),true};
        for(auto& c:many.commands)c.target=recycled;
        many.commands.front().target=entity;
        many.commands.back().units={entity,entity};
        const auto source=markup::reproEntityTrace(many,point,{entity.packed(),false});
        check(source["commands"].size()==1&&source["commands"][0].getStr("role")=="source"&&
              source.getInt("commandsSkipped")==204,"bounded scan, selection and generation filter");
        for(auto& c:many.commands)c.target=entity;
        const auto capped=markup::reproEntityTrace(many,point,{entity.packed(),false});
        check(capped["commands"].size()==24&&capped["commands"][0].getInt("index")==4276&&
              capped["commands"][23].getStr("role")=="both"&&capped.getInt("commandsSkipped")==4276,
              "last 24 references, one per command");
        auto wrong=toy();
        for(int i=0;i<1;++i)wrong->step();
        check(!markup::reproReaches(*wrong,decoded),"refuses a simulation that already advanced");
    }
    // A later frame includes both edits and still reproduces exactly.
    for(int i=0;i<3;++i)live->step();
    const auto later=markup::reproPoint(*live);
    if(auto r=markup::reproReplay(*live,src,later)) {
        auto fresh=toy();
        check(markup::reproReaches(*fresh,*r),"repro with recorded edits reproduces the later frame");
    } else check(false,"later repro built");

    // Refusals: private paths, stale points, budgets.
    check(!markup::reproReplay(*live,{"toy","/abs/rules.json","maps/toy.json",0},later),"absolute path refused");
    auto stale=later;stale.executedCount+=1;
    check(!markup::reproReplay(*live,src,stale),"point beyond history refused");
    check(!markup::reproReplay(*live,src,markup::ReproPoint{}),"invalid point refused");
    check(!markup::reproReplay(*live,src,later,{1,64u<<20}),"command budget");
    check(!markup::reproReplay(*live,src,later,{1u<<20,16}),"encoded size budget");
    auto other=toy();
    check(!markup::reproReplay(*other,src,later),"other/restarted match refused");

    if(failures){std::cerr<<failures<<" failure(s)\n";return 1;}
    std::cout<<"markup_repro: all checks passed\n";
    return 0;
}
