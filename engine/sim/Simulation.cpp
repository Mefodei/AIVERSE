#include "Simulation.h"
#include "../core/SaveFormat.h"
#include "ExecutionTrace.h"
#include "SimulationStepTiming.h"
#include "engine/pulse/SourceScopes.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#if defined(__GNUG__)
#include <cxxabi.h>
#endif
#include <algorithm>
#if AIVERSE_SIM_PHYSIS
#include "engine/physis/PhysisAutoInstall.h"
#endif

namespace aiverse {

namespace {
thread_local double* stepMilliseconds = nullptr;
}
SimulationStepTiming::SimulationStepTiming(double& milliseconds) : previous_(stepMilliseconds) {
    stepMilliseconds = &milliseconds;
}
SimulationStepTiming::~SimulationStepTiming() { stepMilliseconds = previous_; }

void writeCommand(ByteWriter& w, const Command& c) {
    w.u32(c.tick); w.u8(c.player); w.u8(uint8_t(c.args.empty() ? c.flags & ~kCmdHasArgs : c.flags | kCmdHasArgs)); w.u16(c.type); w.u32(c.seq);
    w.u32(uint32_t(c.units.size()));
    for (auto& e : c.units) w.u64(e.packed());
    w.u64(c.target.packed());
    // Value bits of the build's mode (Q16 raw in the deterministic mode, IEEE double in float): replays and the
    // wire carry the exact point the simulation applied.
    w.i64(int64_t(c.point.x.bits())); w.i64(int64_t(c.point.y.bits())); w.i64(int64_t(c.point.z.bits()));
    w.i64(c.param);
    if (!c.args.empty()) {
        w.u32(uint32_t(c.args.size()));
        for (int64_t v : c.args) w.i64(v);
    }
}

Command readCommand(ByteReader& r) {
    Command c;
    c.tick = r.u32(); c.player = r.u8(); c.flags = r.u8(); c.type = r.u16(); c.seq = r.u32();
    uint32_t n = r.u32();
    if (n > 100000) n = 0; // corrupted input guard
    c.units.reserve(n);
    for (uint32_t i = 0; i < n && r.ok(); ++i) c.units.push_back(Entity::fromPacked(r.u64()));
    c.target = Entity::fromPacked(r.u64());
    c.point.x = realFromBits(uint64_t(r.i64())); c.point.y = realFromBits(uint64_t(r.i64())); c.point.z = realFromBits(uint64_t(r.i64()));
    c.param = r.i64();
    if (c.flags & kCmdHasArgs) {
        uint32_t na = r.u32();
        if (na > 4096) na = 0; // corrupted input guard
        for (uint32_t i = 0; i < na && r.ok(); ++i) c.args.push_back(r.i64());
    }
    c.flags &= uint8_t(~kCmdHasArgs);   // wire-only: commands compare equal to the ones submitted
    return c;
}

Simulation::Simulation(SimConfig cfg, GameModule module)
    : cfg_(cfg), module_(std::move(module)), rng_(cfg.seed), tickRate_(cfg.tickRate ? cfg.tickRate : 20),
      dt_(Real::fromRatio(1, tickRate_)) {
    if (!ownsWorld(role())) cfg_.singleAuthorityPhysics = false;
}

void Simulation::bindSession(WorldRole target, CommandSink sink) {
    if (!sink || !canAttachSession(target)) throw std::invalid_argument("incompatible simulation session role");
    cfg_.role = target;
    setCommandSink(std::move(sink));
}

void Simulation::setup(const Json& rules, const Json& map) {
    ++stateRestoreSerial_;diagnosticPauseRequested_=false;executionTrace_.reset();
    std::vector<PlayerInfo> seats;
    const Json& ps = map["players"];
    for (size_t i = 0; i < ps.size(); ++i) {
        PlayerInfo p;
        p.slot = uint8_t(i + 1);
        p.name = ps[i].getStr("name", "Player " + std::to_string(i + 1));
        p.team = uint8_t(ps[i].getInt("team", int64_t(i + 1)));
        const std::string controller = ps[i].getStr("controller", controllerName(defaultController(p.slot)));
        p.controller = controller == "human" ? SeatController::Human :
                       controller == "computer" ? SeatController::Computer : SeatController::Empty;
        seats.push_back(p);
    }
    setPlayerSeats(seats);
    module_.setup(*this, rules, map);
#if AIVERSE_SIM_PHYSIS
    // Shared nature simulation from data (map "physis" block), for any module.
    physis::autoInstallFromMap(*this, map);
#endif
    persistentEcs_.seal();
    setupComplete_=true;
    auto completed=std::move(setupCompletedHooks_);
    for(auto& hook:completed)hook(*this);
}

bool Simulation::registerSharedCommandHandler(uint16_t type,SharedCommandHandler handler){
    return !setupComplete_&&type!=0&&handler&&
           sharedCommands_.emplace(type,std::move(handler)).second;
}
bool Simulation::addSetupCompletedHook(SystemFn fn){
    if(setupComplete_||!fn)return false;
    setupCompletedHooks_.push_back(std::move(fn));return true;
}
bool Simulation::addStepGate(StepGate gate){
    if(setupComplete_||!gate)return false;
    stepGates_.push_back(std::move(gate));return true;
}
bool Simulation::readyToStep(){
    if (!runsSimulation(role()) || (role() == WorldRole::LockstepPeer && !sink_)) return false;
    if(!module_.readyToStep(*this))return false;
    for(auto& gate:stepGates_)if(!gate(*this))return false;
    return true;
}

bool Simulation::registerLiveEditField(LiveEditField field){
    if(setupComplete_||!liveEditName(field.component)||!liveEditName(field.field)||!field.write||
       liveEditField(field.component,field.field))return false;
    liveEditFields_.push_back(std::move(field));return true;
}
bool Simulation::registerLiveEditSpawn(LiveEditSpawn spawn){
    if(setupComplete_||!spawn||liveEditSpawn_)return false;
    liveEditSpawn_=std::move(spawn);return true;
}
bool Simulation::registerLiveEditRemove(LiveEditRemove remove){
    if(setupComplete_||!remove||liveEditRemove_)return false;
    liveEditRemove_=std::move(remove);return true;
}
const LiveEditField* Simulation::liveEditField(const std::string& component,const std::string& field)const{
    for(const auto& f:liveEditFields_)if(f.component==component&&f.field==field)return &f;
    return nullptr;
}
LiveEditResult Simulation::checkLiveEdit(const LiveEdit& e)const{
    switch(e.op){
    case LiveEditOp::SetField:{
        const auto* f=liveEditField(e.component,e.field);
        if(!f)return LiveEditResult::UnknownField;
        if(e.value.size()!=liveEditArity(f->kind))return LiveEditResult::Malformed;
        return world_.alive(e.entity)?LiveEditResult::Ok:LiveEditResult::StaleEntity;
    }
    case LiveEditOp::Spawn:
        if(!liveEditSpawn_)return LiveEditResult::UnknownField;
        if(e.value.size()!=1||e.value[0]<0||e.value[0]>int64_t(players().size()))return LiveEditResult::Malformed;
        return LiveEditResult::Ok;
    case LiveEditOp::Remove:
        if(!liveEditRemove_)return LiveEditResult::UnknownField;
        if(!world_.alive(e.entity))return LiveEditResult::StaleEntity;
        return world_.has<PlayerInfo>(e.entity)?LiveEditResult::Refused:LiveEditResult::Ok;   // seats are not removable
    case LiveEditOp::AddComponent:
    case LiveEditOp::RemoveComponent:
    case LiveEditOp::SetComponent:{
        if(!world_.alive(e.entity))return LiveEditResult::StaleEntity;
        PersistentEcsRegistry::ComponentValue current;
        const auto state=persistentEcs_.componentValue(world_,e.component,e.entity,current);
        if(state==EntityComponent::Failed)return LiveEditResult::UnknownField;
        if((e.op==LiveEditOp::AddComponent)!=(state==EntityComponent::Absent))return LiveEditResult::Refused;
        return LiveEditResult::Ok;
    }
    }
    return LiveEditResult::Malformed;
}
bool Simulation::runLiveEdit(const Command& cmd,Entity* spawned){
    LiveEdit e;
    if(!decodeLiveEdit(cmd,e)||checkLiveEdit(e)!=LiveEditResult::Ok)return false;
    switch(e.op){
    case LiveEditOp::SetField:
        return liveEditField(e.component,e.field)->write(*this,e.entity,std::span<const int64_t>(e.value));
    case LiveEditOp::Spawn:{
        const Entity made=liveEditSpawn_(*this,e.component,uint8_t(e.value[0]),e.point);
        if(spawned)*spawned=made;
        return made.valid();
    }
    case LiveEditOp::Remove:
        return liveEditRemove_(*this,e.entity);
    case LiveEditOp::AddComponent:
    case LiveEditOp::RemoveComponent:
    case LiveEditOp::SetComponent:{
        using Edit=PersistentEcsRegistry::ComponentEdit;
        const Edit op=e.op==LiveEditOp::AddComponent?Edit::Add:e.op==LiveEditOp::SetComponent?Edit::Set:Edit::Remove;
        return persistentEcs_.editComponent(world_,op,e.component,e.entity,e.bytes,&liveEditWhy_);
    }
    }
    return false;
}
bool Simulation::registerLiveData(LiveDataOwner owner){
    if(setupComplete_||!liveEditName(owner.target)||!owner.save||!owner.fold||!owner.install||
       owner.maxBytes==0||owner.maxBytes>kLiveDataMaxBytes||liveDataOwner(owner.target))return false;
    liveDataOwners_.push_back(std::move(owner));return true;
}
const LiveDataOwner* Simulation::liveDataOwner(std::string_view target)const{
    for(const auto& o:liveDataOwners_)if(o.target==target)return &o;
    return nullptr;
}
std::string Simulation::liveDataState(std::string_view target)const{
    if(const auto it=liveData_.find(std::string(target));it!=liveData_.end())return *it->second.current;
    const auto* o=liveDataOwner(target);
    return o?o->save(*this):std::string();
}
bool Simulation::liveDataChanged(std::string_view target)const{
    const auto it=liveData_.find(std::string(target));
    return it!=liveData_.end()&&it->second.current!=it->second.base;
}
bool Simulation::checkLiveData(std::string_view target,std::string_view payload,std::string* why)const{
    const auto* o=liveDataOwner(target);
    if(!o){if(why)*why="unknown target";return false;}
    if(payload.empty()||payload.size()>o->maxBytes){if(why)*why="payload size";return false;}
    std::string next;
    try{return o->fold(*this,liveDataState(target),payload,next,why);}
    catch(const std::exception& e){if(why)*why=e.what();return false;}
}
bool Simulation::installLiveDataState(const std::string& target,std::shared_ptr<const std::string> state){
    const auto* o=liveDataOwner(target);
    auto it=liveData_.find(target);
    if(!o||it==liveData_.end()||!state)return false;
    if(it->second.current==state)return true;
    if(!o->install(*this,*state,false))return false;
    it->second.current=std::move(state);
    it->second.hash=liveDataHash(*it->second.current);
    return true;
}
bool Simulation::foldInstallLiveData(const std::string& target,std::string_view payload,bool live,std::string* why){
    const auto* o=liveDataOwner(target);
    if(!o||payload.empty()||payload.size()>o->maxBytes){if(why)*why=o?"payload size":"unknown target";return false;}
    try{
        auto it=liveData_.find(target);
        const bool created=it==liveData_.end();
        if(created){
            auto base=std::make_shared<const std::string>(o->save(*this));
            it=liveData_.emplace(target,LiveDataSlot{base,base,liveDataHash(*base)}).first;
        }
        std::string next;
        if(!o->fold(*this,*it->second.current,payload,next,why)||!o->install(*this,next,live)){
            if(created)liveData_.erase(it);
            return false;
        }
        // Content equal to the base is the base: the checksum then matches a run that never reloaded.
        it->second.current=next==*it->second.base?it->second.base:std::make_shared<const std::string>(std::move(next));
        it->second.hash=liveDataHash(*it->second.current);
        return true;
    }catch(const std::exception& e){if(why)*why=e.what();return false;}
}
LiveEditResult Simulation::applyLiveData(std::string_view target,std::string_view payload,std::string* why){
    if(!setupComplete_)return LiveEditResult::NotReady;
    if(!liveEditsAllowed())return LiveEditResult::Hosted;
    if(!cfg_.recordCommands)return LiveEditResult::NotReady;   // the command log carries the payload
    if(const auto it=pending_.find(tick_);it!=pending_.end())
        for(const auto& c:it->second)if(!c.player)return LiveEditResult::Busy;
    if(!liveDataOwner(target))return LiveEditResult::UnknownField;
    auto cmds=encodeLiveData(target,payload);
    if(cmds.empty())return LiveEditResult::Malformed;
    const auto eventCount=events_.size();
    const bool ok=foldInstallLiveData(std::string(target),payload,true,why);
    events_.resize(eventCount);
    if(!ok)return LiveEditResult::Refused;
    world_.flush();
    uint32_t seq=seqByPlayer_[0];
    for(auto& c:cmds){c.tick=tick_;c.seq=++seq;executed_.push_back(std::move(c));}
    seqByPlayer_[0]=seq;
    return LiveEditResult::Ok;
}
void Simulation::runLiveDataChunk(const Command& cmd){
    if(cmd.player||!agreedLiveEdits()){liveDataAssembly_.reset();return;}
    auto done=liveDataAssembly_.feed(cmd);
    if(!done)return;
    const auto n=events_.size();
    if(!foldInstallLiveData(done->target,done->payload,true,nullptr))++liveDataReplayRefusals_;
    events_.resize(n);
    world_.flush();
}
LiveEditResult Simulation::applyLiveEdit(const LiveEdit& edit,Entity* spawned){
    if(spawned)*spawned=kNullEntity;
    liveEditWhy_.clear();
    if(!setupComplete_)return LiveEditResult::NotReady;
    if(!liveEditsAllowed())return LiveEditResult::Hosted;
    if(const auto it=pending_.find(tick_);it!=pending_.end())
        for(const auto& c:it->second)if(!c.player)return LiveEditResult::Busy;   // replay order must equal live order
    Command c=encodeLiveEdit(edit);
    LiveEdit decoded;
    if(c.type!=kLiveEditCommand||!decodeLiveEdit(c,decoded))return LiveEditResult::Malformed;
    if(const auto r=checkLiveEdit(decoded);r!=LiveEditResult::Ok)return r;
    const auto seqIt=seqByPlayer_.find(0);
    c.tick=tick_;
    c.seq=(seqIt==seqByPlayer_.end()?0u:seqIt->second)+1u;
    const auto eventCount=events_.size();
    if(executionTrace_)executionTrace_->begin(*this,{},&c);
    const bool ok=runLiveEdit(c,spawned);
    events_.resize(eventCount);
    if(executionTrace_)executionTrace_->end(*this);
    if(!ok)return LiveEditResult::Refused;   // owners refuse before writing
    seqByPlayer_[0]=c.seq;
    world_.flush();
    if(cfg_.recordCommands)executed_.push_back(std::move(c));
    return LiveEditResult::Ok;
}

std::vector<Command> Simulation::boundaryLiveCommands() const{
    std::vector<Command> out;
    for(auto it=executed_.rbegin();it!=executed_.rend()&&it->tick==tick_;++it)
        if(!it->player&&it->type==kLiveEditCommand)out.push_back(*it);
    std::reverse(out.begin(),out.end());
    return out;
}
LiveEditResult Simulation::applyAgreedLiveCommands(const std::vector<Command>& cmds){
    if(!setupComplete_)return LiveEditResult::NotReady;
    if(role()==WorldRole::Replay||!agreedLiveEdits())return LiveEditResult::Hosted;
    if(!cfg_.recordCommands)return LiveEditResult::NotReady;
    if(cmds.empty())return LiveEditResult::Malformed;
    for(const auto& c:cmds)if(c.player||c.type!=kLiveEditCommand)return LiveEditResult::Malformed;
    if(const auto it=pending_.find(tick_);it!=pending_.end())
        for(const auto& c:it->second)if(!c.player)return LiveEditResult::Busy;
    // The same calls, in the same order, as stepWithInput runs them at the start of this tick.
    const auto eventCount=events_.size();
    bool ok=true;
    liveDataAssembly_.reset();
    const auto refusalsBefore=liveDataReplayRefusals_;
    uint32_t seq=seqByPlayer_[0];
    for(const auto& in:cmds){
        Command c=in;c.tick=tick_;c.seq=++seq;c.flags&=uint8_t(~kCmdHasArgs);
        if(isLiveDataCommand(c))runLiveDataChunk(c);
        else{liveDataAssembly_.reset();ok=runLiveEdit(c,nullptr)&&ok;world_.flush();}
        executed_.push_back(std::move(c));
    }
    liveDataAssembly_.reset();
    seqByPlayer_[0]=seq;
    events_.resize(eventCount);
    world_.flush();
    if(liveDataReplayRefusals_!=refusalsBefore)ok=false;
    return ok?LiveEditResult::Ok:LiveEditResult::Refused;
}

void Simulation::setPlayerSeats(const std::vector<PlayerInfo>& seats) {
    PlayerRoster roster;
    if (const auto* old = world_.resourceConst<PlayerRoster>()) roster = *old;
    for (size_t i = seats.size(); i < roster.bySlot.size(); ++i) world_.destroy(roster.bySlot[i]);
    roster.bySlot.resize(std::min(roster.bySlot.size(), seats.size()));
    for (size_t i = 0; i < seats.size(); ++i) {
        if (i < roster.bySlot.size() && world_.alive(roster.bySlot[i])) {
            if (auto* info = world_.tryGet<PlayerInfo>(roster.bySlot[i])) { *info = seats[i]; continue; }
            world_.add<PlayerInfo>(roster.bySlot[i], seats[i]);
            continue;
        }
        const Entity e = world_.create();
        world_.add<PlayerInfo>(e, seats[i]);
        if (i < roster.bySlot.size()) roster.bySlot[i] = e; else roster.bySlot.push_back(e);
    }
    world_.setResource<PlayerRoster>(std::move(roster));
}

bool Simulation::restorePlayerSeatsAfterLoad(const std::vector<PlayerInfo>& seats) {
    const auto* r = world_.resourceConst<PlayerRoster>();
    if (!r || r->bySlot.size() != seats.size()) return false;
    for (size_t i = 0; i < seats.size(); ++i) {
        auto* info = world_.alive(r->bySlot[i]) ? world_.tryGet<PlayerInfo>(r->bySlot[i]) : nullptr;
        if (!info) return false;
        *info = seats[i];
    }
    return true;
}

Entity Simulation::playerEntity(uint8_t slot) const {
    const auto* r = world_.resourceConst<PlayerRoster>();
    return r && slot >= 1 && slot <= r->bySlot.size() ? r->bySlot[slot - 1] : kNullEntity;
}

PlayerInfo* Simulation::player(uint8_t slot) {
    const Entity e = playerEntity(slot);
    return e.valid() ? world_.tryGet<PlayerInfo>(e) : nullptr;
}

bool Simulation::allied(uint8_t a, uint8_t b) {
    if (a == b) return true;
    auto* pa = player(a); auto* pb = player(b);
    return pa && pb && pa->team == pb->team;
}

bool Simulation::traceField(Entity entity,const std::string& component,const std::string& name) {
    if(!setupComplete_||hasCommandSink()||!world_.alive(entity))return false;
    const auto* field=liveEditField(component,name);
    if(!field||!field->read)return false;
    std::shared_ptr<ExecutionTrace> trace(new ExecutionTrace(*this,entity,*field));
    if(!trace->recording())return false;
    executionTrace_=std::move(trace);
    return true;
}
void Simulation::stopTracing() { if(executionTrace_)executionTrace_->stop(); }
void Simulation::beginDelivery(std::size_t index) {
    if(executionTrace_)executionTrace_->delivery(*this,index);
}
void Simulation::endDelivery() {
    if(executionTrace_)executionTrace_->end(*this);
}

uint32_t Simulation::submit(Command cmd) {
    if (routesPlayerInput(role())) {
        if (!sink_ || !cmd.player || cmd.type == kSetSeatController || cmd.type == kLiveEditCommand) return 0;
        return sink_(std::move(cmd));
    }
    if (!ownsWorld(role())) return 0;
    if (sink_) return sink_(std::move(cmd));
    if (cmd.tick <= tick_) cmd.tick = tick_ + cfg_.inputDelayTicks;
    if (cmd.seq == 0) cmd.seq = ++seqByPlayer_[cmd.player];
    const uint32_t t = cmd.tick;
    auto& bucket=pending_[t];
    if(executionTrace_)executionTrace_->submitted(cmd,bucket);
    bucket.push_back(std::move(cmd));
    return t;
}

bool Simulation::injectSessionFrame(Command cmd) {
    if (role() != WorldRole::LockstepPeer || !sink_) return false;
    pending_[cmd.tick].push_back(std::move(cmd));
    return true;
}

void Simulation::inject(Command cmd) {
    if (!hasLocalAuthority() && role() != WorldRole::Replay) return;
    const uint32_t t = cmd.tick;
    auto& bucket=pending_[t];
    if(executionTrace_)executionTrace_->submitted(cmd,bucket);
    bucket.push_back(std::move(cmd));
}

void Simulation::present(std::vector<SimEvent> events) {
    events_ = std::move(events);
    for (auto& sys : systems_)
        if (sys.name.size() >= 8 && sys.name.compare(sys.name.size() - 8, 8, ".collect") == 0) sys.fn(*this);
}

Simulation::AccessDiscoveryLog::AccessDiscoveryLog() {
    if (const char* f = std::getenv("AIVERSE_ECS_ACCESS_DISCOVERY"); f && *f) { on = true; file = f; }   // tools/ecs/declare_access.py
}

void Simulation::AccessDiscoveryLog::flush() {
    if (file.empty() || systems.empty()) return;
    auto typeName = [&](AccessId id) {
        const auto it = names.find(id);
        std::string n = it == names.end() || !it->second ? "#" + std::to_string(id) : it->second;
#if defined(__GNUG__)
        int status = 0;
        if (char* dm = abi::__cxa_demangle(n.c_str(), nullptr, nullptr, &status)) {
            if (status == 0) n = dm;
            std::free(dm);
        }
#endif
        return n;
    };
    auto list = [&](const std::vector<AccessId>& ids) {
        std::vector<std::string> v;
        for (AccessId id : ids) v.push_back(typeName(id));
        std::sort(v.begin(), v.end());
        std::string out = "[";
        for (size_t i = 0; i < v.size(); ++i) out += (i ? ",\"" : "\"") + v[i] + "\"";
        return out + "]";
    };
    std::string text;
    for (const auto& [name, d] : systems)
        text += "{\"system\":\"" + name + "\",\"declared\":" + (d.declared ? "true" : "false") +
                ",\"runs\":" + std::to_string(d.runs) + ",\"structural\":" + (d.structural ? "true" : "false") +
                ",\"reads\":" + list(d.reads) + ",\"writes\":" + list(d.writes) +
                ",\"resourceReads\":" + list(d.resourceReads) + ",\"resourceWrites\":" + list(d.resourceWrites) + "}\n";
    if (std::FILE* f = std::fopen(file.c_str(), "ab")) { std::fwrite(text.data(), 1, text.size(), f); std::fclose(f); }
    file.clear();
}

void Simulation::step() { (void)stepWithInput({}); }

void Simulation::runSystem(System& s) {
    // Includes access auditing when enabled. The existing per-step profiler
    // remains independent and, unlike this scope, also measures world.flush().
    pulse::SourceScopes::System observation(s.name);
    const bool audit = accessAuditOn_ && s.declared;
    if (!audit && !accessDiscovery_.on) { s.fn(*this); return; }
    accessAuditScratch_.clear();
    world_.setAccessAudit(&accessAuditScratch_);
    try { s.fn(*this); } catch (...) { world_.setAccessAudit(nullptr); throw; }
    world_.setAccessAudit(nullptr);
    if (accessDiscovery_.on) {
        DiscoveredAccess& d = accessDiscovery_.systems[s.name];
        auto merge = [](std::vector<AccessId>& into, const std::vector<uint32_t>& ids) {
            for (uint32_t id : ids) if (!SystemAccess::contains(into, id)) into.push_back(id);
        };
        merge(d.writes, accessAuditScratch_.components);
        merge(d.reads, accessAuditScratch_.reads);
        merge(d.resourceWrites, accessAuditScratch_.resources);
        merge(d.resourceReads, accessAuditScratch_.resourceReads);
        d.structural = d.structural || accessAuditScratch_.structural;
        d.declared = s.declared;
        ++d.runs;
        for (const auto& [id, name] : accessAuditScratch_.names) accessDiscovery_.names.try_emplace(id, name);
    }
    if (!audit) return;
    for (const auto& [id, name] : accessAuditScratch_.names) AccessTypeNames::note(id, name);   // readable violations
    std::vector<AccessId> seen;
    auto report = [&](AccessId id, bool resource) {
        const AccessId key = resource ? (id | 0x80000000u) : id;
        if (std::find(seen.begin(), seen.end(), key) != seen.end()) return;
        seen.push_back(key);
        if (accessViolations_.size() < 4096) accessViolations_.push_back({s.name, id, resource, tick_});
    };
    for (AccessId id : accessAuditScratch_.components)
        if (!s.access.mayWrite(id)) report(id, false);
    for (AccessId id : accessAuditScratch_.resources)
        // resource<T>() cannot tell a read from a write: a declared read or write covers it.
        if (!s.access.mayWriteResource(id) && !SystemAccess::contains(s.access.resourceReads, id)) report(id, true);
}

std::vector<std::vector<size_t>> Simulation::dependencyWaves() const {
    std::vector<std::vector<size_t>> waves;
    for (size_t i = 0; i < systems_.size(); ++i) {
        const auto& s = systems_[i];
        bool joins = s.declared && !waves.empty();
        if (joins) {
            for (size_t j : waves.back()) {
                const auto& o = systems_[j];
                if (!o.declared || accessConflicts(o.access, s.access)) { joins = false; break; }
            }
        }
        if (joins) waves.back().push_back(i);
        else waves.push_back({i});
    }
    return waves;
}

bool Simulation::stepWithInput(const std::function<void()>& prepareInput) {
    if(!readyToStep())return false;
    using Clock = std::chrono::steady_clock;
    const auto start = stepMilliseconds ? Clock::now() : Clock::time_point{};
    if(prepareInput)prepareInput();
    const bool captureStep=profileWindowActive();
    const int64_t stepStart=captureStep?profClock_():0;
    events_.clear();
    if(executionTrace_)executionTrace_->beginTick(*this);

    auto it = pending_.find(tick_);
    if (it != pending_.end()) {
        auto cmds = std::move(it->second);
        pending_.erase(it);
        // Network arrival order differs per client: impose a canonical order.
        std::sort(cmds.begin(), cmds.end(), [](const Command& a, const Command& b) {
            return a.player != b.player ? a.player < b.player : a.seq < b.seq;
        });
        liveDataAssembly_.reset();
        // Stage 50: live commands this client already applied at this tick's boundary (its own MARKUP edit, or one
        // relayed by the server) come again in the confirmed input of the tick: run them once.
        std::vector<Command> boundary=boundaryLiveCommands();
        size_t boundaryAt=0;
        // ECS-only E4.2b: the command phase runs as the system "commands" with the access the game module declared
        // (setCommandAccess), audited and measured like every tick system.
        commandSystem_.fn = [&](Simulation&) {
            for (auto& c : cmds) {
                if(c.type==kLiveEditCommand&&!c.player&&boundaryAt<boundary.size()&&sameLiveCommand(c,boundary[boundaryAt])){
                    ++boundaryAt;
                    continue;   // ran at the boundary and is recorded already
                }
                if(executionTrace_)executionTrace_->begin(*this,{},&c);
                const auto shared=sharedCommands_.find(c.type);
                if(isLiveDataCommand(c))runLiveDataChunk(c);   // Stage 33: chunks of one reload, applied at the last
                else if(c.type==kLiveEditCommand){
                    // Replay of a LivePatch object edit: same writer, same tick; never forwarded to the module,
                    // never from a player, and in a networked session only when the session agrees on live edits
                    // (Stage 50); its events are dropped as in the live path.
                    if(!c.player&&agreedLiveEdits()){const auto n=events_.size();(void)runLiveEdit(c,nullptr);events_.resize(n);world_.flush();}
                }
                else if(shared!=sharedCommands_.end())shared->second(*this,c);
                else module_.applyCommand(*this, c);
                if(!isLiveDataCommand(c))liveDataAssembly_.reset();   // a reload's chunks are consecutive
                if(executionTrace_)executionTrace_->end(*this);
                if (cfg_.recordCommands) executed_.push_back(std::move(c));
            }
        };
        runSystem(commandSystem_);
        commandSystem_.fn = nullptr;
        liveDataAssembly_.reset();
        world_.flush();
    }

    if (profClock_) {
        profNs_.resize(systems_.size(), 0);
        for (size_t i = 0; i < systems_.size(); ++i) {
            const int64_t t0 = profClock_();
            if(executionTrace_)executionTrace_->begin(*this,systems_[i].name);
            runSystem(systems_[i]);
            world_.flush();
            if(executionTrace_)executionTrace_->end(*this);
            profNs_[i] += profClock_() - t0;
        }
    } else {
        for (auto& s : systems_) {
            if(executionTrace_)executionTrace_->begin(*this,s.name);
            runSystem(s);
            world_.flush();
            if(executionTrace_)executionTrace_->end(*this);
        }
    }
    ++tick_;
    if (stepMilliseconds) *stepMilliseconds += std::chrono::duration<double, std::milli>(Clock::now() - start).count();
    if(captureStep&&profileWindowActive()){
        profileSteps_.push_back(profClock_()-stepStart);
        if(profileSteps_.size()>=profileTarget_)endProfileWindow();
    }
    return true;
}

int Simulation::advance(double realSeconds, int maxTicks,bool stopOnDiagnosticPause) {
    const double tickLen = 1.0 / tickRate_;
    accumulator_ += realSeconds * module_.speedScale(*this);   // match modes speed (1 for every other game)
    int n = 0;
    if(stopOnDiagnosticPause&&diagnosticPauseRequested_){accumulator_=0;return 0;}
    while (accumulator_ >= tickLen && n < maxTicks) {
        const auto before=tick_;step();
        if(tick_==before){accumulator_=tickLen;break;}
        accumulator_ -= tickLen;++n;
        if(stopOnDiagnosticPause&&diagnosticPauseRequested_){accumulator_=0;break;}
    }
    if (n == maxTicks && accumulator_ > tickLen) accumulator_ = tickLen; // spiral-of-death guard
    return n;
}

void Simulation::saveState(SimSnapshot& out) {
    module_.prepareSnapshot(*this);
    out.world = world_;
    out.rng = rng_;
    out.tick = tick_;
    out.pending = pending_;
    out.executedCount = executed_.size();
    out.players.clear();   // the player entities travel with the World
    out.seqByPlayer = seqByPlayer_;
    out.liveData.clear();
    for (const auto& [target, slot] : liveData_) out.liveData.emplace(target, slot.current);
}

void Simulation::loadState(const SimSnapshot& in) {
    ++stateRestoreSerial_;diagnosticPauseRequested_=false;executionTrace_.reset();
    world_ = in.world;
    rng_ = in.rng;
    tick_ = in.tick;
    pending_ = in.pending;
    if (executed_.size() > in.executedCount) executed_.resize(in.executedCount);
    if (!in.players.empty()) setPlayerSeats(in.players);
    seqByPlayer_ = in.seqByPlayer;
    events_.clear();
    accumulator_ = 0.0;
    liveDataAssembly_.reset();
    // Live data owners return to the snapshot's state (the base for targets reloaded after it). The World already
    // matches, so the owners only reinstall their non-World data.
    for (auto& [target, slot] : liveData_) {
        const auto it = in.liveData.find(target);
        (void)installLiveDataState(target, it != in.liveData.end() ? it->second : slot.base);
    }
    for(auto& hook:stateRestoredHooks_)hook(*this);
}

// ---------------------------------------------------------------- save states
namespace {
// Version 5 adds projectile programs/weapon identity; version 4 remains readable.
// Version 7: skill objects (Area goal / arrived / deaths, Pulled pool); 4..6 remain readable.
// Version 8: effect budgets, transfers (Transfer pool), status groups, loadout slots.
// Version 9: the unit module's frozen match outcome (a load after the match end restored no result: bots stopped).
constexpr uint32_t kSaveVersion = 21; // v11: seat controllers; v12: edited terrain; v13: projectile origin and optional terrain; v14: async unit path requests;
                                      // v15: numeric mode byte after the tick rate, written by float-mode builds only (deterministic builds keep <= 14).
                                      // v16: fog memory (GameState::fogMemory, Order::remembered), written only while a match uses it.
                                      // v17: pipelined avoidance plan (Mobile::plan), only with rules movement.avoidanceTiming "pipelined".
                                      // v18: gameplay data pools (SpeedModifier, SendGate, DamageTaken, DefeatGuard, GarrisonGrowthMod,
                                      //      UpgradeModifier; ECS-only E4.2), only while game code uses them.
                                      // v19: native command cooldowns without a user Lua stream.
                                      // v20: painted regions and trigger zones (ECS-only E5), only on maps using them.
                                      // v21: scripted wave entities and progress on maps with authored waves.
void hashControllers(Hasher& h, const std::vector<PlayerInfo>& players) {
    for (const auto& p : players) if (p.controller != defaultController(p.slot)) {
        h.u32(0x53454154); h.u32(p.slot); h.u32(uint32_t(p.controller));
    }
}
} // namespace
void io(Archive& a, Command& c) { a(c.tick, c.player, c.flags, c.type, c.seq, c.units, c.target, c.point, c.param, c.args); }   // found by ADL
void io(Archive& a, PlayerInfo& p) {
    a(p.slot, p.name, p.team, p.alive);
    if (a.formatVersion >= 11 && !a.legacyPlanetV11) {
        uint8_t kind = uint8_t(p.controller);
        a(kind);
        if (kind > uint8_t(SeatController::Computer)) a.fail();
        else p.controller = SeatController(kind);
    } else if (!a.writing()) p.controller = defaultController(p.slot);
}

std::string Simulation::serialize() {
    std::string out;
    Archive a(&out);
    std::vector<PlayerInfo> seats = players().toVector();
    const bool nondefaultSeats = std::any_of(seats.begin(), seats.end(), [](const auto& p) {
        return p.controller != defaultController(p.slot);
    });
    uint32_t magic = kSimulationSaveMagic, version = nondefaultSeats ? 11u : (persistentEcs_.empty() ? 9 : 10), rate = tickRate_;
    version = std::max(version,module_.minimumSaveVersion(*this));
    if (!kDeterministicSimulation) version = std::max(version, 15u);  // float saves record their numeric mode
    if(version>kSaveVersion)return {};
    a.formatVersion=version;
    uint64_t seed = cfg_.seed, st = rng_.state(), inc = rng_.increment();
    a(magic, version, seed, rate);
    if (version >= 15) { uint8_t mode = uint8_t(kNumericMode); a(mode); }
    a(tick_, st, inc, seats, pending_, executed_, seqByPlayer_);
    World::EntityState es = world_.entityState();
    a(es.gens, es.alive, es.free, es.pendingDestroy);
    if (!module_.serializeState(*this, a)) return {};
    if(version>=10 && !persistentEcs_.serialize(a,world_))return {};
    uint64_t cs = checksum();
    a(cs);
    return out;
}

bool Simulation::deserialize(const std::string& bytes, std::string* err) {
    auto fail=[&](const std::string& why){if(err)*err=why;return false;};
    Archive a(bytes);
    uint32_t magic=0,version=0,rate=0;
    uint64_t seed=0;
    a(magic,version,seed,rate);
    if (a.ok() && magic == kLegacySimulationSaveMagic)
        return fail(kLegacySaveError);
    if (!a.ok() || magic != kSimulationSaveMagic) return fail("not a save state");
    if(version<4 || version>kSaveVersion)
        return fail("save state version "+std::to_string(version)+", reads 4.."+std::to_string(kSaveVersion));
    if(rate!=tickRate_)return fail("tick rate differs");
    if (version >= 15) {
        uint8_t mode = 0xFF; a(mode);
        if (!a.ok() || mode > uint8_t(NumericMode::Float)) return fail("not a save state");
        a.numericMode = NumericMode(mode);
    } else a.numericMode = NumericMode::Deterministic;
    // A deterministic build cannot read Real fields stored as IEEE doubles (Fixed fields look the same in both
    // modes); a float build converts a deterministic save exactly.
    if (kDeterministicSimulation && a.numericMode == NumericMode::Float)
        return fail("save state was made by a float-mode build; this build is deterministic (fixed point)");
    if (version == 11 || version == 20 || version == 21) {
        Archive legacy = a;
        if (deserializeArchive(a, version, err)) return true;
        // The first attempt has rolled back. Retry only a known divergent layout,
        // with the same schema, end-of-stream and original checksum checks.
        if (version == 11) legacy.legacyPlanetV11 = true;
        else if (a.nativeTimers == Archive::NativeTimers::Encountered)
            legacy.nativeTimers = Archive::NativeTimers::LegacyAbsent;
        else return false;
        if (deserializeArchive(legacy, version, nullptr)) {
            if (err) err->clear();
            return true;
        }
        return false;
    }
    return deserializeArchive(a, version, err);
}

bool Simulation::deserializeArchive(Archive& a, uint32_t version, std::string* err) {
    auto fail=[&](const std::string& why){if(err)*err=why;return false;};
    uint32_t tick=0;
    uint64_t st=0,inc=0;
    a.formatVersion=version;
    if(version<10 && !persistentEcs_.empty())
        return fail("save predates native ECS v10 schema");
    std::vector<PlayerInfo> players;
    std::map<uint32_t,std::vector<Command>> pending;
    std::vector<Command> executed;
    std::map<uint8_t,uint32_t> seq;
    a(tick,st,inc,players,pending,executed,seq);
    World::EntityState es;
    a(es.gens,es.alive,es.free,es.pendingDestroy);
    if(!a.ok())return fail("truncated save state");
    if(!World::validEntityState(es))
        return fail("invalid entity allocator state");
    if(players.size()!=this->players().size())
        return fail("player count differs (load into simulation set up from same map)");

    // Disk load is infrequent; prioritize strong failure recovery over a
    // minimal allocation count. A bad payload must never leave a partially
    // updated World, RNG, pending commands or replay history.
    const World oldWorld=world_;
    const Random oldRng=rng_;
    const uint32_t oldTick=tick_;
    const auto oldPending=pending_;
    const auto oldExecuted=executed_;
    const auto oldSeq=seqByPlayer_;
    const auto oldEvents=events_;
    const double oldAccumulator=accumulator_;
    std::map<std::string,std::shared_ptr<const std::string>> oldLiveData;
    for(const auto& [target,slot]:liveData_)oldLiveData.emplace(target,slot.current);
    auto restore=[&](const std::string& why){
        for(auto& [target,state]:oldLiveData)(void)installLiveDataState(target,state);
        world_=oldWorld;
        rng_=oldRng;
        tick_=oldTick;
        pending_=oldPending;
        executed_=oldExecuted;
        seqByPlayer_=oldSeq;
        events_=oldEvents;
        accumulator_=oldAccumulator;
        ++stateRestoreSerial_;diagnosticPauseRequested_=false;executionTrace_.reset();
        for(auto& hook:stateRestoredHooks_)hook(*this);
        return fail(why);
    };

    try {
        tick_=tick;
        rng_.restore(st,inc);
        pending_=std::move(pending);
        executed_=std::move(executed);
        seqByPlayer_=std::move(seq);
        world_.restoreEntityState(std::move(es));
        // The save's allocator state was made with the same player entities (set up from the same map); the
        // archived seats are written back into them.
        if(!restorePlayerSeatsAfterLoad(players))return restore("player entities differ from the save state");
        events_.clear();
        accumulator_=0.0;
        if(!module_.serializeState(*this,a) || !a.ok())
            return restore("corrupt module state");
        if(!reinstallLiveDataFromLog())
            return restore("live data reload in the save state does not apply to this game");
        PersistentEcsRegistry::LoadedHash sourceHash;
        if (a.legacyPlanetV11 && module_.minimumSaveVersion(*this) != 12)
            return restore("missing legacy planetary terrain payload");
        if(version>=10 && !persistentEcs_.serialize(a,world_,err,&sourceHash))
            return restore(err && !err->empty()?*err:"invalid native ECS schema");
        uint64_t savedChecksum=0; a(savedChecksum);
        if(!a.ok() || a.remaining()!=0)
            return restore("truncated save state or trailing bytes");
        Hasher original = checksumHeader();
        module_.hashArchivedState(*this, original, a.moduleHashVersion);
        if (sourceHash.migrated) sourceHash.hash(original);
        else persistentEcs_.hash(world_, original);
        // A save converted from the other numeric mode hashes differently by construction (Q47.16 vs IEEE bits),
        // so its stored checksum only proves integrity of a same-mode load.
        if (a.numericMode == kNumericMode && original.value() != savedChecksum)
            return restore(sourceHash.migrated ? "original checksum mismatch during native ECS migration"
                                               : "state checksum mismatch after loading (different rules or map?)");
        ++stateRestoreSerial_;diagnosticPauseRequested_=false;executionTrace_.reset();
        for(auto& hook:stateRestoredHooks_)hook(*this);
    } catch(const std::exception& e) {
        return restore(std::string("failed to deserialize state: ")+e.what());
    }
    return true;
}

Hasher Simulation::checksumHeader(bool liveDataMarks) const {
    Hasher h;
    hashHeader(h, liveDataMarks);
    return h;
}

void Simulation::hashHeader(Hasher& h, bool liveDataMarks) const {
    h.section("sim.tick");
    h.u32(tick_);
    h.section("sim.rng");
    h.u64(rng_.state());
    h.section("sim.players");
    const std::vector<PlayerInfo> seats = players().toVector();
    for (auto& p : seats) { h.u32(p.slot); h.u32(p.team); h.u32(p.alive ? 1 : 0); }
    h.section("sim.controllers");
    hashControllers(h, seats);
    // Reloaded live data (Stage 33) that differs from the setup state; nothing for games that never reloaded.
    h.section("sim.liveData");
    if (liveDataMarks) for (const auto& [target, slot] : liveData_)
        if (slot.current != slot.base) { h.u32(0x4c444154); h.str(target); h.u64(slot.hash); }
}

// Save-state load: the World and module state already match the end of the log; the owners' non-World data is
// rebuilt by folding every recorded reload from the base state, then installed without migration.
bool Simulation::reinstallLiveDataFromLog() {
    liveDataAssembly_.reset();
    std::map<std::string, std::string> states;
    LiveDataAssembler assembly;
    for (const auto& c : executed_) {
        if (!isLiveDataCommand(c)) { assembly.reset(); continue; }
        auto done = assembly.feed(c);
        if (!done) continue;
        const auto* o = liveDataOwner(done->target);
        if (!o) return false;
        auto it = states.find(done->target);
        if (it == states.end()) {
            const auto slot = liveData_.find(done->target);
            it = states.emplace(done->target, slot != liveData_.end() ? *slot->second.base : o->save(*this)).first;
        }
        std::string next;
        if (!o->fold(*this, it->second, done->payload, next, nullptr)) return false;
        it->second = std::move(next);
    }
    for (auto& [target, slot] : liveData_)
        if (!states.count(target) && !installLiveDataState(target, slot.base)) return false;
    for (auto& [target, state] : states) {
        auto it = liveData_.find(target);
        if (it == liveData_.end()) {
            auto base = std::make_shared<const std::string>(liveDataOwner(target)->save(*this));
            it = liveData_.emplace(target, LiveDataSlot{base, base, liveDataHash(*base)}).first;
        }
        if (*it->second.current == state) continue;
        if (!installLiveDataState(target, state == *it->second.base ? it->second.base
                                                                    : std::make_shared<const std::string>(state)))
            return false;
    }
    return true;
}

uint64_t Simulation::checksum() {
    Hasher h = checksumHeader();
    module_.hashState(*this, h);
    persistentEcs_.hash(world_,h);
    return h.value();
}

HashSections Simulation::checksumSections(int detail, bool captureValues) {
    HashSections out;
    out.detail = detail;
    out.captureValues = captureValues;
    Hasher h(out);
    hashHeader(h, true);
    h.section("module");
    module_.hashState(*this, h);
    h.section("ecs.persistent");
    persistentEcs_.hash(world_, h);
    h.finishSections();
    return out;
}

uint64_t Simulation::stateChecksum() {
    Hasher h = checksumHeader(false);
    module_.hashState(*this, h);
    persistentEcs_.hash(world_,h);
    return h.value();
}

} // namespace aiverse
