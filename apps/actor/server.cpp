#include "engine/net/authority/Session.h"
#include <aiverselib/net/LocalTickets.h>
#include "engine/actor/Project.h"
#include "engine/platform/ContentReader.h"
#include <fstream>
#include <iterator>
#include "engine/net/Udp.h"
#include "engine/net/WebSocket.h"
#include <chrono>
#include <cstdio>
#include <thread>
#include <charconv>
#include <filesystem>
#include <array>
#include "engine/world/RegionWorldSessionLock.h"

#if defined(__APPLE__) || defined(__linux__)
#include <unistd.h>
#include <csignal>
namespace {
volatile std::sig_atomic_t stopRequested=0;
void requestStop(int){stopRequested=1;}
}
#endif

int main(int argc,char** argv) {
    try {
        std::string project="examples/actor/arena",admissionFile,audience,worldDir,worldId;
        uint32_t managedParent=0;
        auto stopping=[&]{
#if defined(__APPLE__) || defined(__linux__)
            return managedParent&&(stopRequested||uint32_t(getppid())!=managedParent);
#else
            return false;
#endif
        };
        uint16_t port=27100;uint32_t ticks=0,checkpointTicks=0;uint64_t retainRevisions=65536;bool loopbackOnly=false,worldAsync=false,backgroundLoad=false;
        uint32_t standbySeconds=0,minimumTick=0,handoffTick=0;
        uint64_t seed=1;
        bool requireExisting=false;
        for(int i=1;i<argc;++i) {
            std::string arg=argv[i];
            if(arg=="--project"&&i+1<argc)project=argv[++i];
            else if(arg=="--loopback")loopbackOnly=true;
            else if(arg=="--admission-file"&&i+1<argc)admissionFile=argv[++i];
            else if(arg=="--audience"&&i+1<argc)audience=argv[++i];
            else if(arg=="--world-seed"&&i+1<argc){
                std::string value=argv[++i];
                auto [end,err]=std::from_chars(value.data(),value.data()+value.size(),seed);
                if(err!=std::errc{}||end!=value.data()+value.size())throw std::runtime_error("invalid simulation seed");
            }
            else if(arg=="--world-async")worldAsync=true;
            else if(arg=="--world-background-load")backgroundLoad=true;
            else if(arg=="--world-dir"&&i+1<argc)worldDir=argv[++i];
            else if(arg=="--world-id"&&i+1<argc)worldId=argv[++i];
            else if(arg=="--world-retain-revisions"&&i+1<argc){
                std::string value=argv[++i];auto [end,err]=std::from_chars(value.data(),value.data()+value.size(),retainRevisions);
                if(err!=std::errc{}||end!=value.data()+value.size())throw std::runtime_error("invalid world retention revision count");
            }
            else if((arg=="--managed-parent"||arg=="--port"||arg=="--ticks"||arg=="--world-checkpoint-ticks"||
                      arg=="--world-standby-seconds"||arg=="--world-min-tick"||arg=="--world-handoff-tick")&&i+1<argc) {
                std::string value=argv[++i];uint32_t n=0;auto [end,err]=std::from_chars(value.data(),value.data()+value.size(),n);
                if(err!=std::errc{}||end!=value.data()+value.size()||(arg=="--port"&&(n==0||n>=65535)))throw std::runtime_error("invalid numeric argument");
                if(arg=="--port")port=uint16_t(n);
                else if(arg=="--managed-parent"){
#if defined(__APPLE__) || defined(__linux__)
                    if(n<=1||n!=uint32_t(getppid()))throw std::runtime_error("invalid supervisor");
                    managedParent=n;std::signal(SIGTERM,requestStop);std::signal(SIGPIPE,SIG_IGN);
#else
                    throw std::runtime_error("unsupported supervisor");
#endif
                }
                else if(arg=="--ticks")ticks=n;
                else if(arg=="--world-min-tick"){minimumTick=n;requireExisting=true;}
                else if(arg=="--world-standby-seconds"){
                    if(!n||n>86400)throw std::runtime_error("standby timeout must be 1..86400 seconds");
                    standbySeconds=n;requireExisting=true;
                }else if(arg=="--world-handoff-tick"){
                    if(!n)throw std::runtime_error("handoff tick must be positive");
                    handoffTick=n;
                }else checkpointTicks=n;
            } else throw std::runtime_error("usage: aiverse_actor_server --project DIR [--port 27100] [--ticks N] [--loopback] [--admission-file FILE --audience MATCH] [--world-dir DIR --world-id 32HEX [--world-checkpoint-ticks N] [--world-retain-revisions N] [--world-async] [--world-background-load] [--world-seed N] [--world-standby-seconds N] [--world-min-tick N] [--world-handoff-tick N]]");
        }
        if(managedParent&&(!loopbackOnly||!requireExisting||worldDir.empty()||worldAsync))
            throw std::runtime_error("managed worker requires an existing synchronous loopback world");
        if(handoffTick){
            if(ticks||handoffTick<=minimumTick)throw std::runtime_error("handoff requires a future tick and replaces --ticks");
            ticks=handoffTick;
        }
        if(audience.size()>128)throw std::runtime_error("match audience exceeds 128 bytes");
        if(admissionFile.empty()!=audience.empty())throw std::runtime_error("admission file and match audience must be specified together");
        auto data=aiverse::actor::readProject([&](const auto& file,std::string& text){std::ifstream input(project+"/"+file);if(!input)return false;text.assign(std::istreambuf_iterator<char>(input),{});return true;});
        auto rules=data.rules,map=data.map;
        aiverse::net::authority::Server server(rules,map,seed,aiverse::platform::makeContentReader(project));
        if(worldDir.empty()!=worldId.empty()||(worldDir.empty()&&(checkpointTicks||worldAsync||backgroundLoad||requireExisting||handoffTick)))
            throw std::runtime_error("world directory and UUID must be specified together");
        if(!worldDir.empty()){
            std::array<uint8_t,16> uuid{};
            if(!aiverse::net::authority::parseWorldId(worldId,uuid))throw std::runtime_error("invalid world UUID (expected 32 nonzero hex digits)");
            const std::filesystem::path directory(worldDir);
            std::error_code ec;
            if(!requireExisting)std::filesystem::create_directories(directory,ec);
            if(ec||!std::filesystem::is_directory(directory,ec)||ec)
                throw std::runtime_error("cannot prepare persistent world directory");
            const bool resume=std::filesystem::exists(directory/"manifest.bin",ec);
            if(ec)throw std::runtime_error("cannot inspect world manifest");
            if(requireExisting&&!resume)throw std::runtime_error("standby requires an existing world manifest");
            // GPU-TWIN: exempt - host coordination and durable I/O only.
            if(standbySeconds){
                using namespace aiverse::world;
                // This probe only paces retries. UnifiedWalSession acquires and owns the
                // real lifetime lock. A lost race at open fails closed before bind.
                const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(standbySeconds);
                RegionWorldSessionLock probe;
                bool announced=false;
                auto nextPulse=std::chrono::steady_clock::now();
                for(;;){
                    if(stopping())return 0;
                    const auto result=probe.acquire(directory);
                    if(result==RegionWorldLockResult::Ok)break;
                    if(result!=RegionWorldLockResult::Busy)throw std::runtime_error("world lock unavailable");
                    if(!announced||(managedParent&&std::chrono::steady_clock::now()>=nextPulse)){
                        nextPulse=std::chrono::steady_clock::now()+std::chrono::seconds(1);
                        std::puts("Standby waiting for authoritative world owner");
                        std::fflush(stdout);
                        announced=true;
                    }
                    if(std::chrono::steady_clock::now()>=deadline)throw std::runtime_error("standby wait expired");
                    std::this_thread::sleep_for(std::chrono::milliseconds(100));
                }
            }
            if(resume&&(backgroundLoad||standbySeconds)){
                using Status=aiverse::net::authority::Server::RecoveryStatus;
                auto status=server.beginPersistenceRecovery(directory,uuid,64u*1024u*1024u,worldAsync);
                std::string lastPhase;auto lastReport=std::chrono::steady_clock::now();
                while(status==Status::Loading){
                    if(stopping()){server.cancelPersistenceRecovery();return 0;}
                    const auto p=server.persistenceRecoveryProgress();
                    const auto now=std::chrono::steady_clock::now();
                    if(p.phase!=lastPhase||now-lastReport>=std::chrono::seconds(1)){
                        std::printf("World loading: %s checkpoint=%llu/%llu WAL=%llu bytes frames=%llu sequence=%llu\n",
                            p.phase.c_str(),(unsigned long long)p.checkpointBytes,(unsigned long long)p.checkpointTotal,
                            (unsigned long long)p.walBytes,(unsigned long long)p.frames,(unsigned long long)p.sequence);
                        std::fflush(stdout);lastPhase=p.phase;lastReport=now;
                    }
                    status=server.pollPersistenceRecovery();
                    if(status==Status::Loading)std::this_thread::sleep_for(std::chrono::milliseconds(2));
                }
                if(status!=Status::Ready)throw std::runtime_error("background world recovery refused");
            }else if(!server.enablePersistence(directory,uuid,resume,64u*1024u*1024u,worldAsync))
                throw std::runtime_error("world persistence refused: unsupported content, invalid state, busy directory or recovery required");
            if(server.finalizedTick()<minimumTick)throw std::runtime_error("world is older than minimum handoff tick");
            if(handoffTick&&server.finalizedTick()>=handoffTick)throw std::runtime_error("handoff tick already reached");
            // Recovered actors may be far from authored spawn positions.
            // Use the real host preflight before exposing any network listener.
            while(!server.pollPersistenceContent()){
                if(stopping())return 0;
                if(server.persistenceFailed())
                    throw std::runtime_error("persistent content admission refused: "+server.persistenceContentError());
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
            std::printf("Persistent world: %s at tick %u\n",resume?"recovered":"created",server.simulation().tick());
        }
        aiverse::net::UdpListener udp;aiverse::net::WsListener ws;
        if(!udp.open(port,loopbackOnly)||!ws.open(uint16_t(port+1),loopbackOnly))throw std::runtime_error("cannot bind FPS listeners");
        std::printf("FPS authority: UDP %u, WebSocket %u; %u Hz; %zu slots\n",unsigned(port),unsigned(port+1),server.simulation().tickRate(),server.simulation().players().size());std::fflush(stdout);
        using namespace aiverse::lib::session;
        AdmissionGate gate(audience);LocalTickets tickets;
        std::vector<std::pair<std::string,std::weak_ptr<Access>>> leases;
        uint64_t lastReload=0;bool loaded=false;
        auto utc=[](){return uint64_t(std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count());};
        auto previous=aiverse::net::nowMs();double accumulated=0;const double step=1000.0/server.simulation().tickRate();
        uint64_t heartbeat=0;
        while(!stopping()&&(!ticks||server.finalizedTick()<ticks)) {
            auto now=aiverse::net::nowMs();accumulated+=double(now-previous);previous=now;
            if(managedParent&&now>=heartbeat){
                std::printf("Managed tick %u\n",server.finalizedTick());std::fflush(stdout);
                heartbeat=now+500;
            }
            if(!admissionFile.empty()&&(!loaded||now-lastReload>=1000)){
                loaded=true;lastReload=now;
                try{
                    std::ifstream file(admissionFile,std::ios::binary);std::string bytes(1048577,'\0');
                    if(!file)throw std::runtime_error("cannot read local admission file");
                    file.read(bytes.data(),std::streamsize(bytes.size()));bytes.resize(size_t(file.gcount()));
                    if(bytes.size()>1048576||!tickets.read(aiverse::Json::parse(bytes)))throw std::runtime_error("invalid local admission table");
                }catch(const std::exception&){tickets.clear();std::fprintf(stderr,"Local admission table unavailable; access revoked\n");}
                for(auto it=leases.begin();it!=leases.end();){
                    if(auto access=it->second.lock()){
                        auto renewed=tickets.verify(it->first,audience,utc(),now);
                        if(!renewed||renewed->player!=access->principal.player||renewed->slot!=access->principal.slot)access->revoked=true;
                        else access->principal.expiresAt=std::min(access->principal.expiresAt,renewed->expiresAt);
                        ++it;
                    }else it=leases.erase(it);
                }
            }
            auto admit=[&](auto connections) {for(auto& conn:connections) {
                if(!admissionFile.empty()){gate.enqueue(std::move(conn),now);continue;}
                uint8_t slot=0;for(size_t i=1;i<=server.simulation().players().size();++i)if(!server.occupied(uint8_t(i))){slot=uint8_t(i);break;}
                if(slot)server.attach(slot,std::move(conn));else conn->close();
            }};
            admit(udp.poll(now));admit(ws.poll(now));server.poll(now);
            if(!admissionFile.empty()){
                std::map<std::string,std::string> acceptedTokens;
                std::vector<uint8_t> reservedSlots;
                auto accepted=gate.poll(now,[&](const std::string& token,const std::string& match,uint64_t at)->std::optional<Principal>{
                    auto principal=tickets.verify(token,match,utc(),at);
                    if(!principal||server.occupied(principal->slot)||principal->slot>server.simulation().players().size()||std::find(reservedSlots.begin(),reservedSlots.end(),principal->slot)!=reservedSlots.end())return {};
                    reservedSlots.push_back(principal->slot);
                    acceptedTokens[principal->player]=token;return principal;
                });
                for(auto& peer:accepted){
                    auto principal=peer.access->principal;
                    if(server.attach(principal.slot,std::move(peer.connection)))leases.emplace_back(acceptedTokens.at(principal.player),peer.access);
                }
            }
            int budget=8;
            while(accumulated>=step&&budget--&&(!ticks||server.finalizedTick()<ticks)){
                if(!server.step()){
                    if(server.persistenceFailed())throw std::runtime_error("persistent tick refused; restart/recovery required");
                    accumulated=server.persistencePending()?step:0;break;
                }
                accumulated-=step;
                if(((checkpointTicks&&server.finalizedTick()%checkpointTicks==0)||
                    (handoffTick&&server.finalizedTick()==handoffTick))&&!server.checkpointWorld(retainRevisions))
                    throw std::runtime_error("persistent checkpoint refused; restart/recovery required");
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        // A final checkpoint may still be in flight at the requested tick ceiling.
        while(!server.pollWorldCheckpoint()){
            if(server.persistenceFailed())throw std::runtime_error("final persistent checkpoint failed");
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        if(handoffTick){
            if(server.persistenceFailed()||server.persistencePending()||server.finalizedTick()!=handoffTick)
                throw std::runtime_error("handoff checkpoint incomplete");
            std::printf("Handoff checkpoint committed at tick %u\n",handoffTick);
        }
        std::printf("ticks=%u checksum=%llu rejected=%llu\n",server.simulation().tick(),(unsigned long long)server.simulation().checksum(),(unsigned long long)server.rejected());
    }catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
}
