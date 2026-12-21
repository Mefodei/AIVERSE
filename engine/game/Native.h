// Statically linked game extensions. Mutable state lives in World for rollback.
#pragma once
#include "../sim/Simulation.h"
#include "engine/sim/NativeState.h"
#include <functional>
#include <memory>
#include <type_traits>
#include <optional>
#include <span>

struct lua_State;

namespace aiverse::game {
class GameCore;
struct ScriptCommandDef;

// hook bits: one mask for every hook (values are part of no file format: modules use the names)
enum NativeHook : uint32_t { kNativeHookCommand = 1, kHookScene = 512 };   // other bits retired with E4.2 (now data)

class LuaTwin;
// ABI 3. Factories register code and access metadata only. Each invocation borrows its state from World.
struct NativeModule final {
private:
    template<class... Args> static void ignore(Args...) {}
    template<class... Args> static bool decline(Args...) { return false; }
public:
    // Only the four Lua-replaceable operations can capture the VM. All other slots are static functions.
    void (*setup)(GameCore&, Simulation&, NativeState&, const Json&) = nullptr;
    std::function<void(GameCore&, Simulation&, NativeState&)> tick = [](auto&...) {};
    // Declared access of tick (ECS-only rule, engine/sim/SystemAccess.h): what tick reads and writes, returned by
    // Logic::tickAccess() at registration. Each module's tick runs as its own system
    // "native.<id>" in rules.json order; the host adds the write of NativeStore (the module's NativeState), ordered
    // effects and the name. A module that declares nothing gets nativeOpsAccess(NativeOps::All): every GameCore
    // operation, the widest set, which serializes it with everything. Measure with Simulation::setAccessDiscovery
    // (tools/ecs/declare_access.py); the access audit (tests/lua_port_parity_test.cpp) checks the declarations.
    const std::optional<SystemAccess>& tickAccess() const { return tickAccess_; }
    std::function<void(GameCore&, Simulation&, NativeState&, const Command&)> command = [](auto&...) {};
    // Rules "commands" (command card, hotkeys, map click, HUD send) whose definition names this module with
    // "native": "<id>". Called with the validated kCmdScript (args encoded as in Script.h, read them with
    // scriptArgIndex; units = the accepted selection) after the cooldown and cost checks. True accepts it (the
    // cost is paid and the cooldown starts), false refuses it (nothing is paid). Same rules as tick.
    std::function<bool(GameCore&, Simulation&, NativeState&, const ScriptCommandDef&, const Command&)> scriptCommand = [](auto&...) { return false; };
    // Lua functions of the module for the simulation's scripts: called on a temporary instance (from the
    // factory) right after the engine libraries are installed in the sim Lua state and before any script of
    // the game runs, for each module listed in rules.json "nativeModules", in that order (headless, client,
    // server and editor alike: every sim Lua state). Register globals here (e.g. a library table with
    // luaL_newlib + lua_setglobal). The functions must not keep pointers to the instance, to the world or to
    // the simulation: they are pure helpers over their Lua arguments (deterministic; script determinism
    // rules apply, docs/native-modules.md). Errors inside them use luaL_error (no C++ object with a
    // destructor alive at that point).
    void (*openLua)(lua_State*) = ignore;
    // Editor-only observation hook: expose REAL components owned by this
    // module, keyed by their actual C++/ECS component IDs. The engine asks
    // this only for loaded modules in the current Simulation. Do not mutate
    // World or keep pointers to the editor's preview.
    // components: { "MyComponent": { "field": value } }
    // schemas: { "MyComponent": { "title": "...", "fields":
    //             { "field": { "title": "...", "kind": "number" } } } }
    // Modules must only report a component when World::has<T>(entity) is true.
    void (*inspectComponents)(World&, Entity, Json&, Json&) = ignore;
    // Opt-in persisted Inspector editing for native ECS component fields.
    // The project module validates the requested field and returns a new
    // authoring-extra JSON object. The editor commits it with MapDoc Undo.
    // Return false unless the changed authoring data really recreates the
    // same ECS field on the next Simulation::setup. No runtime World writes.
    bool (*inspectWriteback)(const std::string&, const std::string&, const Json&, const Json&, Json&) = decline;
    // Opt-in LivePatch object edits (engine/sim/LiveEdit.h, docs/livepatch.md Stage 31) of this module's own
    // ECS component fields in a running Debug build. Declare the writable fields once (read at load, before the
    // simulation setup completes); liveEditWrite validates first and returns false with World and NativeState
    // unchanged, true after writing. Deterministic, no events, commands or RNG: it also runs during replay.
    struct LiveEditDecl {
        std::string component, field, title;
        LiveEditValue kind = LiveEditValue::Fixed;
        bool operator==(const LiveEditDecl&) const = default;
    };
    void (*liveEditFields)(std::vector<LiveEditDecl>&) = ignore;
    bool (*liveEditWrite)(GameCore&, Simulation&, NativeState&, Entity, const std::string&, const std::string&, std::span<const int64_t>) = decline;
    // Optional current value of a declared field (MARKUP inspector): fill the write form and return true. Read-only.
    bool (*liveEditRead)(const Simulation&, const NativeState&, Entity, const std::string&, const std::string&, std::vector<int64_t>&) = decline;
    // Opt-in LivePatch configuration reload (docs/livepatch.md Stage 33, live data target native:<id>). With
    // liveConfigSupported() true, a running Debug build may replace this module's rules.json "config" object at a
    // paused tick boundary; loadedConfiguration() then returns the new object. migrate = true at the reload itself:
    // validate `next` first and return false with NativeState unchanged, or move config-derived values into state
    // and return true. migrate = false when NativeState already matches `next` (rollback, save-state load): do not
    // touch state, return true. Validation (LivePatch staging) calls it with migrate = true on a COPY of the state:
    // change nothing but that state. Deterministic, no events, commands or RNG: reloads also run during replay.
    bool liveConfigSupported() const { return liveConfig != nullptr; }
    bool (*liveConfig)(GameCore&, Simulation&, NativeState&, const Json&, const Json&, bool) = nullptr;
    // Desktop Debug code hot swap (docs/livepatch.md Stage 35, live data target code:<id>): a new build of this module
    // replaces the running instance at a paused tick boundary and keeps NativeState. adoptState is asked first on a
    // COPY of the state (validation) and then on the real state (migrate): return false to refuse; adjust only state
    // values this version renamed or added. Deterministic, no events, commands or RNG.
    bool (*adoptState)(GameCore&, Simulation&, NativeState&) = [](GameCore&, Simulation&, NativeState&) { return true; };
    // ---- optional hooks: inferred at registration; a module without hooks costs
    // nothing. Gameplay rules that used to be hooks are data now (ECS-only E4.2, docs/native-modules.md): write
    // SpeedModifier, SendGate, DamageTaken, GarrisonGrowthMod, UpgradeModifier on entities and DefeatGuard on a side
    // in setup / tick, and read deaths (kEvDied, kEvRemoved) and assaults (kEvAssault) from sim.events() in tick.
    uint32_t hooks() const { return hookMask; }
    // kNativeHookCommand: every built-in command (type < 32768) of a living player before it executes. Return false
    // to drop it; the command may be changed (another target, param ...). Runs in nativeModules order.
    // It runs inside the declared system "commands" (the command phase, ECS-only E4.2b).
    std::function<bool(GameCore&, Simulation&, NativeState&, Command&)> filterCommand = [](auto&...) { return true; };
    // kHookScene: extra objects for the view, drawn as unit types (presentation: must not change anything).
    // posed: like a map entity's AuthoredPose: absolute height y (pos.y is ignored otherwise: bodies stand on the
    // ground), tilt about the body's own X / Z axes in degrees after its facing, per-axis scale.
    struct Body {
        uint16_t type = 0; Vec3 pos{}, facing{}; bool moving = false;
        bool posed = false; bool hasY = false; float rotX = 0, rotZ = 0; float scale[3] = {1, 1, 1};
    };
    // Only one scene producer per module. The typed installer selects the
    // read-only viewer callback. Legacy factories keep the original ABI slot.
    union {
        void (*sceneBodies)(GameCore&, Simulation&, const NativeState&, std::vector<Body>&) = ignore;
        void (*viewerBodies)(const GameCore&, const World&, uint8_t, std::vector<Body>&);
    };
    // Optional client-view read model, separate from privileged editor inspection.
    // Return only bounded, viewer-authorized presentation data. Never mutate
    // world, emit commands/events, disclose hidden state, or call providers.
    // Null means no view projection for this module/viewer.
    Json (*viewSnapshot)(GameCore&, Simulation&, uint8_t) = [](GameCore&, Simulation&, uint8_t) { return Json(); };

    struct ResourceOps {
        void (*init_)(Simulation&, const Json&) = nullptr;
        void (*step_)(Simulation&) = nullptr;
        void (*command_)(Simulation&, const Command&) = nullptr;
        bool (*scriptCommand_)(Simulation&, const ScriptCommandDef&, const Command&) = nullptr;
        void (*hash_)(const World&, Hasher&) = nullptr;
        NativeState (*project_)(const World&) = nullptr;
        bool (*restore_)(World&, const NativeState&) = nullptr;
    };
    const ResourceOps* typed() const { return resource ? &*resource : nullptr; }
    std::shared_ptr<LuaTwin> lua;

    template<class Logic>
    static std::unique_ptr<NativeModule> bind() {
        static_assert(std::is_empty_v<Logic>, "keep native state in World");
        auto module = std::make_unique<NativeModule>();
        module->setup = &Logic::setup;
        if constexpr (requires { Logic::tickAccess(); }) module->tickAccess_ = Logic::tickAccess();
        if constexpr (requires { &Logic::tick; }) module->tick = &Logic::tick;
        if constexpr (requires { &Logic::command; }) module->command = &Logic::command;
        if constexpr (requires { &Logic::scriptCommand; }) module->scriptCommand = &Logic::scriptCommand;
        if constexpr (requires { &Logic::openLua; }) module->openLua = &Logic::openLua;
        if constexpr (requires { &Logic::inspectComponents; }) module->inspectComponents = &Logic::inspectComponents;
        if constexpr (requires { &Logic::inspectWriteback; }) module->inspectWriteback = &Logic::inspectWriteback;
        if constexpr (requires { &Logic::liveEditFields; }) module->liveEditFields = &Logic::liveEditFields;
        if constexpr (requires { &Logic::liveEditWrite; }) module->liveEditWrite = &Logic::liveEditWrite;
        if constexpr (requires { &Logic::liveEditRead; }) module->liveEditRead = &Logic::liveEditRead;
        if constexpr (requires { &Logic::liveConfig; }) module->liveConfig = &Logic::liveConfig;
        if constexpr (requires { &Logic::adoptState; }) module->adoptState = &Logic::adoptState;
        if constexpr (requires { &Logic::viewSnapshot; }) module->viewSnapshot = &Logic::viewSnapshot;
        if constexpr (requires { &Logic::filterCommand; }) {
            module->filterCommand = &Logic::filterCommand;
            module->hookMask |= kNativeHookCommand;
        }
        if constexpr (requires { &Logic::sceneBodies; }) {
            module->sceneBodies = &Logic::sceneBodies;
            module->hookMask |= kHookScene;
        }
        return module;
    }

private:
    friend class NativeSystem;
    std::optional<ResourceOps> resource;
    uint32_t hookMask = 0;
    std::optional<SystemAccess> tickAccess_;
};

// What a module's tick does through GameCore, for its declared access (combine with |, then add the module's own
// component reads/writes). The sets come from measured access (tools/ecs/declare_access.py) and the declarations of
// the GameCore systems that do the same work (engine/game/GameCoreAccess.cpp).
enum class NativeOps : uint32_t {
    None = 0,      // tick touches only its own NativeState (and the simulation's tick, rate, rng)
    Match = 1,     // postMessage, setVar, declareVictory, seat lookups (sim.player / players)
    Economy = 2,   // sideEconomy / sideEconomySlots: stock, counts
    Units = 4,     // unitsOf, reading unit components (Unit, Owner, Transform)
    World = 8,     // anything that changes units: applyCommand, orderUnits, spawn, dealDamage, setUnitOwner,
                   // transformUnit, addBuff ... (the union of the orders, scripts, triggers, weapons, projectiles and
                   // death systems; changes structure)
    All = 15,
};
constexpr NativeOps operator|(NativeOps a, NativeOps b) { return NativeOps(uint32_t(a) | uint32_t(b)); }
constexpr bool has(NativeOps set, NativeOps op) { return (uint32_t(set) & uint32_t(op)) != 0; }
// The declared access of these operations, with the module's NativeStore write and ordered effects.
SystemAccess nativeOpsAccess(NativeOps ops);
using NativeFactory = std::unique_ptr<NativeModule> (*)();
struct NativeDefinition {
    std::string id;
    uint32_t version;
    NativeFactory create;
};
// Native modules compiled into this executable. The generated NativeRegistry.cpp (part of AIVERSE::native_modules,
// project code above the engine) registers them through one NativeRegistrar; a binary without modules has none.
struct NativeRegistrar { explicit NativeRegistrar(std::vector<NativeDefinition> definitions); };
std::vector<NativeDefinition> compiledNativeModules();

// Calls openLua of the modules listed in rules["nativeModules"] that are compiled in (unknown ids are left to
// NativeModules::load, which rejects them).
void openNativeLua(lua_State* L, const Json& rules, const std::vector<NativeDefinition>& definitions);

class NativeModules {
public:
    void load(GameCore&, Simulation&, const Json& rules,
              const std::vector<NativeDefinition>& definitions);
    void command(GameCore&, Simulation&, const Command&) const;
    bool loaded(const std::string& id) const { for (const auto& e : entries_) if (e.id == id) return true; return false; }
    // A rules command with "native": module id (ScriptEngine::runCommand); false when the module is not loaded.
    bool scriptCommand(GameCore&, Simulation&, const std::string& module, const ScriptCommandDef&, const Command&) const;
    uint32_t hooks() const { return hooks_; }   // union of the loaded modules' NativeHook bits
    // Read-only copy of immutable configuration actually loaded by this host.
    std::optional<Json> loadedConfiguration(const std::string& id) const {
        for(const auto& entry:entries_)if(entry.id==id)return Json::parse(entry.config);
        return {};
    }
    bool filterCommand(GameCore&, Simulation&, Command&) const;
    void hash(Simulation&, Hasher&) const;
    bool serialize(Simulation&, Archive&) const;
    // hooks (no-ops unless a loaded module declares the bit)
    bool has(uint32_t hook) const { return (hooks_ & hook) != 0; }
    // Stage 35 (desktop Debug hot reload): offers a loaded code version of module `id` under its content hash
    // (64 lowercase hex). It becomes active only through the live data target code:<id> (LivePatch Kind Logic,
    // payload {"code":"<hash>"} or {"code":"static"}). The instance must keep its library loaded (deleter).
    bool offerCode(const std::string& id, const std::string& hash, std::shared_ptr<NativeModule> instance,
                   std::string* why = nullptr);
    // Loaded module ids in rules.json order (the index of each in NativeStore::modules).
    std::vector<std::string> ids() const {
        std::vector<std::string> out;
        for (const auto& e : entries_) out.push_back(e.id);
        return out;
    }
    std::string activeCode(const std::string& id) const {
        for (const auto& e : entries_) if (e.id == id) return e.codeHash;
        return {};
    }
    // Stage 39: whether the Lua twin of module `id` runs instead of its C++ hooks (live data target lua:<id>), with
    // its runtime error count (engine/game/NativeLua.h).
    bool luaTwinActive(const std::string& id) const {
        for (const auto& e : entries_) if (e.id == id) return e.luaSource != "static";
        return false;
    }
    uint64_t luaTwinErrors(const std::string& id, std::string* last = nullptr) const;
    void sceneBodies(GameCore&, Simulation&, std::vector<NativeModule::Body>&) const;
    void sceneBodies(GameCore&, Simulation&, uint8_t viewer, std::vector<NativeModule::Body>&) const;
    Json viewSnapshot(GameCore&, Simulation&, uint8_t viewer, const std::string& moduleId) const;
    void inspectComponents(Simulation&, Entity, Json& components, Json& schemas) const;
    bool inspectWriteback(const std::string& componentId,
                          const std::string& fieldId,
                          const Json& value, const Json& currentExtra,
                          Json& updatedExtra) const;
private:
    std::shared_ptr<NativeModule> luaTwinFor(size_t i, const std::string& source, std::string* why);
    void relink(size_t i);
    uint32_t hooks_ = 0;
    struct Entry {
        std::string id, config;
        uint32_t version;
        uint16_t command;
        std::shared_ptr<NativeModule> instance;
        // Stage 35: code versions available to code:<id> by content hash ("static" = compiled into this binary).
        // Kept for the lifetime of these modules: Lua functions and rollback may still refer to an older version.
        std::map<std::string, std::shared_ptr<NativeModule>> code{};
        std::string codeHash = "static";
        // Stage 39: lua:<id> state ("static" = the C++ hooks run) and compiled twins by source (bounded).
        std::string luaSource = "static";
        std::map<std::string, std::shared_ptr<NativeModule>> luaCache{};
    };
    std::vector<Entry> entries_;
};
} // namespace aiverse::game
