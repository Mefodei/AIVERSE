#pragma once
#include "EcsFields.h"
#include "Replica.h"
#include "engine/sim/Command.h"
#include <charconv>
#include <deque>
#include <limits>

namespace aiverse::net::replica {

// GPU-TWIN: exempt — reliable message validation and ECS event delivery.
struct RpcMessage {
    ObjectId object = 0;
    uint64_t lease = 0;
    uint32_t request = 0; // zero for unsolicited server events
    std::string name;
    Json value;
    bool accepted = false, event = false;
};

// One caller and method per bucket. Refill on the server tick clock, retaining
// the partial interval while below capacity. A full bucket banks no extra time.
struct RpcBucket {
    ObjectId object = 0;
    uint64_t lease = 0, refillTick = 0;
    unsigned tokens = 0;

    bool spend(ObjectId id, uint64_t grant, uint64_t tick, unsigned cooldown, unsigned burst) {
        if (!cooldown) return true;
        if (object!=id || lease!=grant) *this={id,grant,tick,burst};
        const auto elapsed=(tick-refillTick)/cooldown;
        if (elapsed>=burst-tokens) {
            tokens=burst;
            refillTick=tick;
        } else {
            tokens+=unsigned(elapsed);
            refillTick+=elapsed*cooldown;
        }
        if (!tokens) return false;
        --tokens;
        return true;
    }
};

struct RpcInbox {
    std::map<std::string,RpcBucket> buckets; // only configured server methods
    std::deque<RpcMessage> messages;
    uint32_t lastRequest = 0;
    void push(RpcMessage message) {
        if (messages.size() >= 64) messages.pop_front();
        messages.push_back(std::move(message));
    }
    template<class Valid> std::optional<RpcMessage> take(Valid valid) {
        while (!messages.empty()) {
            auto m = std::move(messages.front());
            messages.pop_front();
            if (valid(m)) return m;
        }
        return {};
    }
};

inline bool rpcName(const std::string& s) {
    return !s.empty() && s.size() <= 48 && !(s.front() >= '0' && s.front() <= '9') &&
        s.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz_0123456789") == std::string::npos;
}

// Arguments and result types share the existing field schema. No wire-selected
// Lua function, native member or private field is looked up dynamically.
class RpcCatalog {
    static unsigned limit(const Json& row, const char* key, unsigned low, unsigned high) {
        if (!row.has(key)) return low;
        const auto& value=row[key];
        const auto token=value.dump(-1);
        unsigned result=0;
        const auto [end,error]=std::from_chars(token.data(),token.data()+token.size(),result);
        if (!value.isNumber() || error!=std::errc{} || end!=token.data()+token.size() || result<low || result>high)
            throw JsonError(std::string("invalid rpc ")+key);
        return result;
    }
public:
    struct Route {
        std::string target, field, event;
        EcsFields argument;
        unsigned cooldownTicks=0, burst=1;
        std::optional<Json> checked(const Json& value) const {
            auto copy = argument;
            if (!copy.write(field,value,EcsFields::Origin::VerifiedOwner)) return {};
            return copy.value(field);
        }
    };
    explicit RpcCatalog(const Json& scene) {
        if (!scene.has("rpc")) return;
        const auto& rows = scene["rpc"];
        if (!rows.isArray() || rows.size() > 32) throw JsonError("rpc requires at most 32 entries");
        for (const auto& row : rows.items()) {
            auto name = row.getStr("name");
            Route route{row.getStr("target"),row.getStr("field"),row.getStr("event"),{}};
            if (!row.isObject() || row.size()!=3+size_t(row.has("target"))+size_t(row.has("cooldownTicks"))+size_t(row.has("burst")) ||
                (row.has("target") && !row["target"].isString()) ||
                !rpcName(name) || !rpcName(route.event) || calls_.contains(name) || events_.contains(route.event))
                throw JsonError("invalid or duplicate rpc name or event");
            route.cooldownTicks=limit(row,"cooldownTicks",0,3600);
            route.burst=limit(row,"burst",1,16);
            if (!route.cooldownTicks && route.burst!=1) throw JsonError("rpc burst requires cooldownTicks");
            for (const auto& entry:calls_) {
                const auto& other=entry.second;
                if ((route.cooldownTicks || other.cooldownTicks) && route.target==other.target && route.field==other.field)
                    throw JsonError("a rate-limited field requires a single rpc method");
            }
            Json fieldRows = Json::array();
            for (auto field : scene["replication"].items()) {
                if (field.getStr("target")!=route.target || field.getStr("key")!=route.field ||
                    field.getStr("write")!="owner") continue;
                if (field.getBool("prediction")) throw JsonError("RPC fields cannot use direct owner prediction");
                for (auto key : {"target","owner","binding","visual","prefab","clip","loop","speed","fade","radius","priority"}) field.erase(key);
                fieldRows.push(std::move(field));
            }
            if (fieldRows.size()!=1) throw JsonError("rpc requires one owner-writable field on its target");
            Json schema=Json::object();
            schema.set("replication",std::move(fieldRows));
            route.argument=EcsFields::read(schema);
            events_.emplace(route.event,name);
            calls_.emplace(name,std::move(route));
        }
    }
    // Both legacy write channels must honor exclusive RPC fields.
    template<class Matches> bool protects(const std::string& field, Matches matches) const {
        for (const auto& entry:calls_) {
            const auto& route=entry.second;
            if (route.cooldownTicks && route.field==field && matches(route.target)) return true;
        }
        return false;
    }
    const Route* call(const std::string& name) const {
        auto it=calls_.find(name);
        return it==calls_.end()?nullptr:&it->second;
    }
    const Route* event(const std::string& name) const {
        auto it=events_.find(name);
        return it==events_.end()?nullptr:call(it->second);
    }
private:
    std::map<std::string,Route> calls_;
    std::map<std::string,std::string> events_;
};

inline Bytes encodeRpc(const RpcMessage& m) {
    ByteWriter w;
    w.u32(m.object);
    w.u64(m.lease);
    w.u32(m.request);
    w.str(m.name);
    w.u8(m.accepted?1:0);
    w.str(m.value.dump(-1));
    return std::move(w.buf);
}

inline bool decodeRpc(const Bytes& data, RpcMessage& m) {
    if (data.empty() || data.size()>1100) return false;
    ByteReader r(data.data(),data.size());
    m.object=r.u32();
    m.lease=r.u64();
    m.request=r.u32();
    m.name=r.str();
    auto accepted=r.u8();
    auto arg=r.str();
    if (!r.ok() || !r.atEnd() || !m.object || !m.lease || !rpcName(m.name) ||
        accepted>1 || arg.empty() || arg.size()>1024) return false;
    m.accepted=accepted!=0;
    try { m.value=Json::parse(arg); }
    catch (const JsonError&) { return false; }
    return true;
}
} // namespace aiverse::net::replica
