#pragma once
#include "engine/data/Json.h"
#include "apps/place/StudioNetwork.h"
#include <algorithm>
#include <cstdio>
#include <sstream>
#include <filesystem>
#include <fstream>
#include <functional>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>
#ifndef _WIN32
#include <sys/stat.h>
#endif

namespace aiverse::studio {
// GPU-TWIN: exempt — native process ownership and local control-file I/O.
class StudioPlaceGroup {
public:
    using Exit = std::function<std::optional<int>()>;
    using Path = std::filesystem::path;
    StudioPlaceGroup() = default;
    StudioPlaceGroup(const StudioPlaceGroup&) = delete;
    ~StudioPlaceGroup() { shutdown(); }

    static Path executable(const Path& directory) {
#ifdef _WIN32
        return directory/"aiverse_place.exe";
#else
        return directory/"aiverse_place";
#endif
    }

    static Path fromUtf8(const std::string& value) {
        return Path(std::u8string(value.begin(),value.end()));
    }

    // Return only direct, regular scene files. Resolve launch requests against
    // this same list so a bridge caller cannot supply a path to the player.
    static std::vector<std::string> scenes(const Path& project) {
        namespace fs=std::filesystem;
        std::vector<std::string> names;
        std::error_code ec;
        const auto dir=project/"place";
        if(!project.is_absolute() || !fs::is_directory(fs::symlink_status(dir,ec)))return names;
        const auto base=fs::canonical(project,ec);
        if(ec || fs::canonical(dir,ec)!=base/"place" || ec)return names;
        for(fs::directory_iterator it(dir,ec),end;!ec&&it!=end;it.increment(ec)){
            const auto& file=it->path();
            std::error_code error;
            if(file.extension()!=".json" || !fs::is_regular_file(it->symlink_status(error)))continue;
            if(fs::canonical(file,error)!=base/"place"/file.filename() || error)continue;
            names.push_back(utf8(file.filename()));
        }
        std::sort(names.begin(),names.end());
        return names;
    }

    const std::string& sceneName() const { return sceneName_; }
    const std::string& sourceLifetime() const { return sourceLifetime_; }

    template<class Launch>
    void start(const Path& binary,double now,Launch launch,const Path& project={},
               const std::string& name={},const std::string& lifetime={}) {
        if(exit_)throw std::runtime_error("A local multiplayer group is already active.");
        Path scene=binary.parent_path()/"scene.json";
        if(!name.empty()){
            const auto available=scenes(project);
            if(lifetime.empty()||!std::binary_search(available.begin(),available.end(),name))
                throw std::runtime_error("Place scene unavailable. Choose a scene in the current project.");
            scene=project/"place"/fromUtf8(name);
        }
        std::error_code ec;
        if(!binary.is_absolute()||!std::filesystem::is_regular_file(binary,ec)||!std::filesystem::is_regular_file(scene,ec))
            throw std::runtime_error("Install the Place sample and player with Studio.");
        control_=makeDirectory();
        try {
            exit_=launch(binary,std::vector<std::string>{"studio","--scene",utf8(scene),"--control",utf8(control_)});
            if(!exit_)throw std::runtime_error("Missing Place process handle.");
        }catch(...){
            cleanup();
            throw std::runtime_error("Could not start the local multiplayer group.");
        }
        sceneName_=name;
        sourceLifetime_=name.empty()?std::string{}:lifetime;
        ++generation_;
        state_="starting";
        error_.clear();
        port_=0;
        deadline_=now+60;
        nextPoll_=now;
    }

    void stop(const std::string& id) {
        if(id!=generation())throw std::runtime_error("The multiplayer group changed. Refresh its status.");
        if(!exit_)return;
        if(!requestStop())throw std::runtime_error("Could not signal the local multiplayer group.");
    }

    void reconnect(const std::string& id,double now) {
        if(id!=generation()||state_!="ready")throw std::runtime_error("Wait for both Place clients before reconnecting.");
        if(!(std::ofstream(control_/"reconnect")<<"reconnect\n").flush())
            throw std::runtime_error("Could not request the second client reconnect.");
        state_="reconnecting";
        port_=0;
        deadline_=now+60;
    }

    void simulate(const std::string& id,const std::string& profile,int64_t client=0) {
        if(id!=generation() || state_!="ready" || !exit_)
            throw std::runtime_error("Wait for the current Place group to be ready.");
        if(std::find(place::studioProfiles.begin(),place::studioProfiles.end(),profile)==place::studioProfiles.end())
            throw std::runtime_error("Unknown network simulation profile.");
        if(client<0 || client>2)throw std::runtime_error("Invalid Place client.");
        const auto name=client?"profile"+std::to_string(client):std::string("profile");
        const auto tmp=control_/(name+".tmp");
        const auto path=control_/name;
        const auto command=profile+"\n";
        // Exclusive creation avoids following stale links or truncating an existing file.
#ifdef _WIN32
        std::FILE* out=nullptr;
        _wfopen_s(&out,tmp.c_str(),L"wbx");
#else
        auto* out=std::fopen(tmp.c_str(),"wbx");
#endif
        if(out){
            const auto written=std::fwrite(command.data(),1,command.size(),out);
            std::error_code ec;
            if(std::fclose(out)==0 && written==command.size()){
                std::filesystem::rename(tmp,path,ec);
                if(!ec)return;
            }
            std::filesystem::remove(tmp,ec);
        }
        throw std::runtime_error("Could not request the network simulation profile.");
    }

    void shutdown() noexcept {
        if(exit_)requestStop();
    }

    void tick(double now) {
        if(!exit_||now<nextPoll_)return;
        nextPoll_=now+.25;
        std::error_code ec;
        if(std::filesystem::is_regular_file(control_/"error",ec)){
            // Never forward process text or private filesystem paths to the UI.
            error_="The Place session failed. Check player installation and network availability.";
            requestStop();
        }
        if(auto code=exit_()){
            if(error_.empty()&&(*code!=0||state_!="stopping"))error_="The Place session ended unexpectedly.";
            state_=error_.empty()?"idle":"failed";
            exit_={};
            port_=0;
            cleanup();
            return;
        }
        if(state_!="starting"&&state_!="reconnecting")return;
        if(now>=deadline_){
            error_="Timed out waiting for both clients to join.";
            requestStop();
            return;
        }
        if(state_=="reconnecting"&&std::filesystem::exists(control_/"reconnect",ec))return;
        std::ifstream ready(control_/"ready");
        unsigned port=0;
        if(ready>>port && port>0 && port<=65535 && (ready>>std::ws).eof()){
            port_=port;
            state_="ready";
        }
    }

    // Optional numeric-only sample. Never forward raw control-file contents.
    std::optional<Json> network() const {
        if(state_!="ready" || !exit_)return {};
        auto readSample=[&](const std::string& name)->std::string {
            const auto path=control_/name;
            std::error_code ec;
            if(!std::filesystem::is_regular_file(std::filesystem::symlink_status(path,ec)))return {};
            std::ifstream input(path,std::ios::binary);
            char buffer[513];
            input.read(buffer,sizeof buffer);
            if(!input.eof() || input.bad() || !input.gcount())return {};
            std::string text(buffer,size_t(input.gcount()));
            if(text.back()!='\n' || text.find_first_not_of("0123456789 \n")!=std::string::npos)return {};
            return text;
        };
        std::istringstream in(readSample("network"));
        // Keep counters exactly representable in the JavaScript status response.
        constexpr int64_t maxCounter=9007199254740991LL;
        in>>std::noskipws;
        auto number=[&](int64_t& value,char separator=' '){
            return (in>>value) && value<=maxCounter && in.get()==separator;
        };
        int64_t version,tick,micros,limited,count;
        if(!number(version) || (version!=1 && version!=2) || !number(tick) || !number(micros) ||
           !number(limited) || !number(count,'\n') || count>2)return {};
        auto peers=Json::array();
        int64_t previous=0;
        for(int64_t i=0;i<count;++i){
            int64_t slot;
            if(!number(slot) || slot<=previous || slot>255)return {};
            previous=slot;
            auto peer=Json::object();
            peer.set("slot",Json::number(slot));
            for(auto key:{"snapshots","snapshotBytes","reliableBytes","starved","relevant"}){
                int64_t value;
                if(!number(value))return {};
                peer.set(key,Json::number(value));
            }
            int64_t budget;
            if(!number(budget,'\n'))return {};
            peer.set("bytesPerSecond",Json::number(budget));
            peers.push(std::move(peer));
        }
        auto status=Json::object();
        auto readTraffic=[&](Json& row,char end)->bool {
            int64_t profile,sent,dropped,delivered,duplicated;
            if(!number(profile) || profile>=int64_t(place::studioProfiles.size()) || !number(sent) ||
               !number(dropped) || !number(delivered) || !number(duplicated,end))return false;
            auto simulation=Json::object();
            simulation.set("profile",Json::string(std::string(place::studioProfiles[size_t(profile)])));
            simulation.set("sent",Json::number(sent));
            simulation.set("dropped",Json::number(dropped));
            simulation.set("delivered",Json::number(delivered));
            simulation.set("duplicated",Json::number(duplicated));
            row.set("simulation",std::move(simulation));
            return true;
        };
        if(version==2 && !readTraffic(status,'\n'))return {};
        if(in.peek()!=std::char_traits<char>::eof())return {};
        if(version==2){
            auto clients=Json::array();
            for(int i=1;i<=2;++i){
                auto text=readSample("client"+std::to_string(i));
                in.clear();
                in.str(text);
                auto row=Json::object();
                row.set("client",Json::number(int64_t(i)));
                int64_t pending,corrections,replays;
                if(!readTraffic(row,' ') || !number(pending) || !number(corrections) || !number(replays,'\n') ||
                   in.peek()!=std::char_traits<char>::eof())break;
                row.set("pending",Json::number(pending));
                row.set("corrections",Json::number(corrections));
                row.set("replays",Json::number(replays));
                clients.push(std::move(row));
            }
            if(clients.size()==2)status.set("clients",std::move(clients));
        }
        status.set("tick",Json::number(tick));
        status.set("tickMs",Json::number(double(micros)/1000));
        status.set("rpcRateLimited",Json::number(limited));
        status.set("peers",std::move(peers));
        return status;
    }

    const std::string& state() const { return state_; }
    const std::string& error() const { return error_; }
    unsigned port() const { return port_; }
    std::string generation() const { return std::to_string(generation_); }

private:
    static std::string utf8(const Path& path) {
        auto bytes=path.u8string();
        return {bytes.begin(),bytes.end()};
    }
    static Path makeDirectory() {
        std::error_code ec;
        auto root=std::filesystem::temp_directory_path(ec);
        if(!ec&&root.is_absolute()){
            std::random_device random;
            for(int i=0;i<8;++i){
                auto path=root/("aiverse-place-"+std::to_string(random())+"-"+std::to_string(random()));
#ifdef _WIN32
                if(std::filesystem::create_directory(path,ec))return path;
#else
                if(::mkdir(path.c_str(),0700)==0)return path;
#endif
            }
        }
        throw std::runtime_error("Could not create a private multiplayer control directory.");
    }
    bool requestStop() noexcept {
        try {
            if(state_=="stopping")return true;
            if(!(std::ofstream(control_/"stop")<<"stop\n").flush())return false;
            state_="stopping";
            return true;
        }catch(...){return false;}
    }
    void cleanup() {
        std::error_code ec;
        for(auto name:{"ready","error","stop","reconnect","network","network.tmp","profile","profile.tmp","profile1","profile1.tmp","profile2","profile2.tmp",
                       "client1","client1.tmp","client2","client2.tmp"})std::filesystem::remove(control_/name,ec);
        std::filesystem::remove(control_,ec);
        control_.clear();
    }
    std::string sceneName_,sourceLifetime_;
    Path control_;
    Exit exit_;
    unsigned generation_=0,port_=0;
    double deadline_=0,nextPoll_=0;
    std::string state_="idle",error_;
};
}
