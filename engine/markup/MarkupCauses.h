#pragma once
#include "MarkupEdits.h"
#include "MarkupRedact.h"
#include "engine/sim/ExecutionTrace.h"
#include <span>

namespace aiverse::markup {

// A value snapshot of the local diagnostics. No reader or World reference escapes a pause.
struct CauseReport {
    using Node=ExecutionTrace::Node;
    using Kind=ExecutionTrace::Kind;
    using Stop=ExecutionTrace::Stop;
    using Id=ExecutionTrace::Id;

    Entity entity;
    std::string component,field;
    LiveEditValue kind;
    Stop status;
    std::uint32_t start,end,gaps,evicted;
    std::vector<Node> nodes;

    explicit CauseReport(const ExecutionTrace& t)
        :entity(t.entity()),component(t.component()),field(t.field()),kind(t.valueKind()),
         status(t.status()),start(t.startTick()),end(t.endTick()),gaps(t.missingOrigins()),
         evicted(t.evicted()),nodes(t.nodes().begin(),t.nodes().end()) {}

    const Node* find(Id id) const {
        if(nodes.empty()||id<nodes.front().id||id>nodes.back().id)return nullptr;
        return &nodes[id-nodes.front().id];
    }
    const char* state() const {
        switch(status) {
            case Stop::Recording:return "recording";
            case Stop::User:return "stopped";
            case Stop::TickLimit:return "tick limit reached";
            case Stop::Unavailable:return "entity or field unavailable";
            case Stop::ReaderFailed:return "field reader failed";
            case Stop::DepthLimit:return "nested delivery limit reached";
        }
        return "unknown";
    }
    static const char* name(Kind k) {
        switch(k) {
            case Kind::Change:return "change";
            case Kind::Command:return "command";
            case Kind::Event:return "event";
            case Kind::Delivery:return "delivery";
            case Kind::System:return "system";
        }
        return "unknown";
    }

    // Values use the existing inspector ABI. Decimal strings keep all 64 bits.
    std::string value(const ExecutionTrace::Value& v) const {
        if(kind==LiveEditValue::Integer)return std::to_string(v.components[0]);
        std::string text;
        for(std::size_t i=0;i<liveEditArity(kind);++i) {
            if(i)text+=", ";
            const auto x=v.components[i];
            const auto magnitude=x<0?std::uint64_t(-(x+1))+1:std::uint64_t(x);
            if(x<0)text+="-";
            text+=std::to_string(magnitude/65536);
            if(auto fraction=magnitude%65536) {
                text+=".";
                while(fraction){fraction*=10;text+=char('0'+fraction/65536);fraction%=65536;}
            }
        }
        return text;
    }
    Json json(std::span<const std::string> terms={}) const {
        auto result=Json::object();
        auto text=[&](const std::string& v){return Json::string(scrubText(v,terms));};
        auto num=[](int64_t n){return Json::number(n);};
        result.set("schema",num(1));result.set("entity",Json::string(*entityTarget(entity.packed())));
        result.set("component",text(component));result.set("field",text(field));
        result.set("format",Json::string(kind==LiveEditValue::Integer?"int64":kind==LiveEditValue::Vec3?"vec3-q16":"q16"));
        result.set("state",Json::string(state()));
        result.set("startTick",num(start));result.set("lastTick",num(end));
        result.set("missingOrigins",num(gaps));result.set("evicted",num(evicted));
        // Save only nodes reachable from actual changes. Other participants'
        // events can share the same tick without being evidence for this field.
        std::array<bool,ExecutionTrace::capacity> selected{};
        const auto mark=[&](Id id){if(find(id))selected[id-nodes.front().id]=true;};
        for(auto it=nodes.rbegin();it!=nodes.rend();++it) {
            if(it->kind==Kind::Change)mark(it->id);
            if(!selected[it->id-nodes.front().id])continue;
            mark(it->parent);mark(it->context);
        }
        auto rows=Json::array();
        for(const auto& n:nodes) {
            if(!selected[n.id-nodes.front().id])continue;
            auto row=Json::object();
            row.set("id",num(n.id));row.set("tick",num(n.tick));row.set("kind",Json::string(name(n.kind)));
            if(n.parent)row.set("parent",num(n.parent));
            if(n.context)row.set("context",num(n.context));
            if(n.previous)row.set("previousValue",num(n.previous));
            if(n.kind==Kind::System)row.set("system",text(n.system));
            if(n.kind==Kind::Command) {
                row.set("type",num(n.type));row.set("player",num(n.player));row.set("sequence",num(n.seq));
            }
            if(n.kind==Kind::Delivery||n.kind==Kind::Event)row.set("eventIndex",num(n.index));
            if(n.kind==Kind::Event) {
                row.set("type",num(n.type));
                if(n.a.valid())row.set("a",Json::string(*entityTarget(n.a.packed())));
                if(n.b.valid())row.set("b",Json::string(*entityTarget(n.b.packed())));
            }
            if(n.kind==Kind::Change) {
                row.set("before",text(value(n.before)));row.set("after",text(value(n.after)));
            }
            if(!n.parent||!find(n.parent))row.set("origin",Json::string(n.parent?"evicted":"unknown"));
            if(n.context&&!find(n.context))row.set("contextGap",Json::fromBool(true));
            rows.push(std::move(row));
        }
        result.set("nodes",std::move(rows));
        return result;
    }
};

} // namespace aiverse::markup
