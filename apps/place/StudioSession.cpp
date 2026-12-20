// GPU-TWIN: exempt — local process supervision and transport I/O.
#include "apps/place/PlaceLink.h"
#include "apps/place/PlaceServer.h"
#include "engine/net/SecureUdp.h"
#include "engine/net/SimNet.h"
#include "apps/place/StudioNetwork.h"
#include <charconv>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <thread>
#include <stdexcept>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <tlhelp32.h>
#else
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
#include <signal.h>
#include <cerrno>
#ifdef __APPLE__
#include <crt_externs.h>
#else
extern char** environ;
#endif
#endif

#ifdef AIVERSE_PLACE_CLIENT
int runPlaceClient(aiverse::place::LinkConfig, const std::string&, bool, const char*);
#endif

namespace aiverse::place {
namespace fs = std::filesystem;
namespace {
using namespace std::chrono_literals;

void publish(const fs::path& name, const std::string& value) {
    auto tmp = name;
    tmp += ".tmp";
    std::ofstream out(tmp, std::ios::binary);
    out << value << '\n';
    out.close();
    if (!out) throw std::runtime_error("session status write failed");
    fs::rename(tmp, name);
}

// The last valid request stays in the private control directory. Reading
// without deleting avoids losing a newer atomic replacement from Studio.
void updateProfile(const fs::path& path,net::SimulatedPort& port,size_t& active) {
    std::error_code ec;
    if (!fs::is_regular_file(fs::symlink_status(path,ec))) return;
    std::ifstream input(path,std::ios::binary);
    char bytes[16];
    input.read(bytes,sizeof bytes);
    if (!input.eof() || input.bad() || input.gcount()<2) return;
    std::string_view request(bytes,size_t(input.gcount()));
    if (request.back()!='\n') return;
    request.remove_suffix(1);
    for (size_t i=0;i<studioProfiles.size();++i) {
        if (studioProfiles[i]!=request || active==i) continue;
        port.setProfile(i ? net::linkPreset(std::string(request)) : net::LinkProfile{});
        active=i;
        return;
    }
}

// One adapter per dial. The observer never keeps an obsolete socket alive.
struct ClientPort final : net::DatagramPort {
    std::shared_ptr<net::SimulatedPort> port;
    ClientPort(std::unique_ptr<net::DatagramPort> udp,uint64_t seed):port(std::make_shared<net::SimulatedPort>(std::move(udp),seed)){}
    bool sendTo(const net::Address& to,const uint8_t* bytes,size_t size) override {
        return port->sendTo(to,bytes,size);
    }
    int recvFrom(net::Address& from,uint8_t* bytes,size_t cap) override {
        return port->recvFrom(from,bytes,cap);
    }
    uint16_t localPort() const override { return port->localPort(); }
};

// Version 2 appends the active profile and aggregate packet counters to
// the version 1 peer rows. No user identities or connection secrets.
void publishNetwork(const fs::path& dir,PlaceServer& server,size_t active,const net::SimNetStats& traffic) {
    try {
        const auto& stats=server.stats();
        auto slots=server.replica().clients();
        if(slots.size()>2)return;
        auto sample="2 "+std::to_string(stats.ticks)+" "+
                    std::to_string(uint64_t(stats.tickMsAvg()*1000+.5))+" "+
                    std::to_string(stats.rpcRateLimited)+" "+std::to_string(slots.size());
        for(auto slot:slots){
            const auto peer=server.replica().peerStats(slot);
            if(!peer)return;
            sample+="\n"+std::to_string(slot)+" "+std::to_string(peer->snapshots)+" "+
                    std::to_string(peer->snapshotBytes)+" "+std::to_string(peer->reliableBytes)+" "+
                    std::to_string(peer->starved)+" "+std::to_string(peer->relevant)+" "+
                    std::to_string(peer->bytesPerSecond);
        }
        sample+="\n"+std::to_string(active)+" "+std::to_string(traffic.sent)+" "+
                std::to_string(traffic.dropped)+" "+std::to_string(traffic.delivered)+" "+
                std::to_string(traffic.duplicated);
        publish(dir/"network",sample);
    } catch (const std::exception&) {
        // Optional diagnostics must never terminate a working multiplayer group.
        std::error_code ec;
        fs::remove(dir/"network.tmp",ec);
        fs::remove(dir/"network",ec);
    }
}

struct Parent {
#ifdef _WIN32
    HANDLE handle = nullptr;
    Parent() {
        HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snapshot == INVALID_HANDLE_VALUE) return;
        PROCESSENTRY32W e{};
        e.dwSize = sizeof(e);
        if (Process32FirstW(snapshot,&e)) do {
            if (e.th32ProcessID == GetCurrentProcessId()) {
                handle = OpenProcess(SYNCHRONIZE,FALSE,e.th32ParentProcessID);
                break;
            }
        } while (Process32NextW(snapshot,&e));
        CloseHandle(snapshot);
    }
    bool alive() const { return handle && WaitForSingleObject(handle,0)==WAIT_TIMEOUT; }
    ~Parent() { if (handle) CloseHandle(handle); }
#else
    pid_t pid = getppid();
    bool alive() const { return pid > 1 && getppid() == pid; }
#endif
};

// A process handle belongs to exactly one session. Never signal a process by name.
class Peer {
#ifdef _WIN32
    HANDLE child = nullptr;
#else
    pid_t child = -1;
#endif
public:
    Peer() = default;
    Peer(const Peer&) = delete;
    void start(const fs::path& exe,const fs::path& control,const fs::path& scene,int seat,bool headless) {
#ifdef _WIN32
        auto cmd = L"\"" + exe.wstring() + L"\" studio-peer --control \"" + control.wstring() +
                   L"\" --scene \"" + scene.wstring() + L"\" --seat " + std::to_wstring(seat) + (headless ? L" --headless" : L"");
        STARTUPINFOW info{};
        info.cb = sizeof(info);
        PROCESS_INFORMATION pi{};
        if (!CreateProcessW(exe.c_str(),cmd.data(),nullptr,nullptr,FALSE,0,nullptr,nullptr,&info,&pi))
            throw std::runtime_error("client launch failed");
        CloseHandle(pi.hThread);
        child = pi.hProcess;
#else
        std::string binary=exe.string(), dir=control.string(), number=std::to_string(seat), file=scene.string();
        char mode[]="studio-peer", option[]="--control", index[]="--seat", source[]="--scene", bots[]="--headless";
        char* args[]={binary.data(),mode,option,dir.data(),index,number.data(),source,file.data(),headless?bots:nullptr,nullptr};
#ifdef __APPLE__
        auto env = *_NSGetEnviron();
#else
        auto env = environ;
#endif
        pid_t pid;
        if (posix_spawn(&pid,exe.c_str(),nullptr,nullptr,args,env)!=0)
            throw std::runtime_error("client launch failed");
        child=pid;
#endif
    }
    bool alive() {
#ifdef _WIN32
        return child && WaitForSingleObject(child,0)==WAIT_TIMEOUT;
#else
        if (child<=0) return false;
        int status=0;
        auto r=waitpid(child,&status,WNOHANG);
        if (r==0 || (r<0 && errno==EINTR)) return true;
        child=-1;
        return false;
#endif
    }
    ~Peer() {
#ifdef _WIN32
        if (alive()) { TerminateProcess(child,0); WaitForSingleObject(child,2000); }
        if (child) CloseHandle(child);
#else
        if (!alive()) return;
        kill(child,SIGTERM);
        for (int i=0;i<50 && alive();++i) std::this_thread::sleep_for(10ms);
        if (alive()) {
            kill(child,SIGKILL);
            while (waitpid(child,nullptr,0)<0 && errno==EINTR) {}
        }
#endif
    }
};

int supervise(const fs::path& exe,const fs::path& dir,const Json& scene,const fs::path& file,bool headless,const Parent& parent) {
    net::SecureServerConfig sc;
    sc.serverKey=net::randomKey();
    sc.admit=[](const net::TicketClaims& c) {
        return c.matchId==kPlaceMatch && (c.playerId=="studio-1" || c.playerId=="studio-2");
    };
    net::SecureListener listener(sc);
    auto socket=net::openUdpPort(0,0,true);
    if (!socket) throw std::runtime_error("no loopback port");
    auto adapter=std::make_unique<net::SimulatedPort>(std::move(socket),1);
    auto& simulation=*adapter; // listener owns the port for the whole session
    listener.attach(std::move(adapter));
    size_t activeProfile=0;
    uint64_t nextProfile=0;
    PlaceServer server(scene);
    server.setReconnectSeconds(30);
    auto port=std::to_string(listener.port());
    Peer peers[2];
    for (int i=1;i<=2;++i) {
        auto n=std::to_string(i);
        auto ticket=placeTicket(sc.serverKey,"studio-"+n,86400,"127.0.0.1:"+port);
        publish(dir/("ticket"+n),ticket.encode());
        peers[i-1].start(exe,dir,file,i,headless);
    }

    auto deadline=net::nowMs()+55000;
    uint64_t nextNetwork=0;
    bool ready=false;
    replica::ObjectId first=0,second=0;
    const double interval=1000.0/server.scene().tickRate();
    double next=double(net::nowMs());
    while (parent.alive() && !fs::exists(dir/"stop")) {
        auto now=net::nowMs();
        if (ready && now>=nextProfile) {
            updateProfile(dir/"profile",simulation,activeProfile);
            nextProfile=now+100;
        }
        simulation.advance(now);
        for (auto& connection:listener.poll(now))
            server.attach(std::move(connection.conn),connection.claims.playerId);
        if (double(now)>=next) {
            server.update(now);
            next+=interval;
            if (double(now)-next>250) next=double(now);
        }
        if (!peers[0].alive() || !peers[1].alive()) throw std::runtime_error("client stopped");
        if (ready && fs::exists(dir/"reconnect")) {
            fs::remove(dir/"ready");
            fs::remove(dir/"joined2");
            publish(dir/"drop2","1");
            fs::remove(dir/"reconnect");
            deadline=now+55000;
            ready=false;
            nextNetwork=0;
            std::error_code ec;
            fs::remove(dir/"network",ec);
        }
        if (!ready && now>deadline) throw std::runtime_error("join timeout");
        if (!ready && server.players()==2 && fs::exists(dir/"joined1") && fs::exists(dir/"joined2")) {
            auto a=server.characterOfPlayer("studio-1"), b=server.characterOfPlayer("studio-2");
            if (!a || !b || a==b || (first && (first!=a || second!=b)))
                throw std::runtime_error("character identity changed");
            first=a;
            second=b;
            publish(dir/"ready",port);
            ready=true;
        }
        if(ready && now>=nextNetwork){
            publishNetwork(dir,server,activeProfile,simulation.stats());
            nextNetwork=now+500;
        }
        std::this_thread::sleep_for(2ms);
    }
    return 0;
}
} // namespace

int runStudioGroup(const std::string& binary,const std::string& control,const Json& scene,const std::string& file,bool headless) {
    Parent parent;
    fs::path dir=fs::u8path(control);
    if (!dir.is_absolute() || fs::is_symlink(dir) || !fs::is_directory(dir)) return 2;
    if (fs::exists(dir/"stop")) return 0;
    if (!fs::is_empty(dir)) return 2;
    int result=0;
    try {
        fs::permissions(dir,fs::perms::owner_all,fs::perm_options::replace);
        result=supervise(fs::absolute(fs::u8path(binary)),dir,scene,fs::absolute(fs::u8path(file)),headless,parent);
    } catch (...) {
        result=2;
        publish(dir/"error","Local multiplayer session failed");
    }
    std::error_code ec;
    for (auto file:{"ticket1","ticket2","joined1","joined2","drop2","ready","network","profile","profile1","profile2","client1","client2"}) {
        fs::remove(dir/file,ec);
        fs::remove(dir/(std::string(file)+".tmp"),ec);
    }
    if (!parent.alive()) {
        for (auto file:{"stop","error","reconnect"}) fs::remove(dir/file,ec);
        fs::remove(dir,ec);
    }
    return result;
}

int runStudioPeer(const char* binary,const std::string& control,const std::string& seat,const std::string& scene,bool headless) {
    if (seat!="1" && seat!="2") return 2;
    fs::path dir=fs::u8path(control);
    if (!dir.is_absolute()) return 2;
    Parent parent;
    std::string encoded;
    auto file=dir/("ticket"+seat);
    if (!std::getline(std::ifstream(file),encoded)) return 2;
    auto ticket=net::ClientTicket::decode(encoded);
    if (!ticket || !ticket->server.starts_with("127.0.0.1:")) return 2;
    fs::remove(file);
    auto config=linkConfig("",ticket,"",false);
    config.localScene=scene;
    config.studioSeat=seat=="1"?1:2;
    struct Sample {
        std::weak_ptr<net::SimulatedPort> port;
        size_t active=0;
        uint64_t next=0;
    };
    auto sample=std::make_shared<Sample>();
    net::Address server;
    uint16_t port=0;
    const auto end=ticket->server.data()+ticket->server.size();
    const auto parsed=std::from_chars(ticket->server.data()+10,end,port);
    if(parsed.ec!=std::errc{} || parsed.ptr!=end || !port || !net::Address::resolve("127.0.0.1",uint16_t(port),server))return 2;
    config.dial=[sample,server,t=*ticket,seed=config.studioSeat+1]() -> std::unique_ptr<net::Conn> {
        auto udp=net::openUdpPort(0,server.family(),true);
        if(!udp)return {};
        auto adapter=std::make_unique<ClientPort>(std::move(udp),seed);
        sample->port=adapter->port;
        sample->active=0;
        sample->next=0;
        return net::connectSecure(std::move(adapter),server,t);
    };
    config.afterUpdate=[dir,seat,sample,joined=false,previous=replica::ObjectId{}](PlaceLink& link,uint64_t now) mutable {
        try {
            if (joined && seat=="2" && fs::remove(dir/"drop2")) {
                joined=false;
                link.drop(now);
                return;
            }
            auto* client=link.client();
            if(auto adapter=sample->port.lock()){
                adapter->advance(now);
                if(client && now>=sample->next){
                    sample->next=now+100;
                    updateProfile(dir/("profile"+seat),*adapter,sample->active);
                    const auto& packets=adapter->stats();
                    const auto& prediction=client->predictionStats();
                    auto row=std::to_string(sample->active);
                    for(uint64_t value:{packets.sent,packets.dropped,packets.delivered,packets.duplicated,
                                        prediction.pending,prediction.corrections,prediction.replays})
                        row+=" "+std::to_string(value);
                    try { publish(dir/("client"+seat),row); }
                    catch(...) { std::error_code ec; fs::remove(dir/("client"+seat),ec); }
                }
            }
            if (!joined && client && client->spawnCredits(client->own())) {
                if (previous && (!link.resumedCharacter() || previous!=client->own())) return;
                previous=client->own();
                publish(dir/("joined"+seat),std::to_string(previous));
                joined=true;
            }
        } catch (...) { std::_Exit(2); }
    };
    if (headless) {
        PlaceLink link(std::move(config));
        while (parent.alive()) {
            link.update(net::nowMs(),{});
            std::this_thread::sleep_for(16ms);
        }
        return 0;
    }
#ifdef AIVERSE_PLACE_CLIENT
    std::jthread watch([&](std::stop_token stop) {
        while (!stop.stop_requested()) {
            if (!parent.alive()) std::_Exit(0);
            std::this_thread::sleep_for(100ms);
        }
    });
    return runPlaceClient(std::move(config),"",false,binary);
#else
    (void)binary;
    return 2;
#endif
}
} // namespace aiverse::place
