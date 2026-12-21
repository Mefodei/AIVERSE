#include "demos/mechanics520/Runtime.h"
#include "tests/AlwaysCheck.h"
#include "engine/net/LockstepMode.h"
#include "engine/net/Protocol.h"
#include "engine/net/Rollback.h"
#include "imgui.h"
#include <iostream>
#include <set>

namespace {
// A scene change creates a new Simulation. Audit every instance before its first input.
void checkSceneAccess(lab::Runtime& run) {
    auto& sim=run.simulation();
#ifdef __EMSCRIPTEN__
    // Only the web host omits the audit. Native tests must catch a missing runtime opt-in.
    sim.setAccessAudit(true);
#endif
    AIVERSE_TEST_CHECK(sim.accessAudit() && sim.commandAccess());
}

void render(lab::Runtime& run,bool ru) {
    ImGui::NewFrame();
    run.draw(ru);
    ImGui::Render();
    AIVERSE_TEST_CHECK(ImGui::GetDrawData()->TotalVtxCount > 100);
}

// Compare the visible result of a late authoritative frame with on-time input.
// No packets or network state enter the browser demo.
void lateFrame(int index,int widget,bool cow) {
    using namespace aiverse;
    lab::Runtime live, predicted;
    for (auto* run : {&live,&predicted}) {
        AIVERSE_TEST_CHECK(run->start(index));
        checkSceneAccess(*run);
        if (widget==1) {
            run->pulse(0,0);
            if (&run->current()==&lab::glyph) run->pulse(1,0);
            for (int i=0;i<150;++i) run->step();
        }
    }
    auto& host=live.simulation();
    auto& remote=predicted.simulation();
    const auto start=host.tick();
    // Capture the semantic command emitted by InputFlow, never reconstruct a device binding.
    std::vector<Command> actions;
    host.setCommandSink([&](Command&& c) {
        c.tick=start;
        c.seq=100;
        actions.push_back(std::move(c));
        return start;
    });
    live.pulse(2,widget);
    host.setCommandSink(nullptr);
    AIVERSE_TEST_CHECK(actions.size()==1);
    host.submit(actions.front());
    live.step();
    live.step();
    net::SessionConfig config;
    config.incrementalWorldSnapshots=cow;
    const auto ignore=[](auto,const auto&) {};
    net::RollbackSession session(remote,config,{2},ignore,ignore);
    auto [server,client]=net::makeLoopbackPair({45,3,2026});
    const auto data=net::encode(net::TickBatchMsg{host.tick(),start,2,actions});
    server->send(data);
    server->send(data);
    net::Bytes packet;
    client->update(34);
    AIVERSE_TEST_CHECK(!client->recv(packet));
    AIVERSE_TEST_CHECK(session.update(.034,34)==2);
    AIVERSE_TEST_CHECK(live.status(false)!=predicted.status(false));
    client->update(55);
    for (int i=0;i<2;++i) {
        AIVERSE_TEST_CHECK(client->recv(packet));
        ByteReader reader(packet.data(),packet.size());
        net::TickBatchMsg frame;
        AIVERSE_TEST_CHECK(net::Msg(reader.u8())==net::Msg::TickBatch &&
                           net::decode(reader,frame) && reader.atEnd());
        session.confirm(frame.first,frame.count,frame.commands);
        AIVERSE_TEST_CHECK(session.update(0.,55)==0);
        AIVERSE_TEST_CHECK(!session.broken() && session.confirmedNext()==host.tick());
        AIVERSE_TEST_CHECK(session.stats().rollbacks==1 && session.stats().resimulatedTicks==2);
        AIVERSE_TEST_CHECK(live.status(false)==predicted.status(false));
        AIVERSE_TEST_CHECK(live.status(true)==predicted.status(true));
    }
    // Continue through movement, decay and double playback after correction.
    for (int i=0;i<150;++i) {
        session.confirm(remote.tick(),1,{});
        live.step();
        AIVERSE_TEST_CHECK(session.update(1./60,72+17*i)==1);
        AIVERSE_TEST_CHECK(remote.tick()==host.tick() && predicted.status(false)==live.status(false));
    }
    AIVERSE_TEST_CHECK(host.accessViolations().empty() && remote.accessViolations().empty());
}

void exercise(int index,int device) {
    lab::Runtime run;
    AIVERSE_TEST_CHECK(!run.start(-1));
    AIVERSE_TEST_CHECK(run.start(index));
    checkSceneAccess(run);
    const auto& sim = run.simulation();
    const auto initial = run.status(false);
    AIVERSE_TEST_CHECK(!initial.empty() && initial != run.status(true));
    run.pulse(-1,0);
    run.pulse(4,1);
    run.pulse(device,14);
    run.pulse(device,-1);
    AIVERSE_TEST_CHECK(run.status(false)==initial && index==run.index());
    run.cancel();
    render(run,false);
    auto advance = [&](int widget) {
        run.pulse(device,widget);
        for (int i=0;i<180;++i) run.step();
        AIVERSE_TEST_CHECK(sim.accessViolations().empty());
        render(run,true);
        return run.status(false);
    };
    auto first = advance(0);
    AIVERSE_TEST_CHECK(first!=initial);
    if (&run.current()==&lab::glyph) first=advance(0);
    const auto second = advance(1);
    AIVERSE_TEST_CHECK(second!=first);
    if (&run.current()==&lab::chronos) AIVERSE_TEST_CHECK(second.find("Vault open")!=std::string::npos);
    if (&run.current()==&lab::glyph) AIVERSE_TEST_CHECK(second=="Gate open");
    if (&run.current()==&lab::fold) AIVERSE_TEST_CHECK(advance(0).starts_with("Crossing denied"));
    run.pulse(device,0);
    run.pulse(device,2);
    checkSceneAccess(run);
    AIVERSE_TEST_CHECK(run.simulation().tick()==0 && run.status(false)==initial);
    run.step();
    AIVERSE_TEST_CHECK(run.simulation().accessViolations().empty());
    run.pulse(device,0);
    const int next = (index+1)%int(lab::exhibits.size());
    run.pulse(device,next+3);
    checkSceneAccess(run);
    AIVERSE_TEST_CHECK(run.index()==next && run.simulation().tick()==0);
    run.step();
    lab::Runtime clean;
    AIVERSE_TEST_CHECK(clean.start(next));
    checkSceneAccess(clean);
    clean.step();
    AIVERSE_TEST_CHECK(clean.status(false)==run.status(false));
}
}
int main() {
    ImGui::CreateContext();
    auto& io=ImGui::GetIO();
    io.DisplaySize={800,400};
    io.IniFilename=nullptr;
    unsigned char* pixels=nullptr;
    int width=0,height=0;
    io.Fonts->GetTexDataAsRGBA32(&pixels,&width,&height);
    std::set<std::string> ids;
    for (int i=0;i<int(lab::exhibits.size());++i) {
        std::cout << lab::exhibits[i]->id << std::endl;
        AIVERSE_TEST_CHECK(ids.emplace(lab::exhibits[i]->id).second);
        for (int device=0;device<4;++device) exercise(i,device);
        if (aiverse::net::lockstepSupported()) {
            for (int widget : {0,1})
                for (bool cow : {false,true}) lateFrame(i,widget,cow);
        }
    }
    if (aiverse::net::lockstepSupported())
        std::cout << "44 delayed and duplicate TickBatch scenarios passed" << std::endl;
    ImGui::DestroyContext();
}
