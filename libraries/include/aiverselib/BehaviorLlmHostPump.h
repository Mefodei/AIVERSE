#pragma once
// Application-owned completed-tick bridge. No external I/O or submission
// from an ECS system. A host must explicitly reset session on rollback/load,
// project switch and authority change, even if the tick did not decrease.
#include <aiverselib/BehaviorLlmHost.h>
#include <map>

namespace aiverse::lib {
struct AiLlmHostPumpReport {
    std::uint32_t exported{},queued{},completed{},submitted{},dropped{};
};
template<AiLlmHostTransport Transport>
class AiLlmHostPump {
    Transport& transport_;
    std::uint64_t session_{};
    std::uint32_t lastTick_{};
    bool sampled_{};
    struct Seen {std::uint64_t id{},fingerprint{};bool finished{};};
    std::vector<Entity> scope_;
    std::map<std::uint64_t,Seen> seen_;
public:
    explicit AiLlmHostPump(Transport& transport):transport_(transport){}
    AiLlmHostPump(const AiLlmHostPump&)=delete;
    AiLlmHostPump& operator=(const AiLlmHostPump&)=delete;
    ~AiLlmHostPump(){if(session_)transport_.cancelSession(session_);}
    // The host supplies a strictly increasing nonzero routing generation.
    // Reusing a generation is refused, even on a different simulation.
    bool reset(std::uint64_t session){
        if(!session||session<=session_)return false;
        if(session_)transport_.cancelSession(session_);
        session_=session;seen_.clear();scope_.clear();sampled_=false;lastTick_=0;return true;
    }
    // actors is an explicitly authorized export scope, sorted by packed ID.
    // submit is the existing authenticated, recorded host ingress and returns
    // true only when the future command has been accepted into that stream.
    // No direct Simulation::applyCommand or worker-thread submit.
    template<class Authorize,class Describe,class Submit>
    AiLlmHostPumpReport pump(const Simulation& sim,std::span<const Entity> actors,
        std::uint16_t replyType,std::uint32_t executionTick,bool authoritative,bool replay,
        Authorize authorize,Describe describe,Submit submit){
        AiLlmHostPumpReport report;
        if(!session_)return report;
        if(!authoritative||replay||(sampled_&&sim.tick()<lastTick_)){
            transport_.cancelSession(session_);seen_.clear();
            // Require a new session before resuming; keep the watermark.
            sampled_=true;lastTick_=UINT32_MAX;return report;
        }
        if(sampled_&&lastTick_==UINT32_MAX)return report;
        if(!replyType||replyType==kSetSeatController||executionTick<=sim.tick()||actors.size()>32)
            return report;
        for(std::size_t i=0;i<actors.size();++i)
            if(!actors[i].valid()||(i&&actors[i-1].packed()>=actors[i].packed()))return report;
        // Scope changes require an explicit new session: an old completion
        // must not be reattached when an actor leaves and later re-enters.
        if(sampled_&&!std::equal(scope_.begin(),scope_.end(),actors.begin(),actors.end())){
            transport_.cancelSession(session_);seen_.clear();lastTick_=UINT32_MAX;return report;
        }
        if(!sampled_)scope_.assign(actors.begin(),actors.end());
        sampled_=true;lastTick_=sim.tick();
        const auto permitted=[&](const World& w,Entity actor,const AiLlmRequest& r){
            return std::binary_search(actors.begin(),actors.end(),actor,
                [](Entity a,Entity b){return a.packed()<b.packed();})&&authorize(w,actor,r);
        };
        // Bounded per barrier even for a custom transport.
        for(std::size_t i=0;i<32;++i){
            auto completion=transport_.poll();if(!completion)break;
            ++report.completed;
            const auto& job=completion->job;
            const auto it=seen_.find(job.actor.packed());
            if(job.session!=session_||it==seen_.end()||it->second.finished||it->second.id!=job.request.id||
               it->second.fingerprint!=aiLlmFingerprint(job.request)){
                ++report.dropped;continue;
            }
            it->second.finished=true;
            const auto command=routeAiLlmHostReply(sim,*completion,session_,replyType,executionTick,permitted);
            if(command&&submit(*command))++report.submitted;else ++report.dropped;
        }
        for(const auto actor:actors){
            auto job=makeAiLlmHostJob(sim,actor,session_,permitted,describe);
            if(!job)continue;
            ++report.exported;
            const auto key=actor.packed(),id=job->request.id,fingerprint=aiLlmFingerprint(job->request);
            auto it=seen_.find(key);
            if(it!=seen_.end()&&id<=it->second.id)continue;
            // Do not retry the same request after transport failure or a
            // rejected submission. Deterministic expiry leaves local AI active.
            seen_[key]={id,fingerprint,false};
            if(transport_.enqueue(std::move(*job)))++report.queued;else ++report.dropped;
        }
        return report;
    }
};
} // namespace aiverse::lib
