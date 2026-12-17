#pragma once
// Host-only transport for a single external inference worker. No filesystem
// access from deterministic ECS. Use a fresh private spool directory per host
// instance, never a project/content directory or a shared writable location.
#include <aiverselib/BehaviorLlmHost.h>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <map>
#include <limits>
#include <system_error>

namespace aiverse::lib {
class AiLlmSpoolTransport final {
    using Clock=std::chrono::steady_clock;
    struct Pending {
        AiLlmHostJob job;
        Clock::time_point deadline;
        std::filesystem::path dir;
    };
    std::filesystem::path root_;
    std::map<std::uint64_t,Pending> pending_;
    std::size_t capacity_;
    std::chrono::milliseconds timeout_;
    std::uint64_t next_{1};
    // The host owns the directory. Never follow a symlink as a job path.
    static bool plainDirectory(const std::filesystem::path& p){
        std::error_code ec;
        return std::filesystem::symlink_status(p,ec).type()==std::filesystem::file_type::directory&&!ec;
    }
    static bool plainFile(const std::filesystem::path& p){
        std::error_code ec;
        return std::filesystem::symlink_status(p,ec).type()==std::filesystem::file_type::regular&&!ec;
    }
    static void erase(const std::filesystem::path& p) noexcept{
        std::error_code ec;std::filesystem::remove_all(p,ec);
    }
    static bool publish(const std::filesystem::path& dir,const std::string& payload){
        const auto temporary=dir/"request.tmp",ready=dir/"request.json";
        std::ofstream out(temporary,std::ios::binary|std::ios::trunc);
        if(!out)return false;
        out.write(payload.data(),static_cast<std::streamsize>(payload.size()));
        out.close();if(!out)return false;
        std::error_code ec;std::filesystem::rename(temporary,ready,ec);return !ec;
    }
    static std::optional<std::string> readReply(const std::filesystem::path& path){
        if(!plainFile(path))return {};
        std::error_code ec;const auto bytes=std::filesystem::file_size(path,ec);
        if(ec||!bytes||bytes>aiLlmMaxReplyBytes)return {};
        std::ifstream in(path,std::ios::binary);
        if(!in)return {};
        std::string text(static_cast<std::size_t>(bytes),'\0');
        in.read(text.data(),static_cast<std::streamsize>(text.size()));
        if(!in||in.peek()!=std::char_traits<char>::eof())return {};
        return text;
    }
public:
    // Parent must already exist and be private/trusted. Creating rather than
    // adopting the root prevents reuse of stale jobs from a prior host run.
    explicit AiLlmSpoolTransport(std::filesystem::path root,std::size_t capacity=8,
        std::chrono::milliseconds timeout=std::chrono::seconds(30)):
        root_(std::move(root)),capacity_(capacity),timeout_(timeout){
        if(!capacity_||capacity_>32||timeout_.count()<1||timeout_>std::chrono::minutes(5))
            throw std::invalid_argument("Invalid LLM spool limits");
        std::error_code ec;
        if(!std::filesystem::create_directory(root_,ec)||ec||!plainDirectory(root_))
            throw std::invalid_argument("LLM spool requires a new private directory");
        std::filesystem::permissions(root_,std::filesystem::perms::owner_all,
            std::filesystem::perm_options::replace,ec);
        if(ec){erase(root_);throw std::runtime_error("Cannot protect LLM spool directory");}
    }
    AiLlmSpoolTransport(const AiLlmSpoolTransport&)=delete;
    AiLlmSpoolTransport& operator=(const AiLlmSpoolTransport&)=delete;
    ~AiLlmSpoolTransport() {erase(root_);}
    const std::filesystem::path& directory()const noexcept{return root_;}
    std::size_t pending()const noexcept{return pending_.size();}
    // All methods run on the same host owner thread between completed ticks.
    bool enqueue(AiLlmHostJob job){
        if(!job.session||!job.actor.valid()||!validAiLlmRequest(job.request)||
           job.payload.empty()||job.payload.size()>aiLlmMaxRequestBytes||
           pending_.size()>=capacity_||next_==UINT64_MAX||!plainDirectory(root_))return false;
        for(const auto& [id,p]:pending_){
            (void)id;
            if(p.job.session==job.session&&p.job.actor==job.actor)return false;
        }
        const auto id=next_++;
        const auto dir=root_/("job-"+std::to_string(id));
        std::error_code ec;
        if(!std::filesystem::create_directory(dir,ec)||ec)return false;
        if(!publish(dir,job.payload)){erase(dir);return false;}
        pending_.emplace(id,Pending{std::move(job),Clock::now()+timeout_,dir});return true;
    }
    std::optional<AiLlmHostCompletion> poll(){
        const auto now=Clock::now();
        for(auto it=pending_.begin();it!=pending_.end();){
            auto& p=it->second;
            const auto reply=p.dir/"reply.json";
            std::error_code ec;
            const bool available=std::filesystem::exists(reply,ec);
            if(now>=p.deadline||!plainDirectory(p.dir)||ec){
                erase(p.dir);it=pending_.erase(it);continue;
            }
            if(!available){++it;continue;}
            auto text=readReply(reply);
            auto job=std::move(p.job);erase(p.dir);it=pending_.erase(it);
            if(text&&readAiLlmHostReply(job.request,*text))
                return AiLlmHostCompletion{std::move(job),std::move(*text)};
        }
        return {};
    }
    void cancelSession(std::uint64_t session){
        for(auto it=pending_.begin();it!=pending_.end();){
            if(it->second.job.session==session){erase(it->second.dir);it=pending_.erase(it);}
            else ++it;
        }
    }
};
} // namespace aiverse::lib
