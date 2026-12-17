#pragma once
// Diagnostic data only. Instrument one existing, read-only inspector field on the simulation
// thread. The observer never creates world data, submits actions or participates in checksums.
// GPU-TWIN: exempt — optional control-flow diagnostics at sequential dispatch boundaries.
#include "Simulation.h"
#include <algorithm>
#include <array>
#include <deque>
#include <string_view>

namespace aiverse {

class ExecutionTrace {
public:
    using Id = std::uint32_t;
    static constexpr std::size_t capacity = 512, eventLimit = 256, pendingLimit = 128;
    static constexpr std::uint32_t tickLimit = 600;
    enum class Kind { System, Command, Event, Delivery, Change };
    enum class Stop { Recording, User, TickLimit, Unavailable, ReaderFailed, DepthLimit };
    struct Value {
        std::array<int64_t,3> components{};
        bool operator==(const Value&) const = default;
    };
    struct Node {
        Id id{}, parent{}, context{}, previous{};
        std::uint32_t tick{}, seq{}, index{};
        Kind kind{};
        std::uint16_t type{};
        std::uint8_t player{};
        std::string system;
        Entity a=kNullEntity,b=kNullEntity;
        Value before{},after{};
    };

    Entity entity() const { return entity_; }
    const std::string& component() const { return field_->component; }
    const std::string& field() const { return field_->field; }
    LiveEditValue valueKind() const { return field_->kind; }
    std::uint32_t startTick() const { return start_; }
    std::uint32_t endTick() const { return lastTick_; }
    std::uint32_t missingOrigins() const { return gaps_; }
    std::uint32_t evicted() const { return next_-1-std::uint32_t(nodes_.size()); }
    const std::deque<Node>& nodes() const { return nodes_; }
    const Node* find(Id id) const {
        if(nodes_.empty()||id<nodes_.front().id||id>=next_)return nullptr;
        return &nodes_[id-nodes_.front().id];
    }
    Stop status() const { return status_; }
    void stop() { if(recording())status_=Stop::User; }

private:
    friend class Simulation;
    struct Pending { std::uint32_t tick,seq; std::uint8_t player; Id parent; };
    Entity entity_;
    const LiveEditField* field_; // registry frozen at the end of setup, lifetime owned by Simulation
    std::uint32_t start_,lastTick_,gaps_=0;
    Stop status_=Stop::Recording;
    Id next_=1,lastWrite_=0;
    std::deque<Node> nodes_;
    std::vector<std::int64_t> scratch_;
    Value value_{};
    std::array<Pending,pendingLimit> queued_{};
    std::size_t queueSize_=0;
    std::array<Id,eventLimit> producers_{};
    std::size_t eventsSeen_=0;
    std::array<Node,8> stack_{};
    std::size_t depth_=0;

    ExecutionTrace(const Simulation& s,Entity e,const LiveEditField& f)
        : entity_(e),field_(&f),start_(s.tick()),lastTick_(s.tick()) {
        eventsSeen_=std::min(s.events().size(),eventLimit);
        scratch_.reserve(3);
        read(s,value_);
    }
    bool recording() const { return status_==Stop::Recording; }
    bool read(const Simulation& s,Value& out) {
        // Commands and nested deliveries run inside the system's audit. Discard
        // only reads appended by the inspector, even if the reader throws.
        // Leave the audit attached so any writes remain visible.
        auto* audit=s.world().accessAudit();
        struct ObserverReads {
            WorldAccessAudit* audit;
            std::size_t components,resources;
            ~ObserverReads() {
                if(!audit)return;
                audit->reads.resize(components);
                audit->resourceReads.resize(resources);
            }
        } restore{audit,audit?audit->reads.size():0,audit?audit->resourceReads.size():0};
        try {
            scratch_.clear();
            if(s.world().alive(entity_)&&field_->read(s,entity_,scratch_)&&
               scratch_.size()==liveEditArity(field_->kind)) {
                std::copy(scratch_.begin(),scratch_.end(),out.components.begin());
                return true;
            }
            status_=Stop::Unavailable;
        } catch(...) { status_=Stop::ReaderFailed; }
        return false;
    }
    Id add(Node n) {
        n.id=next_++;
        n.tick=lastTick_;
        if(nodes_.size()==capacity)nodes_.pop_front();
        nodes_.push_back(std::move(n));
        return nodes_.back().id;
    }
    Id scope() {
        if(!depth_)return 0;
        auto& current=stack_[depth_-1];
        if(!current.id)current.id=add(current);
        return current.id;
    }
    void sample(const Simulation& s) {
        if(!recording())return;
        Value v;
        if(!read(s,v)||v==value_)return;
        Node n;
        n.kind=Kind::Change;n.parent=scope();n.previous=lastWrite_;
        n.before=value_;n.after=v;
        if(!n.parent)++gaps_;
        lastWrite_=add(std::move(n));
        value_=v;
    }
    void collect(const Simulation& s) {
        if(!recording())return;
        const auto& events=s.events();
        const auto end=std::min(events.size(),eventLimit);
        while(eventsSeen_<end) {
            const auto& e=events[eventsSeen_];
            Node n;
            n.kind=Kind::Event;n.parent=scope();n.index=std::uint32_t(eventsSeen_);
            n.type=e.type;n.a=e.a;n.b=e.b;
            producers_[eventsSeen_++]=add(std::move(n));
        }
    }
    void beginTick(const Simulation& s) {
        if(!recording())return;
        if(s.tick()-start_>=tickLimit){status_=Stop::TickLimit;return;}
        lastTick_=s.tick();eventsSeen_=0;
        // Pending input that predates the watch has no observed submitter.
        for(std::size_t i=0;i<queueSize_;)
            if(queued_[i].tick<lastTick_)queued_[i]=queued_[--queueSize_];else ++i;
    }
    // A submitter is known only when its key is unique in the real pending bucket.
    // Once a collision is seen, no command with that key inherits an origin.
    void submitted(const Command& c,const std::vector<Command>& bucket) {
        if(!recording())return;
        for(std::size_t i=0;i<queueSize_;++i) {
            auto& p=queued_[i];
            if(p.tick==c.tick&&p.player==c.player&&p.seq==c.seq) {
                p.parent=0;++gaps_;return;
            }
        }
        if(!depth_)return;
        if(queueSize_==pendingLimit||bucket.size()>pendingLimit||
           std::any_of(bucket.begin(),bucket.end(),[&](const Command& p){
               return p.player==c.player&&p.seq==c.seq;
           })){++gaps_;return;}
        queued_[queueSize_++]={c.tick,c.seq,c.player,scope()};
    }
    void begin(const Simulation& s,std::string_view system,const Command* c=nullptr) {
        if(!recording())return;
        if(depth_){status_=Stop::DepthLimit;return;}
        lastTick_=s.tick();
        sample(s); // changes outside an observed invocation have no writer
        if(!recording())return;
        auto& n=stack_[depth_++];
        n.id=n.parent=n.context=0;
        if(c) {
            n.kind=Kind::Command;n.type=c->type;n.player=c->player;n.seq=c->seq;
            n.system.clear();
            for(std::size_t i=0;i<queueSize_;++i) {
                const auto& p=queued_[i];
                if(p.tick==c->tick&&p.player==c->player&&p.seq==c->seq){n.parent=p.parent;break;}
            }
        } else {
            n.kind=Kind::System;n.type=0;n.player=0;n.seq=0;
            n.system=liveEditName(system)?system:"[unnamed]";
        }
    }
    void delivery(const Simulation& s,std::size_t i) {
        if(!recording())return;
        if(!depth_||depth_==stack_.size()){status_=Stop::DepthLimit;return;}
        sample(s);collect(s);
        if(!recording())return;
        const auto caller=scope();
        auto& n=stack_[depth_++];
        n.id=0;n.kind=Kind::Delivery;n.context=caller;
        n.index=std::uint32_t(i);
        n.parent=i<eventsSeen_?producers_[i]:0;
        if(!n.parent)++gaps_;
    }
    void end(const Simulation& s) {
        if(!recording())return;
        sample(s);collect(s);
        if(depth_)--depth_;
    }
};
} // namespace aiverse
