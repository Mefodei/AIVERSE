// Fixed-timestep deterministic simulation.
//
//   Simulation = World (ECS) + RNG + tick counter + ordered systems + command buffer.
//   Gameplay lives in a GameModule (graph-war, free-move units, ...), the core knows nothing
//   about buildings or units.
//
// Presentation (renderer, audio, UI) never writes into the Simulation. It reads state,
// interpolates between ticks with alpha(), and consumes events().
#pragma once
#include "../core/Archive.h"
#include <cstdint>
#include <functional>
#include <iterator>
#include <type_traits>
#include <map>
#include <memory>
#include <string>
#include <stdexcept>
#include <vector>
#include "../core/ECS.h"
#include "../core/Fixed.h"
#include "../core/Hash.h"
#include "../core/Random.h"
#include "../data/Json.h"
#include "Command.h"
#include "Execution.h"
#include <optional>
#include "LiveData.h"
#include "LiveEdit.h"
#include "PersistentEcs.h"
#include "SystemAccess.h"
#include "SystemRegistration.h"

namespace aiverse {

namespace net { class RollbackSession; }
class Simulation;
class ExecutionTrace;

// Something that happened during a tick, for the presentation layer (sounds, VFX, UI).
struct MatchMessage {
    std::string text, style;
    float duration = 2.5f;
};

struct ChainJumpPresentation { Vec3 origin; int16_t payload = -1; };
struct MotionPathPresentation { Vec3 start; bool sourceAnchored = false; };
struct SimEvent {
    uint16_t type = 0;      // module-defined
    uint8_t player = 0;
    Entity a = kNullEntity, b = kNullEntity;
    int64_t value = 0;
    Vec3 pos{};
    uint16_t flags = 0;         // module-defined flags, do not overload value
    uint16_t resource = UINT16_MAX;
    uint16_t subjectType = UINT16_MAX, subjectOwner = UINT16_MAX;
    uint64_t subjectKey = UINT64_MAX; // stable source-side entity identity even after despawn/mirroring
    std::shared_ptr<const MatchMessage> message{};
    std::shared_ptr<const ChainJumpPresentation> chain{};
    // Engine presentation lifecycle, independent of module-defined numeric events.
    enum class Presentation : uint8_t { None, MotionFinished };
    Presentation presentation = Presentation::None;
    std::shared_ptr<const MotionPathPresentation> motion{};
    static SimEvent motionFinished(Entity subject, Vec3 endpoint, uint8_t owner = 0) {
        SimEvent event;
        event.presentation = Presentation::MotionFinished;
        event.a = subject; event.pos = endpoint; event.player = owner;
        return event;
    }
};

// A player seat. Since ECS-only E1 every seat is an entity in the Simulation's World with this component;
// PlayerRoster (a World resource) maps slot -> entity. Saves, snapshots and the checksum carry them with the World.
struct PlayerInfo {
    uint8_t slot = 0;       // 1..N
    std::string name;
    uint8_t team = 0;       // players on the same team are allies
    bool alive = true;
    SeatController controller = SeatController::Human;
};

// Derived index of the player entities, by slot (bySlot[slot - 1]). Written only by Simulation (setup, loads).
struct PlayerRoster {
    std::vector<Entity> bySlot;
};

// View of the player entities in slot order, so callers keep indexing and iterating players like a list.
// It reads PlayerInfo components from the World; writes through it are component writes.
template <class WorldT, class InfoT>
class BasicPlayerList {
public:
    class iterator {
    public:
        using iterator_category = std::forward_iterator_tag;
        using value_type = PlayerInfo;
        using difference_type = std::ptrdiff_t;
        using pointer = InfoT*;
        using reference = InfoT&;
        iterator() = default;
        iterator(const BasicPlayerList* list, size_t i) : list_(list), i_(i) {}
        reference operator*() const { return (*list_)[i_]; }
        pointer operator->() const { return &(*list_)[i_]; }
        iterator& operator++() { ++i_; return *this; }
        iterator operator++(int) { iterator t = *this; ++i_; return t; }
        bool operator==(const iterator& o) const { return i_ == o.i_; }
        bool operator!=(const iterator& o) const { return i_ != o.i_; }
    private:
        const BasicPlayerList* list_ = nullptr;
        size_t i_ = 0;
    };
    explicit BasicPlayerList(WorldT* w = nullptr) : world_(w) {}
    // A view, not a copy: keep std::vector<PlayerInfo> (toVector()) when the seats must outlive this tick.
    BasicPlayerList(const BasicPlayerList&) = delete;
    BasicPlayerList& operator=(const BasicPlayerList&) = delete;
    void bind(WorldT* w) { world_ = w; }
    size_t size() const { const auto* r = roster(); return r ? r->bySlot.size() : 0; }
    bool empty() const { return size() == 0; }
    InfoT& operator[](size_t i) const {
        const Entity e = roster()->bySlot[i];
        if constexpr (std::is_const_v<InfoT>) return *world_->template tryGetConst<PlayerInfo>(e);
        else return world_->template get<PlayerInfo>(e);
    }
    InfoT& at(size_t i) const {
        if (i >= size()) throw std::out_of_range("player index");
        return (*this)[i];
    }
    InfoT& front() const { return (*this)[0]; }
    InfoT& back() const { return (*this)[size() - 1]; }
    Entity entity(size_t i) const { return i < size() ? roster()->bySlot[i] : kNullEntity; }
    iterator begin() const { return iterator(this, 0); }
    iterator end() const { return iterator(this, size()); }
    std::vector<PlayerInfo> toVector() const { return std::vector<PlayerInfo>(begin(), end()); }
    operator std::vector<PlayerInfo>() const { return toVector(); }
private:
    const PlayerRoster* roster() const { return world_ ? world_->template resourceConst<PlayerRoster>() : nullptr; }
    WorldT* world_ = nullptr;
};
using PlayerList = BasicPlayerList<World, PlayerInfo>;
using ConstPlayerList = BasicPlayerList<const World, const PlayerInfo>;

// Everything that changes while the simulation runs (rollback netcode saves one per tick).
// GameModule implementations keep all mutable state in the World; module members are read-only
// after setup(), so they are not part of the snapshot.
struct SimSnapshot {
    World world;
    Random rng;
    uint32_t tick = 0;
    std::map<uint32_t, std::vector<Command>> pending;
    size_t executedCount = 0;
    // Optional override of the player seats on load (staged worlds rebuilt from region data). Empty: the
    // player entities in `world` are used as they are. saveState leaves it empty.
    std::vector<PlayerInfo> players;
    std::map<uint8_t, uint32_t> seqByPlayer;
    // LivePatch live data (LiveData.h): the state blob of every reloaded target at the snapshot (shared, cheap).
    std::map<std::string, std::shared_ptr<const std::string>> liveData;
};

struct SimConfig {
    uint64_t seed = 1;
    uint32_t tickRate = 20;        // ticks per second
    uint32_t inputDelayTicks = 2;  // commands issued at tick T execute at T + delay (lockstep latency hiding)
    bool recordCommands = true;  // dedicated realtime servers may use an external bounded replay sink
    // Host-only admission: never true on a Fixed lockstep peer. Setting it
    // does not install any physics or make Box3D cross-platform deterministic.
    bool singleAuthorityPhysics = false;
    // Legacy hosts without a role start offline and may narrow once on network attach.
    std::optional<WorldRole> role = std::nullopt;
};

class Simulation {
public:
    using SystemFn = std::function<void(Simulation&)>;

    Simulation(SimConfig cfg, GameModule module);

    WorldRole role() const noexcept { return cfg_.role.value_or(WorldRole::Offline); }
    bool hasLocalAuthority() const noexcept { return ownsWorld(role()) && !sink_; }
    bool canUseSingleAuthorityPhysics() const noexcept {
        return cfg_.singleAuthorityPhysics && hasLocalAuthority();
    }
    // Only session adapters use this compatibility path. An explicit role
    // is immutable. A disconnected peer remains a peer.
    bool canAttachSession(WorldRole target) const noexcept {
        return routesPlayerInput(target) && !sink_ && !cfg_.singleAuthorityPhysics &&
               (cfg_.role ? role() == target : pending_.empty());
    }
    void bindSession(WorldRole target, std::function<uint32_t(Command&&)> sink);
    void setup(const Json& rules, const Json& map);
    // Long-lived storage selection is independent of rollback registration.
    auto persistentSchemas()const{return persistentEcs_.schemas();}
    bool capturePersistentSchema(const std::string& id,PersistentEcsRegistry::LoadedHash::Chunk& out)const {
        return persistentEcs_.captureSchema(world_,id,out);
    }
    // Offline staged World only; live simulation restoration must use the
    // host's normal restore barrier and invalidate derived state.
    bool restorePersistentSchemas(World& staged,const std::vector<PersistentEcsRegistry::LoadedHash::Chunk>& chunks)const {
        if(&staged==&world_)return false;
        return persistentEcs_.restoreSchemas(staged,chunks);
    }
    template<class T> void registerPersistentComponent(std::string id,uint32_t version=1) {
        persistentEcs_.registerComponent<T>(world_,std::move(id),version);
    }
    template<class T> void registerPersistentResource(std::string id,uint32_t version=1) {
        persistentEcs_.registerResource<T>(std::move(id),version);
    }
    template<class T,class Fn> void registerPersistentComponentMigration(
            const std::string& id,uint32_t oldVersion,Fn&& reader) {
        persistentEcs_.registerComponentMigration<T>(id,oldVersion,std::forward<Fn>(reader));
    }
    template<class T,class Fn> void registerPersistentResourceMigration(
            const std::string& id,uint32_t oldVersion,Fn&& reader) {
        persistentEcs_.registerResourceMigration<T>(id,oldVersion,std::forward<Fn>(reader));
    }
    // Optional cross-schema check of a decoded save before it is committed.
    void addPersistentLoadValidator(std::string name,
                                    PersistentEcsRegistry::LoadValidator validator) {
        persistentEcs_.addLoadValidator(std::move(name),std::move(validator));
    }
    const PersistentEcsRegistry& persistentEcs()const{return persistentEcs_;}

    // Queue a command. If cmd.tick == 0 it is scheduled for currentTick + inputDelay.
    // Returns the tick it was scheduled for.
    uint32_t submit(Command cmd);

    // Network play: when a sink is set, submit() hands the command to it (stamped with the
    // player's next seq) instead of queuing it; the sink returns the tick it will execute on.
    // RollbackSession feeds confirmed/predicted frames through injectSessionFrame().
    using CommandSink = std::function<uint32_t(Command&&)>;
    void setCommandSink(CommandSink sink) {
        if(sink)executionTrace_.reset();
        sink_ = std::move(sink);
        if (!sink_) networkLiveEdits_ = liveEditHold_ = false;
    }
    bool hasCommandSink() const { return bool(sink_); }
    // Lockstep LivePatch (docs/livepatch.md Stage 50): the session lets live edits through its command sink while the
    // whole match is paused for MARKUP at one stop tick; the server relays them so every client applies them there.
    // setNetworkLiveEdits: the session runs agreed live commands (relayed or in the confirmed input).
    // setLiveEditHold: this client holds the match pause at the stop tick and may author live edits now.
    void setNetworkLiveEdits(bool on) { networkLiveEdits_ = on; }
    bool networkLiveEdits() const { return networkLiveEdits_; }
    void setLiveEditHold(bool on) { liveEditHold_ = on; }
    // Live edits may be authored here: no network sink, or this client holds the agreed match pause.
    bool liveEditsAllowed() const { return hasLocalAuthority() ||
        (role() == WorldRole::LockstepPeer && sink_ && networkLiveEdits_ && liveEditHold_); }
    // Agreed live commands run here: no network sink, or a session that agrees on them.
    bool agreedLiveEdits() const { return hasLocalAuthority() || role() == WorldRole::Replay ||
        (role() == WorldRole::LockstepPeer && sink_ && networkLiveEdits_); }
    // Another client's live edits of this tick, relayed by the server: player-0 live commands (kLiveEditCommand,
    // edits and live data chunks) applied NOW at the tick boundary exactly as the step would run them at the start of
    // the tick, and recorded. When the tick is stepped later, the same commands in the confirmed input are not run
    // again. Refused (nothing applied) unless agreedLiveEdits(), at an empty boundary, for non-live commands.
    LiveEditResult applyAgreedLiveCommands(const std::vector<Command>& cmds);
    // Player-0 live commands recorded at the current tick (applied at this boundary, not yet stepped).
    std::vector<Command> boundaryLiveCommands() const;
    // Trusted host inputs only (tick and seq kept). Lockstep uses its
    // dedicated confirmed/predicted frame path. Mirrors never enqueue.
    void inject(Command cmd);

    // Advance exactly one fixed tick.
    void step();
    // Atomically check readiness before network/replay input is injected.
    // Callback runs exactly once only when the fixed tick can execute.
    bool stepWithInput(const std::function<void()>& prepareInput);
    // Shared, opt-in engine extensions register during GameModule::setup.
    // The chosen command ID must be reserved by the project's command catalog.
    using SharedCommandHandler=std::function<void(Simulation&,const Command&)>;
    using StepGate=std::function<bool(Simulation&)>;
    bool registerSharedCommandHandler(uint16_t type,SharedCommandHandler handler);
    bool addSetupCompletedHook(SystemFn fn);
    // LivePatch object edits (LiveEdit.h). Component owners register typed field writers, spawn and removal
    // during GameModule::setup; (component, field) pairs are unique, first owner wins.
    bool registerLiveEditField(LiveEditField field);
    bool registerLiveEditSpawn(LiveEditSpawn spawn);
    bool registerLiveEditRemove(LiveEditRemove remove);
    const std::vector<LiveEditField>& liveEditFields() const { return liveEditFields_; }
    const LiveEditField* liveEditField(const std::string& component, const std::string& field) const;
    bool liveEditCanSpawn() const { return bool(liveEditSpawn_); }
    bool liveEditCanRemove() const { return bool(liveEditRemove_); }
    // Applies one edit NOW, between ticks (the host guarantees a paused, quiescent boundary outside step()),
    // and records it as an executed player-0 command at the current tick, ordered before any later command
    // of that tick, so replay re-executes it identically at the start of the same tick. Refused (state
    // unchanged) before setup, with a network command sink, when a player-0 command is already pending for
    // the current tick, for malformed edits, unregistered fields, stale entities or a refusing owner.
    LiveEditResult applyLiveEdit(const LiveEdit& edit, Entity* spawned = nullptr);
    // Reason of the last refused persistent component edit (Stage 41), for MARKUP/agent messages.
    const std::string& liveEditWhy() const { return liveEditWhy_; }
    // LivePatch live data reload (LiveData.h, docs/livepatch.md Stage 33). Owners register during setup; a reload
    // folds the payload into the owner's state, installs it NOW (same boundary rules as applyLiveEdit, plus
    // recordCommands, since the command log is what save states and replays re-apply) and records the payload
    // as player-0 chunk commands at the current tick.
    bool registerLiveData(LiveDataOwner owner);
    const std::vector<LiveDataOwner>& liveDataOwners() const { return liveDataOwners_; }
    const LiveDataOwner* liveDataOwner(std::string_view target) const;
    // Pure validation against the current state; the owner's reason in *why.
    bool checkLiveData(std::string_view target, std::string_view payload, std::string* why = nullptr) const;
    LiveEditResult applyLiveData(std::string_view target, std::string_view payload, std::string* why = nullptr);
    // Current state blob of a target (the owner's save() when it was never reloaded).
    std::string liveDataState(std::string_view target) const;
    bool liveDataChanged(std::string_view target) const;
    // Recorded reloads that this process could not apply during replay (for example a code:<id> version that is not
    // loaded here): the replay diverges from that tick; replay tools report it.
    uint32_t liveDataReplayRefusals() const { return liveDataReplayRefusals_; }
    bool addStepGate(StepGate gate);
    bool readyToStep();
    bool setupComplete()const noexcept{return setupComplete_;}
    // Non-authoritative diagnostics channels: register on setup, open on the
    // simulation owner thread. Returned readers must use detached snapshots.
    using DiagnosticReader=std::function<Json(uint64_t)>;
    using DiagnosticFactory=std::function<DiagnosticReader()>;
    using ConfiguredDiagnosticFactory=std::function<DiagnosticReader(const Json&)>;
    bool registerDiagnosticSource(std::string name,DiagnosticFactory factory){
        if(!factory)return false;
        return registerConfiguredDiagnosticSource(std::move(name),[factory=std::move(factory)](const Json& config){
            if(!config.isNull())throw std::invalid_argument("Diagnostic source does not accept configuration");
            return factory();
        });
    }
    bool registerConfiguredDiagnosticSource(std::string name,ConfiguredDiagnosticFactory factory){
        return !setupComplete_&&!name.empty()&&factory&&diagnosticSources_.emplace(std::move(name),std::move(factory)).second;
    }
    DiagnosticReader openDiagnosticSource(const std::string& name,const Json& config={}){
        const auto it=diagnosticSources_.find(name);
        return it==diagnosticSources_.end()?DiagnosticReader{}:it->second(config);
    }
    // Owner-thread, non-authoritative pause request. Only an explicitly opted-in
    // local host observes it. Never a readiness/command gate or persisted state.
    void requestDiagnosticPause() noexcept {if(hasLocalAuthority())diagnosticPauseRequested_=true;}
    bool consumeDiagnosticPause() noexcept {
        const bool requested=diagnosticPauseRequested_;diagnosticPauseRequested_=false;return requested;
    }
    // Advance by real time; returns number of ticks executed. Use alpha() for render interpolation.
    int advance(double realSeconds, int maxTicks = 8,bool stopOnDiagnosticPause=false);
    double alpha() const { return accumulator_ * tickRate_; }

    uint64_t checksum();
    // LivePatch Stage 36: the same hash without the marks of reloaded live data (World, module state, players, RNG,
    // tick). Compares a data/Lua preview with a rebuilt C++ build from the same snapshot (the preview's reload is a
    // live data mark the rebuilt build never has).
    uint64_t stateChecksum();
    // Desync diagnosis (engine/net/lockstep): the same pass as checksum(), split into named sections (header parts,
    // module systems / pools, persistent ECS entries; detail 2 adds one section per entity where the module marks
    // them). Comparing two machines' lists names the parts of the state that diverged.
    // captureValues: also every hashed primitive per section, with component labels (time-travel debugger).
    HashSections checksumSections(int detail = 1, bool captureValues = false);

    // Rollback support. loadState() also drops executed commands recorded after the snapshot.
    void saveState(SimSnapshot& out);
    void loadState(const SimSnapshot& in);
    // Optional cache rebuild hooks for non-authoritative derived data
    // (e.g. parent hierarchy indices). Called after World restoration.
    void addStateRestoredHook(SystemFn fn) {stateRestoredHooks_.push_back(std::move(fn));}
    // Save states in bytes: identical on every platform, versioned, checked by the state checksum on load.
    // Load into a simulation set up from the same rules + map (and seed); false (state untouched on a bad header,
    // possibly partial otherwise) with a reason in err.
    std::string serialize();
    bool deserialize(const std::string& bytes, std::string* err = nullptr);

    // Undeclared system (ECS-only debt: tools/ecs/check_ecs.py counts these calls and the count only shrinks).
    // New systems declare their access with the SystemAccess overload below.
    void addSystem(std::string name, SystemFn fn) { invalidateProfileWindow(); systems_.push_back({std::move(name), std::move(fn), {}, false}); }
    void insertSystem(size_t at, std::string name, SystemFn fn) {
        invalidateProfileWindow();
        systems_.insert(systems_.begin() + std::ptrdiff_t(std::min(at, systems_.size())), System{std::move(name), std::move(fn), {}, false});
    }
    // Declared system: explicit component / resource reads and writes, structural and ordered effects, stage.
    void addSystem(SystemAccess access, SystemFn fn) {
        invalidateProfileWindow();
        std::string name = access.name;
        systems_.push_back({std::move(name), std::move(fn), std::move(access), true});
    }
    void insertSystem(size_t at, SystemAccess access, SystemFn fn) {
        invalidateProfileWindow();
        std::string name = access.name;
        systems_.insert(systems_.begin() + std::ptrdiff_t(std::min(at, systems_.size())),
                        System{std::move(name), std::move(fn), std::move(access), true});
    }
    bool systemDeclared(size_t i) const { return i < systems_.size() && systems_[i].declared; }
    // Empty access for an undeclared system.
    const SystemAccess& systemAccess(size_t i) const { static const SystemAccess none; return i < systems_.size() ? systems_[i].access : none; }
    size_t declaredSystemCount() const { size_t n = 0; for (const auto& s : systems_) n += s.declared ? 1 : 0; return n; }
    // Groups of neighbouring systems (registration order kept) whose declared access does not conflict, so they
    // could run in one wave. An undeclared system is a group of its own and a barrier. Diagnostics and tools only:
    // step() always runs systems one after another.
    std::vector<std::vector<size_t>> dependencyWaves() const;
    // A local, opt-in field watch. Use between ticks. Reports expire at restore,
    // a new match or network handoff. No callbacks are stored in the World.
    bool traceField(Entity entity,const std::string& component,const std::string& field);
    const ExecutionTrace* executionTrace() const { return executionTrace_.get(); }
    void stopTracing();
    void clearTrace() { executionTrace_.reset(); }
    // Wrap an actual consumer of events()[index] inside an executing system.
    // The consumer still runs exactly once, with or without a watch.
    template<class Fn> void deliverEvent(std::size_t index,Fn&& consumer) {
        if(!executionTrace_){consumer();return;}
        beginDelivery(index);
        try { consumer(); } catch(...) { executionTrace_.reset();throw; }
        endDelivery();
    }

    // Access audit (tests, Studio profiler, headless tools; never changes the simulation): while on, step() records
    // the mutable World access of each declared system and reports every component or resource it changed without
    // declaring it as written. Undeclared systems are not audited (they are counted as debt instead).
    void setAccessAudit(bool on) { accessAuditOn_ = on; }
    // Declared access of the command phase (ECS-only E4.2b): the game module's command handling runs as the system
    // "commands" before the tick systems; without a declaration it is undeclared (audited only by discovery).
    void setCommandAccess(SystemAccess access) {
        access.name = "commands";
        commandSystem_.access = std::move(access);
        commandSystem_.declared = true;
    }
    const SystemAccess* commandAccess() const { return commandSystem_.declared ? &commandSystem_.access : nullptr; }
    bool accessAudit() const { return accessAuditOn_; }
    const std::vector<SystemAccessViolation>& accessViolations() const { return accessViolations_; }
    void clearAccessViolations() { accessViolations_.clear(); }
    // Access discovery (tools; never changes the simulation): while on, step() records the World access of every
    // system, declared or not, by system name. AIVERSE_ECS_ACCESS_DISCOVERY=<file> turns it on for every Simulation
    // and appends one JSON line per system to <file> when the Simulation ends (tools/ecs/declare_access.py).
    void setAccessDiscovery(bool on) { accessDiscovery_.on = on; }
    bool accessDiscovery() const { return accessDiscovery_.on; }
    const std::map<std::string, DiscoveredAccess>& discoveredAccess() const { return accessDiscovery_.systems; }
    // Replaces every system's function by wrap(name, fn) (e.g. a gate that skips gameplay systems).
    template <class F> void wrapSystems(F&& wrap) { invalidateProfileWindow(); for (auto& s : systems_) s.fn = wrap(s.name, std::move(s.fn)); }
    // Profiling (tools only, never affects the simulation): with a clock set, step() adds each system's
    // wall time (clock units, e.g. ns) to systemTime(i).
    void setProfileClock(int64_t (*clock)()) { invalidateProfileWindow(); profClock_ = clock; profNs_.assign(systems_.size(), 0); }
    // Owner-thread tooling only. Bounded capture shares the existing timing clock;
    // never replace a running headless profiler. History counts completed steps,
    // not tick subtraction (rollback can change the simulation tick).
    static constexpr uint32_t kMaxProfileSteps=120;
    bool beginProfileWindow(int64_t (*clock)(),uint32_t steps) {
        if(profClock_||!clock||!steps||steps>kMaxProfileSteps)return false;
        profNs_.assign(systems_.size(),0);profileSteps_.clear();profileSteps_.reserve(steps);
        profileTarget_=steps;profClock_=clock;return true;
    }
    void endProfileWindow() { if(profileWindowActive())profClock_=nullptr; }
    bool profileWindowActive() const { return profileTarget_!=0&&profClock_!=nullptr; }
    uint32_t profileWindowTarget() const { return profileTarget_; }
    const std::vector<int64_t>& profileStepTimes() const { return profileSteps_; }
    size_t systemCount() const { return systems_.size(); }
    const std::string& systemName(size_t i) const { return systems_[i].name; }
    int64_t systemTime(size_t i) const { return i < profNs_.size() ? profNs_[i] : 0; }
    void emit(const SimEvent& e) { events_.push_back(e); }
    // A simulation that only shows another one (a network mirror, net::city::Mirror) is never stepped: this hands
    // one batch of events to the systems that only read them — those whose name ends in ".collect" (sound, effects,
    // view scripts) — as a step would. Nothing else runs.
    void present(std::vector<SimEvent> events);

    World& world() { return world_; }
    const World& world() const { return world_; }
    Random& rng() { return rng_; }
    const Random& rng() const { return rng_; }
    // Read-only restart metadata at a quiescent authoritative boundary.
    // Durable adapters must translate Entity handles in pending commands.
    const std::map<uint32_t,std::vector<Command>>& pendingCommands()const{return pending_;}
    const std::map<uint8_t,uint32_t>& commandSequences()const{return seqByPlayer_;}
    GameModule& module() { return module_; }
    const GameModule& module() const { return module_; }
    uint32_t tick() const { return tick_; }
    // Local presentation/cache discontinuity; excluded from snapshots and checksum.
    uint64_t stateRestoreSerial() const { return stateRestoreSerial_; }
    Real dt() const { return dt_; }
    uint32_t tickRate() const { return tickRate_; }
    const SimConfig& config() const { return cfg_; }
    // Component pools the Simulation owns and saves itself (PlayerInfo); module savers count them as known.
    static constexpr size_t kCorePools = 1;
    // Player seats are entities (PlayerInfo component, PlayerRoster resource); this is a view over them.
    const PlayerList& players() { players_.bind(&world_); return players_; }
    const ConstPlayerList& players() const { constPlayers_.bind(&world_); return constPlayers_; }
    Entity playerEntity(uint8_t slot) const;
    PlayerInfo* player(uint8_t slot);
    bool allied(uint8_t a, uint8_t b);
    const std::vector<SimEvent>& events() const { return events_; }       // events of the last tick
    const std::vector<Command>& executedCommands() const { return executed_; } // all commands so far
    int result() { return module_.result(*this); }

private:
    bool deserializeArchive(Archive& archive, uint32_t version, std::string* err);
    Hasher checksumHeader(bool liveDataMarks = true) const;
    void hashHeader(Hasher& h, bool liveDataMarks) const;
    struct System { std::string name; SystemFn fn; SystemAccess access; bool declared = false; };
    void runSystem(System& s);
    void beginDelivery(std::size_t index);
    void endDelivery();
    std::shared_ptr<ExecutionTrace> executionTrace_;
    System commandSystem_{"commands", {}, SystemAccess::named("commands"), false};

    SimConfig cfg_;
    GameModule module_;
    World world_;
    PersistentEcsRegistry persistentEcs_;
    Random rng_;
    uint32_t tick_ = 0;
    uint64_t stateRestoreSerial_ = 0;
    uint32_t tickRate_ = 20;
    Real dt_;
    double accumulator_ = 0.0; // real-time only, never affects the simulation
    std::vector<System> systems_;
    bool accessAuditOn_ = false;
    WorldAccessAudit accessAuditScratch_;
    struct AccessDiscoveryLog {
        bool on = false;
        std::string file;   // AIVERSE_ECS_ACCESS_DISCOVERY: written by the destructor
        std::map<std::string, DiscoveredAccess> systems;
        std::map<AccessId, const char*> names;
        AccessDiscoveryLog();
        AccessDiscoveryLog(AccessDiscoveryLog&& o) noexcept
            : on(o.on), file(std::move(o.file)), systems(std::move(o.systems)), names(std::move(o.names)) { o.file.clear(); }
        AccessDiscoveryLog& operator=(AccessDiscoveryLog&& o) noexcept {
            if (this != &o) { flush(); on = o.on; file = std::move(o.file); systems = std::move(o.systems);
                              names = std::move(o.names); o.file.clear(); }
            return *this;
        }
        AccessDiscoveryLog(const AccessDiscoveryLog&) = delete;
        AccessDiscoveryLog& operator=(const AccessDiscoveryLog&) = delete;
        ~AccessDiscoveryLog() { flush(); }
        void flush();
    };
    AccessDiscoveryLog accessDiscovery_;
    std::vector<SystemAccessViolation> accessViolations_;
    std::vector<SystemFn> stateRestoredHooks_;
    std::vector<SystemFn> setupCompletedHooks_;
    std::vector<StepGate> stepGates_;
    std::map<uint16_t,SharedCommandHandler> sharedCommands_;
    std::vector<LiveEditField> liveEditFields_;
    LiveEditSpawn liveEditSpawn_;
    LiveEditRemove liveEditRemove_;
    std::string liveEditWhy_;
    LiveEditResult checkLiveEdit(const LiveEdit& edit) const;
    bool runLiveEdit(const Command& cmd, Entity* spawned);
    struct LiveDataSlot { std::shared_ptr<const std::string> base, current; uint64_t hash = 0; };
    std::vector<LiveDataOwner> liveDataOwners_;
    std::map<std::string, LiveDataSlot> liveData_;   // targets reloaded at least once
    LiveDataAssembler liveDataAssembly_;
    uint32_t liveDataReplayRefusals_ = 0;             // transient: chunks of one tick, never across ticks
    bool foldInstallLiveData(const std::string& target, std::string_view payload, bool live, std::string* why);
    bool installLiveDataState(const std::string& target, std::shared_ptr<const std::string> state);
    void runLiveDataChunk(const Command& cmd);
    bool reinstallLiveDataFromLog();
    std::map<std::string,ConfiguredDiagnosticFactory> diagnosticSources_;
    bool diagnosticPauseRequested_=false;
    bool setupComplete_=false;
    int64_t (*profClock_)() = nullptr;
    std::vector<int64_t> profNs_;
    uint32_t profileTarget_=0;
    std::vector<int64_t> profileSteps_;
    void invalidateProfileWindow() {
        if(profileTarget_){endProfileWindow();profileTarget_=0;profileSteps_.clear();profNs_.clear();}
    }
    std::map<uint32_t, std::vector<Command>> pending_;
    std::vector<Command> executed_;
    std::vector<SimEvent> events_;
    PlayerList players_;
    mutable ConstPlayerList constPlayers_;
    // Replace the player seats: reuses existing player entities by slot, creates or destroys the rest.
    void setPlayerSeats(const std::vector<PlayerInfo>& seats);
    bool restorePlayerSeatsAfterLoad(const std::vector<PlayerInfo>& seats);
    std::map<uint8_t, uint32_t> seqByPlayer_;
    friend class net::RollbackSession;
    bool injectSessionFrame(Command cmd);
    CommandSink sink_;
    bool networkLiveEdits_ = false, liveEditHold_ = false;
};

} // namespace aiverse
