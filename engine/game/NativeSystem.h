// ECS-native lifecycle behind the existing compiled factory signature. No instance owns match data.
#pragma once
#include "Native.h"
#include <stdexcept>
#include <string_view>

namespace aiverse::game {

// Logic is a set of static functions. State is registered once per simulation, then borrowed afresh
// on every invocation (the World may have been replaced by a rollback or a disk load).
class NativeSystem final {
public:
    template<class Logic>
    static std::unique_ptr<NativeModule> create() { return bind<Logic, false>(); }

    // A module whose setup already registers its own ECS components and systems.
    // Keep the two empty v1 maps on disk, without allocating a legacy store or an idle tick.
    template<class Logic>
    static std::unique_ptr<NativeModule> installer() {
        auto module = std::make_unique<NativeModule>();
        auto* system = &module->resource.emplace(NativeModule::ResourceOps{});
        if constexpr (requires { &Logic::scriptCommand; }) {
            // Installer modules keep state in their own registered ECS owners. Dispatch
            // validated command cards without allocating a legacy module store or tick.
            static_assert(requires { Logic::commandAccess(); }, "declare command access");
            system->init_ = [](Simulation& sim, const Json& config) {
                if (!sim.commandAccess()) throw std::logic_error("native host has no command system");
                Logic::setup(sim, config);
                auto commands = *sim.commandAccess();
                commands.include(Logic::commandAccess());
                sim.setCommandAccess(std::move(commands));
            };
            system->scriptCommand_ = &Logic::scriptCommand;
        } else {
            system->init_ = &Logic::setup;
        }
        if constexpr (requires { &Logic::viewerBodies; }) {
            module->viewerBodies = &Logic::viewerBodies;
            module->hookMask |= kHookScene;
        }
        system->hash_ = [](const World&, Hasher& hash) { hash.u32(0); hash.u32(0); };
        system->project_ = [](const World&) { return NativeState{}; };
        if constexpr (requires { &Logic::viewSnapshot; }) module->viewSnapshot = &Logic::viewSnapshot;
        if constexpr (requires { &Logic::inspectComponents; }) module->inspectComponents = &Logic::inspectComponents;
        return module;
    }

    // Migrate an existing v1 scalar module without adding a second persistence stream.
    // fields emits sorted names. Two arguments pin a setting, four allow a bounded counter.
    template<class Logic>
    static std::unique_ptr<NativeModule> ported() { return bind<Logic, true>(); }

    // Older projects with array payloads keep their existing field codecs. The only mutable
    // value is the typed resource. Check the entire wire projection before installing a read.
    template<class Logic>
    static std::unique_ptr<NativeModule> encoded() { return bind<Logic, false, true>(); }

private:
    template<class Logic, bool ScalarV1, bool Encoded = false>
    static std::unique_ptr<NativeModule> bind() {
        using State = typename Logic::State;
        auto module = std::make_unique<NativeModule>();
        auto* system = &module->resource.emplace(NativeModule::ResourceOps{});
        auto access = Logic::tickAccess();
        access.template writeResource<State>();
        module->tickAccess_ = std::move(access);
        system->init_ = [](Simulation& sim, const Json& config) {
            if (sim.world().resourceConst<State>())
                throw std::logic_error("native system already owns this resource type");
            if constexpr (!ScalarV1 && !Encoded) {
                sim.registerPersistentResource<State>(Logic::schema, Logic::version);
                sim.addPersistentLoadValidator(Logic::schema, [](const World& world, std::string& reason) {
                    const auto* value = world.resourceConst<State>();
                    if (!value) { reason = "missing native system state"; return false; }
                    if constexpr (requires { Logic::validate(world, *value, reason); })
                        return Logic::validate(world, *value, reason);
                    return true;
                });
            }
            Logic::setup(sim, sim.world().setResource<State>(), config);
            if constexpr (ScalarV1) {
                std::string previous;
                Logic::fields(settings<State>(sim.world()), [&](std::string_view key, int64_t value, auto... bounds) {
                    if (key <= previous) throw std::logic_error("v1 scalar keys must be unique and sorted");
                    previous = key;
                    if constexpr (sizeof...(bounds)) {
                        const int64_t range[] = {bounds...};
                        static_assert(sizeof...(bounds) == 2);
                        if (value < range[0] || value > range[1]) throw std::logic_error("invalid v1 scalar default");
                    }
                });
            }
            if constexpr (requires { Logic::commandAccess(); }) {
                if (!sim.commandAccess()) throw std::logic_error("native host has no command system");
                auto commands = *sim.commandAccess();
                commands.include(Logic::commandAccess()).template writeResource<State>();
                sim.setCommandAccess(std::move(commands));
            }
        };
        if constexpr (Encoded) {
            if constexpr (requires(const State& value, Hasher& hash) { Logic::hashEncoded(value, hash); })
                system->hash_ = [](const World& world, Hasher& hash) { Logic::hashEncoded(settings<State>(world), hash); };
            system->project_ = [](const World& world) { return Logic::encode(settings<State>(world)); };
            system->restore_ = [](World& world, const NativeState& saved) {
                State candidate = settings<State>(world);
                if (!Logic::decode(saved, candidate)) return false;
                const auto canonical = Logic::encode(candidate);
                if (saved.values != canonical.values || saved.arrays != canonical.arrays) return false;
                world.setResource<State>(std::move(candidate));
                return true;
            };
        }
        if constexpr (ScalarV1) {
            // GPU-TWIN: exempt — ordered archive I/O. SIMD: exempt — scalar field dispatch.
            system->hash_ = [](const World& world, Hasher& hash) {
                const auto& value = settings<State>(world);
                uint32_t count = 0;
                Logic::fields(value, [&](auto&&...) { ++count; });
                hash.u32(count);
                Logic::fields(value, [&](std::string_view key, int64_t number, auto...) {
                    hash.str(key);
                    hash.i64(number);
                });
                hash.u32(0);
            };
            system->project_ = [](const World& world) {
                NativeState out;
                Logic::fields(settings<State>(world), [&](std::string_view key, int64_t number, auto...) {
                    out.values.emplace(key, number);
                });
                return out;
            };
            system->restore_ = [](World& world, const NativeState& saved) {
                if (!saved.arrays.empty()) return false;
                State candidate = settings<State>(world);
                auto it = saved.values.begin();
                bool ok = true;
                Logic::fields(candidate, [&](std::string_view key, auto& number, auto... bounds) {
                    if (!ok || it == saved.values.end() || it->first != key) { ok = false; return; }
                    const int64_t incoming = (it++)->second;
                    if constexpr (sizeof...(bounds) == 0) ok = incoming == number;
                    else {
                        const int64_t range[] = {bounds...};
                        if (incoming < range[0] || incoming > range[1]) ok = false;
                        else number = incoming;
                    }
                });
                if (!ok || it != saved.values.end()) return false;
                world.setResource<State>(std::move(candidate));
                return true;
            };
        }
        if constexpr (requires { &Logic::tick; })
            system->step_ = [](Simulation& sim) { Logic::tick(sim, state<State>(sim)); };
        if constexpr (requires(Simulation& sim, State& value, const Command& cmd) { Logic::command(sim, value, cmd); }) {
            static_assert(requires { Logic::commandAccess(); }, "declare command access");
            system->command_ = [](Simulation& sim, const Command& cmd) { Logic::command(sim, state<State>(sim), cmd); };
        }
        if constexpr (requires(Simulation& sim, State& value, const ScriptCommandDef& def, const Command& cmd) {
            Logic::scriptCommand(sim, value, def, cmd);
        }) {
            static_assert(requires { Logic::commandAccess(); }, "declare command access");
            system->scriptCommand_ = [](Simulation& sim, const ScriptCommandDef& def, const Command& cmd) {
                return Logic::scriptCommand(sim, state<State>(sim), def, cmd);
            };
        }
        if constexpr (requires(lua_State* vm) { Logic::openLua(vm); }) module->openLua = &Logic::openLua;
        return module;
    }

public:
    // Configuration-only v1 modules may expose their original wire representation.
    // Recompute it for observers only. On load it must agree with the settings resolved
    // from this match's rules. New mutable state uses create().
    template<class Logic>
    static std::unique_ptr<NativeModule> configured() {
        using Config = typename Logic::State;
        auto module = std::make_unique<NativeModule>();
        auto* system = &module->resource.emplace(NativeModule::ResourceOps{});
        auto access = Logic::tickAccess();
        access.template readResource<Config>();
        module->tickAccess_ = std::move(access);
        system->init_ = [](Simulation& sim, const Json& config) {
            if (sim.world().resourceConst<Config>())
                throw std::logic_error("native system already owns this resource type");
            auto& value = sim.world().setResource<Config>();
            Logic::setup(sim, value, config);
            std::string_view previous;
            const auto fields = Logic::legacyConfig(value);
            for (const auto& [key, number] : fields) {
                if (key <= previous) throw std::logic_error("legacy scalar keys must be unique and sorted");
                previous = key;
            }
        };
        system->step_ = [](Simulation& sim) { Logic::tick(sim, settings<Config>(sim.world())); };
        // Preserve the v1 scalar map order without allocating a temporary map on every checksum.
        system->hash_ = [](const World& world, Hasher& hash) {
            const auto fields = Logic::legacyConfig(settings<Config>(world));
            hash.u32(uint32_t(fields.size()));
            for (const auto& [key, number] : fields) { hash.str(key); hash.i64(number); }
            hash.u32(0); // no legacy arrays
        };
        system->project_ = [](const World& world) {
            NativeState projection;
            for (const auto& [key, number] : Logic::legacyConfig(settings<Config>(world)))
                projection.values.emplace(key, number);
            return projection;
        };
        return module;
    }

private:
    template<class T> static const T& settings(const World& world) {
        const auto* value = world.resourceConst<T>();
        if (!value) throw std::logic_error("missing native system settings");
        return *value;
    }
    template<class T> static T& state(Simulation& sim) {
        auto* current = sim.world().resource<T>();
        if (!current) throw std::logic_error("missing native system state");
        return *current;
    }
};
} // namespace aiverse::game
