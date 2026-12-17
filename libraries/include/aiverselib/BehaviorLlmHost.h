#pragma once
// Host-side only: no networking, provider SDK or wall-clock access from
// deterministic ECS. The application supplies its own transport.
#include <aiverselib/BehaviorLlmBridgeEcs.h>
#include <aiverselib/BehaviorData.h>
#include <concepts>
#include <string>
#include <string_view>

namespace aiverse::lib {
inline constexpr std::size_t aiLlmMaxRequestBytes=16384,aiLlmMaxReplyBytes=1024,aiLlmLabelBytes=128;
inline bool validAiLlmLabel(std::string_view s){
    return !s.empty()&&s.size()<=aiLlmLabelBytes&&
        std::none_of(s.begin(),s.end(),[](unsigned char ch){return ch<32||ch==127;});
}
// Describe supplies trusted, owner-approved labels from the same catalog;
// never pass user content or arbitrary world strings as instructions.
template<class Describe>
std::optional<std::string> writeAiLlmHostRequest(const AiLlmRequest& r,Describe describe){
    if(!validAiLlmRequest(r))return {};
    auto out=Json::object();auto facts=Json::array(),options=Json::array();
    out.set("schema",ai_data::number(1));out.set("request",Json::string(std::to_string(r.id)));
    out.set("fingerprint",Json::string(std::to_string(aiLlmFingerprint(r))));
    out.set("purpose",Json::string(r.purpose==AiLlmPurpose::Goal?"goal":
        r.purpose==AiLlmPurpose::Dialogue?"dialogue":"strategy"));
    for(const auto& f:r.facts){
        const auto label=describe(r.catalog,false,f.key);
        if(!label||!validAiLlmLabel(*label))return {};
        auto row=Json::object();row.set("key",ai_data::number(f.key));row.set("label",Json::string(*label));
        row.set("value",ai_data::number(f.value));facts.push(std::move(row));
    }
    for(auto id:r.options){
        const auto label=describe(r.catalog,true,id);
        if(!label||!validAiLlmLabel(*label))return {};
        auto row=Json::object();row.set("id",ai_data::number(id));row.set("label",Json::string(*label));
        options.push(std::move(row));
    }
    out.set("facts",std::move(facts));out.set("options",std::move(options));
    out.set("allowAbstain",Json::fromBool(true));
    auto text=out.dump(-1);
    if(text.size()>aiLlmMaxRequestBytes)return {};
    return text;
}
// The complete response is a strict JSON object. No generated text, tool
// calls, extra fields, arbitrary command payloads or repair-by-execution.
inline std::optional<AiLlmReply> readAiLlmHostReply(const AiLlmRequest& request,std::string_view text){
    if(!validAiLlmRequest(request)||text.empty()||text.size()>aiLlmMaxReplyBytes)return {};
    try{
        const auto j=Json::parse(std::string(text));
        ai_data::keys(j,"llm.reply",{"schema","request","fingerprint","choice"});
        if(ai_data::field(j,"llm.reply","schema",1,1)!=1)return {};
        const AiLlmReply r{ai_data::mask(j["request"],"llm.reply.request",1),
            ai_data::mask(j["fingerprint"],"llm.reply.fingerprint"),
            ai_data::field(j,"llm.reply","choice",0,UINT32_MAX)};
        if(r.request!=request.id||r.fingerprint!=aiLlmFingerprint(request)||
            (r.choice&&!std::binary_search(request.options.begin(),request.options.end(),r.choice)))return {};
        return r;
    }catch(const JsonError&){return {};}
}
// Host-only routing identity is deliberately not included in the provider
// prompt. Invalidate the host session on load, rollback, project switch or
// authority change, and cancel outstanding transport work. A result from a
// different actor/session must never be rebound to a matching request ID.
struct AiLlmHostJob {
    std::uint64_t session{};
    Entity actor{kNullEntity};
    AiLlmRequest request;
    std::string payload;
};
template<class Authorize,class Describe>
std::optional<AiLlmHostJob> makeAiLlmHostJob(const Simulation& sim,Entity actor,
    std::uint64_t session,Authorize authorize,Describe describe){
    if(!session)return {};
    const auto request=exportAiLlmRequest(sim,actor,authorize);
    if(!request)return {};
    auto payload=writeAiLlmHostRequest(*request,describe);
    if(!payload)return {};
    return AiLlmHostJob{session,actor,*request,std::move(*payload)};
}
// A local inference runtime, HTTP client or external worker implements this
// host interface. No provider SDK, credentials or callback enters ECS.
// The host supplies bounded queues, cancellation and deadlines and invokes
// these methods outside simulation. Worker completion retains the exact job.
struct AiLlmHostCompletion {AiLlmHostJob job;std::string reply;};
template<class Transport>
concept AiLlmHostTransport = requires(Transport& host, AiLlmHostJob job, std::uint64_t session) {
    { host.enqueue(std::move(job)) } -> std::same_as<bool>;
    { host.poll() } -> std::same_as<std::optional<AiLlmHostCompletion>>;
    { host.cancelSession(session) } -> std::same_as<void>;
};
// On the authoritative host's sim thread at a completed barrier, validate
// current routing/session, permissions and exact request before creating a
// recorded future input. Caller uses the existing authenticated input path,
// not direct state mutation or a worker-thread Simulation::submit.
template<class Authorize>
std::optional<Command> routeAiLlmHostReply(const Simulation& sim,
    const AiLlmHostCompletion& completion,std::uint64_t currentSession,
    std::uint16_t type,std::uint32_t executionTick,Authorize authorize){
    const auto& job=completion.job;
    if(!currentSession||job.session!=currentSession||executionTick<=sim.tick()||
        executionTick>=job.request.expiresTick)return {};
    const auto current=exportAiLlmRequest(sim,job.actor,authorize);
    if(!current||*current!=job.request)return {};
    const auto reply=readAiLlmHostReply(*current,completion.reply);
    if(!reply)return {};
    return makeAiLlmReplyCommand(type,job.actor,*reply,executionTick);
}
} // namespace aiverse::lib
