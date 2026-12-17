#include "apps/client/MarkupCausesView.h"
#include "tests/AlwaysCheck.h"
#include <chrono>
#include <cstdio>

using namespace aiverse;
#if defined(AIVERSE_CAUSES_METAL)
void captureHistory(const markup::CauseReport&);
#endif
namespace {
struct Calibration {};
struct Meter { std::int64_t value=10; };
class Fixture final: public GameModule {
public:
    std::string name() const override { return "fixture"; }
    int result(Simulation&) override { return 0; }
    void setup(Simulation& s,const Json&,const Json&) override {
        const auto e=s.world().create();
        s.world().add<Meter>(e,Meter{});
        s.registerLiveEditField({"Meter","value","Level",LiveEditValue::Integer,
            [](Simulation& sim,Entity h,std::span<const int64_t> v){
                if(auto* meter=sim.world().tryGet<Meter>(h)){meter->value=v[0];return true;}
                return false;
            },
            [](const Simulation& sim,Entity h,std::vector<int64_t>& v){
                (void)sim.world().resourceConst<Calibration>();
                if(const auto* m=sim.world().tryGetConst<Meter>(h)){v={m->value};return true;}
                return false;
            }});
        s.registerLiveEditField({"Meter","error","Error fixture",LiveEditValue::Integer,
            [](Simulation&,Entity,std::span<const int64_t>){return false;},
            [](const Simulation&,Entity,std::vector<int64_t>&)->bool{throw std::runtime_error("probe");}});
        s.addSystem(SystemAccess::named("meter.delivery").write<Meter>().stage("rules"),[](Simulation& sim){
            const auto snapshot=sim.events();
            for(size_t i=0;i<snapshot.size();++i) {
                const auto& event=snapshot[i];
                if(event.type!=60&&event.type!=61)continue;
                sim.deliverEvent(i,[&]{
                    if(event.type==60) {
                        Command c;c.type=11;c.player=1;c.target=event.a;
                        sim.submit(std::move(c));
                    } else sim.world().get<Meter>(event.a).value=23;
                });
            }
        });
        s.addSystem(SystemAccess::named("meter.drift").write<Meter>().stage("rules"),[](Simulation& sim){
            if(sim.tick()<2)return;
            sim.world().each<Meter>([](Entity,Meter& m){++m.value;});
        });
    }
    void applyCommand(Simulation& sim,const Command& c) override {
        if(!sim.world().alive(c.target))return;
        if(c.type==16)sim.world().get<Meter>(c.target).value=37;
        if(c.type==14) {
            for(std::size_t i=0;i<=ExecutionTrace::pendingLimit;++i) {
                Command later;later.type=11;later.player=1;later.target=c.target;
                later.tick=i<ExecutionTrace::pendingLimit?4:1;
                sim.submit(std::move(later));
            }
        }
        if(c.type==15) {
            sim.emit(SimEvent{});
            const auto descend=[&](auto&& recurse,int remaining)->void {
                if(remaining)sim.deliverEvent(0,[&]{recurse(recurse,remaining-1);});
                else sim.world().get<Meter>(c.target).value=44;
            };
            descend(descend,12);
        }
        if(c.type==13) {
            SimEvent unrelated;unrelated.type=65500;unrelated.a=Entity{1234,17};
            sim.emit(unrelated);
        }
        if(c.type==12) {
            for(int i=0;i<257;++i)sim.emit(SimEvent{});
        }
        if(c.type==10||c.type==11||c.type==12) {
            SimEvent event;event.type=c.type==10?60:61;event.a=c.target;
            sim.emit(event);
        }
    }
    void hashState(Simulation& sim,Hasher& h) override {
        sim.world().each<Meter>([&](Entity e,Meter& m){h.u64(e.packed());h.u64(std::uint64_t(m.value));});
    }
};
struct Match {
    Simulation sim{SimConfig{17,20,1,true},std::make_unique<Fixture>()};
    Entity entity=kNullEntity;
    Match() {
        sim.setup(Json::object(),Json::parse(R"({"players":[{"name":"a"}]})"));
        sim.world().each<Meter>([&](Entity e,Meter&){entity=e;});
    }
    void arm(){AIVERSE_TEST_CHECK(sim.traceField(entity,"Meter","value"));}
    void start(int type=10){
        Command c;c.type=std::uint16_t(type);c.seq=41;c.target=entity;c.player=1;
        sim.inject(std::move(c));
    }
};
using Kind=ExecutionTrace::Kind;
using Stop=ExecutionTrace::Stop;

void checkUi(const markup::CauseReport& r) {
    i18n::Localization loc;
    for(const std::string lang:{"en","ru"})loc.addTable(lang,Json::parseFile("engine/assets/lang/"+lang+".json"));
    ImGui::CreateContext();
    auto& io=ImGui::GetIO();
    io.IniFilename=nullptr;io.LogFilename=nullptr;
    unsigned char* pixels=nullptr;int w=0,h=0;
    io.Fonts->GetTexDataAsRGBA32(&pixels,&w,&h);
    AIVERSE_TEST_CHECK(pixels&&w&&h);
    for(const int width:{320,720}) {
        io.DisplaySize={float(width),640};
        ImGui::NewFrame();
        ImGui::SetNextWindowSize(io.DisplaySize);
        ImGui::SetNextWindowPos({0,0});
        ImGui::Begin("MARKUP");
        loc.setLanguage(width==320?"ru":"en",{});
        AIVERSE_TEST_CHECK(loc.has("markup.trace.title"));
        client::MarkupCausesView::drawHistory(r,loc);
        ImGui::End();ImGui::Render();
        const auto* draw=ImGui::GetDrawData();
        AIVERSE_TEST_CHECK(draw&&draw->Valid&&draw->TotalVtxCount>150);
    }
    // Exercise the real popup controls through ImGui's widget test input only.
    // Probe the visible child rectangle so this test tolerates style/font changes.
    Match m;
    const auto capture=markup::reproPoint(m.sim);
    client::MarkupCausesView view;
    ImVec2 begin{},end{};
    bool marked=false;
    const auto frame=[&]{
        ImGui::NewFrame();
        ImGui::SetNextWindowSize(io.DisplaySize);
        ImGui::SetNextWindowPos({0,0});
        ImGui::Begin("MARKUP");
        ImGui::SetNextItemOpen(true);
        view.draw(m.sim,capture,loc,[&]()->std::optional<markup::ReproSelection>{
            if(!marked)return {};
            return markup::ReproSelection{m.entity.packed(),true};
        });
        begin=ImGui::GetItemRectMin();end=ImGui::GetItemRectMax();
        ImGui::End();ImGui::Render();
    };
    frame();frame();
    const auto click=[&](float y) {
        io.AddMousePosEvent(begin.x+20,y);frame();
        io.AddMouseButtonEvent(0,true);frame();
        io.AddMouseButtonEvent(0,false);frame();
    };
    for(float y=begin.y+2;y<end.y&&view.message.empty();y+=5)click(y);
    AIVERSE_TEST_CHECK(!view.target&&view.message==loc.tr("markup.trace.missingPick")&&!m.sim.executionTrace());
    marked=true;
    for(float y=begin.y+2;y<end.y&&!m.sim.executionTrace();y+=5)click(y);
    AIVERSE_TEST_CHECK(view.target&&view.target->projected&&m.sim.executionTrace());
    AIVERSE_TEST_CHECK(m.sim.executionTrace()->entity()==m.entity&&m.sim.executionTrace()->field()=="value");
    m.start();m.sim.step();m.sim.step();
    AIVERSE_TEST_CHECK(markup::reproPoint(m.sim).causes->nodes.back().kind==Kind::Change);
    ImGui::DestroyContext();
}
void chain() {
    Match traced,plain;
    auto& sim=traced.sim;
    AIVERSE_TEST_CHECK(!sim.traceField(traced.entity,"Meter","missing"));
    AIVERSE_TEST_CHECK(!sim.traceField(traced.entity,"Meter","error"));
    traced.arm();traced.start();plain.start();
    sim.setAccessAudit(true);
    sim.setAccessDiscovery(true);
    plain.sim.setAccessDiscovery(true);
    AIVERSE_TEST_CHECK(sim.beginProfileWindow([]()->std::int64_t{static std::int64_t n=0;return ++n;},2));
    for(int i=0;i<3;++i) {
        sim.step();plain.sim.step();
        AIVERSE_TEST_CHECK(sim.checksum()==plain.sim.checksum());
    }
    AIVERSE_TEST_CHECK(sim.accessViolations().empty());
    for(const auto& [name,access]:plain.sim.discoveredAccess()) {
        const auto& observed=sim.discoveredAccess().at(name);
        AIVERSE_TEST_CHECK(observed.reads==access.reads&&observed.resourceReads==access.resourceReads);
        AIVERSE_TEST_CHECK(observed.writes==access.writes&&observed.resourceWrites==access.resourceWrites);
    }
    AIVERSE_TEST_CHECK(!sim.profileWindowActive()&&sim.profileStepTimes().size()==2);
    const auto marked=markup::reproPoint(sim);
    AIVERSE_TEST_CHECK(marked.causes);
    const auto& report=*marked.causes;
    const auto& drift=report.nodes.back();
    AIVERSE_TEST_CHECK(drift.kind==Kind::Change&&drift.tick==2&&report.value(drift.after)=="24");
    AIVERSE_TEST_CHECK(report.find(drift.parent)->system=="meter.drift");
    auto* n=report.find(drift.previous);
    AIVERSE_TEST_CHECK(n&&n->kind==Kind::Change&&n->tick==1&&report.value(n->before)=="10");
    AIVERSE_TEST_CHECK(report.value(n->after)=="23");
    for(int tick=1;tick>=0;--tick) {
        n=report.find(n->parent);
        AIVERSE_TEST_CHECK(n&&n->kind==Kind::Delivery&&report.find(n->context)->system=="meter.delivery");
        n=report.find(n->parent);
        AIVERSE_TEST_CHECK(n&&n->kind==Kind::Event&&n->a==traced.entity&&n->type==60+tick);
        n=report.find(n->parent);
        AIVERSE_TEST_CHECK(n&&n->kind==Kind::Command&&n->type==10+tick&&int(n->tick)==tick);
    }
    AIVERSE_TEST_CHECK(!n->parent&&n->seq==41);
    const auto replay=markup::reproReplay(sim,{"fixture","rules.json","maps/probe.json",9},marked);
    AIVERSE_TEST_CHECK(replay);
    Match fresh;
    AIVERSE_TEST_CHECK(markup::reproReaches(fresh.sim,*replay));
    const auto pick=markup::ReproSelection{traced.entity.packed(),false};
    const auto text=markup::reproManifest(*replay,{1,2,320,480},0,"repro.avreplay",&marked,pick);
    const auto saved=Json::parse(text);
    AIVERSE_TEST_CHECK(saved["causalTrace"]["nodes"].size()==report.nodes.size());
    AIVERSE_TEST_CHECK(saved["causalTrace"].getStr("field")=="value");
    const auto wrong=markup::ReproSelection{traced.entity.packed()+(1ull<<32),false};
    AIVERSE_TEST_CHECK(!Json::parse(markup::reproManifest(*replay,{1,2,320,480},0,"repro.avreplay",&marked,wrong)).has("causalTrace"));
    const std::vector<std::string> terms{"Meter","delivery","value"};
    const auto redacted=report.json(terms).dump();
    AIVERSE_TEST_CHECK(redacted.find("Meter")==std::string::npos&&redacted.find("meter.delivery")==std::string::npos);
    checkUi(report);
#if defined(AIVERSE_CAUSES_METAL)
    captureHistory(report);
#endif
    sim.step();AIVERSE_TEST_CHECK(report.nodes.back().tick==2);
    SimSnapshot snap;sim.saveState(snap);sim.loadState(snap);
    AIVERSE_TEST_CHECK(!sim.executionTrace());
    AIVERSE_TEST_CHECK(!markup::reproReplay(sim,{"fixture","rules.json","maps/probe.json",9},marked));
}
// The command phase belongs to the ECS access audit even with MARKUP
// watching a single command. A missing write declaration must still be seen.
void commandAudit() {
    Match traced, control;
    traced.arm();
    for(auto* m:{&traced,&control}) {
        m->sim.setCommandAccess(SystemAccess::named("commands").read<Meter>());
        m->sim.setAccessAudit(true);
        m->sim.setAccessDiscovery(true);
        m->start(16);
        m->sim.step();
        const auto& violations=m->sim.accessViolations();
        AIVERSE_TEST_CHECK(violations.size()==1&&violations.front().system=="commands");
        AIVERSE_TEST_CHECK(!violations.front().resource&&violations.front().type==accessId<Meter>());
    }
    AIVERSE_TEST_CHECK(traced.sim.checksum()==control.sim.checksum());
    // E4.2b discovers real command accesses. Inspector sampling between
    // callbacks must not add component reads to that declaration.
    const auto& actual=traced.sim.discoveredAccess().at("commands");
    const auto& baseline=control.sim.discoveredAccess().at("commands");
    AIVERSE_TEST_CHECK(actual.reads==baseline.reads);
    AIVERSE_TEST_CHECK(actual.writes==baseline.writes);
    AIVERSE_TEST_CHECK(actual.resourceReads==baseline.resourceReads);
    const auto& trace=*traced.sim.executionTrace();
    const auto& change=trace.nodes().back();
    AIVERSE_TEST_CHECK(change.kind==Kind::Change&&change.before.words[0]==10&&change.after.words[0]==37);
    const auto* cause=trace.find(change.parent);
    AIVERSE_TEST_CHECK(cause&&cause->kind==Kind::Command&&cause->type==16&&cause->seq==41);
    Match declared;
    declared.arm();
    declared.sim.setCommandAccess(SystemAccess::named("commands").write<Meter>());
    declared.sim.setAccessAudit(true);
    declared.start(16);
    declared.sim.step();
    AIVERSE_TEST_CHECK(declared.sim.accessViolations().empty());
    AIVERSE_TEST_CHECK(declared.sim.checksum()==control.sim.checksum());
}
void limits() {
    Match overflow;overflow.arm();overflow.start(12);overflow.sim.step();
    const auto* o=overflow.sim.executionTrace();
    AIVERSE_TEST_CHECK(o&&o->missingOrigins()&&o->nodes().back().kind==Kind::Change);
    AIVERSE_TEST_CHECK(!o->find(o->nodes().back().parent)->parent);
    Match loss;loss.arm();loss.sim.world().destroy(loss.entity);
    const auto replacement=loss.sim.world().create();
    loss.sim.world().add<Meter>(replacement,Meter{});
    loss.sim.step();
    AIVERSE_TEST_CHECK(loss.sim.executionTrace()->status()==Stop::Unavailable);
    AIVERSE_TEST_CHECK(!loss.sim.traceField(loss.entity,"Meter","value"));
    Match unknown;unknown.arm();unknown.sim.world().get<Meter>(unknown.entity).value=32;unknown.sim.step();
    AIVERSE_TEST_CHECK(unknown.sim.executionTrace()->nodes().front().parent==0);
    unknown.sim.stopTracing();AIVERSE_TEST_CHECK(unknown.sim.executionTrace()->status()==Stop::User);
    unknown.sim.setCommandSink([](Command&&){return 0u;});
    AIVERSE_TEST_CHECK(!unknown.sim.executionTrace()&&!unknown.sim.traceField(unknown.entity,"Meter","value"));
    Match deep;deep.arm();deep.start(15);deep.sim.step();
    AIVERSE_TEST_CHECK(deep.sim.executionTrace()->status()==Stop::DepthLimit);
    AIVERSE_TEST_CHECK(deep.sim.world().get<Meter>(deep.entity).value==44);
    Match full;full.arm();full.start(14);full.sim.step();full.sim.step();
    const auto& q=*full.sim.executionTrace();
    AIVERSE_TEST_CHECK(q.missingOrigins()&&q.nodes().back().kind==Kind::Change);
    const auto* command=q.find(q.find(q.find(q.nodes().back().parent)->parent)->parent);
    AIVERSE_TEST_CHECK(command&&command->kind==Kind::Command&&command->parent==0);
    Match duplicate;duplicate.arm();duplicate.start();duplicate.sim.step();
    Command collision;collision.tick=1;collision.player=1;collision.seq=1;collision.type=11;collision.target=duplicate.entity;
    duplicate.sim.inject(collision);duplicate.sim.step();
    const auto& t=*duplicate.sim.executionTrace();
    const auto& change=t.nodes().back();
    AIVERSE_TEST_CHECK(change.kind==Kind::Change&&t.missingOrigins()>0);
    AIVERSE_TEST_CHECK(!t.find(t.find(t.find(change.parent)->parent)->parent)->parent);
}
void liveEdits() {
    Match local;local.arm();local.start(13);local.sim.step();
    LiveEdit edit;
    edit.entity=local.entity;edit.component="Meter";edit.field="value";edit.value={47};
    AIVERSE_TEST_CHECK(local.sim.applyLiveEdit(edit)==LiveEditResult::Ok);
    const auto& trace=*local.sim.executionTrace();
    const auto& change=trace.nodes().back();
    AIVERSE_TEST_CHECK(change.kind==Kind::Change&&change.before.words[0]==10&&change.after.words[0]==47);
    const auto* origin=trace.find(change.parent);
    AIVERSE_TEST_CHECK(origin&&origin->kind==Kind::Command&&origin->type==kLiveEditCommand&&origin->player==0);
    const auto target=markup::ReproSelection{local.entity.packed(),false};
    local.sim.step();
    const auto point=markup::reproPoint(local.sim);
    const auto recorded=markup::reproReplay(local.sim,{"fixture","rules.json","maps/probe.json",9},point);
    AIVERSE_TEST_CHECK(recorded);
    Match fresh;
    AIVERSE_TEST_CHECK(markup::reproReaches(fresh.sim,*recorded));
    const auto saved=Json::parse(markup::reproManifest(*recorded,{1,2,320,480},0,"repro.avreplay",&point,target));
    AIVERSE_TEST_CHECK(saved["causalTrace"]["nodes"].size()==2);
    AIVERSE_TEST_CHECK(saved["causalTrace"].dump().find("1234:17")==std::string::npos);
    auto numeric=*point.causes;
    numeric.kind=LiveEditValue::Vec3;
    AIVERSE_TEST_CHECK(numeric.value({{-32768,65536,1}})=="-0.5, 1, 0.0000152587890625");
    local.sim.clearTrace();
    AIVERSE_TEST_CHECK(!local.sim.executionTrace());
}
void budget() {
    for(bool watched:{false,true}) {
        Match m;
        if(watched)m.arm();
        const auto start=std::chrono::steady_clock::now();
        for(unsigned i=0;i<=ExecutionTrace::tickLimit;++i)m.sim.step();
        const auto us=std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-start).count();
        std::printf("601 ticks, two systems, one field, watch %s: %lld us\n",watched?"on":"off",static_cast<long long>(us));
        if(!watched)continue;
        const auto& t=*m.sim.executionTrace();
        AIVERSE_TEST_CHECK(t.evicted()>0&&t.nodes().size()==ExecutionTrace::capacity&&t.status()==Stop::TickLimit);
        const auto report=markup::CauseReport(t).json().dump(-1);
        std::printf("node bytes %zu, retained %zu, report bytes %zu\n",sizeof(ExecutionTrace::Node),t.nodes().size(),report.size());
        AIVERSE_TEST_CHECK(report.size()<262144);
    }
}
} // namespace
int main() {
    chain();commandAudit();limits();liveEdits();budget();
    std::puts("markup_causes: all checks passed");
}
