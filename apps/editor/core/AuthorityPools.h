#pragma once
#include "engine/data/Json.h"
#include "engine/platform/EngineDir.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <charconv>
#include <stdexcept>
#include <vector>
#if defined(__APPLE__) || defined(__linux__)
#include <fcntl.h>
#include <spawn.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <crt_externs.h>
#endif
#endif

namespace aiverse::editor {
// GPU-TWIN: exempt — process supervision, pipes and lifecycle timers only.
// One registry per Workspace. No worker thread reads mutable project documents.
class AuthorityPools {
    using Clock=std::chrono::steady_clock;
    using Time=Clock::time_point;
    struct Worker {
        int pid=0,fd=-1,port=0,failures=0,starts=0;
        uint32_t tick=0;
        std::string state="queued",line,reason;
        Time next{},progress{},started{},stopAt{},pulse{};
        bool stopping=false;
    };
    struct Pair {
        std::string project,world,seed,dir,exe,id;
        std::array<Worker,2> workers{};
        uint32_t floor=0;
        std::mutex mutex;
        bool stopping=false,done=false;
        std::thread thread;
        ~Pair(){
            {std::lock_guard lock(mutex);stopping=true;}
            if(thread.joinable())thread.join();
        }
#if defined(__APPLE__) || defined(__linux__)
        bool launch(Worker& w,bool standby,Time now){
            std::vector<std::string> args{exe,"--managed-parent",std::to_string(getpid()),"--loopback",
                "--project",project,"--world-dir",dir,"--world-id",world,"--world-seed",seed,
                "--port",std::to_string(w.port),"--world-min-tick",std::to_string(floor),"--world-checkpoint-ticks","300"};
            if(standby)args.insert(args.end(),{"--world-standby-seconds","86400"});
            std::vector<char*> argv;
            for(auto& a:args)argv.push_back(a.data());
            argv.push_back(nullptr);
            int fds[2];
            if(pipe(fds))return false;
            posix_spawn_file_actions_t actions;
            bool init=posix_spawn_file_actions_init(&actions)==0;
            pid_t pid=0;
#if defined(__APPLE__)
            auto env=*_NSGetEnviron();
#else
            auto env=environ;
#endif
            const bool ok=init&&fds[0]>2&&fcntl(fds[0],F_SETFL,O_NONBLOCK)==0&&
                fcntl(fds[0],F_SETFD,FD_CLOEXEC)==0&&fcntl(fds[1],F_SETFD,FD_CLOEXEC)==0&&
                !posix_spawn_file_actions_addopen(&actions,0,"/dev/null",O_RDONLY,0)&&
                !posix_spawn_file_actions_adddup2(&actions,fds[1],1)&&
                !posix_spawn_file_actions_addopen(&actions,2,"/dev/null",O_WRONLY,0)&&
                !posix_spawn(&pid,exe.c_str(),&actions,nullptr,argv.data(),env);
            if(init)posix_spawn_file_actions_destroy(&actions);
            close(fds[1]);
            if(!ok){close(fds[0]);return false;}
            w.pid=pid;w.fd=fds[0];w.line.clear();w.state="starting";w.started=w.progress=now;
            w.tick=0;w.stopping=false;++w.starts;
            return true;
        }
        void stop(Worker& w,Time now,const char* why){
            if(w.pid&&!w.stopping){
                w.stopping=true;w.state="stopping";w.reason=why;w.stopAt=now;
                kill(w.pid,SIGTERM);
            }
        }
        void failed(Worker& w,Time now){
            if(now-w.started>std::chrono::seconds(60))w.failures=0;
            ++w.failures;
            w.state=w.failures>=5?"failed":"backoff";
            w.next=now+std::chrono::seconds(1<<std::min(w.failures-1,4));
        }
        void poll(Worker& w,Time now){
            if(!w.pid)return;
            char buf[2048];
            for(int i=0;i<8;++i){
                auto n=read(w.fd,buf,sizeof(buf));
                if(n<=0)break;
                for(int j=0;j<n;++j){
                    if(buf[j]!='\n'){if(w.line.size()<512)w.line+=buf[j];continue;}
                    if(!w.stopping){
                        if(w.line.starts_with("Standby waiting")){w.state="standby";w.pulse=now;}
                        if(w.line.starts_with("World loading:")){w.state="loading";w.progress=now;}
                        if(w.line.starts_with("Managed tick ")){
                            uint32_t tick=0;auto end=w.line.data()+w.line.size();
                            auto parsed=std::from_chars(w.line.data()+13,end,tick);
                            if(parsed.ec==std::errc{}&&parsed.ptr==end&&tick>=floor){
                                if(tick>w.tick||w.state!="active")w.progress=now;
                                w.state="active";w.tick=floor=tick;
                            }
                        }
                    }
                    w.line.clear();
                }
            }
            int status=0;
            auto reaped=waitpid(w.pid,&status,WNOHANG);
            if(reaped==w.pid||(reaped<0&&errno==ECHILD)){
                close(w.fd);w.fd=-1;w.pid=0;
                if(!w.stopping)w.reason=WIFSIGNALED(status)?"signal":"exit";
                if(stopping)w.state="stopped";
                else failed(w,now);
                return;
            }
            if(stopping)stop(w,now,"stopped");
            if(w.stopping){
                if(now-w.stopAt>std::chrono::seconds(5))kill(w.pid,SIGKILL);
            }else if(w.state!="standby"&&now-w.progress>std::chrono::seconds(w.state=="active"?15:90)){
                stop(w,now,"timeout");
            }
        }
        void run(){
            for(;;){
                {
                    std::lock_guard lock(mutex);
                    auto now=Clock::now();
                    for(auto& w:workers)poll(w,now);
                    for(auto& w:workers)if(w.state=="standby"){
                        if(now-w.pulse>std::chrono::seconds(8)){stop(w,now,"timeout");continue;}
                        if(workers[0].state=="active"||workers[1].state=="active")w.progress=now;
                        else if(now-w.progress>std::chrono::seconds(90))stop(w,now,"timeout");
                    }
                    bool empty=!workers[0].pid&&!workers[1].pid;
                    if(stopping&&empty){
                        for(auto& w:workers)w.state="stopped";
                        done=true;return;
                    }
                    if(!stopping)for(size_t slot=0;slot<2;++slot){
                        auto& w=workers[slot];
                        if(w.pid||w.state=="failed"||now<w.next)continue;
                        const auto& other=workers[1-slot];
                        // Only arm a reserve after observing a real finalized tick from our own peer.
                        if(other.pid&&other.state!="active")continue;
                        if(!other.pid&&slot==1&&other.state!="failed")continue;
                        w.started=now;
                        if(!launch(w,other.pid!=0,now)){w.reason="spawn";failed(w,now);}
                    }
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            }
        }
#endif
        Json status(){
            std::lock_guard lock(mutex);
            Json j=Json::object(),rows=Json::array();
            j.set("id",Json::string(id));j.set("world",Json::string(world));
            j.set("stopping",Json::fromBool(stopping));j.set("done",Json::fromBool(done));
            for(auto& w:workers){
                Json row=Json::object();
                row.set("port",Json::number(int64_t(w.port)));row.set("pid",Json::number(int64_t(w.pid)));
                row.set("tick",Json::number(int64_t(w.tick)));row.set("starts",Json::number(int64_t(w.starts)));
                row.set("state",Json::string(w.state));row.set("reason",Json::string(w.reason));
                rows.push(std::move(row));
            }
            j.set("workers",std::move(rows));return j;
        }
    };
    std::mutex mutex_;
    std::map<std::string,std::unique_ptr<Pair>> pairs_;
    uint64_t serial_=0;
    static std::filesystem::path binary(){
        auto host=platform::hostExecutablePath(nullptr);
        return host.empty()?host:host.parent_path()/"aiverse_actor_server";
    }
public:
    Json status(const std::string& project){
        std::lock_guard lock(mutex_);
        Json out=Json::object(),rows=Json::array();
        for(auto& [key,p]:pairs_)if(p->project==project)rows.push(p->status());
        bool available=false;
#if defined(__APPLE__) || defined(__linux__)
        auto file=binary();available=!file.empty()&&!std::filesystem::is_symlink(file)&&access(file.c_str(),X_OK)==0;
#endif
        out.set("available",Json::fromBool(available));out.set("pools",std::move(rows));return out;
    }
    Json start(std::string project,std::string dir,std::string world,std::string seed,uint32_t floor,int64_t first,int64_t second){
#if defined(__APPLE__) || defined(__linux__)
        std::lock_guard lock(mutex_);
        auto file=binary();
        if(file.empty()||std::filesystem::is_symlink(file)||access(file.c_str(),X_OK))throw std::runtime_error("authority worker unavailable");
        if(first<1024||first>65534||second<1024||second>65534||std::abs(first-second)<2)
            throw std::runtime_error("choose two separate unprivileged port pairs");
        for(auto it=pairs_.begin();it!=pairs_.end();){
            auto& p=*it->second;
            if(p.status().getBool("done")){it=pairs_.erase(it);continue;}
            if(p.dir==dir)throw std::runtime_error("world already managed");
            for(auto& w:p.workers)if(std::abs(w.port-first)<2||std::abs(w.port-second)<2)
                throw std::runtime_error("managed port conflict");
            ++it;
        }
        if(pairs_.size()>=4)throw std::runtime_error("four managed worlds already reserved");
        auto p=std::make_unique<Pair>();
        p->id=std::to_string(++serial_);p->exe=file.string();p->project=project;p->dir=dir;
        p->world=world;p->seed=seed;p->floor=floor;p->workers[0].port=first;p->workers[1].port=second;
        auto raw=p.get();
        p->thread=std::thread([raw]{raw->run();});
        pairs_.emplace(dir,std::move(p));return raw->status();
#else
        (void)project;(void)dir;(void)world;(void)seed;(void)floor;(void)first;(void)second;
        throw std::runtime_error("local authority supervision unavailable on this platform");
#endif
    }
    Json control(const std::string& project,const std::string& id,int port){
        std::lock_guard lock(mutex_);
        for(auto& [key,p]:pairs_)if(p->id==id&&p->project==project){
            {
                std::lock_guard pairLock(p->mutex);
                if(!port)p->stopping=true;
                else{
#if defined(__APPLE__) || defined(__linux__)
                    auto& w=p->workers[0].port==port?p->workers[0]:p->workers[1];
                    if(p->stopping||port!=w.port)throw std::runtime_error("invalid worker");
                    w.failures=0;
                    if(w.pid)p->stop(w,Clock::now(),"restart");
                    else {w.state="queued";w.next={};}
#endif
                }
            }
            return p->status();
        }
        throw std::runtime_error("unknown authority pool");
    }
};
}
