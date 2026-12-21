#include <aiverselib/mechanics/project/ProjectMechanics.h>
#include "engine/net/Conn.h"
#include "engine/net/Crypto.h"
#include "engine/net/LockstepMode.h"
#include "engine/net/Protocol.h"
#include "engine/net/Rollback.h"
#include "tests/AlwaysCheck.h"
#include <algorithm>
#include <iostream>
#include <map>
#include <set>

namespace {
using namespace aiverse;
namespace m=lib::mechanics;
namespace ma=m::authoring;
using Checksums=std::vector<std::pair<uint32_t,uint64_t>>;
constexpr uint32_t rate=20, frameMs=1000/rate;

std::unique_ptr<Simulation> start(const Json& rules,const Json& map) {
    std::vector<game::NativeDefinition> defs{{"project_mechanics",1,ma::createProjectMechanics}};
    auto sim=std::make_unique<Simulation>(SimConfig{41,rate,0,true},
                                          std::make_unique<game::GameCore>(std::move(defs)));
    sim->setup(rules,map);
    sim->setAccessAudit(true);
    return sim;
}

struct Action {
    const char* name;
    Entity unit;
    std::vector<int64_t> args{};
    bool allowed=true;
};

// Local issue times. The reference closes each tick before its InputFrame
// arrives and carries late input to the next tick as ServerMatch does.
std::map<uint32_t,Action> schedule(const std::vector<Entity>& ids) {
    const auto runner=ids.at(0), witness=ids.at(1), stand=ids.at(2), panel=ids.at(3);
    const auto opponent=ids.at(4), gate=ids.at(5);
    auto target=[](Entity e){return std::vector<int64_t>{int64_t(e.packed())};};
    return {
        {0,{"nexus_pulse",runner}},
        {1,{"oath_equip",runner}},
        {2,{"forensics_interview",runner,target(witness)}},
        {3,{"glyph_learn",runner,target(gate)}},
        {4,{"glyph_toggle",runner,target(gate)}},
        {5,{"polaris_engage",stand,target(runner)}},
        {9,{"polaris_release",stand}},
        {10,{"resonance_drive",stand,{160}}},
        {11,{"umbra_pin",stand,target(runner)}},
        {13,{"umbra_release",stand}},
        {14,{"resonance_stop",stand}},
        {15,{"chronos_move",runner,{q16(5_fx),q16(4_fx)}}},
        {16,{"palimpsest_break",panel}},
        {17,{"parallax_far",panel}},
        {18,{"fold_toggle",panel}},
        {19,{"fold_cross",witness,target(panel),false}},
        {20,{"fold_toggle",panel}},
        {21,{"fold_cross",witness,target(panel)}},
        {29,{"chronos_echo",runner}},
        {30,{"palimpsest_restore",panel}},
        {31,{"parallax_near",panel}},
        {32,{"glyph_toggle",runner,target(gate)}},
        {33,{"resonance_drive",stand,{20001},false}},
        {34,{"polaris_engage",stand,target(opponent),false}},
        {35,{"nexus_pulse",witness,{},false}},
        {36,{"nexus_pulse",opponent,{},false}}
    };
}

void issue(Simulation& client,const Action& card) {
    const auto& defs=game::scriptCommands(client.world());
    const int index=game::scriptCommandIndex(defs,card.name);
    AIVERSE_TEST_CHECK(index>=0 && defs[index].native=="project_mechanics" && defs[index].card);
    Command cmd;
    cmd.player=1;
    cmd.type=game::kCmdScript;
    cmd.param=index;
    cmd.units={card.unit};
    cmd.args=card.args;
    AIVERSE_TEST_CHECK(client.submit(cmd)==client.tick());
}

template<class Message>
Message receive(net::Conn& conn,net::Msg kind) {
    net::Bytes bytes;
    AIVERSE_TEST_CHECK(conn.recv(bytes));
    ByteReader reader(bytes.data(),bytes.size());
    Message msg;
    AIVERSE_TEST_CHECK(net::Msg(reader.u8())==kind && net::decode(reader,msg) && reader.atEnd());
    return msg;
}

// Check observable effects as well as hashes. An empty or uniformly rejected
// command stream must never count as a successful agreement.
void checkEffects(const Simulation& sim) {
    const auto& w=sim.world();
    const auto& ids=game::mapPlaced(w);
    const auto runner=ids[0],witness=ids[1],stand=ids[2],panel=ids[3],gate=ids[5];
    if(sim.tick()>=4) {
        AIVERSE_TEST_CHECK(w.tryGetConst<game::Unit>(runner)->hp==75_fx);
        AIVERSE_TEST_CHECK(w.tryGetConst<game::Unit>(witness)->hp==95_fx);
        AIVERSE_TEST_CHECK(w.resourceConst<m::NexusDamageCursor>()->lastEventId==1);
        AIVERSE_TEST_CHECK(!w.tryGetConst<lib::systems::OathState>(runner)->count);
        AIVERSE_TEST_CHECK(w.tryGetConst<m::InventoryEquipment>(runner)->slots.size()==1);
        AIVERSE_TEST_CHECK(w.tryGetConst<society::Person>(runner)->knowledge==6);
    }
    if(sim.tick()==8) {
        AIVERSE_TEST_CHECK(!w.tryGetConst<game::BridgeLaid>(gate)->laid);
        AIVERSE_TEST_CHECK(w.tryGetConst<ma::MagnetGrip>(stand)->target==runner);
        AIVERSE_TEST_CHECK(w.tryGetConst<Transform>(runner)->pos.z>4_fx);
    }
    if(sim.tick()==13 || sim.tick()==14) {
        AIVERSE_TEST_CHECK(w.tryGetConst<ma::ShadowHold>(stand)->target==runner);
        const auto* drive=w.tryGetConst<ma::ResonanceDrive>(stand);
        AIVERSE_TEST_CHECK(drive->frequencyHz==160_fx && drive->level>0_fx);
        if(sim.tick()==14)AIVERSE_TEST_CHECK(drive->rises==1);
    }
    if(sim.tick()==31) {
        AIVERSE_TEST_CHECK(w.countExisting<ma::TimeDouble>()==1);
        AIVERSE_TEST_CHECK(w.tryGetConst<m::StructureState>(panel)->pieces.empty());
        AIVERSE_TEST_CHECK(w.tryGetConst<m::CarryableDef>(panel)->half.x==2_fx);
        AIVERSE_TEST_CHECK(w.tryGetConst<Transform>(witness)->pos.x>19_fx);
    }
    if(sim.tick()>=40) {
        AIVERSE_TEST_CHECK(w.tryGetConst<game::BridgeLaid>(gate)->laid);
        AIVERSE_TEST_CHECK(w.tryGetConst<m::StructureState>(panel)->pieces.at(1).health==80);
        AIVERSE_TEST_CHECK(w.tryGetConst<m::CarryableDef>(panel)->half.x==1_fx);
        AIVERSE_TEST_CHECK(w.tryGetConst<lib::systems::GlyphGateCursor>(runner)->lastEvent==2);
    }
}

Checksums play(const Json& rules,const Json& map,bool cow) {
    auto reference=start(rules,map),client=start(rules,map);
    const auto cards=schedule(game::mapPlaced(client->world()));
    std::set<std::string> admitted;
    size_t denied=0;
    auto [serverWire,clientWire]=net::makeLoopbackPair({frameMs,0,41});
    net::SessionConfig cfg;
    cfg.inputDelay=0;
    cfg.checksumInterval=1;
    cfg.incrementalWorldSnapshots=cow;
    cfg.retainCheckpoints=true;
    Checksums expected,reported;
    net::RollbackSession session(*client,cfg,{1},
        [&](uint32_t t,const auto& commands) {
            clientWire->send(net::encode(net::InputFrameMsg{t,commands}));
        },
        [&](uint32_t t,uint64_t hash) {
            AIVERSE_TEST_CHECK(t==reported.size()+1 && t<=expected.size());
            if(hash!=expected.at(t-1).second)
                std::cerr<<"Workshop checksum mismatch at tick "<<t<<", COW="<<cow<<'\n';
            AIVERSE_TEST_CHECK(hash==expected.at(t-1).second);
            reported.emplace_back(t,hash);
        });
    AIVERSE_TEST_CHECK(client->world().cowSnapshotsEnabled()==cow);
    std::vector<Command> batch;
    net::Bytes packet;
    uint32_t batches=0,corrections=0;
    int result=0;
    for(uint32_t t=0;!result && t<6100;++t) {
        const uint64_t now=uint64_t(t)*frameMs;
        serverWire->update(now);
        const auto due=t ? cards.find(t-1) : cards.end();
        if(t) {
            auto input=receive<net::InputFrameMsg>(*serverWire,net::Msg::InputFrame);
            AIVERSE_TEST_CHECK(input.tick==t-1 && input.commands.size()==size_t(due!=cards.end()));
            for(auto& c:input.commands) {
                AIVERSE_TEST_CHECK(c.type==game::kCmdScript && c.tick==input.tick && c.seq==1 && c.player==1);
                c.tick=t;
                reference->inject(c);
                batch.push_back(c);
            }
        }
        AIVERSE_TEST_CHECK(!serverWire->recv(packet));
        reference->step();
        const uint32_t end=t+1;
        AIVERSE_TEST_CHECK(reference->tick()==end);
        result=reference->result();
        expected.emplace_back(end,reference->checksum());
        if(due!=cards.end()) {
            const auto* cursor=reference->world().tryGetConst<ma::ActionCursor>(reference->playerEntity(1));
            const bool accepted=cursor && cursor->accepted && cursor->tick==t && cursor->sequence==1;
            AIVERSE_TEST_CHECK(accepted==due->second.allowed);
            if(accepted)admitted.insert(due->second.name);
            else ++denied;
        }
        if(auto it=cards.find(t);it!=cards.end())issue(*client,it->second);
        AIVERSE_TEST_CHECK(session.update(1./rate,now)==1 && session.tick()==end);
        AIVERSE_TEST_CHECK(!session.broken() && !session.confirmedResult());
        AIVERSE_TEST_CHECK(reference->accessViolations().empty() && client->accessViolations().empty());
        const uint32_t first=session.confirmedNext();
        AIVERSE_TEST_CHECK(reported.size()==first);
        if(!result && end-first<cfg.rollbackWindow && end!=4 && end!=8 && end!=13 &&
           end!=14 && end!=16 && end!=24 && end!=31 && end!=34 && end!=40)continue;
        const auto before=session.stats().rollbacks;
        const bool changed=client->checksum()!=expected.back().second;
        if(changed)++corrections;
        if(end==31) {
            // The client has already restored the panel. Undo that prediction
            // while the time double and far-field carryable remain live.
            AIVERSE_TEST_CHECK(changed);
            const auto panel=game::mapPlaced(client->world())[3];
            AIVERSE_TEST_CHECK(!client->world().get<m::StructureState>(panel).pieces.empty());
        }
        AIVERSE_TEST_CHECK(!session.checkpoint(end,expected.back().second));
        const auto data=net::encode(net::TickBatchMsg{end,first,end-first,batch});
        serverWire->send(data);
        serverWire->send(data);
        AIVERSE_TEST_CHECK(!clientWire->recv(packet));
        clientWire->update(now+frameMs);
        for(unsigned copy=0;copy<2;++copy) {
            const auto frame=receive<net::TickBatchMsg>(*clientWire,net::Msg::TickBatch);
            AIVERSE_TEST_CHECK(frame.first==first && frame.serverTick==end && frame.count==end-first);
            const auto prior=session.stats().rollbacks;
            session.confirm(frame.first,frame.count,frame.commands);
            AIVERSE_TEST_CHECK(session.update(0.,now+frameMs)==0 && !session.broken());
            if(copy)AIVERSE_TEST_CHECK(session.stats().rollbacks==prior);
            if(changed)AIVERSE_TEST_CHECK(session.stats().rollbacks==before+1);
            AIVERSE_TEST_CHECK(session.confirmedNext()==end && reported.size()==end);
            AIVERSE_TEST_CHECK(client->checksum()==expected.back().second);
            AIVERSE_TEST_CHECK(session.confirmedResult()==result && client->accessViolations().empty());
        }
        AIVERSE_TEST_CHECK(!clientWire->recv(packet));
        AIVERSE_TEST_CHECK(session.checkpoint(end,client->checksum()));
        AIVERSE_TEST_CHECK(!session.checkpoint(end,client->checksum()^1u));
        checkEffects(*client);
        batch.clear();
        ++batches;
    }
    const auto& stats=session.stats();
    AIVERSE_TEST_CHECK(result && session.resultTick()==reference->tick());
    AIVERSE_TEST_CHECK(session.resultHash()==reference->checksum());
    AIVERSE_TEST_CHECK(session.confirmedChecksums()==expected && reported==expected);
    AIVERSE_TEST_CHECK(admitted.size()==19 && admitted.size()==game::scriptCommands(client->world()).size());
    AIVERSE_TEST_CHECK(denied==5 && corrections>=3 && stats.rollbacks>=corrections && stats.maxRollback>=4);
    AIVERSE_TEST_CHECK(stats.predictedTicks==session.tick() && !stats.stallUpdates);
    std::cout<<"PASS Workshop COW="<<cow<<", "<<admitted.size()<<" cards, "<<denied<<" denied, "
             <<batches<<" duplicate batches, "<<stats.rollbacks<<" rollbacks, "<<stats.resimulatedTicks
             <<" resimulated, "<<reported.size()<<" confirmed ticks, result "<<result
             <<", hash "<<std::hex<<session.resultHash()<<std::dec<<std::endl;
    return reported;
}

// Replay both relay journals through GameCore. A matching final hash alone
// cannot establish which input history survived the handover.
void verifyRecovery(const Json& rules,const Json& map,const Json& before,const Json& after,uint32_t delay) {
    auto decode=[](const Json& cp) {
        net::Bytes bytes;
        AIVERSE_TEST_CHECK(net::fromHexString(cp.getStr("history"),bytes));
        ByteReader reader(bytes.data(),bytes.size());
        net::TickBatchMsg batch;
        AIVERSE_TEST_CHECK(net::Msg(reader.u8())==net::Msg::TickBatch);
        AIVERSE_TEST_CHECK(net::decode(reader,batch) && reader.atEnd());
        AIVERSE_TEST_CHECK(!batch.first && batch.count==batch.serverTick && batch.count>0 && batch.count<=1000000);
        AIVERSE_TEST_CHECK(batch.count==uint32_t(cp.getInt("tick")));
        return batch;
    };
    const auto primary=decode(before),spare=decode(after);
    for(const char* key:{"matchId","seed","compatKey"})
        AIVERSE_TEST_CHECK(!before.getStr(key).empty() && before.getStr(key)==after.getStr(key));
    // Both initial seat assignments belong to the confirmed prefix too.
    AIVERSE_TEST_CHECK(primary.count<spare.count && primary.commands.size()==3 && spare.commands.size()==4);
    AIVERSE_TEST_CHECK(std::equal(primary.commands.begin(),primary.commands.end(),spare.commands.begin()));
    for(size_t i=0;i<2;++i) {
        const auto& seat=primary.commands[i];
        AIVERSE_TEST_CHECK(seat.tick==0 && !seat.player && seat.type==kSetSeatController);
    }
    AIVERSE_TEST_CHECK(primary.commands.back().tick<primary.count && spare.commands.back().tick>=primary.count);
    AIVERSE_TEST_CHECK(spare.commands.back().tick<spare.count);

    SimConfig cfg;
    cfg.role=WorldRole::Replay;
    cfg.seed=std::stoull(before.getStr("seed"));
    cfg.tickRate=rate;
    cfg.inputDelayTicks=delay;
    std::vector<game::NativeDefinition> defs{{"project_mechanics",1,ma::createProjectMechanics}};
    Simulation sim(cfg,std::make_unique<game::GameCore>(std::move(defs)));
    sim.setup(rules,map);
    const auto& ids=game::mapPlaced(sim.world());
    const auto runner=ids.at(0),witness=ids.at(1);
    const auto& commands=game::scriptCommands(sim.world());
    for(size_t i=2;i<spare.commands.size();++i) {
        const auto& cmd=spare.commands[i];
        const char* name=i==3 ? "nexus_pulse" : "oath_equip";
        AIVERSE_TEST_CHECK(cmd.player==1 && cmd.type==game::kCmdScript && cmd.units.size()==1 && cmd.units[0]==runner);
        AIVERSE_TEST_CHECK(cmd.param>=0 && cmd.param==game::scriptCommandIndex(commands,name));
        std::cout<<"Journal "<<name<<" at tick "<<cmd.tick<<std::endl;
    }
    for(uint32_t tick=0;tick<spare.count;++tick) {
        for(const auto& cmd:spare.commands)if(cmd.tick==tick)sim.inject(cmd);
        sim.step();
        // Compare the entire HP timeline, including the first changed tick.
        const bool equipped=tick>=primary.commands.back().tick;
        const bool hit=tick>=spare.commands.back().tick;
        AIVERSE_TEST_CHECK(sim.world().tryGetConst<game::Unit>(runner)->hp==(hit ? 75_fx : equipped ? 90_fx : 100_fx));
        AIVERSE_TEST_CHECK(sim.world().tryGetConst<game::Unit>(witness)->hp==(hit ? 95_fx : 100_fx));
        const bool first=sim.tick()==primary.count;
        if(!first && sim.tick()!=spare.count)continue;
        AIVERSE_TEST_CHECK(std::to_string(sim.checksum())==(first ? before : after).getStr("hash"));
        std::cout<<"PASS Workshop replay tick "<<sim.tick()<<" checksum "<<sim.checksum()<<std::endl;
    }
}
} // namespace

int main(int argc,char** argv) {
    if(!aiverse::net::lockstepSupported())return 77;
    AIVERSE_TEST_CHECK(argc==2 || argc==4);
    const std::string root=argv[1];
    const auto rules=Json::parseFile(root+"/rules.json");
    const auto map=Json::parseFile(root+"/maps/workshop.json");
    if(argc==4) {
        const auto allocation=Json::parseFile(root+"/online/allocate.json");
        AIVERSE_TEST_CHECK(allocation.getInt("tickRate")==rate && allocation.getInt("rollbackWindow",-1)==0);
        verifyRecovery(rules,map,Json::parseFile(argv[2]),Json::parseFile(argv[3]),
                       uint32_t(allocation.getInt("inputDelay")));
        return 0;
    }
    const auto full=play(rules,map,false);
    AIVERSE_TEST_CHECK(play(rules,map,true)==full);
}
