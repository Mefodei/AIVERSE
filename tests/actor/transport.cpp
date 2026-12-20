#include "engine/net/authority/Session.h"
#include "engine/net/Udp.h"
#include "engine/net/WebSocket.h"
#include <cstdio>
#include <thread>
#include <chrono>
#include <stdexcept>
using namespace aiverse;
static void continuity(const Json& rules,const Json& map,net::authority::Snapshot s){
    auto primary=net::makeLoopbackPair(),other=net::makeLoopbackPair();
    net::authority::Client client(rules,map,std::move(primary.second));
    auto require=[](bool ok){if(!ok)throw std::runtime_error("failover continuity check failed");};
    require(client.enableFailover(std::string(32,'1'),500,[&]{return std::move(other.second);}));
    primary.first->send(net::authority::encodeSnapshot(s));
    client.poll(1);require(client.ready()&&s.ack>0&&client.submit({}));
    client.poll(500);require(client.ready());
    client.poll(501);require(!client.ready()&&client.pending()==0&&!client.submit({}));
    client.poll(751);
    auto send=[&](auto candidate){
        other.first->send(net::authority::encodeSnapshot(candidate));client.poll(752);
    };
    send(s);require(!client.ready());
    ++s.tick;
    auto stale=s;--stale.ack;send(stale);require(!client.ready());
    auto wrong=s;
    wrong.localSlot=2;
    wrong.characters={s.characters.at(0)};
    wrong.characters[0].slot=2;
    net::authority::Snapshot decoded;
    require(net::authority::decodeSnapshot(net::authority::encodeSnapshot(wrong),decoded));
    send(wrong);require(!client.ready());
    send(s);require(client.ready()&&client.nextSequence()==s.ack+1);
    std::puts("PASS authority silence deadline, stale tick, stale ack and changed seat");
}

// Drive the same Client as the actor application while the process test kills its owner.
static void failover(const Json& rules,const Json& map,const char* primary,const char* standby){
    auto dial=[](const char* port){return net::connectUdp("127.0.0.1",uint16_t(std::stoi(port)));};
    net::authority::Client client(rules,map,dial(primary));
    int attempts=0;
    if(client.enableFailover(std::string(32,'0'),750,[]{return nullptr;})||
       !client.enableFailover(std::string(32,'1'),750,[&](){
           ++attempts;
           if(attempts==1)return std::unique_ptr<net::Conn>{};
           return dial(standby);
       }))throw std::runtime_error("invalid failover setup");
    const auto start=net::nowMs();
    uint32_t lastTick=0,lastAck=0,resumeAck=0;
    uint8_t slot=0;
    bool announced=false,paused=false;
    while(net::nowMs()-start<15000){
        client.poll(net::nowMs());
        if(client.ready()){
            auto& s=client.snapshot();
            if(s.tick<lastTick||s.ack<lastAck||(slot&&s.localSlot!=slot))
                throw std::runtime_error("authority continuity lost");
            slot=s.localSlot;lastAck=s.ack;lastTick=s.tick;
            if(!announced&&s.ack>=5){
                announced=true;std::puts("Primary confirmed");std::fflush(stdout);
            }
            if(paused&&attempts>=2&&s.ack>=resumeAck+3){
                std::printf("Standby confirmed slot %u tick %u ack %u\n",unsigned(slot),s.tick,s.ack);
                return;
            }
            actor::Input input;input.right=200;client.submit(input);
        }else if(announced){
            if(client.pending()||client.submit({}))throw std::runtime_error("speculative input during failover");
            paused=true;resumeAck=lastAck;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    throw std::runtime_error("standby did not acknowledge resumed inputs");
}
int main(int argc,char** argv) {
    try {
        std::string project=argc>1?argv[1]:"examples/actor/arena";
        auto rules=Json::parseFile(project+"/rules.json"),map=Json::parseFile(project+"/map.json");
        if(argc==4){failover(rules,map,argv[2],argv[3]);return 0;}
        rules.member("actor").set("mode",Json::string("deathmatch"));
        for(bool websocket:{false,true}) {
            net::authority::Server server(rules,map);net::UdpListener udp;net::WsListener ws;
            if(!(websocket?ws.open(0):udp.open(0)))throw std::runtime_error("cannot bind loopback listener");
            auto connection=websocket?net::connectWebSocket("ws://127.0.0.1:"+std::to_string(ws.port())):net::connectUdp("127.0.0.1",udp.port());
            if(!connection)throw std::runtime_error("cannot connect");
            net::authority::Client client(rules,map,std::move(connection));
            if(!websocket)net::setUdpTestFaults({10,19});
            for(uint64_t now=1;now<15000;now+=5) {
                auto peers=websocket?ws.poll(now):udp.poll(now);for(auto& peer:peers)server.attach(1,std::move(peer));
                client.poll(now);server.poll(now);
                if(now%20==1){actor::Input input;input.right=now<3000?1000:0;client.submit(input);server.step();}
            }
            net::setUdpTestFaults({});
            if(!client.ready()||client.snapshot().ack<300||!client.connected())throw std::runtime_error("transport failed to deliver authority updates");
            if(!websocket)continuity(rules,map,client.snapshot());
            std::printf("%s: authority tick=%u input ack=%u (UDP test loss 10%%)\n",websocket?"WebSocket":"UDP",client.snapshot().tick,client.snapshot().ack);
        }
    }catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
}
